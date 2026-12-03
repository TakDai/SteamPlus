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

    // Manual Dev Key / Beta Entry fields
    static bool showAddManual = false;
    static char manTitle[160] = "";
    static char manUrl[256] = "";
    static char manKey[64] = "";
    static char manEndDate[64] = "";
    static char manDesc[512] = "";
    static int manCategory = 1; // DevKeyBeta default

    ImGui::SetWindowFontScale(1.35f);
    ImGui::TextUnformatted("Veille Quotidienne : Jeux Gratuits, Giveaways, Dev Keys & Betas");
    ImGui::SetWindowFontScale(1.0f);
    ImGui::TextColored(colors::TextMuted,
        "Agregation en direct depuis GamerPower, Reddit (r/FreeGamesOnSteam, r/FreeGameFindings, r/steam_giveaway) et Steam -100%%.");
    ImGui::Spacing();

    // Top Toolbar
    ImGui::BeginDisabled(state.busyRefreshingGiveaways.load());
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14f, 0.58f, 0.32f, 1.0f));
    if (ImGui::Button("Actualiser toutes les sources", ImVec2(230, 34))) {
        app.triggerRefreshGiveaways();
    }
    ImGui::PopStyleColor();
    ImGui::EndDisabled();

    ImGui::SameLine();
    if (ImGui::Button(showAddManual ? "Fermer le formulaire" : "+ Ajouter Dev Key / Beta", ImVec2(200, 34))) {
        showAddManual = !showAddManual;
    }

    ImGui::SameLine();
    ImGui::SetNextItemWidth(220.0f);
    ImGui::InputTextWithHint("##GwSearch", "Filtrer par titre, source...", searchBuf, sizeof(searchBuf));

    ImGui::SameLine();
    const char* cats[] = {"Toutes categories", "Dev Keys / Betas", "Gratuit a vie (-100%)", "Giveaways", "DLC / Loot", "Favoris uniquement"};
    ImGui::SetNextItemWidth(185.0f);
    ImGui::Combo("##GwCat", &catFilter, cats, IM_ARRAYSIZE(cats));

    ImGui::SameLine();
    ImGui::Checkbox("Masquer recuperes", &hideClaimed);

    // Optional manual Dev Key / Beta form
    if (showAddManual) {
        ImGui::Spacing();
        ImGui::BeginChild("##AddManualGw", ImVec2(-16.0f, 165.0f), ImGuiChildFlags_Borders);
        ImGui::TextColored(colors::AccentAmber, "Referencer manuellement un don de cle (Dev Key / Beta / Giveaway)");
        ImGui::Spacing();
        ImGui::SetNextItemWidth(320.0f);
        ImGui::InputTextWithHint("##ManTitle", "Titre du jeu / beta", manTitle, sizeof(manTitle));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(220.0f);
        ImGui::InputTextWithHint("##ManKey", "Cle Steam (optionnel)", manKey, sizeof(manKey));
        ImGui::SameLine();
        const char* manCats[] = {"Gratuit a vie", "Dev Key / Beta", "Giveaway", "DLC / Loot", "Week-end gratuit"};
        ImGui::SetNextItemWidth(150.0f);
        ImGui::Combo("##ManCat", &manCategory, manCats, IM_ARRAYSIZE(manCats));

        ImGui::SetNextItemWidth(380.0f);
        ImGui::InputTextWithHint("##ManUrl", "Lien URL (Steam, Discord, Gleam, site dev...)", manUrl, sizeof(manUrl));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(180.0f);
        ImGui::InputTextWithHint("##ManEnd", "Expiration (ex: 15/12)", manEndDate, sizeof(manEndDate));

        ImGui::SetNextItemWidth(-160.0f);
        ImGui::InputTextWithHint("##ManDesc", "Notes / instructions...", manDesc, sizeof(manDesc));
        ImGui::SameLine();
        if (ImGui::Button("Enregistrer", ImVec2(140, 28)) && manTitle[0] != '\0') {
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
        ImGui::EndChild();
    }

    ImGui::Spacing();

    // Giveaways Cards List
    std::vector<GiveawayItem> items;
    {
        std::lock_guard<std::mutex> lock(state.dataMutex);
        items = state.giveawayItems;
    }

    ImGui::BeginChild("##GwFeed", ImVec2(-16.0f, -12.0f), ImGuiChildFlags_None);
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
        ImGui::PushStyleColor(ImGuiCol_ChildBg, g.claimed ? ImVec4(0.09f, 0.11f, 0.14f, 0.85f) : colors::BgCard);
        ImGui::BeginChild("##GwCard", ImVec2(0.0f, 112.0f), ImGuiChildFlags_Borders);

        // Category badge + Source + Worth + Expiry
        ImVec4 catCol = colors::SteamBlue;
        if (g.category == GiveawayCategory::DevKeyBeta) catCol = colors::AccentAmber;
        else if (g.category == GiveawayCategory::FreeToKeep) catCol = colors::AccentGreen;
        else if (g.category == GiveawayCategory::DlcLoot) catCol = colors::AccentPurple;

        drawBadge(giveawayCategoryToString(g.category), catCol);
        ImGui::SameLine();
        drawBadge(g.source.c_str(), colors::SteamCyan);
        if (!g.worth.empty() && g.worth != "N/A") {
            ImGui::SameLine();
            ImGui::TextColored(colors::AccentGreen, "Valeur: %s", g.worth.c_str());
        }
        if (!g.endDate.empty() && g.endDate != "N/A") {
            ImGui::SameLine();
            ImGui::TextColored(colors::TextMuted, "| Fin: %s", g.endDate.c_str());
        }
        if (g.claimed) {
            ImGui::SameLine();
            drawBadge("RECUPERE", colors::AccentGreen);
        }

        // Title
        ImGui::SetWindowFontScale(1.12f);
        ImGui::TextUnformatted(g.title.c_str());
        ImGui::SetWindowFontScale(1.0f);

        if (!g.description.empty()) {
            ImGui::TextColored(colors::TextMuted, "%s", g.description.c_str());
        }

        // Action Buttons Row
        ImGui::Spacing();
        if (!g.url.empty() && ImGui::SmallButton("Ouvrir l'offre")) {
            app.openUrlInBrowser(g.url);
        }
        if (!g.keyCode.empty()) {
            ImGui::SameLine();
            if (ImGui::SmallButton("Activer la cle sur Steam")) {
                app.triggerRedeemKeys(g.keyCode, g.title);
            }
        }
        ImGui::SameLine();
        if (ImGui::SmallButton(g.claimed ? "Marquer non recupere" : "Marquer recupere")) {
            state.db.updateGiveawayFlags(g.id, !g.claimed, g.bookmarked, g.hidden);
            state.reloadFromDatabase();
        }
        ImGui::SameLine();
        if (ImGui::SmallButton(g.bookmarked ? "Retirer favori" : "Favori")) {
            state.db.updateGiveawayFlags(g.id, g.claimed, !g.bookmarked, g.hidden);
            state.reloadFromDatabase();
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Masquer")) {
            state.db.updateGiveawayFlags(g.id, g.claimed, g.bookmarked, true);
            state.reloadFromDatabase();
        }

        ImGui::EndChild();
        ImGui::PopStyleColor();
        ImGui::PopID();
        ImGui::Spacing();
    }

    if (shown == 0) {
        ImGui::TextColored(colors::TextMuted,
            "Aucune offre a afficher. Clique sur 'Actualiser toutes les sources' pour recuperer les offres du jour.");
    }
    ImGui::EndChild();
}

} // namespace steamvault::ui
