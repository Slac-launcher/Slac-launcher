#pragma once
#include <atomic>
#include <cctype>
#include <functional>
#include <map>
#include <string>
#include <vector>
#include "accounts.hpp"
#include "util.hpp"

inline constexpr const char* kBuiltinMsClientId = "";

inline constexpr const char* kBuiltinCurseForgeKey = "";

inline std::string cleanApiKey(const std::string& key) {
    std::string out;
    for (char c : key)
        if (!std::isspace(static_cast<unsigned char>(c))) out += c;
    while (!out.empty() && (out.front() == '"' || out.front() == '\x27')) out.erase(0, 1);
    while (!out.empty() && (out.back() == '"' || out.back() == '\x27')) out.pop_back();
    return out;
}

inline constexpr const char* kCancelled = "Отменено";

struct Config {
    std::string javaPath;
    std::string msClientId;
    std::string curseforgeKey;
    std::string language;
    int memoryMb = 4096;
    bool lightTheme = false;
    bool discordRpc = true;
};

struct JavaRuntime {
    std::string component;
    std::string version;
    int major = 0;
    bool installed = false;
    std::string installedVersion;
    fs::path exe;
};

struct Instance {
    std::string name;
    std::string mcVersion;
    std::string loader = "vanilla";
    std::string group;
    std::string loaderVersion;
    std::string versionId;
    std::string extraJvmArgs;
    std::string javaPath;
    bool openConsole = false;
    int memoryMb = 4096;
    fs::path dir;

    fs::path gameDir() const { return dir / ".minecraft"; }
    fs::path contentRoot;
};

class Launcher {
public:
    explicit Launcher(fs::path root);

    fs::path root;
    Config cfg;
    AccountStore accounts;

    Instance createInstance(const std::string& name, const std::string& mcVersion,
        const std::string& loader, const std::string& loaderVersion = "",
        const std::string& group = "");
    Instance createAndInstall(const std::string& name, const std::string& mcVersion,
        const std::string& loader, const std::string& loaderVersion = "",
        const std::string& group = "");
    void install(const Instance& inst);
    Instance prepareVersion(const Instance& inst, const std::string& mcVersion,
        const std::string& loader, const std::string& loaderVersion);

    std::string msClientId() const { return cfg.msClientId.empty() ? kBuiltinMsClientId : cfg.msClientId; }

    std::string curseforgeKey() const {
        return cleanApiKey(cleanApiKey(cfg.curseforgeKey).empty() ? kBuiltinCurseForgeKey : cfg.curseforgeKey);
    }

    std::vector<Instance> listInstances();
    Instance getInstance(const std::string& name);
    void updateInstance(Instance& instance);
    void saveConfig();

    std::function<void(const std::string&)> onStatus;

    std::function<void(long long done, long long total, const std::string& stage)> onProgress;
    void cancelDownload() { cancel_ = true; }
    void stopGame() { stopGame_ = true; }

    std::vector<JavaRuntime> javaRuntimes();
    std::vector<JavaRuntime> installedJavaRuntimes() const;
    fs::path installJava(const std::string& component);
    void removeJava(const std::string& component);
    fs::path javaExe(const std::string& component) const;
    std::string resolveJava(const Instance& inst, const json& version);
    int requiredJavaMajor(const Instance& inst) const;

    std::function<void(const std::string&, const std::string&)> onGameOutput;

    int play(const Instance& inst, Account& acc);

private:
    json loadVersionJson(const std::string& id);
    json resolve(const std::string& id);
    void installFabricLike(Instance& inst);
    void installForgeLike(Instance& inst);
    void report(const std::string& s) { if (onStatus) onStatus(s); }
    void saveInstance(const Instance& inst);
    void ensureFile(const std::string& url, const fs::path& dst, const std::string& sha1,
        long long size);
    fs::path ensureAuthlib();
    void installAll(const json& v, std::vector<fs::path>& libPaths);
    void addBytes(long long n);
    void emitProgress(bool force);
    fs::path installJavaImpl(const std::string& component);

    std::atomic<bool> cancel_{false};
    std::atomic<bool> stopGame_{false};
    std::atomic<long long> dlDone_{0}, dlTotal_{0}, lastEmitMs_{0};
    std::string stage_;
};
