#pragma once

#include "core/Config.hpp"
#include "core/Database.hpp"
#include "core/HttpClient.hpp"
#include "core/Types.hpp"

#include <string>
#include <vector>

namespace steamvault {

class WishlistScanner {
public:
    WishlistScanner(const HttpClient& http, Database& db);

    // Fetch user's Steam Wishlist + top Steam deals via CheapShark API
    int refreshAll(const AppConfig& config);

    // Fetch user's Steam Wishlist items & prices
    std::vector<WishlistDealItem> fetchSteamWishlist(const AppConfig& config) const;

    // Fetch top Steam store deals (including 100% off & deep historical discounts) via CheapShark
    std::vector<WishlistDealItem> fetchTopSteamDeals(int maxItems = 60) const;

    // Send a Discord webhook alert (if configured)
    bool sendDiscordAlert(const std::string& webhookUrl, const std::string& title, const std::string& message) const;

    // Pure parser exposed for unit tests
    static std::vector<WishlistDealItem> parseCheapSharkDealsJson(const std::string& jsonBody);

private:
    const HttpClient& http_;
    Database& db_;
};

} // namespace steamvault
