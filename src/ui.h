// Свои элементы окна (кнопка, флажок, выпадающий выбор, ползунок, поле со стрелками)
// и светлая/тёмная тема. Стандартные элементы Windows в тёмной теме не перекрашиваются,
// а полосы прокрутки вместо ползунков почти не видны — поэтому рисуем сами.
#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

struct Theme {
    bool dark;
    COLORREF bg, text, dim, line;                // фон окна, текст, приглушённый текст, рамки
    COLORREF face, faceHot, facePress;           // кнопки
    COLORREF field, fieldText;                   // поля ввода и список
    COLORREF groove, accent, accentHot, onAccent;  // ползунки и флажки
    COLORREF selBg, selText;                     // выделение в списке
    COLORREF menuBg, menuHot;                    // строка меню (рисуем сами только в тёмной)
};

namespace ui {

extern const wchar_t kButton[];  // кнопка; со стилем kBtnCheck — флажок, kBtnDrop — выпадающий выбор
extern const wchar_t kSlider[];  // ползунок
extern const wchar_t kSpin[];    // число со стрелками вверх/вниз, можно набрать с клавиатуры

// стили (младшие биты стиля окна)
const DWORD kBtnSymbol = 0x1, kBtnCheck = 0x2, kBtnDrop = 0x4;
const DWORD kSlVert = 0x1, kSlArrows = 0x2, kSlCenter = 0x4, kSlNoFill = 0x8;
const DWORD kSpDigits3 = 0x1;  // поле со стрелками: до трёх цифр (обычно две)
const DWORD kSlDetent = 0x10;  // при перетаскивании «прилипает» к середине (0 дБ эквалайзера)

// сообщения элементам
const UINT kSetValue = WM_USER + 1;  // wp = значение
const UINT kGetValue = WM_USER + 2;
const UINT kSetRange = WM_USER + 3;  // wp = минимум, lp = максимум (ползунок)

// ползунок шлёт родителю WM_HSCROLL, LOWORD(wp) = код, lp = окно ползунка
const int kDec = 0, kInc = 1, kPageDec = 2, kPageInc = 3, kTrack = 5, kEnd = 8, kReset = 100;
// поле со стрелками шлёт WM_COMMAND, HIWORD(wp) = код
const int kSpinDec = 20, kSpinInc = 21, kSpinTyped = 22;

void Init(HINSTANCE inst, int dpi, HFONT font, HFONT symbolFont);
int S(int v);  // точки при 96 dpi -> пиксели
const Theme& Colors();
bool SystemDark();                 // в Windows выбран тёмный режим приложений
void SetDark(HWND top, bool dark);  // цвета, заголовок окна, меню
void ThemeChild(HWND child);        // полосы прокрутки стандартного элемента под тему
bool MenuBarMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, LRESULT* result);  // тёмная строка меню

HBRUSH Brush(COLORREF c);
void Box(HDC dc, const RECT& r, int radius, COLORREF fill, COLORREF border);

// Рисование без мерцания: всё в память, потом одним куском на экран.
template <class F>
void Buffered(HWND h, F&& paint) {
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(h, &ps);
    RECT rc;
    GetClientRect(h, &rc);
    if (rc.right > 0 && rc.bottom > 0) {
        HDC mem = CreateCompatibleDC(hdc);
        HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
        HGDIOBJ old = SelectObject(mem, bmp);
        paint(mem, rc);
        BitBlt(hdc, ps.rcPaint.left, ps.rcPaint.top, ps.rcPaint.right - ps.rcPaint.left,
               ps.rcPaint.bottom - ps.rcPaint.top, mem, ps.rcPaint.left, ps.rcPaint.top, SRCCOPY);
        SelectObject(mem, old);
        DeleteObject(bmp);
        DeleteDC(mem);
    }
    EndPaint(h, &ps);
}

}  // namespace ui
