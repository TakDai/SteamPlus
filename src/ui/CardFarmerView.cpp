#include "ui/AppUI.hpp"
#include "ui/Theme.hpp"

#include <cstdio>
#include <imgui.h>
#include <unordered_set>

namespace steamvault::ui {

void renderCardFarmerView(AppState& state, AppUI& app) {
    static int manualAppId = 0;
    static char manualName[128] = "";
    static int manualCards = 3;

    if (fonts().title) ImGui::PushFont(fonts().title);
    ImGui::TextColored(colors::TextPrimary, "F A R M   D E   C A R T E S   S T E A M");
    if (fonts().title) ImGui::PopFont();
    ImGui::TextColored(colors::TextMuted,
        "Idling natif C++ sans telecharger les jeux (steamvault-idler) — Strategie Hybride <2h multi-jeux puis solo.");
    drawDashedSeparator();
    ImGui::Spacing();

    auto status = state.farmer->getStatus();
    std::vector<CardDropItem> drops;
    {
        std::lock_guard<std::mutex> lock(state.dataMutex);
        drops = state.cardDrops;
    }

    int totalRem = 0;
    int eligibleGames = 0;
    double totalVal = 0.0;
    for (const auto& d : drops) {
        if (!d.blacklisted && d.cardsRemaining > 0) {
            totalRem += d.cardsRemaining;
            eligibleGames++;
            totalVal += d.cardsRemaining * d.estimatedCardValueEur;
        }
    }

    // KPI Row (SEEWORLD 12px dashed cards)
    float availW = ImGui::GetContentRegionAvail().x - 20.0f;
    float cardW = (availW - 36.0f) * 0.25f;

    char b1[64], s1[64];
    std::snprintf(b1, sizeof(b1), "%s", status.running ? "ACTIF" : "ARRETE");
    std::snprintf(s1, sizeof(s1), "%s", status.running ? status.phaseLabel.c_str() : "Pret a demarrer");
    drawMetricCard("##cf_state", "FARMER", b1, s1, status.running ? colors::AccentGreen : colors::TextMuted, cardW);

    ImGui::SameLine();
    char b2[64], s2[64];
    std::snprintf(b2, sizeof(b2), "%d cartes", totalRem);
    std::snprintf(s2, sizeof(s2), "Sur %d jeux eligibles", eligibleGames);
    drawMetricCard("##cf_rem", "RESTANTES", b2, s2, colors::AccentPurple, cardW);

    ImGui::SameLine();
    char b3[64], s3[64];
    std::snprintf(b3, sizeof(b3), "%.2f EUR", totalVal);
    std::snprintf(s3, sizeof(s3), "%d farmees cette session", status.cardsFarmedThisSession);
    drawMetricCard("##cf_val", "VALEUR EST.", b3, s3, colors::AccentAmber, cardW);

    ImGui::SameLine();
    char b4[64], s4[64];
    if (status.running) {
        std::snprintf(b4, sizeof(b4), "%dm %02ds", status.secondsUntilNextPoll / 60, status.secondsUntilNextPoll % 60);
        std::snprintf(s4, sizeof(s4), "%zu jeu(x) en idle actif", status.activeAppIds.size());
    } else {
        std::snprintf(b4, sizeof(b4), "--:--");
        std::snprintf(s4, sizeof(s4), "Intervalle: %d min", state.config.badgePollIntervalMinutes);
    }
    drawMetricCard("##cf_poll", "SCAN BADGES", b4, s4, colors::SteamCyan, cardW);

    ImGui::Spacing();

    // Controls Panel
    beginDashedCard("##FarmerControls", ImVec2(-20.0f, 122.0f), false);
    ImGui::Indent(14.0f);
    ImGui::Spacing();

    if (!status.running) {
        if (drawNavPill("Demarrer le Farm", true, ImVec2(215, 36))) {
            state.farmer->start(state.config, [&state]() {
                state.reloadFromDatabase();
            });
        }
    } else {
        if (drawNavPill("Arreter le Farm", true, ImVec2(185, 36))) {
            state.farmer->stop();
        }
    }

    ImGui::SameLine();
    ImGui::BeginDisabled(state.busyScanningBadges.load());
    if (drawNavPill("Scanner mes Badges", false, ImVec2(205, 36))) {
        app.triggerScanBadges();
    }
    ImGui::EndDisabled();

    ImGui::SameLine();
    int stratIdx = static_cast<int>(state.config.farmStrategy);
    const char* strats[] = {
        "Hybride Intelligent (Multi <2h puis Solo >2h)",
        "Multi-Idle Rapide (jusqu'a 32 jeux)",
        "Solo - Plus de cartes restantes",
        "Solo - Proche des 2h"
    };
    ImGui::SetNextItemWidth(310.0f);
    if (ImGui::Combo("Strategie", &stratIdx, strats, IM_ARRAYSIZE(strats))) {
        state.config.farmStrategy = static_cast<FarmStrategy>(stratIdx);
        state.config.save();
    }

    ImGui::Spacing();
    if (status.running && !status.activeGameNames.empty()) {
        std::string activeList;
        for (size_t i = 0; i < status.activeGameNames.size(); ++i) {
            if (i > 0) activeList += "  •  ";
            activeList += status.activeGameNames[i];
        }
        ImGui::TextColored(colors::AccentGreen, "EN IDLE : %s", activeList.c_str());
    } else {
        ImGui::SetNextItemWidth(100.0f);
        ImGui::InputInt("AppID", &manualAppId);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(200.0f);
        ImGui::InputTextWithHint("##ManCardName", "Nom du jeu", manualName, sizeof(manualName));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(85.0f);
        ImGui::InputInt("Cartes", &manualCards);
        ImGui::SameLine();
        if (drawNavPill("+ Ajouter", false, ImVec2(125, 28)) && manualAppId > 0 && manualCards > 0) {
            CardDropItem item;
            item.appId = static_cast<uint32_t>(manualAppId);
            item.gameName = manualName[0] ? manualName : ("App " + std::to_string(manualAppId));
            item.cardsRemaining = manualCards;
            item.cardsTotal = manualCards;
            item.estimatedCardValueEur = state.config.defaultCardValueEur;
            state.db.upsertCardDrops({item});
            state.reloadFromDatabase();
            manualAppId = 0;
            manualName[0] = '\0';
        }
    }

    ImGui::Unindent(14.0f);
    endDashedCard();

    ImGui::Spacing();

    std::unordered_set<uint32_t> activeSet(status.activeAppIds.begin(), status.activeAppIds.end());

    beginDashedCard("##CardQueueTable", ImVec2(-20.0f, -14.0f), false);
    if (ImGui::BeginTable("##CardsTable", 6,
                          ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                          ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable)) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("APPID", ImGuiTableColumnFlags_WidthFixed, 85.0f);
        ImGui::TableSetupColumn("JEU", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("CARTES RESTANTES", ImGuiTableColumnFlags_WidthFixed, 145.0f);
        ImGui::TableSetupColumn("TEMPS DE JEU", ImGuiTableColumnFlags_WidthFixed, 115.0f);
        ImGui::TableSetupColumn("STATUT", ImGuiTableColumnFlags_WidthFixed, 120.0f);
        ImGui::TableSetupColumn("ACTION", ImGuiTableColumnFlags_WidthFixed, 110.0f);
        ImGui::TableHeadersRow();

        for (const auto& c : drops) {
            bool isIdle = activeSet.count(c.appId) > 0;
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::TextColored(colors::TextMuted, "%u", c.appId);

            ImGui::TableSetColumnIndex(1);
            ImGui::TextUnformatted(c.gameName.c_str());

            ImGui::TableSetColumnIndex(2);
            ImGui::TextColored(colors::AccentPurple, "%d carte(s)", c.cardsRemaining);

            ImGui::TableSetColumnIndex(3);
            ImGui::Text("%.1f h", c.playtimeHours);

            ImGui::TableSetColumnIndex(4);
            if (isIdle) drawBadge("EN IDLE", colors::AccentGreen);
            else if (c.blacklisted) drawBadge("IGNORE", colors::AccentRed);
            else if (c.cardsRemaining == 0) drawBadge("TERMINE", colors::TextMuted);
            else drawBadge("EN FILE", colors::SteamBlue);

            ImGui::TableSetColumnIndex(5);
            ImGui::PushID(static_cast<int>(c.appId));
            if (ImGui::SmallButton(c.blacklisted ? "REACTIVER" : "IGNORER")) {
                state.db.updateCardBlacklist(c.appId, !c.blacklisted);
                state.reloadFromDatabase();
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    endDashedCard();
}

} // namespace steamvault::ui
