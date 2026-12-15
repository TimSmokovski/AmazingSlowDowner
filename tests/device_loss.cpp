// Пропажа звукового устройства во время игры: движок должен сам переподключиться и играть дальше.
//   device_loss.exe <file>
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <objbase.h>
#include <cstdio>
#include <memory>

#include "../src/decode.h"
#include "../src/engine.h"

static void Tick(Engine& e, int ms) {  // как таймер окна: раз в 30 мс
    for (int t = 0; t < ms; t += 30) {
        e.CheckDevice();
        Sleep(30);
    }
}

int wmain(int argc, wchar_t** argv) {
    if (argc < 2) return 1;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    auto tr = std::make_shared<Track>();
    std::wstring err = DecodeFile(argv[1], *tr);
    Engine e;
    e.SetVolume(0);
    if (!e.SetTrack(tr, err, true) || !e.Play(1.0, err)) {
        wprintf(L"FAIL start: %ls\n", err.c_str());
        return 1;
    }
    Tick(e, 1000);
    double a = e.PositionSec();
    e.DropDeviceForTest();
    Sleep(1000);  // устройство молчит, окно ничего не знает
    double b = e.PositionSec();
    Tick(e, 2500);  // окно проверяет устройство
    double c = e.PositionSec();
    Tick(e, 1000);
    double d = e.PositionSec();
    wprintf(L"playing %.2f s -> dropped, after 1 s silence %.2f s -> after recovery %.2f s -> +1 s %.2f s, playing=%d\n",
            a, b, c, d, int(e.IsPlaying()));
    bool ok = b - a < 0.2 && c > b + 0.5 && d - c > 0.8 && d - c < 1.2 && e.IsPlaying();
    // пауза + пропажа: после переподключения Play должен играть, а не нажиматься вхолостую
    e.Pause();
    e.DropDeviceForTest();
    Sleep(200);
    double p0 = e.PositionSec();
    bool played = e.Play(p0, err);
    Tick(e, 1000);
    double p1 = e.PositionSec();
    wprintf(L"paused at %.2f, dropped, Play -> %.2f s after 1 s (%ls)\n", p0, p1, err.c_str());
    ok = ok && played && p1 - p0 > 0.8;
    e.Shutdown();
    wprintf(ok ? L"OK\n" : L"FAIL\n");
    return ok ? 0 : 1;
}
