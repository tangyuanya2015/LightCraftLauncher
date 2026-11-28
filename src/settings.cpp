#include "settings.h"
#include "json.h"

static std::string JStr(const std::string& s) {
    std::string r = "\"";
    for (unsigned char c : s) {
        switch (c) {
        case '"': r += "\\\""; break;
        case '\\': r += "\\\\"; break;
        case '\n': r += "\\n"; break;
        case '\r': r += "\\r"; break;
        case '\t': r += "\\t"; break;
        default:
            if (c < 0x20) r += Format("\\u%04x", (unsigned)c);
            else r += (char)c;
        }
    }
    r += "\"";
    return r;
}

Settings& Settings::I() {
    static Settings s;
    static std::once_flag once;
    std::call_once(once, [] { s.Load(); });
    return s;
}

fs::path Settings::Path() const {
    return RoamingDir() / L"LightCraft" / L"settings.json";
}

fs::path Settings::GameDirPath() const {
    if (gameDir.empty()) return GameDirDefault();
    return fs::path(U8ToW(gameDir));
}

void Settings::Load() {
    gameDir = GameDirDefault().u8string();
    uint64_t total = TotalPhysicalMemoryMB();
    maxMemMb = (int)((std::max)((uint64_t)2048, (std::min)((uint64_t)8192, total / 2)));

    std::string txt;
    if (!ReadText(Path(), txt)) return;
    std::string err;
    Json j = Json::Parse(txt, &err);
    if (j.type != Json::OBJ) return;

    gameDir = j.S("gameDir", gameDir);
    javaPath = j.S("javaPath", javaPath);
    detectedJava = j.S("detectedJava", detectedJava);
    autoJava = j.B("autoJava", true);
    autoDownloadJava = j.B("autoDownloadJava", true);
    autoMemory = j.B("autoMemory", true);
    minMemMb = (int)j.I("minMemMb", minMemMb);
    maxMemMb = (int)j.I("maxMemMb", maxMemMb);
    winWidth = (int)j.I("winWidth", 0);
    winHeight = (int)j.I("winHeight", 0);
    fullscreen = j.B("fullscreen", false);
    launcherX = (int)j.I("launcherX", 0);
    launcherY = (int)j.I("launcherY", 0);
    launcherW = (int)j.I("launcherW", 0);
    launcherH = (int)j.I("launcherH", 0);
    playerName = j.S("playerName", "Steve");
    downloadSource = (int)j.I("downloadSource", 0);
    downloadThreads = (int)j.I("downloadThreads", 32);
    chunkThreads = (int)j.I("chunkThreads", 4);
    theme = (int)j.I("theme", 0);
    uiScalePct = (int)j.I("uiScalePct", 100);
    liquidGlass = j.B("liquidGlass", false);
    useProxy = j.B("useProxy", false);
    proxyServer = j.S("proxyServer", "");
    hideAfterLaunch = j.B("hideAfterLaunch", false);
    keepLauncherOnError = j.B("keepLauncherOnError", true);
    jvmExtraArgs = j.S("jvmExtraArgs", jvmExtraArgs);
    versionIsolation = j.B("versionIsolation", false);
    lastVersion = j.S("lastVersion", lastVersion);
    disclaimerAccepted = j.B("disclaimerAccepted", false);
    if (downloadThreads < 1) downloadThreads = 4;
    if (downloadThreads > 128) downloadThreads = 128;
    if (chunkThreads < 1) chunkThreads = 1;
    if (chunkThreads > 16) chunkThreads = 16;
    if (uiScalePct != 125 && uiScalePct != 150) uiScalePct = 100;
}

void Settings::Save() {
    std::string s = "{\n";
    s += "  \"gameDir\": " + JStr(gameDir) + ",\n";
    s += "  \"javaPath\": " + JStr(javaPath) + ",\n";
    s += "  \"detectedJava\": " + JStr(detectedJava) + ",\n";
    s += "  \"autoJava\": " + std::string(autoJava ? "true" : "false") + ",\n";
    s += "  \"autoDownloadJava\": " + std::string(autoDownloadJava ? "true" : "false") + ",\n";
    s += "  \"autoMemory\": " + std::string(autoMemory ? "true" : "false") + ",\n";
    s += "  \"minMemMb\": " + std::to_string(minMemMb) + ",\n";
    s += "  \"maxMemMb\": " + std::to_string(maxMemMb) + ",\n";
    s += "  \"winWidth\": " + std::to_string(winWidth) + ",\n";
    s += "  \"winHeight\": " + std::to_string(winHeight) + ",\n";
    s += "  \"fullscreen\": " + std::string(fullscreen ? "true" : "false") + ",\n";
    s += "  \"launcherX\": " + std::to_string(launcherX) + ",\n";
    s += "  \"launcherY\": " + std::to_string(launcherY) + ",\n";
    s += "  \"launcherW\": " + std::to_string(launcherW) + ",\n";
    s += "  \"launcherH\": " + std::to_string(launcherH) + ",\n";
    s += "  \"playerName\": " + JStr(playerName) + ",\n";
    s += "  \"downloadSource\": " + std::to_string(downloadSource) + ",\n";
    s += "  \"downloadThreads\": " + std::to_string(downloadThreads) + ",\n";
    s += "  \"chunkThreads\": " + std::to_string(chunkThreads) + ",\n";
    s += "  \"theme\": " + std::to_string(theme) + ",\n";
    s += "  \"uiScalePct\": " + std::to_string(uiScalePct) + ",\n";
    s += "  \"liquidGlass\": " + std::string(liquidGlass ? "true" : "false") + ",\n";
    s += "  \"useProxy\": " + std::string(useProxy ? "true" : "false") + ",\n";
    s += "  \"proxyServer\": " + JStr(proxyServer) + ",\n";
    s += "  \"hideAfterLaunch\": " + std::string(hideAfterLaunch ? "true" : "false") + ",\n";
    s += "  \"keepLauncherOnError\": " + std::string(keepLauncherOnError ? "true" : "false") + ",\n";
    s += "  \"jvmExtraArgs\": " + JStr(jvmExtraArgs) + ",\n";
    s += "  \"versionIsolation\": " + std::string(versionIsolation ? "true" : "false") + ",\n";
    s += "  \"lastVersion\": " + JStr(lastVersion) + ",\n";
    s += "  \"disclaimerAccepted\": " + std::string(disclaimerAccepted ? "true" : "false") + "\n";
    s += "}\n";
    WriteText(Path(), s);
}

std::string Settings::EffectiveJava() const {
    if (!autoJava && !javaPath.empty() && FileExists(fs::path(U8ToW(javaPath)))) return javaPath;
    if (!detectedJava.empty()) return detectedJava;   // 后台探测结果，O(1)
    return FindBestJavaPath();                        // 兜底：只查缓存，不会触发全盘扫描
}
