#pragma once

#include "core/Types.hpp"
#include <map>
#include <string>
#include <vector>

namespace steamvault {

enum class LibrarySortColumn {
    Name = 0,
    Playtime = 1,
    Price = 2,
    CostPerHour = 3,
    Completion = 4,
    Metacritic = 5,
    ReleaseYear = 6
};

struct LibraryFilter {
    std::string searchText;
    std::string genreFilter;        // Empty = all genres
    std::string categoryFilter;     // Empty = all categories
    double minHours = 0.0;
    double maxHours = 100000.0;
    bool onlyUnplayed = false;
    bool onlyPlayed = false;
    bool onlyFree = false;
    bool onlyPaid = false;
    bool onlyWithTradingCards = false;
    bool onlyPerfectAchievements = false;
    int minMetacritic = 0;
    int minReleaseYear = 0;
    int maxReleaseYear = 2100;
    double minCompletionPct = 0.0;
    std::string alphabetBucket;     // "" = All, "0-9", "A".."Z", "DEMOS"
    bool hideDemos = false;
    bool onlyDemos = false;
    bool hideHiddenGames = false;
    LibrarySortColumn sortBy = LibrarySortColumn::Playtime;
    bool sortDescending = true;
};

struct GenreStat {
    std::string genre;
    int gameCount = 0;
    double totalHours = 0.0;
    double totalValueEur = 0.0;
};

struct LibraryStats {
    int totalGames = 0;
    int playedGames = 0;
    int unplayedGames = 0;
    int freeGames = 0;
    int paidGames = 0;
    int gamesWithCards = 0;

    double totalHours = 0.0;
    double recent2WeeksHours = 0.0;
    double meanHoursAll = 0.0;
    double meanHoursPlayed = 0.0;
    double medianHoursPlayed = 0.0;
    double playtimeGiniIndex = 0.0; // 0 = uniform, 1 = concentrated on 1 game

    double totalValueEur = 0.0;
    double unplayedValueEur = 0.0;
    double avgCostPerHourEur = 0.0;

    int totalAchievementsUnlocked = 0;
    int totalAchievementsAvailable = 0;
    double avgCompletionPct = 0.0;
    int perfectGamesCount = 0;
    double avgMetacritic = 0.0;

    // Chart distributions
    std::vector<GenreStat> genreBreakdown;
    std::map<int, int> gamesByReleaseYear;
    int playtimeBuckets[6] = {0, 0, 0, 0, 0, 0}; // 0h, <2h, 2-10h, 10-50h, 50-100h, 100h+
};

class LibraryAnalyzer {
public:
    static std::vector<OwnedGame> applyFilter(const std::vector<OwnedGame>& games, const LibraryFilter& filter);
    static LibraryStats computeStats(const std::vector<OwnedGame>& games);
    static std::vector<std::string> extractAllGenres(const std::vector<OwnedGame>& games);
    static std::vector<std::string> extractAllCategories(const std::vector<OwnedGame>& games);

    static bool exportToCsv(const std::vector<OwnedGame>& games, const std::string& filePath);
    static bool exportToJson(const std::vector<OwnedGame>& games, const LibraryStats& stats, const std::string& filePath);
};

} // namespace steamvault
