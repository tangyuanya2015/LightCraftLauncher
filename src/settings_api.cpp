#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>      // 必须在 windows.h 之前，否则 inet_addr/select 等与 winsock1 冲突
#include <ws2tcpip.h>
#include "settings_api.h"
#include "http.h"
#include <windows.h>
#include <algorithm>
#include <map>
#include <mutex>
#include <thread>
#include <atomic>
#include <sstream>

// =====================================================================
// SettingsAPI 实现
// =====================================================================

struct SettingsAPI::Impl {
    std::map<std::string, SettingDef> defs;
    // 插件设置值存储：namespace -> key -> value
    std::map<std::string, std::map<std::string, std::string>> pluginValues;
    std::map<int, std::function<void(const SettingChange&)>> listeners;
    int nextListenerId = 1;
    bool inited = false;
    std::recursive_mutex mtx;
    // 本地 HTTP 服务
    std::atomic<bool> serverRunning{ false };
    std::thread serverThread;
    int serverPort = 0;
    std::string lastIpcStamp;   // 用内容 hash 去重，避免重复执行 IPC
    std::atomic<unsigned long long> cacheVer{ 0 };  // 设置变更时递增，让 HTTP 列表缓存自动失效
};

SettingsAPI::SettingsAPI() : p_(new Impl()) {}

SettingsAPI& SettingsAPI::I() {
    static SettingsAPI inst;
    return inst;
}

// ------------------------------------------------------------------ 内部工具
static std::string BoolStr(bool b) { return b ? "true" : "false"; }
static bool ParseBool(const std::string& s, bool* out) {
    std::string v = ToLower(Trim(s));
    if (v == "true" || v == "1" || v == "yes" || v == "on") { if (out) *out = true; return true; }
    if (v == "false" || v == "0" || v == "no" || v == "off" || v.empty()) { if (out) *out = false; return true; }
    return false;
}
static bool ParseInt(const std::string& s, int* out) {
    try { size_t pos = 0; long v = std::stol(Trim(s), &pos); if (pos == 0) return false; *out = (int)v; return true; }
    catch (...) { return false; }
}
static std::string ValToStr(SettingType t, const std::string& raw, int* ival = nullptr, bool* bval = nullptr) {
    if (t == SettingType::Bool) { bool b = false; ParseBool(raw, &b); if (bval) *bval = b; return BoolStr(b); }
    if (t == SettingType::Int) { int n = 0; ParseInt(raw, &n); if (ival) *ival = n; return std::to_string(n); }
    return raw;
}

fs::path SettingsAPI::EndpointFile() const {
    return RoamingDir() / L"LightCraft" / L"settings_api_endpoint.json";
}
static fs::path IpcIn()  { return RoamingDir() / L"LightCraft" / L"settings_api_in.json"; }
static fs::path IpcOut() { return RoamingDir() / L"LightCraft" / L"settings_api_out.json"; }

// ------------------------------------------------------------------ 内置项注册
void SettingsAPI::InitBuiltins() {
    std::lock_guard<std::recursive_mutex> lk(p_->mtx);
    if (p_->inited) return;
    p_->inited = true;
    Settings& s = Settings::I();

    auto add = [&](const char* key, const char* group, const char* label, const char* desc,
                   SettingType type, std::function<std::string()> get,
                   std::function<void(const std::string&)> set,
                   const std::string& def = "", int minv = 0, int maxv = 0,
                   std::vector<std::string> choices = {}) {
        SettingDef d;
        d.key = key; d.group = group; d.label = label; d.desc = desc; d.type = type;
        d.get = get; d.set = set; d.defValue = def;
        d.minInt = minv; d.maxInt = maxv; d.choices = choices;
        p_->defs[key] = d;
    };
    auto gb = [&](bool* f) { return [f]() { return BoolStr(*f); }; };
    auto sb = [&](bool* f) { return [f](const std::string& v) { bool b; if (ParseBool(v, &b)) *f = b; }; };
    auto gi = [&](int* f) { return [f]() { return std::to_string(*f); }; };
    auto si = [&](int* f) { return [f](const std::string& v) { int n; if (ParseInt(v, &n)) *f = n; }; };
    auto gs = [&](std::string* f) { return [f]() { return *f; }; };
    auto ss = [&](std::string* f) { return [f](const std::string& v) { *f = v; }; };

    // ---- 游戏 ----
    add("gameDir", "game", "游戏目录", ".minecraft 根目录", SettingType::Str, gs(&s.gameDir), ss(&s.gameDir), "");
    add("javaPath", "game", "Java 路径", "留空则自动搜索", SettingType::Str, gs(&s.javaPath), ss(&s.javaPath), "");
    add("detectedJava", "game", "自动探测的 Java", "后台探测结果缓存", SettingType::Str, gs(&s.detectedJava), ss(&s.detectedJava), "");
    add("autoJava", "game", "自动选择 Java", "启动器自动挑选兼容的 Java", SettingType::Bool, gb(&s.autoJava), sb(&s.autoJava), "true");
    add("autoDownloadJava", "game", "自动下载 Java", "缺失时从 Adoptium 下载", SettingType::Bool, gb(&s.autoDownloadJava), sb(&s.autoDownloadJava), "true");
    add("jvmExtraArgs", "game", "JVM 额外参数", "追加到启动命令", SettingType::Str, gs(&s.jvmExtraArgs), ss(&s.jvmExtraArgs), "");
    add("lastVersion", "game", "上次启动版本", "最近选择的游戏版本", SettingType::Str, gs(&s.lastVersion), ss(&s.lastVersion), "");
    add("versionIsolation", "game", "版本隔离", "独立存档与 Mod 目录", SettingType::Bool, gb(&s.versionIsolation), sb(&s.versionIsolation), "false");

    // ---- 内存 ----
    add("autoMemory", "memory", "自动分配内存", "根据物理内存自动分配", SettingType::Bool, gb(&s.autoMemory), sb(&s.autoMemory), "true");
    add("minMemMb", "memory", "最小内存(MB)", "JVM -Xms", SettingType::Int, gi(&s.minMemMb), si(&s.minMemMb), "512", 128, 16384);
    add("maxMemMb", "memory", "最大内存(MB)", "JVM -Xmx", SettingType::Int, gi(&s.maxMemMb), si(&s.maxMemMb), "4096", 512, 65536);

    // ---- 窗口 ----
    add("winWidth", "window", "游戏窗口宽", "0 = 默认", SettingType::Int, gi(&s.winWidth), si(&s.winWidth), "0", 0, 7680);
    add("winHeight", "window", "游戏窗口高", "0 = 默认", SettingType::Int, gi(&s.winHeight), si(&s.winHeight), "0", 0, 4320);
    add("fullscreen", "window", "全屏启动", "游戏以全屏模式启动", SettingType::Bool, gb(&s.fullscreen), sb(&s.fullscreen), "false");
    add("launcherX", "window", "启动器 X", "记住窗口位置", SettingType::Int, gi(&s.launcherX), si(&s.launcherX), "0", -10000, 10000);
    add("launcherY", "window", "启动器 Y", "记住窗口位置", SettingType::Int, gi(&s.launcherY), si(&s.launcherY), "0", -10000, 10000);
    add("launcherW", "window", "启动器宽", "记住窗口大小", SettingType::Int, gi(&s.launcherW), si(&s.launcherW), "0", 0, 7680);
    add("launcherH", "window", "启动器高", "记住窗口大小", SettingType::Int, gi(&s.launcherH), si(&s.launcherH), "0", 0, 4320);
    add("hideAfterLaunch", "window", "启动后最小化", "启动游戏后隐藏启动器", SettingType::Bool, gb(&s.hideAfterLaunch), sb(&s.hideAfterLaunch), "false");
    add("keepLauncherOnError", "window", "崩溃时保留启动器", "游戏崩溃后不隐藏", SettingType::Bool, gb(&s.keepLauncherOnError), sb(&s.keepLauncherOnError), "true");

    // ---- 账户 ----
    add("playerName", "account", "玩家名", "离线账户用户名", SettingType::Str, gs(&s.playerName), ss(&s.playerName), "Steve");

    // ---- 网络 ----
    add("downloadSource", "network", "下载源", "0 官方 / 1 BMCLAPI", SettingType::Int, gi(&s.downloadSource), si(&s.downloadSource), "0", 0, 1, { "0", "1" });
    add("downloadThreads", "network", "下载线程", "同时下载文件数", SettingType::Int, gi(&s.downloadThreads), si(&s.downloadThreads), "32", 1, 128);
    add("chunkThreads", "network", "分片线程", "单文件分片数", SettingType::Int, gi(&s.chunkThreads), si(&s.chunkThreads), "4", 1, 16);
    add("useProxy", "network", "使用代理", "手动代理开关", SettingType::Bool, gb(&s.useProxy), sb(&s.useProxy), "false");
    add("proxyServer", "network", "代理地址", "如 127.0.0.1:7890", SettingType::Str, gs(&s.proxyServer), ss(&s.proxyServer), "");

    // ---- 外观 ----
    add("theme", "appearance", "主题颜色", "0蓝 1紫 2绿 3橙 4红 5青", SettingType::Int, gi(&s.theme), si(&s.theme), "0", 0, 5, { "0", "1", "2", "3", "4", "5" });
    add("uiScalePct", "appearance", "界面缩放", "100 / 125 / 150", SettingType::Int, gi(&s.uiScalePct), si(&s.uiScalePct), "100", 100, 150, { "100", "125", "150" });
    add("liquidGlass", "appearance", "液态玻璃(实验性)", "半透明玻璃质感", SettingType::Bool, gb(&s.liquidGlass), sb(&s.liquidGlass), "false");

    // ---- 其它 ----
    add("disclaimerAccepted", "other", "免责声明已确认", "首次启动提示", SettingType::Bool, gb(&s.disclaimerAccepted), sb(&s.disclaimerAccepted), "false");
}

// ------------------------------------------------------------------ 查询
std::vector<std::string> SettingsAPI::List(const std::string& group) const {
    std::vector<std::string> r;
    std::lock_guard<std::recursive_mutex> lk(p_->mtx);
    for (auto& kv : p_->defs)
        if (group.empty() || kv.second.group == group) r.push_back(kv.first);
    return r;
}

const SettingDef* SettingsAPI::Find(const std::string& key) const {
    std::lock_guard<std::recursive_mutex> lk(p_->mtx);
    auto it = p_->defs.find(key);
    return it == p_->defs.end() ? nullptr : &it->second;
}

bool SettingsAPI::Exists(const std::string& key) const { return Find(key) != nullptr; }

Json SettingsAPI::Describe(bool includeValues) const {
    Json root; root.type = Json::OBJ;
    std::lock_guard<std::recursive_mutex> lk(p_->mtx);
    for (auto& kv : p_->defs) {
        const SettingDef& d = kv.second;
        Json item; item.type = Json::OBJ;
        item.obj.push_back({ "key", Json() }); item.obj.back().second.type = Json::STR; item.obj.back().second.str = d.key;
        item.obj.push_back({ "group", Json() }); item.obj.back().second.type = Json::STR; item.obj.back().second.str = d.group;
        item.obj.push_back({ "label", Json() }); item.obj.back().second.type = Json::STR; item.obj.back().second.str = d.label;
        item.obj.push_back({ "desc", Json() }); item.obj.back().second.type = Json::STR; item.obj.back().second.str = d.desc;
        item.obj.push_back({ "type", Json() }); item.obj.back().second.type = Json::STR; item.obj.back().second.str =
            d.type == SettingType::Bool ? "bool" : (d.type == SettingType::Int ? "int" : "str");
        if (d.pluginOwned) { item.obj.push_back({ "plugin", Json() }); item.obj.back().second.type = Json::BOOL; item.obj.back().second.b = true; }
        if (!d.choices.empty()) {
            Json ch; ch.type = Json::ARR;
            for (auto& c : d.choices) { Json x; x.type = Json::STR; x.str = c; ch.arr.push_back(x); }
            item.obj.push_back({ "choices", ch });
        }
        if (includeValues) {
            item.obj.push_back({ "value", Json() });
            Json& v = item.obj.back().second;
            std::string raw = d.get ? d.get() : d.defValue;
            if (d.type == SettingType::Bool) { v.type = Json::BOOL; bool b; ParseBool(raw, &b); v.b = b; }
            else if (d.type == SettingType::Int) { v.type = Json::NUM; int n; ParseInt(raw, &n); v.num = n; }
            else { v.type = Json::STR; v.str = raw; }
        }
        root.obj.push_back({ d.key, item });
    }
    return root;
}

// ------------------------------------------------------------------ 访问
std::string SettingsAPI::Get(const std::string& key, const std::string& def) const {
    const SettingDef* d = Find(key);
    if (!d || !d->get) return def;
    return d->get();
}

bool SettingsAPI::Validate(const SettingDef& d, const std::string& raw, std::string* normalized) const {
    std::string v = raw;
    if (d.type == SettingType::Bool) {
        bool b; if (!ParseBool(raw, &b)) return false;
        v = BoolStr(b);
    } else if (d.type == SettingType::Int) {
        int n; if (!ParseInt(raw, &n)) return false;
        if (d.maxInt > d.minInt && (n < d.minInt || n > d.maxInt)) return false;
        v = std::to_string(n);
    }
    if (!d.choices.empty()) {
        if (std::find(d.choices.begin(), d.choices.end(), v) == d.choices.end()) return false;
    }
    if (normalized) *normalized = v;
    return true;
}

bool SettingsAPI::Set(const std::string& key, const std::string& value) {
    SettingDef* d = nullptr;
    {
        std::lock_guard<std::recursive_mutex> lk(p_->mtx);
        auto it = p_->defs.find(key);
        if (it == p_->defs.end() || !it->second.set) return false;
        d = &it->second;
    }
    std::string old = d->get ? d->get() : "";
    std::string norm;
    if (!Validate(*d, value, &norm)) return false;
    if (norm == old) return true;   // 幂等
    d->set(norm);
    p_->cacheVer.fetch_add(1, std::memory_order_relaxed);
    {
        std::lock_guard<std::recursive_mutex> lk(p_->mtx);
        auto listeners = p_->listeners;
        if (!listeners.empty()) {
            SettingChange ev{ key, old, norm };
            for (auto& kv : listeners) { try { kv.second(ev); } catch (...) {} }
        }
    }
    return true;
}

bool SettingsAPI::GetBool(const std::string& key, bool def) const {
    std::string v = Get(key, BoolStr(def)); bool b = def; ParseBool(v, &b); return b;
}
int SettingsAPI::GetInt(const std::string& key, int def) const {
    std::string v = Get(key, std::to_string(def)); int n = def; ParseInt(v, &n); return n;
}
std::string SettingsAPI::GetStr(const std::string& key, const std::string& def) const { return Get(key, def); }
bool SettingsAPI::SetBool(const std::string& key, bool v) { return Set(key, BoolStr(v)); }
bool SettingsAPI::SetInt(const std::string& key, int v) { return Set(key, std::to_string(v)); }
bool SettingsAPI::SetStr(const std::string& key, const std::string& v) { return Set(key, v); }

// ------------------------------------------------------------------ 批量
Json SettingsAPI::ExportAll() const {
    Json root; root.type = Json::OBJ;
    std::lock_guard<std::recursive_mutex> lk(p_->mtx);
    for (auto& kv : p_->defs) {
        const SettingDef& d = kv.second;
        if (!d.get) continue;
        std::string raw = d.get();
        Json v;
        if (d.type == SettingType::Bool) { v.type = Json::BOOL; bool b; ParseBool(raw, &b); v.b = b; }
        else if (d.type == SettingType::Int) { v.type = Json::NUM; int n; ParseInt(raw, &n); v.num = n; }
        else { v.type = Json::STR; v.str = raw; }
        root.obj.push_back({ kv.first, v });
    }
    // 插件段
    Json plugins; plugins.type = Json::OBJ;
    for (auto& ns : p_->pluginValues) {
        Json obj; obj.type = Json::OBJ;
        for (auto& kv : ns.second) { Json x; x.type = Json::STR; x.str = kv.second; obj.obj.push_back({ kv.first, x }); }
        plugins.obj.push_back({ ns.first, obj });
    }
    root.obj.push_back({ "plugins", plugins });
    return root;
}

int SettingsAPI::ImportAll(const Json& obj, std::vector<std::string>* failed) {
    int ok = 0;
    if (obj.type != Json::OBJ) { if (failed) failed->push_back("(root not object)"); return 0; }
    for (auto& kv : obj.obj) {
        if (kv.first == "plugins") continue;   // 插件段单独处理
        std::string raw;
        if (kv.second.type == Json::BOOL) raw = BoolStr(kv.second.b);
        else if (kv.second.type == Json::NUM) raw = std::to_string((long long)kv.second.num);
        else if (kv.second.type == Json::STR) raw = kv.second.str;
        else { if (failed) failed->push_back(kv.first); continue; }
        if (Set(kv.first, raw)) ok++; else if (failed) failed->push_back(kv.first);
    }
    // 插件段
    const Json* plugins = obj.Find("plugins");
    if (plugins && plugins->type == Json::OBJ) {
        std::lock_guard<std::recursive_mutex> lk(p_->mtx);
        for (auto& ns : plugins->obj) {
            if (ns.second.type != Json::OBJ) continue;
            for (auto& item : ns.second.obj) {
                std::string full = "plugins." + ns.first + "." + item.first;
                auto it = p_->defs.find(full);
                if (it != p_->defs.end() && it->second.set) {
                    std::string v = item.second.type == Json::STR ? item.second.str :
                                    (item.second.type == Json::NUM ? std::to_string((long long)item.second.num) :
                                     (item.second.type == Json::BOOL ? BoolStr(item.second.b) : ""));
                    it->second.set(v);
                    p_->pluginValues[ns.first][item.first] = v;
                    ok++;
                } else if (failed) failed->push_back(full);
            }
        }
    }
    Save();
    p_->cacheVer.fetch_add(1, std::memory_order_relaxed);   // 插件段直接写入，同样要失效缓存
    return ok;
}

// ------------------------------------------------------------------ 插件设置
bool SettingsAPI::RegisterPluginSetting(const std::string& ns, const SettingDef& def, const std::string& initialValue) {
    if (ns.empty() || def.key.empty()) return false;
    std::string full = "plugins." + ns + "." + def.key;
    std::lock_guard<std::recursive_mutex> lk(p_->mtx);
    if (p_->defs.count(full)) return false;   // 已存在
    std::string val = initialValue;
    if (val.empty()) val = def.defValue;

    SettingDef d = def;
    d.key = full;
    d.group = "plugins." + ns;
    d.pluginOwned = true;
    // 绑定到插件值存储
    p_->pluginValues[ns][def.key] = val;
    d.get = [this, ns, def]() -> std::string {
        std::lock_guard<std::recursive_mutex> lk2(p_->mtx);
        auto it = p_->pluginValues.find(ns);
        if (it == p_->pluginValues.end()) return "";
        auto it2 = it->second.find(def.key);
        return it2 == it->second.end() ? "" : it2->second;
    };
    d.set = [this, ns, def](const std::string& v) {
        std::lock_guard<std::recursive_mutex> lk2(p_->mtx);
        p_->pluginValues[ns][def.key] = v;
    };
    p_->defs[full] = d;
    p_->cacheVer.fetch_add(1, std::memory_order_relaxed);
    return true;
}

bool SettingsAPI::UnregisterPluginSetting(const std::string& key) {
    std::lock_guard<std::recursive_mutex> lk(p_->mtx);
    auto it = p_->defs.find(key);
    if (it == p_->defs.end() || !it->second.pluginOwned) return false;
    // 从 pluginValues 移除
    const std::string& full = key;
    size_t p1 = full.find("plugins.");
    if (p1 == 0) {
        size_t p2 = full.find('.', 8), p3 = full.find('.', p2 + 1);
        if (p2 != std::string::npos && p3 != std::string::npos) {
            std::string ns = full.substr(8, p2 - 8), k = full.substr(p3 + 1);
            auto nit = p_->pluginValues.find(ns);
            if (nit != p_->pluginValues.end()) nit->second.erase(k);
        }
    }
    p_->defs.erase(it);
    p_->cacheVer.fetch_add(1, std::memory_order_relaxed);
    return true;
}

std::vector<std::string> SettingsAPI::PluginNamespaces() const {
    std::vector<std::string> r;
    std::lock_guard<std::recursive_mutex> lk(p_->mtx);
    for (auto& kv : p_->pluginValues) r.push_back(kv.first);
    return r;
}

// ------------------------------------------------------------------ 订阅
int SettingsAPI::OnChange(const std::function<void(const SettingChange&)>& cb) {
    std::lock_guard<std::recursive_mutex> lk(p_->mtx);
    int id = p_->nextListenerId++;
    p_->listeners[id] = cb;
    return id;
}
void SettingsAPI::OffChange(int id) {
    std::lock_guard<std::recursive_mutex> lk(p_->mtx);
    p_->listeners.erase(id);
}

// ------------------------------------------------------------------ 持久化
void SettingsAPI::Save() {
    // 先把内置字段写回 settings.json（Settings::Save 负责），
    // 再把插件段合并进去。两步都保留对方数据。
    Settings::I().Save();
    auto path = RoamingDir() / L"LightCraft" / L"settings.json";
    std::string txt;
    if (!ReadText(path, txt)) txt = "{}";
    std::string err;
    Json j = Json::Parse(txt, &err);
    if (j.type != Json::OBJ) { Json n; n.type = Json::OBJ; j = n; }
    // 移除旧 plugins 段
    Json* old = j.Find("plugins");
    if (old) {
        for (auto it = j.obj.begin(); it != j.obj.end(); ++it)
            if (it->first == "plugins") { j.obj.erase(it); break; }
    }
    Json plugins; plugins.type = Json::OBJ;
    {
        std::lock_guard<std::recursive_mutex> lk(p_->mtx);
        for (auto& ns : p_->pluginValues) {
            Json obj; obj.type = Json::OBJ;
            for (auto& kv : ns.second) { Json x; x.type = Json::STR; x.str = kv.second; obj.obj.push_back({ kv.first, x }); }
            plugins.obj.push_back({ ns.first, obj });
        }
    }
    j.obj.push_back({ "plugins", plugins });
    WriteText(path, Json::Stringify(j));
}

void SettingsAPI::Reload() {
    // 重新加载 Settings 与插件段
    Settings::I().Load();
    auto path = RoamingDir() / L"LightCraft" / L"settings.json";
    std::string txt;
    if (!ReadText(path, txt)) return;
    std::string err;
    Json j = Json::Parse(txt, &err);
    if (j.type != Json::OBJ) return;
    const Json* plugins = j.Find("plugins");
    if (!plugins || plugins->type != Json::OBJ) return;
    std::lock_guard<std::recursive_mutex> lk(p_->mtx);
    p_->pluginValues.clear();
    for (auto& ns : plugins->obj) {
        if (ns.second.type != Json::OBJ) continue;
        for (auto& kv : ns.second.obj) {
            if (kv.second.type != Json::STR) continue;
            p_->pluginValues[ns.first][kv.first] = kv.second.str;
        }
    }
}

// ------------------------------------------------------------------ 本地 HTTP 服务
bool SettingsAPI::StartLocalServer(int port) {
    if (p_->serverRunning.exchange(true)) return true;
    p_->serverPort = port;
    // 写端点文件供外部发现
    {
        Json e; e.type = Json::OBJ;
        e.obj.push_back({ "url", Json() }); e.obj.back().second.type = Json::STR;
        e.obj.back().second.str = "http://127.0.0.1:" + std::to_string(port);
        e.obj.push_back({ "port", Json() }); e.obj.back().second.type = Json::NUM; e.obj.back().second.num = port;
        WriteText(EndpointFile(), Json::Stringify(e));
    }
    p_->serverThread = std::thread([this, port]() {
        // 用 Winsock 起一个极简 HTTP 服务：只服务 127.0.0.1
        // 避免依赖 winhttp（那是客户端库），这里只需要服务端 socket。
        WSADATA wsa; WSAStartup(MAKEWORD(2, 2), &wsa);
        SOCKET srv = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (srv == INVALID_SOCKET) { p_->serverRunning = false; return; }
        sockaddr_in addr; memset(&addr, 0, sizeof(addr));
        addr.sin_family = AF_INET; addr.sin_port = htons((u_short)port);
        addr.sin_addr.S_un.S_addr = inet_addr("127.0.0.1");
        if (bind(srv, (sockaddr*)&addr, sizeof(addr)) == SOCKET_ERROR ||
            listen(srv, 8) == SOCKET_ERROR) {
            closesocket(srv); WSACleanup(); p_->serverRunning = false; return;
        }
        u_long nonblock = 1; ioctlsocket(srv, FIONBIO, &nonblock);
        // /list 与 /export 要序列化几十项元数据 + 当前值，缓存到设置真正变化为止。
        std::string listCache, exportCache;
        unsigned long long listVer = 0, exportVer = 0;
        while (p_->serverRunning.load() && !AppQuitting()) {
            fd_set rd; FD_ZERO(&rd); FD_SET(srv, &rd);
            timeval tv = { 0, 200000 };
            int r = select(0, &rd, nullptr, nullptr, &tv);
            if (r <= 0 || !FD_ISSET(srv, &rd)) continue;
            SOCKET c = accept(srv, nullptr, nullptr);
            if (c == INVALID_SOCKET) continue;
            // 慢客户端 / 只连不发的探测不能卡住整个 API：接收超时 250ms 即放弃。
            DWORD recvMs = 250;
            setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, (const char*)&recvMs, sizeof(recvMs));
            // 循环读满整个请求：POST 的 body 可能和 header 分多个 TCP 包到达，
            // 单次 recv 只读到 header 会导致 JSON 解析为空、偶发返回空响应。
            std::string req;
            char buf[8192];
            size_t needBody = 0;
            for (int attempt = 0; attempt < 24; attempt++) {
                int n = recv(c, buf, sizeof(buf), 0);
                if (n > 0) {
                    req.append(buf, (size_t)n);
                    if (needBody == 0) {
                        // 大小写不敏感：有的客户端写 Content-Length，有的写 content-length
                        std::string lower = ToLower(req);
                        size_t hpos = lower.find("\r\ncontent-length:");
                        if (hpos != std::string::npos) {
                            size_t e = req.find("\r\n", hpos + 2);
                            std::string line = req.substr(hpos + 2, e == std::string::npos ? std::string::npos : e - (hpos + 2));
                            int cl = atoi(line.substr(line.find(':') + 1).c_str());
                            if (cl > 0) needBody = (size_t)cl;
                        }
                    }
                    size_t hEnd = req.find("\r\n\r\n");
                    if (hEnd != std::string::npos && req.size() >= hEnd + 4 + needBody) break;
                } else break;   // 对端关闭或超时：按已收到的内容处理，不再空转
            }
            if (!req.empty()) {
                std::string method = "GET", path = "/";
                {
                    std::istringstream is(req); is >> method >> path;
                }
                std::string body;
                int code = 200;
                if (method == "GET" && path.rfind("/api/settings/get?key=", 0) == 0) {
                    std::string key = UrlDecode(path.substr(strlen("/api/settings/get?key=")));
                    std::string v = Get(key);
                    Json res; res.type = Json::OBJ;
                    res.obj.push_back({ "key", Json() }); res.obj.back().second.type = Json::STR; res.obj.back().second.str = key;
                    res.obj.push_back({ "value", Json() }); res.obj.back().second.type = Json::STR; res.obj.back().second.str = v;
                    body = Json::Stringify(res);
                } else if (method == "GET" && path == "/api/settings/list") {
                    unsigned long long v = p_->cacheVer.load(std::memory_order_relaxed);
                    if (v != listVer || listCache.empty()) {
                        listCache = Json::Stringify(Describe(true)); listVer = v;
                    }
                    body = listCache;
                } else if (method == "GET" && path == "/api/settings/export") {
                    unsigned long long v = p_->cacheVer.load(std::memory_order_relaxed);
                    if (v != exportVer || exportCache.empty()) {
                        exportCache = Json::Stringify(ExportAll()); exportVer = v;
                    }
                    body = exportCache;
                } else if (method == "GET" && path == "/api/settings/health") {
                    body = "{\"ok\":true}";
                } else if (method == "POST" && (path == "/api/settings/set" || path == "/api/settings/import")) {
                    // 简单读取 Content-Length 后的 body
                    size_t pos = req.find("\r\n\r\n");
                    std::string payload = pos == std::string::npos ? "" : req.substr(pos + 4);
                    if (path == "/api/settings/import") {
                        std::string err; Json j = Json::Parse(payload, &err);
                        int ok = ImportAll(j);
                        body = "{\"applied\":" + std::to_string(ok) + "}";
                    } else {
                        std::string err; Json j = Json::Parse(payload, &err);
                        std::string key = j.S("key"), value = j.S("value");
                        bool ok = Set(key, value);
                        body = std::string("{\"ok\":") + (ok ? "true" : "false") + "}";
                        if (!ok) code = 400;
                    }
                } else {
                    code = 404;
                    body = "{\"error\":\"not found\"}";
                }
                std::string hdr = "HTTP/1.1 " + std::to_string(code) + " " + (code == 200 ? "OK" : (code == 400 ? "Bad Request" : "Not Found")) +
                    "\r\nContent-Type: application/json; charset=utf-8\r\nAccess-Control-Allow-Origin: *\r\n"
                    "Cache-Control: no-store\r\nContent-Length: " +
                    std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n";
                // 大 JSON 可能只发出一部分，必须循环 send 到写完
                auto sendAll = [&](const std::string& s) {
                    size_t off = 0;
                    while (off < s.size()) {
                        int n = send(c, s.data() + off, (int)(s.size() - off), 0);
                        if (n <= 0) break;
                        off += (size_t)n;
                    }
                };
                sendAll(hdr);
                sendAll(body);
            }
            closesocket(c);
        }
        closesocket(srv);
        WSACleanup();
        p_->serverRunning = false;
    });
    p_->serverThread.detach();
    return true;
}

void SettingsAPI::StopLocalServer() {
    p_->serverRunning = false;
    RemovePath(EndpointFile());
}
bool SettingsAPI::IsLocalServerRunning() const { return p_->serverRunning.load(); }

// ------------------------------------------------------------------ IPC 文件桥
void SettingsAPI::PollIpc() {
    // 先看文件时间戳/大小，没变化就不读全文：定时器 500ms 一次，避免反复磁盘 IO。
    fs::path in = IpcIn();
    WIN32_FILE_ATTRIBUTE_DATA ad;
    if (!GetFileAttributesExW(in.c_str(), GetFileExInfoStandard, &ad)) {
        p_->lastIpcStamp.clear();
        return;
    }
    std::string stamp = std::to_string(ad.nFileSizeLow) + ":" +
        std::to_string(ad.ftLastWriteTime.dwLowDateTime) + ":" +
        std::to_string(ad.ftLastWriteTime.dwHighDateTime);
    if (stamp == p_->lastIpcStamp) return;
    std::string txt;
    if (!ReadText(in, txt)) return;
    p_->lastIpcStamp = stamp;

    Json res; res.type = Json::OBJ;
    std::string err;
    Json req = Json::Parse(txt, &err);
    if (req.type != Json::OBJ) {
        res.obj.push_back({ "ok", Json() }); res.obj.back().second.type = Json::BOOL; res.obj.back().second.b = false;
        res.obj.push_back({ "error", Json() }); res.obj.back().second.type = Json::STR; res.obj.back().second.str = "IPC JSON 解析失败: " + err;
    } else {
        std::string cmd = req.S("cmd");
        if (cmd == "set") {
            bool ok = Set(req.S("key"), req.S("value"));
            res.obj.push_back({ "ok", Json() }); res.obj.back().second.type = Json::BOOL; res.obj.back().second.b = ok;
        } else if (cmd == "get") {
            std::string v = Get(req.S("key"));
            res.obj.push_back({ "ok", Json() }); res.obj.back().second.type = Json::BOOL; res.obj.back().second.b = true;
            res.obj.push_back({ "value", Json() }); res.obj.back().second.type = Json::STR; res.obj.back().second.str = v;
        } else if (cmd == "list") {
            res.obj.push_back({ "ok", Json() }); res.obj.back().second.type = Json::BOOL; res.obj.back().second.b = true;
            res.obj.push_back({ "settings", Describe(true) });
        } else if (cmd == "import") {
            int n = ImportAll(req.Get("settings"));
            res.obj.push_back({ "ok", Json() }); res.obj.back().second.type = Json::BOOL; res.obj.back().second.b = true;
            res.obj.push_back({ "applied", Json() }); res.obj.back().second.type = Json::NUM; res.obj.back().second.num = n;
        } else {
            res.obj.push_back({ "ok", Json() }); res.obj.back().second.type = Json::BOOL; res.obj.back().second.b = false;
            res.obj.push_back({ "error", Json() }); res.obj.back().second.type = Json::STR; res.obj.back().second.str = "未知 cmd: " + cmd;
        }
    }
    // 先写临时文件再原子替换，外部脚本永远不会读到半截 JSON
    fs::path out = IpcOut();
    fs::path tmp = out.wstring() + L".tmp";
    std::string payload = Json::Stringify(res);
    WriteText(tmp, payload);
    if (!MoveFileExW(tmp.c_str(), out.c_str(), MOVEFILE_REPLACE_EXISTING))
        WriteText(out, payload);   // 极端情况下的兜底
    RemovePath(in);   // 消费掉，外部需重新写入
}

// ------------------------------------------------------------------ 命令行
static void CliResult(const std::string& text) {
    // GUI 子系统没有控制台，printf 看不见。写到配置目录固定文件供脚本读取。
    fs::path out = RoamingDir() / L"LightCraft" / L"settings_cli_result.txt";
    WriteText(out, text);
    // 同时输出到调试器（有 Console 附加时也能看到）
    OutputDebugStringA(("LightCraft CLI: " + text + "\n").c_str());
}

bool SettingsAPI::HandleCommandLine(int argc, char** argv) {
    if (argc < 2) return false;
    std::string cmd = argv[1];
    if (cmd != "--get" && cmd != "--set" && cmd != "--list-settings" && cmd != "--export-settings" && cmd != "--import-settings")
        return false;
    SettingsAPI& api = I();
    api.InitBuiltins();
    if (cmd == "--list-settings") {
        CliResult(Json::Stringify(api.Describe(true), true));
        return true;
    }
    if (cmd == "--export-settings") {
        std::string path = argc >= 3 ? argv[2] : "settings_export.json";
        WriteText(fs::path(U8ToW(path)), Json::Stringify(api.ExportAll(), true));
        CliResult("exported to " + path);
        return true;
    }
    if (cmd == "--import-settings") {
        if (argc < 3) { CliResult("usage: --import-settings <file>"); return true; }
        std::string txt;
        if (!ReadText(fs::path(U8ToW(argv[2])), txt)) { CliResult("read failed: " + std::string(argv[2])); return true; }
        std::string err; Json j = Json::Parse(txt, &err);
        std::vector<std::string> failed;
        int n = api.ImportAll(j, &failed);
        CliResult("applied " + std::to_string(n) + ", failed " + std::to_string(failed.size()));
        return true;
    }
    if (cmd == "--get") {
        if (argc < 3) { CliResult("usage: --get <key>"); return true; }
        CliResult(api.Get(argv[2]));
        return true;
    }
    if (cmd == "--set") {
        if (argc < 4) { CliResult("usage: --set <key> <value>"); return true; }
        bool ok = api.Set(argv[2], argv[3]);
        if (ok) api.Save();
        CliResult(ok ? "ok" : "failed (key not found or invalid value)");
        return true;
    }
    return false;
}
