#include "common.h"
#include <shellapi.h>
#include <shlobj.h>
#include <cctype>

std::wstring U8ToW(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring r((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &r[0], n);
    return r;
}

std::string WToU8(const std::wstring& s) {
    if (s.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    std::string r((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), &r[0], n, nullptr, nullptr);
    return r;
}

std::string Format(const char* fmt, ...) {
    va_list ap; va_start(ap, fmt);
    int n = vsnprintf(nullptr, 0, fmt, ap); va_end(ap);
    std::string r;
    if (n > 0) {
        r.resize((size_t)n + 1);
        va_start(ap, fmt);
        vsnprintf(&r[0], (size_t)n + 1, fmt, ap);
        va_end(ap);
        r.resize((size_t)n);
    }
    return r;
}

std::wstring FormatW(const wchar_t* fmt, ...) {
    va_list ap; va_start(ap, fmt);
    int n = _vsnwprintf(nullptr, 0, fmt, ap); va_end(ap);
    std::wstring r;
    if (n > 0) {
        r.resize((size_t)n + 1);
        va_start(ap, fmt);
        _vsnwprintf(&r[0], (size_t)n + 1, fmt, ap);
        va_end(ap);
        r.resize((size_t)n);
    }
    return r;
}

std::vector<std::string> Split(const std::string& s, char sep) {
    std::vector<std::string> r; size_t st = 0;
    for (size_t i = 0; i <= s.size(); i++) {
        if (i == s.size() || s[i] == sep) { r.push_back(s.substr(st, i - st)); st = i + 1; }
    }
    return r;
}

std::string Join(const std::vector<std::string>& v, const std::string& sep) {
    std::string r;
    for (size_t i = 0; i < v.size(); i++) { if (i) r += sep; r += v[i]; }
    return r;
}

std::string Trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (unsigned char)s[a] <= ' ') a++;
    while (b > a && (unsigned char)s[b - 1] <= ' ') b--;
    return s.substr(a, b - a);
}

std::string ToLower(std::string s) {
    for (auto& c : s) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    return s;
}

bool StartsWith(const std::string& s, const std::string& p) { return s.size() >= p.size() && memcmp(s.data(), p.data(), p.size()) == 0; }
bool EndsWith(const std::string& s, const std::string& p) { return s.size() >= p.size() && memcmp(s.data() + s.size() - p.size(), p.data(), p.size()) == 0; }

void ReplaceAll(std::string& s, const std::string& from, const std::string& to) {
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) { s.replace(pos, from.size(), to); pos += to.size(); }
}

std::string UrlEncode(const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    std::string r;
    for (unsigned char c : s) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~') r += (char)c;
        else { r += '%'; r += hex[c >> 4]; r += hex[c & 15]; }
    }
    return r;
}

std::string UrlDecode(const std::string& s) {
    std::string r;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '%' && i + 2 < s.size()) {
            auto hexv = [](char c) -> int {
                if (c >= '0' && c <= '9') return c - '0';
                if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                if (c >= 'A' && c <= 'F') return c - 'A' + 10;
                return -1;
            };
            int hi = hexv(s[i + 1]), lo = hexv(s[i + 2]);
            if (hi >= 0 && lo >= 0) { r += (char)(hi * 16 + lo); i += 2; continue; }
        }
        if (s[i] == '+') r += ' ';   // query 里的 + 表示空格
        else r += s[i];
    }
    return r;
}

std::string NumSep(long long n) {
    std::string s = std::to_string(n < 0 ? -n : n);
    std::string r; int c = 0;
    for (int i = (int)s.size() - 1; i >= 0; i--) {
        r.insert(r.begin(), s[i]);
        if (++c % 3 == 0 && i > 0) r.insert(r.begin(), ',');
    }
    if (n < 0) r.insert(r.begin(), '-');
    return r;
}

std::string SizeStr(uint64_t b) {
    const char* u[] = { "B", "KB", "MB", "GB", "TB" };
    double v = (double)b; int i = 0;
    while (v >= 1024.0 && i < 4) { v /= 1024.0; i++; }
    if (i == 0) return Format("%llu B", (unsigned long long)b);
    return Format("%.1f %s", v, u[i]);
}

int Utf8Len(const std::string& s) {
    int n = 0;
    for (unsigned char c : s) if ((c & 0xC0) != 0x80) n++;
    return n;
}

std::string Utf8Trunc(const std::string& s, size_t maxChars) {
    int n = 0; size_t i = 0;
    while (i < s.size() && (size_t)n < maxChars) {
        unsigned char c = (unsigned char)s[i];
        size_t adv = 1;
        if (c >= 0xF0) adv = 4; else if (c >= 0xE0) adv = 3; else if (c >= 0xC0) adv = 2;
        if (i + adv > s.size()) break;
        i += adv; n++;
    }
    if (i < s.size()) return s.substr(0, i) + "...";
    return s;
}

bool FileExists(const fs::path& p) {
    std::error_code ec; return fs::is_regular_file(p, ec);
}
bool DirExists(const fs::path& p) {
    std::error_code ec; return fs::is_directory(p, ec);
}
bool MakeDirs(const fs::path& p) {
    if (p.empty()) return false;
    std::error_code ec;
    fs::create_directories(p, ec);
    return fs::is_directory(p, ec);
}
bool WriteBytes(const fs::path& p, const void* data, size_t len) {
    MakeDirs(p.parent_path());
    FILE* f = _wfopen(p.c_str(), L"wb");
    if (!f) return false;
    if (len) fwrite(data, 1, len, f);
    fclose(f);
    return true;
}
bool WriteBytes(const fs::path& p, const std::string& d) { return WriteBytes(p, d.data(), d.size()); }
bool ReadBytes(const fs::path& p, std::vector<uint8_t>& out) {
    FILE* f = _wfopen(p.c_str(), L"rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END); long long n = _ftelli64(f); fseek(f, 0, SEEK_SET);
    if (n < 0) { fclose(f); return false; }
    out.resize((size_t)n);
    if (n && fread(out.data(), 1, (size_t)n, f) != (size_t)n) { fclose(f); return false; }
    fclose(f);
    return true;
}
bool WriteText(const fs::path& p, const std::string& txt) { return WriteBytes(p, txt.data(), txt.size()); }
bool ReadText(const fs::path& p, std::string& out) {
    std::vector<uint8_t> b;
    if (!ReadBytes(p, b)) return false;
    out.assign(b.begin(), b.end());
    return true;
}
bool RemovePath(const fs::path& p) {
    std::error_code ec;
    fs::remove_all(p, ec);
    return !fs::exists(p, ec);
}
uint64_t FileSize(const fs::path& p) {
    std::error_code ec;
    auto n = fs::file_size(p, ec);
    return ec ? 0 : n;
}

fs::path ExeDir() {
    wchar_t buf[MAX_PATH] = { 0 };
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    fs::path p(buf);
    return p.parent_path();
}

fs::path RoamingDir() {
    // 说明：不用 SHGetKnownFolderPath，因为老版 MinGW 的 shell32 导入库没有该符号，
    // 改用兼容性更好的 SHGetFolderPathW（XP 起可用），再退回 APPDATA 环境变量。
    wchar_t buf[MAX_PATH + 2];
    buf[0] = L'\0';
#if defined(CSIDL_APPDATA)
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, SHGFP_TYPE_CURRENT, buf)) && buf[0])
        return fs::path(std::wstring(buf));
#endif
    const wchar_t* env = _wgetenv(L"APPDATA");
    if (env && env[0]) return fs::path(std::wstring(env));
    return ExeDir();
}

fs::path GameDirDefault() {
    const wchar_t* ad = _wgetenv(L"APPDATA");
    if (ad) return fs::path(ad) / L".minecraft";
    return RoamingDir() / L".minecraft";
}

void OpenInExplorer(const fs::path& p) {
    std::wstring w = p.wstring();
    if (!DirExists(p) && !FileExists(p)) MakeDirs(p);
    ShellExecuteW(nullptr, L"open", w.c_str(), nullptr, nullptr, SW_SHOW);
}

static int CALLBACK BrowseCallback(HWND hwnd, UINT uMsg, LPARAM lp, LPARAM pData) {
    if (uMsg == BFFM_INITIALIZED && pData) SendMessageW(hwnd, BFFM_SETSELECTION, TRUE, pData);
    return 0;
}

std::string BrowseFolder(HWND hwnd, const std::wstring& title, const fs::path& init) {
    wchar_t path[MAX_PATH] = { 0 };
    std::wstring initS = init.wstring();
    BROWSEINFOW bi = { 0 };
    bi.hwndOwner = hwnd;
    bi.lpszTitle = title.c_str();
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE | BIF_EDITBOX;
    bi.lpfn = BrowseCallback;
    bi.lParam = (LPARAM)initS.c_str();
    LPITEMIDLIST pidl = SHBrowseForFolderW(&bi);
    if (!pidl) return "";
    SHGetPathFromIDListW(pidl, path);
    CoTaskMemFree(pidl);
    return WToU8(path);
}

std::string BrowseFile(HWND hwnd, const wchar_t* filter, const fs::path& init) {
    wchar_t path[MAX_PATH] = { 0 };
    OPENFILENAMEW ofn = { 0 };
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_EXPLORER;
    std::wstring initS = init.wstring();
    ofn.lpstrInitialDir = initS.c_str();
    if (GetOpenFileNameW(&ofn)) return WToU8(path);
    return "";
}

uint64_t TotalPhysicalMemoryMB() {
    MEMORYSTATUSEX st = { 0 };
    st.dwLength = sizeof(st);
    GlobalMemoryStatusEx(&st);
    return st.ullTotalPhys / 1024 / 1024;
}

uint32_t Crc32(const uint8_t* data, size_t len) {
    static uint32_t table[256];
    static std::once_flag once;
    std::call_once(once, [] {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            table[i] = c;
        }
    });
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) c = table[(c ^ data[i]) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

void SleepMs(int ms) { Sleep((DWORD)ms); }

// ---------------- 简单后台任务池 ----------------
static std::atomic<bool> g_quitting{ false };
void SetAppQuitting() { g_quitting.store(true); }
bool AppQuitting() { return g_quitting.load(); }

void RunAsync(std::function<void()> fn) {
    if (AppQuitting()) return;
    std::thread([fn]() {
        try { fn(); } catch (...) {}
    }).detach();
}

void ParallelFor(size_t n, size_t maxThreads, const std::function<void(size_t)>& fn) {
    if (n == 0) return;
    if (maxThreads < 1) maxThreads = 1;
    size_t th = (std::min)(maxThreads, n);
    std::atomic<size_t> idx{ 0 };
    std::vector<std::thread> ts;
    for (size_t t = 0; t < th; t++) {
        ts.emplace_back([&]() {
            for (;;) {
                size_t i = idx.fetch_add(1);
                if (i >= n) break;
                fn(i);
            }
        });
    }
    for (auto& t : ts) t.join();
}

std::wstring JavaRuntimeLabel(const std::string& javawPath) {
    if (javawPath.empty()) return L"未检测到 Java";
    static std::string lastPath;
    static std::wstring lastLabel;
    static ULONGLONG lastAt = 0;
    ULONGLONG now = GetTickCount64();
    if (javawPath == lastPath && now - lastAt < 5000) return lastLabel;
    lastPath = javawPath;
    lastAt = now;
    std::wstring label;
    fs::path home = fs::path(U8ToW(javawPath)).parent_path().parent_path();
    std::ifstream f((home / L"release").string().c_str());
    if (f) {
        std::string line;
        while (std::getline(f, line)) {
            if (line.compare(0, 13, "JAVA_VERSION=") == 0) {
                std::string v = line.substr(13);
                if (!v.empty() && v[0] == '"') {
                    size_t e = v.find('"', 1);
                    v = v.substr(1, e == std::string::npos ? std::string::npos : e - 1);
                }
                label = L"Java " + U8ToW(v);
                break;
            }
        }
    }
    if (label.empty()) label = L"Java 已就绪";
    lastLabel = label;
    return label;
}
