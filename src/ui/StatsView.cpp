#include "ui/AppUI.hpp"
#include "core/Logger.hpp"
#include "stats/LibraryAnalyzer.hpp"
#include "ui/Theme.hpp"

#include <algorithm>
#include <cstdio>
#include <imgui.h>
#include <implot.h>
#include <string>
#include <vector>

namespace steamvault::ui {

void renderStatsView(AppState& state, AppUI& app) {
    static LibraryFilter filter;
    static char searchBuf[128] = "";
    static int selectedGenreIdx = 0;
    static int selectedCatIdx = 0;
    static float minHrs = 0.0f;
    static float maxHrs = 5000.0f;
    static float minCompletion = 0.0f;
    static int sortIdx = 1; // Playtime
    static int azIdx = 0;

    std::vector<OwnedGame> allGames;
    {
        std::lock_guard<std::mutex> lock(state.dataMutex);
        allGames = state.ownedGames;
    }

    auto genres = LibraryAnalyzer::extractAllGenres(allGames);
    auto categories = LibraryAnalyzer::extractAllCategories(allGames);

    filter.searchText = searchBuf;
    filter.genreFilter = (selectedGenreIdx > 0 && selectedGenreIdx <= static_cast<int>(genres.size()))
        ? genres[selectedGenreIdx - 1] : "";
    filter.categoryFilter = (selectedCatIdx > 0 && selectedCatIdx <= static_cast<int>(categories.size()))
        ? categories[selectedCatIdx - 1] : "";
    filter.minHours = static_cast<double>(minHrs);
    filter.maxHours = static_cast<double>(maxHrs);
    filter.minCompletionPct = static_cast<double>(minCompletion);
    filter.sortBy = static_cast<LibrarySortColumn>(sortIdx);

    auto filtered = LibraryAnalyzer::applyFilter(allGames, filter);
    auto stats = LibraryAnalyzer::computeStats(filtered);

    if (fonts().title) ImGui::PushFont(fonts().title);
    ImGui::TextColored(colors::TextPrimary, "STATISTIQUES UTILISATEUR & FILTRES");
    if (fonts().title) ImGui::PopFont();
    ImGui::TextColored(colors::TextMuted, "Analyse granulaire de ta bibliotheque Steam, rentabilite, indice de Gini, succes & backlog.");
    drawDashedSeparator();
    ImGui::Spacing();

    // Action Bar (SEEWORLD 15px pills)
    if (drawNavPill("Sync Bibliotheque", false, ImVec2(175, 32))) {
        app.triggerSyncLibrary(false);
    }
    ImGui::SameLine();
    if (drawNavPill("Enrichir Metadonnees & Succes", true, ImVec2(265, 32))) {
        app.triggerSyncLibrary(true);
    }
    ImGui::SameLine();
    if (drawNavPill("Export CSV", false, ImVec2(125, 32))) {
        if (LibraryAnalyzer::exportToCsv(filtered, "steamvault_stats.csv")) {
            Logger::instance().success("Export", "Exporte vers steamvault_stats.csv");
        }
    }
    ImGui::SameLine();
    if (drawNavPill("Export JSON", false, ImVec2(130, 32))) {
        if (LibraryAnalyzer::exportToJson(filtered, stats, "steamvault_stats.json")) {
            Logger::instance().success("Export", "Exporte vers steamvault_stats.json");
        }
    }
    ImGui::SameLine();
    if (drawNavPill("Roulette Backlog", false, ImVec2(165, 32))) {
        state.showBacklogRouletteModal = true;
    }
    ImGui::SameLine();
    if (drawNavPill("Reset Filtres", false, ImVec2(135, 32))) {
        filter = LibraryFilter{};
        searchBuf[0] = '\0';
        selectedGenreIdx = 0;
        selectedCatIdx = 0;
        minHrs = 0.0f;
        maxHrs = 5000.0f;
        minCompletion = 0.0f;
        sortIdx = 1;
        azIdx = 0;
    }

    ImGui::Spacing();

    // Advanced Filter Bar (SEEWORLD 2px dashed card)
    beginDashedCard("##StatsFilters", ImVec2(-20.0f, 128.0f), false);
    ImGui::Indent(14.0f);
    ImGui::Spacing();

    ImGui::SetNextItemWidth(210.0f);
    ImGui::InputTextWithHint("##LibSearch", "Nom, studio, AppID...", searchBuf, sizeof(searchBuf));

    ImGui::SameLine();
    ImGui::SetNextItemWidth(155.0f);
    if (ImGui::BeginCombo("Genre", selectedGenreIdx == 0 ? "Tous les genres" : genres[selectedGenreIdx - 1].c_str())) {
        if (ImGui::Selectable("Tous les genres", selectedGenreIdx == 0)) selectedGenreIdx = 0;
        for (int i = 0; i < static_cast<int>(genres.size()); ++i) {
            if (ImGui::Selectable(genres[i].c_str(), selectedGenreIdx == i + 1)) selectedGenreIdx = i + 1;
        }
        ImGui::EndCombo();
    }

    ImGui::SameLine();
    ImGui::SetNextItemWidth(175.0f);
    if (ImGui::BeginCombo("Categorie", selectedCatIdx == 0 ? "Toutes" : categories[selectedCatIdx - 1].c_str())) {
        if (ImGui::Selectable("Toutes", selectedCatIdx == 0)) selectedCatIdx = 0;
        for (int i = 0; i < static_cast<int>(categories.size()); ++i) {
            if (ImGui::Selectable(categories[i].c_str(), selectedCatIdx == i + 1)) selectedCatIdx = i + 1;
        }
        ImGui::EndCombo();
    }

    ImGui::SameLine();
    const char* sortCols[] = {"Nom", "Temps de jeu", "Prix", "Cout / Heure", "Succes %", "Metacritic", "Annee"};
    ImGui::SetNextItemWidth(135.0f);
    ImGui::Combo("Tri", &sortIdx, sortCols, IM_ARRAYSIZE(sortCols));
    ImGui::SameLine();
    ImGui::Checkbox("Desc", &filter.sortDescending);

    ImGui::SameLine();
    static const char* kAzBuckets[] = {
        "Toutes (A-Z)", "0-9",
        "A","B","C","D","E","F","G","H","I","J","K","L","M",
        "N","O","P","Q","R","S","T","U","V","W","X","Y","Z",
        "DEMOS"
    };
    ImGui::SetNextItemWidth(115.0f);
    if (ImGui::Combo("Lettre", &azIdx, kAzBuckets, IM_ARRAYSIZE(kAzBuckets))) {
        filter.alphabetBucket = (azIdx == 0) ? "" : kAzBuckets[azIdx];
    }

    // Row 2
    ImGui::SetNextItemWidth(90.0f);
    ImGui::DragFloat("Min h", &minHrs, 1.0f, 0.0f, 5000.0f, "%.0fh");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(90.0f);
    ImGui::DragFloat("Max h", &maxHrs, 1.0f, 0.0f, 50000.0f, "%.0fh");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(100.0f);
    ImGui::SliderInt("Metacritic >=", &filter.minMetacritic, 0, 100);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(100.0f);
    ImGui::SliderFloat("Succes >=", &minCompletion, 0.0f, 100.0f, "%.0f%%");
    ImGui::SameLine();
    ImGui::Checkbox("Masquer Demos", &filter.hideDemos);
    ImGui::SameLine();
    ImGui::Checkbox("Demos seules", &filter.onlyDemos);
    ImGui::SameLine();
    ImGui::Checkbox("Exclure masques", &filter.hideHiddenGames);

    // Row 3
    ImGui::Checkbox("Non joues (0h)", &filter.onlyUnplayed);
    ImGui::SameLine();
    ImGui::Checkbox("Joues (>0h)", &filter.onlyPlayed);
    ImGui::SameLine();
    ImGui::Checkbox("Gratuits", &filter.onlyFree);
    ImGui::SameLine();
    ImGui::Checkbox("Payants", &filter.onlyPaid);
    ImGui::SameLine();
    ImGui::Checkbox("Avec Cartes", &filter.onlyWithTradingCards);
    ImGui::SameLine();
    ImGui::Checkbox("100% Parfaits", &filter.onlyPerfectAchievements);

    ImGui::Unindent(14.0f);
    endDashedCard();

    ImGui::Spacing();

    // Dynamic KPI Row
    float availW = ImGui::GetContentRegionAvail().x - 20.0f;
    float cardW = (availW - 48.0f) * 0.20f;

    char v1[64], s1[64];
    double backlogPct = (stats.totalGames > 0) ? (100.0 * stats.unplayedGames / stats.totalGames) : 0.0;
    std::snprintf(v1, sizeof(v1), "%d / %zu", stats.totalGames, allGames.size());
    std::snprintf(s1, sizeof(s1), "Backlog: %d (%.0f%%)", stats.unplayedGames, backlogPct);
    drawMetricCard("##st_cnt", "SELECTION", v1, s1, colors::SteamBlue, cardW);

    ImGui::SameLine();
    char v2[64], s2[64];
    std::snprintf(v2, sizeof(v2), "%.1f h", stats.totalHours);
    std::snprintf(s2, sizeof(s2), "Med: %.1fh  •  Gini: %.2f", stats.medianHoursPlayed, stats.playtimeGiniIndex);
    drawMetricCard("##st_hrs", "TEMPS TOTAL", v2, s2, colors::SteamCyan, cardW);

    ImGui::SameLine();
    char v3[64], s3[64];
    std::snprintf(v3, sizeof(v3), "%.0f EUR", stats.totalValueEur);
    std::snprintf(s3, sizeof(s3), "Dormant: %.0f EUR", stats.unplayedValueEur);
    drawMetricCard("##st_val", "VALEUR", v3, s3, colors::AccentGreen, cardW);

    ImGui::SameLine();
    char v4[64], s4[64];
    std::snprintf(v4, sizeof(v4), "%.2f EUR/h", stats.avgCostPerHourEur);
    std::snprintf(s4, sizeof(s4), "Metacritic moy: %.1f", stats.avgMetacritic);
    drawMetricCard("##st_cph", "RENTABILITE", v4, s4, colors::AccentAmber, cardW);

    ImGui::SameLine();
    char v5[64], s5[64];
    std::snprintf(v5, sizeof(v5), "%.1f%%", stats.avgCompletionPct);
    std::snprintf(s5, sizeof(s5), "%d jeux parfaits (100%%)", stats.perfectGamesCount);
    drawMetricCard("##st_ach", "COMPLETION", v5, s5, colors::AccentPurple, cardW);

    ImGui::Spacing();

    if (ImGui::BeginTabBar("##StatsSubTabs")) {
        if (ImGui::BeginTabItem("GRAPHIQUES ANALYTIQUES")) {
            ImGui::Spacing();
            float halfW = (ImGui::GetContentRegionAvail().x - 32.0f) * 0.5f;

            if (ImPlot::BeginPlot("REPARTITION DU TEMPS DE JEU", ImVec2(halfW, 240.0f))) {
                const char* labels[] = {"0h", "<2h", "2-10h", "10-50h", "50-100h", "100h+"};
                double positions[] = {0, 1, 2, 3, 4, 5};
                double vals[6];
                for (int i = 0; i < 6; ++i) vals[i] = static_cast<double>(stats.playtimeBuckets[i]);

                ImPlot::SetupAxes("Tranche", "Jeux", ImPlotAxisFlags_AutoFit, ImPlotAxisFlags_AutoFit);
                ImPlot::SetupAxisTicks(ImAxis_X1, positions, 6, labels);
                ImPlot::PlotBars("Jeux", vals, 6, 0.55);
                ImPlot::EndPlot();
            }

            ImGui::SameLine();

            if (ImPlot::BeginPlot("HEURES PAR GENRE (TOP 8)", ImVec2(halfW, 240.0f))) {
                int count = std::min(8, static_cast<int>(stats.genreBreakdown.size()));
                if (count > 0) {
                    std::vector<const char*> gLabels;
                    std::vector<double> gPos;
                    std::vector<double> gHours;
                    for (int i = 0; i < count; ++i) {
                        gLabels.push_back(stats.genreBreakdown[i].genre.c_str());
                        gPos.push_back(static_cast<double>(i));
                        gHours.push_back(stats.genreBreakdown[i].totalHours);
                    }
                    ImPlot::SetupAxes("Genre", "Heures", ImPlotAxisFlags_AutoFit, ImPlotAxisFlags_AutoFit);
                    ImPlot::SetupAxisTicks(ImAxis_X1, gPos.data(), count, gLabels.data());
                    ImPlot::PlotBars("Heures", gHours.data(), count, 0.55);
                }
                ImPlot::EndPlot();
            }

            ImGui::Spacing();

            if (ImPlot::BeginPlot("JEUX PAR ANNEE DE SORTIE", ImVec2(halfW, 235.0f))) {
                if (!stats.gamesByReleaseYear.empty()) {
                    std::vector<double> years, counts;
                    for (const auto& [yr, cnt] : stats.gamesByReleaseYear) {
                        years.push_back(static_cast<double>(yr));
                        counts.push_back(static_cast<double>(cnt));
                    }
                    ImPlot::SetupAxes("Annee", "Nb Jeux", ImPlotAxisFlags_AutoFit, ImPlotAxisFlags_AutoFit);
                    ImPlot::PlotBars("Jeux", years.data(), counts.data(), static_cast<int>(years.size()), 0.6);
                }
                ImPlot::EndPlot();
            }

            ImGui::SameLine();

            if (ImPlot::BeginPlot("TOP 10 JEUX LES PLUS JOUES", ImVec2(halfW, 235.0f))) {
                auto byPlay = filtered;
                std::sort(byPlay.begin(), byPlay.end(), [](const OwnedGame& a, const OwnedGame& b) {
                    return a.playtimeForeverMin > b.playtimeForeverMin;
                });
                int topN = std::min(10, static_cast<int>(byPlay.size()));
                if (topN > 0) {
                    std::vector<std::string> shortNames(topN);
                    std::vector<const char*> namePtrs(topN);
                    std::vector<double> pos(topN), hrs(topN);
                    for (int i = 0; i < topN; ++i) {
                        shortNames[i] = byPlay[i].name.size() > 14 ? byPlay[i].name.substr(0, 13) + "." : byPlay[i].name;
                        namePtrs[i] = shortNames[i].c_str();
                        pos[i] = static_cast<double>(i);
                        hrs[i] = byPlay[i].playtimeHours();
                    }
                    ImPlot::SetupAxes("Jeu", "Heures", ImPlotAxisFlags_AutoFit, ImPlotAxisFlags_AutoFit);
                    ImPlot::SetupAxisTicks(ImAxis_X1, pos.data(), topN, namePtrs.data());
                    ImPlot::PlotBars("Heures", hrs.data(), topN, 0.55);
                }
                ImPlot::EndPlot();
            }

            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("TABLE DETAILLEE DE LA BIBLIOTHEQUE")) {
            ImGui::Spacing();
            beginDashedCard("##StatsTableChild", ImVec2(-20.0f, -14.0f), false);
            if (ImGui::BeginTable("##OwnedGamesTable", 9,
                                  ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                                  ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable)) {
                ImGui::TableSetupScrollFreeze(0, 1);
                ImGui::TableSetupColumn("APERCU", ImGuiTableColumnFlags_WidthFixed, 88.0f);
                ImGui::TableSetupColumn("NOM DU JEU", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableSetupColumn("HEURES", ImGuiTableColumnFlags_WidthFixed, 78.0f);
                ImGui::TableSetupColumn("PRIX", ImGuiTableColumnFlags_WidthFixed, 78.0f);
                ImGui::TableSetupColumn("EUR/H", ImGuiTableColumnFlags_WidthFixed, 66.0f);
                ImGui::TableSetupColumn("SUCCES", ImGuiTableColumnFlags_WidthFixed, 108.0f);
                ImGui::TableSetupColumn("META", ImGuiTableColumnFlags_WidthFixed, 52.0f);
                ImGui::TableSetupColumn("ANNEE", ImGuiTableColumnFlags_WidthFixed, 58.0f);
                ImGui::TableSetupColumn("JOUER", ImGuiTableColumnFlags_WidthFixed, 78.0f);
                ImGui::TableHeadersRow();

                ImGuiListClipper clipper;
                clipper.Begin(static_cast<int>(filtered.size()));
                while (clipper.Step()) {
                    for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
                        const auto& g = filtered[row];
                        ImGui::TableNextRow(ImGuiTableRowFlags_None, 34.0f);
                        ImGui::TableSetColumnIndex(0);
                        if (state.textures) {
                            ImTextureID tex = state.textures->getAppCapsule(g.appId);
                            if (tex != 0) {
                                ImGui::Image(tex, ImVec2(78.0f, 29.0f));
                            } else {
                                ImGui::TextColored(colors::TextMuted, "#%u", g.appId);
                            }
                        }

                        ImGui::TableSetColumnIndex(1);
                        ImGui::TextUnformatted(g.name.c_str());

                        ImGui::TableSetColumnIndex(2);
                        ImGui::Text("%.1f h", g.playtimeHours());

                        ImGui::TableSetColumnIndex(3);
                        if (g.isFree) ImGui::TextColored(colors::AccentGreen, "Gratuit");
                        else if (g.priceEur > 0.0) ImGui::Text("%.2f EUR", g.priceEur);
                        else ImGui::TextColored(colors::TextMuted, "-");

                        ImGui::TableSetColumnIndex(4);
                        if (g.costPerHour() > 0.0) ImGui::Text("%.2f", g.costPerHour());
                        else ImGui::TextColored(colors::TextMuted, "-");

                        ImGui::TableSetColumnIndex(5);
                        if (g.achievementsTotal > 0) {
                            ImVec4 col = (g.achievementsUnlocked >= g.achievementsTotal) ? colors::AccentGreen : colors::TextPrimary;
                            ImGui::TextColored(col, "%d/%d (%.0f%%)", g.achievementsUnlocked, g.achievementsTotal, g.completionPercent());
                        } else {
                            ImGui::TextColored(colors::TextMuted, "-");
                        }

                        ImGui::TableSetColumnIndex(6);
                        if (g.metacriticScore > 0) {
                            ImVec4 mCol = (g.metacriticScore >= 85) ? colors::AccentGreen
                                        : (g.metacriticScore >= 70) ? colors::AccentAmber : colors::AccentRed;
                            ImGui::TextColored(mCol, "%d", g.metacriticScore);
                        } else {
                            ImGui::TextColored(colors::TextMuted, "-");
                        }

                        ImGui::TableSetColumnIndex(7);
                        if (g.releaseYear > 0) ImGui::Text("%d", g.releaseYear);
                        else ImGui::TextColored(colors::TextMuted, "-");

                        ImGui::TableSetColumnIndex(8);
                        ImGui::PushID(static_cast<int>(g.appId));
                        if (ImGui::SmallButton("LANCER")) {
                            app.openUrlInBrowser("steam://run/" + std::to_string(g.appId));
                        }
                        ImGui::PopID();
                    }
                }
                ImGui::EndTable();
            }
            endDashedCard();
            ImGui::EndTabItem();
        }

        ImGui::EndTabBar();
    }
}

} // namespace steamvault::ui
