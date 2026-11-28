#pragma once
#include "common.h"

struct Settings {
    // 游戏
    std::string gameDir;          // 默认 %APPDATA%/.minecraft
    std::string javaPath;         // 为空则自动搜索
    std::string detectedJava;     // 后台探测到的 Java（缓存，避免 UI 线程反复扫描磁盘）
    bool autoJava = true;
    bool autoDownloadJava = true; // 缺失 Java 时自动从 Adoptium 下载
    // 内存
    bool autoMemory = true;
    int minMemMb = 512;
    int maxMemMb = 4096;
    // 窗口
    int winWidth = 0, winHeight = 0;   // 0 = 默认 854x480
    bool fullscreen = false;
    // 启动器主窗口的位置与大小（记住上次关闭时的样子；0 表示用默认居中）
    int launcherX = 0, launcherY = 0, launcherW = 0, launcherH = 0;
    // 账户（离线）
    std::string playerName = "Steve";
    // 网络
    int downloadSource = 0;       // 0 = 官方源 1 = BMCLAPI 镜像
    int downloadThreads = 32;     // 同时下载的文件数
    int chunkThreads = 4;         // 单个大文件切几段并行下载（1 = 不分片）
    // 外观
    int theme = 0;                // 0 蓝 1 紫 2 绿 3 橙 4 红 5 青
    int uiScalePct = 100;         // 界面缩放：100 / 125 / 150
    bool liquidGlass = false;     // 实验性：液态玻璃界面（半透明卡片 + 渐变高光边缘）
    // 其它
    bool hideAfterLaunch = false;
    bool keepLauncherOnError = true;
    // 网络：手动代理（留空则跟随系统代理）
    bool useProxy = false;
    std::string proxyServer;      // 例如 127.0.0.1:7890
    // 版本隔离：新安装的版本默认使用独立存档 / Mod 目录
    bool versionIsolation = false;
    std::string jvmExtraArgs;
    std::string lastVersion;
    // 首次启动强制显示的免责声明：已确认过就不再弹出
    bool disclaimerAccepted = false;

    static Settings& I();
    void Load();
    void Save();
    fs::path Path() const;
    fs::path GameDirPath() const;
    std::string EffectiveJava() const;
};

// 自动搜索到的最佳 javaw.exe（实现见 minecraft.cpp）
std::string FindBestJavaPath();
