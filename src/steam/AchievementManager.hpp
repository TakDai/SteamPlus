#pragma once

#include "core/Config.hpp"
#include "core/Database.hpp"
#include "core/Types.hpp"
#include "steam/SteamApi.hpp"

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace steamvault {

struct MassAchievementProgress {
    bool running = false;
    int totalGames = 0;
    int processedGames = 0;
    int succeededGames = 0;
    int skippedOrFailedGames = 0;
    int totalAchievementsUnlocked = 0;
    uint32_t currentAppId = 0;
    std::string currentGameName;
    std::string lastError;
};

struct SingleUnlockResult {
    bool ok = false;
    int modifiedCount = 0;
    std::string message;
};

// Automatic & Mass Steam Achievement Completer (SAM-style native integration)
class AchievementManager {
public:
    AchievementManager(const SteamApi& steamApi, Database& db);
    ~AchievementManager();

    // Check if an AppID is a known VAC-protected multiplayer title (safe guard)
    static bool isKnownVacProtectedGame(uint32_t appId);

    // Unlock all achievements for a single game synchronously via steamvault-idler helper
    SingleUnlockResult unlockAllForGame(uint32_t appId, const std::string& steamApiLibPath) const;

    // Unlock selected achievement API names for a single game
    SingleUnlockResult unlockSelectedForGame(uint32_t appId,
                                             const std::vector<std::string>& apiNames,
                                             const std::string& steamApiLibPath) const;

    // Reset all achievements for a single game
    SingleUnlockResult resetAllForGame(uint32_t appId, const std::string& steamApiLibPath) const;

    // Start MASS 100% completion across a list of games (or entire incomplete library!)
    void startMassUnlock(const std::vector<OwnedGame>& games,
                         const AppConfig& config,
                         std::function<void()> onUpdated = nullptr);

    void stopMassUnlock();
    MassAchievementProgress getProgress() const;

    // Generate demo achievements when exploring offline / Demo Mode
    static std::vector<AchievementItem> buildDemoAchievements(uint32_t appId);

private:
    SingleUnlockResult runHelperCommand(uint32_t appId,
                                        const std::string& flag,
                                        const std::string& arg,
                                        const std::string& steamApiLibPath) const;

    const SteamApi& steamApi_;
    Database& db_;

    std::atomic<bool> stopRequested_{false};
    std::thread worker_;
    mutable std::mutex mutex_;
    MassAchievementProgress progress_;
};

} // namespace steamvault
