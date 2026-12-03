#pragma once

#include "core/Types.hpp"
#include <string>
#include <vector>

namespace steamvault {

struct AppConfig {
    // Steam authentication
    std::string steamApiKey;
    std::string steamId64;
    std::string vanityName;
    std::string sessionId;         // Steam Store/Community sessionid cookie
    std::string steamLoginSecure;  // Steam Store/Community steamLoginSecure cookie

    // Free package claimer settings
    int claimBatchSize = 25;       // Max packages per batch (Steam allows ~50/hour)
    int claimDelayMs = 2500;       // Delay between claim requests
    bool skipDemosAndTools = false;

    // Giveaway aggregator settings
    bool enableGamerPower = true;
    bool enableRedditFeeds = true;
    bool enableSteam100Off = true;
    int giveawayRefreshMinutes = 60;
    std::vector<std::string> customSubreddits = {
        "FreeGamesOnSteam",
        "FreeGameFindings",
        "steam_giveaway"
    };

    // Card farmer settings
    FarmStrategy farmStrategy = FarmStrategy::SmartHybrid;
    int maxConcurrentIdle = 32;
    int badgePollIntervalMinutes = 15;
    double defaultCardValueEur = 0.05;
    bool pauseWhenPlayingGame = true;
    std::string steamApiLibPath;   // Optional path to libsteam_api.so / steam_api64.dll

    // App storage
    std::string databasePath = "steamvault.db";

    bool hasApiCredentials() const { return !steamApiKey.empty() && !steamId64.empty(); }
    bool hasSessionCookies() const { return !sessionId.empty() && !steamLoginSecure.empty(); }

    bool load(const std::string& path = "config.json");
    bool save(const std::string& path = "config.json") const;
};

} // namespace steamvault
