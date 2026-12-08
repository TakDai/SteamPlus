#include "core/Database.hpp"
#include "core/HttpClient.hpp"
#include "farmer/CardFarmer.hpp"
#include "giveaways/GiveawayAggregator.hpp"
#include "stats/LibraryAnalyzer.hpp"
#include "steam/AchievementManager.hpp"
#include "steam/FreePackageClaimer.hpp"
#include "steam/KeyParser.hpp"
#include "steam/KeyRedeemer.hpp"
#include "steam/LibraryOrganizer.hpp"
#include "steam/SteamApi.hpp"
#include "steam/SteamAuth.hpp"
#include "steam/WishlistScanner.hpp"

#include <cassert>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>
#include <set>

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
    assert(games.size() == 24);
    assert(db.updateOwnedGameFlags(620, false, true));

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

void testLibraryOrganizer() {
    namespace fs = std::filesystem;

    auto makeGame = [](uint32_t id, const std::string& name, bool demoFlag = false, bool hiddenFlag = false) {
        OwnedGame g;
        g.appId = id;
        g.name = name;
        g.isDemo = demoFlag;
        g.isHidden = hiddenFlag;
        return g;
    };

    // 1. Demo detection accuracy (zero false positives on Demon/Democracy/Demolition)
    assert(LibraryOrganizer::detectIsDemo(makeGame(1, "Resident Evil 4 Chainsaw Demo")));
    assert(LibraryOrganizer::detectIsDemo(makeGame(2, "Half-Life 2: Demo")));
    assert(LibraryOrganizer::detectIsDemo(makeGame(3, "Stellar Blade\xE2\x84\xA2 Demo")));
    assert(LibraryOrganizer::detectIsDemo(makeGame(4, "Jeu Inde - D\xC3\xA9mo")));
    assert(LibraryOrganizer::detectIsDemo(makeGame(5, "Deadlock Playtest"), true));
    assert(!LibraryOrganizer::detectIsDemo(makeGame(5, "Deadlock Playtest"), false));
    assert(!LibraryOrganizer::detectIsDemo(makeGame(10, "Demon's Souls")));
    assert(!LibraryOrganizer::detectIsDemo(makeGame(11, "Democracy 4")));
    assert(!LibraryOrganizer::detectIsDemo(makeGame(12, "Demolition Inc.")));
    assert(!LibraryOrganizer::detectIsDemo(makeGame(13, "Book of Demons")));
    assert(!LibraryOrganizer::detectIsDemo(makeGame(14, "DOOM Eternal")));

    // 2. Alphabetical buckets (ASCII + UTF-8 French accents + digits + leading article)
    assert(LibraryOrganizer::computeAlphabetBucket("7 Days to Die") == "0-9");
    assert(LibraryOrganizer::computeAlphabetBucket("Apex Legends") == "A");
    assert(LibraryOrganizer::computeAlphabetBucket("\xC3\x89""clipse Spatiale") == "E");
    assert(LibraryOrganizer::computeAlphabetBucket("\xC3\x80 la croisee") == "A");
    assert(LibraryOrganizer::computeAlphabetBucket("\xC5\x92uvre") == "O");
    assert(LibraryOrganizer::computeAlphabetBucket("The Witcher 3", false) == "T");
    assert(LibraryOrganizer::computeAlphabetBucket("The Witcher 3", true) == "W");

    // 3. Build sort plan across all 3 DemoSortMode options
    std::vector<OwnedGame> sample = {
        makeGame(251570, "7 Days to Die"),
        makeGame(1172470, "Apex Legends"),
        makeGame(2379780, "Balatro"),
        makeGame(2231770, "Resident Evil 4 Chainsaw Demo"),
        makeGame(3489700, "Stellar Blade Demo"),
        makeGame(999999, "Secret Manual Hidden Game", false, true)
    };

    AppConfig cfg;
    cfg.sortEnableAZ = true;
    cfg.demoSortMode = DemoSortMode::SeparateCategory;
    auto planCat = LibraryOrganizer::buildSortPlan(sample, cfg);
    assert(planCat.totalGames == 6);
    assert(planCat.demoCount == 2);
    assert(planCat.categorizedAZCount == 3);
    assert(planCat.hiddenCount == 1); // Only the manual hidden game
    assert(planCat.collections.size() == 4); // "0-9", "A", "B", "Demos"
    assert(planCat.collections.back().name == "Demos");
    assert(planCat.collections.back().appIds.size() == 2);

    cfg.demoSortMode = DemoSortMode::HideGames;
    auto planHide = LibraryOrganizer::buildSortPlan(sample, cfg);
    assert(planHide.collections.size() == 3); // "0-9", "A", "B" (no Demos category)
    assert(planHide.hiddenCount == 3);        // 2 demos + 1 manual hidden

    cfg.demoSortMode = DemoSortMode::CategoryAndHide;
    auto planBoth = LibraryOrganizer::buildSortPlan(sample, cfg);
    assert(planBoth.collections.size() == 4); // "0-9", "A", "B", "Demos"
    assert(planBoth.hiddenCount == 3);

    // 4. SteamID64 -> AccountID32 conversion
    assert(LibraryOrganizer::steamId64ToAccountId("76561197960287930") == 22202U);

    // 5. End-to-end cloud-storage-namespace-1.json read/write, preservation, unhide & backup restore
    fs::path tmpSteam = fs::temp_directory_path() / "steamplus_cloud_test";
    fs::remove_all(tmpSteam);
    fs::path udDir = tmpSteam / "userdata" / "22202";
    fs::path cloudDir = udDir / "config" / "cloudstorage";
    fs::create_directories(cloudDir);

    // Seed pre-existing Steam catalog with user's manual collection, dynamic collection, and manually hidden game (App 400)
    const std::string initialCatalog = R"([
  ["GameReleased",{"key":"GameReleased","timestamp":100,"value":"{\"apps\":[]}","version":"42"}],
  ["user-collections.uc-user-fav",{"key":"user-collections.uc-user-fav","timestamp":101,"value":"{\"id\":\"uc-user-fav\",\"name\":\"Mes Favoris\",\"added\":[620],\"removed\":[]}","version":"43"}],
  ["user-collections.dyn-vr",{"key":"user-collections.dyn-vr","timestamp":102,"value":"{\"id\":\"dyn-vr\",\"name\":\"VR\",\"added\":[],\"removed\":[],\"filterSpec\":{\"nFormatVersion\":1}}","version":"44"}],
  ["user-collections.hidden",{"key":"user-collections.hidden","timestamp":103,"value":"{\"id\":\"hidden\",\"added\":[400],\"removed\":[]}","version":"45"}]
])";
    {
        std::ofstream out(cloudDir / "cloud-storage-namespace-1.json", std::ios::binary);
        out << initialCatalog;
    }

    // Apply HideGames plan (hides 2231770, 3489700, 999999 while keeping user's 400)
    auto resHide = LibraryOrganizer::applyPlanToSteam(planHide, tmpSteam.string(), udDir.string(), false);
    assert(resHide.success);
    assert(resHide.collectionsWritten == 3);

    auto hiddenAfterHide = LibraryOrganizer::readSteamHiddenApps(udDir.string());
    assert(hiddenAfterHide.count(400) == 1);     // User's manual hidden game preserved!
    assert(hiddenAfterHide.count(2231770) == 1); // Demo hidden!
    assert(hiddenAfterHide.count(3489700) == 1); // Demo hidden!
    assert(hiddenAfterHide.count(999999) == 1);

    // Switch back to SeparateCategory: demos 2231770 & 3489700 must be UNHIDDEN automatically, while 400 stays hidden!
    auto resCat = LibraryOrganizer::applyPlanToSteam(planCat, tmpSteam.string(), udDir.string(), false);
    assert(resCat.success);
    assert(resCat.collectionsWritten == 4);

    auto hiddenAfterCat = LibraryOrganizer::readSteamHiddenApps(udDir.string());
    assert(hiddenAfterCat.count(400) == 1);      // User's original hidden game STILL hidden!
    assert(hiddenAfterCat.count(2231770) == 0);  // Demo automatically unhidden!
    assert(hiddenAfterCat.count(3489700) == 0);  // Demo automatically unhidden!
    assert(hiddenAfterCat.count(999999) == 1);   // Manual SteamPlus hidden game still hidden!

    // Verify user's custom & dynamic collections and modified.json / namespaces.json
    {
        std::ifstream in(cloudDir / "cloud-storage-namespace-1.json");
        std::string savedRaw((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        assert(savedRaw.find("uc-user-fav") != std::string::npos);
        assert(savedRaw.find("dyn-vr") != std::string::npos);
        assert(savedRaw.find("GameReleased") != std::string::npos);
        assert(savedRaw.find("uc-steamplus-demos") != std::string::npos);
    }
    assert(fs::is_regular_file(cloudDir / "cloud-storage-namespaces.json"));
    assert(fs::is_regular_file(cloudDir / "cloud-storage-namespace-1.modified.json"));

    // Remove all SteamPlus categories
    auto resRemove = LibraryOrganizer::removeAllSteamPlusCategories(tmpSteam.string(), udDir.string(), false);
    assert(resRemove.success);
    auto hiddenAfterRemove = LibraryOrganizer::readSteamHiddenApps(udDir.string());
    assert(hiddenAfterRemove.count(400) == 1);
    assert(hiddenAfterRemove.count(999999) == 0);

    // Restore backup
    auto resRestore = LibraryOrganizer::restoreLatestBackup(tmpSteam.string(), udDir.string(), false);
    assert(resRestore.success);

    // 6. Strict Zero-Duplicate Category Verification (pre-existing same-name static + dynamic + French accents + Favorites)
    fs::path tmpDedup = fs::temp_directory_path() / "steamplus_dedup_test";
    fs::remove_all(tmpDedup);
    fs::path udDedup = tmpDedup / "userdata" / "22202";
    fs::path cloudDedup = udDedup / "config" / "cloudstorage";
    fs::create_directories(cloudDedup);

    // Seed catalog containing:
    // - Built-in user-collections.favorite with Apex Legends (1172470) -> MUST stay untouched!
    // - Pre-existing native "A" collection (uc-native-a) AND a second duplicate "a" collection (uc-dup-a)
    // - Pre-existing French "Démos" static collection (uc-native-demos) AND a dynamic "Demo" collection (dyn-demo)
    // - Two duplicate non-target "FPS" / "fps" collections (uc-fps-1 with 620, uc-fps-2 with 730)
    // - An old overlapping category "Ancien Tri" containing ONLY Apex Legends (1172470) -> becomes empty & auto-deleted!
    const std::string messyCatalog = R"([
  ["user-collections.favorite",{"key":"user-collections.favorite","timestamp":100,"value":"{\"id\":\"favorite\",\"added\":[1172470],\"removed\":[]}","version":"10"}],
  ["user-collections.uc-native-a",{"key":"user-collections.uc-native-a","timestamp":101,"value":"{\"id\":\"uc-native-a\",\"name\":\"A\",\"added\":[500],\"removed\":[]}","version":"11"}],
  ["user-collections.uc-dup-a",{"key":"user-collections.uc-dup-a","timestamp":102,"value":"{\"id\":\"uc-dup-a\",\"name\":\" a \",\"added\":[1172470],\"removed\":[]}","version":"12"}],
  ["user-collections.uc-native-demos",{"key":"user-collections.uc-native-demos","timestamp":103,"value":"{\"id\":\"uc-native-demos\",\"name\":\"D\u00e9mos\",\"added\":[2231770],\"removed\":[]}","version":"13"}],
  ["user-collections.dyn-demo",{"key":"user-collections.dyn-demo","timestamp":104,"value":"{\"id\":\"dyn-demo\",\"name\":\"Demo\",\"added\":[],\"removed\":[],\"filterSpec\":{\"nFormatVersion\":1}}","version":"14"}],
  ["user-collections.uc-fps-1",{"key":"user-collections.uc-fps-1","timestamp":105,"value":"{\"id\":\"uc-fps-1\",\"name\":\"FPS\",\"added\":[620],\"removed\":[]}","version":"15"}],
  ["user-collections.uc-fps-2",{"key":"user-collections.uc-fps-2","timestamp":106,"value":"{\"id\":\"uc-fps-2\",\"name\":\"fps\",\"added\":[730],\"removed\":[]}","version":"16"}],
  ["user-collections.uc-old-overlap",{"key":"user-collections.uc-old-overlap","timestamp":107,"value":"{\"id\":\"uc-old-overlap\",\"name\":\"Ancien Tri\",\"added\":[1172470],\"removed\":[]}","version":"17"}]
])";
    {
        std::ofstream out(cloudDedup / "cloud-storage-namespace-1.json", std::ios::binary);
        out << messyCatalog;
    }

    assert(LibraryOrganizer::normalizeCategoryName("D\xC3\xA9mos") == "demos");
    assert(LibraryOrganizer::normalizeCategoryName("Demo") == "demos");
    assert(LibraryOrganizer::normalizeCategoryName(" # ") == "0-9");

    auto resDedup = LibraryOrganizer::applyPlanToSteam(planCat, tmpDedup.string(), udDedup.string(), false);
    assert(resDedup.success);
    assert(resDedup.duplicatesRemoved >= 4); // uc-dup-a, dyn-demo, uc-fps-2, uc-old-overlap all cleaned!

    // Parse resulting catalog and assert ZERO duplicate normalized names among active collections!
    {
        std::ifstream in(cloudDedup / "cloud-storage-namespace-1.json");
        auto arr = nlohmann::json::parse(in);
        std::set<std::string> activeNormNames;
        bool favIntact = false;
        int activeCountA = 0;
        int activeCountDemos = 0;
        int activeCountFps = 0;

        for (const auto& pair : arr) {
            std::string key = pair[0].get<std::string>();
            const auto& elem = pair[1];
            if (elem.value("is_deleted", false)) continue;
            if (key == "user-collections.favorite") {
                auto v = nlohmann::json::parse(elem["value"].get<std::string>());
                favIntact = (v["added"].size() == 1 && v["added"][0].get<uint32_t>() == 1172470);
                continue;
            }
            if (key == "user-collections.hidden") continue;
            if (key.rfind("user-collections.", 0) != 0) continue;

            auto v = nlohmann::json::parse(elem["value"].get<std::string>());
            std::string nm = v.value("name", "");
            std::string norm = LibraryOrganizer::normalizeCategoryName(nm);
            // Must NOT already exist!
            assert(activeNormNames.insert(norm).second);
            if (norm == "a") {
                ++activeCountA;
                // Reused pre-existing native ID uc-native-a and placed old 500 into "removed"!
                assert(key == "user-collections.uc-native-a");
                bool old500InRemoved = false;
                for (const auto& r : v["removed"]) {
                    if (r.get<uint32_t>() == 500) old500InRemoved = true;
                }
                assert(old500InRemoved);
            }
            if (norm == "demos") ++activeCountDemos;
            if (norm == "fps") {
                ++activeCountFps;
                // Merged 620 and 730 into the single surviving FPS category!
                assert(v["added"].size() == 2);
            }
            assert(norm != "ancien tri"); // Emptied overlapping category was deleted!
        }

        assert(favIntact);
        assert(activeCountA == 1);
        assert(activeCountDemos == 1);
        assert(activeCountFps == 1);
    }

    // Also verify switching from SeparateCategory to HideGames deletes the adopted Demos category (uc-native-demos)!
    auto resSwitchHide = LibraryOrganizer::applyPlanToSteam(planHide, tmpDedup.string(), udDedup.string(), false);
    assert(resSwitchHide.success);
    {
        std::ifstream in(cloudDedup / "cloud-storage-namespace-1.json");
        auto arr = nlohmann::json::parse(in);
        for (const auto& pair : arr) {
            const auto& elem = pair[1];
            if (elem.value("is_deleted", false)) continue;
            std::string key = pair[0].get<std::string>();
            if (key == "user-collections.favorite" || key == "user-collections.hidden") continue;
            if (key.rfind("user-collections.", 0) != 0) continue;
            auto v = nlohmann::json::parse(elem["value"].get<std::string>());
            assert(LibraryOrganizer::normalizeCategoryName(v.value("name", "")) != "demos");
        }
    }

    fs::remove_all(tmpDedup);
    fs::remove_all(tmpSteam);
    std::cout << "[PASS] LibraryOrganizer (A-Z, Demos, Zero-Duplicate Categories & CloudStorage Sync)\n";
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
    testLibraryOrganizer();
    std::cout << "\nTous les tests SteamVault ont reussi !\n";
    return 0;
}
