// Amazing Slow Downer by TimSM — окно как у оригинала: табло, список, участок Start/End с петлёй,
// пресеты, скорость, тональность, микс каналов, эквалайзер, караоке, моно/стерео.
// Светлая и тёмная тема (Options), по умолчанию — как в Windows.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <objidl.h>
#include <gdiplus.h>
#include <shlwapi.h>

#pragma comment(lib, "shlwapi.lib")

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cwchar>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "engine.h"
#include "metronome.h"
#include "ui.h"
#include "update.h"
#include "version.h"

namespace {

const wchar_t* kAppName = L"Amazing Slow Downer by TimSM";
const int kFps = 75;  // кадр = 1/75 секунды, как у CD и в оригинале

enum : int {
    IDC_OPEN = 101, IDC_LIST, IDC_VOL, IDC_EQON, IDC_KA, IDC_ST, IDC_TYPE,
    IDC_SPIN0,  // 6 полей: Start мин/сек/кадр, End мин/сек/кадр
    IDC_STARTPT = IDC_SPIN0 + 6, IDC_ENDPT, IDC_START, IDC_END, IDC_COMMENT, IDC_LOOP,
    IDC_SPEED, IDC_PITCH, IDC_MIX, IDC_CUE, IDC_PLAY, IDC_PAUSE, IDC_STOP,
    IDC_EQ0 = 150,
    IDC_METRO = 170, IDC_BPM, IDC_TAP, IDC_METER, IDC_METROVOL, IDC_SOUND,
    IDM_OPEN = 201, IDM_EXIT, IDM_ABOUT, IDM_KEYS, IDM_MARK_START, IDM_MARK_END, IDM_LOOP, IDM_STEREO,
    IDM_CLEAR, IDM_LIGHT, IDM_DARK, IDM_SYSTEM,
    IDM_L_PLAY, IDM_L_REMOVE, IDM_L_CLEAR, IDM_L_LOCATE, IDM_L_SORT,  // меню списка (правая кнопка)
    IDM_UPDATE, IDM_AUTOUPDATE, IDM_SHOWMETRO,
    IDM_TYPE0 = 230,
    IDM_METER0 = 240,
    IDM_SOUND0 = 250,
};
const UINT WM_APP_LOADED = WM_APP + 1;
const UINT WM_APP_UPDATE_INFO = WM_APP + 2;   // lp = UpdateInfo*
const UINT WM_APP_UPDATE_PROGRESS = WM_APP + 3;  // wp = проценты
const UINT WM_APP_UPDATE_DONE = WM_APP + 4;   // lp = UpdateDone*
const UINT WM_APP_LOAD_DONE = WM_APP + 5;     // трек дочитан до конца
const UINT_PTR kUiTimer = 1, kSaveTimer = 2;

// Раскладка в точках при 96 dpi — по снимку оригинала.
const int kW = 800, kH = 448, kStatusH = 24;
const RECT kLcd{12, 46, 288, 130};
const RECT kListBox{12, 139, 288, 298};
const RECT kCommentBox{358, 98, 658, 124};
const RECT kPresLabel{300, 98, 356, 124};
const int kEqX = 104, kEqStep = 29;
const int kSpinX[3] = {358, 456, 554}, kSpinW = 64;
const int kStatusX[6] = {0, 330, 490, 620, 710, kW};
const wchar_t* const kTypeNames[4] = {L"Slow Down Type IV", L"Slow Down Type III", L"Slow Down Type II",
                                      L"Processing Off"};
const wchar_t* const kMeterNames[5] = {L"4/4", L"3/4", L"2/4", L"6/8", L"No accent"};
const wchar_t* const kMeterShort[5] = {L"4/4", L"3/4", L"2/4", L"6/8", L"—"};
const wchar_t* const kSoundNames[Metronome::kSounds] = {L"Beep", L"Click", L"Wood", L"Bell", L"Drums"};
const int kMeterBeats[5] = {4, 3, 2, 6, 1};

struct LoadResult {
    int seq, index;
    std::shared_ptr<Track> track;
    std::wstring error;
    bool autoplay;
};

struct UpdateInfo {
    upd::Release release;
    std::wstring error;
    bool manual;  // проверку попросили из меню — тогда говорим и «у вас последняя версия», и ошибки
};

struct UpdateDone {
    upd::Release release;
    std::wstring path, error;
};

struct Preset {
    bool used = false;
    int start = 0, end = 0;
    double speed = 100;
    int cents = 0, mix = 0;
    bool loop = false;
    std::wstring comment;
};

HINSTANCE g_inst;
HWND g_wnd, g_list, g_vol, g_eqOn, g_ka, g_st, g_typeBtn, g_spin[6], g_startPt, g_endPt, g_start, g_end,
    g_comment, g_loopCk, g_speed, g_pitch, g_mixSl, g_cue, g_eq[Engine::kEqBands],
    g_metroCk, g_bpmSpin, g_meterBtn, g_soundBtn, g_metroVolSl;
HFONT g_font, g_fontSym;
ULONG_PTR g_gdiplus;

Engine g_engine;
Metronome g_metro;
int g_bpm = 120, g_meter = 0, g_sound = 0, g_metroVol = 70;
bool g_showMetro = true;  // строка метронома видна (Options)
std::shared_ptr<Track> g_track;
std::shared_ptr<Track> g_pending;  // выбранный, но ещё не готовый к игре
std::vector<std::wstring> g_files;
int g_current = -1, g_loadSeq = 0, g_loadIndex = -1;
bool g_loading = false, g_loadAutoplay = false, g_paused = false, g_cueDragging = false;

double g_speedPct = 100.0;  // 20..200
int g_pitchCents = 0;       // -1200..1200
int g_mixVal = 0;           // -100 левый .. +100 правый
int g_volume = 100;         // 0..100
int g_type = Engine::kTypeIV;
bool g_loopOn = false, g_stereo = true, g_karaoke = false, g_eqEnabled = false;
int g_eqTenths[Engine::kEqBands] = {};  // десятые доли дБ, -120..120
int g_startF = 0, g_endF = 1, g_totalF = 1;  // участок в кадрах
int g_themeMode = 2;                         // 0 светлая, 1 тёмная, 2 как в Windows

Preset g_presets[10];
int g_presetSlot = 1;

std::wstring g_lcdText = L"00:00:00";
std::wstring g_status[5];

bool g_autoUpdate = true;    // проверять обновления при запуске
bool g_updateBusy = false;   // идёт проверка или загрузка
std::wstring g_updateStatus;  // пока качается — вместо «Playing» в строке состояния

int S(int v) { return ui::S(v); }
RECT Sr(const RECT& r) { return RECT{S(r.left), S(r.top), S(r.right), S(r.bottom)}; }
int Val(HWND h) { return int(SendMessageW(h, ui::kGetValue, 0, 0)); }
void SetVal(HWND h, int v) { SendMessageW(h, ui::kSetValue, WPARAM(v), 0); }
void SetRange(HWND h, int lo, int hi) { SendMessageW(h, ui::kSetRange, WPARAM(lo), LPARAM(hi)); }
void Invalidate(const RECT& r96) {
    RECT r = Sr(r96);
    InvalidateRect(g_wnd, &r, FALSE);
}

std::wstring FileName(const std::wstring& path) {
    size_t k = path.find_last_of(L"\\/");
    return k == std::wstring::npos ? path : path.substr(k + 1);
}

// ---------- настройки и пресеты: рядом с программой, а если там нельзя писать — в AppData ----------

std::wstring DataDir() {
    static std::wstring dir = [] {
        wchar_t exe[MAX_PATH * 2];
        DWORD n = GetModuleFileNameW(nullptr, exe, DWORD(std::size(exe)));
        std::wstring d(exe, n);
        d = d.substr(0, d.find_last_of(L"\\/"));
        std::wstring probe = d + L"\\settings.ini";
        HANDLE f = CreateFileW(probe.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                               OPEN_ALWAYS, 0, nullptr);
        if (f != INVALID_HANDLE_VALUE) {
            CloseHandle(f);
            return d;
        }
        wchar_t app[MAX_PATH];
        if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, app))) {
            d = std::wstring(app) + L"\\TimSM\\Amazing Slow Downer";
            SHCreateDirectoryExW(nullptr, d.c_str(), nullptr);
            return d;
        }
        return std::wstring();
    }();
    return dir;
}

// ini в UTF-16, чтобы комментарии к пресетам были на любом языке
std::wstring IniPath(const wchar_t* name) {
    std::wstring dir = DataDir();
    if (dir.empty()) return std::wstring();
    std::wstring path = dir + L"\\" + name;
    WIN32_FILE_ATTRIBUTE_DATA fa;
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fa) || (fa.nFileSizeLow == 0 && fa.nFileSizeHigh == 0)) {
        HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
        if (f != INVALID_HANDLE_VALUE) {
            const unsigned char bom[2] = {0xFF, 0xFE};
            DWORD w;
            WriteFile(f, bom, 2, &w, nullptr);
            CloseHandle(f);
        }
    }
    return path;
}

int ReadInt(const wchar_t* key, int def) {
    std::wstring ini = IniPath(L"settings.ini");
    return ini.empty() ? def : int(GetPrivateProfileIntW(L"main", key, def, ini.c_str()));
}

void WriteInt(const wchar_t* key, int v) {
    std::wstring ini = IniPath(L"settings.ini");
    if (!ini.empty()) WritePrivateProfileStringW(L"main", key, std::to_wstring(v).c_str(), ini.c_str());
}

std::wstring ReadStr(const wchar_t* key) {
    std::wstring ini = IniPath(L"settings.ini");
    if (ini.empty()) return std::wstring();
    wchar_t b[256];
    GetPrivateProfileStringW(L"main", key, L"", b, DWORD(std::size(b)), ini.c_str());
    return b;
}

void WriteStr(const wchar_t* key, const std::wstring& v) {
    std::wstring ini = IniPath(L"settings.ini");
    if (!ini.empty()) WritePrivateProfileStringW(L"main", key, v.c_str(), ini.c_str());
}

void LoadSettings() {
    g_autoUpdate = ReadInt(L"autoupdate", 1) != 0;
    g_themeMode = std::clamp(ReadInt(L"theme", 2), 0, 2);
    g_type = std::clamp(ReadInt(L"type", Engine::kTypeIV), 0, 3);
    g_volume = std::clamp(ReadInt(L"volume", 100), 0, 100);
    g_stereo = ReadInt(L"stereo", 1) != 0;
    g_eqEnabled = ReadInt(L"eq", 0) != 0;
    g_showMetro = ReadInt(L"showmetro", 1) != 0;
    g_bpm = std::clamp(ReadInt(L"bpm", 120), int(Metronome::kMinBpm), int(Metronome::kMaxBpm));
    g_meter = std::clamp(ReadInt(L"meter", 0), 0, 4);
    g_sound = std::clamp(ReadInt(L"metrosound", 0), 0, Metronome::kSounds - 1);
    g_metroVol = std::clamp(ReadInt(L"metrovol", 70), 0, 100);
    for (int i = 0; i < Engine::kEqBands; ++i) {
        wchar_t k[8];
        swprintf(k, 8, L"eq%d", i);
        g_eqTenths[i] = std::clamp(ReadInt(k, 0), -120, 120);
    }
}

void SaveSettings() {
    WriteInt(L"theme", g_themeMode);
    WriteInt(L"type", g_type);
    WriteInt(L"volume", g_volume);
    WriteInt(L"stereo", g_stereo);
    WriteInt(L"eq", g_eqEnabled);
    WriteInt(L"showmetro", g_showMetro);
    WriteInt(L"bpm", g_bpm);
    WriteInt(L"meter", g_meter);
    WriteInt(L"metrosound", g_sound);
    WriteInt(L"metrovol", g_metroVol);
    for (int i = 0; i < Engine::kEqBands; ++i) {
        wchar_t k[8];
        swprintf(k, 8, L"eq%d", i);
        WriteInt(k, g_eqTenths[i]);
    }
}

// Список песен переживает выход: секция [playlist] в settings.ini — пути по порядку и какая была открыта.
void SavePlaylist() {
    std::wstring ini = IniPath(L"settings.ini");
    if (ini.empty()) return;
    std::wstring sec;  // «ключ=значение\0…\0\0» — секция пишется целиком, старые строки уходят
    int cur = g_loading ? g_loadIndex : g_current;
    sec += L"current=" + std::to_wstring(cur) + L'\0';
    for (size_t i = 0; i < g_files.size(); ++i) sec += L"f" + std::to_wstring(i) + L"=" + g_files[i] + L'\0';
    sec += L'\0';
    WritePrivateProfileSectionW(L"playlist", sec.c_str(), ini.c_str());
}

// Всё, что пишут SaveSettings и SavePlaylist, одной строкой — чтобы заметить изменения.
std::wstring SavedState() {
    std::wstring s;
    for (int v : {g_themeMode, g_type, g_volume, int(g_stereo), int(g_eqEnabled), int(g_showMetro), g_bpm, g_meter,
                  g_sound, g_metroVol, g_loading ? g_loadIndex : g_current})
        s += std::to_wstring(v) + L'|';
    for (int v : g_eqTenths) s += std::to_wstring(v) + L'|';
    for (const auto& f : g_files) s += f + L'|';
    return s;
}

// Раз в секунду: изменилось и устоялось (ползунок уже не тащат) — записать. Иначе при сбое пропадало бы всё с запуска.
void AutoSave() {
    static std::wstring saved = SavedState(), last = saved;
    std::wstring now = SavedState();
    if (now != saved && now == last) {
        SaveSettings();
        SavePlaylist();
        saved = now;
    }
    last = std::move(now);
}

// Возвращает, какую песню открыть (-1 — никакую). Пропавшие с диска файлы пропускаются.
int LoadPlaylist(std::vector<std::wstring>& out) {
    std::wstring ini = IniPath(L"settings.ini");
    if (ini.empty()) return -1;
    int cur = int(GetPrivateProfileIntW(L"playlist", L"current", -1, ini.c_str())), pick = -1;
    std::vector<wchar_t> b(32768);
    for (int i = 0;; ++i) {
        std::wstring key = L"f" + std::to_wstring(i);
        DWORD n = GetPrivateProfileStringW(L"playlist", key.c_str(), L"", b.data(), DWORD(b.size()), ini.c_str());
        if (n == 0) break;
        std::wstring p(b.data(), n);
        if (GetFileAttributesW(p.c_str()) == INVALID_FILE_ATTRIBUTES) continue;
        if (i == cur) pick = int(out.size());
        out.push_back(std::move(p));
    }
    return pick;
}

std::wstring PresetSection() {
    std::wstring p = g_track->path;
    CharLowerBuffW(p.data(), DWORD(p.size()));
    unsigned long long h = 1469598103934665603ULL;  // FNV-1a от пути к файлу
    for (wchar_t c : p) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    wchar_t b[32];
    swprintf(b, 32, L"f%016llx", h);
    return b;
}

void LoadPresets() {
    for (auto& p : g_presets) p = Preset{};
    std::wstring ini = IniPath(L"presets.ini");
    if (!g_track || ini.empty()) return;
    std::wstring sec = PresetSection();
    std::vector<wchar_t> buf(4096);
    for (int i = 0; i < 10; ++i) {
        wchar_t key[8];
        swprintf(key, 8, L"p%d", i);
        GetPrivateProfileStringW(sec.c_str(), key, L"", buf.data(), DWORD(buf.size()), ini.c_str());
        wchar_t* s = buf.data();
        double v[6];
        bool ok = *s != 0;
        for (int k = 0; ok && k < 6; ++k) {
            wchar_t* e;
            v[k] = wcstod(s, &e);
            ok = e != s && *e == L'|';
            s = e + 1;
        }
        if (!ok) continue;
        Preset& p = g_presets[i];
        p.used = true;
        p.start = int(v[0]);
        p.end = int(v[1]);
        p.speed = v[2];
        p.cents = int(v[3]);
        p.mix = int(v[4]);
        p.loop = v[5] != 0;
        p.comment = s;
    }
}

// ---------- строка состояния и табло ----------

void SetStatus(int i, const std::wstring& s) {
    if (g_status[i] == s) return;
    g_status[i] = s;
    Invalidate(RECT{kStatusX[i], kH, kStatusX[i + 1], kH + kStatusH});
}

void UpdateStatus() {
    wchar_t b[64];
    swprintf(b, 64, L"Speed: %.2f%%", g_speedPct);
    SetStatus(1, b);
    int semis = int(std::lround(g_pitchCents / 100.0));
    swprintf(b, 64, L"Semitones: %d", semis);
    SetStatus(2, b);
    swprintf(b, 64, L"Cents: %d", g_pitchCents - semis * 100);
    SetStatus(3, b);
    swprintf(b, 64, L"Mix: %d", g_mixVal);
    SetStatus(4, b);
}

void RefreshState() {
    if (!g_updateStatus.empty()) SetStatus(0, g_updateStatus);
    else if (g_loading) SetStatus(0, L"Loading...");
    else if (!g_track) SetStatus(0, L"Open a file to play");
    else if (g_engine.IsPlaying()) SetStatus(0, g_loopOn ? L"Playing (loop)" : L"Playing");
    else if (g_paused) SetStatus(0, L"Paused");
    else SetStatus(0, L"Playback stopped");
}

void ShowPosition(double sec) {
    int frames = int(sec * kFps);
    int ff = frames % kFps, ss = (frames / kFps) % 60, mm = std::min(99, frames / kFps / 60);
    wchar_t b[16];
    swprintf(b, 16, L"%02d:%02d:%02d", mm, ss, ff);
    if (g_lcdText != b) {
        g_lcdText = b;
        Invalidate(kLcd);
    }
}

// Семисегментные цифры.
const unsigned char kSegments[10] = {0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F};

void HSeg(Gdiplus::Graphics& g, Gdiplus::Brush& br, float x1, float x2, float y, float t) {
    Gdiplus::PointF p[6] = {{x1, y}, {x1 + t / 2, y - t / 2}, {x2 - t / 2, y - t / 2},
                            {x2, y}, {x2 - t / 2, y + t / 2}, {x1 + t / 2, y + t / 2}};
    g.FillPolygon(&br, p, 6);
}

void VSeg(Gdiplus::Graphics& g, Gdiplus::Brush& br, float x, float y1, float y2, float t) {
    Gdiplus::PointF p[6] = {{x, y1}, {x + t / 2, y1 + t / 2}, {x + t / 2, y2 - t / 2},
                            {x, y2}, {x - t / 2, y2 - t / 2}, {x - t / 2, y1 + t / 2}};
    g.FillPolygon(&br, p, 6);
}

void DrawDigit(Gdiplus::Graphics& g, Gdiplus::Brush& br, float x, float y, float w, float h, float t, int d) {
    unsigned m = kSegments[d];
    float gap = t * 0.18f;
    float l = x + t / 2, r = x + w - t / 2, top = y + t / 2, mid = y + h / 2, bot = y + h - t / 2;
    if (m & 0x01) HSeg(g, br, l + gap, r - gap, top, t);
    if (m & 0x02) VSeg(g, br, r, top + gap, mid - gap, t);
    if (m & 0x04) VSeg(g, br, r, mid + gap, bot - gap, t);
    if (m & 0x08) HSeg(g, br, l + gap, r - gap, bot, t);
    if (m & 0x10) VSeg(g, br, l, mid + gap, bot - gap, t);
    if (m & 0x20) VSeg(g, br, l, top + gap, mid - gap, t);
    if (m & 0x40) HSeg(g, br, l + gap, r - gap, mid, t);
}

void DrawLcd(HDC dc, const RECT& r) {
    using namespace Gdiplus;
    float w = float(r.right - r.left), h = float(r.bottom - r.top);
    Graphics g(dc);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.TranslateTransform(float(r.left), float(r.top));
    SolidBrush black(Color(255, 0, 0, 0));
    g.FillRectangle(&black, 0.0f, 0.0f, w, h);
    SolidBrush on(Color(255, 255, 242, 0));

    float dh = h * 0.66f, dw = dh * 0.5f, t = dh * 0.13f, gap = dw * 0.3f, colon = dw * 0.42f;
    float total = 6 * (dw + gap) + 2 * (colon + gap) - gap;
    float x = (w - total) / 2, y = (h - dh) / 2 - h * 0.04f;
    for (wchar_t c : g_lcdText) {
        if (c >= L'0' && c <= L'9') {
            DrawDigit(g, on, x, y, dw, dh, t, c - L'0');
            x += dw + gap;
        } else {
            float dot = t * 1.05f, cx = x + colon / 2 - dot / 2;
            g.FillRectangle(&on, cx, y + dh * 0.28f - dot / 2, dot, dot);
            g.FillRectangle(&on, cx, y + dh * 0.72f - dot / 2, dot, dot);
            x += colon + gap;
        }
    }

    // подпись автора в углу табло
    FontFamily family(L"Segoe UI");
    Font font(&family, float(S(9)), FontStyleItalic, UnitPixel);
    SolidBrush dim(Color(255, 130, 120, 40));
    StringFormat fmt;
    fmt.SetAlignment(StringAlignmentFar);
    fmt.SetLineAlignment(StringAlignmentFar);
    g.SetTextRenderingHint(TextRenderingHintAntiAlias);
    g.DrawString(L"by TimSM", -1, &font, RectF(0, 0, w - S(5), h - S(2)), &fmt, &dim);
}

void Text(HDC dc, const wchar_t* s, int x, int y, int w, int h, UINT align, COLORREF c) {
    RECT r{S(x), S(y), S(x + w), S(y + h)};
    SetTextColor(dc, c);
    DrawTextW(dc, s, -1, &r, align | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
}

void PaintMain(HDC dc, const RECT& rc) {
    const Theme& t = ui::Colors();
    FillRect(dc, &rc, ui::Brush(t.bg));
    HGDIOBJ oldFont = SelectObject(dc, g_font);
    SetBkMode(dc, TRANSPARENT);

    DrawLcd(dc, Sr(kLcd));
    ui::Box(dc, Sr(kListBox), 0, t.field, t.line);
    ui::Box(dc, Sr(kCommentBox), S(4), t.field, t.line);

    Text(dc, L"Vol", 4, 302, 30, 20, DT_CENTER, t.text);
    const wchar_t* bands[3] = {L"Low", L"Middle", L"High"};
    for (int k = 0; k < 3; ++k) Text(dc, bands[k], kEqX + 3 * k * kEqStep - 30, 302, 60, 20, DT_CENTER, t.text);

    const wchar_t* heads[3] = {L"Min", L"Sec", L"Frame"};
    for (int i = 0; i < 3; ++i) Text(dc, heads[i], kSpinX[i], 6, kSpinW, 22, DT_CENTER, t.text);
    Text(dc, L"Mark", 652, 6, 136, 22, DT_CENTER, t.text);

    wchar_t pres[16];
    swprintf(pres, 16, L"Pres %d", g_presetSlot);
    Text(dc, L"Start", 300, 64, 56, 22, DT_LEFT, t.text);
    Text(dc, pres, kPresLabel.left, kPresLabel.top, 56, 26, DT_LEFT, g_presets[g_presetSlot].used ? t.accent : t.text);
    Text(dc, L"End", 300, 168, 56, 22, DT_LEFT, t.text);
    Text(dc, L"Speed", 300, 208, 56, 22, DT_LEFT, t.text);
    Text(dc, L"Pitch", 300, 246, 56, 22, DT_LEFT, t.text);
    Text(dc, L"Mix", 300, 286, 56, 22, DT_LEFT, t.text);
    Text(dc, L"L", 358, 286, 16, 22, DT_CENTER, t.text);
    Text(dc, L"R", 772, 286, 16, 22, DT_CENTER, t.text);
    Text(dc, L"Cue", 300, 326, 56, 22, DT_LEFT, t.text);

    if (g_showMetro) {
        Text(dc, L"BPM", 474, 361, 34, 26, DT_LEFT, t.text);
        Text(dc, L"Vol", 696, 361, 28, 26, DT_LEFT, t.text);
    }

    // строка состояния
    RECT line{0, S(kH), rc.right, S(kH) + 1};
    FillRect(dc, &line, ui::Brush(t.line));
    for (int i = 0; i < 5; ++i) {
        if (i > 0) {
            RECT sep{S(kStatusX[i]), S(kH + 4), S(kStatusX[i]) + 1, S(kH + kStatusH - 4)};
            FillRect(dc, &sep, ui::Brush(t.line));
        }
        Text(dc, g_status[i].c_str(), kStatusX[i] + 7, kH + 1, kStatusX[i + 1] - kStatusX[i] - 10, kStatusH - 1,
             DT_LEFT, t.text);
    }
    SelectObject(dc, oldFont);
}

// ---------- действия ----------

// Скорость на ползунке логарифмическая: 100% посередине, 20% слева, 200% справа.
const int kSpeedMid = 1000;
int SpeedToPos(double pct) {
    double x = pct >= 100 ? std::log2(pct / 100) : std::log(pct / 100) / std::log(5.0);
    return int(std::lround(kSpeedMid + kSpeedMid * x));
}
double PosToSpeed(int pos) {
    double x = double(pos - kSpeedMid) / kSpeedMid;
    return x >= 0 ? 100 * std::pow(2.0, x) : 100 * std::pow(5.0, x);
}

void ApplySpeed() {
    g_speedPct = std::clamp(g_speedPct, 20.0, 200.0);
    g_engine.SetSpeed(g_speedPct / 100.0);
    SetVal(g_speed, SpeedToPos(g_speedPct));
    UpdateStatus();
}

void ApplyPitch() {
    g_pitchCents = std::clamp(g_pitchCents, -1200, 1200);
    g_engine.SetPitch(g_pitchCents / 100.0);
    SetVal(g_pitch, g_pitchCents);
    UpdateStatus();
}

void ApplyMix() {
    g_mixVal = std::clamp(g_mixVal, -100, 100);
    g_engine.SetMix(g_mixVal / 100.0);
    SetVal(g_mixSl, g_mixVal);
    UpdateStatus();
}

void ApplyVolume() {
    g_volume = std::clamp(g_volume, 0, 100);
    float v = g_volume / 100.0f;
    g_engine.SetVolume(v * v);  // по слуху ровнее, чем линейно
    SetVal(g_vol, g_volume);
}

void ApplyEq(int i) {
    g_eqTenths[i] = std::clamp(g_eqTenths[i], -120, 120);
    g_engine.SetEqGain(i, g_eqTenths[i] / 10.0);
    SetVal(g_eq[i], g_eqTenths[i]);
}

void ApplyChecks() {
    SetVal(g_eqOn, g_eqEnabled);
    SetVal(g_ka, g_karaoke);
    SetVal(g_st, g_stereo);
    SetVal(g_loopCk, g_loopOn);
    g_engine.SetEqEnabled(g_eqEnabled);
    g_engine.SetKaraoke(g_karaoke);
    g_engine.SetStereo(g_stereo);
    g_engine.SetLoop(g_loopOn);
}

void ApplyType() {
    g_type = std::clamp(g_type, 0, 3);
    g_engine.SetType(g_type);
    SetWindowTextW(g_typeBtn, kTypeNames[g_type]);
}

// ---------- метроном: сам по себе, с песней не связан ----------

void ApplyMetronome() {
    g_bpm = std::clamp(g_bpm, int(Metronome::kMinBpm), int(Metronome::kMaxBpm));
    g_metroVol = std::clamp(g_metroVol, 0, 100);
    float v = g_metroVol / 100.0f;
    g_metro.SetBpm(g_bpm);
    g_metro.SetBeats(kMeterBeats[g_meter]);
    g_metro.SetSound(g_sound);
    g_metro.SetVolume(v * v);
    SetVal(g_bpmSpin, g_bpm);
    SetVal(g_metroVolSl, g_metroVol);
    SetWindowTextW(g_meterBtn, kMeterShort[g_meter]);
    SetWindowTextW(g_soundBtn, kSoundNames[g_sound]);
}

void SwitchMetronome(bool on) {
    std::wstring err;
    if (on && !g_metro.Start(err)) MessageBoxW(g_wnd, err.c_str(), kAppName, MB_ICONWARNING);
    if (!on) g_metro.Stop();
    SetVal(g_metroCk, g_metro.IsOn());
}

// Убрать строку метронома совсем (Options → Show Metronome). Спрятанный — молчит, M и T не действуют.
void ShowMetronome(bool on) {
    g_showMetro = on;
    if (!on) {
        SwitchMetronome(false);
        SetFocus(g_wnd);  // фокус мог остаться в спрятанном поле темпа
    }
    for (int id = IDC_METRO; id <= IDC_SOUND; ++id) ShowWindow(GetDlgItem(g_wnd, id), on ? SW_SHOW : SW_HIDE);
    Invalidate(RECT{300, 356, kW, 392});
}

// Темп настукивают: среднее по последним ударам; пауза больше 3 с (темп 20) — начали заново.
void OnTap() {
    static std::vector<double> taps;
    LARGE_INTEGER now, freq;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&freq);
    double t = double(now.QuadPart) / double(freq.QuadPart);
    if (!taps.empty() && t - taps.back() > 3.05) taps.clear();
    taps.push_back(t);
    if (taps.size() > 9) taps.erase(taps.begin());
    if (taps.size() < 2 || t <= taps.front()) return;
    g_bpm = int(std::lround(60.0 * double(taps.size() - 1) / (t - taps.front())));
    ApplyMetronome();
}

void OnMeterMenu() {
    HMENU m = CreatePopupMenu();
    for (int i = 0; i < 5; ++i) AppendMenuW(m, MF_STRING, IDM_METER0 + i, kMeterNames[i]);
    CheckMenuRadioItem(m, IDM_METER0, IDM_METER0 + 4, IDM_METER0 + g_meter, MF_BYCOMMAND);
    RECT r;
    GetWindowRect(g_meterBtn, &r);
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN, r.left, r.bottom, 0, g_wnd, nullptr);
    DestroyMenu(m);
    if (cmd >= IDM_METER0 && cmd < IDM_METER0 + 5) {
        g_meter = cmd - IDM_METER0;
        g_metro.Reset();  // новый размер — с первой доли
        ApplyMetronome();
    }
}

void OnSoundMenu() {
    HMENU m = CreatePopupMenu();
    for (int i = 0; i < Metronome::kSounds; ++i) AppendMenuW(m, MF_STRING, IDM_SOUND0 + i, kSoundNames[i]);
    CheckMenuRadioItem(m, IDM_SOUND0, IDM_SOUND0 + Metronome::kSounds - 1, IDM_SOUND0 + g_sound, MF_BYCOMMAND);
    RECT r;
    GetWindowRect(g_soundBtn, &r);
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN, r.left, r.bottom, 0, g_wnd, nullptr);
    DestroyMenu(m);
    if (cmd >= IDM_SOUND0 && cmd < IDM_SOUND0 + Metronome::kSounds) {
        g_sound = cmd - IDM_SOUND0;
        ApplyMetronome();
    }
}

void ShowRegion() {
    SetVal(g_start, g_startF);
    SetVal(g_end, g_endF);
    const int f[2] = {g_startF, g_endF};
    for (int k = 0; k < 2; ++k) {
        SetVal(g_spin[k * 3], f[k] / (kFps * 60));
        SetVal(g_spin[k * 3 + 1], (f[k] / kFps) % 60);
        SetVal(g_spin[k * 3 + 2], f[k] % kFps);
    }
    SetRange(g_cue, g_startF, g_endF);
}

void ApplyRegion() {
    g_engine.SetRegion(g_startF / double(kFps), g_endF / double(kFps));
    ShowRegion();
    if (!g_engine.IsPlaying() && !g_paused) {  // стоим — встаём на начало участка
        g_engine.Seek(g_startF / double(kFps));
        ShowPosition(g_startF / double(kFps));
    }
}

void SetStart(int f) {
    if (!g_track) return;
    g_startF = std::clamp(f, 0, g_endF - 1);
    ApplyRegion();
}

void SetEnd(int f) {
    if (!g_track) return;
    g_endF = std::clamp(f, g_startF + 1, g_totalF);
    ApplyRegion();
}

int CurrentFrame() { return int(g_engine.PositionSec() * kFps); }
void MarkStart() { SetStart(CurrentFrame()); }
void MarkEnd() { SetEnd(CurrentFrame()); }

void ToggleLoop() {
    g_loopOn = !g_loopOn;
    ApplyChecks();
}

void ToggleStereo() {
    g_stereo = !g_stereo;
    ApplyChecks();
}

void ReportError(const std::wstring& what) { MessageBoxW(g_wnd, what.c_str(), kAppName, MB_ICONWARNING); }

std::wstring CommentText() {
    int n = GetWindowTextLengthW(g_comment);
    std::wstring s(size_t(n) + 1, L'\0');
    GetWindowTextW(g_comment, s.data(), n + 1);
    s.resize(size_t(n));
    return s;
}

void ShowPresetSlot(int i) {
    g_presetSlot = i;
    Invalidate(kPresLabel);
}

void StorePreset(int i) {
    if (!g_track) return;
    Preset p;
    p.used = true;
    p.start = g_startF;
    p.end = g_endF;
    p.speed = g_speedPct;
    p.cents = g_pitchCents;
    p.mix = g_mixVal;
    p.loop = g_loopOn;
    p.comment = CommentText();
    g_presets[i] = p;
    std::wstring ini = IniPath(L"presets.ini");
    if (!ini.empty()) {
        std::wstring sec = PresetSection();
        wchar_t key[8], head[160];
        swprintf(key, 8, L"p%d", i);
        swprintf(head, 160, L"%d|%d|%.4f|%d|%d|%d|", p.start, p.end, p.speed, p.cents, p.mix, int(p.loop));
        WritePrivateProfileStringW(sec.c_str(), L"path", g_track->path.c_str(), ini.c_str());
        WritePrivateProfileStringW(sec.c_str(), key, (head + p.comment).c_str(), ini.c_str());
    }
    ShowPresetSlot(i);
}

void RecallPreset(int i) {
    const Preset& p = g_presets[i];
    if (!g_track || !p.used) {
        MessageBeep(MB_OK);
        return;
    }
    g_speedPct = p.speed;
    ApplySpeed();
    g_pitchCents = p.cents;
    ApplyPitch();
    g_mixVal = p.mix;
    ApplyMix();
    g_loopOn = p.loop;
    ApplyChecks();
    g_endF = std::clamp(p.end, 1, g_totalF);
    g_startF = std::clamp(p.start, 0, g_endF - 1);
    ApplyRegion();
    SetWindowTextW(g_comment, p.comment.c_str());
    if (g_engine.IsPlaying()) g_engine.Seek(g_startF / double(kFps));
    ShowPresetSlot(i);
}

void ClearPresets() {
    if (!g_track) return;
    if (MessageBoxW(g_wnd, L"Стереть все пресеты этой песни?", kAppName, MB_YESNO | MB_ICONQUESTION) != IDYES)
        return;
    for (auto& p : g_presets) p = Preset{};
    std::wstring ini = IniPath(L"presets.ini");
    if (!ini.empty()) WritePrivateProfileStringW(PresetSection().c_str(), nullptr, nullptr, ini.c_str());
    SetWindowTextW(g_comment, L"");
    ShowPresetSlot(1);
}

void EnableTrackControls(bool on) {
    for (HWND h : g_spin) EnableWindow(h, on);
    for (HWND h : {g_startPt, g_endPt, g_start, g_end, g_cue}) EnableWindow(h, on);
}

void StartLoad(int index, bool autoplay) {
    if (index < 0 || index >= (int)g_files.size()) return;
    std::wstring path = g_files[index];
    int seq = ++g_loadSeq;
    g_loading = true;
    g_loadIndex = index;
    g_loadAutoplay = autoplay;
    // прошлое звучит, пока новое не готово (это сотые доли секунды) — без провала в тишину
    if (g_pending) g_pending->cancel = true;  // недогруженный прошлый выбор больше не нужен
    auto track = std::make_shared<Track>();
    g_pending = track;
    SendMessageW(g_list, LB_SETCURSEL, index, 0);
    RefreshState();
    HWND wnd = g_wnd;
    std::thread([wnd, path, seq, index, autoplay, track] {
        bool ready = false;
        // играть можно, как только раскодированы первые секунды; остальное декодер дочитывает сам
        std::wstring err = DecodeFile(path, *track, [&] {
            ready = true;
            auto* r = new LoadResult{seq, index, track, L"", autoplay};
            if (!PostMessageW(wnd, WM_APP_LOADED, 0, LPARAM(r))) delete r;
        });
        if (!ready) {
            auto* r = new LoadResult{seq, index, nullptr, err, autoplay};
            if (!PostMessageW(wnd, WM_APP_LOADED, 0, LPARAM(r))) delete r;
        } else {
            PostMessageW(wnd, WM_APP_LOAD_DONE, 0, 0);  // дочитан: длина теперь точная
        }
    }).detach();
}

// Файл дочитан до конца: длина по заголовку могла быть неточной — поправить ползунки и участок.
void OnLoadDone() {
    if (!g_track || !g_track->complete()) return;
    int total = std::max(1, int(g_track->seconds() * kFps));
    if (total == g_totalF) return;
    bool endAtEnd = g_endF >= g_totalF;
    g_totalF = total;
    SetRange(g_start, 0, g_totalF);
    SetRange(g_end, 0, g_totalF);
    g_startF = std::min(g_startF, g_totalF - 1);
    if (endAtEnd || g_endF > g_totalF) g_endF = g_totalF;
    ApplyRegion();
}

void OnLoaded(LoadResult* raw) {
    std::unique_ptr<LoadResult> r(raw);
    if (r->seq != g_loadSeq) return;  // пока грузилось, выбрали другой файл
    g_loading = false;
    g_pending.reset();
    if (!r->track) {
        RefreshState();
        ReportError(L"Не открылся файл:\n" + r->error);
        return;
    }
    if (g_track && g_track != r->track) g_track->cancel = true;  // прошлый трек, если ещё дочитывался
    g_track = r->track;
    g_current = r->index;
    InvalidateRect(g_list, nullptr, FALSE);
    std::wstring err;
    bool ok = g_engine.SetTrack(g_track, err);
    g_totalF = std::max(1, int(g_track->seconds() * kFps));
    SetRange(g_start, 0, g_totalF);
    SetRange(g_end, 0, g_totalF);
    g_startF = 0;
    g_endF = g_totalF;
    g_paused = false;
    EnableTrackControls(true);
    ApplyChecks();
    ApplyRegion();
    LoadPresets();
    SetWindowTextW(g_comment, L"");
    ShowPresetSlot(1);
    ShowPosition(0);
    SetWindowTextW(g_wnd, (std::wstring(kAppName) + L" - " + FileName(g_track->path)).c_str());
    RefreshState();
    if (!ok) {
        ReportError(err);
        return;
    }
    if (g_loadAutoplay && !g_engine.Play(0, err)) ReportError(err);
    RefreshState();
}

int AddFiles(const std::vector<std::wstring>& paths) {
    int first = -1;
    for (const auto& p : paths) {
        auto it = std::find(g_files.begin(), g_files.end(), p);
        int idx;
        if (it != g_files.end()) {
            idx = int(it - g_files.begin());
        } else {
            g_files.push_back(p);
            idx = int(g_files.size()) - 1;
            SendMessageW(g_list, LB_ADDSTRING, 0, LPARAM(FileName(p).c_str()));
        }
        if (first < 0) first = idx;
    }
    return first;
}

// ---------- список песен: убрать, очистить, показать в папке, сортировать ----------

void OnOpen();
void OnPlay();

void RebuildList() {
    SendMessageW(g_list, WM_SETREDRAW, FALSE, 0);
    SendMessageW(g_list, LB_RESETCONTENT, 0, 0);
    for (const auto& p : g_files) SendMessageW(g_list, LB_ADDSTRING, 0, LPARAM(FileName(p).c_str()));
    int sel = g_loading ? g_loadIndex : g_current;
    if (sel >= 0) SendMessageW(g_list, LB_SETCURSEL, sel, 0);
    SendMessageW(g_list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(g_list, nullptr, TRUE);
}

void CancelLoad() {
    if (!g_loading) return;
    ++g_loadSeq;  // результат загрузки, когда придёт, будет выброшен
    g_loading = false;
    if (g_pending) g_pending->cancel = true;
    g_pending.reset();
}

// Убирает песню только из списка; файл на диске не трогается. Если она играет — доигрывает.
void RemoveFromList(int i) {
    if (i < 0 || i >= (int)g_files.size()) return;
    if (g_loading && g_loadIndex == i) CancelLoad();
    g_files.erase(g_files.begin() + i);
    for (int* idx : {&g_current, &g_loadIndex}) {
        if (*idx == i) *idx = -1;
        else if (*idx > i) --*idx;
    }
    RebuildList();
    RefreshState();
}

void ClearList() {
    CancelLoad();
    g_files.clear();
    g_current = g_loadIndex = -1;
    RebuildList();
    RefreshState();
}

void SortList() {
    std::wstring cur = g_current >= 0 ? g_files[g_current] : L"";
    std::wstring ld = g_loadIndex >= 0 ? g_files[g_loadIndex] : L"";
    std::stable_sort(g_files.begin(), g_files.end(), [](const std::wstring& a, const std::wstring& b) {
        return StrCmpLogicalW(FileName(a).c_str(), FileName(b).c_str()) < 0;  // «2» раньше «10», как в Проводнике
    });
    auto find = [](const std::wstring& p) {
        auto it = std::find(g_files.begin(), g_files.end(), p);
        return p.empty() || it == g_files.end() ? -1 : int(it - g_files.begin());
    };
    g_current = find(cur);
    g_loadIndex = find(ld);
    RebuildList();
}

void ShowInFolder(int i) {
    if (i < 0 || i >= (int)g_files.size()) return;
    PIDLIST_ABSOLUTE pidl = ILCreateFromPathW(g_files[i].c_str());
    if (!pidl) {
        ReportError(L"Файл не найден:\n" + g_files[i]);
        return;
    }
    SHOpenFolderAndSelectItems(pidl, 0, nullptr, 0);
    ILFree(pidl);
}

void PlayFromList(int i) {
    if (i < 0) return;
    SendMessageW(g_list, LB_SETCURSEL, i, 0);
    if (g_loading && i == g_loadIndex) g_loadAutoplay = true;
    else if (i == g_current && g_track) OnPlay();
    else StartLoad(i, true);
}

void OnListMenu(LPARAM lp) {
    POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
    int target = -1, count = int(g_files.size());
    if (lp == -1) {  // с клавиатуры (клавиша меню, Shift+F10) — по выделенной
        target = int(SendMessageW(g_list, LB_GETCURSEL, 0, 0));
        RECT r{};
        if (target >= 0) SendMessageW(g_list, LB_GETITEMRECT, target, LPARAM(&r));
        pt = {r.left + S(20), r.bottom};
        ClientToScreen(g_list, &pt);
    } else {  // мышью — по той, на которой щёлкнули
        POINT c = pt;
        ScreenToClient(g_list, &c);
        LRESULT hit = SendMessageW(g_list, LB_ITEMFROMPOINT, 0, MAKELPARAM(c.x, c.y));
        if (HIWORD(hit) == 0 && int(LOWORD(hit)) < count) target = LOWORD(hit);
    }
    UINT onItem = target >= 0 ? MF_STRING : MF_STRING | MF_GRAYED;
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, onItem, IDM_L_PLAY, L"&Play");
    AppendMenuW(m, MF_STRING, IDM_OPEN, L"&Open File...\tCtrl+O");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, onItem, IDM_L_REMOVE, L"&Remove\tDel");
    AppendMenuW(m, count > 0 ? MF_STRING : MF_STRING | MF_GRAYED, IDM_L_CLEAR, L"&Clear List");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, onItem, IDM_L_LOCATE, L"Show in &Folder");
    AppendMenuW(m, count > 1 ? MF_STRING : MF_STRING | MF_GRAYED, IDM_L_SORT, L"&Sort by Name");
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_wnd, nullptr);
    DestroyMenu(m);
    switch (cmd) {
        case IDM_L_PLAY: PlayFromList(target); break;
        case IDM_OPEN: OnOpen(); break;
        case IDM_L_REMOVE: RemoveFromList(target); break;
        case IDM_L_CLEAR: ClearList(); break;
        case IDM_L_LOCATE: ShowInFolder(target); break;
        case IDM_L_SORT: SortList(); break;
    }
}

void OnOpen() {
    std::vector<wchar_t> buf(64 * 1024, 0);
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof ofn;
    ofn.hwndOwner = g_wnd;
    ofn.lpstrFilter =
        L"Audio files\0*.mp3;*.wav;*.flac;*.m4a;*.aac;*.ogg;*.oga;*.opus;*.wma;*.aif;*.aiff;*.mp4\0"
        L"All files\0*.*\0";
    ofn.lpstrFile = buf.data();
    ofn.nMaxFile = DWORD(buf.size());
    ofn.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_ALLOWMULTISELECT | OFN_HIDEREADONLY;
    if (!GetOpenFileNameW(&ofn)) return;

    std::vector<std::wstring> paths;
    std::wstring first = buf.data();
    const wchar_t* p = buf.data() + first.size() + 1;
    if (!*p) {
        paths.push_back(first);  // выбран один файл
    } else {
        for (; *p; p += wcslen(p) + 1) paths.push_back(first + L"\\" + p);
    }
    StartLoad(AddFiles(paths), false);
}

// ▶ — с начала участка, как в оригинале
void OnPlay() {
    if (!g_track) {
        if (!g_loading) OnOpen();
        return;
    }
    std::wstring err;
    g_paused = false;
    if (!g_engine.Play(g_startF / double(kFps), err)) ReportError(err);
    RefreshState();
}

void OnPauseContinue() {
    if (!g_track) return;
    if (g_engine.IsPlaying()) {
        g_engine.Pause();
        g_paused = true;
    } else {
        std::wstring err;
        g_paused = false;
        if (!g_engine.Play(g_engine.PositionSec(), err)) ReportError(err);
    }
    RefreshState();
}

void OnStop() {
    g_engine.Stop();
    g_paused = false;
    ShowPosition(g_startF / double(kFps));
    SetVal(g_cue, g_startF);
    RefreshState();
}

void OnTypeMenu() {
    HMENU m = CreatePopupMenu();
    for (int i = 0; i < 4; ++i) AppendMenuW(m, MF_STRING, IDM_TYPE0 + i, kTypeNames[i]);
    CheckMenuRadioItem(m, IDM_TYPE0, IDM_TYPE0 + 3, IDM_TYPE0 + g_type, MF_BYCOMMAND);
    RECT r;
    GetWindowRect(g_typeBtn, &r);
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN, r.left, r.bottom, 0, g_wnd, nullptr);
    DestroyMenu(m);
    if (cmd >= IDM_TYPE0 && cmd < IDM_TYPE0 + 4) {
        g_type = cmd - IDM_TYPE0;
        ApplyType();
    }
}

void OnSpin(int idx, int code) {
    if (!g_track) return;
    int k = idx / 3, part = idx % 3;
    static const int unit[3] = {kFps * 60, kFps, 1};
    int f = k == 0 ? g_startF : g_endF;
    if (code == ui::kSpinInc) {
        f += unit[part];
    } else if (code == ui::kSpinDec) {
        f -= unit[part];
    } else if (code == ui::kSpinTyped) {
        int mm = Val(g_spin[k * 3]), ss = std::min(Val(g_spin[k * 3 + 1]), 59);
        int ff = std::min(Val(g_spin[k * 3 + 2]), kFps - 1);
        f = (mm * 60 + ss) * kFps + ff;
    } else {
        return;
    }
    if (k == 0) SetStart(f);
    else SetEnd(f);
}

// Ползунки: стрелка — мелкий шаг, щелчок мимо бегунка — крупный, Ctrl + щелчок — сброс.
void OnSlider(HWND h, int code) {
    if (h == g_speed) {
        switch (code) {
            case ui::kReset: g_speedPct = 100; break;
            case ui::kDec: g_speedPct = std::ceil(g_speedPct - 1e-9) - 1; break;
            case ui::kInc: g_speedPct = std::floor(g_speedPct + 1e-9) + 1; break;
            case ui::kPageDec: g_speedPct = std::ceil(g_speedPct - 1e-9) - 5; break;
            case ui::kPageInc: g_speedPct = std::floor(g_speedPct + 1e-9) + 5; break;
            case ui::kTrack: g_speedPct = std::round(PosToSpeed(Val(h))); break;
            default: return;
        }
        ApplySpeed();
    } else if (h == g_pitch) {
        switch (code) {
            case ui::kReset: g_pitchCents = 0; break;
            case ui::kDec: g_pitchCents -= 1; break;      // стрелки — центы
            case ui::kInc: g_pitchCents += 1; break;
            case ui::kPageDec: g_pitchCents -= 100; break;  // мимо бегунка — полутон
            case ui::kPageInc: g_pitchCents += 100; break;
            case ui::kTrack: g_pitchCents = int(std::lround(Val(h) / 100.0)) * 100; break;
            default: return;
        }
        ApplyPitch();
    } else if (h == g_mixSl) {
        switch (code) {
            case ui::kReset: g_mixVal = 0; break;
            case ui::kDec: g_mixVal -= 1; break;
            case ui::kInc: g_mixVal += 1; break;
            case ui::kPageDec: g_mixVal -= 10; break;
            case ui::kPageInc: g_mixVal += 10; break;
            case ui::kTrack: g_mixVal = Val(h); break;
            default: return;
        }
        ApplyMix();
    } else if (h == g_vol) {
        switch (code) {
            case ui::kReset: g_volume = 100; break;
            case ui::kDec: g_volume -= 1; break;
            case ui::kInc: g_volume += 1; break;
            case ui::kPageDec: g_volume -= 10; break;
            case ui::kPageInc: g_volume += 10; break;
            case ui::kTrack: g_volume = Val(h); break;
            default: return;
        }
        ApplyVolume();
    } else if (h == g_metroVolSl) {
        switch (code) {
            case ui::kReset: g_metroVol = 70; break;
            case ui::kDec: g_metroVol -= 1; break;
            case ui::kInc: g_metroVol += 1; break;
            case ui::kPageDec: g_metroVol -= 10; break;
            case ui::kPageInc: g_metroVol += 10; break;
            case ui::kTrack: g_metroVol = Val(h); break;
            default: return;
        }
        ApplyMetronome();
    } else if (h == g_start || h == g_end) {
        bool isStart = h == g_start;
        int f = isStart ? g_startF : g_endF;
        switch (code) {
            case ui::kReset: f = isStart ? 0 : g_totalF; break;
            case ui::kDec: f -= kFps; break;  // стрелка — секунда
            case ui::kInc: f += kFps; break;
            case ui::kPageDec: f -= 10 * kFps; break;  // мимо бегунка — десять секунд
            case ui::kPageInc: f += 10 * kFps; break;
            case ui::kTrack: f = Val(h); break;
            default: return;
        }
        if (isStart) SetStart(f);
        else SetEnd(f);
    } else if (h == g_cue) {
        if (!g_track) return;
        int f = CurrentFrame();
        switch (code) {
            case ui::kDec: f -= kFps; break;
            case ui::kInc: f += kFps; break;
            case ui::kPageDec: f -= 10 * kFps; break;
            case ui::kPageInc: f += 10 * kFps; break;
            case ui::kTrack:
                g_cueDragging = true;
                f = Val(h);
                break;
            case ui::kEnd: g_cueDragging = false; return;
            default: return;
        }
        f = std::clamp(f, g_startF, std::max(g_startF, g_endF - 1));
        g_engine.Seek(f / double(kFps));
        SetVal(g_cue, f);
        ShowPosition(f / double(kFps));
    } else {
        int i = GetDlgCtrlID(h) - IDC_EQ0;
        if (i < 0 || i >= Engine::kEqBands) return;
        switch (code) {
            case ui::kReset:
                if (GetKeyState(VK_SHIFT) < 0) {  // Ctrl+Shift — все полосы ровно
                    for (int k = 0; k < Engine::kEqBands; ++k) {
                        g_eqTenths[k] = 0;
                        ApplyEq(k);
                    }
                    return;
                }
                g_eqTenths[i] = 0;
                break;
            case ui::kDec: g_eqTenths[i] -= 10; break;  // 1 дБ
            case ui::kInc: g_eqTenths[i] += 10; break;
            case ui::kPageDec: g_eqTenths[i] -= 30; break;
            case ui::kPageInc: g_eqTenths[i] += 30; break;
            case ui::kTrack: g_eqTenths[i] = int(std::lround(Val(h) / 5.0)) * 5; break;  // по 0.5 дБ
            default: return;
        }
        ApplyEq(i);
    }
}

void ApplyTheme() {
    bool dark = g_themeMode == 1 || (g_themeMode == 2 && ui::SystemDark());
    ui::SetDark(g_wnd, dark);
    ui::ThemeChild(g_list);
    RedrawWindow(g_wnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
}

// ---------- окно ----------

HWND Make(const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h, int id) {
    HWND c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, S(x), S(y), S(w), S(h), g_wnd,
                             HMENU(INT_PTR(id)), g_inst, nullptr);
    SendMessageW(c, WM_SETFONT, WPARAM(g_font), FALSE);
    return c;
}

HWND Slider(DWORD style, int x, int y, int w, int h, int id, int lo, int hi, int v) {
    HWND s = Make(ui::kSlider, L"", style, x, y, w, h, id);
    SetRange(s, lo, hi);
    SetVal(s, v);
    return s;
}

// Щелчок по пустому месту списка (ниже последней песни) снимает серую подсветку.
// Песня при этом остаётся открытой и играет дальше — это только выделение.
WNDPROC g_listProc = nullptr;
LRESULT CALLBACK ListProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_LBUTTONDOWN || m == WM_LBUTTONDBLCLK || m == WM_RBUTTONDOWN) {
        LRESULT hit = CallWindowProcW(g_listProc, h, LB_ITEMFROMPOINT, 0, lp);
        if (HIWORD(hit) != 0 || int(SendMessageW(h, LB_GETCOUNT, 0, 0)) == 0) {  // мимо песен
            SetFocus(h);
            if (m != WM_RBUTTONDOWN) SendMessageW(h, LB_SETCURSEL, WPARAM(-1), 0);
            return 0;
        }
    }
    return CallWindowProcW(g_listProc, h, m, wp, lp);
}

void CreateControls() {
    // левая колонка
    Make(ui::kButton, L"Open File...", 0, 12, 10, 150, 26, IDC_OPEN);
    g_list = Make(L"LISTBOX", L"",
                  LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS | WS_VSCROLL,
                  kListBox.left + 1, kListBox.top + 1, kListBox.right - kListBox.left - 2,
                  kListBox.bottom - kListBox.top - 2, IDC_LIST);
    g_listProc = WNDPROC(SetWindowLongPtrW(g_list, GWLP_WNDPROC, LONG_PTR(ListProc)));
    g_vol = Slider(ui::kSlVert, 8, 324, 22, 114, IDC_VOL, 0, 100, g_volume);
    g_eqOn = Make(ui::kButton, L"EQ", ui::kBtnCheck, 40, 332, 54, 22, IDC_EQON);
    g_ka = Make(ui::kButton, L"KA", ui::kBtnCheck, 40, 374, 54, 22, IDC_KA);
    g_st = Make(ui::kButton, L"ST", ui::kBtnCheck, 40, 416, 54, 22, IDC_ST);
    for (int i = 0; i < Engine::kEqBands; ++i)
        g_eq[i] = Slider(ui::kSlVert | ui::kSlCenter | ui::kSlDetent, kEqX + i * kEqStep - 10, 324, 20, 80, IDC_EQ0 + i, -120, 120,
                         g_eqTenths[i]);
    g_typeBtn = Make(ui::kButton, kTypeNames[g_type], ui::kBtnDrop, 98, 412, 190, 26, IDC_TYPE);

    // правая колонка: участок Start/End, пресет, скорость, тон, микс, позиция, кнопки
    for (int k = 0; k < 2; ++k)
        for (int i = 0; i < 3; ++i)
            g_spin[k * 3 + i] = Make(ui::kSpin, L"", 0, kSpinX[i], k == 0 ? 30 : 134, kSpinW, 26, IDC_SPIN0 + k * 3 + i);
    g_startPt = Make(ui::kButton, L"Start Pt.", 0, 652, 30, 136, 26, IDC_STARTPT);
    g_start = Slider(ui::kSlArrows | ui::kSlNoFill, 358, 64, 430, 22, IDC_START, 0, 1, 0);
    g_comment = Make(L"EDIT", L"", ES_AUTOHSCROLL, kCommentBox.left + 6, kCommentBox.top + 3,
                     kCommentBox.right - kCommentBox.left - 12, 20, IDC_COMMENT);
    SendMessageW(g_comment, EM_SETCUEBANNER, FALSE, LPARAM(L"A preset comment"));
    SendMessageW(g_comment, EM_SETLIMITTEXT, 300, 0);
    g_loopCk = Make(ui::kButton, L"Loop", ui::kBtnCheck, 674, 100, 90, 22, IDC_LOOP);
    g_endPt = Make(ui::kButton, L"End Pt.", 0, 652, 134, 136, 26, IDC_ENDPT);
    g_end = Slider(ui::kSlArrows | ui::kSlNoFill, 358, 168, 430, 22, IDC_END, 0, 1, 1);
    g_speed = Slider(ui::kSlArrows | ui::kSlCenter, 358, 208, 430, 22, IDC_SPEED, 0, 2 * kSpeedMid,
                     SpeedToPos(g_speedPct));
    g_pitch = Slider(ui::kSlArrows | ui::kSlCenter, 358, 246, 430, 22, IDC_PITCH, -1200, 1200, g_pitchCents);
    g_mixSl = Slider(ui::kSlArrows | ui::kSlCenter, 376, 286, 394, 22, IDC_MIX, -100, 100, g_mixVal);
    g_cue = Slider(0, 358, 326, 430, 22, IDC_CUE, 0, 1, 0);

    g_metroCk = Make(ui::kButton, L"Metronome", ui::kBtnCheck, 300, 363, 108, 22, IDC_METRO);
    g_bpmSpin = Make(ui::kSpin, L"", ui::kSpDigits3, 410, 361, 60, 26, IDC_BPM);
    Make(ui::kButton, L"Tap", 0, 510, 361, 42, 26, IDC_TAP);
    g_meterBtn = Make(ui::kButton, L"4/4", ui::kBtnDrop, 556, 361, 58, 26, IDC_METER);
    g_soundBtn = Make(ui::kButton, L"Beep", ui::kBtnDrop, 618, 361, 74, 26, IDC_SOUND);
    g_metroVolSl = Slider(0, 726, 363, 62, 22, IDC_METROVOL, 0, 100, g_metroVol);

    Make(ui::kButton, L"▶", ui::kBtnSymbol, 358, 400, 136, 34, IDC_PLAY);
    Make(ui::kButton, L"❚❚", ui::kBtnSymbol, 505, 400, 136, 34, IDC_PAUSE);
    Make(ui::kButton, L"■", ui::kBtnSymbol, 652, 400, 136, 34, IDC_STOP);

    EnableTrackControls(false);
}

void OnTimer() {
    g_engine.CheckDevice();  // выдернули/вставили наушники — переподключиться и играть дальше
    g_metro.Check();
    if (g_engine.TakeEnded()) g_paused = false;
    double pos = g_engine.PositionSec();
    ShowPosition(pos);
    if (g_track && !g_cueDragging) SetVal(g_cue, std::clamp(int(pos * kFps), g_startF, g_endF));
    RefreshState();
}

// ---------- обновления (сами запросы — в update.cpp) ----------

void CheckForUpdates(bool manual) {
    if (g_updateBusy) {
        if (manual) MessageBoxW(g_wnd, L"Обновление уже проверяется или скачивается.", kAppName, MB_ICONINFORMATION);
        return;
    }
    g_updateBusy = true;
    HWND wnd = g_wnd;
    std::thread([wnd, manual] {
        auto* info = new UpdateInfo{{}, {}, manual};
        info->error = upd::FetchLatest(info->release);
        if (!PostMessageW(wnd, WM_APP_UPDATE_INFO, 0, LPARAM(info))) delete info;
    }).detach();
}

std::wstring ShortNotes(std::wstring s) {
    while (!s.empty() && (s.back() == L'\n' || s.back() == L'\r' || s.back() == L' ')) s.pop_back();
    s.erase(std::remove(s.begin(), s.end(), L'\r'), s.end());
    if (s.size() > 1200) s = s.substr(0, 1200) + L"…";
    return s;
}

void StartDownload(const upd::Release& r) {
    g_updateBusy = true;
    g_updateStatus = L"Downloading update...";
    RefreshState();
    HWND wnd = g_wnd;
    std::thread([wnd, r] {
        int last = -1;
        auto progress = [wnd, &last](unsigned long long got, unsigned long long total) {
            int pct = total ? int(got * 100 / total) : -1;
            if (pct != last) {
                last = pct;
                PostMessageW(wnd, WM_APP_UPDATE_PROGRESS, WPARAM(pct), 0);
            }
            return true;
        };
        auto* done = new UpdateDone{r, upd::NewExePath(), {}};
        done->error = upd::Download(r, done->path, progress);
        if (!PostMessageW(wnd, WM_APP_UPDATE_DONE, 0, LPARAM(done))) delete done;
    }).detach();
}

void OnUpdateInfo(UpdateInfo* raw) {
    std::unique_ptr<UpdateInfo> info(raw);
    g_updateBusy = false;
    const upd::Release& r = info->release;
    std::wstring mine = upd::CurrentVersion();
    if (!info->error.empty()) {  // при запуске молчим: нет сети — не беда
        if (info->manual)
            MessageBoxW(g_wnd, (L"Не удалось проверить обновления.\n\n" + info->error).c_str(), kAppName, MB_ICONWARNING);
        return;
    }
    if (upd::CompareVersions(r.tag, mine) <= 0) {
        if (info->manual)
            MessageBoxW(g_wnd, (L"У вас последняя версия: " + mine + L".").c_str(), kAppName, MB_ICONINFORMATION);
        return;
    }
    if (!info->manual && ReadStr(L"skipversion") == r.tag) return;
    if (r.url.empty()) {
        if (info->manual)
            MessageBoxW(g_wnd, (L"Вышла версия " + r.tag + L", но в выпуске нет файла программы.\n" + r.page).c_str(),
                        kAppName, MB_ICONWARNING);
        return;
    }
    std::wstring text = L"Вышла новая версия " + r.tag + L" (у вас " + mine + L").\n\n";
    std::wstring notes = ShortNotes(r.notes);
    if (!notes.empty()) text += L"Что нового:\n" + notes + L"\n\n";
    text += L"Обновить сейчас? Программа перезапустится и откроет ту же песню.";
    if (!info->manual) text += L"\n\n«Нет» — больше не напоминать об этой версии (проверить можно в Help).";
    if (MessageBoxW(g_wnd, text.c_str(), kAppName, MB_YESNO | MB_ICONINFORMATION) != IDYES) {
        if (!info->manual) WriteStr(L"skipversion", r.tag);
        return;
    }
    StartDownload(r);
}

void OnUpdateDone(UpdateDone* raw) {
    std::unique_ptr<UpdateDone> done(raw);
    g_updateBusy = false;
    g_updateStatus.clear();
    RefreshState();
    std::wstring err = done->error;
    if (err.empty()) {
        SaveSettings();
        std::wstring args;
        if (g_track) args = L" \"" + g_track->path + L"\"";
        err = upd::InstallAndRestart(done->path, args);
        if (err.empty()) {
            DestroyWindow(g_wnd);  // новая копия ждёт, пока эта закроется
            return;
        }
    }
    std::wstring text = L"Обновить не получилось.\n\n" + err;
    if (done->release.page.rfind(L"https://", 0) == 0) {  // открываем только веб-страницу, не что попало
        text += L"\n\nОткрыть страницу выпуска, чтобы скачать вручную?";
        if (MessageBoxW(g_wnd, text.c_str(), kAppName, MB_YESNO | MB_ICONWARNING) == IDYES)
            ShellExecuteW(g_wnd, L"open", done->release.page.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    } else {
        MessageBoxW(g_wnd, text.c_str(), kAppName, MB_ICONWARNING);
    }
}

HMENU BuildMenu() {
    HMENU bar = CreateMenu(), file = CreatePopupMenu(), edit = CreatePopupMenu(), opt = CreatePopupMenu(),
          help = CreatePopupMenu();
    AppendMenuW(file, MF_STRING, IDM_OPEN, L"&Open...\tCtrl+O");
    AppendMenuW(file, MF_STRING, IDM_L_REMOVE, L"&Remove from List\tDel");
    AppendMenuW(file, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(file, MF_STRING, IDM_EXIT, L"E&xit");
    AppendMenuW(edit, MF_STRING, IDM_MARK_START, L"Mark &Start Position\tNum 5");
    AppendMenuW(edit, MF_STRING, IDM_MARK_END, L"Mark &End Position\tNum 2");
    AppendMenuW(edit, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(edit, MF_STRING, IDM_LOOP, L"&Loop\tL");
    AppendMenuW(edit, MF_STRING, IDM_STEREO, L"S&tereo\tS");
    AppendMenuW(edit, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(edit, MF_STRING, IDM_CLEAR, L"&Clear Presets\tCtrl+L");
    AppendMenuW(opt, MF_STRING, IDM_LIGHT, L"&Light Theme");
    AppendMenuW(opt, MF_STRING, IDM_DARK, L"&Dark Theme");
    AppendMenuW(opt, MF_STRING, IDM_SYSTEM, L"Theme as in &Windows");
    AppendMenuW(opt, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(opt, MF_STRING, IDM_SHOWMETRO, L"Show &Metronome");
    AppendMenuW(opt, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(opt, MF_STRING, IDM_AUTOUPDATE, L"Check for Updates at &Startup");
    AppendMenuW(help, MF_STRING, IDM_KEYS, L"&Keyboard Shortcuts");
    AppendMenuW(help, MF_STRING, IDM_UPDATE, L"Check for &Updates...");
    AppendMenuW(help, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(help, MF_STRING, IDM_ABOUT, L"&About");
    AppendMenuW(bar, MF_POPUP, UINT_PTR(file), L"&File");
    AppendMenuW(bar, MF_POPUP, UINT_PTR(edit), L"&Edit");
    AppendMenuW(bar, MF_POPUP, UINT_PTR(opt), L"&Options");
    AppendMenuW(bar, MF_POPUP, UINT_PTR(help), L"&Help");
    return bar;
}

void OnMenuCommand(int id) {
    switch (id) {
        case IDM_OPEN: OnOpen(); break;
        case IDM_EXIT: DestroyWindow(g_wnd); break;
        case IDM_MARK_START: MarkStart(); break;
        case IDM_MARK_END: MarkEnd(); break;
        case IDM_LOOP: ToggleLoop(); break;
        case IDM_STEREO: ToggleStereo(); break;
        case IDM_CLEAR: ClearPresets(); break;
        case IDM_L_REMOVE: RemoveFromList(int(SendMessageW(g_list, LB_GETCURSEL, 0, 0))); break;
        case IDM_UPDATE: CheckForUpdates(true); break;
        case IDM_AUTOUPDATE:
            g_autoUpdate = !g_autoUpdate;
            WriteInt(L"autoupdate", g_autoUpdate);
            break;
        case IDM_SHOWMETRO:
            ShowMetronome(!g_showMetro);
            WriteInt(L"showmetro", g_showMetro);
            break;
        case IDM_LIGHT:
        case IDM_DARK:
        case IDM_SYSTEM:
            g_themeMode = id - IDM_LIGHT;
            ApplyTheme();
            WriteInt(L"theme", g_themeMode);
            break;
        case IDM_KEYS:
            MessageBoxW(g_wnd,
                        L"Пробел — пауза / продолжить\n"
                        L"Ctrl+O — открыть файл\n"
                        L"L — петля, S — стерео/моно\n"
                        L"M — метроном, T — настучать темп\n\n"
                        L"0…9 — вызвать пресет, Ctrl+0…9 — запомнить, Ctrl+L — стереть пресеты песни\n\n"
                        L"Num 5 / Num 2 — отметить начало / конец участка\n"
                        L"Num 4 / Num 6 — начало участка −/+ 1 с (с Ctrl — на кадр)\n"
                        L"Num 1 / Num 3 — конец участка −/+ 1 с (с Ctrl — на кадр)\n"
                        L"Num + / Num − — скорость ±1%\n"
                        L"Num * / Num / — тон ± полутон (с Shift — цент)\n\n"
                        L"Ползунки: стрелка — мелкий шаг, щелчок мимо бегунка — крупный, колесо мыши — мелкий.\n"
                        L"Ctrl + щелчок по ползунку — сброс (эквалайзер: Ctrl+Shift — все полосы).\n"
                        L"Поля Min/Sec/Frame: щёлкнуть и набрать число, Enter.",
                        kAppName, MB_ICONINFORMATION);
            break;
        case IDM_ABOUT:
            MessageBoxW(g_wnd,
                        L"Amazing Slow Downer by TimSM\nВерсия " ASD_VERSION_STR L"\n\n"
                        L"Замедление и ускорение без смены тона, сдвиг тональности, петля, пресеты,\n"
                        L"микс каналов, эквалайзер, караоке.\n\n"
                        L"Slow Down Type IV — Rubber Band R3 (лучший)\n"
                        L"Slow Down Type III — Signalsmith Stretch\n"
                        L"Slow Down Type II — Rubber Band R2 (лёгкий)\n\n"
                        L"Rubber Band Library — GPL v2, (c) Particular Programs Ltd\n"
                        L"Signalsmith Stretch — MIT License, (c) Geraint Luff / Signalsmith Audio\n"
                        L"miniaudio — (c) David Reid, public domain / MIT-0\n"
                        L"stb_vorbis — Sean Barrett, public domain",
                        kAppName, MB_ICONINFORMATION);
            break;
    }
}

void OnControl(int id, int code) {
    if (id >= IDC_SPIN0 && id < IDC_SPIN0 + 6) {
        OnSpin(id - IDC_SPIN0, code);
        return;
    }
    switch (id) {
        case IDC_OPEN: OnOpen(); break;
        case IDC_PLAY: OnPlay(); break;
        case IDC_PAUSE: OnPauseContinue(); break;
        case IDC_STOP: OnStop(); break;
        case IDC_STARTPT: MarkStart(); break;
        case IDC_ENDPT: MarkEnd(); break;
        case IDC_TYPE: OnTypeMenu(); break;
        case IDC_METRO: SwitchMetronome(Val(g_metroCk) != 0); break;
        case IDC_TAP: OnTap(); break;
        case IDC_METER: OnMeterMenu(); break;
        case IDC_SOUND: OnSoundMenu(); break;
        case IDC_BPM:
            if (code == ui::kSpinTyped) g_bpm = Val(g_bpmSpin);
            else if (code == ui::kSpinInc) ++g_bpm;
            else if (code == ui::kSpinDec) --g_bpm;
            else break;
            ApplyMetronome();
            break;
        case IDC_LOOP: g_loopOn = Val(g_loopCk) != 0; ApplyChecks(); break;
        case IDC_EQON: g_eqEnabled = Val(g_eqOn) != 0; ApplyChecks(); break;
        case IDC_KA: g_karaoke = Val(g_ka) != 0; ApplyChecks(); break;
        case IDC_ST: g_stereo = Val(g_st) != 0; ApplyChecks(); break;
        case IDC_LIST: {
            // один щелчок — открыть песню (если что-то играло — сразу играть её); двойной — открыть и играть
            int i = int(SendMessageW(g_list, LB_GETCURSEL, 0, 0));
            if (i < 0) break;
            if (code == LBN_SELCHANGE) {
                if (g_loading ? i != g_loadIndex : (i != g_current || !g_track)) StartLoad(i, g_engine.IsPlaying());
            } else if (code == LBN_DBLCLK) {
                PlayFromList(i);
            }
            break;
        }
    }
}

void DrawListItem(const DRAWITEMSTRUCT* di) {
    const Theme& t = ui::Colors();
    RECT r = di->rcItem;
    if (di->itemID == UINT(-1)) {
        FillRect(di->hDC, &r, ui::Brush(t.field));
        return;
    }
    // Выбранная/текущая песня — серая подсветка фона (синюю Тим просил убрать)
    // только выбранная: подсветка переезжает сразу по щелчку, не ждёт, пока новый трек загрузится
    // щелчок по пустому месту снимает выделение — тогда подсветки нет вовсе
    bool mark = (di->itemState & ODS_SELECTED) != 0;
    FillRect(di->hDC, &r, ui::Brush(mark ? t.selBg : t.field));
    int len = int(SendMessageW(g_list, LB_GETTEXTLEN, di->itemID, 0));
    std::wstring text(size_t(std::max(len, 0)) + 1, L'\0');
    SendMessageW(g_list, LB_GETTEXT, di->itemID, LPARAM(text.data()));
    SetBkMode(di->hDC, TRANSPARENT);
    SetTextColor(di->hDC, mark ? t.selText : t.fieldText);
    HGDIOBJ of = SelectObject(di->hDC, g_font);
    r.left += S(5);
    r.right -= S(4);
    DrawTextW(di->hDC, text.c_str(), -1, &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    SelectObject(di->hDC, of);
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    LRESULT menuResult;
    if (ui::MenuBarMessage(hwnd, msg, wp, lp, &menuResult)) return menuResult;
    switch (msg) {
        case WM_CREATE:
            g_wnd = hwnd;
            CreateControls();
            ApplySpeed();
            ApplyPitch();
            ApplyMix();
            ApplyVolume();
            for (int i = 0; i < Engine::kEqBands; ++i) ApplyEq(i);
            ApplyChecks();
            ApplyType();
            ApplyMetronome();
            if (!g_showMetro) ShowMetronome(false);
            RefreshState();
            ApplyTheme();
            DragAcceptFiles(hwnd, TRUE);
            SetTimer(hwnd, kUiTimer, 30, nullptr);
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT:
            ui::Buffered(hwnd, PaintMain);
            return 0;
        case WM_LBUTTONDOWN:
            SetFocus(hwnd);  // щелчок по пустому месту убирает курсор из полей ввода
            return 0;
        case WM_COMMAND:
            if (lp == 0) OnMenuCommand(LOWORD(wp));
            else OnControl(LOWORD(wp), HIWORD(wp));
            return 0;
        case WM_HSCROLL:
            OnSlider(HWND(lp), LOWORD(wp));
            return 0;
        case WM_INITMENUPOPUP: {
            HMENU m = HMENU(wp);
            CheckMenuItem(m, IDM_LOOP, MF_BYCOMMAND | (g_loopOn ? MF_CHECKED : MF_UNCHECKED));
            CheckMenuItem(m, IDM_STEREO, MF_BYCOMMAND | (g_stereo ? MF_CHECKED : MF_UNCHECKED));
            CheckMenuItem(m, IDM_AUTOUPDATE, MF_BYCOMMAND | (g_autoUpdate ? MF_CHECKED : MF_UNCHECKED));
            CheckMenuItem(m, IDM_SHOWMETRO, MF_BYCOMMAND | (g_showMetro ? MF_CHECKED : MF_UNCHECKED));
            CheckMenuRadioItem(m, IDM_LIGHT, IDM_SYSTEM, IDM_LIGHT + g_themeMode, MF_BYCOMMAND);
            UINT en = MF_BYCOMMAND | (g_track ? MF_ENABLED : MF_GRAYED);
            for (int id : {IDM_MARK_START, IDM_MARK_END, IDM_CLEAR}) EnableMenuItem(m, id, en);
            bool sel = SendMessageW(g_list, LB_GETCURSEL, 0, 0) >= 0;
            EnableMenuItem(m, IDM_L_REMOVE, MF_BYCOMMAND | (sel ? MF_ENABLED : MF_GRAYED));
            return 0;
        }
        case WM_MEASUREITEM: {
            auto* mi = reinterpret_cast<MEASUREITEMSTRUCT*>(lp);
            if (mi->CtlID == IDC_LIST) {
                mi->itemHeight = S(20);
                return TRUE;
            }
            break;
        }
        case WM_DRAWITEM: {
            auto* di = reinterpret_cast<DRAWITEMSTRUCT*>(lp);
            if (di->CtlID == IDC_LIST) {
                DrawListItem(di);
                return TRUE;
            }
            break;
        }
        case WM_CONTEXTMENU:
            if (HWND(wp) == g_list) {
                OnListMenu(lp);
                return 0;
            }
            break;
        case WM_CTLCOLORLISTBOX:
            return LRESULT(ui::Brush(ui::Colors().field));
        case WM_CTLCOLOREDIT:
            SetTextColor(HDC(wp), ui::Colors().fieldText);
            SetBkColor(HDC(wp), ui::Colors().field);
            return LRESULT(ui::Brush(ui::Colors().field));
        case WM_SETTINGCHANGE:
            if (g_themeMode == 2 && lp && wcscmp(reinterpret_cast<const wchar_t*>(lp), L"ImmersiveColorSet") == 0)
                ApplyTheme();
            break;
        case WM_DROPFILES: {
            HDROP drop = HDROP(wp);
            std::vector<std::wstring> paths;
            UINT n = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
            for (UINT i = 0; i < n; ++i) {
                wchar_t p[MAX_PATH * 4];
                if (DragQueryFileW(drop, i, p, UINT(std::size(p)))) paths.push_back(p);
            }
            DragFinish(drop);
            if (!paths.empty()) StartLoad(AddFiles(paths), false);
            return 0;
        }
        case WM_APP_LOADED:
            OnLoaded(reinterpret_cast<LoadResult*>(lp));
            return 0;
        case WM_APP_LOAD_DONE:
            OnLoadDone();
            return 0;
        case WM_APP_UPDATE_INFO:
            OnUpdateInfo(reinterpret_cast<UpdateInfo*>(lp));
            return 0;
        case WM_APP_UPDATE_PROGRESS: {
            int pct = int(wp);
            g_updateStatus = L"Downloading update...";
            if (pct >= 0) g_updateStatus += L" " + std::to_wstring(pct) + L"%";
            RefreshState();
            return 0;
        }
        case WM_APP_UPDATE_DONE:
            OnUpdateDone(reinterpret_cast<UpdateDone*>(lp));
            return 0;
        case WM_TIMER:
            if (wp == kUiTimer) OnTimer();
            if (wp == kSaveTimer) AutoSave();
            return 0;
        case WM_DESTROY:
            KillTimer(hwnd, kUiTimer);
            KillTimer(hwnd, kSaveTimer);
            g_metro.Stop();
            g_engine.Shutdown();
            SaveSettings();
            SavePlaylist();
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// Клавиши работают, где бы ни стоял фокус; в поле комментария и в полях Min/Sec/Frame — отключены.
bool HandleKey(const MSG& m) {
    if (m.message != WM_KEYDOWN && m.message != WM_KEYUP && m.message != WM_CHAR) return false;
    if (m.hwnd != g_wnd && !IsChild(g_wnd, m.hwnd)) return false;
    HWND focus = GetFocus();
    if (focus == g_comment) {
        if (m.message == WM_KEYDOWN && (m.wParam == VK_RETURN || m.wParam == VK_ESCAPE)) {
            SetFocus(g_wnd);
            return true;
        }
        return false;
    }
    for (HWND s : g_spin)
        if (focus == s) return false;
    if (focus == g_bpmSpin) return false;

    WPARAM k = m.wParam;
    if (k == VK_SPACE) {
        if (m.message == WM_KEYDOWN && !(m.lParam & (1 << 30))) OnPauseContinue();
        return true;
    }
    if (m.message != WM_KEYDOWN) return false;
    bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0;
    switch (k) {
        case VK_DELETE: RemoveFromList(int(SendMessageW(g_list, LB_GETCURSEL, 0, 0))); return true;
        case VK_NUMPAD5: MarkStart(); return true;
        case VK_NUMPAD2: MarkEnd(); return true;
        case VK_NUMPAD4: SetStart(g_startF - (ctrl ? 1 : kFps)); return true;
        case VK_NUMPAD6: SetStart(g_startF + (ctrl ? 1 : kFps)); return true;
        case VK_NUMPAD1: SetEnd(g_endF - (ctrl ? 1 : kFps)); return true;
        case VK_NUMPAD3: SetEnd(g_endF + (ctrl ? 1 : kFps)); return true;
        case VK_ADD: OnSlider(g_speed, ui::kInc); return true;
        case VK_SUBTRACT: OnSlider(g_speed, ui::kDec); return true;
        case VK_MULTIPLY: g_pitchCents += shift ? 1 : 100; ApplyPitch(); return true;
        case VK_DIVIDE: g_pitchCents -= shift ? 1 : 100; ApplyPitch(); return true;
    }
    if (k >= '0' && k <= '9' && !shift) {
        if (ctrl) StorePreset(int(k - '0'));
        else RecallPreset(int(k - '0'));
        return true;
    }
    if (ctrl && k == 'O') {
        OnOpen();
        return true;
    }
    if (ctrl && k == 'L') {
        ClearPresets();
        return true;
    }
    if (ctrl) return false;
    if (k == 'L') {
        ToggleLoop();
        return true;
    }
    if (g_showMetro && k == 'M') {
        if (!(m.lParam & (1 << 30))) SwitchMetronome(!g_metro.IsOn());
        return true;
    }
    if (g_showMetro && k == 'T') {
        if (!(m.lParam & (1 << 30))) OnTap();
        return true;
    }
    if (k == 'S') {
        ToggleStereo();
        return true;
    }
    return false;
}

}  // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show) {
    g_inst = inst;
    // «--updated <pid> [файлы]» — нас запустила прошлая версия после обновления
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    int firstFile = 1;
    bool updated = false;
    if (argv && argc > 2 && wcscmp(argv[1], L"--updated") == 0) {
        upd::FinishUpdate(wcstoul(argv[2], nullptr, 10));  // ждём, пока старая закроется и сохранит настройки
        updated = true;
        firstFile = 3;
    } else {
        upd::CleanupOld();
    }

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_SYSTEM_AWARE);
    int dpi = int(GetDpiForSystem());
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX icc{sizeof icc, ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&icc);
    Gdiplus::GdiplusStartupInput gsi;
    Gdiplus::GdiplusStartup(&g_gdiplus, &gsi, nullptr);

    g_font = CreateFontW(-MulDiv(11, dpi, 72), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                         CLEARTYPE_QUALITY, 0, L"Segoe UI");
    g_fontSym = CreateFontW(-MulDiv(13, dpi, 72), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                            CLEARTYPE_QUALITY, 0, L"Segoe UI Symbol");
    ui::Init(inst, dpi, g_font, g_fontSym);
    LoadSettings();

    WNDCLASSEXW wc{sizeof wc};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"TimSmSlowDowner";
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));  // картинка TimSM из res/app.ico
    wc.hIconSm = HICON(LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                                  GetSystemMetrics(SM_CYSMICON), 0));
    RegisterClassExW(&wc);

    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    RECT rc{0, 0, S(kW), S(kH + kStatusH)};
    AdjustWindowRectEx(&rc, style, TRUE, 0);
    HWND wnd = CreateWindowExW(0, wc.lpszClassName, kAppName, style, CW_USEDEFAULT, CW_USEDEFAULT,
                               rc.right - rc.left, rc.bottom - rc.top, nullptr, BuildMenu(), inst, nullptr);
    ShowWindow(wnd, show);
    UpdateWindow(wnd);

    // прошлый список песен (без автозапуска звука)
    {
        std::vector<std::wstring> saved;
        int pick = LoadPlaylist(saved);
        if (!saved.empty()) {
            AddFiles(saved);
            if (pick >= 0 && !(argv && argc > firstFile)) StartLoad(pick, false);
        }
    }
    AutoSave();  // запомнить, с чего начали
    SetTimer(wnd, kSaveTimer, 1000, nullptr);
    // файлы из командной строки (перетащили на ярлык) — добавляются к списку и открываются
    if (argv && argc > firstFile) {
        std::vector<std::wstring> paths(argv + firstFile, argv + argc);
        StartLoad(AddFiles(paths), false);
    }
    if (argv) LocalFree(argv);
    if (updated) {
        MessageBoxW(wnd, (std::wstring(L"Готово: программа обновлена до версии ") + upd::CurrentVersion() + L".").c_str(),
                    kAppName, MB_ICONINFORMATION);
    } else if (g_autoUpdate) {
        CheckForUpdates(false);
    }

    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0)) {
        if (HandleKey(m)) continue;
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    Gdiplus::GdiplusShutdown(g_gdiplus);
    CoUninitialize();
    return 0;
}
