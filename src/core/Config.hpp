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

    // Free package claimer settings (0 = UNLIMITED!)
    int claimBatchSize = 0;        // 0 = Illimite (tout recuperer!)
    int claimDelayMs = 1200;       // Delay between claim requests
    bool autoCooldownOnRateLimit = true; // Auto-wait & resume when Steam 50/h limit triggers
    int rateLimitCooldownMinutes = 61;   // Cooldown duration before resuming next wave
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

    // Auto-Pilot & Notifications settings
    bool autoPilotEnabled = false;       // Background daemon: auto-refresh giveaways, claim -100% & farm cards
    int autoPilotIntervalMinutes = 30;   // Check interval in minutes
    bool autoClaimFree100Off = true;     // Auto-claim 100% off Steam games when discovered
    std::string discordWebhookUrl;       // Optional Discord webhook for alerts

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
