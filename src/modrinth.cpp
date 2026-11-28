#include "modrinth.h"
#include "http.h"
#include "settings.h"
#include "minecraft.h"
#include "zip.h"
#include <algorithm>

static const char* kApi = "https://api.modrinth.com/v2";

std::string MRKindName(MRKind k) {
    switch (k) {
    case MRKind::Mod: return "Mod";
    case MRKind::Modpack: return "整合包";
    case MRKind::Shader: return "光影";
    case MRKind::ResourcePack: return "材质包";
    }
    return "";
}

std::string MRKindApi(MRKind k) {
    switch (k) {
    case MRKind::Mod: return "mod";
    case MRKind::Modpack: return "modpack";
    case MRKind::Shader: return "shader";
    case MRKind::ResourcePack: return "resourcepack";
    }
    return "mod";
}

std::string MRDefaultDir(MRKind k) {
    switch (k) {
    case MRKind::Mod: return "mods";
    case MRKind::Shader: return "shaderpacks";
    case MRKind::ResourcePack: return "resourcepacks";
    case MRKind::Modpack: return "";
    }
    return "";
}

std::string SafeDirName(const std::string& s) {
    static const char* bad = "\\/:*?\"<>|";
    std::string r;
    for (unsigned char c : s) {
        if (c < 0x20) continue;
        bool skip = false;
        for (const char* b = bad; *b; b++) if ((char)c == *b) skip = true;
        if (skip) continue;
        r += (char)c;
    }
    r = Trim(r);
    if (r.size() > 60) r = r.substr(0, 60);
    if (r.empty()) r = "instance";
    return r;
}

static std::string Facets(MRKind k, const std::string& loader, const std::string& mcVer) {
    std::string f = "[";
    f += "[\"project_type:" + MRKindApi(k) + "\"]";
    if (!loader.empty()) f += ",[\"categories:" + loader + "\"]";
    if (!mcVer.empty()) f += ",[\"versions:" + mcVer + "\"]";
    f += "]";
    return UrlEncode(f);
}

std::vector<MRProject> MRSearch(MRKind k, const std::string& query,
    const std::string& loader, const std::string& mcVer,
    std::string& err, int limit, int offset, int* totalOut) {
    std::vector<MRProject> out;
    std::string url = std::string(kApi) + "/search?query=" + UrlEncode(query.empty() ? std::string("") : query)
        + "&limit=" + std::to_string(limit)
        + "&offset=" + std::to_string(offset)
        + "&index=downloads"
        + "&facets=" + Facets(k, loader, mcVer);
    HttpResponse r = HttpGet(url, 25000);
    if (!r.Ok()) { err = "搜索失败 (HTTP " + std::to_string(r.status) + ")"; return out; }
    std::string perr;
    Json j = Json::Parse(r.body, &perr);
    if (!j.IsObj()) { err = "搜索结果解析失败"; return out; }
    if (totalOut) *totalOut = (int)j.I("total_hits");
    for (auto& h : j.Get("hits").arr) {
        MRProject p;
        p.id = h.S("project_id");
        p.slug = h.S("slug");
        p.name = h.S("title");
        p.summary = h.S("description");
        p.iconUrl = h.S("icon_url");
        p.type = h.S("project_type");
        p.downloads = h.I("downloads");
        p.follows = (int)h.I("follows");
        p.author = h.S("author");
        p.categories = h.Get("categories").StrArray();
        p.gameVersions = h.Get("versions").StrArray();
        p.loaders = h.Get("loaders").StrArray();
        out.push_back(p);
    }
    return out;
}

std::vector<MRVersionInfo> MRVersions(const std::string& projectId,
    const std::string& loader, const std::string& mcVer, std::string& err) {
    std::vector<MRVersionInfo> out;
    std::string url = std::string(kApi) + "/project/" + projectId + "/version";
    std::string q;
    if (!loader.empty()) q += (q.empty() ? "?" : "&") + std::string("loaders=") + UrlEncode("[\"" + loader + "\"]");
    if (!mcVer.empty()) q += (q.empty() ? "?" : "&") + std::string("game_versions=") + UrlEncode("[\"" + mcVer + "\"]");
    url += q;
    HttpResponse r = HttpGet(url, 25000);
    if (!r.Ok()) { err = "版本列表获取失败 (HTTP " + std::to_string(r.status) + ")"; return out; }
    Json j = Json::Parse(r.body);
    if (!j.IsArr()) { err = "版本列表解析失败"; return out; }
    for (auto& v : j.arr) {
        MRVersionInfo vi;
        vi.id = v.S("id");
        vi.name = v.S("name");
        vi.number = v.S("version_number");
        vi.date = v.S("date_published");
        vi.versionType = v.S("version_type");
        vi.loaders = v.Get("loaders").StrArray();
        vi.gameVersions = v.Get("game_versions").StrArray();
        for (auto& f : v.Get("files").arr) {
            if (f.B("primary")) {
                vi.file.url = f.S("url");
                vi.file.filename = f.S("filename");
                vi.file.size = f.I("size");
                break;
            }
        }
        if (vi.file.url.empty() && v.Get("files").IsArr() && !v.Get("files").arr.empty()) {
            vi.file.url = v.Get("files").At(0).S("url");
            vi.file.filename = v.Get("files").At(0).S("filename");
            vi.file.size = v.Get("files").At(0).I("size");
        }
        // 解析前置依赖（Modrinth v2: dependencies[] 含 project_id / version_id / file_name / dependency_type）
        for (auto& d : v.Get("dependencies").arr) {
            MRDependency dep;
            dep.projectId = d.S("project_id");
            dep.versionId = d.S("version_id");
            dep.fileName = d.S("file_name");
            dep.type = d.S("dependency_type");
            if (dep.type.empty()) dep.type = "required";
            // incompatible 表示冲突而非前置，单独保留；其余都展示
            vi.dependencies.push_back(dep);
        }
        if (!vi.file.url.empty()) out.push_back(vi);
    }
    return out;
}

bool MRInstallFile(const std::string& url, const std::string& filename,
    const fs::path& destDir, TaskCenter::Task::Ptr t) {
    MakeDirs(destDir);
    fs::path out = destDir / U8ToW(filename);
    if (t) { t->SetStatus("下载 " + filename); t->SetPercent(10); }
    bool ok = HttpDownload(url, out, [&](uint64_t a, uint64_t b) {
        if (t && b) t->SetPercent(10 + (int)(a * 88 / b));
    }, t ? &t->cancel : nullptr, 300000);
    if (!ok) {
        if (t) { t->SetStatus("下载失败: " + filename); t->failed = true; }
        return false;
    }
    if (t) { t->SetPercent(100); t->SetStatus("已安装 " + filename); }
    return true;
}

// ---------------- 实例 ----------------
static fs::path InstancesRoot(const fs::path& gameDir) { return gameDir / L"instances"; }

std::vector<MRInstance> ScanInstances(const fs::path& gameDir) {
    std::vector<MRInstance> out;
    fs::path root = InstancesRoot(gameDir);
    std::error_code ec;
    if (!fs::is_directory(root, ec)) return out;
    for (fs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_directory()) continue;
        fs::path jp = it->path() / L"instance.json";
        if (!fs::is_regular_file(jp, ec)) continue;
        std::string txt;
        if (!ReadText(jp, txt)) continue;
        Json j = Json::Parse(txt);
        if (!j.IsObj()) continue;
        MRInstance in;
        in.name = j.S("name", it->path().filename().u8string());
        in.dir = it->path().filename().u8string();
        in.versionDir = j.S("versionDir");
        in.mcVersion = j.S("mcVersion");
        in.loader = j.S("loader");
        in.iconUrl = j.S("iconUrl");
        out.push_back(in);
    }
    std::sort(out.begin(), out.end(), [](const MRInstance& a, const MRInstance& b) { return a.name < b.name; });
    return out;
}

bool SaveInstance(const fs::path& gameDir, const MRInstance& inst) {
    fs::path d = InstancesRoot(gameDir) / U8ToW(inst.dir);
    MakeDirs(d);
    auto esc = [](const std::string& v) {
        std::string r = "\"";
        for (unsigned char c : v) {
            switch (c) {
            case '"': r += "\\\""; break;
            case '\\': r += "\\\\"; break;
            case '\n': r += "\\n"; break;
            case '\r': r += "\\r"; break;
            case '\t': r += "\\t"; break;
            default:
                if (c < 0x20) r += Format("\\u%04x", (unsigned)c); else r += (char)c;
            }
        }
        return r + "\"";
    };
    std::string s = "{\n";
    s += "  \"name\": " + esc(inst.name) + ",\n";
    s += "  \"versionDir\": " + esc(inst.versionDir) + ",\n";
    s += "  \"mcVersion\": " + esc(inst.mcVersion) + ",\n";
    s += "  \"loader\": " + esc(inst.loader) + ",\n";
    s += "  \"iconUrl\": " + esc(inst.iconUrl) + "\n";
    s += "}\n";
    return WriteText(d / L"instance.json", s);
}

bool DeleteInstance(const fs::path& gameDir, const std::string& dir) {
    if (dir.empty()) return false;
    return RemovePath(InstancesRoot(gameDir) / U8ToW(dir));
}

static std::set<std::string> VersionDirSet(const fs::path& gameDir) {
    std::set<std::string> s;
    fs::path vd = gameDir / L"versions";
    std::error_code ec;
    if (!fs::is_directory(vd, ec)) return s;
    for (fs::directory_iterator it(vd, ec), end; !ec && it != end; it.increment(ec))
        if (it->is_directory()) s.insert(it->path().filename().u8string());
    return s;
}

// 根据依赖安装加载器，返回用于启动的版本目录名
static bool SetupLoaderVersion(const std::map<std::string, std::string>& deps,
    std::string& versionDirOut, std::string& loaderOut, TaskCenter::Task::Ptr t) {
    fs::path gd = Settings::I().GameDirPath();
    auto it = deps.find("minecraft");
    std::string mc = (it != deps.end()) ? it->second : "";
    if (mc.empty()) {
        if (t) { t->SetStatus("整合包缺少 Minecraft 版本信息"); t->failed = true; }
        return false;
    }

    std::string fabric = deps.count("fabric-loader") ? deps.at("fabric-loader") : "";
    std::string quilt = deps.count("quilt-loader") ? deps.at("quilt-loader") : "";
    std::string forge = deps.count("forge") ? deps.at("forge") : "";
    std::string neo = deps.count("neoforge") ? deps.at("neoforge") : "";

    if (!fabric.empty()) {
        loaderOut = "Fabric " + fabric;
        std::string url = "https://meta.fabricmc.net/v2/versions/loader/" + mc + "/" + fabric + "/profile/json";
        // 镜像回退：国内访问官方 meta 常超时（整合包安装失败的常见原因）
        std::vector<std::string> urls;
        std::string mirror = ToMirrorUrl(url);
        if (Settings::I().downloadSource == 1 && mirror != url) urls.push_back(mirror);
        urls.push_back(url);
        if (Settings::I().downloadSource != 1 && mirror != url) urls.push_back(mirror);
        HttpResponse r;
        for (auto& u : urls) {
            r = HttpGet(u, 45000);
            if (r.Ok() && !r.body.empty()) break;
        }
        if (!r.Ok() || r.body.empty()) {
            if (t) { t->SetStatus("获取 Fabric " + fabric + " 配置超时（请检查网络或切换下载源）"); t->failed = true; }
            return false;
        }
        Json pj = Json::Parse(r.body);
        std::string id = pj.S("id", "fabric-loader-" + fabric + "-" + mc);
        versionDirOut = id;
        return InstallByProfileJson(url, id, t);
    }
    if (!quilt.empty()) {
        loaderOut = "Quilt " + quilt;
        std::string url = "https://meta.quiltmc.org/v3/versions/loader/" + mc + "/" + quilt + "/profile/json";
        std::vector<std::string> urls;
        std::string mirror = ToMirrorUrl(url);
        if (Settings::I().downloadSource == 1 && mirror != url) urls.push_back(mirror);
        urls.push_back(url);
        if (Settings::I().downloadSource != 1 && mirror != url) urls.push_back(mirror);
        HttpResponse r;
        for (auto& u : urls) {
            r = HttpGet(u, 45000);
            if (r.Ok() && !r.body.empty()) break;
        }
        if (!r.Ok() || r.body.empty()) {
            if (t) { t->SetStatus("获取 Quilt " + quilt + " 配置超时（请检查网络或切换下载源）"); t->failed = true; }
            return false;
        }
        Json pj = Json::Parse(r.body);
        std::string id = pj.S("id", "quilt-loader-" + quilt + "-" + mc);
        versionDirOut = id;
        return InstallByProfileJson(url, id, t);
    }
    if (!neo.empty() || !forge.empty()) {
        bool isNeo = !neo.empty();
        std::string ver = isNeo ? neo : forge;
        loaderOut = (isNeo ? "NeoForge " : "Forge ") + ver;
        auto before = VersionDirSet(gd);
        bool ok = InstallForge(mc, ver, t, isNeo);
        if (!ok) return false;
        auto after = VersionDirSet(gd);
        for (auto& d : after) if (!before.count(d)) { versionDirOut = d; break; }
        if (versionDirOut.empty()) {
            // 没检测到新增：按命名规则猜
            if (isNeo) versionDirOut = "neoforge-" + ver;
            else versionDirOut = mc + "-forge-" + ver;
        }
        return true;
    }
    loaderOut = "原版";
    versionDirOut = mc;
    return InstallVanilla(mc, t);
}

bool MRInstallModpack(const MRProject& p, const MRVersionInfo& v, TaskCenter::Task::Ptr t) {
    fs::path gd = Settings::I().GameDirPath();
    std::string dirName = SafeDirName(p.name);
    fs::path instDir = InstancesRoot(gd) / U8ToW(dirName);
    int suffix = 1;
    while (DirExists(instDir) && FileExists(instDir / L"instance.json")) {
        dirName = SafeDirName(p.name) + "-" + std::to_string(++suffix);
        instDir = InstancesRoot(gd) / U8ToW(dirName);
    }
    MakeDirs(instDir);

    fs::path tmpDir = fs::temp_directory_path() / L"LightCraft" / L"mrpack";
    MakeDirs(tmpDir);
    fs::path packPath = tmpDir / U8ToW(SafeDirName(v.file.filename));

    if (t) { t->SetStatus("下载整合包 " + v.file.filename); t->SetPercent(3); }
    if (!HttpDownload(v.file.url, packPath, [&](uint64_t a, uint64_t b) {
        if (t && b) t->SetPercent(3 + (int)(a * 22 / b));
    }, t ? &t->cancel : nullptr, 600000)) {
        if (t) { t->SetStatus("整合包下载失败"); t->failed = true; }
        return false;
    }

    ZipReader zr;
    std::string zerr;
    if (!zr.Open(packPath, &zerr)) {
        if (t) { t->SetStatus("整合包无法打开: " + zerr); t->failed = true; }
        return false;
    }
    const ZipEntry* idx = zr.Find("modrinth.index.json");
    if (!idx) {
        if (t) { t->SetStatus("不是有效的 Modrinth 整合包"); t->failed = true; }
        return false;
    }
    std::string idxTxt;
    if (!zr.ReadEntryBytes(*idx, idxTxt)) {
        if (t) { t->SetStatus("无法读取整合包索引"); t->failed = true; }
        return false;
    }
    Json index = Json::Parse(idxTxt);
    if (!index.IsObj()) {
        if (t) { t->SetStatus("整合包索引解析失败"); t->failed = true; }
        return false;
    }

    // 依赖
    std::map<std::string, std::string> deps;
    for (auto& kv : index.Get("dependencies").obj) deps[kv.first] = kv.second.S();

    // 解压 overrides
    if (t) { t->SetStatus("解压整合包文件..."); t->SetPercent(25); }
    int i = 0;
    size_t totalE = zr.Entries().size();
    for (auto& e : zr.Entries()) {
        if (t && t->Cancelled()) return false;
        i++;
        std::string rel = e.name;
        ReplaceAll(rel, "\\", "/");
        bool isOverride = StartsWith(rel, "overrides/") || StartsWith(rel, "client_overrides/");
        if (!isOverride) continue;
        std::string sub = rel.substr(rel.find('/') + 1);
        if (sub.empty()) continue;
        if (sub.find("..") != std::string::npos) continue;
        if (e.isDir) { MakeDirs(instDir / U8ToW(sub)); continue; }
        std::vector<uint8_t> data;
        if (!zr.ReadEntry(e, data)) continue;
        WriteBytes(instDir / U8ToW(sub), data.data(), data.size());
        if (t && i % 16 == 0) t->SetPercent(25 + (int)(i * 20 / (std::max)((size_t)1, totalE)));
    }

    // 下载文件
    std::vector<std::pair<std::string, fs::path>> files;
    for (auto& f : index.Get("files").arr) {
        std::string path = f.S("path");
        if (path.empty()) continue;
        if (path.find("..") != std::string::npos) continue;
        const Json* env = f.Find("env");
        if (env) {
            std::string cl = env->S("client", "required");
            if (cl == "unsupported") continue;
        }
        std::string url;
        for (auto& u : f.Get("downloads").arr) { url = u.S(); if (!url.empty()) break; }
        if (url.empty()) continue;
        files.push_back({ url, instDir / U8ToW(path) });
    }
    if (t) t->SetStatus(Format("下载整合包内容 0/%d", (int)files.size()));
    std::atomic<size_t> doneF{ 0 };
    size_t threads = (size_t)(std::max)(4, (std::min)(64, Settings::I().downloadThreads));
    ParallelFor(files.size(), threads, [&](size_t k) {
        if (t && t->Cancelled()) return;
        MakeDirs(files[k].second.parent_path());
        HttpDownload(files[k].first, files[k].second, nullptr, t ? &t->cancel : nullptr, 300000);
        size_t d = doneF.fetch_add(1) + 1;
        if (t) {
            t->SetStatus(Format("下载整合包内容 %d/%d", (int)d, (int)files.size()));
            t->SetPercent(45 + (int)(d * 20 / (std::max)((size_t)1, files.size())));
        }
    });
    if (t && t->Cancelled()) return false;

    // 安装加载器
    if (t) { t->SetStatus("安装游戏与加载器..."); t->SetPercent(66); }
    std::string versionDir, loader;
    bool loaderOk = SetupLoaderVersion(deps, versionDir, loader, t);
    if (!loaderOk) {
        // 加载器装不上：整合包启动会缺游戏本体，明确标记失败并清理，避免"假成功"
        std::error_code ec2;
        fs::remove(packPath, ec2);
        if (t) { t->SetStatus("整合包安装失败：加载器版本获取超时或失败"); t->failed = true; }
        return false;
    }

    MRInstance inst;
    inst.name = p.name;
    inst.dir = dirName;
    inst.versionDir = versionDir.empty() ? (deps.count("minecraft") ? deps["minecraft"] : "") : versionDir;
    inst.mcVersion = deps.count("minecraft") ? deps["minecraft"] : "";
    inst.loader = loader;
    inst.iconUrl = p.iconUrl;
    SaveInstance(gd, inst);

    std::error_code ec; fs::remove(packPath, ec);
    if (t) { t->SetPercent(100); t->SetStatus("整合包安装完成：" + p.name); }
    return true;
}
