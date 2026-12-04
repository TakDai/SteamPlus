#include "ui/AppUI.hpp"
#include "ui/Theme.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <imgui.h>
#include <string>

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

void renderGiveawaysView(AppState& state, AppUI& app) {
    static char searchBuf[128] = "";
    static int catFilter = 0; // 0=All, 1=DevKey/Beta, 2=FreeToKeep, 3=Giveaway, 4=DLC, 5=Favoris
    static bool hideClaimed = false;

    static bool showAddManual = false;
    static char manTitle[160] = "";
    static char manUrl[256] = "";
    static char manKey[64] = "";
    static char manEndDate[64] = "";
    static char manDesc[512] = "";
    static int manCategory = 1;

    if (fonts().title) ImGui::PushFont(fonts().title);
    ImGui::TextColored(colors::TextPrimary, "G I V E A W A Y S ,   D E V   K E Y S   &   B E T A S");
    if (fonts().title) ImGui::PopFont();
    ImGui::TextColored(colors::TextMuted,
        "Veille quotidienne multi-sources : GamerPower, Reddit (FreeGamesOnSteam, FreeGameFindings) & Steam -100%%.");
    drawDashedSeparator();
    ImGui::Spacing();

    ImGui::BeginDisabled(state.busyRefreshingGiveaways.load());
    if (drawNavPill("Actualiser les sources", true, ImVec2(220, 34))) {
        app.triggerRefreshGiveaways();
    }
    ImGui::EndDisabled();

    ImGui::SameLine();
    if (drawNavPill(showAddManual ? "Fermer formulaire" : "+ Dev Key / Beta", false, ImVec2(185, 34))) {
        showAddManual = !showAddManual;
    }

    ImGui::SameLine();
    ImGui::SetNextItemWidth(210.0f);
    ImGui::InputTextWithHint("##GwSearch", "Filtrer titre, source...", searchBuf, sizeof(searchBuf));

    ImGui::SameLine();
    const char* cats[] = {"Toutes categories", "Dev Keys / Betas", "Gratuit a vie (-100%)", "Giveaways", "DLC / Loot", "Favoris uniquement"};
    ImGui::SetNextItemWidth(185.0f);
    ImGui::Combo("##GwCat", &catFilter, cats, IM_ARRAYSIZE(cats));

    ImGui::SameLine();
    ImGui::Checkbox("Masquer recuperes", &hideClaimed);

    if (showAddManual) {
        ImGui::Spacing();
        beginDashedCard("##AddManualGw", ImVec2(-20.0f, 175.0f), false);
        ImGui::Indent(14.0f);
        ImGui::Spacing();
        drawSectionHeading("Referencer un don de cle (Dev Key / Beta / Giveaway)", colors::AccentAmber);
        ImGui::Spacing();

        ImGui::SetNextItemWidth(310.0f);
        ImGui::InputTextWithHint("##ManTitle", "Titre du jeu / beta", manTitle, sizeof(manTitle));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(210.0f);
        ImGui::InputTextWithHint("##ManKey", "Cle Steam (optionnel)", manKey, sizeof(manKey));
        ImGui::SameLine();
        const char* manCats[] = {"Gratuit a vie", "Dev Key / Beta", "Giveaway", "DLC / Loot", "Week-end gratuit"};
        ImGui::SetNextItemWidth(150.0f);
        ImGui::Combo("##ManCat", &manCategory, manCats, IM_ARRAYSIZE(manCats));

        ImGui::SetNextItemWidth(380.0f);
        ImGui::InputTextWithHint("##ManUrl", "Lien URL (Steam, Discord, Gleam, site dev...)", manUrl, sizeof(manUrl));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(175.0f);
        ImGui::InputTextWithHint("##ManEnd", "Expiration", manEndDate, sizeof(manEndDate));

        ImGui::SetNextItemWidth(-175.0f);
        ImGui::InputTextWithHint("##ManDesc", "Notes / instructions...", manDesc, sizeof(manDesc));
        ImGui::SameLine();
        if (drawNavPill("Enregistrer", true, ImVec2(150, 30)) && manTitle[0] != '\0') {
            GiveawayItem item;
            auto now = std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::system_clock::now().time_since_epoch()).count();
            item.id = "manual_" + std::to_string(now);
            item.title = manTitle;
            item.description = manDesc;
            item.url = manUrl;
            item.keyCode = manKey;
            item.endDate = manEndDate[0] ? manEndDate : "N/A";
            item.source = "Manuel";
            item.platform = "Steam";
            item.category = static_cast<GiveawayCategory>(manCategory);
            item.worth = (manCategory == 1) ? "Dev/Beta" : "Gratuit";
            item.discoveredAt = now;
            item.bookmarked = true;

            state.db.upsertGiveaways({item});
            state.reloadFromDatabase();
            manTitle[0] = manUrl[0] = manKey[0] = manEndDate[0] = manDesc[0] = '\0';
            showAddManual = false;
        }
        ImGui::Unindent(14.0f);
        endDashedCard();
    }

    ImGui::Spacing();

    std::vector<GiveawayItem> items;
    {
        std::lock_guard<std::mutex> lock(state.dataMutex);
        items = state.giveawayItems;
    }

    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
    ImGui::BeginChild("##GwFeed", ImVec2(-20.0f, -14.0f), ImGuiChildFlags_None);
    int shown = 0;
    for (const auto& g : items) {
        if (hideClaimed && g.claimed) continue;
        if (catFilter == 1 && g.category != GiveawayCategory::DevKeyBeta) continue;
        if (catFilter == 2 && g.category != GiveawayCategory::FreeToKeep) continue;
        if (catFilter == 3 && g.category != GiveawayCategory::Giveaway) continue;
        if (catFilter == 4 && g.category != GiveawayCategory::DlcLoot) continue;
        if (catFilter == 5 && !g.bookmarked) continue;
        if (searchBuf[0] != '\0' && !icontains(g.title, searchBuf) && !icontains(g.source, searchBuf) && !icontains(g.description, searchBuf)) {
            continue;
        }

        shown++;
        ImGui::PushID(g.id.c_str());

        // SEEWORLD Project Showcase Card (12px radius, 2px dashed -> solid on hover!)
        beginDashedCard("##GwCard", ImVec2(0.0f, 118.0f), true);
        ImGui::Indent(14.0f);
        ImGui::Spacing();

        ImVec4 catCol = colors::SteamBlue;
        if (g.category == GiveawayCategory::DevKeyBeta) catCol = colors::AccentAmber;
        else if (g.category == GiveawayCategory::FreeToKeep) catCol = colors::AccentGreen;
        else if (g.category == GiveawayCategory::DlcLoot) catCol = colors::AccentPurple;

        drawBadge(giveawayCategoryToString(g.category), catCol);
        ImGui::SameLine();
        drawBadge(g.source.c_str(), colors::SteamCyan);
        if (!g.worth.empty() && g.worth != "N/A") {
            ImGui::SameLine();
            ImGui::TextColored(colors::AccentGreen, "•  %s", g.worth.c_str());
        }
        if (!g.endDate.empty() && g.endDate != "N/A") {
            ImGui::SameLine();
            ImGui::TextColored(colors::TextMuted, "•  Fin: %s", g.endDate.c_str());
        }
        if (g.claimed) {
            ImGui::SameLine();
            drawBadge("RECUPERE", colors::AccentGreen);
        }

        if (fonts().bold) ImGui::PushFont(fonts().bold);
        ImGui::TextColored(colors::TextPrimary, "%s", g.title.c_str());
        if (fonts().bold) ImGui::PopFont();

        if (!g.description.empty()) {
            ImGui::TextColored(colors::TextMuted, "%s", g.description.c_str());
        }

        ImGui::Spacing();
        if (!g.url.empty() && ImGui::SmallButton("OUVRIR L'OFFRE ↗")) {
            app.openUrlInBrowser(g.url);
        }
        if (!g.keyCode.empty()) {
            ImGui::SameLine();
            if (ImGui::SmallButton("ACTIVER LA CLE")) {
                app.triggerRedeemKeys(g.keyCode, g.title);
            }
        }
        ImGui::SameLine();
        if (ImGui::SmallButton(g.claimed ? "NON RECUPERE" : "MARQUER RECUPERE")) {
            state.db.updateGiveawayFlags(g.id, !g.claimed, g.bookmarked, g.hidden);
            state.reloadFromDatabase();
        }
        ImGui::SameLine();
        if (ImGui::SmallButton(g.bookmarked ? "RETIRER FAVORI" : "FAVORI")) {
            state.db.updateGiveawayFlags(g.id, g.claimed, !g.bookmarked, g.hidden);
            state.reloadFromDatabase();
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("MASQUER")) {
            state.db.updateGiveawayFlags(g.id, g.claimed, g.bookmarked, true);
            state.reloadFromDatabase();
        }

        ImGui::Unindent(14.0f);
        endDashedCard();
        ImGui::PopID();
        ImGui::Spacing();
    }

    if (shown == 0) {
        ImGui::TextColored(colors::TextMuted,
            "Aucune offre a afficher. Clique sur 'Actualiser les sources' pour recuperer les offres du jour.");
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
}

} // namespace steamvault::ui
