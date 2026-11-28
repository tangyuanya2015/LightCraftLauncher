#include "pages.h"
#include "settings.h"
#include "terracotta.h"
#include <shellapi.h>
#include <algorithm>

// 陶瓦联机页：通过 HTTP API 与本机陶瓦守护进程交互，不链接其代码。
// UI 明显处标注 "Terracotta | 陶瓦联机" 版权，满足其 AGPL 例外条款。

void MultiplayerPage::ShowHint(const std::wstring& msg, int seconds) {
    hint = msg;
    hintUntil = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
    RequestRepaint();
}

void MultiplayerPage::Build() {
    title = L"联机";
    nameBox = std::make_shared<TextBox>();
    nameBox->value = &playerName;

    roomBox = std::make_shared<TextBox>();
    roomBox->value = &roomCode;

    startBtn = std::make_shared<Button>();
    startBtn->text = L"启动陶瓦"; startBtn->kind = BtnKind::Primary; startBtn->size = 12;

    hostBtn = std::make_shared<Button>();
    hostBtn->text = L"创建房间"; hostBtn->kind = BtnKind::Primary; hostBtn->size = 12;

    joinBtn = std::make_shared<Button>();
    joinBtn->text = L"加入房间"; joinBtn->kind = BtnKind::Normal; joinBtn->size = 12;

    backBtn = std::make_shared<Button>();
    backBtn->text = L"返回主页"; backBtn->kind = BtnKind::Normal; backBtn->size = 12;

    copyBtn = std::make_shared<Button>();
    copyBtn->text = L"复制房间码"; copyBtn->kind = BtnKind::Text; copyBtn->size = 11;

    dlBtn = std::make_shared<Button>();
    dlBtn->text = L"自动下载陶瓦"; dlBtn->kind = BtnKind::Normal; dlBtn->size = 11;

    openBtn = std::make_shared<Button>();
    openBtn->text = L"打开联机目录"; openBtn->kind = BtnKind::Text; openBtn->size = 11;

    statusLabel = std::make_shared<Label>();
    statusLabel->size = 12;
    statusLabel->useTheme = true;

    // roomLabel 改为自绘（房间码区域在卡片内高亮显示），不加入控件列表，
    // 否则会和标题/输入框重叠。
    roomLabel = std::make_shared<Label>();

    Add(nameBox); Add(roomBox);
    Add(startBtn); Add(hostBtn); Add(joinBtn); Add(backBtn);
    Add(copyBtn); Add(dlBtn); Add(openBtn);
    Add(statusLabel);

    startBtn->onClick = [this] {
        if (busy || downloading) return;
        if (!Terracotta::Client::I().IsExePresent()) {
            StartDownload(true);   // 未安装则自动下载，装完自动启动
            return;
        }
        busy = true;
        startBtn->enabled = false;
        ShowHint(L"正在启动陶瓦守护进程…");
        std::thread([this] {
            std::string err;
            bool ok = Terracotta::Client::I().Start(err);
            PostUi([this, ok, err] {
                busy = false;
                startBtn->enabled = true;
                if (ok) {
                    installedVer = Terracotta::Client::I().InstalledVersion();
                    ShowHint(L"陶瓦已就绪，等待状态变为“待机中”");
                    Terracotta::Client::I().StartWatching([this](const Terracotta::Status& s) {
                        ApplyStatus(s);
                    });
                } else {
                    ShowHint(U8ToW(err), 12);
                    PostToast(L"陶瓦启动失败，详见页面提示");
                }
                needsLayout = true;
                RequestRepaint();
            });
        }).detach();
    };

    hostBtn->onClick = [this] {
        if (!Terracotta::Client::I().Alive()) { PostToast(L"请先启动陶瓦"); return; }
        std::string err;
        if (!Terracotta::Client::I().HostRoom(playerName, err)) {
            PostToast(U8ToW(err));
        } else {
            ShowHint(L"已发送开房请求：请先在游戏内开一个“对局域网开放”的世界，否则扫不到游戏端口", 10);
        }
    };

    joinBtn->onClick = [this] {
        if (!Terracotta::Client::I().Alive()) { PostToast(L"请先启动陶瓦"); return; }
        std::string err;
        if (!Terracotta::Client::I().JoinRoom(roomCode, playerName, err)) {
            PostToast(U8ToW(err));
        } else {
            ShowHint(L"正在加入房间 " + U8ToW(roomCode) + L" …");
        }
    };

    backBtn->onClick = [this] {
        std::string err;
        Terracotta::Client::I().BackToIdle(err);
        ShowHint(L"已返回待机");
    };

    copyBtn->onClick = [this] {
        if (status.room.empty()) { PostToast(L"当前没有房间码，请先开房成功"); return; }
        std::wstring w = U8ToW(status.room);
        if (OpenClipboard(MainHwnd())) {
            EmptyClipboard();
            HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, (w.size() + 1) * sizeof(wchar_t));
            if (h) {
                wchar_t* p = (wchar_t*)GlobalLock(h);
                memcpy(p, w.c_str(), (w.size() + 1) * sizeof(wchar_t));
                GlobalUnlock(h);
                SetClipboardData(CF_UNICODETEXT, h);
            }
            CloseClipboard();
            PostToast(L"房间码已复制");
        }
    };

    dlBtn->onClick = [this] { StartDownload(false); };

    openBtn->onClick = [] {
        fs::path dir = Settings::I().GameDirPath() / std::string("tools") / std::string("Terracotta");
        fs::create_directories(dir);
        ShellExecuteW(nullptr, L"open", dir.wstring().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    };
}

void MultiplayerPage::StartDownload(bool autoStartAfter) {
    if (downloading || busy) {
        PostToast(L"陶瓦正忙，请稍候");
        return;
    }
    downloading = true;
    dlBtn->enabled = false;
    ShowHint(L"正在准备下载陶瓦…", 60);

    std::thread([this, autoStartAfter] {
        std::string err;
        bool ok = Terracotta::Client::I().DownloadLatest(err, [this](int pct, const std::string& stage) {
            PostUi([this, pct, stage] {
                ShowHint(U8ToW(stage) + L"  " + std::to_wstring(pct) + L"%", 60);
            });
        });
        PostUi([this, ok, err, autoStartAfter] {
            downloading = false;
            dlBtn->enabled = true;
            if (ok) {
                installedVer = Terracotta::Client::I().InstalledVersion();
                ShowHint(L"陶瓦 " + U8ToW(installedVer) + L" 已安装完成");
                PostToast(L"陶瓦下载安装完成");
                needsLayout = true;
                if (autoStartAfter && startBtn->onClick) startBtn->onClick();
            } else {
                ShowHint(U8ToW(err), 12);
                PostToast(L"陶瓦下载失败，请看页面提示");
            }
            RequestRepaint();
        });
    }).detach();
}

void MultiplayerPage::ApplyStatus(const Terracotta::Status& s) {
    // 轮询线程回调 → 切到 UI 线程更新控件/重绘
    PostUi([this, s] {
        status = s;

        std::wstring st = Terracotta::StateText(s.state);
        if (s.state == Terracotta::State::HostScanning)
            st += L" — 需先在游戏内开“对局域网开放”的世界";
        if (s.state == Terracotta::State::GuestStarting && !s.difficulty.empty())
            st += L"（NAT：" + U8ToW(s.difficulty) + L"）";
        if (s.state == Terracotta::State::GuestOk && !s.url.empty())
            st += L"  地址：" + U8ToW(s.url);
        if (s.state == Terracotta::State::Exception) {
            const wchar_t* reasons[] = {
                L"无法连接房主", L"与房主连接中断", L"加入方 EasyTier 崩溃",
                L"房主 EasyTier 崩溃", L"房主游戏服务器失联", L"协议错误" };
            int t = s.exceptionType;
            st += L"（" + std::wstring(t >= 0 && t < 6 ? reasons[t] : L"未知原因") + L"，请点“返回主页”重试）";
        }
        statusLabel->text = st;
        roomLabel->text = s.room.empty() ? L"" : (L"房间码：" + U8ToW(s.room));
        // 不再清空 hint：开房/加入的操作反馈由超时机制自行消失
        needsLayout = true;
        RequestRepaint();
    });
}

void MultiplayerPage::OnShow() {
    installedVer = Terracotta::Client::I().InstalledVersion();
    Terracotta::Client::I().StartWatching([this](const Terracotta::Status& s) {
        ApplyStatus(s);
    });
}

void MultiplayerPage::Layout(const Rect& a) {
    const int pad = 20;
    const int L = a.x + pad + 14;
    const int R = a.x + a.w - pad - 14;
    const int W = R - L;
    const int top = a.y + pad;

    const int labelW = 62;
    const int inputX = L + labelW + 8;
    const int inputW = (std::max)(120, (std::min)(320, R - inputX - 10));

    nameBox->r = { inputX, top + 76, inputW, 32 };
    roomBox->r = { inputX, top + 116, inputW, 32 };

    int bw = (std::min)(110, (std::max)(78, (W - 20) / 3));
    startBtn->r = { L, top + 160, bw, 32 };
    hostBtn->r  = { L + bw + 10, top + 160, bw, 32 };
    joinBtn->r  = { L + (bw + 10) * 2, top + 160, bw, 32 };
    backBtn->r  = { L, top + 200, bw, 32 };
    copyBtn->r  = { L + bw + 10, top + 200, bw + 20, 32 };

    dlBtn->r   = { R - 150, top + 2, 150, 28 };
    openBtn->r = { R - 150, top + 34, 150, 28 };

    statusLabel->r = { L + 12, top + 304, W - 24, 22 };
    roomLabel->r   = { L + 12, top + 268, W - 24, 30 };
}

void MultiplayerPage::Draw(Gdiplus::Graphics& g, const Rect& a, const Theme& t) {
    const int pad = 20;
    const int L = a.x + pad + 14;
    const int R = a.x + a.w - pad - 14;
    const int W = R - L;
    const int top = a.y + pad;

    FillRoundRect(g, Rect{ a.x + pad, a.y + pad, a.w - pad * 2, a.h - pad * 2 - 4 }, 10, t.card);
    DrawRoundRect(g, Rect{ a.x + pad, a.y + pad, a.w - pad * 2, a.h - pad * 2 - 4 }, 10, t.border, 1.0f);

    // 标题区：左侧标题，右侧工具按钮，互不重叠
    std::wstring ver = Terracotta::Client::I().IsExePresent()
        ? (installedVer.empty() ? L"已安装（版本未知）" : L"已安装 " + U8ToW(installedVer))
        : L"未安装 · 点右上“自动下载陶瓦”一键安装";
    DrawTextAt(g, L"Terracotta", Rect{ L, top + 2, (std::max)(100, W - 170), 26 }, 20, t.accent, true, 0);
    DrawTextAt(g, L"陶瓦联机 · 基于 EasyTier 的 P2P 联机    " + ver,
        Rect{ L, top + 30, (std::max)(100, W - 170), 20 }, 12, t.text2, false, 0);

    FillRoundRect(g, Rect{ L, top + 66, W, 1 }, 0, t.border);

    // 输入行标签与输入框同行，标签右对齐
    DrawTextAt(g, L"玩家名", Rect{ L, top + 80, 62, 26 }, 12, t.text2, false, 1);
    DrawTextAt(g, L"房间码", Rect{ L, top + 120, 62, 26 }, 12, t.text2, false, 1);

    // 状态卡片：房间码始终占位显示，开房成功后高亮
    Rect sr{ L - 6, top + 258, W + 12, 104 };
    FillRoundRect(g, sr, 8, t.bar);
    DrawRoundRect(g, sr, 8, t.border, 1.0f);
    if (status.room.empty()) {
        DrawTextAt(g, L"房间码：—— （开房成功后显示在这里）",
            Rect{ L + 12, top + 268, W - 24, 30 }, 17, t.text3, false, 0);
    } else {
        FillRoundRect(g, Rect{ L + 8, top + 266, (std::min)(W - 16, 420), 34 }, 6, t.accentSoft);
        DrawTextAt(g, L"房间码：" + U8ToW(status.room),
            Rect{ L + 16, top + 268, (std::min)(W - 32, 404), 30 }, 17, t.accent, true, 0);
    }

    std::wstring mem;
    if (status.profiles.empty()) {
        mem = L"成员：暂无（开房成功或加入房间后显示）";
    } else {
        mem = L"成员：" + std::to_wstring(status.profiles.size()) + L"  ";
        for (size_t i = 0; i < status.profiles.size() && i < 3; ++i) {
            std::wstring n = U8ToW(status.profiles[i].name);
            if (n.empty()) n = status.profiles[i].kind == "HOST" ? L"房主" : L"玩家";
            mem += n;
            if (i + 1 < status.profiles.size() && i < 2) mem += L" / ";
        }
        if (status.profiles.size() > 3) mem += L" …";
    }
    DrawTextAt(g, mem, Rect{ L + 12, top + 330, W - 24, 22 }, 11.5f, t.text2, false, 0);

    // 操作反馈（数秒后自动消失）
    if (!hint.empty() && std::chrono::steady_clock::now() < hintUntil)
        DrawTextAt(g, hint, Rect{ L, top + 234, W, 20 }, 11.5f, t.accent, false, 0);

    // 使用说明：窗口较矮时只显示前两条，避免压住底部版权
    int gy = top + 376;
    DrawTextAt(g, L"使用说明", Rect{ L, gy, W, 22 }, 13, t.text, true, 0);
    const wchar_t* tips[] = {
        L"1. 未安装时点“自动下载陶瓦”，装完点“启动陶瓦”，等待状态变为“待机中”。",
        L"2. 房主：先在游戏内开“对局域网开放”的世界，再点“创建房间”，把房间码发给好友。",
        L"3. 好友：填入房间码点“加入房间”，成功后在游戏多人列表加入陶瓦联机大厅或直连地址。",
        L"4. 结束后点“返回主页”；联机基于 P2P，稳定性受双方网络影响。"
    };
    int tipCount = (a.h >= 560) ? 4 : 2;
    for (int i = 0; i < tipCount; ++i)
        DrawTextAt(g, tips[i], Rect{ L, gy + 26 + i * 22, W, 20 }, 11.5f, t.text2, false, 0);

    // AGPL 例外要求的版权标识（UI 明显处）
    DrawTextAt(g, L"Terracotta | 陶瓦联机 · Copyright © burningtnt & contributors · AGPL-3.0-or-later",
        Rect{ L, a.Bottom() - pad - 26, W, 22 }, 10.5f, t.text3, false, 0);

    Page::Draw(g, a, t);
}

void MultiplayerPage::Click(int mx, int my) {
    Page::Click(mx, my);
}

std::shared_ptr<MultiplayerPage> MakeMultiplayerPage() {
    auto p = std::make_shared<MultiplayerPage>();
    p->Build();
    return p;
}
