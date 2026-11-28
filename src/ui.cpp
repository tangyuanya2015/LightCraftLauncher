#include "ui.h"
#include "anim.h"
#include "http.h"
#include "imgdec.h"
#include <deque>
#include <cmath>

static std::wstring g_fontName;

static int CALLBACK EnumFontProc(const LOGFONTW* lf, const TEXTMETRICW*, DWORD, LPARAM lp) {
    std::set<std::wstring>* s = (std::set<std::wstring>*)lp;
    s->insert(lf->lfFaceName);
    return 1;
}

static const std::wstring& FontName() {
    if (g_fontName.empty()) {
        std::set<std::wstring> have;
        HDC hdc = GetDC(nullptr);
        LOGFONTW lf = { 0 };
        lf.lfCharSet = DEFAULT_CHARSET;
        EnumFontFamiliesExW(hdc, &lf, EnumFontProc, (LPARAM)&have, 0);
        ReleaseDC(nullptr, hdc);
        const wchar_t* pref[] = { L"Microsoft YaHei UI", L"Microsoft YaHei", L"微软雅黑",
                                  L"DengXian", L"SimHei", L"Segoe UI", L"Tahoma" };
        for (auto p : pref) {
            bool ok = have.count(p) > 0;
            if (ok) { g_fontName = p; break; }
        }
        if (g_fontName.empty()) g_fontName = L"Segoe UI";
    }
    return g_fontName;
}

Theme MakeTheme(int preset) {
    Theme t;
    switch (preset) {
    case 1: t.accent = Gdiplus::Color(124, 77, 255); t.accentDark = Gdiplus::Color(102, 60, 220); t.accentSoft = Gdiplus::Color(240, 235, 255); break;
    case 2: t.accent = Gdiplus::Color(28, 158, 108); t.accentDark = Gdiplus::Color(22, 130, 88); t.accentSoft = Gdiplus::Color(230, 248, 240); break;
    case 3: t.accent = Gdiplus::Color(232, 128, 30); t.accentDark = Gdiplus::Color(200, 108, 20); t.accentSoft = Gdiplus::Color(255, 244, 230); break;
    case 4: t.accent = Gdiplus::Color(220, 70, 66); t.accentDark = Gdiplus::Color(190, 52, 48); t.accentSoft = Gdiplus::Color(255, 236, 234); break;
    case 5: t.accent = Gdiplus::Color(0, 158, 180); t.accentDark = Gdiplus::Color(0, 130, 150); t.accentSoft = Gdiplus::Color(230, 248, 251); break;
    default: break;
    }
    return t;
}

static Gdiplus::Font* GetFont(float size, bool bold) {
    static std::map<int, std::unique_ptr<Gdiplus::Font>> cache;
    static std::mutex m;
    int key = (int)(size * 10) + (bold ? 100000 : 0);
    std::lock_guard<std::mutex> lk(m);
    auto it = cache.find(key);
    if (it != cache.end()) return it->second.get();
    auto f = std::make_unique<Gdiplus::Font>(FontName().c_str(), size,
        bold ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::Font* p = f.get();
    cache[key] = std::move(f);
    return p;
}

static void RoundPath(Gdiplus::GraphicsPath& p, const Gdiplus::RectF& r, int radius) {
    float d = (float)radius * 2;
    float w = (float)(std::min)((float)d, r.Width);
    float h = (float)(std::min)((float)d, r.Height);
    float rad = (std::min)(w, h) / 2.0f;
    if (rad <= 0) { p.AddRectangle(r); return; }
    p.AddArc(r.X, r.Y, rad * 2, rad * 2, 180, 90);
    p.AddArc(r.X + r.Width - rad * 2, r.Y, rad * 2, rad * 2, 270, 90);
    p.AddArc(r.X + r.Width - rad * 2, r.Y + r.Height - rad * 2, rad * 2, rad * 2, 0, 90);
    p.AddArc(r.X, r.Y + r.Height - rad * 2, rad * 2, rad * 2, 90, 90);
    p.CloseFigure();
}

// 设计风格开关：true = Windows 10 扁平化（直角、无阴影、纯色块）。
// 所有圆角绘制都汇聚到 FillRoundRect / DrawRoundRect 这两个函数，
// 这里统一把 radius 归零即可全局切到扁平风，无需改动各处调用。
static bool g_flatDesign = true;
void SetFlatDesign(bool on) { g_flatDesign = on; }

// 实验性「液态玻璃」：开启后恢复圆角，并把大块区域改成半透明填充 +
// 顶部反光 + 渐变高光边框。背景光斑由 DrawGlassBackdrop 在窗口底层绘制。
static bool g_liquidGlass = false;
void SetLiquidGlass(bool on) { g_liquidGlass = on; }
bool IsLiquidGlass() { return g_liquidGlass; }

static Gdiplus::Color GlassAlpha(Gdiplus::Color c, BYTE a) {
    if (c.GetA() < 255) return c;   // 原本就是半透明色，不要再改
    return Gdiplus::Color(a, c.GetR(), c.GetG(), c.GetB());
}
static bool GlassBig(const Rect& r) { return r.w >= 48 && r.h >= 20; }

void DrawGlassBackdrop(Gdiplus::Graphics& g, const Theme& t, int w, int h) {
    if (!g_liquidGlass || w <= 0 || h <= 0) return;
    Gdiplus::LinearGradientBrush lg(
        Gdiplus::RectF(0, 0, (float)w, (float)h),
        t.card, Gdiplus::Color(255, 232, 240, 250), 70.0f);
    g.FillRectangle(&lg, 0, 0, w, h);

    // 径向柔光斑：模拟玻璃后面的彩色光源
    auto blob = [&](float cx, float cy, float rad, Gdiplus::Color c) {
        Gdiplus::RectF rf(cx - rad, cy - rad, rad * 2, rad * 2);
        Gdiplus::GraphicsPath path;
        path.AddEllipse(rf);
        Gdiplus::PathGradientBrush brush(&path);
        brush.SetCenterColor(c);
        Gdiplus::Color edge[1] = { Gdiplus::Color(0, c.GetR(), c.GetG(), c.GetB()) };
        int cnt = 1;
        brush.SetSurroundColors(edge, &cnt);
        g.FillEllipse(&brush, rf);
    };
    float rw = (float)(std::max)(w, h);
    blob((float)w * 0.12f, (float)h * 0.08f, rw * 0.52f,
        Gdiplus::Color(72, t.accent.GetR(), t.accent.GetG(), t.accent.GetB()));
    blob((float)w * 0.88f, (float)h * 0.92f, rw * 0.46f,
        Gdiplus::Color(56, 138, 92, 220));
    blob((float)w * 0.55f, (float)h * 0.35f, rw * 0.34f,
        Gdiplus::Color(40, 124, 214, 214));
}

void FillRoundRect(Gdiplus::Graphics& g, const Rect& r, int radius, Gdiplus::Color c) {
    if (r.w <= 0 || r.h <= 0) return;
    int rad = g_liquidGlass ? radius : (g_flatDesign ? 0 : radius);
    bool glass = g_liquidGlass && GlassBig(r) && rad > 0;
    Gdiplus::SolidBrush b(glass ? GlassAlpha(c, 214) : c);
    if (rad <= 0) { g.FillRectangle(&b, r.x, r.y, r.w, r.h); return; }
    Gdiplus::GraphicsPath p;
    RoundPath(p, Gdiplus::RectF((float)r.x, (float)r.y, (float)r.w, (float)r.h), rad);
    g.FillPath(&b, &p);
    if (glass) {
        // 顶部玻璃反光：剪裁到圆角路径后叠一层白色渐变
        Gdiplus::Region old;
        g.GetClip(&old);
        Gdiplus::Region clip(&p);
        g.SetClip(&clip);
        Gdiplus::LinearGradientBrush shine(
            Gdiplus::RectF((float)r.x, (float)r.y, (float)r.w, (float)(r.h * 0.7f)),
            Gdiplus::Color(42, 255, 255, 255),
            Gdiplus::Color(0, 255, 255, 255), 90.0f);
        g.FillRectangle(&shine, r.x, r.y, r.w, r.h);
        g.SetClip(&old);
    }
}

void DrawRoundRect(Gdiplus::Graphics& g, const Rect& r, int radius, Gdiplus::Color c, float w) {
    if (r.w <= 0 || r.h <= 0) return;
    int rad = g_liquidGlass ? radius : (g_flatDesign ? 0 : radius);
    Gdiplus::GraphicsPath path;
    if (g_liquidGlass && GlassBig(r) && rad > 0) {
        // 玻璃边缘：上亮下暗的渐变描边，模拟折射高光
        Gdiplus::LinearGradientBrush lg(
            Gdiplus::RectF((float)r.x, (float)r.y, (float)r.w, (float)r.h),
            Gdiplus::Color(215, 255, 255, 255), GlassAlpha(c, 120), 90.0f);
        Gdiplus::Pen pen(&lg, w);
        RoundPath(path, Gdiplus::RectF((float)r.x + w / 2, (float)r.y + w / 2,
            (float)r.w - w, (float)r.h - w), rad);
        g.DrawPath(&pen, &path);
        return;
    }
    Gdiplus::Pen p(c, w);
    if (rad <= 0) { g.DrawRectangle(&p, r.x, r.y, r.w, r.h); return; }
    RoundPath(path, Gdiplus::RectF((float)r.x + w / 2, (float)r.y + w / 2,
        (float)r.w - w, (float)r.h - w), rad);
    g.DrawPath(&p, &path);
}

// StringFormat 每帧会被构造几十上百次，这里按参数组合复用同一份实例
static Gdiplus::StringFormat* Sf(int align, bool wrap, bool ellipsis) {
    static std::map<int, std::unique_ptr<Gdiplus::StringFormat>> cache;
    static std::mutex m;
    int key = align | (wrap ? 8 : 0) | (ellipsis ? 16 : 0);
    std::lock_guard<std::mutex> lk(m);
    auto it = cache.find(key);
    if (it != cache.end()) return it->second.get();
    std::unique_ptr<Gdiplus::StringFormat> sf;
    if (wrap) {
        sf.reset(new Gdiplus::StringFormat());
    } else {
        // GDI+ 无可选默认构造参数常量，统一先构造再改属性
        sf.reset(new Gdiplus::StringFormat(Gdiplus::StringFormatFlagsNoWrap));
        sf->SetTrimming(ellipsis ? Gdiplus::StringTrimmingEllipsisCharacter : Gdiplus::StringTrimmingNone);
    }
    if (align == 1) sf->SetAlignment(Gdiplus::StringAlignmentCenter);
    else if (align == 2) sf->SetAlignment(Gdiplus::StringAlignmentFar);
    else sf->SetAlignment(Gdiplus::StringAlignmentNear);
    sf->SetLineAlignment(wrap ? Gdiplus::StringAlignmentNear : Gdiplus::StringAlignmentCenter);
    Gdiplus::StringFormat* p = sf.get();
    cache[key] = std::move(sf);
    return p;
}

void DrawTextAt(Gdiplus::Graphics& g, const std::wstring& s, const Rect& r, float size,
    Gdiplus::Color c, bool bold, int align, bool wrap, bool ellipsis) {
    if (s.empty() || r.w <= 0 || r.h <= 0) return;
    Gdiplus::SolidBrush br(c);
    Gdiplus::Font* f = GetFont(size, bold);
    Gdiplus::StringFormat* sf = Sf(align, wrap, ellipsis);
    Gdiplus::RectF rf((float)r.x, (float)r.y, (float)r.w, (float)r.h);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
    g.DrawString(s.c_str(), (INT)s.size(), f, rf, sf, &br);
}

Gdiplus::SizeF MeasureText(Gdiplus::Graphics& g, const std::wstring& s, float size, bool bold) {
    Gdiplus::Font* f = GetFont(size, bold);
    Gdiplus::StringFormat* sf = Sf(0, false, true);
    Gdiplus::RectF br;
    Gdiplus::PointF pt(0, 0);
    g.MeasureString(s.c_str(), (INT)s.size(), f, pt, sf, &br);
    return Gdiplus::SizeF(br.Width, br.Height);
}

void DrawImageFit(Gdiplus::Graphics& g, Gdiplus::Bitmap* bmp, const Rect& r, int radius) {
    if (!bmp || bmp->GetLastStatus() != Gdiplus::Ok || r.w <= 0 || r.h <= 0) return;
    UINT w = bmp->GetWidth(), h = bmp->GetHeight();
    if (!w || !h) return;
    float scale = (std::max)((float)r.w / w, (float)r.h / h);
    float dw = w * scale, dh = h * scale;
    float dx = r.x + (r.w - dw) / 2, dy = r.y + (r.h - dh) / 2;
    g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    if (radius <= 0) {
        g.DrawImage(bmp, dx, dy, dw, dh);
        return;
    }
    // 圆角：用路径裁剪后直接 DrawImage。
    // 注意绝不能用 TextureBrush —— 它按图像"自然尺寸"平铺而不缩放，且在带
    // 世界变换的屏幕 DC 上会整个画不出来（封面空白就是它造成的）。
    Gdiplus::GraphicsPath path;
    RoundPath(path, Gdiplus::RectF((float)r.x, (float)r.y, (float)r.w, (float)r.h), radius);
    Gdiplus::Region rgn(&path);
    Gdiplus::SolidBrush white(Gdiplus::Color(255, 255, 255));
    g.FillPath(&white, &path);          // 白底（透明 PNG 露出白色而不是底色）
    g.SetClip(&rgn);
    g.DrawImage(bmp, dx, dy, dw, dh);
    g.ResetClip();
}

// ------------------------------------------------------------------ 通用视觉组件
void DrawScrollBar(Gdiplus::Graphics& g, const Theme& t, const Rect& track,
    int contentH, int viewH, int scroll) {
    if (viewH <= 0 || contentH <= viewH) return;      // 没超出：不画
    int maxScroll = contentH - viewH;
    if (maxScroll <= 0) return;
    const int bw = 5;
    int x = track.Right() - bw - 3;
    int ty = track.y + 3, th = track.h - 6;
    if (th < 24) return;
    FillRoundRect(g, Rect{ x, ty, bw, th }, bw / 2, Gdiplus::Color(60, 150, 160, 175));
    float frac = (float)viewH / (float)contentH;
    int bh = (int)(th * frac);
    if (bh < 34) bh = 34;
    if (bh > th) bh = th;
    if (scroll < 0) scroll = 0;
    if (scroll > maxScroll) scroll = maxScroll;
    int by = ty + (int)((th - bh) * (float)scroll / (float)maxScroll);
    FillRoundRect(g, Rect{ x, by, bw, bh }, bw / 2, Gdiplus::Color(220, 120, 132, 148));
}

void DrawEmptyState(Gdiplus::Graphics& g, const Theme& t, const Rect& r,
    const std::wstring& title, const std::wstring& sub, bool loading) {
    if (r.w <= 40 || r.h <= 40) return;
    if (loading) Anim::KeepAlive(400);              // 让渲染循环在加载期间持续刷新
    int cx = r.x + r.w / 2;
    int cy = r.y + r.h / 2 - 18;
    const int R = 30;
    FillRoundRect(g, Rect{ cx - R, cy - R, R * 2, R * 2 }, R, t.accentSoft);
    if (loading) {
        // 三点脉动：相位直接取时间，无需保存状态
        ULONGLONG now = GetTickCount64();
        float phase = (float)((now % 1200) / 1200.0);
        for (int i = 0; i < 3; i++) {
            float p = phase + i * 0.16f;
            p = p - (float)(int)p;
            float a = 0.25f + 0.75f * (1.0f - fabsf(p * 2.0f - 1.0f));
            int rad = 4;
            int dx = (i - 1) * 14;
            Gdiplus::SolidBrush b(Gdiplus::Color((BYTE)(255 * a),
                t.accent.GetR(), t.accent.GetG(), t.accent.GetB()));
            g.FillEllipse(&b, (Gdiplus::REAL)(cx + dx - rad), (Gdiplus::REAL)(cy - rad),
                (Gdiplus::REAL)(rad * 2), (Gdiplus::REAL)(rad * 2));
        }
    } else {
        Gdiplus::Pen p(t.accent, 2.2f);
        g.DrawEllipse(&p, (Gdiplus::REAL)(cx - 11), (Gdiplus::REAL)(cy - 11), 22.0f, 22.0f);
        g.DrawLine(&p, (Gdiplus::REAL)(cx - 5), (Gdiplus::REAL)cy, (Gdiplus::REAL)(cx + 5), (Gdiplus::REAL)cy);
    }
    DrawTextAt(g, title, Rect{ r.x, cy + R + 12, r.w, 26 }, 14, t.text, true, 1);
    if (!sub.empty())
        DrawTextAt(g, sub, Rect{ r.x + 30, cy + R + 40, r.w - 60, 40 }, 12, t.text3, false, 1, true);
}

void DrawVersionIcon(Gdiplus::Graphics& g, const Rect& r, const std::string& kind) {
    Gdiplus::Color base;
    if (kind == "整合包") base = Gdiplus::Color(255, 226, 140, 58);
    else if (kind == "快照") base = Gdiplus::Color(255, 132, 110, 214);
    else if (kind == "模组") base = Gdiplus::Color(255, 58, 132, 214);
    else base = Gdiplus::Color(255, 72, 166, 110);      // 原版：草方块绿
    FillRoundRect(g, r, r.w / 4, base);

    // 等距立方体（六边形 + 三条内棱），白色细线，居中
    float cx = r.x + r.w * 0.5f, cy = r.y + r.h * 0.5f;
    float R = r.w * 0.26f;
    Gdiplus::PointF v[6];
    for (int i = 0; i < 6; i++) {
        double a = (-90.0 + i * 60.0) * 3.14159265358979 / 180.0;
        v[i] = Gdiplus::PointF(cx + (Gdiplus::REAL)(cos(a) * R), cy + (Gdiplus::REAL)(sin(a) * R));
    }
    Gdiplus::Pen pen(Gdiplus::Color(235, 255, 255, 255), (Gdiplus::REAL)(r.w > 40 ? 1.8f : 1.5f));
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    g.DrawPolygon(&pen, v, 6);
    g.DrawLine(&pen, v[0], Gdiplus::PointF(cx, cy));
    g.DrawLine(&pen, Gdiplus::PointF(cx, cy), v[2]);
    g.DrawLine(&pen, Gdiplus::PointF(cx, cy), v[4]);
}

void DrawPlayerAvatar(Gdiplus::Graphics& g, const Rect& r) {
    enum { HAIR, SKIN, EYE_W, EYE_I, DARK };
    static const Gdiplus::Color pal[5] = {
        Gdiplus::Color(74, 52, 28),      // 头发
        Gdiplus::Color(206, 152, 112),   // 皮肤
        Gdiplus::Color(250, 250, 250),   // 眼白
        Gdiplus::Color(84, 66, 158),     // 瞳孔
        Gdiplus::Color(146, 102, 70),    // 嘴 / 阴影
    };
    static const BYTE face[8][8] = {
        { HAIR, HAIR, HAIR, HAIR, HAIR, HAIR, HAIR, HAIR },
        { HAIR, HAIR, HAIR, HAIR, HAIR, HAIR, HAIR, HAIR },
        { HAIR, SKIN, SKIN, SKIN, SKIN, SKIN, SKIN, HAIR },
        { SKIN, SKIN, SKIN, SKIN, SKIN, SKIN, SKIN, SKIN },
        { SKIN, EYE_W, EYE_I, SKIN, SKIN, EYE_I, EYE_W, SKIN },
        { SKIN, SKIN, SKIN, DARK, DARK, SKIN, SKIN, SKIN },
        { SKIN, SKIN, DARK, DARK, DARK, DARK, SKIN, SKIN },
        { SKIN, SKIN, SKIN, DARK, DARK, SKIN, SKIN, SKIN },
    };
    int px = r.w / 8, py = r.h / 8;
    for (int j = 0; j < 8; j++)
        for (int i = 0; i < 8; i++) {
            Gdiplus::SolidBrush b(pal[face[j][i]]);
            g.FillRectangle(&b, r.x + i * px, r.y + j * py, px, py);
        }
}

std::wstring EllipsisMiddle(const std::wstring& s, size_t head, size_t tail) {
    if (s.size() <= head + tail + 3) return s;
    return s.substr(0, head) + L"..." + s.substr(s.size() - tail);
}

std::wstring EllipsisEnd(const std::wstring& s, size_t maxChars) {
    if (s.size() <= maxChars) return s;
    if (maxChars <= 3) return L"...";
    return s.substr(0, maxChars - 3) + L"...";
}

// ------------------------------------------------------------------ 动画接入
float Control::HoverA(int durMs) {    if (!enabled) return 0;
    return Anim::Toggle(this, 0, hover, durMs);
}
void Control::FlashPress(int durMs) { Anim::Trigger(this, 1, durMs); }
float Control::PressA() const { return Anim::Once(this, 1); }

// ------------------------------------------------------------------ Label
void Label::Draw(Gdiplus::Graphics& g, const Theme& t) {
    Gdiplus::Color c = useTheme ? t.text3 : color;
    DrawTextAt(g, text, r, size, c, bold, align, wrap, ellipsis);
}

// ------------------------------------------------------------------ Button
void Button::Draw(Gdiplus::Graphics& g, const Theme& t) {
    if (!visible) return;
    float h = enabled ? HoverA(140) : 0;                 // 悬停过渡
    float pk = PressA();                                 // 点击回弹：0 -> 1
    float press = 1.0f - pk;                             // 1 = 刚按下
    bool dim = !enabled;
    Gdiplus::Color bg(0, 0, 0, 0), fg = t.text, bd(0, 0, 0, 0);
    float bw = 0;
    Gdiplus::Color dis = Gdiplus::Color(246, 247, 249);
    Gdiplus::Color disFg = t.text3;
    switch (kind) {
    case BtnKind::Primary: {
        Gdiplus::Color base = t.accent;
        Gdiplus::Color hot = t.accentDark;
        bg = dim ? Gdiplus::Color(198, 205, 214) : MixColor(MixColor(base, hot, h), t.accentDark, press * 0.6f);
        fg = Gdiplus::Color(255, 255, 255);
        break;
    }
    case BtnKind::Danger:
        bg = dim ? Gdiplus::Color(198, 205, 214) : MixColor(MixColor(t.danger, Gdiplus::Color(200, 58, 50), h),
            Gdiplus::Color(190, 52, 48), press * 0.6f);
        fg = Gdiplus::Color(255, 255, 255);
        break;
    case BtnKind::Card:
        bg = MixColor(t.card, t.accentSoft, h);
        bd = MixColor(t.border, t.accent, h); bw = 1;
        fg = MixColor(t.text, t.accent, h);
        break;
    case BtnKind::Text:
        bg = MixColor(Gdiplus::Color(0, 0, 0, 0), t.hover, h);
        fg = dim ? t.text3 : t.accent;
        break;
    default:
        bg = dim ? dis : MixColor(MixColor(t.card, t.hover, h), Gdiplus::Color(226, 232, 240), press * 0.7f);
        bd = MixColor(t.border, t.accent, h); bw = 1;
        fg = dim ? disFg : t.text;
        break;
    }
    // 按下时轻微内缩，形成"按下去"的手感
    int inset = (int)(press * 1.6f);
    Rect rr = inset > 0 ? r.Inset(inset) : r;
    if (kind != BtnKind::Text) { FillRoundRect(g, rr, radius, bg); if (bw) DrawRoundRect(g, rr, radius, bd, bw); }
    else FillRoundRect(g, rr, radius, bg);
    DrawTextAt(g, text, Rect{ rr.x + 8, rr.y, rr.w - 16, rr.h }, size, fg,
        kind == BtnKind::Primary || kind == BtnKind::Danger, 1);
}

// ------------------------------------------------------------------ CheckBox
void CheckBox::OnClick() {
    if (!enabled) return;
    if (value) *value = !*value;
    Anim::Trigger(this, 2, 220);            // 勾选状态变化时的过渡动效
    if (onChange) onChange(value ? *value : false);
}
void CheckBox::Draw(Gdiplus::Graphics& g, const Theme& t) {
    if (!visible) return;
    bool on = value && *value;
    float h = enabled ? HoverA(140) : 0;
    float sw = Anim::Once(this, 2);         // 状态切换动画进度
    int box = 17;
    Rect bx{ r.x, r.y + (r.h - box) / 2, box, box };
    if (on) {
        Gdiplus::Color fill = enabled ? MixColor(t.accent, t.accentDark, 1.0f - sw) : Gdiplus::Color(198, 205, 214);
        FillRoundRect(g, bx, 4, fill);
        Gdiplus::Pen pen(Gdiplus::Color((BYTE)(255 * sw), 255, 255, 255), 2.0f);
        pen.SetStartCap(Gdiplus::LineCapRound);
        pen.SetEndCap(Gdiplus::LineCapRound);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.DrawLine(&pen, bx.x + 4, bx.y + 8, bx.x + 7, bx.y + 11);
        g.DrawLine(&pen, bx.x + 7, bx.y + 11, bx.x + 13, bx.y + 5);
    } else {
        FillRoundRect(g, bx, 4, MixColor(t.card, t.hover, h));
        DrawRoundRect(g, bx, 4, MixColor(t.border, t.accent, h), 1.0f);
    }
    DrawTextAt(g, text, Rect{ r.x + box + 8, r.y, r.w - box - 8, r.h }, 13, enabled ? t.text : t.text3, false, 0);
}

// ------------------------------------------------------------------ ComboBox
static int ComboHitIndex(ComboBox* c, int mx, int my) {
    if (!c->open) return -1;
    int n = (int)c->items.size();
    int shown = (std::min)(n, c->popupH);
    Rect pr;
    if (c->popupRectValid) {
        pr = c->popupR;                       // 用 DrawPopup 缓存的实际位置（可能已向上翻转）
    } else {
        pr = Rect{ c->r.x, c->r.Bottom() + 4, (std::max)(c->r.w, 160), shown * c->itemH + 8 };
    }
    if (!pr.Contains(mx, my)) return -1;
    int idx = (my - pr.y - 4) / c->itemH;
    if (idx < 0 || idx >= shown) return -1;
    return idx + c->scroll;      // 弹层可能已滚动，要换算成实际项下标
}
void ComboBox::OnMove(int mx, int my) {
    hover = enabled && r.Contains(mx, my);
    hoverIdx = (open && enabled) ? ComboHitIndex(this, mx, my) : -1;
}
void ComboBox::OnClick() {
    if (!enabled) return;
    open = !open;
    hoverIdx = -1;
    if (!open && index >= 0 && onChange) onChange(index);
}
void ComboBox::Draw(Gdiplus::Graphics& g, const Theme& t) {
    if (!visible) return;
    float h = Anim::Toggle(this, 0, enabled && (open || hover), 140);
    FillRoundRect(g, r, 8, !enabled ? Gdiplus::Color(246, 247, 249) : MixColor(t.card, t.accentSoft, h));
    DrawRoundRect(g, r, 8, MixColor(t.border, t.accent, h), 1.0f);
    std::wstring txt = (index >= 0 && index < (int)items.size()) ? items[index] : L"";
    bool ph = txt.empty() && !placeholder.empty();
    if (ph) txt = placeholder;
    DrawTextAt(g, txt, Rect{ r.x + 12, r.y, r.w - 34, r.h }, 13,
        ph ? t.text3 : (enabled ? t.text : t.text3), false, 0);
    // 箭头：展开时平滑地倒过来
    float flip = Anim::Toggle(this, 4, open, 170);
    int cx = r.Right() - 14, cy = r.y + r.h / 2;
    int dy1 = (int)(-2 + 7 * flip);   // 三角形纵向跨度从 -2..+3 翻转为 +3..-2
    int dy2 = (int)(3 - 7 * flip);
    Gdiplus::SolidBrush ar(MixColor(t.text2, t.accent, flip));
    Gdiplus::Point pts[3] = {
        Gdiplus::Point(cx - 4, cy + dy1),
        Gdiplus::Point(cx + 4, cy + dy1),
        Gdiplus::Point(cx, cy + dy2) };
    g.FillPolygon(&ar, pts, 3);
}

// 弹出列表：独立于 Draw 绘制（在页面内容全部画完后由 Page::DrawPopups 调用，
// 此时页面剪裁已解除；底部空间不足时自动改为向上弹出）
// 展开/收起都带高度生长动画，动画期间按最终矩形参与命中，收起完成后不再拦截鼠标
void ComboBox::DrawPopup(Gdiplus::Graphics& g, const Theme& t, int topLimit, int bottomLimit) {
    if (!visible || items.empty()) { popupRectValid = false; return; }
    float k = Anim::Toggle(this, 3, open, 160);
    if (k <= 0.01f) { popupRectValid = false; return; }
    int n = (int)items.size();
    int shown = (std::min)(n, popupH);
    int fullH = shown * itemH + 8;
    int pw = (std::max)(r.w, 160);
    bool up = (r.Bottom() + 4 + fullH > bottomLimit) && (r.y - fullH - 4 >= topLimit);
    int finalY = up ? (r.y - fullH - 4) : (r.Bottom() + 4);
    int visH = (int)(fullH * k);
    if (visH < 2) visH = 2;

    Rect pr{ r.x, finalY, pw, fullH };
    popupR = pr;
    popupRectValid = open;                        // 收起动画期间不再响应鼠标
    Rect clipR{ pr.x, up ? (finalY + fullH - visH) : finalY, pw, visH };
    int slideY = up ? (int)((1.0f - k) * 6) : (int)((1.0f - k) * -6);
    g.SetClip(Gdiplus::RectF((float)clipR.x - 2, (float)clipR.y - 2, (float)clipR.w + 4, (float)clipR.h + 4));
    g.TranslateTransform(0, (Gdiplus::REAL)slideY);
    FillRoundRect(g, pr, 8, t.card);
    DrawRoundRect(g, pr, 8, t.border, 1.0f);
    // 项数超出可视行数时从 scroll 开始画（MC 版本列表有几十上百项，必须能滚）
    int ms = MaxScroll();
    if (scroll > ms) scroll = ms;
    if (scroll < 0) scroll = 0;
    for (int i = 0; i < shown; i++) {
        int ai = scroll + i;                       // 实际项下标
        if (ai >= n) break;
        Rect ir{ pr.x + 5, pr.y + 4 + i * itemH, pr.w - 10, itemH };
        bool sel = (ai == index);
        bool hov = (ai == hoverIdx);
        Gdiplus::Color bg = sel ? t.accentSoft : (hov ? t.hover : Gdiplus::Color(0, 0, 0, 0));
        FillRoundRect(g, ir, 6, bg);
        Rect tr{ ir.x + 8, ir.y, ir.w - 16, ir.h };
        if (ms > 0) tr.w -= 8;                     // 给滚动条留位置
        DrawTextAt(g, items[ai], tr, 13, sel ? t.accent : t.text, sel, 0);
    }
    // 右侧细滚动条
    if (ms > 0) {
        int trackY = pr.y + 6, trackH = shown * itemH - 4;
        FillRoundRect(g, Rect{ pr.Right() - 9, trackY, 3, trackH }, 1, Gdiplus::Color(228, 232, 238));
        float th = (float)trackH * (float)shown / (float)n;
        if (th < 16) th = 16;
        float ty = trackY + (float)(trackH - th) * (float)scroll / (float)ms;
        FillRoundRect(g, Rect{ pr.Right() - 9, (int)ty, 3, (int)th }, 1, t.accent);
    }
    g.TranslateTransform(0, (Gdiplus::REAL)-slideY);
    g.ResetClip();
}

bool ComboBox::OnWheel(int delta, int mx, int my) {
    if (!open || !visible) return false;
    if (!popupRectValid || !popupR.Contains(mx, my)) return false;   // 没落在弹层上：交给页面处理
    int ms = MaxScroll();
    if (ms <= 0) return true;                       // 内容没超，吞掉滚轮避免误滚列表
    int before = scroll;
    scroll += (delta > 0 ? -3 : 3);
    if (scroll < 0) scroll = 0;
    if (scroll > ms) scroll = ms;
    if (scroll != before) { hoverIdx = -1; }
    return true;
}

// ------------------------------------------------------------------ TextBox
void TextBox::Draw(Gdiplus::Graphics& g, const Theme& t) {
    if (!visible) return;
    bool focus = hwnd && GetFocus() == hwnd;
    // 边框颜色在两个状态之间平滑过渡，聚焦时线宽也稍微加粗
    float k = Anim::Toggle(this, 0, focus || hover, 140);
    float fk = Anim::Toggle(this, 1, focus, 140);
    FillRoundRect(g, r, 8, t.card);
    DrawRoundRect(g, r, 8, MixColor(t.border, t.accent, k), 1.0f + 0.6f * fk);
}

// ------------------------------------------------------------------ ProgressBar
void ProgressBar::Draw(Gdiplus::Graphics& g, const Theme& t) {
    if (!visible) return;
    int h = (std::min)(r.h, 8);
    Rect tr{ r.x, r.y + (r.h - h) / 2, r.w, h };
    FillRoundRect(g, tr, h / 2, Gdiplus::Color(232, 235, 240));
    float target = (std::max)(0.0f, (std::min)(1.0f, value));
    if (target < shown) shown = target;                       // 重置/回退立即跟随
    else shown = Anim::Chase(this, 0, shown, target, 220);    // 前进时平滑追赶，避免数字跳变
    if (shown > 0.001f) {
        int fw = (int)(tr.w * shown);
        if (fw < h) fw = h;
        FillRoundRect(g, Rect{ tr.x, tr.y, fw, tr.h }, h / 2, color);
    }
}

// ------------------------------------------------------------------ TabBar
void TabBar::OnMove(int mx, int my) { mx_ = mx; my_ = my; hover = r.Contains(mx, my); }
void TabBar::OnClick() {
    if (tabs.empty()) return;
    int w = r.w / (int)tabs.size();
    int idx = (mx_ - r.x) / w;
    if (idx < 0 || idx >= (int)tabs.size()) return;
    if (idx != index) { index = idx; if (onChange) onChange(idx); }
}
void TabBar::Draw(Gdiplus::Graphics& g, const Theme& t) {
    if (tabs.empty()) return;
    int n = (int)tabs.size();
    int w = r.w / n;
    for (int i = 0; i < n; i++) {
        Rect ir{ r.x + i * w, r.y, w, r.h };
        bool sel = (i == index);
        float h = Anim::Toggle(this, 10 + i, ir.Contains(mx_, my_) && !sel, 140);
        // PCL 的分类标签：不填充整块底色，选中项用主色文字 + 下方短横线
        if (!sel && h > 0.004f)
            FillRoundRect(g, Rect{ ir.x + 8, ir.y + 7, ir.w - 16, ir.h - 14 }, 7,
                MixColor(Gdiplus::Color(0, 0, 0, 0), t.hover, h));
        DrawTextAt(g, tabs[i], ir, 13, sel ? t.accent : MixColor(t.text2, t.text, h), sel, 1);
        if (sel) {
            Gdiplus::SizeF sz = MeasureText(g, tabs[i], 13, true);
            int tw = (int)sz.Width + 12;
            FillRoundRect(g, Rect{ ir.x + (ir.w - tw) / 2, ir.Bottom() - 4, tw, 2 }, 1, t.accent);
        }
    }
}

// ------------------------------------------------------------------ Page
void Page::Draw(Gdiplus::Graphics& g, const Rect& a, const Theme& t) {
    for (auto& c : ctl) if (c->visible && !c->IsCombo()) c->Draw(g, t);
    for (auto& c : ctl) if (c->visible && c->IsCombo()) c->Draw(g, t);
}
void Page::DrawPopups(Gdiplus::Graphics& g, const Theme& t) {
    // 在页面剪裁解除后调用：弹层浮在所有内容之上且不会被页面边界裁掉
    for (auto& c : ctl)
        if (c->visible && c->enabled && c->IsCombo())
            ((ComboBox*)c.get())->DrawPopup(g, t, area.y, area.Bottom());
}
void Page::Click(int mx, int my) {
    // 1) 命中某个已展开下拉的列表项 -> 选中并收起
    for (auto& c : ctl) {
        if (!c->visible || !c->enabled || !c->IsCombo()) continue;
        ComboBox* cb = (ComboBox*)c.get();
        if (cb->open) {
            int idx = ComboHitIndex(cb, mx, my);
            if (idx >= 0) {
                cb->index = idx;
                cb->open = false;
                cb->hoverIdx = -1;
                if (cb->onChange) cb->onChange(idx);
                return;
            }
        }
    }
    // 2) 是否点在某个下拉框的收起态头部上
    ComboBox* headerHit = nullptr;
    for (auto& c : ctl) {
        if (!c->visible || !c->enabled || !c->IsCombo()) continue;
        ComboBox* cb = (ComboBox*)c.get();
        if (cb->r.Contains(mx, my)) { headerHit = cb; break; }
    }
    // 3) 其余全部收起（保证同一时刻只有一个下拉展开）
    for (auto& c : ctl) {
        if (!c->IsCombo()) continue;
        ComboBox* cb = (ComboBox*)c.get();
        if (cb != headerHit && cb->open) { cb->open = false; cb->hoverIdx = -1; }
    }
    if (headerHit) { headerHit->OnClick(); return; }
    // 4) 其它控件
    for (auto it = ctl.rbegin(); it != ctl.rend(); ++it) {
        auto& c = *it;
        if (!c->visible || !c->enabled) continue;
        if (c->r.Contains(mx, my)) { c->OnClick(); return; }
    }
}
void Page::Move(int mx, int my) {
    lastMx = mx; lastMy = my;
    for (auto& c : ctl) if (c->visible) c->OnMove(mx, my);
}

// ------------------------------------------------------------------ 图片缓存
ImgCache& ImgCache::I() { static ImgCache c; return c; }

void ImgCache::Clear() {
    std::lock_guard<std::mutex> lk(m);
    failed_.clear();
    pending_.clear();
}

void ImgCache::Shutdown() {
    stop_.store(true);
    cv.notify_all();
    for (size_t i = 0; i < workers_.size(); i++) {
        if (workers_[i].joinable()) workers_[i].join();
    }
    workers_.clear();
    {
        std::lock_guard<std::mutex> lk(m);
        map_.clear();          // 释放所有 Bitmap（必须在 GdiplusShutdown 之前）
        failed_.clear();
        pending_.clear();
    }
    {
        std::lock_guard<std::mutex> lk(qm);
        q.clear();
    }
}

std::shared_ptr<Gdiplus::Bitmap> ImgCache::Get(const std::string& url) {
    if (url.empty() || stop_.load()) return nullptr;
    {
        std::lock_guard<std::mutex> lk(m);
        auto it = map_.find(url);
        if (it != map_.end()) return it->second;
        if (pending_.count(url)) return nullptr;
        // 上次失败过：60 秒内不重试，避免每次重绘都去重新拉一张坏图
        auto f = failed_.find(url);
        if (f != failed_.end() && GetTickCount64() - f->second < 60000) return nullptr;
        pending_.insert(url);
        // 缓存上限：翻了很多页后别让内存无限涨
        if (map_.size() > 400) {
            map_.clear();
            failed_.clear();
        }
    }
    // 首次使用时才启动加载线程（懒启动：不搜索就不开线程）
    {
        std::lock_guard<std::mutex> lk(qm);
        if (workers_.empty() && !stop_.load()) {
            for (int i = 0; i < 4; i++) {
                workers_.emplace_back([this] {
                    std::string u;
                    for (;;) {
                        {
                            std::unique_lock<std::mutex> lk(qm);
                            cv.wait(lk, [this] { return stop_.load() || !q.empty(); });
                            if (stop_.load()) break;
                            if (q.empty()) continue;
                            u = q.front(); q.pop_front();
                        }
                        std::vector<uint8_t> bytes;
                        bool got = false;
                        // 退出阶段不再发新请求，直接放弃
                        if (!AppQuitting()) {
                            if (StartsWith(u, "file://"))        // 本地图片（截图缩略图）
                                got = ReadBytes(fs::path(U8ToW(u.substr(7))), bytes);
                            else
                                got = HttpGetBytes(u, bytes, 20000);
                        }
                        auto b = got ? DecodeImageBytes(bytes.data(), bytes.size(), 256) : nullptr;
                        {
                            std::lock_guard<std::mutex> lk(m);
                            if (b) { map_[u] = b; failed_.erase(u); }
                            else { map_[u] = nullptr; failed_[u] = GetTickCount64(); }
                            pending_.erase(u);
                        }
                        if (onLoaded && !AppQuitting()) onLoaded();
                    }
                    ImageDecodeShutdown();     // 线程结束前释放本线程的 COM/WIC
                });
            }
        }
    }
    {
        std::lock_guard<std::mutex> lk(qm);
        if (stop_.load()) { pending_.erase(url); return nullptr; }
        // 新请求放队首：刚搜出来的结果优先加载，比旧的滚动请求更重要
        q.push_front(url);
    }
    cv.notify_one();
    return nullptr;
}

// ------------------------------------------------------------------ Toast
static std::wstring g_toast;
static ULONGLONG g_toastUntil = 0;
static int g_toastMs = 2600;
static HWND g_toastHwnd = nullptr;
void SetToastHwnd(HWND h) { g_toastHwnd = h; }
bool ToastActive() { return !g_toast.empty() && GetTickCount64() <= g_toastUntil; }

void ShowToast(const std::wstring& msg, int ms) {
    g_toast = msg;
    g_toastMs = ms;
    g_toastUntil = GetTickCount64() + ms;
    if (g_toastHwnd) InvalidateRect(g_toastHwnd, nullptr, FALSE);
}

// Esc 立刻收起提示条（不用等它自己淡出）
void HideToast() {
    g_toast.clear();
    if (g_toastHwnd) InvalidateRect(g_toastHwnd, nullptr, FALSE);
}

static void DrawToastContent(Gdiplus::Graphics& g, const Theme& t, const Rect& r, float sz) {
    FillRoundRect(g, r, 10, Gdiplus::Color(38, 40, 48));
    DrawTextAt(g, g_toast, r, sz, Gdiplus::Color(255, 255, 255), false, 1);
}

void DrawToast(Gdiplus::Graphics& g, const Theme& t, int winW, int winH) {
    if (g_toast.empty() || GetTickCount64() > g_toastUntil) return;
    float sz = 13;
    Gdiplus::SizeF m = MeasureText(g, g_toast, sz, false);
    int bw = (int)m.Width + 40, bh = 38;
    ULONGLONG left = g_toastUntil - GetTickCount64();
    // 入场 / 退场各 200ms：透明度 + 轻微上滑
    float age = (float)(g_toastMs - (double)left);
    float ain = (std::max)(0.0f, (std::min)(1.0f, age / 200.0f));
    float aout = (std::max)(0.0f, (std::min)(1.0f, (float)((double)left / 200.0f)));
    float a = (std::min)(ain, aout);
    Rect r{ (winW - bw) / 2, winH - bh - 56 + (int)((1.0f - Anim::Ease(a)) * 14), bw, bh };
    if (Anim::Reduced() || a >= 0.995f) { DrawToastContent(g, t, r, sz); return; }
    // 半透明合成：提示条很小，用一张小离屏图做 alpha，开销可以忽略
    int pw = bw + 8, ph = bh + 8;
    Gdiplus::Bitmap off(pw, ph, PixelFormat32bppARGB);
    {
        Gdiplus::Graphics og(&off);
        og.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        og.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
        DrawToastContent(og, t, Rect{ 2, 2, bw, bh }, sz);
    }
    Gdiplus::ImageAttributes ia;
    Gdiplus::ColorMatrix cm = {
        1, 0, 0, 0, 0,
        0, 1, 0, 0, 0,
        0, 0, 1, 0, 0,
        0, 0, 0, Anim::Ease(a), 0,
        0, 0, 0, 0, 1 };
    ia.SetColorMatrix(&cm);
    g.DrawImage(&off, Gdiplus::Rect(r.x - 2, r.y - 2, pw, ph), 0, 0, pw, ph, Gdiplus::UnitPixel, &ia);
}

// ------------------------------------------------------------------ 模态弹窗
// 半透明遮罩 + 居中卡片，风格与免责声明一致；支持多按钮、回调、倒计时锁定。
namespace Dialog {

struct State {
    bool open = false;
    std::wstring title;
    std::wstring body;
    std::vector<Btn> buttons;
    std::function<void(int)> onClose;
    ULONGLONG start = 0;
    int delayMs = 0;
    std::vector<Rect> btnRects;      // 每帧绘制时刷新，供 HandleClick 命中
    int hover = -1;                  // 当前悬停的按钮下标
};

static State g_state;
static HWND g_dialogHwnd = nullptr;

static Gdiplus::Color BtnColor(BtnKind k) {
    switch (k) {
        case BtnKind::Danger: return Gdiplus::Color(192, 46, 36);
        case BtnKind::Normal: return Gdiplus::Color(243, 246, 249);
        default:              return Gdiplus::Color(0, 120, 215);
    }
}
static Gdiplus::Color BtnHoverColor(BtnKind k) {
    switch (k) {
        case BtnKind::Danger: return Gdiplus::Color(168, 38, 30);
        case BtnKind::Normal: return Gdiplus::Color(232, 236, 241);
        default:              return Gdiplus::Color(0, 103, 192);
    }
}
static Gdiplus::Color BtnTextColor(BtnKind k) {
    return k == BtnKind::Normal ? Gdiplus::Color(60, 66, 78) : Gdiplus::Color(255, 255, 255);
}

void SetHwnd(HWND h) { g_dialogHwnd = h; }

bool IsOpen() { return g_state.open; }

void Show(const std::wstring& title, const std::wstring& body,
    const std::vector<Btn>& buttons, const std::function<void(int)>& onClose, int delayMs) {
    g_state.open = true;
    g_state.title = title;
    g_state.body = body;
    g_state.buttons = buttons;
    g_state.onClose = onClose;
    g_state.delayMs = delayMs;
    g_state.start = GetTickCount64();
    g_state.btnRects.clear();
    g_state.hover = -1;
    if (g_dialogHwnd) InvalidateRect(g_dialogHwnd, nullptr, FALSE);
}

void Close(int tag) {
    if (!g_state.open) return;
    g_state.open = false;
    auto cb = g_state.onClose;
    g_state.onClose = nullptr;
    g_state.btnRects.clear();
    g_state.hover = -1;
    if (g_dialogHwnd) InvalidateRect(g_dialogHwnd, nullptr, FALSE);
    if (cb) cb(tag);
}

void SetHover(int mx, int my) {
    if (!g_state.open) { g_state.hover = -1; return; }
    int nh = -1;
    for (size_t i = 0; i < g_state.btnRects.size(); i++)
        if (g_state.btnRects[i].Contains(mx, my)) { nh = (int)i; break; }
    if (nh != g_state.hover) { g_state.hover = nh; if (g_dialogHwnd) InvalidateRect(g_dialogHwnd, nullptr, FALSE); }
}

bool HandleClick(int mx, int my) {
    if (!g_state.open) return false;
    // 倒计时锁定期间：拦下所有点击（不关闭）
    if (g_state.delayMs > 0 && GetTickCount64() - g_state.start < (ULONGLONG)g_state.delayMs)
        return true;
    for (size_t i = 0; i < g_state.btnRects.size(); i++) {
        if (g_state.btnRects[i].Contains(mx, my)) {
            int tag = (i < g_state.buttons.size()) ? g_state.buttons[i].tag : (int)i;
            Close(tag);
            return true;
        }
    }
    // 点在按钮之外（遮罩上）：不关闭，但消费掉这次点击，避免穿透到下层页面
    return true;
}

void Draw(Gdiplus::Graphics& g, const Theme& t, int lw, int lh) {
    if (!g_state.open) return;
    ULONGLONG elapsed = GetTickCount64() - g_state.start;
    bool locked = g_state.delayMs > 0 && elapsed < (ULONGLONG)g_state.delayMs;

    // 遮罩
    Gdiplus::SolidBrush mask(Gdiplus::Color(150, 0, 0, 0));
    g.FillRectangle(&mask, 0, 0, lw, lh);

    // 卡片尺寸：按正文行数自适应
    float sz = 13.5f;
    int cw = (std::min)(560, lw - 80);
    if (cw < 320) cw = 320;
    // 标题 + 正文 + 按钮 + 留白
    int ch;
    {
        Gdiplus::SizeF tm = MeasureText(g, g_state.body, sz, false);
        int bodyH = (int)(tm.Height + 0.5f) + 8;
        if (bodyH < 40) bodyH = 40;
        ch = 24 + (g_state.title.empty() ? 0 : 44) + bodyH + 72;
        if (ch > lh - 60) ch = lh - 60;
    }
    Rect card{ (lw - cw) / 2, (lh - ch) / 2, cw, ch };
    FillRoundRect(g, card, 14, Gdiplus::Color(255, 255, 255));
    DrawRoundRect(g, card, 14, Gdiplus::Color(224, 228, 235), 1.0f);

    int x = card.x + 32;
    int y = card.y + 26;

    // 标题
    if (!g_state.title.empty()) {
        DrawTextAt(g, g_state.title, Rect{ x, y, card.w - 64, 30 }, 17, Gdiplus::Color(28, 30, 35), true, 0);
        y += 34;
        Gdiplus::SolidBrush line(t.accent);
        g.FillRectangle(&line, x, y, 44, 3);
        y += 14;
    }

    // 正文（居中排版，支持 \n 换行）
    DrawTextAt(g, g_state.body, Rect{ x, y, card.w - 64, card.h - (y - card.y) - 72 },
        sz, Gdiplus::Color(60, 66, 78), false, 1, true, false);

    // 按钮：底部居中，等宽排列
    g_state.btnRects.clear();
    int n = (int)g_state.buttons.size();
    if (n <= 0) n = 1;
    if (n > 3) n = 3;
    int by = card.Bottom() - 58;
    int bw = (std::min)(150, (card.w - 64 - (n - 1) * 12) / n);
    if (bw < 96) bw = 96;
    int totalW = n * bw + (n - 1) * 12;
    int bx = card.x + (card.w - totalW) / 2;
    for (int i = 0; i < n; i++) {
        BtnKind kind = (i < (int)g_state.buttons.size()) ? g_state.buttons[i].kind : BtnKind::Primary;
        Rect br{ bx + i * (bw + 12), by, bw, 40 };
        g_state.btnRects.push_back(br);
        bool hovered = (i == g_state.hover) && !locked;
        Gdiplus::Color fc = locked ? Gdiplus::Color(200, 203, 210)
            : (hovered ? BtnHoverColor(kind) : BtnColor(kind));
        FillRoundRect(g, br, 9, fc);
        std::wstring label = (i < (int)g_state.buttons.size()) ? g_state.buttons[i].text : L"确定";
        DrawTextAt(g, label, br, 14, locked ? Gdiplus::Color(120, 124, 132) : BtnTextColor(kind), true, 1);
    }

    // 倒计时锁定提示（按钮区上方居中）
    if (locked) {
        int remainMs = g_state.delayMs - (int)elapsed;
        if (remainMs < 0) remainMs = 0;
        int remainSec = (remainMs + 999) / 1000;
        DrawTextAt(g, std::to_wstring(remainSec) + L" 秒后可操作",
            Rect{ card.x, by - 28, card.w, 20 }, 12, t.accent, true, 1);
    }
}

} // namespace Dialog
