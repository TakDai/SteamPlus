#include "steam/WishlistScanner.hpp"
#include "core/Logger.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <nlohmann/json.hpp>

namespace steamvault {

using json = nlohmann::json;

namespace {

int64_t nowUnix() {
    return std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

double safeParseDouble(const json& obj, const char* key) {
    if (!obj.contains(key)) return 0.0;
    try {
        if (obj[key].is_number()) return obj[key].get<double>();
        if (obj[key].is_string()) return std::stod(obj[key].get<std::string>());
    } catch (...) {}
    return 0.0;
}

uint32_t safeParseUint(const json& obj, const char* key) {
    if (!obj.contains(key) || obj[key].is_null()) return 0;
    try {
        if (obj[key].is_number_unsigned()) return obj[key].get<uint32_t>();
        if (obj[key].is_string()) {
            std::string s = obj[key].get<std::string>();
            if (!s.empty()) return static_cast<uint32_t>(std::stoul(s));
        }
    } catch (...) {}
    return 0;
}

} // namespace

WishlistScanner::WishlistScanner(const HttpClient& http, Database& db)
    : http_(http), db_(db) {}

std::vector<WishlistDealItem> WishlistScanner::parseCheapSharkDealsJson(const std::string& jsonBody) {
    std::vector<WishlistDealItem> out;
    int64_t now = nowUnix();

    try {
        auto j = json::parse(jsonBody);
        if (!j.is_array()) return out;

        for (const auto& entry : j) {
            uint32_t appId = safeParseUint(entry, "steamAppID");
            if (appId == 0) continue;

            WishlistDealItem d;
            d.appId = appId;
            d.title = entry.value("title", "App " + std::to_string(appId));
            d.normalPriceEur = safeParseDouble(entry, "normalPrice");
            d.salePriceEur = safeParseDouble(entry, "salePrice");
            d.savingsPercent = static_cast<int>(std::round(safeParseDouble(entry, "savings")));
            d.steamRatingPercent = static_cast<int>(safeParseDouble(entry, "steamRatingPercent"));
            d.metacriticScore = static_cast<int>(safeParseDouble(entry, "metacriticScore"));
            d.dealRating = entry.value("dealRating", "");
            d.source = "CheapShark";
            d.isFree100Off = (d.salePriceEur <= 0.01 && d.normalPriceEur > 0.5) || d.savingsPercent >= 100;
            d.isHistoricalLow = (d.savingsPercent >= 80 || safeParseDouble(entry, "dealRating") >= 9.5);
            d.historicalLowEur = d.isHistoricalLow ? d.salePriceEur : 0.0;
            d.updatedAt = now;
            out.push_back(std::move(d));
        }
    } catch (...) {}

    return out;
}

std::vector<WishlistDealItem> WishlistScanner::fetchTopSteamDeals(int maxItems) const {
    maxItems = std::clamp(maxItems, 10, 60);
    std::string url = "https://www.cheapshark.com/api/1.0/deals?storeID=1&onSale=1&sortBy=Deal%20Rating&pageSize=" +
                      std::to_string(maxItems);
    auto resp = http_.get(url, {}, "", 20);
    if (!resp.ok()) {
        Logger::instance().warning("WishlistDeals", "CheapShark API indisponible (HTTP " + std::to_string(resp.statusCode) + ")");
        return {};
    }
    auto deals = parseCheapSharkDealsJson(resp.body);
    Logger::instance().info("WishlistDeals", "CheapShark: " + std::to_string(deals.size()) + " meilleures promos Steam trouvees.");
    return deals;
}

std::vector<WishlistDealItem> WishlistScanner::fetchSteamWishlist(const AppConfig& config) const {
    std::vector<WishlistDealItem> out;
    if (config.steamId64.empty()) return out;

    int64_t now = nowUnix();

    // Valve's modern IWishlistService/GetWishlist/v1
    std::string url = "https://api.steampowered.com/IWishlistService/GetWishlist/v1/?steamid=" +
                      HttpClient::urlEncode(config.steamId64);
    if (!config.accessToken.empty()) {
        url += "&access_token=" + HttpClient::urlEncode(config.accessToken);
    } else if (!config.steamApiKey.empty()) {
        url += "&key=" + HttpClient::urlEncode(config.steamApiKey);
    }

    auto resp = http_.get(url, {}, "", 20);
    if (!resp.ok()) return out;

    std::vector<uint32_t> appIds;
    try {
        auto j = json::parse(resp.body);
        if (j.contains("response") && j["response"].contains("items") && j["response"]["items"].is_array()) {
            for (const auto& item : j["response"]["items"]) {
                uint32_t id = item.value("appid", uint32_t{0});
                if (id > 0) appIds.push_back(id);
                if (appIds.size() >= 60) break; // Batch price lookup for top 60 wishlist titles
            }
        }
    } catch (...) {}

    if (appIds.empty()) return out;

    // Batch fetch live prices & names from Steam Store appdetails (price_overview filter supports comma-separated appids!)
    std::string idList;
    for (size_t i = 0; i < appIds.size(); ++i) {
        if (i > 0) idList += ",";
        idList += std::to_string(appIds[i]);
    }

    auto priceResp = http_.get("https://store.steampowered.com/api/appdetails?appids=" + idList +
                               "&cc=fr&filters=price_overview,basic", {}, "", 20);

    json pj = json::object();
    if (priceResp.ok()) {
        try { pj = json::parse(priceResp.body); } catch (...) {}
    }

    for (uint32_t id : appIds) {
        std::string key = std::to_string(id);
        WishlistDealItem item;
        item.appId = id;
        item.title = "Steam App #" + key;
        item.source = "SteamWishlist";
        item.updatedAt = now;

        if (pj.contains(key) && pj[key].value("success", false) && pj[key].contains("data")) {
            const auto& d = pj[key]["data"];
            if (d.contains("name") && d["name"].is_string()) {
                item.title = d["name"].get<std::string>();
            }
            if (d.contains("price_overview") && d["price_overview"].is_object()) {
                const auto& po = d["price_overview"];
                item.normalPriceEur = po.value("initial", 0) / 100.0;
                item.salePriceEur = po.value("final", 0) / 100.0;
                item.savingsPercent = po.value("discount_percent", 0);
                item.isFree100Off = (item.savingsPercent >= 100);
            }
        }
        out.push_back(std::move(item));
    }

    Logger::instance().success("WishlistDeals", std::to_string(out.size()) + " jeux recuperes depuis ta Wishlist Steam.");
    return out;
}

bool WishlistScanner::sendDiscordAlert(const std::string& webhookUrl,
                                       const std::string& title,
                                       const std::string& message) const {
    if (webhookUrl.empty()) return false;
    json payload = {
        {"username", "STEAMPLUS • SEEWORLD"},
        {"embeds", json::array({
            {
                {"title", title},
                {"description", message},
                {"color", 9156837} // #8BB8E5 Pale Blue
            }
        })}
    };
    auto resp = http_.postJson(webhookUrl, payload.dump(), 12);
    return resp.statusCode >= 200 && resp.statusCode < 300;
}

int WishlistScanner::refreshAll(const AppConfig& config) {
    std::vector<WishlistDealItem> all;

    auto wishlist = fetchSteamWishlist(config);
    all.insert(all.end(), std::make_move_iterator(wishlist.begin()), std::make_move_iterator(wishlist.end()));

    auto topDeals = fetchTopSteamDeals(60);
    all.insert(all.end(), std::make_move_iterator(topDeals.begin()), std::make_move_iterator(topDeals.end()));

    if (!all.empty()) {
        db_.upsertWishlistDeals(all);
        Logger::instance().success("WishlistDeals",
            "Radar mis a jour : " + std::to_string(all.size()) + " jeux & promos suivis.");
    }
    return static_cast<int>(all.size());
}

} // namespace steamvault
