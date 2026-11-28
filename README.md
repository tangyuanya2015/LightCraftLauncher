# LightCraft Launcher

一个用 **C++ / Win32 / GDI+** 从零编写的 **Minecraft Java 版启动器**，界面风格模仿 PCL（Plain Craft Launcher）。
不依赖 Qt / MFC / .NET，只有一个 exe（静态链接后），无需运行时。

导航结构（基于 PCL 扩展）：**启动 / 下载 / 更多 / 联机 / 设置** 五个大标签；
「下载」下分 **游戏本体 · 加载器 · Mod · 整合包 · 光影 · 材质包**，「更多」下分 **版本隔离 · 存档 · 截图 · 日志 · 关于 · Java 管理 · 服务器**，「联机」接入 **Terracotta | 陶瓦联机**（基于 EasyTier 的 P2P 联机）。

> 陶瓦联机：在「联机」页点 **自动下载陶瓦** 即可一键下载最新版（GitHub API 查版本 → ghfast.top / gh-proxy.com 镜像优先 → 自写 gzip+tar 解包 → 安装 terracotta.exe 与 VC 运行库到 `<游戏目录>/tools/Terracotta/`）；首次点「启动陶瓦」若未安装也会自动下载后再启动。启动器本身未打包陶瓦二进制，通过官方 HTTP API 与之交互，遵守其 AGPL 例外条款。

> **设置 API（插件接口）**：全部设置项已做成可编程 API，支持 C++ 类型化读写、动态 key、批量 JSON、变更订阅、插件命名空间，以及本地 HTTP（127.0.0.1:18990）、IPC 文件、命令行三种跨语言入口。完整文档见 [`docs/SETTINGS_API.md`](docs/SETTINGS_API.md)，示例见 [`examples/plugin_settings_demo.cpp`](examples/plugin_settings_demo.cpp)。
>
> **自定义主页（USGUI）**：首次启动自动在 exe 旁创建 `USGUI/` 目录并放入示例 `示例.xaml`。把符合 PCL 自定义主页语法的 `.xaml` 放进去，导航栏会自动出现「自定义页面」分组；文件增删改每 3 秒自动检测，无需重启。语法与事件（打开网页 / 启动游戏 / 复制文本 / 切换页面 / 修改变量等）见 [`docs/USGUI_API.md`](docs/USGUI_API.md)。

---

## 一、功能一览

| 模块 | 说明 |
|------|------|
| **启动** | 版式对齐 PCL：**左侧「版本选择」列表**（版本图标 / 类型 / 隔离状态，双击直接启动） + 右侧「当前版本 / 启动设置 / 快捷操作」三张卡片；玩家名、内存 / Java 概览、大号启动按钮、删除版本、打开游戏 / Mod 目录、版本隔离开关、8 个常用入口 |
| **游戏下载** | 拉取 Mojang **官方版本清单**，正式版 / 快照 / 远古版 分页，自动下载 client jar、全部 libraries、native 动态库、assets 资源 |
| **加载器** | 一键安装 **Fabric / Quilt / Forge / NeoForge**（Fabric/Quilt 走官方 Meta，Forge/NeoForge 跑官方 Installer） |
| **Mod 下载** | 连接 **Modrinth 官方 API**，关键词搜索、加载器与游戏版本筛选、图标、下载量、多版本选择、一键装进 `mods/` |
| **整合包** | Modrinth `.mrpack` 一键安装：自动解压 overrides、拉取全部文件、自动安装对应加载器，**每个整合包独立目录** |
| **版本隔离** | 每个版本可拥有自己的存档 / Mod / 配置 / 材质包 / 光影目录；支持全局默认开关、单版本强制开关、已有数据在「公共目录 ↔ 版本目录」之间双向迁移（移动或复制） |
| **光影 / 材质包** | 同样是 Modrinth 搜索，分别装进 `shaderpacks/` 与 `resourcepacks/`（可指定装到公共目录或某个版本） |
| **更多 · 存档** | 汇总公共目录与所有隔离版本 / 整合包实例的 `saves`，按修改时间排序；一键打开、**备份到 `backups/saves`**、删除（带确认） |
| **更多 · 截图** | 汇总所有 `screenshots`，**缩略图网格**（本地图片走 WIC 解码），点一下选中、再点打开原图，支持删除 |
| **更多 · 日志** | 汇总所有 `logs`，左侧文件列表 + 右侧正文查看器，自动滚到末尾，WARN/ERROR/Exception 高亮，可跳末尾 |
| **更多 · 关于** | 版本信息、快捷键表、致谢与声明，附打开配置 / 游戏 / 日志目录 |
| **更多 · Java 管理** | 列出本机所有 Java（系统安装 + 自动下载的运行时），一键下载缺失的 Java 8 / 17 / 21（Adoptium Temurin）、删除运行时 |
| **更多 · 服务器** | 读取游戏 `servers.dat`（gzip + NBT），增删服务器，选中后**「启动并连接」**——启动对应版本后自动连入该服务器 |
| **自动补 Java** | 启动时若检测不到满足版本要求的 Java，会**自动从 Adoptium 下载对应 JDK**（解压到 `<游戏目录>/runtime/`）再继续启动；可在设置里关闭 |
| **设置** | 分 **常规 / 外观 / 性能 / 网络 / 高级** 五类，任何窗口高度都不需要滚动：游戏目录、Java 路径（自动探测全部 JDK）、内存、窗口尺寸 / 全屏、离线玩家名、下载源（官方 / BMCLAPI 镜像，失败自动回退）、下载线程（并发文件数）、大文件分片数、**主题色块实时预览**、界面缩放、额外 JVM 参数、启动后最小化、版本隔离总开关 |

### 技术要点（全部自己实现，无第三方库）

- **HTTP**：WinHTTP 封装，支持 HTTPS、系统代理、进度回调、重试、镜像回退、多文件并发下载
- **多线程加速**：大文件（≥ 6 MB）会先单连接测速，**速度低于 2.5 MB/s 时自动切成多段并行续传**（HTTP Range），
  单连接本来就跑满带宽时不会分片，避免无谓开销；分片被 CDN 限流（429）会自动记住该主机、降级为单连接续传
- **ZIP**：自己写的 **DEFLATE 解码器**（固定/动态 Huffman、Stored 块）+ ZIP 目录解析 + ZIP64，用于解压整合包与 native 库、以及解压自动下载的 JDK
- **NBT / gzip**：自写极简 NBT 读取与写出、gzip 解压（DEFLATE 裸流）与「stored 块」压缩，用于读写 `servers.dat` 服务器列表
- **JSON**：自己写的 UTF-8 JSON 解析器（含 \u 代理对处理）
- **UI**：GDI+ 全自绘，对齐 PCL 2 的版式——浅色标题栏 + **文字标签导航（选中项主色文字 + 滑动短横线）**、
  左侧「版本选择」栏、白色圆角卡片、底部状态条、Toast 提示、高 DPI 适配；
  列表带细滚动条、空/加载态有居中提示（加载中是脉动动画），下拉框支持占位提示；
  动画基于时间戳采样 + 自适应降帧，静止时零重绘
- **启动**：完整的版本继承链合并（`inheritsFrom`）、`arguments.jvm/game` 规则求值、`${}` 占位符替换、legacy `minecraftArguments` 兼容、自动挑选符合要求的 Java 版本
- **版本隔离**：把 `gameDir` 指向 `versions/<版本目录>`，使存档 / Mod / 配置 / 材质包 / 光影 / 截图 / 日志全部随版本走；迁移时用 `fs::rename` 优先（同盘秒级），跨盘自动降级为「递归复制 + 删除源」
- **图标与免责声明**：exe 内置多尺寸图标（`launcher.ico` 经 `app.rc` + windres 编译进 `app_res.o`）；首次启动强制显示 10 秒免责声明（覆盖层，无法跳过），确认后写入设置不再弹出

---

## 二、目录结构

```
LightCraft-Launcher/
├─ src/
│  ├─ common.h/.cpp     字符串/编码/文件/注册表/线程工具
│  ├─ json.h/.cpp       JSON 解析器
│  ├─ http.h/.cpp       WinHTTP 客户端（多文件并发 + 大文件自适应分片并行下载）
│  ├─ zip.h/.cpp        DEFLATE 解码 + ZIP 读取 + 解压
│  ├─ tasks.h/.cpp      后台任务中心（线程池 + 进度）
│  ├─ settings.h/.cpp   设置持久化（%APPDATA%\LightCraft\settings.json）
│  ├─ app.rc            图标 + 版本信息资源（windres 编译）
│  ├─ launcher.ico      启动器图标（多尺寸 PNG 内嵌）
│  ├─ isolation.h/.cpp  版本隔离：状态配置、目录解析、数据统计、双向迁移
│  ├─ minecraft.h/.cpp  Java 探测 / 版本清单 / 安装 / 加载器 / 启动
│  ├─ modrinth.h/.cpp   Modrinth 搜索与安装（Mod/整合包/光影/材质）
│  ├─ fscompat.h        std::filesystem 兼容层（老编译器无 <filesystem> 时启用）
│  ├─ ui.h/.cpp         GDI+ 控件与主题
│  ├─ pages.h/.cpp      启动 / 下载 / 加载器 / Mod / 整合包 / 隔离 / 设置
│  ├─ toolpages.cpp     更多：存档 / 截图 / 日志 / 关于
│  └─ main.cpp          窗口外壳、标题栏导航、版本选择栏、消息循环
├─ build.bat            一键编译（自动搜索 g++）
└─ README.md
```

---

## 三、编译

### 方式 A：已有编译器（推荐）

直接双击 **`build.bat`**。脚本会依次在 `PATH`、`D:\Dev-Cpp\MinGW64`、`C:\Dev-Cpp\MinGW64`、`C:\msys64\mingw64`、`C:\msys64\ucrt64`、`C:\msys64\clang64`、`C:\mingw64`、`C:\TDM-GCC-64` 里找 `g++`，并自动决定用哪个 C++ 标准：

| 编译器 | 采用标准 | 文件系统实现 |
|---|---|---|
| GCC ≥ 8 / MSVC 2017+ | `-std=c++17` | 标准库 `<filesystem>` |
| **Dev-C++ 自带 TDM-GCC 4.9** | `-std=gnu++14` | 自带 `src\fscompat.h`（Win32 实现） |

> Dev-C++ 自带的编译器是 2014 年的 TDM-GCC 4.9.2，既不支持 `-std=c++17` 也没有 `<filesystem>`。
> 为此新增了 `src\fscompat.h`：用纯 Win32 API 实现了项目用到的 `fs::path` / `directory_iterator` /
> `copy` / `remove_all` 等接口，行为与 Windows 上的 `std::filesystem` 一致。
> 换用新编译器时会自动切回标准库，无需改动代码。

已在 Dev-C++ 6.x 自带的 TDM-GCC 4.9.2 上完成编译与运行验证。

### 方式 B：还没有编译器

```powershell
winget install -e --id MSYS2.MSYS2
# 装完后打开 MSYS2 MINGW64 终端：
pacman -S --noconfirm mingw-w64-x86_64-gcc
```

国内网络装不上时可改用清华 / 科大开源镜像源。

### 手动命令

```bat
g++ -std=gnu++14 -O2 -mwindows -Wall -fpermissive -finput-charset=UTF-8 -fexec-charset=UTF-8 ^
    -D_WIN32_WINNT=0x0601 -DWINVER=0x0601 -D_CRT_SECURE_NO_WARNINGS ^
    src\*.cpp -o LightCraftLauncher.exe ^
    -lgdiplus -lwinhttp -lshlwapi -lcomdlg32 -lole32 ^
    -lshell32 -lgdi32 -luser32 -lcomctl32 -loleaut32 -lwinmm -lmsimg32 ^
    -static-libgcc -static-libstdc++

rem GCC >= 8 时把 -std=gnu++14 换成 -std=c++17 即可
```

产物：`LightCraftLauncher.exe`

---

## 四、使用说明

1. 首次打开会弹出的是**首页**。先去 **游戏下载** 装一个原版（例如 1.20.1），底部状态栏会显示下载进度。
2. 想玩 Mod：到 **加载器** 页面装 Fabric / Forge（会自动先装对应原版），再回到 **Mod 下载** 搜索安装。
3. 想玩整合包：**整合包** 页面搜索 → 选版本 → 安装。整合包会装到 `<游戏目录>\instances\<名称>\`，与本体隔离，互不干扰。
4. 光影 / 材质包分别在同名页面安装，装完在游戏内选项里启用。
5. **设置** 里可改主题颜色、内存、Java、下载源等，改动即时保存。
6. **没装 Java？** 不用管——点启动时若检测不到 Java，会**自动下载**合适版本并继续启动；也可以在「更多 · Java 管理」里手动下载 / 删除 Java。
7. **连服务器**：到「更多 · 服务器」，添加服务器地址（或读游戏内已存的 `servers.dat`），选好版本点「启动并连接」。

### 快捷键

| 按键 | 作用 |
|---|---|
| `Enter` | 首页直接启动当前选中的版本（有下拉展开时先收起下拉） |
| `Esc` | 收起展开的下拉 / 关掉提示条 |
| `Ctrl + F` | 跳到 Mod、整合包页的搜索框（并全选已输入的内容） |
| 双击版本 | 在左侧「版本选择」里双击版本行 = 选中并直接启动 |

### 版本隔离怎么用

- **总开关**：设置页底部「版本隔离：各版本使用独立的存档 / Mod 目录」，或「版本隔离」页上方的复选框。开启后**新安装的版本**自动隔离。
- **单个版本**：首页选中版本后点「隔离：开 / 关」按钮，或到「版本隔离」页选中版本后点「开启隔离 / 关闭隔离 / 跟随全局」。单版本设置优先级高于总开关。
- **迁移已有数据**：在「版本隔离」页选中版本，用
  - `公共 → 版本（移动）`：把公共目录里的存档、Mod、配置等搬进该版本目录；
  - `公共 → 版本（复制）`：复制一份，公共目录仍保留（更安全，但多占空间）；
  - `版本 → 公共（移动/复制）`：反向操作，用于取消隔离后把数据放回公共目录。
  - 迁移范围：`saves`、`mods`、`config`、`resourcepacks`、`shaderpacks`、`schematics`、`screenshots`、`scripts`、`kubejs`、`backups`、`server-resource-packs`、`logs`、`crash-reports`，以及 `options.txt`、`servers.dat` 等 10 个设置文件。目标位置已存在的同名内容会保留不动。
- **Mod / 光影 / 材质包装到哪**：这三个页面顶部多了「安装到」下拉框，可选「公共目录」或任意一个版本 / 整合包，装之前右侧详情面板会显示完整目标路径。
- **整合包**：始终使用 `instances/<名称>/` 自己的目录，不需要再设置隔离。

> 账号为**离线模式**（可自定义玩家名），仅支持单人游戏与离线服；未接入正版验证。

---

## 五、已知限制

- 离线模式，不支持微软账号登录
- Forge / NeoForge 安装需要运行官方 Installer（Java 进程），耗时 1–3 分钟属正常
- BMCLAPI 镜像仅作加速，任一下载失败都会自动回退官方源
- 下载加速说明：
  - **下载线程**：同时下载多少个文件（默认 32，小文件如资源索引、libraries 靠它提速）
  - **大文件分片**：单个大文件切成几段并行下载（默认 4，可选 1/2/4/8/16；1 = 关闭）
  - 分片是**自适应**的：只有单连接实测偏慢时才启用，且被限流的主机 10 分钟内不再分片
- 首次启动需要联网下载游戏资源（版本清单、依赖库、素材）；后续启动可离线运行已安装的版本
