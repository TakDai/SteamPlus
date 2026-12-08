#include "ui/AppUI.hpp"
#include "core/Logger.hpp"
#include "ui/Theme.hpp"

#include <cstdio>
#include <imgui.h>

namespace steamvault::ui {

void renderDashboardView(AppState& state, AppUI& app, NavTab& activeTab) {
    // SEEWORLD .page-head (Title in Glacial Bold uppercase + 2px dashed bottom border)
    if (fonts().title) ImGui::PushFont(fonts().title);
    ImGui::TextColored(colors::TextPrimary, "TABLEAU DE BORD");
    if (fonts().title) ImGui::PopFont();
    ImGui::TextColored(colors::TextMuted, "Vue globale de ta bibliotheque Steam, des packages gratuits, giveaways & farm de cartes.");
    drawDashedSeparator();
    ImGui::Spacing();

    if (!state.config.isLoggedIn()) {
        beginDashedCard("##ConnectBanner", ImVec2(-20.0f, 74.0f), true);
        ImGui::SetCursorPos(ImVec2(18.0f, 14.0f));
        drawSectionHeading("Connexion directe a Steam", colors::SteamBlue);
        ImGui::SetCursorPosX(18.0f);
        ImGui::TextColored(colors::TextMuted, "Scanne le QR Code (appli mobile Steam) ou connecte-toi par identifiant — zero cle API requise.");
        ImGui::SameLine(ImGui::GetWindowWidth() - 235.0f);
        ImGui::SetCursorPosY(18.0f);
        if (drawNavPill("Se connecter a Steam", true, ImVec2(215.0f, 38.0f))) {
            app.openLoginModal();
        }
        endDashedCard();
        ImGui::Spacing();
    }

    LibraryStats stats;
    int pendingPackages = 0;
    int claimedPackages = 0;
    int activeGiveaways = 0;
    int devKeysCount = 0;
    int totalCardsRemaining = 0;
    double estCardValue = 0.0;

    {
        std::lock_guard<std::mutex> lock(state.dataMutex);
        stats = state.globalStats;
        for (const auto& p : state.freePackages) {
            if (p.status == PackageStatus::Pending) pendingPackages++;
            else if (p.status == PackageStatus::Claimed) claimedPackages++;
        }
        for (const auto& g : state.giveawayItems) {
            if (!g.claimed) activeGiveaways++;
            if (g.category == GiveawayCategory::DevKeyBeta && !g.claimed) devKeysCount++;
        }
        for (const auto& c : state.cardDrops) {
            if (!c.blacklisted && c.cardsRemaining > 0) {
                totalCardsRemaining += c.cardsRemaining;
                estCardValue += c.cardsRemaining * c.estimatedCardValueEur;
            }
        }
    }

    // KPI Cards Row (SEEWORLD 12px dashed cards -> solid + -3px lift on hover)
    float availW = ImGui::GetContentRegionAvail().x - 20.0f;
    float cardW = (availW - 36.0f) * 0.25f;

    char buf1[64], sub1[64];
    std::snprintf(buf1, sizeof(buf1), "%d jeux", stats.totalGames);
    std::snprintf(sub1, sizeof(sub1), "%.1f h jouees  •  %.0f EUR", stats.totalHours, stats.totalValueEur);
    drawMetricCard("##kpi_lib", "BIBLIOTHEQUE", buf1, sub1, colors::SteamBlue, cardW);

    ImGui::SameLine();
    char buf2[64], sub2[64];
    std::snprintf(buf2, sizeof(buf2), "%d dispo", pendingPackages);
    std::snprintf(sub2, sizeof(sub2), "%d deja recuperes", claimedPackages);
    drawMetricCard("##kpi_free", "FREE PACKAGES", buf2, sub2, colors::AccentGreen, cardW);

    ImGui::SameLine();
    char buf3[64], sub3[64];
    std::snprintf(buf3, sizeof(buf3), "%d offres", activeGiveaways);
    std::snprintf(sub3, sizeof(sub3), "%d Dev Keys / Betas", devKeysCount);
    drawMetricCard("##kpi_gw", "GIVEAWAYS", buf3, sub3, colors::AccentAmber, cardW);

    ImGui::SameLine();
    char buf4[64], sub4[64];
    std::snprintf(buf4, sizeof(buf4), "%d cartes", totalCardsRemaining);
    std::snprintf(sub4, sizeof(sub4), "Valeur est. %.2f EUR", estCardValue);
    drawMetricCard("##kpi_cards", "FARM CARTES", buf4, sub4, colors::AccentPurple, cardW);

    ImGui::Spacing();
    ImGui::Spacing();

    // Quick Actions Panel (SEEWORLD dashed prose-card + 15px pills)
    beginDashedCard("##QuickActions", ImVec2(-20.0f, 100.0f), false);
    ImGui::SetCursorPos(ImVec2(16.0f, 14.0f));
    drawSectionHeading("Actions rapides", colors::TextPrimary);
    ImGui::SetCursorPos(ImVec2(16.0f, 44.0f));

    if (drawNavPill("Sync Bibliotheque", false, ImVec2(170, 36))) {
        app.triggerSyncLibrary(false);
    }
    ImGui::SameLine();
    if (drawNavPill("Tri Biblio A-Z", false, ImVec2(150, 36))) {
        activeTab = NavTab::LibrarySorter;
    }
    ImGui::SameLine();
    if (drawNavPill("Scanner Gratuits", false, ImVec2(175, 36))) {
        state.claimer->startDiscovery(0, [&state]() { state.reloadFromDatabase(); });
        activeTab = NavTab::FreePackages;
    }
    ImGui::SameLine();
    if (drawNavPill("Giveaways", false, ImVec2(135, 36))) {
        app.triggerRefreshGiveaways();
        activeTab = NavTab::Giveaways;
    }
    ImGui::SameLine();
    if (drawNavPill("Farm Cartes", false, ImVec2(135, 36))) {
        activeTab = NavTab::CardFarmer;
    }
    ImGui::SameLine();
    if (drawNavPill("Succes 100%", false, ImVec2(130, 36))) {
        activeTab = NavTab::Achievements;
    }
    ImGui::SameLine();
    if (drawNavPill("Roulette", false, ImVec2(115, 36))) {
        state.showBacklogRouletteModal = true;
    }
    ImGui::SameLine();
    if (drawNavPill("Mode Demo", false, ImVec2(115, 36))) {
        state.db.populateDemoData();
        state.reloadFromDatabase();
    }
    endDashedCard();

    ImGui::Spacing();

    // Live Activity Console
    beginDashedCard("##ActivityLog", ImVec2(-20.0f, -14.0f), false);
    ImGui::SetCursorPos(ImVec2(16.0f, 14.0f));
    drawSectionHeading("Journal d'activite en direct", colors::SteamCyan);
    ImGui::SameLine(ImGui::GetWindowWidth() - 110.0f);
    if (ImGui::SmallButton("EFFACER")) {
        Logger::instance().clear();
    }
    drawDashedSeparator();

    ImGui::Indent(12.0f);
    auto entries = Logger::instance().getEntries(200);
    for (auto it = entries.rbegin(); it != entries.rend(); ++it) {
        ImVec4 col = colors::TextPrimary;
        if (it->level == LogLevel::Success) col = colors::AccentGreen;
        else if (it->level == LogLevel::Warning) col = colors::AccentAmber;
        else if (it->level == LogLevel::Error) col = colors::AccentRed;

        ImGui::TextColored(colors::TextMuted, "[%s]", it->timestamp.c_str());
        ImGui::SameLine();
        ImGui::TextColored(colors::SteamBlue, "[%s]", it->category.c_str());
        ImGui::SameLine();
        ImGui::TextColored(col, "%s", it->message.c_str());
    }
    ImGui::Unindent(12.0f);

    endDashedCard();
}

} // namespace steamvault::ui
