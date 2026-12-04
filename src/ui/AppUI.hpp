#pragma once

#include "core/Config.hpp"
#include "core/Database.hpp"
#include "core/HttpClient.hpp"
#include "farmer/CardFarmer.hpp"
#include "giveaways/GiveawayAggregator.hpp"
#include "stats/LibraryAnalyzer.hpp"
#include "steam/FreePackageClaimer.hpp"
#include "steam/SteamApi.hpp"
#include "steam/SteamAuth.hpp"
#include "steam/WishlistScanner.hpp"
#include "ui/TextureCache.hpp"

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace steamvault::ui {

enum class NavTab {
    Dashboard = 0,
    FreePackages = 1,
    Giveaways = 2,
    WishlistDeals = 3,
    Stats = 4,
    CardFarmer = 5,
    Settings = 6
};

struct AppState {
    AppConfig config;
    HttpClient http;
    Database db;
    std::unique_ptr<SteamAuth> steamAuth;
    std::unique_ptr<SteamApi> steamApi;
    std::unique_ptr<FreePackageClaimer> claimer;
    std::unique_ptr<GiveawayAggregator> giveaways;
    std::unique_ptr<WishlistScanner> wishlist;
    std::unique_ptr<CardFarmer> farmer;
    std::unique_ptr<TextureCache> textures;

    mutable std::mutex dataMutex;
    UserProfile profile;
    std::vector<OwnedGame> ownedGames;
    LibraryStats globalStats;
    std::vector<FreePackage> freePackages;
    std::vector<GiveawayItem> giveawayItems;
    std::vector<WishlistDealItem> wishlistDeals;
    std::vector<SteamKeyEntry> keyHistory;
    std::vector<CardDropItem> cardDrops;

    std::atomic<bool> busySyncingLibrary{false};
    std::atomic<bool> busyRefreshingGiveaways{false};
    std::atomic<bool> busyRefreshingWishlist{false};
    std::atomic<bool> busyDiscoveringPackages{false};
    std::atomic<bool> busyScanningBadges{false};
    std::atomic<bool> busyRedeemingKeys{false};
    std::atomic<int> enrichProgressCurrent{0};
    std::atomic<int> enrichProgressTotal{0};

    // Auto-Pilot status
    std::atomic<bool> autoPilotRunning{false};
    std::atomic<int> autoPilotNextCycleSec{0};

    bool showLoginModal = false;
    bool showBacklogRouletteModal = false;

    void reloadFromDatabase();
};

class AppUI {
public:
    AppUI();
    ~AppUI();

    bool init();
    void render();

    // Auth actions
    void openLoginModal();
    void logoutSteam();
    void triggerRefreshSession();

    // Auto-Pilot background daemon
    void startAutoPilot();
    void stopAutoPilot();

    // Async background actions
    void triggerSyncLibrary(bool enrichDetails = false);
    void triggerRefreshGiveaways();
    void triggerRefreshWishlist();
    void triggerDiscoverFreePackages(int pages = 0);
    void triggerScanBadges();
    void triggerRedeemKeys(const std::string& rawText, const std::string& sourceLabel = "Manuel");
    void openUrlInBrowser(const std::string& url);

private:
    void renderSidebar();
    void renderStatusBar();
    void renderLoginModal();
    void renderBacklogRouletteModal();
    void launchAsync(std::function<void()> task);

    AppState state_;
    NavTab activeTab_ = NavTab::Dashboard;

    std::atomic<bool> stopAutoPilot_{false};
    std::thread autoPilotThread_;

    std::mutex threadsMutex_;
    std::vector<std::thread> bgThreads_;
};

// Shared QR & Steam login panel helper
void renderSteamLoginPanel(AppState& state, AppUI& app, bool inModal);

// Individual view render functions
void renderDashboardView(AppState& state, AppUI& app, NavTab& activeTab);
void renderFreePackagesView(AppState& state, AppUI& app);
void renderGiveawaysView(AppState& state, AppUI& app);
void renderWishlistDealsView(AppState& state, AppUI& app);
void renderStatsView(AppState& state, AppUI& app);
void renderCardFarmerView(AppState& state, AppUI& app);
void renderSettingsView(AppState& state, AppUI& app);

} // namespace steamvault::ui
