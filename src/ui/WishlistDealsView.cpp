#include "ui/AppUI.hpp"
#include "ui/Theme.hpp"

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

void renderWishlistDealsView(AppState& state, AppUI& app) {
    static char searchBuf[128] = "";
    static int sourceFilter = 0; // 0=All, 1=My Wishlist, 2=Top Steam Deals, 3=Historical Lows
    static int minDiscount = 0;

    if (fonts().title) ImGui::PushFont(fonts().title);
    ImGui::TextColored(colors::TextPrimary, "W I S H L I S T   S T E A M   &   R A D A R   P R O M O S");
    if (fonts().title) ImGui::PopFont();
    ImGui::TextColored(colors::TextMuted,
        "Suivi automatique de ta Liste de souhaits Steam et des meilleures baisses historiques (CheapShark API).");
    drawDashedSeparator();
    ImGui::Spacing();

    // Top controls
    ImGui::BeginDisabled(state.busyRefreshingWishlist.load());
    if (drawNavPill("Actualiser Wishlist & Promos", true, ImVec2(255, 34))) {
        app.triggerRefreshWishlist();
    }
    ImGui::EndDisabled();

    ImGui::SameLine();
    ImGui::SetNextItemWidth(220.0f);
    ImGui::InputTextWithHint("##DealSearch", "Rechercher un jeu...", searchBuf, sizeof(searchBuf));

    ImGui::SameLine();
    const char* sources[] = {"Tout afficher", "Ma Wishlist Steam", "Top Deals Steam", "Plus bas historiques"};
    ImGui::SetNextItemWidth(185.0f);
    ImGui::Combo("##DealSource", &sourceFilter, sources, IM_ARRAYSIZE(sources));

    ImGui::SameLine();
    ImGui::SetNextItemWidth(135.0f);
    ImGui::SliderInt("Remise >=", &minDiscount, 0, 100, "-%d%%");

    ImGui::Spacing();

    std::vector<WishlistDealItem> deals;
    {
        std::lock_guard<std::mutex> lock(state.dataMutex);
        deals = state.wishlistDeals;
    }

    int wishlistCount = 0;
    int histLowCount = 0;
    int over75Count = 0;
    for (const auto& d : deals) {
        if (d.source == "SteamWishlist") wishlistCount++;
        if (d.isHistoricalLow) histLowCount++;
        if (d.savingsPercent >= 75) over75Count++;
    }

    // KPI Row
    float availW = ImGui::GetContentRegionAvail().x - 20.0f;
    float cardW = (availW - 24.0f) / 3.0f;

    char b1[64], s1[64];
    std::snprintf(b1, sizeof(b1), "%zu suivis", deals.size());
    std::snprintf(s1, sizeof(s1), "%d dans ta Wishlist Steam", wishlistCount);
    drawMetricCard("##wl_tot", "JEUX RADAR", b1, s1, colors::SteamBlue, cardW);

    ImGui::SameLine();
    char b2[64], s2[64];
    std::snprintf(b2, sizeof(b2), "%d records", histLowCount);
    std::snprintf(s2, sizeof(s2), "Prix plancher / Note >= 9.5");
    drawMetricCard("##wl_low", "RECORDS DE PRIX", b2, s2, colors::AccentGreen, cardW);

    ImGui::SameLine();
    char b3[64], s3[64];
    std::snprintf(b3, sizeof(b3), "%d offres", over75Count);
    std::snprintf(s3, sizeof(s3), "Reductions de -75%% a -100%%");
    drawMetricCard("##wl_big", "MEGA PROMOS", b3, s3, colors::AccentAmber, cardW);

    ImGui::Spacing();

    // Deals Table with Game Capsule Artwork!
    beginDashedCard("##WishlistTableCard", ImVec2(-20.0f, -14.0f), false);
    if (ImGui::BeginTable("##WishlistTable", 7,
                          ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                          ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable)) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("APERCU", ImGuiTableColumnFlags_WidthFixed, 96.0f);
        ImGui::TableSetupColumn("JEU", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("SOURCE", ImGuiTableColumnFlags_WidthFixed, 125.0f);
        ImGui::TableSetupColumn("REMISE", ImGuiTableColumnFlags_WidthFixed, 95.0f);
        ImGui::TableSetupColumn("PRIX ACTUEL", ImGuiTableColumnFlags_WidthFixed, 120.0f);
        ImGui::TableSetupColumn("AVIS / SCORE", ImGuiTableColumnFlags_WidthFixed, 115.0f);
        ImGui::TableSetupColumn("ACTION", ImGuiTableColumnFlags_WidthFixed, 145.0f);
        ImGui::TableHeadersRow();

        for (const auto& d : deals) {
            if (sourceFilter == 1 && d.source != "SteamWishlist") continue;
            if (sourceFilter == 2 && d.source != "CheapShark") continue;
            if (sourceFilter == 3 && !d.isHistoricalLow) continue;
            if (d.savingsPercent < minDiscount) continue;
            if (searchBuf[0] != '\0' && !icontains(d.title, searchBuf)) continue;

            ImGui::TableNextRow(ImGuiTableRowFlags_None, 38.0f);

            ImGui::TableSetColumnIndex(0);
            if (state.textures) {
                ImTextureID tex = state.textures->getAppCapsule(d.appId);
                if (tex != 0) {
                    ImGui::Image(tex, ImVec2(84.0f, 32.0f));
                } else {
                    ImGui::TextColored(colors::TextMuted, "#%u", d.appId);
                }
            }

            ImGui::TableSetColumnIndex(1);
            if (fonts().bold) ImGui::PushFont(fonts().bold);
            ImGui::TextUnformatted(d.title.c_str());
            if (fonts().bold) ImGui::PopFont();
            if (d.isHistoricalLow) {
                ImGui::SameLine();
                drawBadge("TOP DEAL", colors::AccentAmber);
            }

            ImGui::TableSetColumnIndex(2);
            drawBadge(d.source == "SteamWishlist" ? "WISHLIST" : "STEAM DEAL",
                      d.source == "SteamWishlist" ? colors::AccentPurple : colors::SteamCyan);

            ImGui::TableSetColumnIndex(3);
            if (d.savingsPercent > 0) {
                char pct[32];
                std::snprintf(pct, sizeof(pct), "-%d%%", d.savingsPercent);
                drawBadge(pct, d.savingsPercent >= 75 ? colors::AccentGreen : colors::SteamBlue);
            } else {
                ImGui::TextColored(colors::TextMuted, "0%%");
            }

            ImGui::TableSetColumnIndex(4);
            if (d.isFree100Off) {
                ImGui::TextColored(colors::AccentGreen, "GRATUIT");
            } else if (d.salePriceEur > 0.0) {
                ImGui::TextColored(colors::AccentGreen, "%.2f EUR", d.salePriceEur);
                if (d.normalPriceEur > d.salePriceEur) {
                    ImGui::SameLine();
                    ImGui::TextColored(colors::TextMuted, "(%.0f)", d.normalPriceEur);
                }
            } else {
                ImGui::TextColored(colors::TextMuted, "-");
            }

            ImGui::TableSetColumnIndex(5);
            if (d.steamRatingPercent > 0) {
                ImGui::Text("%d%% pos.", d.steamRatingPercent);
            } else if (d.metacriticScore > 0) {
                ImGui::Text("Meta %d", d.metacriticScore);
            } else {
                ImGui::TextColored(colors::TextMuted, "-");
            }

            ImGui::TableSetColumnIndex(6);
            ImGui::PushID(static_cast<int>(d.appId));
            if (ImGui::SmallButton("STORE ↗")) {
                app.openUrlInBrowser("https://store.steampowered.com/app/" + std::to_string(d.appId) + "/");
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("STEAMDB")) {
                app.openUrlInBrowser("https://steamdb.info/app/" + std::to_string(d.appId) + "/");
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    endDashedCard();
}

} // namespace steamvault::ui
