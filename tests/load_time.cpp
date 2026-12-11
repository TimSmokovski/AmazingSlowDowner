// Сколько уходит на переход между песнями: от выбора до первого звука, и сколько дочитывается фоном.
//   load_time.exe <file> [<file2> ...]
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <objbase.h>
#include <chrono>
#include <cstdio>
#include <future>
#include <memory>
#include <thread>

#include "../src/decode.h"
#include "../src/engine.h"

using Clock = std::chrono::steady_clock;
static double Ms(Clock::time_point a) { return std::chrono::duration<double, std::milli>(Clock::now() - a).count(); }

int wmain(int argc, wchar_t** argv) {
    if (argc < 2) return 1;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    Engine eng;
    eng.SetVolume(0);
    for (int i = 1; i < argc; ++i) {
        auto t0 = Clock::now();
        auto tr = std::make_shared<Track>();
        std::promise<void> ready;
        bool fired = false;
        double full = 0;
        std::wstring derr;
        std::thread dec([&] {
            derr = DecodeFile(argv[i], *tr, [&] { fired = true; ready.set_value(); });
            full = Ms(t0);
            if (!fired) ready.set_value();
        });
        ready.get_future().wait();
        double first = Ms(t0);
        std::wstring err;
        auto t = Clock::now();
        bool ok = eng.SetTrack(tr, err, true);
        if (ok) eng.Play(0, err);
        double start = Ms(t);
        dec.join();
        wprintf(L"%ls\n  to sound: decode %.0f ms + SetTrack/Play %.0f ms | full read %.0f ms | %.2f s (header %.2f s) %ls%ls\n",
                argv[i], first, start, full, tr->seconds(), tr->estimateSec, derr.c_str(), err.c_str());
        Sleep(300);
    }
    eng.Shutdown();
    return 0;
}
