#pragma once

#include "core/Config.hpp"
#include "core/HttpClient.hpp"
#include "core/Types.hpp"

#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

namespace steamvault {

struct ClaimResult {
    PackageStatus status = PackageStatus::Failed;
    std::string message;
};

struct KeyRedeemResult {
    KeyRedeemStatus status = KeyRedeemStatus::Error;
    std::string message;
    std::string productName;
};

class SteamApi {
public:
    explicit SteamApi(const HttpClient& http);

    // Resolve vanity name to SteamID64
    std::optional<std::string> resolveVanityUrl(const std::string& apiKey, const std::string& vanity) const;

    // Fetch user profile + Steam level
    std::optional<UserProfile> fetchUserProfile(const AppConfig& config) const;

    // Fetch owned games list via Steam Web API
    std::vector<OwnedGame> fetchOwnedGames(const AppConfig& config) const;

    // Enrich a single game with genres, price, Metacritic, release year, trading cards
    bool enrichGameDetails(OwnedGame& game) const;

    // Fetch achievement counts for a game
    bool fetchGameAchievements(const AppConfig& config, OwnedGame& game) const;

    // Fetch full detailed achievement list (names, descriptions, global rarity %, unlocked state)
    std::vector<AchievementItem> fetchDetailedAchievements(const AppConfig& config, uint32_t appId) const;

    // Fetch owned AppIDs & SubIDs via Store dynamicstore userdata (uses session cookies)
    bool fetchDynamicUserData(const AppConfig& config,
                              std::unordered_set<uint32_t>& ownedApps,
                              std::unordered_set<uint32_t>& ownedSubs) const;

    // Resolve real free-on-demand SubID from an AppID store page
    uint32_t resolveFreeSubId(const AppConfig& config, uint32_t appId) const;

    // Claim a free license by SubID (auto-resolves real SubID from AppID if needed)
    ClaimResult claimFreeLicense(const AppConfig& config, uint32_t subId, uint32_t appId = 0) const;

    // Redeem a Steam CD key via Store ajaxregisterkey
    KeyRedeemResult redeemSteamKey(const AppConfig& config, const std::string& cdKey) const;

    // Scan Steam Community badges pages for remaining trading card drops
    std::vector<CardDropItem> scanRemainingCardDrops(const AppConfig& config) const;

    // Parse badges HTML (publicly testable)
    static std::vector<CardDropItem> parseBadgesHtml(const std::string& html, double defaultCardValueEur = 0.05);

private:
    const HttpClient& http_;
};

} // namespace steamvault
