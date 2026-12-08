#include "stats/LibraryAnalyzer.hpp"
#include "steam/LibraryOrganizer.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <nlohmann/json.hpp>
#include <set>
#include <unordered_map>

namespace steamvault {

using json = nlohmann::json;

namespace {

std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

bool containsIgnoreCase(const std::string& haystack, const std::string& needle) {
    if (needle.empty()) return true;
    return toLower(haystack).find(toLower(needle)) != std::string::npos;
}

std::string csvEscape(const std::string& s) {
    std::string out = "\"";
    for (char c : s) {
        if (c == '"') out += "\"\"";
        else out += c;
    }
    out += "\"";
    return out;
}

} // namespace

std::vector<OwnedGame> LibraryAnalyzer::applyFilter(const std::vector<OwnedGame>& games, const LibraryFilter& f) {
    std::vector<OwnedGame> out;
    out.reserve(games.size());

    for (const auto& g : games) {
        bool isDemo = LibraryOrganizer::detectIsDemo(g, true);
        if (f.hideDemos && isDemo) continue;
        if (f.onlyDemos && !isDemo) continue;
        if (f.hideHiddenGames && g.isHidden) continue;

        if (!f.alphabetBucket.empty()) {
            if (f.alphabetBucket == "DEMOS") {
                if (!isDemo) continue;
            } else {
                if (LibraryOrganizer::computeAlphabetBucket(g.name, false) != f.alphabetBucket) continue;
            }
        }

        if (!f.searchText.empty()) {
            bool match = containsIgnoreCase(g.name, f.searchText) ||
                         containsIgnoreCase(g.developer, f.searchText) ||
                         containsIgnoreCase(g.publisher, f.searchText) ||
                         std::to_string(g.appId).find(f.searchText) != std::string::npos;
            if (!match) continue;
        }

        if (!f.genreFilter.empty()) {
            bool hasGenre = false;
            for (const auto& genre : g.genres) {
                if (genre == f.genreFilter) { hasGenre = true; break; }
            }
            if (!hasGenre) continue;
        }

        if (!f.categoryFilter.empty()) {
            bool hasCat = false;
            for (const auto& cat : g.categories) {
                if (cat == f.categoryFilter) { hasCat = true; break; }
            }
            if (!hasCat) continue;
        }

        double hours = g.playtimeHours();
        if (hours < f.minHours || hours > f.maxHours) continue;
        if (f.onlyUnplayed && g.playtimeForeverMin > 0) continue;
        if (f.onlyPlayed && g.playtimeForeverMin == 0) continue;
        if (f.onlyFree && !g.isFree) continue;
        if (f.onlyPaid && g.isFree) continue;
        if (f.onlyWithTradingCards && !g.hasTradingCards) continue;
        if (f.onlyPerfectAchievements && (g.achievementsTotal <= 0 || g.achievementsUnlocked < g.achievementsTotal)) continue;
        if (f.minMetacritic > 0 && g.metacriticScore < f.minMetacritic) continue;
        if (f.minReleaseYear > 0 && (g.releaseYear == 0 || g.releaseYear < f.minReleaseYear)) continue;
        if (f.maxReleaseYear < 2100 && (g.releaseYear == 0 || g.releaseYear > f.maxReleaseYear)) continue;
        if (f.minCompletionPct > 0.0 && g.completionPercent() < f.minCompletionPct) continue;

        out.push_back(g);
    }

    auto cmp = [&f](const OwnedGame& a, const OwnedGame& b) {
        bool less = false;
        switch (f.sortBy) {
            case LibrarySortColumn::Name:        less = toLower(a.name) < toLower(b.name); break;
            case LibrarySortColumn::Playtime:    less = a.playtimeForeverMin < b.playtimeForeverMin; break;
            case LibrarySortColumn::Price:       less = a.priceEur < b.priceEur; break;
            case LibrarySortColumn::CostPerHour: less = a.costPerHour() < b.costPerHour(); break;
            case LibrarySortColumn::Completion:  less = a.completionPercent() < b.completionPercent(); break;
            case LibrarySortColumn::Metacritic:  less = a.metacriticScore < b.metacriticScore; break;
            case LibrarySortColumn::ReleaseYear: less = a.releaseYear < b.releaseYear; break;
        }
        return f.sortDescending ? !less : less;
    };

    std::stable_sort(out.begin(), out.end(), cmp);
    return out;
}

LibraryStats LibraryAnalyzer::computeStats(const std::vector<OwnedGame>& games) {
    LibraryStats s;
    s.totalGames = static_cast<int>(games.size());
    if (games.empty()) return s;

    std::vector<double> playedHoursVec;
    std::unordered_map<std::string, GenreStat> genreMap;

    int metaCount = 0;
    double metaSum = 0.0;
    int gamesWithAch = 0;
    double completionSum = 0.0;

    for (const auto& g : games) {
        double hrs = g.playtimeHours();
        s.totalHours += hrs;
        s.recent2WeeksHours += static_cast<double>(g.playtime2WeeksMin) / 60.0;

        if (g.playtimeForeverMin > 0) {
            s.playedGames++;
            playedHoursVec.push_back(hrs);
        } else {
            s.unplayedGames++;
            s.unplayedValueEur += g.priceEur;
        }

        if (g.isFree) s.freeGames++;
        else s.paidGames++;

        if (g.hasTradingCards) s.gamesWithCards++;

        s.totalValueEur += g.priceEur;

        // Playtime buckets: 0h, <2h, 2-10h, 10-50h, 50-100h, 100h+
        if (g.playtimeForeverMin == 0) s.playtimeBuckets[0]++;
        else if (hrs < 2.0) s.playtimeBuckets[1]++;
        else if (hrs < 10.0) s.playtimeBuckets[2]++;
        else if (hrs < 50.0) s.playtimeBuckets[3]++;
        else if (hrs < 100.0) s.playtimeBuckets[4]++;
        else s.playtimeBuckets[5]++;

        if (g.metacriticScore > 0) {
            metaSum += g.metacriticScore;
            metaCount++;
        }

        if (g.releaseYear > 1980 && g.releaseYear <= 2035) {
            s.gamesByReleaseYear[g.releaseYear]++;
        }

        if (g.achievementsTotal > 0) {
            s.totalAchievementsUnlocked += g.achievementsUnlocked;
            s.totalAchievementsAvailable += g.achievementsTotal;
            completionSum += g.completionPercent();
            gamesWithAch++;
            if (g.achievementsUnlocked >= g.achievementsTotal) {
                s.perfectGamesCount++;
            }
        }

        for (const auto& genre : g.genres) {
            auto& gs = genreMap[genre];
            gs.genre = genre;
            gs.gameCount++;
            gs.totalHours += hrs;
            gs.totalValueEur += g.priceEur;
        }
    }

    s.meanHoursAll = s.totalHours / static_cast<double>(s.totalGames);
    if (s.playedGames > 0) {
        s.meanHoursPlayed = s.totalHours / static_cast<double>(s.playedGames);
        std::sort(playedHoursVec.begin(), playedHoursVec.end());
        size_t n = playedHoursVec.size();
        if (n % 2 == 1) {
            s.medianHoursPlayed = playedHoursVec[n / 2];
        } else {
            s.medianHoursPlayed = 0.5 * (playedHoursVec[n / 2 - 1] + playedHoursVec[n / 2]);
        }

        // Gini coefficient of playtime among played games
        double num = 0.0;
        for (size_t i = 0; i < n; ++i) {
            num += (2.0 * static_cast<double>(i + 1) - static_cast<double>(n) - 1.0) * playedHoursVec[i];
        }
        double denom = static_cast<double>(n) * s.totalHours;
        if (denom > 0.0) {
            s.playtimeGiniIndex = std::clamp(num / denom, 0.0, 1.0);
        }
    }

    if (s.totalHours > 0.0) {
        s.avgCostPerHourEur = s.totalValueEur / s.totalHours;
    }
    if (metaCount > 0) {
        s.avgMetacritic = metaSum / static_cast<double>(metaCount);
    }
    if (gamesWithAch > 0) {
        s.avgCompletionPct = completionSum / static_cast<double>(gamesWithAch);
    }

    for (auto& [k, v] : genreMap) {
        s.genreBreakdown.push_back(std::move(v));
    }
    std::sort(s.genreBreakdown.begin(), s.genreBreakdown.end(),
              [](const GenreStat& a, const GenreStat& b) { return a.totalHours > b.totalHours; });

    return s;
}

std::vector<std::string> LibraryAnalyzer::extractAllGenres(const std::vector<OwnedGame>& games) {
    std::set<std::string> unique;
    for (const auto& g : games) {
        for (const auto& genre : g.genres) unique.insert(genre);
    }
    return {unique.begin(), unique.end()};
}

std::vector<std::string> LibraryAnalyzer::extractAllCategories(const std::vector<OwnedGame>& games) {
    std::set<std::string> unique;
    for (const auto& g : games) {
        for (const auto& cat : g.categories) unique.insert(cat);
    }
    return {unique.begin(), unique.end()};
}

bool LibraryAnalyzer::exportToCsv(const std::vector<OwnedGame>& games, const std::string& filePath) {
    std::ofstream out(filePath);
    if (!out.is_open()) return false;

    out << "AppID,Nom,Heures,PrixEUR,CoutParHeure,SuccesDebloques,SuccesTotal,CompletionPct,Metacritic,Annee,Gratuit,Cartes\n";
    out << std::fixed << std::setprecision(2);
    for (const auto& g : games) {
        out << g.appId << ","
            << csvEscape(g.name) << ","
            << g.playtimeHours() << ","
            << g.priceEur << ","
            << g.costPerHour() << ","
            << g.achievementsUnlocked << ","
            << g.achievementsTotal << ","
            << g.completionPercent() << ","
            << g.metacriticScore << ","
            << g.releaseYear << ","
            << (g.isFree ? "Oui" : "Non") << ","
            << (g.hasTradingCards ? "Oui" : "Non") << "\n";
    }
    return true;
}

bool LibraryAnalyzer::exportToJson(const std::vector<OwnedGame>& games, const LibraryStats& stats, const std::string& filePath) {
    std::ofstream out(filePath);
    if (!out.is_open()) return false;

    json j;
    j["summary"] = {
        {"totalGames", stats.totalGames},
        {"playedGames", stats.playedGames},
        {"unplayedGames", stats.unplayedGames},
        {"totalHours", stats.totalHours},
        {"meanHoursPlayed", stats.meanHoursPlayed},
        {"medianHoursPlayed", stats.medianHoursPlayed},
        {"playtimeGiniIndex", stats.playtimeGiniIndex},
        {"totalValueEur", stats.totalValueEur},
        {"unplayedValueEur", stats.unplayedValueEur},
        {"avgCostPerHourEur", stats.avgCostPerHourEur},
        {"avgCompletionPct", stats.avgCompletionPct},
        {"perfectGamesCount", stats.perfectGamesCount}
    };

    json arr = json::array();
    for (const auto& g : games) {
        arr.push_back({
            {"appId", g.appId},
            {"name", g.name},
            {"hours", g.playtimeHours()},
            {"priceEur", g.priceEur},
            {"metacritic", g.metacriticScore},
            {"releaseYear", g.releaseYear},
            {"genres", g.genres},
            {"achievementsUnlocked", g.achievementsUnlocked},
            {"achievementsTotal", g.achievementsTotal}
        });
    }
    j["games"] = std::move(arr);
    out << j.dump(2);
    return true;
}

} // namespace steamvault
