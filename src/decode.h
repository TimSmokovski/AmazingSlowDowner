// Чтение звукового файла целиком в память: стерео, float, раздельные каналы.
#pragma once
#include <string>
#include <vector>

struct Track {
    std::wstring path;
    int sampleRate = 44100;
    std::vector<float> L, R;  // моно-файл попадает в оба канала
    size_t frames() const { return L.size(); }
    double seconds() const { return sampleRate ? double(L.size()) / sampleRate : 0.0; }
};

// Пустая строка — успех, иначе причина по-русски.
std::wstring DecodeFile(const std::wstring& path, Track& out);
