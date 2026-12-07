#include "ui/AppUI.hpp"
#include "core/Logger.hpp"
#include "ui/Theme.hpp"
#include "ui/Toast.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <imgui.h>
#include <string>
#include <vector>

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

void renderAchievementsView(AppState& state, AppUI& app) {
    static char gameSearchBuf[128] = "";
    static char achSearchBuf[128] = "";
    static int gameFilterMode = 0; // 0=All, 1=Incomplete (<100%), 2=Perfect (100%)
    static uint32_t selectedAppId = 0;
    static std::string selectedGameName;

    if (fonts().title) ImGui::PushFont(fonts().title);
    ImGui::TextColored(colors::TextPrimary, "C O M P L E T E U R   D E   S U C C E S   A U T O   &   M A S S E");
    if (fonts().title) ImGui::PopFont();
    ImGui::TextColored(colors::TextMuted,
        "Deblocage selectif (facon SAM) ou completion 100%% automatique de masse sur toute ta bibliotheque (avec protection VAC).");
    drawDashedSeparator();
    ImGui::Spacing();

    std::vector<OwnedGame> games;
    std::vector<AchievementItem> currentAchs;
    {
        std::lock_guard<std::mutex> lock(state.dataMutex);
        games = state.ownedGames;
        currentAchs = state.inspectedAchievements;
    }

    auto massProg = state.achievements->getProgress();

    // =========================================================================
    // TOP MASS COMPLETION BAR
    // =========================================================================
    beginDashedCard("##MassAchTopCard", ImVec2(-20.0f, massProg.running || massProg.processedGames > 0 ? 128.0f : 96.0f), false);
    ImGui::Indent(14.0f);
    ImGui::Spacing();

    drawSectionHeading("Completion 100% Automatique de Masse", colors::AccentPurple);
    ImGui::Spacing();

    if (!massProg.running) {
        if (drawNavPill("Completer TOUTE la Bibliotheque (100%)", true, ImVec2(315, 34))) {
            if (games.empty()) {
                ToastManager::instance().push(ToastKind::Warning, "Bibliotheque vide",
                                              "Synchronise tes jeux Steam ou active le Mode Demo d'abord.");
            } else {
                ToastManager::instance().push(ToastKind::Info, "Completion de masse",
                                              "Demarrage du deblocage automatique 100%...");
                state.achievements->startMassUnlock(games, state.config, [&state]() {
                    state.reloadFromDatabase();
                });
            }
        }
    } else {
        if (drawNavPill("Arreter la Completion de Masse", true, ImVec2(275, 34))) {
            state.achievements->stopMassUnlock();
            ToastManager::instance().push(ToastKind::Warning, "Completion interrompue", "Arret demande par l'utilisateur.");
        }
    }

    ImGui::SameLine();
    if (ImGui::Checkbox("Exclure automatiquement les jeux multi proteges VAC (CS2, Dota 2, TF2, Rust...)",
                        &state.config.skipProtectedVacGames)) {
        state.config.save("config.json");
    }

    if (massProg.running || massProg.processedGames > 0) {
        ImGui::Spacing();
        float frac = (massProg.totalGames > 0)
            ? static_cast<float>(massProg.processedGames) / static_cast<float>(massProg.totalGames)
            : 0.0f;
        char ov[180];
        std::snprintf(ov, sizeof(ov), "MASSE : %d / %d JEUX  •  %d REUSSIS  •  %d SUCCES DEBLOQUES",
                      massProg.processedGames, massProg.totalGames,
                      massProg.succeededGames, massProg.totalAchievementsUnlocked);
        ImGui::ProgressBar(frac, ImVec2(-18.0f, 22.0f), ov);

        if (massProg.running && !massProg.currentGameName.empty()) {
            ImGui::TextColored(colors::SteamCyan, "Jeu en cours : %s (AppID %u)",
                               massProg.currentGameName.c_str(), massProg.currentAppId);
        } else if (!massProg.lastError.empty()) {
            ImGui::TextColored(colors::AccentAmber, "Note : %s", massProg.lastError.c_str());
        }
    }

    ImGui::Unindent(14.0f);
    endDashedCard();

    ImGui::Spacing();

    // =========================================================================
    // MASTER / DETAIL SPLIT VIEW (Left: Games List | Right: Achievements Inspector)
    // =========================================================================
    float totalW = ImGui::GetContentRegionAvail().x - 20.0f;
    float leftW = std::max(340.0f, totalW * 0.37f);
    float rightW = totalW - leftW - 14.0f;

    // ---------------- LEFT PANEL: GAMES LIST ----------------
    beginDashedCard("##AchGamesList", ImVec2(leftW, -14.0f), false);
    ImGui::Indent(12.0f);
    ImGui::Spacing();
    drawSectionHeading("Selectionner un Jeu", colors::SteamBlue);

    ImGui::SetNextItemWidth(-14.0f);
    ImGui::InputTextWithHint("##AchGameSearch", "Filtrer par nom ou AppID...", gameSearchBuf, sizeof(gameSearchBuf));

    const char* gModes[] = {"Tous les jeux", "Incomplets (<100%)", "Parfaits (100%)"};
    ImGui::SetNextItemWidth(-14.0f);
    ImGui::Combo("##AchGameMode", &gameFilterMode, gModes, IM_ARRAYSIZE(gModes));
    ImGui::Spacing();

    std::vector<const OwnedGame*> filteredGames;
    for (const auto& g : games) {
        if (gameFilterMode == 1 && g.achievementsTotal > 0 && g.achievementsUnlocked >= g.achievementsTotal) continue;
        if (gameFilterMode == 2 && (g.achievementsTotal == 0 || g.achievementsUnlocked < g.achievementsTotal)) continue;
        if (gameSearchBuf[0] != '\0' && !icontains(g.name, gameSearchBuf) &&
            std::to_string(g.appId).find(gameSearchBuf) == std::string::npos) {
            continue;
        }
        filteredGames.push_back(&g);
    }

    if (ImGui::BeginTable("##AchGamesTable", 3,
                          ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_ScrollY)) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("VIGNETTE", ImGuiTableColumnFlags_WidthFixed, 68.0f);
        ImGui::TableSetupColumn("JEU", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("ETAT", ImGuiTableColumnFlags_WidthFixed, 76.0f);
        ImGui::TableHeadersRow();

        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(filteredGames.size()));
        while (clipper.Step()) {
            for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
                const OwnedGame& g = *filteredGames[row];
                bool isSel = (selectedAppId == g.appId);
                ImGui::TableNextRow(ImGuiTableRowFlags_None, 32.0f);

                ImGui::TableSetColumnIndex(0);
                if (state.textures) {
                    ImTextureID tex = state.textures->getAppCapsule(g.appId);
                    if (tex != 0) ImGui::Image(tex, ImVec2(62.0f, 24.0f));
                    else ImGui::TextColored(colors::TextMuted, "#%u", g.appId);
                }

                ImGui::TableSetColumnIndex(1);
                ImGui::PushID(static_cast<int>(g.appId));
                if (ImGui::Selectable(g.name.c_str(), isSel, ImGuiSelectableFlags_SpanAllColumns)) {
                    selectedAppId = g.appId;
                    selectedGameName = g.name;
                    app.triggerLoadGameAchievements(g.appId);
                }
                ImGui::PopID();

                ImGui::TableSetColumnIndex(2);
                if (AchievementManager::isKnownVacProtectedGame(g.appId)) {
                    drawBadge("VAC", colors::AccentAmber);
                } else if (g.achievementsTotal > 0) {
                    char pctBuf[24];
                    std::snprintf(pctBuf, sizeof(pctBuf), "%.0f%%", g.completionPercent());
                    ImVec4 col = (g.achievementsUnlocked >= g.achievementsTotal) ? colors::AccentGreen : colors::SteamBlue;
                    drawBadge(pctBuf, col);
                } else {
                    ImGui::TextColored(colors::TextMuted, "-");
                }
            }
        }
        ImGui::EndTable();
    }

    ImGui::Unindent(12.0f);
    endDashedCard();

    ImGui::SameLine(0.0f, 14.0f);

    // ---------------- RIGHT PANEL: ACHIEVEMENT INSPECTOR ----------------
    beginDashedCard("##AchInspectorPanel", ImVec2(rightW, -14.0f), false);
    ImGui::Indent(14.0f);
    ImGui::Spacing();

    if (selectedAppId == 0) {
        drawSectionHeading("Inspecteur & Debloqueur Selectif (SAM)", colors::AccentGreen);
        ImGui::Spacing();
        ImGui::TextColored(colors::TextMuted,
            "Clique sur un jeu dans la colonne de gauche pour inspecter tous ses succes Steam, voir leur rarete mondiale et les debloquer a l'unite ou a 100%%.");
    } else {
        std::string head = selectedGameName + "  (AppID " + std::to_string(selectedAppId) + ")";
        drawSectionHeading(head.c_str(), colors::AccentGreen);

        if (AchievementManager::isKnownVacProtectedGame(selectedAppId)) {
            ImGui::TextColored(colors::AccentAmber,
                "Attention : ce titre utilise Valve Anti-Cheat (VAC). Il est automatiquement exclu du mode de masse par securite.");
        }

        ImGui::Spacing();

        ImGui::BeginDisabled(state.busyLoadingAchievements.load());
        if (drawNavPill("Tout Debloquer (100%)", true, ImVec2(205, 32))) {
            app.triggerUnlockGameAchievements(selectedAppId, {}, true, false);
        }
        ImGui::SameLine();

        // Collect selected checkboxes
        std::vector<std::string> checkedIds;
        for (const auto& a : currentAchs) {
            if (!a.achieved && a.selected) checkedIds.push_back(a.apiName);
        }

        char selLabel[64];
        std::snprintf(selLabel, sizeof(selLabel), "Debloquer Selection (%zu)", checkedIds.size());
        ImGui::BeginDisabled(checkedIds.empty());
        if (drawNavPill(selLabel, false, ImVec2(220, 32))) {
            app.triggerUnlockGameAchievements(selectedAppId, checkedIds, false, false);
        }
        ImGui::EndDisabled();

        ImGui::SameLine();
        if (drawNavPill("Reinitialiser", false, ImVec2(140, 32))) {
            app.triggerUnlockGameAchievements(selectedAppId, {}, false, true);
        }
        ImGui::EndDisabled();

        ImGui::Spacing();
        ImGui::SetNextItemWidth(250.0f);
        ImGui::InputTextWithHint("##AchItemSearch", "Filtrer un succes...", achSearchBuf, sizeof(achSearchBuf));
        ImGui::SameLine();
        if (ImGui::SmallButton("TOUT COCHER")) {
            std::lock_guard<std::mutex> lock(state.dataMutex);
            for (auto& a : state.inspectedAchievements) {
                if (!a.achieved) a.selected = true;
            }
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("TOUT DECOCHER")) {
            std::lock_guard<std::mutex> lock(state.dataMutex);
            for (auto& a : state.inspectedAchievements) a.selected = false;
        }

        ImGui::Spacing();

        if (state.busyLoadingAchievements.load()) {
            ImGui::TextColored(colors::SteamCyan, "Chargement du schema et des succes Steam en cours...");
        } else if (ImGui::BeginTable("##AchDetailsTable", 4,
                                     ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                                     ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable)) {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("SEL", ImGuiTableColumnFlags_WidthFixed, 42.0f);
            ImGui::TableSetupColumn("SUCCES & DESCRIPTION", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("RARETE", ImGuiTableColumnFlags_WidthFixed, 82.0f);
            ImGui::TableSetupColumn("ETAT", ImGuiTableColumnFlags_WidthFixed, 108.0f);
            ImGui::TableHeadersRow();

            std::lock_guard<std::mutex> lock(state.dataMutex);
            for (size_t i = 0; i < state.inspectedAchievements.size(); ++i) {
                auto& a = state.inspectedAchievements[i];
                if (achSearchBuf[0] != '\0' &&
                    !icontains(a.displayName, achSearchBuf) &&
                    !icontains(a.description, achSearchBuf) &&
                    !icontains(a.apiName, achSearchBuf)) {
                    continue;
                }

                ImGui::TableNextRow();
                ImGui::PushID(static_cast<int>(i));

                ImGui::TableSetColumnIndex(0);
                ImGui::BeginDisabled(a.achieved);
                ImGui::Checkbox("##sel", &a.selected);
                ImGui::EndDisabled();

                ImGui::TableSetColumnIndex(1);
                if (fonts().bold) ImGui::PushFont(fonts().bold);
                ImGui::TextColored(a.achieved ? colors::AccentGreen : colors::TextPrimary, "%s", a.displayName.c_str());
                if (fonts().bold) ImGui::PopFont();
                if (!a.description.empty()) {
                    ImGui::TextColored(colors::TextMuted, "%s", a.description.c_str());
                } else {
                    ImGui::TextColored(colors::TextMuted, "ID: %s", a.apiName.c_str());
                }

                ImGui::TableSetColumnIndex(2);
                ImVec4 rarCol = (a.globalPercent < 10.0) ? colors::AccentAmber : colors::TextMuted;
                ImGui::TextColored(rarCol, "%.1f%%", a.globalPercent);

                ImGui::TableSetColumnIndex(3);
                if (a.achieved) {
                    drawBadge("DEBLOQUE", colors::AccentGreen);
                } else {
                    drawBadge("VERROUILLE", colors::SteamBlue);
                }

                ImGui::PopID();
            }
            ImGui::EndTable();
        }
    }

    ImGui::Unindent(14.0f);
    endDashedCard();
}

} // namespace steamvault::ui
