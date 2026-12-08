#pragma once

#include "core/Types.hpp"
#include <mutex>
#include <sqlite3.h>
#include <string>
#include <vector>

namespace steamvault {

class Database {
public:
    Database() = default;
    ~Database();

    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;

    bool open(const std::string& dbPath);
    void close();
    bool isOpen() const { return db_ != nullptr; }

    // Owned games
    bool upsertOwnedGames(const std::vector<OwnedGame>& games);
    bool upsertOwnedGame(const OwnedGame& game);
    bool updateOwnedGameFlags(uint32_t appId, bool isDemo, bool isHidden);
    std::vector<OwnedGame> getOwnedGames() const;

    // Free packages
    bool upsertFreePackages(const std::vector<FreePackage>& packages);
    bool updateFreePackageStatus(uint32_t subId, PackageStatus status, const std::string& message, int64_t claimedAt = 0);
    std::vector<FreePackage> getFreePackages() const;

    // Giveaways & Dev Keys
    bool upsertGiveaways(const std::vector<GiveawayItem>& items);
    bool updateGiveawayFlags(const std::string& id, bool claimed, bool bookmarked, bool hidden);
    std::vector<GiveawayItem> getGiveaways(bool includeHidden = false) const;

    // Key redemption history
    bool upsertKeyEntry(const SteamKeyEntry& entry);
    std::vector<SteamKeyEntry> getKeyHistory() const;

    // Trading card queue
    bool upsertCardDrops(const std::vector<CardDropItem>& items);
    bool updateCardBlacklist(uint32_t appId, bool blacklisted);
    std::vector<CardDropItem> getCardDrops() const;

    // Wishlist & Deals radar
    bool upsertWishlistDeals(const std::vector<WishlistDealItem>& items);
    std::vector<WishlistDealItem> getWishlistDeals() const;

    // Demo data loader for immediate exploration
    void populateDemoData();

private:
    bool initSchema();
    bool exec(const std::string& sql);

    static std::string joinStrings(const std::vector<std::string>& vec);
    static std::vector<std::string> splitStrings(const std::string& str);

    sqlite3* db_ = nullptr;
    mutable std::mutex mutex_;
};

} // namespace steamvault
