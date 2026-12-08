#include "steam/LibraryOrganizer.hpp"
#include "core/Logger.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <map>
#include <nlohmann/json.hpp>
#include <regex>
#include <set>
#include <sstream>
#include <thread>
#include <unordered_map>

#ifdef _WIN32
#include <windows.h>
#include <tlhelp32.h>
#else
#include <csignal>
#include <sys/types.h>
#include <unistd.h>
#endif

namespace steamvault {

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

constexpr uint64_t kSteamId64Base          = 76561197960265728ULL;
constexpr const char* kCollectionKeyPrefix = "user-collections.";
constexpr const char* kSteamPlusIdPrefix   = "uc-steamplus-";
constexpr const char* kHiddenKey           = "user-collections.hidden";
constexpr const char* kFavoriteKey         = "user-collections.favorite";

int64_t nowUnix() {
    return std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

std::string timestampFolderString() {
    auto now = std::chrono::system_clock::now();
    std::time_t tt = std::chrono::system_clock::to_time_t(now);
    std::tm tmBuf{};
#ifdef _WIN32
    localtime_s(&tmBuf, &tt);
#else
    localtime_r(&tt, &tmBuf);
#endif
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        now.time_since_epoch()).count() % 1000;
    std::ostringstream oss;
    oss << std::put_time(&tmBuf, "%Y%m%d-%H%M%S")
        << "-" << std::setw(3) << std::setfill('0') << ms;
    return oss.str();
}

std::string readFileUtf8(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in.is_open()) return {};
    std::ostringstream oss;
    oss << in.rdbuf();
    return oss.str();
}

bool writeFileAtomicUtf8(const fs::path& p, const std::string& content) {
    std::error_code ec;
    if (p.has_parent_path()) {
        fs::create_directories(p.parent_path(), ec);
    }
    fs::path tmp = p;
    tmp += ".steamplus.tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) return false;
        out.write(content.data(), static_cast<std::streamsize>(content.size()));
        if (!out.good()) return false;
    }
    fs::rename(tmp, p, ec);
    if (ec) {
        fs::remove(p, ec);
        ec.clear();
        fs::rename(tmp, p, ec);
        if (ec) {
            fs::remove(tmp, ec);
            return false;
        }
    }
    return true;
}

// Normalize UTF-8 Latin accented characters to plain lowercase ASCII
std::string foldLatinToAsciiLower(const std::string& input) {
    std::string out;
    out.reserve(input.size());

    for (size_t i = 0; i < input.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(input[i]);
        if (c < 0x80) {
            out.push_back(static_cast<char>(std::tolower(c)));
        } else if (c == 0xC3 && i + 1 < input.size()) {
            unsigned char n = static_cast<unsigned char>(input[i + 1]);
            unsigned char base = (n >= 0xA0) ? static_cast<unsigned char>(n - 0x20) : n;
            if (base >= 0x80 && base <= 0x86) out.push_back('a');      // À..Æ
            else if (base == 0x87) out.push_back('c');                 // Ç
            else if (base >= 0x88 && base <= 0x8B) out.push_back('e'); // È..Ë
            else if (base >= 0x8C && base <= 0x8F) out.push_back('i'); // Ì..Ï
            else if (base == 0x91) out.push_back('n');                 // Ñ
            else if ((base >= 0x92 && base <= 0x96) || base == 0x98) out.push_back('o'); // Ò..Ö, Ø
            else if (base >= 0x99 && base <= 0x9C) out.push_back('u'); // Ù..Ü
            else if (base == 0x9D || n == 0xBF) out.push_back('y');    // Ý, ÿ
            else out.push_back(' ');
            ++i;
        } else if (c == 0xC5 && i + 1 < input.size()) {
            unsigned char n = static_cast<unsigned char>(input[i + 1]);
            if (n == 0x92 || n == 0x93) out.push_back('o');            // Œ, œ
            else if (n == 0xA0 || n == 0xA1) out.push_back('s');       // Š, š
            else if (n == 0xB8 || n == 0xBD || n == 0xBE) {            // Ÿ, Ž, ž
                out.push_back(n == 0xB8 ? 'y' : 'z');
            } else {
                out.push_back(' ');
            }
            ++i;
        } else if (c >= 0xE0 && i + 2 < input.size()) {
            out.push_back(' ');
            i += 2;
        } else if (c >= 0xF0 && i + 3 < input.size()) {
            out.push_back(' ');
            i += 3;
        }
    }
    return out;
}

std::vector<std::string> tokenizeAsciiWords(const std::string& foldedLower) {
    std::vector<std::string> words;
    std::string cur;
    for (unsigned char c : foldedLower) {
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
            cur.push_back(static_cast<char>(c));
        } else if (!cur.empty()) {
            words.push_back(std::move(cur));
            cur.clear();
        }
    }
    if (!cur.empty()) {
        words.push_back(std::move(cur));
    }
    return words;
}

int64_t parseVersionInt(const json& obj) {
    if (!obj.is_object() || !obj.contains("version")) return 0;
    try {
        if (obj["version"].is_string()) {
            return static_cast<int64_t>(std::stoll(obj["version"].get<std::string>()));
        }
        if (obj["version"].is_number_integer()) {
            return obj["version"].get<int64_t>();
        }
    } catch (...) {}
    return 0;
}

fs::path backupsRootDir(const fs::path& userdataDir) {
    return userdataDir / "config" / "cloudstorage-steamplus-backups";
}

fs::path managedHiddenStatePath(const fs::path& userdataDir) {
    return backupsRootDir(userdataDir) / "steamplus_managed_hidden.json";
}

fs::path managedCollectionsStatePath(const fs::path& userdataDir) {
    return backupsRootDir(userdataDir) / "steamplus_managed_collections.json";
}

std::set<uint32_t> loadManagedHiddenSet(const fs::path& userdataDir) {
    std::set<uint32_t> out;
    fs::path p = managedHiddenStatePath(userdataDir);
    std::error_code ec;
    if (!fs::is_regular_file(p, ec)) return out;
    try {
        auto j = json::parse(readFileUtf8(p));
        if (j.is_array()) {
            for (const auto& item : j) {
                if (item.is_number_unsigned() || item.is_number_integer()) {
                    uint32_t id = item.get<uint32_t>();
                    if (id > 0) out.insert(id);
                }
            }
        }
    } catch (...) {}
    return out;
}

void saveManagedHiddenSet(const fs::path& userdataDir, const std::vector<uint32_t>& ids) {
    json arr = json::array();
    for (uint32_t id : ids) {
        if (id > 0) arr.push_back(id);
    }
    writeFileAtomicUtf8(managedHiddenStatePath(userdataDir), arr.dump());
}

std::set<std::string> loadManagedCollectionKeys(const fs::path& userdataDir) {
    std::set<std::string> out;
    fs::path p = managedCollectionsStatePath(userdataDir);
    std::error_code ec;
    if (!fs::is_regular_file(p, ec)) return out;
    try {
        auto j = json::parse(readFileUtf8(p));
        if (j.is_array()) {
            for (const auto& item : j) {
                if (item.is_string() && !item.get<std::string>().empty()) {
                    out.insert(item.get<std::string>());
                }
            }
        }
    } catch (...) {}
    return out;
}

void saveManagedCollectionKeys(const fs::path& userdataDir, const std::set<std::string>& keys) {
    json arr = json::array();
    for (const auto& k : keys) {
        if (!k.empty()) arr.push_back(k);
    }
    writeFileAtomicUtf8(managedCollectionsStatePath(userdataDir), arr.dump());
}

std::string createCloudStorageBackup(const fs::path& userdataDir) {
    std::error_code ec;
    fs::path cfgDir = userdataDir / "config";
    fs::path cloudDir = cfgDir / "cloudstorage";
    fs::path rootBak = backupsRootDir(userdataDir);
    fs::create_directories(rootBak, ec);

    std::vector<fs::path> targets;
    fs::path initialBak = rootBak / "initial";
    if (!fs::exists(initialBak, ec)) {
        targets.push_back(initialBak);
    }
    fs::path stampedBak = rootBak / timestampFolderString();
    targets.push_back(stampedBak);

    const std::vector<fs::path> filesToCopy = {
        cloudDir / "cloud-storage-namespace-1.json",
        cloudDir / "cloud-storage-namespaces.json",
        cloudDir / "cloud-storage-namespace-1.modified.json",
        cfgDir / "localconfig.vdf"
    };

    for (const auto& destDir : targets) {
        fs::create_directories(destDir, ec);
        for (const auto& src : filesToCopy) {
            if (fs::is_regular_file(src, ec)) {
                fs::copy_file(src, destDir / src.filename(), fs::copy_options::overwrite_existing, ec);
            }
        }
    }

    // Prune older timestamped backups (keep last 15 + "initial")
    std::vector<fs::path> stampedDirs;
    for (const auto& entry : fs::directory_iterator(rootBak, ec)) {
        if (!entry.is_directory(ec)) continue;
        std::string fn = entry.path().filename().string();
        if (fn == "initial") continue;
        stampedDirs.push_back(entry.path());
    }
    std::sort(stampedDirs.begin(), stampedDirs.end());
    if (stampedDirs.size() > 15) {
        for (size_t i = 0; i + 15 < stampedDirs.size(); ++i) {
            fs::remove_all(stampedDirs[i], ec);
        }
    }

    return stampedBak.string();
}

struct SurvivingVdfCollection {
    std::string id;
    std::vector<uint32_t> added;
    std::vector<uint32_t> removed;
};

// Update legacy "user-collections" line inside localconfig.vdf if present,
// purging all deleted/deduplicated IDs so Steam never re-imports duplicates!
void syncLegacyLocalConfigVdf(const fs::path& localConfigPath,
                              const std::vector<SurvivingVdfCollection>& surviving,
                              const std::set<std::string>& deletedIds,
                              const std::set<uint32_t>& hiddenSet,
                              const std::vector<uint32_t>& hiddenRemoved) {
    std::error_code ec;
    if (!fs::is_regular_file(localConfigPath, ec)) return;

    std::string content = readFileUtf8(localConfigPath);
    if (content.empty()) return;

    const std::string marker = "\"user-collections\"";
    size_t keyPos = content.find(marker);
    if (keyPos == std::string::npos) return;

    size_t lineEnd = content.find('\n', keyPos);
    if (lineEnd == std::string::npos) lineEnd = content.size();

    size_t valStart = content.find('"', keyPos + marker.size());
    if (valStart == std::string::npos || valStart >= lineEnd) return;

    std::string unescaped;
    size_t pos = valStart + 1;
    bool foundEnd = false;
    size_t valEnd = pos;
    while (pos < lineEnd) {
        char ch = content[pos];
        if (ch == '\\' && pos + 1 < lineEnd) {
            char next = content[pos + 1];
            if (next == '"' || next == '\\') {
                unescaped.push_back(next);
                pos += 2;
                continue;
            }
        }
        if (ch == '"') {
            foundEnd = true;
            valEnd = pos;
            break;
        }
        unescaped.push_back(ch);
        ++pos;
    }
    if (!foundEnd) return;

    json vdfObj = json::object();
    try {
        auto parsed = json::parse(unescaped);
        if (parsed.is_object()) vdfObj = std::move(parsed);
    } catch (...) {
        return;
    }

    // Purge old SteamPlus keys & any deleted duplicate IDs
    std::vector<std::string> toErase;
    for (auto it = vdfObj.begin(); it != vdfObj.end(); ++it) {
        if (it.key().rfind(kSteamPlusIdPrefix, 0) == 0 || deletedIds.count(it.key()) > 0) {
            toErase.push_back(it.key());
        }
    }
    for (const auto& k : toErase) {
        vdfObj.erase(k);
    }

    for (const auto& col : surviving) {
        vdfObj[col.id] = {
            {"id", col.id},
            {"added", col.added},
            {"removed", col.removed}
        };
    }

    vdfObj["hidden"] = {
        {"id", "hidden"},
        {"added", std::vector<uint32_t>(hiddenSet.begin(), hiddenSet.end())},
        {"removed", hiddenRemoved}
    };

    std::string rawJson = vdfObj.dump();
    std::string escaped;
    escaped.reserve(rawJson.size() * 2);
    for (char ch : rawJson) {
        if (ch == '\\' || ch == '"') escaped.push_back('\\');
        escaped.push_back(ch);
    }

    std::string updated = content.substr(0, valStart + 1) + escaped + content.substr(valEnd);
    writeFileAtomicUtf8(localConfigPath, updated);
}

std::vector<uint32_t> extractAppIdArray(const json& obj, const char* fieldName) {
    std::vector<uint32_t> out;
    if (!obj.is_object() || !obj.contains(fieldName) || !obj[fieldName].is_array()) return out;
    for (const auto& item : obj[fieldName]) {
        if (item.is_number_unsigned() || item.is_number_integer()) {
            uint32_t id = item.get<uint32_t>();
            if (id > 0) out.push_back(id);
        }
    }
    return out;
}

} // namespace

std::string LibraryOrganizer::normalizeCategoryName(const std::string& rawName) {
    std::string folded = foldLatinToAsciiLower(rawName);
    std::string trimmed;
    trimmed.reserve(folded.size());
    bool inSpace = true; // trim leading spaces
    for (unsigned char c : folded) {
        if (std::isspace(c)) {
            if (!inSpace) {
                trimmed.push_back(' ');
                inSpace = true;
            }
        } else {
            trimmed.push_back(static_cast<char>(c));
            inSpace = false;
        }
    }
    if (!trimmed.empty() && trimmed.back() == ' ') {
        trimmed.pop_back();
    }

    // Alias common equivalents so "Démo", "Démos", "Demo", "Demos" NEVER duplicate
    if (trimmed == "demo") {
        return "demos";
    }
    if (trimmed == "#") {
        return "0-9";
    }
    return trimmed;
}

bool LibraryOrganizer::detectIsDemo(const OwnedGame& game, bool includePlaytestsAndPrologues) {
    if (game.isDemo) return true;

    for (const auto& cat : game.categories) {
        std::string foldedCat = foldLatinToAsciiLower(cat);
        if (foldedCat == "game demo" || foldedCat == "demo du jeu" ||
            foldedCat == "demo de jeu" || foldedCat == "demo") {
            return true;
        }
    }

    std::string folded = foldLatinToAsciiLower(game.name);
    auto words = tokenizeAsciiWords(folded);
    for (size_t i = 0; i < words.size(); ++i) {
        const auto& w = words[i];
        if (w == "demo") {
            return true;
        }
        if (includePlaytestsAndPrologues && (w == "playtest" || w == "prologue")) {
            return true;
        }
        if (w == "playable" && i + 1 < words.size() && words[i + 1] == "teaser") {
            return true;
        }
        if (w == "trial" && ((i > 0 && words[i - 1] == "free") ||
                             (i + 1 < words.size() && words[i + 1] == "version"))) {
            return true;
        }
    }
    return false;
}

std::string LibraryOrganizer::computeAlphabetBucket(const std::string& title, bool stripLeadingArticle) {
    std::string s = title;

    auto trimLeadingPunct = [](const std::string& str) -> std::string {
        size_t idx = 0;
        while (idx < str.size()) {
            unsigned char c = static_cast<unsigned char>(str[idx]);
            if (c < 0x80) {
                if (std::isalnum(c)) break;
                ++idx;
            } else if (c >= 0xE0 && idx + 2 < str.size()) {
                unsigned char b1 = static_cast<unsigned char>(str[idx + 1]);
                if (c == 0xE2 && (b1 >= 0x80 && b1 <= 0x9F)) {
                    idx += 3;
                    continue;
                }
                break;
            } else {
                break;
            }
        }
        return str.substr(idx);
    };

    s = trimLeadingPunct(s);
    if (stripLeadingArticle && s.size() > 4) {
        std::string prefix4 = s.substr(0, 4);
        for (char& ch : prefix4) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        if (prefix4 == "the ") {
            std::string rest = trimLeadingPunct(s.substr(4));
            if (!rest.empty()) s = std::move(rest);
        }
    }

    if (s.empty()) return "0-9";

    std::string folded = foldLatinToAsciiLower(s);
    for (unsigned char c : folded) {
        if (c == ' ') continue;
        if (c >= 'a' && c <= 'z') {
            return std::string(1, static_cast<char>(std::toupper(c)));
        }
        if (c >= '0' && c <= '9') {
            return "0-9";
        }
        break;
    }
    return "0-9";
}

LibrarySortPlan LibraryOrganizer::buildSortPlan(const std::vector<OwnedGame>& games, const AppConfig& cfg) {
    LibrarySortPlan plan;
    std::unordered_set<uint32_t> seenApps;

    std::map<std::string, std::vector<uint32_t>> azBuckets;
    std::vector<uint32_t> demoCollectionApps;
    std::set<uint32_t> hiddenSet;

    std::string desiredDemoName = cfg.sortDemosCategoryName.empty() ? "Demos" : cfg.sortDemosCategoryName;
    std::string normDemoName = normalizeCategoryName(desiredDemoName);

    for (const auto& g : games) {
        if (g.appId == 0) continue;
        if (!seenApps.insert(g.appId).second) continue;

        ++plan.totalGames;
        bool isDemo = detectIsDemo(g, cfg.sortIncludePlaytestsAsDemos);
        if (isDemo) {
            plan.demoAppIds.push_back(g.appId);
            ++plan.demoCount;
        }

        if (g.isHidden) {
            hiddenSet.insert(g.appId);
            continue;
        }

        if (isDemo) {
            switch (cfg.demoSortMode) {
                case DemoSortMode::SeparateCategory:
                    demoCollectionApps.push_back(g.appId);
                    break;
                case DemoSortMode::HideGames:
                    hiddenSet.insert(g.appId);
                    break;
                case DemoSortMode::CategoryAndHide:
                    demoCollectionApps.push_back(g.appId);
                    hiddenSet.insert(g.appId);
                    break;
            }
            continue;
        }

        if (cfg.sortEnableAZ) {
            std::string bucket = computeAlphabetBucket(g.name, cfg.sortStripLeadingArticle);
            azBuckets[bucket].push_back(g.appId);
            ++plan.categorizedAZCount;
        }
    }

    std::set<std::string> emittedNormNames;

    auto formatBucketCollection = [&](const std::string& bucket, std::vector<uint32_t>& ids) {
        if (ids.empty()) return;
        std::string displayName = cfg.sortCategoryPrefix + bucket;
        std::string norm = normalizeCategoryName(displayName);
        // Never allow an A-Z category to collide in name with the Demos category or another bucket
        if (!demoCollectionApps.empty() && norm == normDemoName) {
            for (uint32_t appId : ids) demoCollectionApps.push_back(appId);
            return;
        }
        if (!emittedNormNames.insert(norm).second) return;

        std::sort(ids.begin(), ids.end());
        ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
        GeneratedCollection col;
        std::string slug = (bucket == "0-9") ? "09" : std::string(1, static_cast<char>(std::tolower(bucket[0])));
        col.id = std::string(kSteamPlusIdPrefix) + "az-" + slug;
        col.bucketCode = bucket;
        col.name = displayName;
        col.appIds = std::move(ids);
        col.isDemoCollection = false;
        plan.collections.push_back(std::move(col));
    };

    if (auto it09 = azBuckets.find("0-9"); it09 != azBuckets.end()) {
        formatBucketCollection("0-9", it09->second);
    }
    for (char letter = 'A'; letter <= 'Z'; ++letter) {
        std::string b(1, letter);
        if (auto it = azBuckets.find(b); it != azBuckets.end()) {
            formatBucketCollection(b, it->second);
        }
    }

    if (!demoCollectionApps.empty()) {
        std::sort(demoCollectionApps.begin(), demoCollectionApps.end());
        demoCollectionApps.erase(std::unique(demoCollectionApps.begin(), demoCollectionApps.end()),
                                 demoCollectionApps.end());
        GeneratedCollection demoCol;
        demoCol.id = std::string(kSteamPlusIdPrefix) + "demos";
        demoCol.bucketCode = "DEMOS";
        demoCol.name = desiredDemoName;
        demoCol.appIds = std::move(demoCollectionApps);
        demoCol.isDemoCollection = true;
        plan.collections.push_back(std::move(demoCol));
    }

    std::sort(plan.demoAppIds.begin(), plan.demoAppIds.end());
    plan.hiddenAppIds.assign(hiddenSet.begin(), hiddenSet.end());
    plan.hiddenCount = static_cast<int>(plan.hiddenAppIds.size());
    return plan;
}

std::string LibraryOrganizer::detectSteamInstallPath(const std::string& customOverride) {
    std::error_code ec;
    if (!customOverride.empty() && fs::is_directory(customOverride, ec)) {
        return fs::path(customOverride).string();
    }

#ifdef _WIN32
    auto queryRegStr = [](HKEY root, const char* subKey, const char* valueName) -> std::string {
        HKEY hKey = nullptr;
        if (RegOpenKeyExA(root, subKey, 0, KEY_READ, &hKey) != ERROR_SUCCESS) return {};
        char buf[MAX_PATH * 2] = {};
        DWORD sz = sizeof(buf);
        DWORD type = 0;
        std::string res;
        if (RegQueryValueExA(hKey, valueName, nullptr, &type, reinterpret_cast<LPBYTE>(buf), &sz) == ERROR_SUCCESS) {
            if (type == REG_SZ || type == REG_EXPAND_SZ) res = buf;
        }
        RegCloseKey(hKey);
        return res;
    };

    std::string regPath = queryRegStr(HKEY_CURRENT_USER, "Software\\Valve\\Steam", "SteamPath");
    if (!regPath.empty() && fs::is_directory(regPath, ec)) {
        return fs::path(regPath).make_preferred().string();
    }
    regPath = queryRegStr(HKEY_LOCAL_MACHINE, "SOFTWARE\\WOW6432Node\\Valve\\Steam", "InstallPath");
    if (!regPath.empty() && fs::is_directory(regPath, ec)) {
        return fs::path(regPath).make_preferred().string();
    }

    std::vector<std::string> candidates = {
        "C:\\Program Files (x86)\\Steam",
        "C:\\Program Files\\Steam",
        "D:\\Steam"
    };
    if (const char* pf86 = std::getenv("ProgramFiles(x86)")) {
        candidates.insert(candidates.begin(), std::string(pf86) + "\\Steam");
    }
    for (const auto& c : candidates) {
        if (fs::is_directory(c, ec)) return fs::path(c).make_preferred().string();
    }
#else
    if (const char* home = std::getenv("HOME")) {
        std::vector<fs::path> candidates = {
            fs::path(home) / ".steam" / "steam",
            fs::path(home) / ".local" / "share" / "Steam",
            fs::path(home) / ".steam" / "root",
            fs::path(home) / ".var" / "app" / "com.valvesoftware.Steam" / ".local" / "share" / "Steam"
        };
        for (const auto& c : candidates) {
            if (fs::is_directory(c, ec)) return c.string();
        }
    }
#endif
    return {};
}

uint32_t LibraryOrganizer::steamId64ToAccountId(const std::string& steamId64) {
    if (steamId64.empty()) return 0;
    try {
        uint64_t val = std::stoull(steamId64);
        if (val > kSteamId64Base) {
            return static_cast<uint32_t>(val - kSteamId64Base);
        }
    } catch (...) {}
    return 0;
}

std::string LibraryOrganizer::resolveUserdataAccountDir(const std::string& steamPath, const std::string& steamId64) {
    if (steamPath.empty()) return {};
    std::error_code ec;
    fs::path userdataRoot = fs::path(steamPath) / "userdata";
    if (!fs::is_directory(userdataRoot, ec)) return {};

    uint32_t accountId = steamId64ToAccountId(steamId64);
    if (accountId > 0) {
        fs::path exact = userdataRoot / std::to_string(accountId);
        if (fs::is_directory(exact, ec)) {
            return exact.string();
        }
    }

    fs::path bestDir;
    fs::file_time_type bestTime{};
    bool hasBest = false;

    for (const auto& entry : fs::directory_iterator(userdataRoot, ec)) {
        if (!entry.is_directory(ec)) continue;
        std::string name = entry.path().filename().string();
        if (name.empty() || name == "0" || name == "ac") continue;
        bool allDigits = std::all_of(name.begin(), name.end(),
                                     [](unsigned char c) { return std::isdigit(c) != 0; });
        if (!allDigits) continue;

        fs::path cloudFile = entry.path() / "config" / "cloudstorage" / "cloud-storage-namespace-1.json";
        fs::path localCfg  = entry.path() / "config" / "localconfig.vdf";
        fs::file_time_type t{};
        if (fs::is_regular_file(cloudFile, ec)) {
            t = fs::last_write_time(cloudFile, ec);
        } else if (fs::is_regular_file(localCfg, ec)) {
            t = fs::last_write_time(localCfg, ec);
        } else {
            t = fs::last_write_time(entry.path(), ec);
        }

        if (!hasBest || t > bestTime) {
            bestTime = t;
            bestDir = entry.path();
            hasBest = true;
        }
    }

    if (hasBest) return bestDir.string();
    if (accountId > 0) return (userdataRoot / std::to_string(accountId)).string();
    return {};
}

std::unordered_set<uint32_t> LibraryOrganizer::readSteamHiddenApps(const std::string& userdataDir) {
    std::unordered_set<uint32_t> hidden;
    if (userdataDir.empty()) return hidden;

    std::error_code ec;
    fs::path cloudPath = fs::path(userdataDir) / "config" / "cloudstorage" / "cloud-storage-namespace-1.json";
    if (!fs::is_regular_file(cloudPath, ec)) return hidden;

    try {
        auto arr = json::parse(readFileUtf8(cloudPath));
        if (!arr.is_array()) return hidden;

        for (const auto& pair : arr) {
            if (!pair.is_array() || pair.size() < 2 || !pair[0].is_string()) continue;
            if (pair[0].get<std::string>() != kHiddenKey) continue;

            const auto& elem = pair[1];
            if (!elem.is_object() || elem.value("is_deleted", false)) break;
            std::string valStr = elem.value("value", "");
            if (valStr.empty()) break;

            auto valObj = json::parse(valStr);
            auto remVec = extractAppIdArray(valObj, "removed");
            std::unordered_set<uint32_t> removed(remVec.begin(), remVec.end());
            for (uint32_t id : extractAppIdArray(valObj, "added")) {
                if (removed.find(id) == removed.end()) {
                    hidden.insert(id);
                }
            }
            break;
        }
    } catch (...) {}
    return hidden;
}

std::vector<OwnedGame> LibraryOrganizer::scanLocalSteamApps(const std::string& steamPath) {
    std::vector<OwnedGame> out;
    if (steamPath.empty()) return out;

    std::error_code ec;
    std::vector<fs::path> libraryRoots;
    libraryRoots.push_back(fs::path(steamPath));

    fs::path libVdf = fs::path(steamPath) / "steamapps" / "libraryfolders.vdf";
    if (fs::is_regular_file(libVdf, ec)) {
        std::string vdfText = readFileUtf8(libVdf);
        static const std::regex kPathRe(R"re("path"\s+"([^"]+)")re", std::regex::icase);
        auto begin = std::sregex_iterator(vdfText.begin(), vdfText.end(), kPathRe);
        auto end = std::sregex_iterator();
        for (auto it = begin; it != end; ++it) {
            std::string raw = (*it)[1].str();
            std::string unescaped;
            for (size_t i = 0; i < raw.size(); ++i) {
                if (raw[i] == '\\' && i + 1 < raw.size() && raw[i + 1] == '\\') {
                    unescaped.push_back('\\');
                    ++i;
                } else {
                    unescaped.push_back(raw[i]);
                }
            }
            if (fs::is_directory(unescaped, ec)) {
                libraryRoots.emplace_back(unescaped);
            }
        }
    }

    std::unordered_set<uint32_t> seen;
    static const std::regex kAppIdRe(R"re("appid"\s+"(\d+)")re", std::regex::icase);
    static const std::regex kNameRe(R"re("name"\s+"([^"]+)")re", std::regex::icase);

    for (const auto& root : libraryRoots) {
        fs::path appsDir = root / "steamapps";
        if (!fs::is_directory(appsDir, ec)) continue;
        for (const auto& entry : fs::directory_iterator(appsDir, ec)) {
            if (!entry.is_regular_file(ec)) continue;
            std::string fn = entry.path().filename().string();
            if (fn.rfind("appmanifest_", 0) != 0 || entry.path().extension() != ".acf") continue;

            std::string acf = readFileUtf8(entry.path());
            std::smatch mId, mName;
            if (!std::regex_search(acf, mId, kAppIdRe)) continue;
            uint32_t appId = static_cast<uint32_t>(std::stoul(mId[1].str()));
            if (appId == 0 || appId == 228980) continue;
            if (!seen.insert(appId).second) continue;

            OwnedGame g;
            g.appId = appId;
            if (std::regex_search(acf, mName, kNameRe)) {
                g.name = mName[1].str();
            } else {
                g.name = "App " + std::to_string(appId);
            }
            g.isDemo = detectIsDemo(g, true);
            out.push_back(std::move(g));
        }
    }
    return out;
}

bool LibraryOrganizer::isSteamRunning() {
#ifdef _WIN32
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32 pe{};
    pe.dwSize = sizeof(pe);
    bool found = false;
    if (Process32First(snap, &pe)) {
        do {
            std::string exeName = pe.szExeFile;
            for (char& ch : exeName) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            if (exeName == "steam.exe") {
                found = true;
                break;
            }
        } while (Process32Next(snap, &pe));
    }
    CloseHandle(snap);
    return found;
#else
    std::error_code ec;
    if (!fs::is_directory("/proc", ec)) return false;
    for (const auto& entry : fs::directory_iterator("/proc", ec)) {
        if (!entry.is_directory(ec)) continue;
        std::string pidStr = entry.path().filename().string();
        if (pidStr.empty() || !std::isdigit(static_cast<unsigned char>(pidStr[0]))) continue;
        std::string comm = readFileUtf8(entry.path() / "comm");
        while (!comm.empty() && (comm.back() == '\n' || comm.back() == '\r')) comm.pop_back();
        if (comm == "steam") {
            return true;
        }
    }
    return false;
#endif
}

bool LibraryOrganizer::shutdownSteamGracefully(const std::string& steamPath, int timeoutMs) {
    if (!isSteamRunning()) return true;

#ifdef _WIN32
    fs::path steamExe = fs::path(steamPath) / "steam.exe";
    std::error_code ec;
    std::string cmd = fs::is_regular_file(steamExe, ec)
        ? ("\"" + steamExe.string() + "\" -shutdown")
        : "steam.exe -shutdown";

    STARTUPINFOA si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::vector<char> mutableCmd(cmd.begin(), cmd.end());
    mutableCmd.push_back('\0');
    if (CreateProcessA(nullptr, mutableCmd.data(), nullptr, nullptr, FALSE,
                       CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
#else
    (void)steamPath;
    int rc = std::system("steam -shutdown >/dev/null 2>&1 &");
    (void)rc;
#endif

    int waited = 0;
    while (waited < timeoutMs) {
        if (!isSteamRunning()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(450));
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        waited += 300;
    }
    return !isSteamRunning();
}

bool LibraryOrganizer::relaunchSteam(const std::string& steamPath) {
#ifdef _WIN32
    std::error_code ec;
    fs::path steamExe = fs::path(steamPath) / "steam.exe";
    if (!fs::is_regular_file(steamExe, ec)) return false;

    std::string cmd = "\"" + steamExe.string() + "\"";
    STARTUPINFOA si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::vector<char> mutableCmd(cmd.begin(), cmd.end());
    mutableCmd.push_back('\0');
    if (!CreateProcessA(nullptr, mutableCmd.data(), nullptr, nullptr, FALSE,
                        DETACHED_PROCESS, nullptr, steamPath.c_str(), &si, &pi)) {
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
#else
    (void)steamPath;
    int rc = std::system("nohup steam >/dev/null 2>&1 &");
    return rc == 0;
#endif
}

LibraryApplyResult LibraryOrganizer::applyPlanToSteam(
    const LibrarySortPlan& plan,
    const std::string& steamPath,
    const std::string& userdataDir,
    bool autoRestartSteam,
    std::function<void(const std::string&)> progressCb) {

    LibraryApplyOptions opts;
    opts.autoRestartSteam = autoRestartSteam;
    opts.deduplicateCategories = true;
    opts.exclusivePerGame = true;
    opts.replaceAllCategories = false;
    return applyPlanToSteam(plan, steamPath, userdataDir, opts, std::move(progressCb));
}

LibraryApplyResult LibraryOrganizer::applyPlanToSteam(
    const LibrarySortPlan& plan,
    const std::string& steamPath,
    const std::string& userdataDir,
    const LibraryApplyOptions& opts,
    std::function<void(const std::string&)> progressCb) {

    LibraryApplyResult res;
    if (userdataDir.empty()) {
        res.message = "Dossier userdata Steam introuvable. Connecte-toi a Steam ou verifie le dossier Steam.";
        return res;
    }

    bool wasRunning = isSteamRunning();
    if (wasRunning) {
        if (!opts.autoRestartSteam) {
            res.message = "Steam est ouvert ! Ferme Steam ou coche 'Fermer et relancer Steam automatiquement'.";
            return res;
        }
        if (progressCb) progressCb("Fermeture propre du client Steam en cours...");
        Logger::instance().info("TriBiblio", "Fermeture propre de Steam (-shutdown) avant ecriture des collections...");
        if (!shutdownSteamGracefully(steamPath, 18000)) {
            res.message = "Impossible de fermer Steam automatiquement dans le delai imparti. Ferme Steam manuellement puis reessaie.";
            return res;
        }
    }

    if (progressCb) progressCb("Creation d'une sauvegarde automatique des collections...");
    fs::path udPath(userdataDir);
    res.backupDir = createCloudStorageBackup(udPath);

    fs::path cloudDir   = udPath / "config" / "cloudstorage";
    fs::path ns1Path    = cloudDir / "cloud-storage-namespace-1.json";
    fs::path nsListPath = cloudDir / "cloud-storage-namespaces.json";
    fs::path modPath    = cloudDir / "cloud-storage-namespace-1.modified.json";
    fs::path localVdf   = udPath / "config" / "localconfig.vdf";

    std::error_code ec;
    fs::create_directories(cloudDir, ec);

    json rawCatalog = json::array();
    if (fs::is_regular_file(ns1Path, ec)) {
        std::string raw = readFileUtf8(ns1Path);
        if (!raw.empty()) {
            try {
                auto parsed = json::parse(raw);
                if (parsed.is_array()) {
                    rawCatalog = std::move(parsed);
                }
            } catch (const std::exception& e) {
                res.message = std::string("Erreur lecture cloud-storage-namespace-1.json: ") + e.what();
                return res;
            }
        }
    }

    // 1. Collapse any duplicate identical top-level keys inside rawCatalog (keep highest version / latest)
    json catalog = json::array();
    std::unordered_map<std::string, size_t> keyToIndex;
    for (const auto& pair : rawCatalog) {
        if (!pair.is_array() || pair.size() < 2 || !pair[0].is_string()) {
            catalog.push_back(pair);
            continue;
        }
        std::string k = pair[0].get<std::string>();
        auto it = keyToIndex.find(k);
        if (it == keyToIndex.end()) {
            keyToIndex[k] = catalog.size();
            catalog.push_back(pair);
        } else {
            int64_t oldV = parseVersionInt(catalog[it->second][1]);
            int64_t newV = parseVersionInt(pair[1]);
            if (newV >= oldV) {
                catalog[it->second] = pair;
            }
        }
    }

    // 2. Compute highest existing version across namespace-1 and cloud-storage-namespaces.json
    int64_t maxVer = 1;
    for (const auto& pair : catalog) {
        if (pair.is_array() && pair.size() >= 2) {
            maxVer = std::max<int64_t>(maxVer, parseVersionInt(pair[1]));
        }
    }
    if (fs::is_regular_file(nsListPath, ec)) {
        try {
            auto nsArr = json::parse(readFileUtf8(nsListPath));
            if (nsArr.is_array()) {
                for (const auto& item : nsArr) {
                    if (item.is_array() && item.size() >= 2 && item[0].is_number_integer() && item[0].get<int>() == 1) {
                        if (item[1].is_string()) {
                            maxVer = std::max<int64_t>(maxVer, static_cast<int64_t>(std::stoll(item[1].get<std::string>())));
                        } else if (item[1].is_number_integer()) {
                            maxVer = std::max<int64_t>(maxVer, item[1].get<int64_t>());
                        }
                    }
                }
            }
        } catch (...) {}
    }

    std::string newVer = std::to_string(maxVer + 1);
    int64_t nowTs = nowUnix();

    // 3. Parse existing user-collections.* entries (excluding favorite & hidden)
    struct ParsedColEntry {
        size_t catalogIdx = 0;
        std::string key;
        std::string id;
        std::string name;
        std::string normName;
        bool isDeleted = false;
        bool isDynamic = false;
        bool isSteamPlusKey = false;
        json valObj = json::object();
        std::vector<uint32_t> added;
        std::vector<uint32_t> removed;
    };

    const std::string spFullPrefix = std::string(kCollectionKeyPrefix) + kSteamPlusIdPrefix;
    std::set<std::string> prevManagedKeys = loadManagedCollectionKeys(udPath);

    std::vector<ParsedColEntry> existingCols;
    for (size_t idx = 0; idx < catalog.size(); ++idx) {
        const auto& pair = catalog[idx];
        if (!pair.is_array() || pair.size() < 2 || !pair[0].is_string()) continue;
        std::string key = pair[0].get<std::string>();
        if (key.rfind(kCollectionKeyPrefix, 0) != 0) continue;
        if (key == kHiddenKey || key == kFavoriteKey) continue;

        const json& elem = pair[1];
        ParsedColEntry pce;
        pce.catalogIdx = idx;
        pce.key = key;
        pce.id = key.substr(std::strlen(kCollectionKeyPrefix));
        pce.isDeleted = !elem.is_object() || elem.value("is_deleted", false);
        pce.isSteamPlusKey = (key.rfind(spFullPrefix, 0) == 0) || (prevManagedKeys.count(key) > 0);

        if (!pce.isDeleted && elem.contains("value") && elem["value"].is_string()) {
            std::string valStr = elem["value"].get<std::string>();
            if (!valStr.empty()) {
                try {
                    pce.valObj = json::parse(valStr);
                    if (pce.valObj.is_object()) {
                        std::string vId = pce.valObj.value("id", "");
                        if (!vId.empty()) pce.id = vId;
                        pce.name = pce.valObj.value("name", "");
                        pce.normName = normalizeCategoryName(pce.name);
                        pce.isDynamic = pce.valObj.contains("filterSpec") && !pce.valObj["filterSpec"].is_null();
                        pce.added = extractAppIdArray(pce.valObj, "added");
                        pce.removed = extractAppIdArray(pce.valObj, "removed");
                    }
                } catch (...) {}
            }
        }
        existingCols.push_back(std::move(pce));
    }

    // Track actions to apply on existingCols
    enum class EntryAction { KeepUntouched, UpdateInPlace, MarkDeleted };
    std::vector<EntryAction> actions(existingCols.size(), EntryAction::KeepUntouched);
    std::vector<json> updatedValueJson(existingCols.size());
    std::set<std::string> newManagedKeys;
    std::set<std::string> deletedCollectionIds;
    std::vector<SurvivingVdfCollection> survivingVdfCols;

    // Set of all AppIDs sorted by the current plan (for exclusive single-category mode)
    std::unordered_set<uint32_t> allSortedApps;
    for (const auto& col : plan.collections) {
        for (uint32_t id : col.appIds) allSortedApps.insert(id);
    }
    for (uint32_t id : plan.hiddenAppIds) {
        allSortedApps.insert(id);
    }

    // 4. Match each target plan collection against ANY existing collection with the same normalized name or key!
    std::vector<const GeneratedCollection*> brandNewCollections;
    for (const auto& col : plan.collections) {
        std::string normTarget = normalizeCategoryName(col.name);
        std::string defaultKey = std::string(kCollectionKeyPrefix) + col.id;

        std::vector<size_t> matchingActive;
        int deletedDefaultIdx = -1;

        for (size_t i = 0; i < existingCols.size(); ++i) {
            if (actions[i] != EntryAction::KeepUntouched) continue;
            const auto& e = existingCols[i];
            if (e.isDeleted) {
                if (e.key == defaultKey) deletedDefaultIdx = static_cast<int>(i);
                continue;
            }
            if ((!normTarget.empty() && e.normName == normTarget) || e.key == defaultKey) {
                matchingActive.push_back(i);
            }
        }

        int chosenIdx = -1;
        // Prefer reusing an existing active static collection (prevents creating a second ID for the same category!)
        for (size_t idx : matchingActive) {
            if (!existingCols[idx].isDynamic) {
                if (chosenIdx < 0 || !existingCols[idx].isSteamPlusKey) {
                    // Adopting the user's pre-existing native collection ID (if present) ensures Steam Cloud merges in-place!
                    chosenIdx = static_cast<int>(idx);
                    if (!existingCols[idx].isSteamPlusKey) break;
                }
            }
        }

        // Collect all previously added apps across all matching entries so removed apps get placed in "removed"
        std::set<uint32_t> oldUnionAdded;
        for (size_t idx : matchingActive) {
            for (uint32_t a : existingCols[idx].added) oldUnionAdded.insert(a);
        }

        // Mark EVERY OTHER duplicate active collection (including dynamic duplicates with same name!) as DELETED
        for (size_t idx : matchingActive) {
            if (static_cast<int>(idx) == chosenIdx) continue;
            actions[idx] = EntryAction::MarkDeleted;
            deletedCollectionIds.insert(existingCols[idx].id);
            ++res.duplicatesRemoved;
        }

        std::unordered_set<uint32_t> newAddedLookup(col.appIds.begin(), col.appIds.end());
        std::vector<uint32_t> newRemoved;
        for (uint32_t oldApp : oldUnionAdded) {
            if (newAddedLookup.find(oldApp) == newAddedLookup.end()) {
                newRemoved.push_back(oldApp);
            }
        }

        if (chosenIdx < 0 && deletedDefaultIdx >= 0) {
            chosenIdx = deletedDefaultIdx;
        }

        if (chosenIdx >= 0) {
            auto& targetEntry = existingCols[static_cast<size_t>(chosenIdx)];
            actions[static_cast<size_t>(chosenIdx)] = EntryAction::UpdateInPlace;
            updatedValueJson[static_cast<size_t>(chosenIdx)] = {
                {"id", targetEntry.id},
                {"name", col.name},
                {"added", col.appIds},
                {"removed", newRemoved}
            };
            newManagedKeys.insert(targetEntry.key);
            survivingVdfCols.push_back({targetEntry.id, col.appIds, newRemoved});
        } else {
            brandNewCollections.push_back(&col);
            newManagedKeys.insert(defaultKey);
            survivingVdfCols.push_back({col.id, col.appIds, {}});
        }
    }

    // 5. Delete any obsolete SteamPlus-managed collections not used in the current plan
    for (size_t i = 0; i < existingCols.size(); ++i) {
        if (actions[i] != EntryAction::KeepUntouched) continue;
        if (!existingCols[i].isDeleted && existingCols[i].isSteamPlusKey) {
            actions[i] = EntryAction::MarkDeleted;
            deletedCollectionIds.insert(existingCols[i].id);
        }
    }

    // 6. Deduplicate / clean remaining non-target user collections
    if (opts.replaceAllCategories && (!plan.collections.empty() || !plan.hiddenAppIds.empty())) {
        for (size_t i = 0; i < existingCols.size(); ++i) {
            if (actions[i] != EntryAction::KeepUntouched || existingCols[i].isDeleted) continue;
            actions[i] = EntryAction::MarkDeleted;
            deletedCollectionIds.insert(existingCols[i].id);
            ++res.duplicatesRemoved;
        }
    } else {
        // 6a. Global Duplicate Category Name Sweeper across ALL remaining collections in Steam
        if (opts.deduplicateCategories) {
            std::map<std::string, std::vector<size_t>> byNormName;
            for (size_t i = 0; i < existingCols.size(); ++i) {
                if (actions[i] != EntryAction::KeepUntouched || existingCols[i].isDeleted) continue;
                if (existingCols[i].normName.empty()) continue;
                byNormName[existingCols[i].normName].push_back(i);
            }

            for (auto& [norm, group] : byNormName) {
                if (group.size() < 2) continue;

                // Keep one canonical entry (preferring static so we can union games from all static duplicates)
                size_t keepIdx = group[0];
                for (size_t idx : group) {
                    if (!existingCols[idx].isDynamic) {
                        keepIdx = idx;
                        break;
                    }
                }

                if (!existingCols[keepIdx].isDynamic) {
                    std::set<uint32_t> mergedAdded(existingCols[keepIdx].added.begin(),
                                                   existingCols[keepIdx].added.end());
                    std::set<uint32_t> mergedRemoved(existingCols[keepIdx].removed.begin(),
                                                     existingCols[keepIdx].removed.end());
                    for (size_t idx : group) {
                        if (!existingCols[idx].isDynamic) {
                            for (uint32_t a : existingCols[idx].added) {
                                mergedAdded.insert(a);
                                mergedRemoved.erase(a);
                            }
                        }
                    }
                    json vObj = existingCols[keepIdx].valObj.is_object()
                        ? existingCols[keepIdx].valObj
                        : json::object();
                    vObj["id"] = existingCols[keepIdx].id;
                    vObj["name"] = existingCols[keepIdx].name;
                    vObj["added"] = std::vector<uint32_t>(mergedAdded.begin(), mergedAdded.end());
                    vObj["removed"] = std::vector<uint32_t>(mergedRemoved.begin(), mergedRemoved.end());
                    existingCols[keepIdx].added.assign(mergedAdded.begin(), mergedAdded.end());
                    existingCols[keepIdx].removed.assign(mergedRemoved.begin(), mergedRemoved.end());
                    updatedValueJson[keepIdx] = std::move(vObj);
                    actions[keepIdx] = EntryAction::UpdateInPlace;
                }

                for (size_t idx : group) {
                    if (idx == keepIdx) continue;
                    actions[idx] = EntryAction::MarkDeleted;
                    deletedCollectionIds.insert(existingCols[idx].id);
                    ++res.duplicatesRemoved;
                }
            }
        }

        // 6b. Exclusive 1-category-per-game mode: remove sorted games from old overlapping static categories
        // and automatically delete any old static category that becomes empty!
        if (opts.exclusivePerGame && !allSortedApps.empty()) {
            for (size_t i = 0; i < existingCols.size(); ++i) {
                if (existingCols[i].isDeleted || existingCols[i].isDynamic) continue;
                if (actions[i] == EntryAction::MarkDeleted) continue;
                // Skip target collections already managed by this plan
                if (newManagedKeys.count(existingCols[i].key) > 0) continue;

                std::vector<uint32_t> keptApps;
                std::set<uint32_t> remSet(existingCols[i].removed.begin(), existingCols[i].removed.end());
                bool modified = false;

                for (uint32_t a : existingCols[i].added) {
                    if (allSortedApps.find(a) != allSortedApps.end()) {
                        remSet.insert(a);
                        modified = true;
                    } else {
                        keptApps.push_back(a);
                    }
                }

                if (modified) {
                    if (keptApps.empty()) {
                        actions[i] = EntryAction::MarkDeleted;
                        deletedCollectionIds.insert(existingCols[i].id);
                        ++res.duplicatesRemoved;
                    } else {
                        json vObj = (actions[i] == EntryAction::UpdateInPlace && updatedValueJson[i].is_object())
                            ? updatedValueJson[i]
                            : (existingCols[i].valObj.is_object() ? existingCols[i].valObj : json::object());
                        vObj["id"] = existingCols[i].id;
                        vObj["name"] = existingCols[i].name;
                        vObj["added"] = keptApps;
                        vObj["removed"] = std::vector<uint32_t>(remSet.begin(), remSet.end());
                        updatedValueJson[i] = std::move(vObj);
                        actions[i] = EntryAction::UpdateInPlace;
                        survivingVdfCols.push_back({
                            existingCols[i].id,
                            keptApps,
                            std::vector<uint32_t>(remSet.begin(), remSet.end())
                        });
                    }
                }
            }
        }
    }

    // 7. Compute merged hidden set + explicit "removed" list for unhidden apps (for Steam Cloud union-collections)
    std::unordered_set<uint32_t> currentSteamHidden = readSteamHiddenApps(userdataDir);
    std::set<uint32_t> prevManagedHidden = loadManagedHiddenSet(udPath);
    std::set<uint32_t> mergedHidden(currentSteamHidden.begin(), currentSteamHidden.end());
    std::set<uint32_t> hiddenRemovedSet;

    for (uint32_t oldId : prevManagedHidden) {
        mergedHidden.erase(oldId);
        hiddenRemovedSet.insert(oldId);
    }
    for (uint32_t newId : plan.hiddenAppIds) {
        if (newId > 0) {
            mergedHidden.insert(newId);
            hiddenRemovedSet.erase(newId);
        }
    }
    std::vector<uint32_t> hiddenRemovedVec(hiddenRemovedSet.begin(), hiddenRemovedSet.end());

    // Map catalog index -> existingCols index for O(1) rewrite
    std::unordered_map<size_t, size_t> catIdxToParsedIdx;
    for (size_t i = 0; i < existingCols.size(); ++i) {
        catIdxToParsedIdx[existingCols[i].catalogIdx] = i;
    }

    std::set<std::string> changedKeys;
    bool handledHiddenEntry = false;
    json nextCatalog = json::array();

    for (size_t idx = 0; idx < catalog.size(); ++idx) {
        const auto& pair = catalog[idx];
        if (!pair.is_array() || pair.size() < 2 || !pair[0].is_string()) {
            nextCatalog.push_back(pair);
            continue;
        }

        std::string key = pair[0].get<std::string>();
        json elem = pair[1];

        if (key == kHiddenKey) {
            handledHiddenEntry = true;
            json hiddenVal = {
                {"id", "hidden"},
                {"added", std::vector<uint32_t>(mergedHidden.begin(), mergedHidden.end())},
                {"removed", hiddenRemovedVec}
            };
            elem["key"] = kHiddenKey;
            elem["timestamp"] = nowTs;
            elem["version"] = newVer;
            elem["value"] = hiddenVal.dump();
            elem["conflictResolutionMethod"] = "custom";
            elem["strMethodId"] = "union-collections";
            elem.erase("is_deleted");
            changedKeys.insert(kHiddenKey);
            nextCatalog.push_back(json::array({kHiddenKey, elem}));
            continue;
        }

        auto pIt = catIdxToParsedIdx.find(idx);
        if (pIt != catIdxToParsedIdx.end()) {
            size_t pIdx = pIt->second;
            EntryAction act = actions[pIdx];
            if (act == EntryAction::UpdateInPlace) {
                elem["key"] = key;
                elem["timestamp"] = nowTs;
                elem["version"] = newVer;
                elem["value"] = updatedValueJson[pIdx].dump();
                elem["conflictResolutionMethod"] = "custom";
                elem["strMethodId"] = "union-collections";
                elem.erase("is_deleted");
                changedKeys.insert(key);
                nextCatalog.push_back(json::array({key, elem}));
            } else if (act == EntryAction::MarkDeleted) {
                json delElem = {
                    {"key", key},
                    {"timestamp", nowTs},
                    {"is_deleted", true},
                    {"version", newVer}
                };
                changedKeys.insert(key);
                nextCatalog.push_back(json::array({key, delElem}));
            } else {
                nextCatalog.push_back(pair);
            }
            continue;
        }

        nextCatalog.push_back(pair);
    }

    // Append brand-new collections that didn't match any existing collection name
    for (const GeneratedCollection* col : brandNewCollections) {
        std::string key = std::string(kCollectionKeyPrefix) + col->id;
        json valObj = {
            {"id", col->id},
            {"name", col->name},
            {"added", col->appIds},
            {"removed", json::array()}
        };
        json elem = {
            {"key", key},
            {"timestamp", nowTs},
            {"value", valObj.dump()},
            {"version", newVer},
            {"conflictResolutionMethod", "custom"},
            {"strMethodId", "union-collections"}
        };
        changedKeys.insert(key);
        nextCatalog.push_back(json::array({key, elem}));
    }

    if (!handledHiddenEntry && (!mergedHidden.empty() || !hiddenRemovedVec.empty())) {
        json hiddenVal = {
            {"id", "hidden"},
            {"added", std::vector<uint32_t>(mergedHidden.begin(), mergedHidden.end())},
            {"removed", hiddenRemovedVec}
        };
        json elem = {
            {"key", kHiddenKey},
            {"timestamp", nowTs},
            {"value", hiddenVal.dump()},
            {"version", newVer},
            {"conflictResolutionMethod", "custom"},
            {"strMethodId", "union-collections"}
        };
        changedKeys.insert(kHiddenKey);
        nextCatalog.push_back(json::array({kHiddenKey, elem}));
    }

    if (progressCb) progressCb("Ecriture sans doublon dans cloud-storage-namespace-1.json...");
    if (!writeFileAtomicUtf8(ns1Path, nextCatalog.dump())) {
        res.message = "Impossible d'ecrire dans " + ns1Path.string();
        return res;
    }

    // Update cloud-storage-namespaces.json -> [[1, newVer], ...]
    json nsList = json::array();
    if (fs::is_regular_file(nsListPath, ec)) {
        try {
            auto parsed = json::parse(readFileUtf8(nsListPath));
            if (parsed.is_array()) {
                for (const auto& item : parsed) {
                    if (item.is_array() && item.size() >= 2 && item[0].is_number_integer() && item[0].get<int>() == 1) {
                        continue;
                    }
                    nsList.push_back(item);
                }
            }
        } catch (...) {}
    }
    nsList.push_back(json::array({1, newVer}));
    writeFileAtomicUtf8(nsListPath, nsList.dump());

    // Record modified & deleted keys in cloud-storage-namespace-1.modified.json for Steam Cloud sync
    std::vector<std::string> modKeys;
    std::set<std::string> modSeen;
    if (fs::is_regular_file(modPath, ec)) {
        try {
            auto parsed = json::parse(readFileUtf8(modPath));
            if (parsed.is_array()) {
                for (const auto& k : parsed) {
                    if (k.is_string() && modSeen.insert(k.get<std::string>()).second) {
                        modKeys.push_back(k.get<std::string>());
                    }
                }
            }
        } catch (...) {}
    }
    for (const auto& k : changedKeys) {
        if (modSeen.insert(k).second) {
            modKeys.push_back(k);
        }
    }
    writeFileAtomicUtf8(modPath, json(modKeys).dump());

    // Persist managed state & clean legacy localconfig.vdf
    saveManagedCollectionKeys(udPath, newManagedKeys);
    saveManagedHiddenSet(udPath, plan.hiddenAppIds);
    syncLegacyLocalConfigVdf(localVdf, survivingVdfCols, deletedCollectionIds, mergedHidden, hiddenRemovedVec);

    if (wasRunning && opts.autoRestartSteam) {
        if (progressCb) progressCb("Relance automatique du client Steam...");
        res.steamRestarted = relaunchSteam(steamPath);
    }

    res.success = true;
    res.collectionsWritten = static_cast<int>(plan.collections.size());
    res.hiddenGamesTotal = static_cast<int>(mergedHidden.size());
    res.message = std::to_string(res.collectionsWritten) + " categories uniques appliquees";
    if (res.duplicatesRemoved > 0) {
        res.message += " (" + std::to_string(res.duplicatesRemoved) + " doublon(s) supprime(s))";
    }
    if (!plan.hiddenAppIds.empty()) {
        res.message += ", " + std::to_string(plan.hiddenAppIds.size()) + " jeu(x) masque(s)";
    }
    res.message += ".";
    Logger::instance().success("TriBiblio", res.message);
    return res;
}

LibraryApplyResult LibraryOrganizer::deduplicateSteamCategories(
    const std::string& steamPath,
    const std::string& userdataDir,
    bool autoRestartSteam) {

    // Preserve existing SteamPlus managed collections & hidden apps while sweeping duplicates!
    fs::path udPath(userdataDir);
    std::set<std::string> prevManagedCols = loadManagedCollectionKeys(udPath);
    std::set<uint32_t> prevManagedHidden  = loadManagedHiddenSet(udPath);

    // Temporarily clear managed collection tracking during pure dedup sweep so managed collections aren't wiped,
    // then restore surviving ones afterward.
    saveManagedCollectionKeys(udPath, {});

    LibrarySortPlan keepHiddenOnly;
    keepHiddenOnly.hiddenAppIds.assign(prevManagedHidden.begin(), prevManagedHidden.end());

    LibraryApplyOptions opts;
    opts.autoRestartSteam = autoRestartSteam;
    opts.deduplicateCategories = true;
    opts.exclusivePerGame = false;
    opts.replaceAllCategories = false;

    auto res = applyPlanToSteam(keepHiddenOnly, steamPath, userdataDir, opts);

    // Re-record any surviving previously-managed keys
    std::error_code ec;
    fs::path ns1Path = udPath / "config" / "cloudstorage" / "cloud-storage-namespace-1.json";
    std::set<std::string> survivingManaged;
    if (fs::is_regular_file(ns1Path, ec)) {
        try {
            auto arr = json::parse(readFileUtf8(ns1Path));
            if (arr.is_array()) {
                for (const auto& pair : arr) {
                    if (!pair.is_array() || pair.size() < 2 || !pair[0].is_string()) continue;
                    std::string k = pair[0].get<std::string>();
                    if (prevManagedCols.count(k) > 0 && pair[1].is_object() && !pair[1].value("is_deleted", false)) {
                        survivingManaged.insert(k);
                    }
                }
            }
        } catch (...) {}
    }
    saveManagedCollectionKeys(udPath, survivingManaged);

    res.message = std::to_string(res.duplicatesRemoved) + " categorie(s) en double fusionnee(s) / supprimee(s).";
    return res;
}

LibraryApplyResult LibraryOrganizer::removeAllSteamPlusCategories(
    const std::string& steamPath,
    const std::string& userdataDir,
    bool autoRestartSteam) {

    LibrarySortPlan emptyPlan;
    LibraryApplyOptions opts;
    opts.autoRestartSteam = autoRestartSteam;
    opts.deduplicateCategories = true;
    opts.exclusivePerGame = false;
    opts.replaceAllCategories = false;
    return applyPlanToSteam(emptyPlan, steamPath, userdataDir, opts);
}

LibraryApplyResult LibraryOrganizer::restoreLatestBackup(
    const std::string& steamPath,
    const std::string& userdataDir,
    bool autoRestartSteam) {

    LibraryApplyResult res;
    if (userdataDir.empty()) {
        res.message = "Dossier userdata Steam introuvable.";
        return res;
    }

    std::error_code ec;
    fs::path udPath(userdataDir);
    fs::path rootBak = backupsRootDir(udPath);
    if (!fs::is_directory(rootBak, ec)) {
        res.message = "Aucune sauvegarde SteamPlus trouvee pour ce compte.";
        return res;
    }

    std::vector<fs::path> stampedDirs;
    for (const auto& entry : fs::directory_iterator(rootBak, ec)) {
        if (!entry.is_directory(ec)) continue;
        if (entry.path().filename() == "initial") continue;
        stampedDirs.push_back(entry.path());
    }
    std::sort(stampedDirs.begin(), stampedDirs.end());

    fs::path chosenBak;
    if (!stampedDirs.empty()) {
        chosenBak = stampedDirs.back();
    } else if (fs::is_directory(rootBak / "initial", ec)) {
        chosenBak = rootBak / "initial";
    } else {
        res.message = "Aucune sauvegarde disponible a restaurer.";
        return res;
    }

    bool wasRunning = isSteamRunning();
    if (wasRunning) {
        if (!autoRestartSteam) {
            res.message = "Ferme d'abord Steam avant de restaurer la sauvegarde.";
            return res;
        }
        if (!shutdownSteamGracefully(steamPath, 18000)) {
            res.message = "Impossible de fermer Steam automatiquement.";
            return res;
        }
    }

    fs::path cfgDir = udPath / "config";
    fs::path cloudDir = cfgDir / "cloudstorage";
    fs::create_directories(cloudDir, ec);

    const std::vector<std::pair<std::string, fs::path>> files = {
        {"cloud-storage-namespace-1.json", cloudDir / "cloud-storage-namespace-1.json"},
        {"cloud-storage-namespaces.json", cloudDir / "cloud-storage-namespaces.json"},
        {"cloud-storage-namespace-1.modified.json", cloudDir / "cloud-storage-namespace-1.modified.json"},
        {"localconfig.vdf", cfgDir / "localconfig.vdf"}
    };

    int restoredFiles = 0;
    for (const auto& [name, dest] : files) {
        fs::path src = chosenBak / name;
        if (fs::is_regular_file(src, ec)) {
            fs::copy_file(src, dest, fs::copy_options::overwrite_existing, ec);
            if (!ec) ++restoredFiles;
        }
    }

    if (wasRunning && autoRestartSteam) {
        res.steamRestarted = relaunchSteam(steamPath);
    }

    res.success = restoredFiles > 0;
    res.backupDir = chosenBak.string();
    res.message = res.success
        ? ("Sauvegarde restauree (" + chosenBak.filename().string() + ").")
        : "Aucun fichier n'a pu etre restaure depuis la sauvegarde.";
    if (res.success) {
        Logger::instance().success("TriBiblio", res.message);
    }
    return res;
}

} // namespace steamvault
