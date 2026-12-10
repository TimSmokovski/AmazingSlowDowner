// Декодер: всё, что умеет Windows (Media Foundation: mp3, m4a/aac, wav, flac, wma, alac...),
// а .ogg — через stb_vorbis, если у Windows нет нужного расширения.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "decode.h"

#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>
#include <cstdio>
#include <cstdlib>
#include <cwctype>

using Microsoft::WRL::ComPtr;

extern "C" int stb_vorbis_decode_memory(const unsigned char* mem, int len, int* channels,
                                        int* sample_rate, short** output);

static std::wstring Hex(HRESULT hr) {
    wchar_t b[16];
    swprintf(b, 16, L"0x%08X", unsigned(hr));
    return b;
}

static std::wstring LowerExt(const std::wstring& path) {
    size_t dot = path.find_last_of(L'.');
    if (dot == std::wstring::npos) return L"";
    std::wstring e = path.substr(dot + 1);
    for (auto& c : e) c = wchar_t(towlower(c));
    return e;
}

static std::wstring DecodeMF(const std::wstring& path, Track& out) {
    ComPtr<IMFSourceReader> reader;
    HRESULT hr = MFCreateSourceReaderFromURL(path.c_str(), nullptr, &reader);
    if (FAILED(hr)) return L"Windows не смогла открыть файл (" + Hex(hr) + L")";

    reader->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS, FALSE);
    hr = reader->SetStreamSelection(MF_SOURCE_READER_FIRST_AUDIO_STREAM, TRUE);
    if (FAILED(hr)) return L"в файле нет звуковой дорожки";

    ComPtr<IMFMediaType> want;
    MFCreateMediaType(&want);
    want->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    want->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_Float);
    hr = reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_AUDIO_STREAM, nullptr, want.Get());
    if (FAILED(hr)) return L"формат не поддерживается (" + Hex(hr) + L")";

    ComPtr<IMFMediaType> got;
    reader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_AUDIO_STREAM, &got);
    UINT32 ch = MFGetAttributeUINT32(got.Get(), MF_MT_AUDIO_NUM_CHANNELS, 0);
    UINT32 sr = MFGetAttributeUINT32(got.Get(), MF_MT_AUDIO_SAMPLES_PER_SECOND, 0);
    if (!ch || !sr) return L"не удалось узнать формат звука";

    PROPVARIANT var;
    PropVariantInit(&var);
    if (SUCCEEDED(reader->GetPresentationAttribute(MF_SOURCE_READER_MEDIASOURCE, MF_PD_DURATION, &var))) {
        double sec = double(var.uhVal.QuadPart) / 1e7;
        size_t guess = size_t(sec * sr) + sr;
        out.L.reserve(guess);
        out.R.reserve(guess);
        PropVariantClear(&var);
    }

    for (;;) {
        DWORD flags = 0;
        ComPtr<IMFSample> sample;
        hr = reader->ReadSample(MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, nullptr, &flags, nullptr, &sample);
        if (FAILED(hr)) return L"ошибка чтения посередине файла (" + Hex(hr) + L")";
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) break;
        if (!sample) continue;
        ComPtr<IMFMediaBuffer> buf;
        if (FAILED(sample->ConvertToContiguousBuffer(&buf))) continue;
        BYTE* data = nullptr;
        DWORD len = 0;
        if (FAILED(buf->Lock(&data, nullptr, &len))) continue;
        const float* f = reinterpret_cast<const float*>(data);
        size_t n = len / (sizeof(float) * ch);
        for (size_t i = 0; i < n; ++i) {
            out.L.push_back(f[i * ch]);
            out.R.push_back(ch > 1 ? f[i * ch + 1] : f[i * ch]);
        }
        buf->Unlock();
    }
    out.sampleRate = int(sr);
    if (out.L.empty()) return L"в файле нет звука";
    return L"";
}

static std::wstring DecodeVorbis(const std::wstring& path, Track& out) {
    FILE* fp = _wfopen(path.c_str(), L"rb");
    if (!fp) return L"файл не открывается";
    std::vector<unsigned char> bytes;
    fseek(fp, 0, SEEK_END);
    long size = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (size > 0) {
        bytes.resize(size_t(size));
        fread(bytes.data(), 1, bytes.size(), fp);
    }
    fclose(fp);
    if (bytes.empty()) return L"файл пустой";

    int ch = 0, sr = 0;
    short* pcm = nullptr;
    int n = stb_vorbis_decode_memory(bytes.data(), int(bytes.size()), &ch, &sr, &pcm);
    if (n <= 0 || !pcm || ch <= 0) {
        free(pcm);
        return L"не получилось прочитать Ogg Vorbis";
    }
    out.L.resize(size_t(n));
    out.R.resize(size_t(n));
    for (int i = 0; i < n; ++i) {
        out.L[i] = pcm[i * ch] / 32768.0f;
        out.R[i] = (ch > 1 ? pcm[i * ch + 1] : pcm[i * ch]) / 32768.0f;
    }
    free(pcm);
    out.sampleRate = sr;
    return L"";
}

std::wstring DecodeFile(const std::wstring& path, Track& out) {
    out = Track{};
    out.path = path;
    std::wstring ext = LowerExt(path);
    if (ext == L"ogg" || ext == L"oga") {
        std::wstring err = DecodeVorbis(path, out);
        if (err.empty()) return err;  // не вышло — пробуем ещё Windows (вдруг это Opus в .ogg)
    }

    HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    std::wstring err;
    if (SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE))) {
        out = Track{};
        out.path = path;
        err = DecodeMF(path, out);
        MFShutdown();
    } else {
        err = L"не запустился декодер Windows (Media Foundation)";
    }
    if (SUCCEEDED(co)) CoUninitialize();
    if (!err.empty()) {
        out.L.clear();
        out.R.clear();
    }
    return err;
}
