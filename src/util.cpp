#include "common.h"

#include <shlobj.h>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <algorithm>

// ---------------- 编码转换 ----------------

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    if (n <= 0) return L"";
    std::wstring w;
    w.resize((size_t)n);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}

std::string WideToUtf8(const std::wstring& s) {
    if (s.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return "";
    std::string a;
    a.resize((size_t)n);
    WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), &a[0], n, nullptr, nullptr);
    return a;
}

// GBK（中文 ANSI 代码页）：千千静听等老播放器读取的编码
std::string WideToGbk(const std::wstring& s) {
    if (s.empty()) return "";
    int n = WideCharToMultiByte(936, 0, s.c_str(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return WideToUtf8(s);
    std::string a;
    a.resize((size_t)n);
    WideCharToMultiByte(936, 0, s.c_str(), (int)s.size(), &a[0], n, nullptr, nullptr);
    return a;
}

std::wstring GbkToWide(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(936, 0, s.c_str(), (int)s.size(), nullptr, 0);
    if (n <= 0) return L"";
    std::wstring w;
    w.resize((size_t)n);
    MultiByteToWideChar(936, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}

std::wstring TrimW(const std::wstring& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == L' ' || s[a] == L'\t' || s[a] == L'\r' || s[a] == L'\n')) a++;
    while (b > a && (s[b - 1] == L' ' || s[b - 1] == L'\t' || s[b - 1] == L'\r' || s[b - 1] == L'\n')) b--;
    return s.substr(a, b - a);
}

std::string TrimA(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) a++;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) b--;
    return s.substr(a, b - a);
}

std::vector<std::string> SplitLines(const std::string& s) {
    std::vector<std::string> out;
    size_t i = 0;
    while (i <= s.size()) {
        size_t j = s.find('\n', i);
        if (j == std::string::npos) j = s.size();
        std::string line = s.substr(i, j - i);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        out.push_back(line);
        if (j == s.size()) break;
        i = j + 1;
    }
    return out;
}

std::wstring FormatTime(int64_t ms) {
    if (ms < 0) ms = 0;
    int64_t sec = ms / 1000;
    wchar_t buf[32];
    swprintf(buf, 32, L"%02d:%02d", (int)(sec / 60), (int)(sec % 60));
    return buf;
}

std::string FormatSize(int64_t bytes) {
    char buf[48];
    if (bytes < 1024) {
        snprintf(buf, sizeof(buf), "%lld B", (long long)bytes);
    } else if (bytes < 1024 * 1024) {
        snprintf(buf, sizeof(buf), "%.0f KB", bytes / 1024.0);
    } else {
        snprintf(buf, sizeof(buf), "%.1f MB", bytes / 1048576.0);
    }
    return buf;
}

std::wstring SanitizeFileName(const std::wstring& s) {
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t c : s) {
        if (c == L'\\' || c == L'/' || c == L':' || c == L'*' || c == L'?' || c == L'"' ||
            c == L'<' || c == L'>' || c == L'|' || c < 32)
            out.push_back(L'_');
        else
            out.push_back(c);
    }
    out = TrimW(out);
    while (!out.empty() && (out.back() == L'.' || out.back() == L' ')) out.pop_back();
    if (out.size() > 90) out.resize(90);
    if (out.empty()) out = L"未命名";
    return out;
}

// ---------------- Java URLEncoder ----------------

std::string UrlEncodeJava(const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size() * 2);
    for (unsigned char c : s) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' ||
            c == '_' || c == '.' || c == '*') {
            out.push_back((char)c);
        } else if (c == ' ') {
            out.push_back('+');
        } else {
            out.push_back('%');
            out.push_back(hex[c >> 4]);
            out.push_back(hex[c & 15]);
        }
    }
    return out;
}

// ---------------- Base64 ----------------

std::string Base64Encode(const std::string& in) {
    static const char* tbl = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((in.size() + 2) / 3 * 4);
    size_t i = 0;
    while (i + 2 < in.size()) {
        unsigned v = ((unsigned char)in[i] << 16) | ((unsigned char)in[i + 1] << 8) | (unsigned char)in[i + 2];
        out.push_back(tbl[(v >> 18) & 63]);
        out.push_back(tbl[(v >> 12) & 63]);
        out.push_back(tbl[(v >> 6) & 63]);
        out.push_back(tbl[v & 63]);
        i += 3;
    }
    if (i + 1 == in.size()) {
        unsigned v = (unsigned char)in[i] << 16;
        out.push_back(tbl[(v >> 18) & 63]);
        out.push_back(tbl[(v >> 12) & 63]);
        out.push_back('=');
        out.push_back('=');
    } else if (i + 2 == in.size()) {
        unsigned v = ((unsigned char)in[i] << 16) | ((unsigned char)in[i + 1] << 8);
        out.push_back(tbl[(v >> 18) & 63]);
        out.push_back(tbl[(v >> 12) & 63]);
        out.push_back(tbl[(v >> 6) & 63]);
        out.push_back('=');
    }
    return out;
}

std::string Base64Decode(const std::string& in) {
    static int map[256];
    static bool init = false;
    if (!init) {
        for (int i = 0; i < 256; i++) map[i] = -1;
        const char* tbl = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        for (int i = 0; i < 64; i++) map[(unsigned char)tbl[i]] = i;
        init = true;
    }
    std::string out;
    unsigned val = 0;
    int bits = 0;
    for (unsigned char c : in) {
        if (c == '=') break;
        int d = map[c];
        if (d < 0) continue;
        val = (val << 6) | (unsigned)d;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back((char)((val >> bits) & 0xFF));
        }
    }
    return out;
}

// ---------------- WinHTTP ----------------

static std::wstring AsciiToWide(const char* s) {
    if (!s || !*s) return L"";
    return Utf8ToWide(s);
}

std::string HttpGetA(const std::wstring& url, const char* ua, int timeoutMs, DWORD* statusOut) {
    if (statusOut) *statusOut = 0;
    std::string body;
    URL_COMPONENTS uc;
    memset(&uc, 0, sizeof(uc));
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256], path[4096];
    uc.lpszHostName = host;
    uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = 4096;
    if (!WinHttpCrackUrl(url.c_str(), (DWORD)url.size(), 0, &uc)) return body;

    std::wstring uaStr = AsciiToWide(ua && *ua ? ua : "kwplayerhd_ar_4.3.0.9");
    HINTERNET ses = WinHttpOpen(uaStr.c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                                WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses) return body;
    // 兼容 Win7：显式允许 TLS 1.0/1.1/1.2
    DWORD protos = 0x00000A80;
    WinHttpSetOption(ses, WINHTTP_OPTION_SECURE_PROTOCOLS, &protos, sizeof(protos));
    WinHttpSetTimeouts(ses, timeoutMs > 0 ? timeoutMs : 8000, timeoutMs > 0 ? timeoutMs : 8000,
                       timeoutMs > 0 ? timeoutMs : 15000, timeoutMs > 0 ? timeoutMs : 30000);

    HINTERNET con = WinHttpConnect(ses, host, uc.nPort, 0);
    if (!con) {
        WinHttpCloseHandle(ses);
        return body;
    }
    DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    // 注意：uc.lpszUrlPath 不含 query，需要从完整 URL 里截取 path+query
    std::wstring fullPath;
    {
        const wchar_t* p = wcsstr(url.c_str(), L"://");
        if (p) {
            p += 3;
            const wchar_t* slash = wcschr(p, L'/');
            if (slash)
                fullPath = slash;
            else
                fullPath = L"/";
        }
    }
    HINTERNET req = WinHttpOpenRequest(con, L"GET", fullPath.c_str(), nullptr, WINHTTP_NO_REFERER,
                                       WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (req) {
        WinHttpAddRequestHeaders(req, L"Connection: close\r\n", (DWORD)-1L, WINHTTP_ADDREQ_FLAG_ADD);
        BOOL ok = WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, nullptr, 0, 0, 0);
        if (ok) ok = WinHttpReceiveResponse(req, nullptr);
        if (ok) {
            DWORD status = 0, len = sizeof(status);
            WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &len,
                                nullptr);
            if (statusOut) *statusOut = status;
            DWORD avail = 0;
            for (;;) {
                avail = 0;
                if (!WinHttpQueryDataAvailable(req, &avail)) break;
                if (avail == 0) break;
                char buf[16384];
                DWORD got = 0;
                if (avail > sizeof(buf)) avail = sizeof(buf);
                if (!WinHttpReadData(req, buf, avail, &got)) break;
                if (got == 0) break;
                body.append(buf, got);
            }
            // 剩余数据
            for (;;) {
                char buf[16384];
                DWORD got = 0;
                if (!WinHttpReadData(req, buf, sizeof(buf), &got) || got == 0) break;
                body.append(buf, got);
            }
        }
        WinHttpCloseHandle(req);
    }
    WinHttpCloseHandle(con);
    WinHttpCloseHandle(ses);
    return body;
}

std::wstring HttpGetW(const std::wstring& url, const char* ua, int timeoutMs, DWORD* status) {
    return Utf8ToWide(HttpGetA(url, ua, timeoutMs, status));
}

// ---------------- 配置（便携版：写在 exe 同目录） ----------------

std::wstring DirOfConfig() {
    wchar_t buf[MAX_PATH] = {0};
    GetModuleFileNameW(NULL, buf, MAX_PATH);
    std::wstring path = buf;
    size_t slash = path.find_last_of(L"\\/");
    if (slash != std::wstring::npos) path.resize(slash);
    CreateDirectoryW(path.c_str(), nullptr);
    return path;
}

std::wstring ConfigPath() { return DirOfConfig() + L"\\config.ini"; }

std::wstring LoadSetting(const wchar_t* key) {
    wchar_t buf[2048] = {0};
    GetPrivateProfileStringW(L"settings", key, L"", buf, 2048, ConfigPath().c_str());
    return buf;
}

void SaveSetting(const wchar_t* key, const std::wstring& val) {
    WritePrivateProfileStringW(L"settings", key, val.c_str(), ConfigPath().c_str());
}

// ---------------- 流式 HTTP GET ----------------

bool HttpStream::Open(const std::wstring& url, int64_t rangeStart, const wchar_t* ua) {
    URL_COMPONENTS uc;
    memset(&uc, 0, sizeof(uc));
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256] = {0};
    uc.lpszHostName = host;
    uc.dwHostNameLength = 256;
    if (!WinHttpCrackUrl(url.c_str(), (DWORD)url.size(), 0, &uc)) return false;
    ses = WinHttpOpen(ua, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses) return false;
    DWORD protos = 0x00000A80;
    WinHttpSetOption(ses, WINHTTP_OPTION_SECURE_PROTOCOLS, &protos, sizeof(protos));
    WinHttpSetTimeouts(ses, 8000, 8000, 8000, 8000);
    con = WinHttpConnect(ses, host, uc.nPort, 0);
    if (!con) return false;
    std::wstring path = L"/";
    {
        const wchar_t* p = wcsstr(url.c_str(), L"://");
        if (p) {
            p += 3;
            const wchar_t* slash = wcschr(p, L'/');
            if (slash) path = slash;
        }
    }
    DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    req = WinHttpOpenRequest(con, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!req) return false;
    WinHttpAddRequestHeaders(req, L"Connection: close\r\n", (DWORD)-1L, WINHTTP_ADDREQ_FLAG_ADD);
    if (rangeStart > 0) {
        wchar_t hdr[96];
        swprintf(hdr, 96, L"Range: bytes=%lld-\r\n", (long long)rangeStart);
        WinHttpAddRequestHeaders(req, hdr, (DWORD)-1L, WINHTTP_ADDREQ_FLAG_ADD);
    }
    if (!WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, nullptr, 0, 0, 0)) return false;
    if (!WinHttpReceiveResponse(req, nullptr)) return false;
    DWORD st = 0, sl = sizeof(st);
    if (WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &st, &sl, nullptr))
        status = st;
    DWORD clen = 0, cll = sizeof(clen);
    if (WinHttpQueryHeaders(req, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &clen, &cll,
                            nullptr))
        contentLen = (int64_t)clen;
    return true;
}

int HttpStream::Read(char* buf, int n) {
    if (!req) return -1;
    DWORD got = 0;
    if (!WinHttpReadData(req, buf, (DWORD)n, &got)) return -1;
    return (int)got;
}

void HttpStream::Close() {
    if (req) {
        WinHttpCloseHandle(req);
        req = nullptr;
    }
    if (con) {
        WinHttpCloseHandle(con);
        con = nullptr;
    }
    if (ses) {
        WinHttpCloseHandle(ses);
        ses = nullptr;
    }
}

// ---------------- 默认下载目录：系统「我的音乐」 ----------------

std::wstring DefaultMusicDir() {
    wchar_t buf[MAX_PATH] = {0};
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_MYMUSIC, NULL, 0, buf)) && buf[0]) {
        std::wstring dir = buf;
        CreateDirectoryW(dir.c_str(), NULL);
        return dir;
    }
    // 极少数被策略禁用的环境：退回 %USERPROFILE%\Music
    wchar_t up[MAX_PATH] = {0};
    GetEnvironmentVariableW(L"USERPROFILE", up, MAX_PATH);
    std::wstring dir = std::wstring(up) + L"\\Music";
    CreateDirectoryW(dir.c_str(), NULL);
    return dir;
}

// ---------------- LRC 解析 ----------------

static std::wstring TrimW2(const std::wstring& s) {
    size_t a = 0, b = s.size();
    while (a < b && iswspace(s[a])) a++;
    while (b > a && iswspace(s[b - 1])) b--;
    return s.substr(a, b - a);
}

std::vector<LrcLine> ParseLrc(const std::wstring& lrc) {
    std::vector<LrcLine> out;
    if (lrc.empty()) return out;
    std::wstring text = lrc;
    if (!text.empty() && text[0] == 0xFEFF) text.erase(0, 1);

    // [offset:±毫秒]：正数表示歌词提前，按 Java 版 LrcParser 语义处理（time += -offset）
    int offsetMs = 0;
    {
        std::wstring low = text;
        for (auto& c : low) c = (wchar_t)towlower(c);
        size_t p = low.find(L"[offset:");
        if (p != std::wstring::npos) {
            size_t e = low.find(L']', p);
            if (e != std::wstring::npos) {
                std::wstring v = TrimW2(low.substr(p + 8, e - p - 8));
                offsetMs = _wtoi(v.c_str());
            }
        }
    }

    for (auto& rawLine : SplitLines(WideToUtf8(text))) {
        std::wstring line = Utf8ToWide(rawLine);
        // 收集行首所有 [mm:ss(.xxx)] 时间戳
        std::vector<int64_t> times;
        size_t pos = 0;
        while (pos < line.size()) {
            while (pos < line.size() && iswspace(line[pos])) pos++;
            if (pos >= line.size() || line[pos] != L'[') break;
            size_t close = line.find(L']', pos);
            if (close == std::wstring::npos) break;
            std::wstring tag = line.substr(pos + 1, close - pos - 1);
            size_t c = tag.find(L':');
            if (c == std::wstring::npos) break;
            bool ok = true;
            for (size_t i = 0; i < c; i++)
                if (!iswdigit(tag[i])) ok = false;
            if (!ok || c == 0) break;
            int mm = _wtoi(tag.substr(0, c).c_str());
            std::wstring rest = tag.substr(c + 1);
            std::wstring secStr = rest, fracStr;
            size_t dot = rest.find(L'.');
            if (dot == std::wstring::npos) dot = rest.find(L',');
            if (dot != std::wstring::npos) {
                secStr = rest.substr(0, dot);
                fracStr = rest.substr(dot + 1);
            }
            for (auto ch : secStr)
                if (!iswdigit(ch)) ok = false;
            for (auto ch : fracStr)
                if (!iswdigit(ch)) ok = false;
            if (!ok || secStr.empty()) break;
            int ss = _wtoi(secStr.c_str());
            int ms = 0;
            if (!fracStr.empty()) {
                int v = _wtoi(fracStr.c_str());
                if (fracStr.size() == 1)
                    ms = v * 100;
                else if (fracStr.size() == 2)
                    ms = v * 10;
                else
                    ms = v;
            }
            times.push_back((int64_t)mm * 60000 + (int64_t)ss * 1000 + ms - offsetMs);
            pos = close + 1;
        }
        if (times.empty()) continue;   // 元信息行（[ti:] / [ar:] / 纯文本）丢弃
        std::wstring content = TrimW2(line.substr(pos));
        if (content.empty()) continue;
        for (int64_t t : times) {
            LrcLine l;
            l.timeMs = t < 0 ? 0 : t;
            l.text = content;
            out.push_back(l);
        }
    }
    std::stable_sort(out.begin(), out.end(),
                     [](const LrcLine& a, const LrcLine& b) { return a.timeMs < b.timeMs; });
    return out;
}

// ---------------- 轻量日志（%TEMP%\beibei-lite.log） ----------------

#include <cstdarg>

void Log(const wchar_t* fmt, ...) {
    static FILE* f = nullptr;
    if (!f) {
        wchar_t tmp[MAX_PATH] = {0};
        GetTempPathW(MAX_PATH, tmp);
        std::wstring path = std::wstring(tmp) + L"beibei-lite.log";
        f = _wfopen(path.c_str(), L"a, ccs=UTF-8");
        if (!f) return;
    }
    va_list ap;
    va_start(ap, fmt);
    wchar_t buf[2048];
    vswprintf(buf, 2048, fmt, ap);
    va_end(ap);
    fputws(buf, f);
    fputwc(L'\n', f);
    fflush(f);
}
