#include "giveaways/GiveawayAggregator.hpp"
#include "core/Logger.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <nlohmann/json.hpp>
#include <regex>

namespace steamvault {

using json = nlohmann::json;

namespace {

int64_t nowUnix() {
    return std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

std::string toLowerStr(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

uint32_t extractSteamAppIdFromUrl(const std::string& text) {
    static const std::regex kAppRe(R"(store\.steampowered\.com/app/(\d+))");
    std::smatch m;
    if (std::regex_search(text, m, kAppRe)) {
        try { return static_cast<uint32_t>(std::stoul(m[1].str())); } catch (...) {}
    }
    return 0;
}

} // namespace

GiveawayAggregator::GiveawayAggregator(const HttpClient& http, Database& db)
    : http_(http), db_(db) {}

GiveawayCategory GiveawayAggregator::classifyTitle(const std::string& title, const std::string& typeHint) {
    std::string low = toLowerStr(title + " " + typeHint);

    if (low.find("dev key") != std::string::npos ||
        low.find("beta") != std::string::npos ||
        low.find("alpha") != std::string::npos ||
        low.find("playtest") != std::string::npos ||
        low.find("early access") != std::string::npos ||
        low.find("closed test") != std::string::npos) {
        return GiveawayCategory::DevKeyBeta;
    }
    if (low.find("weekend") != std::string::npos ||
        low.find("free to play for") != std::string::npos) {
        return GiveawayCategory::FreeWeekend;
    }
    if (low.find("dlc") != std::string::npos ||
        low.find("loot") != std::string::npos ||
        low.find("soundtrack") != std::string::npos ||
        low.find("skin") != std::string::npos ||
        low.find("in-game") != std::string::npos) {
        return GiveawayCategory::DlcLoot;
    }
    if (low.find("100%") != std::string::npos ||
        low.find("free to keep") != std::string::npos ||
        low.find("gratuit a vie") != std::string::npos ||
        low.find("steam100off") != std::string::npos) {
        return GiveawayCategory::FreeToKeep;
    }
    return GiveawayCategory::Giveaway;
}

std::vector<GiveawayItem> GiveawayAggregator::parseGamerPowerJson(const std::string& jsonBody) {
    std::vector<GiveawayItem> out;
    int64_t now = nowUnix();

    try {
        auto j = json::parse(jsonBody);
        if (!j.is_array()) return out;

        for (const auto& entry : j) {
            GiveawayItem item;
            int idNum = entry.value("id", 0);
            item.id = "gp_" + std::to_string(idNum);
            item.title = entry.value("title", "");
            if (item.title.empty()) continue;

            item.description = entry.value("description", "");
            item.url = entry.value("open_giveaway_url", entry.value("giveaway_url", ""));
            item.source = "GamerPower";
            item.platform = entry.value("platforms", "Steam");
            item.worth = entry.value("worth", "N/A");
            item.endDate = entry.value("end_date", "N/A");
            std::string typeStr = entry.value("type", "");
            item.category = classifyTitle(item.title, typeStr);
            item.steamAppId = extractSteamAppIdFromUrl(item.url + " " + item.description);
            item.discoveredAt = now;

            out.push_back(std::move(item));
        }
    } catch (...) {}
    return out;
}

std::vector<GiveawayItem> GiveawayAggregator::parseRedditJson(const std::string& jsonBody, const std::string& subreddit) {
    std::vector<GiveawayItem> out;
    int64_t now = nowUnix();

    try {
        auto j = json::parse(jsonBody);
        if (!j.contains("data") || !j["data"].contains("children")) return out;

        for (const auto& child : j["data"]["children"]) {
            if (!child.contains("data")) continue;
            const auto& d = child["data"];

            if (d.value("stickied", false)) continue;
            std::string flair = d.value("link_flair_text", "");
            std::string lowFlair = toLowerStr(flair);
            if (lowFlair.find("expired") != std::string::npos ||
                lowFlair.find("ended") != std::string::npos) {
                continue;
            }

            std::string title = d.value("title", "");
            if (title.empty()) continue;

            // Keep Steam-relevant posts or dev key / beta posts
            std::string lowTitle = toLowerStr(title);
            bool isSteamSub = (toLowerStr(subreddit).find("steam") != std::string::npos);
            bool mentionsSteamOrKey = (lowTitle.find("steam") != std::string::npos ||
                                       lowTitle.find("beta") != std::string::npos ||
                                       lowTitle.find("dev") != std::string::npos ||
                                       lowTitle.find("key") != std::string::npos);
            if (!isSteamSub && !mentionsSteamOrKey) continue;

            GiveawayItem item;
            item.id = "rd_" + d.value("id", "");
            item.title = title;
            item.description = d.value("selftext", "");
            if (item.description.size() > 280) {
                item.description = item.description.substr(0, 277) + "...";
            }
            std::string postUrl = d.value("url", "");
            std::string permalink = "https://www.reddit.com" + d.value("permalink", "");
            item.url = postUrl.empty() ? permalink : postUrl;
            item.source = "r/" + subreddit;
            item.platform = "Steam";
            item.worth = "Gratuit";
            item.endDate = flair.empty() ? "Actif" : flair;
            item.category = classifyTitle(title, flair);
            item.steamAppId = extractSteamAppIdFromUrl(item.url + " " + item.description);
            item.discoveredAt = static_cast<int64_t>(d.value("created_utc", static_cast<double>(now)));

            out.push_back(std::move(item));
        }
    } catch (...) {}
    return out;
}

std::vector<GiveawayItem> GiveawayAggregator::fetchGamerPower() const {
    auto resp = http_.get("https://www.gamerpower.com/api/giveaways?platform=steam&sort-by=date", {}, "", 20);
    if (!resp.ok()) {
        Logger::instance().warning("Giveaways", "GamerPower indisponible (HTTP " + std::to_string(resp.statusCode) + ")");
        return {};
    }
    auto items = parseGamerPowerJson(resp.body);
    Logger::instance().info("Giveaways", "GamerPower: " + std::to_string(items.size()) + " offres recuperees.");
    return items;
}

std::vector<GiveawayItem> GiveawayAggregator::fetchRedditSubreddit(const std::string& subreddit) const {
    std::string url = "https://www.reddit.com/r/" + subreddit + "/new.json?limit=25";
    auto resp = http_.get(url, {{"User-Agent", "SteamVault/1.0 (Native C++ Desktop App)"}}, "", 20);
    if (!resp.ok()) {
        Logger::instance().warning("Giveaways", "r/" + subreddit + " indisponible (HTTP " + std::to_string(resp.statusCode) + ")");
        return {};
    }
    auto items = parseRedditJson(resp.body, subreddit);
    Logger::instance().info("Giveaways", "r/" + subreddit + ": " + std::to_string(items.size()) + " offres recuperees.");
    return items;
}

std::vector<GiveawayItem> GiveawayAggregator::fetchSteam100Off() const {
    std::vector<GiveawayItem> out;
    int64_t now = nowUnix();

    std::string url = "https://store.steampowered.com/search/results/?specials=1&maxprice=free&infinite=1&json=1";
    auto resp = http_.get(url, {{"X-Requested-With", "XMLHttpRequest"}}, "", 20);
    if (!resp.ok()) {
        Logger::instance().warning("Giveaways", "Steam 100% Off indisponible.");
        return out;
    }

    try {
        auto j = json::parse(resp.body);
        std::string html = j.value("results_html", "");
        static const std::regex kAppIdRe(R"re(data-ds-appid="(\d+)")re");
        static const std::regex kTitleRe(R"re(class="title">([^<]+)<)re");

        size_t pos = 0;
        const std::string marker = "search_result_row";
        while ((pos = html.find(marker, pos)) != std::string::npos) {
            size_t nextPos = html.find(marker, pos + marker.size());
            std::string row = (nextPos == std::string::npos) ? html.substr(pos) : html.substr(pos, nextPos - pos);
            pos += marker.size();

            // Must actually be a 100% discount promo
            if (row.find("-100%") == std::string::npos) continue;

            std::smatch mApp, mTitle;
            if (!std::regex_search(row, mApp, kAppIdRe)) continue;

            GiveawayItem item;
            item.steamAppId = static_cast<uint32_t>(std::stoul(mApp[1].str()));
            item.id = "steam100_" + std::to_string(item.steamAppId);
            item.title = std::regex_search(row, mTitle, kTitleRe) ? mTitle[1].str() : ("Steam App " + std::to_string(item.steamAppId));
            item.description = "Promotion Steam -100% (Gratuit a vie pendant une duree limitee).";
            item.url = "https://store.steampowered.com/app/" + std::to_string(item.steamAppId) + "/";
            item.source = "Steam100Off";
            item.platform = "Steam";
            item.category = GiveawayCategory::FreeToKeep;
            item.worth = "-100%";
            item.endDate = "Offre limitee";
            item.discoveredAt = now;
            out.push_back(std::move(item));
        }
        Logger::instance().info("Giveaways", "Steam -100%: " + std::to_string(out.size()) + " promotions trouvees.");
    } catch (...) {}

    return out;
}

int GiveawayAggregator::refreshAll(const AppConfig& config) {
    std::vector<GiveawayItem> combined;

    if (config.enableGamerPower) {
        auto gp = fetchGamerPower();
        combined.insert(combined.end(), std::make_move_iterator(gp.begin()), std::make_move_iterator(gp.end()));
    }
    if (config.enableSteam100Off) {
        auto st = fetchSteam100Off();
        combined.insert(combined.end(), std::make_move_iterator(st.begin()), std::make_move_iterator(st.end()));
    }
    if (config.enableRedditFeeds) {
        for (const auto& sub : config.customSubreddits) {
            if (sub.empty()) continue;
            auto rd = fetchRedditSubreddit(sub);
            combined.insert(combined.end(), std::make_move_iterator(rd.begin()), std::make_move_iterator(rd.end()));
        }
    }

    if (!combined.empty()) {
        db_.upsertGiveaways(combined);
        Logger::instance().success("Giveaways",
            "Agregation terminee : " + std::to_string(combined.size()) + " offres synchronisees.");
    }
    return static_cast<int>(combined.size());
}

} // namespace steamvault
