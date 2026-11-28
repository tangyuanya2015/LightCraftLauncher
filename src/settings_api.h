#pragma once
#include "settings.h"
#include "json.h"
#include <functional>

// =====================================================================
// LightCraft Settings API
// ---------------------------------------------------------------------
// 把启动器的所有设置项抽象成「注册表 + key」的一套可编程接口，供：
//   1) C++ 插件直接读写（类型化 / 动态两种风格）
//   2) 外部脚本/插件进程通过本地 HTTP 端点或 IPC 文件读写
//   3) 命令行 lightcraft.exe --get/--set/--list-settings
//
// 设计原则：不改动现有 Settings 结构体与所有直接字段访问，只在上面
// 覆盖一层注册表。每个 key 绑定 getter/setter lambda 指向真实字段，
// 因此旧代码与新 API 看到的是同一份数据，零迁移成本。
// =====================================================================

// 设置项类型
enum class SettingType { Bool, Int, Str };

// 设置项元数据：描述一个 key 是什么、怎么校验、给谁看
struct SettingDef {
    std::string key;          // 唯一标识，如 "gameDir"
    std::string group;        // 分组，如 "game" / "network" / "appearance"
    std::string label;        // 中文显示名
    std::string desc;         // 说明
    SettingType type = SettingType::Str;
    bool pluginOwned = false; // true = 插件注册的自定义项

    // 约束（按需）
    int minInt = 0, maxInt = 0;              // Int 范围（maxInt>minInt 时生效）
    std::vector<std::string> choices;         // 候选值（非空时校验）
    std::string defValue;                     // 默认值（字符串形式）

    // 内部：绑定到 Settings 字段；插件项则绑定到自定义存储
    std::function<std::string()> get;
    std::function<void(const std::string&)> set;
};

// 变更事件
struct SettingChange {
    std::string key;
    std::string oldValue;
    std::string newValue;
};

class SettingsAPI {
public:
    static SettingsAPI& I();

    // ---------- 初始化 / 持久化 ----------
    // 注册全部内置设置项（幂等，可重复调用）。在 Settings::I().Load() 之后调用。
    void InitBuiltins();
    // 重新读取 settings.json（含 plugins 段）并广播变更
    void Reload();
    // 写出 settings.json：内置字段 + 插件自定义段（plugins）
    void Save();

    // ---------- 注册表查询 ----------
    // 列出全部 key（可按 group 过滤，group 为空表示全部）
    std::vector<std::string> List(const std::string& group = "") const;
    // 取元数据，不存在返回 nullptr
    const SettingDef* Find(const std::string& key) const;
    bool Exists(const std::string& key) const;
    // 导出为 JSON（元数据 + 当前值），供 UI 自动建设置页 / 文档生成
    Json Describe(bool includeValues = true) const;

    // ---------- 类型化访问（推荐） ----------
    bool GetBool(const std::string& key, bool def = false) const;
    int  GetInt(const std::string& key, int def = 0) const;
    std::string GetStr(const std::string& key, const std::string& def = "") const;
    // 返回 false 表示 key 不存在或值非法
    bool SetBool(const std::string& key, bool v);
    bool SetInt(const std::string& key, int v);
    bool SetStr(const std::string& key, const std::string& v);

    // ---------- 动态访问（插件友好，统一字符串） ----------
    std::string Get(const std::string& key, const std::string& def = "") const;
    bool Set(const std::string& key, const std::string& value);

    // ---------- 批量导入导出 ----------
    // 导出当前全部值为 JSON 对象：{"gameDir":"...","theme":0,"plugins":{...}}
    Json ExportAll() const;
    // 批量应用：逐项校验，返回成功数量；失败的 key 写入 failed
    int ImportAll(const Json& obj, std::vector<std::string>* failed = nullptr);

    // ---------- 插件自定义设置 ----------
    // 注册一个插件自有 key，值存到 settings.json 的 "plugins"<ns> 段。
    // 成功后立即可用 GetStr/SetStr 访问，命名空间用于隔离不同插件。
    bool RegisterPluginSetting(const std::string& ns, const SettingDef& def,
                               const std::string& initialValue);
    bool UnregisterPluginSetting(const std::string& key);
    // 插件命名空间列表
    std::vector<std::string> PluginNamespaces() const;

    // ---------- 变更订阅 ----------
    // 返回订阅 ID；OnChange 在任何 Set* 成功后调用（UI 线程）
    int OnChange(const std::function<void(const SettingChange&)>& cb);
    void OffChange(int id);

    // ---------- 外部访问端点 ----------
    // 启动本地 HTTP 服务（仅 127.0.0.1），供插件/脚本跨语言读写设置。
    // port=0 表示只写端口文件不监听（由IPC文件方式接管）。
    bool StartLocalServer(int port = 18990);
    void StopLocalServer();
    bool IsLocalServerRunning() const;
    // 本地端点信息文件（供外部发现端口）
    fs::path EndpointFile() const;

    // ---------- IPC 文件桥 ----------
    // 轮询配置目录下的 settings_api_in.json，执行其中的 set/get/list 指令，
    // 把结果写到 settings_api_out.json。由主循环定时器调用（约每 500ms）。
    void PollIpc();

    // ---------- 命令行 ----------
    // 处理 --get <key> / --set <key> <val> / --list-settings / --export <file>
    // 返回 true 表示已处理（应当退出进程），false 表示不是设置相关命令。
    static bool HandleCommandLine(int argc, char** argv);

private:
    SettingsAPI();
    // 校验并把值规范化（bool/int 统一格式，范围与候选值检查）；失败返回 false
    bool Validate(const SettingDef& d, const std::string& raw, std::string* normalized) const;
    struct Impl;
    std::unique_ptr<Impl> p_;
};

// 便捷宏：快速读写
#define LC_GET_BOOL(k, d)  SettingsAPI::I().GetBool((k), (d))
#define LC_GET_INT(k, d)   SettingsAPI::I().GetInt((k), (d))
#define LC_GET_STR(k, d)   SettingsAPI::I().GetStr((k), (d))
#define LC_SET_BOOL(k, v)  SettingsAPI::I().SetBool((k), (v))
#define LC_SET_INT(k, v)   SettingsAPI::I().SetInt((k), (v))
#define LC_SET_STR(k, v)   SettingsAPI::I().SetStr((k), (v))
