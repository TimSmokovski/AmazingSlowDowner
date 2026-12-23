#include "ui.h"

#include <windowsx.h>
#include <dwmapi.h>
#include <uxtheme.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cwchar>
#include <map>
#include <string>

#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "uxtheme.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "msimg32.lib")  // GradientFill

namespace ui {

void FaceBox(HDC dc, const RECT& r, int radius, COLORREF face, COLORREF border);
COLORREF FaceEdge();

const wchar_t kButton[] = L"TsmButton";
const wchar_t kSlider[] = L"TsmSlider";
const wchar_t kSpin[] = L"TsmSpin";

namespace {

const Theme kLight = {
    false,
    RGB(240, 240, 240), RGB(0, 0, 0), RGB(100, 100, 100), RGB(172, 172, 172),
    RGB(238, 238, 238), RGB(229, 241, 251), RGB(204, 228, 247),  // кнопки серее, как в оригинале
    RGB(255, 255, 255), RGB(0, 0, 0),
    RGB(200, 200, 200), RGB(0, 103, 192), RGB(30, 130, 225), RGB(255, 255, 255),
    RGB(218, 218, 218), RGB(0, 0, 0),  // выбранный трек: серая подсветка, не синяя
    RGB(240, 240, 240), RGB(204, 228, 247),
};
const Theme kDark = {
    true,
    RGB(32, 32, 32), RGB(235, 235, 235), RGB(155, 155, 155), RGB(92, 92, 92),
    RGB(52, 52, 52), RGB(66, 66, 66), RGB(82, 82, 82),
    RGB(22, 22, 22), RGB(235, 235, 235),
    RGB(80, 80, 80), RGB(96, 170, 255), RGB(140, 195, 255), RGB(16, 16, 16),
    RGB(64, 64, 64), RGB(255, 255, 255),
    RGB(32, 32, 32), RGB(64, 64, 64),
};

HINSTANCE g_inst;
int g_dpi = 96;
HFONT g_font, g_symbol;
Theme g_t = kLight;
std::map<COLORREF, HBRUSH> g_brushes;

const UINT_PTR kRepeat = 1;
const int kRepeatFirst = 400, kRepeatNext = 60;

template <class T>
T* Data(HWND h) {
    return reinterpret_cast<T*>(GetWindowLongPtrW(h, GWLP_USERDATA));
}
DWORD Style(HWND h) { return DWORD(GetWindowLongPtrW(h, GWL_STYLE)); }
void Redraw(HWND h) { InvalidateRect(h, nullptr, FALSE); }
void TrackLeave(HWND h) {
    TRACKMOUSEEVENT e{sizeof e, TME_LEAVE, h, 0};
    TrackMouseEvent(&e);
}
void Command(HWND h, int code) {
    SendMessageW(GetParent(h), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(h), code), LPARAM(h));
}
void Scroll(HWND h, int code) { SendMessageW(GetParent(h), WM_HSCROLL, MAKEWPARAM(code, 0), LPARAM(h)); }

// Треугольник-стрелка: dir 0 влево, 1 вправо, 2 вверх, 3 вниз; a — полувысота.
void Tri(HDC dc, int cx, int cy, int a, int dir, COLORREF c) {
    POINT p[3];
    switch (dir) {
        case 0: p[0] = {cx - a / 2, cy}; p[1] = {cx + a / 2, cy - a}; p[2] = {cx + a / 2, cy + a}; break;
        case 1: p[0] = {cx + a / 2, cy}; p[1] = {cx - a / 2, cy - a}; p[2] = {cx - a / 2, cy + a}; break;
        case 2: p[0] = {cx, cy - a / 2}; p[1] = {cx - a, cy + a / 2}; p[2] = {cx + a, cy + a / 2}; break;
        default: p[0] = {cx, cy + a / 2}; p[1] = {cx - a, cy - a / 2}; p[2] = {cx + a, cy - a / 2}; break;
    }
    HGDIOBJ op = SelectObject(dc, GetStockObject(DC_PEN)), ob = SelectObject(dc, GetStockObject(DC_BRUSH));
    SetDCPenColor(dc, c);
    SetDCBrushColor(dc, c);
    Polygon(dc, p, 3);
    SelectObject(dc, op);
    SelectObject(dc, ob);
}

// ---------- кнопка / флажок / выпадающий выбор ----------

struct Btn {
    bool hot = false, down = false;
    int value = 0;
};

void PaintButton(HWND h, HDC dc, const RECT& rc, const Btn& d) {
    const Theme& t = g_t;
    DWORD st = Style(h);
    bool en = IsWindowEnabled(h) != FALSE;
    FillRect(dc, &rc, Brush(t.bg));
    wchar_t text[128];
    GetWindowTextW(h, text, 128);
    SetBkMode(dc, TRANSPARENT);
    HGDIOBJ oldFont = SelectObject(dc, (st & kBtnSymbol) ? g_symbol : g_font);

    if (st & kBtnCheck) {
        int b = S(16), top = (rc.bottom - b) / 2;
        RECT box{0, top, b, top + b};
        bool on = d.value != 0;
        COLORREF border = on || d.hot ? t.accent : t.dim;
        Box(dc, box, S(4), on ? t.accent : t.field, border);
        if (on) {
            HPEN pen = CreatePen(PS_SOLID, std::max(2, S(2)), t.onAccent);
            HGDIOBJ op = SelectObject(dc, pen);
            POINT p[3] = {{box.left + S(4), box.top + S(8)}, {box.left + S(7), box.top + S(11)},
                          {box.left + S(12), box.top + S(5)}};
            Polyline(dc, p, 3);
            SelectObject(dc, op);
            DeleteObject(pen);
        }
        RECT tr = rc;
        tr.left = b + S(6);
        SetTextColor(dc, en ? t.text : t.dim);
        DrawTextW(dc, text, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    } else {
        bool pressed = d.down && d.hot;
        COLORREF fill = !en ? t.bg : pressed ? t.facePress : d.hot ? t.faceHot : t.face;
        if (en) FaceBox(dc, rc, S(5), fill, d.hot ? t.accent : FaceEdge());
        else Box(dc, rc, S(5), fill, t.line);
        SetTextColor(dc, en ? t.text : t.dim);
        if (st & kBtnDrop) {
            RECT tr = rc;
            tr.left += S(8);
            tr.right -= S(22);
            DrawTextW(dc, text, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
            Tri(dc, rc.right - S(13), rc.bottom / 2 + S(1), S(4), 3, en ? t.text : t.dim);
        } else {
            RECT tr = rc;
            if (pressed) OffsetRect(&tr, 0, 1);
            DrawTextW(dc, text, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        }
    }
    SelectObject(dc, oldFont);
}

LRESULT CALLBACK ButtonProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    Btn* d = Data<Btn>(h);
    switch (m) {
        case WM_NCCREATE:
            SetWindowLongPtrW(h, GWLP_USERDATA, LONG_PTR(new Btn));
            break;
        case WM_NCDESTROY:
            delete d;
            SetWindowLongPtrW(h, GWLP_USERDATA, 0);
            break;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT:
            Buffered(h, [&](HDC dc, const RECT& rc) { PaintButton(h, dc, rc, *d); });
            return 0;
        case WM_SETTEXT:
        case WM_ENABLE: {
            LRESULT r = DefWindowProcW(h, m, wp, lp);
            Redraw(h);
            return r;
        }
        case WM_MOUSEMOVE: {
            RECT rc;
            GetClientRect(h, &rc);
            POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            bool in = PtInRect(&rc, p) != FALSE;
            if (in != d->hot) {
                d->hot = in;
                Redraw(h);
            }
            if (in && !d->down) TrackLeave(h);
            return 0;
        }
        case WM_MOUSELEAVE:
            if (!d->down && d->hot) {
                d->hot = false;
                Redraw(h);
            }
            return 0;
        case WM_LBUTTONDOWN:
            SetFocus(GetParent(h));
            d->down = true;
            d->hot = true;
            SetCapture(h);
            Redraw(h);
            return 0;
        case WM_LBUTTONUP:
            if (d->down) {
                d->down = false;
                ReleaseCapture();
                bool fire = d->hot;
                RECT rc;
                GetClientRect(h, &rc);
                POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
                d->hot = PtInRect(&rc, p) != FALSE;
                Redraw(h);
                if (fire) {
                    if (Style(h) & kBtnCheck) d->value = !d->value;
                    Command(h, BN_CLICKED);
                }
            }
            return 0;
        case WM_CAPTURECHANGED:
            if (d->down) {
                d->down = false;
                Redraw(h);
            }
            return 0;
        case kSetValue:
            if (d->value != int(wp)) {
                d->value = int(wp);
                Redraw(h);
            }
            return 0;
        case kGetValue:
            return d->value;
    }
    return DefWindowProcW(h, m, wp, lp);
}

// ---------- ползунок ----------

enum Part { kNone = 0, kArrowDec, kArrowInc, kTrackDec, kTrackInc, kThumb };

struct Sl {
    int min = 0, max = 100, pos = 0;
    int hot = kNone, press = kNone;
    bool drag = false;
    int dragOff = 0, wheel = 0;
};

struct Geo {
    bool vert;
    int len, across, arrow, thumbLen, thumbAcross, a0, a1;
};

Geo GetGeo(HWND h) {
    RECT rc;
    GetClientRect(h, &rc);
    DWORD st = Style(h);
    Geo g;
    g.vert = (st & kSlVert) != 0;
    g.len = g.vert ? rc.bottom : rc.right;
    g.across = g.vert ? rc.right : rc.bottom;
    g.arrow = (st & kSlArrows) ? g.across : 0;
    // бегунок — прямоугольная «кнопка», как в оригинале: поперёк длинный, вдоль узкий
    g.thumbLen = g.vert ? S(10) : S(17);
    g.thumbAcross = std::min(g.across - S(2), S(21));
    g.a0 = g.arrow + g.thumbLen / 2 + 1;
    g.a1 = g.len - g.arrow - g.thumbLen / 2 - 1;
    return g;
}

int ToCoord(const Geo& g, const Sl& d, int pos) {
    if (d.max <= d.min) return g.a0;
    return g.a0 + int(std::llround(double(pos - d.min) * (g.a1 - g.a0) / (d.max - d.min)));
}

int ToPos(const Geo& g, const Sl& d, int c) {
    if (g.a1 <= g.a0) return d.min;
    double v = d.min + double(c - g.a0) * (d.max - d.min) / (g.a1 - g.a0);
    return std::clamp(int(std::llround(v)), d.min, d.max);
}

int Along(const Geo& g, int x, int y) { return g.vert ? g.len - 1 - y : x; }  // от «меньшего» края

int HitPart(const Geo& g, const Sl& d, int x, int y) {
    int p = Along(g, x, y);
    if (g.arrow) {
        if (p < g.arrow) return kArrowDec;
        if (p >= g.len - g.arrow) return kArrowInc;
    }
    int c = ToCoord(g, d, d.pos);
    if (std::abs(p - c) <= g.thumbLen / 2 + S(2)) return kThumb;
    return p < c ? kTrackDec : kTrackInc;
}

void PaintSlider(HWND h, HDC dc, const RECT& rc, const Sl& d) {
    const Theme& t = g_t;
    Geo g = GetGeo(h);
    bool en = IsWindowEnabled(h) != FALSE;
    FillRect(dc, &rc, Brush(t.bg));
    // прямоугольник по оси: a..b вдоль, c0..c1 поперёк
    auto R = [&](int a, int b, int c0, int c1) {
        return g.vert ? RECT{c0, g.len - b, c1, g.len - a} : RECT{a, c0, b, c1};
    };
    // Вид как у оригинала (снимок Тима): тонкая серая дорожка без цветной заливки,
    // по краям стрелки, бегунок — серая прямоугольная кнопка.
    int mid = g.across / 2, th = std::max(2, S(2)), c0 = mid - th / 2;
    RECT groove = R(g.a0 - g.thumbLen / 2, g.a1 + g.thumbLen / 2, c0, c0 + th);
    FillRect(dc, &groove, Brush(en ? t.line : t.groove));
    if (Style(h) & kSlDetent) {  // метка нуля по обе стороны дорожки
        int z = ToCoord(g, d, d.min + (d.max - d.min) / 2);
        RECT tick = R(z, z + std::max(1, S(1)), mid - S(6), mid + S(6) + 1);
        FillRect(dc, &tick, Brush(t.dim));
    }

    int c = ToCoord(g, d, d.pos);
    if (g.arrow) {
        int ac = g.arrow / 2;
        COLORREF dec = en && (d.hot == kArrowDec || d.press == kArrowDec) ? t.text : t.dim;
        COLORREF inc = en && (d.hot == kArrowInc || d.press == kArrowInc) ? t.text : t.dim;
        if (g.vert) {
            Tri(dc, mid, g.len - ac, S(4), 3, dec);
            Tri(dc, mid, ac, S(4), 2, inc);
        } else {
            Tri(dc, ac, mid, S(4), 0, dec);
            Tri(dc, g.len - ac, mid, S(4), 1, inc);
        }
    }
    bool hot = d.hot == kThumb, down = d.drag;
    COLORREF fill = !en ? t.bg : down ? t.facePress : hot ? t.faceHot : t.face;
    int ta = mid - g.thumbAcross / 2, tl = c - g.thumbLen / 2;
    RECT thumb = R(tl, tl + g.thumbLen, ta, ta + g.thumbAcross);
    if (en) FaceBox(dc, thumb, S(3), fill, hot || down ? t.accent : FaceEdge());
    else Box(dc, thumb, S(3), fill, t.line);
}

void StepSlider(HWND h, int part) {
    switch (part) {
        case kArrowDec: Scroll(h, kDec); break;
        case kArrowInc: Scroll(h, kInc); break;
        case kTrackDec: Scroll(h, kPageDec); break;
        case kTrackInc: Scroll(h, kPageInc); break;
    }
}

void EndPress(HWND h, Sl* d, bool notify) {
    KillTimer(h, kRepeat);
    bool was = d->press != kNone;
    d->press = kNone;
    d->drag = false;
    if (GetCapture() == h) ReleaseCapture();
    Redraw(h);
    if (was && notify) Scroll(h, kEnd);
}

LRESULT CALLBACK SliderProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    Sl* d = Data<Sl>(h);
    switch (m) {
        case WM_NCCREATE:
            SetWindowLongPtrW(h, GWLP_USERDATA, LONG_PTR(new Sl));
            break;
        case WM_NCDESTROY:
            delete d;
            SetWindowLongPtrW(h, GWLP_USERDATA, 0);
            break;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT:
            Buffered(h, [&](HDC dc, const RECT& rc) { PaintSlider(h, dc, rc, *d); });
            return 0;
        case WM_ENABLE:
            Redraw(h);
            return 0;
        case WM_LBUTTONDOWN: {
            SetFocus(GetParent(h));
            if (wp & MK_CONTROL) {  // Ctrl + щелчок — сброс, как в оригинале
                Scroll(h, kReset);
                return 0;
            }
            Geo g = GetGeo(h);
            int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
            d->press = HitPart(g, *d, x, y);
            SetCapture(h);
            if (d->press == kThumb) {
                d->drag = true;
                d->dragOff = Along(g, x, y) - ToCoord(g, *d, d->pos);
            } else {
                StepSlider(h, d->press);
                SetTimer(h, kRepeat, kRepeatFirst, nullptr);
            }
            Redraw(h);
            return 0;
        }
        case WM_TIMER:
            if (wp == kRepeat && d->press != kNone && !d->drag) {
                SetTimer(h, kRepeat, kRepeatNext, nullptr);
                if (d->press == kTrackDec || d->press == kTrackInc) {  // щелчок мимо: шагаем, пока не дойдём до мыши
                    Geo g = GetGeo(h);
                    POINT p;
                    GetCursorPos(&p);
                    ScreenToClient(h, &p);
                    int a = Along(g, p.x, p.y), c = ToCoord(g, *d, d->pos);
                    if ((d->press == kTrackDec && c <= a) || (d->press == kTrackInc && c >= a)) return 0;
                }
                StepSlider(h, d->press);
            }
            return 0;
        case WM_MOUSEMOVE: {
            Geo g = GetGeo(h);
            int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
            if (d->drag) {
                int a = Along(g, x, y) - d->dragOff;
                int pos = ToPos(g, *d, a);
                if (Style(h) & kSlDetent) {  // зацепка на середине: рядом с нулём бегунок встаёт ровно на 0
                    int mid = d->min + (d->max - d->min) / 2;
                    if (std::abs(a - ToCoord(g, *d, mid)) <= S(5)) pos = mid;
                }
                if (pos != d->pos) {
                    d->pos = pos;
                    Redraw(h);
                    Scroll(h, kTrack);
                }
                return 0;
            }
            if (d->press == kNone) {
                int part = HitPart(g, *d, x, y);
                if (part != d->hot) {
                    d->hot = part;
                    Redraw(h);
                }
                TrackLeave(h);
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            if (d->hot != kNone) {
                d->hot = kNone;
                Redraw(h);
            }
            return 0;
        case WM_LBUTTONUP:
            EndPress(h, d, true);
            return 0;
        case WM_CAPTURECHANGED:
            if (d->press != kNone && HWND(lp) != h) EndPress(h, d, true);
            return 0;
        case WM_MOUSEWHEEL:
            d->wheel += GET_WHEEL_DELTA_WPARAM(wp);
            while (d->wheel >= WHEEL_DELTA) {
                d->wheel -= WHEEL_DELTA;
                Scroll(h, kInc);
            }
            while (d->wheel <= -WHEEL_DELTA) {
                d->wheel += WHEEL_DELTA;
                Scroll(h, kDec);
            }
            return 0;
        case kSetValue: {
            int v = std::clamp(int(wp), d->min, d->max);
            if (v != d->pos) {
                d->pos = v;
                Redraw(h);
            }
            return 0;
        }
        case kGetValue:
            return d->pos;
        case kSetRange:
            d->min = int(wp);
            d->max = std::max(int(lp), d->min);
            d->pos = std::clamp(d->pos, d->min, d->max);
            Redraw(h);
            return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

// ---------- число со стрелками ----------

enum SpinPart { kSpNone = 0, kSpUp, kSpDown, kSpField };

struct Spin {
    int value = 0;
    std::wstring typed;
    bool focus = false;
    int hot = kSpNone, press = kSpNone, wheel = 0;
};

int SpinHit(HWND h, int x, int y) {
    RECT rc;
    GetClientRect(h, &rc);
    if (x >= rc.right - S(17)) return y < rc.bottom / 2 ? kSpUp : kSpDown;
    return kSpField;
}

void PaintSpin(HWND h, HDC dc, const RECT& rc, const Spin& d) {
    const Theme& t = g_t;
    bool en = IsWindowEnabled(h) != FALSE;
    FillRect(dc, &rc, Brush(t.bg));
    Box(dc, rc, S(4), en ? t.field : t.bg, d.focus ? t.accent : t.line);
    int aw = S(17), mid = rc.bottom / 2;
    RECT up{rc.right - aw, 1, rc.right - 1, mid}, down{rc.right - aw, mid, rc.right - 1, rc.bottom - 1};
    auto face = [&](int part) {
        return !en ? t.bg : d.press == part ? t.facePress : d.hot == part ? t.faceHot : t.face;
    };
    if (en) {
        FaceBox(dc, up, 0, face(kSpUp), face(kSpUp));
        FaceBox(dc, down, 0, face(kSpDown), face(kSpDown));
    } else {
        FillRect(dc, &up, Brush(face(kSpUp)));
        FillRect(dc, &down, Brush(face(kSpDown)));
    }
    RECT vline{rc.right - aw, 1, rc.right - aw + 1, rc.bottom - 1}, hline{rc.right - aw, mid, rc.right - 1, mid + 1};
    FillRect(dc, &vline, Brush(t.line));
    FillRect(dc, &hline, Brush(t.line));
    COLORREF ac = en ? t.text : t.dim;
    Tri(dc, rc.right - aw / 2 - 1, mid / 2 + 1, S(3), 2, ac);
    Tri(dc, rc.right - aw / 2 - 1, mid + mid / 2, S(3), 3, ac);

    wchar_t b[16];
    if (d.focus && !d.typed.empty()) wcsncpy_s(b, d.typed.c_str(), _TRUNCATE);
    else swprintf(b, 16, L"%d", d.value);
    RECT tr{0, 0, rc.right - aw, rc.bottom};
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, !en ? t.dim : d.focus ? t.accent : t.fieldText);
    HGDIOBJ of = SelectObject(dc, g_font);
    DrawTextW(dc, b, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, of);
}

void SpinCommit(HWND h, Spin* d) {
    if (d->typed.empty()) return;
    d->value = _wtoi(d->typed.c_str());
    d->typed.clear();
    Redraw(h);
    Command(h, kSpinTyped);
}

void SpinStep(HWND h, int part) { Command(h, part == kSpUp ? kSpinInc : kSpinDec); }

LRESULT CALLBACK SpinProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    Spin* d = Data<Spin>(h);
    switch (m) {
        case WM_NCCREATE:
            SetWindowLongPtrW(h, GWLP_USERDATA, LONG_PTR(new Spin));
            break;
        case WM_NCDESTROY:
            delete d;
            SetWindowLongPtrW(h, GWLP_USERDATA, 0);
            break;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT:
            Buffered(h, [&](HDC dc, const RECT& rc) { PaintSpin(h, dc, rc, *d); });
            return 0;
        case WM_ENABLE:
            Redraw(h);
            return 0;
        case WM_GETDLGCODE:
            return DLGC_WANTALLKEYS | DLGC_WANTCHARS;
        case WM_SETFOCUS:
            d->focus = true;
            d->typed.clear();
            Redraw(h);
            return 0;
        case WM_KILLFOCUS:
            d->focus = false;
            SpinCommit(h, d);
            Redraw(h);
            return 0;
        case WM_LBUTTONDOWN: {
            int part = SpinHit(h, GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
            if (part == kSpField) {
                SetFocus(h);
                return 0;
            }
            if (GetFocus() == h) SpinCommit(h, d);
            else SetFocus(GetParent(h));
            d->press = part;
            SetCapture(h);
            SpinStep(h, part);
            SetTimer(h, kRepeat, kRepeatFirst, nullptr);
            Redraw(h);
            return 0;
        }
        case WM_TIMER:
            if (wp == kRepeat && d->press != kSpNone) {
                SetTimer(h, kRepeat, kRepeatNext, nullptr);
                SpinStep(h, d->press);
            }
            return 0;
        case WM_LBUTTONUP:
        case WM_CAPTURECHANGED:
            if (d->press != kSpNone) {
                KillTimer(h, kRepeat);
                d->press = kSpNone;
                if (GetCapture() == h) ReleaseCapture();
                Redraw(h);
            }
            return 0;
        case WM_MOUSEMOVE: {
            int part = SpinHit(h, GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
            if (part != d->hot) {
                d->hot = part;
                Redraw(h);
            }
            TrackLeave(h);
            return 0;
        }
        case WM_MOUSELEAVE:
            if (d->hot != kSpNone) {
                d->hot = kSpNone;
                Redraw(h);
            }
            return 0;
        case WM_MOUSEWHEEL:
            if (GetFocus() == h) SpinCommit(h, d);
            d->wheel += GET_WHEEL_DELTA_WPARAM(wp);
            while (d->wheel >= WHEEL_DELTA) {
                d->wheel -= WHEEL_DELTA;
                SpinStep(h, kSpUp);
            }
            while (d->wheel <= -WHEEL_DELTA) {
                d->wheel += WHEEL_DELTA;
                SpinStep(h, kSpDown);
            }
            return 0;
        case WM_KEYDOWN:
            switch (wp) {
                case VK_UP: SpinCommit(h, d); SpinStep(h, kSpUp); return 0;
                case VK_DOWN: SpinCommit(h, d); SpinStep(h, kSpDown); return 0;
                case VK_RETURN: SetFocus(GetParent(h)); return 0;  // при потере фокуса число применится
                case VK_ESCAPE:
                    d->typed.clear();
                    SetFocus(GetParent(h));
                    return 0;
            }
            return 0;
        case WM_CHAR:
            if (wp >= L'0' && wp <= L'9') {
                size_t most = (GetWindowLongPtrW(h, GWL_STYLE) & kSpDigits3) ? 3 : 2;
                if (d->typed.size() >= most) d->typed.clear();
                d->typed += wchar_t(wp);
                Redraw(h);
            } else if (wp == 8 && !d->typed.empty()) {
                d->typed.pop_back();
                Redraw(h);
            }
            return 0;
        case kSetValue:
            if (d->value != int(wp)) {
                d->value = int(wp);
                Redraw(h);
            }
            return 0;
        case kGetValue:
            return d->value;
    }
    return DefWindowProcW(h, m, wp, lp);
}

// ---------- тёмная тема: недокументированные, но стабильные с Windows 10 1903 функции uxtheme ----------

HMODULE Ux() {
    static HMODULE m = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    return m;
}

bool DarkApi() {
    static int ok = -1;
    if (ok < 0) {
        using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
        auto f = reinterpret_cast<RtlGetVersionFn>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion"));
        OSVERSIONINFOW v{sizeof v};
        ok = (f && f(&v) == 0 && v.dwBuildNumber >= 18362 && Ux()) ? 1 : 0;
    }
    return ok == 1;
}

template <class F>
F UxFn(int ordinal) {
    return DarkApi() ? reinterpret_cast<F>(GetProcAddress(Ux(), MAKEINTRESOURCEA(ordinal))) : nullptr;
}

// строка меню: сообщения UAH (их же использует Notepad++ и др.)
const UINT WM_UAHDRAWMENU = 0x0091, WM_UAHDRAWMENUITEM = 0x0092;
struct UAHMENU {
    HMENU hmenu;
    HDC hdc;
    DWORD dwFlags;
};
union UAHMENUITEMMETRICS {
    struct {
        DWORD cx, cy;
    } rgsizeBar[2];
    struct {
        DWORD cx, cy;
    } rgsizePopup[4];
};
struct UAHMENUPOPUPMETRICS {
    DWORD rgcx[4];
    DWORD fUpdateMaxWidths : 2;
};
struct UAHMENUITEM {
    int iPosition;
    UAHMENUITEMMETRICS umim;
    UAHMENUPOPUPMETRICS umpm;
};
struct UAHDRAWMENUITEM {
    DRAWITEMSTRUCT dis;
    UAHMENU um;
    UAHMENUITEM umi;
};

void RegisterOwnClass(const wchar_t* name, WNDPROC proc) {
    WNDCLASSEXW wc{sizeof wc};
    wc.lpfnWndProc = proc;
    wc.hInstance = g_inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = name;
    RegisterClassExW(&wc);
}

}  // namespace

void Init(HINSTANCE inst, int dpi, HFONT font, HFONT symbolFont) {
    g_inst = inst;
    g_dpi = dpi;
    g_font = font;
    g_symbol = symbolFont;
    RegisterOwnClass(kButton, ButtonProc);
    RegisterOwnClass(kSlider, SliderProc);
    RegisterOwnClass(kSpin, SpinProc);
}

int S(int v) { return MulDiv(v, g_dpi, 96); }

const Theme& Colors() { return g_t; }

HBRUSH Brush(COLORREF c) {
    auto it = g_brushes.find(c);
    if (it != g_brushes.end()) return it->second;
    HBRUSH b = CreateSolidBrush(c);
    g_brushes[c] = b;
    return b;
}

void Box(HDC dc, const RECT& r, int radius, COLORREF fill, COLORREF border) {
    HGDIOBJ op = SelectObject(dc, GetStockObject(DC_PEN)), ob = SelectObject(dc, GetStockObject(DC_BRUSH));
    SetDCPenColor(dc, border);
    SetDCBrushColor(dc, fill);
    if (radius > 0) RoundRect(dc, r.left, r.top, r.right, r.bottom, radius, radius);
    else Rectangle(dc, r.left, r.top, r.right, r.bottom);
    SelectObject(dc, op);
    SelectObject(dc, ob);
}

namespace {
COLORREF Shade(COLORREF c, int d) {
    auto f = [d](int v) { return BYTE(std::clamp(v + d, 0, 255)); };
    return RGB(f(GetRValue(c)), f(GetGValue(c)), f(GetBValue(c)));
}
void Gradient(HDC dc, const RECT& r, COLORREF top, COLORREF bottom) {
    TRIVERTEX v[2] = {{r.left, r.top, COLOR16(GetRValue(top) << 8), COLOR16(GetGValue(top) << 8),
                       COLOR16(GetBValue(top) << 8), 0},
                      {r.right, r.bottom, COLOR16(GetRValue(bottom) << 8), COLOR16(GetGValue(bottom) << 8),
                       COLOR16(GetBValue(bottom) << 8), 0}};
    GRADIENT_RECT g{0, 1};
    GradientFill(dc, v, 2, &g, 1, GRADIENT_FILL_RECT_V);
}
}  // namespace

// Кнопка как в оригинале (Windows 7): верхняя половина светлая, нижняя заметно серее, тёмная рамка.
void FaceBox(HDC dc, const RECT& r, int radius, COLORREF face, COLORREF border) {
    bool dark = g_t.dark;
    int up = dark ? 10 : 12, lo = dark ? -6 : -14, bot = dark ? -14 : -30;
    HRGN clip = CreateRoundRectRgn(r.left, r.top, r.right + 1, r.bottom + 1, radius, radius);
    int saved = SaveDC(dc);
    SelectClipRgn(dc, clip);
    int mid = (r.top + r.bottom) / 2;
    Gradient(dc, RECT{r.left, r.top, r.right, mid}, Shade(face, up), Shade(face, up - 6));
    Gradient(dc, RECT{r.left, mid, r.right, r.bottom}, Shade(face, lo), Shade(face, bot));
    RestoreDC(dc, saved);
    DeleteObject(clip);
    HGDIOBJ op = SelectObject(dc, GetStockObject(DC_PEN)), ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
    SetDCPenColor(dc, border);
    if (radius > 0) RoundRect(dc, r.left, r.top, r.right, r.bottom, radius, radius);
    else Rectangle(dc, r.left, r.top, r.right, r.bottom);
    SelectObject(dc, op);
    SelectObject(dc, ob);
}

COLORREF FaceEdge() { return g_t.dark ? g_t.line : RGB(112, 112, 112); }

bool SystemDark() {
    DWORD v = 1, size = sizeof v;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &v, &size) != ERROR_SUCCESS)
        return false;
    return v == 0;
}

void SetDark(HWND top, bool dark) {
    g_t = dark ? kDark : kLight;
    using SetPreferredAppModeFn = int(WINAPI*)(int);
    using FlushMenuThemesFn = void(WINAPI*)();
    if (auto f = UxFn<SetPreferredAppModeFn>(135)) f(dark ? 2 : 3);  // ForceDark / ForceLight — всплывающие меню
    if (auto f = UxFn<FlushMenuThemesFn>(136)) f();
    BOOL v = dark;
    DwmSetWindowAttribute(top, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &v, sizeof v);
    SetWindowPos(top, nullptr, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    DrawMenuBar(top);
    RedrawWindow(top, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
}

void ThemeChild(HWND child) {
    using AllowDarkModeForWindowFn = bool(WINAPI*)(HWND, bool);
    if (auto f = UxFn<AllowDarkModeForWindowFn>(133)) f(child, g_t.dark);
    SetWindowTheme(child, g_t.dark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
    SendMessageW(child, WM_THEMECHANGED, 0, 0);
}

bool MenuBarMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, LRESULT* result) {
    if (!g_t.dark) return false;
    switch (msg) {
        case WM_UAHDRAWMENU: {
            auto* um = reinterpret_cast<UAHMENU*>(lp);
            MENUBARINFO mbi{sizeof mbi};
            GetMenuBarInfo(hwnd, OBJID_MENU, 0, &mbi);
            RECT wr;
            GetWindowRect(hwnd, &wr);
            RECT r = mbi.rcBar;
            OffsetRect(&r, -wr.left, -wr.top);
            FillRect(um->hdc, &r, Brush(g_t.menuBg));
            *result = TRUE;
            return true;
        }
        case WM_UAHDRAWMENUITEM: {
            auto* di = reinterpret_cast<UAHDRAWMENUITEM*>(lp);
            wchar_t s[256] = {};
            MENUITEMINFOW mii{sizeof mii};
            mii.fMask = MIIM_STRING;
            mii.dwTypeData = s;
            mii.cch = 255;
            GetMenuItemInfoW(di->um.hmenu, di->umi.iPosition, TRUE, &mii);
            UINT state = di->dis.itemState;
            bool hot = (state & (ODS_HOTLIGHT | ODS_SELECTED)) != 0;
            FillRect(di->um.hdc, &di->dis.rcItem, Brush(hot ? g_t.menuHot : g_t.menuBg));
            DWORD f = DT_CENTER | DT_SINGLELINE | DT_VCENTER;
            if (state & ODS_NOACCEL) f |= DT_HIDEPREFIX;
            SetBkMode(di->um.hdc, TRANSPARENT);
            SetTextColor(di->um.hdc, (state & (ODS_INACTIVE | ODS_GRAYED | ODS_DISABLED)) ? g_t.dim : g_t.text);
            DrawTextW(di->um.hdc, s, -1, &di->dis.rcItem, f);
            *result = TRUE;
            return true;
        }
        case WM_NCPAINT:
        case WM_NCACTIVATE: {
            *result = DefWindowProcW(hwnd, msg, wp, lp);
            // светлая полоска под строкой меню, которую Windows рисует всегда
            MENUBARINFO mbi{sizeof mbi};
            if (!GetMenuBarInfo(hwnd, OBJID_MENU, 0, &mbi)) return true;
            RECT rc;
            GetClientRect(hwnd, &rc);
            MapWindowPoints(hwnd, nullptr, reinterpret_cast<POINT*>(&rc), 2);
            RECT wr;
            GetWindowRect(hwnd, &wr);
            OffsetRect(&rc, -wr.left, -wr.top);
            RECT line = rc;
            line.bottom = line.top;
            line.top--;
            HDC dc = GetWindowDC(hwnd);
            FillRect(dc, &line, Brush(g_t.menuBg));
            ReleaseDC(hwnd, dc);
            return true;
        }
    }
    return false;
}

}  // namespace ui
