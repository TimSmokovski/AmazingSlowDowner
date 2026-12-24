#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "engine.h"

#include "output_watch.h"
#define MINIAUDIO_IMPLEMENTATION
#include "audio_out.h"

#include "rubberband/RubberBandStretcher.h"
#include "signalsmith-stretch.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>
#include <vector>

using RubberBand::RubberBandStretcher;
using Stretch = signalsmith::stretch::SignalsmithStretch<float>;

const double Engine::kEqFreqs[Engine::kEqBands] = {60, 150, 400, 1000, 2400, 6000, 15000};

namespace {

enum Command { kNone = 0, kStart = 1, kSeek = 2 };
const int kFade = 256;  // ~6 мс: плавный вход и переходы без щелчков

struct Biquad {
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    float z1[2] = {0, 0}, z2[2] = {0, 0};

    void Peaking(double freq, double q, double db, double sr) {
        if (freq >= 0.45 * sr || std::fabs(db) < 0.01) {
            b0 = 1; b1 = b2 = a1 = a2 = 0;
            return;
        }
        double a = std::pow(10.0, db / 40), w = 2 * 3.14159265358979 * freq / sr;
        double alpha = std::sin(w) / (2 * q), c = std::cos(w), a0 = 1 + alpha / a;
        b0 = float((1 + alpha * a) / a0);
        b1 = float(-2 * c / a0);
        b2 = float((1 - alpha * a) / a0);
        a1 = float(-2 * c / a0);
        a2 = float((1 - alpha / a) / a0);
    }
    float Run(int ch, float x) {
        float y = b0 * x + z1[ch];
        z1[ch] = b1 * x - a1 * y + z2[ch];
        z2[ch] = b2 * x - a2 * y;
        return y;
    }
};

}  // namespace

struct Engine::Impl {
    ma_device device{};
    bool deviceOk = false;
    std::atomic<bool> lost{false}, closing{false};
    std::atomic<unsigned long long> lastCallback{0};
    bool reopen = false;               // устройство потеряно, а новое пока не открылось
    unsigned long long lastTry = 0;
    unsigned outputSeen = 0;           // OutputWatch::Changes() на момент открытия
    int deviceRate = 0;
    bool offline = false;
    std::mutex swap;  // смена трека при открытом устройстве
    std::shared_ptr<Track> track;

    std::unique_ptr<RubberBandStretcher> rb[2];  // [0] — тип IV (R3), [1] — тип II (R2)
    double rbRatio[2] = {-1, -1}, rbScale[2] = {-1, -1};
    Stretch ss;                                  // тип III

    // команды и параметры из окна (читает звуковой поток)
    std::atomic<int> command{kNone};
    std::atomic<long long> commandPos{0};
    std::atomic<bool> playing{false}, ended{false};
    std::atomic<double> heard{0.0};  // слышимая позиция, в сэмплах
    std::atomic<double> speed{1.0}, pitch{0.0};
    std::atomic<float> volume{1.0f};
    std::atomic<int> type{kTypeIV};
    std::atomic<double> regionStart{0.0}, regionEnd{0.0};
    std::atomic<bool> loop{false};
    std::atomic<float> mix{0.0f};
    std::atomic<bool> stereo{true}, eqOn{false}, karaoke{false};
    std::atomic<float> eqGain[kEqBands];
    std::atomic<int> eqVersion{0};

    // состояние звукового потока
    int active = kTypeIV;
    long long readPos = 0;
    double carry = 0.0, ssPitch = 1e9;
    int discard = 0, fadeIn = 0, eqSeen = -1;
    Biquad eq[kEqBands];
    std::vector<float> inL, inR, outL, outR, fadeL, fadeR, trashL, trashR, zeros;

    Impl() {
        for (auto& g : eqGain) g = 0.0f;
    }

    static void Callback(ma_device* dev, void* out, const void*, ma_uint32 frames) {
        Impl* self = static_cast<Impl*>(dev->pUserData);
        self->lastCallback = GetTickCount64();
        self->Render(static_cast<float*>(out), int(frames));
    }

    // Устройство остановилось не по нашей воле — его выдернули или Windows его закрыла
    static void Notify(const ma_device_notification* n) {
        Impl* self = static_cast<Impl*>(n->pDevice->pUserData);
        if (n->type == ma_device_notification_type_stopped && !self->closing.load()) self->lost = true;
    }

    // Устройство живо? Открыто, запущено и звук действительно забирает (раз в 20 мс).
    bool DeviceAlive() const {
        if (!deviceOk) return true;  // закрыто — значит, просто ещё не нужно
        if (lost.load() || OutputWatch::Changes() != outputSeen) return false;
        if (ma_device_get_state(const_cast<ma_device*>(&device)) != ma_device_state_started) return false;
        return GetTickCount64() - lastCallback.load() < 1500;
    }

    static int RbIndex(int t) { return t == kTypeIV ? 0 : (t == kTypeII ? 1 : -1); }

    // Вход [pos, pos+n); за краями трека — тишина. Караоке, моно и микс каналов делаются здесь,
    // ДО замедлителя: замедлитель обрабатывает каналы совместно и слегка подмешивает один в другой,
    // и после него «только левый канал» уже не выделить. А разность каналов для караоке точна только на исходнике.
    void Input(long long pos, int n, float*& l, float*& r) {
        const Track& t = *track;
        long long total = (long long)t.frames();  // сколько уже раскодировано; дальше — тишина
        bool ka = karaoke.load(), st = stereo.load();
        float mx = mix.load(), a = std::fabs(mx);
        bool matrix = ka || !st || a > 0.001f;
        if (!matrix && pos >= 0 && pos + n <= total) {
            const float* sl = t.Span(0, size_t(pos), size_t(n));
            const float* sr = t.Span(1, size_t(pos), size_t(n));
            if (sl && sr) {  // кусок целиком в одном блоке — без копирования
                l = const_cast<float*>(sl);
                r = const_cast<float*>(sr);
                return;
            }
        }
        if ((int)inL.size() < n) {
            inL.resize(n);
            inR.resize(n);
        }
        for (int i = 0; i < n; ++i) {
            long long k = pos + i;
            bool in = k >= 0 && k < total;
            float lv = in ? t.L(size_t(k)) : 0.0f, rv = in ? t.R(size_t(k)) : 0.0f;
            if (ka) {  // центр (обычно голос) гасится разностью каналов
                float d = lv - rv;
                lv = d;
                rv = st ? -d : d;
            }
            if (!st) lv = rv = 0.5f * (lv + rv);
            if (a > 0.001f) {  // микс: к краю — один канал в оба уха
                float src = mx < 0 ? lv : rv;
                lv = lv * (1 - a) + src * a;
                rv = rv * (1 - a) + src * a;
            }
            inL[i] = lv;
            inR[i] = rv;
        }
        l = inL.data();
        r = inR.data();
    }

    void ApplyRb(int i) {
        double ratio = 1.0 / speed.load(), scale = std::pow(2.0, pitch.load() / 12.0);
        if (ratio != rbRatio[i]) {
            rb[i]->setTimeRatio(ratio);
            rbRatio[i] = ratio;
        }
        if (scale != rbScale[i]) {
            rb[i]->setPitchScale(scale);
            rbScale[i] = scale;
        }
    }

    void ApplySsPitch() {
        double p = pitch.load();
        if (p != ssPitch) {
            ss.setTransposeSemitones(float(p), 8000.0f / float(track->sampleRate));
            ssPitch = p;
        }
    }

    // Старт с позиции: первый слышимый сэмпл — ровно с неё.
    void StartAt(int t, long long pos) {
        carry = 0.0;
        fadeIn = kFade;
        int i = RbIndex(t);
        if (i >= 0) {
            RubberBandStretcher& r = *rb[i];
            r.reset();
            rbRatio[i] = rbScale[i] = -1;
            ApplyRb(i);
            size_t pad = r.getPreferredStartPad();
            while (pad > 0) {
                size_t k = std::min(pad, zeros.size());
                const float* z[2] = {zeros.data(), zeros.data()};
                r.process(z, k, false);
                pad -= k;
            }
            discard = int(r.getStartDelay());
            readPos = pos;
        } else if (t == kTypeIII) {
            ssPitch = 1e9;
            ApplySsPitch();
            int len = ss.outputSeekLength(float(speed.load()));
            float *l, *r;
            Input(pos, len, l, r);
            float* ins[2] = {l, r};
            ss.outputSeek(ins, len);
            readPos = pos + len;
        } else {
            readPos = pos;
        }
        heard = double(pos);
    }

    // n кадров выбранным типом в раздельные каналы L/R.
    void RenderType(int t, float* L, float* R, int n) {
        if (n <= 0) return;
        double rate = speed.load();
        int i = RbIndex(t);
        if (i >= 0) {
            RubberBandStretcher& r = *rb[i];
            ApplyRb(i);
            int need = n + discard, guard = 0;
            while (r.available() < need && guard++ < 1024) {
                size_t req = r.getSamplesRequired();
                if (req == 0) req = 256;
                req = std::min<size_t>(req, 16384);
                float *l, *rr;
                Input(readPos, int(req), l, rr);
                const float* in[2] = {l, rr};
                r.process(in, req, false);
                readPos += (long long)req;
            }
            while (discard > 0) {
                int av = r.available();
                if (av <= 0) break;
                int k = std::min({discard, av, int(trashL.size())});
                float* tr[2] = {trashL.data(), trashR.data()};
                r.retrieve(tr, size_t(k));
                discard -= k;
            }
            float* o[2] = {L, R};
            int got = r.available() > 0 ? int(r.retrieve(o, size_t(n))) : 0;
            for (int k = got; k < n; ++k) L[k] = R[k] = 0.0f;
            heard = heard.load() + n * rate;
        } else if (t == kTypeIII) {
            ApplySsPitch();
            carry += n * rate;
            int m = int(carry);
            carry -= m;
            float *l, *r;
            Input(readPos, m, l, r);
            float* ins[2] = {l, r};
            float* outs[2] = {L, R};
            ss.process(ins, m, outs, n);
            readPos += m;
            heard = double(readPos) - (ss.inputLatency() + rate * ss.outputLatency());
        } else {
            float *l, *r;
            Input(readPos, n, l, r);
            std::copy(l, l + n, L);
            std::copy(r, r + n, R);
            readPos += n;
            heard = double(readPos);
        }
    }

    // Переход на позицию (и, может быть, другой тип) с перекрёстным затуханием.
    void CrossJump(int t, long long pos, int offset, int count) {
        int f = std::min(kFade, count);
        RenderType(active, fadeL.data(), fadeR.data(), f);  // старое продолжает звучать
        active = t;
        StartAt(active, pos);
        fadeIn = 0;
        RenderType(active, outL.data() + offset, outR.data() + offset, count);
        for (int k = 0; k < f; ++k) {
            float w = (k + 0.5f) / f;
            outL[offset + k] = outL[offset + k] * w + fadeL[k] * (1 - w);
            outR[offset + k] = outR[offset + k] * w + fadeR[k] * (1 - w);
        }
    }

    void Render(float* out, int n) {
        // окно в этот миг меняет трек (устройство при этом не закрывается) — отдаём тишину
        std::unique_lock<std::mutex> guard(swap, std::try_to_lock);
        if (!guard.owns_lock() || !track) {
            std::fill(out, out + 2 * n, 0.0f);
            return;
        }
        if ((int)outL.size() < n) {
            outL.resize(n);
            outR.resize(n);
        }
        int t = type.load();
        long long jump = -1;
        int cmd = command.exchange(kNone);
        if (cmd == kStart) {
            active = t;
            StartAt(active, commandPos.load());
        } else if (cmd == kSeek) {
            jump = commandPos.load();
        }
        if (!playing.load()) {
            std::fill(out, out + 2 * n, 0.0f);
            return;
        }
        int target = active;
        if (t != active) {  // сменили тип на ходу — продолжаем с того же места
            target = t;
            if (jump < 0) jump = (long long)heard.load();
        }

        if (jump >= 0) {
            CrossJump(target, jump, 0, n);
        } else {
            double rate = active == kOff ? 1.0 : speed.load();
            double h = heard.load(), end = regionEnd.load();
            if (track->complete()) end = std::min(end, double(track->frames()));  // заголовок мог ошибиться в длине
            int k = n;
            if (h + n * rate >= end) k = std::clamp(int((end - h) / rate), 0, n);
            RenderType(active, outL.data(), outR.data(), k);
            if (k < n) {  // дошли до конца участка
                if (loop.load()) {
                    CrossJump(active, (long long)regionStart.load(), k, n - k);
                } else {
                    int f = std::min(k, 128);
                    for (int j = 0; j < f; ++j) {
                        float w = float(f - j) / f;
                        outL[k - f + j] *= w;
                        outR[k - f + j] *= w;
                    }
                    std::fill(outL.begin() + k, outL.begin() + n, 0.0f);
                    std::fill(outR.begin() + k, outR.begin() + n, 0.0f);
                    playing = false;
                    ended = true;
                    heard = regionStart.load();
                }
            }
        }
        PostProcess(out, n);
    }

    // Эквалайзер, громкость, плавный вход (каналы смешиваются раньше — в Input).
    void PostProcess(float* out, int n) {
        bool eqon = eqOn.load();
        float vol = volume.load();
        if (eqon) {
            int v = eqVersion.load();
            if (v != eqSeen) {
                for (int b = 0; b < kEqBands; ++b)
                    eq[b].Peaking(kEqFreqs[b], 1.0, eqGain[b].load(), track->sampleRate);
                eqSeen = v;
            }
        }
        for (int i = 0; i < n; ++i) {
            float l = outL[i], r = outR[i];
            if (eqon) {
                for (auto& f : eq) {
                    l = f.Run(0, l);
                    r = f.Run(1, r);
                }
            }
            float g = vol;
            if (fadeIn > 0) {
                g *= float(kFade - fadeIn) / kFade;
                --fadeIn;
            }
            out[2 * i] = l * g;
            out[2 * i + 1] = r * g;
        }
    }

    bool OpenDevice(std::wstring& err) {
        if (deviceOk || offline) return true;
        if (!track) {
            err = L"файл не открыт";
            return false;
        }
        ma_device_config cfg = ma_device_config_init(ma_device_type_playback);
        cfg.playback.format = ma_format_f32;
        cfg.playback.channels = 2;
        cfg.sampleRate = ma_uint32(track->sampleRate);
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
        if (ma_device_init(nullptr, &cfg, &device) != MA_SUCCESS) {
            err = L"Нет устройства вывода звука — подключите наушники или колонки";
            return false;
        }
        if (ma_device_start(&device) != MA_SUCCESS) {
            ma_device_uninit(&device);
            err = L"Устройство вывода звука не запускается";
            return false;
        }
        deviceOk = true;
        deviceRate = track->sampleRate;
        return true;
    }

    void CloseDevice() {
        if (deviceOk) {
            closing = true;  // своя остановка — не «потеря»
            ma_device_uninit(&device);
            closing = false;
            deviceOk = false;
            deviceRate = 0;
        }
        lost = false;
    }

    // Пропавшее устройство — закрыть и открыть заново (на том, что сейчас выбрано в Windows).
    bool Revive(std::wstring& err) {
        if (deviceOk && DeviceAlive()) return true;
        CloseDevice();
        reopen = !OpenDevice(err);  // не вышло — CheckDevice будет пробовать дальше
        return !reopen;
    }
};

Engine::Engine() : p_(new Impl) {}
Engine::~Engine() {
    Shutdown();
    delete p_;
}

bool Engine::SetTrack(std::shared_ptr<Track> track, std::wstring& err, bool withDevice) {
    // Устройство держим открытым, если частота та же: переоткрытие стоило ~0.1 с на каждый переход.
    if (!withDevice || !track || p_->deviceRate != track->sampleRate || !p_->DeviceAlive()) p_->CloseDevice();
    {
    std::lock_guard<std::mutex> guard(p_->swap);
    p_->offline = !withDevice;
    p_->playing = false;
    p_->ended = false;
    p_->command = kNone;
    p_->heard = 0.0;
    p_->track = std::move(track);
    if (!p_->track) return false;

    int sr = p_->track->sampleRate;
    auto opts = RubberBandStretcher::OptionProcessRealTime | RubberBandStretcher::OptionChannelsTogether |
                RubberBandStretcher::OptionPitchHighConsistency;
    p_->rb[0] = std::make_unique<RubberBandStretcher>(size_t(sr), 2, opts | RubberBandStretcher::OptionEngineFiner);
    // R2 без сброса фаз на «ударах»: иначе на ровных нотах детектор срабатывает ложно и громкость проваливается
    // (проверено на тоне: Crisp — до 23 провалов, Smooth — ни одного). Ударные лучше на типе IV.
    // И каналы раздельно: «вместе» R2 смешивает их (правый слышен в левом на полной громкости).
    auto r2 = RubberBandStretcher::OptionProcessRealTime | RubberBandStretcher::OptionPitchHighConsistency |
              RubberBandStretcher::OptionEngineFaster | RubberBandStretcher::OptionTransientsSmooth;
    p_->rb[1] = std::make_unique<RubberBandStretcher>(size_t(sr), 2, r2);
    p_->rbRatio[0] = p_->rbRatio[1] = p_->rbScale[0] = p_->rbScale[1] = -1;
    p_->ss.presetDefault(2, float(sr), true);
    p_->ssPitch = 1e9;

    p_->regionStart = 0.0;
    p_->regionEnd = p_->track->lengthFrames();
    p_->inL.assign(size_t(sr) * 2, 0.0f);
    p_->inR.assign(size_t(sr) * 2, 0.0f);
    p_->outL.assign(16384, 0.0f);
    p_->outR.assign(16384, 0.0f);
    p_->fadeL.assign(kFade, 0.0f);
    p_->fadeR.assign(kFade, 0.0f);
    p_->trashL.assign(8192, 0.0f);
    p_->trashR.assign(8192, 0.0f);
    p_->zeros.assign(8192, 0.0f);
    p_->eqSeen = -1;
    p_->active = p_->type.load();
    }
    return p_->OpenDevice(err);  // уже открыто — ничего не делает
}

void Engine::RenderBlock(float* interleavedStereo, int frames) {
    if (frames > 0) p_->Render(interleavedStereo, frames);
}

bool Engine::Play(double fromSec, std::wstring& err) {
    if (!p_->track) {
        err = L"файл не открыт";
        return false;
    }
    if (!p_->Revive(err)) return false;  // наушники выдергивали — переоткрыть, а не играть в пустоту
    double total = p_->track->lengthFrames();
    double pos = std::clamp(fromSec * p_->track->sampleRate, 0.0, std::max(0.0, total - 1));
    p_->ended = false;
    p_->commandPos = (long long)pos;
    p_->heard = pos;
    p_->command = kStart;
    p_->playing = true;
    return true;
}

void Engine::Pause() { p_->playing = false; }

void Engine::Stop() {
    p_->playing = false;
    p_->heard = p_->regionStart.load();
}

void Engine::Seek(double sec) {
    if (!p_->track) return;
    double total = p_->track->lengthFrames();
    double pos = std::clamp(sec * p_->track->sampleRate, 0.0, std::max(0.0, total - 1));
    if (p_->playing.load()) {
        p_->commandPos = (long long)pos;
        p_->command = kSeek;
    }
    p_->heard = pos;
}

bool Engine::IsPlaying() const { return p_->playing.load(); }

double Engine::PositionSec() const {
    if (!p_->track) return 0.0;
    return std::max(0.0, p_->heard.load()) / p_->track->sampleRate;
}

double Engine::DurationSec() const { return p_->track ? p_->track->seconds() : 0.0; }

void Engine::SetRegion(double startSec, double endSec) {
    if (!p_->track) return;
    double sr = p_->track->sampleRate, total = p_->track->lengthFrames();
    double s = std::clamp(startSec * sr, 0.0, total), e = std::clamp(endSec * sr, s + 1, total);
    p_->regionStart = s;
    p_->regionEnd = e;
}

void Engine::SetLoop(bool on) { p_->loop = on; }
void Engine::SetSpeed(double rate) { p_->speed = std::clamp(rate, 0.2, 2.0); }
void Engine::SetPitch(double semitones) { p_->pitch = std::clamp(semitones, -24.0, 24.0); }
void Engine::SetVolume(float gain) { p_->volume = std::clamp(gain, 0.0f, 1.0f); }
void Engine::SetType(int type) { p_->type = std::clamp(type, 0, 3); }
void Engine::SetMix(double mix) { p_->mix = float(std::clamp(mix, -1.0, 1.0)); }
void Engine::SetStereo(bool on) { p_->stereo = on; }
void Engine::SetEqEnabled(bool on) { p_->eqOn = on; }
void Engine::SetKaraoke(bool on) { p_->karaoke = on; }

void Engine::SetEqGain(int band, double db) {
    if (band < 0 || band >= kEqBands) return;
    p_->eqGain[band] = float(std::clamp(db, -12.0, 12.0));
    p_->eqVersion.fetch_add(1);
}

bool Engine::TakeEnded() { return p_->ended.exchange(false); }

bool Engine::CheckDevice() {
    Impl& p = *p_;
    if (p.offline || !p.track) return true;
    if (!p.reopen && p.DeviceAlive()) return true;
    unsigned long long now = GetTickCount64();  // устройства может не быть совсем — пробуем раз в секунду
    if (p.reopen && now - p.lastTry < 1000) return false;
    p.lastTry = now;
    bool was = p.playing.load();
    double at = p.heard.load();  // пока устройство молчало, позиция стояла — продолжим отсюда
    std::wstring err;
    if (!p.Revive(err)) return false;
    if (was) {
        p.commandPos = (long long)at;
        p.command = kStart;
        p.playing = true;
    }
    return true;
}

void Engine::DropDeviceForTest() {
    if (p_->deviceOk) ma_device_stop(&p_->device);  // как будто Windows закрыла поток
}

void Engine::ChangeOutputForTest() {
    if (!p_->device.wasapi.notificationClient.lpVtbl) return;
    auto* c = reinterpret_cast<ma_IMMNotificationClient*>(&p_->device.wasapi.notificationClient);
    static_cast<ma_IMMNotificationClientVtbl*>(c->lpVtbl)->OnDefaultDeviceChanged(c, ma_eRender, ma_eConsole, L"test");
}

void Engine::Shutdown() {
    p_->playing = false;
    p_->CloseDevice();
}
