// Метроном: отдельный от песни, со своим звуковым устройством. Щёлкает и без открытой песни,
// переключение треков, пауза, скорость и эквалайзер на него не влияют.
#pragma once
#include <string>

class Metronome {
public:
    enum Sound { kBeep = 0, kClick, kWood, kBell, kDrums, kSounds };
    static const int kMinBpm = 20, kMaxBpm = 300, kRate = 48000;

    Metronome();
    ~Metronome();

    bool Start(std::wstring& err);  // с первой доли
    void Stop();                    // устройство закрывается
    bool IsOn() const;

    void SetBpm(int bpm);        // щелчков в минуту; на ходу — без сбоя доли
    void SetBeats(int beats);    // долей в такте, первая выше; 1 — без акцента
    void SetSound(int sound);    // Sound; слышно со следующего щелчка
    void SetVolume(float gain);  // 0 .. 1

    void Check();  // наушники переткнули — переоткрыть устройство; звать из таймера окна
    void RenderBlock(float* interleavedStereo, int frames);  // звук без карты — для проверки
    void Reset();                                            // следующий щелчок — первая доля, сразу

private:
    struct Impl;
    Impl* p_;
};
