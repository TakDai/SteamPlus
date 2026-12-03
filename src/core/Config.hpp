#pragma once

#include "core/Types.hpp"
#include <string>
#include <vector>

namespace steamvault {

struct AppConfig {
    // Steam authentication (automatic via native QR/Credentials login)
    std::string accountName;
    std::string steamId64;
    std::string accessToken;       // Steam JWT access_token (replaces Web API Key!)
    std::string refreshToken;      // Steam JWT refresh_token (keeps you logged in)
    std::string sessionId;         // Auto-generated / Steam Store sessionid cookie
    std::string steamLoginSecure;  // Auto-obtained steamLoginSecure cookie

    // Optional legacy overrides
    std::string steamApiKey;
    std::string vanityName;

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

    bool hasApiCredentials() const {
        return !steamId64.empty() && (!accessToken.empty() || !steamApiKey.empty());
    }
    bool hasSessionCookies() const { return !sessionId.empty() && !steamLoginSecure.empty(); }
    bool isLoggedIn() const { return hasApiCredentials() && hasSessionCookies(); }

    void clearSession() {
        accountName.clear();
        steamId64.clear();
        accessToken.clear();
        refreshToken.clear();
        sessionId.clear();
        steamLoginSecure.clear();
    }

    bool load(const std::string& path = "config.json");
    bool save(const std::string& path = "config.json") const;
};

} // namespace steamvault
