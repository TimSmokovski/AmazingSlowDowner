// Сравнение: тот же тест, но через Rubber Band R3 (OptionEngineFiner, реальное время).
// rb_test.exe <вход> <выход.wav> <скорость> <полутоны>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "../src/decode.h"
#include "rubberband/RubberBandStretcher.h"

using RubberBand::RubberBandStretcher;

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
    if (argc < 5) return 2;
    Track t;
    std::wstring err = DecodeFile(argv[1], t);
    if (!err.empty()) return 1;
    double speed = _wtof(argv[3]), semis = _wtof(argv[4]);
    // argv[5] — набор опций числом (0x...), по умолчанию R3 в реальном времени
    int opts = argc > 5 ? int(wcstoul(argv[5], nullptr, 16))
                        : int(RubberBandStretcher::OptionProcessRealTime | RubberBandStretcher::OptionEngineFiner);
    RubberBandStretcher rb(size_t(t.sampleRate), 2, opts, 1.0 / speed, std::pow(2.0, semis / 12.0));
    std::vector<float> zl(rb.getPreferredStartPad(), 0.0f), zr = zl;
    const float* zp[2] = {zl.data(), zr.data()};
    rb.process(zp, zl.size(), false);
    size_t delay = rb.getStartDelay();

    std::vector<float> out, bl(4096), br(4096);
    float* op[2] = {bl.data(), br.data()};
    auto drain = [&] {
        int av;
        while ((av = rb.available()) > 0) {
            size_t got = rb.retrieve(op, std::min<size_t>(size_t(av), 4096));
            for (size_t i = 0; i < got; ++i) {
                out.push_back(bl[i]);
                out.push_back(br[i]);
            }
        }
    };
    size_t n = t.frames(), pos = 0;
    while (pos < n) {
        size_t req = rb.getSamplesRequired();
        if (req == 0) req = 512;
        size_t take = std::min(req, n - pos);
        static std::vector<float> cl, cr;  // трек лежит блоками — кусок копируем подряд
        cl.resize(take);
        cr.resize(take);
        for (size_t i = 0; i < take; ++i) {
            cl[i] = t.L(pos + i);
            cr[i] = t.R(pos + i);
        }
        const float* ip[2] = {cl.data(), cr.data()};
        pos += take;
        rb.process(ip, take, pos == n);
        drain();
    }
    while (rb.available() >= 0) {
        drain();
        if (rb.available() == 0) break;
    }
    size_t skip = std::min(out.size(), delay * 2);
    out.erase(out.begin(), out.begin() + skip);
    WriteWav(argv[2], out, t.sampleRate);
    wprintf(L"in %.3f s -> out %.3f s (delay %zu)\n", t.seconds(), double(out.size() / 2) / t.sampleRate, delay);
    return 0;
}
