#include "http.h"
#include "settings.h"
#include <winhttp.h>
#include <atomic>
#include <map>
#include <cstdio>

// 老版本 MinGW 的 winhttp.h 没有这些常量，这里补上（值来自 Windows SDK）
#ifndef WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY
#define WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY 4
#endif
#ifndef WINHTTP_FLAG_SECURE_DEFAULTS
#define WINHTTP_FLAG_SECURE_DEFAULTS 0x00000000
#endif
#ifndef WINHTTP_QUERY_RAW_HEADERS_CRLF
#define WINHTTP_QUERY_RAW_HEADERS_CRLF 22
#endif

#ifdef _MSC_VER
#pragma comment(lib, "winhttp.lib")
#endif

// ---------------------------------------------------------------- 下载参数
// 每个分片至少这么大，避免把文件切得太碎
static const uint64_t kChunkMinPart = 512ull * 1024;
// 全局分片线程预算（所有下载加起来），防止线程爆炸
static const int kChunkBudget = 48;
static std::atomic<int> g_chunkBusy{ 0 };

// 自适应加速：先单连接跑一小段测速，确实慢才切成多段并行续传
static const uint64_t kAdaptiveMinFile = 6ull * 1024 * 1024;  // 小于 6 MB 不折腾
static const DWORD kMeasureMs = 1200;                         // 测速窗口
static const double kSlowSpeed = 2.5 * 1024 * 1024;           // 低于 2.5 MB/s 判定为偏慢
static const uint64_t kMinRemain = 4ull * 1024 * 1024;        // 剩余不足 4 MB 就不切了
static const DWORD kHostBanMs = 10 * 60 * 1000;               // 被限流后多久不再分片（10 分钟）

static std::string g_ua = "LightCraftLauncher/1.0 (C++; WinHTTP)";
static HINTERNET g_session = nullptr;
static std::mutex g_sessionM;

void HttpSetUserAgent(const std::string& ua) { g_ua = ua; }

// 服务端限流往往只针对当前会话的 TCP 连接，重建会话才能拿到新连接
static void ResetSession() {
    std::lock_guard<std::mutex> lk(g_sessionM);
    if (g_session) { WinHttpCloseHandle(g_session); g_session = nullptr; }
}

static HINTERNET GetSession() {
    std::lock_guard<std::mutex> lk(g_sessionM);
    if (!g_session) {
        std::wstring ua = U8ToW(g_ua);
        // 手动代理优先；未启用时跟随系统代理设置
        Settings& st = Settings::I();
        bool manual = st.useProxy && !st.proxyServer.empty();
        g_session = WinHttpOpen(ua.c_str(),
            manual ? WINHTTP_ACCESS_TYPE_NAMED_PROXY : WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
            manual ? U8ToW(st.proxyServer).c_str() : WINHTTP_NO_PROXY_NAME,
            WINHTTP_NO_PROXY_BYPASS, 0);
        if (g_session) {
            WinHttpSetTimeouts(g_session, 15000, 20000, 30000, 60000);
            // 放开 WinHTTP 每服务器连接数上限（默认只有 2 个，会严重拖慢并发下载）
            DWORD opt = 64;
            WinHttpSetOption(g_session, WINHTTP_OPTION_MAX_CONNS_PER_SERVER, &opt, sizeof(opt));
            WinHttpSetOption(g_session, WINHTTP_OPTION_MAX_CONNS_PER_1_0_SERVER, &opt, sizeof(opt));
        }
    }
    return g_session;
}

struct UrlParts {
    std::wstring host, path;
    int port = 443;
    bool secure = true;
};

static bool CrackUrl(const std::string& url, UrlParts& out) {
    std::string u = url;
    bool secure = true;
    size_t sc = u.find("://");
    std::string rest;
    if (sc == std::string::npos) { rest = u; secure = true; }
    else {
        std::string scheme = ToLower(u.substr(0, sc));
        secure = (scheme != "http");
        rest = u.substr(sc + 3);
    }
    size_t slash = rest.find('/');
    std::string hostPart = (slash == std::string::npos) ? rest : rest.substr(0, slash);
    std::string path = (slash == std::string::npos) ? "/" : rest.substr(slash);
    int port = secure ? 443 : 80;
    size_t colon = hostPart.rfind(':');
    if (colon != std::string::npos && colon + 1 < hostPart.size() && hostPart.find(']') == std::string::npos) {
        port = atoi(hostPart.substr(colon + 1).c_str());
        hostPart = hostPart.substr(0, colon);
    }
    out.host = U8ToW(hostPart);
    out.path = U8ToW(path);
    out.port = port;
    out.secure = secure;
    return !hostPart.empty();
}

// ---------------------------------------------------------------- 限流记忆
// 部分 CDN（如国内镜像）对并发 Range 请求会返回 429，踩到之后一段时间内不再对该主机分片
static std::string HostOf(const std::string& url) {
    UrlParts up;
    if (!CrackUrl(url, up)) return url;
    return WToU8(up.host);
}

static std::mutex g_banM;
static std::map<std::string, ULONGLONG> g_banUntil;   // 主机 -> 解禁时刻
static std::atomic<bool> g_netQuit{ false };          // 程序退出时置位：所有网络读取立即中断
void NetAbort() { g_netQuit.store(true); }

static bool HostBanned(const std::string& url) {
    std::string h = HostOf(url);
    std::lock_guard<std::mutex> lk(g_banM);
    auto it = g_banUntil.find(h);
    if (it == g_banUntil.end()) return false;
    if (GetTickCount64() >= it->second) { g_banUntil.erase(it); return false; }
    return true;
}

static void BanHost(const std::string& url) {
    std::string h = HostOf(url);
    std::lock_guard<std::mutex> lk(g_banM);
    g_banUntil[h] = GetTickCount64() + (ULONGLONG)kHostBanMs;
}

// ---------------------------------------------------------------- 响应头
struct ReqInfo {
    int status = 0;
    uint64_t length = 0;        // Content-Length
    bool acceptRanges = false;  // 服务器接受 bytes 范围请求
    uint64_t rangeTotal = 0;    // Content-Range 里的文件总长度
};

static std::wstring LowerW(const std::wstring& s) {
    std::wstring r = s;
    for (size_t i = 0; i < r.size(); i++) if (r[i] >= L'A' && r[i] <= L'Z') r[i] += 32;
    return r;
}

static std::string HeaderValue(const std::wstring& raw, const std::wstring& name) {
    if (raw.empty()) return "";
    std::wstring hay = L"\r\n" + raw;
    std::wstring key = L"\r\n" + name + L":";
    std::wstring lh = LowerW(hay);
    size_t p = lh.find(LowerW(key));
    if (p == std::wstring::npos) return "";
    size_t s = p + key.size();
    while (s < hay.size() && (hay[s] == L' ' || hay[s] == L'\t')) s++;
    size_t e = hay.find(L"\r\n", s);
    if (e == std::wstring::npos) e = hay.size();
    return WToU8(hay.substr(s, e - s));
}

// ---------------------------------------------------------------- 底层请求
static bool DoRequestEx(const std::string& url, const std::string& method, const std::string& extraHdr,
    int timeoutMs, ReqInfo* info, std::string* bodyOut,
    const std::function<bool(const uint8_t*, size_t)>& onData,
    const std::atomic<bool>* cancel) {
    UrlParts up;
    if (!CrackUrl(url, up)) return false;
    HINTERNET sess = GetSession();
    if (!sess) return false;

    HINTERNET conn = WinHttpConnect(sess, up.host.c_str(), (INTERNET_PORT)up.port, 0);
    if (!conn) return false;

    DWORD flags = up.secure ? WINHTTP_FLAG_SECURE : 0;
    std::wstring mw = U8ToW(method);
    HINTERNET req = WinHttpOpenRequest(conn, mw.c_str(), up.path.c_str(), nullptr,
        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!req) { WinHttpCloseHandle(conn); return false; }

    // 忽略证书相关错误（适配各类代理/镜像）
    DWORD secFlags = SECURITY_FLAG_IGNORE_CERT_CN_INVALID | SECURITY_FLAG_IGNORE_CERT_DATE_INVALID |
        SECURITY_FLAG_IGNORE_UNKNOWN_CA | SECURITY_FLAG_IGNORE_CERT_WRONG_USAGE;
    WinHttpSetOption(req, WINHTTP_OPTION_SECURITY_FLAGS, &secFlags, sizeof(secFlags));
    WinHttpSetTimeouts(req, 15000, 20000, 30000, timeoutMs);

    std::wstring hdr = L"User-Agent: " + U8ToW(g_ua) + L"\r\nAccept: */*\r\nAccept-Encoding: identity\r\n";
    if (!extraHdr.empty()) hdr += U8ToW(extraHdr);
    bool sent = WinHttpSendRequest(req, hdr.c_str(), (DWORD)hdr.size(),
        WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(req, nullptr);

    bool ok = false;
    if (sent) {
        DWORD status = 0, sz = sizeof(status);
        if (WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            nullptr, &status, &sz, WINHTTP_NO_HEADER_INDEX)) {
            if (info) info->status = (int)status;
            ok = (status >= 200 && status < 300);
        }
        // 解析原始响应头（老 SDK 也能用）
        std::wstring raw;
        DWORD rawLen = 0;
        WinHttpQueryHeaders(req, WINHTTP_QUERY_RAW_HEADERS_CRLF, nullptr, nullptr, &rawLen, WINHTTP_NO_HEADER_INDEX);
        if (rawLen > 0) {
            std::vector<wchar_t> rb(rawLen / sizeof(wchar_t) + 2, 0);
            DWORD want = rawLen;
            if (WinHttpQueryHeaders(req, WINHTTP_QUERY_RAW_HEADERS_CRLF, nullptr, rb.data(), &want, WINHTTP_NO_HEADER_INDEX))
                raw.assign(rb.data());
        }
        if (info) {
            std::string cl = Trim(HeaderValue(raw, L"content-length"));
            if (!cl.empty()) info->length = strtoull(cl.c_str(), nullptr, 10);
            std::wstring ar = LowerW(U8ToW(Trim(HeaderValue(raw, L"accept-ranges"))));
            info->acceptRanges = (ar.find(L"bytes") != std::wstring::npos);
            std::string cr = Trim(HeaderValue(raw, L"content-range"));
            size_t slash = cr.rfind('/');
            if (slash != std::string::npos) {
                info->rangeTotal = strtoull(cr.substr(slash + 1).c_str(), nullptr, 10);
                info->acceptRanges = true;   // 回了 Content-Range 说明支持分片
            }
        }
        if (ok) {
            char buf[65536];
            DWORD read = 0;
            while (WinHttpReadData(req, buf, sizeof(buf), &read) && read > 0) {
                if (cancel && cancel->load()) { ok = false; break; }
                if (onData && !onData((const uint8_t*)buf, read)) break;
                if (bodyOut) bodyOut->append(buf, read);
            }
        } else {
            char buf[4096]; DWORD read = 0;
            while (WinHttpReadData(req, buf, sizeof(buf), &read) && read > 0) {
                if (bodyOut) bodyOut->append(buf, read);
                if (bodyOut && bodyOut->size() > 200000) break;
            }
        }
    }
    WinHttpCloseHandle(req);
    WinHttpCloseHandle(conn);
    return ok && !(cancel && cancel->load());
}

// ---------------------------------------------------------------- 文本 / 内存
HttpResponse HttpGet(const std::string& url, int timeoutMs) {
    HttpResponse r;
    for (int attempt = 0; attempt < 3; attempt++) {
        std::string body;
        ReqInfo ri;
        bool ok = DoRequestEx(url, "GET", std::string(), timeoutMs, &ri, &body, nullptr, nullptr);
        if (ok) { r.status = ri.status; r.body = body; return r; }
        r.status = ri.status;
        if (ri.status >= 400 && ri.status < 500 && ri.status != 429) { r.body = body; return r; }
        if (attempt < 2) SleepMs(400 * (attempt + 1));
    }
    return r;
}

bool HttpGetBytes(const std::string& url, std::vector<uint8_t>& out, int timeoutMs) {
    out.clear();
    for (int attempt = 0; attempt < 3; attempt++) {
        if (g_netQuit.load()) return false;   // 程序退出：立即放弃，让退出流程不用等 20s 超时
        std::vector<uint8_t> tmp;
        ReqInfo ri;
        bool ok = DoRequestEx(url, "GET", std::string(), timeoutMs, &ri, nullptr,
            [&](const uint8_t* d, size_t n) { tmp.insert(tmp.end(), d, d + n); return true; }, &g_netQuit);
        if (ok) { out.swap(tmp); return true; }
        if (g_netQuit.load()) return false;
        if (ri.status >= 400 && ri.status < 500 && ri.status != 429) return false;
        if (attempt < 2) SleepMs(400 * (attempt + 1));
    }
    return false;
}

// ---------------------------------------------------------------- 收尾
static bool Finalize(const fs::path& tmp, const fs::path& out) {
    std::error_code ec;
    fs::remove(out, ec);
    fs::rename(tmp, out, ec);
    if (ec) {
        std::vector<uint8_t> d;
        if (ReadBytes(tmp, d) && !d.empty()) { WriteBytes(out, d.data(), d.size()); fs::remove(tmp, ec); return true; }
        return false;
    }
    return true;
}

// ---------------------------------------------------------------- 分段并行下载
// 把文件切成 parts 段，每段一个连接并行拉取，按各自偏移写进同一个文件。
// from > 0 表示前 from 字节已经下载好（自适应加速时单连接留下的前缀）。
// resumeOut：失败时返回可以继续续传的偏移量（最靠前的未完成位置）。
// keepTmp：失败时是否保留 .part（便于调用方接着续传）。
static bool DownloadChunked(const std::string& url, const fs::path& out, uint64_t total, int parts,
    const std::function<void(uint64_t, uint64_t)>& prog,
    const std::atomic<bool>* cancel, int timeoutMs, uint64_t from,
    uint64_t* resumeOut, bool keepTmp) {
    MakeDirs(out.parent_path());
    fs::path tmp = out;
    tmp += L".part";

    // 预分配文件，之后各分片按自己的偏移量写入（from > 0 时保留已有前缀）
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr, from > 0 ? OPEN_EXISTING : CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE || h == nullptr) return false;
    bool sizeOk = true;
    if (from > 0) {
        LARGE_INTEGER cur;
        if (!GetFileSizeEx(h, &cur) || (uint64_t)cur.QuadPart < from) sizeOk = false;
    }
    LARGE_INTEGER li;
    li.QuadPart = (LONGLONG)total;
    if (sizeOk) sizeOk = SetFilePointerEx(h, li, nullptr, FILE_BEGIN) && SetEndOfFile(h);
    CloseHandle(h);
    if (!sizeOk) {
        std::error_code ec;
        if (from == 0) fs::remove(tmp, ec);
        return false;
    }

    std::atomic<uint64_t> got{ from };
    std::atomic<int> failed{ 0 };
    std::atomic<int> minFailed{ parts };
    std::atomic<bool> abortAll{ false };     // 被限流时整体中止
    std::mutex mfM;
    std::vector<std::thread> ts;

    uint64_t left = (total > from) ? (total - from) : 0;
    uint64_t per = (left + (uint64_t)parts - 1) / (uint64_t)parts;
    if (per < 1) per = 1;

    for (int i = 0; i < parts; i++) {
        uint64_t s0 = from + per * (uint64_t)i;
        uint64_t e0 = (std::min)(total - 1, s0 + per - 1);
        if (s0 > e0) continue;
        ts.emplace_back([&, s0, e0, i] {
            uint64_t start = s0;
            for (int attempt = 0; attempt < 6; attempt++) {
                if (cancel && cancel->load()) break;
                if (abortAll.load()) break;
                std::string rh = Format("Range: bytes=%llu-%llu\r\n",
                    (unsigned long long)start, (unsigned long long)e0);
                HANDLE fh = CreateFileW(tmp.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                    nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
                if (fh == INVALID_HANDLE_VALUE || fh == nullptr) break;
                LARGE_INTEGER off;
                off.QuadPart = (LONGLONG)start;
                SetFilePointerEx(fh, off, nullptr, FILE_BEGIN);
                uint64_t local = 0;
                ReqInfo pri;
                bool ok = DoRequestEx(url, "GET", rh, timeoutMs, &pri, nullptr,
                    [&](const uint8_t* d, size_t n) -> bool {
                        if (cancel && cancel->load()) return false;
                        DWORD w = 0;
                        if (!WriteFile(fh, d, (DWORD)n, &w, nullptr) || w != n) return false;
                        local += n;
                        uint64_t g = got.fetch_add((uint64_t)n) + n;
                        if (g > total) g = total;
                        if (prog) prog(g, total);
                        return true;
                    }, cancel);
                CloseHandle(fh);
                // 被 CDN 限流：记住这个主机，马上中止其它分片，退回单连接续传
                if (!ok && (pri.status == 429 || pri.status == 503 || pri.status == 403)) {
                    BanHost(url);
                    abortAll.store(true);
                    break;
                }
                if (ok && local >= (e0 - start + 1)) return;   // 这一段完成
                start += local;                                 // 断点续传
                if (start > e0) { if (ok) return; break; }
                int back = 400 * (attempt + 1);
                if (back > 3000) back = 3000;
                SleepMs(back);
            }
            failed.fetch_add(1);
            { std::lock_guard<std::mutex> lk(mfM); if (i < minFailed.load()) minFailed.store(i); }
        });
    }
    for (size_t i = 0; i < ts.size(); i++) ts[i].join();

    int mf = minFailed.load();
    if (resumeOut) *resumeOut = (mf >= parts) ? total : (from + per * (uint64_t)mf);
    if (failed.load() != 0 || (cancel && cancel->load())) {
        if (!keepTmp) { std::error_code ec; fs::remove(tmp, ec); }
        return false;
    }
    return Finalize(tmp, out);
}

// 单连接下载 + 测速：跑满 kMeasureMs 后统计速度，若偏慢且剩余还多就提前中止，
// 保留已下载的前缀（交给分段续传）。返回 true 表示文件已完整落盘。
static bool DownloadSingleAdaptive(const std::string& url, const fs::path& out, uint64_t total,
    const std::function<void(uint64_t, uint64_t)>& prog, const std::atomic<bool>* cancel, int timeoutMs,
    uint64_t* gotOut, bool* slowOut) {
    MakeDirs(out.parent_path());
    fs::path tmp = out;
    tmp += L".part";
    std::error_code ec;
    fs::remove(tmp, ec);
    FILE* f = _wfopen(tmp.c_str(), L"wb");
    if (!f) return false;

    uint64_t got = 0;
    bool slow = false, measured = false;
    ULONGLONG t0 = GetTickCount64();
    ReqInfo ri;
    bool ok = DoRequestEx(url, "GET", std::string(), timeoutMs, &ri, nullptr,
        [&](const uint8_t* d, size_t n) -> bool {
            if (cancel && cancel->load()) return false;
            if (fwrite(d, 1, n, f) != n) return false;
            got += n;
            uint64_t tt = total ? total : (ri.length ? ri.length : got);
            if (prog) prog(got, tt);
            if (!measured && total >= kAdaptiveMinFile) {
                ULONGLONG el = GetTickCount64() - t0;
                if (el >= kMeasureMs) {
                    measured = true;
                    double sp = (double)got / ((double)el / 1000.0);
                    if (sp < kSlowSpeed && (total - got) >= kMinRemain) { slow = true; return false; }
                }
            }
            return true;
        }, cancel);
    fflush(f);
    fclose(f);

    if (gotOut) *gotOut = got;
    if (slowOut) *slowOut = slow;
    if (slow) return false;                                     // 保留 .part，后面分片续传
    if (ok && got > 0 && (total == 0 || got >= total)) return Finalize(tmp, out);
    if (!(cancel && cancel->load())) fs::remove(tmp, ec);
    return false;
}

// 这类文件（资源哈希对象、索引等）体积小、数量多，分片反而拖慢，直接跳过探测
static bool ChunkUnworthy(const std::string& url) {
    if (url.find("/objects/") != std::string::npos) return true;
    if (url.find("/assets/") != std::string::npos) return true;
    size_t q = url.find('?');
    std::string p = (q == std::string::npos) ? url : url.substr(0, q);
    if (p.size() > 4) {
        std::string ext = ToLower(p.substr(p.size() - 4));
        if (ext == ".json" || ext == ".txt" || ext == ".xml" || ext == ".sha") return true;
    }
    return false;
}

bool HttpDownload(const std::string& url, const fs::path& out,
    const std::function<void(uint64_t, uint64_t)>& prog,
    const std::atomic<bool>* cancel, int timeoutMs) {

    // ---- 自适应加速：大文件先单连接测速，慢了才切成多段并行续传
    int want = Settings::I().chunkThreads;
    if (want > 1 && !ChunkUnworthy(url) && !HostBanned(url) && !(cancel && cancel->load())) {
        ReqInfo ri;
        bool ok = DoRequestEx(url, "GET", "Range: bytes=0-0\r\n", 20000, &ri, nullptr,
            [](const uint8_t*, size_t) { return false; }, nullptr);   // 只看响应头，不收正文
        uint64_t total = ri.rangeTotal ? ri.rangeTotal : ri.length;
        if (ok && ri.acceptRanges && total >= kAdaptiveMinFile) {
            uint64_t got = 0;
            bool slow = false;
            bool finished = DownloadSingleAdaptive(url, out, total, prog, cancel, timeoutMs, &got, &slow);
            if (finished) return true;                          // 单连接够快，已经下完
            if (slow && got < total) {
                int parts = (int)(std::min)((uint64_t)want, (total - got) / kChunkMinPart);
                if (parts < 2) parts = 2;
                int budget = kChunkBudget - g_chunkBusy.load();
                if (budget >= 2) {
                    if (parts > budget) parts = budget;
                    g_chunkBusy.fetch_add(parts);
                    uint64_t resume = got;
                    bool done = DownloadChunked(url, out, total, parts, prog, cancel, timeoutMs, got, &resume, true);
                    if (!done && !(cancel && cancel->load()) && resume < total && !HostBanned(url)) {
                        // 分片被拒：等一会儿，分片数减半再试（已被限流的主机不再重试分片）
                        SleepMs(1500);
                        int p2 = parts / 2;
                        if (p2 >= 2) done = DownloadChunked(url, out, total, p2, prog, cancel, timeoutMs, resume, &resume, true);
                    }
                    if (!done && !(cancel && cancel->load()) && resume < total) {
                        // 最后兜底：从已下载的连续前缀单连接续传，不再分片
                        if (HostBanned(url)) ResetSession();   // 被限流的连接换成新会话
                        SleepMs(HostBanned(url) ? 12000 : 2500);
                        done = DownloadChunked(url, out, total, 1, prog, cancel, timeoutMs, resume, nullptr, true);
                    }
                    g_chunkBusy.fetch_sub(parts);
                    if (done) return true;
                }
                // 仍失败 -> 走下面的普通单连接重下
            }
        }
    }

    // ---- 单连接下载（小文件 / 不支持 Range / 分片失败时的兜底）
    for (int attempt = 0; attempt < 4; attempt++) {
        if (cancel && cancel->load()) return false;
        MakeDirs(out.parent_path());
        fs::path tmp = out;
        tmp += L".part";
        FILE* f = _wfopen(tmp.c_str(), L"wb");
        if (!f) return false;

        ReqInfo ri;
        uint64_t got = 0;
        bool ok = DoRequestEx(url, "GET", std::string(), timeoutMs, &ri, nullptr,
            [&](const uint8_t* d, size_t n) -> bool {
                if (cancel && cancel->load()) return false;
                if (fwrite(d, 1, n, f) != n) return false;
                got += n;
                if (prog) prog(got, ri.length ? ri.length : got);
                return true;
            }, cancel);
        fclose(f);

        if (ok && got > 0) return Finalize(tmp, out);
        std::error_code ec; fs::remove(tmp, ec);
        if (ri.status >= 400 && ri.status < 500 && ri.status != 429) return false;
        if (cancel && cancel->load()) return false;
        if (attempt < 3) {
            if (ri.status == 429) { ResetSession(); SleepMs(8000 * (attempt + 1)); }
            else SleepMs(500 * (attempt + 1));
        }
    }
    return false;
}

int HttpDownloadBatch(const std::vector<std::pair<std::string, fs::path>>& items,
    size_t threads,
    const std::function<void(size_t, size_t, const std::string&)>& prog,
    const std::atomic<bool>* cancel) {
    if (items.empty()) return 0;
    std::atomic<size_t> idx{ 0 }, done{ 0 }, failed{ 0 };
    size_t total = items.size();
    size_t th = (std::min)(threads, total);
    std::vector<std::thread> ts;
    for (size_t t = 0; t < th; t++) {
        ts.emplace_back([&]() {
            for (;;) {
                if (cancel && cancel->load()) return;
                size_t i = idx.fetch_add(1);
                if (i >= total) return;
                const auto& it = items[i];
                // 已存在且大小合理则跳过
                if (FileExists(it.second) && FileSize(it.second) > 0) {
                    done.fetch_add(1);
                    if (prog) prog(done.load(), total, it.second.filename().u8string());
                    continue;
                }
                bool ok = HttpDownload(it.first, it.second, nullptr, cancel);
                if (!ok) failed.fetch_add(1);
                done.fetch_add(1);
                if (prog) prog(done.load(), total, it.second.filename().u8string());
            }
        });
    }
    for (auto& t : ts) t.join();
    return (int)failed.load();
}
