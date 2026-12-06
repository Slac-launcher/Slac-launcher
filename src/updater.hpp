#pragma once
#include <string>
#include "util.hpp"

#define SLAC_VERSION "1.6.0"

#define SLAC_GITHUB_REPO "https://github.com/Slac-launcher/Slac-launcher"

#define SLAC_TRANSLATIONS_REPO "https://github.com/Slac-launcher/Slac-translation" 
#define SLAC_TRANSLATIONS_BRANCH "main"

inline constexpr const char* kAppVersion = SLAC_VERSION;
inline constexpr const char* kUpdateRepo = SLAC_GITHUB_REPO;
inline constexpr const char* kTranslationsRepo = SLAC_TRANSLATIONS_REPO;
inline constexpr const char* kTranslationsBranch = SLAC_TRANSLATIONS_BRANCH;

std::string normalizeGithubRepo(std::string repo);

struct ReleaseInfo {
    std::string tag;
    std::string version;
    std::string name;
    std::string notes;
    std::string pageUrl;
    std::string publishedAt;
    std::string setupUrl, setupName;
    long long setupSize = 0;
    std::string portableUrl, portableName;
    long long portableSize = 0;
};

ReleaseInfo fetchLatestRelease(const std::string& repo);

bool isNewerVersion(const std::string& a, const std::string& b);
