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

constexpr uint64_t kSteamId64Base = 76561197960265728ULL;
constexpr const char* kCollectionKeyPrefix = "user-collections.";
constexpr const char* kSteamPlusIdPrefix   = "uc-steamplus-";
constexpr const char* kHiddenKey           = "user-collections.hidden";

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

// Normalize UTF-8 Latin accented characters to plain lowercase ASCII for word tokenization
std::string foldLatinToAsciiLower(const std::string& input) {
    std::string out;
    out.reserve(input.size());

    for (size_t i = 0; i < input.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(input[i]);
        if (c < 0x80) {
            out.push_back(static_cast<char>(std::tolower(c)));
        } else if (c == 0xC3 && i + 1 < input.size()) {
            unsigned char n = static_cast<unsigned char>(input[i + 1]);
            // UTF-8 Latin-1 Supplement (U+00C0..U+00FF)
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
            // 3-byte UTF-8 symbols such as ™, ®, • -> treat as separator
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
            return std::stoll(obj["version"].get<std::string>());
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

// Update legacy "user-collections" line inside localconfig.vdf if present
void syncLegacyLocalConfigVdf(const fs::path& localConfigPath,
                              const std::vector<GeneratedCollection>& collections,
                              const std::set<uint32_t>& hiddenSet) {
    std::error_code ec;
    if (!fs::is_regular_file(localConfigPath, ec)) return;

    std::string content = readFileUtf8(localConfigPath);
    if (content.empty()) return;

    const std::string marker = "\"user-collections\"";
    size_t keyPos = content.find(marker);
    if (keyPos == std::string::npos) return;

    // Locate the quoted VDF string value on the same line
    size_t lineEnd = content.find('\n', keyPos);
    if (lineEnd == std::string::npos) lineEnd = content.size();

    size_t valStart = content.find('"', keyPos + marker.size());
    if (valStart == std::string::npos || valStart >= lineEnd) return;

    // Parse VDF escaped string up to closing unescaped quote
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

    // Remove old SteamPlus entries from VDF map
    std::vector<std::string> toErase;
    for (auto it = vdfObj.begin(); it != vdfObj.end(); ++it) {
        if (it.key().rfind(kSteamPlusIdPrefix, 0) == 0) {
            toErase.push_back(it.key());
        }
    }
    for (const auto& k : toErase) {
        vdfObj.erase(k);
    }

    for (const auto& col : collections) {
        vdfObj[col.id] = {
            {"id", col.id},
            {"added", col.appIds},
            {"removed", json::array()}
        };
    }

    vdfObj["hidden"] = {
        {"id", "hidden"},
        {"added", std::vector<uint32_t>(hiddenSet.begin(), hiddenSet.end())},
        {"removed", json::array()}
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

} // namespace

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

    // Strip leading whitespace and non-alphanumeric ASCII punctuation
    auto trimLeadingPunct = [](const std::string& str) -> std::string {
        size_t idx = 0;
        while (idx < str.size()) {
            unsigned char c = static_cast<unsigned char>(str[idx]);
            if (c < 0x80) {
                if (std::isalnum(c)) break;
                ++idx;
            } else if (c >= 0xE0 && idx + 2 < str.size()) {
                // Skip 3-byte punctuation/trademark symbols at very beginning (e.g. "• ", "★ ")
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

    auto formatBucketCollection = [&](const std::string& bucket, std::vector<uint32_t>& ids) {
        if (ids.empty()) return;
        std::sort(ids.begin(), ids.end());
        GeneratedCollection col;
        std::string slug = (bucket == "0-9") ? "09" : std::string(1, static_cast<char>(std::tolower(bucket[0])));
        col.id = std::string(kSteamPlusIdPrefix) + "az-" + slug;
        col.bucketCode = bucket;
        col.name = cfg.sortCategoryPrefix + bucket;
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
        GeneratedCollection demoCol;
        demoCol.id = std::string(kSteamPlusIdPrefix) + "demos";
        demoCol.bucketCode = "DEMOS";
        demoCol.name = cfg.sortDemosCategoryName.empty() ? "Demos" : cfg.sortDemosCategoryName;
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

    // Fallback: pick most recently modified numeric account folder in userdata/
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
            std::unordered_set<uint32_t> removed;
            if (valObj.contains("removed") && valObj["removed"].is_array()) {
                for (const auto& r : valObj["removed"]) {
                    if (r.is_number_integer() || r.is_number_unsigned()) {
                        removed.insert(r.get<uint32_t>());
                    }
                }
            }
            if (valObj.contains("added") && valObj["added"].is_array()) {
                for (const auto& a : valObj["added"]) {
                    if (a.is_number_integer() || a.is_number_unsigned()) {
                        uint32_t id = a.get<uint32_t>();
                        if (id > 0 && removed.find(id) == removed.end()) {
                            hidden.insert(id);
                        }
                    }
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
            if (appId == 0 || appId == 228980) continue; // Skip Steamworks Common Redistributables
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
            // Brief settle pause so Steam finishes flushing files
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

    LibraryApplyResult res;
    if (userdataDir.empty()) {
        res.message = "Dossier userdata Steam introuvable. Connecte-toi a Steam ou verifie le dossier Steam.";
        return res;
    }

    bool wasRunning = isSteamRunning();
    if (wasRunning) {
        if (!autoRestartSteam) {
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

    fs::path cloudDir = udPath / "config" / "cloudstorage";
    fs::path ns1Path  = cloudDir / "cloud-storage-namespace-1.json";
    fs::path nsListPath = cloudDir / "cloud-storage-namespaces.json";
    fs::path modPath  = cloudDir / "cloud-storage-namespace-1.modified.json";
    fs::path localVdfPath = udPath / "config" / "localconfig.vdf";

    std::error_code ec;
    fs::create_directories(cloudDir, ec);

    json catalog = json::array();
    if (fs::is_regular_file(ns1Path, ec)) {
        std::string raw = readFileUtf8(ns1Path);
        if (!raw.empty()) {
            try {
                auto parsed = json::parse(raw);
                if (parsed.is_array()) {
                    catalog = std::move(parsed);
                }
            } catch (const std::exception& e) {
                res.message = std::string("Erreur lecture cloud-storage-namespace-1.json: ") + e.what();
                return res;
            }
        }
    }

    // Compute highest existing version across namespace-1 entries and cloud-storage-namespaces.json
    int64_t maxVer = 1;
    for (const auto& pair : catalog) {
        if (pair.is_array() && pair.size() >= 2) {
            maxVer = std::max(maxVer, parseVersionInt(pair[1]));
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

    std::map<std::string, const GeneratedCollection*> wantedByKey;
    for (const auto& col : plan.collections) {
        wantedByKey[std::string(kCollectionKeyPrefix) + col.id] = &col;
    }

    // Compute merged hidden set: (existing user hidden - old SteamPlus managed hidden) U new plan.hiddenAppIds
    std::unordered_set<uint32_t> currentSteamHidden = readSteamHiddenApps(userdataDir);
    std::set<uint32_t> prevManagedHidden = loadManagedHiddenSet(udPath);
    std::set<uint32_t> mergedHidden(currentSteamHidden.begin(), currentSteamHidden.end());
    for (uint32_t oldId : prevManagedHidden) {
        mergedHidden.erase(oldId);
    }
    for (uint32_t newId : plan.hiddenAppIds) {
        if (newId > 0) mergedHidden.insert(newId);
    }

    std::set<std::string> seenKeys;
    std::set<std::string> changedKeys;
    bool handledHiddenEntry = false;

    json nextCatalog = json::array();
    const std::string spFullPrefix = std::string(kCollectionKeyPrefix) + kSteamPlusIdPrefix;

    for (auto& pair : catalog) {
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
                {"removed", json::array()}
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

        if (key.rfind(spFullPrefix, 0) == 0) {
            auto it = wantedByKey.find(key);
            if (it != wantedByKey.end()) {
                const GeneratedCollection* col = it->second;
                json valObj = {
                    {"id", col->id},
                    {"name", col->name},
                    {"added", col->appIds},
                    {"removed", json::array()}
                };
                elem["key"] = key;
                elem["timestamp"] = nowTs;
                elem["version"] = newVer;
                elem["value"] = valObj.dump();
                elem["conflictResolutionMethod"] = "custom";
                elem["strMethodId"] = "union-collections";
                elem.erase("is_deleted");
                seenKeys.insert(key);
                changedKeys.insert(key);
                nextCatalog.push_back(json::array({key, elem}));
            } else {
                // Mark obsolete SteamPlus collection as deleted so Steam removes it cleanly
                if (!elem.value("is_deleted", false)) {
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
            }
            continue;
        }

        // Non-SteamPlus entry: preserve completely untouched
        nextCatalog.push_back(pair);
    }

    // Add newly created SteamPlus collections
    for (const auto& col : plan.collections) {
        std::string key = std::string(kCollectionKeyPrefix) + col.id;
        if (seenKeys.find(key) != seenKeys.end()) continue;

        json valObj = {
            {"id", col.id},
            {"name", col.name},
            {"added", col.appIds},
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

    // Ensure user-collections.hidden exists if we have hidden apps or removed previously managed ones
    if (!handledHiddenEntry && (!mergedHidden.empty() || !prevManagedHidden.empty())) {
        json hiddenVal = {
            {"id", "hidden"},
            {"added", std::vector<uint32_t>(mergedHidden.begin(), mergedHidden.end())},
            {"removed", json::array()}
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

    if (progressCb) progressCb("Ecriture atomique dans cloud-storage-namespace-1.json...");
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

    // Record modified keys in cloud-storage-namespace-1.modified.json so Steam uploads them to Steam Cloud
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

    // Persist which AppIDs SteamPlus managed as hidden + update legacy localconfig.vdf if present
    saveManagedHiddenSet(udPath, plan.hiddenAppIds);
    syncLegacyLocalConfigVdf(localVdfPath, plan.collections, mergedHidden);

    if (wasRunning && autoRestartSteam) {
        if (progressCb) progressCb("Relance automatique du client Steam...");
        res.steamRestarted = relaunchSteam(steamPath);
    }

    res.success = true;
    res.collectionsWritten = static_cast<int>(plan.collections.size());
    res.hiddenGamesTotal = static_cast<int>(mergedHidden.size());
    res.message = std::to_string(res.collectionsWritten) + " categories appliquees dans Steam (" +
                  std::to_string(plan.hiddenAppIds.size()) + " jeux masques par SteamPlus).";
    Logger::instance().success("TriBiblio", res.message);
    return res;
}

LibraryApplyResult LibraryOrganizer::removeAllSteamPlusCategories(
    const std::string& steamPath,
    const std::string& userdataDir,
    bool autoRestartSteam) {

    LibrarySortPlan emptyPlan;
    return applyPlanToSteam(emptyPlan, steamPath, userdataDir, autoRestartSteam);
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
