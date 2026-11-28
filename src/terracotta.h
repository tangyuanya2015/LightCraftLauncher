#pragma once
#include <string>
#include <vector>
#include <mutex>
#include <atomic>
#include <thread>
#include <functional>
#include "common.h"
#include "http.h"   // HttpResponse

// ---------------------------------------------------------------------------
// Terracotta | 陶瓦联机 接入层
// 通过 Terracotta 官方提供的 HTTP API（仅监听 127.0.0.1，端口随机）与其交互，
// 不链接、不修改陶瓦二进制，符合其 AGPL 例外条款（UI 中需标注版权，见 MultiplayerPage）。
// 文档：https://burningtnt.github.io/Terracotta/http-api/
// ---------------------------------------------------------------------------

namespace Terracotta {

// 房间成员
struct Profile {
    std::string machineId;
    std::string name;
    std::string vendor;
    std::string kind;   // HOST / LOCAL / GUEST
};

// 守护进程状态（对应 GET /state 的 state 字段）
enum class State {
    Offline,        // 陶瓦未运行 / 未连上
    Waiting,        // waiting
    HostScanning,   // host-scanning  房主扫描本机 MC 端口
    HostStarting,   // host-starting  正在创建房间
    HostOk,         // host-ok        房间已就绪
    GuestConnecting,// guest-connecting
    GuestStarting,  // guest-starting
    GuestOk,        // guest-ok       加入成功
    Exception,      // exception
};

// 一次状态快照
struct Status {
    State state = State::Offline;
    long long index = -1;       // /state 的单调递增序号，重复/回退应忽略
    std::string room;           // 房间邀请码（host-*/guest-*）
    std::string url;            // guest-ok 时的直连地址
    std::string difficulty;     // guest-starting 的 NAT 难度
    int exceptionType = -1;     // exception 的 type
    std::vector<Profile> profiles;
    std::string raw;            // 原始 JSON（调试用）
};

// 单例管理器：负责守护进程生命周期 + 状态轮询
class Client {
public:
    static Client& I();

    // 陶瓦可执行文件路径（默认 <游戏目录>/tools/Terracotta/terracotta.exe）
    fs::path ExePath() const;
    bool IsExePresent() const;

    // 启动守护进程：以 --hmcl <portFile> 方式拉起，等待端口文件写入后读取端口。
    // 返回是否成功拿到端口；错误信息写入 err。
    bool Start(std::string& err);
    // 是否已拿到可用端口
    bool Alive() const { return port_ > 0; }
    int Port() const { return port_; }

    // 主动轮询一次 /state（线程安全更新缓存）。返回当前快照。
    Status Poll();
    // 读取最近一次缓存的快照（UI 线程直接读，不阻塞）
    Status Cached() const;

    // 操作接口
    bool HostRoom(const std::string& player, std::string& err);   // /state/scanning
    bool JoinRoom(const std::string& room, const std::string& player, std::string& err); // /state/guesting
    bool BackToIdle(std::string& err);                             // /state/ide
    bool Shutdown(std::string& err);                               // /panic?peaceful=true

    // 启动/停止后台轮询（约 500ms）。回调在轮询线程触发，调用方需自行切 UI 线程。
    void StartWatching(const std::function<void(const Status&)>& onUpdate);
    void StopWatching();

    // 自动下载并安装最新版陶瓦（Windows x86_64 / arm64 自动选择）。
    // 阻塞调用，请放在工作线程；prog(percent, stage) 也在工作线程触发。
    // 流程：GitHub API 查最新版 → 直链/镜像下载 .tar.gz → 解压 → terracotta.exe + DLL 落盘 → 写版本标记。
    bool DownloadLatest(std::string& err,
        const std::function<void(int, const std::string&)>& prog = nullptr);
    // 已安装版本标记（如 v0.4.2），未安装返回空
    std::string InstalledVersion() const;
    // 下载引导：打开陶瓦 releases 页面（手动兜底入口）
    void OpenDownloadPage();

private:
    Client() = default;
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;

    std::string Base() const { return "http://127.0.0.1:" + std::to_string(port_); }
    HttpResponse Api(const std::string& pathAndQuery) const;

    int port_ = 0;
    HANDLE hProcess_ = nullptr;
    mutable std::mutex mtx_;
    Status cached_;
    std::atomic<bool> watching_{ false };
    std::thread watcher_;
    std::function<void(const Status&)> onUpdate_;
};

// 把状态转成可读中文
std::wstring StateText(State s);

} // namespace Terracotta
