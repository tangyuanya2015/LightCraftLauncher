#include "anim.h"

// key 组成：控件指针（用户态地址不会用到最高位）+ 用途编号，
// 这样一次 map 查找就能取到任意控件任意用途的动画状态。
struct AnimEntry {
    float from = 0, to = 0;
    ULONGLONG start = 0;
    int dur = 0;
    bool once = false;
};

static std::map<uint64_t, AnimEntry>* g_map = nullptr;
static std::map<uint64_t, AnimEntry>& M() {
    if (!g_map) g_map = new std::map<uint64_t, AnimEntry>();
    return *g_map;
}
// 已跑完的 Toggle/Chase 动画的"最终值"。
// 必须记住它：否则动画条目被 Tick 回收后，下一帧 Toggle 会当成"从没动画过"，
// 以 from=0 重新起一段动画 —— 表现为悬停高亮/下拉弹层无限反复重播（界面"蹦迪"），
// 而且 Active() 永远为真，静止时也在满帧重绘。
static std::map<uint64_t, float>* g_rest = nullptr;
static std::map<uint64_t, float>& R() {
    if (!g_rest) g_rest = new std::map<uint64_t, float>();
    return *g_rest;
}
// 用惰性单例 + 永不释放，避免静态对象析构顺序带来的崩溃
static uint64_t Key(const void* o, int slot) {
    return ((uint64_t)(uintptr_t)o & (uint64_t)0x000FFFFFFFFFFFFFULL) | ((uint64_t)(slot & 0xF) << 52);
}

float Anim::Ease(float t) {
    if (t <= 0) return 0;
    if (t >= 1) return 1;
    float u = 1 - t;
    return 1 - u * u * u;
}

static float Sample(const AnimEntry& e, ULONGLONG now) {
    if (e.dur <= 0) return e.to;
    ULONGLONG el = now - e.start;
    if (el >= (ULONGLONG)e.dur) return e.to;
    float t = (float)((double)el / e.dur);
    return e.from + (e.to - e.from) * Anim::Ease(t);
}
static bool Finished(const AnimEntry& e, ULONGLONG now) {
    return e.dur <= 0 || (now - e.start) >= (ULONGLONG)e.dur;
}

void Anim::Tick() {
    auto& m = M();
    if (m.empty()) return;
    ULONGLONG now = GetTickCount64();
    for (auto it = m.begin(); it != m.end(); ) {
        if (Finished(it->second, now)) {
            // 一次性事件（点击反馈等）直接删除：Once 查不到时返回 1，语义就是"已结束"
            if (!it->second.once) {
                R()[it->first] = it->second.to;
                // 上限保护：控件销毁后地址可能被新控件复用，表太大时整体作废。
                // 清掉后最坏情况是某个控件多播一次淡入，不会反复重播。
                if (R().size() > 600) R().clear();
            }
            it = m.erase(it);
        } else {
            ++it;
        }
    }
}

bool Anim::Active() {
    // Tick 已经被 main.cpp 每帧调用过；这里只判断是否还在地图里有条目
    return !M().empty();
}

static ULONGLONG g_keepUntil = 0;

void Anim::KeepAlive(int ms) {
    ULONGLONG now = GetTickCount64();
    ULONGLONG until = now + (ULONGLONG)(ms < 0 ? 0 : ms);
    if (until > g_keepUntil) g_keepUntil = until;   // 只延不缩，多个调用点互不打断
}

bool Anim::KeepAliveActive() {
    return g_keepUntil != 0 && GetTickCount64() < g_keepUntil;
}

void Anim::Clear() { M().clear(); R().clear(); }

float Anim::Toggle(const void* owner, int slot, bool target, int durMs) {
    if (!owner) return target ? 1.f : 0.f;
    ULONGLONG now = GetTickCount64();
    auto& m = M();
    uint64_t k = Key(owner, slot);
    auto it = m.find(k);
    float want = target ? 1.f : 0.f;
    if (it == m.end()) {
        // 没有正在跑的动画：先看上一次是不是已经停在这个值上了。
        // 是 -> 直接返回，不再起新动画（这是静止时零重绘的关键）；
        // 否 -> 从"上次停下的值"补间到目标，保证悬停退出时也是平滑淡出。
        auto r = R().find(k);
        float last = (r == R().end()) ? (target ? 0.f : 0.f) : r->second;
        if (last == want) return want;
        AnimEntry e;
        e.from = last; e.to = want; e.start = now; e.dur = durMs; e.once = false;
        m[k] = e;
        R().erase(k);
        return Sample(e, now);
    }
    AnimEntry& e = it->second;
    if (e.to != want) {
        e.from = Sample(e, now);
        e.to = want;
        e.start = now;
        e.dur = durMs;
    }
    return Sample(e, now);
}

float Anim::Chase(const void* owner, int slot, float cur, float target, int durMs) {
    if (!owner) return target;
    ULONGLONG now = GetTickCount64();
    auto& m = M();
    uint64_t k = Key(owner, slot);
    auto it = m.find(k);
    if (it == m.end()) {
        if (cur == target) return cur;
        AnimEntry e;
        e.from = cur; e.to = target; e.start = now; e.dur = durMs; e.once = false;
        m[k] = e;
        return Sample(e, now);
    }
    AnimEntry& e = it->second;
    if (e.to != target) {
        e.from = cur;
        e.to = target;
        e.start = now;
        e.dur = durMs;
    }
    return Sample(e, now);
}

void Anim::Trigger(const void* owner, int slot, int durMs) {
    if (!owner) return;
    AnimEntry e;
    e.from = 0; e.to = 1; e.start = GetTickCount64(); e.dur = durMs; e.once = true;
    M()[Key(owner, slot)] = e;
}

float Anim::Once(const void* owner, int slot) {
    if (!owner) return 1.f;
    auto& m = M();
    auto it = m.find(Key(owner, slot));
    if (it == m.end()) return 1.f;
    return Sample(it->second, GetTickCount64());
}

// ------------------------------------------------------------------ 性能自适应
static float g_costEma = 6.0f;    // 绘制耗时滑动平均（ms）

void Anim::FrameCost(float ms) {
    if (ms < 0) ms = 0;
    if (ms > 200) ms = 200;
    g_costEma = g_costEma * 0.75f + ms * 0.25f;
}
int Anim::FrameDelayMs() {
    return g_costEma > 22.0f ? 32 : 16;
}
bool Anim::Reduced() {
    return g_costEma > 28.0f;
}

Gdiplus::Color MixColor(Gdiplus::Color a, Gdiplus::Color b, float t) {
    if (t <= 0) return a;
    if (t >= 1) return b;
    int r = (int)(a.GetR() + (b.GetR() - a.GetR()) * t);
    int g = (int)(a.GetG() + (b.GetG() - a.GetG()) * t);
    int bl = (int)(a.GetB() + (b.GetB() - a.GetB()) * t);
    int al = (int)(a.GetAlpha() + (b.GetAlpha() - a.GetAlpha()) * t);
    return Gdiplus::Color((BYTE)al, (BYTE)r, (BYTE)g, (BYTE)bl);
}
