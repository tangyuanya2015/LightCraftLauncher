#pragma once
#include "common.h"
#include "tasks.h"
#include "json.h"

enum class MRKind { Mod, Modpack, Shader, ResourcePack };

std::string MRKindName(MRKind k);
std::string MRKindApi(MRKind k);

struct MRProject {
    std::string id, slug, name, summary, iconUrl, type, author;
    long long downloads = 0;
    int follows = 0;
    std::vector<std::string> categories, gameVersions, loaders;
};

struct MRFile { std::string url, filename; long long size = 0; bool primary = true; };

struct MRDependency {
    std::string projectId;     // 依赖项目的 ID
    std::string versionId;     // 指定版本（可空）
    std::string fileName;      // 文件名（展示用）
    std::string type;          // required / optional / incompatible / embedded
};

struct MRVersionInfo {
    std::string id, name, number, date, versionType;
    std::vector<std::string> loaders, gameVersions;
    std::vector<MRDependency> dependencies;   // 该版本的前置 Mod
    MRFile file;
};

// 搜索（loader 可空；mcVer 可空；totalOut 返回服务端命中总数，用于分页）
std::vector<MRProject> MRSearch(MRKind k, const std::string& query,
    const std::string& loader, const std::string& mcVer,
    std::string& err, int limit = 30, int offset = 0, int* totalOut = nullptr);

// 取某项目的可用版本
std::vector<MRVersionInfo> MRVersions(const std::string& projectId,
    const std::string& loader, const std::string& mcVer, std::string& err);

std::string MRDefaultDir(MRKind k);   // mods / shaderpacks / resourcepacks

// 把单个文件下载到目标目录
bool MRInstallFile(const std::string& url, const std::string& filename,
    const fs::path& destDir, TaskCenter::Task::Ptr t);

// ---------------- 整合包实例 ----------------
struct MRInstance {
    std::string name;        // 显示名
    std::string dir;         // 实例目录名
    std::string versionDir;  // 启动用的版本目录
    std::string mcVersion, loader, iconUrl;
};

std::vector<MRInstance> ScanInstances(const fs::path& gameDir);
bool SaveInstance(const fs::path& gameDir, const MRInstance& inst);
bool DeleteInstance(const fs::path& gameDir, const std::string& dir);

// 安装整合包（.mrpack）
bool MRInstallModpack(const MRProject& p, const MRVersionInfo& v, TaskCenter::Task::Ptr t);

std::string SafeDirName(const std::string& s);
