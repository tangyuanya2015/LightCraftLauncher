#include "usgui.h"
#include "pages.h"        // Dialog / PostToast / RequestRepaint
#include "updater.h"      // CurrentVersion
#include "settings.h"     // playerName / theme
#include "anim.h"         // MixColor
#include <algorithm>
#include <cstdlib>
#include <ctime>
#include <sstream>

// ----------------------------------------------------------------------
// 小工具
// ----------------------------------------------------------------------
// main.cpp 注入的页面动作（在 WinMain 里赋值）
namespace UsGui {
std::function<void(const std::string&, const std::string&)> LaunchGameFromCustom;
std::function<void(const std::string&)> SwitchPageFromCustom;
std::function<void()> UsGuiRepaintCb;
}

namespace {

std::string DecodeEntities(const std::string& s) {
    std::string o; o.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '&') { o += s[i]; continue; }
        size_t e = s.find(';', i + 1);
        if (e == std::string::npos || e - i > 12) { o += s[i]; continue; }
        std::string k = s.substr(i + 1, e - i - 1);
        if (k == "amp") o += '&';
        else if (k == "lt") o += '<';
        else if (k == "gt") o += '>';
        else if (k == "quot") o += '"';
        else if (k == "apos") o += '\'';
        else if (k == "xA" || k == "xA;" || k == "10" || k == "xa") o += '\n';
        else if (k.size() > 1 && k[0] == '#') {
            int cp = 0;
            if (k[1] == 'x' || k[1] == 'X') cp = (int)strtol(k.c_str() + 2, nullptr, 16);
            else cp = atoi(k.c_str() + 1);
            if (cp > 0 && cp < 0x110000) {
                // 转 UTF-8
                if (cp < 0x80) o += (char)cp;
                else if (cp < 0x800) {
                    o += (char)(0xC0 | (cp >> 6)); o += (char)(0x80 | (cp & 0x3F));
                } else if (cp < 0x10000) {
                    o += (char)(0xE0 | (cp >> 12));
                    o += (char)(0x80 | ((cp >> 6) & 0x3F));
                    o += (char)(0x80 | (cp & 0x3F));
                } else {
                    o += (char)(0xF0 | (cp >> 18)); o += (char)(0x80 | ((cp >> 12) & 0x3F));
                    o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F));
                }
            }
        } else { o += '&'; o += k; o += ';'; }
        i = e;
    }
    return o;
}

std::wstring W(const std::string& s) { return U8ToW(DecodeEntities(s)); }

std::string StripPrefix(const std::string& tag) {
    size_t p = tag.find(':');
    return p == std::string::npos ? tag : tag.substr(p + 1);
}

bool IsTrue(const std::string& s) {
    std::string t = ToLower(Trim(s));
    return t == "true" || t == "1" || t == "yes";
}

int Px(const std::string& s, int def = 0) {
    std::string t = Trim(s);
    if (t.empty() || t == "Auto" || t == "NaN") return def;
    return atoi(t.c_str());
}

struct Thickness { int l = 0, t = 0, r = 0, b = 0; };
Thickness Thick(const std::string& s) {
    Thickness x;
    if (s.empty()) return x;
    // 兼容 PCL 的 "25,38/40,23,15"（斜杠前后二选一）：取斜杠前的值
    std::string v = s;
    size_t slash = v.find('/');
    if (slash != std::string::npos) v = v.substr(0, slash);
    std::vector<std::string> p = Split(v, ',');
    if (p.size() == 1) x.l = x.t = x.r = x.b = Px(p[0]);
    else if (p.size() == 2) { x.t = x.b = Px(p[0]); x.l = x.r = Px(p[1]); }
    else if (p.size() == 3) { x.t = Px(p[0]); x.l = x.r = Px(p[1]); x.b = Px(p[2]); }
    else if (p.size() >= 4) { x.l = Px(p[0]); x.t = Px(p[1]); x.r = Px(p[2]); x.b = Px(p[3]); }
    return x;
}

std::string AS(const UsGui::Node* n, const char* k, const std::string& def = "") {
    if (!n) return def;
    auto it = n->attrs.find(k);
    return it == n->attrs.end() ? def : it->second;
}
std::wstring AW(const UsGui::Node* n, const char* k, const std::wstring& def = L"") {
    return UsGui::Expand(W(AS(n, k, WToU8(def))));
}

Gdiplus::Color ParseColor(const std::string& raw, const Theme& t, Gdiplus::Color def) {
    std::string s = Trim(raw);
    if (s.empty()) return def;
    if (s == "Transparent") return Gdiplus::Color(0, 0, 0, 0);
    // {DynamicResource ColorBrushN} → 主题色的不同浓度
    if (s.find("ColorBrush") != std::string::npos) {
        int n = 4;
        size_t p = s.find("ColorBrush");
        if (p != std::string::npos && p + 10 < s.size()) n = atoi(s.c_str() + p + 10);
        if (n < 1) n = 1; if (n > 8) n = 8;
        return MixColor(t.accent, t.card, (n - 1) / 7.0f);
    }
    if (s[0] == '#') {
        std::string h = s.substr(1);
        if (h.size() == 6) return Gdiplus::Color(255,
            (BYTE)strtol(h.substr(0, 2).c_str(), nullptr, 16),
            (BYTE)strtol(h.substr(2, 2).c_str(), nullptr, 16),
            (BYTE)strtol(h.substr(4, 2).c_str(), nullptr, 16));
        if (h.size() == 8) return Gdiplus::Color(
            (BYTE)strtol(h.substr(0, 2).c_str(), nullptr, 16),
            (BYTE)strtol(h.substr(2, 2).c_str(), nullptr, 16),
            (BYTE)strtol(h.substr(4, 2).c_str(), nullptr, 16),
            (BYTE)strtol(h.substr(6, 2).c_str(), nullptr, 16));
    }
    std::string l = ToLower(s);
    if (l == "black") return Gdiplus::Color(255, 0, 0, 0);
    if (l == "white") return Gdiplus::Color(255, 255, 255, 255);
    if (l == "red") return Gdiplus::Color(255, 220, 53, 48);
    if (l == "green") return Gdiplus::Color(255, 30, 150, 90);
    if (l == "blue") return t.accent;
    if (l == "gray" || l == "grey") return t.text2;
    if (l == "orange") return Gdiplus::Color(255, 232, 128, 30);
    return def;
}

std::wstring NodeText(const UsGui::Node* n) {
    if (!n) return L"";
    std::wstring s = UsGui::Expand(n->text);
    for (auto& c : n->kids) {
        if (c->tag == "Run" || c->tag == "Span" || c->tag == "Bold" ||
            c->tag == "Italic" || c->tag == "Underline" || c->tag == "Hyperlink") {
            s += NodeText(c.get());
        } else if (c->tag == "LineBreak") s += L"\n";
    }
    return s;
}

bool HasChildrenElements(const UsGui::Node* n) {
    if (!n) return false;
    for (auto& c : n->kids)
        if (c->tag.find('.') == std::string::npos || c->tag == "Run" || c->tag == "Span") return true;
    return false;
}

// ----------------------------------------------------------------------
// 轻量 XML 解析
// ----------------------------------------------------------------------
struct XmlParser {
    const std::string& s;
    size_t p = 0;
    std::string err;

    explicit XmlParser(const std::string& src) : s(src) {}

    void SkipSpace() { while (p < s.size() && (s[p] == ' ' || s[p] == '\t' || s[p] == '\r' || s[p] == '\n')) p++; }

    void SkipMisc() {
        for (;;) {
            SkipSpace();
            if (p + 2 < s.size() && s[p] == '<' && s[p + 1] == '?') {
                size_t e = s.find("?>", p + 2); p = e == std::string::npos ? s.size() : e + 2;
            } else if (p + 4 < s.size() && s.substr(p, 4) == "<!--") {
                size_t e = s.find("-->", p + 4); p = e == std::string::npos ? s.size() : e + 3;
            } else if (p + 9 < s.size() && s.substr(p, 9) == "<![CDATA[") {
                break; // CDATA 属于内容，交给 ParseNode
            } else if (p + 9 < s.size() && (s.substr(p, 9) == "<!DOCTYPE" || s.substr(p, 9) == "<!doctype")) {
                int depth = 0; size_t i = p;
                for (; i < s.size(); i++) { if (s[i] == '[') depth++; else if (s[i] == ']') depth--; else if (s[i] == '>' && depth <= 0) { i++; break; } }
                p = i;
            } else break;
        }
    }

    bool Parse(std::shared_ptr<UsGui::Node>& root) {
        if (s.size() >= 3 && (unsigned char)s[0] == 0xEF && (unsigned char)s[1] == 0xBB && (unsigned char)s[2] == 0xBF) p = 3;
        auto synthetic = std::make_shared<UsGui::Node>(); synthetic->tag = "_root";
        int roots = 0;
        for (;;) {
            SkipMisc();
            if (p >= s.size()) break;
            if (s[p] != '<') { p++; continue; }
            if (p + 1 < s.size() && s[p + 1] == '/') { p += 2; while (p < s.size() && s[p] != '>') p++; if (p < s.size()) p++; continue; }
            std::shared_ptr<UsGui::Node> n;
            if (!ParseNode(n, synthetic.get())) break;
            if (n) { synthetic->kids.push_back(n); n->parent = synthetic.get(); roots++; }
        }
        if (roots == 0) { err = "没有可解析的 XAML 节点"; return false; }
        if (roots == 1 && synthetic->kids[0]->tag != "_root") root = synthetic->kids[0];
        else root = synthetic;
        return true;
    }

    bool ParseNode(std::shared_ptr<UsGui::Node>& out, UsGui::Node* parent) {
        SkipSpace();
        if (p >= s.size() || s[p] != '<') return false;
        p++; // '<'
        std::string name;
        while (p < s.size() && s[p] != '>' && s[p] != '/' && s[p] != ' ' && s[p] != '\t' && s[p] != '\r' && s[p] != '\n') name += s[p++];
        if (name.empty()) { err = "空标签名（位置 " + std::to_string(p) + "）"; return false; }
        auto n = std::make_shared<UsGui::Node>();
        n->tag = StripPrefix(name);
        n->parent = parent;

        // 属性
        for (;;) {
            SkipSpace();
            if (p >= s.size()) { err = "标签未闭合：" + name; return false; }
            if (s[p] == '/' && p + 1 < s.size() && s[p + 1] == '>') { p += 2; out = n; return true; }
            if (s[p] == '>') { p++; break; }
            std::string k;
            while (p < s.size() && s[p] != '=' && s[p] != '>' && s[p] != ' ' && s[p] != '\t' && s[p] != '\r' && s[p] != '\n') k += s[p++];
            SkipSpace();
            if (p >= s.size() || s[p] != '=') { if (p < s.size() && s[p] == '>') { p++; break; } continue; }
            p++; SkipSpace();
            if (p >= s.size() || (s[p] != '"' && s[p] != '\'')) continue;
            char q = s[p++]; std::string v;
            while (p < s.size() && s[p] != q) v += s[p++];
            if (p < s.size()) p++;
            if (!k.empty()) n->attrs[StripPrefix(k)] = DecodeEntities(v);
        }

        // 内容：文本 / CDATA / 子元素
        for (;;) {
            if (p >= s.size()) { err = "缺少结束标签：" + name; return false; }
            if (s[p] == '<') {
                if (p + 4 < s.size() && s.substr(p, 4) == "<!--") {
                    size_t e = s.find("-->", p + 4); p = e == std::string::npos ? s.size() : e + 3; continue;
                }
                if (p + 9 < s.size() && s.substr(p, 9) == "<![CDATA[") {
                    size_t e = s.find("]]>", p + 9);
                    if (e == std::string::npos) { n->text += U8ToW(s.substr(p + 9)); p = s.size(); }
                    else { n->text += U8ToW(s.substr(p + 9, e - p - 9)); p = e + 3; }
                    continue;
                }
                if (p + 1 < s.size() && s[p + 1] == '/') {
                    std::string close; p += 2;
                    while (p < s.size() && s[p] != '>') close += s[p++];
                    if (p < s.size()) p++;
                    if (StripPrefix(Trim(close)) != n->tag)
                        err = "结束标签不匹配：" + close + "（应为 " + n->tag + "）";
                    out = n; return true;
                }
                if (p + 1 < s.size() && s[p + 1] == '?') { size_t e = s.find("?>", p + 2); p = e == std::string::npos ? s.size() : e + 2; continue; }
                std::shared_ptr<UsGui::Node> c;
                if (!ParseNode(c, n.get())) return false;   // 去掉前缀后的本地名，与结束标签一致
                if (c) { n->kids.push_back(c); c->parent = n.get(); }
            } else {
                std::string txt;
                while (p < s.size() && s[p] != '<') txt += s[p++];
                n->text += U8ToW(DecodeEntities(txt));
            }
        }
    }
};

std::vector<UsGui::Event> NodeEvents(const UsGui::Node* n) {
    std::vector<UsGui::Event> es;
    std::string t = AS(n, "EventType"), d = AS(n, "EventData");
    if (!t.empty()) es.push_back({ t, d });
    for (auto& c : n->kids) {
        if (c->tag == "CustomEvent") {
            es.push_back({ AS(c.get(), "Type"), AS(c.get(), "Data") });
        } else if (c->tag == "CustomEventService.Events" || c->tag == "CustomEventCollection") {
            auto sub = NodeEvents(c.get());
            es.insert(es.end(), sub.begin(), sub.end());
        }
    }
    return es;
}

bool Renderable(const UsGui::Node* n) {
    if (!n) return false;
    for (auto& c : n->kids) if (Renderable(c.get())) return true;
    return !n->text.empty() || !AS(n, "Text").empty() || !AS(n, "Title").empty() ||
        !AS(n, "Source").empty() || !AS(n, "EventType").empty();
}

// ----------------------------------------------------------------------
// 全局状态
// ----------------------------------------------------------------------
std::string FolderSig(const fs::path& dir) {
    std::string sig;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir.wstring() + L"\\*.xaml").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return sig;
    std::vector<std::string> parts;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        parts.push_back(WToU8(fd.cFileName) + ":" + std::to_string(fd.nFileSizeLow) + ":" +
            std::to_string(fd.ftLastWriteTime.dwLowDateTime) + ":" +
            std::to_string(fd.ftLastWriteTime.dwHighDateTime));
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    std::sort(parts.begin(), parts.end());
    for (auto& s : parts) { sig += s; sig += ";"; }
    return sig;
}

const char* kSampleXaml = u8"<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
"<local:MyCard Title=\"欢迎使用 LightCraft 自定义主页\" CanSwap=\"True\">\n"
"  <StackPanel Margin=\"25,38/40,23,15\">\n"
"    <TextBlock Text=\"这是一个 PCL 风格的自定义页面。直接编辑 USGUI 目录下的 .xaml 文件即可，保存后切回本页面自动刷新。\" TextWrapping=\"Wrap\" FontSize=\"12\" Margin=\"0,0,0,10\"/>\n"
"    <local:MyHint Text=\"导航栏里的「自定义页面」会在检测到可读取的 .xaml 时自动出现；删除全部 .xaml 后自动隐藏。\" Theme=\"Blue\" Margin=\"0,0,0,12\"/>\n"
"    <StackPanel Orientation=\"Horizontal\" Margin=\"0,0,0,10\">\n"
"      <local:MyButton Text=\"打开 Minecraft 中文wiki\" Height=\"34\" ColorType=\"Highlight\" Margin=\"0,0,10,0\"\n"
"                      EventType=\"打开网页\" EventData=\"https://zh.minecraft.wiki/\"/>\n"
"      <local:MyButton Text=\"弹出窗口\" Height=\"34\" Margin=\"0,0,10,0\"\n"
"                      EventType=\"弹出窗口\" EventData=\"提示|这是自定义页面弹出的窗口\"/>\n"
"      <local:MyTextButton Text=\"复制文本\" EventType=\"复制文本\" EventData=\"Hello LightCraft\"/>\n"
"    </StackPanel>\n"
"    <local:MyListItem Logo=\"pack://application:,,,/images/Blocks/Grass.png\" Title=\"示例列表项\"\n"
"                      Info=\"点击右侧说明：Type=Clickable 时才响应点击\" Type=\"Clickable\"\n"
"                      EventType=\"复制文本\" EventData=\"example\"/>\n"
"  </StackPanel>\n"
"</local:MyCard>\n"
"\n"
"<local:MyCard Title=\"常用链接\" CanSwap=\"True\">\n"
"  <StackPanel Margin=\"25,38/40,23,15\">\n"
"    <local:MyButton Text=\"MC 下载页\" Height=\"34\" EventType=\"切换页面\" EventData=\"游戏本体\" Margin=\"0,0,0,8\"/>\n"
"    <TextBlock Text=\"更多事件：启动游戏 / 打开文件 / 下载文件 / 今日人品 / 修改变量 / 刷新页面 / 切换页面 / 弹出提示。\" TextWrapping=\"Wrap\" FontSize=\"11.5\" Foreground=\"{DynamicResource ColorBrush6}\"/>\n"
"  </StackPanel>\n"
"</local:MyCard>\n";

const char* kSampleReadme = u8"USGUI - LightCraft 自定义主页\n"
"========================================\n"
"本目录由启动器首次启动时自动创建。把符合 PCL 自定义主页语法的 .xaml 文件放在这里，\n"
"启动器会自动读取；只要文件能解析，底部导航栏就会自动出现「自定义页面」，\n"
"每个 .xaml 对应一个二级标签。删除所有 .xaml 后该导航项自动消失。\n"
"\n"
"文件：示例.xaml   可直接编辑/删除\n"
"文档：docs/USGUI_API.md（启动器项目根目录）\n"
"\n"
"常用：\n"
"  local:MyCard Title=\"标题\"    卡片\n"
"  TextBlock Text=\"文字\"         文本\n"
"  local:MyHint Text=\"提示\" Theme=\"Blue|Yellow|Red\"\n"
"  local:MyButton Text=\"按钮\" EventType=\"打开网页\" EventData=\"https://...\"\n"
"  StackPanel / WrapPanel / Grid  布局\n"
"  事件支持：打开网页、弹出窗口、复制文本、启动游戏、打开文件、下载文件、\n"
"            修改变量、刷新页面、切换页面、今日人品、弹出提示、清理垃圾等。\n";

} // namespace

namespace UsGui {

Manager& Manager::I() { static Manager m; return m; }
Manager& I() { return Manager::I(); }
std::string Manager::sig_;
std::shared_ptr<Node> g_lastParsed;   // Parse() 最近一次结果，Reload 直接取用

fs::path Manager::Folder() const { return ExeDir() / std::wstring(L"USGUI"); }

void Manager::EnsureFolder() {
    fs::path f = Folder();
    if (!DirExists(f)) {
        MakeDirs(f);
        WriteText(f / std::wstring(L"示例.xaml"), kSampleXaml);
        WriteText(f / std::wstring(L"README.txt"), kSampleReadme);
        sig_.clear();
    }
}

void Manager::Reload() {
    EnsureFolder();
    docs.clear();
    fs::path f = Folder();
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((f.wstring() + L"\\*.xaml").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        std::vector<std::wstring> names;
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) names.push_back(fd.cFileName);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
        std::sort(names.begin(), names.end());
        for (auto& name : names) {
            Doc d; d.path = f / name;
            std::wstring ext = name.size() >= 5 ? name.substr(name.size() - 5) : L"";
            if (ext != L".xaml" && ext != L".XAML") continue;
            d.name = name.substr(0, name.size() - 5);
            std::string xml;
            if (!ReadText(d.path, xml)) { d.err = "读取失败"; docs.push_back(d); continue; }
            std::string err;
            if (!Parse(xml, &err) || !err.empty()) { d.err = err.empty() ? "解析失败" : err; docs.push_back(d); continue; }
            // Parse 在 err 为空时返回根节点；这里重新取一次（Parse 已写入临时）
            // 为简化，Parse 同时填充下方静态缓存。
            d.root = g_lastParsed;
            d.ok = d.root && Renderable(d.root.get());
            if (!d.ok) d.err = "文件中没有可渲染的内容";
            docs.push_back(d);
        }
    }
    sig_ = FolderSig(f);
    // 解析错误写到目录里，方便用户自查
    std::string log;
    for (auto& d : docs) if (!d.ok) log += WToU8(d.name) + ": " + d.err + "\n";
    WriteText(f / std::wstring(L"解析错误.txt"), log);
}

bool Manager::Poll() {
    EnsureFolder();
    std::string now = FolderSig(Folder());
    if (now == sig_) return false;
    Reload();
    return true;
}

void Manager::SetVar(const std::string& name, const std::wstring& value) { vars[name] = value; }
const std::wstring* Manager::FindVar(const std::string& name) const {
    auto it = vars.find(name); return it == vars.end() ? nullptr : &it->second;
}

std::wstring Expand(const std::wstring& s) {
    if (s.empty()) return s;
    std::wstring o; o.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        if (s[i] != L'{') { o += s[i++]; continue; }
        size_t e = s.find(L'}', i + 1);
        if (e == std::string::npos) { o += s[i++]; continue; }
        std::wstring k = s.substr(i + 1, e - i - 1), rep;
        bool hit = true;
        if (k == L"user" || k == L"name" || k == L"login") rep = U8ToW(Settings::I().playerName);
        else if (k == L"uuid") rep = L"-offline";
        else if (k == L"version") rep = U8ToW(Settings::I().lastVersion);
        else if (k == L"pcl_version" || k == L"LC_VERSION") rep = U8ToW(CurrentVersion());
        else if (k == L"date") { time_t tt = time(nullptr); tm tmv; tm* ptmp = localtime(&tt); if (ptmp) tmv = *ptmp; wchar_t b[32]; swprintf(b, 32, L"%04d-%02d-%02d", tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday); rep = b; }
        else if (k == L"time") { time_t tt = time(nullptr); tm tmv; tm* ptmp = localtime(&tt); if (ptmp) tmv = *ptmp; wchar_t b[32]; swprintf(b, 32, L"%02d:%02d", tmv.tm_hour, tmv.tm_min); rep = b; }
        else if (k == L"hint") { const wchar_t* hs[] = { L"今天适合探索新版本", L"记得备份存档", L"长按版本可以双击启动", L"自定义页面支持 PCL 语法" }; rep = hs[rand() % 4]; }
        else if (k.size() > 10 && k.substr(0, 9) == L"variable:") {
            size_t c1 = k.find(L':', 9), c2 = c1 == std::wstring::npos ? std::wstring::npos : k.find(L':', c1 + 1);
            std::wstring n = c1 == std::wstring::npos ? k.substr(9) : k.substr(9, c1 - 9);
            std::wstring def = c2 == std::wstring::npos ? L"" : k.substr(c2 + 1);
            const std::wstring* v = I().FindVar(WToU8(n));
            rep = v ? *v : def;
        } else hit = false;
        if (hit) { o += rep; i = e + 1; }
        else { o += s[i++]; }
    }
    return o;
}

std::shared_ptr<Node> Parse(const std::string& xml, std::string* err) {
    XmlParser xp(xml);
    std::shared_ptr<Node> root;
    bool ok = xp.Parse(root);
    if (err) *err = xp.err;
    g_lastParsed = ok ? root : nullptr;
    return ok ? root : nullptr;
}

} // namespace UsGui

// ----------------------------------------------------------------------
// 布局：Measure / Arrange
// ----------------------------------------------------------------------
namespace {

struct Sz { int w = 0, h = 0; Sz() = default; Sz(int a, int b) : w(a), h(b) {} };

struct MeasureCtx {
    Gdiplus::Graphics& g;
    const Theme& t;
};

// 从节点缓存取 Margin / Padding：排版阶段同一节点会被 Measure 多次，
// 每次都 Split + atoi 字符串既慢又容易在长 XAML 上累积卡顿。
Thickness NodeMargin(const UsGui::Node* n) {
    Thickness x; x.l = n->mgL; x.t = n->mgT; x.r = n->mgR; x.b = n->mgB; return x;
}
Thickness NodePadding(const UsGui::Node* n) {
    Thickness x; x.l = n->pdL; x.t = n->pdT; x.r = n->pdR; x.b = n->pdB; return x;
}

// 每次排版前跑一遍：缓存边距、缓存事件命中、清掉文字测量缓存。
void PrepareNode(UsGui::Node* n) {
    if (!n) return;
    Thickness m = Thick(AS(n, "Margin")), p = Thick(AS(n, "Padding"));
    n->mgL = m.l; n->mgT = m.t; n->mgR = m.r; n->mgB = m.b;
    n->pdL = p.l; n->pdT = p.t; n->pdR = p.r; n->pdB = p.b;
    n->measured = false; n->layoutW = -1;
    const std::string& tag = n->tag;
    n->clickable = !NodeEvents(n).empty() || AS(n, "Type") == "Clickable" ||
        ((tag == "MyCard" || tag == "PCard") && IsTrue(AS(n, "CanSwap")));
    for (auto& k : n->kids) PrepareNode(k.get());
}

// 按绘制顺序收集命中区。原来在 DrawNode 里每帧重建，这里改成排版时收集一次。
void CollectClicks(const std::shared_ptr<UsGui::Node>& n,
                   std::vector<std::shared_ptr<UsGui::Node>>& out) {
    if (!n || n->tag.find('.') != std::string::npos) return;
    if (AS(n.get(), "Visibility") == "Collapsed") return;
    if ((n->tag == "MyCard" || n->tag == "PCard") && n->collapsed) return;
    if (n->r.w > 0 && n->r.h > 0 && n->clickable) out.push_back(n);
    for (auto& k : n->kids) CollectClicks(k, out);
}

int IntrinsicWidth(const std::wstring& s, float fs, bool bold, Gdiplus::Graphics& g) {
    if (s.empty()) return 34;
    return (int)MeasureText(g, s, fs, bold).Width + 16;
}

Sz Measure(const UsGui::Node* n, int availW, MeasureCtx& c, bool intrinsic = false);

int TextHeight(const std::wstring& s, int maxW, float size, bool bold, Gdiplus::Graphics& g) {
    if (s.empty()) return (int)size + 4;
    Gdiplus::Font font(L"Microsoft YaHei UI", size, bold ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::StringFormat sf; sf.SetAlignment(Gdiplus::StringAlignmentNear);
    int lines = 0;
    std::vector<std::string> ls = Split(WToU8(s), '\n');
    for (auto& l : ls) {
        std::wstring wl = U8ToW(l);
        Gdiplus::RectF layout(0, 0, (float)(maxW > 8 ? maxW : 10000), 100000.0f), bound;
        int ch = 0, ln = 0;
        g.MeasureString(wl.c_str(), (INT)wl.size(), &font, layout, &sf, &bound, &ch, &ln);
        lines += (std::max)(1, ln);   // 空行也要占一行，原来从 1 起算会多加一行高度
    }
    if (lines < 1) lines = 1;
    return (int)(lines * (size + 4)) + 2;
}

Sz MeasureLeaf(const UsGui::Node* n, int availW, MeasureCtx& c, bool intrinsic) {
    const std::string& tag = n->tag;
    float fs = (float)Px(AS(n, "FontSize"), tag == "TextBlock" ? 12 : 12);
    bool bold = AS(n, "FontWeight") == "Bold";
    if (tag == "TextBlock" || tag == "Run" || tag == "Span") {
        std::wstring s = NodeText(n);
        if (s.empty()) s = AW(n, "Text");
        bool wrap = IsTrue(AS(n, "TextWrapping")) || AS(n, "TextWrapping") == "Wrap";
        int w = Px(AS(n, "Width"), 0);
        // 水平 StackPanel / WrapPanel 里按内容宽度排，避免每个文本都占满整行导致溢出
        if (w <= 0 && intrinsic && !wrap) w = IntrinsicWidth(s, fs, bold, c.g);
        int useW = w > 0 ? w : availW;
        int h = TextHeight(s, useW, fs, bold, c.g);
        if (!wrap) h = (int)(fs + 6);
        return Sz(w > 0 ? (std::min)(w, availW) : availW, h);
    }
    if (tag == "MyHint" || tag == "PHint") {
        std::wstring s = AW(n, "Text");
        return Sz(availW, (std::max)(30, TextHeight(s, availW - 24, 11.5f, false, c.g) + 14));
    }
    if (tag == "MyImage" || tag == "PImage") {
        int h = Px(AS(n, "Height"), Px(AS(n, "Width"), 48));
        int w = Px(AS(n, "Width"), intrinsic ? 48 : availW);
        return Sz(w, h);
    }
    if (tag == "MyButton" || tag == "PButton" || tag == "MyTextButton" || tag == "MyIconTextButton") {
        int h = Px(AS(n, "Height"), 34);
        int w = Px(AS(n, "Width"), 0);
        if (w <= 0) w = intrinsic ? IntrinsicWidth(AW(n, "Text"), 12.5f, false, c.g) : availW;
        return Sz(w, h);
    }
    if (tag == "MyIconButton") {
        int s = Px(AS(n, "Width"), Px(AS(n, "Height"), 26));
        return Sz(s, s);
    }
    if (tag == "MyListItem" || tag == "PListItem") {
        return Sz(availW, (std::max)(52, Px(AS(n, "Height"), 56)));
    }
    if (tag == "LineBreak") return Sz(0, (int)(fs + 4));
    if (!n->text.empty()) return Sz(availW, TextHeight(UsGui::Expand(n->text), availW, fs, bold, c.g));
    return Sz(availW, 0);
}

std::vector<std::pair<int, double>> ParseColumns(const UsGui::Node* grid, int count) {
    std::vector<std::pair<int, double>> res;
    const UsGui::Node* defs = nullptr;
    for (auto& k : grid->kids) if (k->tag == "Grid.ColumnDefinitions") { defs = k.get(); break; }
    if (!defs) { for (int i = 0; i < count; i++) res.push_back({ 0, 1.0 }); return res; }
    for (auto& d : defs->kids) {
        if (d->tag != "ColumnDefinition") continue;
        std::string w = Trim(AS(d.get(), "Width"));
        if (!w.empty() && w[w.size() - 1] == '*') {
            double k = 1.0; if (w.size() > 1) k = atof(w.c_str()); if (k <= 0) k = 1.0;
            res.push_back({ 0, k });
        } else res.push_back({ Px(w, 80), 0.0 });
    }
    if (res.empty()) for (int i = 0; i < count; i++) res.push_back({ 0, 1.0 });
    return res;
}

Sz Measure(const UsGui::Node* n, int availW, MeasureCtx& c, bool intrinsic) {
    if (!n) return Sz(0, 0);
    if (AS(n, "Visibility") == "Collapsed") return Sz(0, 0);
    if (n->measured && n->layoutW == availW && n->layoutIntrinsic == intrinsic)
        return Sz(n->cacheW, n->cacheH);
    Thickness mg = NodeMargin(n), pd = NodePadding(n);
    int innerW = (std::max)(10, availW - mg.l - mg.r - pd.l - pd.r);
    Sz body(availW, 0);
    const std::string& tag = n->tag;

    if (tag == "StackPanel" || tag == "_root" || tag == "MyCard" || tag == "PCard" ||
        tag == "Border" || tag == "ScrollViewer" || tag == "Grid" || tag == "WrapPanel" ||
        tag == "CustomEventService.Events" || tag == "CustomEventCollection") {
        bool horiz = AS(n, "Orientation") == "Horizontal";
        int extra = 0;
        if ((tag == "MyCard" || tag == "PCard") && !AS(n, "Title").empty()) extra += 38;
        if (tag == "Grid") {
            auto cols = ParseColumns(n, 1);
            int maxH = 0, w = 0;
            for (auto& col : cols) w += col.first;
            int flexible = (std::max)(0, innerW - w);
            double totalStar = 0; for (auto& col : cols) totalStar += col.second;
            std::vector<int> cw;
            for (auto& col : cols) cw.push_back(col.first + (totalStar > 0 ? (int)(flexible * col.second / totalStar) : 0));
            for (auto& kid : n->kids) {
                if (kid->tag == "Grid.ColumnDefinitions" || kid->tag == "Grid.RowDefinitions") continue;
                int col = Px(AS(kid.get(), "Grid.Column"), 0);
                if (col < 0 || col >= (int)cw.size()) col = 0;
                Sz ks = Measure(kid.get(), cw[col], c);
                Thickness km = NodeMargin(kid.get());
                maxH = (std::max)(maxH, ks.h + km.t + km.b);
            }
            body = Sz(availW, extra + maxH + (int)cols.size() * 0);
        } else if (tag == "WrapPanel") {
            int x = 0, h = 0, rowH = 0;
            for (auto& kid : n->kids) {
                if (kid->tag.find('.') != std::string::npos) continue;
                Sz ks = Measure(kid.get(), innerW, c, true);
                Thickness km = NodeMargin(kid.get());
                int need = ks.w + km.l + km.r;
                if (x > 0 && x + need > innerW) { h += rowH; x = 0; rowH = 0; }
                x += need; rowH = (std::max)(rowH, ks.h + km.t + km.b);
            }
            body = Sz(availW, extra + h + rowH);
        } else {
            int h = 0;
            bool first = true;
            if (horiz) {
                int w = 0;
                for (auto& kid : n->kids) {
                    if (kid->tag.find('.') != std::string::npos) continue;
                    Sz ks = Measure(kid.get(), innerW, c, true);
                    Thickness km = NodeMargin(kid.get());
                    w += ks.w + km.l + km.r;
                    h = (std::max)(h, ks.h + km.t + km.b);
                }
                body = Sz(availW, extra + h);
                (void)first;
            } else {
                for (auto& kid : n->kids) {
                    if (kid->tag.find('.') != std::string::npos) continue;
                    Sz ks = Measure(kid.get(), innerW, c);
                    Thickness km = NodeMargin(kid.get());
                    if (!first) h += 0;
                    h += ks.h + km.t + km.b;
                    first = false;
                }
                body = Sz(availW, extra + h);
            }
        }
        body.h += pd.t + pd.b;
    } else {
        body = MeasureLeaf(n, innerW, c, intrinsic);
    }
    int w = Px(AS(n, "Width"), body.w);
    int h = Px(AS(n, "Height"), body.h);
    if (w > 0 && tag != "StackPanel" && tag != "_root" && tag != "Grid") body.w = w;
    if (h > 0 && tag != "StackPanel" && tag != "_root" && tag != "Grid") body.h = h;
    n->cacheW = body.w + mg.l + mg.r;
    n->cacheH = body.h + mg.t + mg.b;
    n->measured = true; n->layoutW = availW; n->layoutIntrinsic = intrinsic;
    return Sz(n->cacheW, n->cacheH);
}

void Arrange(const UsGui::Node* n, int x, int y, int w, int h, MeasureCtx& c);

void ArrangeChildren(const UsGui::Node* n, int ix, int iy, int iw, MeasureCtx& c) {
    const std::string& tag = n->tag;
    if (tag == "MyCard" || tag == "PCard") {
        int cy = iy + (!AS(n, "Title").empty() ? 38 : 0);
        if (n->collapsed) return;
        for (auto& kid : n->kids) {
            if (kid->tag.find('.') != std::string::npos) continue;
            Sz ks = Measure(kid.get(), iw, c);
            Thickness km = NodeMargin(kid.get());
            Arrange(kid.get(), ix + km.l, cy + km.t, iw - km.l - km.r, ks.h, c);
            cy += ks.h + km.t + km.b;
        }
        return;
    }
    if (tag == "Grid") {
        auto cols = ParseColumns(n, 1);
        int fixed = 0; double totalStar = 0;
        for (auto& col : cols) { fixed += col.first; totalStar += col.second; }
        int flexible = (std::max)(0, iw - fixed);
        std::vector<int> cw, cx;
        int px = ix;
        for (auto& col : cols) {
            int ww = col.first + (totalStar > 0 ? (int)(flexible * col.second / totalStar) : 0);
            cw.push_back(ww); cx.push_back(px); px += ww;
        }
        int rowY = iy;
        for (auto& kid : n->kids) {
            if (kid->tag == "Grid.ColumnDefinitions" || kid->tag == "Grid.RowDefinitions") continue;
            int col = Px(AS(kid.get(), "Grid.Column"), 0);
            if (col < 0 || col >= (int)cw.size()) col = 0;
            Sz ks = Measure(kid.get(), cw[col], c);
            Thickness km = NodeMargin(kid.get());
            Arrange(kid.get(), cx[col] + km.l, rowY + km.t, cw[col] - km.l - km.r, ks.h, c);
        }
        return;
    }
    if (tag == "WrapPanel") {
        int x = ix, y = iy, rowH = 0;
        for (auto& kid : n->kids) {
            if (kid->tag.find('.') != std::string::npos) continue;
            Sz ks = Measure(kid.get(), iw, c, true);
            Thickness km = NodeMargin(kid.get());
            int need = ks.w + km.l + km.r;
            if (x > ix && x + need > ix + iw) { x = ix; y += rowH; rowH = 0; }
            Arrange(kid.get(), x + km.l, y + km.t, ks.w, ks.h, c);
            x += need; rowH = (std::max)(rowH, ks.h + km.t + km.b);
        }
        return;
    }
    bool horiz = AS(n, "Orientation") == "Horizontal";
    if (horiz) {
        int x = ix;
        for (auto& kid : n->kids) {
            if (kid->tag.find('.') != std::string::npos) continue;
            Sz ks = Measure(kid.get(), iw, c, true);
            Thickness km = NodeMargin(kid.get());
            Arrange(kid.get(), x + km.l, iy + km.t, ks.w, ks.h, c);
            x += ks.w + km.l + km.r;
        }
    } else {
        int y = iy;
        for (auto& kid : n->kids) {
            if (kid->tag.find('.') != std::string::npos) continue;
            Sz ks = Measure(kid.get(), iw, c);
            Thickness km = NodeMargin(kid.get());
            Arrange(kid.get(), ix + km.l, y + km.t, iw - km.l - km.r, ks.h, c);
            y += ks.h + km.t + km.b;
        }
    }
}

void Arrange(const UsGui::Node* n, int x, int y, int w, int h, MeasureCtx& c) {
    if (!n) return;
    if (AS(n, "Visibility") == "Collapsed") { n->r = { 0, 0, 0, 0 }; return; }
    Thickness mg = NodeMargin(n), pd = NodePadding(n);
    n->r = { x + mg.l, y + mg.t, (std::max)(0, w - mg.l - mg.r), (std::max)(0, h - mg.t - mg.b) };
    const_cast<UsGui::Node*>(n)->contentH = h;
    int ix = n->r.x + pd.l, iy = n->r.y + pd.t;
    int iw = (std::max)(0, n->r.w - pd.l - pd.r);
    ArrangeChildren(n, ix, iy, iw, c);
}

// ----------------------------------------------------------------------
// 绘制
// ----------------------------------------------------------------------
void DrawNode(UsGuiPage& page, Gdiplus::Graphics& g, const Theme& t, const UsGui::Node* n);

void DrawChildren(UsGuiPage& page, Gdiplus::Graphics& g, const Theme& t, const UsGui::Node* n) {
    if ((n->tag == "MyCard" || n->tag == "PCard") && n->collapsed) return;
    for (auto& k : n->kids) {
        if (k->tag.find('.') != std::string::npos) continue;
        DrawNode(page, g, t, k.get());
    }
}

void DrawNode(UsGuiPage& page, Gdiplus::Graphics& g, const Theme& t, const UsGui::Node* n) {
    if (!n || n->r.w <= 0 || n->r.h <= 0) return;
    if (AS(n, "Visibility") == "Collapsed") return;
    const std::string& tag = n->tag;
    Rect r = n->r;
    // 命中区已在排版阶段由 CollectClicks 收集，绘制阶段不再重建 shared_ptr 列表。

    if (tag == "MyCard" || tag == "PCard") {
        FillRoundRect(g, r, 10, t.card);
        DrawRoundRect(g, r, 10, t.border, 1.0f);
        std::wstring title = AW(n, "Title");
        if (!title.empty()) {
            DrawTextAt(g, title, Rect{ r.x + 16, r.y + 8, r.w - 40, 26 }, 14.5f, t.text, true, 0);
            if (IsTrue(AS(n, "CanSwap"))) {
                DrawTextAt(g, n->collapsed ? L"▸" : L"▾", Rect{ r.Right() - 30, r.y + 8, 22, 24 }, 13, t.text2, false, 1);
            }
        }
        DrawChildren(page, g, t, n);
        return;
    }
    if (tag == "TextBlock" || tag == "Run" || tag == "Span" || tag == "LineBreak") {
        std::wstring s = NodeText(n);
        if (s.empty()) s = AW(n, "Text");
        float fs = (float)Px(AS(n, "FontSize"), 12);
        bool bold = AS(n, "FontWeight") == "Bold";
        Gdiplus::Color col = ParseColor(AS(n, "Foreground"), t, t.text);
        std::string align = AS(n, "TextAlignment");
        int al = align == "Center" ? 1 : align == "Right" ? 2 : 0;
        DrawTextAt(g, s, r, fs, col, bold, al, true, false);
        DrawChildren(page, g, t, n);
        return;
    }
    if (tag == "MyHint" || tag == "PHint") {
        std::string th = AS(n, "Theme", "Blue");
        Gdiplus::Color bg = t.accentSoft, fg = t.accent, bar = t.accent;
        if (th == "Yellow") { bg = Gdiplus::Color(255, 255, 248, 220); fg = Gdiplus::Color(255, 150, 96, 12); bar = Gdiplus::Color(255, 220, 160, 30); }
        else if (th == "Red") { bg = Gdiplus::Color(255, 255, 236, 234); fg = t.danger; bar = t.danger; }
        FillRoundRect(g, r, 6, bg);
        FillRoundRect(g, Rect{ r.x, r.y + 3, 3, r.h - 6 }, 2, bar);
        DrawTextAt(g, AW(n, "Text"), Rect{ r.x + 12, r.y + 2, r.w - 18, r.h - 4 }, 11.5f, fg, false, 0, true, false);
        return;
    }
    if (tag == "MyButton" || tag == "PButton" || tag == "MyTextButton" || tag == "MyIconTextButton" || tag == "MyIconButton") {
        bool textBtn = tag == "MyTextButton";
        bool icon = tag == "MyIconButton";
        std::string ct = AS(n, "ColorType", AS(n, "Theme", ""));
        Gdiplus::Color base = ct == "Highlight" ? t.accent : (ct == "Red" ? t.danger : t.card);
        if (textBtn || (icon && AS(n, "Theme") == "Black")) base = t.card;
        Gdiplus::Color bg = n->hover ? MixColor(base, Gdiplus::Color(255, 255, 255, 255), 0.12f) : base;
        if (!textBtn) {
            FillRoundRect(g, r, 7, bg);
            DrawRoundRect(g, r, 7, ct == "Highlight" || ct == "Red" ? base : t.border, 1.0f);
        }
        Gdiplus::Color fg = (ct == "Highlight" || ct == "Red") ? Gdiplus::Color(255, 255, 255, 255)
            : (ct == "Black" ? t.text : t.accent);
        if (textBtn) fg = t.accent;
        std::wstring txt = icon ? L"◆" : AW(n, "Text");
        DrawTextAt(g, txt, r, 12.5f, fg, false, 1);
        return;
    }
    if (tag == "MyListItem" || tag == "PListItem") {
        if (n->hover) FillRoundRect(g, r, 6, t.hover);
        Gdiplus::Color col = ParseColor(AS(n, "Logo"), t, t.accent);
        if (AS(n, "Logo").find("://") == std::string::npos && AS(n, "Logo").find("pack://") == std::string::npos)
            col = t.accent;
        FillRoundRect(g, Rect{ r.x + 6, r.y + (r.h - 28) / 2, 28, 28 }, 6, col);
        DrawTextAt(g, AW(n, "Title"), Rect{ r.x + 42, r.y + 6, r.w - 80, 22 }, 13, t.text, true, 0);
        DrawTextAt(g, AW(n, "Info"), Rect{ r.x + 42, r.y + 28, r.w - 80, 20 }, 11, t.text2, false, 0);
        if (AS(n, "Type") == "Clickable") DrawTextAt(g, L"›", Rect{ r.Right() - 24, r.y, 20, r.h }, 18, t.text3, false, 1);
        return;
    }
    if (tag == "MyImage" || tag == "PImage") {
        std::string src = AS(n, "Source");
        Gdiplus::Bitmap* bmp = nullptr;
        std::shared_ptr<Gdiplus::Bitmap> local;
        if (src.find("http://") == 0 || src.find("https://") == 0) {
            local = ImgCache::I().Get(src); bmp = local.get();
        } else if (!src.empty() && src.find("pack://") != 0) {
            auto it = page.localImgs.find(src);
            if (it == page.localImgs.end()) {
                fs::path p(src);
                if (!p.is_absolute()) p = UsGui::I().Folder() / p;
                local = std::shared_ptr<Gdiplus::Bitmap>(Gdiplus::Bitmap::FromFile(p.wstring().c_str()));
                if (local->GetLastStatus() != Gdiplus::Ok) local.reset();
                page.localImgs[src] = local;
            } else local = it->second;
            bmp = local.get();
        }
        if (bmp) DrawImageFit(g, bmp, r, 6);
        else {
            FillRoundRect(g, r, 6, Gdiplus::Color(255, 238, 242, 248));
            std::wstring nm = U8ToW(src);
            size_t sl = nm.find_last_of(L"/\\");
            if (sl != std::wstring::npos) nm = nm.substr(sl + 1);
            DrawTextAt(g, nm.empty() ? L"图片" : nm, r, 10.5f, t.text3, false, 1, true, false);
        }
        return;
    }
    if (tag == "Border") {
        std::string bg = AS(n, "Background");
        if (!bg.empty()) FillRoundRect(g, r, 6, ParseColor(bg, t, t.card));
        DrawChildren(page, g, t, n);
        return;
    }
    DrawChildren(page, g, t, n);
}

} // namespace

// ----------------------------------------------------------------------
// UsGuiPage
// ----------------------------------------------------------------------
void UsGuiPage::Reload() {
    std::string txt;
    if (!ReadText(UsGui::I().docs[(size_t)docIndex].path, txt)) {
        errorText = L"读取页面文件失败";
        root.reset(); needsLayout = true; return;
    }
    if (txt == WToU8(raw) && root) return;
    raw = U8ToW(txt);
    std::string err;
    root = UsGui::Parse(txt, &err);
    errorText = root ? (Renderable(root.get()) ? L"" : L"文件中没有可渲染的内容")
        : U8ToW(err.empty() ? "XAML 解析失败" : err);
    localImgs.clear();
    needsLayout = true;
}

void UsGuiPage::Layout(const Rect& a) {
    contentH = a.h;
    clicks.clear();
    if (!root) return;
    PrepareNode(root.get());                 // 边距/事件只解析一次，并清掉上一轮测量缓存
    Gdiplus::Bitmap tmp(1, 1);
    Gdiplus::Graphics mg(&tmp);
    MeasureCtx ctx{ mg, MakeTheme(Settings::I().theme) };
    const int pad = 14;
    Sz s = Measure(root.get(), a.w - pad * 2, ctx, false);
    Arrange(root.get(), a.x + pad, a.y + pad, a.w - pad * 2, s.h, ctx);
    CollectClicks(root, clicks);             // 折叠卡片的子节点不再误命中
    contentH = s.h + pad * 2 + 8;
    ClampScroll(a.h);
}

void UsGuiPage::Draw(Gdiplus::Graphics& g, const Rect& a, const Theme& t) {
    Gdiplus::GraphicsState st = g.Save();
    g.TranslateTransform(0.0f, (float)-scroll);
    if (!root || !errorText.empty()) {
        FillRoundRect(g, Rect{ a.x + 14, a.y + 14, a.w - 28, 120 }, 10, t.card);
        DrawRoundRect(g, Rect{ a.x + 14, a.y + 14, a.w - 28, 120 }, 10, t.border, 1.0f);
        DrawTextAt(g, L"自定义页面无法加载", Rect{ a.x + 30, a.y + 28, a.w - 60, 26 }, 15, t.danger, true, 0);
        DrawTextAt(g, errorText, Rect{ a.x + 30, a.y + 60, a.w - 60, 60 }, 12, t.text2, false, 0, true, false);
    } else {
        DrawNode(*this, g, t, root.get());
    }
    g.Restore(st);
    if (!tip.empty()) {
        Gdiplus::SizeF sz = MeasureText(g, tip, 11.5f, false);
        Rect tr{ (std::min)((int)(lastMx + 14), a.Right() - (int)sz.Width - 16),
                 (std::min)((int)(lastMy + 18), a.Bottom() - 30), (int)sz.Width + 16, 26 };
        FillRoundRect(g, tr, 5, Gdiplus::Color(238, 45, 50, 60));
        DrawTextAt(g, tip, Rect{ tr.x + 8, tr.y + 2, tr.w - 10, tr.h - 4 }, 11.5f,
            Gdiplus::Color(255, 255, 255, 255), false, 0);
    }
    if (contentH > a.h) DrawScrollBar(g, t, a, contentH, a.h, scroll);
}

void UsGuiPage::Move(int mx, int my) {
    Page::Move(mx, my);
    bool changed = false;
    int ly = my + scroll;
    for (auto& n : clicks) {
        bool h = n->r.Contains(mx, ly);
        if (h != n->hover) { n->hover = h; changed = true; }
    }
    if (changed) {
        std::wstring nt;
        for (auto& n : clicks) if (n->hover && !AS(n.get(), "ToolTip").empty()) { nt = AW(n.get(), "ToolTip"); break; }
        if (nt != tip) { tip = nt; }
        UsGui::UsGuiRepaintCb();   // 由主循环的脏标记合并，避免鼠标一动就 InvalidateRect
    }
}

bool UsGuiPage::Wheel(int delta, int mx, int my) {
    (void)mx; (void)my;
    if (contentH <= area.h) return false;
    int old = scroll;
    int step = (std::max)(45, (std::min)(110, area.h / 5));  // 随窗口高度缩放，滚轮不再一格跳太远
    scroll += delta > 0 ? -step : step;
    ClampScroll(area.h);
    return scroll != old;
}

void UsGuiPage::OnShow() {
    Reload();
    // 卡片折叠状态只在本次会话保留，重新进入时恢复默认
    if (root) {
        std::function<void(UsGui::Node*)> reset = [&](UsGui::Node* n) {
            n->collapsed = IsTrue(AS(n, "IsSwapped")) && IsTrue(AS(n, "CanSwap"));
            n->hover = false;
            for (auto& k : n->kids) reset(k.get());
        };
        reset(root.get());
    }
}

// ----------------------------------------------------------------------
// 事件分发
// ----------------------------------------------------------------------
static void CopyText(const std::wstring& s) {
    if (!OpenClipboard(MainHwnd())) return;
    EmptyClipboard();
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, (s.size() + 1) * sizeof(wchar_t));
    if (h) {
        wchar_t* p = (wchar_t*)GlobalLock(h);
        if (p) { memcpy(p, s.c_str(), (s.size() + 1) * sizeof(wchar_t)); GlobalUnlock(h); }
        SetClipboardData(CF_UNICODETEXT, h);
    }
    CloseClipboard();
}

static void Fire(UsGuiPage* page, const UsGui::Node* n) {
    auto es = NodeEvents(n);
    // 卡片标题区的折叠点击
    if (es.empty() && (n->tag == "MyCard" || n->tag == "PCard") && IsTrue(AS(n, "CanSwap"))) {
        UsGui::Node* m = const_cast<UsGui::Node*>(n);
        m->collapsed = !m->collapsed;
        page->InvalidateLayout();
        UsGui::UsGuiRepaintCb();
        return;
    }
    for (auto& e : es) {
        std::string type = ToLower(Trim(e.type));
        std::wstring data = UsGui::Expand(W(e.data));
        std::string raw = WToU8(data);
        if (type == "打开网页" || type == "openurl") {
            if (raw.find("http://") == 0 || raw.find("https://") == 0)
                ShellExecuteW(nullptr, L"open", data.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        } else if (type == "弹出窗口" || type == "showdialog" || type == "showmessage") {
            std::vector<std::string> p = Split(raw, '|');
            std::wstring title = p.empty() ? L"提示" : U8ToW(p[0]);
            std::wstring body = p.size() < 2 ? L"" : U8ToW(Join(std::vector<std::string>(p.begin() + 1, p.end()), "|"));
            // 把字面 \n 转成真换行（ReplaceAll 只支持 string）
            for (size_t q = 0; (q = body.find(L"\\n", q)) != std::wstring::npos; ) {
                body.replace(q, 2, L"\n"); q++;
            }
            std::vector<Dialog::Btn> bs; Dialog::Btn b;
            b.text = L"知道了"; b.kind = Dialog::BtnKind::Primary; b.tag = 0; bs.push_back(b);
            Dialog::Show(title, body, bs, nullptr);
        } else if (type == "复制文本" || type == "copytext") {
            CopyText(data); PostToast(L"已复制到剪贴板");
        } else if (type == "启动游戏" || type == "launchgame") {
            std::vector<std::string> p = Split(raw, '|');
            UsGui::LaunchGameFromCustom(p.empty() ? "" : p[0], p.size() > 1 ? p[1] : "");
        } else if (type == "打开文件" || type == "openfile") {
            fs::path fp(raw);
            if (!fp.is_absolute()) fp = UsGui::I().Folder() / fp;
            ShellExecuteW(nullptr, L"open", fp.wstring().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        } else if (type == "下载文件" || type == "downloadfile") {
            if (raw.find("http://") == 0 || raw.find("https://") == 0) {
                std::string name = raw.substr(raw.find_last_of('/') + 1);
                fs::path out = UsGui::I().Folder() / U8ToW(name);
                RunAsync([raw, out] {
                    std::vector<uint8_t> bytes;
                    if (HttpGetBytes(raw, bytes) && WriteBytes(out, bytes.data(), bytes.size()))
                        PostToast(L"已下载：" + out.filename().wstring());
                    else PostToast(L"下载失败：" + U8ToW(raw));
                });
            }
        } else if (type == "内存优化" || type == "clearmemory" || type == "清理垃圾" || type == "cleanjunk") {
            ImgCache::I().Clear(); PostToast(L"已清理启动器缓存");
        } else if (type == "修改变量" || type == "setvariable") {
            std::vector<std::string> p = Split(raw, '|');
            if (p.size() >= 2) {
                UsGui::I().SetVar(p[0], U8ToW(p[1]));
                page->raw.clear(); page->Reload(); page->InvalidateLayout(); UsGui::UsGuiRepaintCb();
            }
        } else if (type == "刷新页面" || type == "refreshpage" || type == "refreshhomepage") {
            page->raw.clear(); page->Reload(); page->InvalidateLayout(); UsGui::UsGuiRepaintCb();
        } else if (type == "切换页面" || type == "switchpage") {
            UsGui::SwitchPageFromCustom(raw);
        } else if (type == "今日人品" || type == "dailyfortune") {
            int score = 1 + rand() % 100;
            std::vector<Dialog::Btn> bs; Dialog::Btn b;
            b.text = L"好的"; b.kind = Dialog::BtnKind::Primary; b.tag = 0; bs.push_back(b);
            Dialog::Show(L"今日人品", U8ToW(Format("今天的人品是 %d / 100", score)), bs, nullptr);
        } else if (type == "弹出提示" || type == "showhint") {
            PostToast(data.empty() ? L"提示" : data);
        } else if (type == "打开帮助" || type == "openhelp") {
            fs::path doc = ExeDir() / std::wstring(L"docs") / std::wstring(L"USGUI_API.md");
            if (FileExists(doc)) ShellExecuteW(nullptr, L"open", doc.wstring().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            else PostToast(L"未找到文档 docs/USGUI_API.md");
        } else if (!type.empty()) {
            PostToast(L"自定义页面：暂不支持事件「" + U8ToW(e.type) + L"」");
        }
    }
}

void UsGuiPage::Click(int mx, int my) {
    int ly = my + scroll;
    for (auto it = clicks.rbegin(); it != clicks.rend(); ++it) {
        UsGui::Node* n = it->get();
        if (!n->r.Contains(mx, ly)) continue;
        Fire(this, n);
        return;
    }
}

std::shared_ptr<UsGuiPage> MakeUsGuiPage(int docIndex) {
    auto p = std::make_shared<UsGuiPage>();
    p->docIndex = docIndex;
    p->title = UsGui::I().docs[(size_t)docIndex].name;
    p->Reload();
    return p;
}
