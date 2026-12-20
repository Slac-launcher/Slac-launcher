#include "launcher.hpp"
#include "versions.hpp"
#include "zipfile.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <fstream>
#include <iostream>
#include <mutex>
#include <set>
#include <sstream>
#include <stdexcept>

#ifdef _WIN32
static const char* OS_NAME = "windows";
static const char CP_SEP = ';';
#elif defined(__APPLE__)
static const char* OS_NAME = "osx";
static const char CP_SEP = ':';
#else
static const char* OS_NAME = "linux";
static const char CP_SEP = ':';
#endif

static bool rulesAllow(const json& rules) {
    if (!rules.is_array() || rules.empty()) return true;
    bool allowed = false;
    for (auto& r : rules) {
        bool match = true;
        if (r.contains("os")) {
            auto& os = r["os"];
            if (os.contains("name") && os["name"].get<std::string>() != OS_NAME) match = false;
            if (os.contains("arch") && os["arch"].get<std::string>() == "x86") match = false;
        }
        if (r.contains("features")) match = false;
        if (match) allowed = (r.value("action", "allow") == "allow");
    }
    return allowed;
}

static std::string subst(const std::string& s, const std::map<std::string, std::string>& vars) {
    std::string out;
    for (size_t i = 0; i < s.size();) {
        if (s[i] == '$' && i + 1 < s.size() && s[i + 1] == '{') {
            size_t e = s.find('}', i + 2);
            if (e != std::string::npos) {
                auto it = vars.find(s.substr(i + 2, e - i - 2));
                if (it != vars.end()) out += it->second;
                i = e + 1;
                continue;
            }
        }
        out += s[i++];
    }
    return out;
}

static std::vector<std::string> splitSpace(const std::string& s) {
    std::vector<std::string> out;
    std::istringstream ss(s);
    std::string t;
    while (ss >> t) out.push_back(t);
    return out;
}

static std::vector<std::string> buildArgs(const json& v, const std::map<std::string, std::string>& vars,
    bool jvm) {
    std::vector<std::string> out;
    const char* key = jvm ? "jvm" : "game";
    if (v.contains("arguments") && v["arguments"].contains(key)) {
        for (auto& item : v["arguments"][key]) {
            if (item.is_string()) {
                out.push_back(subst(item.get<std::string>(), vars));
            }
            else if (item.is_object()) {
                if (item.contains("rules") && !rulesAllow(item["rules"])) continue;
                auto& val = item["value"];
                if (val.is_string()) out.push_back(subst(val.get<std::string>(), vars));
                else if (val.is_array())
                    for (auto& x : val) out.push_back(subst(x.get<std::string>(), vars));
            }
        }
    }
    else if (jvm) {
        out = { "-Djava.library.path=" + subst("${natives_directory}", vars), "-cp",
               subst("${classpath}", vars) };
    }
    else if (v.contains("minecraftArguments")) {
        for (auto& a : splitSpace(v["minecraftArguments"].get<std::string>()))
            out.push_back(subst(a, vars));
    }
    return out;
}

static std::string mavenPath(const std::string& name) {
    std::vector<std::string> p;
    std::stringstream ss(name);
    std::string t;
    while (std::getline(ss, t, ':')) p.push_back(t);
    if (p.size() < 3) return "";
    std::string group = p[0];
    for (auto& c : group)
        if (c == '.') c = '/';
    std::string file = p[1] + "-" + p[2] + (p.size() > 3 ? "-" + p[3] : "") + ".jar";
    return group + "/" + p[1] + "/" + p[2] + "/" + file;
}

static std::string libKey(const std::string& name) {
    std::vector<std::string> p;
    std::stringstream ss(name);
    std::string t;
    while (std::getline(ss, t, ':')) p.push_back(t);
    if (p.size() < 3) return name;
    return p[0] + ":" + p[1] + (p.size() > 3 ? ":" + p[3] : "");
}

struct LibFile {
    fs::path path;
    std::string url, sha1;
    long long size = 0;
    bool native = false;
    std::vector<std::string> exclude;
};

static void replaceAll(std::string& s, const std::string& from, const std::string& to) {
    for (size_t p = s.find(from); p != std::string::npos; p = s.find(from, p + to.size())) s.replace(p, from.size(), to);
}

static std::vector<LibFile> collectLibs(const json& v, const fs::path& libDir) {
    std::vector<LibFile> out;
    std::set<std::string> seen;
    for (auto& lib : v.value("libraries", json::array())) {
        if (lib.contains("rules") && !rulesAllow(lib["rules"])) continue;
        std::string name = lib.value("name", "");
        if (!name.empty() && !seen.insert(libKey(name)).second) continue;
        const bool hasDownloads = lib.contains("downloads") && lib["downloads"].is_object();

        std::string classifier;
        if (lib.contains("natives") && lib["natives"].is_object() && lib["natives"].contains(OS_NAME)) {
            classifier = lib["natives"][OS_NAME].get<std::string>();
            replaceAll(classifier, "${arch}", "64");
        }
        if (!classifier.empty()) {
            LibFile n;
            n.native = true;
            if (hasDownloads && lib["downloads"].contains("classifiers") &&
                lib["downloads"]["classifiers"].contains(classifier)) {
                auto& a = lib["downloads"]["classifiers"][classifier];
                n.path = libDir / a["path"].get<std::string>();
                n.url = a.value("url", "");
                n.sha1 = a.value("sha1", "");
                n.size = a.value("size", 0LL);
            }
            else if (!name.empty()) {
                const std::string rel = mavenPath(name + ":" + classifier);
                if (!rel.empty()) {
                    n.path = libDir / rel;
                    n.url = lib.value("url", "https://libraries.minecraft.net/") + rel;
                }
            }
            if (lib.contains("extract") && lib["extract"].contains("exclude"))
                for (auto& e : lib["extract"]["exclude"])
                    if (e.is_string()) n.exclude.push_back(e.get<std::string>());
            if (n.exclude.empty()) n.exclude.push_back("META-INF/");
            if (!n.path.empty()) out.push_back(n);
        }

        LibFile f;
        if (hasDownloads && lib["downloads"].contains("artifact")) {
            auto& a = lib["downloads"]["artifact"];
            f.path = libDir / a["path"].get<std::string>();
            f.url = a.value("url", "");
            f.sha1 = a.value("sha1", "");
            f.size = a.value("size", 0LL);
        }
        else if (hasDownloads || lib.contains("natives")) {
            continue;
        }
        else if (!name.empty()) {
            std::string rel = mavenPath(name);
            if (rel.empty()) continue;
            f.path = libDir / rel;
            f.url = lib.value("url", "https://libraries.minecraft.net/") + rel;
            f.sha1 = lib.value("sha1", "");
            f.size = lib.value("size", 0LL);
        }
        else {
            continue;
        }
        out.push_back(f);
    }
    return out;
}

static void extractNatives(const std::vector<LibFile>& libs, const fs::path& dir) {
    for (auto& l : libs) {
        if (!l.native || !fs::exists(l.path)) continue;
        ZipReader zip(l.path);
        for (auto& e : zip.entries()) {
            if (e.isDir) continue;
            bool skip = false;
            for (auto& ex : l.exclude)
                if (e.name.rfind(ex, 0) == 0) skip = true;
            if (skip) continue;
            const std::string rel = safeZipPath(e.name);
            if (rel.empty()) continue;
            const fs::path dst = dir / fs::u8path(rel);
            std::error_code ec;
            if (fs::exists(dst) && fs::file_size(dst, ec) == e.size) continue;
            zip.extract(e.name, dst);
        }
    }
}

static fs::path prepareLegacyAssets(const fs::path& root, const std::string& indexId, const fs::path& gameDir) {
    const json index = readJson(root / "assets" / "indexes" / (indexId + ".json"), json::object());
    fs::path target;
    if (index.value("map_to_resources", false)) target = gameDir / "resources";
    else if (index.value("virtual", false)) target = root / "assets" / "virtual" / indexId;
    else return {};
    for (auto& [name, o] : index.value("objects", json::object()).items()) {
        const std::string rel = safeZipPath(name);
        if (rel.empty() || !o.contains("hash")) continue;
        const std::string h = o["hash"].get<std::string>();
        const fs::path src = root / "assets" / "objects" / h.substr(0, 2) / h;
        const fs::path dst = target / fs::u8path(rel);
        std::error_code ec;
        if (fs::exists(dst) && fs::file_size(dst, ec) == o.value("size", 0ULL)) continue;
        fs::create_directories(dst.parent_path(), ec);
        fs::copy_file(src, dst, fs::copy_options::overwrite_existing, ec);
    }
    return target;
}

Launcher::Launcher(fs::path r) : root(fs::absolute(std::move(r))) {
    fs::create_directories(root);
    fs::path cfgPath = root / "config.json";
    json j = readJson(cfgPath, json::object());
    cfg.javaPath = j.value("javaPath", cfg.javaPath);
    if (cfg.javaPath == "java") cfg.javaPath.clear();
    cfg.msClientId = j.value("msClientId", cfg.msClientId);
    cfg.curseforgeKey = j.value("curseforgeKey", cfg.curseforgeKey);
    cfg.language = j.value("language", cfg.language);
    setLanguage(cfg.language.empty() ? systemLanguage() : cfg.language);
    cfg.memoryMb = j.value("memoryMb", cfg.memoryMb);
    cfg.lightTheme = j.value("theme", std::string("dark")) == "light";
    cfg.discordRpc = j.value("discordRpc", cfg.discordRpc);
    saveConfig();
    accounts.load(root / "accounts.json");
}

void Launcher::saveConfig() {
    writeJson(root / "config.json", { {"javaPath", cfg.javaPath},
                                      {"msClientId", cfg.msClientId},
                                      {"curseforgeKey", cfg.curseforgeKey},
                                      {"language", cfg.language},
                                      {"memoryMb", cfg.memoryMb},
                                      {"theme", cfg.lightTheme ? "light" : "dark"},
                                      {"discordRpc", cfg.discordRpc} });
}

void Launcher::ensureFile(const std::string& url, const fs::path& dst, const std::string& sha1,
    long long size) {
    if (fs::exists(dst) && (size <= 0 || static_cast<long long>(fs::file_size(dst)) == size))
        return;
    if (url.empty()) {
        if (fs::exists(dst)) return;
        throw std::runtime_error(tl("Нет файла, который создаёт установщик загрузчика: ") + dst.filename().string() +
                                 tl(". Переустановите загрузчик в разделе «Версия»."));
    }
    for (int attempt = 0;; attempt++) {
        if (cancel_) throw std::runtime_error(kCancelled);
        try {
            downloadFile(url, dst, [this](long long n) { addBytes(n); }, &cancel_);
            if (!sha1.empty() && sha1File(dst) != sha1) {
                fs::remove(dst);
                throw std::runtime_error("SHA1 mismatch: " + dst.string());
            }
            return;
        }
        catch (const std::exception& e) {
            if (cancel_ || std::string(e.what()) == kCancelled) throw std::runtime_error(kCancelled);
            if (attempt >= 1) throw;
        }
    }
}

void Launcher::addBytes(long long n) {
    dlDone_ += n;
    emitProgress(false);
}

void Launcher::emitProgress(bool force) {
    if (!onProgress) return;
    using namespace std::chrono;
    const long long now =
        duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
    if (force) {
        lastEmitMs_ = now;
    }
    else {
        long long last = lastEmitMs_.load();
        if (now - last < 80) return;
        if (!lastEmitMs_.compare_exchange_strong(last, now)) return;
    }
    const long long total = dlTotal_.load();
    if (total <= 0) return;
    onProgress(std::min(dlDone_.load(), total), total, stage_);
}

json Launcher::loadVersionJson(const std::string& id) {
    fs::path p = root / "versions" / id / (id + ".json");
    if (!fs::exists(p)) {
        auto r = httpGet("https://piston-meta.mojang.com/mc/game/version_manifest_v2.json");
        json manifest = json::parse(r.body);
        std::string url;
        for (auto& e : manifest["versions"])
            if (e["id"].get<std::string>() == id) url = e["url"].get<std::string>();
        if (url.empty()) throw std::runtime_error(tl("Неизвестная версия Minecraft: ") + id);
        downloadFile(url, p);
    }
    return readJson(p);
}

json Launcher::resolve(const std::string& id) {
    json v = loadVersionJson(id);
    if (!v.contains("inheritsFrom")) {
        v["_jar"] = id;
        return v;
    }
    json m = resolve(v["inheritsFrom"].get<std::string>());
    m["id"] = id;
    m["mainClass"] = v["mainClass"];
    if (v.contains("type")) m["type"] = v["type"];
    if (v.contains("minecraftArguments")) m["minecraftArguments"] = v["minecraftArguments"];

    json libs = json::array();
    for (auto& l : v.value("libraries", json::array())) libs.push_back(l);
    for (auto& l : m.value("libraries", json::array())) libs.push_back(l);
    m["libraries"] = libs;

    for (const char* k : { "jvm", "game" }) {
        if (v.contains("arguments") && v["arguments"].contains(k))
            for (auto& a : v["arguments"][k]) m["arguments"][k].push_back(a);
    }
    return m;
}

void Launcher::installForgeLike(Instance& inst) {
    const bool neo = inst.loader == "neoforge";
    const std::string title = neo ? "NeoForge" : "Forge";

    std::string lv = inst.loaderVersion;
    if (lv.empty()) {
        const auto list = fetchLoaderVersions(inst.loader, inst.mcVersion);
        for (auto& v : list)
            if (v.stable) {
                lv = v.version;
                break;
            }
        if (lv.empty() && !list.empty()) lv = list.front().version;
        if (lv.empty()) throw std::runtime_error(title + tl(" не поддерживает версию ") + inst.mcVersion);
    }
    const std::string full = neo ? lv : inst.mcVersion + "-" + lv;
    const std::string url = neo ? "https://maven.neoforged.net/releases/net/neoforged/neoforge/" + full + "/neoforge-" + full +
                                      "-installer.jar"
                                : "https://maven.minecraftforge.net/net/minecraftforge/forge/" + full + "/forge-" + full +
                                      "-installer.jar";
    const std::vector<std::string> expectedIds = neo ? std::vector<std::string>{"neoforge-" + lv}
                                                     : std::vector<std::string>{inst.mcVersion + "-forge-" + lv,
                                                                                inst.mcVersion + "-forge" + full};
    auto findInstalled = [&]() -> std::string {
        for (auto& id : expectedIds)
            if (fs::exists(root / "versions" / id / (id + ".json"))) return id;
        return {};
    };

    std::string id = findInstalled();
    if (id.empty()) {
        cancel_ = false;
        {
            json vanilla = resolve(inst.mcVersion);
            std::vector<fs::path> libs;
            installAll(vanilla, libs);
        }
        const fs::path installer = root / "cache" / "installers" / (std::string(neo ? "neoforge-" : "forge-") + full + "-installer.jar");
        if (!fs::exists(installer)) {
            report(tl("Скачиваю установщик ") + title + "...");
            downloadFile(url, installer, {}, &cancel_);
        }
        if (!fs::exists(root / "launcher_profiles.json")) writeFile(root / "launcher_profiles.json", "{\"profiles\":{}}\n");

        std::string java = resolveJava(inst, loadVersionJson(inst.mcVersion));
        {
            fs::path jp(java);
            if (jp.filename() == "javaw.exe" && fs::exists(jp.parent_path() / "java.exe")) java = (jp.parent_path() / "java.exe").string();
        }

        std::vector<std::string> tail;
        auto onLine = [&](const std::string& line) {
            if (line.empty()) return;
            tail.push_back(line);
            if (tail.size() > 25) tail.erase(tail.begin());
            report(title + ": " + line);
        };
        int code = -1;
        for (const char* flag : {"--installClient", "--install-client"}) {
            tail.clear();
            report(tl("Устанавливаю ") + title + " " + lv + "...");
            code = runProcess({java, "-jar", installer.string(), flag, root.string()}, root, &cancel_, onLine);
            if (cancel_) throw std::runtime_error(kCancelled);
            if (code == 0) break;
            bool unknownOption = false;
            for (auto& l : tail)
                if (l.find("UnrecognizedOption") != std::string::npos || l.find("not a recognized option") != std::string::npos)
                    unknownOption = true;
            if (!unknownOption) break;
        }
        id = findInstalled();
        if (code != 0 || id.empty()) {
            std::string msg = tl("Установщик ") + title + tl(" завершился с ошибкой");
            msg += " (" + std::to_string(code) + ")";
            if (!tail.empty()) {
                msg += ":\n";
                const size_t from = tail.size() > 8 ? tail.size() - 8 : 0;
                for (size_t i = from; i < tail.size(); i++) msg += tail[i] + "\n";
            }
            throw std::runtime_error(msg);
        }
    }
    inst.loaderVersion = lv;
    inst.versionId = id;
}

void Launcher::installFabricLike(Instance& inst) {
    const bool quilt = inst.loader == "quilt";
    const std::string base = quilt ? "https://meta.quiltmc.org/v3/versions/loader/"
                                   : "https://meta.fabricmc.net/v2/versions/loader/";
    const std::string title = quilt ? "Quilt" : "Fabric";

    std::string lv = inst.loaderVersion;
    if (lv.empty()) {
        auto r = httpGet(base + urlEncode(inst.mcVersion));
        json arr = json::parse(r.body, nullptr, false);
        if (r.status != 200 || !arr.is_array() || arr.empty())
            throw std::runtime_error(title + tl(" не поддерживает версию ") + inst.mcVersion);
        lv = arr[0]["loader"]["version"].get<std::string>();
    }
    std::string id = (quilt ? "quilt-loader-" : "fabric-loader-") + lv + "-" + inst.mcVersion;
    fs::path p = root / "versions" / id / (id + ".json");
    if (!fs::exists(p)) {
        auto pr = httpGet(base + urlEncode(inst.mcVersion) + "/" + urlEncode(lv) + "/profile/json");
        if (pr.status != 200) throw std::runtime_error(tl("Не удалось получить профиль ") + title);
        writeFile(p, pr.body);
    }
    inst.loaderVersion = lv;
    inst.versionId = id;
}

void Launcher::saveInstance(const Instance& i) {
    writeJson(i.dir / "instance.json", { {"name", i.name},
                                        {"mcVersion", i.mcVersion},
                                        {"loader", i.loader},
                                        {"loaderVersion", i.loaderVersion},
                                        {"versionId", i.versionId},
                                        {"memoryMb", i.memoryMb},
                                        {"extraJvmArgs", i.extraJvmArgs},
                                        {"javaPath", i.javaPath},
                                        {"openConsole", i.openConsole},
                                        {"group", i.group} });
}

void Launcher::updateInstance(Instance& instance) {
    if (instance.name.empty()) throw std::runtime_error(tl("Имя профиля не может быть пустым"));
    fs::path target = root / "instances" / instance.name;
    if (target != instance.dir && fs::exists(target))
        throw std::runtime_error(tl("Профиль с таким именем уже существует"));
    if (target != instance.dir) {
        fs::rename(instance.dir, target);
        instance.dir = target;
    }
    saveInstance(instance);
}

Instance Launcher::createInstance(const std::string& name, const std::string& mc,
    const std::string& loader, const std::string& loaderVersion,
    const std::string& group) {
    Instance i;
    i.name = name;
    i.mcVersion = mc;
    i.loader = loader;
    i.loaderVersion = loaderVersion;
    i.group = group;
    i.memoryMb = cfg.memoryMb;
    i.dir = root / "instances" / name;
    if (fs::exists(i.dir / "instance.json"))
        throw std::runtime_error(tl("Сборка '") + name + tl("' уже существует"));

    loadVersionJson(mc);
    if (loader == "vanilla") i.versionId = mc;
    else if (loader == "fabric" || loader == "quilt") installFabricLike(i);
    else if (loader == "forge" || loader == "neoforge") installForgeLike(i);
    else throw std::runtime_error(tl("Загрузчик '") + loader + tl("' пока не поддерживается"));

    fs::create_directories(i.gameDir() / "mods");
    saveInstance(i);
    return i;
}

Instance Launcher::createAndInstall(const std::string& name, const std::string& mc,
    const std::string& loader, const std::string& loaderVersion, const std::string& group) {
    cancel_ = false;
    Instance i = createInstance(name, mc, loader, loaderVersion, group);
    try {
        install(i);
    }
    catch (...) {
        std::error_code ec;
        fs::remove_all(i.dir, ec);
        throw;
    }
    return i;
}

Instance Launcher::prepareVersion(const Instance& inst, const std::string& mc,
    const std::string& loader, const std::string& loaderVersion) {
    cancel_ = false;
    Instance n = inst;
    n.mcVersion = mc;
    n.loader = loader;
    n.loaderVersion = loader == "vanilla" ? std::string() : loaderVersion;
    loadVersionJson(mc);
    if (loader == "vanilla") n.versionId = mc;
    else if (loader == "fabric" || loader == "quilt") installFabricLike(n);
    else if (loader == "forge" || loader == "neoforge") installForgeLike(n);
    else throw std::runtime_error(tl("Загрузчик '") + loader + tl("' пока не поддерживается"));
    install(n);
    return n;
}

void Launcher::install(const Instance& inst) {
    json v = resolve(inst.versionId);
    std::vector<fs::path> libPaths;
    installAll(v, libPaths);
}

static Instance instanceFromDir(const fs::path& dir) {
    json j = readJson(dir / "instance.json");
    Instance i;
    i.dir = dir;
    i.name = j.value("name", dir.filename().string());
    i.mcVersion = j.value("mcVersion", "");
    i.loader = j.value("loader", "vanilla");
    i.loaderVersion = j.value("loaderVersion", "");
    i.versionId = j.value("versionId", i.mcVersion);
    i.memoryMb = j.value("memoryMb", 4096);
    i.extraJvmArgs = j.value("extraJvmArgs", "");
    i.javaPath = j.value("javaPath", "");
    i.openConsole = j.value("openConsole", false);
    i.group = j.value("group", "");
    return i;
}

std::vector<Instance> Launcher::listInstances() {
    std::vector<Instance> out;
    fs::path dir = root / "instances";
    if (!fs::exists(dir)) return out;
    for (auto& e : fs::directory_iterator(dir))
        if (e.is_directory() && fs::exists(e.path() / "instance.json"))
            out.push_back(instanceFromDir(e.path()));
    return out;
}

Instance Launcher::getInstance(const std::string& name) {
    fs::path dir = root / "instances" / name;
    if (!fs::exists(dir / "instance.json")) throw std::runtime_error(tl("Нет сборки '") + name + "'");
    return instanceFromDir(dir);
}

fs::path Launcher::ensureAuthlib() {
    fs::path p = root / "authlib-injector.jar";
    if (fs::exists(p)) return p;
    auto r = httpGet("https://authlib-injector.yushi.moe/artifact/latest.json");
    json j = json::parse(r.body, nullptr, false);
    if (r.status != 200 || !j.is_object() || !j.contains("download_url"))
        throw std::runtime_error(tl("Не удалось скачать authlib-injector. Скачайте вручную и положите в ") +
            p.string());
    downloadFile(j["download_url"].get<std::string>(), p);
    return p;
}

namespace {
struct Need {
    std::string url;
    fs::path path;
    std::string sha1;
    long long size = 0;
};

bool needsDownload(const Need& n) {
    return !(fs::exists(n.path) && (n.size <= 0 || static_cast<long long>(fs::file_size(n.path)) == n.size));
}
}

void Launcher::installAll(const json& v, std::vector<fs::path>& libPaths) {
    struct Scope {
        std::function<void()> f;
        ~Scope() { f(); }
    } scope{ [this] {
        dlDone_ = 0;
        dlTotal_ = 0;
        if (onProgress) onProgress(0, 0, "");
    } };

    const std::string jar = v["_jar"].get<std::string>();
    auto& c = v["downloads"]["client"];
    std::vector<Need> client{ { c["url"].get<std::string>(),
                                root / "versions" / jar / (jar + ".jar"),
                                c.value("sha1", ""), c.value("size", 0LL) } };

    std::vector<Need> libNeeds;
    for (auto& l : collectLibs(v, root / "libraries")) {
        libNeeds.push_back({ l.url, l.path, l.sha1, l.size });
        if (!l.native) libPaths.push_back(l.path);
    }

    auto& ai = v["assetIndex"];
    const std::string aid = ai["id"].get<std::string>();
    fs::path idx = root / "assets" / "indexes" / (aid + ".json");
    ensureFile(ai["url"].get<std::string>(), idx, ai.value("sha1", ""), ai.value("size", 0LL));
    json index = readJson(idx);
    std::vector<Need> assetNeeds;
    std::set<std::string> seen;
    for (auto& [name, o] : index["objects"].items()) {
        const std::string h = o["hash"].get<std::string>();
        if (!seen.insert(h).second) continue;
        const std::string pre = h.substr(0, 2);
        assetNeeds.push_back({ "https://resources.download.minecraft.net/" + pre + "/" + h,
                               root / "assets" / "objects" / pre / h, h, o.value("size", 0LL) });
    }

    long long total = 0;
    for (auto* group : { &client, &libNeeds, &assetNeeds })
        for (auto& n : *group)
            if (needsDownload(n)) total += std::max(0LL, n.size);
    dlDone_ = 0;
    dlTotal_ = total;
    lastEmitMs_ = 0;

    auto runStage = [this](const char* title, const std::vector<Need>& items, int threads) {
        stage_ = title;
        report(std::string(title) + "...");
        std::atomic<int> failed{ 0 };
        std::mutex m;
        std::string firstError;
        parallelFor(items.size(), threads, [&](size_t i) {
            if (cancel_) return;
            try {
                ensureFile(items[i].url, items[i].path, items[i].sha1, items[i].size);
            }
            catch (const std::exception& e) {
                failed++;
                std::lock_guard<std::mutex> lk(m);
                if (firstError.empty()) firstError = e.what();
            }
        });
        if (cancel_) throw std::runtime_error(kCancelled);
        if (failed)
            throw std::runtime_error(std::string(tl("Не удалось скачать файлы (")) + title + "): " +
                std::to_string(failed.load()) + tl(" шт. ") + firstError +
                tl("\nПроверьте интернет и повторите."));
    };

    runStage(tl("Клиент Minecraft"), client, 1);
    runStage(tl("Библиотеки"), libNeeds, 8);
    runStage(tl("Ресурсы игры"), assetNeeds, 16);
    emitProgress(true);
}

int Launcher::play(const Instance& inst, Account& acc) {
    cancel_ = false;
    stopGame_ = false;
    json v = resolve(inst.versionId);

    std::cout << tl("Проверка файлов...\n");
    report(tl("Проверка файлов..."));
    std::vector<fs::path> libPaths;
    installAll(v, libPaths);

    std::string jar = v["_jar"].get<std::string>();
    fs::path clientJar = root / "versions" / jar / (jar + ".jar");
    if ((inst.loader == "forge" || inst.loader == "neoforge") && jar != inst.versionId) {
        const fs::path own = root / "versions" / inst.versionId / (inst.versionId + ".jar");
        std::error_code ec;
        if (!fs::exists(own) || fs::file_size(own, ec) != fs::file_size(clientJar, ec))
            fs::copy_file(clientJar, own, fs::copy_options::overwrite_existing, ec);
        if (fs::exists(own)) clientJar = own;
    }
    fs::path natives = root / "versions" / inst.versionId / "natives";
    fs::create_directories(natives);
    fs::create_directories(inst.gameDir());
    extractNatives(collectLibs(v, root / "libraries"), natives);
    const std::string assetIndex = v["assetIndex"]["id"].get<std::string>();
    const fs::path legacyAssets = prepareLegacyAssets(root, assetIndex, inst.gameDir());

    std::string cp;
    for (auto& p : libPaths) cp += p.string() + CP_SEP;
    cp += clientJar.string();

    if (v.contains("javaVersion"))
        std::cout << tl("Нужна Java ") << v["javaVersion"].value("majorVersion", 0) << "+\n";

    std::string userType = acc.type == AccType::Microsoft ? "msa"
        : acc.type == AccType::ElyBy ? "mojang"
        : "legacy";
    std::map<std::string, std::string> vars = {
        {"auth_player_name", acc.username},
        {"version_name", inst.versionId},
        {"game_directory", inst.gameDir().string()},
        {"assets_root", (root / "assets").string()},
        {"game_assets", (legacyAssets.empty() ? root / "assets" : legacyAssets).string()},
        {"assets_index_name", assetIndex},
        {"auth_uuid", acc.uuid},
        {"auth_access_token", acc.accessToken},
        {"auth_session", acc.accessToken},
        {"clientid", "0"},
        {"auth_xuid", "0"},
        {"user_type", userType},
        {"user_properties", "{}"},
        {"version_type", v.value("type", "release")},
        {"natives_directory", natives.string()},
        {"launcher_name", "SlacLauncher"},
        {"launcher_version", "0.1"},
        {"classpath", cp},
        {"library_directory", (root / "libraries").string()},
        {"classpath_separator", std::string(1, CP_SEP)},
    };

    const std::string java = resolveJava(inst, v);
    std::vector<std::string> cmd = { java, "-Xmx" + std::to_string(inst.memoryMb) + "M" };
    if (onGameOutput)
        for (const char* a : {"-Dstdout.encoding=UTF-8", "-Dstderr.encoding=UTF-8",
                              "-Dsun.stdout.encoding=UTF-8", "-Dsun.stderr.encoding=UTF-8"})
            cmd.push_back(a);
    for (auto& a : splitSpace(inst.extraJvmArgs)) cmd.push_back(a);
    if (acc.type == AccType::ElyBy)
        cmd.push_back("-javaagent:" + ensureAuthlib().string() + "=ely.by");
    for (auto& a : buildArgs(v, vars, true)) cmd.push_back(a);
    cmd.push_back(v["mainClass"].get<std::string>());
    for (auto& a : buildArgs(v, vars, false)) cmd.push_back(a);

    std::cout << tl("Запуск ") << inst.name << tl(" как ") << acc.username << " (" << acc.typeName()
        << ")\n";
    std::ofstream logFile(inst.dir / "console.log", std::ios::binary | std::ios::trunc);
    auto emit = [&](const std::string& line) {
        if (logFile) logFile << line << '\n';
        if (onGameOutput) onGameOutput(inst.name, line);
    };
    emit(tl("[Slac] Сборка ") + inst.name + ": Minecraft " + inst.mcVersion + " (" + inst.loader + ")");
    emit("[Slac] Java: " + java);
    emit(tl("[Slac] Игрок: ") + acc.username + " (" + acc.typeName() + ")");
    std::function<void(const std::string&)> onLine;
    if (onGameOutput) onLine = emit;

    report(tl("Запуск игры..."));
    const int code = runProcess(cmd, inst.gameDir(), &stopGame_, onLine);
    emit(stopGame_ ? std::string(tl("[Slac] Игра остановлена из лаунчера"))
                   : tl("[Slac] Игра завершилась с кодом ") + std::to_string(code));
    return code;
}

namespace {
const char* kJavaAll =
    "https://launchermeta.mojang.com/v1/products/java-runtime/2ec0cc96c44e5a76b9c8b7c39df7210883d12871/all.json";

std::string javaPlatform() {
#if defined(_WIN32)
#if defined(_M_ARM64)
    return "windows-arm64";
#elif defined(_WIN64)
    return "windows-x64";
#else
    return "windows-x86";
#endif
#elif defined(__APPLE__)
#if defined(__aarch64__)
    return "mac-os-arm64";
#else
    return "mac-os";
#endif
#else
#if defined(__i386__)
    return "linux-i386";
#else
    return "linux";
#endif
#endif
}

fs::path javaRelExe() {
#if defined(_WIN32)
    return fs::path("bin") / "javaw.exe";
#elif defined(__APPLE__)
    return fs::path("jre.bundle") / "Contents" / "Home" / "bin" / "java";
#else
    return fs::path("bin") / "java";
#endif
}

int javaMajor(const std::string& v) {
    std::string s = v.rfind("1.", 0) == 0 ? v.substr(2) : v;
    int n = 0;
    for (char c : s) {
        if (c < '0' || c > '9') break;
        n = n * 10 + (c - '0');
    }
    return n;
}

json javaPlatformEntry() {
    auto r = httpGet(kJavaAll);
    if (r.status != 200) throw std::runtime_error(tl("Не удалось получить список Java: HTTP ") + std::to_string(r.status));
    json all = json::parse(r.body);
    const std::string plat = javaPlatform();
    if (!all.contains(plat)) throw std::runtime_error(tl("Mojang не выпускает Java для этой системы (") + plat + ")");
    return all[plat];
}
}

fs::path Launcher::javaExe(const std::string& component) const { return root / "java" / component / javaRelExe(); }

std::vector<JavaRuntime> Launcher::installedJavaRuntimes() const {
    std::vector<JavaRuntime> out;
    std::error_code ec;
    const fs::path dir = root / "java";
    if (!fs::exists(dir, ec)) return out;
    for (auto& e : fs::directory_iterator(dir, ec)) {
        if (!e.is_directory(ec)) continue;
        JavaRuntime rt;
        rt.component = e.path().filename().string();
        rt.exe = javaExe(rt.component);
        if (!fs::exists(rt.exe, ec)) continue;
        json info = readJson(e.path() / ".slac-java.json", json::object());
        rt.installed = true;
        rt.installedVersion = rt.version = info.value("version", "");
        rt.major = javaMajor(rt.version);
        out.push_back(rt);
    }
    std::sort(out.begin(), out.end(), [](const JavaRuntime& a, const JavaRuntime& b) { return a.major > b.major; });
    return out;
}

std::vector<JavaRuntime> Launcher::javaRuntimes() {
    json plat = javaPlatformEntry();
    std::map<std::string, JavaRuntime> installed;
    for (auto& rt : installedJavaRuntimes()) installed[rt.component] = rt;
    std::vector<JavaRuntime> out;
    for (auto& [comp, arr] : plat.items()) {
        if (comp == "minecraft-java-exe" || comp == "java-runtime-gamma-snapshot") continue;
        if (!arr.is_array() || arr.empty()) continue;
        JavaRuntime rt;
        rt.component = comp;
        rt.version = arr[0]["version"].value("name", "");
        rt.major = javaMajor(rt.version);
        rt.exe = javaExe(comp);
        auto it = installed.find(comp);
        if (it != installed.end()) {
            rt.installed = true;
            rt.installedVersion = it->second.installedVersion;
        }
        out.push_back(rt);
    }
    std::sort(out.begin(), out.end(), [](const JavaRuntime& a, const JavaRuntime& b) {
        return a.major != b.major ? a.major > b.major : a.component < b.component;
    });
    return out;
}

fs::path Launcher::installJava(const std::string& component) {
    cancel_ = false;
    return installJavaImpl(component);
}

fs::path Launcher::installJavaImpl(const std::string& component) {
    struct Scope {
        std::function<void()> f;
        ~Scope() { f(); }
    } scope{[this] {
        dlDone_ = 0;
        dlTotal_ = 0;
        if (onProgress) onProgress(0, 0, "");
    }};

    json plat = javaPlatformEntry();
    if (!plat.contains(component) || !plat[component].is_array() || plat[component].empty())
        throw std::runtime_error("Java «" + component + tl("» недоступна для этой системы"));
    const json& entry = plat[component][0];
    const std::string version = entry["version"].value("name", "");
    const fs::path dir = root / "java" / component;

    report(tl("Установка Java ") + version + "...");
    auto mr = httpGet(entry["manifest"]["url"].get<std::string>());
    if (mr.status != 200) throw std::runtime_error(tl("Не удалось получить состав Java: HTTP ") + std::to_string(mr.status));
    json manifest = json::parse(mr.body);

    std::vector<Need> needs;
    std::vector<fs::path> executables;
    for (auto& [rel, f] : manifest["files"].items()) {
        if (rel.find("..") != std::string::npos || (!rel.empty() && (rel[0] == '/' || rel[0] == '\\'))) continue;
        const fs::path p = dir / fs::path(rel);
        const std::string type = f.value("type", "");
        if (type == "directory") {
            fs::create_directories(p);
        } else if (type == "file" && f.contains("downloads") && f["downloads"].contains("raw")) {
            const json& raw = f["downloads"]["raw"];
            needs.push_back({raw["url"].get<std::string>(), p, raw.value("sha1", ""), raw.value("size", 0LL)});
            if (f.value("executable", false)) executables.push_back(p);
        }
#ifndef _WIN32
        else if (type == "link") {
            std::error_code ec;
            fs::create_directories(p.parent_path(), ec);
            fs::create_symlink(f.value("target", ""), p, ec);
        }
#endif
    }

    long long total = 0;
    for (auto& n : needs)
        if (needsDownload(n)) total += std::max(0LL, n.size);
    dlDone_ = 0;
    dlTotal_ = total;
    lastEmitMs_ = 0;
    stage_ = "Java " + version;

    std::atomic<int> failed{0};
    std::mutex m;
    std::string firstError;
    parallelFor(needs.size(), 8, [&](size_t i) {
        if (cancel_) return;
        try {
            ensureFile(needs[i].url, needs[i].path, needs[i].sha1, needs[i].size);
        } catch (const std::exception& e) {
            failed++;
            std::lock_guard<std::mutex> lk(m);
            if (firstError.empty()) firstError = e.what();
        }
    });
    if (cancel_) throw std::runtime_error(kCancelled);
    if (failed)
        throw std::runtime_error(tl("Не удалось скачать Java: ") + std::to_string(failed.load()) + tl(" файлов. ") + firstError);
    emitProgress(true);

#ifndef _WIN32
    for (auto& p : executables) {
        std::error_code ec;
        fs::permissions(p, fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec,
                        fs::perm_options::add, ec);
    }
#endif
    writeJson(dir / ".slac-java.json", {{"component", component}, {"version", version}});
    report("Java " + version + tl(" установлена"));
    return javaExe(component);
}

void Launcher::removeJava(const std::string& component) {
    if (component.empty() || component.find_first_of("/\\.") != std::string::npos) return;
    fs::remove_all(root / "java" / component);
}

int Launcher::requiredJavaMajor(const Instance& inst) const {
    json v = readJson(root / "versions" / inst.mcVersion / (inst.mcVersion + ".json"), json::object());
    if (v.contains("javaVersion") && v["javaVersion"].is_object()) return v["javaVersion"].value("majorVersion", 0);
    return 0;
}

std::string Launcher::resolveJava(const Instance& inst, const json& v) {
    if (!inst.javaPath.empty()) return inst.javaPath;
    if (!cfg.javaPath.empty()) return cfg.javaPath;

    std::string comp = "jre-legacy";
    if (v.contains("javaVersion") && v["javaVersion"].is_object())
        comp = v["javaVersion"].value("component", comp);
    const fs::path exe = javaExe(comp);
    if (fs::exists(exe)) return exe.string();
    try {
        return installJavaImpl(comp).string();
    } catch (const std::exception& e) {
        if (std::string(e.what()) == kCancelled) throw;
        report(std::string(tl("Не удалось скачать Java: ")) + e.what() + tl(". Пробую системную."));
#ifdef _WIN32
        return "javaw";
#else
        return "java";
#endif
    }
}
