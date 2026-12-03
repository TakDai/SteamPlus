#pragma once

#include "core/Config.hpp"
#include "core/Database.hpp"
#include "core/HttpClient.hpp"
#include "core/Types.hpp"

#include <string>
#include <vector>

namespace steamvault {

class GiveawayAggregator {
public:
    GiveawayAggregator(const HttpClient& http, Database& db);

    // Refresh all enabled sources and persist to SQLite
    int refreshAll(const AppConfig& config);

    // Individual source fetchers
    std::vector<GiveawayItem> fetchGamerPower() const;
    std::vector<GiveawayItem> fetchRedditSubreddit(const std::string& subreddit) const;
    std::vector<GiveawayItem> fetchSteam100Off() const;

    // Pure parsers (exposed for unit testing)
    static std::vector<GiveawayItem> parseGamerPowerJson(const std::string& jsonBody);
    static std::vector<GiveawayItem> parseRedditJson(const std::string& jsonBody, const std::string& subreddit);
    static GiveawayCategory classifyTitle(const std::string& title, const std::string& typeHint = "");

private:
    const HttpClient& http_;
    Database& db_;
};

} // namespace steamvault
