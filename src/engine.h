// Звуковой движок: замедление/ускорение без смены тона, сдвиг тональности, петля,
// микс каналов, моно/стерео, эквалайзер, караоке. Вывод — miniaudio (WASAPI).
#pragma once
#include <memory>
#include <string>
#include "decode.h"

class Engine {
public:
    // Типы замедления, как в оригинале: IV — лучший.
    enum Type {
        kTypeIV = 0,   // Rubber Band R3 (Finer)
        kTypeIII = 1,  // Signalsmith Stretch
        kTypeII = 2,   // Rubber Band R2 (Faster), лёгкий
        kOff = 3,      // без обработки
    };
    static const int kEqBands = 7;
    static const double kEqFreqs[kEqBands];

    Engine();
    ~Engine();

    // Останавливает звук, ставит новый трек и открывает устройство вывода под его частоту.
    // withDevice=false — без звуковой карты: звук забирают через RenderBlock (файл, проверка).
    bool SetTrack(std::shared_ptr<Track> track, std::wstring& err, bool withDevice = true);
    void RenderBlock(float* interleavedStereo, int frames);

    bool Play(double fromSec, std::wstring& err);  // начать с позиции
    void Pause();                                  // позиция сохраняется
    void Stop();                                   // стоп и на начало участка
    void Seek(double sec);                         // во время игры — с плавным переходом

    bool IsPlaying() const;
    double PositionSec() const;  // то, что сейчас слышно
    double DurationSec() const;

    void SetRegion(double startSec, double endSec);  // участок Start..End
    void SetLoop(bool on);
    void SetSpeed(double rate);        // 0.2 .. 2.0
    void SetPitch(double semitones);   // полутоны с дробной частью (центы)
    void SetVolume(float gain);        // 0 .. 1
    void SetType(int type);            // Type
    void SetMix(double mix);           // -1 только левый .. 0 стерео .. +1 только правый
    void SetStereo(bool on);           // выкл — моно
    void SetEqEnabled(bool on);
    void SetEqGain(int band, double db);
    void SetKaraoke(bool on);          // убрать то, что в центре (обычно голос)

    bool TakeEnded();  // доиграл до конца участка без петли (сбрасывается при чтении)
    void Shutdown();

    // Звуковое устройство пропало или замолчало (выдернули наушники, Windows сменила вывод)?
    // Тогда переоткрыть на текущем устройстве и, если играло, продолжить с того же места.
    // Звать регулярно из окна. Возвращает false, пока устройства нет совсем.
    bool CheckDevice();
    void ChangeOutputForTest();  // только для проверки: сообщить miniaudio о смене вывода (зовётся из чужого потока)
    void DropDeviceForTest();  // только для проверки: «выдернуть» устройство

private:
    struct Impl;
    Impl* p_;
};
