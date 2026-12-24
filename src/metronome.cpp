#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "metronome.h"

#include <windows.h>

#include "output_watch.h"
#include "audio_out.h"

#include <algorithm>
#include <atomic>
#include <cmath>

struct Metronome::Impl {
    ma_device device{};
    bool on = false, open = false;
    std::atomic<bool> lost{false}, closing{false}, reset{true};
    std::atomic<unsigned long long> lastCallback{0};
    unsigned long long lastTry = 0;
    unsigned outputSeen = 0;  // OutputWatch::Changes() на момент открытия

    std::atomic<int> bpm{120}, beats{4}, sound{kBeep};
    std::atomic<float> volume{0.5f};

    // состояние звукового потока
    double phase = 1.0;  // доля удара: дошла до 1 — щелчок
    int beat = 0;        // какая доля прозвучит следующей
    int age = 1 << 30;   // сколько сэмплов назад начался щелчок
    bool accent = false;
    int kind = kBeep;
    unsigned seed = 1;
    double lastNoise = 0;

    // Самый длинный звук — 0.2 с: столько между щелчками при темпе 300
    static const int kLength = kRate / 5;

    static double Tone(double freq, double t) { return std::sin(2 * 3.14159265358979 * freq * t); }
    double Hiss() {  // шум без низов: разность соседних случайных чисел
        seed = seed * 1664525u + 1013904223u;
        double x = double(seed >> 8) / 8388608.0 - 1.0, y = (x - lastNoise) * 0.5;
        lastNoise = x;
        return y;
    }

    // Звуки считаем сами, без файлов. Первая доля выше и громче остальных.
    double Voice(double t) {
        const double up = accent ? 1.0 : 0.66;
        switch (kind) {
            case kClick:  // сухой щелчок, как у механического
                return up * (0.6 * Tone(accent ? 3200 : 2300, t) + 0.5 * Hiss()) * std::exp(-t / 0.003);
            case kWood: {  // деревянная коробочка
                double f = accent ? 1100 : 820;
                return up * (0.7 * Tone(f, t) * std::exp(-t / 0.018) + 0.3 * Tone(f * 2.57, t) * std::exp(-t / 0.006));
            }
            case kBell: {  // коровий колокольчик: два негармоничных тона
                double f = accent ? 800 : 587;
                return up * (0.45 * Tone(f, t) + 0.45 * Tone(f * 1.48, t)) *
                       (0.5 * std::exp(-t / 0.012) + 0.5 * std::exp(-t / 0.05));
            }
            case kDrums:  // бочка на первую долю, хэт на остальные
                if (accent) {
                    // частота падает со 190 до 55 Гц; фаза — интеграл частоты
                    double turns = 55 * t + 135 * 0.025 * (1 - std::exp(-t / 0.025));
                    return 0.95 * std::sin(2 * 3.14159265358979 * turns) * std::exp(-t / 0.055);
                }
                return 0.7 * Hiss() * std::exp(-t / 0.018);
            default:
                return (accent ? 0.9 : 0.6) * Tone(accent ? 1760 : 1175, t) * std::exp(-t / 0.009);
        }
    }

    void Render(float* out, int n) {
        if (reset.exchange(false)) {
            phase = 1.0;
            beat = 0;
        }
        const double step = bpm.load() / (60.0 * kRate);
        const int count = std::max(1, beats.load());
        const float vol = volume.load();
        for (int i = 0; i < n; ++i) {
            if (phase >= 1.0) {
                phase -= 1.0;
                if (beat >= count) beat = 0;
                accent = count > 1 && beat == 0;
                kind = sound.load();
                age = 0;
                ++beat;
            }
            phase += step;
            float s = 0;
            if (age < kLength) {
                double t = double(age) / kRate;
                double in = std::min(1.0, t / 0.0005);                          // вход 0.5 мс — без треска
                double tail = std::min(1.0, double(kLength - age) / (kRate / 100));  // и конец плавно
                s = float(Voice(t) * in * tail) * vol;
                ++age;
            }
            out[2 * i] = out[2 * i + 1] = s;
        }
    }

    static void Callback(ma_device* dev, void* out, const void*, ma_uint32 frames) {
        Impl* self = static_cast<Impl*>(dev->pUserData);
        self->lastCallback = GetTickCount64();
        self->Render(static_cast<float*>(out), int(frames));
    }

    static void Notify(const ma_device_notification* n) {
        Impl* self = static_cast<Impl*>(n->pDevice->pUserData);
        if (n->type == ma_device_notification_type_stopped && !self->closing.load()) self->lost = true;
    }

    bool Open() {
        ma_device_config cfg = ma_device_config_init(ma_device_type_playback);
        cfg.playback.format = ma_format_f32;
        cfg.playback.channels = 2;
        cfg.sampleRate = kRate;
        cfg.performanceProfile = ma_performance_profile_conservative;
        cfg.periodSizeInMilliseconds = 20;
        cfg.dataCallback = &Impl::Callback;
        cfg.notificationCallback = &Impl::Notify;
        cfg.pUserData = this;
        // за сменой вывода следит OutputWatch, устройство переоткрывает окно; miniaudio сама это делать не должна
        cfg.wasapi.noAutoStreamRouting = MA_TRUE;
        cfg.wasapi.usage = ma_wasapi_usage_pro_audio;  // звуковой приоритет Windows: не ждать очереди за другими программами
        outputSeen = OutputWatch::Changes();
        lost = false;
        lastCallback = GetTickCount64();
        if (ma_device_init(nullptr, &cfg, &device) != MA_SUCCESS) return false;
        if (ma_device_start(&device) != MA_SUCCESS) {
            ma_device_uninit(&device);
            return false;
        }
        return open = true;
    }

    void Close() {
        if (!open) return;
        closing = true;
        ma_device_uninit(&device);
        closing = false;
        open = false;
    }

    bool Alive() {
        return open && !lost.load() && OutputWatch::Changes() == outputSeen && ma_device_get_state(&device) == ma_device_state_started &&
               GetTickCount64() - lastCallback.load() < 1500;
    }
};

Metronome::Metronome() : p_(new Impl) {}
Metronome::~Metronome() {
    Stop();
    delete p_;
}

bool Metronome::Start(std::wstring& err) {
    if (p_->on) return true;
    p_->reset = true;
    if (!p_->Open()) {
        err = L"Нет устройства вывода звука — подключите наушники или колонки";
        return false;
    }
    return p_->on = true;
}

void Metronome::Stop() {
    p_->on = false;
    p_->Close();
}

bool Metronome::IsOn() const { return p_->on; }
void Metronome::SetBpm(int bpm) { p_->bpm = std::clamp(bpm, int(kMinBpm), int(kMaxBpm)); }
void Metronome::SetBeats(int beats) { p_->beats = std::clamp(beats, 1, 16); }
void Metronome::SetVolume(float gain) { p_->volume = std::clamp(gain, 0.0f, 1.0f); }
void Metronome::SetSound(int sound) { p_->sound = std::clamp(sound, 0, int(kSounds) - 1); }
void Metronome::Reset() { p_->reset = true; }

void Metronome::RenderBlock(float* interleavedStereo, int frames) {
    if (frames > 0) p_->Render(interleavedStereo, frames);
}

void Metronome::Check() {
    if (!p_->on || p_->Alive()) return;
    unsigned long long now = GetTickCount64();  // устройства может не быть совсем — пробуем раз в секунду
    if (now - p_->lastTry < 1000) return;
    p_->lastTry = now;
    p_->Close();
    p_->Open();
}
