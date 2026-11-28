#pragma once
// ----------------------------------------------------------------------
// USGUI：LightCraft 自定义主页（PCL Custom.xaml 兼容子集）
//
// 启动器启动时若 <exe 目录>/USGUI 不存在则自动创建，并写入一个可直接修改的
// 示例 XAML。USGUI 目录下所有 *.xaml 都会被解析；只要解析成功且含可渲染节点，
// 底部导航栏就自动追加「自定义页面」分组，每个文件对应一个二级标签。
//
// 语法与事件系统对齐 PCL 自定义主页 API（local:MyCard / MyButton / MyHint /
// MyListItem / MyImage / MyTextButton / StackPanel / WrapPanel / Grid 等），
// 详见 docs/USGUI_API.md。
// ----------------------------------------------------------------------
#include "ui.h"
#include <map>
#include <memory>
#include <functional>

namespace UsGui {

struct Event {
    std::string type;
    std::string data;
};

// XAML 节点。tag 是去掉命名空间前缀后的本地名（MyCard / StackPanel / ...）。
struct Node : std::enable_shared_from_this<Node> {
    std::string tag;
    std::map<std::string, std::string> attrs;
    std::wstring text;                       // 直接文本内容（Run / Span 已展平）
    std::vector<std::shared_ptr<Node>> kids;
    Node* parent = nullptr;
    std::vector<Event> events;               // CustomEventService.Events / EventType+EventData

    // 布局 / 交互运行时
    Rect r{ 0, 0, 0, 0 };                    // 页面内容坐标（不含滚动偏移）
    int contentH = 0;
    bool collapsed = false;
    bool hover = false;
    std::wstring tip;

    // 排版缓存：Measure/Arrange 会对同一节点反复求值，缓存后一次排版只测一次文字。
    // mutable 是为了让 const Node* 的 Measure 也能写入命中结果。
    mutable bool measured = false;
    mutable int layoutW = -1;
    mutable bool layoutIntrinsic = false;
    mutable int cacheW = 0, cacheH = 0;
    bool clickable = false;                 // 在 Prepare 阶段算好，绘制时不再反复解析事件
    int mgL = 0, mgT = 0, mgR = 0, mgB = 0; // Margin 解析结果
    int pdL = 0, pdT = 0, pdR = 0, pdB = 0; // Padding 解析结果
};

struct Doc {
    fs::path path;
    std::wstring name;                       // 二级标签显示名
    std::shared_ptr<Node> root;
    std::string err;
    bool ok = false;
};

// 轻量 XML → 节点树。多根片段会被包进合成根节点。
std::shared_ptr<Node> Parse(const std::string& xml, std::string* err);

// 单例：持有已解析的页面与全局变量。
struct Manager {
    std::vector<Doc> docs;
    std::map<std::string, std::wstring> vars;

    static Manager& I();
    fs::path Folder() const;                 // <exe>/USGUI
    void EnsureFolder();                     // 缺失时创建目录 + 示例文件
    bool Poll();                             // 检测文件变化并重新解析，返回是否有变化
    void Reload();                           // 强制重新扫描 + 解析
    void SetVar(const std::string& name, const std::wstring& value);
    const std::wstring* FindVar(const std::string& name) const;
    static std::string sig_;                 // 目录签名（Poll 用）
};
Manager& I();

// 占位符：{user} {name} {version} {pcl_version} {date} {time} {hint} 与
// {variable:名称:默认值}。事件数据、文本、属性统一走这里展开。
std::wstring Expand(const std::wstring& s);

// 由 main.cpp 注入的动作（避免 usgui.cpp 反向依赖页面实现）。
extern std::function<void(const std::string&, const std::string&)> LaunchGameFromCustom;
extern std::function<void(const std::string&)> SwitchPageFromCustom;
extern std::function<void()> UsGuiRepaintCb;

} // namespace UsGui

// ----------------------------------------------------------------------
// 自定义页面：自己完成布局与绘制，因此直接重写 Page 的四个虚函数。
// ----------------------------------------------------------------------
struct UsGuiPage : Page {
    int docIndex = 0;
    std::wstring raw;                        // 上次解析的原文，用于检测编辑
    std::shared_ptr<UsGui::Node> root;
    std::vector<std::shared_ptr<UsGui::Node>> clicks;   // 可点击节点（绘制顺序）
    std::map<std::string, std::shared_ptr<Gdiplus::Bitmap>> localImgs;
    std::wstring tip;
    std::wstring errorText;                  // 解析失败时页面内显示原因

    void Reload();                           // 从磁盘重新读取并解析
    void Layout(const Rect& a) override;
    void Draw(Gdiplus::Graphics& g, const Rect& a, const Theme& t) override;
    void Click(int mx, int my) override;
    void Move(int mx, int my) override;
    bool Wheel(int delta, int mx, int my) override;
    void OnShow() override;

    // 供事件使用：重新布局当前页
    void InvalidateLayout() { needsLayout = true; }
};

std::shared_ptr<UsGuiPage> MakeUsGuiPage(int docIndex);
