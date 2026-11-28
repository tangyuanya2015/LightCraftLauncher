#include "terracotta.h"
#include "http.h"
#include "json.h"
#include "settings.h"
#include "zip.h"
#include <shellapi.h>
#include <chrono>
#include <iterator>
#include <cstring>

#ifndef PROCESSOR_ARCHITECTURE_ARM64
#define PROCESSOR_ARCHITECTURE_ARM64 12
#endif

namespace Terracotta {

// --------------------------------------------------------------------------- 工具

// URL 编码（UTF-8 字节 → %XX），陶瓦 player 参数可能含中文
static std::string UrlEncode(const std::string& s) {
    static const char* HEX = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size() * 3);
    for (unsigned char c : s) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back((char)c);
        } else {
            out.push_back('%');
            out.push_back(HEX[c >> 4]);
            out.push_back(HEX[c & 15]);
        }
    }
    return out;
}

// 必须用宽字符路径读取：游戏目录含中文时 p.string().c_str() 会按 ANSI 解释而打不开文件，
// 表现为“陶瓦已启动但扫不到端口”。
static std::string ReadFileText(const fs::path& p) {
    std::vector<uint8_t> b;
    if (!ReadBytes(p, b)) return "";
    return std::string(b.begin(), b.end());
}

std::wstring StateText(State s) {
    switch (s) {
        case State::Offline:         return L"未连接陶瓦";
        case State::Waiting:         return L"待机中";
        case State::HostScanning:    return L"房主：正在扫描本机游戏端口…";
        case State::HostStarting:    return L"房主：正在创建房间…";
        case State::HostOk:          return L"房间已创建，等待玩家加入";
        case State::GuestConnecting: return L"加入方：正在连接房主…";
        case State::GuestStarting:   return L"加入方：正在建立联机…";
        case State::GuestOk:         return L"加入成功！可在游戏多人列表加入";
        case State::Exception:       return L"联机异常";
        default:                     return L"未知状态";
    }
}

// --------------------------------------------------------------------------- Client

Client& Client::I() {
    static Client inst;
    return inst;
}

fs::path Client::ExePath() const {
    return Settings::I().GameDirPath() / std::string("tools") / std::string("Terracotta") / std::string("terracotta.exe");
}

bool Client::IsExePresent() const {
    return fs::exists(ExePath());
}

HttpResponse Client::Api(const std::string& pathAndQuery) const {
    if (port_ <= 0) return HttpResponse();
    return HttpGet(Base() + pathAndQuery, 3000);
}

bool Client::Start(std::string& err) {
    std::lock_guard<std::mutex> lk(mtx_);
    if (port_ > 0) return true;  // 已有实例

    fs::path exe = ExePath();
    if (!fs::exists(exe)) {
        err = "未找到陶瓦程序：" + WToU8(exe.wstring()) + "。请点击“下载陶瓦”获取。";
        return false;
    }
    fs::path dir = exe.parent_path();
    fs::path portFile = dir / std::string("lightcraft_terracotta.port");
    // 清理旧的端口文件，避免误读上一次的端口
    fs::remove(portFile);
    fs::remove(fs::path(portFile.wstring() + L".tmp"));

    // --hmcl <file>：陶瓦启动后把 {"port":N} 写入该文件（先写 .tmp 再改名）
    std::wstring cmd = L"\"" + exe.wstring() + L"\" --hmcl \"" + portFile.wstring() + L"\"";
    STARTUPINFOW si = { sizeof(si) };
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi = { 0 };
    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(0);
    BOOL started = CreateProcessW(nullptr, buf.data(), nullptr, nullptr, FALSE,
        CREATE_NO_WINDOW, nullptr, dir.wstring().c_str(), &si, &pi);
    if (!started) {
        err = "无法启动陶瓦进程，错误码 " + std::to_string(GetLastError());
        return false;
    }
    CloseHandle(pi.hThread);
    hProcess_ = pi.hProcess;

    // 等待端口文件出现（陶瓦文档：最长 8 秒）
    int port = 0;
    for (int i = 0; i < 80; ++i) {
        if (fs::exists(portFile)) {
            std::string txt = ReadFileText(portFile);
            Json j = Json::Parse(txt);
            int p = (int)j.I("port");
            if (p > 0 && p <= 65535) { port = p; break; }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    if (port <= 0) {
        std::string got = ReadFileText(portFile);
        std::string tmp = ReadFileText(fs::path(portFile.wstring() + L".tmp"));
        err = "陶瓦已启动但 8 秒内未提供 HTTP 端口。端口文件："
            + WToU8(portFile.wstring())
            + "；内容：" + (got.empty() ? std::string("（空）") : got)
            + "；临时文件：" + (tmp.empty() ? std::string("（空）") : tmp)
            + "。请检查安全软件拦截，或直接运行 " + WToU8(exe.wstring()) + " 确认陶瓦能否启动。";
        return false;
    }
    port_ = port;
    // 端口文件先于 HTTP 服务就绪，重试几次避免误判
    HttpResponse r;
    for (int i = 0; i < 10; ++i) {
        r = Api("/meta");
        if (r.status != 0) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
    }
    if (r.status == 0) {
        err = "陶瓦端口已获取（" + std::to_string(port) + "）但 HTTP 接口无响应，请检查本机回环网络或安全软件。";
        port_ = 0;
        return false;
    }
    return true;
}

Status Client::Poll() {
    if (port_ <= 0) {
        Status s; s.state = State::Offline;
        std::lock_guard<std::mutex> lk(mtx_);
        cached_ = s;
        return s;
    }
    HttpResponse r = Api("/state");
    Status s;
    s.raw = r.body;
    if (!r.Ok()) {
        // 连续失败视为掉线由 UI 轮询逻辑处理，这里保留上次状态类型但标记 Offline
        s.state = State::Offline;
    } else {
        Json j = Json::Parse(r.body);
        std::string st = j.S("state");
        s.index = j.I("index");
        s.room = j.S("room");
        s.url = j.S("url");
        s.difficulty = j.S("difficulty");
        s.exceptionType = (int)j.I("type");
        if (st == "waiting")               s.state = State::Waiting;
        else if (st == "host-scanning")    s.state = State::HostScanning;
        else if (st == "host-starting")    s.state = State::HostStarting;
        else if (st == "host-ok")          s.state = State::HostOk;
        else if (st == "guest-connecting") s.state = State::GuestConnecting;
        else if (st == "guest-starting")   s.state = State::GuestStarting;
        else if (st == "guest-ok")         s.state = State::GuestOk;
        else if (st == "exception")        s.state = State::Exception;
        else                               s.state = State::Waiting;

        const Json& ps = j.Get("profiles");
        if (ps.IsArr()) {
            for (size_t i = 0; i < ps.arr.size(); ++i) {
                const Json& p = ps.arr[i];
                Profile pr;
                pr.machineId = p.S("machine_id");
                pr.name = p.S("name");
                pr.vendor = p.S("vendor");
                pr.kind = p.S("kind");
                s.profiles.push_back(pr);
            }
        }
    }
    {
        std::lock_guard<std::mutex> lk(mtx_);
        cached_ = s;
    }
    return s;
}

Status Client::Cached() const {
    std::lock_guard<std::mutex> lk(mtx_);
    return cached_;
}

bool Client::HostRoom(const std::string& player, std::string& err) {
    if (port_ <= 0) { err = "陶瓦尚未启动"; return false; }
    std::string q = "/state/scanning";
    if (!player.empty()) q += "?player=" + UrlEncode(player);
    HttpResponse r = Api(q);
    if (!r.Ok()) { err = "开房失败（HTTP " + std::to_string(r.status) + "）"; return false; }
    return true;
}

bool Client::JoinRoom(const std::string& room, const std::string& player, std::string& err) {
    if (port_ <= 0) { err = "陶瓦尚未启动"; return false; }
    if (room.empty()) { err = "请输入房间码"; return false; }
    std::string q = "/state/guesting?room=" + UrlEncode(room);
    if (!player.empty()) q += "&player=" + UrlEncode(player);
    HttpResponse r = Api(q);
    if (r.status == 400) { err = "房间码无效或当前状态不允许加入"; return false; }
    if (!r.Ok()) { err = "加入失败（HTTP " + std::to_string(r.status) + "）"; return false; }
    return true;
}

bool Client::BackToIdle(std::string& err) {
    if (port_ <= 0) return true;
    HttpResponse r = Api("/state/ide");
    if (!r.Ok()) { err = "返回待机失败（HTTP " + std::to_string(r.status) + "）"; return false; }
    return true;
}

bool Client::Shutdown(std::string& err) {
    if (port_ <= 0) return true;
    HttpResponse r = Api("/panic?peaceful=true");
    port_ = 0;
    if (hProcess_) { CloseHandle(hProcess_); hProcess_ = nullptr; }
    if (!r.Ok() && r.status != 0) {
        err = "退出陶瓦失败（HTTP " + std::to_string(r.status) + "）";
        return false;
    }
    return true;
}

void Client::StartWatching(const std::function<void(const Status&)>& onUpdate) {
    if (watching_.exchange(true)) return;
    if (watcher_.joinable()) watcher_.join();   // 上一轮已自行结束的线程，安全回收
    {
        std::lock_guard<std::mutex> lk(mtx_);
        onUpdate_ = onUpdate;
    }
    watcher_ = std::thread([this] {
        long long lastIndex = -2;
        State lastState = State::Offline;
        std::string lastRoom;
        int consecutiveFail = 0;
        auto emit = [this](const Status& s) {
            std::function<void(const Status&)> cb;
            { std::lock_guard<std::mutex> lk(mtx_); cb = onUpdate_; }
            if (cb) cb(s);
        };
        while (watching_.load()) {
            Status s = Poll();
            if (s.state == State::Offline) {
                ++consecutiveFail;
                // 连续 5 次失败视为陶瓦进程已退出
                if (consecutiveFail >= 5) {
                    { std::lock_guard<std::mutex> lk(mtx_); port_ = 0; }
                    emit(s);
                    watching_.store(false);   // 允许下次点“启动陶瓦”时重新开启轮询
                    break;
                }
            } else {
                consecutiveFail = 0;
            }
            // 陶瓦文档：index 单调递增，忽略未增大/回退的响应（重复状态）。
            // 同时记录 state/room：index 解析异常时仍能让房间码正常刷新。
            bool fresh = (s.index > lastIndex) || (s.state != lastState) || (s.room != lastRoom);
            if (fresh) {
                lastIndex = s.index;
                lastState = s.state;
                lastRoom = s.room;
                emit(s);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
        }
    });
}

void Client::StopWatching() {
    watching_.store(false);
    if (watcher_.joinable()) watcher_.join();
}

// 已安装版本标记文件：<游戏目录>/tools/Terracotta/terracotta.version
static fs::path VersionFile() {
    return Settings::I().GameDirPath() / std::string("tools") / std::string("Terracotta") /
        std::string("terracotta.version");
}

std::string Client::InstalledVersion() const {
    std::string v = Trim(ReadFileText(VersionFile()));
    return v;
}

bool Client::DownloadLatest(std::string& err,
    const std::function<void(int, const std::string&)>& prog) {
    auto report = [&](int pct, const std::string& stage) {
        if (prog) prog(pct, stage);
    };

    fs::path dir = ExePath().parent_path();
    MakeDirs(dir);

    // 陶瓦正在运行时先优雅退出，避免覆盖 exe 失败
    if (port_ > 0) {
        std::string ignore;
        Shutdown(ignore);
        std::this_thread::sleep_for(std::chrono::milliseconds(600));
    }

    report(0, "正在查询陶瓦最新版本…");
    // 1) 从 GitHub API 取最新版资源名与下载直链；失败则用已知版本兜底
    std::string tag, assetName, directUrl;
    HttpResponse api = HttpGet("https://api.github.com/repos/burningtnt/Terracotta/releases/latest", 20000);
    if (api.Ok()) {
        Json j = Json::Parse(api.body);
        tag = j.S("tag_name");
        const Json& assets = j.Get("assets");
        if (assets.IsArr()) {
            SYSTEM_INFO si = { 0 };
            GetNativeSystemInfo(&si);
            const char* suffix = (si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64)
                ? "-windows-arm64-pkg.tar.gz" : "-windows-x86_64-pkg.tar.gz";
            for (size_t i = 0; i < assets.arr.size(); ++i) {
                std::string n = assets.arr[i].S("name");
                if (n.size() >= strlen(suffix) &&
                    n.compare(n.size() - strlen(suffix), strlen(suffix), suffix) == 0) {
                    assetName = n;
                    directUrl = assets.arr[i].S("browser_download_url");
                    break;
                }
            }
        }
    }
    if (tag.empty() || directUrl.empty()) {
        // API 被限流/网络不通时，使用已验证可用的版本兜底
        tag = "v0.4.2";
        assetName = "terracotta-0.4.2-windows-x86_64-pkg.tar.gz";
        directUrl = "https://github.com/burningtnt/Terracotta/releases/download/" + tag + "/" + assetName;
        report(2, "版本查询失败，使用内置版本 v0.4.2 继续下载");
    }

    fs::path tmpDir = dir / std::string(".terracotta_dl");
    std::error_code ec;
    fs::remove_all(tmpDir, ec);
    MakeDirs(tmpDir);
    fs::path pkg = tmpDir / std::string("pkg.tar.gz");

    // 2) 依次尝试镜像 → 直链（Windows 直连 GitHub 常常很慢）
    std::vector<std::string> urls;
    urls.push_back("https://ghfast.top/" + directUrl);
    urls.push_back("https://gh-proxy.com/" + directUrl);
    urls.push_back(directUrl);
    bool downloaded = false;
    for (size_t i = 0; i < urls.size(); ++i) {
        report(5, "正在从" + (i == 0 ? std::string("镜像 1") :
            (i == 1 ? std::string("镜像 2") : std::string("GitHub 直链"))) + "下载 " + tag + " …");
        downloaded = HttpDownload(urls[i], pkg,
            [&](uint64_t done, uint64_t total) {
                int p = 5;
                if (total > 0) p = 5 + (int)(done * 60 / total);
                else p = 5 + (int)((std::min)((uint64_t)60, done / (140ull * 1024)));
                report((std::max)(5, (std::min)(65, p)), "正在从" +
                    (i == 0 ? std::string("镜像 1") : (i == 1 ? std::string("镜像 2") : std::string("GitHub"))) +
                    "下载 " + tag + " …");
            }, nullptr, 180000);
        if (downloaded && FileExists(pkg) && FileSize(pkg) > 1024 * 1024) break;
        downloaded = false;
        fs::remove(pkg, ec);
    }
    if (!downloaded) {
        err = "陶瓦下载失败，已尝试两个国内镜像与 GitHub 直链，请检查网络后重试。";
        fs::remove_all(tmpDir, ec);
        return false;
    }

    // 3) 解包
    report(70, "正在解压陶瓦程序…");
    fs::path unpack = tmpDir / std::string("unpack");
    std::string zerr;
    if (!ExtractTarGzTo(pkg, unpack, &zerr)) {
        err = "陶瓦压缩包解压失败：" + zerr;
        fs::remove_all(tmpDir, ec);
        return false;
    }

    // 4) 找到 exe（优先 terracotta 开头）与 DLL，落到固定目录
    fs::path srcExe;
    std::vector<fs::path> srcDlls;
    for (fs::directory_iterator it(unpack, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->is_directory()) continue;
        std::wstring fn = it->path().filename().wstring();
        std::wstring lower = fn;
        for (size_t k = 0; k < lower.size(); ++k)
            if (lower[k] >= L'A' && lower[k] <= L'Z') lower[k] += 32;
        if (lower.size() > 4 && lower.substr(lower.size() - 4) == L".exe") {
            if (srcExe.empty() || lower.find(L"terracotta") == 0) srcExe = it->path();
        } else if (lower.size() > 4 && lower.substr(lower.size() - 4) == L".dll") {
            srcDlls.push_back(it->path());
        }
    }
    if (srcExe.empty()) {
        err = "陶瓦安装包内未找到可执行文件，安装包可能已损坏。";
        fs::remove_all(tmpDir, ec);
        return false;
    }

    report(88, "正在安装陶瓦程序…");
    fs::copy(srcExe, ExePath(), fs::copy_options::overwrite_existing, ec);
    if (ec) {
        err = "安装陶瓦失败：" + ec.message() + "（可能程序正在运行）";
        fs::remove_all(tmpDir, ec);
        return false;
    }
    for (size_t i = 0; i < srcDlls.size(); ++i) {
        std::error_code e2;
        fs::copy(srcDlls[i], dir / srcDlls[i].filename(), fs::copy_options::overwrite_existing, e2);
    }
    WriteText(VersionFile(), tag);

    fs::remove_all(tmpDir, ec);
    report(100, "陶瓦 " + tag + " 已安装完成");
    return true;
}

void Client::OpenDownloadPage() {
    ShellExecuteW(nullptr, L"open",
        L"https://github.com/burningtnt/Terracotta/releases", nullptr, nullptr, SW_SHOWNORMAL);
}

} // namespace Terracotta
