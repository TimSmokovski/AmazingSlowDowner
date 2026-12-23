// Метроном без звуковой карты: интервалы между щелчками, акценты, уровень, смена темпа на ходу.
#include <cmath>
#include <cstdio>
#include <vector>
#include "../src/metronome.h"

static std::vector<float> Run(Metronome& m, double sec) {
    std::vector<float> all;
    std::vector<float> b(2 * 960);
    for (int i = 0; i < int(sec * 50); ++i) {
        m.RenderBlock(b.data(), 960);
        for (int k = 0; k < 960; ++k) all.push_back(b[2 * k]);
    }
    return all;
}

struct Click { int at; float peak; };
static std::vector<Click> Clicks(const std::vector<float>& x) {
    std::vector<Click> c;
    int quiet = 1 << 20;
    for (int i = 0; i < (int)x.size(); ++i) {
        float a = std::fabs(x[i]);
        if (a > 1e-5f) {
            if (quiet > 2000) c.push_back({i, 0});
            quiet = 0;
            if (a > c.back().peak) c.back().peak = a;
        } else ++quiet;
    }
    return c;
}

int main() {
    int bad = 0;
    const int cases[][2] = {{20, 4}, {60, 4}, {97, 3}, {120, 4}, {133, 6}, {240, 2}, {300, 1}};
    for (auto& k : cases) {
        Metronome m;
        m.SetVolume(1);
        m.SetBpm(k[0]);
        m.SetBeats(k[1]);
        auto c = Clicks(Run(m, 60));
        double want = 60.0 * Metronome::kRate / k[0], worst = 0;
        int accents = 0;
        float peak = 0;
        for (size_t i = 0; i < c.size(); ++i) {
            worst = std::max(worst, std::fabs(c[i].at - c[0].at - i * want));  // накопленный уход
            bool loud = c[i].peak > 0.65f, need = k[1] > 1 && i % k[1] == 0;
            accents += loud;
            if (loud != need) ++bad;
            peak = std::max(peak, c[i].peak);
        }
        bool ok = std::abs((int)c.size() - k[0]) <= 1 && worst <= 2 && peak < 1.0f && c[0].at < 5;
        if (!ok) ++bad;
        printf("%3d BPM, %d beats: %zu clicks/min, drift %.1f samples, accents %d, peak %.2f %s\n", k[0], k[1],
               c.size(), worst, accents, peak, ok ? "OK" : "BAD");
    }
    const char* names[] = {"Beep", "Click", "Wood", "Bell", "Drums"};
    for (int s = 0; s < Metronome::kSounds; ++s) {
        for (int bpm : {120, 300}) {  // 300 — звук не должен обрываться следующим щелчком
            Metronome m;
            m.SetVolume(1);
            m.SetSound(s);
            m.SetBpm(bpm);
            auto x = Run(m, 20);
            int gap = 60 * Metronome::kRate / bpm;
            float peak[2] = {0, 0}, edge = 0;
            double rms[2] = {0, 0};
            for (int c = 0; c < 2; ++c)
                for (int i = c * gap; i < (c + 1) * gap; ++i) {
                    peak[c] = std::max(peak[c], std::fabs(x[i]));
                    if (i < c * gap + 2400) rms[c] += x[i] * x[i] / 2400;
                }
            for (int c = 1; c < 8; ++c) edge = std::max(edge, std::fabs(x[c * gap] - x[c * gap - 1]));
            bool ok = peak[0] < 1 && peak[1] > 0.2 && edge < 0.01;
            if (!ok) ++bad;
            printf("%-6s %3d: peak %.2f / %.2f, rms %.3f / %.3f, step at next click %.4f %s\n", names[s], bpm,
                   peak[0], peak[1], std::sqrt(rms[0]), std::sqrt(rms[1]), edge, ok ? "OK" : "BAD");
        }
    }
    Metronome m;
    m.SetVolume(1);
    m.SetBpm(60);
    m.SetBeats(4);
    auto a = Run(m, 2.5);
    m.SetBpm(120);
    auto b = Run(m, 2);
    a.insert(a.end(), b.begin(), b.end());
    auto c = Clicks(a);
    printf("60->120 at 2.5 s:");
    for (auto& k : c) printf(" %.3f", k.at / double(Metronome::kRate));
    printf("\n%s\n", bad ? "FAIL" : "ALL OK");
    return bad != 0;
}
