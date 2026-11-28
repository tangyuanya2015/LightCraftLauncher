#include "isolation.h"
#include "settings.h"
#include "json.h"

namespace {

const char* kDirsArr[] = {
    "saves",                  // 存档
    "mods",                   // Mod
    "config",                 // 模组配置
    "resourcepacks",          // 材质包
    "shaderpacks",            // 光影
    "schematics",             // 创世神 schematics
    "screenshots",            // 截图
    "scripts",                // CraftTweaker 等脚本
    "kubejs",                 // KubeJS
    "backups",                // 备份
    "server-resource-packs",  // 服务器材质包缓存
    "logs",                   // 日志
    "crash-reports"           // 崩溃报告
};

const char* kFilesArr[] = {
    "options.txt",              // 游戏设置与按键
    "optionsof.txt",            // OptiFine 设置
    "optionsshaders.txt",       // 光影设置
    "optionsvive.txt",
    "servers.dat",              // 服务器列表
    "servers.dat_old",
    "usercache.json",
    "realms_persistence.json",
    "hotbar.nbt",
    "command_history.txt"
};

// 版本自身的文件，统计与迁移时一律忽略
const char* kOwnArr[] = {
    "natives", "lightcraft.json", "lightcraft-isolate.json"
};

bool IsOwnName(const std::string& n, const std::string& versionDir) {
    for (const char* k : kOwnArr) if (n == k) return true;
    if (n == versionDir + ".jar") return true;
    if (n == versionDir + ".json") return true;
    return false;
}

std::vector<std::string> g_dirs, g_files;
std::once_flag g_listOnce;

void InitLists() {
    std::call_once(g_listOnce, [] {
        for (const char* s : kDirsArr) g_dirs.push_back(s);
        for (const char* s : kFilesArr) g_files.push_back(s);
    });
}

} // namespace

const std::vector<std::string>& IsolateDataDirs() { InitLists(); return g_dirs; }
const std::vector<std::string>& IsolateDataFiles() { InitLists(); return g_files; }

fs::path VersionFolder(const fs::path& versionRoot, const std::string& versionDir) {
    return versionRoot / L"versions" / U8ToW(versionDir);
}

fs::path IsolateConfigPath(const fs::path& versionRoot, const std::string& versionDir) {
    return VersionFolder(versionRoot, versionDir) / L"lightcraft.json";
}

IsolateState GetIsolateState(const fs::path& versionRoot, const std::string& versionDir) {
    std::string txt;
    if (!ReadText(IsolateConfigPath(versionRoot, versionDir), txt)) return IsolateState::Inherit;
    std::string perr;
    Json j = Json::Parse(txt, &perr);
    if (j.type != Json::OBJ) return IsolateState::Inherit;
    const Json* iso = j.Find("isolate");
    if (!iso) return IsolateState::Inherit;
    if (iso->type == Json::BOOL) return iso->b ? IsolateState::On : IsolateState::Off;
    if (iso->type == Json::NUM) return iso->num > 0.5 ? IsolateState::On : IsolateState::Off;
    if (iso->type == Json::STR) return iso->str == "on" ? IsolateState::On : IsolateState::Off;
    return IsolateState::Inherit;
}

bool IsolateEffective(const fs::path& versionRoot, const std::string& versionDir) {
    IsolateState st = GetIsolateState(versionRoot, versionDir);
    if (st == IsolateState::On) return true;
    if (st == IsolateState::Off) return false;
    return Settings::I().versionIsolation;
}

bool SetIsolateState(const fs::path& versionRoot, const std::string& versionDir, IsolateState st) {
    fs::path dir = VersionFolder(versionRoot, versionDir);
    if (!MakeDirs(dir)) return false;
    fs::path cfg = IsolateConfigPath(versionRoot, versionDir);
    if (st == IsolateState::Inherit) {
        if (FileExists(cfg)) {
            std::error_code ec;
            fs::remove(cfg, ec);
            if (ec) return false;          // 删除失败：不要谎报成功
        }
        return true;
    }
    std::string body = "{\n  \"isolate\": ";
    body += (st == IsolateState::On ? "true" : "false");
    body += "\n}\n";
    if (!WriteText(cfg, body)) return false;
    if (st == IsolateState::On) EnsureIsolateSkeleton(versionRoot, versionDir);
    return true;
}

fs::path ResolveGameDir(const fs::path& versionRoot, const std::string& versionDir) {
    if (versionDir.empty()) return versionRoot;
    if (IsolateEffective(versionRoot, versionDir)) return VersionFolder(versionRoot, versionDir);
    return versionRoot;
}

uint64_t DirSizeRecursive(const fs::path& p) {
    uint64_t total = 0;
    std::error_code ec;
    if (fs::is_regular_file(p, ec)) { total += FileSize(p); return total; }
    fs::recursive_directory_iterator it(p, ec), end;
    if (ec) return 0;
    for (; it != end; it.increment(ec)) {
        if (ec) break;
        if (fs::is_regular_file(it->path(), ec)) total += FileSize(it->path());
    }
    return total;
}

IsolateStat StatIsolateDir(const fs::path& versionFolder) {
    IsolateStat st;
    std::error_code ec;
    if (!fs::is_directory(versionFolder, ec)) return st;
    st.exists = true;
    std::string self = WToU8(versionFolder.filename().wstring());
    fs::directory_iterator it(versionFolder, ec), end;
    if (ec) return st;
    auto countSub = [](const fs::path& p, bool dirsOnly) {
        int n = 0;
        std::error_code ec2;
        fs::directory_iterator s(p, ec2), e;
        for (; s != e; s.increment(ec2)) {
            if (ec2) break;
            if (dirsOnly ? fs::is_directory(s->path(), ec2) : fs::is_regular_file(s->path(), ec2)) n++;
        }
        return n;
    };
    for (; it != end; it.increment(ec)) {
        if (ec) break;
        std::string name = WToU8(it->path().filename().wstring());
        if (IsOwnName(name, self)) continue;
        if (fs::is_directory(it->path(), ec)) {
            st.bytes += DirSizeRecursive(it->path());
            bool known = true;
            if (name == "saves")               st.saves = countSub(it->path(), true);
            else if (name == "mods")           st.mods = countSub(it->path(), false);
            else if (name == "resourcepacks")  st.resourcepacks = countSub(it->path(), false);
            else if (name == "shaderpacks")    st.shaders = countSub(it->path(), false);
            else if (name == "config")         st.configs = countSub(it->path(), true);
            else known = false;
            if (!known) st.others++;
        } else if (fs::is_regular_file(it->path(), ec)) {
            st.bytes += FileSize(it->path());
            st.others++;
        }
    }
    return st;
}

// 目标存在但为空目录时，先删掉便于整体移动
static bool IsEmptyDir(const fs::path& p) {
    std::error_code ec;
    fs::directory_iterator it(p, ec), end;
    return !ec && it == end;
}

MigrateResult MigrateIsolate(const fs::path& versionRoot, const std::string& versionDir,
    bool toIsolate, bool move, TaskCenter::Task::Ptr t) {
    MigrateResult r;
    InitLists();
    fs::path iso = VersionFolder(versionRoot, versionDir);
    fs::path common = versionRoot;
    fs::path srcRoot = toIsolate ? common : iso;
    fs::path dstRoot = toIsolate ? iso : common;

    std::error_code ec;
    if (!fs::is_directory(srcRoot, ec)) { r.err = "源目录不存在"; return r; }
    if (!MakeDirs(dstRoot)) { r.err = "无法创建目标目录"; return r; }

    int total = (int)(g_dirs.size() + g_files.size());
    int idx = 0;
    std::string prefix = move ? "移动 " : "复制 ";

    auto step = [&](const std::string& name, bool isDir) {
        idx++;
        if (t) {
            if (t->Cancelled()) return;
            t->SetPercent((int)(100.0 * idx / (double)(total > 0 ? total : 1)));
            t->SetStatus(prefix + name);
        }
        fs::path s = srcRoot / U8ToW(name);
        fs::path d = dstRoot / U8ToW(name);
        bool hasSrc = isDir ? DirExists(s) : FileExists(s);
        if (!hasSrc) return;
        if (isDir) {
            if (DirExists(d)) {
                if (!IsEmptyDir(d)) { r.skipped++; return; }
                std::error_code e2; fs::remove_all(d, e2);
            }
        } else {
            if (FileExists(d)) { r.skipped++; return; }
        }

        if (move) {
            std::error_code e2;
            fs::rename(s, d, e2);
            if (!e2) { r.done++; return; }
        }
        std::error_code e3;
        if (isDir) fs::copy(s, d, fs::copy_options::recursive | fs::copy_options::overwrite_existing, e3);
        else       fs::copy(s, d, fs::copy_options::overwrite_existing, e3);
        if (e3) {
            r.failed++;
            if (r.err.size() < 600) r.err += name + " (" + e3.message() + "); ";
            return;
        }
        if (move) {
            std::error_code e4;
            fs::remove_all(s, e4);
            if (e4) {
                r.failed++;
                if (r.err.size() < 600) r.err += name + " (已复制但删除原文件失败); ";
                return;
            }
        }
        r.done++;
    };

    for (size_t i = 0; i < g_dirs.size(); i++) step(g_dirs[i], true);
    for (size_t i = 0; i < g_files.size(); i++) step(g_files[i], false);
    return r;
}

bool EnsureIsolateSkeleton(const fs::path& versionRoot, const std::string& versionDir) {
    fs::path base = VersionFolder(versionRoot, versionDir);
    const char* mk[] = { "mods", "saves", "config", "resourcepacks", "shaderpacks", "screenshots" };
    bool ok = true;
    for (const char* d : mk) if (!MakeDirs(base / U8ToW(std::string(d)))) ok = false;
    return ok;
}
