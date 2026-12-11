// Чтение звукового файла в память: стерео, float, раздельные каналы.
// Трек начинает играть, как только раскодированы первые секунды, — остальное дописывается фоном.
// Поэтому звук лежит блоками: уже записанные блоки никуда не переезжают, и звуковой поток
// читает их, пока декодер дописывает следующие.
#pragma once
#include <atomic>
#include <functional>
#include <memory>
#include <string>

struct Track {
    static const size_t kBlock = size_t(1) << 16;  // кадров в блоке
    static const size_t kMaxBlocks = 8192;         // ~3.4 часа при 44.1 кГц

    std::wstring path;
    int sampleRate = 44100;
    double estimateSec = 0.0;  // длительность по заголовку файла — пока не дочитали

    Track();
    // готовые кадры (растёт, пока идёт чтение)
    size_t frames() const { return ready_.load(std::memory_order_acquire); }
    bool complete() const { return complete_.load(std::memory_order_acquire); }
    // длина трека: точная, когда дочитан; до того — по заголовку
    double seconds() const;
    double lengthFrames() const { return seconds() * sampleRate; }

    float L(size_t i) const { return blocks_[0][i / kBlock][i % kBlock]; }
    float R(size_t i) const { return blocks_[1][i / kBlock][i % kBlock]; }
    // кусок [pos, pos+n) одним указателем, если он целиком в одном готовом блоке, иначе nullptr
    const float* Span(int ch, size_t pos, size_t n) const;

    // для декодера
    bool Append(const float* interleaved, size_t n, int channels);  // false — места больше нет
    void Finish() { complete_.store(true, std::memory_order_release); }
    std::atomic<bool> cancel{false};  // трек больше не нужен — декодер бросает работу

private:
    std::unique_ptr<std::unique_ptr<float[]>[]> blocks_[2];
    std::atomic<size_t> ready_{0};
    std::atomic<bool> complete_{false};
};

// Пустая строка — успех, иначе причина по-русски. onReady вызывается один раз (из потока декодера),
// когда трек можно начинать играть; дальше DecodeFile дочитывает файл до конца и возвращается.
std::wstring DecodeFile(const std::wstring& path, Track& out, const std::function<void()>& onReady = nullptr);
