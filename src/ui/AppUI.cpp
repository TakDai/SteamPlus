#include "ui/AppUI.hpp"
#include "core/Logger.hpp"
#include "steam/KeyParser.hpp"
#include "ui/Theme.hpp"

#include <chrono>
#include <cstdlib>
#include <imgui.h>

namespace steamvault::ui {

void AppState::reloadFromDatabase() {
    auto games = db.getOwnedGames();
    auto stats = LibraryAnalyzer::computeStats(games);
    auto pkgs = db.getFreePackages();
    auto gws = db.getGiveaways();
    auto keys = db.getKeyHistory();
    auto cards = db.getCardDrops();

    std::lock_guard<std::mutex> lock(dataMutex);
    ownedGames = std::move(games);
    globalStats = std::move(stats);
    freePackages = std::move(pkgs);
    giveawayItems = std::move(gws);
    keyHistory = std::move(keys);
    cardDrops = std::move(cards);
}

AppUI::AppUI() = default;

AppUI::~AppUI() {
    if (state_.steamAuth) state_.steamAuth->cancel();
    if (state_.claimer) {
        state_.claimer->stopDiscovery();
        state_.claimer->stopBatchClaim();
    }
    if (state_.farmer) state_.farmer->stop();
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
    state_.giveaways = std::make_unique<GiveawayAggregator>(state_.http, state_.db);
    state_.farmer = std::make_unique<CardFarmer>(*state_.steamApi, state_.db);

    state_.reloadFromDatabase();
    Logger::instance().info("App", "SteamPlus v0.3.0 demarre (C++20 / ImGui / SQLite3).");

    // Silently refresh saved Steam session if refresh token exists
    if (!state_.config.refreshToken.empty()) {
        triggerRefreshSession();
    }
    return true;
}

void AppUI::openLoginModal() {
    state_.showLoginModal = true;
}

void AppUI::logoutSteam() {
    if (state_.steamAuth) state_.steamAuth->cancel();
    state_.config.clearSession();
    state_.config.save("config.json");
    {
        std::lock_guard<std::mutex> lock(state_.dataMutex);
        state_.profile = UserProfile{};
    }
    Logger::instance().info("SteamAuth", "Deconnecte du compte Steam.");
}

void AppUI::triggerRefreshSession() {
    launchAsync([this]() {
        if (state_.steamAuth->refreshSession(state_.config)) {
            Logger::instance().success("SteamAuth", "Session Steam rafraichie automatiquement.");
            triggerSyncLibrary(false);
        }
    });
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
        if (!games.empty()) {
            state_.db.upsertOwnedGames(games);
            state_.claimer->markAlreadyOwned(games);
            state_.reloadFromDatabase();

            if (enrichDetails) {
                auto stored = state_.db.getOwnedGames();
                std::vector<OwnedGame> toEnrich;
                for (const auto& g : stored) {
                    if (!g.detailsFetched) toEnrich.push_back(g);
                }
                state_.enrichProgressCurrent = 0;
                state_.enrichProgressTotal = static_cast<int>(toEnrich.size());
                Logger::instance().info("SteamAPI",
                    "Enrichissement des metadonnees pour " + std::to_string(toEnrich.size()) + " jeux...");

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
                Logger::instance().success("SteamAPI", "Enrichissement des metadonnees termine.");
            }
        }
        state_.enrichProgressTotal = 0;
        state_.busySyncingLibrary = false;
    });
}

void AppUI::triggerRefreshGiveaways() {
    if (state_.busyRefreshingGiveaways.exchange(true)) return;
    AppConfig cfg = state_.config;

    launchAsync([this, cfg]() {
        state_.giveaways->refreshAll(cfg);
        state_.reloadFromDatabase();
        state_.busyRefreshingGiveaways = false;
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
        state_.farmer->scanBadges(cfg);
        state_.reloadFromDatabase();
        state_.busyScanningBadges = false;
    });
}

void AppUI::triggerRedeemKeys(const std::string& rawText, const std::string& sourceLabel) {
    auto keys = KeyParser::extractKeys(rawText);
    if (keys.empty()) {
        Logger::instance().warning("Keys", "Aucune cle Steam valide detectee (format XXXXX-XXXXX-XXXXX).");
        return;
    }
    if (state_.busyRedeemingKeys.exchange(true)) return;
    AppConfig cfg = state_.config;

    launchAsync([this, cfg, keys = std::move(keys), sourceLabel]() {
        Logger::instance().info("Keys", "Activation de " + std::to_string(keys.size()) + " cle(s) Steam...");
        for (const auto& key : keys) {
            auto res = state_.steamApi->redeemSteamKey(cfg, key);
            SteamKeyEntry entry;
            entry.key = key;
            entry.label = res.productName;
            entry.source = sourceLabel;
            entry.status = res.status;
            entry.responseMessage = res.message;
            entry.timestamp = std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::system_clock::now().time_since_epoch()).count();
            state_.db.upsertKeyEntry(entry);
            state_.reloadFromDatabase();

            if (res.status == KeyRedeemStatus::Success) {
                Logger::instance().success("Keys", key + " -> " + res.message);
            } else if (res.status == KeyRedeemStatus::RateLimited) {
                Logger::instance().warning("Keys", "Rate-limit atteint, arret de l'activation en masse.");
                break;
            } else {
                Logger::instance().warning("Keys", key + " -> " + res.message);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1500));
        }
        state_.busyRedeemingKeys = false;
    });
}

void AppUI::renderSidebar() {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, colors::BgPanel);
    ImGui::BeginChild("##Sidebar", ImVec2(225.0f, -28.0f), ImGuiChildFlags_Borders);

    ImGui::Spacing();
    ImGui::SetWindowFontScale(1.35f);
    ImGui::TextColored(colors::SteamBlue, "  STEAM");
    ImGui::SameLine(0, 0);
    ImGui::TextColored(colors::TextPrimary, "VAULT");
    ImGui::SetWindowFontScale(1.0f);
    ImGui::TextColored(colors::TextMuted, "  Native C++20 Toolkit");
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    auto navButton = [&](const char* label, NavTab tab) {
        bool selected = (activeTab_ == tab);
        if (selected) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.10f, 0.50f, 0.85f, 0.90f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, colors::SteamBlue);
        } else {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.15f, 0.22f, 0.30f, 0.80f));
        }
        ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(0.08f, 0.5f));
        if (ImGui::Button(label, ImVec2(-1.0f, 38.0f))) {
            activeTab_ = tab;
        }
        ImGui::PopStyleVar();
        ImGui::PopStyleColor(2);
    };

    navButton("  Tableau de bord", NavTab::Dashboard);
    navButton("  Free Packages & Cles", NavTab::FreePackages);
    navButton("  Giveaways & Dev Keys", NavTab::Giveaways);
    navButton("  Statistiques Fines", NavTab::Stats);
    navButton("  Farm Cartes Steam", NavTab::CardFarmer);
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    navButton("  Parametres & Compte", NavTab::Settings);

    // Bottom Steam Account Card (1-click login!)
    ImGui::SetCursorPosY(ImGui::GetWindowHeight() - 118.0f);
    ImGui::Separator();
    ImGui::Spacing();

    if (state_.config.isLoggedIn()) {
        std::string displayName = state_.config.accountName.empty() ? state_.config.steamId64 : state_.config.accountName;
        ImGui::TextColored(colors::AccentGreen, "  [CONNECTE]");
        ImGui::TextColored(colors::TextPrimary, "  %s", displayName.c_str());
        ImGui::Spacing();
        ImGui::Indent(8.0f);
        if (ImGui::SmallButton("Deconnexion")) {
            logoutSteam();
        }
        ImGui::Unindent(8.0f);
    } else {
        ImGui::Indent(8.0f);
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14f, 0.58f, 0.32f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, colors::AccentGreen);
        if (ImGui::Button("Se connecter a Steam", ImVec2(-8.0f, 38.0f))) {
            openLoginModal();
        }
        ImGui::PopStyleColor(2);
        ImGui::TextColored(colors::TextMuted, "QR Code ou Identifiants");
        ImGui::Unindent(8.0f);
    }

    if (state_.farmer && state_.farmer->isRunning()) {
        ImGui::TextColored(colors::SteamCyan, "  [ACTIF] Farm en cours...");
    }

    ImGui::EndChild();
    ImGui::PopStyleColor();
}

void AppUI::renderLoginModal() {
    if (state_.showLoginModal) {
        ImGui::OpenPopup("Connexion a Steam##SteamLoginPopup");
        state_.showLoginModal = false;
    }

    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(500.0f, 480.0f), ImGuiCond_Appearing);

    if (ImGui::BeginPopupModal("Connexion a Steam##SteamLoginPopup", nullptr, ImGuiWindowFlags_NoResize)) {
        renderSteamLoginPanel(state_, *this, true);

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();
        if (state_.config.isLoggedIn()) {
            ImGui::PushStyleColor(ImGuiCol_Button, colors::AccentGreen);
            if (ImGui::Button("Fermer et commencer", ImVec2(-1.0f, 34.0f))) {
                ImGui::CloseCurrentPopup();
            }
            ImGui::PopStyleColor();
        } else {
            if (ImGui::Button("Fermer", ImVec2(120.0f, 30.0f))) {
                state_.steamAuth->cancel();
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::EndPopup();
    }
}

void AppUI::renderStatusBar() {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.05f, 0.07f, 0.10f, 1.0f));
    ImGui::BeginChild("##StatusBar", ImVec2(0.0f, 26.0f), ImGuiChildFlags_None);
    ImGui::SetCursorPosY(4.0f);

    std::string status = "Pret";
    if (state_.busySyncingLibrary) {
        int cur = state_.enrichProgressCurrent.load();
        int tot = state_.enrichProgressTotal.load();
        status = (tot > 0)
            ? ("Enrichissement bibliotheque : " + std::to_string(cur) + " / " + std::to_string(tot))
            : "Synchronisation de la bibliotheque Steam...";
    } else if (state_.busyDiscoveringPackages) {
        status = "Scan des Free Packages Steam en cours...";
    } else if (state_.busyRefreshingGiveaways) {
        status = "Actualisation des Giveaways & Dev Keys...";
    } else if (state_.busyScanningBadges) {
        status = "Scan des badges & cartes restantes...";
    } else if (state_.busyRedeemingKeys) {
        status = "Activation des cles Steam en cours...";
    }

    ImGui::TextColored(colors::SteamCyan, "  Statut : %s", status.c_str());

    auto logs = Logger::instance().getEntries(1);
    if (!logs.empty()) {
        ImGui::SameLine(340.0f);
        ImGui::TextColored(colors::TextMuted, "| [%s] %s: %s",
                           logs.back().timestamp.c_str(),
                           logs.back().category.c_str(),
                           logs.back().message.c_str());
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
}

void AppUI::render() {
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

    ImGui::BeginChild("##MainContent", ImVec2(0.0f, -28.0f), ImGuiChildFlags_None);
    ImGui::Indent(16.0f);
    ImGui::Spacing();

    switch (activeTab_) {
        case NavTab::Dashboard:    renderDashboardView(state_, *this, activeTab_); break;
        case NavTab::FreePackages: renderFreePackagesView(state_, *this); break;
        case NavTab::Giveaways:    renderGiveawaysView(state_, *this); break;
        case NavTab::Stats:        renderStatsView(state_, *this); break;
        case NavTab::CardFarmer:   renderCardFarmerView(state_, *this); break;
        case NavTab::Settings:     renderSettingsView(state_, *this); break;
    }

    ImGui::Unindent(16.0f);
    ImGui::EndChild();

    renderStatusBar();
    renderLoginModal();

    ImGui::End();
}

} // namespace steamvault::ui
