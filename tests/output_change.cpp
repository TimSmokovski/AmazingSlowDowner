// Смена вывода звука во время игры. Чужой поток (как Windows) сообщает о смене, а окно в это время закрывает
// и открывает устройство. Обработчик обязан возвращаться сразу: раньше он ждал закрываемое устройство вечно.
//   output_change.exe <file>
#define NOMINMAX
#include <windows.h>
#include <objbase.h>
#include <atomic>
#include <cstdio>
#include <memory>
#include <thread>

#include "../src/decode.h"
#include "../src/engine.h"

int wmain(int argc, wchar_t** argv) {
    if (argc < 2) return 1;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    auto tr = std::make_shared<Track>();
    std::wstring err = DecodeFile(argv[1], *tr);
    static Engine e;
    e.SetVolume(0);
    if (!e.SetTrack(tr, err, true) || !e.Play(1.0, err)) return wprintf(L"FAIL start: %ls\n", err.c_str()), 1;
    static std::atomic<unsigned long long> entered{0}, uiBeat{GetTickCount64()};
    static std::atomic<int> calls{0}, stage{0};
    std::thread([] {  // сторож: завис обработчик или окно — провал
        for (;; Sleep(50)) {
            unsigned long long in = entered.load(), now = GetTickCount64();
            if ((in && now - in > 3000) || now - uiBeat.load() > 4000) {
                printf("FAIL hang: %s, after %d notifications\n", in && now - in > 3000 ? "notification handler" : "window",
                       calls.load());
                fflush(stdout);
                TerminateProcess(GetCurrentProcess(), 1);
            }
        }
    }).detach();
    std::thread windows([] {
        while (!stage.load()) {
            entered = GetTickCount64();
            e.ChangeOutputForTest();
            entered = 0;
            ++calls;
            Sleep(7);
        }
    });
    unsigned long long start = GetTickCount64(), slow = 0;
    int opens = 0;
    while (GetTickCount64() - start < 12000) {
        unsigned long long t = GetTickCount64();
        uiBeat = t;
        e.CheckDevice();
        if (++opens % 5 == 0) {
            e.DropDeviceForTest();
            e.Play(1.0, err);
        }
        unsigned long long d = GetTickCount64() - t;
        if (d > slow) slow = d;
        Sleep(20);
    }
    stage = 1;
    windows.join();
    uiBeat = GetTickCount64();
    e.Play(1.0, err);
    double a = e.PositionSec();
    for (int i = 0; i < 30; ++i) { uiBeat = GetTickCount64(); e.CheckDevice(); Sleep(30); }
    double b = e.PositionSec();
    e.Shutdown();
    bool ok = b - a > 0.6;
    printf("%d notifications, %d window steps, longest step %llu ms, plays after: +%.2f s\n%s\n", calls.load(), opens, slow,
           b - a, ok ? "OK" : "FAIL");
    return ok ? 0 : 1;
}
