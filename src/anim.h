#pragma once
#include "common.h"
#include <gdiplus.h>

// ------------------------------------------------------------------ UI 动画
// 设计目标：有动感，但不吃掉 CPU。
//  1) 所有动画都基于时间戳采样（GetTickCount64），没有专门的动画线程；
//  2) 只有在真的有动画在跑时才需要重绘，静止时 Active() 返回 false，零开销；
//  3) 自适应降级：绘制耗时变高时自动放大帧间隔、跳过昂贵的半透明合成。
struct Anim {
    // 缓动曲线（easeOutCubic，起步快、收尾稳）
    static float Ease(float t);

    // 0/1 类过渡（悬停、展开/收起等）：目标值变化时自动从当前值起补间
    static float Toggle(const void* owner, int slot, bool target, int durMs = 150);

    // 数值追赶：把 cur 平滑推向 target，返回新值（新值由调用方保存）
    static float Chase(const void* owner, int slot, float cur, float target, int durMs = 200);

    // 一次性事件（点击反馈、切换出现等）：触发后取值从 0 走到 1，之后固定为 1
    static void  Trigger(const void* owner, int slot, int durMs);
    static float Once(const void* owner, int slot);

    // 每帧调用一次：清理已完成条目
    static void  Tick();
    static bool  Active();
    static void  Clear();

    // 持续动画"续命"：某些动画不适合用补间表示（比如加载中的脉动圆点，
    // 相位来自 GetTickCount64）。绘制时调用 KeepAlive(ms)，就能让渲染循环在
    // 这段时间内保持刷新；停了不再续，画面自然回到零重绘。
    static void  KeepAlive(int ms = 300);
    static bool  KeepAliveActive();

    // ---- 性能自适应 ----
    static void  FrameCost(float ms);   // 上报一次完整绘制的耗时（ms）
    static int   FrameDelayMs();        // 建议的帧间隔（16ms 或降级到 32ms）
    static bool  Reduced();             // 是否处于降级模式（跳过半透明合成等贵操作）
};

// 颜色线性插值（t: 0=a，1=b）
Gdiplus::Color MixColor(Gdiplus::Color a, Gdiplus::Color b, float t);
