#include "core/Config.hpp"
#include "core/Logger.hpp"

#include <fstream>
#include <nlohmann/json.hpp>

namespace steamvault {

using json = nlohmann::json;

bool AppConfig::load(const std::string& path) {
    std::ifstream in(path);
    if (!in.is_open()) {
        return false;
    }
    try {
        json j;
        in >> j;

        accountName = j.value("accountName", accountName);
        steamApiKey = j.value("steamApiKey", steamApiKey);
        steamId64 = j.value("steamId64", steamId64);
        vanityName = j.value("vanityName", vanityName);
        accessToken = j.value("accessToken", accessToken);
        refreshToken = j.value("refreshToken", refreshToken);
        sessionId = j.value("sessionId", sessionId);
        steamLoginSecure = j.value("steamLoginSecure", steamLoginSecure);

        claimBatchSize = j.value("claimBatchSize", claimBatchSize);
        claimDelayMs = j.value("claimDelayMs", claimDelayMs);
        autoCooldownOnRateLimit = j.value("autoCooldownOnRateLimit", autoCooldownOnRateLimit);
        rateLimitCooldownMinutes = j.value("rateLimitCooldownMinutes", rateLimitCooldownMinutes);
        skipDemosAndTools = j.value("skipDemosAndTools", skipDemosAndTools);

        keyRedeemDelayMs = j.value("keyRedeemDelayMs", keyRedeemDelayMs);
        keyAutoRetryOnRateLimit = j.value("keyAutoRetryOnRateLimit", keyAutoRetryOnRateLimit);
        keyCooldownMinutes = j.value("keyCooldownMinutes", keyCooldownMinutes);
        achievementUnlockDelayMs = j.value("achievementUnlockDelayMs", achievementUnlockDelayMs);
        skipProtectedVacGames = j.value("skipProtectedVacGames", skipProtectedVacGames);

        enableGamerPower = j.value("enableGamerPower", enableGamerPower);
        enableRedditFeeds = j.value("enableRedditFeeds", enableRedditFeeds);
        enableSteam100Off = j.value("enableSteam100Off", enableSteam100Off);
        giveawayRefreshMinutes = j.value("giveawayRefreshMinutes", giveawayRefreshMinutes);
        if (j.contains("customSubreddits") && j["customSubreddits"].is_array()) {
            customSubreddits = j["customSubreddits"].get<std::vector<std::string>>();
        }

        farmStrategy = static_cast<FarmStrategy>(j.value("farmStrategy", static_cast<int>(farmStrategy)));
        maxConcurrentIdle = j.value("maxConcurrentIdle", maxConcurrentIdle);
        badgePollIntervalMinutes = j.value("badgePollIntervalMinutes", badgePollIntervalMinutes);
        defaultCardValueEur = j.value("defaultCardValueEur", defaultCardValueEur);
        pauseWhenPlayingGame = j.value("pauseWhenPlayingGame", pauseWhenPlayingGame);
        steamApiLibPath = j.value("steamApiLibPath", steamApiLibPath);

        autoPilotEnabled = j.value("autoPilotEnabled", autoPilotEnabled);
        autoPilotIntervalMinutes = j.value("autoPilotIntervalMinutes", autoPilotIntervalMinutes);
        autoClaimFree100Off = j.value("autoClaimFree100Off", autoClaimFree100Off);
        discordWebhookUrl = j.value("discordWebhookUrl", discordWebhookUrl);

        sortEnableAZ = j.value("sortEnableAZ", sortEnableAZ);
        demoSortMode = static_cast<DemoSortMode>(j.value("demoSortMode", static_cast<int>(demoSortMode)));
        if (demoSortMode == DemoSortMode::CategoryAndHide) {
            demoSortMode = DemoSortMode::SeparateCategory;
        }
        sortIncludePlaytestsAsDemos = j.value("sortIncludePlaytestsAsDemos", sortIncludePlaytestsAsDemos);
        sortStripLeadingArticle = j.value("sortStripLeadingArticle", sortStripLeadingArticle);
        sortCategoryPrefix = j.value("sortCategoryPrefix", sortCategoryPrefix);
        sortDemosCategoryName = j.value("sortDemosCategoryName", sortDemosCategoryName);
        sortDeduplicateCategories = j.value("sortDeduplicateCategories", sortDeduplicateCategories);
        sortExclusivePerGame = j.value("sortExclusivePerGame", sortExclusivePerGame);
        sortReplaceAllCategories = j.value("sortReplaceAllCategories", sortReplaceAllCategories);
        sortAutoRestartSteam = j.value("sortAutoRestartSteam", sortAutoRestartSteam);
        sortAutoApplyAfterSync = j.value("sortAutoApplyAfterSync", sortAutoApplyAfterSync);
        customSteamPath = j.value("customSteamPath", customSteamPath);

        databasePath = j.value("databasePath", databasePath);
        return true;
    } catch (const std::exception& e) {
        Logger::instance().error("Config", std::string("Erreur lecture config: ") + e.what());
        return false;
    }
}

bool AppConfig::save(const std::string& path) const {
    try {
        json j = {
            {"accountName", accountName},
            {"steamApiKey", steamApiKey},
            {"steamId64", steamId64},
            {"vanityName", vanityName},
            {"accessToken", accessToken},
            {"refreshToken", refreshToken},
            {"sessionId", sessionId},
            {"steamLoginSecure", steamLoginSecure},
            {"claimBatchSize", claimBatchSize},
            {"claimDelayMs", claimDelayMs},
            {"autoCooldownOnRateLimit", autoCooldownOnRateLimit},
            {"rateLimitCooldownMinutes", rateLimitCooldownMinutes},
            {"skipDemosAndTools", skipDemosAndTools},
            {"keyRedeemDelayMs", keyRedeemDelayMs},
            {"keyAutoRetryOnRateLimit", keyAutoRetryOnRateLimit},
            {"keyCooldownMinutes", keyCooldownMinutes},
            {"achievementUnlockDelayMs", achievementUnlockDelayMs},
            {"skipProtectedVacGames", skipProtectedVacGames},
            {"enableGamerPower", enableGamerPower},
            {"enableRedditFeeds", enableRedditFeeds},
            {"enableSteam100Off", enableSteam100Off},
            {"giveawayRefreshMinutes", giveawayRefreshMinutes},
            {"customSubreddits", customSubreddits},
            {"farmStrategy", static_cast<int>(farmStrategy)},
            {"maxConcurrentIdle", maxConcurrentIdle},
            {"badgePollIntervalMinutes", badgePollIntervalMinutes},
            {"defaultCardValueEur", defaultCardValueEur},
            {"pauseWhenPlayingGame", pauseWhenPlayingGame},
            {"steamApiLibPath", steamApiLibPath},
            {"autoPilotEnabled", autoPilotEnabled},
            {"autoPilotIntervalMinutes", autoPilotIntervalMinutes},
            {"autoClaimFree100Off", autoClaimFree100Off},
            {"discordWebhookUrl", discordWebhookUrl},
            {"sortEnableAZ", sortEnableAZ},
            {"demoSortMode", static_cast<int>(demoSortMode)},
            {"sortIncludePlaytestsAsDemos", sortIncludePlaytestsAsDemos},
            {"sortStripLeadingArticle", sortStripLeadingArticle},
            {"sortCategoryPrefix", sortCategoryPrefix},
            {"sortDemosCategoryName", sortDemosCategoryName},
            {"sortDeduplicateCategories", sortDeduplicateCategories},
            {"sortExclusivePerGame", sortExclusivePerGame},
            {"sortReplaceAllCategories", sortReplaceAllCategories},
            {"sortAutoRestartSteam", sortAutoRestartSteam},
            {"sortAutoApplyAfterSync", sortAutoApplyAfterSync},
            {"customSteamPath", customSteamPath},
            {"databasePath", databasePath}
        };

        std::ofstream out(path);
        if (!out.is_open()) {
            return false;
        }
        out << j.dump(2);
        return true;
    } catch (const std::exception& e) {
        Logger::instance().error("Config", std::string("Erreur sauvegarde config: ") + e.what());
        return false;
    }
}

} // namespace steamvault
