#pragma once
#include "common.h"
#include <gdiplus.h>
#include <deque>

// ------------------------------------------------------------------ 基础
struct Rect {
    int x = 0, y = 0, w = 0, h = 0;
    Rect() = default;
    Rect(int x_, int y_, int w_, int h_) : x(x_), y(y_), w(w_), h(h_) {}
    bool Contains(int mx, int my) const { return mx >= x && my >= y && mx < x + w && my < y + h; }
    Rect Inset(int p) const { return { x + p, y + p, w - 2 * p, h - 2 * p }; };
    Rect With(int nx, int ny, int nw, int nh) const { return { nx, ny, nw, nh }; }
    int Bottom() const { return y + h; }
    int Right() const { return x + w; }
};

struct Theme {
    Gdiplus::Color bg{ 240, 242, 245 };
    Gdiplus::Color card{ 255, 255, 255 };
    Gdiplus::Color border{ 232, 235, 240 };
    Gdiplus::Color text{ 28, 30, 35 };
    Gdiplus::Color text2{ 106, 112, 124 };
    Gdiplus::Color text3{ 158, 164, 175 };
    Gdiplus::Color accent{ 0, 120, 215 };      // Win10 强调色 #0078D7
    Gdiplus::Color accentDark{ 0, 103, 192 };  // 悬停/按下
    Gdiplus::Color accentSoft{ 235, 243, 252 };
    Gdiplus::Color navBg{ 250, 251, 253 };
    Gdiplus::Color hover{ 243, 246, 249 };
    Gdiplus::Color bar{ 248, 250, 252 };
    Gdiplus::Color ok{ 16, 137, 62 };
    Gdiplus::Color warn{ 202, 80, 16 };
    Gdiplus::Color danger{ 192, 46, 36 };
    Gdiplus::Color shadow{ 210, 216, 226 };
};

Theme MakeTheme(int preset);

// ------------------------------------------------------------------ 绘制工具
// 设计风格：SetFlatDesign(true) 切换为 Windows 10 扁平化（直角、无阴影）。
// 所有圆角绘制都经过 FillRoundRect / DrawRoundRect，在此统一归零 radius 即可。
void SetFlatDesign(bool on);
// 实验性「液态玻璃」：半透明卡片 + 渐变高光边缘 + 背景柔光斑。
// 所有圆角绘制仍汇聚到 FillRoundRect / DrawRoundRect，开启后全局生效。
void SetLiquidGlass(bool on);
bool IsLiquidGlass();
// 画主窗口玻璃背景光斑；须在 ScaleTransform 之前、w/h 为物理像素时调用。
void DrawGlassBackdrop(Gdiplus::Graphics& g, const Theme& t, int w, int h);
void FillRoundRect(Gdiplus::Graphics& g, const Rect& r, int radius, Gdiplus::Color c);
void DrawRoundRect(Gdiplus::Graphics& g, const Rect& r, int radius, Gdiplus::Color c, float w = 1.0f);
void DrawTextAt(Gdiplus::Graphics& g, const std::wstring& s, const Rect& r, float size,
    Gdiplus::Color c, bool bold = false, int align = 0, bool wrap = false, bool ellipsis = true);
Gdiplus::SizeF MeasureText(Gdiplus::Graphics& g, const std::wstring& s, float size, bool bold = false);
void DrawImageFit(Gdiplus::Graphics& g, Gdiplus::Bitmap* bmp, const Rect& r, int radius = 0);

// ------------------------------------------------------------------ 通用视觉组件
// 细滚动条：内容超出视口时画在 track 右侧；不超出时什么都不画。
// track 一般给列表的可视矩形（函数自己贴右边），scroll/contentH/viewH 与列表同步。
void DrawScrollBar(Gdiplus::Graphics& g, const Theme& t, const Rect& track,
    int contentH, int viewH, int scroll);

// 空状态 / 加载中：居中的圆形图标 + 标题 + 说明。
// loading=true 时画三点脉动（需要调用 Anim::KeepAlive 维持刷新）。
void DrawEmptyState(Gdiplus::Graphics& g, const Theme& t, const Rect& r,
    const std::wstring& title, const std::wstring& sub, bool loading);

// 版本图标：按版本类型着色的方块（原版草绿 / 快照紫 / 模组蓝 / 整合包橙），
// 中间一个等距立方体线条，比"首字母方块"更像 Minecraft
void DrawVersionIcon(Gdiplus::Graphics& g, const Rect& r, const std::string& kind);

// 8x8 像素的 Steve 头像，作为离线账号头像
void DrawPlayerAvatar(Gdiplus::Graphics& g, const Rect& r);

// 路径中段省略："C:\Users\x\AppData\...\minecraft"，保留头尾便于辨认
std::wstring EllipsisMiddle(const std::wstring& s, size_t head = 18, size_t tail = 22);
// 路径末尾省略（只保留开头），与上面互补
std::wstring EllipsisEnd(const std::wstring& s, size_t maxChars);

// ------------------------------------------------------------------ 控件
struct Control {
    Rect r;
    bool visible = true, enabled = true, hover = false, pressed = false;
    std::wstring tip;
    virtual ~Control() = default;
    virtual void Draw(Gdiplus::Graphics& g, const Theme& t) = 0;
    virtual void OnClick() {}
    virtual void OnMove(int mx, int my) { hover = enabled && r.Contains(mx, my); }
    virtual bool OnWheel(int, int, int) { return false; }
    virtual bool IsCombo() const { return false; }

    // ---- 动画辅助（实现见 ui.cpp）----
    float HoverA(int durMs = 150);              // 悬停过渡进度 0~1（离开时自动回落）
    void  FlashPress(int durMs = 220);          // 记录一次点击（用于回弹动效）
    float PressA() const;                       // 点击回弹进度 0~1，1 表示已回到常态
};

struct Label : Control {
    std::wstring text;
    float size = 13.0f;
    bool bold = false;
    int align = 0;            // 0 左 1 中 2 右
    bool wrap = false;
    bool ellipsis = true;
    Gdiplus::Color color{ 0, 0, 0 };
    bool useTheme = true;
    void Draw(Gdiplus::Graphics& g, const Theme& t) override;
};

enum class BtnKind { Primary, Normal, Card, Text, Danger };

struct Button : Control {
    std::wstring text;
    BtnKind kind = BtnKind::Normal;
    float size = 13.0f;
    int radius = 8;
    std::function<void()> onClick;
    void Draw(Gdiplus::Graphics& g, const Theme& t) override;
    void OnClick() override { if (enabled && onClick) { FlashPress(); onClick(); } }
};

struct CheckBox : Control {
    std::wstring text;
    bool* value = nullptr;
    std::function<void(bool)> onChange;
    void Draw(Gdiplus::Graphics& g, const Theme& t) override;
    void OnClick() override;
};

struct ComboBox : Control {
    std::vector<std::wstring> items;
    int index = -1;
    bool open = false;
    int itemH = 30;
    int popupH = 6;
    int hoverIdx = -1;        // 弹出列表中悬停的项
    int scroll = 0;           // 弹层滚动位置（项数超出 popupH 时可滚动，版本列表动辄几十上百项）
    std::wstring placeholder; // 未选中时显示的灰色提示（如"请选择版本"）
    std::function<void(int)> onChange;
    void Draw(Gdiplus::Graphics& g, const Theme& t) override;
    // 弹出列表单独绘制：由 Page::DrawPopups 在所有页面内容之后、剪裁区之外调用，
    // 避免被页面剪裁裁掉；topLimit/bottomLimit 为可用区域，空间不足时自动向上弹
    void DrawPopup(Gdiplus::Graphics& g, const Theme& t, int topLimit, int bottomLimit);
    Rect popupR;                  // 最近一次计算的弹层矩形（含翻转后的位置），供命中检测用
    bool popupRectValid = false;
    void OnClick() override;
    void OnMove(int mx, int my) override;
    // 弹层打开且鼠标在弹层上时才滚动，否则交给页面（列表/内容区）处理
    bool OnWheel(int delta, int mx, int my) override;
    int MaxScroll() const { return (std::max)(0, (int)items.size() - popupH); }
    bool IsCombo() const override { return true; }
};

struct TextBox : Control {
    HWND hwnd = nullptr;
    std::string* value = nullptr;
    std::function<void()> onEnter;   // 回车键
    bool multiline = false;
    Gdiplus::Color placeholderColor{ 160, 166, 176 };
    void Draw(Gdiplus::Graphics& g, const Theme& t) override;
};

struct ProgressBar : Control {
    float value = 0;      // 0~1
    Gdiplus::Color color{ 0, 120, 215 };
    bool striped = false;
    float shown = 0;      // 平滑后的显示值（避免进度跳动）
    void Draw(Gdiplus::Graphics& g, const Theme& t) override;
};

struct TabBar : Control {
    std::vector<std::wstring> tabs;
    int index = 0;
    int mx_ = -1, my_ = -1;
    std::function<void(int)> onChange;
    void Draw(Gdiplus::Graphics& g, const Theme& t) override;
    void OnClick() override;
    void OnMove(int mx, int my) override;
};

struct SwitchIcon { int kind = 0; };

// ------------------------------------------------------------------ 页面
struct Page {
    std::wstring title;
    std::vector<std::shared_ptr<Control>> ctl;
    int scroll = 0, contentH = 0;
    int lastMx = -1, lastMy = -1;
    bool needsLayout = true;
    Rect area;

    // 线程安全的状态文字
    std::mutex dataMtx;
    std::wstring statusText;
    void SetStatus(const std::wstring& s) { std::lock_guard<std::mutex> lk(dataMtx); statusText = s; }
    std::wstring GetStatus() { std::lock_guard<std::mutex> lk(dataMtx); return statusText; }

    virtual ~Page() = default;
    virtual void OnShow() {}
    virtual void Layout(const Rect& a) {}
    virtual void Draw(Gdiplus::Graphics& g, const Rect& a, const Theme& t);
    // 在页面内容全部画完、剪裁已解除后，绘制展开的下拉弹层（保证浮在最上层且不被裁剪）
    void DrawPopups(Gdiplus::Graphics& g, const Theme& t);
    virtual void Click(int mx, int my);
    // 双击（窗口类没开 CS_DBLCLKS，由 main.cpp 手动判定后转发）
    virtual void DoubleClick(int mx, int my) { (void)mx; (void)my; }
    virtual void Move(int mx, int my);
    virtual bool Wheel(int delta, int mx, int my) { return false; }
    virtual void OnEditChanged(TextBox*) {}

    void Add(std::shared_ptr<Control> c) { ctl.push_back(c); }
    // 下拉展开时把滚轮先交给弹层（版本列表有几十上百项，需要能滚动浏览）
    bool WheelCombo(int delta, int mx, int my) {
        for (auto& c : ctl) {
            if (!c->visible || !c->enabled || !c->IsCombo()) continue;
            ComboBox* cb = (ComboBox*)c.get();
            if (cb->OnWheel(delta, mx, my)) return true;
        }
        return false;
    }
    void DoLayout(const Rect& a) {
        area = a;
        Layout(a);
        needsLayout = false;
    }
    void ClampScroll(int viewH) {
        int max = (std::max)(0, contentH - viewH);
        if (scroll < 0) scroll = 0;
        if (scroll > max) scroll = max;
    }
};

// ------------------------------------------------------------------ 图片缓存
struct ImgCache {
    static ImgCache& I();
    std::shared_ptr<Gdiplus::Bitmap> Get(const std::string& url);   // 未就绪返回 nullptr，并触发后台加载
    std::function<void()> onLoaded;
    // 进程退出前调用：停止后台线程并释放所有 Bitmap。
    // 必须在 GdiplusShutdown 之前调用 —— 否则工作线程会在 GDI+ 已关闭后
    // 继续创建 Bitmap，直接导致退出时访问违规崩溃。
    void Shutdown();
    void Clear();                       // 清空失败记录（换网络环境后重新尝试）
private:
    std::mutex m;
    std::map<std::string, std::shared_ptr<Gdiplus::Bitmap>> map_;
    std::map<std::string, ULONGLONG> failed_;     // url -> 失败时刻（一段时间后允许重试）
    std::set<std::string> pending_;
    std::vector<std::thread> workers_;            // 可 join：退出时要能收干净
    std::deque<std::string> q;
    std::mutex qm;
    std::condition_variable cv;
    std::atomic<bool> stop_{ false };
};

// ------------------------------------------------------------------ 提示条
void ShowToast(const std::wstring& msg, int ms = 2600);
void HideToast();
void DrawToast(Gdiplus::Graphics& g, const Theme& t, int winW, int winH);
void SetToastHwnd(HWND h);
bool ToastActive();

// ------------------------------------------------------------------ 模态弹窗
// 通用弹窗 API：半透明遮罩 + 居中卡片，用于「确认 / 提示 / 询问」等场景。
// 与系统 MessageBox 相比：风格统一、可自定义按钮文案与回调、支持倒计时锁定。
namespace Dialog {

enum class BtnKind { Primary, Normal, Danger };

struct Btn {
    std::wstring text;
    BtnKind kind = BtnKind::Primary;
    int tag = 0;   // 回调时回传给 tag（用于区分哪个按钮被点）
};

// 弹出一个模态弹窗。正文可用 \n 换行，多行自动居中排版。
//   title   标题（空则不显示标题栏）
//   body    正文
//   buttons 按钮（1~3 个），点击任一即关闭并触发 onClose(tag)
//   onClose 关闭回调（tag 为被点按钮的 tag，被 Esc 关闭时为 -1）
//   delayMs 可选：>0 时前 N 毫秒按钮禁用（显示倒计时），用于「强制阅读」场景
void Show(const std::wstring& title, const std::wstring& body,
    const std::vector<Btn>& buttons,
    const std::function<void(int tag)>& onClose = nullptr,
    int delayMs = 0);

bool  IsOpen();                       // 当前是否有弹窗在显示
void  Close(int tag = -1);            // 程序化关闭（tag 会传给 onClose）
void  Draw(Gdiplus::Graphics& g, const Theme& t, int lw, int lh);   // 绘制（在 DrawAll 最末调用）
bool  HandleClick(int mx, int my);    // 处理鼠标点击；返回 true 表示已消费（拦下，不再下传）
void  SetHover(int mx, int my);       // 更新悬停位置（按钮高亮用）
void  SetHwnd(HWND h);                // 设置窗口句柄（用于主动重绘）

} // namespace Dialog
