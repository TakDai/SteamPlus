#include "ui/AppUI.hpp"
#include "core/Logger.hpp"
#include "ui/Theme.hpp"

#include <cstdio>
#include <imgui.h>

namespace steamvault::ui {

void renderDashboardView(AppState& state, AppUI& app, NavTab& activeTab) {
    ImGui::SetWindowFontScale(1.4f);
    ImGui::TextUnformatted("Tableau de bord SteamPlus");
    ImGui::SetWindowFontScale(1.0f);
    ImGui::TextColored(colors::TextMuted, "Vue globale de ta bibliotheque, des packages gratuits, giveaways & farm de cartes.");
    ImGui::Spacing();

    if (!state.config.isLoggedIn()) {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.08f, 0.17f, 0.27f, 0.95f));
        ImGui::PushStyleColor(ImGuiCol_Border, colors::SteamBlue);
        ImGui::BeginChild("##ConnectBanner", ImVec2(-16.0f, 68.0f), ImGuiChildFlags_Borders);
        ImGui::SetCursorPosY(14.0f);
        ImGui::TextColored(colors::SteamCyan, "  Connecte-toi simplement a Steam pour tout debloquer !");
        ImGui::TextColored(colors::TextMuted, "  Scan QR Code (appli mobile Steam) ou Identifiant/Mot de passe — aucune cle API ni cookie requis.");
        ImGui::SameLine(ImGui::GetWindowWidth() - 225.0f);
        ImGui::SetCursorPosY(15.0f);
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14f, 0.58f, 0.32f, 1.0f));
        if (ImGui::Button("Se connecter a Steam", ImVec2(205, 36))) {
            app.openLoginModal();
        }
        ImGui::PopStyleColor();
        ImGui::EndChild();
        ImGui::PopStyleColor(2);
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

    // KPI Cards Row
    float availW = ImGui::GetContentRegionAvail().x - 16.0f;
    float cardW = (availW - 30.0f) * 0.25f;

    char buf1[64], sub1[64];
    std::snprintf(buf1, sizeof(buf1), "%d jeux", stats.totalGames);
    std::snprintf(sub1, sizeof(sub1), "%.1f h jouees | %.0f EUR", stats.totalHours, stats.totalValueEur);
    drawMetricCard("##kpi_lib", "BIBLIOTHEQUE STEAM", buf1, sub1, colors::SteamBlue, cardW);

    ImGui::SameLine();
    char buf2[64], sub2[64];
    std::snprintf(buf2, sizeof(buf2), "%d dispo", pendingPackages);
    std::snprintf(sub2, sizeof(sub2), "%d deja recuperes", claimedPackages);
    drawMetricCard("##kpi_free", "FREE PACKAGES", buf2, sub2, colors::AccentGreen, cardW);

    ImGui::SameLine();
    char buf3[64], sub3[64];
    std::snprintf(buf3, sizeof(buf3), "%d offres", activeGiveaways);
    std::snprintf(sub3, sizeof(sub3), "%d Dev Keys / Betas", devKeysCount);
    drawMetricCard("##kpi_gw", "GIVEAWAYS & CLES", buf3, sub3, colors::AccentAmber, cardW);

    ImGui::SameLine();
    char buf4[64], sub4[64];
    std::snprintf(buf4, sizeof(buf4), "%d cartes", totalCardsRemaining);
    std::snprintf(sub4, sizeof(sub4), "Valeur est. %.2f EUR", estCardValue);
    drawMetricCard("##kpi_cards", "FARM CARTES STEAM", buf4, sub4, colors::AccentPurple, cardW);

    ImGui::Spacing();
    ImGui::Spacing();

    // Quick Actions Panel
    ImGui::BeginChild("##QuickActions", ImVec2(-16.0f, 92.0f), ImGuiChildFlags_Borders);
    ImGui::TextColored(colors::SteamCyan, "Actions rapides");
    ImGui::Spacing();

    if (ImGui::Button("Synchroniser Bibliotheque", ImVec2(200, 36))) {
        app.triggerSyncLibrary(false);
    }
    ImGui::SameLine();
    if (ImGui::Button("Scanner TOUS les Gratuits", ImVec2(205, 36))) {
        state.claimer->startDiscovery(0, [&state]() { state.reloadFromDatabase(); });
        activeTab = NavTab::FreePackages;
    }
    ImGui::SameLine();
    if (ImGui::Button("Actualiser Giveaways", ImVec2(180, 36))) {
        app.triggerRefreshGiveaways();
        activeTab = NavTab::Giveaways;
    }
    ImGui::SameLine();
    if (ImGui::Button("Ouvrir Farm Cartes", ImVec2(165, 36))) {
        activeTab = NavTab::CardFarmer;
    }
    ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.22f, 0.27f, 0.34f, 1.0f));
    if (ImGui::Button("Charger Donnees Demo", ImVec2(180, 36))) {
        state.db.populateDemoData();
        state.reloadFromDatabase();
    }
    ImGui::PopStyleColor();
    ImGui::EndChild();

    ImGui::Spacing();

    // Live Activity Console
    ImGui::BeginChild("##ActivityLog", ImVec2(-16.0f, -12.0f), ImGuiChildFlags_Borders);
    ImGui::TextColored(colors::SteamCyan, "Journal d'activite en direct");
    ImGui::SameLine(ImGui::GetWindowWidth() - 100.0f);
    if (ImGui::SmallButton("Effacer")) {
        Logger::instance().clear();
    }
    ImGui::Separator();

    auto entries = Logger::instance().getEntries(200);
    for (auto it = entries.rbegin(); it != entries.rend(); ++it) {
        ImVec4 col = colors::TextPrimary;
        if (it->level == LogLevel::Success) col = colors::AccentGreen;
        else if (it->level == LogLevel::Warning) col = colors::AccentAmber;
        else if (it->level == LogLevel::Error) col = colors::AccentRed;

        ImGui::TextColored(colors::TextMuted, "[%s]", it->timestamp.c_str());
        ImGui::SameLine();
        ImGui::TextColored(colors::SteamCyan, "[%s]", it->category.c_str());
        ImGui::SameLine();
        ImGui::TextColored(col, "%s", it->message.c_str());
    }

    ImGui::EndChild();
}

} // namespace steamvault::ui
