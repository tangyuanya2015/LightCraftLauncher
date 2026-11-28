#pragma once
#include "common.h"
#include "tasks.h"
#include "json.h"

// ============ Java ============
struct JavaInfo {
    std::string path;
    int major = 0;
    bool is64 = true;
    JavaInfo() {}
    JavaInfo(const std::string& p, int m, bool b = true) : path(p), major(m), is64(b) {}
};
std::vector<JavaInfo> FindJavas(bool refresh = false);
std::string FindBestJavaPath();
std::string PickJavaForVersion(const Json& merged);
// 版本 → 所需 Java major 版本（读 javaVersion 或按版本号推断）
int JavaMajorForVersion(const Json& merged);
// 精确挑选满足 major 的 Java（不退回低版本），找不到返回空
std::string PickJavaExact(int major);

// ============ Java 自动下载（Adoptium Temurin） ============
// 从 Adoptium API 查询某 major 版本（8/11/17/21/24...）Windows x64 的最新 JDK 下载地址与大小
// 返回 false 表示网络失败或该版本不存在；成功时填 url / size / version / checksum
bool QueryAdoptiumJava(int major, std::string& url, uint64_t& size,
    std::string& version, std::string& checksum, std::string& err);
// 下载并解压 JDK 到 <gameDir>/runtime/<vendor>-<version>/，返回 javaw.exe 的绝对路径（失败返回空）
// prog(cb) 传 0~100 下载进度（解压阶段固定在 90~100 之间）
std::string DownloadAndInstallJava(int major, const std::function<void(int)>& prog,
    const std::atomic<bool>* cancel = nullptr);
// 已安装到 runtime 的 Java（供 FindJavas 之外的快速查询），找不到返回空
std::string FindRuntimeJava(int major);
// 确保存在满足 major 的 Java：本地有则直接返回其路径；没有则自动下载。
// 失败返回空。这是启动前"自动补齐缺失 Java"的统一入口。
std::string EnsureJava(int major, const std::function<void(const std::string& status)>& status,
    const std::atomic<bool>* cancel = nullptr);

// ============ 版本清单 ============
struct MCVersionEntry {
    std::string id, type, url, sha1, releaseTime;
};
bool FetchVersionManifest(std::vector<MCVersionEntry>& out, std::string& err);

// 版本清单缓存：下载页的"MC 版本"筛选下拉用它拿到**全部**版本（几十上百个），
// 而不是写死十来个。整个进程只拉一次；cb 在后台线程中被调用（拿到后自行 PostUi）。
// type: "release" 正式版 / "snapshot" 快照 / "old_beta","old_alpha" 远古版 / "" 全部
void McVersionsEnsure(const std::function<void(bool ok)>& cb);
bool McVersionsReady();
std::vector<std::string> McVersionIds(const std::string& type = "release");

// ============ 本地版本 ============
struct LocalVersion {
    std::string id;        // version.json 里的 id
    std::string dir;       // versions/ 下的目录名
    std::string type;
    std::string mainClass;
    std::string inheritsFrom;
    bool hasJar = false;
    bool playable = false;
    bool modded = false;
};
std::vector<LocalVersion> ScanLocalVersions(const fs::path& gameDir);

// 读取并解析继承链，得到合并后的版本 JSON
Json LoadMergedVersion(const fs::path& gameDir, const std::string& dir, std::string& err);
Json LoadMergedVersionEx(const fs::path& gameDir, const std::string& dir, std::string& err,
    std::vector<std::string>* chainOut);
bool InstallFromJsonUrlEx(const std::string& jsonUrl, const std::string& dirName, TaskCenter::Task::Ptr t);

// ============ 安装 ============
// 下载安装官方原版（id 为官方版本号，jsonUrl 为空时从版本清单里取）
bool InstallVanilla(const std::string& id, TaskCenter::Task::Ptr t, const std::string& jsonUrl = "");

// 依据已给出的版本 JSON 地址安装（用于加载器 profile）
bool InstallByProfileJson(const std::string& profileJsonUrl, const std::string& dirName, TaskCenter::Task::Ptr t);

// ============ 加载器 ============
bool FetchFabricLoaders(const std::string& mcVer, std::vector<std::string>& out, std::string& err, bool quilt = false);
bool InstallFabric(const std::string& mcVer, const std::string& loaderVer, TaskCenter::Task::Ptr t, bool quilt = false);
bool FetchForgeVersions(const std::string& mcVer, std::vector<std::string>& out, std::string& err, bool neo = false);
bool InstallForge(const std::string& mcVer, const std::string& forgeVer, TaskCenter::Task::Ptr t, bool neo = false);

// ============ 启动 ============
bool LaunchGame(const std::string& versionDir, std::string& err);
// versionRoot = 存放 versions/ libraries/ assets/ 的目录（整合包时为总游戏目录）
// gameDir     = 实际游戏目录（整合包时为 instances/xxx）
// t 可选：传入任务指针后，主文件缺失时会在任务里显示"自动修复"进度
// server / port 非空时，启动后直接连接该服务器（对应 PCL 的「启动并连接服务器」）
bool LaunchGameEx(const std::string& versionDir, const fs::path& gameDir, const fs::path& versionRoot,
    std::string& err, TaskCenter::Task::Ptr t = TaskCenter::Task::Ptr(),
    const std::string& server = "", int port = 0);
bool IsGameRunning();

// ============ 服务器列表（NBT servers.dat） ============
struct ServerEntry {
    std::wstring name;       // 服务器名
    std::wstring address;    // 地址（IP 或域名）
    int port = 25565;        // 端口（未显式指定时默认 25565）
    bool shown = true;
};
// 解析游戏目录下 servers.dat（gzip 压缩的 NBT）。失败/不存在返回空并填 err。
std::vector<ServerEntry> ReadServersDat(const fs::path& gameDir, std::string& err);
// 把列表写回 servers.dat（同样 gzip + NBT）。返回 false 表示写失败。
bool WriteServersDat(const fs::path& gameDir, const std::vector<ServerEntry>& list, std::string& err);

// ============ 通用 ============
std::string OfflineUuid(const std::string& name);
// 把官方 URL 转换为镜像 URL（无法转换时原样返回）
std::string ToMirrorUrl(const std::string& url);
