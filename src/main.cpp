#include "pages.h"
#include "settings.h"
#include "tasks.h"
#include "anim.h"
#include "http.h"
#include "imgdec.h"
#include "updater.h"
#include "settings_api.h"
#include "usgui.h"
#include <gdiplus.h>
#include <windowsx.h>
#include <deque>

// --------------------------------------------------- 全局
static HWND g_hwnd = nullptr;
static ULONG_PTR g_gdiToken = 0;
static HFONT g_editFont = nullptr;
static HBRUSH g_editBrush = nullptr;
static int g_mx = -1, g_my = -1;

static const int kTitleH = 48;     // 底部导航栏高度（PCL 风格：浅色底 + 顶部分隔线）
static const int kSideW = 264;     // 左侧「版本选择」栏
static const int kStatusH = 30;    // 状态条（位于底部导航栏上方）
static const int kSubH = 42;       // 二级标签条（内容区顶部）

static std::vector<std::shared_ptr<Page>> g_pages;
static int g_cur = 0;

// 底部分组：0 启动  1 下载  2 更多  3 联机  4 设置  5 自定义页面（动态）
static int g_lastDl = 1;                    // 下载组记住的页面
static int g_lastMore = 5;                  // 更多组记住的页面
static int g_lastCustom = 16;               // 自定义页面组记住的页面
static int g_customCount = 0;               // 可读取的 .xaml 数量（0 = 不显示导航项）
static int g_customBase = 16;               // 自定义页面在 g_pages 中的起始下标
static std::vector<int> g_customDocIdx;     // 第 i 个自定义页面对应的 UsGui::docs 下标
static int GroupOfPage(int p) {
    if (p == 0) return 0;
    if (p == 8) return 4;
    if (p == 15) return 3;                  // 联机（Terracotta 陶瓦联机）
    if (p >= g_customBase && p < g_customBase + g_customCount) return 5;  // 自定义页面
    if (p == 5 || (p >= 9 && p <= 14)) return 2;
    return 1;   // 游戏本体 / 加载器 / Mod / 整合包 / 光影 / 材质包
}
static int GroupFirstPage(int group) {
    if (group == 0) return 0;
    if (group == 2) return g_lastMore;
    if (group == 3) return 15;              // 联机
    if (group == 4) return 8;               // 设置
    if (group == 5) return g_lastCustom;    // 自定义页面
    return g_lastDl;
}
static bool GroupHasSub(int g) { return g == 1 || g == 2 || (g == 5 && g_customCount > 1); }
static int NavCount() { return 5 + (g_customCount > 0 ? 1 : 0); }

// 二级标签（下载组 6 个、更多组 7 个、自定义页面组来自文件名）
static const int kDlPages[6] = { 1, 2, 3, 4, 6, 7 };
static const wchar_t* kDlNames[6] = { L"游戏本体", L"加载器", L"Mod", L"整合包", L"光影", L"材质包" };
static const int kMorePages[7] = { 5, 9, 10, 11, 12, 13, 14 };
static const wchar_t* kMoreNames[7] = { L"版本隔离", L"存档", L"截图", L"日志", L"关于", L"Java 管理", L"服务器" };
static int SubCount() {
    int g = GroupOfPage(g_cur);
    return g == 1 ? 6 : (g == 2 ? 7 : (g == 5 ? g_customCount : 0));
}
static int SubPageOf(int i) {
    int g = GroupOfPage(g_cur);
    return g == 1 ? kDlPages[i] : (g == 2 ? kMorePages[i] : g_customBase + i);
}
static std::wstring SubNameOf(int i) {
    int g = GroupOfPage(g_cur);
    if (g == 1) return kDlNames[i];
    if (g == 2) return kMoreNames[i];
    if (g == 5 && i >= 0 && i < g_customCount) {
        int p = g_customBase + i;
        if (p >= 0 && p < (int)g_pages.size() && g_pages[p]) return g_pages[p]->title;
    }
    return L"";
}

// 动画用的稳定 key（Anim 需要按 owner 指针区分不同部件的动画状态）
static int g_pillSlot[6];          // 底部胶囊的悬停动画（启动/下载/更多/联机/设置/自定义页面）
static int g_navKey = 0;           // 胶囊滑动指示器
static int g_subSlot[64];          // 二级标签悬停动画（留出自定义页面文件数）
static int g_subKey = 0;           // 二级标签滑动指示器
static int g_sideKey[3];           // 侧栏按钮悬停动画
static float g_hiX = -1, g_hiW = -1;        // 胶囊指示器的当前位置/宽度
static float g_subHiX = -1, g_subHiW = -1;  // 二级标签指示器
static ULONGLONG g_pageStart = 0;           // 页面切换动画起点

// 渲染调度：把高频鼠标移动合并成最多每帧一次重绘，避免鼠标一动就刷爆 CPU
static bool g_paintDirty = false;
static int g_timerGap = 16;
static void RequestPaint() { g_paintDirty = true; }

// 状态栏"取消任务"按钮的命中区（每帧绘制时刷新，无任务时清零）
static Rect g_btnTaskCancel{ 0, 0, 0, 0 };
// 命中区域（每帧绘制时刷新）
static std::vector<Rect> g_pillRect;        // 顶部 4 个胶囊
static Rect g_pillArea;                     // 胶囊区整体（拖动判定用）
static Rect g_btnMin, g_btnClose;           // 窗口按钮
static Rect g_subRect[64];                  // 二级标签（留出自定义页面文件数）

static std::mutex g_uiMutex;
static std::deque<std::function<void()>> g_uiQueue;
static std::mutex g_toastMutex;
static std::deque<std::wstring> g_toastQueue;

// 首次启动的免责声明：覆盖层强制显示，10 秒后出现「关闭」按钮才可手动关闭
static bool g_showDisclaimer = false;
static ULONGLONG g_disclaimerStart = 0;
static Rect g_disclaimerCloseBtn;    // 「关闭」按钮命中区（每帧绘制时刷新）

#ifndef WM_DPICHANGED
#define WM_DPICHANGED 0x02E0
#endif
#ifndef SM_CXPADDEDBORDER
#define SM_CXPADDEDBORDER 92
#endif

enum { WM_APP_EXEC = WM_APP + 10, WM_APP_TOAST = WM_APP + 11 };

HWND MainHwnd() { return g_hwnd; }

void RequestRepaint() { if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE); }

void PostUi(std::function<void()> fn) {
    if (AppQuitting()) return;          // 退出后不再往 UI 队列里塞回调
    { std::lock_guard<std::mutex> lk(g_uiMutex); g_uiQueue.push_back(fn); }
    if (g_hwnd) PostMessage(g_hwnd, WM_APP_EXEC, 0, 0);
}

void PostToast(const std::wstring& msg) {
    if (AppQuitting()) return;
    { std::lock_guard<std::mutex> lk(g_toastMutex); g_toastQueue.push_back(msg); }
    if (g_hwnd) PostMessage(g_hwnd, WM_APP_TOAST, 0, 0);
}

void StartInstallTask(const std::string& name, std::function<void(TaskCenter::Task::Ptr)> fn) {
    TaskCenter::I().Start(name, fn);
    RequestRepaint();
}

static void NavigateToPage(int p);

void NavigatePage(int index) { NavigateToPage(index); }

void Navigate(const std::wstring& name) {
    for (size_t i = 0; i < g_pages.size(); i++) {
        if (g_pages[i]->title == name) {
            if ((int)i != g_cur) {
                g_cur = (int)i;
                g_pageStart = GetTickCount64();
                g_pages[g_cur]->needsLayout = true;
                g_pages[g_cur]->OnShow();
                RequestPaint();
            }
            return;
        }
    }
}

// --------------------------------------------------- 编辑框管理
struct EditRec { HWND hwnd; Page* owner; TextBox* box; };
static std::vector<EditRec> g_edits;
static WNDPROC g_editProc = nullptr;

// 收起当前页所有展开的下拉（Esc 用）
static void CloseAllCombos() {
    if (g_cur < 0 || g_cur >= (int)g_pages.size() || !g_pages[g_cur]) return;
    bool any = false;
    for (auto& c : g_pages[g_cur]->ctl) {
        if (!c->IsCombo()) continue;
        ComboBox* cb = (ComboBox*)c.get();
        if (cb->open) { cb->open = false; cb->hoverIdx = -1; any = true; }
    }
    if (any) RequestPaint();
}
static bool AnyComboOpen() {
    if (g_cur < 0 || g_cur >= (int)g_pages.size() || !g_pages[g_cur]) return false;
    for (auto& c : g_pages[g_cur]->ctl)
        if (c->IsCombo() && ((ComboBox*)c.get())->open) return true;
    return false;
}

static LRESULT CALLBACK EditSubclass(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_KEYDOWN && w == VK_RETURN) {
        for (auto& e : g_edits) if (e.hwnd == h) {
            if (e.box->onEnter) e.box->onEnter();
            return 0;
        }
    }
    // 在输入框里按 Esc：先收起下拉，再把焦点交还主窗口（否则下拉会一直开着）
    if (m == WM_KEYDOWN && w == VK_ESCAPE) { CloseAllCombos(); SetFocus(g_hwnd); return 0; }
    return CallWindowProc(g_editProc, h, m, w, l);
}

static float g_scale = 1.0f;

static void UpdateScale() {
    HDC hdc = GetDC(nullptr);
    int dpi = GetDeviceCaps(hdc, LOGPIXELSY);
    ReleaseDC(nullptr, hdc);
    float base = dpi / 96.0f;
    if (base < 1.0f) base = 1.0f;
    if (base > 3.0f) base = 3.0f;
    int pct = Settings::I().uiScalePct;
    float mult = (pct == 125) ? 1.25f : (pct == 150) ? 1.5f : 1.0f;
    g_scale = base * mult;
    if (g_scale < 1.0f) g_scale = 1.0f;
    if (g_scale > 3.0f) g_scale = 3.0f;
}

// 界面缩放变化后重新布局（设置页调用）
void ApplyUiScale() {
    UpdateScale();
    for (auto& p : g_pages) p->needsLayout = true;
    if (g_hwnd) RequestPaint();
}

static void SyncEdits() {
    if (!g_hwnd) return;
    std::shared_ptr<Page> pg = g_pages[g_cur];
    // 有下拉弹层展开时暂时隐藏原生输入框：EDIT 是真窗口，永远浮在自绘内容之上，
    // 不隐藏会把弹层截断
    bool anyPopup = false;
    for (auto& c : pg->ctl) {
        if (c->IsCombo() && ((ComboBox*)c.get())->open) { anyPopup = true; break; }
    }
    for (auto& e : g_edits) {
        bool on = (e.owner == pg.get() && e.box->visible && !anyPopup);
        ShowWindow(e.hwnd, on ? SW_SHOW : SW_HIDE);
    }
    for (auto& c : pg->ctl) {
        if (c.get() == nullptr) continue;
        TextBox* tb = dynamic_cast<TextBox*>(c.get());
        if (!tb || !tb->visible) continue;
        HWND h = tb->hwnd;
        if (!h) {
            h = CreateWindowExW(0, L"EDIT", L"",
                WS_CHILD | ES_AUTOHSCROLL | ES_LEFT,
                0, 0, 10, 10, g_hwnd, nullptr, GetModuleHandle(nullptr), nullptr);
            if (!h) continue;
            SendMessageW(h, WM_SETFONT, (WPARAM)g_editFont, TRUE);
            WNDPROC prev = (WNDPROC)SetWindowLongPtrW(h, GWLP_WNDPROC, (LONG_PTR)EditSubclass);
            if (!g_editProc) g_editProc = prev;
            tb->hwnd = h;
            g_edits.push_back({ h, pg.get(), tb });
        }
        int pad = (int)(8 * g_scale);
        MoveWindow(h, (int)(tb->r.x * g_scale) + pad, (int)(tb->r.y * g_scale) + 6,
            (int)(tb->r.w * g_scale) - pad * 2, (int)(tb->r.h * g_scale) - 12, TRUE);
        ShowWindow(h, anyPopup ? SW_HIDE : SW_SHOW);
        if (GetFocus() != h && tb->value) {
            std::wstring want = U8ToW(*tb->value);
            wchar_t cur[512] = { 0 };
            GetWindowTextW(h, cur, 512);
            if (want != cur) SetWindowTextW(h, want.c_str());
        }
    }
}

// --------------------------------------------------- 绘制
static Rect ClientArea(int w, int h) {
    int top = GroupHasSub(GroupOfPage(g_cur)) ? kSubH : 0;
    int bottom = h - kTitleH - kStatusH;
    return { kSideW, top, w - kSideW, bottom - top };
}

static void NavigateToPage(int p) {
    if (p == g_cur) return;
    g_cur = p;
    if (GroupOfPage(p) == 1) g_lastDl = p;
    if (GroupOfPage(p) == 2) g_lastMore = p;
    if (GroupOfPage(p) == 5) g_lastCustom = p;
    g_pageStart = GetTickCount64();      // 触发内容区入场动画
    g_pages[g_cur]->needsLayout = true;
    g_pages[g_cur]->OnShow();
    RequestPaint();
}

// USGUI 目录变化（新增 / 删除 / 修改 .xaml）：重建自定义页面并同步导航栏。
static void RefreshCustomPages() {
    if (!UsGui::I().Poll()) return;
    bool wasCustom = (g_cur >= g_customBase && g_cur < (int)g_pages.size());
    while ((int)g_pages.size() > g_customBase) g_pages.pop_back();
    g_customDocIdx.clear();
    g_customCount = 0;
    for (size_t i = 0; i < UsGui::I().docs.size(); i++)
        if (UsGui::I().docs[i].ok) { g_customDocIdx.push_back((int)i); g_customCount++; }
    for (int idx : g_customDocIdx) g_pages.push_back(MakeUsGuiPage(idx));
    if (wasCustom) {
        if (g_customCount == 0) g_cur = 0;
        else g_cur = (std::min)(g_lastCustom, g_customBase + g_customCount - 1);
        if (g_cur >= (int)g_pages.size()) g_cur = 0;
        g_pages[g_cur]->needsLayout = true;
        g_pages[g_cur]->OnShow();
    }
    g_lastCustom = g_customBase;
    RequestPaint();
}

// ------------------------------------------------------------------ 顶栏
// 导航名：自定义页面分组只有在检测到可读取的 .xaml 时才追加
static const wchar_t* kNavNames[6] = { L"启动", L"下载", L"更多", L"联机", L"设置", L"自定义页面" };

static void DrawTitleBar(Gdiplus::Graphics& g, const Theme& t, int w, int h) {
    // 底部导航栏：浅色底 + 一条顶部分隔线，选中项用主色文字 + 下方短横线。
    // 由顶部移到窗口最底部，承担窗口拖动（NCHITTEST 返回 HTCAPTION）与双击最大化。
    int y0 = h - kTitleH;
    FillRoundRect(g, Rect{ 0, y0, w, kTitleH }, 0, t.card);
    Gdiplus::Pen sep(t.border, 1.0f);
    g.DrawLine(&sep, 0, y0, w, y0);

    // 左：方形 Logo + 名称
    Rect logo{ 16, y0 + (kTitleH - 26) / 2, 26, 26 };
    FillRoundRect(g, logo, 7, t.accent);
    {
        Gdiplus::SolidBrush b(Gdiplus::Color(255, 255, 255));
        Gdiplus::Point tri[3] = {
            Gdiplus::Point(logo.x + 9, logo.y + 7),
            Gdiplus::Point(logo.x + 19, logo.y + 13),
            Gdiplus::Point(logo.x + 9, logo.y + 19) };
        g.FillPolygon(&b, tri, 3);
    }
    DrawTextAt(g, L"LightCraft", Rect{ logo.Right() + 9, y0, 132, kTitleH }, 14, t.text, true, 0);

    // 导航标签
    g_pillRect.clear();
    int x = logo.Right() + 128;
    int curGroup = GroupOfPage(g_cur);
    int navN = NavCount();
    for (int i = 0; i < navN; i++) {
        Gdiplus::SizeF sz = MeasureText(g, kNavNames[i], 14.5f, false);
        Rect r{ x, y0, (int)sz.Width + 40, kTitleH };
        g_pillRect.push_back(r);
        x += r.w + 2;
        bool isSel = (curGroup == i);
        float ha = Anim::Toggle(&g_pillSlot[i], 0, r.Contains(g_mx, g_my) && !isSel, 140);
        if (ha > 0.004f)
            FillRoundRect(g, Rect{ r.x + 6, r.y + 8, r.w - 12, r.h - 16 }, 7,
                Gdiplus::Color((BYTE)(16 * ha), 0, 0, 0));
        DrawTextAt(g, kNavNames[i], r, 14.5f,
            isSel ? t.accent : MixColor(t.text2, t.text, ha), isSel, 1);
    }
    g_pillArea = g_pillRect.empty() ? Rect{ 0, 0, 0, 0 }
        : Rect{ g_pillRect.front().x, y0, g_pillRect.back().Right() - g_pillRect.front().x, kTitleH };

    // 选中项底部的短横线（位置与宽度补间，切分组时"滑"过去）
    if (curGroup >= 0 && curGroup < (int)g_pillRect.size()) {
        Rect sr = g_pillRect[curGroup];
        float tw = MeasureText(g, kNavNames[curGroup], 14.5f, true).Width + 14;
        g_hiX = Anim::Chase(&g_navKey, 0, g_hiX, (float)(sr.x + (sr.w - (int)tw) / 2), 240);
        g_hiW = Anim::Chase(&g_navKey, 1, g_hiW, tw, 240);
        FillRoundRect(g, Rect{ (int)(g_hiX + 0.5f), y0 + kTitleH - 4, (int)(g_hiW + 0.5f), 3 }, 2, t.accent);
    }

    // 右：最小化 / 关闭
    g_btnClose = Rect{ w - 46, y0, 46, kTitleH };
    g_btnMin = Rect{ w - 92, y0, 46, kTitleH };
    bool hMin = g_btnMin.Contains(g_mx, g_my);
    bool hClose = g_btnClose.Contains(g_mx, g_my);
    if (hMin) FillRoundRect(g, Rect{ g_btnMin.x + 6, y0 + 6, 34, kTitleH - 12 }, 6, t.hover);
    if (hClose) FillRoundRect(g, Rect{ g_btnClose.x + 6, y0 + 6, 34, kTitleH - 12 }, 6, Gdiplus::Color(229, 72, 62));
    DrawTextAt(g, L"—", g_btnMin, 13.0f, hMin ? t.text : t.text2, false, 1);
    DrawTextAt(g, L"✕", g_btnClose, 13.0f,
        hClose ? Gdiplus::Color(255, 255, 255) : t.text2, false, 1);
}

// ------------------------------------------------------------------ 左侧「版本选择」
// PCL 的启动页把版本列表放在左边，选中哪个就直接点下面的「启动游戏」。
// 这里用同一套结构，顺便把原来首页里重复的版本下拉去掉。
struct SideGeom { Rect refresh, launch, cfg, open, list; };
static std::vector<Rect> g_sideRows;
static int g_sideScroll = 0;

static HomePage* HomePtr() {
    if (g_pages.empty()) return nullptr;
    return dynamic_cast<HomePage*>(g_pages[0].get());
}

static SideGeom SideLayout(int h) {
    SideGeom s;
    int bottom = h - kTitleH - kStatusH - 10;
    int half = (kSideW - 28 - 8) / 2;
    s.open = { 14, bottom - 30, half, 30 };
    s.cfg = { s.open.Right() + 8, bottom - 30, half, 30 };
    s.launch = { 14, s.open.y - 8 - 46, kSideW - 28, 46 };
    s.list = { 8, 44, kSideW - 20, s.launch.y - 10 - 44 };
    if (s.list.h < 60) s.list.h = 60;
    s.refresh = { kSideW - 78, 11, 64, 24 };
    return s;
}

static Rect SideRowRect(const Rect& list, int i) {
    return { list.x + 4, list.y + i * 56 - g_sideScroll, list.w - 12, 52 };
}

static void DrawSidebar(Gdiplus::Graphics& g, const Theme& t, int h) {
    FillRoundRect(g, Rect{ 0, 0, kSideW, h - kTitleH }, 0, t.card);
    Gdiplus::Pen lp(t.border, 1.0f);
    g.DrawLine(&lp, kSideW - 1, 0, kSideW - 1, h - kTitleH);

    SideGeom s = SideLayout(h);
    HomePage* home = HomePtr();
    int n = home ? (int)home->targets.size() : 0;

    DrawTextAt(g, L"版本选择", Rect{ 18, 10, 110, 26 }, 15, t.text, true, 0);
    if (n > 0)
        DrawTextAt(g, FormatW(L"%d", n), Rect{ 92, 15, 26, 20 }, 11, t.text3, false, 0);

    // 刷新按钮
    bool hR = s.refresh.Contains(g_mx, g_my);
    FillRoundRect(g, s.refresh, 6, hR ? t.hover : Gdiplus::Color(246, 248, 251));
    DrawRoundRect(g, s.refresh, 6, t.border, 1.0f);
    DrawTextAt(g, L"刷新", s.refresh, 11.5f, hR ? t.text : t.text2, false, 1);

    // 版本列表
    int maxScroll = (std::max)(0, n * 56 - s.list.h);
    if (g_sideScroll > maxScroll) g_sideScroll = maxScroll;
    if (g_sideScroll < 0) g_sideScroll = 0;
    int cur = (home && home->targetCombo) ? home->targetCombo->index : -1;
    g.SetClip(Gdiplus::Rect(s.list.x, s.list.y, s.list.w, s.list.h));
    for (int i = 0; i < n; i++) {
        Rect rr = SideRowRect(s.list, i);
        if (rr.y > s.list.Bottom() || rr.Bottom() < s.list.y) continue;
        const LaunchTarget& lt = home->targets[i];
        bool sel = (i == cur);
        bool hov = rr.Contains(g_mx, g_my);
        FillRoundRect(g, rr, 8, sel ? t.accentSoft : (hov ? t.hover : Gdiplus::Color(0, 0, 0, 0)));
        if (sel) FillRoundRect(g, Rect{ rr.x, rr.y + 12, 3, rr.h - 24 }, 2, t.accent);

        std::wstring nm = U8ToW(lt.display);
        size_t p = nm.find(L"  (");
        if (p != std::wstring::npos) nm = nm.substr(0, p);
        DrawVersionIcon(g, Rect{ rr.x + 12, rr.y + 9, 34, 34 }, lt.kind);

        DrawTextAt(g, EllipsisEnd(nm, 14), Rect{ rr.x + 54, rr.y + 7, rr.w - 60, 20 }, 13,
            sel ? t.accent : t.text, sel, 0);
        std::wstring sub = U8ToW(lt.kind);
        sub += lt.isInstance ? L" · 独立目录" : (lt.isolated ? L" · 隔离" : L" · 共享");
        DrawTextAt(g, sub, Rect{ rr.x + 54, rr.y + 27, rr.w - 60, 18 }, 10.5f, t.text3, false, 0);
    }
    g.ResetClip();
    if (maxScroll > 0) {
        Rect sbT{ s.list.x, s.list.y, s.list.w + 6, s.list.h };
        DrawScrollBar(g, t, sbT, n * 56, s.list.h, g_sideScroll);
    }
    if (n == 0)
        DrawTextAt(g, L"还没有装游戏\n到「下载」页装一个原版或整合包", Rect{ 16, s.list.y + 24, kSideW - 32, 60 },
            12, t.text3, false, 1, true, false);

    // 底部：启动按钮 + 两个小按钮
    if (n > 0)
        DrawTextAt(g, L"双击版本可直接启动", Rect{ 14, s.launch.y - 24, kSideW - 28, 18 },
            10.5f, t.text3, false, 1);
    bool hL = s.launch.Contains(g_mx, g_my) && n > 0;
    Gdiplus::Color lb = (n > 0)
        ? MixColor(t.accent, Gdiplus::Color(255, 255, 255), hL ? 0.12f : 0.0f)
        : Gdiplus::Color(206, 212, 222);
    FillRoundRect(g, s.launch, 10, lb);
    DrawTextAt(g, n > 0 ? L"启动游戏" : L"没有可启动的版本", s.launch, n > 0 ? 15.0f : 12.5f,
        Gdiplus::Color(255, 255, 255), true, 1);

    for (int i = 0; i < 2; i++) {
        Rect rb = (i == 0) ? s.cfg : s.open;
        float ha = Anim::Toggle(&g_sideKey[1 + i], 0, rb.Contains(g_mx, g_my), 150);
        FillRoundRect(g, rb, 7, MixColor(t.card, t.hover, ha));
        DrawRoundRect(g, rb, 7, MixColor(t.border, t.accent, ha * 0.7f), 1.0f);
    }
    DrawTextAt(g, L"版本设置", s.cfg, 11.5f, t.text2, false, 1);
    DrawTextAt(g, L"打开目录", s.open, 11.5f, t.text2, false, 1);
}

static void DrawSubTabs(Gdiplus::Graphics& g, const Theme& t, int w) {
    // 二级标签：PCL 风格的下划线标签（选中项主色文字 + 下方短横线），位于内容区顶部
    int y = 0;
    FillRoundRect(g, Rect{ kSideW, y, w - kSideW, kSubH }, 0, t.card);
    Gdiplus::Pen lp(t.border, 1.0f);
    g.DrawLine(&lp, kSideW, y + kSubH - 1, w, y + kSubH - 1);

    int n = SubCount();
    if (n <= 0) return;
    int x = kSideW + 18;
    int sel = -1;
    for (int i = 0; i < n; i++) {
        if (g_cur == SubPageOf(i)) sel = i;
        Gdiplus::SizeF sz = MeasureText(g, SubNameOf(i), 13, false);
        Rect r{ x, y, (int)sz.Width + 26, kSubH };
        g_subRect[i] = r;
        x += r.w + 2;
    }
    // 先画悬停底色，再画文字（否则底色会压住字）
    for (int i = 0; i < n; i++) {
        bool isSel = (i == sel);
        float ha = Anim::Toggle(&g_subSlot[i], 0, g_subRect[i].Contains(g_mx, g_my) && !isSel, 140);
        if (ha > 0.004f)
            FillRoundRect(g, Rect{ g_subRect[i].x + 4, g_subRect[i].y + 10,
                g_subRect[i].w - 8, g_subRect[i].h - 20 }, 6, Gdiplus::Color((BYTE)(ha * 12), 0, 0, 0));
    }
    for (int i = 0; i < n; i++) {
        bool isSel = (i == sel);
        DrawTextAt(g, SubNameOf(i), g_subRect[i], 13, isSel ? t.accent : t.text2, isSel, 1);
    }
    if (sel >= 0) {
        Rect sr = g_subRect[sel];
        g_subHiX = Anim::Chase(&g_subKey, 0, g_subHiX, (float)(sr.x + 8), 220);
        g_subHiW = Anim::Chase(&g_subKey, 1, g_subHiW, (float)(sr.w - 16), 220);
        FillRoundRect(g, Rect{ (int)(g_subHiX + 0.5f), y + kSubH - 3, (int)(g_subHiW + 0.5f), 2 }, 1, t.accent);
    }
}

static void DrawStatusBar(Gdiplus::Graphics& g, const Theme& t, int w, int h) {
    int y = h - kTitleH - kStatusH;
    FillRoundRect(g, Rect{ 0, y, w, kStatusH }, 0, t.card);
    Gdiplus::Pen lp(t.border, 1.0f);
    g.DrawLine(&lp, 0, y, w, y);

    auto tasks = TaskCenter::I().Snapshot();
    std::shared_ptr<TaskCenter::Task> act;
    int running = 0;
    for (auto& tk : tasks) if (!tk->done.load()) { running++; if (!act) act = tk; }

    if (act) {
        std::wstring nm = U8ToW(Utf8Trunc(act->name, 34));
        std::wstring st = U8ToW(Utf8Trunc(act->GetStatus(), 40));
        DrawTextAt(g, nm + (st.empty() ? L"" : (L"   " + st)), Rect{ kSideW + 16, y, w - kSideW - 340, kStatusH }, 12, t.text, false, 0);
        ProgressBar pb;
        pb.r = { w - 330, y + kStatusH / 2 - 5, 190, 10 };
        pb.value = act->percent.load() / 100.0f;
        pb.color = t.accent;
        pb.Draw(g, t);
        std::wstring pct = std::to_wstring(act->percent.load()) + L"%";
        DrawTextAt(g, pct, Rect{ w - 136, y, 44, kStatusH }, 11.5f, t.text2, false, 2);
        // 取消按钮：任务卡住时不用整个关掉启动器
        g_btnTaskCancel = Rect{ w - 78, y + 4, 64, kStatusH - 8 };
        bool chov = g_btnTaskCancel.Contains(g_mx, g_my);
        FillRoundRect(g, g_btnTaskCancel, 7, chov ? Gdiplus::Color(253, 235, 233) : Gdiplus::Color(244, 246, 249));
        DrawTextAt(g, L"取消", g_btnTaskCancel, 11.5f, chov ? t.danger : t.text2, false, 1);
        if (running > 1) {
            DrawTextAt(g, FormatW(L"(+%d 个任务)", running - 1), Rect{ w - 320, y, 260, kStatusH - 22 }, 11, t.text2, false, 2);
        }
    } else {
        g_btnTaskCancel = Rect{ 0, 0, 0, 0 };
        std::wstring s = L"就绪  ·  游戏目录: " + EllipsisMiddle(Settings::I().GameDirPath().wstring(), 24, 20);
        DrawTextAt(g, s, Rect{ kSideW + 16, y, w - kSideW - 210, kStatusH }, 12, t.text2, false, 0);
        // 以前这里直接拼 Java 的全路径，长到把整行挤出屏幕。改成显示版本号。
        std::wstring j = JavaRuntimeLabel(Settings::I().EffectiveJava());
        DrawTextAt(g, j, Rect{ w - 200, y, 184, kStatusH }, 11, t.text3, false, 2);
    }
}

// 内容区绘制：背景渐变 + 页面本身（抽出来是为了切换动画时能画到离屏图上）
static void DrawContent(Gdiplus::Graphics& g, const Theme& t, const Rect& area) {
    {
        Gdiplus::SolidBrush bg(t.bg);
        g.FillRectangle(&bg, area.x, area.y, area.w, area.h);
    }
    g.SetClip(Gdiplus::Rect(area.x, area.y, area.w, area.h));
    g_pages[g_cur]->Draw(g, area, t);
    g.ResetClip();
}

// 首次启动免责声明覆盖层：半透明遮罩 + 居中卡片；前 10 秒只显示倒计时，
// 10 秒后出现「我已阅读并同意」按钮，点击后关闭（无法提前跳过）
static const ULONGLONG kDisclaimerWaitMs = 10000;

static void DrawDisclaimer(Gdiplus::Graphics& g, int lw, int lh) {
    if (!g_showDisclaimer) return;
    ULONGLONG elapsed = GetTickCount64() - g_disclaimerStart;
    bool ready = elapsed >= kDisclaimerWaitMs;
    int remainMs = (int)(kDisclaimerWaitMs - elapsed);
    if (remainMs < 0) remainMs = 0;
    int remainSec = (remainMs + 999) / 1000;   // 向上取整
    // 半透明遮罩盖住整个窗口
    Gdiplus::SolidBrush mask(Gdiplus::Color(150, 0, 0, 0));
    g.FillRectangle(&mask, 0, 0, lw, lh);
    // 居中卡片
    int cw = (std::min)(640, lw - 80);
    int ch = (std::min)(480, lh - 80);
    Rect card{ (lw - cw) / 2, (lh - ch) / 2, cw, ch };
    FillRoundRect(g, card, 14, Gdiplus::Color(255, 255, 255));
    DrawRoundRect(g, card, 14, Gdiplus::Color(224, 228, 235), 1.0f);

    int x = card.x + 36, y = card.y + 36;
    DrawTextAt(g, L"免责声明", Rect{ x, y, card.w - 72, 34 }, 20, Gdiplus::Color(28, 30, 35), true, 0);
    y += 52;
    Gdiplus::SolidBrush line(Gdiplus::Color(0, 120, 215));
    g.FillRectangle(&line, x, y - 6, 48, 3);
    y += 16;

    static const wchar_t* kLines[] = {
        L"1. 本启动器为个人学习用途开发，仅供非商业使用。",
        L"2. 游戏本体、Mod、整合包等资源均来自第三方（Mojang、Modrinth 等），",
        L"   版权归各自原作者所有，本启动器不提供、不存储任何游戏文件。",
        L"3. 使用第三方 Mod / 整合包可能存在安全风险，请自行甄别来源。",
        L"4. 离线账号仅支持单人游戏与离线服，请勿用于违规用途。",
        L"5. 因使用本软件造成的任何损失，开发者不承担任何责任。",
    };
    for (int i = 0; i < 6; i++) {
        DrawTextAt(g, kLines[i], Rect{ x, y + i * 30, card.w - 72, 28 }, 13, Gdiplus::Color(60, 66, 78), false, 0);
    }

    // 底部：倒计时（未到 10 秒）或「关闭」按钮（已到 10 秒）
    int by = card.Bottom() - 60;
    if (!ready) {
        DrawTextAt(g, L"首次启动强制提示 · " + std::to_wstring(remainSec) + L" 秒后可关闭",
            Rect{ card.x, by, card.w, 24 }, 13, Gdiplus::Color(0, 120, 215), true, 1);
        g_disclaimerCloseBtn = Rect{ 0, 0, 0, 0 };
    } else {
        g_disclaimerCloseBtn = Rect{ card.x + (card.w - 180) / 2, by - 4, 180, 40 };
        Gdiplus::Color btnC = g_disclaimerCloseBtn.Contains(g_mx, g_my) ? Gdiplus::Color(0, 103, 192) : Gdiplus::Color(0, 120, 215);
        FillRoundRect(g, g_disclaimerCloseBtn, 9, btnC);
        DrawTextAt(g, L"我已阅读并同意", g_disclaimerCloseBtn, 14, Gdiplus::Color(255, 255, 255), true, 1);
    }
}

static void DrawAll(Gdiplus::Graphics& g, int w, int h) {
    ULONGLONG t0 = GetTickCount64();
    Theme t = MakeTheme(Settings::I().theme);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    int lw = (int)(w / g_scale + 0.999f);
    int lh = (int)(h / g_scale + 0.999f);
    if (IsLiquidGlass()) {
        DrawGlassBackdrop(g, t, w, h);   // 玻璃背景光斑（物理像素，先于缩放）
    } else {
        Gdiplus::SolidBrush bg(t.card);
        g.FillRectangle(&bg, 0, 0, w, h);
    }
    g.ScaleTransform(g_scale, g_scale);

    DrawTitleBar(g, t, lw, lh);
    DrawSidebar(g, t, lh);
    if (GroupHasSub(GroupOfPage(g_cur))) DrawSubTabs(g, t, lw);

    Rect area = ClientArea(lw, lh);
    if (g_pages[g_cur]->needsLayout || g_pages[g_cur]->area.w != area.w || g_pages[g_cur]->area.h != area.h) {
        g_pages[g_cur]->DoLayout(area);
    }
    // 页面入场：220ms 的淡入 + 轻微上移；画面吃力时自动退化为只位移、不做半透明合成
    float k = 1.0f;
    if (g_pageStart) {
        float raw = (float)((double)(GetTickCount64() - g_pageStart) / 220.0);
        k = raw >= 1 ? 1.0f : Anim::Ease(raw);
        if (k >= 1) g_pageStart = 0;      // 动画跑完，后续帧不再做任何额外处理
    }
    if (k >= 1.0f) {
        DrawContent(g, t, area);
    } else {
        int pw = (int)(area.w * g_scale), ph = (int)(area.h * g_scale);
        if (pw < 1) pw = 1;
        if (ph < 1) ph = 1;
        static Gdiplus::Bitmap* off = nullptr;
        static int ow = 0, oh = 0;
        if (!off || ow != pw || oh != ph) {
            delete off;
            off = new Gdiplus::Bitmap(pw, ph, PixelFormat32bppARGB);
            ow = pw; oh = ph;
        } else {
            // 复用上一帧的离屏图，先清空再画，避免每帧重新分配 2MB 内存
            Gdiplus::Graphics cg(off);
            Gdiplus::SolidBrush clear(Gdiplus::Color(0, 0, 0, 0));
            cg.SetCompositingMode(Gdiplus::CompositingModeSourceCopy);
            cg.FillRectangle(&clear, 0, 0, pw, ph);
            cg.SetCompositingMode(Gdiplus::CompositingModeSourceOver);
        }
        {
            Gdiplus::Graphics og(off);
            og.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            og.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
            og.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
            og.ScaleTransform(g_scale, g_scale);
            og.TranslateTransform((Gdiplus::REAL)-area.x, (Gdiplus::REAL)-area.y);
            DrawContent(og, t, area);
        }
        int dy = (int)((1.0f - k) * 12);
        if (Anim::Reduced()) {
            g.DrawImage(off, area.x, area.y + dy, area.w, area.h);
        } else {
            Gdiplus::ImageAttributes ia;
            Gdiplus::ColorMatrix cm = {
                1, 0, 0, 0, 0,
                0, 1, 0, 0, 0,
                0, 0, 1, 0, 0,
                0, 0, 0, k, 0,
                0, 0, 0, 0, 1 };
            ia.SetColorMatrix(&cm);
            g.DrawImage(off, Gdiplus::Rect(area.x, area.y + dy, area.w, area.h),
                0, 0, pw, ph, Gdiplus::UnitPixel, &ia);
        }
    }

    DrawStatusBar(g, t, lw, lh);
    g_pages[g_cur]->DrawPopups(g, t);   // 展开的下拉弹层：所有内容之后画，避免被页面剪裁/状态栏盖住
    DrawToast(g, t, lw, lh);
    DrawDisclaimer(g, lw, lh);           // 免责声明：最上层覆盖，首次启动强制显示 3 秒
    Dialog::Draw(g, t, lw, lh);          // 通用模态弹窗：最顶层
    Anim::FrameCost((float)(GetTickCount64() - t0));   // 记录一帧的真实开销，供后续降频使用
}

// --------------------------------------------------- 窗口过程
static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        g_hwnd = hwnd;
        SetToastHwnd(hwnd);
        Dialog::SetHwnd(hwnd);
        g_timerGap = 16;
        SetTimer(hwnd, 1, (UINT)g_timerGap, nullptr);   // 渲染节拍：只在有变化时真正重绘
        return 0;
    }
    case WM_COMMAND: {
        if (HIWORD(wp) == EN_CHANGE) {
            HWND h = (HWND)lp;
            for (auto& e : g_edits) if (e.hwnd == h) {
                wchar_t buf[1024] = { 0 };
                GetWindowTextW(h, buf, 1024);
                if (e.box->value) *e.box->value = WToU8(buf);
                Settings::I().Save();
                e.owner->OnEditChanged(e.box);
                RequestRepaint();
                break;
            }
        }
        return 0;
    }
    case WM_CTLCOLOREDIT: {
        HDC hdc = (HDC)wp;
        SetTextColor(hdc, RGB(30, 32, 38));
        SetBkColor(hdc, RGB(255, 255, 255));
        return (LRESULT)g_editBrush;
    }
    case WM_APP_EXEC: {
        std::deque<std::function<void()>> q;
        { std::lock_guard<std::mutex> lk(g_uiMutex); q.swap(g_uiQueue); }
        for (auto& f : q) if (f) f();
        RequestPaint();
        return 0;
    }
    case WM_APP_TOAST: {
        std::deque<std::wstring> q;
        { std::lock_guard<std::mutex> lk(g_toastMutex); q.swap(g_toastQueue); }
        if (!q.empty()) { SetToastHwnd(hwnd); ShowToast(q.back()); }
        return 0;
    }
    case WM_KEYDOWN: {
        // 通用弹窗打开时：Esc 关闭弹窗（tag=-1），其余按键一律拦下
        if (Dialog::IsOpen()) {
            if (wp == VK_ESCAPE && !g_showDisclaimer) { Dialog::Close(-1); RequestPaint(); }
            return 0;
        }
        // 免责声明显示期间：键盘快捷键也一并拦下（3 秒内无法跳过）
        if (g_showDisclaimer) return 0;
        bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        if (wp == VK_ESCAPE) {
            CloseAllCombos();
            HideToast();
            RequestPaint();
            return 0;
        }
        // Ctrl+F：跳到当前页的搜索框（Mod / 整合包页）
        if (ctrl && (wp == 'F' || wp == 'f')) {
            TextBox* box = nullptr;
            if (auto* b = dynamic_cast<BrowsePage*>(g_pages[g_cur].get())) box = b->searchBox.get();
            else if (auto* m = dynamic_cast<ModpackPage*>(g_pages[g_cur].get())) box = m->searchBox.get();
            if (box && box->hwnd) { SetFocus(box->hwnd); SendMessageW(box->hwnd, EM_SETSEL, 0, -1); }
            return 0;
        }
        // Enter：首页直接启动；有下拉展开时先把它收起来（避免误启动）
        if (wp == VK_RETURN) {
            if (AnyComboOpen()) { CloseAllCombos(); return 0; }
            if (g_cur == 0) {
                if (auto* home = dynamic_cast<HomePage*>(g_pages[0].get()))
                    if (home->launchBtn && !home->launching) home->launchBtn->OnClick();
            }
            return 0;
        }
        break;      // 其它按键交给默认处理，别把系统快捷键吃掉
    }
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        RECT rc;
        GetClientRect(hwnd, &rc);
        int w = rc.right - rc.left, h = rc.bottom - rc.top;
        HDC hdc = BeginPaint(hwnd, &ps);
        HDC mem = CreateCompatibleDC(hdc);
        HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
        HGDIOBJ old = SelectObject(mem, bmp);
        {
            Gdiplus::Graphics g(mem);
            DrawAll(g, w, h);
        }
        BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
        SelectObject(mem, old);
        DeleteObject(bmp);
        DeleteDC(mem);
        EndPaint(hwnd, &ps);
        SyncEdits();
        return 0;
    }
    case WM_MOUSEMOVE: {
        g_mx = (int)(GET_X_LPARAM(lp) / g_scale);
        g_my = (int)(GET_Y_LPARAM(lp) / g_scale);
        RECT rc; GetClientRect(hwnd, &rc);
        Rect a = ClientArea((int)(rc.right / g_scale), (int)(rc.bottom / g_scale));
        if (Dialog::IsOpen()) {
            Dialog::SetHover(g_mx, g_my);
        } else if (g_my >= a.y && g_my < a.Bottom() && g_mx >= a.x) {
            g_pages[g_cur]->Move(g_mx, g_my);
        }
        // 只标记"需要重绘"，由定时器合并成一帧一次，鼠标再快也不会拖垮界面
        RequestPaint();
        return 0;
    }
    case WM_MOUSELEAVE: {
        g_mx = g_my = -1;
        RequestPaint();
        return 0;
    }
    case WM_LBUTTONDOWN: {
        // 免责声明显示期间：只允许点「关闭」按钮（10 秒后才出现），其余点击全部拦截
        if (g_showDisclaimer) {
            RECT rc; GetClientRect(hwnd, &rc);
            int mx = (int)(GET_X_LPARAM(lp) / g_scale), my = (int)(GET_Y_LPARAM(lp) / g_scale);
            if (g_disclaimerCloseBtn.Contains(mx, my)) {
                g_showDisclaimer = false;
                Settings::I().disclaimerAccepted = true;
                Settings::I().Save();
                RequestRepaint();
            }
            return 0;
        }
        SetFocus(hwnd);
        RECT rc; GetClientRect(hwnd, &rc);
        int w = (int)(rc.right / g_scale), h = (int)(rc.bottom / g_scale);
        int mx = (int)(GET_X_LPARAM(lp) / g_scale), my = (int)(GET_Y_LPARAM(lp) / g_scale);
        // 通用弹窗打开时：点击只交给弹窗处理，消费后不再下传
        if (Dialog::IsOpen()) {
            Dialog::HandleClick(mx, my);
            RequestPaint();
            return 0;
        }
        // 底部导航栏：窗口按钮 + 胶囊导航
        if (my >= h - kTitleH) {
            if (g_btnMin.Contains(mx, my)) { ShowWindow(hwnd, SW_MINIMIZE); return 0; }
            // 走统一的关闭流程：以前这里直接 PostQuitMessage，跳过了资源清理，
            // 后台加载图片的线程会在 GDI+ 关闭后继续创建 Bitmap，退出瞬间必崩。
            if (g_btnClose.Contains(mx, my)) { PostMessage(hwnd, WM_CLOSE, 0, 0); return 0; }
            for (size_t i = 0; i < g_pillRect.size(); i++) {
                if (g_pillRect[i].Contains(mx, my)) {
                    NavigateToPage(GroupFirstPage((int)i));
                    RequestPaint();
                    return 0;
                }
            }
            return 0;   // 导航栏其余部分留给拖动（NCHITTEST 返回 HTCAPTION）
        }
        // 二级标签（下载 / 更多两组都有）
        if (GroupHasSub(GroupOfPage(g_cur))) {
            for (int i = 0; i < SubCount(); i++) {
                if (g_subRect[i].Contains(mx, my)) {
                    NavigateToPage(SubPageOf(i));
                    RequestPaint();
                    return 0;
                }
            }
        }
        // 状态栏：取消正在跑的任务
        if (my >= h - kTitleH - kStatusH && g_btnTaskCancel.w > 0 && g_btnTaskCancel.Contains(mx, my)) {
            for (auto& t : TaskCenter::I().Snapshot()) if (t && !t->done.load()) t->cancel.store(true);
            ShowToast(L"已请求取消，正在停止...");
            return 0;
        }
        // 左侧「版本选择」栏
        if (mx < kSideW && my < h - kTitleH) {
            SideGeom sg = SideLayout(h);
            HomePage* home = HomePtr();
            if (sg.refresh.Contains(mx, my)) {
                if (home) {
                    home->Refresh();
                    PostToast(L"版本列表已刷新");
                    RequestPaint();
                }
                return 0;
            }
            if (sg.launch.Contains(mx, my)) {
                if (home) {
                    if (home->targets.empty()) { PostToast(L"还没有可启动的版本，先到「下载」页装一个"); return 0; }
                    NavigateToPage(0);
                    if (home->launchBtn) home->launchBtn->OnClick();
                    RequestPaint();
                }
                return 0;
            }
            if (sg.cfg.Contains(mx, my)) { NavigateToPage(5); RequestPaint(); return 0; }
            if (sg.open.Contains(mx, my)) {
                if (home) {
                    const LaunchTarget* lt = nullptr;
                    int ci = home->targetCombo ? home->targetCombo->index : -1;
                    if (ci >= 0 && ci < (int)home->targets.size()) lt = &home->targets[ci];
                    OpenInExplorer(lt ? lt->gameDir : Settings::I().GameDirPath());
                }
                return 0;
            }
            if (home) {
                for (int i = 0; i < (int)home->targets.size(); i++) {
                    Rect rr = SideRowRect(sg.list, i);
                    if (rr.Contains(mx, my) && my >= sg.list.y && my < sg.list.Bottom()) {
                        // 手写双击：同一行 420ms 内点第二次 = 选中并启动
                        static ULONGLONG lastRowAt = 0;
                        static int lastRow = -1;
                        ULONGLONG now = GetTickCount64();
                        bool dbl = (now - lastRowAt < 420 && lastRow == i);
                        lastRowAt = now; lastRow = i;
                        home->SelectTarget(i);
                        NavigateToPage(0);
                        if (dbl && home->launchBtn) home->launchBtn->OnClick();
                        RequestPaint();
                        return 0;
                    }
                }
            }
            return 0;
        }
        Rect a = ClientArea(w, h);
        if (mx >= a.x && my >= a.y && mx < a.Right() && my < a.Bottom()) {
            g_pages[g_cur]->Click(mx, my);
            // 手写双击判定：窗口类不加 CS_DBLCLKS，避免双击按钮时把 onClick 触发两次
            static ULONGLONG lastAt = 0;
            static int lastX = -1, lastY = -1;
            ULONGLONG now = GetTickCount64();
            if (now - lastAt < 420 && abs(mx - lastX) <= 3 && abs(my - lastY) <= 3)
                g_pages[g_cur]->DoubleClick(mx, my);
            lastAt = now; lastX = mx; lastY = my;
        }
        RequestPaint();
        return 0;
    }
    case WM_LBUTTONDBLCLK: {
        int mx = (int)(GET_X_LPARAM(lp) / g_scale);
        int my = (int)(GET_Y_LPARAM(lp) / g_scale);
        bool onCtl = g_pillArea.Contains(mx, my) || g_btnMin.Contains(mx, my) || g_btnClose.Contains(mx, my);
        RECT drc; GetClientRect(hwnd, &drc);
        if (my >= (int)(drc.bottom / g_scale) - kTitleH && !onCtl)
            ShowWindow(hwnd, IsZoomed(hwnd) ? SW_RESTORE : SW_MAXIMIZE);
        return 0;
    }
    case WM_MOUSEWHEEL: {
        POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        ScreenToClient(hwnd, &pt);
        pt.x = (int)(pt.x / g_scale); pt.y = (int)(pt.y / g_scale);
        int delta = GET_WHEEL_DELTA_WPARAM(wp);
        RECT rc; GetClientRect(hwnd, &rc);
        if (pt.x < kSideW && pt.y >= 0 && pt.y < (int)(rc.bottom / g_scale) - kTitleH - kStatusH) {
            HomePage* home = HomePtr();
            int n = home ? (int)home->targets.size() : 0;
            SideGeom sg = SideLayout((int)(rc.bottom / g_scale));
            int maxS = (std::max)(0, n * 56 - sg.list.h);
            g_sideScroll += delta > 0 ? -56 : 56;
            if (g_sideScroll < 0) g_sideScroll = 0;
            if (g_sideScroll > maxS) g_sideScroll = maxS;
            RequestPaint();
            return 0;
        }
        Rect a = ClientArea((int)(rc.right / g_scale), (int)(rc.bottom / g_scale));
        if (pt.x >= a.x && pt.y >= a.y && pt.x < a.Right() && pt.y < a.Bottom())
            g_pages[g_cur]->Wheel(delta, pt.x, pt.y);
        RequestPaint();
        return 0;
    }
    case WM_NCCALCSIZE: {
        // 去掉系统标题栏/边框：客户区覆盖整个窗口，标题栏由自绘完成。
        // 保留 WS_OVERLAPPEDWINDOW 样式以获得 DWM 阴影与可缩放边框。
        if (!wp) return 0;
        if (IsZoomed(hwnd)) {
            // 最大化时窗口比屏幕大出一个边框宽度，向内收缩避免内容越界
            int fx = GetSystemMetrics(SM_CXSIZEFRAME) + GetSystemMetrics(SM_CXPADDEDBORDER);
            int fy = GetSystemMetrics(SM_CYSIZEFRAME) + GetSystemMetrics(SM_CXPADDEDBORDER);
            RECT* r = (RECT*)lp;
            r->left += fx; r->top += fy; r->right -= fx; r->bottom -= fy;
        }
        return 0;
    }
    case WM_NCHITTEST: {
        POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        RECT rc; GetWindowRect(hwnd, &rc);
        // 全部转成客户区的逻辑坐标（除以 g_scale），与绘制/命中用的坐标一致。
        POINT c = pt; ScreenToClient(hwnd, &c);
        RECT cr; GetClientRect(hwnd, &cr);
        int mx = (int)(c.x / g_scale), my = (int)(c.y / g_scale);
        int lh = (int)(cr.bottom / g_scale);
        // 底部导航栏：胶囊/窗口按钮要响应点击（HTCLIENT），其余作为拖动区（HTCAPTION）。
        // 导航栏判定放在最前，避免被底部 6px 缩放边框（HTBOTTOM）抢走。
        if (my >= lh - kTitleH) {
            if (g_btnMin.Contains(mx, my) || g_btnClose.Contains(mx, my)) return HTCLIENT;
            if (g_pillArea.w > 0 && g_pillArea.Contains(mx, my)) return HTCLIENT;
            return HTCAPTION;   // 导航栏空白处：拖动窗口
        }
        // 最大化时不允许调整大小，也不给拖动区（导航栏已在上方处理），其余一律 HTCLIENT
        if (IsZoomed(hwnd)) return HTCLIENT;
        // 边缘 6px：调整大小
        int b = 6;
        bool L = pt.x < rc.left + b, R = pt.x >= rc.right - b;
        bool T = pt.y < rc.top + b, B = pt.y >= rc.bottom - b;
        if (L && T) return HTTOPLEFT;
        if (R && T) return HTTOPRIGHT;
        if (L && B) return HTBOTTOMLEFT;
        if (R && B) return HTBOTTOMRIGHT;
        if (L) return HTLEFT;
        if (R) return HTRIGHT;
        if (T) return HTTOP;
        if (B) return HTBOTTOM;
        return HTCLIENT;
    }
    case WM_DPICHANGED: {
        UpdateScale();
        for (auto& p : g_pages) p->needsLayout = true;
        RequestPaint();
        return 0;
    }
    case WM_GETMINMAXINFO: {
        MINMAXINFO* mm = (MINMAXINFO*)lp;
        mm->ptMinTrackSize.x = (int)(900 * g_scale);
        mm->ptMinTrackSize.y = (int)(560 * g_scale);
        return 0;
    }
    case WM_SIZE: {
        for (auto& p : g_pages) p->needsLayout = true;
        RequestPaint();
        return 0;
    }
    case WM_TIMER: {
        if (wp == 1) {
            // 设置 API 的文件 IPC：外部写 settings_api_in.json，这里消费并回写结果。
            // 用静态计数节流到约每 500ms 一次，避免频繁磁盘 IO。
            {
                static int s_ipcTick = 0;
                if (++s_ipcTick >= 25) { s_ipcTick = 0; SettingsAPI::I().PollIpc(); }
            }
            // USGUI 自定义页面：约每 3 秒检查一次目录，增删改 .xaml 即时生效
            {
                static int s_usguiTick = 0;
                if (++s_usguiTick >= 150) { s_usguiTick = 0; RefreshCustomPages(); }
            }
            // 统一渲染节拍：动画在跑 / 任务在跑 / 提示条在跳 / 有脏标记 -> 才真正请求重绘。
            // 完全静止时一次都不会重画，CPU 占用为 0。
            Anim::Tick();
            bool need = g_paintDirty || Anim::Active() || Anim::KeepAliveActive()
                || TaskCenter::I().HasActive() || ToastActive() || g_showDisclaimer || Dialog::IsOpen();
            g_paintDirty = false;
            if (need) InvalidateRect(hwnd, nullptr, FALSE);
            // 按实测帧耗时动态调整拍子：画面重时降到 ~30fps，保证不拖沓也不卡鼠标
            int want = Anim::FrameDelayMs();
            if (want != g_timerGap) {
                g_timerGap = want;
                SetTimer(hwnd, 1, (UINT)g_timerGap, nullptr);
            }
        }
        return 0;
    }
    case WM_CLOSE:
        // 先立退出标志，让所有后台线程尽快收手（不再发起新请求、不再碰 GDI+）
        SetAppQuitting();
        NetAbort();      // 中断进行中的网络读取（封面下载等），退出不用等 20s 超时
        // 停止陶瓦联机状态轮询线程，避免 std::thread 析构时仍 joinable 触发 terminate
        Terracotta::Client::I().StopWatching();
        // 停止设置 API 的本地 HTTP 服务
        SettingsAPI::I().StopLocalServer();
        // 请求取消还在跑的下载/安装任务，避免退出时还写半个文件
        for (auto& t : TaskCenter::I().Snapshot()) if (t && !t->done.load()) t->cancel.store(true);
        // 记住窗口位置/大小（最大化时记还原后的矩形，避免下次打开还停在最大化状态）
        {
            WINDOWPLACEMENT wp = { sizeof(wp) };
            if (GetWindowPlacement(hwnd, &wp)) {
                RECT r = wp.rcNormalPosition;
                Settings& sw = Settings::I();
                sw.launcherX = r.left;
                sw.launcherY = r.top;
                sw.launcherW = r.right - r.left;
                sw.launcherH = r.bottom - r.top;
            }
        }
        Settings::I().Save();
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        // 只做轻量收尾：立退出标志、保存设置、清理窗口资源。
        // 注意不要在这里等后台线程结束 —— 它们可能正卡在网络超时里（最长 20 秒），
        // 会让关闭变成"点了 X 没反应"。真正的终止交给 WinMain 末尾的 ExitProcess：
        // 它会硬终止所有后台线程，不存在"线程在 GDI+ 已关闭后继续跑"的窗口期。
        SetAppQuitting();
        NetAbort();      // 中断进行中的网络读取
        Settings::I().Save();
        KillTimer(hwnd, 1);
        KillTimer(hwnd, 2);
        ImgCache::I().onLoaded = nullptr;
        for (auto& e : g_edits) if (e.hwnd) { DestroyWindow(e.hwnd); e.hwnd = nullptr; }
        g_edits.clear();
        g_hwnd = nullptr;
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// 运行时生成窗口/任务栏图标：蓝色圆角方块 + 白色播放三角。
// 走资源文件的话 build.bat 还得加一步 windres，这里直接用 GDI 画一张，
// 连图标资源都不需要。
static HICON MakeAppIcon(int sz) {
    BITMAPINFO bmi;
    ZeroMemory(&bmi, sizeof(bmi));
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = sz;
    bmi.bmiHeader.biHeight = -sz;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HDC dc = CreateCompatibleDC(nullptr);
    if (!dc) return nullptr;
    HBITMAP bmp = CreateDIBSection(dc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bmp || !bits) {
        if (bmp) DeleteObject(bmp);
        DeleteDC(dc);
        return nullptr;
    }
    HGDIOBJ oldBmp = SelectObject(dc, bmp);
    memset(bits, 0, (size_t)sz * sz * 4);          // 先全透明
    HBRUSH bg = CreateSolidBrush(RGB(0, 120, 215));
    HBRUSH fg = CreateSolidBrush(RGB(255, 255, 255));
    HGDIOBJ oldBr = SelectObject(dc, bg);
    HGDIOBJ oldPen = SelectObject(dc, GetStockObject(NULL_PEN));
    RoundRect(dc, 0, 0, sz, sz, sz / 4, sz / 4);
    SelectObject(dc, fg);
    POINT pts[3];
    pts[0].x = sz * 38 / 100; pts[0].y = sz * 28 / 100;
    pts[1].x = sz * 38 / 100; pts[1].y = sz * 72 / 100;
    pts[2].x = sz * 74 / 100; pts[2].y = sz * 50 / 100;
    Polygon(dc, pts, 3);
    SelectObject(dc, oldPen);
    SelectObject(dc, oldBr);
    DeleteObject(bg);
    DeleteObject(fg);
    SelectObject(dc, oldBmp);
    DeleteDC(dc);
    // GDI 只填 RGB，alpha 要自己补：画过的像素不透明，其余保持透明
    DWORD* px = (DWORD*)bits;
    for (int i = 0; i < sz * sz; i++)
        if (px[i] & 0x00FFFFFFu) px[i] |= 0xFF000000u;
    HBITMAP mask = CreateBitmap(sz, sz, 1, 1, nullptr);
    ICONINFO ii;
    ZeroMemory(&ii, sizeof(ii));
    ii.fIcon = TRUE;
    ii.hbmColor = bmp;
    ii.hbmMask = mask;
    HICON icon = CreateIconIndirect(&ii);
    DeleteObject(bmp);
    if (mask) DeleteObject(mask);
    return icon;
}

// --------------------------------------------------- 入口
int WINAPI WinMain(HINSTANCE hInst, HINSTANCE, LPSTR, int) {
    // 设置 API 命令行模式：--get/--set/--list-settings 等，处理完直接退出，
    // 不初始化 UI（供脚本/插件调用）。结果写到 settings_cli_result.txt。
    {
        std::vector<std::string> args;
        std::string cl = GetCommandLineA();
        // 简单拆分：按空白切，去掉程序路径引号
        size_t i = 0;
        while (i < cl.size()) {
            while (i < cl.size() && (cl[i] == ' ' || cl[i] == '\t')) i++;
            if (i >= cl.size()) break;
            if (cl[i] == '"') {
                i++; size_t st = i;
                while (i < cl.size() && cl[i] != '"') i++;
                args.push_back(cl.substr(st, i - st)); if (i < cl.size()) i++;
            } else {
                size_t st = i;
                while (i < cl.size() && cl[i] != ' ' && cl[i] != '\t') i++;
                args.push_back(cl.substr(st, i - st));
            }
        }
        std::vector<char*> argv;
        for (auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
        if (SettingsAPI::HandleCommandLine((int)argv.size(), argv.data())) return 0;
    }

    Gdiplus::GdiplusStartupInput gsi;
    if (Gdiplus::GdiplusStartup(&g_gdiToken, &gsi, nullptr) != Gdiplus::Ok) {
        MessageBoxW(nullptr, L"无法初始化 GDI+", L"LightCraft", MB_ICONERROR);
        return 1;
    }
    // 高 DPI 支持
    {
        // 全部用 GetProcAddress 动态解析：老版 MinGW 头文件里没有这些声明
        HMODULE u32 = GetModuleHandleW(L"user32.dll");
        typedef BOOL(WINAPI* PFN_SetDpiCtx)(HANDLE);
        typedef BOOL(WINAPI* PFN_SetDpiAware)();
        if (u32) {
            PFN_SetDpiCtx pfn = (PFN_SetDpiCtx)GetProcAddress(u32, "SetProcessDpiAwarenessContext");
            if (pfn) pfn((HANDLE)(-4));   // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
            else {
                PFN_SetDpiAware f = (PFN_SetDpiAware)GetProcAddress(u32, "SetProcessDPIAware");
                if (f) f();
            }
        }
    }
    UpdateScale();

    Settings::I().Load();
    // 设置 API：注册全部设置项为可编程 key，启动本地 HTTP 端点供插件/脚本跨语言访问
    SettingsAPI::I().InitBuiltins();
    SettingsAPI::I().StartLocalServer(18990);
    SetLiquidGlass(Settings::I().liquidGlass);   // 实验性液态玻璃：启动时恢复开关
    HttpSetUserAgent("LightCraft/1.0 (+https://github.com/; C++ launcher)");

    // USGUI 自定义主页：缺失 USGUI 目录时自动创建示例；扫描可读取的 .xaml。
    // 只有在解析成功时才会有页面，导航栏据此决定是否追加「自定义页面」。
    UsGui::I().EnsureFolder();
    UsGui::I().Reload();
    for (size_t i = 0; i < UsGui::I().docs.size(); i++)
        if (UsGui::I().docs[i].ok) { g_customDocIdx.push_back((int)i); g_customCount++; }

    g_editFont = CreateFontW(-16, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
    g_editBrush = CreateSolidBrush(RGB(255, 255, 255));

    // 顺序必须与 GroupOfPage / kDlPages / kMorePages 严格对应
    g_pages.push_back(MakeHomePage());                        // 0 启动
    g_pages.push_back(MakeVanillaPage());                     // 1 下载 / 游戏本体
    g_pages.push_back(MakeLoaderPage());                      // 2 下载 / 加载器
    g_pages.push_back(MakeBrowsePage(MRKind::Mod));           // 3 下载 / Mod
    g_pages.push_back(MakeModpackPage());                     // 4 下载 / 整合包
    g_pages.push_back(MakeIsolatePage());                     // 5 更多 / 版本隔离
    g_pages.push_back(MakeBrowsePage(MRKind::Shader));        // 6 下载 / 光影
    g_pages.push_back(MakeBrowsePage(MRKind::ResourcePack));  // 7 下载 / 材质包
    g_pages.push_back(MakeSettingsPage());                    // 8 设置
    g_pages.push_back(MakeSavesPage());                       // 9 更多 / 存档
    g_pages.push_back(MakeShotsPage());                       // 10 更多 / 截图
    g_pages.push_back(MakeLogPage());                         // 11 更多 / 日志
    g_pages.push_back(MakeAboutPage());                       // 12 更多 / 关于
    g_pages.push_back(MakeJavaManagePage());                  // 13 更多 / Java 管理
    g_pages.push_back(MakeServersPage());                     // 14 更多 / 服务器
    g_pages.push_back(MakeMultiplayerPage());                 // 15 联机 / Terracotta 陶瓦联机
    // 16+ 自定义页面：仅在 USGUI 下存在可读取的 .xaml 时创建
    for (int idx : g_customDocIdx) g_pages.push_back(MakeUsGuiPage(idx));

    // USGUI 事件回调（页面动作需要访问主页/导航）
    // 合并到统一脏标记：自定义页面 hover / 折叠不再绕过节拍直接 InvalidateRect
    UsGui::UsGuiRepaintCb = RequestPaint;
    UsGui::LaunchGameFromCustom = [](const std::string& version, const std::string& server) {
        HomePage* home = HomePtr();
        if (!home) return;
        int sel = -1;
        std::string v = ToLower(version);
        for (size_t i = 0; i < home->targets.size(); i++) {
            if (!v.empty() && ToLower(home->targets[i].display).find(v) != std::string::npos) { sel = (int)i; break; }
        }
        if (sel < 0 && home->targetCombo) sel = home->targetCombo->index;
        if (sel < 0 || sel >= (int)home->targets.size()) {
            PostToast(L"未找到指定版本，已停留在启动页，请手动选择版本");
            NavigateToPage(0); return;
        }
        home->SelectTarget(sel);
        NavigateToPage(0);
        if (!server.empty()) Settings::I().jvmExtraArgs = "";
        if (home->launchBtn) home->launchBtn->OnClick();
        (void)server;
    };
    UsGui::SwitchPageFromCustom = [](const std::string& page) {
        // 先按页面标题精确匹配，再按导航名匹配
        std::wstring w = U8ToW(page);
        for (size_t i = 0; i < g_pages.size(); i++)
            if (g_pages[i] && g_pages[i]->title == w) { NavigateToPage((int)i); return; }
        for (int i = 0; i < NavCount(); i++)
            if (kNavNames[i] == w) { NavigateToPage(GroupFirstPage(i)); return; }
        PostToast(L"自定义页面：找不到目标页面「" + w + L"」");
    };

    SetToastHwnd(nullptr);

    WNDCLASSEXW wc = { sizeof(wc) };
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = L"LightCraftLauncherWindow";
    wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(1));
    wc.hIconSm = LoadIconW(hInst, MAKEINTRESOURCEW(1));
    wc.style = CS_HREDRAW | CS_VREDRAW;
    if (!RegisterClassExW(&wc)) {
        MessageBoxW(nullptr, L"注册窗口类失败", L"LightCraft", MB_ICONERROR);
        return 1;
    }

    // 恢复上次的窗口位置/大小（无效值回退到默认居中 1080×700）
    Settings& s_win = Settings::I();
    int w = s_win.launcherW > 0 ? (int)(s_win.launcherW * g_scale) : (int)(1080 * g_scale);
    int h = s_win.launcherH > 0 ? (int)(s_win.launcherH * g_scale) : (int)(700 * g_scale);
    int sx = s_win.launcherX, sy = s_win.launcherY;
    if (sx <= 0 && sy <= 0) {
        sx = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
        sy = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;
    } else {
        // 窗口可能被拖到已拔掉的显示器外，钳回可视范围内
        if (sx < -w + 80) sx = 0;
        if (sy < 0) sy = 0;
    }
    HWND hwnd = CreateWindowExW(WS_EX_APPWINDOW, L"LightCraftLauncherWindow", L"LightCraft Launcher",
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        sx, sy, w, h, nullptr, nullptr, hInst, nullptr);
    if (!hwnd) return 1;
    g_hwnd = hwnd;
    SetToastHwnd(hwnd);
    ImgCache::I().onLoaded = [] { if (g_hwnd) PostMessage(g_hwnd, WM_APP_EXEC, 0, 0); };

    // 后台预热 Java 检测
    // 后台探测 Java，结果写回 Settings 缓存（UI 线程不再自己扫盘）
    RunAsync([] {
        FindJavas(true);
        std::string best = FindBestJavaPath();
        PostUi([best] {
            Settings::I().detectedJava = best;
            Settings::I().Save();
            RequestRepaint();
        });
    });

    g_pages[g_cur]->OnShow();
    // 首次启动（从未确认过免责声明）→ 强制显示 3 秒覆盖层
    if (!Settings::I().disclaimerAccepted) {
        g_showDisclaimer = true;
        g_disclaimerStart = GetTickCount64();
    }
    {
        HICON icBig = MakeAppIcon(32);
        HICON icSmall = MakeAppIcon(16);
        if (icBig) SendMessageW(hwnd, WM_SETICON, ICON_BIG, (LPARAM)icBig);
        if (icSmall) SendMessageW(hwnd, WM_SETICON, ICON_SMALL, (LPARAM)icSmall);
    }
    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);

    // 启动后延迟后台检查更新：只有用户配置了 update_server.txt 才检查。
    // 公开发布不默认连 localhost，避免普通用户每次启动都做一次无意义的失败请求。
    if (FileExists(RoamingDir() / L"LightCraft" / L"update_server.txt")) {
        RunAsync([]() {
            SleepMs(3000);  // 等主界面起来再查，避免抢占启动资源
            UpdateInfo info = FetchUpdateInfo();
            if (info.hasUpdate) {
                ShowUpdateDialog(info);
            }
        });
    }

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    // 终止：立即硬杀所有后台线程。绝不能在这里调用 GdiplusShutdown ——
    // 图片加载线程可能正创建 Bitmap，GDI+ 一关它们就会访问违规（正是以前
    // 点关闭键崩溃的原因）。ExitProcess 终止的线程不会再执行任何代码，
    // 进程资源由系统统一回收，干净且无竞争。
    SetAppQuitting();
    NetAbort();
    // 不能用 ExitProcess：它会先终止其它线程再走 DLL_PROCESS_DETACH（需要加载器锁），
    // 而后台线程若正卡在 WinHTTP 等系统调用的内部锁里，就会永久死锁 —— 表现为
    // "点关闭后进程永远不退出"。TerminateProcess 直接终止整个进程，无此死锁。
    TerminateProcess(GetCurrentProcess(), 0);
    return 0;
}
