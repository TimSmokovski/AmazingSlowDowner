// Обновления через выпуски (releases) на GitHub: узнать последнюю версию, скачать exe, подменить себя.
// Сайт не нужен: GitHub отдаёт описание выпуска по адресу api.github.com/repos/<ASD_REPO>/releases/latest,
// а сам файл — по ссылке из этого описания. Для проверки на своём стенде адрес можно подменить
// переменной окружения ASD_UPDATE_API.
#pragma once
#include <functional>
#include <string>

namespace upd {

struct Release {
    std::wstring tag;            // «v1.0.1»
    std::wstring page;           // страница выпуска на GitHub
    std::wstring notes;          // «что нового» — текст выпуска
    std::wstring url;            // ссылка на AmazingSlowDowner.exe; пусто — файла в выпуске нет
    unsigned long long size = 0;
    std::string sha256;          // контрольная сумма от GitHub, если он её дал
};

// (скачано, всего — 0 если неизвестно); вернуть false — прервать
using Progress = std::function<bool(unsigned long long, unsigned long long)>;

const wchar_t* CurrentVersion();
// >0 — a новее b. Понимает «v1.2.3», «1.2», хвосты вроде «-beta» отбрасывает.
int CompareVersions(const std::wstring& a, const std::wstring& b);

// Описание последнего выпуска. Пустая строка — успех, иначе текст ошибки.
std::wstring FetchLatest(Release& out);
// Куда класть скачанное: рядом с программой, «<имя>.new.exe».
std::wstring NewExePath();
// Скачать exe выпуска в path и проверить: размер, «MZ», контрольная сумма.
std::wstring Download(const Release& r, const std::wstring& path, const Progress& progress);
// Поставить скачанный файл на место работающего exe и запустить его с теми же файлами.
// Работающий exe Windows переименовать даёт, перезаписать — нет; старая копия удалится при запуске новой.
std::wstring InstallAndRestart(const std::wstring& newExe, const std::wstring& extraArgs);
// Новая копия после перезапуска: дождаться выхода старой и убрать её.
void FinishUpdate(unsigned long pid);
// Удалить остатки прошлых обновлений (.old*.exe, .new.exe) рядом с программой.
void CleanupOld();

}  // namespace upd
