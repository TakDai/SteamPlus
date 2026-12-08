#pragma once

#include "core/Config.hpp"
#include "core/Types.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_set>
#include <vector>

namespace steamvault {

struct GeneratedCollection {
    std::string id;              // Default ID e.g. "uc-steamplus-az-a", "uc-steamplus-demos"
    std::string bucketCode;      // e.g. "0-9", "A".."Z", "DEMOS"
    std::string name;            // Display name in Steam Library e.g. "A", "Demos"
    std::vector<uint32_t> appIds;
    bool isDemoCollection = false;
};

struct LibrarySortPlan {
    std::vector<GeneratedCollection> collections;
    std::vector<uint32_t> hiddenAppIds;       // All AppIDs to mark hidden in Steam (demos in Hide mode + manual hidden)
    std::vector<uint32_t> demoAppIds;         // All detected Demo AppIDs
    int totalGames = 0;
    int categorizedAZCount = 0;
    int demoCount = 0;
    int hiddenCount = 0;
};

struct LibraryApplyOptions {
    bool autoRestartSteam = true;
    bool deduplicateCategories = true;   // Merge/delete any duplicate-named categories in Steam
    bool exclusivePerGame = true;        // 1 category per game (remove sorted apps from other static categories, keep Favorites)
    bool replaceAllCategories = false;   // Delete all other custom/dynamic categories (keep Favorites & Hidden)
};

struct LibraryApplyResult {
    bool success = false;
    std::string message;
    std::string backupDir;
    int collectionsWritten = 0;
    int duplicatesRemoved = 0;
    int hiddenGamesTotal = 0;
    bool steamRestarted = false;
};

class LibraryOrganizer {
public:
    // Normalize category display name for strict duplicate detection ("Démos" == "Demos" == "Demo", "#" == "0-9")
    static std::string normalizeCategoryName(const std::string& rawName);

    // Detect whether a game is a Steam Demo (and optionally Playtest / Prologue)
    static bool detectIsDemo(const OwnedGame& game, bool includePlaytestsAndPrologues = true);

    // Compute alphabetical category bucket: "0-9" or "A".."Z" (UTF-8 accent-aware)
    static std::string computeAlphabetBucket(const std::string& title, bool stripLeadingArticle = false);

    // Build complete A-Z + Demos / Hidden categorization plan from owned games
    static LibrarySortPlan buildSortPlan(const std::vector<OwnedGame>& games, const AppConfig& cfg);

    // Detect local Steam installation folder (Windows Registry / default paths / Linux ~/.steam)
    static std::string detectSteamInstallPath(const std::string& customOverride = "");

    // Convert SteamID64 to 32-bit Steam3 AccountID (userdata/<accountId>)
    static uint32_t steamId64ToAccountId(const std::string& steamId64);

    // Locate <steamPath>/userdata/<accountId> directory
    static std::string resolveUserdataAccountDir(const std::string& steamPath, const std::string& steamId64);

    // Read currently hidden AppIDs from Steam's cloud-storage-namespace-1.json
    static std::unordered_set<uint32_t> readSteamHiddenApps(const std::string& userdataDir);

    // Discover locally installed Steam apps/demos from libraryfolders.vdf & appmanifest_*.acf
    static std::vector<OwnedGame> scanLocalSteamApps(const std::string& steamPath);

    // Check if the Steam Client process is currently running
    static bool isSteamRunning();

    // Gracefully request Steam shutdown ("steam -shutdown") and wait until process exits
    static bool shutdownSteamGracefully(const std::string& steamPath, int timeoutMs = 18000);

    // Relaunch Steam Client in background
    static bool relaunchSteam(const std::string& steamPath);

    // Apply sort plan directly to Steam's cloud-storage-namespace-1.json with strict anti-duplicate protection
    static LibraryApplyResult applyPlanToSteam(
        const LibrarySortPlan& plan,
        const std::string& steamPath,
        const std::string& userdataDir,
        const LibraryApplyOptions& opts,
        std::function<void(const std::string&)> progressCb = nullptr);

    // Convenience overload using default anti-duplicate options
    static LibraryApplyResult applyPlanToSteam(
        const LibrarySortPlan& plan,
        const std::string& steamPath,
        const std::string& userdataDir,
        bool autoRestartSteam = true,
        std::function<void(const std::string&)> progressCb = nullptr);

    // Sweep and merge/remove any duplicate-named categories currently in Steam without re-sorting
    static LibraryApplyResult deduplicateSteamCategories(
        const std::string& steamPath,
        const std::string& userdataDir,
        bool autoRestartSteam = true);

    // Remove all SteamPlus-created collections and unhide SteamPlus-hidden demos
    static LibraryApplyResult removeAllSteamPlusCategories(
        const std::string& steamPath,
        const std::string& userdataDir,
        bool autoRestartSteam = true);

    // Restore the most recent automatic backup created by SteamPlus
    static LibraryApplyResult restoreLatestBackup(
        const std::string& steamPath,
        const std::string& userdataDir,
        bool autoRestartSteam = true);
};

} // namespace steamvault
