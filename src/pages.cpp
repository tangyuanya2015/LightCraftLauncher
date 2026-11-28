#include "pages.h"
#include "http.h"
#include "settings.h"
#include <shellapi.h>
#include <cstdlib>
#include <algorithm>

static std::wstring W(const std::string& s) { return U8ToW(s); }

static void SectionCard(Gdiplus::Graphics& g, const Theme& t, const Rect& r, const std::wstring& title) {
    // Win10 扁平化：白底 + 1px 描边，无投影，标题在左上角
    FillRoundRect(g, r, 9, t.card);
    DrawRoundRect(g, r, 9, t.border, 1.0f);
    if (!title.empty())
        DrawTextAt(g, title, Rect{ r.x + 20, r.y + 12, r.w - 40, 24 }, 14.5f, t.text, true, 0);
}

static void DrawBadge(Gdiplus::Graphics& g, const Theme& t, const Rect& r, const std::wstring& s,
    Gdiplus::Color bg, Gdiplus::Color fg) {
    FillRoundRect(g, r, r.h / 2, bg);
    DrawTextAt(g, s, r, 11, fg, false, 1);
}

// ==================================================================== 启动页
// 版式对标 PCL：版本选择在左侧栏（见 main.cpp 的 DrawSidebar），
// 内容区只放「当前版本 / 启动设置 / 快捷操作」三张卡片。
static const int kHomeCardA = 126;    // 当前版本
static const int kHomeCardB = 168;    // 启动设置

std::vector<LaunchTarget> CollectLaunchTargets() {
    std::vector<LaunchTarget> out;
    Settings& s = Settings::I();
    fs::path gd = s.GameDirPath();
    for (auto& v : ScanLocalVersions(gd)) {
        LaunchTarget t;
        std::string kind = v.modded ? "模组" : (v.type == "snapshot" ? "快照" : "原版");
        t.display = v.id + "  (" + kind + ")";
        t.versionDir = v.dir;
        t.versionRoot = gd;
        t.kind = kind;
        // 版本隔离：隔离时游戏数据目录就是 versions/<版本目录> 本身
        t.isolated = IsolateEffective(gd, v.dir);
        t.forced = GetIsolateState(gd, v.dir) != IsolateState::Inherit;
        t.gameDir = t.isolated ? VersionFolder(gd, v.dir) : gd;
        out.push_back(t);
    }
    for (auto& in : ScanInstances(gd)) {
        LaunchTarget t;
        t.display = in.name + "  (整合包 " + in.mcVersion + (in.loader.empty() ? "" : " / " + in.loader) + ")";
        t.versionDir = in.versionDir;
        t.gameDir = gd / L"instances" / U8ToW(in.dir);
        t.versionRoot = gd;
        t.kind = "整合包";
        t.isInstance = true;
        t.isolated = true;      // 整合包本身始终是独立目录
        t.forced = true;
        t.instanceName = in.dir;
        out.push_back(t);
    }
    // 上次启动的版本排最前（其余保持 ScanLocalVersions 里的原版/模组排序）
    std::string last = s.lastVersion;
    if (!last.empty()) {
        std::stable_sort(out.begin(), out.end(), [&](const LaunchTarget& a, const LaunchTarget& b) {
            bool la = (a.versionDir == last), lb = (b.versionDir == last);
            return la != lb ? la : false;
        });
    }
    return out;
}

// 当前选中的启动目标（带上下界检查，无有效目标时返回 nullptr）
static const LaunchTarget* CurTarget(const HomePage* p) {
    if (p->targets.empty()) return nullptr;
    int i = p->targetCombo->index;
    if (i < 0 || i >= (int)p->targets.size()) i = 0;
    return &p->targets[i];
}

// 首页「隔离」按钮的显示文本
static void SyncIsoButton(const std::shared_ptr<Button>& b, const LaunchTarget* lt) {
    if (!b) return;
    if (!lt) { b->text = L"版本隔离"; b->enabled = false; return; }
    b->enabled = true;
    if (lt->isInstance) { b->text = L"隔离：始终"; b->enabled = false; return; }
    b->text = lt->isolated ? L"隔离：开" : L"隔离：关";
    b->kind = BtnKind::Normal;
}

// 显示名去掉 "  (原版)" 这类后缀
static std::wstring ShortTargetName(const std::string& display) {
    std::wstring s = U8ToW(display);
    size_t p = s.find(L"  (");
    if (p != std::wstring::npos) s = s.substr(0, p);
    return s;
}

void HomePage::Refresh() {
    std::string keep = Settings::I().lastVersion;
    targets = CollectLaunchTargets();
    std::vector<std::wstring> items;
    for (auto& t : targets) items.push_back(W(t.display));
    targetCombo->items = items;
    if (targets.empty()) {
        targetCombo->index = -1;
    } else {
        int idx = 0;
        for (size_t i = 0; i < targets.size(); i++) if (targets[i].versionDir == keep) idx = (int)i;
        targetCombo->index = idx;
    }
    SyncIsoButton(isoBtn, CurTarget(this));
}

void HomePage::Build() {
    title = L"启动";
    // 不再绘制，只作为"当前选中版本"的容器给左侧栏和别处读
    targetCombo = std::make_shared<ComboBox>();
    targetCombo->popupH = 12;
    nameBox = std::make_shared<TextBox>();
    nameBox->value = &Settings::I().playerName;
    launchBtn = std::make_shared<Button>();
    launchBtn->text = L"启动游戏";
    launchBtn->kind = BtnKind::Primary;
    launchBtn->size = 18;
    launchBtn->radius = 10;
    openDirBtn = std::make_shared<Button>(); openDirBtn->text = L"游戏目录"; openDirBtn->size = 12;
    openModsBtn = std::make_shared<Button>(); openModsBtn->text = L"Mod 目录"; openModsBtn->size = 12;
    delBtn = std::make_shared<Button>(); delBtn->text = L"删除"; delBtn->kind = BtnKind::Danger; delBtn->size = 12;
    isoBtn = std::make_shared<Button>(); isoBtn->text = L"隔离：关"; isoBtn->size = 12;
    qaVanilla = std::make_shared<Button>(); qaVanilla->text = L"安装游戏本体"; qaVanilla->size = 12;
    qaModpack = std::make_shared<Button>(); qaModpack->text = L"安装整合包"; qaModpack->size = 12;
    qaMods = std::make_shared<Button>(); qaMods->text = L"浏览 Mod"; qaMods->size = 12;
    qaIso = std::make_shared<Button>(); qaIso->text = L"版本隔离"; qaIso->size = 12;
    qaShader = std::make_shared<Button>(); qaShader->text = L"光影"; qaShader->size = 12;
    qaRp = std::make_shared<Button>(); qaRp->text = L"材质包"; qaRp->size = 12;
    qaSaves = std::make_shared<Button>(); qaSaves->text = L"存档管理"; qaSaves->size = 12;
    qaLog = std::make_shared<Button>(); qaLog->text = L"查看日志"; qaLog->size = 12;
    infoLabel = std::make_shared<Label>(); infoLabel->size = 11.5f;
    statusLabel = std::make_shared<Label>(); statusLabel->size = 12;

    Add(nameBox); Add(launchBtn);
    Add(openDirBtn); Add(openModsBtn); Add(isoBtn); Add(delBtn);
    Add(qaVanilla); Add(qaModpack); Add(qaMods); Add(qaIso);
    Add(qaShader); Add(qaRp); Add(qaSaves); Add(qaLog);
    Add(infoLabel); Add(statusLabel);

    targetCombo->onChange = [this](int i) {
        SyncIsoButton(isoBtn, (i >= 0 && i < (int)targets.size()) ? &targets[i] : nullptr);
        RequestRepaint();
    };
    isoBtn->onClick = [this] {
        const LaunchTarget* p = CurTarget(this);
        if (!p) return;
        LaunchTarget lt = *p;
        if (lt.isInstance) { ShowToast(L"整合包本身就是独立目录，无需再隔离"); return; }
        bool wantOn = !lt.isolated;
        std::wstring tip = wantOn
            ? L"将为「" + ShortTargetName(lt.display) + L"」开启版本隔离。\n\n该版本的存档、Mod、材质包等将保存在它自己的目录里，与其它版本互不干扰。\n已有的数据不会自动移动，可在「更多 → 版本隔离」里迁移。"
            : L"将为「" + ShortTargetName(lt.display) + L"」关闭版本隔离，改用公共游戏目录。\n\n该版本自己的隔离目录仍会保留，随时可以再开。";
        if (MessageBoxW(MainHwnd(), tip.c_str(), L"版本隔离", MB_OKCANCEL | MB_ICONINFORMATION) != IDOK) return;
        if (!SetIsolateState(lt.versionRoot, lt.versionDir, wantOn ? IsolateState::On : IsolateState::Off)) {
            ShowToast(L"写入版本配置失败，请检查游戏目录的写入权限");
            return;
        }
        Refresh();
        ShowToast(wantOn ? L"已开启版本隔离" : L"已关闭版本隔离");
        RequestRepaint();
    };

    launchBtn->onClick = [this] {
        // 防重入：连点两次以前会拉起两个游戏进程（第二个还会因为文件锁失败）
        if (launching) return;
        const LaunchTarget* p = CurTarget(this);
        if (!p) { ShowToast(L"还没有安装任何游戏版本，先到「下载」页装一个"); return; }
        LaunchTarget lt = *p;
        std::string err;
        std::string vd = lt.versionDir;
        std::string gd = WToU8(lt.gameDir.wstring());
        std::string vr = WToU8(lt.versionRoot.wstring());
        Settings::I().lastVersion = lt.versionDir;   // 只在 UI 线程写设置
        Settings::I().Save();
        SetStatus(L"正在启动，请稍候...");
        launching = true;
        launchBtn->enabled = false;
        launchBtn->text = L"正在启动...";
        RequestRepaint();
        StartInstallTask("启动 " + WToU8(ShortTargetName(lt.display)),
            [this, vd, gd, vr](TaskCenter::Task::Ptr t) {
            std::string e;
            t->SetStatus("准备启动...");
            t->SetPercent(30);
            bool ok = LaunchGameEx(vd, fs::path(U8ToW(gd)), fs::path(U8ToW(vr)), e, t);
            if (!ok) {
                t->SetStatus("启动失败: " + e);
                t->failed = true;
                PostToast(U8ToW("启动失败: " + e));
            } else {
                t->SetStatus("游戏已启动");
                t->SetPercent(100);
                if (Settings::I().hideAfterLaunch) ShowWindow(MainHwnd(), SW_MINIMIZE);
            }
            // 回到 UI 线程恢复按钮状态（回调跑在后台线程，不能直接碰控件）
            PostUi([this] {
                launching = false;
                if (launchBtn) {
                    launchBtn->enabled = true;
                    launchBtn->text = L"启动游戏";
                }
                needsLayout = true;
                RequestRepaint();
            });
        });
    };
    openDirBtn->onClick = [this] {
        const LaunchTarget* lt = CurTarget(this);
        OpenInExplorer(lt ? lt->gameDir : Settings::I().GameDirPath());
    };
    openModsBtn->onClick = [this] {
        const LaunchTarget* lt = CurTarget(this);
        fs::path g = lt ? lt->gameDir : Settings::I().GameDirPath();
        MakeDirs(g / L"mods");
        OpenInExplorer(g / L"mods");
    };
    delBtn->onClick = [this] {
        const LaunchTarget* clt = CurTarget(this);
        if (!clt) return;
        LaunchTarget lt = *clt;
        std::wstring msg = L"确定要删除「" + ShortTargetName(lt.display) + L"」吗？此操作不可撤销。";
        if (MessageBoxW(MainHwnd(), msg.c_str(), L"确认删除", MB_YESNO | MB_ICONWARNING) != IDYES) return;
        if (lt.isInstance) {
            DeleteInstance(Settings::I().GameDirPath(), lt.instanceName);
            SetStatus(L"整合包已删除");
        } else {
            RemovePath(Settings::I().GameDirPath() / L"versions" / U8ToW(lt.versionDir));
            SetStatus(L"版本已删除");
        }
        Refresh(); RequestRepaint();
    };
    qaVanilla->onClick = [] { NavigatePage(1); };
    qaModpack->onClick = [] { NavigatePage(4); };
    qaMods->onClick = [] { NavigatePage(3); };
    qaIso->onClick = [] { NavigatePage(5); };
    qaShader->onClick = [] { NavigatePage(6); };
    qaRp->onClick = [] { NavigatePage(7); };
    qaSaves->onClick = [] { NavigatePage(9); };
    qaLog->onClick = [] { NavigatePage(11); };
}

void HomePage::SelectTarget(int i) {
    if (i < 0 || i >= (int)targets.size()) return;
    targetCombo->index = i;
    SyncIsoButton(isoBtn, &targets[i]);
    needsLayout = true;
}

void HomePage::OnShow() { Refresh(); }

void HomePage::Layout(const Rect& a) {
    int pad = 16;
    Rect cardA{ a.x + pad, a.y + pad, a.w - pad * 2, kHomeCardA };
    Rect cardB{ a.x + pad, cardA.Bottom() + 12, a.w - pad * 2, kHomeCardB };
    int restH = a.h - kHomeCardA - kHomeCardB - pad * 2 - 24;
    if (restH < 118) restH = 118;
    if (restH > 212) restH = 212;      // 卡片不随窗口无限拉长，底下留白比空卡片好看
    Rect cardC{ a.x + pad, cardB.Bottom() + 12, a.w - pad * 2, restH };

    // A：当前版本
    int bx = cardA.x + 84, by = cardA.y + 90;
    openDirBtn->r = { bx, by, 96, 28 };
    openModsBtn->r = { bx + 104, by, 86, 28 };
    isoBtn->r = { bx + 198, by, 84, 28 };
    delBtn->r = { bx + 290, by, 62, 28 };

    // B：启动设置
    nameBox->r = { cardB.x + 120, cardB.y + 46, 180, 34 };
    launchBtn->r = { cardB.Right() - 250, cardB.y + 46, 228, 106 };

    // C：快捷操作
    int cx = cardC.x + 20, cy = cardC.y + 46;
    int bw = (cardC.w - 40 - 24) / 4;
    if (bw > 128) bw = 128;
    if (bw < 88) bw = 88;
    bool twoRows = (cardC.h >= 190);
    qaVanilla->r = { cx, cy, bw, 34 };
    qaModpack->r = { cx + bw + 8, cy, bw, 34 };
    qaMods->r = { cx + (bw + 8) * 2, cy, bw, 34 };
    qaIso->r = { cx + (bw + 8) * 3, cy, bw, 34 };
    qaShader->r = { cx, cy + 42, bw, 34 };
    qaRp->r = { cx + bw + 8, cy + 42, bw, 34 };
    qaSaves->r = { cx + (bw + 8) * 2, cy + 42, bw, 34 };
    qaLog->r = { cx + (bw + 8) * 3, cy + 42, bw, 34 };
    qaShader->visible = qaRp->visible = qaSaves->visible = qaLog->visible = twoRows;
    infoLabel->r = { cx, cy + (twoRows ? 84 : 42), cardC.w - 40, 44 };
    statusLabel->r = { cx, cardC.Bottom() - 30, cardC.w - 40, 22 };
    contentH = 0;
}

void HomePage::Draw(Gdiplus::Graphics& g, const Rect& a, const Theme& t) {
    int pad = 16;
    Rect cardA{ a.x + pad, a.y + pad, a.w - pad * 2, kHomeCardA };
    Rect cardB{ a.x + pad, cardA.Bottom() + 12, a.w - pad * 2, kHomeCardB };
    int restH = a.h - kHomeCardA - kHomeCardB - pad * 2 - 24;
    if (restH < 118) restH = 118;
    if (restH > 212) restH = 212;      // 卡片不随窗口无限拉长，底下留白比空卡片好看
    Rect cardC{ a.x + pad, cardB.Bottom() + 12, a.w - pad * 2, restH };

    // ---------------- 当前版本
    SectionCard(g, t, cardA, L"当前版本");
    const LaunchTarget* lt = CurTarget(this);
    if (lt) {
        std::wstring nm = ShortTargetName(lt->display);
        DrawVersionIcon(g, Rect{ cardA.x + 22, cardA.y + 44, 50, 50 }, lt->kind);
        DrawTextAt(g, nm, Rect{ cardA.x + 84, cardA.y + 42, cardA.w - 280, 26 }, 16.5f, t.text, true, 0);
        // 右上角两枚徽章：版本类型 + 隔离状态
        Gdiplus::Color kbg = t.accentSoft, kfg = t.accent;
        if (lt->kind == "整合包") { kbg = Gdiplus::Color(255, 240, 230); kfg = Gdiplus::Color(200, 110, 30); }
        else if (lt->kind == "模组") { kbg = Gdiplus::Color(235, 245, 255); kfg = Gdiplus::Color(30, 110, 200); }
        else if (lt->kind == "快照") { kbg = Gdiplus::Color(243, 236, 255); kfg = Gdiplus::Color(110, 76, 200); }
        DrawBadge(g, t, Rect{ cardA.Right() - 156, cardA.y + 46, 66, 22 }, U8ToW(lt->kind), kbg, kfg);
        if (lt->isolated || lt->isInstance)
            DrawBadge(g, t, Rect{ cardA.Right() - 82, cardA.y + 46, 66, 22 }, L"隔离",
                Gdiplus::Color(232, 248, 238), Gdiplus::Color(28, 145, 88));
        else
            DrawBadge(g, t, Rect{ cardA.Right() - 82, cardA.y + 46, 66, 22 }, L"共享",
                Gdiplus::Color(240, 242, 246), Gdiplus::Color(130, 138, 150));
        DrawTextAt(g, L"数据目录  " + EllipsisMiddle(lt->gameDir.wstring(), 22, 30),
            Rect{ cardA.x + 84, cardA.y + 68, cardA.w - 110, 18 }, 11.5f, t.text3, false, 0);
    } else {
        DrawTextAt(g, L"还没有安装任何版本", Rect{ cardA.x + 84, cardA.y + 44, cardA.w - 120, 26 },
            15, t.text2, true, 0);
        DrawTextAt(g, L"点右下方的「安装游戏本体」下载一个原版，或者装个整合包直接开玩",
            Rect{ cardA.x + 84, cardA.y + 72, cardA.w - 120, 22 }, 12, t.text3, false, 0);
    }

    // ---------------- 启动设置
    SectionCard(g, t, cardB, L"启动设置");
    DrawPlayerAvatar(g, Rect{ cardB.x + 22, cardB.y + 50, 28, 28 });
    DrawTextAt(g, L"玩家名", Rect{ cardB.x + 58, cardB.y + 46, 62, 34 }, 12.5f, t.text2);
    DrawTextAt(g, L"内存", Rect{ cardB.x + 22, cardB.y + 88, 62, 34 }, 12.5f, t.text2);
    DrawTextAt(g, L"Java", Rect{ cardB.x + 22, cardB.y + 126, 62, 26 }, 12.5f, t.text2);

    Settings& s = Settings::I();
    int mem = s.autoMemory
        ? (int)((std::max)((uint64_t)2048, (std::min)((uint64_t)8192, TotalPhysicalMemoryMB() / 2)))
        : s.maxMemMb;
    std::wstring memTxt;
    if (s.autoMemory) memTxt = FormatW(L"自动分配 · %.1f GB", mem / 1024.0);
    else memTxt = FormatW(L"%.1f GB", mem / 1024.0);
    DrawTextAt(g, memTxt, Rect{ cardB.x + 120, cardB.y + 88, 240, 34 }, 12.5f, t.text, false, 0);
    DrawTextAt(g, JavaRuntimeLabel(s.EffectiveJava()),
        Rect{ cardB.x + 120, cardB.y + 126, cardB.w - 400, 26 }, 11.5f, t.text2, false, 0);
    if (cardB.w > 720)
        DrawTextAt(g, L"离线登录，中文名可用", Rect{ cardB.x + 312, cardB.y + 46, 170, 34 }, 11, t.text3, false, 0);

    // ---------------- 快捷操作
    SectionCard(g, t, cardC, L"快捷操作");
    {
        bool twoRows = (cardC.h >= 190);
        int tipY = cardC.y + (twoRows ? 130 : 88);
        DrawTextAt(g, L"提示：左侧「版本选择」里双击版本可以直接启动，Enter 也能启动当前版本",
            Rect{ cardC.x + 20, tipY, cardC.w - 40, 22 }, 11.5f, t.text3, false, 0);
        if (twoRows)
            DrawTextAt(g, L"改动可以在「设置」里立即生效：主题、界面缩放、下载源、内存与 JVM 参数",
                Rect{ cardC.x + 20, tipY + 22, cardC.w - 40, 22 }, 11.5f, t.text3, false, 0);
    }

    Page::Draw(g, a, t);
    std::wstring st = GetStatus();
    if (!st.empty()) DrawTextAt(g, st, statusLabel->r, 12, t.text2, false, 0);
}

void HomePage::Click(int mx, int my) { Page::Click(mx, my); }

void HomePage::DoubleClick(int mx, int my) {
    int pad = 16;
    Rect cardA{ area.x + pad, area.y + pad, area.w - pad * 2, kHomeCardA };
    if (!targets.empty() && cardA.Contains(mx, my) && launchBtn && !launching && launchBtn->enabled)
        launchBtn->OnClick();
}

bool HomePage::Wheel(int, int, int) { return false; }

// ==================================================================== 游戏下载
void VanillaPage::OnShow() { if (all.empty() && !loading) RefreshAsync(); }

void VanillaPage::RefreshAsync() {
    loading = true;
    SetStatus(L"正在获取官方版本列表...");
    RunAsync([this] {
        std::vector<MCVersionEntry> list;
        std::string e;
        bool ok = FetchVersionManifest(list, e);
        PostUi([this, list, ok, e] {
            loading = false;
            if (ok) { all = list; loadErr.clear(); }
            else loadErr = e;
            ApplyFilter();
            SetStatus(ok ? (L"共 " + std::to_wstring(all.size()) + L" 个官方版本")
                : (L"获取失败: " + U8ToW(loadErr)));
            RequestRepaint();
        });
    });
}

void VanillaPage::ApplyFilter() {
    filtered.clear();
    installed.clear();
    Settings& s = Settings::I();
    for (auto& v : ScanLocalVersions(s.GameDirPath())) installed.insert(v.id);
    int tab = tabs ? tabs->index : 0;
    for (size_t i = 0; i < all.size(); i++) {
        const std::string& ty = all[i].type;
        if (tab == 0 && ty != "release") continue;
        if (tab == 1 && ty != "snapshot") continue;
        if (tab == 2 && ty != "old_beta" && ty != "old_alpha") continue;
        filtered.push_back((int)i);
    }
}

void VanillaPage::Layout(const Rect& a) {
    int pad = 16;
    tabs->r = { a.x + pad, a.y + 10, 396, 36 };
    refreshBtn->r = { a.Right() - pad - 100, a.y + 10, 100, 36 };
    int listY = a.y + 58;
    int bottomH = 76;
    int listH = a.h - (listY - a.y) - bottomH - pad;
    contentH = (int)filtered.size() * 48;
    ClampScroll(listH);
    Rect bar{ a.x + pad, listY + listH + 10, a.w - pad * 2, bottomH - 10 };
    installBtn->r = { bar.Right() - 160, bar.y + 16, 140, 40 };
    statusLabel->r = { bar.x + 380, bar.y + 24, bar.w - 560, 24 };   // 右移，避免与"已选择/提示"两行文字重叠
}

static Rect VanRowRect(const Rect& a, int i, int scroll, int listY) {
    return { a.x + 16, listY + i * 48 - scroll, a.w - 32, 42 };
}

void VanillaPage::Draw(Gdiplus::Graphics& g, const Rect& a, const Theme& t) {
    int pad = 16;
    int listY = a.y + 58;
    int listH = a.h - (listY - a.y) - 76 - pad;
    g.SetClip(Gdiplus::Rect(a.x + pad, listY, a.w - pad * 2, listH));
    for (size_t k = 0; k < filtered.size(); k++) {
        Rect rr = VanRowRect(a, (int)k, scroll, listY);
        if (rr.y > listY + listH || rr.Bottom() < listY) continue;
        const MCVersionEntry& v = all[filtered[k]];
        bool selected = ((int)k == sel);   // 注意别用局部 sel 遮蔽成员 sel（会读到未初始化的自身）
        bool isInst = installed.count(v.id) > 0;
        FillRoundRect(g, rr, 8, selected ? t.accentSoft : (rr.Contains(lastMx, lastMy) ? t.hover : t.card));
        if (!selected) DrawRoundRect(g, rr, 8, t.border, 1.0f);
        std::wstring rt = U8ToW(v.releaseTime);
        if (rt.size() > 10) rt = rt.substr(0, 10);
        DrawTextAt(g, U8ToW(v.id), Rect{ rr.x + 14, rr.y, 200, rr.h }, 13.5f, selected ? t.accent : t.text, true, 0);
        DrawTextAt(g, rt, Rect{ rr.x + 220, rr.y, 120, rr.h }, 12, t.text2, false, 0);
        std::wstring ty = L"正式版";
        Gdiplus::Color bg = t.accentSoft, fg = t.accent;
        if (v.type == "snapshot") { ty = L"快照"; bg = Gdiplus::Color(240, 236, 255); fg = Gdiplus::Color(120, 80, 220); }
        else if (v.type == "old_beta" || v.type == "old_alpha") { ty = L"远古版"; bg = Gdiplus::Color(255, 240, 235); fg = Gdiplus::Color(200, 100, 60); }
        DrawBadge(g, t, Rect{ rr.Right() - 200, rr.y + 9, 74, 24 }, ty, bg, fg);
        if (isInst) DrawBadge(g, t, Rect{ rr.Right() - 112, rr.y + 9, 92, 24 }, L"已安装", Gdiplus::Color(232, 248, 238), Gdiplus::Color(30, 150, 90));
    }
    g.ResetClip();
    Rect listR{ a.x + pad, listY, a.w - pad * 2, listH };
    {
        // 滚动条画在列表右侧的留白里，避免和右对齐的内容（下载量、徽章）挤在一起
        Rect sbR{ listR.x, listR.y, listR.w + 14, listR.h };
        DrawScrollBar(g, t, sbR, contentH, listH, scroll);
    }
    if (filtered.empty()) {
        if (loading)
            DrawEmptyState(g, t, listR, L"正在获取官方版本列表", L"首次打开需要几秒钟，请稍候", true);
        else
            DrawEmptyState(g, t, listR, L"没有可显示的版本",
                loadErr.empty() ? L"换一个筛选标签试试，或点右上角刷新列表" : U8ToW(loadErr), false);
    }
    int bottomY = listY + listH + 10;
    Rect bar{ a.x + pad, bottomY, a.w - pad * 2, 66 };
    SectionCard(g, t, bar, L"");
    if (sel >= 0 && sel < (int)filtered.size()) {
        const MCVersionEntry& v = all[filtered[sel]];
        DrawTextAt(g, L"已选择：" + U8ToW(v.id), Rect{ bar.x + 18, bar.y + 8, 300, 30 }, 13.5f, t.text, true, 0);
        std::wstring rt = U8ToW(v.releaseTime); if (rt.size() > 16) rt = rt.substr(0, 16);
        DrawTextAt(g, L"发布时间 " + rt, Rect{ bar.x + 18, bar.y + 34, 340, 24 }, 11.5f, t.text2, false, 0);
    } else {
        DrawTextAt(g, L"请在上方的列表中选择一个版本", Rect{ bar.x + 18, bar.y + 18, 340, 24 }, 12.5f, t.text2, false, 0);
    }
    Page::Draw(g, a, t);
    std::wstring st = GetStatus();
    if (!st.empty()) DrawTextAt(g, st, statusLabel->r, 12, t.text2, false, 0);
}

void VanillaPage::Click(int mx, int my) {
    int pad = 16;
    int listY = area.y + 58;
    int listH = area.h - (listY - area.y) - 76 - pad;
    for (size_t k = 0; k < filtered.size(); k++) {
        Rect rr = VanRowRect(area, (int)k, scroll, listY);
        if (rr.Contains(mx, my) && my >= listY && my < listY + listH) {
            sel = (int)k; RequestRepaint(); return;
        }
    }
    Page::Click(mx, my);
}

bool VanillaPage::Wheel(int delta, int, int) {
    int pad = 16;
    int listY = area.y + 58;
    int listH = area.h - (listY - area.y) - 76 - pad;
    int before = scroll;
    scroll += delta > 0 ? -48 : 48;
    ClampScroll(listH);
    if (scroll != before) RequestRepaint();
    return true;
}

std::shared_ptr<VanillaPage> MakeVanillaPage() {
    auto p = std::make_shared<VanillaPage>();
    p->title = L"游戏下载";
    p->tabs = std::make_shared<TabBar>();
    p->tabs->tabs = { L"正式版", L"快照", L"远古版", L"全部" };
    p->tabs->index = 0;
    p->tabs->onChange = [p](int) { p->ApplyFilter(); p->scroll = 0; p->sel = -1; RequestRepaint(); };
    p->refreshBtn = std::make_shared<Button>();
    p->refreshBtn->text = L"刷新列表";
    p->refreshBtn->onClick = [p] { p->RefreshAsync(); };
    p->installBtn = std::make_shared<Button>();
    p->installBtn->text = L"安装该版本";
    p->installBtn->kind = BtnKind::Primary;
    p->installBtn->onClick = [p] {
        if (p->sel < 0 || p->sel >= (int)p->filtered.size()) { ShowToast(L"请先选择一个版本"); return; }
        MCVersionEntry v = p->all[p->filtered[p->sel]];
        std::string id = v.id, url = v.url;
        p->SetStatus(L"开始安装 " + U8ToW(id) + L"...");
        StartInstallTask("安装 Minecraft " + id, [id, url, p](TaskCenter::Task::Ptr t) {
            bool ok = InstallVanilla(id, t, url);
            if (ok) {
                PostToast(U8ToW("安装完成: " + id));
                PostUi([p] { p->ApplyFilter(); p->SetStatus(L"安装完成"); RequestRepaint(); });
            } else if (t->Cancelled()) {
                PostUi([p] { p->SetStatus(L"已取消"); RequestRepaint(); });
            } else {
                PostToast(U8ToW("安装失败: " + t->GetStatus()));
                PostUi([p] { p->SetStatus(L"安装失败"); RequestRepaint(); });
            }
        });
    };
    p->statusLabel = std::make_shared<Label>();
    p->Add(p->tabs); p->Add(p->refreshBtn); p->Add(p->installBtn); p->Add(p->statusLabel);
    return p;
}

std::shared_ptr<HomePage> MakeHomePage() {
    auto p = std::make_shared<HomePage>();
    p->Build();
    return p;
}

// ==================================================================== 加载器
void LoaderPage::Build() {
    title = L"加载器";
    kindCombo = std::make_shared<ComboBox>();
    kindCombo->items = { L"Fabric", L"Quilt", L"Forge", L"NeoForge" };
    kindCombo->index = 0;
    kindCombo->popupH = 6;
    mcCombo = std::make_shared<ComboBox>();
    mcCombo->popupH = 10;
    mcCombo->placeholder = L"正在获取版本列表...";
    verCombo = std::make_shared<ComboBox>();
    verCombo->popupH = 10;
    verCombo->placeholder = L"请选择加载器版本";
    refreshBtn = std::make_shared<Button>(); refreshBtn->text = L"刷新版本列表";
    installBtn = std::make_shared<Button>(); installBtn->text = L"安装加载器"; installBtn->kind = BtnKind::Primary; installBtn->size = 14;
    statusLabel = std::make_shared<Label>(); statusLabel->size = 12.5f;
    Add(kindCombo); Add(mcCombo); Add(verCombo); Add(refreshBtn); Add(installBtn); Add(statusLabel);

    kindCombo->onChange = [this](int) { RefreshLoaders(); RequestRepaint(); };
    mcCombo->onChange = [this](int) { RefreshLoaders(); RequestRepaint(); };
    refreshBtn->onClick = [this] { RefreshMc(); };
    installBtn->onClick = [this] {
        int k = kindCombo->index;
        if (mcCombo->index < 0 || mcCombo->index >= (int)mcs.size()) { ShowToast(L"请选择 Minecraft 版本"); return; }
        if (verCombo->index < 0 || verCombo->index >= (int)loaderVersions.size()) { ShowToast(L"请选择加载器版本"); return; }
        std::string mc = mcs[mcCombo->index].id;
        std::string lv = loaderVersions[verCombo->index];
        SetStatus(L"正在安装...");
        StartInstallTask("安装 " + mc + " 加载器", [k, mc, lv](TaskCenter::Task::Ptr t) {
            bool ok = false;
            if (k == 0) ok = InstallFabric(mc, lv, t, false);
            else if (k == 1) ok = InstallFabric(mc, lv, t, true);
            else if (k == 2) ok = InstallForge(mc, lv, t, false);
            else ok = InstallForge(mc, lv, t, true);
            if (ok) PostToast(L"加载器安装完成");
            else if (!t->Cancelled()) PostToast(U8ToW("安装失败: " + t->GetStatus()));
            RequestRepaint();
        });
    };
}

void LoaderPage::RefreshMc() {
    SetStatus(L"获取版本列表...");
    RunAsync([this] {
        std::vector<MCVersionEntry> v;
        std::string e;
        bool ok = FetchVersionManifest(v, e);
        PostUi([this, v, ok, e] {
            if (!ok) { SetStatus(L"获取失败: " + U8ToW(e)); RequestRepaint(); return; }
            mcs.clear();
            std::vector<std::wstring> items;
            for (auto& x : v) if (x.type == "release") { mcs.push_back(x); items.push_back(U8ToW(x.id)); }
            mcCombo->items = items;
            mcCombo->index = items.empty() ? -1 : 0;
            SetStatus(L"已获取 " + std::to_wstring(items.size()) + L" 个正式版");
            RefreshLoaders();
            RequestRepaint();
        });
    });
}

void LoaderPage::RefreshLoaders() {
    if (mcs.empty() || mcCombo->index < 0) return;
    std::string mc = mcs[mcCombo->index].id;
    int k = kindCombo->index;
    loaderVersions.clear();
    verCombo->items.clear();
    verCombo->index = -1;
    SetStatus(L"获取加载器版本...");
    RunAsync([this, mc, k] {
        std::vector<std::string> vs;
        std::string e;
        bool ok = false;
        if (k == 0 || k == 1) ok = FetchFabricLoaders(mc, vs, e, k == 1);
        else ok = FetchForgeVersions(mc, vs, e, k == 3);
        PostUi([this, vs, ok, e] {
            if (!ok) { SetStatus(L"获取失败: " + U8ToW(e)); RequestRepaint(); return; }
            loaderVersions = vs;
            std::vector<std::wstring> items;
            size_t n = (std::min)(vs.size(), (size_t)40);
            for (size_t i = 0; i < n; i++) items.push_back(U8ToW(vs[i]));
            verCombo->items = items;
            verCombo->index = items.empty() ? -1 : 0;
            SetStatus(L"找到 " + std::to_wstring(vs.size()) + L" 个可用版本");
            RequestRepaint();
        });
    });
}

void LoaderPage::OnShow() { if (mcs.empty()) RefreshMc(); }

void LoaderPage::Layout(const Rect& a) {
    int pad = 16;
    Rect card{ a.x + pad, a.y + pad, a.w - pad * 2, 240 };
    kindCombo->r = { card.x + 24, card.y + 68, 180, 38 };
    mcCombo->r = { card.x + 224, card.y + 68, 200, 38 };
    verCombo->r = { card.x + 444, card.y + 68, 240, 38 };
    refreshBtn->r = { card.x + 24, card.y + 120, 140, 36 };
    installBtn->r = { card.x + 24, card.y + 170, 240, 44 };
    statusLabel->r = { card.x + 284, card.y + 180, card.w - 300, 26 };
}

void LoaderPage::Draw(Gdiplus::Graphics& g, const Rect& a, const Theme& t) {
    int pad = 16;
    Rect card{ a.x + pad, a.y + pad, a.w - pad * 2, 240 };
    SectionCard(g, t, card, L"安装 Mod 加载器");
    DrawTextAt(g, L"加载器类型", Rect{ card.x + 24, card.y + 46, 180, 18 }, 12, t.text3);
    DrawTextAt(g, L"Minecraft 版本", Rect{ card.x + 224, card.y + 46, 200, 18 }, 12, t.text3);
    DrawTextAt(g, L"加载器版本", Rect{ card.x + 444, card.y + 46, 240, 18 }, 12, t.text3);
    Page::Draw(g, a, t);

    Rect card2{ a.x + pad, card.Bottom() + 16, a.w - pad * 2, a.h - 240 - pad * 2 - 16 };
    SectionCard(g, t, card2, L"说明");
    std::wstring txt =
        L"· Fabric / Quilt：轻量、启动快，绝大多数优化类与功能类 Mod 都支持。\n"
        L"· Forge / NeoForge：老牌加载器，大型 Mod 与整合包首选；NeoForge 是 Forge 1.20.2+ 的分支。\n"
        L"· 安装会自动先安装对应的官方原版，再写入加载器配置，全程使用官方源。\n"
        L"· 安装完成后回到「首页」即可在下拉列表中看到新版本。\n"
        L"· Forge / NeoForge 需运行官方安装器，耗时约 1-3 分钟，请耐心等待底部进度。";
    DrawTextAt(g, txt, Rect{ card2.x + 24, card2.y + 48, card2.w - 48, card2.h - 60 }, 13, t.text2, false, 0, true, false);
}

void LoaderPage::Click(int mx, int my) { Page::Click(mx, my); }

std::shared_ptr<LoaderPage> MakeLoaderPage() {
    auto p = std::make_shared<LoaderPage>();
    p->Build();
    return p;
}

// ==================================================================== Mod / 光影 / 材质
static const int kBrowseListY = 68;      // 列表顶部相对内容区的偏移（上方留出筛选栏）
static const int kBrowseDetailW = 316;   // 右侧详情面板宽度

void BrowsePage::Build() {
    searchBox = std::make_shared<TextBox>();
    searchBtn = std::make_shared<Button>();
    searchBtn->text = L"搜索";
    searchBtn->kind = BtnKind::Primary;
    loaderCombo = std::make_shared<ComboBox>();
    loaderCombo->items = { L"全部加载器", L"Fabric", L"Forge", L"Quilt", L"NeoForge" };
    loaderCombo->index = 0;
    loaderCombo->popupH = 6;
    verCombo = std::make_shared<ComboBox>();
    verCombo->popupH = 10;
    targetCombo = std::make_shared<ComboBox>();
    targetCombo->popupH = 10;
    installBtn = std::make_shared<Button>(); installBtn->text = L"安装"; installBtn->kind = BtnKind::Primary;
    openDirBtn = std::make_shared<Button>(); openDirBtn->text = L"打开目录";
    statusLabel = std::make_shared<Label>(); statusLabel->size = 12;
    searchBox->value = &queryStr;
    searchBox->onEnter = [this] { Search(); };
    Add(searchBox); Add(searchBtn); Add(loaderCombo); Add(verCombo); Add(targetCombo);
    Add(installBtn); Add(openDirBtn); Add(statusLabel);

    searchBtn->onClick = [this] { Search(); };
    loaderCombo->onChange = [this](int) { Search(); };
    verCombo->onChange = [this](int) { Search(); };
    openDirBtn->onClick = [this] { OpenInExplorer(InstallDir()); };
    installBtn->onClick = [this] {
        if (sel < 0 || sel >= (int)results.size()) { ShowToast(L"请先选择一个条目"); return; }
        if (versions.empty()) { ShowToast(L"该条目暂无可下载的文件"); return; }
        int vi = (std::min)((std::max)(0, verIndex), (int)versions.size() - 1);
        MRVersionInfo v = versions[vi];
        MRProject p = results[sel];
        fs::path dest = InstallDir();
        std::wstring where = dest.wstring();
        SetStatus(L"开始安装到 " + where + L" ...");
        StartInstallTask("安装 " + p.name, [v, dest, p](TaskCenter::Task::Ptr t) {
            bool ok = MRInstallFile(v.file.url, v.file.filename, dest, t);
            if (ok) PostToast(U8ToW("已安装: " + v.file.filename));
            else PostToast(L"安装失败");
            RequestRepaint();
        });
    };
}

// 安装目标：公共目录 或 某个（可能已隔离的）版本目录
void BrowsePage::RefreshTargets() {
    targets = CollectLaunchTargets();
    LaunchTarget common;
    common.display = "公共目录（所有版本共享）";
    common.gameDir = Settings::I().GameDirPath();
    common.versionRoot = Settings::I().GameDirPath();
    common.kind = "公共";
    common.isolated = false;
    targets.insert(targets.begin(), common);
    std::vector<std::wstring> items;
    for (auto& t : targets) {
        std::wstring s = U8ToW(t.display);
        if (!t.versionDir.empty()) s += t.isolated ? L"   [隔离]" : L"   [共享]";
        items.push_back(s);
    }
    targetCombo->items = items;
    if (targetCombo->index < 0 || targetCombo->index >= (int)items.size()) targetCombo->index = 0;
}

fs::path BrowsePage::InstallDir() const {
    fs::path base = Settings::I().GameDirPath();
    if (targetCombo && targetCombo->index > 0 && targetCombo->index < (int)targets.size())
        base = targets[targetCombo->index].gameDir;
    return base / U8ToW(MRDefaultDir(kind));
}

// 版本下拉从"写死的十来个"换成官方清单里的全部正式版（几十上百个）。
// 保留当前选中项，且把弹层改成 10 行可滚动。
static void ApplyVerCombo(const std::shared_ptr<ComboBox>& cb) {
    std::vector<std::string> vs = McVersionIds("release");
    if (vs.empty()) return;
    std::wstring cur = (cb->index > 0 && cb->index < (int)cb->items.size())
        ? cb->items[cb->index] : L"";
    std::vector<std::wstring> items;
    items.reserve(vs.size() + 1);
    items.push_back(L"全部版本");
    for (size_t i = 0; i < vs.size(); i++) items.push_back(U8ToW(vs[i]));
    cb->items = items;
    cb->popupH = 10;          // 版本很多，弹层放大到 10 行并允许滚动
    int idx = 0;
    for (size_t i = 1; i < items.size(); i++) if (items[i] == cur) { idx = (int)i; break; }
    cb->index = idx;
}

// 拿官方全量版本（失败时保留离线兜底列表）
static void EnsureVerCombo(const std::shared_ptr<ComboBox>& cb, Page* page) {
    if (McVersionsReady()) { ApplyVerCombo(cb); return; }
    McVersionsEnsure([cb, page](bool ok) {
        if (!ok) return;
        PostUi([cb, page] {
            ApplyVerCombo(cb);
            page->needsLayout = true;
            RequestRepaint();
        });
    });
}

// 统一的抓取逻辑：reset=true 重新搜索，否则按当前结果数往后翻一页
void BrowsePage::FetchPage(bool reset) {
    int off = reset ? 0 : (int)results.size();
    searching = true;
    if (reset) { sel = -1; versions.clear(); }
    SetStatus(reset ? L"搜索中..." : L"加载更多...");
    std::string q = searchBox->value ? *searchBox->value : std::string();
    std::string loader;
    if (loaderCombo->index == 1) loader = "fabric";
    else if (loaderCombo->index == 2) loader = "forge";
    else if (loaderCombo->index == 3) loader = "quilt";
    else if (loaderCombo->index == 4) loader = "neoforge";
    std::string mc;
    if (verCombo->index > 0 && verCombo->index < (int)verCombo->items.size())
        mc = WToU8(verCombo->items[verCombo->index]);
    MRKind k = kind;
    RunAsync([this, q, loader, mc, k, reset, off] {
        std::string e;
        int total = 0;
        auto r = MRSearch(k, q, loader, mc, e, 30, off, &total);
        PostUi([this, r, e, reset, total] {
            err = e;
            if (reset) results = r;
            else results.insert(results.end(), r.begin(), r.end());
            if (total > 0) totalHits = total;
            searching = false;
            needsLayout = true;             // contentH 必须跟随结果数，否则列表滚不动
            if (reset) sel = -1;
            if (!e.empty()) SetStatus(L"搜索失败: " + U8ToW(e));
            else if (totalHits > (int)results.size()) {
                SetStatus(L"已显示 " + std::to_wstring(results.size()) + L" / "
                    + std::to_wstring(totalHits) + L" 个（继续下滚加载更多）");
            }
            else SetStatus(L"共 " + std::to_wstring(results.size()) + L" 个结果");
            RequestRepaint();
        });
    });
}

void BrowsePage::Search(bool) { FetchPage(true); }

bool BrowsePage::CanLoadMore() const {
    return !searching && !results.empty() && totalHits > (int)results.size();
}

void BrowsePage::LoadVersions() {
    if (sel < 0 || sel >= (int)results.size()) return;
    loadingVersions = true;
    versions.clear();
    verIndex = 0;
    std::string pid = results[sel].id;
    std::string loader;
    if (loaderCombo->index == 1) loader = "fabric";
    else if (loaderCombo->index == 2) loader = "forge";
    else if (loaderCombo->index == 3) loader = "quilt";
    else if (loaderCombo->index == 4) loader = "neoforge";
    std::string mc;
    if (verCombo->index > 0 && verCombo->index < (int)verCombo->items.size())
        mc = WToU8(verCombo->items[verCombo->index]);
    RunAsync([this, pid, loader, mc] {
        std::string e;
        auto v = MRVersions(pid, loader, mc, e);
        PostUi([this, v] {
            versions = v;
            verIndex = 0;
            loadingVersions = false;
            RequestRepaint();
        });
    });
}

void BrowsePage::OnShow() {
    if (verCombo->items.empty()) {
        // 联网拿到清单前的离线兜底
        verCombo->items = { L"全部版本", L"1.21.4", L"1.21.3", L"1.21.1", L"1.20.6", L"1.20.4", L"1.20.1",
                            L"1.19.4", L"1.19.2", L"1.18.2", L"1.17.1", L"1.16.5", L"1.12.2", L"1.7.10" };
        verCombo->index = 0;
    }
    EnsureVerCombo(verCombo, this);
    RefreshTargets();
    if (results.empty() && !searching) Search();
}

void BrowsePage::Layout(const Rect& a) {
    int pad = 16;
    int x = a.x + pad;
    searchBox->r = { x, a.y + 24, 240, 36 };                    x += 248;
    searchBtn->r = { x, a.y + 24, 80, 36 };                     x += 88;
    loaderCombo->r = { x, a.y + 24, 124, 36 };                  x += 132;
    verCombo->r = { x, a.y + 24, 116, 36 };                     x += 124;
    targetCombo->r = { x, a.y + 24, (std::max)(90, a.Right() - pad - x), 36 };
    int detailW = kBrowseDetailW;
    int listY = a.y + kBrowseListY;
    int listH = a.h - kBrowseListY - 22;
    contentH = (int)results.size() * 74 + 44;      // 末尾留一条"加载更多/已全部"提示
    ClampScroll(listH);
    Rect dr{ a.Right() - pad - detailW, listY, detailW, listH };
    installBtn->r = { dr.x + 20, dr.Bottom() - 56, 130, 38 };
    openDirBtn->r = { dr.x + 158, dr.Bottom() - 56, 138, 38 };
    statusLabel->r = { a.x + pad, a.Bottom() - 4, 500, 22 };
}

static Rect BrRowRect(const Rect& a, int i, int scroll, int listY, int detailW, int pad) {
    return { a.x + pad, listY + i * 74 - scroll, a.w - pad * 2 - detailW - 12, 66 };
}

void BrowsePage::Draw(Gdiplus::Graphics& g, const Rect& a, const Theme& t) {
    int pad = 16, detailW = kBrowseDetailW;
    int listY = a.y + kBrowseListY;
    int listH = a.h - kBrowseListY - 22;

    // 顶部筛选栏标签
    int lx = a.x + pad;
    DrawTextAt(g, L"关键词", Rect{ lx - 2, a.y + 4, 240, 16 }, 11, t.text3, false, 0);                    lx += 248;
    DrawTextAt(g, L"加载器", Rect{ lx, a.y + 4, 124, 16 }, 11, t.text3, false, 0);                        lx += 132;
    DrawTextAt(g, L"版本", Rect{ lx, a.y + 4, 116, 16 }, 11, t.text3, false, 0);                          lx += 124;
    DrawTextAt(g, L"安装到", Rect{ lx, a.y + 4, a.Right() - pad - lx, 16 }, 11, t.text3, false, 0);

    g.SetClip(Gdiplus::Rect(a.x + pad, listY, a.w - pad * 2 - detailW - 12, listH));
    for (size_t i = 0; i < results.size(); i++) {
        Rect rr = BrRowRect(a, (int)i, scroll, listY, detailW, pad);
        if (rr.y > listY + listH || rr.Bottom() < listY) continue;
        bool s = ((int)i == sel);
        FillRoundRect(g, rr, 9, s ? t.accentSoft : (rr.Contains(lastMx, lastMy) ? t.hover : t.card));
        if (!s) DrawRoundRect(g, rr, 9, t.border, 1.0f);
        auto bmp = ImgCache::I().Get(results[i].iconUrl);
        Rect ir{ rr.x + 10, rr.y + 9, 48, 48 };
        if (bmp) DrawImageFit(g, bmp.get(), ir, 8);
        else { FillRoundRect(g, ir, 8, Gdiplus::Color(238, 241, 246)); }
        std::wstring nm = U8ToW(Utf8Trunc(results[i].name, 46));
        DrawTextAt(g, nm, Rect{ rr.x + 68, rr.y + 8, rr.w - 190, 24 }, 13.5f, s ? t.accent : t.text, true, 0);
        std::wstring sm = U8ToW(Utf8Trunc(results[i].summary, 60));
        DrawTextAt(g, sm, Rect{ rr.x + 68, rr.y + 32, rr.w - 190, 20 }, 11.5f, t.text2, false, 0);
        std::wstring dl = L"↓ " + U8ToW(NumSep(results[i].downloads));
        DrawTextAt(g, dl, Rect{ rr.Right() - 168, rr.y + 10, 160, 20 }, 11.5f, t.text2, false, 2);
        if (!results[i].loaders.empty()) {
            std::wstring ld = U8ToW(results[i].loaders[0]);
            DrawBadge(g, t, Rect{ rr.Right() - 168, rr.y + 34, 160, 22 }, ld, t.accentSoft, t.accent);
        }
    }
    // 列表末尾的加载更多提示条（滚到附近自动翻页）
    if (!results.empty()) {
        int moreY = listY + (int)results.size() * 74 - scroll;
        int moreW = a.w - pad * 2 - detailW - 12;
        if (searching)
            DrawTextAt(g, L"正在加载更多...", Rect{ a.x + pad, moreY + 4, moreW, 30 }, 12, t.text3, false, 1);
        else if (CanLoadMore())
            DrawTextAt(g, L"继续下滚加载更多", Rect{ a.x + pad, moreY + 4, moreW, 30 }, 12, t.text3, false, 1);
        else
            DrawTextAt(g, L"— 已显示全部 " + std::to_wstring(results.size()) + L" 个 —",
                Rect{ a.x + pad, moreY + 4, moreW, 30 }, 12, t.text3, false, 1);
    }
    g.ResetClip();
    Rect listR{ a.x + pad, listY, a.w - pad * 2 - detailW - 12, listH };
    {
        // 滚动条画在列表右侧的留白里，避免和右对齐的内容（下载量、徽章）挤在一起
        Rect sbR{ listR.x, listR.y, listR.w + 14, listR.h };
        DrawScrollBar(g, t, sbR, contentH, listH, scroll);
    }
    if (results.empty()) {
        // 空白页以前只有一行灰字，整个页面像没加载完；改成居中的状态说明
        if (searching)
            DrawEmptyState(g, t, listR, L"正在搜索", L"从 Modrinth 拉取匹配结果", true);
        else if (!err.empty())
            DrawEmptyState(g, t, listR, L"搜索失败", U8ToW(err), false);
        else if (!queryStr.empty())
            DrawEmptyState(g, t, listR, L"没有找到相关内容", L"换个关键词，或把「版本」「加载器」筛选项放宽", false);
        else
            DrawEmptyState(g, t, listR, L"想要什么，搜一下", L"也可以直接留空，浏览当前最热门的内容", false);
    }
    // 滚到接近底部时自动翻页：不用点按钮，内容会一直往下续
    if (CanLoadMore()) {
        int max = (std::max)(0, contentH - listH);
        if (scroll >= max - 260) LoadMore();
    }

    // 详情
    Rect dr{ a.Right() - pad - detailW, listY, detailW, listH };
    SectionCard(g, t, dr, L"详细信息");
    if (sel >= 0 && sel < (int)results.size()) {
        MRProject& p = results[sel];
        auto bmp = ImgCache::I().Get(p.iconUrl);
        Rect ir{ dr.x + 20, dr.y + 50, 64, 64 };
        if (bmp) DrawImageFit(g, bmp.get(), ir, 10);
        else FillRoundRect(g, ir, 10, Gdiplus::Color(238, 241, 246));
        DrawTextAt(g, U8ToW(Utf8Trunc(p.name, 30)), Rect{ dr.x + 96, dr.y + 46, dr.w - 116, 24 }, 14, t.text, true, 0);
        std::wstring sub = L"作者 " + U8ToW(p.author.empty() ? std::string("-") : p.author)
            + L"  ·  下载 " + U8ToW(NumSep(p.downloads));
        DrawTextAt(g, sub, Rect{ dr.x + 96, dr.y + 72, dr.w - 116, 20 }, 11.5f, t.text2, false, 0);
        DrawTextAt(g, U8ToW(p.summary), Rect{ dr.x + 20, dr.y + 128, dr.w - 40, 84 }, 12, t.text2, false, 0, true, false);
        // 版本列表
        int vy = dr.y + 226;
        DrawTextAt(g, L"选择版本", Rect{ dr.x + 20, vy, 200, 22 }, 12, t.text2);
        if (loadingVersions) {
            DrawTextAt(g, L"加载中...", Rect{ dr.x + 20, vy + 24, 200, 22 }, 12, t.text2);
        } else if (!versions.empty()) {
            int maxShow = (std::min)((int)versions.size(), 8);
            for (int i = 0; i < maxShow; i++) {
                Rect vr{ dr.x + 20, vy + 24 + i * 26, dr.w - 40, 24 };
                bool s = (i == verIndex);
                FillRoundRect(g, vr, 6, s ? t.accentSoft : Gdiplus::Color(0, 0, 0, 0));
                std::wstring txt = U8ToW(Utf8Trunc(versions[i].name, 26));
                if (!versions[i].gameVersions.empty()) txt += L"  [" + U8ToW(versions[i].gameVersions[0]) + L"]";
                DrawTextAt(g, txt, vr, 11.5f, s ? t.accent : t.text, s, 0);
            }
            // 前置 Mod 标注：显示当前选中版本的 dependencies
            int di = (verIndex >= 0 && verIndex < (int)versions.size()) ? verIndex : 0;
            const auto& deps = versions[di].dependencies;
            if (!deps.empty()) {
                int depY = vy + 28 + maxShow * 26;
                int limitY = dr.Bottom() - 106;   // 不要盖住"安装到"一行
                if (depY < limitY) {
                    std::wstring dtxt = L"\u524d\u7f6e: ";   // 前置:
                    int shown = 0;
                    for (auto& d : deps) {
                        if (d.type == "incompatible") continue;   // 冲突项不当前置展示
                        std::wstring nm = d.fileName.empty() ? U8ToW(d.projectId) : U8ToW(d.fileName);
                        if (!d.type.empty() && d.type != "required") nm += L"(" + U8ToW(d.type) + L")";
                        dtxt += nm + L"  ";
                        if (++shown >= 3) break;
                    }
                    if (deps.size() > 3) dtxt += L"...";
                    DrawTextAt(g, dtxt, Rect{ dr.x + 20, depY, dr.w - 40, 20 }, 11, t.text2, false, 0);
                }
            }
        }
    } else {
        DrawEmptyState(g, t, Rect{ dr.x, dr.y + 40, dr.w, (std::max)(120, dr.h - 170) },
            L"还没有选中项目", L"在左侧列表点一下，这里会显示简介、可选版本和安装按钮", false);
    }
    // 安装目标
    DrawTextAt(g, L"安装到", Rect{ dr.x + 20, dr.Bottom() - 104, 60, 20 }, 11.5f, t.text3, false, 0);
    DrawTextAt(g, InstallDir().wstring(), Rect{ dr.x + 74, dr.Bottom() - 104, dr.w - 94, 20 }, 11.5f, t.text2, false, 0);
    Page::Draw(g, a, t);
    std::wstring st = GetStatus();
    if (!st.empty()) DrawTextAt(g, st, statusLabel->r, 12, t.text2, false, 0);
}

void BrowsePage::Click(int mx, int my) {
    int pad = 16, detailW = kBrowseDetailW;
    int listY = area.y + kBrowseListY;
    int listH = area.h - kBrowseListY - 22;
    for (size_t i = 0; i < results.size(); i++) {
        Rect rr = BrRowRect(area, (int)i, scroll, listY, detailW, pad);
        if (rr.Contains(mx, my) && my >= listY && my < listY + listH) {
            if (sel != (int)i) { sel = (int)i; LoadVersions(); }
            RequestRepaint();
            return;
        }
    }
    // 详情面板里的版本选择
    if (sel >= 0 && sel < (int)results.size() && !versions.empty()) {
        Rect dr{ area.Right() - pad - detailW, listY, detailW, listH };
        int vy = dr.y + 226;
        int maxShow = (std::min)((int)versions.size(), 8);
        for (int i = 0; i < maxShow; i++) {
            Rect vr{ dr.x + 20, vy + 24 + i * 26, dr.w - 40, 24 };
            if (vr.Contains(mx, my)) { verIndex = i; RequestRepaint(); return; }
        }
    }
    Page::Click(mx, my);
}

bool BrowsePage::Wheel(int delta, int mx, int my) {
    if (WheelCombo(delta, mx, my)) return true;      // 下拉展开时先滚弹层
    int detailW = kBrowseDetailW;
    if (mx > area.Right() - 16 - detailW) return false;
    int listH = area.h - kBrowseListY - 22;
    int before = scroll;
    scroll += delta > 0 ? -70 : 70;
    ClampScroll(listH);
    if (scroll != before) RequestRepaint();
    return true;
}

std::shared_ptr<BrowsePage> MakeBrowsePage(MRKind k) {
    auto p = std::make_shared<BrowsePage>();
    p->kind = k;
    p->title = U8ToW(MRKindName(k)) + L"下载";
    p->Build();
    return p;
}

// ==================================================================== 整合包
void ModpackPage::Build() {
    title = L"整合包";
    searchBox = std::make_shared<TextBox>();
    searchBtn = std::make_shared<Button>();
    searchBtn->text = L"搜索";
    searchBtn->kind = BtnKind::Primary;
    verCombo = std::make_shared<ComboBox>();
    verCombo->popupH = 10;
    installBtn = std::make_shared<Button>(); installBtn->text = L"安装整合包"; installBtn->kind = BtnKind::Primary;
    openDirBtn = std::make_shared<Button>(); openDirBtn->text = L"打开目录";
    delBtn = std::make_shared<Button>(); delBtn->text = L"删除"; delBtn->kind = BtnKind::Danger;
    launchBtn = std::make_shared<Button>(); launchBtn->text = L"启动"; launchBtn->kind = BtnKind::Primary;
    statusLabel = std::make_shared<Label>(); statusLabel->size = 12;
    searchBox->value = &queryStr;
    searchBox->onEnter = [this] { Search(); };
    Add(searchBox); Add(searchBtn); Add(verCombo); Add(installBtn);
    Add(openDirBtn); Add(delBtn); Add(launchBtn); Add(statusLabel);

    searchBtn->onClick = [this] { Search(); };
    verCombo->onChange = [this](int) { Search(); };
    installBtn->onClick = [this] {
        if (sel < 0 || sel >= (int)results.size()) { ShowToast(L"请先选择一个整合包"); return; }
        if (versions.empty()) { ShowToast(L"该整合包暂无可下载版本"); return; }
        MRProject p = results[sel];
        MRVersionInfo v = versions[(std::min)((std::max)(0, verIndex), (int)versions.size() - 1)];
        SetStatus(L"开始安装整合包...");
        StartInstallTask("安装整合包 " + p.name, [p, v](TaskCenter::Task::Ptr t) {
            bool ok = MRInstallModpack(p, v, t);
            if (ok) { PostToast(U8ToW("整合包安装完成: " + p.name)); PostUi([] { RequestRepaint(); }); }
            else if (!t->Cancelled()) PostToast(U8ToW("安装失败: " + t->GetStatus()));
            RequestRepaint();
        });
    };
    openDirBtn->onClick = [this] {
        if (instSel >= 0 && instSel < (int)instances.size())
            OpenInExplorer(Settings::I().GameDirPath() / L"instances" / U8ToW(instances[instSel].dir));
    };
    delBtn->onClick = [this] {
        if (instSel < 0 || instSel >= (int)instances.size()) { ShowToast(L"请先选择一个已安装的整合包"); return; }
        std::wstring m = L"确定删除整合包「" + U8ToW(instances[instSel].name) + L"」的全部存档与设置吗？";
        if (MessageBoxW(MainHwnd(), m.c_str(), L"确认删除", MB_YESNO | MB_ICONWARNING) != IDYES) return;
        DeleteInstance(Settings::I().GameDirPath(), instances[instSel].dir);
        RefreshInstances();
        ShowToast(L"已删除");
        RequestRepaint();
    };
    launchBtn->onClick = [this] {
        if (instSel < 0 || instSel >= (int)instances.size()) { ShowToast(L"请先选择一个已安装的整合包"); return; }
        MRInstance in = instances[instSel];
        std::string vd = in.versionDir;
        fs::path vr = Settings::I().GameDirPath();
        fs::path gd = vr / L"instances" / U8ToW(in.dir);
        Settings::I().lastVersion = in.versionDir;
        Settings::I().Save();
        SetStatus(L"正在启动...");
        StartInstallTask("启动 " + in.name, [vd, gd, vr](TaskCenter::Task::Ptr t) {
            std::string e;
            bool ok = LaunchGameEx(vd, gd, vr, e, t);
            if (!ok) { t->SetStatus("启动失败: " + e); t->failed = true; PostToast(U8ToW("启动失败: " + e)); }
            else { t->SetStatus("已启动"); t->SetPercent(100); if (Settings::I().hideAfterLaunch) ShowWindow(MainHwnd(), SW_MINIMIZE); }
        });
    };
}

void ModpackPage::FetchPage(bool reset) {
    int off = reset ? 0 : (int)results.size();
    searching = true;
    if (reset) { sel = -1; versions.clear(); }
    SetStatus(reset ? L"搜索中..." : L"加载更多...");
    std::string q = searchBox->value ? *searchBox->value : std::string();
    std::string mc;
    if (verCombo->index > 0 && verCombo->index < (int)verCombo->items.size()) mc = WToU8(verCombo->items[verCombo->index]);
    RunAsync([this, q, mc, reset, off] {
        std::string e;
        int total = 0;
        auto r = MRSearch(MRKind::Modpack, q, "", mc, e, 30, off, &total);
        PostUi([this, r, e, reset, total] {
            err = e;
            if (reset) results = r;
            else results.insert(results.end(), r.begin(), r.end());
            if (total > 0) totalHits = total;
            searching = false;
            needsLayout = true;             // contentH 必须跟随结果数，否则列表滚不动
            if (reset) sel = -1;
            if (!e.empty()) SetStatus(L"搜索失败: " + U8ToW(e));
            else if (totalHits > (int)results.size()) {
                SetStatus(L"已显示 " + std::to_wstring(results.size()) + L" / "
                    + std::to_wstring(totalHits) + L" 个（继续下滚加载更多）");
            }
            else SetStatus(L"共 " + std::to_wstring(results.size()) + L" 个整合包");
            RequestRepaint();
        });
    });
}

void ModpackPage::Search() { FetchPage(true); }

bool ModpackPage::CanLoadMore() const {
    return !searching && !results.empty() && totalHits > (int)results.size();
}

void ModpackPage::LoadVersions() {
    if (sel < 0 || sel >= (int)results.size()) return;
    loadingVersions = true; versions.clear(); verIndex = 0;
    std::string pid = results[sel].id;
    std::string mc;
    if (verCombo->index > 0 && verCombo->index < (int)verCombo->items.size()) mc = WToU8(verCombo->items[verCombo->index]);
    RunAsync([this, pid, mc] {
        std::string e;
        auto v = MRVersions(pid, "", mc, e);
        PostUi([this, v] { versions = v; verIndex = 0; loadingVersions = false; RequestRepaint(); });
    });
}

void ModpackPage::RefreshInstances() { instances = ScanInstances(Settings::I().GameDirPath()); }

void ModpackPage::OnShow() {
    if (verCombo->items.empty()) {
        verCombo->items = { L"全部版本", L"1.21.4", L"1.21.1", L"1.20.6", L"1.20.4", L"1.20.1",
                            L"1.19.2", L"1.18.2", L"1.16.5", L"1.12.2" };
        verCombo->index = 0;
    }
    EnsureVerCombo(verCombo, this);
    RefreshInstances();
    if (results.empty() && !searching) Search();
}

void ModpackPage::Layout(const Rect& a) {
    int pad = 16;
    searchBox->r = { a.x + pad, a.y + 8, 300, 36 };
    searchBtn->r = { a.x + pad + 308, a.y + 8, 96, 36 };
    verCombo->r = { a.x + pad + 416, a.y + 8, 150, 36 };
    int detailW = 316;
    int listY = a.y + 56;
    int listH = a.h - 56 - 8;
    contentH = (int)results.size() * 74 + 44;      // 末尾留一条"加载更多/已全部"提示
    ClampScroll(listH);
    Rect dr{ a.Right() - pad - detailW, listY, detailW, listH };
    installBtn->r = { dr.x + 20, dr.Bottom() - 56, 150, 38 };
    openDirBtn->r = { dr.x + 178, dr.Bottom() - 56, 118, 38 };
    delBtn->r = { dr.x + 20, dr.Bottom() - 136, 130, 34 };
    launchBtn->r = { dr.x + 166, dr.Bottom() - 136, 130, 34 };
    statusLabel->r = { a.x + pad, a.Bottom() - 4, 500, 22 };
}

void ModpackPage::Draw(Gdiplus::Graphics& g, const Rect& a, const Theme& t) {
    int pad = 16, detailW = 316;
    int listY = a.y + 56;
    int listH = a.h - 56 - 8;
    g.SetClip(Gdiplus::Rect(a.x + pad, listY, a.w - pad * 2 - detailW - 12, listH));
    for (size_t i = 0; i < results.size(); i++) {
        Rect rr = BrRowRect(a, (int)i, scroll, listY, detailW, pad);
        if (rr.y > listY + listH || rr.Bottom() < listY) continue;
        bool s = ((int)i == sel);
        FillRoundRect(g, rr, 9, s ? t.accentSoft : (rr.Contains(lastMx, lastMy) ? t.hover : t.card));
        if (!s) DrawRoundRect(g, rr, 9, t.border, 1.0f);
        auto bmp = ImgCache::I().Get(results[i].iconUrl);
        Rect ir{ rr.x + 10, rr.y + 9, 48, 48 };
        if (bmp) DrawImageFit(g, bmp.get(), ir, 8); else FillRoundRect(g, ir, 8, Gdiplus::Color(238, 241, 246));
        DrawTextAt(g, U8ToW(Utf8Trunc(results[i].name, 46)), Rect{ rr.x + 68, rr.y + 8, rr.w - 190, 24 }, 13.5f, s ? t.accent : t.text, true, 0);
        DrawTextAt(g, U8ToW(Utf8Trunc(results[i].summary, 62)), Rect{ rr.x + 68, rr.y + 32, rr.w - 190, 20 }, 11.5f, t.text2, false, 0);
        DrawTextAt(g, L"↓ " + U8ToW(NumSep(results[i].downloads)), Rect{ rr.Right() - 168, rr.y + 10, 160, 20 }, 11.5f, t.text2, false, 2);
    }
    // 列表末尾的加载更多提示条
    if (!results.empty()) {
        int moreY = listY + (int)results.size() * 74 - scroll;
        int moreW = a.w - pad * 2 - detailW - 12;
        if (searching)
            DrawTextAt(g, L"正在加载更多...", Rect{ a.x + pad, moreY + 4, moreW, 30 }, 12, t.text3, false, 1);
        else if (CanLoadMore())
            DrawTextAt(g, L"继续下滚加载更多", Rect{ a.x + pad, moreY + 4, moreW, 30 }, 12, t.text3, false, 1);
        else
            DrawTextAt(g, L"— 已显示全部 " + std::to_wstring(results.size()) + L" 个 —",
                Rect{ a.x + pad, moreY + 4, moreW, 30 }, 12, t.text3, false, 1);
    }
    g.ResetClip();
    Rect listR{ a.x + pad, listY, a.w - pad * 2 - detailW - 12, listH };
    {
        // 滚动条画在列表右侧的留白里，避免和右对齐的内容（下载量、徽章）挤在一起
        Rect sbR{ listR.x, listR.y, listR.w + 14, listR.h };
        DrawScrollBar(g, t, sbR, contentH, listH, scroll);
    }
    if (results.empty()) {
        if (searching)
            DrawEmptyState(g, t, listR, mode == 1 ? L"正在读取已安装的整合包" : L"正在搜索整合包",
                L"从 Modrinth 拉取匹配结果", true);
        else if (!err.empty())
            DrawEmptyState(g, t, listR, L"搜索失败", U8ToW(err), false);
        else if (mode == 1)
            DrawEmptyState(g, t, listR, L"还没有已安装的整合包", L"在「在线搜索」里挑一个装上，就会出现在这里", false);
        else if (!queryStr.empty())
            DrawEmptyState(g, t, listR, L"没有找到相关整合包", L"换个关键词，或把「版本」筛选项放宽", false);
        else
            DrawEmptyState(g, t, listR, L"想玩什么整合包", L"也可以直接留空，浏览当前最受欢迎的整合包", false);
    }
    // 滚到接近底部时自动翻页
    if (CanLoadMore()) {
        int max = (std::max)(0, contentH - listH);
        if (scroll >= max - 260) LoadMore();
    }

    Rect dr{ a.Right() - pad - detailW, listY, detailW, listH };
    SectionCard(g, t, dr, L"整合包详情");
    if (sel >= 0 && sel < (int)results.size()) {
        MRProject& p = results[sel];
        auto bmp = ImgCache::I().Get(p.iconUrl);
        Rect ir{ dr.x + 20, dr.y + 50, 56, 56 };
        if (bmp) DrawImageFit(g, bmp.get(), ir, 10); else FillRoundRect(g, ir, 10, Gdiplus::Color(238, 241, 246));
        DrawTextAt(g, U8ToW(Utf8Trunc(p.name, 26)), Rect{ dr.x + 88, dr.y + 46, dr.w - 108, 22 }, 13.5f, t.text, true, 0);
        DrawTextAt(g, L"下载 " + U8ToW(NumSep(p.downloads)), Rect{ dr.x + 88, dr.y + 72, dr.w - 108, 20 }, 11.5f, t.text2);
        DrawTextAt(g, U8ToW(p.summary), Rect{ dr.x + 20, dr.y + 118, dr.w - 40, 66 }, 12, t.text2, false, 0, true, false);
        int vy = dr.y + 190;
        DrawTextAt(g, L"可用版本", Rect{ dr.x + 20, vy, 200, 22 }, 12, t.text2);
        if (loadingVersions) DrawTextAt(g, L"加载中...", Rect{ dr.x + 20, vy + 24, 200, 22 }, 12, t.text2);
        else if (!versions.empty()) {
            int maxShow = (std::min)((int)versions.size(), 6);
            for (int i = 0; i < maxShow; i++) {
                Rect vr{ dr.x + 20, vy + 24 + i * 26, dr.w - 40, 24 };
                bool s = (i == verIndex);
                FillRoundRect(g, vr, 6, s ? t.accentSoft : Gdiplus::Color(0, 0, 0, 0));
                std::wstring txt = U8ToW(Utf8Trunc(versions[i].name, 24));
                if (!versions[i].gameVersions.empty()) txt += L"  [" + U8ToW(versions[i].gameVersions[0]) + L"]";
                DrawTextAt(g, txt, vr, 11.5f, s ? t.accent : t.text, s, 0);
            }
        }
    } else {
        DrawTextAt(g, L"在左侧点击一个整合包查看详情", Rect{ dr.x + 20, dr.y + 60, dr.w - 40, 40 }, 12.5f, t.text3, false, 1);
    }

    // 已安装列表（底部）
    int instY = dr.y + 380;
    if (instY + 30 < dr.Bottom() - 150) {
        DrawTextAt(g, L"已安装的整合包", Rect{ dr.x + 20, instY, 240, 22 }, 12, t.text2);
        int n = (int)instances.size();
        int show = (std::min)(n, 5);
        for (int i = 0; i < show; i++) {
            Rect ir2{ dr.x + 20, instY + 26 + i * 30, dr.w - 40, 26 };
            bool s = (i == instSel);
            FillRoundRect(g, ir2, 6, s ? t.accentSoft : Gdiplus::Color(0, 0, 0, 0));
            std::wstring txt = U8ToW(Utf8Trunc(instances[i].name, 22)) + L"  " + U8ToW(instances[i].mcVersion);
            DrawTextAt(g, txt, ir2, 11.5f, s ? t.accent : t.text, s, 0);
        }
        if (n == 0) DrawTextAt(g, L"还没有安装任何整合包", Rect{ dr.x + 20, instY + 26, dr.w - 40, 24 }, 11.5f, t.text3);
    }

    Page::Draw(g, a, t);
    std::wstring st = GetStatus();
    if (!st.empty()) DrawTextAt(g, st, statusLabel->r, 12, t.text2, false, 0);
}

void ModpackPage::Click(int mx, int my) {
    int pad = 16, detailW = 316;
    int listY = area.y + 56;
    int listH = area.h - 56 - 8;
    for (size_t i = 0; i < results.size(); i++) {
        Rect rr = BrRowRect(area, (int)i, scroll, listY, detailW, pad);
        if (rr.Contains(mx, my) && my >= listY && my < listY + listH) {
            if (sel != (int)i) { sel = (int)i; LoadVersions(); }
            RequestRepaint();
            return;
        }
    }
    Rect dr{ area.Right() - pad - detailW, listY, detailW, listH };
    if (sel >= 0 && sel < (int)results.size() && !versions.empty()) {
        int vy = dr.y + 190;
        int maxShow = (std::min)((int)versions.size(), 6);
        for (int i = 0; i < maxShow; i++) {
            Rect vr{ dr.x + 20, vy + 24 + i * 26, dr.w - 40, 24 };
            if (vr.Contains(mx, my)) { verIndex = i; RequestRepaint(); return; }
        }
    }
    int instY = dr.y + 380;
    for (int i = 0; i < (int)instances.size() && i < 5; i++) {
        Rect ir2{ dr.x + 20, instY + 26 + i * 30, dr.w - 40, 26 };
        if (ir2.Contains(mx, my)) { instSel = i; RequestRepaint(); return; }
    }
    Page::Click(mx, my);
}

bool ModpackPage::Wheel(int delta, int mx, int my) {
    if (WheelCombo(delta, mx, my)) return true;      // 下拉展开时先滚弹层
    int detailW = 316;
    if (mx > area.Right() - 16 - detailW) return false;
    int listH = area.h - 56 - 8;
    int before = scroll;
    scroll += delta > 0 ? -70 : 70;
    ClampScroll(listH);
    if (scroll != before) RequestRepaint();
    return true;
}

std::shared_ptr<ModpackPage> MakeModpackPage() {
    auto p = std::make_shared<ModpackPage>();
    p->Build();
    return p;
}

// ==================================================================== 版本隔离
static const int kIsoRowH = 46;
static const int kIsoLeftW = 360;
static bool ApplyIsoState(IsolatePage* p, IsolateState st);

// 当前选中版本「实际生效」的数据目录：
//   整合包   -> instances/xxx
//   已隔离   -> versions/xxx
//   未隔离   -> 公共游戏目录
static fs::path IsoDirOf(const IsolatePage* p) {
    if (p->sel < 0 || p->sel >= (int)p->items.size()) return fs::path();
    const IsolateItem& it = p->items[p->sel];
    fs::path gd = Settings::I().GameDirPath();
    if (it.isInstance) return gd / L"instances" / U8ToW(it.instanceDir);
    return it.isolated ? VersionFolder(gd, it.versionDir) : gd;
}

void IsolatePage::Build() {
    title = L"版本隔离";
    globalBox = std::make_shared<CheckBox>();
    globalBox->text = L"新安装的版本默认开启隔离";
    globalBox->value = &Settings::I().versionIsolation;
    globalBox->onChange = [this](bool) {
        Settings::I().Save();
        Refresh();
        ShowToast(Settings::I().versionIsolation ? L"已开启全局版本隔离" : L"已关闭全局版本隔离");
        RequestRepaint();
    };
    auto mk = [](const wchar_t* s, BtnKind k) {
        auto b = std::make_shared<Button>();
        b->text = s; b->kind = k; b->size = 12.5f; return b;
    };
    onBtn = mk(L"开启隔离", BtnKind::Primary);
    offBtn = mk(L"关闭隔离", BtnKind::Normal);
    inheritBtn = mk(L"跟随全局", BtnKind::Normal);
    moveInBtn = mk(L"公共 → 版本（移动）", BtnKind::Normal);
    copyInBtn = mk(L"公共 → 版本（复制）", BtnKind::Normal);
    moveOutBtn = mk(L"版本 → 公共（移动）", BtnKind::Normal);
    copyOutBtn = mk(L"版本 → 公共（复制）", BtnKind::Normal);
    openIsoBtn = mk(L"打开数据目录", BtnKind::Normal);
    openCommonBtn = mk(L"打开公共目录", BtnKind::Normal);
    refreshBtn = mk(L"刷新", BtnKind::Normal);
    statusLabel = std::make_shared<Label>(); statusLabel->size = 12;

    Add(globalBox); Add(onBtn); Add(offBtn); Add(inheritBtn);
    Add(moveInBtn); Add(copyInBtn); Add(moveOutBtn); Add(copyOutBtn);
    Add(openIsoBtn); Add(openCommonBtn); Add(refreshBtn); Add(statusLabel);

    onBtn->onClick = [this] { ApplyIsoState(this, IsolateState::On); };
    offBtn->onClick = [this] { ApplyIsoState(this, IsolateState::Off); };
    inheritBtn->onClick = [this] { ApplyIsoState(this, IsolateState::Inherit); };
    moveInBtn->onClick = [this] { DoMigrate(true, true); };
    copyInBtn->onClick = [this] { DoMigrate(true, false); };
    moveOutBtn->onClick = [this] { DoMigrate(false, true); };
    copyOutBtn->onClick = [this] { DoMigrate(false, false); };
    openIsoBtn->onClick = [this] {
        fs::path d = IsoDirOf(this);
        if (d.empty()) { ShowToast(L"请先选择一个版本"); return; }
        MakeDirs(d);
        OpenInExplorer(d);
    };
    openCommonBtn->onClick = [] { OpenInExplorer(Settings::I().GameDirPath()); };
    refreshBtn->onClick = [this] { Refresh(); LoadStat(); RequestRepaint(); };
}

// 切换版本隔离状态
static bool ApplyIsoState(IsolatePage* p, IsolateState st) {
    if (p->sel < 0 || p->sel >= (int)p->items.size()) { ShowToast(L"请先选择一个版本"); return false; }
    IsolateItem it = p->items[p->sel];
    if (it.isInstance) { ShowToast(L"整合包本身使用独立目录，无需额外设置"); return false; }
    fs::path gd = Settings::I().GameDirPath();
    if (!SetIsolateState(gd, it.versionDir, st)) { ShowToast(L"写入版本配置失败"); return false; }
    p->Refresh();
    p->LoadStat();
    ShowToast(st == IsolateState::On ? L"已开启隔离" : (st == IsolateState::Off ? L"已关闭隔离" : L"已改为跟随全局设置"));
    RequestRepaint();
    return true;
}

void IsolatePage::Refresh() {
    fs::path gd = Settings::I().GameDirPath();
    std::string keep;
    bool had = (sel >= 0 && sel < (int)items.size());
    if (had) keep = items[sel].versionDir + "|" + (items[sel].isInstance ? "i" : "v");
    items.clear();
    for (auto& v : ScanLocalVersions(gd)) {
        IsolateItem it;
        it.name = v.id;
        it.versionDir = v.dir;
        it.kind = v.modded ? "模组" : (v.type == "snapshot" ? "快照" : "原版");
        it.isolated = IsolateEffective(gd, v.dir);
        it.forced = GetIsolateState(gd, v.dir) != IsolateState::Inherit;
        items.push_back(it);
    }
    for (auto& in : ScanInstances(gd)) {
        IsolateItem it;
        it.name = in.name;
        it.versionDir = in.versionDir;
        it.kind = "整合包";
        it.isInstance = true;
        it.isolated = true;
        it.forced = true;
        it.instanceDir = in.dir;
        items.push_back(it);
    }
    int idx = 0;
    if (had) {
        for (size_t i = 0; i < items.size(); i++) {
            std::string key = items[i].versionDir + "|" + (items[i].isInstance ? "i" : "v");
            if (key == keep) { idx = (int)i; break; }
        }
    }
    sel = items.empty() ? -1 : idx;
}

void IsolatePage::LoadStat() {
    fs::path dir = IsoDirOf(this);
    stat = IsolateStat();
    if (dir.empty()) { statBusy = false; return; }
    statBusy = true;
    RunAsync([this, dir] {
        IsolateStat st = StatIsolateDir(dir);
        PostUi([this, st, dir] {
            if (IsoDirOf(this) != dir) return;   // 期间已切换到别的版本，丢弃过期结果
            stat = st;
            statBusy = false;
            RequestRepaint();
        });
    });
}

void IsolatePage::DoMigrate(bool toIsolate, bool move) {
    if (sel < 0 || sel >= (int)items.size()) { ShowToast(L"请先选择一个版本"); return; }
    IsolateItem it = items[sel];
    if (it.isInstance) { ShowToast(L"整合包的数据已在自己的目录中，无需迁移"); return; }
    fs::path gd = Settings::I().GameDirPath();
    fs::path iso = VersionFolder(gd, it.versionDir);
    std::wstring src = (toIsolate ? gd : iso).wstring();
    std::wstring dst = (toIsolate ? iso : gd).wstring();
    std::wstring verb = move ? L"移动" : L"复制";
    std::wstring msg = L"确定要把游戏数据" + verb + L"吗？\n\n来源：\n" + src + L"\n目标：\n" + dst
        + L"\n\n包含：存档、Mod、配置、材质包、光影、截图、日志等。\n目标位置已存在的同名内容会保留不动。\n"
        + (move ? L"「移动」后原位置将不再保留这些数据。" : L"「复制」会额外占用磁盘空间，但保留原位置的内容。");
    if (MessageBoxW(MainHwnd(), msg.c_str(), L"迁移游戏数据", MB_YESNO | MB_ICONQUESTION) != IDYES) return;

    std::string vd = it.versionDir, nm = it.name;
    fs::path gameRoot = gd;                 // 在 UI 线程取好，避免工作线程读设置
    SetStatus(L"正在" + verb + L"数据...");
    StartInstallTask("迁移 " + nm, [vd, gameRoot, toIsolate, move, verb](TaskCenter::Task::Ptr t) {
        MigrateResult r = MigrateIsolate(gameRoot, vd, toIsolate, move, t);
        std::wstring tip;
        if (t->Cancelled()) tip = L"已取消";
        else if (r.done || r.skipped) {
            tip = L"完成：" + std::to_wstring(r.done) + L" 项已" + verb
                + L"，跳过 " + std::to_wstring(r.skipped) + L" 项"
                + (r.failed ? (L"，失败 " + std::to_wstring(r.failed) + L" 项") : L"");
            if (!r.err.empty()) tip += L"\n" + U8ToW(r.err);
        } else {
            tip = L"没有可" + verb + L"的内容" + (r.err.empty() ? L"" : (L"\n" + U8ToW(r.err)));
        }
        PostToast(tip);
        PostUi([tip] { RequestRepaint(); });
    });
}

void IsolatePage::OnShow() { Refresh(); LoadStat(); }

void IsolatePage::Layout(const Rect& a) {
    int pad = 16;
    Rect left{ a.x + pad, a.y + 8, kIsoLeftW, a.h - 16 };
    Rect right{ a.x + pad * 2 + kIsoLeftW, a.y + 8, a.w - pad * 3 - kIsoLeftW, a.h - 16 };
    globalBox->r = { right.x + 24, right.y + 52, right.w - 48, 24 };
    statusLabel->r = { right.x + 24, right.y + 84, right.w - 48, 22 };

    int inner = (std::max)(120, right.w - 48);
    int bw3 = (std::max)(56, (inner - 24) / 3);
    int bw2 = (std::max)(56, (inner - 12) / 2);
    int x0 = right.x + 24;
    int gap = 12;
    int y1 = right.Bottom() - 176, y2 = right.Bottom() - 134;
    int y3 = right.Bottom() - 92, y4 = right.Bottom() - 50;
    onBtn->r = { x0, y1, bw3, 34 };
    offBtn->r = { x0 + bw3 + gap, y1, bw3, 34 };
    inheritBtn->r = { x0 + (bw3 + gap) * 2, y1, bw3, 34 };
    moveInBtn->r = { x0, y2, bw2, 34 };
    copyInBtn->r = { x0 + bw2 + gap, y2, bw2, 34 };
    moveOutBtn->r = { x0, y3, bw2, 34 };
    copyOutBtn->r = { x0 + bw2 + gap, y3, bw2, 34 };
    openIsoBtn->r = { x0, y4, bw3, 34 };
    openCommonBtn->r = { x0 + bw3 + gap, y4, bw3, 34 };
    refreshBtn->r = { x0 + (bw3 + gap) * 2, y4, bw3, 34 };

    int listH = (std::max)(0, left.h - 56);
    contentH = (int)items.size() * (kIsoRowH + 6);
    ClampScroll(listH);
}

static Rect IsoRowRect(const Rect& left, int i, int scroll) {
    return { left.x + 14, left.y + 50 + i * (kIsoRowH + 6) - scroll, left.w - 28, kIsoRowH };
}

void IsolatePage::Draw(Gdiplus::Graphics& g, const Rect& a, const Theme& t) {
    int pad = 16;
    Rect left{ a.x + pad, a.y + 8, kIsoLeftW, a.h - 16 };
    Rect right{ a.x + pad * 2 + kIsoLeftW, a.y + 8, a.w - pad * 3 - kIsoLeftW, a.h - 16 };
    SectionCard(g, t, left, L"版本列表（" + std::to_wstring(items.size()) + L"）");
    SectionCard(g, t, right, L"版本隔离");

    // ---- 左：列表
    int listH = (std::max)(0, left.h - 56);
    g.SetClip(Gdiplus::Rect(left.x + 2, left.y + 46, left.w - 4, listH + 8));
    for (int i = 0; i < (int)items.size(); i++) {
        Rect rr = IsoRowRect(left, i, scroll);
        if (rr.y > left.Bottom() || rr.Bottom() < left.y) continue;
        bool s = (i == sel);
        FillRoundRect(g, rr, 8, s ? t.accentSoft : (rr.Contains(lastMx, lastMy) ? t.hover : Gdiplus::Color(0, 0, 0, 0)));
        DrawTextAt(g, U8ToW(Utf8Trunc(items[i].name, 26)), Rect{ rr.x + 12, rr.y + 2, rr.w - 130, 24 }, 13, s ? t.accent : t.text, s, 0);
        std::wstring sub = U8ToW(items[i].kind);
        if (items[i].forced && !items[i].isInstance) sub += L" · 单独设置";
        DrawTextAt(g, sub, Rect{ rr.x + 12, rr.y + 22, rr.w - 130, 18 }, 11, t.text3, false, 0);
        Rect badge{ rr.Right() - 100, rr.y + 11, 88, 24 };
        if (items[i].isolated)
            DrawBadge(g, t, badge, items[i].isInstance ? L"独立目录" : L"已隔离",
                Gdiplus::Color(232, 248, 238), Gdiplus::Color(28, 145, 88));
        else
            DrawBadge(g, t, badge, L"共享", Gdiplus::Color(240, 242, 246), Gdiplus::Color(130, 138, 150));
    }
    g.ResetClip();
    Rect listR{ left.x + 2, left.y + 46, left.w - 4, listH };
    {
        // 滚动条画在列表右侧的留白里，避免和右对齐的内容（下载量、徽章）挤在一起
        Rect sbR{ listR.x, listR.y, listR.w + 14, listR.h };
        DrawScrollBar(g, t, sbR, contentH, listH, scroll);
    }
    if (items.empty())
        DrawEmptyState(g, t, listR, L"还没有安装任何版本",
            L"先在「下载」页装一个原版或整合包，再来这里分配独立目录", false);

    // ---- 右：详情
    DrawTextAt(g, L"全局设置", Rect{ right.x + 24, right.y + 26, 200, 22 }, 12.5f, t.text2);
    Page::Draw(g, a, t);

    int ty = right.y + 120;
    if (sel >= 0 && sel < (int)items.size()) {
        IsolateItem& it = items[sel];
        fs::path iso = IsoDirOf(this);
        DrawTextAt(g, U8ToW(Utf8Trunc(it.name, 40)), Rect{ right.x + 24, ty, right.w - 48, 26 }, 16, t.text, true, 0);
        Rect badge{ right.Right() - 124, ty + 2, 100, 24 };
        if (it.isolated)
            DrawBadge(g, t, badge, it.isInstance ? L"独立目录" : L"已隔离", Gdiplus::Color(232, 248, 238), Gdiplus::Color(28, 145, 88));
        else
            DrawBadge(g, t, badge, L"共享目录", Gdiplus::Color(240, 242, 246), Gdiplus::Color(130, 138, 150));

        std::wstring lab = it.isInstance ? L"实例目录" : L"数据目录";
        DrawTextAt(g, lab, Rect{ right.x + 24, ty + 36, 80, 22 }, 12, t.text3, false, 0);
        DrawTextAt(g, iso.wstring(), Rect{ right.x + 104, ty + 36, right.w - 128, 22 }, 11.5f, t.text2, false, 0, false, true);

        if (statBusy) {
            DrawTextAt(g, L"正在统计...", Rect{ right.x + 24, ty + 66, 260, 22 }, 12, t.text3, false, 0);
        } else if (!stat.exists) {
            DrawTextAt(g, L"该目录还没有内容，启动一次游戏后会自动生成",
                Rect{ right.x + 24, ty + 66, right.w - 48, 22 }, 12, t.text3, false, 0);
        } else {
            std::wstring info = L"存档 " + std::to_wstring(stat.saves)
                + L"    Mod " + std::to_wstring(stat.mods)
                + L"    材质包 " + std::to_wstring(stat.resourcepacks)
                + L"    光影 " + std::to_wstring(stat.shaders);
            DrawTextAt(g, info, Rect{ right.x + 24, ty + 66, right.w - 48, 22 }, 12, t.text, false, 0);
            std::wstring info2 = L"配置目录 " + std::to_wstring(stat.configs)
                + L"    其它 " + std::to_wstring(stat.others)
                + L"    占用 " + U8ToW(SizeStr(stat.bytes));
            DrawTextAt(g, info2, Rect{ right.x + 24, ty + 88, right.w - 48, 22 }, 12, t.text2, false, 0);
        }
        std::wstring tip = it.isInstance
            ? L"整合包始终使用自己的独立目录。"
            : (it.forced
                ? L"该版本已单独设置，不随全局开关变化。"
                : (it.isolated
                    ? L"该版本跟随全局设置：使用自己的目录，与其它版本互不影响。"
                    : L"该版本跟随全局设置：与其它版本共用公共目录。"));
        DrawTextAt(g, tip, Rect{ right.x + 24, ty + 118, right.w - 48, 44 }, 11.5f, t.text3, false, 0, true, false);
    } else {
        DrawTextAt(g, L"请在左侧选择一个版本", Rect{ right.x + 24, ty, right.w - 48, 30 }, 13, t.text3, false, 0);
    }

    std::wstring st = GetStatus();
    if (!st.empty()) DrawTextAt(g, st, statusLabel->r, 12, t.text2, false, 0);
}

void IsolatePage::Click(int mx, int my) {
    int pad = 16;
    Rect left{ area.x + pad, area.y + 8, kIsoLeftW, area.h - 16 };
    int listH = (std::max)(0, left.h - 56);
    for (int i = 0; i < (int)items.size(); i++) {
        Rect rr = IsoRowRect(left, i, scroll);
        if (rr.Contains(mx, my) && my >= left.y + 46 && my < left.y + 46 + listH) {
            if (sel != i) { sel = i; LoadStat(); }
            RequestRepaint();
            return;
        }
    }
    Page::Click(mx, my);
}

bool IsolatePage::Wheel(int delta, int mx, int) {
    int pad = 16;
    if (mx > area.x + pad + kIsoLeftW) return false;
    int listH = (std::max)(0, area.h - 72);
    int before = scroll;
    scroll += delta > 0 ? -52 : 52;
    ClampScroll(listH);
    if (scroll != before) RequestRepaint();
    return true;
}

std::shared_ptr<IsolatePage> MakeIsolatePage() {
    auto p = std::make_shared<IsolatePage>();
    p->Build();
    return p;
}

// ==================================================================== 设置
void SettingsPage::Build() {
    title = L"设置";
    Settings& s = Settings::I();
    // 设置项太多，一屏塞不下（窗口矮时会被状态栏切掉）。分成 5 类，
    // 每类只占一小块，任何窗口高度都能完整显示，不用滚动。
    tabs = std::make_shared<TabBar>();
    tabs->tabs = { L"常规", L"外观", L"性能", L"网络", L"高级" };
    tabs->index = 0;
    tabs->onChange = [this](int) { ApplyTab(); needsLayout = true; RequestRepaint(); };
    dirBox = std::make_shared<TextBox>(); dirBox->value = &s.gameDir;
    javaBox = std::make_shared<TextBox>(); javaBox->value = &s.javaPath;
    nameBox = std::make_shared<TextBox>(); nameBox->value = &s.playerName;
    jvmBox = std::make_shared<TextBox>(); jvmBox->value = &s.jvmExtraArgs;
    wBox = std::make_shared<TextBox>();
    hBox = std::make_shared<TextBox>();
    srcCombo = std::make_shared<ComboBox>();
    srcCombo->items = { L"官方源（Mojang / Modrinth）", L"BMCLAPI 镜像（国内加速，失败自动回退）" };
    srcCombo->index = s.downloadSource;
    threadCombo = std::make_shared<ComboBox>();
    threadCombo->items = { L"8", L"16", L"24", L"32", L"48", L"64" };
    threadCombo->index = 3;
    chunkCombo = std::make_shared<ComboBox>();
    chunkCombo->items = { L"1（不分片）", L"2", L"4", L"8", L"16" };
    chunkCombo->index = 2;
    chunkCombo->popupH = 5;
    themeCombo = std::make_shared<ComboBox>();
    themeCombo->items = { L"经典蓝", L"雅致紫", L"清新绿", L"活力橙", L"热情红", L"静谧青" };
    themeCombo->index = s.theme;
    scaleCombo = std::make_shared<ComboBox>();
    scaleCombo->items = { L"100%（默认）", L"125%（较大）", L"150%（特大）" };
    scaleCombo->popupH = 3;
    memCombo = std::make_shared<ComboBox>();
    memCombo->items = { L"2 GB", L"3 GB", L"4 GB", L"6 GB", L"8 GB", L"12 GB", L"16 GB" };
    memCombo->index = 2;
    autoJava = std::make_shared<CheckBox>(); autoJava->text = L"自动检测 Java（推荐）"; autoJava->value = &s.autoJava;
    autoDlJava = std::make_shared<CheckBox>(); autoDlJava->text = L"缺失 Java 时自动下载"; autoDlJava->value = &s.autoDownloadJava;
    autoMem = std::make_shared<CheckBox>(); autoMem->text = L"自动分配内存"; autoMem->value = &s.autoMemory;
    fullscreen = std::make_shared<CheckBox>(); fullscreen->text = L"全屏启动"; fullscreen->value = &s.fullscreen;
    hideLauncher = std::make_shared<CheckBox>(); hideLauncher->text = L"启动游戏后最小化启动器"; hideLauncher->value = &s.hideAfterLaunch;
    glassBox = std::make_shared<CheckBox>();
    glassBox->text = L"液态玻璃界面（实验性）"; glassBox->value = &s.liquidGlass;
    isoBox = std::make_shared<CheckBox>();
    isoBox->text = L"版本隔离：各版本使用独立的存档 / Mod 目录";
    isoBox->value = &s.versionIsolation;
    useProxyBox = std::make_shared<CheckBox>();
    useProxyBox->text = L"使用 HTTP 代理下载";
    useProxyBox->value = &s.useProxy;
    proxyBox = std::make_shared<TextBox>();
    proxyBox->value = &s.proxyServer;
    browseDir = std::make_shared<Button>(); browseDir->text = L"浏览...";
    browseJava = std::make_shared<Button>(); browseJava->text = L"浏览...";
    saveBtn = std::make_shared<Button>(); saveBtn->text = L"保存设置"; saveBtn->kind = BtnKind::Primary; saveBtn->size = 14;
    logBtn = std::make_shared<Button>(); logBtn->text = L"打开日志目录";
    cfgBtn = std::make_shared<Button>(); cfgBtn->text = L"打开配置目录";
    openDirBtn = std::make_shared<Button>(); openDirBtn->text = L"打开游戏目录";
    infoLabel = std::make_shared<Label>(); infoLabel->size = 12;

    Add(dirBox); Add(javaBox); Add(nameBox); Add(jvmBox); Add(wBox); Add(hBox);
    Add(srcCombo); Add(threadCombo); Add(chunkCombo); Add(themeCombo); Add(memCombo); Add(scaleCombo);
    Add(autoJava); Add(autoDlJava); Add(autoMem); Add(fullscreen); Add(hideLauncher); Add(isoBox); Add(glassBox);
    Add(useProxyBox); Add(proxyBox);
    Add(browseDir); Add(browseJava); Add(saveBtn); Add(openDirBtn); Add(infoLabel);
    Add(logBtn); Add(cfgBtn);
    Add(tabs);
    logBtn->onClick = [] { OpenInExplorer(Settings::I().GameDirPath() / L"logs"); };
    cfgBtn->onClick = [] { OpenInExplorer(RoamingDir() / L"LightCraft"); };

    browseDir->onClick = [this] {
        std::string d = BrowseFolder(MainHwnd(), L"选择游戏目录", Settings::I().GameDirPath());
        if (!d.empty()) { Settings::I().gameDir = d; Settings::I().Save(); RequestRepaint(); }
    };
    browseJava->onClick = [this] {
        std::string f = BrowseFile(MainHwnd(), L"javaw.exe\0javaw.exe\0所有文件\0*.*\0", fs::path(U8ToW(Settings::I().javaPath)).parent_path());
        if (!f.empty()) { Settings::I().javaPath = f; Settings::I().autoJava = false; Settings::I().Save(); RequestRepaint(); }
    };
    saveBtn->onClick = [this] {
        Settings& st = Settings::I();
        if (wBox->value) st.winWidth = atoi(wBox->value->c_str());
        if (hBox->value) st.winHeight = atoi(hBox->value->c_str());
        st.downloadSource = srcCombo->index < 0 ? 0 : srcCombo->index;
        st.theme = themeCombo->index < 0 ? 0 : themeCombo->index;
        if (threadCombo->index >= 0) st.downloadThreads = atoi(WToU8(threadCombo->items[threadCombo->index]).c_str());
        if (chunkCombo->index >= 0) {
            static int chv[] = { 1, 2, 4, 8, 16 };
            st.chunkThreads = chv[(std::min)(4, (std::max)(0, chunkCombo->index))];
        }
        if (memCombo->index >= 0) {
            static int mb[] = { 2048, 3072, 4096, 6144, 8192, 12288, 16384 };
            st.maxMemMb = mb[(std::min)(6, (std::max)(0, memCombo->index))];
            st.minMemMb = (std::min)(512, st.maxMemMb / 2);
        }
        st.Save();
        ShowToast(L"设置已保存");
        RequestRepaint();
    };
    openDirBtn->onClick = [] { OpenInExplorer(Settings::I().GameDirPath()); };
    themeCombo->onChange = [](int i) { Settings::I().theme = i; Settings::I().Save(); RequestRepaint(); };
    scaleCombo->onChange = [](int i) {
        Settings& st = Settings::I();
        st.uiScalePct = (i == 1) ? 125 : (i == 2) ? 150 : 100;
        st.Save();
        ApplyUiScale();
    };
    useProxyBox->onChange = [](bool) {
        Settings::I().Save();
        ShowToast(L"代理设置将在下次下载时生效");
    };
    autoJava->onChange = [](bool) { Settings::I().Save(); };
    autoDlJava->onChange = [](bool) { Settings::I().Save(); };
    autoMem->onChange = [](bool) { Settings::I().Save(); };
    fullscreen->onChange = [](bool) { Settings::I().Save(); };
    hideLauncher->onChange = [](bool) { Settings::I().Save(); };
    glassBox->onChange = [](bool on) {
        Settings::I().Save();
        SetLiquidGlass(on);
        ShowToast(on ? L"液态玻璃已开启（实验性），重绘开销略增"
                     : L"液态玻璃已关闭");
        RequestRepaint();
    };
    isoBox->onChange = [](bool on) {
        Settings::I().Save();
        ShowToast(on ? L"已开启全局版本隔离，可在「版本隔离」页面迁移已有数据"
                     : L"已关闭全局版本隔离，新版本将共用公共目录");
        RequestRepaint();
    };
    srcCombo->onChange = [](int i) { Settings::I().downloadSource = i; Settings::I().Save(); };
}

void SettingsPage::OnShow() {
    Settings& s = Settings::I();
    wStr = std::to_string(s.winWidth);
    hStr = std::to_string(s.winHeight);
    wBox->value = &wStr;
    hBox->value = &hStr;
    memCombo->enabled = !s.autoMemory;
    srcCombo->index = s.downloadSource;
    themeCombo->index = s.theme;
    scaleCombo->index = (s.uiScalePct == 125) ? 1 : (s.uiScalePct == 150) ? 2 : 0;
    {
        int v = s.chunkThreads;
        int ci = 0;
        if (v >= 16) ci = 4; else if (v >= 8) ci = 3; else if (v >= 4) ci = 2; else if (v >= 2) ci = 1;
        chunkCombo->index = ci;
    }
    std::wstring j = U8ToW(s.EffectiveJava());
    if (j.empty()) j = L"未找到 Java，请点右侧「浏览」手动指定";
    infoLabel->text = L"当前使用: " + EllipsisMiddle(j, 34, 26);
    ApplyTab();
}

void SettingsPage::ApplyTab() {
    int i = tabs ? tabs->index : 0;
    bool t0 = (i == 0), t1 = (i == 1), t2 = (i == 2), t3 = (i == 3), t4 = (i == 4);
    dirBox->visible = t0; browseDir->visible = t0;
    nameBox->visible = t0;
    javaBox->visible = t0; browseJava->visible = t0; autoJava->visible = t0; autoDlJava->visible = t0; infoLabel->visible = t0;
    scaleCombo->visible = t1; fullscreen->visible = t1; hideLauncher->visible = t1; glassBox->visible = t1;
    themeCombo->visible = false;          // 外观页改用色块，下拉只是保存用的数据源
    autoMem->visible = t2; memCombo->visible = t2;
    wBox->visible = t2; hBox->visible = t2;
    threadCombo->visible = t2; chunkCombo->visible = t2; jvmBox->visible = t2;
    srcCombo->visible = t3; useProxyBox->visible = t3; proxyBox->visible = t3;
    isoBox->visible = t4;
    logBtn->visible = t4; cfgBtn->visible = t4;
}

// 设置页统一栅格：标签在左、控件在右，行高按卡片高度均分，
// 这样在 560 高的最小窗口里也不会溢出到状态栏下面。
static void SetRowGeom(const Rect& card, int rows, int& top, int& step, int& lx, int& fx, int& fw) {
    top = card.y + 46;
    int avail = card.h - 46 - 22;
    step = avail / (rows < 1 ? 1 : rows);
    if (step < 46) step = 46;
    if (step > 70) step = 70;
    lx = card.x + 22;
    fx = card.x + 132;
    fw = card.Right() - 24 - fx;
}
static int RowY(int top, int step, int i, int h) { return top + i * step + (step - h) / 2; }

void SettingsPage::Layout(const Rect& a) {
    int pad = 16;
    tabs->r = { a.x + pad, a.y + 10, (std::min)(470, a.w - pad * 2), 36 };
    Rect card{ a.x + pad, a.y + 56, a.w - pad * 2, a.h - 56 - 78 };
    if (card.h < 190) card.h = 190;
    saveBtn->r = { a.Right() - pad - 160, a.Bottom() - 58, 160, 42 };
    openDirBtn->r = { a.Right() - pad - 316, a.Bottom() - 58, 146, 42 };

    int top, step, lx, fx, fw;
    int i = tabs ? tabs->index : 0;
    switch (i) {
    case 0:
        SetRowGeom(card, 5, top, step, lx, fx, fw);
        dirBox->r = { fx, RowY(top, step, 0, 34), fw - 78, 34 };
        browseDir->r = { card.Right() - 24 - 64, RowY(top, step, 0, 34), 64, 34 };
        nameBox->r = { fx, RowY(top, step, 1, 34), 240, 34 };
        javaBox->r = { fx, RowY(top, step, 2, 34), fw - 78, 34 };
        browseJava->r = { card.Right() - 24 - 64, RowY(top, step, 2, 34), 64, 34 };
        {
            int ay = RowY(top, step, 3, 46);
            autoJava->r = { fx, ay, 300, 24 };
            autoDlJava->r = { fx + 320, ay, 260, 24 };
            infoLabel->r = { fx, ay + 26, fw, 20 };
        }
        break;
    case 1:
        SetRowGeom(card, 5, top, step, lx, fx, fw);
        for (int k = 0; k < 6; k++)
            themeSwatch[k] = Rect{ fx + k * 46, RowY(top, step, 0, 36), 36, 36 };
        scaleCombo->r = { fx, RowY(top, step, 1, 34), 220, 34 };
        fullscreen->r = { fx, RowY(top, step, 2, 24), 280, 24 };
        hideLauncher->r = { fx, RowY(top, step, 3, 24), 340, 24 };
        glassBox->r = { fx, RowY(top, step, 4, 24), 360, 24 };
        break;
    case 2:
        SetRowGeom(card, 5, top, step, lx, fx, fw);
        autoMem->r = { fx, RowY(top, step, 0, 24), 260, 24 };
        memCombo->r = { fx, RowY(top, step, 1, 34), 200, 34 };
        wBox->r = { fx, RowY(top, step, 2, 34), 96, 34 };
        hBox->r = { fx + 120, RowY(top, step, 2, 34), 96, 34 };
        threadCombo->r = { fx, RowY(top, step, 3, 34), 92, 34 };
        chunkCombo->r = { fx + 156, RowY(top, step, 3, 34), 92, 34 };
        jvmBox->r = { fx, RowY(top, step, 4, 34), fw, 34 };
        break;
    case 3:
        SetRowGeom(card, 4, top, step, lx, fx, fw);
        srcCombo->r = { fx, RowY(top, step, 0, 36), fw, 36 };
        useProxyBox->r = { fx, RowY(top, step, 1, 24), 260, 24 };
        proxyBox->r = { fx, RowY(top, step, 2, 32), (std::min)(320, fw), 32 };
        break;
    default:
        SetRowGeom(card, 4, top, step, lx, fx, fw);
        isoBox->r = { fx, RowY(top, step, 0, 24), (std::min)(520, fw), 24 };
        logBtn->r = { fx, RowY(top, step, 2, 36), 150, 36 };
        cfgBtn->r = { fx + 162, RowY(top, step, 2, 36), 150, 36 };
        break;
    }
}

void SettingsPage::Draw(Gdiplus::Graphics& g, const Rect& a, const Theme& t) {
    int pad = 16;
    Rect card{ a.x + pad, a.y + 56, a.w - pad * 2, a.h - 56 - 78 };
    if (card.h < 190) card.h = 190;
    int i = tabs ? tabs->index : 0;
    if (i < 0 || i > 4) i = 0;
    static const wchar_t* kTitles[5] = { L"游戏与账户", L"外观", L"性能与内存", L"下载与网络", L"高级" };
    SectionCard(g, t, card, kTitles[i]);

    int top, step, lx, fx, fw;
    switch (i) {
    case 0:
        SetRowGeom(card, 5, top, step, lx, fx, fw);
        DrawTextAt(g, L"游戏目录", Rect{ lx, RowY(top, step, 0, 34), 110, 34 }, 12.5f, t.text2);
        DrawTextAt(g, L"玩家名", Rect{ lx, RowY(top, step, 1, 34), 110, 34 }, 12.5f, t.text2);
        DrawTextAt(g, L"Java 路径", Rect{ lx, RowY(top, step, 2, 34), 110, 34 }, 12.5f, t.text2);
        break;
    case 1: {
        SetRowGeom(card, 5, top, step, lx, fx, fw);
        DrawTextAt(g, L"主题颜色", Rect{ lx, RowY(top, step, 0, 36), 110, 36 }, 12.5f, t.text2);
        for (int k = 0; k < 6; k++) {
            Theme tk = MakeTheme(k);
            Rect sr = themeSwatch[k];
            bool sel = (Settings::I().theme == k);
            if (sel) FillRoundRect(g, Rect{ sr.x - 4, sr.y - 4, sr.w + 8, sr.h + 8 }, 13, tk.accentSoft);
            FillRoundRect(g, sr, 9, tk.accent);
            if (sel) {
                Gdiplus::Pen p(Gdiplus::Color(255, 255, 255), 2.4f);
                Gdiplus::GraphicsPath path;
                Gdiplus::RectF rf((Gdiplus::REAL)(sr.x + 1), (Gdiplus::REAL)(sr.y + 1),
                    (Gdiplus::REAL)(sr.w - 2), (Gdiplus::REAL)(sr.h - 2));
                g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
                g.DrawEllipse(&p, rf);
            }
        }
        {
            int tx = themeSwatch[5].Right() + 18;
            std::wstring nm = (themeCombo->index >= 0 && themeCombo->index < (int)themeCombo->items.size())
                ? themeCombo->items[themeCombo->index] : L"";
            DrawTextAt(g, nm, Rect{ tx, RowY(top, step, 0, 36), card.Right() - 24 - tx, 36 }, 12.5f, t.text2);
        }
        DrawTextAt(g, L"界面缩放", Rect{ lx, RowY(top, step, 1, 34), 110, 34 }, 12.5f, t.text2);
        int scaleHintX = fx + 236;
        if (scaleHintX < card.Right() - 60)
            DrawTextAt(g, L"改完立即生效，窗口会重新排版",
                Rect{ scaleHintX, RowY(top, step, 1, 34), card.Right() - 24 - scaleHintX, 34 }, 11, t.text3);
        DrawTextAt(g, L"界面质感", Rect{ lx, RowY(top, step, 4, 34), 110, 34 }, 12.5f, t.text2);
        int glassHintX = fx + 372;
        if (glassHintX < card.Right() - 60)
            DrawTextAt(g, L"实验性 · 半透明玻璃质感，可能增加绘制开销",
                Rect{ glassHintX, RowY(top, step, 4, 24), card.Right() - 24 - glassHintX, 24 }, 11, t.text3);
        break;
    }
    case 2:
        SetRowGeom(card, 5, top, step, lx, fx, fw);
        DrawTextAt(g, L"最大内存", Rect{ lx, RowY(top, step, 1, 34), 110, 34 }, 12.5f, t.text2);
        DrawTextAt(g, L"窗口宽 / 高", Rect{ lx, RowY(top, step, 2, 34), 110, 34 }, 12.5f, t.text2);
        int sizeHintX;   // 不带初始化器，避免跨越 case 标签的初始化
        sizeHintX = fx + 236;
        if (sizeHintX < card.Right() - 60)
            DrawTextAt(g, L"填 0 使用默认大小",
                Rect{ sizeHintX, RowY(top, step, 2, 34), card.Right() - 24 - sizeHintX, 34 }, 11, t.text3);
        DrawTextAt(g, L"下载并发", Rect{ lx, RowY(top, step, 3, 34), 110, 34 }, 12.5f, t.text2);
        DrawTextAt(g, L"线程", Rect{ fx + 96, RowY(top, step, 3, 34), 56, 34 }, 12, t.text2);
        DrawTextAt(g, L"分片", Rect{ fx + 252, RowY(top, step, 3, 34), 56, 34 }, 12, t.text2);
        DrawTextAt(g, L"额外 JVM 参数", Rect{ lx, RowY(top, step, 4, 34), 118, 34 }, 12.5f, t.text2);
        if (Settings::I().autoMemory) {
            int memHintX = fx + 212;
            if (memHintX < card.Right() - 60)
                DrawTextAt(g, L"自动：按物理内存的一半分配（2~8 GB）",
                    Rect{ memHintX, RowY(top, step, 1, 34), card.Right() - 24 - memHintX, 34 }, 11, t.text3);
        }
        break;
    case 3:
        SetRowGeom(card, 4, top, step, lx, fx, fw);
        DrawTextAt(g, L"下载源", Rect{ lx, RowY(top, step, 0, 36), 110, 36 }, 12.5f, t.text2);
        DrawTextAt(g, L"代理地址", Rect{ lx, RowY(top, step, 2, 32), 110, 32 }, 12.5f, t.text2);
        DrawTextAt(g, L"HTTP 代理写成 http://127.0.0.1:7890 这样的形式；留空表示不使用。\n"
            L"国内网络建议把下载源切到 BMCLAPI 镜像，速度会快很多，失败时仍会自动回退官方源。",
            Rect{ fx, RowY(top, step, 2, 32) + 38, fw, 56 }, 11.5f, t.text2, false, 0, true, false);
        break;
    default:
        SetRowGeom(card, 4, top, step, lx, fx, fw);
        DrawTextAt(g,
            L"版本隔离的作用：每个版本（以及每个整合包实例）使用自己的存档、Mod、配置目录。\n"
            L"开启后，不同版本的 Mod 不会互相污染；关闭则所有版本共用 .minecraft 下的公共目录。\n"
            L"已安装的版本可以在「版本隔离」页面逐个迁移，不必重装。",
            Rect{ fx, RowY(top, step, 1, 24), (std::min)(760, fw), 90 }, 11.5f, t.text2, false, 0, true, false);
        DrawTextAt(g, L"维护", Rect{ lx, RowY(top, step, 2, 36), 110, 36 }, 12.5f, t.text2);
        DrawTextAt(g,
            L"LightCraft Launcher  v1.0\n"
            L"C++ / Win32 / GDI+ 手写，无第三方运行库；界面风格参考 PCL。\n"
            L"Minecraft 是 Mojang Studios 的商标，本项目与其无关。",
            Rect{ fx, RowY(top, step, 3, 24), (std::min)(760, fw), 80 }, 11, t.text3, false, 0, true, false);
        break;
    }
    {
        static const wchar_t* kFoot[5] = {
            L"改动会立即保存；游戏目录与 Java 的修改在下次启动时生效",
            L"主题与界面缩放切换后立即生效",
            L"内存与 JVM 参数在下一次启动游戏时生效",
            L"下载源与代理设置在下一次下载任务时生效",
            L"" };
        if (kFoot[i][0])
            DrawTextAt(g, kFoot[i], Rect{ card.x + 22, card.Bottom() - 40, card.w - 44, 22 }, 11, t.text3, false, 0);
    }
    Page::Draw(g, a, t);
}

void SettingsPage::Click(int mx, int my) {
    if (tabs && tabs->r.Contains(mx, my)) {
        int n = (int)tabs->tabs.size();
        int w = tabs->r.w / (n < 1 ? 1 : n);
        int idx = (mx - tabs->r.x) / (w < 1 ? 1 : w);
        if (idx >= 0 && idx < n && idx != tabs->index) {
            tabs->index = idx;
            ApplyTab();
            needsLayout = true;
            RequestRepaint();
        }
        return;
    }
    if (tabs && tabs->index == 1) {
        for (int k = 0; k < 6; k++) {
            if (themeSwatch[k].Contains(mx, my)) {
                Settings::I().theme = k;
                themeCombo->index = k;
                Settings::I().Save();
                RequestRepaint();
                return;
            }
        }
    }
    Page::Click(mx, my);
}
bool SettingsPage::Wheel(int, int, int) { return false; }

std::shared_ptr<SettingsPage> MakeSettingsPage() {
    auto p = std::make_shared<SettingsPage>();
    p->Build();
    return p;
}
