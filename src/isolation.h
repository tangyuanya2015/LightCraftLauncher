#pragma once
#include "common.h"
#include "tasks.h"

// ============================================================
//  版本隔离
//  把一个版本的存档 / Mod / 配置 / 材质包 / 光影 等游戏数据
//  放到 versions/<版本目录> 下，启动时把 gameDir 指向该目录，
//  从而实现版本之间互不干扰（PCL 的同名功能即为此实现方式）。
// ============================================================

// 版本隔离状态（版本级配置）
enum class IsolateState {
    Inherit = 0,   // 跟随全局设置
    On = 1,        // 该版本强制隔离
    Off = 2        // 该版本强制共享公共目录
};

// 参与迁移 / 统计的游戏数据目录名
const std::vector<std::string>& IsolateDataDirs();
// 参与迁移 / 统计的游戏数据文件名
const std::vector<std::string>& IsolateDataFiles();

// versions/<versionDir>
fs::path VersionFolder(const fs::path& versionRoot, const std::string& versionDir);
// 版本自己的配置文件 versions/<versionDir>/lightcraft.json
fs::path IsolateConfigPath(const fs::path& versionRoot, const std::string& versionDir);

IsolateState GetIsolateState(const fs::path& versionRoot, const std::string& versionDir);
bool        IsolateEffective(const fs::path& versionRoot, const std::string& versionDir);
bool        SetIsolateState(const fs::path& versionRoot, const std::string& versionDir, IsolateState st);

// 该版本真正启动用的游戏目录（隔离时指向版本目录，否则为公共目录）
fs::path ResolveGameDir(const fs::path& versionRoot, const std::string& versionDir);

// 隔离目录基本情况
struct IsolateStat {
    bool exists = false;
    uint64_t bytes = 0;
    int saves = 0, mods = 0, resourcepacks = 0, shaders = 0, configs = 0, others = 0;
    bool computing = false;
};
uint64_t    DirSizeRecursive(const fs::path& p);
IsolateStat StatIsolateDir(const fs::path& versionFolder);

// 迁移结果
struct MigrateResult {
    int done = 0, skipped = 0, failed = 0;
    std::string err;
};
// toIsolate: true  公共目录 -> 版本目录
//            false 版本目录 -> 公共目录
// move:      true 移动（更快，原位置不再保留）  false 复制（更安全）
MigrateResult MigrateIsolate(const fs::path& versionRoot, const std::string& versionDir,
    bool toIsolate, bool move, TaskCenter::Task::Ptr t);

// 预建目录骨架（mods / saves / config ...），全部创建成功返回 true
bool EnsureIsolateSkeleton(const fs::path& versionRoot, const std::string& versionDir);
