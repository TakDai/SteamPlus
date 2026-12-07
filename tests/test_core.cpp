#include "core/Database.hpp"
#include "core/HttpClient.hpp"
#include "farmer/CardFarmer.hpp"
#include "giveaways/GiveawayAggregator.hpp"
#include "stats/LibraryAnalyzer.hpp"
#include "steam/AchievementManager.hpp"
#include "steam/FreePackageClaimer.hpp"
#include "steam/KeyParser.hpp"
#include "steam/KeyRedeemer.hpp"
#include "steam/SteamApi.hpp"
#include "steam/SteamAuth.hpp"
#include "steam/WishlistScanner.hpp"

#include <cassert>
#include <cmath>
#include <filesystem>
#include <iostream>

using namespace steamvault;

namespace {

void testKeyParser() {
    std::string messy = R"(
        Salut! Voici ta cle dev beta: ab12c-34de5-fg67h et un doublon AB12C-34DE5-FG67H.
        Autre cle: ZZZ99-YYY88-XXX77-WWW66-VVV55 et un faux code 1234-5678-9012.
    )";
    auto keys = KeyParser::extractKeys(messy);
    assert(keys.size() == 2);
    assert(keys[0] == "AB12C-34DE5-FG67H");
    assert(keys[1] == "ZZZ99-YYY88-XXX77-WWW66-VVV55");
    assert(KeyParser::isValidKeyFormat("AAAAA-BBBBB-CCCCC"));
    assert(!KeyParser::isValidKeyFormat("INVALID-KEY"));
    std::cout << "[PASS] KeyParser\n";
}

void testDatabaseAndDemoData() {
    auto tmpDb = (std::filesystem::temp_directory_path() / "steamvault_test.db").string();
    std::filesystem::remove(tmpDb);

    Database db;
    assert(db.open(tmpDb));
    db.populateDemoData();

    auto games = db.getOwnedGames();
    assert(games.size() == 20);

    auto pkgs = db.getFreePackages();
    assert(pkgs.size() == 10);

    auto gws = db.getGiveaways();
    assert(gws.size() == 4);

    auto cards = db.getCardDrops();
    assert(cards.size() == 6);

    assert(db.updateCardBlacklist(814380, true));
    auto updatedCards = db.getCardDrops();
    bool foundBlacklisted = false;
    for (const auto& c : updatedCards) {
        if (c.appId == 814380 && c.blacklisted) foundBlacklisted = true;
    }
    assert(foundBlacklisted);

    db.close();
    std::filesystem::remove(tmpDb);
    std::cout << "[PASS] Database & DemoData\n";
}

void testLibraryAnalyzer() {
    auto tmpDir = std::filesystem::temp_directory_path();
    auto tmpDb = (tmpDir / "steamvault_stats_test.db").string();
    auto tmpCsv = (tmpDir / "steamvault_test_export.csv").string();
    auto tmpJson = (tmpDir / "steamvault_test_export.json").string();
    std::filesystem::remove(tmpDb);
    Database db;
    assert(db.open(tmpDb));
    db.populateDemoData();
    auto games = db.getOwnedGames();

    auto stats = LibraryAnalyzer::computeStats(games);
    assert(stats.totalGames == 20);
    assert(stats.unplayedGames == 4);
    assert(stats.playedGames == 16);
    assert(stats.totalHours > 1000.0);
    assert(stats.perfectGamesCount == 3); // CS2, Elden Ring, Hades
    assert(stats.playtimeGiniIndex > 0.0 && stats.playtimeGiniIndex < 1.0);

    LibraryFilter f;
    f.genreFilter = "RPG";
    f.onlyPaid = true;
    f.minMetacritic = 90;
    auto filtered = LibraryAnalyzer::applyFilter(games, f);
    assert(!filtered.empty());
    for (const auto& g : filtered) {
        assert(!g.isFree);
        assert(g.metacriticScore >= 90);
    }

    assert(LibraryAnalyzer::exportToCsv(filtered, tmpCsv));
    assert(LibraryAnalyzer::exportToJson(filtered, stats, tmpJson));
    std::filesystem::remove(tmpCsv);
    std::filesystem::remove(tmpJson);
    db.close();
    std::filesystem::remove(tmpDb);
    std::cout << "[PASS] LibraryAnalyzer\n";
}

void testGiveawayParsers() {
    std::string gpJson = R"([
        {
            "id": 9001,
            "title": "Cyber Arena Closed Beta Key Giveaway",
            "worth": "$19.99",
            "description": "Grab your Steam dev beta key now!",
            "open_giveaway_url": "https://store.steampowered.com/app/123456/",
            "platforms": "PC, Steam",
            "type": "Early Access",
            "end_date": "2026-12-31"
        }
    ])";
    auto gpItems = GiveawayAggregator::parseGamerPowerJson(gpJson);
    assert(gpItems.size() == 1);
    assert(gpItems[0].id == "gp_9001");
    assert(gpItems[0].category == GiveawayCategory::DevKeyBeta);
    assert(gpItems[0].steamAppId == 123456);

    std::string redditJson = R"({
        "data": {
            "children": [
                {
                    "data": {
                        "id": "abc123",
                        "title": "[Steam] (Game) Space Explorer - 100% Off Free to Keep",
                        "selftext": "Grab it on https://store.steampowered.com/app/654321/",
                        "url": "https://store.steampowered.com/app/654321/",
                        "permalink": "/r/FreeGameFindings/comments/abc123/test/",
                        "link_flair_text": "Active",
                        "stickied": false,
                        "created_utc": 1700000000
                    }
                },
                {
                    "data": {
                        "id": "expired1",
                        "title": "[Steam] Expired Game",
                        "link_flair_text": "Expired",
                        "stickied": false
                    }
                }
            ]
        }
    })";
    auto rdItems = GiveawayAggregator::parseRedditJson(redditJson, "FreeGameFindings");
    assert(rdItems.size() == 1);
    assert(rdItems[0].category == GiveawayCategory::FreeToKeep);
    assert(rdItems[0].steamAppId == 654321);
    std::cout << "[PASS] GiveawayAggregator Parsers\n";
}

void testBadgesParserAndCardFarmer() {
    std::string sampleHtml = R"(
        <div class="badge_row is_link">
            <a href="https://steamcommunity.com/profiles/123/gamecards/367520/"></a>
            <div class="badge_title">Hollow Knight</div>
            <span class="progress_info_bold">3 card drops remaining</span>
            <div class="badge_title_stats_playtime">1.2 hrs on record</div>
        </div>
        <div class="badge_row is_link">
            <a href="https://steamcommunity.com/profiles/123/gamecards/620/"></a>
            <div class="badge_title">Portal 2</div>
            <span class="progress_info_bold">2 card drops remaining</span>
            <div class="badge_title_stats_playtime">5.4 hrs on record</div>
        </div>
        <div class="badge_row is_link">
            <a href="https://steamcommunity.com/profiles/123/gamecards/730/"></a>
            <div class="badge_title">CS2</div>
            <span class="progress_info_bold">No card drops remaining</span>
        </div>
    )";

    auto drops = SteamApi::parseBadgesHtml(sampleHtml, 0.08);
    assert(drops.size() == 2);
    assert(drops[0].appId == 367520);
    assert(drops[0].cardsRemaining == 3);
    assert(std::abs(drops[0].playtimeHours - 1.2) < 0.01);
    assert(drops[1].appId == 620);
    assert(drops[1].cardsRemaining == 2);

    // SmartHybrid prefers solo >2h game first (Portal 2)
    auto sel1 = CardFarmer::selectAppsToIdle(drops, FarmStrategy::SmartHybrid, 32);
    assert(sel1.size() == 1 && sel1[0] == 620);

    // If only <2h games remain, SmartHybrid idles them in parallel
    drops[1].playtimeHours = 0.5;
    auto sel2 = CardFarmer::selectAppsToIdle(drops, FarmStrategy::SmartHybrid, 32);
    assert(sel2.size() == 2);

    // Blacklisted game is excluded
    drops[0].blacklisted = true;
    auto sel3 = CardFarmer::selectAppsToIdle(drops, FarmStrategy::FastMultiIdle, 32);
    assert(sel3.size() == 1 && sel3[0] == 620);

    std::cout << "[PASS] Badges Parser & CardFarmer Strategy\n";
}

void testFreePackageImporter() {
    auto tmpDb = (std::filesystem::temp_directory_path() / "steamvault_pkg_test.db").string();
    std::filesystem::remove(tmpDb);
    Database db;
    assert(db.open(tmpDb));
    HttpClient http;
    SteamApi api(http);
    FreePackageClaimer claimer(http, api, db);

    auto importedJson = claimer.importPackageList(R"([
        {"subid": 11111, "appid": 730, "name": "Test Free Game A"},
        {"subid": 22222, "appid": 999, "name": "Test Free Game B"}
    ])");
    assert(importedJson.size() == 2);

    auto importedText = claimer.importPackageList("sub/33333, 44444\n55555");
    assert(importedText.size() == 3);

    OwnedGame owned;
    owned.appId = 730;
    owned.name = "CS2";
    int marked = claimer.markAlreadyOwned({owned});
    assert(marked == 1);

    db.close();
    std::filesystem::remove(tmpDb);
    std::cout << "[PASS] FreePackageClaimer Import & Ownership Filter\n";
}

void testSteamAuthHelpers() {
    // JWT payload: {"sub":"76561198012345678","iss":"steam"}
    // base64url("{\"sub\":\"76561198012345678\",\"iss\":\"steam\"}") = eyJzdWIiOiI3NjU2MTE5ODAxMjM0NTY3OCIsImlzcyI6InN0ZWFtIn0
    std::string fakeJwt = "eyJhbGciOiJFZERTQSJ9.eyJzdWIiOiI3NjU2MTE5ODAxMjM0NTY3OCIsImlzcyI6InN0ZWFtIn0.sig";
    assert(SteamAuth::extractSteamIdFromJwt(fakeJwt) == "76561198012345678");

    std::vector<std::string> cookies = {
        "sessionid=abcdef123456; Path=/; Secure",
        "steamLoginSecure=76561198012345678%7C%7Ctok123; Path=/; HttpOnly"
    };
    assert(SteamAuth::extractCookieValue(cookies, "steamLoginSecure") == "76561198012345678%7C%7Ctok123");
    assert(SteamAuth::extractCookieValue(cookies, "sessionid") == "abcdef123456");

    std::string sid = SteamAuth::generateRandomSessionId();
    assert(sid.size() == 24);
    std::cout << "[PASS] SteamAuth Helpers\n";
}

void testWishlistDealsParser() {
    std::string csJson = R"([
        {
            "title": "Half-Life 2",
            "salePrice": "0.97",
            "normalPrice": "9.75",
            "savings": "90.051282",
            "metacriticScore": "96",
            "steamRatingPercent": "97",
            "steamAppID": "220",
            "dealRating": "10.0"
        },
        {
            "title": "Free Promo Game",
            "salePrice": "0.00",
            "normalPrice": "19.99",
            "savings": "100.000000",
            "metacriticScore": "80",
            "steamRatingPercent": "89",
            "steamAppID": "999888",
            "dealRating": "10.0"
        }
    ])";

    auto deals = WishlistScanner::parseCheapSharkDealsJson(csJson);
    assert(deals.size() == 2);
    assert(deals[0].appId == 220);
    assert(deals[0].savingsPercent == 90);
    assert(deals[0].isHistoricalLow);
    assert(!deals[0].isFree100Off);

    assert(deals[1].appId == 999888);
    assert(deals[1].isFree100Off);

    auto tmpDb = (std::filesystem::temp_directory_path() / "steamvault_wl_test.db").string();
    std::filesystem::remove(tmpDb);
    Database db;
    assert(db.open(tmpDb));
    assert(db.upsertWishlistDeals(deals));
    auto stored = db.getWishlistDeals();
    assert(stored.size() == 2);
    assert(stored[0].appId == 999888); // Free 100% off sorted first!
    db.close();
    std::filesystem::remove(tmpDb);
    std::cout << "[PASS] WishlistScanner & Deals Radar\n";
}

void testKeyRedeemerAndAchievements() {
    assert(KeyRedeemer::maskKey("ABCDE-12345-FGHIJ") == "ABCDE-*****-FGHIJ");

    // VAC safety guard checks
    assert(AchievementManager::isKnownVacProtectedGame(730));  // CS2
    assert(AchievementManager::isKnownVacProtectedGame(570));  // Dota 2
    assert(AchievementManager::isKnownVacProtectedGame(440));  // TF2
    assert(!AchievementManager::isKnownVacProtectedGame(620)); // Portal 2
    assert(!AchievementManager::isKnownVacProtectedGame(367520)); // Hollow Knight

    auto demoAchs = AchievementManager::buildDemoAchievements(367520);
    assert(demoAchs.size() == 6);
    assert(demoAchs[0].achieved);
    assert(!demoAchs[2].achieved);

    std::cout << "[PASS] KeyRedeemer & AchievementManager\n";
}

} // namespace

int main() {
    testKeyParser();
    testDatabaseAndDemoData();
    testLibraryAnalyzer();
    testGiveawayParsers();
    testBadgesParserAndCardFarmer();
    testFreePackageImporter();
    testSteamAuthHelpers();
    testWishlistDealsParser();
    testKeyRedeemerAndAchievements();
    std::cout << "\nTous les tests SteamVault ont reussi !\n";
    return 0;
}
