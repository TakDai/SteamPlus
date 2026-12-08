#include "ui/AppUI.hpp"
#include "core/Logger.hpp"
#include "steam/KeyParser.hpp"
#include "steam/LibraryOrganizer.hpp"
#include "ui/Theme.hpp"
#include "ui/Toast.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <imgui.h>
#include <random>
#include <unordered_set>

namespace steamvault::ui {

namespace {

bool icontains(const std::string& a, const std::string& b) {
    if (b.empty()) return true;
    std::string la = a, lb = b;
    std::transform(la.begin(), la.end(), la.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::transform(lb.begin(), lb.end(), lb.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return la.find(lb) != std::string::npos;
}

} // namespace

void AppState::reloadFromDatabase() {
    auto games = db.getOwnedGames();
    auto stats = LibraryAnalyzer::computeStats(games);
    auto pkgs = db.getFreePackages();
    auto gws = db.getGiveaways();
    auto deals = db.getWishlistDeals();
    auto keys = db.getKeyHistory();
    auto cards = db.getCardDrops();

    std::lock_guard<std::mutex> lock(dataMutex);
    ownedGames = std::move(games);
    globalStats = std::move(stats);
    freePackages = std::move(pkgs);
    giveawayItems = std::move(gws);
    wishlistDeals = std::move(deals);
    keyHistory = std::move(keys);
    cardDrops = std::move(cards);
}

AppUI::AppUI() = default;

AppUI::~AppUI() {
    stopAutoPilot();
    if (state_.steamAuth) state_.steamAuth->cancel();
    if (state_.keyRedeemer) state_.keyRedeemer->stop();
    if (state_.achievements) state_.achievements->stopMassUnlock();
    if (state_.claimer) {
        state_.claimer->stopDiscovery();
        state_.claimer->stopBatchClaim();
    }
    if (state_.farmer) state_.farmer->stop();
    if (state_.textures) state_.textures->shutdown();

    std::lock_guard<std::mutex> lock(threadsMutex_);
    for (auto& t : bgThreads_) {
        if (t.joinable()) t.join();
    }
}

bool AppUI::init() {
    state_.config.load("config.json");
    if (!state_.db.open(state_.config.databasePath)) {
        return false;
    }

    state_.steamAuth = std::make_unique<SteamAuth>(state_.http);
    state_.steamApi = std::make_unique<SteamApi>(state_.http);
    state_.claimer = std::make_unique<FreePackageClaimer>(state_.http, *state_.steamApi, state_.db);
    state_.keyRedeemer = std::make_unique<KeyRedeemer>(*state_.steamApi, state_.db);
    state_.achievements = std::make_unique<AchievementManager>(*state_.steamApi, state_.db);
    state_.giveaways = std::make_unique<GiveawayAggregator>(state_.http, state_.db);
    state_.wishlist = std::make_unique<WishlistScanner>(state_.http, state_.db);
    state_.farmer = std::make_unique<CardFarmer>(*state_.steamApi, state_.db);
    state_.textures = std::make_unique<TextureCache>(state_.http);

    state_.reloadFromDatabase();
    Logger::instance().info("App", "STEAMPLUS v0.7.0  •  SEEWORLD Pale Dark Edition.");

    if (!state_.config.refreshToken.empty()) {
        triggerRefreshSession();
    }
    if (state_.config.autoPilotEnabled) {
        startAutoPilot();
    }
    return true;
}

void AppUI::openLoginModal() {
    state_.showLoginModal = true;
}

void AppUI::logoutSteam() {
    stopAutoPilot();
    if (state_.steamAuth) state_.steamAuth->cancel();
    state_.config.clearSession();
    state_.config.save("config.json");
    {
        std::lock_guard<std::mutex> lock(state_.dataMutex);
        state_.profile = UserProfile{};
    }
    ToastManager::instance().push(ToastKind::Info, "Deconnexion", "Session Steam fermee.");
    Logger::instance().info("SteamAuth", "Deconnecte du compte Steam.");
}

void AppUI::triggerRefreshSession() {
    launchAsync([this]() {
        if (state_.steamAuth->refreshSession(state_.config)) {
            ToastManager::instance().push(ToastKind::Success, "Session Steam", "Connecte automatiquement a ton compte Steam.");
            Logger::instance().success("SteamAuth", "Session Steam rafraichie automatiquement.");
            triggerSyncLibrary(false);
        }
    });
}

void AppUI::startAutoPilot() {
    stopAutoPilot();
    stopAutoPilot_ = false;
    state_.autoPilotRunning = true;
    state_.config.autoPilotEnabled = true;
    state_.config.save("config.json");
    ToastManager::instance().push(ToastKind::Success, "Auto-Pilote 24/7", "Veille automatique activee en arriere-plan.");

    autoPilotThread_ = std::thread([this]() {
        Logger::instance().success("AutoPilot", "Mode Auto-Pilote 24/7 active (Giveaways, Promos -100% & Alertes).");

        while (!stopAutoPilot_) {
            AppConfig cfg = state_.config;
            state_.giveaways->refreshAll(cfg);
            state_.wishlist->refreshAll(cfg);

            if (cfg.autoClaimFree100Off && cfg.hasSessionCookies()) {
                auto gws = state_.db.getGiveaways();
                for (const auto& g : gws) {
                    if (stopAutoPilot_) break;
                    if (!g.claimed && g.category == GiveawayCategory::FreeToKeep && g.steamAppId > 0) {
                        auto res = state_.steamApi->claimFreeLicense(cfg, 0, g.steamAppId);
                        if (res.status == PackageStatus::Claimed || res.status == PackageStatus::AlreadyOwned) {
                            state_.db.updateGiveawayFlags(g.id, true, g.bookmarked, g.hidden);
                            if (res.status == PackageStatus::Claimed) {
                                ToastManager::instance().push(ToastKind::Success, "Jeu -100% Recupere !", g.title);
                                Logger::instance().success("AutoPilot", "Jeu -100% recupere automatiquement : " + g.title);
                                if (!cfg.discordWebhookUrl.empty()) {
                                    state_.wishlist->sendDiscordAlert(
                                        cfg.discordWebhookUrl,
                                        "Jeu Steam -100% ajoute automatiquement !",
                                        "**" + g.title + "** a ete reclame sur ton compte Steam.");
                                }
                            }
                        }
                    }
                }
            }

            state_.reloadFromDatabase();

            int waitSec = std::max(300, cfg.autoPilotIntervalMinutes * 60);
            for (int s = waitSec; s > 0 && !stopAutoPilot_; --s) {
                state_.autoPilotNextCycleSec = s;
                std::this_thread::sleep_for(std::chrono::seconds(1));
            }
        }

        state_.autoPilotRunning = false;
        state_.autoPilotNextCycleSec = 0;
        Logger::instance().info("AutoPilot", "Mode Auto-Pilote arrete.");
    });
}

void AppUI::stopAutoPilot() {
    stopAutoPilot_ = true;
    if (autoPilotThread_.joinable()) {
        autoPilotThread_.join();
    }
    state_.autoPilotRunning = false;
}

void AppUI::launchAsync(std::function<void()> task) {
    std::lock_guard<std::mutex> lock(threadsMutex_);
    bgThreads_.emplace_back(std::move(task));
}

void AppUI::openUrlInBrowser(const std::string& url) {
    if (url.empty()) return;
#ifdef _WIN32
    std::string cmd = "start \"\" \"" + url + "\"";
#elif __APPLE__
    std::string cmd = "open \"" + url + "\"";
#else
    std::string cmd = "xdg-open \"" + url + "\" >/dev/null 2>&1 &";
#endif
    int rc = std::system(cmd.c_str());
    (void)rc;
}

void AppUI::triggerSyncLibrary(bool enrichDetails) {
    if (state_.busySyncingLibrary.exchange(true)) return;
    AppConfig cfg = state_.config;

    launchAsync([this, cfg, enrichDetails]() {
        if (auto prof = state_.steamApi->fetchUserProfile(cfg)) {
            std::lock_guard<std::mutex> lock(state_.dataMutex);
            state_.profile = *prof;
        }

        auto games = state_.steamApi->fetchOwnedGames(cfg);
        std::unordered_set<uint32_t> seenIds;
        for (const auto& g : games) {
            if (g.appId > 0) seenIds.insert(g.appId);
        }

        // Merge any Claimed / AlreadyOwned Free Packages (especially Demos!)
        auto pkgs = state_.db.getFreePackages();
        for (const auto& p : pkgs) {
            if (p.appId == 0) continue;
            if (p.status != PackageStatus::Claimed && p.status != PackageStatus::AlreadyOwned) continue;
            if (!seenIds.insert(p.appId).second) continue;

            OwnedGame extra;
            extra.appId = p.appId;
            extra.name = p.name.empty() ? ("App " + std::to_string(p.appId)) : p.name;
            extra.isFree = true;
            extra.isDemo = (p.packageType == "Demo") || LibraryOrganizer::detectIsDemo(extra, true);
            games.push_back(std::move(extra));
        }

        // Merge any locally installed Steam apps/demos from libraryfolders.vdf & appmanifest_*.acf
        std::string steamPath = LibraryOrganizer::detectSteamInstallPath(cfg.customSteamPath);
        for (auto& localGame : LibraryOrganizer::scanLocalSteamApps(steamPath)) {
            if (localGame.appId > 0 && seenIds.insert(localGame.appId).second) {
                games.push_back(std::move(localGame));
            }
        }

        if (!games.empty()) {
            state_.db.upsertOwnedGames(games);
            state_.claimer->markAlreadyOwned(games);
            state_.reloadFromDatabase();
            ToastManager::instance().push(ToastKind::Success, "Bibliotheque Steam",
                                          std::to_string(games.size()) + " jeux & demos synchronises.");

            if (enrichDetails) {
                auto stored = state_.db.getOwnedGames();
                std::vector<OwnedGame> toEnrich;
                for (const auto& g : stored) {
                    if (!g.detailsFetched) toEnrich.push_back(g);
                }
                state_.enrichProgressCurrent = 0;
                state_.enrichProgressTotal = static_cast<int>(toEnrich.size());

                for (auto& g : toEnrich) {
                    state_.steamApi->enrichGameDetails(g);
                    if (g.playtimeForeverMin > 0) {
                        state_.steamApi->fetchGameAchievements(cfg, g);
                    }
                    state_.db.upsertOwnedGame(g);
                    state_.enrichProgressCurrent++;
                    if (state_.enrichProgressCurrent % 10 == 0) {
                        state_.reloadFromDatabase();
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds(350));
                }
                state_.reloadFromDatabase();
                ToastManager::instance().push(ToastKind::Success, "Enrichissement", "Metadonnees & succes mis a jour.");
            }
        }
        state_.enrichProgressTotal = 0;
        state_.busySyncingLibrary = false;

        if (cfg.sortAutoApplyAfterSync && !games.empty()) {
            triggerApplyLibrarySort();
        }
    });
}

void AppUI::triggerRefreshGiveaways() {
    if (state_.busyRefreshingGiveaways.exchange(true)) return;
    AppConfig cfg = state_.config;

    launchAsync([this, cfg]() {
        int cnt = state_.giveaways->refreshAll(cfg);
        state_.reloadFromDatabase();
        ToastManager::instance().push(ToastKind::Success, "Giveaways & Dev Keys",
                                      std::to_string(cnt) + " offres synchronisees.");
        state_.busyRefreshingGiveaways = false;
    });
}

void AppUI::triggerRefreshWishlist() {
    if (state_.busyRefreshingWishlist.exchange(true)) return;
    AppConfig cfg = state_.config;

    launchAsync([this, cfg]() {
        int cnt = state_.wishlist->refreshAll(cfg);
        state_.reloadFromDatabase();
        ToastManager::instance().push(ToastKind::Success, "Wishlist & Promos",
                                      std::to_string(cnt) + " promos mises a jour.");
        state_.busyRefreshingWishlist = false;
    });
}

void AppUI::triggerDiscoverFreePackages(int pages) {
    if (state_.busyDiscoveringPackages.exchange(true)) return;

    launchAsync([this, pages]() {
        state_.claimer->discoverFromSteamStore(pages);
        auto owned = state_.db.getOwnedGames();
        if (!owned.empty()) {
            state_.claimer->markAlreadyOwned(owned);
        }
        state_.reloadFromDatabase();
        state_.busyDiscoveringPackages = false;
    });
}

void AppUI::triggerScanBadges() {
    if (state_.busyScanningBadges.exchange(true)) return;
    AppConfig cfg = state_.config;

    launchAsync([this, cfg]() {
        auto drops = state_.farmer->scanBadges(cfg);
        state_.reloadFromDatabase();
        ToastManager::instance().push(ToastKind::Info, "Badges Steam",
                                      std::to_string(drops.size()) + " jeux avec cartes restantes.");
        state_.busyScanningBadges = false;
    });
}

void AppUI::triggerRedeemKeys(const std::string& rawText, const std::string& sourceLabel) {
    int queued = state_.keyRedeemer->startRedeemText(rawText, sourceLabel, state_.config, [this]() {
        state_.reloadFromDatabase();
    });
    if (queued > 0) {
        ToastManager::instance().push(ToastKind::Info, "Activateur de Cles",
                                      std::to_string(queued) + " cle(s) en file (pause & reessai auto si cooldown Steam).");
    } else {
        ToastManager::instance().push(ToastKind::Warning, "Aucune cle detectee",
                                      "Format attendu : XXXXX-XXXXX-XXXXX");
    }
}

void AppUI::triggerLoadGameAchievements(uint32_t appId) {
    if (state_.busyLoadingAchievements.exchange(true)) return;
    AppConfig cfg = state_.config;

    launchAsync([this, cfg, appId]() {
        auto items = state_.steamApi->fetchDetailedAchievements(cfg, appId);
        if (items.empty()) {
            items = AchievementManager::buildDemoAchievements(appId);
        }
        {
            std::lock_guard<std::mutex> lock(state_.dataMutex);
            state_.inspectedAchievements = std::move(items);
        }
        state_.busyLoadingAchievements = false;
    });
}

void AppUI::triggerUnlockGameAchievements(uint32_t appId,
                                          const std::vector<std::string>& selectedIds,
                                          bool unlockAll,
                                          bool resetAll) {
    AppConfig cfg = state_.config;
    launchAsync([this, cfg, appId, selectedIds, unlockAll, resetAll]() {
        SingleUnlockResult res;
        if (resetAll) {
            res = state_.achievements->resetAllForGame(appId, cfg.steamApiLibPath);
        } else if (unlockAll) {
            res = state_.achievements->unlockAllForGame(appId, cfg.steamApiLibPath);
        } else {
            res = state_.achievements->unlockSelectedForGame(appId, selectedIds, cfg.steamApiLibPath);
        }

        if (res.ok) {
            ToastManager::instance().push(ToastKind::Success, "Succes Steam", res.message);
            Logger::instance().success("Achievements", res.message);
            triggerLoadGameAchievements(appId);
        } else {
            ToastManager::instance().push(ToastKind::Warning, "Succes Steam", res.message);
            Logger::instance().warning("Achievements", res.message);
        }
    });
}

void AppUI::triggerApplyLibrarySort() {
    if (state_.busySortingLibrary.exchange(true)) return;
    AppConfig cfg = state_.config;

    launchAsync([this, cfg]() {
        auto setStatus = [this](const std::string& msg) {
            std::lock_guard<std::mutex> lock(state_.dataMutex);
            state_.sortStatusMessage = msg;
        };

        std::vector<OwnedGame> games;
        {
            std::lock_guard<std::mutex> lock(state_.dataMutex);
            games = state_.ownedGames;
        }

        std::string steamPath = LibraryOrganizer::detectSteamInstallPath(cfg.customSteamPath);
        std::string userdataDir = LibraryOrganizer::resolveUserdataAccountDir(steamPath, cfg.steamId64);

        // If library is still empty locally, scan installed apps on disk automatically
        if (games.empty() && !steamPath.empty()) {
            games = LibraryOrganizer::scanLocalSteamApps(steamPath);
            if (!games.empty()) {
                state_.db.upsertOwnedGames(games);
                state_.reloadFromDatabase();
            }
        }

        if (games.empty()) {
            setStatus("Synchronise d'abord ta bibliotheque Steam.");
            ToastManager::instance().push(ToastKind::Warning, "Tri Bibliotheque",
                                          "Aucun jeu trouve. Synchronise ta bibliotheque Steam avant d'appliquer le tri.");
            state_.busySortingLibrary = false;
            return;
        }

        setStatus("Calcul des categories A-Z & Demos sans doublon...");
        LibrarySortPlan plan = LibraryOrganizer::buildSortPlan(games, cfg);
        LibraryApplyOptions opts;
        opts.autoRestartSteam = cfg.sortAutoRestartSteam;
        opts.deduplicateCategories = cfg.sortDeduplicateCategories;
        opts.exclusivePerGame = cfg.sortExclusivePerGame;
        opts.replaceAllCategories = cfg.sortReplaceAllCategories;
        auto res = LibraryOrganizer::applyPlanToSteam(plan, steamPath, userdataDir, opts, setStatus);

        setStatus(res.message);
        ToastManager::instance().push(res.success ? ToastKind::Success : ToastKind::Warning,
                                      "Tri Bibliotheque Steam", res.message);
        state_.busySortingLibrary = false;
    });
}

void AppUI::triggerDeduplicateLibraryCategories() {
    if (state_.busySortingLibrary.exchange(true)) return;
    AppConfig cfg = state_.config;

    launchAsync([this, cfg]() {
        std::string steamPath = LibraryOrganizer::detectSteamInstallPath(cfg.customSteamPath);
        std::string userdataDir = LibraryOrganizer::resolveUserdataAccountDir(steamPath, cfg.steamId64);
        auto res = LibraryOrganizer::deduplicateSteamCategories(steamPath, userdataDir, cfg.sortAutoRestartSteam);
        {
            std::lock_guard<std::mutex> lock(state_.dataMutex);
            state_.sortStatusMessage = res.message;
        }
        ToastManager::instance().push(res.success ? ToastKind::Success : ToastKind::Warning,
                                      "Anti-Doublon Categories", res.message);
        state_.busySortingLibrary = false;
    });
}

void AppUI::triggerRestoreLibrarySortBackup() {
    if (state_.busySortingLibrary.exchange(true)) return;
    AppConfig cfg = state_.config;

    launchAsync([this, cfg]() {
        std::string steamPath = LibraryOrganizer::detectSteamInstallPath(cfg.customSteamPath);
        std::string userdataDir = LibraryOrganizer::resolveUserdataAccountDir(steamPath, cfg.steamId64);
        auto res = LibraryOrganizer::restoreLatestBackup(steamPath, userdataDir, cfg.sortAutoRestartSteam);
        {
            std::lock_guard<std::mutex> lock(state_.dataMutex);
            state_.sortStatusMessage = res.message;
        }
        ToastManager::instance().push(res.success ? ToastKind::Success : ToastKind::Warning,
                                      "Sauvegarde Collections", res.message);
        state_.busySortingLibrary = false;
    });
}

void AppUI::triggerRemoveLibrarySort() {
    if (state_.busySortingLibrary.exchange(true)) return;
    AppConfig cfg = state_.config;

    launchAsync([this, cfg]() {
        std::string steamPath = LibraryOrganizer::detectSteamInstallPath(cfg.customSteamPath);
        std::string userdataDir = LibraryOrganizer::resolveUserdataAccountDir(steamPath, cfg.steamId64);
        auto res = LibraryOrganizer::removeAllSteamPlusCategories(steamPath, userdataDir, cfg.sortAutoRestartSteam);
        {
            std::lock_guard<std::mutex> lock(state_.dataMutex);
            state_.sortStatusMessage = res.success
                ? "Categories SteamPlus retirees et Demos re-affichees."
                : res.message;
        }
        ToastManager::instance().push(res.success ? ToastKind::Success : ToastKind::Warning,
                                      "Nettoyage Collections",
                                      res.success ? "Categories SteamPlus supprimees de Steam." : res.message);
        state_.busySortingLibrary = false;
    });
}

void AppUI::handleKeyboardShortcuts() {
    ImGuiIO& io = ImGui::GetIO();
    // Ctrl+K opens Command Palette anywhere
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_K, false)) {
        state_.showCommandPaletteModal = true;
    }
    // Alt+1..9 quick tab switching
    if (io.KeyAlt) {
        if (ImGui::IsKeyPressed(ImGuiKey_1, false)) activeTab_ = NavTab::Dashboard;
        if (ImGui::IsKeyPressed(ImGuiKey_2, false)) activeTab_ = NavTab::FreePackages;
        if (ImGui::IsKeyPressed(ImGuiKey_3, false)) activeTab_ = NavTab::Giveaways;
        if (ImGui::IsKeyPressed(ImGuiKey_4, false)) activeTab_ = NavTab::WishlistDeals;
        if (ImGui::IsKeyPressed(ImGuiKey_5, false)) activeTab_ = NavTab::Achievements;
        if (ImGui::IsKeyPressed(ImGuiKey_6, false)) activeTab_ = NavTab::LibrarySorter;
        if (ImGui::IsKeyPressed(ImGuiKey_7, false)) activeTab_ = NavTab::Stats;
        if (ImGui::IsKeyPressed(ImGuiKey_8, false)) activeTab_ = NavTab::CardFarmer;
        if (ImGui::IsKeyPressed(ImGuiKey_9, false)) activeTab_ = NavTab::Settings;
    }
}

void AppUI::renderTopBar() {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, colors::BgPanel);
    ImGui::BeginChild("##SeeWorldTopNav", ImVec2(0.0f, 52.0f), ImGuiChildFlags_None);

    ImVec2 wPos = ImGui::GetWindowPos();
    float wWidth = ImGui::GetWindowWidth();

    ImGui::SetCursorPos(ImVec2(18.0f, 11.0f));
    const char* crumb = "TABLEAU DE BORD";
    switch (activeTab_) {
        case NavTab::Dashboard:     crumb = "TABLEAU DE BORD"; break;
        case NavTab::FreePackages:  crumb = "FREE PACKAGES & ACTIVATEUR DE CLES"; break;
        case NavTab::Giveaways:     crumb = "GIVEAWAYS, DEV KEYS & BETAS"; break;
        case NavTab::WishlistDeals: crumb = "WISHLIST & RADAR PROMOS"; break;
        case NavTab::Achievements:  crumb = "COMPLETEUR DE SUCCES (AUTO & MASSE)"; break;
        case NavTab::LibrarySorter: crumb = "TRI AUTOMATIQUE BIBLIOTHEQUE (A-Z & DEMOS)"; break;
        case NavTab::Stats:         crumb = "STATISTIQUES & BIBLIOTHEQUE"; break;
        case NavTab::CardFarmer:    crumb = "FARM DE CARTES STEAM"; break;
        case NavTab::Settings:      crumb = "PARAMETRES & CONNEXION"; break;
    }

    if (fonts().smallBold) ImGui::PushFont(fonts().smallBold);
    ImGui::SetCursorPosY(18.0f);
    ImGui::TextColored(colors::TextMuted, "SEEWORLD   /");
    ImGui::SameLine();
    ImGui::TextColored(colors::TextPrimary, "%s", crumb);
    if (fonts().smallBold) ImGui::PopFont();

    // Right-side Quick Command Palette Trigger + Live Background Task Badges
    float rightOffset = wWidth - 235.0f;
    auto keyProg = state_.keyRedeemer->getProgress();
    if (keyProg.running) {
        rightOffset -= 195.0f;
        ImGui::SameLine(rightOffset);
        ImGui::SetCursorPosY(15.0f);
        char kBadge[64];
        if (keyProg.cooldownSecondsRemaining > 0) {
            std::snprintf(kBadge, sizeof(kBadge), "CLES PAUSE %dm%02ds",
                          keyProg.cooldownSecondsRemaining / 60, keyProg.cooldownSecondsRemaining % 60);
            drawBadge(kBadge, colors::AccentAmber);
        } else {
            std::snprintf(kBadge, sizeof(kBadge), "CLES %d/%d", keyProg.processed, keyProg.totalKeys);
            drawBadge(kBadge, colors::AccentGreen);
        }
        rightOffset += 195.0f;
    }

    ImGui::SameLine(wWidth - 232.0f);
    ImGui::SetCursorPosY(10.0f);
    if (drawNavPill("Palette Rapide (Ctrl+K)", false, ImVec2(214.0f, 31.0f))) {
        state_.showCommandPaletteModal = true;
    }

    // Bottom 2px dashed SEEWORLD border (.topnav border-bottom: 2px dashed)
    drawDashedLine(ImVec2(wPos.x, wPos.y + 51.0f), ImVec2(wPos.x + wWidth, wPos.y + 51.0f),
                   ImGui::ColorConvertFloat4ToU32(colors::DashBorder), 2.0f, 5.0f, 5.0f);

    ImGui::EndChild();
    ImGui::PopStyleColor();
}

void AppUI::renderSidebar() {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, colors::BgPanel);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0.0f);
    ImGui::BeginChild("##Sidebar", ImVec2(252.0f, -32.0f), ImGuiChildFlags_None);

    ImVec2 winPos = ImGui::GetWindowPos();
    ImVec2 winSize = ImGui::GetWindowSize();

    ImGui::Indent(14.0f);
    ImGui::Spacing();

    // Official SEEWORLD Eye Emblem + Tracked Uppercase Brand
    ImVec2 logoPos = ImGui::GetCursorScreenPos();
    drawSeeWorldLogo(ImVec2(logoPos.x, logoPos.y + 2.0f), 28.0f,
                     ImGui::ColorConvertFloat4ToU32(colors::TextPrimary));
    ImGui::Dummy(ImVec2(34.0f, 30.0f));
    ImGui::SameLine(0.0f, 6.0f);

    ImGui::BeginGroup();
    if (fonts().bold) ImGui::PushFont(fonts().bold);
    ImGui::TextColored(colors::TextPrimary, "STEAMPLUS");
    if (fonts().bold) ImGui::PopFont();
    if (fonts().smallBold) ImGui::PushFont(fonts().smallBold);
    ImGui::TextColored(colors::TextMuted, "SEEWORLD  •  v0.8.1");
    if (fonts().smallBold) ImGui::PopFont();
    ImGui::EndGroup();

    drawDashedSeparator();
    ImGui::Spacing();

    if (drawNavPill("Tableau de bord", activeTab_ == NavTab::Dashboard, ImVec2(-14.0f, 32.0f))) {
        activeTab_ = NavTab::Dashboard;
    }
    if (drawNavPill("Free Packages & Cles", activeTab_ == NavTab::FreePackages, ImVec2(-14.0f, 32.0f))) {
        activeTab_ = NavTab::FreePackages;
    }
    if (drawNavPill("Giveaways & Dev Keys", activeTab_ == NavTab::Giveaways, ImVec2(-14.0f, 32.0f))) {
        activeTab_ = NavTab::Giveaways;
    }
    if (drawNavPill("Wishlist & Promos", activeTab_ == NavTab::WishlistDeals, ImVec2(-14.0f, 32.0f))) {
        activeTab_ = NavTab::WishlistDeals;
    }
    if (drawNavPill("Succes (Auto & Masse)", activeTab_ == NavTab::Achievements, ImVec2(-14.0f, 32.0f))) {
        activeTab_ = NavTab::Achievements;
    }
    if (drawNavPill("Tri Bibliotheque (A-Z)", activeTab_ == NavTab::LibrarySorter, ImVec2(-14.0f, 32.0f))) {
        activeTab_ = NavTab::LibrarySorter;
    }
    if (drawNavPill("Statistiques", activeTab_ == NavTab::Stats, ImVec2(-14.0f, 32.0f))) {
        activeTab_ = NavTab::Stats;
    }
    if (drawNavPill("Farm Cartes", activeTab_ == NavTab::CardFarmer, ImVec2(-14.0f, 32.0f))) {
        activeTab_ = NavTab::CardFarmer;
    }

    drawDashedSeparator();

    if (drawNavPill("Parametres", activeTab_ == NavTab::Settings, ImVec2(-14.0f, 31.0f))) {
        activeTab_ = NavTab::Settings;
    }

    bool apOn = state_.autoPilotRunning.load();
    if (drawNavPill(apOn ? "Auto-Pilote : ON" : "Auto-Pilote : OFF", apOn, ImVec2(-14.0f, 31.0f))) {
        if (apOn) {
            state_.config.autoPilotEnabled = false;
            state_.config.save("config.json");
            stopAutoPilot();
        } else {
            startAutoPilot();
        }
    }

    // Bottom Steam Account Card
    float footerY = std::max(ImGui::GetCursorPosY() + 8.0f, ImGui::GetWindowHeight() - 126.0f);
    ImGui::SetCursorPosY(footerY);
    drawDashedSeparator();
    ImGui::Spacing();

    if (state_.config.isLoggedIn()) {
        UserProfile prof;
        {
            std::lock_guard<std::mutex> lock(state_.dataMutex);
            prof = state_.profile;
        }
        std::string displayName = !prof.personaName.empty()
            ? prof.personaName
            : (state_.config.accountName.empty() ? state_.config.steamId64 : state_.config.accountName);

        if (!prof.avatarUrl.empty() && state_.textures) {
            ImTextureID avTex = state_.textures->getUrlTexture(prof.avatarUrl);
            if (avTex != 0) {
                ImGui::Image(avTex, ImVec2(32.0f, 32.0f));
                ImGui::SameLine();
            }
        }

        ImGui::BeginGroup();
        if (fonts().smallBold) ImGui::PushFont(fonts().smallBold);
        if (prof.steamLevel > 0) {
            ImGui::TextColored(colors::AccentGreen, "CONNECTE  •  LVL %d", prof.steamLevel);
        } else {
            ImGui::TextColored(colors::AccentGreen, "SESSION ACTIVE");
        }
        if (fonts().smallBold) ImGui::PopFont();
        ImGui::TextColored(colors::TextPrimary, "%s", displayName.c_str());
        ImGui::EndGroup();

        ImGui::Spacing();
        if (ImGui::SmallButton("DECONNEXION")) {
            logoutSteam();
        }
    } else {
        if (drawNavPill("Connexion Steam", false, ImVec2(-14.0f, 36.0f))) {
            openLoginModal();
        }
        ImGui::TextColored(colors::TextMuted, "QR Code ou Identifiants");
    }

    ImGui::Unindent(14.0f);

    drawDashedLine(ImVec2(winPos.x + winSize.x - 1.0f, winPos.y),
                   ImVec2(winPos.x + winSize.x - 1.0f, winPos.y + winSize.y),
                   ImGui::ColorConvertFloat4ToU32(colors::DashBorder), 2.0f, 5.0f, 5.0f);

    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
}

void AppUI::renderCommandPaletteModal() {
    static char cmdQuery[128] = "";

    if (state_.showCommandPaletteModal) {
        cmdQuery[0] = '\0';
        ImGui::OpenPopup("PALETTE DE COMMANDES##CmdPalette");
        state_.showCommandPaletteModal = false;
    }

    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(ImVec2(center.x, center.y - 60.0f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(560.0f, 390.0f), ImGuiCond_Appearing);

    if (ImGui::BeginPopupModal("PALETTE DE COMMANDES##CmdPalette", nullptr, ImGuiWindowFlags_NoResize)) {
        ImGui::SetNextItemWidth(-1.0f);
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::InputTextWithHint("##CmdInput", "Rechercher une action ou un jeu de ta bibliotheque...", cmdQuery, sizeof(cmdQuery));
        drawDashedSeparator();

        struct QuickAction {
            const char* label;
            std::function<void()> fn;
        };
        std::vector<QuickAction> actions = {
            {"Aller : Tri Automatique Bibliotheque (A-Z & Demos)", [this]() { activeTab_ = NavTab::LibrarySorter; }},
            {"Action : Appliquer le Tri A-Z & Demos dans Steam",   [this]() { activeTab_ = NavTab::LibrarySorter; triggerApplyLibrarySort(); }},
            {"Aller : Completeur de Succes (Auto & Masse)", [this]() { activeTab_ = NavTab::Achievements; }},
            {"Aller : Free Packages & Activateur de Cles",  [this]() { activeTab_ = NavTab::FreePackages; }},
            {"Aller : Giveaways, Dev Keys & Betas",         [this]() { activeTab_ = NavTab::Giveaways; }},
            {"Aller : Wishlist Steam & Radar Promos",       [this]() { activeTab_ = NavTab::WishlistDeals; }},
            {"Aller : Statistiques & Bibliotheque",         [this]() { activeTab_ = NavTab::Stats; }},
            {"Aller : Farm de Cartes Steam",                [this]() { activeTab_ = NavTab::CardFarmer; }},
            {"Action : Scanner TOUS les jeux gratuits Steam", [this]() {
                state_.claimer->startDiscovery(0, [this]() { state_.reloadFromDatabase(); });
                activeTab_ = NavTab::FreePackages;
            }},
            {"Action : Synchroniser ma Bibliotheque Steam", [this]() { triggerSyncLibrary(false); }},
            {"Action : Actualiser Giveaways & Dev Keys",    [this]() { triggerRefreshGiveaways(); }},
            {"Action : Actualiser Wishlist & Promos",       [this]() { triggerRefreshWishlist(); }},
            {"Action : Lancer la Roulette Backlog",         [this]() { state_.showBacklogRouletteModal = true; }},
            {"Action : Charger les Donnees de Demonstration",[this]() {
                state_.db.populateDemoData();
                state_.reloadFromDatabase();
                ToastManager::instance().push(ToastKind::Success, "Mode Demo", "Jeux, demos, cles, succes et promos charges !");
            }}
        };

        ImGui::BeginChild("##CmdResults", ImVec2(0.0f, -44.0f), ImGuiChildFlags_None);
        for (const auto& act : actions) {
            if (cmdQuery[0] != '\0' && !icontains(act.label, cmdQuery)) continue;
            if (ImGui::Selectable(act.label, false, 0, ImVec2(0, 26))) {
                act.fn();
                ImGui::CloseCurrentPopup();
            }
        }

        // Also search user's owned games directly from Ctrl+K!
        if (cmdQuery[0] != '\0') {
            std::lock_guard<std::mutex> lock(state_.dataMutex);
            int shownGames = 0;
            for (const auto& g : state_.ownedGames) {
                if (icontains(g.name, cmdQuery)) {
                    std::string line = "Lancer sur Steam : " + g.name + " (#" + std::to_string(g.appId) + ")";
                    if (ImGui::Selectable(line.c_str(), false, 0, ImVec2(0, 26))) {
                        openUrlInBrowser("steam://run/" + std::to_string(g.appId));
                        ImGui::CloseCurrentPopup();
                    }
                    if (++shownGames >= 12) break;
                }
            }
        }
        ImGui::EndChild();

        if (ImGui::IsKeyPressed(ImGuiKey_Escape) || drawNavPill("Fermer (Echap)", false, ImVec2(160.0f, 30.0f))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void AppUI::renderLoginModal() {
    if (state_.showLoginModal) {
        ImGui::OpenPopup("CONNEXION STEAM##SteamLoginPopup");
        state_.showLoginModal = false;
    }

    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(520.0f, 500.0f), ImGuiCond_Appearing);

    if (ImGui::BeginPopupModal("CONNEXION STEAM##SteamLoginPopup", nullptr, ImGuiWindowFlags_NoResize)) {
        renderSteamLoginPanel(state_, *this, true);

        drawDashedSeparator();
        if (state_.config.isLoggedIn()) {
            if (drawNavPill("Fermer et commencer", true, ImVec2(-1.0f, 36.0f))) {
                ImGui::CloseCurrentPopup();
            }
        } else {
            if (drawNavPill("Fermer", false, ImVec2(140.0f, 32.0f))) {
                state_.steamAuth->cancel();
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::EndPopup();
    }
}

void AppUI::renderBacklogRouletteModal() {
    static OwnedGame picked{};
    static bool hasPick = false;

    auto rollRandomUnplayed = [&]() {
        std::vector<OwnedGame> candidates;
        {
            std::lock_guard<std::mutex> lock(state_.dataMutex);
            for (const auto& g : state_.ownedGames) {
                if (g.playtimeForeverMin < 60) candidates.push_back(g);
            }
            if (candidates.empty()) candidates = state_.ownedGames;
        }
        if (!candidates.empty()) {
            static std::mt19937 rng{std::random_device{}()};
            std::uniform_int_distribution<size_t> dist(0, candidates.size() - 1);
            picked = candidates[dist(rng)];
            hasPick = true;
        }
    };

    if (state_.showBacklogRouletteModal) {
        rollRandomUnplayed();
        ImGui::OpenPopup("ROULETTE BACKLOG##RoulettePopup");
        state_.showBacklogRouletteModal = false;
    }

    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(480.0f, 310.0f), ImGuiCond_Appearing);

    if (ImGui::BeginPopupModal("ROULETTE BACKLOG##RoulettePopup", nullptr, ImGuiWindowFlags_NoResize)) {
        drawSectionHeading("Quel jeu de ton backlog lancer ce soir ?", colors::AccentPurple);
        ImGui::Spacing();

        if (!hasPick) {
            ImGui::TextColored(colors::TextMuted, "Synchronise ta bibliotheque ou charge le Mode Demo d'abord !");
        } else {
            beginDashedCard("##RoulettePick", ImVec2(-1.0f, 130.0f), true);
            ImGui::Indent(14.0f);
            ImGui::Spacing();
            if (state_.textures) {
                ImTextureID tex = state_.textures->getAppCapsule(picked.appId);
                if (tex != 0) {
                    ImGui::Image(tex, ImVec2(120.0f, 45.0f));
                    ImGui::SameLine();
                }
            }
            ImGui::BeginGroup();
            if (fonts().bold) ImGui::PushFont(fonts().bold);
            ImGui::TextColored(colors::TextPrimary, "%s", picked.name.c_str());
            if (fonts().bold) ImGui::PopFont();
            ImGui::TextColored(colors::TextMuted, "AppID %u  •  %.1f h jouees  •  Metacritic: %d",
                               picked.appId, picked.playtimeHours(), picked.metacriticScore);
            ImGui::EndGroup();

            ImGui::Spacing();
            if (drawNavPill("Lancer dans Steam", true, ImVec2(205.0f, 34.0f))) {
                openUrlInBrowser("steam://run/" + std::to_string(picked.appId));
            }
            ImGui::SameLine();
            if (drawNavPill("Page Store", false, ImVec2(140.0f, 34.0f))) {
                openUrlInBrowser("https://store.steampowered.com/app/" + std::to_string(picked.appId) + "/");
            }
            ImGui::Unindent(14.0f);
            endDashedCard();
        }

        drawDashedSeparator();
        if (drawNavPill("Relancer le de", false, ImVec2(175.0f, 34.0f))) {
            rollRandomUnplayed();
        }
        ImGui::SameLine();
        if (drawNavPill("Fermer", false, ImVec2(120.0f, 34.0f))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void AppUI::renderStatusBar() {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, colors::BgPanel);
    ImGui::BeginChild("##StatusBar", ImVec2(0.0f, 32.0f), ImGuiChildFlags_None);

    ImVec2 wPos = ImGui::GetWindowPos();
    float wWidth = ImGui::GetWindowWidth();
    drawDashedLine(ImVec2(wPos.x, wPos.y + 1.0f), ImVec2(wPos.x + wWidth, wPos.y + 1.0f),
                   ImGui::ColorConvertFloat4ToU32(colors::DashBorder), 2.0f, 5.0f, 5.0f);

    ImGui::SetCursorPosY(8.0f);

    std::string status = "PRET";
    auto keyProg = state_.keyRedeemer->getProgress();
    auto achProg = state_.achievements->getProgress();

    if (keyProg.running) {
        if (keyProg.cooldownSecondsRemaining > 0) {
            char kb[80];
            std::snprintf(kb, sizeof(kb), "COOLDOWN CLES STEAM — REESSAI DANS %dm %02ds",
                          keyProg.cooldownSecondsRemaining / 60, keyProg.cooldownSecondsRemaining % 60);
            status = kb;
        } else {
            status = "ACTIVATION CLES (" + std::to_string(keyProg.processed) + "/" + std::to_string(keyProg.totalKeys) + ")";
        }
    } else if (achProg.running) {
        status = "SUCCES MASSE (" + std::to_string(achProg.processedGames) + "/" + std::to_string(achProg.totalGames) + ")";
    } else if (state_.busySortingLibrary) {
        status = "TRI BIBLIOTHEQUE STEAM (A-Z & DEMOS)...";
    } else if (state_.busySyncingLibrary) {
        int cur = state_.enrichProgressCurrent.load();
        int tot = state_.enrichProgressTotal.load();
        status = (tot > 0)
            ? ("ENRICHISSEMENT " + std::to_string(cur) + "/" + std::to_string(tot))
            : "SYNC BIBLIOTHEQUE...";
    } else if (state_.busyDiscoveringPackages) {
        status = "SCAN CATALOGUE STEAM...";
    } else if (state_.busyRefreshingGiveaways) {
        status = "SYNC GIVEAWAYS...";
    } else if (state_.busyRefreshingWishlist) {
        status = "SYNC WISHLIST & PROMOS...";
    } else if (state_.busyScanningBadges) {
        status = "SCAN BADGES...";
    } else if (state_.autoPilotRunning.load()) {
        int rem = state_.autoPilotNextCycleSec.load();
        char apBuf[64];
        std::snprintf(apBuf, sizeof(apBuf), "AUTO-PILOTE ACTIF (%dm%02ds)", rem / 60, rem % 60);
        status = apBuf;
    }

    if (fonts().smallBold) ImGui::PushFont(fonts().smallBold);
    ImGui::TextColored(colors::TextMuted, "   SEEWORLD  •  STEAMPLUS v0.8.1   |");
    ImGui::SameLine();
    ImGui::TextColored(colors::SteamBlue, "%s", status.c_str());
    if (fonts().smallBold) ImGui::PopFont();

    auto logs = Logger::instance().getEntries(1);
    if (!logs.empty()) {
        ImGui::SameLine();
        ImGui::TextColored(colors::TextMuted, "  •  [%s] %s: %s",
                           logs.back().timestamp.c_str(),
                           logs.back().category.c_str(),
                           logs.back().message.c_str());
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
}

void AppUI::render() {
    if (state_.textures) {
        state_.textures->pumpMainThreadUploads(4);
    }
    handleKeyboardShortcuts();

    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);

    ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration |
                             ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoResize |
                             ImGuiWindowFlags_NoSavedSettings |
                             ImGuiWindowFlags_NoBringToFrontOnFocus;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::Begin("##MainHost", nullptr, flags);
    ImGui::PopStyleVar();

    renderSidebar();
    ImGui::SameLine(0.0f, 0.0f);

    ImGui::PushStyleColor(ImGuiCol_ChildBg, colors::BgDark);
    ImGui::BeginChild("##RightPane", ImVec2(0.0f, -32.0f), ImGuiChildFlags_None);

    renderTopBar();

    ImGui::BeginChild("##MainContent", ImVec2(0.0f, 0.0f), ImGuiChildFlags_None);
    ImGui::Indent(22.0f);
    ImGui::Spacing();
    ImGui::Spacing();

    switch (activeTab_) {
        case NavTab::Dashboard:     renderDashboardView(state_, *this, activeTab_); break;
        case NavTab::FreePackages:  renderFreePackagesView(state_, *this); break;
        case NavTab::Giveaways:     renderGiveawaysView(state_, *this); break;
        case NavTab::WishlistDeals: renderWishlistDealsView(state_, *this); break;
        case NavTab::Achievements:  renderAchievementsView(state_, *this); break;
        case NavTab::LibrarySorter: renderLibrarySorterView(state_, *this); break;
        case NavTab::Stats:         renderStatsView(state_, *this); break;
        case NavTab::CardFarmer:    renderCardFarmerView(state_, *this); break;
        case NavTab::Settings:      renderSettingsView(state_, *this); break;
    }

    ImGui::Unindent(22.0f);
    ImGui::EndChild();

    ImGui::EndChild();
    ImGui::PopStyleColor();

    renderStatusBar();
    renderLoginModal();
    renderBacklogRouletteModal();
    renderCommandPaletteModal();
    ToastManager::instance().renderOverlay();

    ImGui::End();
}

} // namespace steamvault::ui
