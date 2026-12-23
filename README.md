# Amazing Slow Downer by TimSM

Плеер для разбора песен на слух. Он замедляет и ускоряет музыку, не меняя высоту, меняет тональность, не меняя скорость, и зацикливает нужный кусок.

**Скачать:** [последняя версия](https://github.com/TimSmokovski/AmazingSlowDowner/releases/latest), файл `AmazingSlowDowner.exe`.
Установка не нужна: программа запускается из любой папки. Когда выходит новая версия, она сама предлагает обновиться.

При первом запуске Windows может показать окно «Система Windows защитила ваш компьютер». Нажмите «Подробнее», затем «Выполнить в любом случае». Окно появляется, потому что у программы нет платной цифровой подписи.

## Возможности

- Скорость от 20 до 200% без смены тона.
- Тональность ±12 полутонов с точностью до цента.
- Три движка замедления:
  - Type IV — Rubber Band R3;
  - Type III — Signalsmith Stretch;
  - Type II — Rubber Band R2.
- Участок Start/End с петлёй.
- 10 пресетов на каждую песню, у каждого свой комментарий.
- Mix L/R, караоке (KA), моно/стерео, 7-полосный эквалайзер.
- Метроном, отдельный от песни: 20–300 BPM, Tap, размер такта, пять звуков, своя громкость (M — включить, T — настучать темп). Убрать из окна: Options → Show Metronome.
- Светлая и тёмная тема.
- Форматы: mp3, wav, flac, m4a/aac, wma, ogg/opus и другие.
- Список горячих клавиш: Help → Keyboard Shortcuts.

## Требования

64-битная Windows 10 (1703 и новее) или Windows 11.

## Сборка

Нужны Visual Studio Build Tools (MSVC, C++17). Если они стоят не в `C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools`, поправьте путь в `build.bat`. После этого запустите `build.bat`. Получится один `AmazingSlowDowner.exe` без зависимостей.

Новая версия выпускается так:

1. Поднять номер в `src/version.h`.
2. Собрать программу.
3. Выложить выпуск с тегом `vX.Y.Z` и файлом `AmazingSlowDowner.exe`.

## Лицензия

GPL v2 или новее: так требует Rubber Band Library (см. `LICENSE`). Сторонние библиотеки в `third_party/` распространяются под своими лицензиями:

| Библиотека | Лицензия |
|---|---|
| Rubber Band Library | GPL v2 |
| Signalsmith Stretch и Signalsmith Linear | MIT |
| miniaudio | public domain / MIT-0 |
| stb_vorbis | public domain |
