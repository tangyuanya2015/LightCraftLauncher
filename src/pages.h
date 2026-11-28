#pragma once
#include <chrono>
#include "ui.h"
#include "minecraft.h"
#include "modrinth.h"
#include "isolation.h"
#include "terracotta.h"

// 由 main.cpp 提供
void RequestRepaint();
HWND MainHwnd();
// 在 UI 线程执行闭包（工作线程回调 UI 的唯一安全方式）
void PostUi(std::function<void()> fn);
// 弹提示条
void PostToast(const std::wstring& msg);
void Navigate(const std::wstring& pageName);
void NavigatePage(int index);
void StartInstallTask(const std::string& name, std::function<void(TaskCenter::Task::Ptr)> fn);
// 界面缩放变化后由设置页调用（实现见 main.cpp）
void ApplyUiScale();

struct LaunchTarget {
    std::string display;     // 下拉显示
    std::string versionDir;  // versions 下的目录
    fs::path gameDir;        // 实际游戏目录（整合包为实例目录，隔离后为版本目录）
    fs::path versionRoot;    // versions/libraries/assets 所在目录
    std::string kind;        // 原版/Forge/Fabric/整合包...
    bool isInstance = false;
    bool isolated = false;   // 是否启用了版本隔离
    bool forced = false;     // 是否为版本级强制设置（非跟随全局）
    std::string instanceName;
};

std::vector<LaunchTarget> CollectLaunchTargets();

struct HomePage : Page {
    std::vector<LaunchTarget> targets;
    // 只作为"当前选中项"的数据容器：PCL 的版本选择在左侧栏，这里不再绘制下拉
    std::shared_ptr<ComboBox> targetCombo;
    std::shared_ptr<TextBox> nameBox;
    std::shared_ptr<Button> launchBtn, refreshBtn, openDirBtn, openModsBtn, delBtn, isoBtn;
    std::shared_ptr<Button> qaVanilla, qaModpack, qaMods, qaIso;   // 快捷操作（第一排）
    std::shared_ptr<Button> qaShader, qaRp, qaSaves, qaLog;        // 快捷操作（第二排）
    std::shared_ptr<Label> infoLabel, statusLabel;
    int selected = 0;
    bool launching = false;

    void Refresh();
    void SelectTarget(int i);      // 左侧栏点选版本时调用（同步隔离按钮与设置）
    void Build();
    void Layout(const Rect& a) override;
    void OnShow() override;
    void Draw(Gdiplus::Graphics& g, const Rect& a, const Theme& t) override;
    void Click(int mx, int my) override;
    void DoubleClick(int mx, int my) override;
    bool Wheel(int delta, int mx, int my) override;
};

// ============================================================ 更多：存档 / 截图 / 日志 / 关于
struct SaveEntry {
    std::wstring name;       // 世界名
    std::wstring where;      // 来自哪个目录（公共目录 / 版本名）
    fs::path path;
    uint64_t bytes = 0;
    std::wstring time;
};

struct SavesPage : Page {
    std::vector<SaveEntry> items;
    int sel = -1;
    std::shared_ptr<Button> refreshBtn, openBtn, backupBtn, delBtn;
    void Refresh();
    void Build();
    void Layout(const Rect& a) override;
    void OnShow() override;
    void Draw(Gdiplus::Graphics& g, const Rect& a, const Theme& t) override;
    void Click(int mx, int my) override;
    bool Wheel(int delta, int mx, int my) override;
};

struct ShotEntry {
    fs::path path;
    std::wstring name, where, time;
};

struct ShotsPage : Page {
    std::vector<ShotEntry> items;
    int sel = -1;
    std::shared_ptr<Button> refreshBtn, openBtn, folderBtn, delBtn;
    void Refresh();
    void Build();
    void Layout(const Rect& a) override;
    void OnShow() override;
    void Draw(Gdiplus::Graphics& g, const Rect& a, const Theme& t) override;
    void Click(int mx, int my) override;
    bool Wheel(int delta, int mx, int my) override;
};

struct LogEntry {
    fs::path path;
    std::wstring name, where, time;
    uint64_t bytes = 0;
};

struct LogPage : Page {
    std::vector<LogEntry> items;
    std::vector<std::wstring> lines;   // 当前文件的文本行
    int sel = -1;
    int lscroll = 0;                   // 左侧文件列表的滚动位置（与正文 scroll 分开）
    bool loading = false;
    std::shared_ptr<Button> refreshBtn, folderBtn, tailBtn;
    void Refresh();
    void Load();
    void Build();
    void Layout(const Rect& a) override;
    void OnShow() override;
    void Draw(Gdiplus::Graphics& g, const Rect& a, const Theme& t) override;
    void Click(int mx, int my) override;
    bool Wheel(int delta, int mx, int my) override;
};

struct AboutPage : Page {
    std::shared_ptr<Button> cfgBtn, dirBtn, logBtn, updateBtn;
    void Build();
    void Layout(const Rect& a) override;
    void OnShow() override;
    void Draw(Gdiplus::Graphics& g, const Rect& a, const Theme& t) override;
    void Click(int mx, int my) override;
};

// ============================================================ 更多：Java 管理
// 列出本机已装 Java + 游戏目录 runtime 里自动下载的运行时，可一键下载缺失版本 / 删除。
struct JavaManagePage : Page {
    std::vector<JavaInfo> javas;      // 本机 + runtime 里的所有 Java（含 major 版本）
    std::vector<bool> isRuntime;      // 对应 javas[i] 是否为 runtime 自动下载的（可删除）
    int sel = -1;
    bool busy = false;
    std::shared_ptr<Button> refreshBtn, dl8Btn, dl17Btn, dl21Btn, delBtn, openBtn;
    std::shared_ptr<Label> statusLabel;
    void Refresh();
    void Build();
    void Layout(const Rect& a) override;
    void OnShow() override;
    void Draw(Gdiplus::Graphics& g, const Rect& a, const Theme& t) override;
    void Click(int mx, int my) override;
    bool Wheel(int delta, int mx, int my) override;
};

// ============================================================ 更多：服务器列表
// 读 servers.dat（gzip+NBT），可增删服务器、选中后直接「启动并连接」。
struct ServersPage : Page {
    std::vector<ServerEntry> items;
    int sel = -1;
    std::shared_ptr<TextBox> nameBox, addrBox;
    std::shared_ptr<Button> addBtn, delBtn, connectBtn, refreshBtn;
    std::shared_ptr<ComboBox> targetCombo;
    std::vector<LaunchTarget> targets;
    std::shared_ptr<Label> statusLabel;
    void Refresh();
    void Build();
    void Layout(const Rect& a) override;
    void OnShow() override;
    void Draw(Gdiplus::Graphics& g, const Rect& a, const Theme& t) override;
    void Click(int mx, int my) override;
    bool Wheel(int delta, int mx, int my) override;
};

struct VanillaPage : Page {
    std::vector<MCVersionEntry> all;
    std::vector<int> filtered;      // all 的下标
    std::shared_ptr<TabBar> tabs;
    std::shared_ptr<Button> refreshBtn, installBtn;
    std::shared_ptr<Label> statusLabel;
    int sel = -1;
    bool loading = false;
    std::string loadErr;
    std::set<std::string> installed;
    int viewTop = 0, viewH = 0;
    void RefreshAsync();
    void ApplyFilter();
    void Layout(const Rect& a) override;
    void OnShow() override;
    void Draw(Gdiplus::Graphics& g, const Rect& a, const Theme& t) override;
    void Click(int mx, int my) override;
    bool Wheel(int delta, int mx, int my) override;
};

struct LoaderPage : Page {
    std::shared_ptr<ComboBox> kindCombo, mcCombo, verCombo;
    std::shared_ptr<Button> refreshBtn, installBtn;
    std::shared_ptr<Label> statusLabel;
    std::vector<MCVersionEntry> mcs;
    std::vector<std::string> loaderVersions;
    bool busy = false;
    void RefreshMc();
    void RefreshLoaders();
    void Build();
    void Layout(const Rect& a) override;
    void OnShow() override;
    void Draw(Gdiplus::Graphics& g, const Rect& a, const Theme& t) override;
    void Click(int mx, int my) override;
};

// Mod / 光影 / 材质包浏览
struct BrowsePage : Page {
    MRKind kind;
    std::shared_ptr<TextBox> searchBox;
    std::shared_ptr<Button> searchBtn;
    std::shared_ptr<ComboBox> loaderCombo, verCombo, targetCombo;
    std::shared_ptr<Button> installBtn, openDirBtn;
    std::shared_ptr<Label> statusLabel;
    std::vector<MRProject> results;
    std::vector<MRVersionInfo> versions;
    std::vector<LaunchTarget> targets;      // 安装目标（含"公共目录"）
    int sel = -1, verIndex = 0;
    bool searching = false, loadingVersions = false;
    std::string err;
    int lastScroll = 0;
    int totalHits = 0;              // 服务端命中总数（用于分页：显示"已加载 X / 共 N"）
    std::string queryStr;
    void Search(bool reset = true);
    void FetchPage(bool reset);     // 实际抓取：reset=true 重新搜索，false 往后翻一页
    bool CanLoadMore() const;
    void LoadMore() { if (CanLoadMore()) FetchPage(false); }
    void LoadVersions();
    void RefreshTargets();
    fs::path InstallDir() const;            // 当前目标下的 mods / shaderpacks / resourcepacks
    void Build();
    void Layout(const Rect& a) override;
    void OnShow() override;
    void Draw(Gdiplus::Graphics& g, const Rect& a, const Theme& t) override;
    void Click(int mx, int my) override;
    bool Wheel(int delta, int mx, int my) override;
};

struct ModpackPage : Page {
    std::shared_ptr<TextBox> searchBox;
    std::shared_ptr<Button> searchBtn;
    std::shared_ptr<ComboBox> verCombo;
    std::shared_ptr<Button> installBtn, openDirBtn, delBtn, launchBtn;
    std::shared_ptr<Label> statusLabel;
    std::vector<MRProject> results;
    std::vector<MRInstance> instances;
    std::vector<MRVersionInfo> versions;
    int sel = -1, instSel = -1, verIndex = 0;
    bool searching = false, loadingVersions = false;
    int mode = 0;                 // 0 在线搜索 1 已安装
    std::string err;
    int totalHits = 0;            // 服务端命中总数（分页用）
    std::string queryStr;
    void Search();
    void FetchPage(bool reset);   // 实际抓取：reset=true 重新搜索，false 往后翻一页
    bool CanLoadMore() const;
    void LoadMore() { if (CanLoadMore()) FetchPage(false); }
    void LoadVersions();
    void RefreshInstances();
    void Build();
    void Layout(const Rect& a) override;
    void OnShow() override;
    void Draw(Gdiplus::Graphics& g, const Rect& a, const Theme& t) override;
    void Click(int mx, int my) override;
    bool Wheel(int delta, int mx, int my) override;
};

// ============================================================ 版本隔离
struct IsolateItem {
    std::string name;        // 显示名
    std::string versionDir;  // versions 下的目录
    std::string kind;        // 原版 / 模组 / 整合包
    std::string instanceDir; // 整合包专用：instances 下的目录名
    bool isInstance = false;
    bool isolated = false;   // 实际是否隔离
    bool forced = false;     // 版本级强制（非跟随全局）
};

struct IsolatePage : Page {
    std::vector<IsolateItem> items;
    int sel = -1;
    IsolateStat stat;
    bool statBusy = false;
    std::shared_ptr<CheckBox> globalBox;
    std::shared_ptr<Button> onBtn, offBtn, inheritBtn;
    std::shared_ptr<Button> moveInBtn, copyInBtn, moveOutBtn, copyOutBtn;
    std::shared_ptr<Button> openIsoBtn, openCommonBtn, refreshBtn;
    std::shared_ptr<Label> statusLabel;
    void Refresh();
    void LoadStat();
    void DoMigrate(bool toIsolate, bool move);
    void Build();
    void Layout(const Rect& a) override;
    void OnShow() override;
    void Draw(Gdiplus::Graphics& g, const Rect& a, const Theme& t) override;
    void Click(int mx, int my) override;
    bool Wheel(int delta, int mx, int my) override;
};

// ============================================================ 联机（Terracotta 陶瓦联机）
// 通过陶瓦 HTTP API 开房/加入房间；二进制由用户放置于 tools/Terracotta/terracotta.exe。
struct MultiplayerPage : Page {
    std::string playerName;
    std::string roomCode;
    std::string statusStr;
    std::string installedVer;
    Terracotta::Status status;
    bool busy = false, downloading = false;

    std::shared_ptr<TextBox> nameBox, roomBox;
    std::shared_ptr<Button> startBtn, hostBtn, joinBtn, backBtn, copyBtn, dlBtn, openBtn;
    std::shared_ptr<Label> statusLabel, roomLabel;

    // 操作反馈：显示数秒后自动消失，避免被状态轮询文字反复覆盖
    std::wstring hint;
    std::chrono::steady_clock::time_point hintUntil;
    void ShowHint(const std::wstring& msg, int seconds = 5);

    void Build();
    void StartDownload(bool autoStartAfter);         // 一键自动下载安装；完成后可选自动启动
    void ApplyStatus(const Terracotta::Status& s);   // 轮询回调（任意线程）→ 切 UI 线程
    void Layout(const Rect& a) override;
    void OnShow() override;
    void Draw(Gdiplus::Graphics& g, const Rect& a, const Theme& t) override;
    void Click(int mx, int my) override;
};

struct SettingsPage : Page {
    std::shared_ptr<TextBox> dirBox, javaBox, nameBox, jvmBox, wBox, hBox, proxyBox;
    std::shared_ptr<ComboBox> srcCombo, threadCombo, chunkCombo, themeCombo, memCombo, scaleCombo;
    std::shared_ptr<CheckBox> autoJava, autoMem, fullscreen, hideLauncher, isoBox, useProxyBox, autoDlJava, glassBox;
    std::shared_ptr<Button> browseDir, browseJava, saveBtn, openDirBtn;
    std::shared_ptr<Button> logBtn, cfgBtn;      // 高级页：打开日志 / 配置目录
    std::shared_ptr<Label> infoLabel;
    std::shared_ptr<TabBar> tabs;          // 常规 / 外观 / 性能 / 网络 / 高级
    Rect themeSwatch[6];                   // 外观页的主题色块（比下拉直观）
    std::string wStr, hStr;
    void Build();
    void ApplyTab();                       // 按当前标签切换控件可见性
    void Layout(const Rect& a) override;
    void OnShow() override;
    void Draw(Gdiplus::Graphics& g, const Rect& a, const Theme& t) override;
    void Click(int mx, int my) override;
    bool Wheel(int delta, int mx, int my) override;
};

std::shared_ptr<HomePage> MakeHomePage();
std::shared_ptr<VanillaPage> MakeVanillaPage();
std::shared_ptr<LoaderPage> MakeLoaderPage();
std::shared_ptr<BrowsePage> MakeBrowsePage(MRKind k);
std::shared_ptr<ModpackPage> MakeModpackPage();
std::shared_ptr<IsolatePage> MakeIsolatePage();
std::shared_ptr<SettingsPage> MakeSettingsPage();
std::shared_ptr<SavesPage> MakeSavesPage();
std::shared_ptr<ShotsPage> MakeShotsPage();
std::shared_ptr<LogPage> MakeLogPage();
std::shared_ptr<AboutPage> MakeAboutPage();
std::shared_ptr<JavaManagePage> MakeJavaManagePage();
std::shared_ptr<ServersPage> MakeServersPage();
std::shared_ptr<MultiplayerPage> MakeMultiplayerPage();
