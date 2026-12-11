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
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cwctype>
#include <vector>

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

// ---------- Track: блоки ----------

Track::Track() {
    for (auto& b : blocks_) b.reset(new std::unique_ptr<float[]>[kMaxBlocks]);
}

double Track::seconds() const {
    if (!sampleRate) return 0.0;
    double have = double(frames()) / sampleRate;
    return complete() ? have : std::max(have, estimateSec);
}

const float* Track::Span(int ch, size_t pos, size_t n) const {
    if (n == 0 || pos + n > frames() || pos / kBlock != (pos + n - 1) / kBlock) return nullptr;
    return blocks_[ch][pos / kBlock].get() + pos % kBlock;
}

bool Track::Append(const float* in, size_t n, int ch) {
    size_t at = ready_.load(std::memory_order_relaxed);
    for (size_t i = 0; i < n; ++i, ++at) {
        size_t b = at / kBlock, k = at % kBlock;
        if (b >= kMaxBlocks) {
            ready_.store(at, std::memory_order_release);
            return false;
        }
        if (k == 0 || !blocks_[0][b]) {
            if (!blocks_[0][b]) blocks_[0][b].reset(new float[kBlock]);
            if (!blocks_[1][b]) blocks_[1][b].reset(new float[kBlock]);
        }
        blocks_[0][b][k] = in[i * ch];
        blocks_[1][b][k] = ch > 1 ? in[i * ch + 1] : in[i * ch];
    }
    ready_.store(at, std::memory_order_release);  // звуковой поток видит новые кадры только теперь
    return true;
}

namespace {
// Когда начинать играть: раскодировано столько секунд (или файл кончился)
const double kReadySec = 3.0;

struct ReadyGate {
    const std::function<void()>& fn;
    bool fired = false;
    void Fire() {
        if (!fired) {
            fired = true;
            if (fn) fn();
        }
    }
};
}  // namespace

static std::wstring DecodeMF(const std::wstring& path, Track& out, ReadyGate& gate) {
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

    out.sampleRate = int(sr);
    PROPVARIANT var;
    PropVariantInit(&var);
    if (SUCCEEDED(reader->GetPresentationAttribute(MF_SOURCE_READER_MEDIASOURCE, MF_PD_DURATION, &var))) {
        out.estimateSec = double(var.uhVal.QuadPart) / 1e7;
        PropVariantClear(&var);
    }

    size_t readyAt = size_t(kReadySec * sr);
    for (;;) {
        if (out.cancel.load()) break;
        DWORD flags = 0;
        ComPtr<IMFSample> sample;
        hr = reader->ReadSample(MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, nullptr, &flags, nullptr, &sample);
        if (FAILED(hr)) {
            if (gate.fired) break;  // уже играет — оставляем, что успели прочитать
            return L"ошибка чтения посередине файла (" + Hex(hr) + L")";
        }
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) break;
        if (!sample) continue;
        ComPtr<IMFMediaBuffer> buf;
        if (FAILED(sample->ConvertToContiguousBuffer(&buf))) continue;
        BYTE* data = nullptr;
        DWORD len = 0;
        if (FAILED(buf->Lock(&data, nullptr, &len))) continue;
        bool room = out.Append(reinterpret_cast<const float*>(data), len / (sizeof(float) * ch), int(ch));
        buf->Unlock();
        if (!room) break;
        if (out.frames() >= readyAt) gate.Fire();
    }
    if (out.frames() == 0) return L"в файле нет звука";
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
    out.sampleRate = sr;
    out.estimateSec = double(n) / sr;
    std::vector<float> f(size_t(n) * 2);
    for (int i = 0; i < n; ++i) {
        f[2 * size_t(i)] = pcm[i * ch] / 32768.0f;
        f[2 * size_t(i) + 1] = (ch > 1 ? pcm[i * ch + 1] : pcm[i * ch]) / 32768.0f;
    }
    free(pcm);
    out.Append(f.data(), size_t(n), 2);
    return L"";
}

std::wstring DecodeFile(const std::wstring& path, Track& out, const std::function<void()>& onReady) {
    out.path = path;
    ReadyGate gate{onReady};
    std::wstring err;
    std::wstring ext = LowerExt(path);
    bool done = false;
    if (ext == L"ogg" || ext == L"oga") done = DecodeVorbis(path, out).empty();  // не вышло — пробуем Windows (вдруг Opus)

    if (!done) {
        HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE))) {
            err = DecodeMF(path, out, gate);
            MFShutdown();
        } else {
            err = L"не запустился декодер Windows (Media Foundation)";
        }
        if (SUCCEEDED(co)) CoUninitialize();
    }
    if (!err.empty() && !gate.fired) return err;
    out.Finish();
    gate.Fire();  // короткий файл — готов только теперь
    return L"";
}
