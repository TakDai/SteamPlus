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
    Logger::instance().info("App", "STEAMPLUS v0.4.0  •  SEEWORLD Pale Dark Edition.");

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
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0.0f);
    ImGui::BeginChild("##Sidebar", ImVec2(246.0f, -32.0f), ImGuiChildFlags_None);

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
    ImGui::TextColored(colors::TextPrimary, "S T E A M P L U S");
    if (fonts().bold) ImGui::PopFont();
    if (fonts().smallBold) ImGui::PushFont(fonts().smallBold);
    ImGui::TextColored(colors::TextMuted, "S E E W O R L D");
    if (fonts().smallBold) ImGui::PopFont();
    ImGui::EndGroup();

    drawDashedSeparator();
    ImGui::Spacing();

    if (drawNavPill("Tableau de bord", activeTab_ == NavTab::Dashboard, ImVec2(-14.0f, 36.0f))) {
        activeTab_ = NavTab::Dashboard;
    }
    if (drawNavPill("Free Packages", activeTab_ == NavTab::FreePackages, ImVec2(-14.0f, 36.0f))) {
        activeTab_ = NavTab::FreePackages;
    }
    if (drawNavPill("Giveaways & Keys", activeTab_ == NavTab::Giveaways, ImVec2(-14.0f, 36.0f))) {
        activeTab_ = NavTab::Giveaways;
    }
    if (drawNavPill("Statistiques", activeTab_ == NavTab::Stats, ImVec2(-14.0f, 36.0f))) {
        activeTab_ = NavTab::Stats;
    }
    if (drawNavPill("Farm Cartes", activeTab_ == NavTab::CardFarmer, ImVec2(-14.0f, 36.0f))) {
        activeTab_ = NavTab::CardFarmer;
    }

    drawDashedSeparator();

    if (drawNavPill("Parametres", activeTab_ == NavTab::Settings, ImVec2(-14.0f, 36.0f))) {
        activeTab_ = NavTab::Settings;
    }

    // Bottom Steam Account Card (SEEWORLD 12px dashed box + circular status dot)
    ImGui::SetCursorPosY(ImGui::GetWindowHeight() - 126.0f);
    drawDashedSeparator();
    ImGui::Spacing();

    if (state_.config.isLoggedIn()) {
        std::string displayName = state_.config.accountName.empty() ? state_.config.steamId64 : state_.config.accountName;
        ImVec2 dotPos = ImGui::GetCursorScreenPos();
        ImGui::GetWindowDrawList()->AddCircleFilled(
            ImVec2(dotPos.x + 5.0f, dotPos.y + 8.0f), 4.0f,
            ImGui::ColorConvertFloat4ToU32(colors::AccentGreen));
        ImGui::Dummy(ImVec2(14.0f, 14.0f));
        ImGui::SameLine(0.0f, 4.0f);
        if (fonts().smallBold) ImGui::PushFont(fonts().smallBold);
        ImGui::TextColored(colors::AccentGreen, "SESSION ACTIVE");
        if (fonts().smallBold) ImGui::PopFont();

        ImGui::TextColored(colors::TextPrimary, "%s", displayName.c_str());
        ImGui::Spacing();
        if (ImGui::SmallButton("DECONNEXION")) {
            logoutSteam();
        }
    } else {
        if (drawNavPill("Connexion Steam", false, ImVec2(-14.0f, 38.0f))) {
            openLoginModal();
        }
        ImGui::TextColored(colors::TextMuted, "QR Code ou Identifiants");
    }

    if (state_.farmer && state_.farmer->isRunning()) {
        ImGui::TextColored(colors::SteamCyan, "• FARM EN COURS");
    }

    ImGui::Unindent(14.0f);

    // Right-edge vertical 2px dashed divider (SEEWORLD signature border)
    drawDashedLine(ImVec2(winPos.x + winSize.x - 1.0f, winPos.y),
                   ImVec2(winPos.x + winSize.x - 1.0f, winPos.y + winSize.y),
                   ImGui::ColorConvertFloat4ToU32(colors::DashBorder), 2.0f, 5.0f, 5.0f);

    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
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

void AppUI::renderStatusBar() {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, colors::BgPanel);
    ImGui::BeginChild("##StatusBar", ImVec2(0.0f, 32.0f), ImGuiChildFlags_None);

    ImVec2 wPos = ImGui::GetWindowPos();
    float wWidth = ImGui::GetWindowWidth();
    // Top 2px dashed border (SEEWORLD .foot border-top: 2px dashed)
    drawDashedLine(ImVec2(wPos.x, wPos.y + 1.0f), ImVec2(wPos.x + wWidth, wPos.y + 1.0f),
                   ImGui::ColorConvertFloat4ToU32(colors::DashBorder), 2.0f, 5.0f, 5.0f);

    ImGui::SetCursorPosY(8.0f);

    std::string status = "PRET";
    if (state_.busySyncingLibrary) {
        int cur = state_.enrichProgressCurrent.load();
        int tot = state_.enrichProgressTotal.load();
        status = (tot > 0)
            ? ("ENRICHISSEMENT " + std::to_string(cur) + "/" + std::to_string(tot))
            : "SYNC BIBLIOTHEQUE...";
    } else if (state_.busyDiscoveringPackages) {
        status = "SCAN CATALOGUE STEAM...";
    } else if (state_.busyRefreshingGiveaways) {
        status = "SYNC GIVEAWAYS...";
    } else if (state_.busyScanningBadges) {
        status = "SCAN BADGES...";
    } else if (state_.busyRedeemingKeys) {
        status = "ACTIVATION CLES...";
    }

    if (fonts().smallBold) ImGui::PushFont(fonts().smallBold);
    ImGui::TextColored(colors::TextMuted, "   SEEWORLD  •  STEAMPLUS v0.4   |");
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
    ImGui::BeginChild("##MainContent", ImVec2(0.0f, -32.0f), ImGuiChildFlags_None);
    ImGui::Indent(22.0f);
    ImGui::Spacing();
    ImGui::Spacing();

    switch (activeTab_) {
        case NavTab::Dashboard:    renderDashboardView(state_, *this, activeTab_); break;
        case NavTab::FreePackages: renderFreePackagesView(state_, *this); break;
        case NavTab::Giveaways:    renderGiveawaysView(state_, *this); break;
        case NavTab::Stats:        renderStatsView(state_, *this); break;
        case NavTab::CardFarmer:   renderCardFarmerView(state_, *this); break;
        case NavTab::Settings:     renderSettingsView(state_, *this); break;
    }

    ImGui::Unindent(22.0f);
    ImGui::EndChild();
    ImGui::PopStyleColor();

    renderStatusBar();
    renderLoginModal();

    ImGui::End();
}

} // namespace steamvault::ui
