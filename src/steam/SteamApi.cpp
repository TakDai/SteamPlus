#include "steam/SteamApi.hpp"
#include "core/Logger.hpp"
#include "steam/LibraryOrganizer.hpp"

#include <algorithm>
#include <cstring>
#include <nlohmann/json.hpp>
#include <regex>
#include <sstream>
#include <unordered_map>

namespace steamvault {

using json = nlohmann::json;

namespace {

std::string buildAuthQueryParam(const AppConfig& config) {
    if (!config.accessToken.empty()) {
        return "access_token=" + HttpClient::urlEncode(config.accessToken);
    }
    return "key=" + HttpClient::urlEncode(config.steamApiKey);
}

} // namespace

SteamApi::SteamApi(const HttpClient& http) : http_(http) {}

std::optional<std::string> SteamApi::resolveVanityUrl(const std::string& apiKey, const std::string& vanity) const {
    if (apiKey.empty() || vanity.empty()) return std::nullopt;

    std::string url = "https://api.steampowered.com/ISteamUser/ResolveVanityURL/v1/?key=" +
                      HttpClient::urlEncode(apiKey) + "&vanityurl=" + HttpClient::urlEncode(vanity);
    auto resp = http_.get(url);
    if (!resp.ok()) return std::nullopt;

    try {
        auto j = json::parse(resp.body);
        if (j.contains("response") && j["response"].value("success", 0) == 1) {
            return j["response"].value("steamid", "");
        }
    } catch (...) {}
    return std::nullopt;
}

std::optional<UserProfile> SteamApi::fetchUserProfile(const AppConfig& config) const {
    if (!config.hasApiCredentials()) return std::nullopt;

    UserProfile profile;
    profile.steamId64 = config.steamId64;
    profile.personaName = config.accountName;

    std::string authParam = buildAuthQueryParam(config);
    std::string url = "https://api.steampowered.com/ISteamUser/GetPlayerSummaries/v2/?" +
                      authParam + "&steamids=" + HttpClient::urlEncode(config.steamId64);
    auto resp = http_.get(url);
    if (resp.ok()) {
        try {
            auto j = json::parse(resp.body);
            auto& players = j["response"]["players"];
            if (!players.empty()) {
                const auto& p = players[0];
                profile.personaName = p.value("personaname", profile.personaName);
                profile.profileUrl = p.value("profileurl", "");
                profile.avatarUrl = p.value("avatarfull", "");
                profile.timeCreated = p.value("timecreated", int64_t{0});
                profile.personaState = p.value("personastate", 0);
            }
        } catch (...) {}
    }

    std::string lvlUrl = "https://api.steampowered.com/IPlayerService/GetSteamLevel/v1/?" +
                         authParam + "&steamid=" + HttpClient::urlEncode(config.steamId64);
    auto lvlResp = http_.get(lvlUrl);
    if (lvlResp.ok()) {
        try {
            auto lj = json::parse(lvlResp.body);
            profile.steamLevel = lj["response"].value("player_level", 0);
        } catch (...) {}
    }

    return profile;
}

std::vector<OwnedGame> SteamApi::fetchOwnedGames(const AppConfig& config) const {
    std::vector<OwnedGame> games;
    if (!config.hasApiCredentials()) {
        Logger::instance().warning("SteamAPI", "Connecte-toi a Steam pour synchroniser ta bibliotheque.");
        return games;
    }

    // include_free_sub=1 & skip_unvetted_apps=0 returns ALL free packages, F2P licenses, and Demos!
    std::string url = "https://api.steampowered.com/IPlayerService/GetOwnedGames/v1/?" +
                      buildAuthQueryParam(config) +
                      "&steamid=" + HttpClient::urlEncode(config.steamId64) +
                      "&include_appinfo=1&include_played_free_games=1&include_free_sub=1&skip_unvetted_apps=0&format=json";

    auto resp = http_.get(url, {}, "", 30);
    if (!resp.ok()) {
        Logger::instance().error("SteamAPI", "GetOwnedGames echec: " + resp.error +
                                             " (HTTP " + std::to_string(resp.statusCode) + ")");
        return games;
    }

    try {
        auto j = json::parse(resp.body);
        if (!j.contains("response") || !j["response"].contains("games")) {
            Logger::instance().warning("SteamAPI", "Aucun jeu retourne (profil prive ?).");
            return games;
        }
        for (const auto& item : j["response"]["games"]) {
            OwnedGame g;
            g.appId = item.value("appid", uint32_t{0});
            g.name = item.value("name", "App " + std::to_string(g.appId));
            g.playtimeForeverMin = item.value("playtime_forever", 0);
            g.playtime2WeeksMin = item.value("playtime_2weeks", 0);
            g.lastPlayedTimestamp = item.value("rtime_last_played", int64_t{0});
            g.isDemo = LibraryOrganizer::detectIsDemo(g, true);
            games.push_back(std::move(g));
        }
        Logger::instance().success("SteamAPI", std::to_string(games.size()) + " jeux & demos recuperes depuis Steam.");
    } catch (const std::exception& e) {
        Logger::instance().error("SteamAPI", std::string("Erreur parsing GetOwnedGames: ") + e.what());
    }

    return games;
}

bool SteamApi::enrichGameDetails(OwnedGame& game) const {
    std::string url = "https://store.steampowered.com/api/appdetails?appids=" +
                      std::to_string(game.appId) + "&cc=fr&l=french";
    auto resp = http_.get(url, {}, "", 15);
    if (!resp.ok()) return false;

    try {
        auto j = json::parse(resp.body);
        std::string key = std::to_string(game.appId);
        if (!j.contains(key) || !j[key].value("success", false) || !j[key].contains("data")) {
            return false;
        }
        const auto& d = j[key]["data"];

        std::string appType = d.value("type", "");
        if (appType == "demo") {
            game.isDemo = true;
        }

        game.isFree = d.value("is_free", false);
        if (d.contains("developers") && d["developers"].is_array() && !d["developers"].empty()) {
            game.developer = d["developers"][0].get<std::string>();
        }
        if (d.contains("publishers") && d["publishers"].is_array() && !d["publishers"].empty()) {
            game.publisher = d["publishers"][0].get<std::string>();
        }
        game.genres.clear();
        if (d.contains("genres") && d["genres"].is_array()) {
            for (const auto& genre : d["genres"]) {
                if (genre.contains("description")) {
                    game.genres.push_back(genre["description"].get<std::string>());
                }
            }
        }
        game.categories.clear();
        game.hasTradingCards = false;
        if (d.contains("categories") && d["categories"].is_array()) {
            for (const auto& cat : d["categories"]) {
                int id = cat.value("id", 0);
                if (id == 10) game.isDemo = true;          // Game demo
                if (id == 29) game.hasTradingCards = true; // Steam Trading Cards
                if (cat.contains("description")) {
                    game.categories.push_back(cat["description"].get<std::string>());
                }
            }
        }
        if (d.contains("price_overview") && d["price_overview"].is_object()) {
            int initialCents = d["price_overview"].value("initial", 0);
            game.priceEur = static_cast<double>(initialCents) / 100.0;
        } else if (game.isFree) {
            game.priceEur = 0.0;
        }
        if (d.contains("metacritic") && d["metacritic"].is_object()) {
            game.metacriticScore = d["metacritic"].value("score", 0);
        }
        if (d.contains("release_date") && d["release_date"].is_object()) {
            std::string dateStr = d["release_date"].value("date", "");
            std::smatch m;
            static const std::regex kYearRe(R"(\b(19\d{2}|20\d{2})\b)");
            if (std::regex_search(dateStr, m, kYearRe)) {
                game.releaseYear = std::stoi(m[1].str());
            }
        }
        game.detailsFetched = true;
        return true;
    } catch (...) {
        return false;
    }
}

bool SteamApi::fetchGameAchievements(const AppConfig& config, OwnedGame& game) const {
    if (!config.hasApiCredentials()) return false;

    std::string url = "https://api.steampowered.com/ISteamUserStats/GetPlayerAchievements/v1/?" +
                      buildAuthQueryParam(config) +
                      "&steamid=" + HttpClient::urlEncode(config.steamId64) +
                      "&appid=" + std::to_string(game.appId);
    auto resp = http_.get(url, {}, "", 12);
    if (!resp.ok()) return false;

    try {
        auto j = json::parse(resp.body);
        if (!j.contains("playerstats") || !j["playerstats"].value("success", false)) return false;
        if (!j["playerstats"].contains("achievements")) return false;
        int total = 0;
        int unlocked = 0;
        for (const auto& a : j["playerstats"]["achievements"]) {
            ++total;
            if (a.value("achieved", 0) == 1) ++unlocked;
        }
        game.achievementsTotal = total;
        game.achievementsUnlocked = unlocked;
        return true;
    } catch (...) {
        return false;
    }
}

std::vector<AchievementItem> SteamApi::fetchDetailedAchievements(const AppConfig& config, uint32_t appId) const {
    std::vector<AchievementItem> out;
    if (appId == 0) return out;

    std::unordered_map<std::string, size_t> indexByApiName;

    // 1. Keyless Global Rarity Percentages (always works even without Web API key!)
    auto globResp = http_.get(
        "https://api.steampowered.com/ISteamUserStats/GetGlobalAchievementPercentagesForApp/v2/?gameid=" +
        std::to_string(appId), {}, "", 12);
    if (globResp.ok()) {
        try {
            auto gj = json::parse(globResp.body);
            if (gj.contains("achievementpercentages") && gj["achievementpercentages"].contains("achievements")) {
                for (const auto& a : gj["achievementpercentages"]["achievements"]) {
                    std::string apiName = a.value("name", "");
                    if (apiName.empty()) continue;
                    double pct = 0.0;
                    if (a.contains("percent")) {
                        if (a["percent"].is_number()) pct = a["percent"].get<double>();
                        else if (a["percent"].is_string()) {
                            try { pct = std::stod(a["percent"].get<std::string>()); } catch (...) {}
                        }
                    }
                    AchievementItem item;
                    item.apiName = apiName;
                    item.displayName = apiName;
                    item.globalPercent = pct;
                    indexByApiName[apiName] = out.size();
                    out.push_back(std::move(item));
                }
            }
        } catch (...) {}
    }

    // 2. Player unlocked state + localized names/descriptions via GetPlayerAchievements
    if (config.hasApiCredentials()) {
        std::string pUrl = "https://api.steampowered.com/ISteamUserStats/GetPlayerAchievements/v1/?" +
                           buildAuthQueryParam(config) +
                           "&steamid=" + HttpClient::urlEncode(config.steamId64) +
                           "&appid=" + std::to_string(appId) + "&l=french";
        auto pResp = http_.get(pUrl, {}, "", 15);
        if (pResp.ok()) {
            try {
                auto pj = json::parse(pResp.body);
                if (pj.contains("playerstats") && pj["playerstats"].contains("achievements")) {
                    for (const auto& a : pj["playerstats"]["achievements"]) {
                        std::string apiName = a.value("apiname", "");
                        if (apiName.empty()) continue;
                        auto it = indexByApiName.find(apiName);
                        if (it == indexByApiName.end()) {
                            AchievementItem item;
                            item.apiName = apiName;
                            item.displayName = apiName;
                            indexByApiName[apiName] = out.size();
                            out.push_back(std::move(item));
                            it = indexByApiName.find(apiName);
                        }
                        auto& target = out[it->second];
                        target.achieved = (a.value("achieved", 0) == 1);
                        target.unlockTime = a.value("unlocktime", int64_t{0});
                        std::string locName = a.value("name", "");
                        std::string locDesc = a.value("description", "");
                        if (!locName.empty()) target.displayName = locName;
                        if (!locDesc.empty()) target.description = locDesc;
                    }
                }
            } catch (...) {}
        }

        // 3. Schema fallback if display names weren't returned
        std::string sUrl = "https://api.steampowered.com/ISteamUserStats/GetSchemaForGame/v2/?" +
                           buildAuthQueryParam(config) +
                           "&appid=" + std::to_string(appId) + "&l=french";
        auto sResp = http_.get(sUrl, {}, "", 12);
        if (sResp.ok()) {
            try {
                auto sj = json::parse(sResp.body);
                if (sj.contains("game") && sj["game"].contains("availableGameStats") &&
                    sj["game"]["availableGameStats"].contains("achievements")) {
                    for (const auto& a : sj["game"]["availableGameStats"]["achievements"]) {
                        std::string apiName = a.value("name", "");
                        if (apiName.empty()) continue;
                        auto it = indexByApiName.find(apiName);
                        if (it != indexByApiName.end()) {
                            std::string dn = a.value("displayName", "");
                            std::string ds = a.value("description", "");
                            if (!dn.empty()) out[it->second].displayName = dn;
                            if (!ds.empty() && out[it->second].description.empty()) out[it->second].description = ds;
                        }
                    }
                }
            } catch (...) {}
        }
    }

    // Sort: unlocked last (so locked ones are immediately visible), then by highest global %
    std::sort(out.begin(), out.end(), [](const AchievementItem& a, const AchievementItem& b) {
        if (a.achieved != b.achieved) return !a.achieved; // Locked first
        return a.globalPercent > b.globalPercent;
    });

    return out;
}

bool SteamApi::fetchDynamicUserData(const AppConfig& config,
                                    std::unordered_set<uint32_t>& ownedApps,
                                    std::unordered_set<uint32_t>& ownedSubs) const {
    if (!config.hasSessionCookies()) return false;

    std::string cookie = HttpClient::buildSteamCookieHeader(config.sessionId, config.steamLoginSecure);
    auto resp = http_.get("https://store.steampowered.com/dynamicstore/userdata/",
                          {{"Referer", "https://store.steampowered.com/"}}, cookie, 20);
    if (!resp.ok()) return false;

    try {
        auto j = json::parse(resp.body);
        if (j.contains("rgOwnedApps") && j["rgOwnedApps"].is_array()) {
            for (const auto& id : j["rgOwnedApps"]) ownedApps.insert(id.get<uint32_t>());
        }
        if (j.contains("rgOwnedPackages") && j["rgOwnedPackages"].is_array()) {
            for (const auto& id : j["rgOwnedPackages"]) ownedSubs.insert(id.get<uint32_t>());
        }
        return !ownedApps.empty() || !ownedSubs.empty();
    } catch (...) {
        return false;
    }
}

uint32_t SteamApi::resolveFreeSubId(const AppConfig& config, uint32_t appId) const {
    if (appId == 0) return 0;
    std::string url = "https://store.steampowered.com/app/" + std::to_string(appId) + "/";
    std::string cookie = HttpClient::buildSteamCookieHeader(config.sessionId, config.steamLoginSecure);
    if (cookie.empty()) {
        cookie = "birthtime=631152001; lastagecheckage=1-0-1990; wants_mature_content=1";
    }
    auto resp = http_.get(url, {}, cookie, 15);
    if (!resp.ok()) return 0;

    static const std::regex kSubInputRe(R"re(name="subid(?:\[\])?"\s+value="(\d+)")re");
    static const std::regex kAddFreeRe(R"re(AddFreeLicense\s*\(\s*(\d+))re");
    std::smatch m;
    if (std::regex_search(resp.body, m, kAddFreeRe)) {
        try { return static_cast<uint32_t>(std::stoul(m[1].str())); } catch (...) {}
    }
    if (std::regex_search(resp.body, m, kSubInputRe)) {
        try { return static_cast<uint32_t>(std::stoul(m[1].str())); } catch (...) {}
    }
    return 0;
}

ClaimResult SteamApi::claimFreeLicense(const AppConfig& config, uint32_t subId, uint32_t appId) const {
    if (!config.hasSessionCookies()) {
        return {PackageStatus::Failed, "Connecte-toi a Steam d'abord (bouton en bas a gauche)"};
    }

    uint32_t targetSubId = subId;
    if (appId > 0 && (targetSubId == 0 || targetSubId == appId)) {
        uint32_t resolved = resolveFreeSubId(config, appId);
        if (resolved > 0) {
            targetSubId = resolved;
        }
    }

    std::string url = "https://store.steampowered.com/freelicense/addfreelicense/" + std::to_string(targetSubId);
    std::string cookie = HttpClient::buildSteamCookieHeader(config.sessionId, config.steamLoginSecure);

    auto resp = http_.postForm(
        url,
        {{"ajax", "true"}, {"sessionid", config.sessionId}},
        {{"Referer", "https://store.steampowered.com/"}, {"X-Requested-With", "XMLHttpRequest"}},
        cookie,
        20);

    if (resp.statusCode == 429) {
        return {PackageStatus::RateLimited, "Rate-limit Steam (HTTP 429) - reessayer plus tard"};
    }
    if (!resp.ok()) {
        return {PackageStatus::Failed, "Erreur HTTP " + std::to_string(resp.statusCode) + " " + resp.error};
    }

    // Steam returns [] on success, or an error object / HTML
    std::string trimmed = resp.body;
    trimmed.erase(std::remove_if(trimmed.begin(), trimmed.end(), ::isspace), trimmed.end());

    if (trimmed == "[]" || trimmed == "true") {
        return {PackageStatus::Claimed, "Licence gratuite ajoutee au compte"};
    }

    try {
        auto j = json::parse(resp.body);
        if (j.is_array() && j.empty()) {
            return {PackageStatus::Claimed, "Licence gratuite ajoutee au compte"};
        }
        if (j.is_object()) {
            int purResult = j.value("purchaseresultdetail", 0);
            if (purResult == 9) {
                return {PackageStatus::AlreadyOwned, "Deja possede dans la bibliotheque"};
            }
            if (purResult == 53) {
                return {PackageStatus::RateLimited, "Trop de tentatives (Steam code 53 - limite ~50/h)"};
            }
            std::string msg = j.value("error", "Code Steam: " + std::to_string(purResult));
            return {PackageStatus::Failed, msg};
        }
    } catch (...) {
        if (resp.body.find("already own") != std::string::npos ||
            resp.body.find("possedez deja") != std::string::npos) {
            return {PackageStatus::AlreadyOwned, "Deja possede"};
        }
        if (resp.body.find("Too Many Requests") != std::string::npos ||
            resp.body.find("rate limit") != std::string::npos) {
            return {PackageStatus::RateLimited, "Limite de requetes atteinte"};
        }
    }

    return {PackageStatus::Failed, "Reponse inattendue de Steam"};
}

KeyRedeemResult SteamApi::redeemSteamKey(const AppConfig& config, const std::string& cdKey) const {
    if (!config.hasSessionCookies()) {
        return {KeyRedeemStatus::Error, "Cookies de session Steam requis", ""};
    }

    std::string cookie = HttpClient::buildSteamCookieHeader(config.sessionId, config.steamLoginSecure);
    auto resp = http_.postForm(
        "https://store.steampowered.com/account/ajaxregisterkey/",
        {{"product_key", cdKey}, {"sessionid", config.sessionId}},
        {{"Referer", "https://store.steampowered.com/account/registerkey"},
         {"X-Requested-With", "XMLHttpRequest"}},
        cookie,
        20);

    if (resp.statusCode == 429) {
        return {KeyRedeemStatus::RateLimited, "Rate-limit Steam (HTTP 429)", ""};
    }
    if (!resp.ok()) {
        return {KeyRedeemStatus::Error, "Erreur HTTP " + std::to_string(resp.statusCode), ""};
    }

    try {
        auto j = json::parse(resp.body);
        int success = j.value("success", 0);
        int detail = j.value("purchase_receipt_info", json::object()).value("result_detail",
                     j.value("purchase_result_details", 0));

        std::string productName;
        if (j.contains("purchase_receipt_info") && j["purchase_receipt_info"].contains("line_items") &&
            !j["purchase_receipt_info"]["line_items"].empty()) {
            productName = j["purchase_receipt_info"]["line_items"][0].value("line_item_description", "");
        }

        if (success == 1) {
            return {KeyRedeemStatus::Success,
                    productName.empty() ? "Cle activee avec succes !" : ("Activee : " + productName),
                    productName};
        }

        switch (detail) {
            case 9:  return {KeyRedeemStatus::AlreadyOwned, "Produit deja possede sur ce compte", productName};
            case 14: return {KeyRedeemStatus::Invalid, "Cle produit invalide", ""};
            case 15: return {KeyRedeemStatus::Duplicate, "Cle deja activee par un autre compte", ""};
            case 53: return {KeyRedeemStatus::RateLimited, "Trop de tentatives d'activation (cooldown Steam)", ""};
            default: return {KeyRedeemStatus::Error, "Refus Steam (code " + std::to_string(detail) + ")", ""};
        }
    } catch (const std::exception& e) {
        return {KeyRedeemStatus::Error, std::string("Reponse JSON invalide: ") + e.what(), ""};
    }
}

namespace {

std::string decodeHtmlEntities(std::string s) {
    const std::pair<const char*, const char*> entities[] = {
        {"&amp;", "&"}, {"&quot;", "\""}, {"&#39;", "'"}, {"&apos;", "'"},
        {"&lt;", "<"}, {"&gt;", ">"}, {"&nbsp;", " "}, {"&trade;", " TM"}, {"&reg;", ""}
    };
    for (const auto& [ent, rep] : entities) {
        size_t pos = 0;
        std::string needle(ent);
        while ((pos = s.find(needle, pos)) != std::string::npos) {
            s.replace(pos, needle.size(), rep);
            pos += std::strlen(rep);
        }
    }
    return s;
}

} // namespace

std::vector<CardDropItem> SteamApi::parseBadgesHtml(const std::string& html, double defaultCardValueEur) {
    std::vector<CardDropItem> drops;

    size_t pos = 0;
    const std::string marker = "badge_row ";
    static const std::regex kAppIdRe(R"(gamecards/(\d+))");
    static const std::regex kTitleRe(R"(badge_title[^>]*>\s*([^<\r\n]+))");
    static const std::regex kDropsEnRe(R"((\d+)\s+card\s+drops?\s+remaining)", std::regex::icase);
    static const std::regex kDropsFrRe(R"((\d+)\s+cartes?\s+restantes?)", std::regex::icase);
    static const std::regex kHoursRe(R"(([0-9]+(?:[.,][0-9]+)?)\s*(?:hrs?|heures?))", std::regex::icase);

    while ((pos = html.find(marker, pos)) != std::string::npos) {
        size_t nextPos = html.find(marker, pos + marker.size());
        std::string block = (nextPos == std::string::npos)
            ? html.substr(pos)
            : html.substr(pos, nextPos - pos);
        pos += marker.size();

        std::smatch mDrop;
        int remaining = 0;
        if (std::regex_search(block, mDrop, kDropsEnRe) || std::regex_search(block, mDrop, kDropsFrRe)) {
            remaining = std::stoi(mDrop[1].str());
        }
        if (remaining <= 0) continue;

        std::smatch mApp;
        if (!std::regex_search(block, mApp, kAppIdRe)) continue;

        CardDropItem item;
        item.appId = static_cast<uint32_t>(std::stoul(mApp[1].str()));
        item.cardsRemaining = remaining;
        item.cardsTotal = remaining;
        item.estimatedCardValueEur = defaultCardValueEur;

        std::smatch mTitle;
        if (std::regex_search(block, mTitle, kTitleRe)) {
            std::string title = decodeHtmlEntities(mTitle[1].str());
            size_t first = title.find_first_not_of(" \t\r\n");
            size_t last = title.find_last_not_of(" \t\r\n");
            if (first != std::string::npos) {
                item.gameName = title.substr(first, last - first + 1);
            }
        }
        if (item.gameName.empty()) {
            item.gameName = "App " + std::to_string(item.appId);
        }

        std::smatch mHours;
        if (std::regex_search(block, mHours, kHoursRe)) {
            std::string hStr = mHours[1].str();
            std::replace(hStr.begin(), hStr.end(), ',', '.');
            try { item.playtimeHours = std::stod(hStr); } catch (...) {}
        }

        drops.push_back(std::move(item));
    }

    return drops;
}

std::vector<CardDropItem> SteamApi::scanRemainingCardDrops(const AppConfig& config) const {
    std::vector<CardDropItem> allDrops;
    if (!config.hasSessionCookies() || config.steamId64.empty()) {
        Logger::instance().warning("CardFarmer", "SteamID64 et cookies de session requis pour scanner les badges.");
        return allDrops;
    }

    std::string cookie = HttpClient::buildSteamCookieHeader(config.sessionId, config.steamLoginSecure);
    std::unordered_set<uint32_t> seen;

    for (int page = 1; page <= 20; ++page) {
        std::string url = "https://steamcommunity.com/profiles/" + config.steamId64 +
                          "/badges/?p=" + std::to_string(page) + "&l=english";
        auto resp = http_.get(url, {{"Referer", "https://steamcommunity.com/"}}, cookie, 20);
        if (!resp.ok()) {
            Logger::instance().error("CardFarmer", "Echec scan badges page " + std::to_string(page));
            break;
        }

        auto pageDrops = parseBadgesHtml(resp.body, config.defaultCardValueEur);
        for (auto& d : pageDrops) {
            if (seen.insert(d.appId).second) {
                allDrops.push_back(std::move(d));
            }
        }

        // Stop if there's no next page link
        std::string nextPageMarker = "?p=" + std::to_string(page + 1);
        if (resp.body.find(nextPageMarker) == std::string::npos) {
            break;
        }
    }

    Logger::instance().success("CardFarmer",
        "Scan des badges termine : " + std::to_string(allDrops.size()) + " jeux avec cartes restantes.");
    return allDrops;
}

} // namespace steamvault
