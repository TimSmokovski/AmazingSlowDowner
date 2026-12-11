// Проверка движка без звуковой карты: файл -> скорость/тон/тип -> WAV (16 бит) для анализа.
// render_test.exe <вход> <выход.wav> <скорость 0.2..2> <полутоны> [тип 0..3] [петля: начало конец секунд_вывода]
// Тип: 0 = IV (Rubber Band R3), 1 = III (Signalsmith), 2 = II (Rubber Band R2), 3 = без обработки.
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <memory>
#include <string>
#include <vector>

#include "../src/engine.h"

static void WriteWav(const wchar_t* path, const std::vector<float>& lr, int sr) {
    FILE* f = _wfopen(path, L"wb");
    if (!f) return;
    unsigned data = unsigned(lr.size() * 2), riff = 36 + data, fmtLen = 16, rate = unsigned(sr);
    unsigned byteRate = rate * 4;
    unsigned short pcm = 1, ch = 2, align = 4, bits = 16;
    fwrite("RIFF", 1, 4, f); fwrite(&riff, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f);
    fwrite(&fmtLen, 4, 1, f); fwrite(&pcm, 2, 1, f); fwrite(&ch, 2, 1, f); fwrite(&rate, 4, 1, f);
    fwrite(&byteRate, 4, 1, f); fwrite(&align, 2, 1, f); fwrite(&bits, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&data, 4, 1, f);
    for (float v : lr) {
        float c = v < -1 ? -1 : (v > 1 ? 1 : v);
        short s = short(c * 32767);
        fwrite(&s, 2, 1, f);
    }
    fclose(f);
}

int wmain(int argc, wchar_t** argv) {
    if (argc < 5) {
        fwprintf(stderr, L"usage: render_test in out speed semitones [type] [loopStart loopEnd outSeconds]\n");
        return 2;
    }
    auto track = std::make_shared<Track>();
    std::wstring err = DecodeFile(argv[1], *track);
    if (!err.empty()) {
        fwprintf(stderr, L"decode error: %ls\n", err.c_str());
        return 1;
    }
    Engine engine;
    engine.SetSpeed(_wtof(argv[3]));
    engine.SetPitch(_wtof(argv[4]));
    int i = 5;
    if (argc > i && wcsncmp(argv[i], L"--", 2) != 0) engine.SetType(_wtoi(argv[i++]));
    engine.SetTrack(track, err, false);

    // флаги: --loop начало конец секунд_вывода, --mix -1..1, --karaoke, --mono
    double from = 0, outLimit = 1e9;
    for (; i < argc; ++i) {
        std::wstring f = argv[i];
        if (f == L"--loop" && i + 3 < argc) {
            double a = _wtof(argv[i + 1]), b = _wtof(argv[i + 2]);
            engine.SetRegion(a, b);
            engine.SetLoop(true);
            from = a;
            outLimit = _wtof(argv[i + 3]);
            i += 3;
        } else if (f == L"--mix" && i + 1 < argc) {
            engine.SetMix(_wtof(argv[++i]));
        } else if (f == L"--karaoke") {
            engine.SetKaraoke(true);
        } else if (f == L"--mono") {
            engine.SetStereo(false);
        } else if (f == L"--eq" && i + 2 < argc) {  // --eq полоса(0..6) дБ
            engine.SetEqEnabled(true);
            engine.SetEqGain(_wtoi(argv[i + 1]), _wtof(argv[i + 2]));
            i += 2;
        }
    }
    engine.Play(from, err);

    std::vector<float> out, block(2 * 480);
    int guard = 0;
    while (engine.IsPlaying() && ++guard < 200000 && out.size() / 2 < outLimit * track->sampleRate) {
        engine.RenderBlock(block.data(), 480);
        out.insert(out.end(), block.begin(), block.end());
    }
    WriteWav(argv[2], out, track->sampleRate);
    wprintf(L"in %.3f s, %d Hz -> out %.3f s, ended=%d\n", track->seconds(), track->sampleRate,
            double(out.size() / 2) / track->sampleRate, int(engine.TakeEnded()));
    return 0;
}
