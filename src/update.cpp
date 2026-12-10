// Обновления через выпуски GitHub (см. update.h). Всё на встроенных в Windows WinHTTP и BCrypt.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>

#include <cstdlib>
#include <cstring>
#include <iterator>
#include <utility>
#include <vector>

#include "update.h"
#include "version.h"

#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "bcrypt.lib")

namespace upd {
namespace {

const char* kAssetName = "AmazingSlowDowner.exe";
const wchar_t* kUserAgent = L"AmazingSlowDowner/" ASD_VERSION_STR;
const wchar_t* kApiHeaders = L"Accept: application/vnd.github+json\r\nX-GitHub-Api-Version: 2022-11-28";

std::wstring Widen(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
    return w;
}

std::wstring ErrorText(DWORD e) {
    HMODULE mod = (e >= 12000 && e < 13000) ? GetModuleHandleW(L"winhttp.dll") : nullptr;
    wchar_t* buf = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_IGNORE_INSERTS |
                       (mod ? FORMAT_MESSAGE_FROM_HMODULE : FORMAT_MESSAGE_FROM_SYSTEM),
                   mod, e, 0, reinterpret_cast<LPWSTR>(&buf), 0, nullptr);
    std::wstring s = buf ? buf : L"";
    if (buf) LocalFree(buf);
    while (!s.empty() && (s.back() == L'\n' || s.back() == L'\r' || s.back() == L' ' || s.back() == L'.')) s.pop_back();
    return (s.empty() ? L"ошибка" : s) + L" (" + std::to_wstring(e) + L")";
}

// ---------- маленький разбор JSON: ровно столько, сколько отдаёт GitHub ----------

struct Json {
    enum Type { kNull, kBool, kNum, kStr, kArr, kObj } type = kNull;
    double num = 0;
    std::string str;
    std::vector<Json> arr;
    std::vector<std::pair<std::string, Json>> obj;

    const Json* Get(const char* key) const {
        if (type != kObj) return nullptr;
        for (const auto& kv : obj)
            if (kv.first == key) return &kv.second;
        return nullptr;
    }
    std::string Text(const char* key) const {
        const Json* j = Get(key);
        return j && j->type == kStr ? j->str : std::string();
    }
};

class JsonParser {
public:
    explicit JsonParser(const std::string& s) : p_(s.data()), e_(s.data() + s.size()) {}
    bool Parse(Json& out) {
        if (!Value(out, 0)) return false;
        Ws();
        return p_ == e_;
    }

private:
    const char *p_, *e_;

    void Ws() {
        while (p_ < e_ && (*p_ == ' ' || *p_ == '\t' || *p_ == '\n' || *p_ == '\r')) ++p_;
    }
    bool Lit(const char* w) {
        size_t n = std::strlen(w);
        if (size_t(e_ - p_) < n || std::memcmp(p_, w, n) != 0) return false;
        p_ += n;
        return true;
    }
    bool Value(Json& j, int depth) {
        if (depth > 64) return false;
        Ws();
        if (p_ >= e_) return false;
        switch (*p_) {
            case '{': return Object(j, depth);
            case '[': return Array(j, depth);
            case '"': j.type = Json::kStr; return String(j.str);
            case 't': j.type = Json::kBool; j.num = 1; return Lit("true");
            case 'f': j.type = Json::kBool; return Lit("false");
            case 'n': return Lit("null");
            default: return Number(j);
        }
    }
    bool Object(Json& j, int depth) {
        j.type = Json::kObj;
        ++p_;
        Ws();
        if (p_ < e_ && *p_ == '}') return ++p_, true;
        for (;;) {
            Ws();
            std::string key;
            if (p_ >= e_ || *p_ != '"' || !String(key)) return false;
            Ws();
            if (p_ >= e_ || *p_++ != ':') return false;
            j.obj.emplace_back(std::move(key), Json());
            if (!Value(j.obj.back().second, depth + 1)) return false;
            Ws();
            if (p_ >= e_) return false;
            char c = *p_++;
            if (c == '}') return true;
            if (c != ',') return false;
        }
    }
    bool Array(Json& j, int depth) {
        j.type = Json::kArr;
        ++p_;
        Ws();
        if (p_ < e_ && *p_ == ']') return ++p_, true;
        for (;;) {
            j.arr.emplace_back();
            if (!Value(j.arr.back(), depth + 1)) return false;
            Ws();
            if (p_ >= e_) return false;
            char c = *p_++;
            if (c == ']') return true;
            if (c != ',') return false;
        }
    }
    bool Number(Json& j) {
        const char* s = p_;
        while (p_ < e_ && ((*p_ >= '0' && *p_ <= '9') || *p_ == '-' || *p_ == '+' || *p_ == '.' || *p_ == 'e' || *p_ == 'E'))
            ++p_;
        if (p_ == s) return false;
        j.type = Json::kNum;
        j.num = std::strtod(std::string(s, p_).c_str(), nullptr);
        return true;
    }
    unsigned Hex4() {
        if (e_ - p_ < 4) return 0x110000;
        unsigned v = 0;
        for (int i = 0; i < 4; ++i) {
            char c = *p_++;
            v <<= 4;
            if (c >= '0' && c <= '9') v |= unsigned(c - '0');
            else if (c >= 'a' && c <= 'f') v |= unsigned(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= unsigned(c - 'A' + 10);
            else return 0x110000;
        }
        return v;
    }
    static void PutUtf8(std::string& o, unsigned cp) {
        if (cp < 0x80) {
            o += char(cp);
        } else if (cp < 0x800) {
            o += char(0xC0 | (cp >> 6));
            o += char(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            o += char(0xE0 | (cp >> 12));
            o += char(0x80 | ((cp >> 6) & 0x3F));
            o += char(0x80 | (cp & 0x3F));
        } else {
            o += char(0xF0 | (cp >> 18));
            o += char(0x80 | ((cp >> 12) & 0x3F));
            o += char(0x80 | ((cp >> 6) & 0x3F));
            o += char(0x80 | (cp & 0x3F));
        }
    }
    bool String(std::string& out) {
        ++p_;  // открывающая кавычка
        while (p_ < e_) {
            char c = *p_++;
            if (c == '"') return true;
            if (c != '\\') {
                out += c;
                continue;
            }
            if (p_ >= e_) return false;
            switch (char esc = *p_++) {
                case '"': case '\\': case '/': out += esc; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    unsigned cp = Hex4();
                    if (cp > 0xFFFF) return false;
                    if (cp >= 0xD800 && cp <= 0xDBFF && e_ - p_ >= 6 && p_[0] == '\\' && p_[1] == 'u') {
                        p_ += 2;
                        unsigned lo = Hex4();
                        if (lo < 0xDC00 || lo > 0xDFFF) return false;
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    }
                    PutUtf8(out, cp);
                    break;
                }
                default: return false;
            }
        }
        return false;
    }
};

// ---------- HTTP через WinHTTP (прокси берётся из настроек Windows) ----------

struct Handle {
    HINTERNET h;
    explicit Handle(HINTERNET v) : h(v) {}
    ~Handle() {
        if (h) WinHttpCloseHandle(h);
    }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    operator HINTERNET() const { return h; }
};

std::wstring NetError() { return L"Нет связи с сервером: " + ErrorText(GetLastError()); }

std::wstring HttpGet(const std::wstring& url, const wchar_t* headers, unsigned long long limit,
                     const Progress& progress, std::string& body, DWORD& status) {
    status = 0;
    body.clear();
    URL_COMPONENTS u{};
    u.dwStructSize = sizeof u;
    std::vector<wchar_t> host(256), path(4096), extra(4096);
    u.lpszHostName = host.data();
    u.dwHostNameLength = DWORD(host.size());
    u.lpszUrlPath = path.data();
    u.dwUrlPathLength = DWORD(path.size());
    u.lpszExtraInfo = extra.data();
    u.dwExtraInfoLength = DWORD(extra.size());
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &u)) return L"Неверный адрес: " + url;
    std::wstring hostS(u.lpszHostName, u.dwHostNameLength);
    std::wstring pathS = std::wstring(u.lpszUrlPath, u.dwUrlPathLength) + std::wstring(u.lpszExtraInfo, u.dwExtraInfoLength);

    Handle ses(WinHttpOpen(kUserAgent, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                           WINHTTP_NO_PROXY_BYPASS, 0));
    if (!ses) return NetError();
    WinHttpSetTimeouts(ses, 15000, 15000, 20000, 30000);
    Handle con(WinHttpConnect(ses, hostS.c_str(), u.nPort, 0));
    if (!con) return NetError();
    Handle req(WinHttpOpenRequest(con, L"GET", pathS.c_str(), nullptr, WINHTTP_NO_REFERER,
                                  WINHTTP_DEFAULT_ACCEPT_TYPES,
                                  u.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0));
    if (!req) return NetError();
    if (!WinHttpSendRequest(req, headers ? headers : WINHTTP_NO_ADDITIONAL_HEADERS, headers ? DWORD(-1) : 0,
                            WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(req, nullptr))
        return NetError();

    DWORD size = sizeof status;
    WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                        &status, &size, WINHTTP_NO_HEADER_INDEX);
    if (status != 200) return L"Сервер ответил кодом " + std::to_wstring(status);
    unsigned long long total = 0;
    wchar_t len[32];
    size = sizeof len;
    if (WinHttpQueryHeaders(req, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, len, &size,
                            WINHTTP_NO_HEADER_INDEX))
        total = _wcstoui64(len, nullptr, 10);

    for (;;) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(req, &avail)) return NetError();
        if (avail == 0) break;
        size_t old = body.size();
        if (old + avail > limit) return L"Слишком большой ответ сервера";
        body.resize(old + avail);
        DWORD got = 0;
        if (!WinHttpReadData(req, body.data() + old, avail, &got)) return NetError();
        body.resize(old + got);
        if (progress && !progress(body.size(), total)) return L"Отменено";
    }
    return {};
}

std::string Sha256Hex(const std::string& data) {
    std::string hex;
    BCRYPT_ALG_HANDLE alg = nullptr;
    if (!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0))) return hex;
    BCRYPT_HASH_HANDLE h = nullptr;
    unsigned char out[32];
    if (BCRYPT_SUCCESS(BCryptCreateHash(alg, &h, nullptr, 0, nullptr, 0, 0))) {
        if (BCRYPT_SUCCESS(BCryptHashData(h, PUCHAR(data.data()), ULONG(data.size()), 0)) &&
            BCRYPT_SUCCESS(BCryptFinishHash(h, out, sizeof out, 0))) {
            const char* d = "0123456789abcdef";
            for (unsigned char c : out) {
                hex += d[c >> 4];
                hex += d[c & 15];
            }
        }
        BCryptDestroyHash(h);
    }
    BCryptCloseAlgorithmProvider(alg, 0);
    return hex;
}

std::wstring ApiUrl() {
    wchar_t buf[1024];
    DWORD n = GetEnvironmentVariableW(L"ASD_UPDATE_API", buf, DWORD(std::size(buf)));
    if (n > 0 && n < std::size(buf)) return buf;
    if (sizeof(ASD_REPO) <= 1) return std::wstring();  // репозиторий ещё не задан — обновления выключены
    return L"https://api.github.com/repos/" ASD_REPO L"/releases/latest";
}

std::wstring ExePath() {
    std::vector<wchar_t> b(32768);
    DWORD n = GetModuleFileNameW(nullptr, b.data(), DWORD(b.size()));
    return std::wstring(b.data(), n);
}

// C:\x\AmazingSlowDowner.exe + «.new.exe» -> C:\x\AmazingSlowDowner.new.exe
std::wstring Sibling(const std::wstring& exe, const std::wstring& suffix) {
    size_t slash = exe.find_last_of(L"\\/"), dot = exe.find_last_of(L'.');
    bool hasExt = dot != std::wstring::npos && (slash == std::wstring::npos || dot > slash);
    return (hasExt ? exe.substr(0, dot) : exe) + suffix;
}

std::vector<int> VersionParts(const std::wstring& v) {
    std::vector<int> parts;
    size_t i = 0;
    while (i < v.size() && (v[i] == L'v' || v[i] == L'V' || v[i] == L' ')) ++i;
    while (i < v.size() && v[i] >= L'0' && v[i] <= L'9') {
        int n = 0;
        while (i < v.size() && v[i] >= L'0' && v[i] <= L'9') n = n * 10 + (v[i++] - L'0');
        parts.push_back(n);
        if (i < v.size() && v[i] == L'.') ++i;
        else break;
    }
    return parts;
}

}  // namespace

const wchar_t* CurrentVersion() { return L"" ASD_VERSION_STR; }

int CompareVersions(const std::wstring& a, const std::wstring& b) {
    std::vector<int> x = VersionParts(a), y = VersionParts(b);
    for (size_t i = 0; i < x.size() || i < y.size(); ++i) {
        int p = i < x.size() ? x[i] : 0, q = i < y.size() ? y[i] : 0;
        if (p != q) return p > q ? 1 : -1;
    }
    return 0;
}

std::wstring FetchLatest(Release& r) {
    r = Release{};
    std::wstring api = ApiUrl();
    if (api.empty()) return L"Обновления пока не настроены.";
    std::string body;
    DWORD status = 0;
    std::wstring err = HttpGet(api, kApiHeaders, 8ull << 20, nullptr, body, status);
    if (status == 404) return L"На GitHub пока нет ни одного выпуска программы.";
    if (status == 403 || status == 429) return L"GitHub временно ограничил проверки. Попробуйте через час.";
    if (!err.empty()) return err;
    Json j;
    if (!JsonParser(body).Parse(j) || j.type != Json::kObj) return L"GitHub прислал непонятный ответ.";
    r.tag = Widen(j.Text("tag_name"));
    r.page = Widen(j.Text("html_url"));
    r.notes = Widen(j.Text("body"));
    if (r.tag.empty() || VersionParts(r.tag).empty()) return L"В ответе GitHub нет номера версии.";
    if (const Json* assets = j.Get("assets"); assets && assets->type == Json::kArr) {
        for (const Json& a : assets->arr) {
            if (_stricmp(a.Text("name").c_str(), kAssetName) != 0) continue;
            r.url = Widen(a.Text("browser_download_url"));
            const Json* s = a.Get("size");
            r.size = s && s->type == Json::kNum && s->num > 0 ? (unsigned long long)s->num : 0;
            std::string d = a.Text("digest");
            if (d.rfind("sha256:", 0) == 0) r.sha256 = d.substr(7);
        }
    }
    return {};
}

std::wstring NewExePath() { return Sibling(ExePath(), L".new.exe"); }

std::wstring Download(const Release& r, const std::wstring& path, const Progress& progress) {
    if (r.url.empty()) return L"В выпуске нет файла AmazingSlowDowner.exe.";
    std::string body;
    DWORD status = 0;
    std::wstring err = HttpGet(r.url, L"Accept: application/octet-stream", 64ull << 20, progress, body, status);
    if (!err.empty()) return L"Обновление не скачалось. " + err;
    if (r.size && body.size() != r.size) return L"Обновление скачалось не целиком.";
    if (body.size() < 64 * 1024 || body[0] != 'M' || body[1] != 'Z') return L"Вместо программы скачалось что-то другое.";
    if (!r.sha256.empty() && _stricmp(Sha256Hex(body).c_str(), r.sha256.c_str()) != 0)
        return L"Контрольная сумма не совпала: файл повреждён при скачивании.";

    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE)
        return L"Нельзя записать файл рядом с программой (" + ErrorText(GetLastError()) +
               L").\nСкачайте новую версию вручную со страницы выпуска.";
    DWORD written = 0;
    BOOL ok = WriteFile(f, body.data(), DWORD(body.size()), &written, nullptr) && written == body.size();
    DWORD e = GetLastError();
    CloseHandle(f);
    if (!ok) {
        DeleteFileW(path.c_str());
        return L"Не удалось сохранить обновление: " + ErrorText(e);
    }
    return {};
}

std::wstring InstallAndRestart(const std::wstring& newExe, const std::wstring& extraArgs) {
    std::wstring exe = ExePath(), old = Sibling(exe, L".old.exe");
    DeleteFileW(old.c_str());
    if (GetFileAttributesW(old.c_str()) != INVALID_FILE_ATTRIBUTES)  // прошлая старая копия ещё занята
        old = Sibling(exe, L".old" + std::to_wstring(GetTickCount64()) + L".exe");
    if (!MoveFileExW(exe.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING))
        return L"Не удалось отодвинуть старую версию: " + ErrorText(GetLastError());
    if (!MoveFileExW(newExe.c_str(), exe.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DWORD e = GetLastError();
        MoveFileExW(old.c_str(), exe.c_str(), MOVEFILE_REPLACE_EXISTING);  // вернуть как было
        return L"Не удалось поставить новую версию: " + ErrorText(e);
    }
    std::wstring cmd = L"\"" + exe + L"\" --updated " + std::to_wstring(GetCurrentProcessId()) + extraArgs;
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        DWORD e = GetLastError();
        MoveFileExW(exe.c_str(), newExe.c_str(), MOVEFILE_REPLACE_EXISTING);  // откат
        MoveFileExW(old.c_str(), exe.c_str(), MOVEFILE_REPLACE_EXISTING);
        return L"Новая версия не запустилась: " + ErrorText(e);
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return {};
}

void FinishUpdate(unsigned long pid) {
    if (HANDLE p = OpenProcess(SYNCHRONIZE, FALSE, pid)) {
        WaitForSingleObject(p, 15000);
        CloseHandle(p);
    }
    CleanupOld();
}

void CleanupOld() {
    std::wstring exe = ExePath();
    std::wstring dir = exe.substr(0, exe.find_last_of(L"\\/") + 1);
    DeleteFileW(Sibling(exe, L".new.exe").c_str());
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileW(Sibling(exe, L".old*.exe").c_str(), &fd);
    if (f == INVALID_HANDLE_VALUE) return;
    do {
        DeleteFileW((dir + fd.cFileName).c_str());
    } while (FindNextFileW(f, &fd));
    FindClose(f);
}

}  // namespace upd
