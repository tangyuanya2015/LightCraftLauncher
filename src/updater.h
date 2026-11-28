#pragma once
#include "common.h"

// ------------------------------------------------------------------ 更新系统
// 客户端侧：检查更新、提示、下载校验、下载后替换自身。

// 编译内置版本号（与 app.rc 保持一致）。这是"出厂版本"，仅作兜底。
// 真正参与更新判断的当前版本用 CurrentVersion()：优先读 exe 同目录的
// version.txt，让自动更新能真正提升版本号，避免永远提示同一版本。
#define LIGHTCRAFT_VERSION_MAJOR 5
#define LIGHTCRAFT_VERSION_MINOR 1
#define LIGHTCRAFT_VERSION_PATCH 0
#define LIGHTCRAFT_VERSION_STR "5.1.0"

// 当前版本：优先 version.txt（随更新替换），否则返回编译内置版本
std::string CurrentVersion();

// 更新服务端地址：默认 http://localhost:8899
// 可用 <配置目录>/update_server.txt 覆盖（一行 URL，启动时读取），
// 也可在运行时用 SetUpdateServerBase 修改。
std::string UpdateServerBase();
void SetUpdateServerBase(const std::string& url);

// 版本号字符串比较：返回 >0 表示 a>b，<0 表示 a<b，==0 相等
// 按 x.y.z 数字段逐段比较，兼容 "5.0" 这种缺省写法
int CompareVersion(const std::string& a, const std::string& b);

struct UpdateInfo {
    bool hasUpdate = false;        // 是否有新版本
    bool force = false;            // 是否强制更新
    bool reachable = false;        // 是否成功连上更新服务端（false = 网络/服务失败）
    std::string latestVersion;     // 最新版本号
    std::string minVersion;        // 最低允许版本（低于它强制更新）
    std::vector<std::string> changelog;  // 更新日志
    std::string url;               // 下载直链
    std::string sha256;            // 文件 SHA256（可为空）
};

// 同步拉取更新信息（应在后台线程调用，内部有超时）
UpdateInfo FetchUpdateInfo();

// 后台线程：检查更新，发现新版则回调（回调在后台线程，内部自行切 UI 线程）
void CheckUpdateAsync(const std::function<void(const UpdateInfo&)>& onResult);

// 下载更新包到 <程序目录>/LightCraftLauncher.exe.new，可选 SHA256 校验。
//   onProgress(downloaded, total) 进度回调（后台线程）
//   onDone(ok, errMsg) 完成回调（后台线程）；成功后只是下载完，未替换
void DownloadAndApplyUpdate(const UpdateInfo& info,
    const std::function<void(uint64_t, uint64_t)>& onProgress,
    const std::function<void(bool, const std::wstring&)>& onDone);

// 用已下载好的 .new 替换当前 exe：写替换脚本 → 退出启动器 → 脚本替换并重启。
// 必须在 UI 线程调用（内部会 PostQuitMessage）。
void InstallUpdate();

// 提示弹窗：发现新版本时展示更新日志，用户确认后下载。
// 可安全地从任意线程调用，内部会切回 UI 线程。
void ShowUpdateDialog(const UpdateInfo& info);
