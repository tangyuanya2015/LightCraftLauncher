#include "pages.h"
#include "settings.h"
#include "updater.h"
#include <shellapi.h>
#include <algorithm>

// ==================================================================== 更多
// 存档 / 截图 / 日志 / 关于：版式统一用「一张大卡片 + 列表 + 底部操作条」，
// 与 PCL 的「更多」页一致（左侧列表、右侧/底部操作）。

static std::wstring W(const std::string& s) { return U8ToW(s); }

static void Card(Gdiplus::Graphics& g, const Theme& t, const Rect& r, const std::wstring& title) {
    FillRoundRect(g, r, 9, t.card);
    DrawRoundRect(g, r, 9, t.border, 1.0f);
    if (!title.empty())
        DrawTextAt(g, title, Rect{ r.x + 20, r.y + 12, r.w - 40, 24 }, 14.5f, t.text, true, 0);
}

static void Badge(Gdiplus::Graphics& g, const Rect& r, const std::wstring& s,
    Gdiplus::Color bg, Gdiplus::Color fg) {
    FillRoundRect(g, r, r.h / 2, bg);
    DrawTextAt(g, s, r, 10.5f, fg, false, 1);
}

struct FileItem {
    std::wstring name;
    fs::path path;
    uint64_t bytes = 0;
    FILETIME ft = { 0, 0 };
    bool dir = false;
};

static std::vector<FileItem> ListDir(const fs::path& p) {
    std::vector<FileItem> out;
    std::wstring pat = p.wstring();
    if (pat.empty()) return out;
    if (pat[pat.size() - 1] != L'\\' && pat[pat.size() - 1] != L'/') pat += L'\\';
    pat += L'*';
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pat.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return out;
    do {
        if (fd.cFileName[0] == L'.' &&
            (fd.cFileName[1] == 0 || (fd.cFileName[1] == L'.' && fd.cFileName[2] == 0))) continue;
        FileItem it;
        it.name = fd.cFileName;
        it.path = p / fd.cFileName;
        it.dir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        it.bytes = ((uint64_t)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
        it.ft = fd.ftLastWriteTime;
        out.push_back(it);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return out;
}

static std::wstring TimeStr(const FILETIME& ft) {
    FILETIME lc;
    FileTimeToLocalFileTime(&ft, &lc);
    SYSTEMTIME st;
    FileTimeToSystemTime(&lc, &st);
    return FormatW(L"%04d-%02d-%02d %02d:%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute);
}

static uint64_t DirSizeOf(const fs::path& p, int depth = 0) {
    uint64_t n = 0;
    for (auto& e : ListDir(p)) {
        if (e.dir) { if (depth < 3) n += DirSizeOf(e.path, depth + 1); }
        else n += e.bytes;
    }
    return n;
}

struct GameRoot { fs::path dir; std::wstring label; };

// 公共目录 + 每个隔离版本 + 每个整合包实例（存档/截图/日志分布在这些地方）
static std::vector<GameRoot> GameRoots() {
    std::vector<GameRoot> out;
    Settings& s = Settings::I();
    fs::path gd = s.GameDirPath();
    GameRoot common; common.dir = gd; common.label = L"公共目录";
    out.push_back(common);
    for (auto& v : ScanLocalVersions(gd)) {
        if (!IsolateEffective(gd, v.dir)) continue;
        GameRoot r; r.dir = VersionFolder(gd, v.dir); r.label = W(v.id);
        out.push_back(r);
    }
    for (auto& in : ScanInstances(gd)) {
        GameRoot r; r.dir = gd / L"instances" / W(in.dir); r.label = W(in.name);
        out.push_back(r);
    }
    return out;
}

// 读文本：先按 UTF-8 严格解码，失败则按 ANSI（游戏日志常是 GBK）
static std::wstring ReadTextSmart(const fs::path& p, size_t maxBytes) {
    std::vector<uint8_t> raw;
    if (!ReadBytes(p, raw) || raw.empty()) return L"";
    if (raw.size() > maxBytes) raw.erase(raw.begin(), raw.begin() + (raw.size() - maxBytes));
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
        (const char*)raw.data(), (int)raw.size(), nullptr, 0);
    UINT cp = CP_UTF8;
    if (n <= 0) { cp = CP_ACP; n = MultiByteToWideChar(CP_ACP, 0, (const char*)raw.data(), (int)raw.size(), nullptr, 0); }
    if (n <= 0) return L"";
    std::wstring out((size_t)n, L'\0');
    MultiByteToWideChar(cp, 0, (const char*)raw.data(), (int)raw.size(), &out[0], n);
    return out;
}

// 复制整个目录（存档备份用；不依赖 std::filesystem::copy 的兼容性）
static bool CopyDirRec(const fs::path& from, const fs::path& to) {
    if (!MakeDirs(to)) return false;
    bool ok = true;
    for (auto& e : ListDir(from)) {
        if (e.dir) { if (!CopyDirRec(e.path, to / e.name)) ok = false; }
        else {
            std::vector<uint8_t> b;
            if (ReadBytes(e.path, b)) { if (!WriteBytes(to / e.name, b.data(), b.size())) ok = false; }
            else ok = false;
        }
    }
    return ok;
}

// ==================================================================== 存档
void SavesPage::Build() {
    title = L"存档";
    refreshBtn = std::make_shared<Button>(); refreshBtn->text = L"刷新"; refreshBtn->size = 12;
    openBtn = std::make_shared<Button>(); openBtn->text = L"打开存档目录"; openBtn->size = 12;
    backupBtn = std::make_shared<Button>(); backupBtn->text = L"备份"; backupBtn->size = 12;
    delBtn = std::make_shared<Button>(); delBtn->text = L"删除"; delBtn->kind = BtnKind::Danger; delBtn->size = 12;
    Add(refreshBtn); Add(openBtn); Add(backupBtn); Add(delBtn);

    refreshBtn->onClick = [this] { Refresh(); };
    openBtn->onClick = [this] {
        if (sel >= 0 && sel < (int)items.size()) OpenInExplorer(items[sel].path);
        else OpenInExplorer(Settings::I().GameDirPath() / L"saves");
    };
    backupBtn->onClick = [this] {
        if (sel < 0 || sel >= (int)items.size()) { ShowToast(L"先在列表里选一个存档"); return; }
        SaveEntry e = items[sel];
        SYSTEMTIME now;
        GetLocalTime(&now);
        fs::path dst = Settings::I().GameDirPath() / L"backups" / L"saves"
            / (e.name + FormatW(L"-%04d%02d%02d-%02d%02d%02d", now.wYear, now.wMonth, now.wDay,
                now.wHour, now.wMinute, now.wSecond));
        if (CopyDirRec(e.path, dst)) {
            SetStatus(L"已备份到 " + EllipsisMiddle(dst.wstring(), 24, 18));
            ShowToast(L"备份完成");
            OpenInExplorer(dst.parent_path());
        } else {
            SetStatus(L"备份失败，请检查磁盘空间与权限");
            ShowToast(L"备份失败");
        }
        RequestRepaint();
    };
    delBtn->onClick = [this] {
        if (sel < 0 || sel >= (int)items.size()) { ShowToast(L"先在列表里选一个存档"); return; }
        SaveEntry e = items[sel];
        std::wstring msg = L"确定要删除存档「" + e.name + L"」吗？\n建议先点「备份」，删掉就找不回来了。";
        if (MessageBoxW(MainHwnd(), msg.c_str(), L"确认删除", MB_YESNO | MB_ICONWARNING) != IDYES) return;
        RemovePath(e.path);
        sel = -1;
        Refresh();
        ShowToast(L"存档已删除");
    };
}

void SavesPage::Refresh() {
    items.clear();
    for (auto& r : GameRoots()) {
        for (auto& e : ListDir(r.dir / L"saves")) {
            if (!e.dir) continue;
            SaveEntry it;
            it.name = e.name;
            it.where = r.label;
            it.path = e.path;
            it.bytes = DirSizeOf(e.path);
            it.time = TimeStr(e.ft);
            items.push_back(it);
        }
    }
    std::sort(items.begin(), items.end(),
        [](const SaveEntry& a, const SaveEntry& b) { return a.time > b.time; });
    if (sel >= (int)items.size()) sel = (int)items.size() - 1;
    SetStatus(items.empty() ? L"没有找到存档" : FormatW(L"共 %d 个存档", (int)items.size()));
    RequestRepaint();
}

void SavesPage::OnShow() { Refresh(); }

void SavesPage::Layout(const Rect& a) {
    int pad = 16;
    Rect card{ a.x + pad, a.y + pad, a.w - pad * 2, a.h - pad * 2 };
    int listH = card.h - 46 - 58;
    if (listH < 60) listH = 60;
    contentH = (int)items.size() * 48;
    ClampScroll(listH);
    int by = card.Bottom() - 46;
    refreshBtn->r = { card.Right() - 84, by, 64, 32 };
    openBtn->r = { refreshBtn->r.x - 128, by, 118, 32 };
    backupBtn->r = { card.x + 20, by, 78, 32 };
    delBtn->r = { card.x + 106, by, 64, 32 };
}

static Rect SaveRow(const Rect& card, int i, int scroll) {
    return { card.x + 12, card.y + 46 + i * 48 - scroll, card.w - 24, 42 };
}

void SavesPage::Draw(Gdiplus::Graphics& g, const Rect& a, const Theme& t) {
    int pad = 16;
    Rect card{ a.x + pad, a.y + pad, a.w - pad * 2, a.h - pad * 2 };
    Card(g, t, card, FormatW(L"存档管理（%d）", (int)items.size()));
    int listY = card.y + 46;
    int listH = card.h - 46 - 58;
    if (listH < 60) listH = 60;
    Rect listR{ card.x + 2, listY, card.w - 4, listH };

    // 表头
    DrawTextAt(g, L"存档名称", Rect{ card.x + 26, listY, 260, 20 }, 11, t.text3, false, 0);
    DrawTextAt(g, L"来源", Rect{ card.Right() - 340, listY, 100, 20 }, 11, t.text3, false, 0);
    DrawTextAt(g, L"大小", Rect{ card.Right() - 240, listY, 80, 20 }, 11, t.text3, false, 0);
    DrawTextAt(g, L"最后修改", Rect{ card.Right() - 168, listY, 140, 20 }, 11, t.text3, false, 0);

    g.SetClip(Gdiplus::Rect(listR.x, listR.y + 20, listR.w, listR.h - 20));
    for (size_t i = 0; i < items.size(); i++) {
        Rect rr = SaveRow(card, (int)i, scroll);
        rr.y += 20;
        if (rr.y > listY + listH || rr.Bottom() < listY) continue;
        bool selected = ((int)i == sel);
        bool hov = rr.Contains(lastMx, lastMy);
        FillRoundRect(g, rr, 7, selected ? t.accentSoft : (hov ? t.hover : t.card));
        if (selected) FillRoundRect(g, Rect{ rr.x, rr.y + 9, 3, rr.h - 18 }, 2, t.accent);
        DrawTextAt(g, EllipsisEnd(items[i].name, 26),
            Rect{ rr.x + 14, rr.y, 250, rr.h }, 13, selected ? t.accent : t.text, selected, 0);
        Badge(g, Rect{ rr.Right() - 328, rr.y + 9, 88, 22 }, EllipsisEnd(items[i].where, 10),
            Gdiplus::Color(240, 244, 250), t.text2);
        DrawTextAt(g, U8ToW(SizeStr(items[i].bytes)),
            Rect{ rr.Right() - 228, rr.y, 76, rr.h }, 11.5f, t.text2, false, 0);
        DrawTextAt(g, items[i].time, Rect{ rr.Right() - 156, rr.y, 148, rr.h }, 11.5f, t.text2, false, 0);
    }
    g.ResetClip();
    {
        Rect sbR{ listR.x, listR.y + 20, listR.w + 12, listR.h - 20 };
        DrawScrollBar(g, t, sbR, contentH, listH - 20, scroll);
    }
    if (items.empty())
        DrawEmptyState(g, t, listR, L"这里还没有存档",
            L"进入游戏存一次档，或者从别处把一个世界文件夹拷进 saves 目录", false);

    Page::Draw(g, a, t);
    std::wstring st = GetStatus();
    if (!st.empty())
        DrawTextAt(g, st, Rect{ card.x + 186, card.Bottom() - 44, card.w - 400, 28 }, 11.5f, t.text3, false, 0);
}

void SavesPage::Click(int mx, int my) {
    int pad = 16;
    Rect card{ area.x + pad, area.y + pad, area.w - pad * 2, area.h - pad * 2 };
    int listY = card.y + 46;
    int listH = card.h - 46 - 58;
    for (size_t i = 0; i < items.size(); i++) {
        Rect rr = SaveRow(card, (int)i, scroll);
        rr.y += 20;
        if (rr.Contains(mx, my) && my >= listY && my < listY + listH) {
            sel = (int)i;
            RequestRepaint();
            return;
        }
    }
    Page::Click(mx, my);
}

bool SavesPage::Wheel(int delta, int, int) {
    int pad = 16;
    int listH = area.h - pad * 2 - 46 - 58;
    if (listH < 60) listH = 60;
    int before = scroll;
    scroll += delta > 0 ? -60 : 60;
    ClampScroll(listH - 20);
    if (scroll != before) { needsLayout = true; RequestRepaint(); }
    return true;
}

// ==================================================================== 截图
void ShotsPage::Build() {
    title = L"截图";
    refreshBtn = std::make_shared<Button>(); refreshBtn->text = L"刷新"; refreshBtn->size = 12;
    openBtn = std::make_shared<Button>(); openBtn->text = L"打开图片"; openBtn->size = 12;
    folderBtn = std::make_shared<Button>(); folderBtn->text = L"打开截图目录"; folderBtn->size = 12;
    delBtn = std::make_shared<Button>(); delBtn->text = L"删除"; delBtn->kind = BtnKind::Danger; delBtn->size = 12;
    Add(refreshBtn); Add(openBtn); Add(folderBtn); Add(delBtn);

    refreshBtn->onClick = [this] { Refresh(); };
    openBtn->onClick = [this] {
        if (sel < 0 || sel >= (int)items.size()) { ShowToast(L"先点一张截图"); return; }
        ShellExecuteW(nullptr, L"open", items[sel].path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    };
    folderBtn->onClick = [this] {
        if (sel >= 0 && sel < (int)items.size()) OpenInExplorer(items[sel].path.parent_path());
        else OpenInExplorer(Settings::I().GameDirPath() / L"screenshots");
    };
    delBtn->onClick = [this] {
        if (sel < 0 || sel >= (int)items.size()) { ShowToast(L"先点一张截图"); return; }
        ShotEntry e = items[sel];
        std::wstring msg = L"确定要删除截图「" + e.name + L"」吗？";
        if (MessageBoxW(MainHwnd(), msg.c_str(), L"确认删除", MB_YESNO | MB_ICONWARNING) != IDYES) return;
        RemovePath(e.path);
        sel = -1;
        Refresh();
        ShowToast(L"截图已删除");
    };
}

void ShotsPage::Refresh() {
    items.clear();
    for (auto& r : GameRoots()) {
        for (auto& e : ListDir(r.dir / L"screenshots")) {
            if (e.dir) continue;
            std::string lower = ToLower(WToU8(e.name));
            if (!EndsWith(lower, ".png") && !EndsWith(lower, ".jpg") && !EndsWith(lower, ".jpeg")) continue;
            ShotEntry it;
            it.path = e.path;
            it.name = e.name;
            it.where = r.label;
            it.time = TimeStr(e.ft);
            items.push_back(it);
        }
    }
    std::sort(items.begin(), items.end(),
        [](const ShotEntry& a, const ShotEntry& b) { return a.time > b.time; });
    if (sel >= (int)items.size()) sel = (int)items.size() - 1;
    SetStatus(items.empty() ? L"没有找到截图" : FormatW(L"共 %d 张截图", (int)items.size()));
    RequestRepaint();
}

void ShotsPage::OnShow() {
    ImgCache::I().onLoaded = [] { RequestRepaint(); };
    Refresh();
}

void ShotsPage::Layout(const Rect& a) {
    int pad = 16;
    Rect card{ a.x + pad, a.y + pad, a.w - pad * 2, a.h - pad * 2 };
    int gridH = card.h - 46 - 58;
    if (gridH < 80) gridH = 80;
    // 每格 176x132（含文件名），按宽度算列数
    int cellW = 176, cellH = 132, gap = 12;
    int cols = (card.w - 40 + gap) / (cellW + gap);
    if (cols < 1) cols = 1;
    int rows = ((int)items.size() + cols - 1) / cols;
    contentH = rows * (cellH + gap);
    ClampScroll(gridH);
    int by = card.Bottom() - 46;
    refreshBtn->r = { card.Right() - 84, by, 64, 32 };
    folderBtn->r = { refreshBtn->r.x - 146, by, 136, 32 };
    openBtn->r = { folderBtn->r.x - 114, by, 104, 32 };
    delBtn->r = { card.x + 20, by, 64, 32 };
}

void ShotsPage::Draw(Gdiplus::Graphics& g, const Rect& a, const Theme& t) {
    int pad = 16;
    Rect card{ a.x + pad, a.y + pad, a.w - pad * 2, a.h - pad * 2 };
    Card(g, t, card, FormatW(L"截图管理（%d）", (int)items.size()));
    int gridY = card.y + 46;
    int gridH = card.h - 46 - 58;
    if (gridH < 80) gridH = 80;
    Rect gridR{ card.x + 20, gridY, card.w - 40, gridH };
    int cellW = 176, cellH = 132, gap = 12;
    int cols = (gridR.w + gap) / (cellW + gap);
    if (cols < 1) cols = 1;

    g.SetClip(Gdiplus::Rect(gridR.x, gridR.y, gridR.w, gridR.h));
    for (size_t i = 0; i < items.size(); i++) {
        int c = (int)i % cols, r = (int)i / cols;
        Rect cell{ gridR.x + c * (cellW + gap), gridR.y + r * (cellH + gap) - scroll, cellW, cellH };
        if (cell.y > gridR.Bottom() || cell.Bottom() < gridR.y) continue;
        bool selected = ((int)i == sel);
        bool hov = cell.Contains(lastMx, lastMy);
        Rect th{ cell.x, cell.y, cellW, cellH - 26 };
        FillRoundRect(g, th, 8, hov ? t.hover : Gdiplus::Color(244, 246, 250));
        if (selected) DrawRoundRect(g, th, 8, t.accent, 2.0f);
        auto bmp = ImgCache::I().Get("file://" + WToU8(items[i].path.wstring()));
        if (bmp) {
            DrawImageFit(g, bmp.get(), th.Inset(selected ? 2 : 0), 8);
        } else {
            // 还没解码出来：画一个相框占位
            int cx = th.x + th.w / 2, cy = th.y + th.h / 2;
            Gdiplus::Pen pen(t.text3, 1.4f);
            g.DrawRectangle(&pen, cx - 13, cy - 10, 26, 20);
            g.DrawLine(&pen, cx - 13, cy + 6, cx - 4, cy - 3);
            g.DrawLine(&pen, cx - 4, cy - 3, cx + 5, cy + 6);
            g.DrawEllipse(&pen, cx + 3, cy - 6, 5, 5);
        }
        DrawTextAt(g, EllipsisEnd(items[i].name, 24),
            Rect{ cell.x + 2, th.Bottom() + 2, cellW - 4, 22 }, 11, selected ? t.accent : t.text2, false, 0);
    }
    g.ResetClip();
    {
        Rect sbR{ gridR.x, gridR.y, gridR.w + 12, gridR.h };
        DrawScrollBar(g, t, sbR, contentH, gridH, scroll);
    }
    if (items.empty())
        DrawEmptyState(g, t, gridR, L"还没有截图",
            L"在游戏里按 F2 截一张，就会自动出现在这里", false);

    Page::Draw(g, a, t);
    std::wstring st = GetStatus();
    if (!st.empty())
        DrawTextAt(g, st, Rect{ card.x + 96, card.Bottom() - 44, card.w - 420, 28 }, 11.5f, t.text3, false, 0);
}

void ShotsPage::Click(int mx, int my) {
    int pad = 16;
    Rect card{ area.x + pad, area.y + pad, area.w - pad * 2, area.h - pad * 2 };
    Rect gridR{ card.x + 20, card.y + 46, card.w - 40, card.h - 46 - 58 };
    int cellW = 176, cellH = 132, gap = 12;
    int cols = (gridR.w + gap) / (cellW + gap);
    if (cols < 1) cols = 1;
    for (size_t i = 0; i < items.size(); i++) {
        int c = (int)i % cols, r = (int)i / cols;
        Rect cell{ gridR.x + c * (cellW + gap), gridR.y + r * (cellH + gap) - scroll, cellW, cellH };
        if (cell.Contains(mx, my) && my >= gridR.y && my < gridR.Bottom()) {
            if (sel == (int)i)   // 再点一次 = 打开图片
                ShellExecuteW(nullptr, L"open", items[i].path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            sel = (int)i;
            RequestRepaint();
            return;
        }
    }
    Page::Click(mx, my);
}

bool ShotsPage::Wheel(int delta, int, int) {
    int pad = 16;
    int gridH = area.h - pad * 2 - 46 - 58;
    if (gridH < 80) gridH = 80;
    int before = scroll;
    scroll += delta > 0 ? -60 : 60;
    ClampScroll(gridH);
    if (scroll != before) { needsLayout = true; RequestRepaint(); }
    return true;
}

// ==================================================================== 日志
void LogPage::Build() {
    title = L"日志";
    refreshBtn = std::make_shared<Button>(); refreshBtn->text = L"刷新"; refreshBtn->size = 12;
    folderBtn = std::make_shared<Button>(); folderBtn->text = L"打开日志目录"; folderBtn->size = 12;
    tailBtn = std::make_shared<Button>(); tailBtn->text = L"跳到末尾"; tailBtn->size = 12;
    Add(refreshBtn); Add(folderBtn); Add(tailBtn);

    refreshBtn->onClick = [this] { Refresh(); };
    folderBtn->onClick = [this] {
        if (sel >= 0 && sel < (int)items.size()) OpenInExplorer(items[sel].path.parent_path());
        else OpenInExplorer(Settings::I().GameDirPath() / L"logs");
    };
    tailBtn->onClick = [this] {
        int viewH = area.h - 32 - 46 - 56;
        int total = (int)lines.size() * 17;
        scroll = (std::max)(0, total - viewH);
        RequestRepaint();
    };
}

void LogPage::Refresh() {
    items.clear();
    for (auto& r : GameRoots()) {
        for (auto& e : ListDir(r.dir / L"logs")) {
            if (e.dir) continue;
            std::string lower = ToLower(WToU8(e.name));
            if (!EndsWith(lower, ".log") && !EndsWith(lower, ".txt")) continue;
            LogEntry it;
            it.path = e.path;
            it.name = e.name;
            it.where = r.label;
            it.time = TimeStr(e.ft);
            it.bytes = e.bytes;
            items.push_back(it);
        }
    }
    std::sort(items.begin(), items.end(),
        [](const LogEntry& a, const LogEntry& b) { return a.time > b.time; });
    if (sel < 0 && !items.empty()) sel = 0;
    if (sel >= (int)items.size()) sel = (int)items.size() - 1;
    SetStatus(items.empty() ? L"没有找到日志文件" : L"");
    Load();
    RequestRepaint();
}

void LogPage::Load() {
    lines.clear();
    scroll = 0;
    if (sel < 0 || sel >= (int)items.size()) return;
    std::wstring txt = ReadTextSmart(items[sel].path, 512 * 1024);
    size_t start = 0;
    while (start <= txt.size()) {
        size_t e = txt.find(L'\n', start);
        if (e == std::wstring::npos) {
            if (start < txt.size()) lines.push_back(txt.substr(start));
            break;
        }
        std::wstring ln = txt.substr(start, e - start);
        if (!ln.empty() && ln[ln.size() - 1] == L'\r') ln.erase(ln.size() - 1);
        lines.push_back(ln);
        start = e + 1;
    }
    if (lines.size() > 4000) lines.erase(lines.begin(), lines.begin() + (lines.size() - 4000));
    lscroll = 0;
    scroll = 1 << 29;      // 让 Layout 夹到最底部（日志最新内容在末尾）
}

void LogPage::OnShow() { Refresh(); }

void LogPage::Layout(const Rect& a) {
    int pad = 16;
    Rect card{ a.x + pad, a.y + pad, a.w - pad * 2, a.h - pad * 2 };
    int listW = (std::min)(300, (std::max)(200, card.w / 3));
    int by = card.Bottom() - 46;
    refreshBtn->r = { card.Right() - 84, by, 64, 32 };
    folderBtn->r = { refreshBtn->r.x - 146, by, 136, 32 };
    tailBtn->r = { card.x + 20, by, 88, 32 };
    int listH = card.h - 46 - 56;
    if (listH < 60) listH = 60;
    contentH = (int)items.size() * 44;
    // 日志正文的滚动范围（右侧）
    int viewH = listH;
    int total = (int)lines.size() * 17;
    if (scroll > total - viewH) scroll = (std::max)(0, total - viewH);
    (void)listW;
}

void LogPage::Draw(Gdiplus::Graphics& g, const Rect& a, const Theme& t) {
    int pad = 16;
    Rect card{ a.x + pad, a.y + pad, a.w - pad * 2, a.h - pad * 2 };
    Card(g, t, card, L"日志查看");
    int listY = card.y + 46;
    int listH = card.h - 46 - 56;
    if (listH < 60) listH = 60;
    int listW = (std::min)(300, (std::max)(200, card.w / 3));

    // ---- 左侧文件列表
    Rect listR{ card.x + 12, listY, listW, listH };
    g.SetClip(Gdiplus::Rect(listR.x, listR.y, listR.w, listR.h));
    for (size_t i = 0; i < items.size(); i++) {
        Rect rr{ listR.x, listR.y + (int)i * 44 - lscroll, listR.w - 6, 40 };
        if (rr.y > listR.Bottom() || rr.Bottom() < listR.y) continue;
        bool selected = ((int)i == sel);
        FillRoundRect(g, rr, 7, selected ? t.accentSoft : (rr.Contains(lastMx, lastMy) ? t.hover : t.card));
        DrawTextAt(g, EllipsisEnd(items[i].name, 22),
            Rect{ rr.x + 10, rr.y + 2, rr.w - 20, 22 }, 12.5f, selected ? t.accent : t.text, selected, 0);
        DrawTextAt(g, items[i].where + L" · " + items[i].time,
            Rect{ rr.x + 10, rr.y + 21, rr.w - 20, 18 }, 10.5f, t.text3, false, 0);
    }
    g.ResetClip();
    {
        Rect sbR{ listR.x - 4, listR.y, listR.w + 4, listR.h };
        DrawScrollBar(g, t, sbR, (int)items.size() * 44, listH, lscroll);
    }
    if (items.empty())
        DrawEmptyState(g, t, listR, L"没有日志", L"启动一次游戏，日志会写到 logs 目录", false);

    // ---- 右侧正文
    int px = card.x + 12 + listW + 10;
    int pw = card.Right() - 12 - px;
    Rect pane{ px, listY, pw, listH };
    FillRoundRect(g, pane, 8, Gdiplus::Color(247, 249, 252));
    DrawRoundRect(g, pane, 8, t.border, 1.0f);
    g.SetClip(Gdiplus::Rect(pane.x + 2, pane.y + 2, pane.w - 4, pane.h - 4));
    int lineH = 17;
    int first = (std::max)(0, scroll / lineH);
    int lastLine = (std::min)((int)lines.size(), first + pane.h / lineH + 2);
    for (int i = first; i < lastLine; i++) {
        int y = pane.y + 6 + i * lineH - scroll;
        Gdiplus::Color c = t.text2;
        const std::wstring& s = lines[i];
        if (s.find(L"/WARN") != std::wstring::npos || s.find(L"WARN") == 0) c = Gdiplus::Color(180, 120, 20);
        if (s.find(L"/ERROR") != std::wstring::npos || s.find(L"ERROR") != std::wstring::npos ||
            s.find(L"Exception") != std::wstring::npos) c = Gdiplus::Color(200, 66, 60);
        DrawTextAt(g, s, Rect{ pane.x + 10, y, pane.w - 20, lineH }, 10.5f, c, false, 0);
    }
    g.ResetClip();
    {
        int viewH = pane.h;
        int total = (int)lines.size() * lineH;
        Rect sbR{ pane.x, pane.y, pane.w + 10, pane.h };
        DrawScrollBar(g, t, sbR, total, viewH, scroll);
    }
    if (lines.empty() && !items.empty())
        DrawTextAt(g, L"这个日志文件是空的", pane, 12, t.text3, false, 1);

    Page::Draw(g, a, t);
    std::wstring st = GetStatus();
    if (!st.empty())
        DrawTextAt(g, st, Rect{ card.x + 122, card.Bottom() - 44, card.w - 320, 28 }, 11.5f, t.text3, false, 0);
}

void LogPage::Click(int mx, int my) {
    int pad = 16;
    Rect card{ area.x + pad, area.y + pad, area.w - pad * 2, area.h - pad * 2 };
    int listY = card.y + 46;
    int listH = card.h - 46 - 56;
    int listW = (std::min)(300, (std::max)(200, card.w / 3));
    for (size_t i = 0; i < items.size(); i++) {
        Rect rr{ card.x + 12, listY + (int)i * 44 - lscroll, listW - 6, 40 };
        if (rr.Contains(mx, my) && my >= listY && my < listY + listH) {
            if (sel != (int)i) { sel = (int)i; Load(); }
            RequestRepaint();
            return;
        }
    }
    Page::Click(mx, my);
}

bool LogPage::Wheel(int delta, int mx, int) {
    int pad = 16;
    int cardW = area.w - pad * 2;
    int listW = (std::min)(300, (std::max)(200, cardW / 3));
    int listH = area.h - pad * 2 - 46 - 56;
    if (listH < 60) listH = 60;
    // 鼠标在左侧文件列表上：滚文件列表；在右侧正文上：滚日志内容
    if (mx < area.x + pad + listW + 12) {
        int before2 = lscroll;
        lscroll += delta > 0 ? -60 : 60;
        int maxS2 = (std::max)(0, (int)items.size() * 44 - listH);
        if (lscroll < 0) lscroll = 0;
        if (lscroll > maxS2) lscroll = maxS2;
        if (lscroll != before2) { RequestRepaint(); return true; }
        return true;
    }
    int before = scroll;
    scroll += delta > 0 ? -60 : 60;
    int total = (int)lines.size() * 17;
    int maxS = (std::max)(0, total - listH);
    if (scroll < 0) scroll = 0;
    if (scroll > maxS) scroll = maxS;
    if (scroll != before) { needsLayout = true; RequestRepaint(); }
    return true;
}

// ==================================================================== 关于
void AboutPage::Build() {
    title = L"关于";
    cfgBtn = std::make_shared<Button>(); cfgBtn->text = L"打开配置目录"; cfgBtn->size = 12;
    dirBtn = std::make_shared<Button>(); dirBtn->text = L"打开游戏目录"; dirBtn->size = 12;
    logBtn = std::make_shared<Button>(); logBtn->text = L"打开日志目录"; logBtn->size = 12;
    updateBtn = std::make_shared<Button>(); updateBtn->text = L"检查更新"; updateBtn->size = 12;
    updateBtn->kind = BtnKind::Primary;   // 显眼入口，避免用户找不到
    Add(cfgBtn); Add(dirBtn); Add(logBtn); Add(updateBtn);
    cfgBtn->onClick = [] { OpenInExplorer(RoamingDir() / L"LightCraft"); };
    dirBtn->onClick = [] { OpenInExplorer(Settings::I().GameDirPath()); };
    logBtn->onClick = [] { OpenInExplorer(Settings::I().GameDirPath() / L"logs"); };
    updateBtn->onClick = [] {
        ShowToast(L"正在检查更新…");
        CheckUpdateAsync([](const UpdateInfo& info) {
            if (info.hasUpdate) {
                ShowUpdateDialog(info);
                return;
            }
            PostUi([info]() {
                std::vector<Dialog::Btn> bs;
                Dialog::Btn b;
                b.text = L"知道了";
                b.kind = Dialog::BtnKind::Normal;
                b.tag = 0;
                bs.push_back(b);
                std::wstring msg;
                if (!info.reachable) {
                    msg = L"无法连接更新服务端：" + U8ToW(UpdateServerBase())
                        + L"\n请确认服务已启动，或修改配置目录中的 update_server.txt。";
                } else {
                    msg = L"当前已是最新版本 v" + U8ToW(CurrentVersion()) + L"。";
                }
                Dialog::Show(L"检查更新", msg, bs, nullptr);
            });
        });
    };
}

void AboutPage::OnShow() {}

void AboutPage::Layout(const Rect& a) {
    int pad = 16;
    Rect card{ a.x + pad, a.y + pad, a.w - pad * 2, a.h - pad * 2 };
    // 四个按钮按可用宽度自动折行：窄窗口不再把「检查更新」挤出卡片。
    int bw = 132, bh = 36, gap = 8;
    int cols = (card.w - 48 + gap) / (bw + gap);
    if (cols < 1) cols = 1;
    if (cols > 4) cols = 4;
    int rows = (4 + cols - 1) / cols;
    int y0 = card.Bottom() - 20 - rows * bh - (rows - 1) * gap;
    Button* bs[4] = { cfgBtn.get(), dirBtn.get(), logBtn.get(), updateBtn.get() };
    for (int i = 0; i < 4; i++) {
        int c = i % cols, r = i / cols;
        bs[i]->r = { card.x + 24 + c * (bw + gap), y0 + r * (bh + gap), bw, bh };
    }
}

void AboutPage::Draw(Gdiplus::Graphics& g, const Rect& a, const Theme& t) {
    int pad = 16;
    Rect card{ a.x + pad, a.y + pad, a.w - pad * 2, a.h - pad * 2 };
    Card(g, t, card, L"关于 LightCraft Launcher");

    // 头部：图标 + 名称 + 版本
    Rect icon{ card.x + 24, card.y + 52, 56, 56 };
    FillRoundRect(g, icon, 12, t.accent);
    {
        Gdiplus::SolidBrush b(Gdiplus::Color(255, 255, 255));
        Gdiplus::Point tri[3] = {
            Gdiplus::Point(icon.x + 20, icon.y + 16),
            Gdiplus::Point(icon.x + 40, icon.y + 28),
            Gdiplus::Point(icon.x + 20, icon.y + 40) };
        g.FillPolygon(&b, tri, 3);
    }
    DrawTextAt(g, L"LightCraft Launcher", Rect{ card.x + 94, card.y + 50, 420, 30 }, 19, t.text, true, 0);
    int textW = (std::max)(60, card.w - 140);
    DrawTextAt(g, L"版本 " + U8ToW(CurrentVersion()) + L"  ·  C++ / Win32 / GDI+ 手写，无第三方运行库",
        Rect{ card.x + 94, card.y + 80, textW, 22 }, 12, t.text2, false, 0);
    DrawTextAt(g, L"界面风格对标 PCL（Plain Craft Launcher 2）",
        Rect{ card.x + 94, card.y + 102, textW, 22 }, 11.5f, t.text3, false, 0);
    DrawTextAt(g, L"更新源：" + U8ToW(UpdateServerBase()) + L"  ·  配置目录 update_server.txt 可修改",
        Rect{ card.x + 94, card.y + 124, textW, 22 }, 11, t.text3, false, 0);

    int y = card.y + 148;
    DrawTextAt(g, L"快捷键", Rect{ card.x + 24, y, 200, 22 }, 13.5f, t.text, true, 0);
    y += 28;
    static const wchar_t* kKeys[4][2] = {
        { L"Enter", L"启动当前选中的版本（有下拉展开时先收起）" },
        { L"Esc", L"收起展开的下拉、关掉提示条" },
        { L"Ctrl + F", L"跳到 Mod / 整合包页的搜索框并全选" },
        { L"双击版本", L"在左侧「版本选择」里双击 = 选中并直接启动" },
    };
    for (int i = 0; i < 4; i++) {
        Rect kb{ card.x + 24, y + i * 30, 96, 24 };
        FillRoundRect(g, kb, 6, Gdiplus::Color(244, 246, 250));
        DrawTextAt(g, kKeys[i][0], kb, 11, t.text2, false, 1);
        DrawTextAt(g, kKeys[i][1], Rect{ card.x + 132, y + i * 30, (std::max)(60, card.w - 170), 24 }, 12, t.text2, false, 0);
    }
    y += 4 * 30 + 14;
    DrawTextAt(g, L"致谢", Rect{ card.x + 24, y, 200, 22 }, 13.5f, t.text, true, 0);
    DrawTextAt(g,
        L"资源下载来自 Modrinth 与 Mojang 官方版本清单；界面配色与交互参考 PCL。\n"
        L"Minecraft 是 Mojang Studios 的商标，本项目与其无关，也不包含任何游戏本体文件。",
        Rect{ card.x + 24, y + 28, (std::max)(60, card.w - 48), 52 }, 11.5f, t.text3, false, 0, true, false);

    Page::Draw(g, a, t);
}

void AboutPage::Click(int mx, int my) { Page::Click(mx, my); }

std::shared_ptr<SavesPage> MakeSavesPage() {
    auto p = std::make_shared<SavesPage>();
    p->Build();
    return p;
}
std::shared_ptr<ShotsPage> MakeShotsPage() {
    auto p = std::make_shared<ShotsPage>();
    p->Build();
    return p;
}
std::shared_ptr<LogPage> MakeLogPage() {
    auto p = std::make_shared<LogPage>();
    p->Build();
    return p;
}
std::shared_ptr<AboutPage> MakeAboutPage() {
    auto p = std::make_shared<AboutPage>();
    p->Build();
    return p;
}

// ==================================================================== Java 管理
// 列出本机所有 Java（系统扫描 + 游戏目录 runtime 里自动下载的），
// 可一键下载缺失的 8 / 17 / 21，删除 runtime 里的运行时。
static std::string JavaMajorLabel(int major) {
    if (major == 8) return "Java 8";
    if (major == 11) return "Java 11";
    if (major == 16) return "Java 16";
    if (major == 17) return "Java 17";
    if (major == 21) return "Java 21";
    if (major == 24) return "Java 24";
    if (major > 0) return "Java " + std::to_string(major);
    return "Java（未知版本）";
}

void JavaManagePage::Refresh() {
    javas.clear();
    isRuntime.clear();
    // 系统已装的 Java
    for (auto& j : FindJavas()) {
        // 排除 runtime 里自动下载的（下面单独列出，才能区分"可删除"）
        if (j.path.find("\\runtime\\") != std::string::npos) continue;
        javas.push_back(j);
        isRuntime.push_back(false);
    }
    // runtime 里的运行时
    fs::path rt = Settings::I().GameDirPath() / L"runtime";
    std::error_code ec;
    if (fs::is_directory(rt, ec)) {
        for (fs::directory_iterator it(rt, ec), end; !ec && it != end; it.increment(ec)) {
            if (!it->is_directory()) continue;
            fs::path exe = it->path() / L"bin" / L"javaw.exe";
            if (!fs::is_regular_file(exe, ec)) continue;
            // 读 release 拿版本
            std::string rel = WToU8((it->path() / L"release").wstring());
            std::string txt;
            int major = 0;
            if (ReadText(fs::path(rel), txt)) {
                size_t p = txt.find("JAVA_VERSION");
                if (p != std::string::npos) {
                    size_t q = txt.find('"', p); size_t r = txt.find('"', q + 1);
                    std::string v = (q != std::string::npos && r != std::string::npos) ? txt.substr(q + 1, r - q - 1) : "";
                    size_t d = v.find('.');
                    std::string head = (d == std::string::npos) ? v : v.substr(0, d);
                    major = (head == "1") ? 8 : atoi(head.c_str());
                }
            }
            javas.push_back({ WToU8(exe.wstring()), major });
            isRuntime.push_back(true);
        }
    }
    sel = -1;
}

void JavaManagePage::Build() {
    title = L"Java 管理";
    refreshBtn = std::make_shared<Button>(); refreshBtn->text = L"刷新"; refreshBtn->size = 12;
    dl8Btn = std::make_shared<Button>(); dl8Btn->text = L"下载 Java 8"; dl8Btn->size = 12;
    dl17Btn = std::make_shared<Button>(); dl17Btn->text = L"下载 Java 17"; dl17Btn->size = 12;
    dl21Btn = std::make_shared<Button>(); dl21Btn->text = L"下载 Java 21"; dl21Btn->size = 12;
    delBtn = std::make_shared<Button>(); delBtn->text = L"删除选中"; delBtn->size = 12; delBtn->kind = BtnKind::Danger;
    openBtn = std::make_shared<Button>(); openBtn->text = L"打开目录"; openBtn->size = 12;
    statusLabel = std::make_shared<Label>(); statusLabel->size = 12;
    Add(refreshBtn); Add(dl8Btn); Add(dl17Btn); Add(dl21Btn); Add(delBtn); Add(openBtn); Add(statusLabel);

    refreshBtn->onClick = [this] { Refresh(); needsLayout = true; RequestRepaint(); };

    auto doDl = [this](int major) {
        if (busy) return;
        busy = true;
        SetStatus(FormatW(L"正在下载 %s ...", U8ToW(JavaMajorLabel(major)).c_str()));
        RequestRepaint();
        StartInstallTask("下载 " + JavaMajorLabel(major),
            [this, major](TaskCenter::Task::Ptr t) {
            std::string p = DownloadAndInstallJava(major,
                [t, major](int pct) { t->SetPercent(pct); t->SetStatus("下载 Java " + std::to_string(major) + " (" + std::to_string(pct) + "%)"); },
                &t->cancel);
            if (p.empty()) {
                t->SetStatus("下载失败，请检查网络");
                t->failed = true;
                PostToast(L"Java " + std::to_wstring(major) + L" 下载失败，请检查网络");
            } else {
                t->SetStatus("Java " + std::to_string(major) + " 安装完成");
                t->SetPercent(100);
                PostToast(U8ToW(JavaMajorLabel(major)) + L" 安装完成");
                FindJavas(true);   // 清缓存，让后续启动能找到
            }
            PostUi([this] {
                busy = false;
                SetStatus(L"");
                Refresh();
                needsLayout = true;
                RequestRepaint();
            });
        });
    };
    dl8Btn->onClick = [doDl] { doDl(8); };
    dl17Btn->onClick = [doDl] { doDl(17); };
    dl21Btn->onClick = [doDl] { doDl(21); };

    delBtn->onClick = [this] {
        if (sel < 0 || sel >= (int)javas.size()) { ShowToast(L"请先选中一个运行时"); return; }
        if (!isRuntime[sel]) { ShowToast(L"系统安装的 Java 请通过控制面板卸载，这里只能删除自动下载的运行时"); return; }
        fs::path p(U8ToW(javas[sel].path));
        // 结构固定为 <gameDir>/runtime/<ver>/bin/javaw.exe，版本目录就是爷爷目录
        fs::path verDir = p.parent_path().parent_path();
        std::wstring msg = L"确定删除运行时「" + U8ToW(JavaMajorLabel(javas[sel].major)) + L"」吗？\n" + verDir.wstring();
        if (MessageBoxW(MainHwnd(), msg.c_str(), L"删除运行时", MB_YESNO | MB_ICONWARNING) != IDYES) return;
        RemovePath(verDir);
        FindJavas(true);
        Refresh();
        needsLayout = true;
        RequestRepaint();
        ShowToast(L"已删除");
    };
    openBtn->onClick = [this] {
        if (sel >= 0 && sel < (int)javas.size() && isRuntime[sel]) {
            fs::path p(U8ToW(javas[sel].path));
            OpenInExplorer(p.parent_path().parent_path());
        } else {
            OpenInExplorer(Settings::I().GameDirPath() / L"runtime");
        }
    };
}

void JavaManagePage::OnShow() { Refresh(); }

void JavaManagePage::Layout(const Rect& a) {
    int pad = 16;
    refreshBtn->r = { a.Right() - pad - 76, a.y + pad + 4, 60, 30 };
    int bx = a.x + pad;
    int bw = 118, gap = 8;
    dl8Btn->r = { bx, a.Bottom() - 60, bw, 36 };
    dl17Btn->r = { bx + bw + gap, a.Bottom() - 60, bw, 36 };
    dl21Btn->r = { bx + (bw + gap) * 2, a.Bottom() - 60, bw, 36 };
    delBtn->r = { a.Right() - pad - 150, a.Bottom() - 60, 68, 36 };
    openBtn->r = { a.Right() - pad - 76, a.Bottom() - 60, 68, 36 };
}

void JavaManagePage::Draw(Gdiplus::Graphics& g, const Rect& a, const Theme& t) {
    int pad = 16;
    Rect card{ a.x + pad, a.y + pad, a.w - pad * 2, a.h - pad * 2 };
    Card(g, t, card, L"Java 运行时管理");
    DrawTextAt(g, L"启动游戏时会自动挑选版本号满足要求的 Java；缺失时可点下方按钮一键下载（Adoptium Temurin）。",
        Rect{ card.x + 24, card.y + 40, card.w - 160, 22 }, 11.5f, t.text3, false, 0);

    int listY = card.y + 74;
    int listH = card.h - 74 - 56;
    if (listH < 60) listH = 60;
    g.SetClip(Gdiplus::Rect(card.x + 12, listY, card.w - 24, listH));
    int rowH = 44;
    for (size_t i = 0; i < javas.size(); i++) {
        int y = listY + (int)i * rowH - scroll;
        if (y + rowH < listY || y > listY + listH) continue;
        Rect rr{ card.x + 12, y, card.w - 24 - 14, rowH - 4 };
        bool selI = ((int)i == sel);
        bool hov = rr.Contains(lastMx, lastMy);
        if (selI) FillRoundRect(g, rr, 8, t.accentSoft);
        else if (hov) FillRoundRect(g, rr, 8, t.hover);
        if (selI) FillRoundRect(g, Rect{ rr.x, rr.y + 10, 3, rr.h - 20 }, 2, t.accent);
        // 版本徽章
        int m = javas[i].major;
        Gdiplus::Color bc = (m >= 21) ? Gdiplus::Color(230, 246, 236) :
            (m >= 17) ? Gdiplus::Color(226, 239, 254) : Gdiplus::Color(244, 246, 250);
        Gdiplus::Color tc = (m >= 21) ? Gdiplus::Color(16, 137, 62) :
            (m >= 17) ? Gdiplus::Color(0, 120, 215) : t.text2;
        Rect bd{ rr.x + 12, rr.y + 11, 74, 22 };
        FillRoundRect(g, bd, 11, bc);
        DrawTextAt(g, U8ToW(JavaMajorLabel(m)), bd, 10.5f, tc, false, 1);
        // 名称 + 路径
        std::wstring where = isRuntime[i] ? L"自动下载 · 游戏目录 runtime" : L"系统安装";
        std::wstring pth = EllipsisMiddle(U8ToW(javas[i].path), 30, 26);
        DrawTextAt(g, pth, Rect{ rr.x + 96, rr.y + 6, rr.w - 190, 20 }, 12.5f, t.text, false, 0);
        DrawTextAt(g, where, Rect{ rr.x + 96, rr.y + 25, rr.w - 190, 16 }, 10.5f, t.text3, false, 0);
        if (isRuntime[i])
            DrawTextAt(g, L"可删除", Rect{ rr.Right() - 64, rr.y + 14, 52, 16 }, 10.5f, t.danger, false, 2);
    }
    g.ResetClip();
    int total = (int)javas.size() * rowH;
    if (total > listH) {
        Rect sbR{ card.x + 12, listY, card.w - 12, listH };
        DrawScrollBar(g, t, sbR, total, listH, scroll);
    }
    if (javas.empty())
        DrawEmptyState(g, t, Rect{ card.x, listY, card.w, listH }, L"没有检测到 Java",
            L"点下方按钮下载，或到「设置」手动指定", false);

    std::wstring st = GetStatus();
    if (!st.empty())
        DrawTextAt(g, st, Rect{ card.x + 24, card.Bottom() - 44, card.w - 320, 26 }, 11.5f, t.text2, false, 0);

    Page::Draw(g, a, t);
}

void JavaManagePage::Click(int mx, int my) {
    int pad = 16;
    Rect card{ area.x + pad, area.y + pad, area.w - pad * 2, area.h - pad * 2 };
    int listY = card.y + 74;
    int listH = card.h - 74 - 56;
    for (size_t i = 0; i < javas.size(); i++) {
        Rect rr{ card.x + 12, listY + (int)i * 44 - scroll, card.w - 24 - 14, 40 };
        if (rr.Contains(mx, my) && my >= listY && my < listY + listH) {
            sel = (int)i;
            RequestRepaint();
            return;
        }
    }
    Page::Click(mx, my);
}

bool JavaManagePage::Wheel(int delta, int, int) {
    int pad = 16;
    int listH = area.h - pad * 2 - 74 - 56;
    if (listH < 60) listH = 60;
    int total = (int)javas.size() * 44;
    int before = scroll;
    scroll += delta > 0 ? -60 : 60;
    int maxS = (std::max)(0, total - listH);
    if (scroll < 0) scroll = 0;
    if (scroll > maxS) scroll = maxS;
    if (scroll != before) { RequestRepaint(); return true; }
    return true;
}

std::shared_ptr<JavaManagePage> MakeJavaManagePage() {
    auto p = std::make_shared<JavaManagePage>();
    p->Build();
    return p;
}

// ==================================================================== 服务器列表
// 读游戏目录 servers.dat（gzip+NBT），增删服务器、选中后直接「启动并连接」。
static std::wstring SrvShortName(const std::string& display) {
    std::wstring s = U8ToW(display);
    size_t p = s.find(L"  (");
    if (p != std::wstring::npos) s = s.substr(0, p);
    return s;
}

void ServersPage::Refresh() {
    std::string err;
    items = ReadServersDat(Settings::I().GameDirPath(), err);
    if (!items.empty()) sel = (sel >= (int)items.size()) ? 0 : sel;
    else sel = -1;
    targets = CollectLaunchTargets();
    if (targetCombo) {
        targetCombo->items.clear();
        for (auto& t : targets) targetCombo->items.push_back(SrvShortName(t.display));
        if (targetCombo->index < 0 && !targetCombo->items.empty()) targetCombo->index = 0;
        if (targetCombo->index >= (int)targetCombo->items.size()) targetCombo->index = 0;
    }
}

void ServersPage::Build() {
    title = L"服务器";
    nameBox = std::make_shared<TextBox>();
    addrBox = std::make_shared<TextBox>();
    addBtn = std::make_shared<Button>(); addBtn->text = L"添加"; addBtn->size = 12; addBtn->kind = BtnKind::Primary;
    delBtn = std::make_shared<Button>(); delBtn->text = L"删除"; delBtn->size = 12; delBtn->kind = BtnKind::Danger;
    connectBtn = std::make_shared<Button>(); connectBtn->text = L"启动并连接"; connectBtn->size = 12; connectBtn->kind = BtnKind::Primary;
    refreshBtn = std::make_shared<Button>(); refreshBtn->text = L"刷新"; refreshBtn->size = 12;
    targetCombo = std::make_shared<ComboBox>(); targetCombo->placeholder = L"选择要启动的版本";
    statusLabel = std::make_shared<Label>(); statusLabel->size = 11.5f;
    Add(nameBox); Add(addrBox); Add(addBtn); Add(delBtn); Add(connectBtn); Add(refreshBtn); Add(targetCombo); Add(statusLabel);

    refreshBtn->onClick = [this] { Refresh(); needsLayout = true; RequestRepaint(); };

    addBtn->onClick = [this] {
        std::wstring nm = U8ToW(nameBox->value ? *nameBox->value : "");
        std::wstring ad = U8ToW(addrBox->value ? *addrBox->value : "");
        if (ad.empty()) { ShowToast(L"请填写服务器地址"); return; }
        ServerEntry e;
        e.name = nm.empty() ? ad : nm;
        e.address = ad;
        items.push_back(e);
        std::string err;
        if (!WriteServersDat(Settings::I().GameDirPath(), items, err)) {
            PostToast(L"写入 servers.dat 失败: " + U8ToW(err));
        } else {
            if (nameBox->value) *nameBox->value = "";
            if (addrBox->value) *addrBox->value = "";
            sel = (int)items.size() - 1;
            ShowToast(L"已添加服务器");
        }
        Refresh(); needsLayout = true; RequestRepaint();
    };

    delBtn->onClick = [this] {
        if (sel < 0 || sel >= (int)items.size()) { ShowToast(L"请先选中一个服务器"); return; }
        std::wstring msg = L"确定删除服务器「" + items[sel].name + L"」吗？";
        if (MessageBoxW(MainHwnd(), msg.c_str(), L"删除服务器", MB_YESNO | MB_ICONWARNING) != IDYES) return;
        items.erase(items.begin() + sel);
        std::string err;
        WriteServersDat(Settings::I().GameDirPath(), items, err);
        Refresh(); needsLayout = true; RequestRepaint();
    };

    connectBtn->onClick = [this] {
        if (sel < 0 || sel >= (int)items.size()) { ShowToast(L"请先选中一个服务器"); return; }
        int ti = targetCombo ? targetCombo->index : -1;
        if (ti < 0 || ti >= (int)targets.size()) { ShowToast(L"请先选择要启动的版本"); return; }
        LaunchTarget lt = targets[ti];
        ServerEntry srv = items[sel];
        std::string vd = lt.versionDir;
        std::string gd = WToU8(lt.gameDir.wstring());
        std::string vr = WToU8(lt.versionRoot.wstring());
        std::string addr = WToU8(srv.address);
        int port = srv.port;
        SetStatus(L"正在启动并连接 " + srv.name + L" ...");
        RequestRepaint();
        StartInstallTask("启动 " + WToU8(SrvShortName(lt.display)) + " → " + addr,
            [this, vd, gd, vr, addr, port, srv](TaskCenter::Task::Ptr t) {
            std::string e;
            t->SetStatus("准备启动...");
            bool ok = LaunchGameEx(vd, fs::path(U8ToW(gd)), fs::path(U8ToW(vr)), e, t, addr, port);
            if (!ok) {
                t->SetStatus("启动失败: " + e);
                t->failed = true;
                PostToast(U8ToW("启动失败: " + e));
            } else {
                t->SetStatus("已启动");
                t->SetPercent(100);
                if (Settings::I().hideAfterLaunch) ShowWindow(MainHwnd(), SW_MINIMIZE);
            }
            PostUi([this] { SetStatus(L""); RequestRepaint(); });
        });
    };
}

void ServersPage::OnShow() { Refresh(); }

void ServersPage::Layout(const Rect& a) {
    int pad = 16;
    refreshBtn->r = { a.Right() - pad - 76, a.y + pad + 4, 60, 30 };
    // 底部：添加表单 + 连接
    int by = a.Bottom() - 52;
    nameBox->r = { a.x + pad, by, 150, 34 };
    addrBox->r = { a.x + pad + 158, by, 210, 34 };
    addBtn->r = { a.x + pad + 376, by, 64, 34 };
    delBtn->r = { a.x + pad + 446, by, 64, 34 };
    targetCombo->r = { a.Right() - pad - 300, by, 160, 34 };
    connectBtn->r = { a.Right() - pad - 132, by, 120, 34 };
}

void ServersPage::Draw(Gdiplus::Graphics& g, const Rect& a, const Theme& t) {
    int pad = 16;
    Rect card{ a.x + pad, a.y + pad, a.w - pad * 2, a.h - pad * 2 };
    Card(g, t, card, L"服务器列表");

    int listY = card.y + 46;
    int listH = card.h - 46 - 64;
    if (listH < 60) listH = 60;
    g.SetClip(Gdiplus::Rect(card.x + 12, listY, card.w - 24, listH));
    int rowH = 46;
    for (size_t i = 0; i < items.size(); i++) {
        int y = listY + (int)i * rowH - scroll;
        if (y + rowH < listY || y > listY + listH) continue;
        Rect rr{ card.x + 12, y, card.w - 24 - 14, rowH - 4 };
        bool selI = ((int)i == sel);
        bool hov = rr.Contains(lastMx, lastMy);
        if (selI) FillRoundRect(g, rr, 8, t.accentSoft);
        else if (hov) FillRoundRect(g, rr, 8, t.hover);
        if (selI) FillRoundRect(g, Rect{ rr.x, rr.y + 12, 3, rr.h - 24 }, 2, t.accent);
        // 服务器图标：方块
        Rect ic{ rr.x + 12, rr.y + 9, 28, 28 };
        FillRoundRect(g, ic, 6, t.accent);
        DrawVersionIcon(g, Rect{ ic.x + 1, ic.y + 1, ic.w - 2, ic.h - 2 }, "原版");
        DrawTextAt(g, items[i].name, Rect{ rr.x + 50, rr.y + 6, rr.w - 180, 20 }, 13, t.text, false, 0);
        std::wstring ad = items[i].address;
        if (items[i].port && items[i].port != 25565) ad += L":" + std::to_wstring(items[i].port);
        DrawTextAt(g, ad, Rect{ rr.x + 50, rr.y + 26, rr.w - 180, 16 }, 10.5f, t.text3, false, 0);
        DrawTextAt(g, L"点击连接", Rect{ rr.Right() - 70, rr.y + 15, 60, 16 }, 10.5f, t.text3, false, 2);
    }
    g.ResetClip();
    int total = (int)items.size() * rowH;
    if (total > listH) {
        Rect sbR{ card.x + 12, listY, card.w - 12, listH };
        DrawScrollBar(g, t, sbR, total, listH, scroll);
    }
    if (items.empty())
        DrawEmptyState(g, t, Rect{ card.x, listY, card.w, listH }, L"没有服务器",
            L"在下方填写地址后点「添加」，或在游戏内保存一次服务器", false);

    // 底部表单提示
    DrawTextAt(g, L"名称", Rect{ a.x + pad, a.Bottom() - 68, 40, 16 }, 11, t.text3, false, 0);
    DrawTextAt(g, L"地址", Rect{ a.x + pad + 158, a.Bottom() - 68, 40, 16 }, 11, t.text3, false, 0);
    DrawTextAt(g, L"启动版本", Rect{ a.Right() - pad - 300, a.Bottom() - 68, 80, 16 }, 11, t.text3, false, 0);

    std::wstring st = GetStatus();
    if (!st.empty())
        DrawTextAt(g, st, Rect{ card.x + 24, card.Bottom() - 40, card.w - 320, 24 }, 11.5f, t.text2, false, 0);

    Page::Draw(g, a, t);
}

void ServersPage::Click(int mx, int my) {
    int pad = 16;
    Rect card{ area.x + pad, area.y + pad, area.w - pad * 2, area.h - pad * 2 };
    int listY = card.y + 46;
    int listH = card.h - 46 - 64;
    for (size_t i = 0; i < items.size(); i++) {
        Rect rr{ card.x + 12, listY + (int)i * 46 - scroll, card.w - 24 - 14, 42 };
        if (rr.Contains(mx, my) && my >= listY && my < listY + listH) {
            sel = (int)i;
            RequestRepaint();
            return;
        }
    }
    Page::Click(mx, my);
}

bool ServersPage::Wheel(int delta, int, int) {
    int pad = 16;
    int listH = area.h - pad * 2 - 46 - 64;
    if (listH < 60) listH = 60;
    int total = (int)items.size() * 46;
    int before = scroll;
    scroll += delta > 0 ? -60 : 60;
    int maxS = (std::max)(0, total - listH);
    if (scroll < 0) scroll = 0;
    if (scroll > maxS) scroll = maxS;
    if (scroll != before) { RequestRepaint(); return true; }
    return true;
}

std::shared_ptr<ServersPage> MakeServersPage() {
    auto p = std::make_shared<ServersPage>();
    p->Build();
    return p;
}
