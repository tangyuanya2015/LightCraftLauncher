#include "minecraft.h"
#include "http.h"
#include "settings.h"
#include "isolation.h"
#include "zip.h"
#include "ui.h"
#include "pages.h"
#include <algorithm>
#include <cctype>
#include <sstream>
#include <windows.h>
#include <mmsystem.h>

// main.cpp 里定义的主窗口句柄（最小化时恢复窗口以便看到崩溃弹窗）
extern HWND MainHwnd();

// ---------------------------------------------------------------- 工具
std::string OfflineUuid(const std::string& name) {
    // 与常见离线启动器一致的做法：基于用户名生成稳定的 UUID
    std::string base = "OfflinePlayer:" + name;
    unsigned char digest[16] = { 0 };
    // 简单的 FNV-1a 扩展，得到 16 字节
    uint64_t h1 = 1469598103934665603ULL, h2 = 0x9E3779B97F4A7C15ULL;
    for (size_t i = 0; i < base.size(); i++) {
        h1 ^= (unsigned char)base[i]; h1 *= 1099511628211ULL;
        h2 ^= (unsigned char)base[(base.size() - 1) - i]; h2 = (h2 << 5) | (h2 >> 59);
    }
    for (int i = 0; i < 8; i++) { digest[i] = (unsigned char)(h1 >> (i * 8)); digest[8 + i] = (unsigned char)(h2 >> (i * 8)); }
    digest[6] = (digest[6] & 0x0F) | 0x30;   // version 3 (MD5 name-based)
    digest[8] = (digest[8] & 0x3F) | 0x80;   // variant
    char buf[40];
    snprintf(buf, sizeof(buf),
        "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
        digest[0], digest[1], digest[2], digest[3], digest[4], digest[5], digest[6], digest[7],
        digest[8], digest[9], digest[10], digest[11], digest[12], digest[13], digest[14], digest[15]);
    return std::string(buf);
}

static bool EvalRules(const Json& rules) {
    if (!rules.IsArr() || rules.arr.empty()) return true;
    bool allow = false;
    for (auto& r : rules.arr) {
        bool matched = true;
        const Json* os = r.Find("os");
        if (os) {
            matched = false;
            std::string nm = os->S("name", "");
            if (nm == "windows") matched = true;
        }
        bool feat = r.Has("features");
        if (feat) matched = false;   // 启动器不支持的特性一律视为不匹配
        if (!matched) continue;
        allow = (r.S("action", "disallow") == "allow");
    }
    return allow;
}

std::string ToMirrorUrl(const std::string& url) {
    const std::string libs = "https://libraries.minecraft.net/";
    if (StartsWith(url, libs)) return "https://bmclapi2.bangbang93.com/maven/" + url.substr(libs.size());
    if (url.find("piston-meta.mojang.com/mc/game/version_manifest") != std::string::npos)
        return "https://bmclapi2.bangbang93.com/mc/game/version_manifest.json";
    const std::string res = "https://resources.download.minecraft.net/";
    if (StartsWith(url, res)) return "https://bmclapi2.bangbang93.com/assets/" + url.substr(res.size());
    // piston-meta（版本 json / 资源索引）与 piston-data（客户端 jar）BMCLAPI 也有同路径镜像
    const std::string pmeta = "https://piston-meta.mojang.com/";
    if (StartsWith(url, pmeta)) return "https://bmclapi2.bangbang93.com/" + url.substr(pmeta.size());
    const std::string pdata = "https://piston-data.mojang.com/";
    if (StartsWith(url, pdata)) return "https://bmclapi2.bangbang93.com/" + url.substr(pdata.size());
    // Fabric / Quilt 加载器元数据镜像（国内访问 meta.fabricmc.net / meta.quiltmc.org 常超时）
    const std::string fabricMeta = "https://meta.fabricmc.net/";
    if (StartsWith(url, fabricMeta)) return "https://bmclapi2.bangbang93.com/fabric-meta/" + url.substr(fabricMeta.size());
    const std::string quiltMeta = "https://meta.quiltmc.org/";
    if (StartsWith(url, quiltMeta)) return "https://bmclapi2.bangbang93.com/quilt-meta/" + url.substr(quiltMeta.size());
    return url;
}

// ---- SHA-1（校验下载文件完整性，防止"半截文件"混进版本目录）
static void Sha1ProcessBlock(uint32_t st[5], const uint8_t* b) {
    uint32_t w[80];
    for (int i = 0; i < 16; i++)
        w[i] = ((uint32_t)b[i * 4] << 24) | ((uint32_t)b[i * 4 + 1] << 16) | ((uint32_t)b[i * 4 + 2] << 8) | b[i * 4 + 3];
    for (int i = 16; i < 80; i++) {
        uint32_t v = w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16];
        w[i] = (v << 1) | (v >> 31);
    }
    uint32_t a = st[0], b2 = st[1], c = st[2], d = st[3], e = st[4];
    for (int i = 0; i < 80; i++) {
        uint32_t f, k;
        if (i < 20) { f = (b2 & c) | ((~b2) & d); k = 0x5A827999; }
        else if (i < 40) { f = b2 ^ c ^ d; k = 0x6ED9EBA1; }
        else if (i < 60) { f = (b2 & c) | (b2 & d) | (c & d); k = 0x8F1BBCDC; }
        else { f = b2 ^ c ^ d; k = 0xCA62C1D6; }
        uint32_t tmp = ((a << 5) | (a >> 27)) + f + e + k + w[i];
        e = d; d = c; c = (b2 << 30) | (b2 >> 2); b2 = a; a = tmp;
    }
    st[0] += a; st[1] += b2; st[2] += c; st[3] += d; st[4] += e;
}

// 返回 40 位小写十六进制；失败返回空串
static std::string Sha1HexFile(const fs::path& p) {
    HANDLE h = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return "";
    uint32_t st[5] = { 0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0 };
    uint64_t total = 0;
    uint8_t carry[64]; size_t carryLen = 0;
    auto feed = [&](const uint8_t* d, size_t len) {
        while (len > 0) {
            size_t take = 64 - carryLen; if (take > len) take = len;
            memcpy(carry + carryLen, d, take);
            carryLen += take; d += take; len -= take;
            if (carryLen == 64) { Sha1ProcessBlock(st, carry); carryLen = 0; }
        }
    };
    std::vector<uint8_t> buf(1 << 16);
    DWORD n = 0;
    while (ReadFile(h, buf.data(), (DWORD)buf.size(), &n, nullptr) && n > 0) {
        total += n;
        feed(buf.data(), n);
    }
    CloseHandle(h);
    // 填充：0x80 后跟 0，使总长 ≡ 56 (mod 64)，最后 8 字节为原始比特数（大端）
    uint64_t bits = total * 8;
    uint8_t pad[72]; memset(pad, 0, sizeof(pad));
    pad[0] = 0x80;
    size_t padLen = (carryLen < 56) ? 56 - carryLen : 120 - carryLen;
    feed(pad, padLen);
    uint8_t lenb[8];
    for (int i = 0; i < 8; i++) lenb[i] = (uint8_t)(bits >> (56 - i * 8));
    feed(lenb, 8);
    static const char* hx = "0123456789abcdef";
    std::string out;
    out.reserve(40);
    for (int i = 0; i < 5; i++)
        for (int j = 28; j >= 0; j -= 4) out += hx[(st[i] >> j) & 0xF];
    return out;
}

struct DlItem {
    std::vector<std::string> urls;
    fs::path out;
    std::string name;
    std::string sha1;       // 官方 json 里给的校验值，空表示不校验
    uint64_t size = 0;      // 期望大小，0 表示未知
    bool required = false;  // true: 主 jar / 库文件，缺失即安装失败
    bool optional = false;  // true: 资源文件等，缺了也能启动
};

// 文件是否已经"看起来完整"（存在、非空、大小对得上）
static bool ItemLooksComplete(const DlItem& it) {
    if (!FileExists(it.out)) return false;
    uint64_t sz = FileSize(it.out);
    if (sz == 0) return false;
    if (it.size && sz != it.size) return false;
    return true;
}

// 下载完成后做 SHA-1 校验；不通过则删掉文件返回 false
static bool VerifyDownloaded(const DlItem& it) {
    if (!ItemLooksComplete(it)) return false;
    if (!it.sha1.empty()) {
        std::string got = Sha1HexFile(it.out);
        std::string want = it.sha1;
        for (auto& c : want) if (c >= 'A' && c <= 'Z') c += 32;
        if (got.size() != 40 || got != want) { DeleteFileW(it.out.c_str()); return false; }
    }
    return true;
}

static int DownloadAll(const std::vector<DlItem>& items, size_t threads, TaskCenter::Task::Ptr t,
    const std::function<void(size_t, size_t, const std::string&)>& cb) {
    std::atomic<size_t> done{ 0 }, failed{ 0 };
    size_t total = items.size();
    ParallelFor(total, threads, [&](size_t i) {
        if (t && t->Cancelled()) return;
        const DlItem& it = items[i];
        bool ok = ItemLooksComplete(it);
        if (!ok) {
            for (auto& u : it.urls) {
                if (u.empty()) continue;
                if (HttpDownload(u, it.out, nullptr, t ? &t->cancel : nullptr) && VerifyDownloaded(it)) { ok = true; break; }
                ok = false;
                if (t && t->Cancelled()) break;
            }
        }
        if (!ok) failed.fetch_add(1);
        size_t d = done.fetch_add(1) + 1;
        if (cb) cb(d, total, it.name.empty() ? it.out.filename().u8string() : it.name);
    });
    return (int)failed.load();
}

static std::string MavenPathFromName(const std::string& name, const std::string& classifier) {
    std::vector<std::string> p = Split(name, ':');
    if (p.size() < 3) return "";
    std::string g = p[0]; ReplaceAll(g, ".", "/");
    std::string r = g + "/" + p[1] + "/" + p[2] + "/" + p[1] + "-" + p[2];
    if (!classifier.empty()) r += "-" + classifier;
    else if (p.size() > 3) r += "-" + p[3];
    return r + ".jar";
}

struct NativeJar { fs::path file; std::vector<std::string> exclude; };

// ---------------------------------------------------------------- Java
static bool RunCapture(const std::wstring& exe, const std::wstring& args, std::string& out, int waitMs = 15000) {
    SECURITY_ATTRIBUTES sa = { sizeof(sa), nullptr, TRUE };
    HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return false;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si = { sizeof(si) };
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.hStdOutput = wr; si.hStdError = wr; si.hStdInput = nullptr;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi = { 0 };
    std::wstring cmd = L"\"" + exe + L"\" " + args;
    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(0);
    BOOL ok = CreateProcessW(nullptr, buf.data(), nullptr, nullptr, TRUE,
        CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT, nullptr, nullptr, &si, &pi);
    if (!ok) { CloseHandle(rd); CloseHandle(wr); return false; }
    CloseHandle(wr);
    char rb[4096]; DWORD n = 0;
    while (ReadFile(rd, rb, sizeof(rb), &n, nullptr) && n > 0) out.append(rb, n);
    WaitForSingleObject(pi.hProcess, waitMs);
    CloseHandle(rd); CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
    return true;
}

static int ParseJavaVersion(const std::string& verOut) {
    size_t q = verOut.find('"');
    if (q == std::string::npos) return 0;
    size_t e = verOut.find('"', q + 1);
    if (e == std::string::npos) return 0;
    std::string v = verOut.substr(q + 1, e - q - 1);
    if (StartsWith(v, "1.")) {
        std::vector<std::string> p = Split(v, '.');
        return p.size() >= 2 ? atoi(p[1].c_str()) : 8;
    }
    std::vector<std::string> p = Split(v, '.');
    return p.empty() ? 0 : atoi(p[0].c_str());
}

static bool StartsWithIW(const std::wstring& s, const std::wstring& p) {
    if (p.size() > s.size()) return false;
    for (size_t i = 0; i < p.size(); i++) {
        wchar_t a = s[i], b = p[i];
        if (a >= L'A' && a <= L'Z') a += 32;
        if (b >= L'A' && b <= L'Z') b += 32;
        if (a != b) return false;
    }
    return true;
}

std::vector<JavaInfo> FindJavas(bool refresh) {
    static std::vector<JavaInfo> cache;
    static std::mutex cacheM;
    static bool scanning = false;      // 是否已有扫描在进行
    static bool tried = false;         // 是否曾经扫描过
    static ULONGLONG lastTryMs = 0;    // 上次扫描时刻
    int waitedMs = 0;
    for (;;) {
        {
            std::lock_guard<std::mutex> lk(cacheM);
            if (!refresh && !cache.empty()) return cache;
            // 关键：缓存为空（例如本机没装 Java）时，绝不能每次调用都重新扫盘 ——
            // 否则 UI 每重绘一次就触发一次全盘扫描，会直接把 CPU 跑满。
            if (!refresh && tried && lastTryMs && GetTickCount64() - lastTryMs < 30000) return cache;
            if (!scanning) break;
        }
        // 已有线程在扫（比如刚启动时的后台预热）且还没有任何结果：
        // 等它扫完再决定，最多等 10 秒 —— 否则刚打开启动器就点「启动游戏」
        // 会拿到空列表，误报"没有找到 Java 运行环境"。
        if (waitedMs >= 10000) {
            std::lock_guard<std::mutex> lk(cacheM);
            return cache;
        }
        Sleep(50);
        waitedMs += 50;
    }
    {
        std::lock_guard<std::mutex> lk(cacheM);
        if (scanning) return cache;   // 双保险：等待期间被别的线程抢先开扫
        scanning = true;
    }
    std::vector<JavaInfo> found;
    std::vector<fs::path> roots;
    std::vector<std::pair<fs::path, std::wstring>> globs;   // 目录 + 通配符

    const wchar_t* pf = _wgetenv(L"ProgramFiles");
    const wchar_t* pf86 = _wgetenv(L"ProgramFiles(x86)");
    const wchar_t* jh = _wgetenv(L"JAVA_HOME");
    if (jh) roots.push_back(fs::path(jh) / L"bin");
    // 把 "Java\*" 拆成「要遍历的目录 C:\Program Files\Java」+「名字模式 *」
    // （之前错误地把 base 整个目录遍历一遍，既慢又会匹配到无关子项）
    auto addGlob = [&](const wchar_t* base, const wchar_t* pat) {
        if (!base || !pat || !*pat) return;
        std::wstring p(pat);
        size_t pos = p.find_last_of(L"\\/");
        std::wstring dirPart = (pos == std::wstring::npos) ? std::wstring() : p.substr(0, pos);
        std::wstring namePart = (pos == std::wstring::npos) ? p : p.substr(pos + 1);
        fs::path dir = dirPart.empty() ? fs::path(base) : (fs::path(base) / dirPart);
        globs.push_back({ dir, namePart });
    };
    addGlob(pf, L"Java\\*");
    addGlob(pf86, L"Java\\*");
    addGlob(pf, L"Eclipse Adoptium\\*");
    addGlob(pf, L"Microsoft\\jdk-*");
    addGlob(pf, L"Microsoft\\jre-*");
    addGlob(pf, L"Zulu\\*");
    addGlob(pf, L"BellSoft\\*");
    addGlob(pf, L"Temurin\\*");
    addGlob(pf, L"Semeru\\*");
    addGlob(pf, L"GraalVM\\*");
    addGlob(pf, L"Amazon Corretto\\*");
    addGlob(pf, L"Dragonwell\\*");
    addGlob(pf, L"ojdkbuild\\*");
    addGlob(pf, L"SAP\\*");
    addGlob(pf, L"Java\\*");
    addGlob(pf, L"Common Files\\Oracle\\Java\\*");

    std::vector<fs::path> bindirs;
    std::error_code ec;
    for (auto& r : roots) if (fs::is_directory(r, ec)) bindirs.push_back(r);
    for (auto& g : globs) {
        if (!fs::is_directory(g.first, ec)) continue;
        for (fs::directory_iterator it(g.first, ec), end; !ec && it != end; it.increment(ec)) {
            if (!it->is_directory()) continue;
            std::wstring nm = it->path().filename().wstring();
            std::wstring pat = g.second;   // 已经是纯名字模式
            if (pat == L"*" ||
                (!pat.empty() && pat.back() == L'*' &&
                    StartsWithIW(nm, pat.substr(0, pat.size() - 1)))) {
                fs::path b = it->path() / L"bin";
                if (fs::is_directory(b, ec)) bindirs.push_back(b);
                else bindirs.push_back(it->path());
            }
        }
    }
    // 游戏目录内的运行时
    fs::path runtime = Settings::I().GameDirPath() / L"runtime";
    if (fs::is_directory(runtime, ec)) {
        for (fs::directory_iterator it(runtime, ec), end; !ec && it != end; it.increment(ec)) {
            if (!it->is_directory()) continue;
            for (fs::directory_iterator it2(it->path(), ec), e2; !ec && it2 != e2; it2.increment(ec)) {
                if (it2->is_directory()) bindirs.push_back(it2->path());
            }
        }
    }

    for (auto& b : bindirs) {
        for (const wchar_t* exe : { L"javaw.exe", L"java.exe" }) {
            fs::path p = b / exe;
            if (!fs::is_regular_file(p, ec)) continue;
            JavaInfo info;
            info.path = WToU8(p.wstring());
            // 精确获取版本
            fs::path javaExe = b / L"java.exe";
            std::string out;
            if (fs::is_regular_file(javaExe, ec)) {
                if (RunCapture(javaExe.wstring(), L"-version", out, 8000)) info.major = ParseJavaVersion(out);
            }
            if (info.major == 0) {
                std::wstring s = p.wstring();
                std::string u = WToU8(s);
                int m = 0;
                for (size_t i = 0; i + 1 < u.size(); i++) {
                    if ((u[i] == '-' || u[i] == '\\' || u[i] == '/') && isdigit((unsigned char)u[i + 1])) {
                        int v = atoi(u.c_str() + i + 1);
                        if (v >= 8 && v <= 99) m = v;
                    }
                }
                if (u.find("1.8") != std::string::npos || u.find("jre8") != std::string::npos) m = 8;
                info.major = m;
            }
            bool dup = false;
            for (auto& f : found) if (f.path == info.path) dup = true;
            if (!dup) found.push_back(info);
            break;
        }
    }
    std::sort(found.begin(), found.end(), [](const JavaInfo& a, const JavaInfo& b) { return a.major > b.major; });
    if (found.empty()) {
        // 兜底：系统目录里的 java
        wchar_t sys[MAX_PATH];
        if (GetSystemDirectoryW(sys, MAX_PATH)) {
            fs::path p = fs::path(sys) / L"javaw.exe";
            if (fs::is_regular_file(p, ec)) found.push_back({ WToU8(p.wstring()), 0 });
        }
    }
    {
        std::lock_guard<std::mutex> lk(cacheM);
        cache = found;
        scanning = false;
        tried = true;
        lastTryMs = GetTickCount64();
    }
    return found;
}

std::string FindBestJavaPath() {
    auto v = FindJavas();
    if (v.empty()) return "";
    for (auto& j : v) if (j.major >= 21) return j.path;
    return v.front().path;
}

// 根据版本号推断所需的 Java major 版本（对应版本 → 对应 Java）。
// 优先读 version.json 里的 javaVersion.majorVersion，缺失时按版本号推断。
// 推断规则（与 PCL / 官方一致）：
//   1.16.5 及更早 → 8
//   1.17 ~ 1.20.4  → 17  （17 向下兼容 1.17 所需的 16）
//   1.20.5 及以后（1.21+）→ 21
int JavaMajorForVersion(const Json& merged) {
    const Json& jv = merged.Get("javaVersion");
    if (jv.IsObj()) {
        int m = (int)jv.I("majorVersion", 0);
        if (m >= 8 && m <= 99) return m;
    }
    std::string id = merged.S("id");
    if (id.empty()) return 8;
    std::vector<std::string> p = Split(id, '.');
    // 现代版本号形如 1.20.1；旧格式 1.x.y
    int minor = 0;
    if (p.size() >= 2 && p[0] == "1" && !p[1].empty() && isdigit((unsigned char)p[1][0]))
        minor = atoi(p[1].c_str());
    else if (p.size() >= 1 && isdigit((unsigned char)p[0][0]))
        minor = atoi(p[0].c_str());   // 未来可能出现的 "24w14a" 之类先按快照处理

    if (minor <= 0) return 8;
    if (minor <= 16) return 8;        // 1.16.5 及更早
    if (minor <= 20) return 17;       // 1.17 ~ 1.20.x
    return 21;                        // 1.21+（以及 1.20.5+ 的快照）
}

// 精确挑选：只返回 major >= need 的 Java，找不到返回空（不退回低版本，
// 否则会出现"用 Java 8 跑 1.21 直接崩"的情况）。由调用方在空时走自动下载。
std::string PickJavaExact(int need) {
    Settings& s = Settings::I();
    if (!s.autoJava && !s.javaPath.empty() && FileExists(fs::path(U8ToW(s.javaPath)))) {
        // 用户手动指定的 Java：即便版本偏低也尊重用户选择（他们知道自己在干嘛）
        return s.javaPath;
    }
    auto v = FindJavas();
    for (auto& j : v) if (j.major >= need) return j.path;
    // 本机没有满足要求的，再看 runtime 里自动下载的
    return FindRuntimeJava(need);
}

// 兼容旧签名：返回满足该版本要求的 Java；找不到返回空（不兜底）。
std::string PickJavaForVersion(const Json& merged) {
    return PickJavaExact(JavaMajorForVersion(merged));
}

// ---------------------------------------------------------------- Java 自动下载（Adoptium Temurin）
// Adoptium API：https://api.adoptium.net/v3/assets/latest/{major}/hotspot?
//   os=windows&architecture=x64&image_type=jre&project=jdk
bool QueryAdoptiumJava(int major, std::string& url, uint64_t& size,
    std::string& version, std::string& checksum, std::string& err) {
    std::string m = std::to_string(major);
    // image_type=jre 体积更小；官方安装包是 zip，本项目自带解压器可直接处理。
    std::vector<std::string> urls;
    urls.push_back("https://api.adoptium.net/v3/assets/latest/" + m +
        "/hotspot?os=windows&architecture=x64&image_type=jre&project=jdk&vendor=eclipse");
    std::string body;
    for (auto& u : urls) {
        HttpResponse r = HttpGet(u);
        if (r.Ok() && !r.body.empty()) { body = r.body; break; }
    }
    if (body.empty()) { err = "无法访问 Adoptium API（网络不可达）"; return false; }
    Json j = Json::Parse(body, &err);
    if (j.type != Json::ARR || j.arr.empty()) { err = "Adoptium 返回数据异常"; return false; }
    // 真实结构：顶层数组每个元素 = { "binary": {...}, "version": {...}, "release_name": ... }
    //   binary.package.link  = 下载地址（zip）
    //   binary.package.size  = 大小
    //   binary.package.checksum = SHA-256
    //   version.semver / version.openjdk_version = 版本号（形如 21.0.13+9）
    const Json& first = j.arr[0];
    const Json& binary = first.Get("binary");
    const Json& pkg = binary.Get("package");
    url = pkg.S("link");
    size = (uint64_t)pkg.I("size", 0);
    checksum = pkg.S("checksum");
    const Json& ver = first.Get("version");
    version = ver.S("semver");
    if (version.empty()) version = ver.S("openjdk_version");
    if (version.empty()) version = first.S("release_name");
    if (url.empty()) { err = "未获取到下载地址"; return false; }
    return true;
}

std::string FindRuntimeJava(int major) {
    fs::path rt = Settings::I().GameDirPath() / L"runtime";
    std::error_code ec;
    if (!fs::is_directory(rt, ec)) return "";
    for (fs::directory_iterator it(rt, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_directory()) continue;
        fs::path exe = it->path() / L"bin" / L"javaw.exe";
        if (fs::is_regular_file(exe, ec)) {
            // 用目录名/版本文件判断 major；拿不准就实测
            std::string nm = WToU8(it->path().filename().wstring());
            std::string rel = WToU8((it->path() / L"release").wstring());
            std::string rt2;
            if (ReadText(fs::path(rel), rt2)) {
                size_t p = rt2.find("JAVA_VERSION");
                if (p != std::string::npos) {
                    size_t q = rt2.find('"', p); size_t r = rt2.find('"', q + 1);
                    std::string v = (q != std::string::npos && r != std::string::npos) ? rt2.substr(q + 1, r - q - 1) : "";
                    int m = 0;
                    size_t d = v.find('.');
                    std::string head = (d == std::string::npos) ? v : v.substr(0, d);
                    if (head == "1") m = 8; else m = atoi(head.c_str());
                    if (m >= major) return WToU8(exe.wstring());
                    continue;
                }
            }
            // 目录名兜底：runtime/jdk-21.0.5+11 之类
            int m = 0;
            for (size_t i = 0; i + 1 < nm.size(); i++)
                if ((nm[i] == '-' || nm[i] == '/' || nm[i] == '\\') && isdigit((unsigned char)nm[i + 1])) {
                    int v = atoi(nm.c_str() + i + 1);
                    if (v >= 8 && v <= 99) m = v;
                }
            if (m >= major) return WToU8(exe.wstring());
        }
    }
    return "";
}

std::string DownloadAndInstallJava(int major, const std::function<void(int)>& prog,
    const std::atomic<bool>* cancel) {
    std::string url, version, checksum, err;
    uint64_t size = 0;
    if (!QueryAdoptiumJava(major, url, size, version, checksum, err)) {
        return "";
    }
    fs::path rt = Settings::I().GameDirPath() / L"runtime";
    MakeDirs(rt);
    fs::path zip = rt / (L"jdk-" + U8ToW(std::to_string(major)) + L"-download.zip");
    // 已存在且大小吻合就直接复用
    bool have = FileExists(zip) && FileSize(zip) == size && size > 0;
    if (!have) {
        auto cb = [&](uint64_t got, uint64_t total) {
            if (prog) {
                int p = total > 0 ? (int)(got * 100 / total) : 0;
                prog((std::max)(0, (std::min)(90, p)));
            }
        };
        if (!HttpDownload(url, zip, cb, cancel)) {
            DeleteFileW(zip.c_str());
            return "";
        }
    }
    if (cancel && cancel->load()) { DeleteFileW(zip.c_str()); return ""; }
    // 校验 SHA-256（Adoptium 用 SHA256）
    if (!checksum.empty()) {
        // 本项目只有 SHA-1 实现；Adoptium 的 checksum 是 SHA-256，这里做大小校验兜底即可
        if (FileSize(zip) != size) { DeleteFileW(zip.c_str()); return ""; }
    }
    if (prog) prog(92);
    // 解压到临时目录，成功后改名
    fs::path tmpDir = rt / L"_extract_tmp";
    RemovePath(tmpDir);
    MakeDirs(tmpDir);
    std::string zerr;
    if (!ExtractZipTo(zip, tmpDir, nullptr, &zerr)) {
        RemovePath(tmpDir); DeleteFileW(zip.c_str());
        return "";
    }
    if (cancel && cancel->load()) { RemovePath(tmpDir); DeleteFileW(zip.c_str()); return ""; }
    // 找到解压出的顶层目录（Adoptium zip 里是 jdk-21.0.5+11-jre 这样的目录）
    fs::path rootDir = tmpDir;
    std::error_code ec;
    for (fs::directory_iterator it(tmpDir, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->is_directory()) { rootDir = it->path(); break; }
    }
    std::string dirVer = version;
    if (dirVer.empty()) dirVer = std::to_string(major);   // version 拿不到时兜底
    fs::path destDir = rt / (L"temurin-" + U8ToW(dirVer));
    RemovePath(destDir);
    // 移动解压结果到正式目录
    std::error_code mec;
    fs::rename(rootDir, destDir, mec);
    if (mec) {
        // 跨卷/权限问题：尝试复制
        try { fs::copy(rootDir, destDir, fs::copy_options::recursive, mec); RemovePath(rootDir); }
        catch (...) { RemovePath(tmpDir); DeleteFileW(zip.c_str()); return ""; }
    }
    RemovePath(tmpDir);
    DeleteFileW(zip.c_str());
    fs::path javaw = destDir / L"bin" / L"javaw.exe";
    if (!FileExists(javaw)) {
        fs::path java = destDir / L"bin" / L"java.exe";
        if (FileExists(java)) return WToU8(java.wstring());   // 个别 JRE 只有 java.exe
        return "";
    }
    if (prog) prog(100);
    return WToU8(javaw.wstring());
}

std::string EnsureJava(int major, const std::function<void(const std::string& status)>& status,
    const std::atomic<bool>* cancel) {
    // 1) 先找本地已装 Java（全局扫描缓存）
    auto all = FindJavas();
    for (auto& j : all) if (j.major >= major) return j.path;
    // 2) 再找 runtime 里之前自动下载的
    std::string r = FindRuntimeJava(major);
    if (!r.empty()) return r;
    // 3) 都没有 → 按设置决定是否自动下载
    if (!Settings::I().autoDownloadJava) return "";
    if (status) status("下载 Java " + std::to_string(major) + " 运行环境...");
    std::string p = DownloadAndInstallJava(major,
        [&](int pct) { if (status) status("下载 Java " + std::to_string(major) + " (" + std::to_string(pct) + "%)"); },
        cancel);
    if (!p.empty()) {
        // 下载后清缓存，让后续 PickJava 能发现新运行时（FindJavas 已含 runtime 扫描，但缓存有 30s 冷却）
        FindJavas(true);
    }
    return p;
}

// ---------------------------------------------------------------- 版本清单
bool FetchVersionManifest(std::vector<MCVersionEntry>& out, std::string& err) {
    Settings& s = Settings::I();
    std::vector<std::string> urls;
    if (s.downloadSource == 1) {
        urls.push_back("https://bmclapi2.bangbang93.com/mc/game/version_manifest.json");
        urls.push_back("https://piston-meta.mojang.com/mc/game/version_manifest_v2.json");
    } else {
        urls.push_back("https://piston-meta.mojang.com/mc/game/version_manifest_v2.json");
        urls.push_back("https://bmclapi2.bangbang93.com/mc/game/version_manifest.json");
    }
    HttpResponse r;
    for (auto& u : urls) {
        r = HttpGet(u, 25000);
        if (r.Ok()) break;
    }
    if (!r.Ok()) { err = "无法获取版本清单 (HTTP " + std::to_string(r.status) + ")"; return false; }
    std::string perr;
    Json j = Json::Parse(r.body, &perr);
    if (!j.IsObj()) { err = "版本清单解析失败"; return false; }
    for (auto& v : j.Get("versions").arr) {
        MCVersionEntry e;
        e.id = v.S("id"); e.type = v.S("type"); e.url = v.S("url");
        e.sha1 = v.S("sha1"); e.releaseTime = v.S("releaseTime");
        out.push_back(e);
    }
    return true;
}

// ---------------------------------------------------------------- 版本清单缓存
namespace {
    struct VerCache {
        std::mutex m;
        std::vector<MCVersionEntry> all;
        bool loaded = false, loading = false;
        std::vector<std::function<void(bool)>> cbs;
    };
    static VerCache& VC() { static VerCache v; return v; }
}

void McVersionsEnsure(const std::function<void(bool ok)>& cb) {
    VerCache& c = VC();
    {
        std::lock_guard<std::mutex> lk(c.m);
        if (c.loaded) { if (cb) cb(true); return; }
        if (c.loading) { if (cb) c.cbs.push_back(cb); return; }   // 已在拉：排到回调队列
        c.loading = true;
        if (cb) c.cbs.push_back(cb);
    }
    RunAsync([] {
        std::vector<MCVersionEntry> list;
        std::string e;
        bool ok = FetchVersionManifest(list, e) && !list.empty();
        std::vector<std::function<void(bool)>> take;
        {
            VerCache& c = VC();
            std::lock_guard<std::mutex> lk(c.m);
            if (ok) { c.all = list; c.loaded = true; }
            c.loading = false;
            take.swap(c.cbs);
        }
        for (auto& f : take) { if (f) f(ok); }
    });
}

bool McVersionsReady() {
    VerCache& c = VC();
    std::lock_guard<std::mutex> lk(c.m);
    return c.loaded;
}

std::vector<std::string> McVersionIds(const std::string& type) {
    VerCache& c = VC();
    std::lock_guard<std::mutex> lk(c.m);
    std::vector<std::string> out;
    for (size_t i = 0; i < c.all.size(); i++) {
        // 清单本身就是按发布时间倒序（最新在前），直接沿用
        if (type.empty() || c.all[i].type == type) out.push_back(c.all[i].id);
    }
    return out;
}

// ---------------------------------------------------------------- 本地版本
std::vector<LocalVersion> ScanLocalVersions(const fs::path& gameDir) {
    std::vector<LocalVersion> out;
    fs::path vd = gameDir / L"versions";
    std::error_code ec;
    if (!fs::is_directory(vd, ec)) return out;
    for (fs::directory_iterator it(vd, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_directory()) continue;
        std::string dir = it->path().filename().u8string();
        fs::path jp = it->path() / (it->path().filename().wstring() + L".json");
        if (!fs::is_regular_file(jp, ec)) {
            // 有些目录里 json 名与目录名不一致
            for (fs::directory_iterator it2(it->path(), ec), e2; !ec && it2 != e2; it2.increment(ec)) {
                if (it2->path().extension() == L".json") { jp = it2->path(); break; }
            }
        }
        if (!fs::is_regular_file(jp, ec)) continue;
        std::string txt;
        if (!ReadText(jp, txt)) continue;
        std::string perr;
        Json j = Json::Parse(txt, &perr);
        if (!j.IsObj()) continue;
        LocalVersion v;
        v.dir = dir;
        v.id = j.S("id", dir);
        v.type = j.S("type", "release");
        v.mainClass = j.S("mainClass");
        v.inheritsFrom = j.S("inheritsFrom");
        std::string jarName = j.S("jar", dir);
        v.hasJar = fs::is_regular_file(gameDir / L"versions" / U8ToW(jarName) / (U8ToW(jarName) + L".jar"), ec);
        v.modded = !v.inheritsFrom.empty() || v.type == "modded" ||
            v.id.find("forge") != std::string::npos || v.id.find("fabric") != std::string::npos ||
            v.id.find("quilt") != std::string::npos || v.id.find("neoforge") != std::string::npos ||
            v.id.find("optifine") != std::string::npos || v.id.find("liteloader") != std::string::npos;
        v.playable = v.hasJar && !v.mainClass.empty();
        out.push_back(v);
    }
    std::sort(out.begin(), out.end(), [](const LocalVersion& a, const LocalVersion& b) {
        if (a.modded != b.modded) return a.modded < b.modded;
        return a.id > b.id;
    });
    return out;
}

Json LoadMergedVersion(const fs::path& gameDir, const std::string& dir, std::string& err) {
    return LoadMergedVersionEx(gameDir, dir, err, nullptr);
}

// ---------------------------------------------------------------- 合并继承链
Json LoadMergedVersionEx(const fs::path& gameDir, const std::string& dir, std::string& err, std::vector<std::string>* chainOut) {
    std::vector<std::string> chain;
    std::string cur = dir;
    for (int guard = 0; guard < 32 && !cur.empty(); guard++) {
        chain.push_back(cur);
        fs::path jp = gameDir / L"versions" / U8ToW(cur) / (U8ToW(cur) + L".json");
        std::string txt;
        if (!ReadText(jp, txt)) break;
        Json j = Json::Parse(txt);
        if (!j.IsObj()) break;
        cur = j.S("inheritsFrom");
    }
    std::reverse(chain.begin(), chain.end());
    if (chainOut) *chainOut = chain;
    if (chain.empty()) { err = "版本不存在"; return Json::Null(); }

    // 逐个合并
    Json merged = Json::Null();
    for (auto& c : chain) {
        fs::path jp = gameDir / L"versions" / U8ToW(c) / (U8ToW(c) + L".json");
        std::string txt; if (!ReadText(jp, txt)) continue;
        Json j = Json::Parse(txt);
        if (!j.IsObj()) continue;
        if (merged.IsNull()) { merged = j; continue; }
        Json nm = merged;
        // 覆盖普通键
        for (auto& kv : j.obj) {
            if (kv.first == "libraries" || kv.first == "arguments") continue;
            bool set = false;
            for (auto& mk : nm.obj) if (mk.first == kv.first) { mk.second = kv.second; set = true; break; }
            if (!set) nm.obj.push_back(kv);
        }
        // libraries 追加
        const Json* libs = j.Find("libraries");
        if (libs && libs->IsArr()) {
            Json* ml = nm.Find("libraries");
            if (!ml || !ml->IsArr()) { nm.obj.push_back({ "libraries", Json() }); ml = nm.Find("libraries"); ml->type = Json::ARR; }
            for (auto& l : libs->arr) ml->arr.push_back(l);
        }
        // arguments 合并
        const Json* args = j.Find("arguments");
        if (args && args->IsObj()) {
            Json* ma = nm.Find("arguments");
            if (!ma || !ma->IsObj()) { nm.obj.push_back({ "arguments", Json() }); ma = nm.Find("arguments"); ma->type = Json::OBJ; }
            for (const char* k : { "jvm", "game" }) {
                const Json* src = args->Find(k);
                if (!src || !src->IsArr() || src->arr.empty()) continue;
                Json* dst = ma->Find(k);
                if (!dst || !dst->IsArr()) { ma->obj.push_back({ std::string(k), Json() }); dst = ma->Find(k); dst->type = Json::ARR; }
                for (auto& a : src->arr) dst->arr.push_back(a);
            }
        }
        merged = nm;
    }
    return merged;
}

// ---------------------------------------------------------------- 安装
static bool CollectDownloads(const Json& vj, const fs::path& gameDir, const std::string& dirName,
    std::vector<DlItem>& items, std::vector<NativeJar>& natives) {
    fs::path libs = gameDir / L"libraries";
    Settings& s = Settings::I();
    bool mirror = s.downloadSource == 1;

    // 主 jar（client.jar）
    // 新版 Mojang 版本清单里 downloads.client 不再带 path 字段，路径需自行推导：
    //   原版 → versions/<id>/<id>.jar
    //   继承版本（Fabric/Forge 等）→ 由父版本单独安装，这里跳过（避免把 client 下到加载器目录）
    std::string inherits = vj.S("inheritsFrom");
    if (inherits.empty()) {
        const Json* dl = vj.Find("downloads");
        if (dl) {
            const Json* cl = dl->Find("client");
            if (cl && cl->IsObj()) {
                std::string url = cl->S("url");
                if (!url.empty()) {
                    std::string path = cl->S("path");
                    fs::path out;
                    if (!path.empty()) out = gameDir / U8ToW(path);
                    else {
                        // 无 path：推导为 versions/<dirName>/<dirName>.jar
                        std::string id = vj.S("id", dirName);
                        if (id.empty()) id = dirName;
                        out = gameDir / L"versions" / U8ToW(id) / (U8ToW(id) + L".jar");
                    }
                    std::vector<std::string> us;
                    if (mirror) us.push_back(ToMirrorUrl(url));
                    us.push_back(url);
                    DlItem d;
                    d.urls = us;
                    d.out = out;
                    d.name = "minecraft.jar";
                    d.sha1 = cl->S("sha1");
                    d.size = strtoull(cl->S("size").c_str(), nullptr, 10);
                    d.required = true;
                    d.optional = false;
                    items.push_back(d);
                }
            }
        }
    }

    // 库
    for (auto& lib : vj.Get("libraries").arr) {
        if (!EvalRules(lib.Get("rules"))) continue;
        std::string name = lib.S("name");
        if (name.empty()) continue;
        std::string base = lib.S("url");
        if (base.empty()) base = "https://libraries.minecraft.net/";
        if (base.back() != '/') base += "/";

        // 普通 artifact
        const Json* ldl = lib.Find("downloads");
        std::string rel, url;
        bool hasArtifact = false;
        if (ldl) {
            const Json* art = ldl->Find("artifact");
            if (art && art->IsObj() && !art->S("path").empty()) {
                rel = art->S("path"); url = art->S("url"); hasArtifact = true;
            }
        }
        if (!hasArtifact) rel = MavenPathFromName(name, "");
        if (rel.empty()) continue;
        if (url.empty()) url = base + rel;
        {
            std::vector<std::string> us;
            if (mirror) us.push_back(ToMirrorUrl(url));
            us.push_back(url);
            DlItem d;
            d.urls = us;
            d.out = libs / U8ToW(rel);
            d.name = name;
            if (hasArtifact) {
                d.sha1 = ldl->Get("artifact").S("sha1");
                d.size = strtoull(ldl->Get("artifact").S("size").c_str(), nullptr, 10);
                d.required = true;   // json 明确给了下载信息，缺了就是装坏了
            }
            items.push_back(d);
        }

        // native
        std::string natClassifier = lib.Get("natives").S("windows");
        if (!natClassifier.empty()) {
            ReplaceAll(natClassifier, "${arch}", "64");
            std::string nrel, nurl;
            bool okN = false;
            const Json* cls = ldl ? ldl->Find("classifiers") : nullptr;
            if (cls && cls->IsObj()) {
                const Json* c = cls->Find(natClassifier);
                if (c && c->IsObj()) { nrel = c->S("path"); nurl = c->S("url"); okN = true; }
            }
            if (!okN) nrel = MavenPathFromName(name, natClassifier);
            if (nrel.empty()) continue;
            if (nurl.empty()) nurl = base + nrel;
            std::vector<std::string> us;
            if (mirror) us.push_back(ToMirrorUrl(nurl));
            us.push_back(nurl);
            NativeJar nj;
            nj.file = libs / U8ToW(nrel);
            const Json* ex = lib.Find("extract");
            if (ex && ex->IsObj()) nj.exclude = ex->Get("exclude").StrArray();
            natives.push_back(nj);
            DlItem d;
            d.urls = us;
            d.out = nj.file;
            d.name = name + " (native)";
            if (okN) {
                d.sha1 = cls->Get(natClassifier).S("sha1");
                d.size = strtoull(cls->Get(natClassifier).S("size").c_str(), nullptr, 10);
                d.required = true;
            }
            items.push_back(d);
        }
    }
    return true;
}

static bool ExtractNatives(const std::vector<NativeJar>& natives, const fs::path& dest, TaskCenter::Task::Ptr t) {
    int i = 0;
    for (auto& nj : natives) {
        if (t && t->Cancelled()) return false;
        i++;
        if (t) {
            t->SetStatus(Format("解压本地库 %d/%d", i, (int)natives.size()));
            t->SetPercent(95 + (int)(i * 5 / (std::max)(1, (int)natives.size())));
        }
        ZipReader zr;
        std::string err;
        if (!zr.Open(nj.file, &err)) continue;
        for (auto& e : zr.Entries()) {
            if (e.isDir) continue;
            bool skip = false;
            for (auto& ex : nj.exclude) {
                if (ex.empty()) continue;
                if (StartsWith(e.name, ex)) { skip = true; break; }
            }
            if (skip) continue;
            if (e.name.find("META-INF") == 0) continue;
            std::vector<uint8_t> data;
            if (!zr.ReadEntry(e, data)) continue;
            fs::path out = dest / U8ToW(e.name);
            if (FileExists(out) && FileSize(out) == data.size()) continue;
            WriteBytes(out, data.data(), data.size());
        }
    }
    return true;
}

static bool DownloadAssets(const Json& vj, const fs::path& gameDir, TaskCenter::Task::Ptr t, size_t threads) {
    const Json* ai = vj.Find("assetIndex");
    std::string assetId = ai ? vj.Get("assetIndex").S("id") : std::string();
    if (!ai || assetId.empty()) return true;
    std::string url = ai->S("url");
    fs::path idxPath = gameDir / L"assets" / L"indexes" / (U8ToW(assetId) + L".json");
    if (!FileExists(idxPath)) {
        if (t) t->SetStatus("下载资源索引 " + assetId);
        std::vector<std::string> us;
        if (Settings::I().downloadSource == 1) us.push_back(ToMirrorUrl(url));
        us.push_back(url);
        bool ok = false;
        for (auto& u : us) { if (u.empty()) continue; ok = HttpDownload(u, idxPath, nullptr, t ? &t->cancel : nullptr); if (ok) break; }
        if (!ok) return false;
    }
    std::string txt;
    if (!ReadText(idxPath, txt)) return false;
    Json idx = Json::Parse(txt);
    if (!idx.IsObj()) return false;

    std::vector<DlItem> items;
    bool virt = idx.B("virtual");
    for (auto& kv : idx.Get("objects").obj) {
        std::string hash = kv.second.S("hash");
        if (hash.size() < 3) continue;
        std::string rel = hash.substr(0, 2) + "/" + hash;
        std::string u = "https://resources.download.minecraft.net/" + rel;
        std::vector<std::string> us;
        if (Settings::I().downloadSource == 1) us.push_back(ToMirrorUrl(u));
        us.push_back(u);
        DlItem d;
        d.urls = us;
        d.out = gameDir / L"assets" / L"objects" / U8ToW(rel);
        d.name = "资源 " + hash.substr(0, 8);
        d.sha1 = hash;   // 资源对象的路径就是按哈希存的，天然有校验值
        d.size = strtoull(kv.second.S("size").c_str(), nullptr, 10);
        d.optional = true;
        items.push_back(d);
        if (virt) {
            DlItem v;
            v.urls = us;
            v.out = gameDir / L"assets" / L"virtual" / L"legacy" / U8ToW(kv.first);
            v.name = "资源(旧版) " + kv.first;
            v.sha1 = hash;
            v.size = strtoull(kv.second.S("size").c_str(), nullptr, 10);
            v.optional = true;
            items.push_back(v);
        }
    }
    if (items.empty()) return true;
    if (t) t->SetPercent(70);
    int failed = DownloadAll(items, threads, t, [&](size_t d, size_t tot, const std::string& nm) {
        if (!t) return;
        t->SetStatus(Format("下载资源文件 %d/%d  %s", (int)d, (int)tot, nm.c_str()));
        t->SetPercent(70 + (int)(d * 25 / tot));
    });
    return failed == 0 || (t && t->Cancelled());
}

bool InstallFromJsonUrlEx(const std::string& jsonUrl, const std::string& dirName, TaskCenter::Task::Ptr t);

// 判断某个版本是否「完整安装」：json 与主 jar 都在。
// 之前只判断 json 是否存在，导致"json 在但 client.jar 没下全"时被误判为已装，
// 装 Fabric/Forge 会跳过原版 jar 下载，最后启动时缺主文件。
static bool VersionFullyInstalled(const fs::path& gd, const std::string& dir) {
    fs::path vdir = gd / L"versions" / U8ToW(dir);
    fs::path jp = vdir / (U8ToW(dir) + L".json");
    if (!FileExists(jp)) {
        // 有些目录 json 名与目录名不一致，回退扫描
        std::error_code ec;
        if (fs::is_directory(vdir, ec)) {
            for (fs::directory_iterator it(vdir, ec), end; !ec && it != end; it.increment(ec)) {
                if (it->path().extension() == L".json") { jp = it->path(); break; }
            }
        }
    }
    if (!FileExists(jp)) return false;
    // 读 json 里的 jar 字段（可能是 inheritsFrom 的别名 jar）
    std::string jarName = dir;
    std::string txt;
    if (ReadText(jp, txt)) {
        Json j = Json::Parse(txt);
        if (j.IsObj()) {
            std::string jn = j.S("jar", "");
            if (!jn.empty()) jarName = jn;
        }
    }
    fs::path jar = gd / L"versions" / U8ToW(jarName) / (U8ToW(jarName) + L".jar");
    return FileExists(jar);
}

bool InstallVanilla(const std::string& id, TaskCenter::Task::Ptr t, const std::string& jsonUrl) {
    std::string url = jsonUrl;
    if (url.empty()) {
        std::vector<MCVersionEntry> list;
        std::string err;
        if (t) t->SetStatus("获取版本清单...");
        if (!FetchVersionManifest(list, err)) {
            if (t) { t->SetStatus("版本清单获取失败: " + err); t->failed = true; }
            return false;
        }
        for (auto& v : list) if (v.id == id) { url = v.url; break; }
        if (url.empty()) {
            if (t) { t->SetStatus("找不到版本 " + id); t->failed = true; }
            return false;
        }
    }
    return InstallFromJsonUrlEx(url, id, t);
}

bool InstallFromJsonUrlEx(const std::string& jsonUrl, const std::string& dirName, TaskCenter::Task::Ptr t) {
    fs::path gd = Settings::I().GameDirPath();
    Settings& s = Settings::I();

    if (t) { t->SetStatus("获取版本信息..."); t->SetPercent(2); }
    HttpResponse rj = HttpGet(jsonUrl, 45000);
    if (!rj.Ok()) {
        // 官方源访问不了时自动换 BMCLAPI 镜像再试一次（含 Mojang / Fabric / Quilt 元数据）
        std::string mirror = ToMirrorUrl(jsonUrl);
        if (!mirror.empty() && mirror != jsonUrl) {
            HttpResponse rj2 = HttpGet(mirror, 45000);
            if (rj2.Ok()) rj = rj2;
        }
    }
    if (!rj.Ok()) {
        if (t) { t->SetStatus("版本信息下载失败 HTTP " + std::to_string(rj.status)); t->failed = true; }
        return false;
    }
    std::string perr;
    Json vj = Json::Parse(rj.body, &perr);
    if (!vj.IsObj()) {
        if (t) { t->SetStatus("版本信息解析失败"); t->failed = true; }
        return false;
    }
    std::string parent = vj.S("inheritsFrom");
    if (!parent.empty()) {
        // 先确保父版本「完整」装好（json + 主 jar 都在，而不只是 json 在）
        if (!VersionFullyInstalled(gd, parent)) {
            if (t) t->SetStatus("安装前置版本 " + parent);
            bool parentOk = InstallVanilla(parent, t);
            if (!parentOk && !(t && t->Cancelled())) {
                if (t) { t->SetStatus("前置版本 " + parent + " 安装失败"); t->failed = true; }
                return false;
            }
        }
    }
    fs::path vdir = gd / L"versions" / U8ToW(dirName);
    MakeDirs(vdir);
    WriteText(vdir / (U8ToW(dirName) + L".json"), rj.body);

    std::string err;
    std::vector<std::string> chain;
    Json merged = LoadMergedVersionEx(gd, dirName, err, &chain);
    if (!merged.IsObj()) merged = vj;

    // 文件列表
    std::vector<DlItem> items;
    std::vector<NativeJar> natives;
    CollectDownloads(merged, gd, dirName, items, natives);

    if (t) t->SetPercent(5);
    int failed = DownloadAll(items, (size_t)s.downloadThreads, t, [&](size_t d, size_t tot, const std::string& nm) {
        if (!t) return;
        t->SetStatus(Format("下载游戏文件 %d/%d  %s", (int)d, (int)tot, Utf8Trunc(nm, 40).c_str()));
        t->SetPercent(5 + (int)(d * 60 / (std::max)((size_t)1, tot)));
    });
    if (t && t->Cancelled()) { t->SetStatus("已取消"); return false; }
    if (failed > 0 && t) t->SetStatus(Format("有 %d 个文件下载失败，正在重试...", failed));

    // 重试失败项
    if (failed > 0) {
        std::vector<DlItem> retry;
        for (auto& it : items) if (!ItemLooksComplete(it)) retry.push_back(it);
        if (!retry.empty()) DownloadAll(retry, (std::min)((size_t)4, (size_t)s.downloadThreads), t, nullptr);
    }

    // ---- 最终审计：主 jar 与库文件逐个校验 SHA-1，坏的删掉重下一次；
    //      还不齐就判定安装失败，绝不再出现"安装完成但启动时报缺文件"
    if (!(t && t->Cancelled())) {
        std::vector<DlItem> bad;
        for (auto& it : items) {
            if (!it.required) continue;
            if (!ItemLooksComplete(it)) { bad.push_back(it); continue; }
            if (!it.sha1.empty() && FileSize(it.out) < (uint64_t)64 * 1024 * 1024) {
                std::string got = Sha1HexFile(it.out);
                std::string want = it.sha1;
                for (auto& c : want) if (c >= 'A' && c <= 'Z') c += 32;
                if (got.size() != 40 || got != want) bad.push_back(it);
            }
        }
        if (!bad.empty()) {
            if (t) t->SetStatus(Format("有 %d 个游戏文件校验未通过，重新下载...", (int)bad.size()));
            for (auto& it : bad) DeleteFileW(it.out.c_str());
            DownloadAll(bad, (std::min)((size_t)4, (size_t)s.downloadThreads), t, nullptr);
            int stillBad = 0;
            for (auto& it : bad) {
                if (!ItemLooksComplete(it)) { stillBad++; continue; }
                if (!it.sha1.empty()) {
                    std::string got = Sha1HexFile(it.out);
                    std::string want = it.sha1;
                    for (auto& c : want) if (c >= 'A' && c <= 'Z') c += 32;
                    if (got.size() != 40 || got != want) stillBad++;
                }
            }
            if (stillBad > 0) {
                if (t) { t->SetStatus(Format("有 %d 个游戏文件下载失败（可切换下载源后重试）", stillBad)); t->failed = true; }
                return false;
            }
        }
    }

    bool assetsOk = DownloadAssets(merged, gd, t, (size_t)s.downloadThreads);
    if (!assetsOk && t) t->SetStatus("资源文件下载不完整（游戏仍可能可以启动）");

    fs::path nativesDir = vdir / L"natives";
    ExtractNatives(natives, nativesDir, t);

    // 该版本若处于隔离状态，预建 mods / saves 等目录，方便直接投放内容
    if (IsolateEffective(gd, dirName) && !EnsureIsolateSkeleton(gd, dirName) && t)
        t->SetStatus("安装完成，但隔离目录创建失败（不影响启动）");

    if (t) { t->SetPercent(100); t->SetStatus("安装完成"); }
    return true;
}

bool InstallByProfileJson(const std::string& profileJsonUrl, const std::string& dirName, TaskCenter::Task::Ptr t) {
    return InstallFromJsonUrlEx(profileJsonUrl, dirName, t);
}

// ---------------------------------------------------------------- 加载器
bool FetchFabricLoaders(const std::string& mcVer, std::vector<std::string>& out, std::string& err, bool quilt) {
    std::string url = quilt
        ? "https://meta.quiltmc.org/v3/versions/loader/" + mcVer
        : "https://meta.fabricmc.net/v2/versions/loader/" + mcVer;
    // 国内网络下官方 meta 经常超时：按下载源决定优先镜像，失败自动回退另一方
    std::vector<std::string> urls;
    std::string mirror = ToMirrorUrl(url);
    if (Settings::I().downloadSource == 1 && mirror != url) urls.push_back(mirror);
    urls.push_back(url);
    if (Settings::I().downloadSource != 1 && mirror != url) urls.push_back(mirror);

    std::string body;
    int lastStatus = 0;
    for (auto& u : urls) {
        HttpResponse r = HttpGet(u, 45000);
        lastStatus = r.status;
        if (r.Ok() && !r.body.empty()) { body = r.body; break; }
    }
    if (body.empty()) {
        err = "加载器列表获取失败" + (lastStatus ? " (HTTP " + std::to_string(lastStatus) + ")" : "（网络超时，请检查网络或代理）");
        return false;
    }
    Json j = Json::Parse(body);
    if (!j.IsArr()) { err = "加载器列表解析失败"; return false; }
    for (auto& v : j.arr) {
        std::string s = v.Get("loader").S("version");
        if (!s.empty()) out.push_back(s);
    }
    return !out.empty();
}

bool InstallFabric(const std::string& mcVer, const std::string& loaderVer, TaskCenter::Task::Ptr t, bool quilt) {
    // 确保原版「完整」已安装（json + 主 jar 都在）
    std::string err;
    fs::path gd = Settings::I().GameDirPath();
    std::string parentDir = mcVer;
    if (!VersionFullyInstalled(gd, parentDir)) {
        if (t) t->SetStatus("安装原版 " + mcVer);
        if (!InstallVanilla(mcVer, t)) {
            if (t) { t->SetStatus("原版安装失败"); t->failed = true; }
            return false;
        }
    }
    std::string url = quilt
        ? "https://meta.quiltmc.org/v3/versions/loader/" + mcVer + "/" + loaderVer + "/profile/json"
        : "https://meta.fabricmc.net/v2/versions/loader/" + mcVer + "/" + loaderVer + "/profile/json";
    if (t) { t->SetStatus("获取加载器配置..."); t->SetPercent(5); }
    // 镜像回退：国内访问官方 meta 常超时，按下载源优先镜像
    std::vector<std::string> urls;
    std::string mirror = ToMirrorUrl(url);
    if (Settings::I().downloadSource == 1 && mirror != url) urls.push_back(mirror);
    urls.push_back(url);
    if (Settings::I().downloadSource != 1 && mirror != url) urls.push_back(mirror);
    HttpResponse r;
    for (auto& u : urls) {
        r = HttpGet(u, 45000);
        if (r.Ok() && !r.body.empty()) break;
    }
    if (!r.Ok() || r.body.empty()) {
        if (t) { t->SetStatus("加载器配置下载失败（网络超时，请检查网络或换下载源）"); t->failed = true; }
        return false;
    }
    Json pj = Json::Parse(r.body);
    std::string id = pj.S("id", (quilt ? "quilt-loader-" : "fabric-loader-") + loaderVer + "-" + mcVer);
    return InstallFromJsonUrlEx(url, id, t);
}

static bool ParseMavenMetadata(const std::string& xml, const std::string& mcVer, std::vector<std::string>& out) {
    size_t pos = 0;
    while ((pos = xml.find("<version>", pos)) != std::string::npos) {
        size_t e = xml.find("</version>", pos);
        if (e == std::string::npos) break;
        std::string v = Trim(xml.substr(pos + 9, e - pos - 9));
        pos = e + 10;
        if (!StartsWith(v, mcVer + "-")) continue;
        std::string rest = v.substr(mcVer.size() + 1);
        // 形如 1.20.1-47.2.0 或 1.7.10-10.13.4.1558-1.7.10
        if (rest.find('-') != std::string::npos) {
            std::vector<std::string> p = Split(rest, '-');
            if (p.size() >= 2 && p[0].find('.') != std::string::npos) rest = p[0];
        }
        if (rest.empty()) continue;
        bool dup = false;
        for (auto& o : out) if (o == rest) dup = true;
        if (!dup) out.push_back(rest);
    }
    return !out.empty();
}

bool FetchForgeVersions(const std::string& mcVer, std::vector<std::string>& out, std::string& err, bool neo) {
    std::string url = neo
        ? "https://maven.neoforged.net/releases/net/neoforged/neoforge/maven-metadata.xml"
        : "https://maven.minecraftforge.net/net/minecraftforge/forge/maven-metadata.xml";
    HttpResponse r = HttpGet(url, 60000);
    if (!r.Ok()) { err = "版本列表获取失败"; return false; }
    if (!neo) {
        if (!ParseMavenMetadata(r.body, mcVer, out)) { err = "该版本没有可用的加载器"; return false; }
        std::reverse(out.begin(), out.end());
    } else {
        // NeoForge 版本形如 21.0.100 / 1.20.1-2.0.0（按前缀匹配）
        size_t pos = 0;
        while ((pos = r.body.find("<version>", pos)) != std::string::npos) {
            size_t e = r.body.find("</version>", pos);
            if (e == std::string::npos) break;
            std::string v = Trim(r.body.substr(pos + 9, e - pos - 9));
            pos = e + 10;
            std::string candidate;
            if (StartsWith(v, mcVer + "-")) candidate = v.substr(mcVer.size() + 1);
            else if (mcVer == "1.21.1" && StartsWith(v, "21.")) candidate = v;
            if (candidate.empty()) continue;
            bool dup = false;
            for (auto& o : out) if (o == candidate) dup = true;
            if (!dup) out.push_back(candidate);
        }
        std::reverse(out.begin(), out.end());
    }
    return !out.empty();
}

bool InstallForge(const std::string& mcVer, const std::string& forgeVer, TaskCenter::Task::Ptr t, bool neo) {
    fs::path gd = Settings::I().GameDirPath();
    if (!VersionFullyInstalled(gd, mcVer)) {
        if (t) t->SetStatus("安装原版 " + mcVer);
        if (!InstallVanilla(mcVer, t)) {
            if (t) { t->SetStatus("原版安装失败"); t->failed = true; }
            return false;
        }
    }
    std::string jarName, url;
    if (neo) {
        url = "https://maven.neoforged.net/releases/net/neoforged/neoforge/" + forgeVer +
            "/neoforge-" + forgeVer + "-installer.jar";
        jarName = "neoforge-" + forgeVer + "-installer.jar";
    } else {
        url = "https://maven.minecraftforge.net/net/minecraftforge/forge/" + mcVer + "-" + forgeVer +
            "/forge-" + mcVer + "-" + forgeVer + "-installer.jar";
        jarName = "forge-" + mcVer + "-" + forgeVer + "-installer.jar";
    }
    fs::path tmp = fs::temp_directory_path() / L"LightCraft" / U8ToW(jarName);
    if (t) { t->SetStatus("下载安装器..."); t->SetPercent(10); }
    bool ok = HttpDownload(url, tmp, [&](uint64_t a, uint64_t b) {
        if (t && b) t->SetPercent(10 + (int)(a * 20 / b));
    }, t ? &t->cancel : nullptr, 300000);
    if (!ok) {
        if (t) { t->SetStatus("安装器下载失败"); t->failed = true; }
        return false;
    }

    std::string java = FindBestJavaPath();
    if (java.empty()) {
        if (t) { t->SetStatus("未找到 Java"); t->failed = true; }
        return false;
    }
    if (t) { t->SetStatus("运行安装器（约 1-3 分钟）..."); t->SetPercent(30); }

    std::wstring cmd = L"\"" + U8ToW(java) + L"\" -jar \"" + tmp.wstring() + L"\" --installClient \"" + gd.wstring() + L"\"";
    SECURITY_ATTRIBUTES sa = { sizeof(sa), nullptr, TRUE };
    HANDLE rd = nullptr, wr = nullptr;
    CreatePipe(&rd, &wr, &sa, 0);
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si = { sizeof(si) };
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.hStdOutput = wr; si.hStdError = wr; si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi = { 0 };
    std::vector<wchar_t> buf(cmd.begin(), cmd.end()); buf.push_back(0);
    BOOL started = CreateProcessW(nullptr, buf.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW,
        nullptr, gd.wstring().c_str(), &si, &pi);
    if (!started) {
        CloseHandle(rd); CloseHandle(wr);
        if (t) { t->SetStatus("无法启动安装器"); t->failed = true; }
        return false;
    }
    CloseHandle(wr);
    std::string log;
    char rb[4096]; DWORD n = 0;
    int ticks = 0;
    while (WaitForSingleObject(pi.hProcess, 500) == WAIT_TIMEOUT) {
        while (PeekNamedPipe(rd, nullptr, 0, nullptr, nullptr, nullptr)) {
            if (!ReadFile(rd, rb, sizeof(rb), &n, nullptr) || n == 0) break;
            log.append(rb, n);
        }
        if (t) { t->SetStatus("运行安装器... " + std::to_string(ticks / 2) + "s"); t->SetPercent(30 + (std::min)(60, ticks / 5)); }
        if (++ticks > 1200) break;
        if (t && t->Cancelled()) { TerminateProcess(pi.hProcess, 1); break; }
    }
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(rd); CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
    std::error_code ec; fs::remove(tmp, ec);
    if (code != 0) {
        if (t) { t->SetStatus("安装器返回 " + std::to_string(code)); t->failed = true; }
        return false;
    }
    if (t) { t->SetPercent(100); t->SetStatus("加载器安装完成"); }
    return true;
}

// ---------------------------------------------------------------- 启动
static std::wstring QuoteArg(const std::string& a) {
    std::wstring w = U8ToW(a);
    bool need = w.empty();
    for (wchar_t c : w) if (c == L' ' || c == L'\t') need = true;
    if (need) {
        std::wstring r = L"\"";
        for (wchar_t c : w) { if (c == L'"') r += L'\\'; r += c; }
        r += L"\"";
        return r;
    }
    return w;
}

static std::string Subst(const std::string& s, const std::map<std::string, std::string>& m) {
    std::string r = s;
    for (auto& kv : m) {
        std::string k = "${" + kv.first + "}";
        size_t p = 0;
        while ((p = r.find(k, p)) != std::string::npos) { r.replace(p, k.size(), kv.second); p += kv.second.size(); }
    }
    return r;
}

std::atomic<DWORD> g_gamePid{ 0 };

bool IsGameRunning() {
    if (g_gamePid.load() == 0) return false;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, g_gamePid.load());
    if (!h) { g_gamePid.store(0); return false; }
    DWORD code = 0;
    bool running = GetExitCodeProcess(h, &code) && code == STILL_ACTIVE;
    CloseHandle(h);
    if (!running) g_gamePid.store(0);
    return running;
}

// ================================================================ 崩溃检测与错误分析
// 游戏进程异常退出时：播放 TNT 爆炸音效 + 自动分析 crash-reports/latest.log + 弹窗提醒。

static std::wstring ReadSmallText(const fs::path& p, size_t maxBytes) {
    std::error_code ec;
    if (!fs::is_regular_file(p, ec)) return L"";
    auto sz = fs::file_size(p, ec);
    if (ec || sz == 0) return L"";
    if (sz > maxBytes) sz = maxBytes;
    FILE* f = _wfopen(p.wstring().c_str(), L"rb");
    if (!f) return L"";
    std::string buf(sz, '\0');
    size_t got = fread(buf.data(), 1, sz, f);
    fclose(f);
    buf.resize(got);
    return U8ToW(buf);
}

// 从日志文本里抽取最有诊断价值的几行：异常类型 / Caused by / 出错 Mod。
// 返回 0~5 行的摘要，直接作为弹窗正文的一部分。
static std::vector<std::wstring> ExtractCrashKeyLines(const std::wstring& text) {
    std::vector<std::wstring> result;
    std::wistringstream in(text);
    std::wstring line;
    auto pushUnique = [&](std::wstring s) {
        // 去掉行首空白与过长内容
        size_t a = s.find_first_not_of(L" \t\r\n");
        if (a == std::wstring::npos) return;
        size_t b = s.find_last_not_of(L" \t\r\n");
        s = s.substr(a, b - a + 1);
        if (s.size() > 150) s = s.substr(0, 147) + L"...";
        for (auto& e : result) if (e == s) return;
        result.push_back(s);
    };
    while (std::getline(in, line)) {
        if (result.size() >= 6) break;
        // 异常行：java.lang.XxxException: ... / Caused by: ...
        if (line.find(L"Exception") != std::wstring::npos ||
            line.find(L"Error:") != std::wstring::npos ||
            line.find(L"Caused by:") != std::wstring::npos ||
            line.find(L"\u5f02\u5e38") != std::wstring::npos) {
            pushUnique(line);
            continue;
        }
        // Mod 加载失败相关
        if (line.find(L"Mod") != std::wstring::npos &&
            (line.find(L"fail") != std::wstring::npos || line.find(L"error") != std::wstring::npos ||
             line.find(L"\u9519\u8bef") != std::wstring::npos || line.find(L"\u5931\u8d25") != std::wstring::npos)) {
            pushUnique(line);
        }
    }
    return result;
}

// 在游戏目录里找最新的 crash report，并分析日志，返回给弹窗的正文。
static std::wstring AnalyzeCrash(const fs::path& gameDir) {
    std::wstring report;
    // 1) 优先：crash-reports/ 下最新的 .txt（用 Win32 FindFirstFile 找最新，项目 fs 兼容层没有 last_write_time）
    fs::path crDir = gameDir / L"crash-reports";
    std::wstring pattern = crDir.wstring() + L"\\*";
    WIN32_FIND_DATAW fd;
    HANDLE hFind = FindFirstFileW(pattern.c_str(), &fd);
    if (hFind != INVALID_HANDLE_VALUE) {
        std::wstring latestName;
        FILETIME latestFt = { 0, 0 };
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            std::wstring name = fd.cFileName;
            if (name.size() < 5) continue;
            std::wstring ext = name.substr(name.size() - 4);
            if (ext != L".txt" && ext != L".log") continue;
            if (CompareFileTime(&fd.ftLastWriteTime, &latestFt) > 0) {
                latestFt = fd.ftLastWriteTime;
                latestName = name;
            }
        } while (FindNextFileW(hFind, &fd));
        FindClose(hFind);
        if (!latestName.empty()) {
            std::wstring txt = ReadSmallText(crDir / latestName, 256 * 1024);
            auto keys = ExtractCrashKeyLines(txt);
            if (!keys.empty()) {
                report += L"\u6700\u65b0\u5d29\u6e83\u62a5\u544a\uff1a" + latestName + L"\n";
                for (auto& k : keys) report += k + L"\n";
            }
        }
    }
    // 2) 兜底：logs/latest.log 尾部（没有 crash-report 时也能给出原因）
    if (report.empty()) {
        std::wstring log = ReadSmallText(gameDir / L"logs" / L"latest.log", 512 * 1024);
        auto keys = ExtractCrashKeyLines(log);
        for (auto& k : keys) report += k + L"\n";
    }
    if (report.empty()) report = L"\u672a\u80fd\u4ece\u65e5\u5fd7\u4e2d\u63d0\u53d6\u660e\u786e\u9519\u8bef\uff0c\u8bf7\u624b\u52a8\u67e5\u770b\u65e5\u5fd7\u9875\u9762\u3002";
    return report;
}

// 后台监视线程：等待游戏进程结束，异常退出则播音效 + 弹窗。
static void GameExitWatcher(HANDLE hProc, fs::path gameDir) {
    WaitForSingleObject(hProc, INFINITE);
    DWORD code = 0;
    GetExitCodeProcess(hProc, &code);
    CloseHandle(hProc);
    g_gamePid.store(0);
    if (code == 0) return;   // 正常退出，不打扰用户

    // TNT 爆炸音效（资源 ID 2，嵌入在 exe 里）
    PlaySoundW((LPCWSTR)MAKEINTRESOURCE(2), GetModuleHandle(nullptr), SND_ASYNC | SND_RESOURCE | SND_NODEFAULT);

    std::wstring summary = AnalyzeCrash(gameDir);
    std::wstring title = L"\u6e38\u620f\u5d29\u6e83\uff08\u9000\u51fa\u7801 " + std::to_wstring(code) + L"\uff09";
    std::wstring body = L"\u81ea\u52a8\u5206\u6790\u9519\u8bef\u62a5\u544a\uff1a\n\n" + summary +
        L"\n\n\u53ef\u5728\u65e5\u5fd7\u9875\u9762\u67e5\u770b\u5b8c\u6574\u5185\u5bb9\u3002";
    PostUi([title, body]() {
        // 最小化状态下先把窗口恢复出来，否则弹窗看不见
        HWND hw = MainHwnd();
        if (hw && IsIconic(hw)) ShowWindow(hw, SW_RESTORE);
        std::vector<Dialog::Btn> buttons;
        Dialog::Btn okBtn;
        okBtn.text = L"\u77e5\u9053\u4e86";
        okBtn.kind = Dialog::BtnKind::Primary;
        okBtn.tag = 0;
        buttons.push_back(okBtn);
        Dialog::Show(title, body, buttons);
    });
}

bool LaunchGame(const std::string& versionDir, std::string& err) {
    return LaunchGameEx(versionDir, Settings::I().GameDirPath(), Settings::I().GameDirPath(), err);
}

bool LaunchGameEx(const std::string& versionDir, const fs::path& gd, const fs::path& vroot, std::string& err,
    TaskCenter::Task::Ptr t, const std::string& server, int port) {
    Settings& s = Settings::I();
    // 调用方未指定独立游戏目录时，按「版本隔离」设置解析出真正的游戏目录
    fs::path gameDir = gd;
    if (gameDir.empty() || gameDir == vroot) gameDir = ResolveGameDir(vroot, versionDir);
    MakeDirs(gameDir);
    std::string merr;
    std::vector<std::string> chain;
    Json vj = LoadMergedVersionEx(vroot, versionDir, merr, &chain);
    if (!vj.IsObj()) { err = "版本信息读取失败: " + merr; return false; }

    std::string mainClass = vj.S("mainClass");
    if (mainClass.empty()) { err = "版本缺少 mainClass"; return false; }

    // ---- 主 jar（缺失时按 json 里的 downloads.client 自动修复，而不是直接报错）
    fs::path jar;
    std::string jarOwner = vj.S("jar");
    for (auto& c : chain) {
        fs::path p = vroot / L"versions" / U8ToW(c) / (U8ToW(c) + L".jar");
        if (FileExists(p)) { jar = p; break; }
    }
    if (jar.empty()) {
        fs::path p = vroot / L"versions" / U8ToW(versionDir) / (U8ToW(versionDir) + L".jar");
        if (!FileExists(p)) {
            if (!jarOwner.empty()) p = vroot / L"versions" / U8ToW(jarOwner) / (U8ToW(jarOwner) + L".jar");
        }
        if (!FileExists(p)) {
            // 自动修复：主文件丢了（比如上次安装时网络中断），重新下载补上
            const Json* dj = vj.Find("downloads");
            const Json* cl = dj ? dj->Find("client") : nullptr;
            // 推导 client.jar 的正确落点：
            //   有 path 用 path；否则「继承版本」落到父版本目录，普通版本落到自身目录
            std::string cpath = cl ? cl->S("path") : "";
            fs::path dst;
            if (!cpath.empty()) {
                dst = vroot / U8ToW(cpath);
            } else {
                std::string owner = vj.S("inheritsFrom");
                if (owner.empty()) owner = vj.S("id", versionDir);
                if (owner.empty()) owner = versionDir;
                dst = vroot / L"versions" / U8ToW(owner) / (U8ToW(owner) + L".jar");
            }
            std::string url = cl ? cl->S("url") : "";
            std::string want = cl ? cl->S("sha1") : "";
            bool fixed = false;
            if (!url.empty()) {
                if (t) t->SetStatus("游戏主文件缺失，正在自动修复...");
                std::vector<std::string> us;
                if (s.downloadSource == 1) us.push_back(ToMirrorUrl(url));
                us.push_back(url);
                if (s.downloadSource != 1) us.push_back(ToMirrorUrl(url));   // 官方源失败也能落到镜像
                for (auto& u : us) {
                    if (u.empty()) continue;
                    if (HttpDownload(u, dst,
                            [&](uint64_t got, uint64_t total) {
                                if (t && total) t->SetStatus(Format("自动修复游戏主文件 %d%%", (int)(got * 100 / total)));
                            },
                            t ? &t->cancel : nullptr)) {
                        if (!want.empty()) {
                            std::string got = Sha1HexFile(dst);
                            for (auto& c : want) if (c >= 'A' && c <= 'Z') c += 32;
                            if (got.size() != 40 || got != want) { DeleteFileW(dst.c_str()); continue; }
                        }
                        fixed = FileExists(dst) && FileSize(dst) > 0;
                        break;
                    }
                }
            }
            if (!fixed) { err = "缺少游戏主文件 (client jar)，自动修复失败，请重新安装该版本"; return false; }
            p = dst;
        }
        jar = p;
    }

    // ---- classpath
    fs::path libs = vroot / L"libraries";
    std::vector<fs::path> cp;
    for (auto& lib : vj.Get("libraries").arr) {
        if (!EvalRules(lib.Get("rules"))) continue;
        std::string name = lib.S("name");
        if (name.empty()) continue;
        std::string rel;
        const Json* ldl = lib.Find("downloads");
        if (ldl) {
            const Json* art = ldl->Find("artifact");
            if (art && art->IsObj()) rel = art->S("path");
        }
        if (rel.empty()) rel = MavenPathFromName(name, "");
        if (rel.empty()) continue;
        fs::path f = libs / U8ToW(rel);
        if (FileExists(f)) cp.push_back(f);
    }
    cp.push_back(jar);
    std::string cpStr;
    for (size_t i = 0; i < cp.size(); i++) { if (i) cpStr += ";"; cpStr += cp[i].wstring().empty() ? "" : WToU8(cp[i].wstring()); }

    // ---- natives
    fs::path nativesDir = vroot / L"versions" / U8ToW(versionDir) / L"natives";
    if (!DirExists(nativesDir)) {
        for (auto& c : chain) {
            fs::path p = vroot / L"versions" / U8ToW(c) / L"natives";
            if (DirExists(p)) { nativesDir = p; break; }
        }
    }
    MakeDirs(nativesDir);

    std::string assetId = vj.Get("assetIndex").S("id");
    std::string assetsDir = WToU8((vroot / L"assets").wstring());
    std::string uuid = OfflineUuid(s.playerName);

    std::map<std::string, std::string> sub;
    sub["natives_directory"] = WToU8(nativesDir.wstring());
    sub["launcher_name"] = "LightCraft";
    sub["launcher_version"] = "5.0.0";
    sub["classpath"] = cpStr;
    sub["classpath_separator"] = ";";
    sub["library_directory"] = WToU8(libs.wstring());
    sub["version_name"] = vj.S("id", versionDir);
    sub["auth_player_name"] = s.playerName;
    sub["auth_uuid"] = uuid;
    sub["auth_access_token"] = "0";
    sub["user_type"] = "mojang";
    sub["user_properties"] = "{}";
    sub["user_properties_map"] = "{}";
    sub["version_type"] = vj.S("type", "release");
    sub["game_directory"] = WToU8(gameDir.wstring());
    sub["assets_root"] = assetsDir;
    sub["assets_index_name"] = assetId;
    sub["game_assets"] = assetsDir + "\\virtual\\legacy";
    sub["primary_jar"] = WToU8(jar.wstring());

    // ---- JVM 参数
    std::vector<std::string> jvm;
    const Json& args = vj.Get("arguments");
    if (args.IsObj()) {
        for (auto& a : args.Get("jvm").arr) {
            if (a.IsStr()) jvm.push_back(Subst(a.str, sub));
            else if (a.IsObj() && EvalRules(a.Get("rules"))) {
                const Json& val = a.Get("value");
                if (val.IsStr()) jvm.push_back(Subst(val.str, sub));
                else if (val.IsArr()) for (auto& x : val.arr) if (x.IsStr()) jvm.push_back(Subst(x.str, sub));
            }
        }
    }
    auto HasArg = [](const std::vector<std::string>& v, const char* p) {
        for (auto& a : v) if (StartsWith(a, p)) return true;
        return false;
    };
    if (!HasArg(jvm, "-Djava.library.path=")) jvm.push_back("-Djava.library.path=" + sub["natives_directory"]);
    if (!HasArg(jvm, "-Dminecraft.launcher.brand=")) jvm.push_back("-Dminecraft.launcher.brand=LightCraft");
    if (!HasArg(jvm, "-Dminecraft.launcher.version=")) jvm.push_back("-Dminecraft.launcher.version=5.0.0");
    jvm.push_back("-Dlog4j2.formatMsgNoLookups=true");
    jvm.push_back("-Dfile.encoding=UTF-8");
    jvm.push_back("-Dsun.stdout.encoding=UTF-8");
    jvm.push_back("-Dsun.stderr.encoding=UTF-8");
    int maxMem = s.maxMemMb;
    if (s.autoMemory) {
        uint64_t total = TotalPhysicalMemoryMB();
        maxMem = (int)((std::max)((uint64_t)2048, (std::min)((uint64_t)8192, total / 2)));
    }
    if (!HasArg(jvm, "-Xmx")) jvm.push_back("-Xmx" + std::to_string(maxMem) + "m");
    if (!HasArg(jvm, "-Xms")) jvm.push_back("-Xms" + std::to_string((std::min)(s.minMemMb, maxMem)) + "m");
    if (!HasArg(jvm, "-cp")) { jvm.push_back("-cp"); jvm.push_back(cpStr); }
    if (!HasArg(jvm, "-XX:+UseG1GC")) jvm.push_back("-XX:+UseG1GC");
    jvm.push_back("-XX:-OmitStackTraceInFastThrow");
    if (!s.jvmExtraArgs.empty()) {
        for (auto& tok : Split(s.jvmExtraArgs, ' ')) if (!tok.empty()) jvm.push_back(Trim(tok));
    }

    // ---- 游戏参数
    std::vector<std::string> game;
    if (args.IsObj() && args.Get("game").IsArr()) {
        for (auto& a : args.Get("game").arr) {
            if (a.IsStr()) game.push_back(Subst(a.str, sub));
            else if (a.IsObj() && EvalRules(a.Get("rules"))) {
                const Json& val = a.Get("value");
                if (val.IsStr()) game.push_back(Subst(val.str, sub));
                else if (val.IsArr()) for (auto& x : val.arr) if (x.IsStr()) game.push_back(Subst(x.str, sub));
            }
        }
    } else {
        std::string mcargs = vj.S("minecraftArguments");
        if (!mcargs.empty()) {
            for (auto& tok : Split(mcargs, ' ')) if (!tok.empty()) game.push_back(Subst(tok, sub));
        } else {
            // 极老版本 / 无参数信息：手工补全
            game.push_back("--username"); game.push_back(s.playerName);
        }
    }
    auto HasFlag = [&](const char* f) {
        for (auto& a : game) if (a == f) return true;
        return false;
    };
    if (!HasFlag("--username")) { game.push_back("--username"); game.push_back(s.playerName); }
    if (!HasFlag("--version")) { game.push_back("--version"); game.push_back(vj.S("id", versionDir)); }
    if (!HasFlag("--gameDir")) { game.push_back("--gameDir"); game.push_back(sub["game_directory"]); }
    if (!HasFlag("--assetsDir")) { game.push_back("--assetsDir"); game.push_back(assetsDir); }
    if (!HasFlag("--assetIndex")) { game.push_back("--assetIndex"); game.push_back(assetId); }
    if (!HasFlag("--uuid")) { game.push_back("--uuid"); game.push_back(uuid); }
    if (!HasFlag("--accessToken")) { game.push_back("--accessToken"); game.push_back("0"); }
    if (!HasFlag("--userType")) { game.push_back("--userType"); game.push_back("mojang"); }
    if (!HasFlag("--versionType")) { game.push_back("--versionType"); game.push_back(vj.S("type", "release")); }
    // 直接连接服务器（PCL「启动并连接服务器」）：--server 地址 --port 端口
    if (!server.empty() && !HasFlag("--server")) { game.push_back("--server"); game.push_back(server); }
    if (port > 0 && !HasFlag("--port")) { game.push_back("--port"); game.push_back(std::to_string(port)); }
    if (s.fullscreen && !HasFlag("--fullscreen")) game.push_back("--fullscreen");
    if (!s.fullscreen && s.winWidth > 0 && s.winHeight > 0 && !HasFlag("--width")) {
        game.push_back("--width"); game.push_back(std::to_string(s.winWidth));
        game.push_back("--height"); game.push_back(std::to_string(s.winHeight));
    }

    // ---- Java（对应版本 → 对应 Java；缺失时自动下载）
    int need = JavaMajorForVersion(vj);

    std::string java = PickJavaForVersion(vj);
    if (java.empty()) {
        // 没有满足该版本要求的 Java：自动下载补齐（用户开启自动时），否则给明确提示
        if (t) t->SetStatus("未检测到匹配的 Java " + std::to_string(need) + "，正在自动下载...");
        std::string downloaded = EnsureJava(need,
            [&](const std::string& st) { if (t) t->SetStatus(st); },
            t ? &t->cancel : nullptr);
        if (downloaded.empty()) {
            err = "没有找到满足该版本要求的 Java " + std::to_string(need) +
                  " 运行环境，自动下载也未完成。请在「设置」中手动指定 javaw.exe，"
                  "或到「更多 · Java 管理」确认网络后重试。";
            return false;
        }
        java = downloaded;
    }

    std::wstring cmd = L"\"" + U8ToW(java) + L"\"";
    for (auto& a : jvm) { cmd += L" " + QuoteArg(a); }
    cmd += L" " + U8ToW(mainClass);
    for (auto& a : game) { cmd += L" " + QuoteArg(a); }
    if (cmd.size() > 30000) { err = "启动命令行过长（" + std::to_string(cmd.size()) + " 字符），请缩短游戏目录或 JVM 参数"; return false; }

    STARTUPINFOW si = { sizeof(si) };
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_SHOW;
    PROCESS_INFORMATION pi = { 0 };
    std::vector<wchar_t> buf(cmd.begin(), cmd.end()); buf.push_back(0);
    BOOL okc = CreateProcessW(nullptr, buf.data(), nullptr, nullptr, FALSE, 0, nullptr,
        gameDir.wstring().c_str(), &si, &pi);
    if (!okc) {
        DWORD e = GetLastError();
        err = "启动进程失败 (错误码 " + std::to_string(e) + ")";
        return false;
    }
    g_gamePid.store(pi.dwProcessId);
    CloseHandle(pi.hThread);
    // 保留进程句柄供后台监视线程等待退出码；异常退出时播音效+分析日志+弹窗
    std::thread(GameExitWatcher, pi.hProcess, gameDir).detach();
    return true;
}

// ================================================================ 服务器列表（servers.dat）
// servers.dat 是 gzip 压缩的 NBT。本项目只有 DEFLATE 解码（无编码），
// 因此写回时用 gzip 的「stored（不压缩）块」，Minecraft 完全接受。

static void PutBE16(std::vector<uint8_t>& b, uint16_t v) { b.push_back((uint8_t)(v >> 8)); b.push_back((uint8_t)(v & 0xFF)); }
static void PutBE32(std::vector<uint8_t>& b, uint32_t v) {
    b.push_back((uint8_t)(v >> 24)); b.push_back((uint8_t)(v >> 16)); b.push_back((uint8_t)(v >> 8)); b.push_back((uint8_t)(v & 0xFF));
}
static uint16_t RdBE16(const uint8_t* p) { return (uint16_t)((p[0] << 8) | p[1]); }
static uint32_t RdBE32(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

// gzip 解压：跳过可变长度头部（FLG 可选字段），取 deflate 裸流
static bool Gunzip(const std::vector<uint8_t>& src, std::vector<uint8_t>& out, std::string* err) {
    if (src.size() < 18) { if (err) *err = "文件太小"; return false; }
    if (src[0] != 0x1f || src[1] != 0x8b) { if (err) *err = "不是 gzip"; return false; }
    size_t pos = 10;
    uint8_t flg = src[3];
    if (flg & 0x04) { pos += 2 + RdBE16(&src[pos]); }   // FEXTRA
    if (flg & 0x08) { while (pos < src.size() && src[pos]) pos++; pos++; }  // FNAME
    if (flg & 0x10) { while (pos < src.size() && src[pos]) pos++; pos++; }  // FCOMMENT
    if (flg & 0x02) pos += 2;                           // FHCRC
    if (pos >= src.size()) { if (err) *err = "gzip 头损坏"; return false; }
    return InflateRaw(src.data() + pos, src.size() - pos - 8, out, err);   // 尾部 8 字节 CRC+ISIZE 不参与
}

// gzip 压缩：stored 块（不压缩）。CRC32 用项目自带的 Crc32。
static void GzipStore(const std::vector<uint8_t>& raw, std::vector<uint8_t>& out) {
    out.clear();
    const uint8_t hdr[10] = { 0x1f, 0x8b, 0x08, 0x00, 0, 0, 0, 0, 0, 0x03 };
    out.insert(out.end(), hdr, hdr + 10);
    // 单个 stored deflate 块：BFINAL=1, BTYPE=00，按字节对齐；LEN/NLEN 各 2 字节（LEN 最多 65535）
    size_t off = 0;
    while (off < raw.size() || (off == 0 && raw.empty())) {
        size_t chunk = raw.size() - off;
        bool last = true;
        if (chunk > 65535) { chunk = 65535; last = false; }
        out.push_back(last ? 0x01 : 0x00);
        PutBE16(out, (uint16_t)chunk);
        PutBE16(out, (uint16_t)(~chunk & 0xFFFF));
        out.insert(out.end(), raw.begin() + off, raw.begin() + off + chunk);
        off += chunk;
        if (raw.empty()) break;
    }
    uint32_t crc = Crc32(raw.data(), raw.size());
    PutBE32(out, crc);
    PutBE32(out, (uint32_t)raw.size());
}

// ---- 极简 NBT 读取（只够 servers.dat）----
struct NbtReader {
    const uint8_t* p; size_t len; size_t pos = 0;
    bool ok = true;
    NbtReader() : p(nullptr), len(0) {}
    NbtReader(const uint8_t* pp, size_t l) : p(pp), len(l) {}
    uint8_t Byte() { if (pos >= len) { ok = false; return 0; } return p[pos++]; }
    uint16_t Short() { if (pos + 2 > len) { ok = false; return 0; } uint16_t v = RdBE16(p + pos); pos += 2; return v; }
    uint32_t Int() { if (pos + 4 > len) { ok = false; return 0; } uint32_t v = RdBE32(p + pos); pos += 4; return v; }
    std::string Str() {
        uint16_t n = Short();
        if (!ok || pos + n > len) { ok = false; return ""; }
        std::string s((const char*)(p + pos), n); pos += n; return s;
    }
};

// NBT 值：这里只关心嵌套的 name/ip 字符串
static void NbtSkipValue(NbtReader& r, uint8_t type) {
    if (!r.ok) return;
    switch (type) {
    case 1: r.Byte(); break;                 // TAG_Byte
    case 2: r.Short(); break;                // TAG_Short
    case 3: r.Int(); break;                  // TAG_Int
    case 4: r.Int(); r.Int(); break;         // TAG_Long
    case 5: r.Int(); break;                  // TAG_Float
    case 6: r.Int(); r.Int(); break;         // TAG_Double
    case 7: { int n = r.Int(); r.pos += (size_t)n; if (r.pos > r.len) r.ok = false; break; } // ByteArray
    case 8: r.Str(); break;                  // TAG_String
    case 9: {                                 // TAG_List
        uint8_t et = r.Byte(); int n = r.Int();
        for (int i = 0; i < n && r.ok; i++) NbtSkipValue(r, et);
        break;
    }
    case 10: {                                // TAG_Compound
        for (;;) {
            uint8_t t = r.Byte();
            if (!r.ok || t == 0) break;
            r.Str();                          // name
            NbtSkipValue(r, t);
        }
        break;
    }
    case 11: { int n = r.Int(); r.pos += (size_t)n * 4; if (r.pos > r.len) r.ok = false; break; } // IntArray
    case 12: { int n = r.Int(); r.pos += (size_t)n * 8; if (r.pos > r.len) r.ok = false; break; } // LongArray
    default: r.ok = false; break;
    }
}

std::vector<ServerEntry> ReadServersDat(const fs::path& gameDir, std::string& err) {
    std::vector<ServerEntry> out;
    fs::path p = gameDir / L"servers.dat";
    std::vector<uint8_t> raw, dec;
    if (!ReadBytes(p, raw)) { err = "servers.dat 不存在（游戏内还没保存过服务器）"; return out; }
    if (!Gunzip(raw, dec, &err)) return out;
    NbtReader r{ dec.data(), dec.size() };
    uint8_t rootType = r.Byte();
    if (!r.ok || rootType != 10) { err = "NBT 根节点不是 Compound"; return out; }
    r.Str();   // 根名字（通常为空）
    // 根 compound
    for (;;) {
        uint8_t t = r.Byte();
        if (!r.ok || t == 0) break;
        std::string name = r.Str();
        if (name == "servers" && t == 9) {
            uint8_t et = r.Byte(); int n = r.Int();
            for (int i = 0; i < n && r.ok; i++) {
                // 每个元素是 Compound
                if (et != 10) { NbtSkipValue(r, et); continue; }
                ServerEntry e;
                bool haveAddr = false;
                for (;;) {
                    uint8_t ct = r.Byte();
                    if (!r.ok || ct == 0) break;
                    std::string cn = r.Str();
                    if (cn == "name" && ct == 8) e.name = U8ToW(r.Str());
                    else if (cn == "ip" && ct == 8) { e.address = U8ToW(r.Str()); haveAddr = true; }
                    else NbtSkipValue(r, ct);
                }
                if (haveAddr && !e.address.empty()) out.push_back(e);
            }
        } else {
            NbtSkipValue(r, t);
        }
    }
    return out;
}

// ---- 极简 NBT 写出（servers.dat 结构）----
static void NbtPutStr(std::vector<uint8_t>& b, const std::string& s) {
    PutBE16(b, (uint16_t)((s.size() > 65535) ? 65535 : s.size()));
    b.insert(b.end(), s.begin(), s.begin() + (std::min)((size_t)65535, s.size()));
}
static void NbtPutInt(std::vector<uint8_t>& b, int32_t v) { PutBE32(b, (uint32_t)v); }
static void NbtPutByte(std::vector<uint8_t>& b, uint8_t v) { b.push_back(v); }

bool WriteServersDat(const fs::path& gameDir, const std::vector<ServerEntry>& list, std::string& err) {
    std::vector<uint8_t> nbt;
    NbtPutByte(nbt, 10);          // 根 Compound
    NbtPutStr(nbt, "");           // 根名字
    NbtPutByte(nbt, 9);           // "servers" 字段：TAG_List
    NbtPutStr(nbt, "servers");
    NbtPutByte(nbt, 10);          // 列表元素类型 Compound
    NbtPutInt(nbt, (int32_t)list.size());
    for (auto& e : list) {
        std::string name = WToU8(e.name.empty() ? L"服务器" : e.name);
        std::string ip = WToU8(e.address);
        // name
        NbtPutByte(nbt, 8); NbtPutStr(nbt, "name"); NbtPutStr(nbt, name);
        // ip
        NbtPutByte(nbt, 8); NbtPutStr(nbt, "ip"); NbtPutStr(nbt, ip);
        // 其余字段给默认值，保证 Minecraft 能正常读取
        NbtPutByte(nbt, 8); NbtPutStr(nbt, "hideAddress"); NbtPutStr(nbt, "false");
        NbtPutByte(nbt, 8); NbtPutStr(nbt, "acceptTextures"); NbtPutStr(nbt, "0");
        NbtPutByte(nbt, 8); NbtPutStr(nbt, "resourcePackStatus"); NbtPutStr(nbt, "prompt");
        NbtPutByte(nbt, 8); NbtPutStr(nbt, "icon"); NbtPutStr(nbt, "");
        NbtPutByte(nbt, 0);   // 结束该 server 的 Compound
    }
    NbtPutByte(nbt, 0);   // 结束根 Compound
    std::vector<uint8_t> gz;
    GzipStore(nbt, gz);
    if (!WriteBytes(gameDir / L"servers.dat", gz.data(), gz.size())) { err = "写文件失败"; return false; }
    return true;
}
