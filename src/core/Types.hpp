#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace steamvault {

struct UserProfile {
    std::string steamId64;
    std::string personaName;
    std::string profileUrl;
    std::string avatarUrl;
    int steamLevel = 0;
    int64_t timeCreated = 0;
    int personaState = 0;
};

struct OwnedGame {
    uint32_t appId = 0;
    std::string name;
    int playtimeForeverMin = 0;
    int playtime2WeeksMin = 0;
    int64_t lastPlayedTimestamp = 0;
    std::string developer;
    std::string publisher;
    std::vector<std::string> genres;
    std::vector<std::string> categories;
    double priceEur = 0.0;
    int metacriticScore = 0;
    int releaseYear = 0;
    bool isFree = false;
    bool hasTradingCards = false;
    int achievementsUnlocked = 0;
    int achievementsTotal = 0;
    bool detailsFetched = false;
    bool isDemo = false;
    bool isHidden = false;

    double playtimeHours() const { return static_cast<double>(playtimeForeverMin) / 60.0; }
    double completionPercent() const {
        if (achievementsTotal <= 0) return 0.0;
        return (100.0 * static_cast<double>(achievementsUnlocked)) / static_cast<double>(achievementsTotal);
    }
    double costPerHour() const {
        if (priceEur <= 0.0 || playtimeForeverMin <= 0) return 0.0;
        return priceEur / playtimeHours();
    }
};

enum class DemoSortMode {
    SeparateCategory = 0, // Place demos in dedicated "Demos" category (excluded from A-Z)
    HideGames = 1,        // Hide demo games in Steam (user-collections.hidden)
    CategoryAndHide = 2   // Both put in "Demos" category AND hide from main view
};

inline const char* demoSortModeToString(DemoSortMode m) {
    switch (m) {
        case DemoSortMode::SeparateCategory: return "Categorie \"Demos\" dediee";
        case DemoSortMode::HideGames:        return "Masquer les Demos dans Steam";
        case DemoSortMode::CategoryAndHide:  return "Categorie \"Demos\" + Masquer";
    }
    return "Categorie \"Demos\" dediee";
}

enum class PackageStatus {
    Pending = 0,
    Claimed = 1,
    AlreadyOwned = 2,
    RateLimited = 3,
    Failed = 4,
    Skipped = 5
};

inline const char* packageStatusToString(PackageStatus s) {
    switch (s) {
        case PackageStatus::Pending:      return "En attente";
        case PackageStatus::Claimed:      return "Recupere";
        case PackageStatus::AlreadyOwned: return "Deja possede";
        case PackageStatus::RateLimited:  return "Rate-limit";
        case PackageStatus::Failed:       return "Echec";
        case PackageStatus::Skipped:      return "Ignore";
    }
    return "Inconnu";
}

struct FreePackage {
    uint32_t subId = 0;
    uint32_t appId = 0;
    std::string name;
    std::string packageType; // "Game", "DLC", "Demo", "Playtest", "Tool", "Soundtrack"
    std::string source;      // "SteamStore", "SteamDB", "Imported", "Giveaway"
    PackageStatus status = PackageStatus::Pending;
    std::string lastMessage;
    int64_t discoveredAt = 0;
    int64_t claimedAt = 0;
};

enum class KeyRedeemStatus {
    Pending = 0,
    Success = 1,
    AlreadyOwned = 2,
    Duplicate = 3,
    Invalid = 4,
    RateLimited = 5,
    Error = 6
};

inline const char* keyStatusToString(KeyRedeemStatus s) {
    switch (s) {
        case KeyRedeemStatus::Pending:      return "En attente";
        case KeyRedeemStatus::Success:      return "Activee";
        case KeyRedeemStatus::AlreadyOwned: return "Deja possede";
        case KeyRedeemStatus::Duplicate:    return "Deja utilisee";
        case KeyRedeemStatus::Invalid:      return "Invalide";
        case KeyRedeemStatus::RateLimited:  return "Rate-limit";
        case KeyRedeemStatus::Error:        return "Erreur";
    }
    return "Inconnu";
}

struct SteamKeyEntry {
    std::string key;
    std::string label;
    std::string source;
    KeyRedeemStatus status = KeyRedeemStatus::Pending;
    std::string responseMessage;
    int64_t timestamp = 0;
};

enum class GiveawayCategory {
    FreeToKeep = 0,
    DevKeyBeta = 1,
    Giveaway = 2,
    DlcLoot = 3,
    FreeWeekend = 4
};

inline const char* giveawayCategoryToString(GiveawayCategory c) {
    switch (c) {
        case GiveawayCategory::FreeToKeep:  return "Gratuit a vie";
        case GiveawayCategory::DevKeyBeta:  return "Dev Key / Beta";
        case GiveawayCategory::Giveaway:    return "Giveaway";
        case GiveawayCategory::DlcLoot:     return "DLC / Loot";
        case GiveawayCategory::FreeWeekend: return "Week-end gratuit";
    }
    return "Autre";
}

struct GiveawayItem {
    std::string id;          // Unique deduplication key (e.g. "gp_1234", "reddit_abc", "steam_555")
    std::string title;
    std::string description;
    std::string url;
    std::string source;      // "GamerPower", "r/FreeGamesOnSteam", "r/FreeGameFindings", "Steam100Off", "Manual"
    std::string platform;    // "Steam", "PC"
    GiveawayCategory category = GiveawayCategory::Giveaway;
    uint32_t steamAppId = 0;
    std::string worth;       // e.g. "$19.99"
    std::string endDate;     // ISO or human-readable
    std::string keyCode;     // Optional direct dev/beta key
    int64_t discoveredAt = 0;
    bool claimed = false;
    bool bookmarked = false;
    bool hidden = false;
};

struct CardDropItem {
    uint32_t appId = 0;
    std::string gameName;
    int cardsRemaining = 0;
    int cardsTotal = 0;
    double playtimeHours = 0.0;
    double estimatedCardValueEur = 0.05;
    bool blacklisted = false;
    bool currentlyIdling = false;
    int cardsFarmedSession = 0;
};

enum class FarmStrategy {
    SmartHybrid = 0,    // Multi-idle (<2h) up to 32 games, then solo (>2h) for fast drops
    FastMultiIdle = 1,  // Idle up to N games simultaneously
    SoloMostCards = 2,  // Idle 1 game at a time with most cards remaining
    SoloLeastTime = 3   // Idle 1 game at a time closest to 2h threshold
};

inline const char* farmStrategyToString(FarmStrategy s) {
    switch (s) {
        case FarmStrategy::SmartHybrid:   return "Hybride Intelligent (Multi <2h puis Solo >2h)";
        case FarmStrategy::FastMultiIdle: return "Multi-Idle Rapide (jusqu'a 32 jeux)";
        case FarmStrategy::SoloMostCards: return "Solo - Plus de cartes restantes";
        case FarmStrategy::SoloLeastTime: return "Solo - Proche des 2h";
    }
    return "Hybride Intelligent";
}

struct WishlistDealItem {
    uint32_t appId = 0;
    std::string title;
    double normalPriceEur = 0.0;
    double salePriceEur = 0.0;
    double historicalLowEur = 0.0;
    int savingsPercent = 0;
    int steamRatingPercent = 0;
    int metacriticScore = 0;
    std::string dealRating;
    std::string source = "SteamWishlist"; // "SteamWishlist" or "CheapShark"
    bool isFree100Off = false;
    bool isHistoricalLow = false;
    int64_t updatedAt = 0;
};

struct AchievementItem {
    std::string apiName;       // Internal Steam ID e.g. "ACH_WIN_ONE_GAME"
    std::string displayName;   // Human-readable name
    std::string description;   // Optional unlock description
    double globalPercent = 0.0;// Global rarity % of players who unlocked it
    bool achieved = false;
    int64_t unlockTime = 0;
    bool selected = false;     // UI checkbox state for selective unlock
};

} // namespace steamvault
