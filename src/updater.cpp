#include "updater.h"
#include "http.h"
#include "json.h"
#include "ui.h"
#include "pages.h"
#include <windows.h>
#include <wincrypt.h>
#include <shellapi.h>
#include <algorithm>

// ------------------------------------------------------------------ 当前版本
std::string CurrentVersion() {
    // version.txt 与 exe 同目录，更新时由替换脚本一并覆盖，因此能反映真实版本。
    // 版本文本在关于页、自定义页面占位符里每帧都可能用到，按文件时间戳缓存，
    // 只有文件真的被替换才重新读盘。
    static std::string cached;
    static ULONGLONG stamp = 0;
    fs::path f = ExeDir() / L"version.txt";
    WIN32_FILE_ATTRIBUTE_DATA ad;
    ULONGLONG now = 0;
    if (GetFileAttributesExW(f.c_str(), GetFileExInfoStandard, &ad))
        now = (((ULONGLONG)ad.ftLastWriteTime.dwHighDateTime) << 32) |
              (ULONGLONG)ad.ftLastWriteTime.dwLowDateTime;
    if (now && now == stamp && !cached.empty()) return cached;
    std::string result = LIGHTCRAFT_VERSION_STR;
    std::string txt;
    if (ReadText(f, txt)) {
        txt = Trim(txt);
        if (!txt.empty()) result = txt;
    }
    stamp = now;
    cached = result;
    return cached;
}

// ------------------------------------------------------------------ 版本比较
int CompareVersion(const std::string& a, const std::string& b) {
    auto nums = [](const std::string& s) -> std::vector<long long> {
        std::vector<long long> r;
        for (auto& part : Split(s, '.')) {
            // 只取前导数字部分（兼容 "5.0.1-beta" 这种写法）
            long long v = 0;
            int i = 0;
            while (i < (int)part.size() && part[i] >= '0' && part[i] <= '9') {
                v = v * 10 + (part[i] - '0');
                i++;
            }
            r.push_back(v);
        }
        return r;
    };
    std::vector<long long> na = nums(a), nb = nums(b);
    size_t n = (std::max)(na.size(), nb.size());
    for (size_t i = 0; i < n; i++) {
        long long x = i < na.size() ? na[i] : 0;
        long long y = i < nb.size() ? nb[i] : 0;
        if (x != y) return x > y ? 1 : -1;
    }
    return 0;
}

// ------------------------------------------------------------------ 服务端地址
static std::string g_serverBase;   // 空 = 尚未初始化

std::string UpdateServerBase() {
    if (g_serverBase.empty()) {
        g_serverBase = "http://localhost:8899";
        fs::path cfg = RoamingDir() / L"LightCraft" / L"update_server.txt";
        std::string txt;
        if (ReadText(cfg, txt)) {
            txt = Trim(txt);
            while (!txt.empty() && (txt.back() == '/' || txt.back() == '\\')) txt.pop_back();
            if (txt.rfind("http://", 0) == 0 || txt.rfind("https://", 0) == 0)
                g_serverBase = txt;
        }
    }
    return g_serverBase;
}

void SetUpdateServerBase(const std::string& url) {
    g_serverBase = url;
    while (!g_serverBase.empty() && (g_serverBase.back() == '/' || g_serverBase.back() == '\\'))
        g_serverBase.pop_back();
}

// ------------------------------------------------------------------ 拉取更新信息
UpdateInfo FetchUpdateInfo() {
    UpdateInfo info;
    HttpResponse resp = HttpGet(UpdateServerBase() + "/api/check_update", 8000);
    if (!resp.Ok()) return info;              // 网络失败 → reachable=false
    info.reachable = true;

    std::string err;
    Json j = Json::Parse(resp.body, &err);
    if (j.type != Json::OBJ) return info;

    std::string latest = j.S("version");
    if (latest.empty()) return info;

    info.latestVersion = latest;
    info.force = j.B("force", false);
    info.minVersion = j.S("minVersion");
    info.url = j.S("url");
    info.sha256 = j.S("sha256");
    if (const Json* cl = j.Find("changelog")) {
        info.changelog = cl->StrArray();
    }

    const std::string cur = CurrentVersion();
    info.hasUpdate = CompareVersion(latest, cur) > 0;
    // 低于最低允许版本时强制更新（即使版本号看起来不是最新）
    if (!info.minVersion.empty() && CompareVersion(cur, info.minVersion) < 0) {
        info.hasUpdate = true;
        info.force = true;
    }
    // 服务端直接标记 force 时，即使版本号相同也要求更新
    if (info.force && CompareVersion(latest, cur) >= 0)
        info.hasUpdate = true;
    return info;
}

// ------------------------------------------------------------------ 后台检查
void CheckUpdateAsync(const std::function<void(const UpdateInfo&)>& onResult) {
    RunAsync([onResult]() {
        if (onResult) onResult(FetchUpdateInfo());
    });
}

// ------------------------------------------------------------------ SHA256（Windows CryptoAPI）
static std::string FileSha256(const fs::path& p) {
    HCRYPTPROV hProv = 0;
    HCRYPTHASH hHash = 0;
    std::string result;
    if (!CryptAcquireContextW(&hProv, nullptr, nullptr, PROV_RSA_AES, CRYPT_VERIFYCONTEXT))
        return "";
    if (!CryptCreateHash(hProv, CALG_SHA_256, 0, 0, &hHash)) {
        CryptReleaseContext(hProv, 0);
        return "";
    }
    FILE* f = _wfopen(p.c_str(), L"rb");
    if (!f) {
        CryptDestroyHash(hHash);
        CryptReleaseContext(hProv, 0);
        return "";
    }
    unsigned char buf[65536];
    size_t n;
    bool ok = true;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
        if (!CryptHashData(hHash, buf, (DWORD)n, 0)) { ok = false; break; }
    }
    fclose(f);
    BYTE hash[32] = { 0 };
    DWORD len = 32;
    if (ok && CryptGetHashParam(hHash, HP_HASHVAL, hash, &len, 0) && len == 32) {
        static const char* HEX = "0123456789abcdef";
        result.resize(64);
        for (int i = 0; i < 32; ++i) {
            result[i * 2] = HEX[hash[i] >> 4];
            result[i * 2 + 1] = HEX[hash[i] & 15];
        }
    }
    CryptDestroyHash(hHash);
    CryptReleaseContext(hProv, 0);
    return result;
}

// 宽字符 → 系统 ANSI（bat 脚本在 cmd 默认代码页下执行，中文路径需要 ANSI）
static std::string WToAnsi(const std::wstring& w) {
    int n = WideCharToMultiByte(CP_ACP, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s((size_t)(n > 0 ? n : 0), '\0');
    if (n > 0) WideCharToMultiByte(CP_ACP, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}

// ------------------------------------------------------------------ 下载
void DownloadAndApplyUpdate(const UpdateInfo& info,
    const std::function<void(uint64_t, uint64_t)>& onProgress,
    const std::function<void(bool, const std::wstring&)>& onDone) {

    RunAsync([info, onProgress, onDone]() {
        if (info.url.empty()) {
            if (onDone) onDone(false, L"下载地址为空");
            return;
        }
        fs::path dir = ExeDir();
        fs::path tmp = dir / L"LightCraftLauncher.exe.new";
        RemovePath(tmp);

        bool ok = HttpDownload(info.url, tmp, onProgress, nullptr, 180000);
        if (!ok || !FileExists(tmp) || FileSize(tmp) < 64 * 1024) {
            RemovePath(tmp);
            if (onDone) onDone(false, L"下载失败或文件过小，请检查网络后重试");
            return;
        }

        // 校验 SHA256（服务端留空时跳过）
        if (!info.sha256.empty()) {
            std::string want = info.sha256;
            std::transform(want.begin(), want.end(), want.begin(), ::tolower);
            std::string got = FileSha256(tmp);
            if (got.empty()) {
                RemovePath(tmp);
                if (onDone) onDone(false, L"无法计算下载文件的 SHA256");
                return;
            }
            if (got != want) {
                RemovePath(tmp);
                if (onDone) onDone(false, L"校验失败：文件哈希与服务端不一致，已删除损坏文件");
                return;
            }
        }
        // 把新版本号暂存为 version.txt.new，替换脚本会一并覆盖 version.txt。
        // 这样更新后 CurrentVersion() 才能读到新版本，不再重复提示同一版本。
        if (!info.latestVersion.empty()) {
            WriteText(dir / L"version.txt.new", info.latestVersion);
        }
        if (onDone) onDone(true, L"");
    });
}

// ------------------------------------------------------------------ 替换并重启
void InstallUpdate() {
    fs::path dir = ExeDir();
    fs::path exe = dir / L"LightCraftLauncher.exe";
    fs::path tmp = dir / L"LightCraftLauncher.exe.new";
    if (!FileExists(tmp)) {
        ShowToast(L"更新包不存在，请重新下载");
        return;
    }

    fs::path bat = dir / L"update_replace.bat";
    fs::path verNew = dir / L"version.txt.new";
    fs::path ver = dir / L"version.txt";
    std::wstring e = exe.wstring(), t = tmp.wstring();
    std::wstring vnew = verNew.wstring(), v = ver.wstring();
    std::wstring content =
        L"@echo off\r\n"
        L"set /a n=0\r\n"
        L":wait\r\n"
        L"tasklist /FI \"IMAGENAME eq LightCraftLauncher.exe\" 2>NUL | find /I \"LightCraftLauncher.exe\" >NUL\r\n"
        L"if errorlevel 1 goto replace\r\n"
        L"set /a n+=1\r\n"
        L"if %n% GEQ 60 goto replace\r\n"
        L"timeout /t 1 /nobreak >nul\r\n"
        L"goto wait\r\n"
        L":replace\r\n"
        L"copy /Y \"" + t + L"\" \"" + e + L"\" >nul\r\n"
        L"if errorlevel 1 goto fail\r\n"
        L"del \"" + t + L"\" >nul\r\n"
        // 同步替换版本号文件，让更新后当前版本真正提升
        L"if exist \"" + vnew + L"\" copy /Y \"" + vnew + L"\" \"" + v + L"\" >nul\r\n"
        L"if exist \"" + vnew + L"\" del \"" + vnew + L"\" >nul\r\n"
        L"start \"\" \"" + e + L"\"\r\n"
        L"del \"%~f0\" >nul\r\n"
        L"exit /b 0\r\n"
        L":fail\r\n"
        L"echo Update failed. Please manually copy LightCraftLauncher.exe.new over LightCraftLauncher.exe.\r\n"
        L"pause\r\n";
    WriteText(bat, WToAnsi(content));
    ShellExecuteW(nullptr, L"open", bat.wstring().c_str(), nullptr, nullptr, SW_HIDE);
    PostQuitMessage(0);
}

// ------------------------------------------------------------------ 更新弹窗
void ShowUpdateDialog(const UpdateInfo& info) {
    PostUi([info]() {
        std::wstring body;
        body += L"发现新版本 v" + U8ToW(info.latestVersion) + L"\n";
        body += L"当前版本 v" + U8ToW(CurrentVersion()) + L"\n\n";
        if (!info.changelog.empty()) {
            body += L"更新内容：\n";
            for (auto& line : info.changelog) {
                body += L"· " + U8ToW(line) + L"\n";
            }
        }
        if (info.force) body += L"\n（此版本为强制更新）";

        std::vector<Dialog::Btn> buttons;
        Dialog::Btn btn;
        btn.text = L"立即更新";
        btn.kind = Dialog::BtnKind::Primary;
        btn.tag = 1;
        buttons.push_back(btn);
        if (!info.force) {
            btn.text = L"稍后再说";
            btn.kind = Dialog::BtnKind::Normal;
            btn.tag = 2;
            buttons.push_back(btn);
        }

        Dialog::Show(L"发现新版本", body, buttons, [info](int tag) {
            if (tag != 1) return;

            // 下载进度：每 10% 提示一次，避免频繁刷新
            int lastStep = -1;
            DownloadAndApplyUpdate(info,
                [&lastStep](uint64_t done, uint64_t total) {
                    int pct = total > 0 ? (int)(done * 100 / total) : 0;
                    if (pct >= 100) pct = 99;
                    int step = pct / 10;
                    if (step != lastStep) {
                        lastStep = step;
                        PostUi([pct]() {
                            ShowToast(L"正在下载更新 " + std::to_wstring(pct) + L"%");
                        });
                    }
                },
                [](bool ok, const std::wstring& err) {
                    PostUi([ok, err]() {
                        if (!ok) {
                            std::vector<Dialog::Btn> bs;
                            Dialog::Btn b;
                            b.text = L"知道了";
                            b.kind = Dialog::BtnKind::Normal;
                            b.tag = 0;
                            bs.push_back(b);
                            Dialog::Show(L"更新失败", err.empty() ? L"下载失败，请稍后重试" : err, bs, nullptr);
                            return;
                        }
                        std::vector<Dialog::Btn> bs;
                        Dialog::Btn b;
                        b.text = L"重启并安装";
                        b.kind = Dialog::BtnKind::Primary;
                        b.tag = 1;
                        bs.push_back(b);
                        b.text = L"取消";
                        b.kind = Dialog::BtnKind::Normal;
                        b.tag = 2;
                        bs.push_back(b);
                        Dialog::Show(L"更新已下载",
                            L"新版本已下载并校验通过。点击“重启并安装”后，启动器将退出并完成替换。",
                            bs, [](int t) {
                                if (t == 1) InstallUpdate();
                            });
                    });
                });
        });
    });
}
