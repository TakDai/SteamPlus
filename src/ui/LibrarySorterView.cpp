#include "ui/AppUI.hpp"
#include "core/Logger.hpp"
#include "steam/LibraryOrganizer.hpp"
#include "ui/Theme.hpp"
#include "ui/Toast.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <imgui.h>
#include <map>
#include <string>
#include <unordered_set>
#include <vector>

namespace steamvault::ui {

namespace {

bool icontainsStr(const std::string& hay, const std::string& needle) {
    if (needle.empty()) return true;
    auto it = std::search(hay.begin(), hay.end(), needle.begin(), needle.end(),
                          [](unsigned char a, unsigned char b) {
                              return std::tolower(a) == std::tolower(b);
                          });
    return it != hay.end();
}

} // namespace

void renderLibrarySorterView(AppState& state, AppUI& app) {
    static char searchBuf[128] = "";
    static std::string selectedBucket = "ALL"; // "ALL", "0-9", "A".."Z", "DEMOS", "HIDDEN"
    static char prefixBuf[32] = "";
    static char demosNameBuf[64] = "";
    static char customSteamBuf[260] = "";
    static bool buffersInitialized = false;

    if (!buffersInitialized) {
        std::snprintf(prefixBuf, sizeof(prefixBuf), "%s", state.config.sortCategoryPrefix.c_str());
        std::snprintf(demosNameBuf, sizeof(demosNameBuf), "%s",
                      state.config.sortDemosCategoryName.empty() ? "Demos" : state.config.sortDemosCategoryName.c_str());
        std::snprintf(customSteamBuf, sizeof(customSteamBuf), "%s", state.config.customSteamPath.c_str());
        buffersInitialized = true;
    }

    std::vector<OwnedGame> allGames;
    std::string liveStatusMsg;
    {
        std::lock_guard<std::mutex> lock(state.dataMutex);
        allGames = state.ownedGames;
        liveStatusMsg = state.sortStatusMessage;
    }

    // Build live preview sort plan
    LibrarySortPlan plan = LibraryOrganizer::buildSortPlan(allGames, state.config);

    // Detect local Steam environment (cached every 1.5s to avoid per-frame filesystem/process scan)
    static double lastEnvCheckTime = -10.0;
    static std::string cachedSteamPath;
    static std::string cachedUserdataDir;
    static bool cachedSteamRunning = false;
    double nowTime = ImGui::GetTime();
    if (nowTime - lastEnvCheckTime > 1.5) {
        cachedSteamPath = LibraryOrganizer::detectSteamInstallPath(state.config.customSteamPath);
        cachedUserdataDir = LibraryOrganizer::resolveUserdataAccountDir(cachedSteamPath, state.config.steamId64);
        cachedSteamRunning = LibraryOrganizer::isSteamRunning();
        lastEnvCheckTime = nowTime;
    }

    // Header
    if (fonts().title) ImGui::PushFont(fonts().title);
    ImGui::TextColored(colors::TextPrimary, "TRI AUTOMATIQUE DE LA BIBLIOTHEQUE STEAM");
    if (fonts().title) ImGui::PopFont();
    ImGui::TextColored(colors::TextMuted,
                       "Classement automatique en categories de A a Z et rangement des Demos (categorie dediee ou masquage dans Steam).");
    drawDashedSeparator();
    ImGui::Spacing();

    // KPI Row (5 SEEWORLD Metric Cards)
    int azCollectionsCount = 0;
    for (const auto& col : plan.collections) {
        if (!col.isDemoCollection) ++azCollectionsCount;
    }

    float availW = ImGui::GetContentRegionAvail().x - 20.0f;
    float cardW = (availW - 48.0f) * 0.20f;

    char bufTotal[32], bufAZ[32], bufAZSub[48], bufDemos[32], bufHidden[32];
    std::snprintf(bufTotal, sizeof(bufTotal), "%d", plan.totalGames);
    std::snprintf(bufAZ, sizeof(bufAZ), "%d", azCollectionsCount);
    std::snprintf(bufAZSub, sizeof(bufAZSub), "%d jeux classes A-Z", plan.categorizedAZCount);
    std::snprintf(bufDemos, sizeof(bufDemos), "%d", plan.demoCount);
    std::snprintf(bufHidden, sizeof(bufHidden), "%d", plan.hiddenCount);

    const char* steamStateVal = cachedUserdataDir.empty()
        ? "NON DETECTE"
        : (cachedSteamRunning ? "OUVERT" : "PRET (FERME)");
    ImVec4 steamStateCol = cachedUserdataDir.empty()
        ? colors::AccentAmber
        : (cachedSteamRunning ? colors::SteamCyan : colors::AccentGreen);

    uint32_t accId = LibraryOrganizer::steamId64ToAccountId(state.config.steamId64);
    char steamSubBuf[64];
    if (accId > 0) {
        std::snprintf(steamSubBuf, sizeof(steamSubBuf), "Compte ID3: %u", accId);
    } else if (!cachedUserdataDir.empty()) {
        std::snprintf(steamSubBuf, sizeof(steamSubBuf), "Profil local detecte");
    } else {
        std::snprintf(steamSubBuf, sizeof(steamSubBuf), "Verifier dossier Steam");
    }

    drawMetricCard("##SortKpiTotal",  "BIBLIOTHEQUE",    bufTotal, "Jeux & Demos connus", colors::SteamBlue, cardW);
    ImGui::SameLine(0.0f, 12.0f);
    drawMetricCard("##SortKpiAZ",     "CATEGORIES A-Z",  bufAZ, bufAZSub, colors::AccentGreen, cardW);
    ImGui::SameLine(0.0f, 12.0f);
    drawMetricCard("##SortKpiDemos",  "DEMOS DETECTEES", bufDemos, demoSortModeToString(state.config.demoSortMode), colors::AccentPurple, cardW);
    ImGui::SameLine(0.0f, 12.0f);
    drawMetricCard("##SortKpiHidden", "JEUX MASQUES",    bufHidden, "Masques dans Steam", colors::AccentAmber, cardW);
    ImGui::SameLine(0.0f, 12.0f);
    drawMetricCard("##SortKpiSteam",  "CLIENT STEAM",    steamStateVal, steamSubBuf, steamStateCol, cardW);

    ImGui::Spacing();
    ImGui::Spacing();

    // Configuration & Actions Card
    beginDashedCard("##SorterConfigCard", ImVec2(-20.0f, 258.0f), false);
    ImGui::Indent(14.0f);
    ImGui::Spacing();

    drawSectionHeading("REGLES DE TRI AUTOMATIQUE SANS DOUBLON & GESTION DES DEMOS", colors::SteamBlue);
    ImGui::Spacing();

    bool cfgDirty = false;

    // Row 1: A-Z Settings
    if (ImGui::Checkbox("Categories de A a Z (0-9, A -> Z)", &state.config.sortEnableAZ)) {
        cfgDirty = true;
    }
    ImGui::SameLine(0.0f, 20.0f);
    if (ImGui::Checkbox("Ignorer 'The ' au debut", &state.config.sortStripLeadingArticle)) {
        cfgDirty = true;
    }
    ImGui::SameLine(0.0f, 20.0f);
    if (ImGui::Checkbox("Playtests & Prologues = Demos", &state.config.sortIncludePlaytestsAsDemos)) {
        cfgDirty = true;
    }
    ImGui::SameLine(0.0f, 20.0f);
    ImGui::SetNextItemWidth(85.0f);
    if (ImGui::InputTextWithHint("Prefixe", "vide", prefixBuf, sizeof(prefixBuf))) {
        state.config.sortCategoryPrefix = prefixBuf;
        cfgDirty = true;
    }

    ImGui::Spacing();

    // Row 2: Demo Mode Pill Selector (Mutually exclusive: dedicated "Demos" category OR Hide games!)
    ImGui::AlignTextToFramePadding();
    if (fonts().bold) ImGui::PushFont(fonts().bold);
    ImGui::TextColored(colors::TextPrimary, "DEMOS :");
    if (fonts().bold) ImGui::PopFont();
    ImGui::SameLine(0.0f, 12.0f);

    if (drawNavPill("Dans une categorie \"Demos\"", state.config.demoSortMode == DemoSortMode::SeparateCategory, ImVec2(235.0f, 31.0f))) {
        state.config.demoSortMode = DemoSortMode::SeparateCategory;
        cfgDirty = true;
    }
    ImGui::SameLine(0.0f, 8.0f);
    if (drawNavPill("Masquer les Demos dans Steam", state.config.demoSortMode == DemoSortMode::HideGames, ImVec2(250.0f, 31.0f))) {
        state.config.demoSortMode = DemoSortMode::HideGames;
        cfgDirty = true;
    }

    if (state.config.demoSortMode == DemoSortMode::SeparateCategory) {
        ImGui::SameLine(0.0f, 16.0f);
        ImGui::SetNextItemWidth(125.0f);
        if (ImGui::InputText("Nom Categorie", demosNameBuf, sizeof(demosNameBuf))) {
            state.config.sortDemosCategoryName = demosNameBuf[0] ? demosNameBuf : "Demos";
            cfgDirty = true;
        }
    }

    ImGui::Spacing();

    // Row 3: Zero-Duplicate Protection & Exclusive Mode
    if (ImGui::Checkbox("Anti-doublon (fusionner/supprimer meme nom)", &state.config.sortDeduplicateCategories)) {
        cfgDirty = true;
    }
    ImGui::SameLine(0.0f, 18.0f);
    if (ImGui::Checkbox("1 seule categorie par jeu (hors Favoris)", &state.config.sortExclusivePerGame)) {
        cfgDirty = true;
    }
    ImGui::SameLine(0.0f, 18.0f);
    if (ImGui::Checkbox("Supprimer toutes les autres categories", &state.config.sortReplaceAllCategories)) {
        cfgDirty = true;
    }

    // Row 4: Steam Restart & Auto-apply
    if (ImGui::Checkbox("Fermer et relancer Steam automatiquement", &state.config.sortAutoRestartSteam)) {
        cfgDirty = true;
    }
    ImGui::SameLine(0.0f, 22.0f);
    if (ImGui::Checkbox("Trier auto apres chaque sync bibliotheque", &state.config.sortAutoApplyAfterSync)) {
        cfgDirty = true;
    }

    if (cfgDirty) {
        state.config.save("config.json");
    }

    ImGui::Spacing();
    drawDashedSeparator();
    ImGui::Spacing();

    // Row 5: Action Buttons
    bool isBusy = state.busySortingLibrary.load() || state.busySyncingLibrary.load();
    if (isBusy) ImGui::BeginDisabled();

    if (drawNavPill("APPLIQUER LE TRI SANS DOUBLON", true, ImVec2(275.0f, 35.0f))) {
        app.triggerApplyLibrarySort();
    }
    ImGui::SameLine(0.0f, 8.0f);
    if (drawNavPill("Supprimer Doublons", false, ImVec2(175.0f, 35.0f))) {
        app.triggerDeduplicateLibraryCategories();
    }
    ImGui::SameLine(0.0f, 8.0f);
    if (drawNavPill("Sync Bibliotheque", false, ImVec2(175.0f, 35.0f))) {
        app.triggerSyncLibrary(false);
    }
    ImGui::SameLine(0.0f, 8.0f);
    if (drawNavPill("Restaurer Sauvegarde", false, ImVec2(185.0f, 35.0f))) {
        app.triggerRestoreLibrarySortBackup();
    }
    ImGui::SameLine(0.0f, 8.0f);
    if (drawNavPill("Retirer Tri SteamPlus", false, ImVec2(180.0f, 35.0f))) {
        app.triggerRemoveLibrarySort();
    }

    if (isBusy) ImGui::EndDisabled();

    if (!liveStatusMsg.empty()) {
        ImGui::SameLine(0.0f, 12.0f);
        ImGui::TextColored(colors::AccentGreen, "%s", liveStatusMsg.c_str());
    }

    ImGui::Unindent(14.0f);
    endDashedCard();

    ImGui::Spacing();

    // Optional Steam Path Bar if Steam was not auto-detected
    if (cachedUserdataDir.empty()) {
        beginDashedCard("##SteamPathOverride", ImVec2(-20.0f, 58.0f), false);
        ImGui::Indent(14.0f);
        ImGui::Spacing();
        ImGui::TextColored(colors::AccentAmber, "Dossier Steam local :");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(380.0f);
        if (ImGui::InputTextWithHint("##CustomSteamDir", "Ex: C:\\Program Files (x86)\\Steam", customSteamBuf, sizeof(customSteamBuf))) {
            state.config.customSteamPath = customSteamBuf;
            state.config.save("config.json");
            lastEnvCheckTime = -10.0;
        }
        ImGui::SameLine();
        ImGui::TextColored(colors::TextMuted, "(Detecte automatiquement sous Windows si Steam est installe)");
        ImGui::Unindent(14.0f);
        endDashedCard();
        ImGui::Spacing();
    }

    // Build quick lookup maps for bucket counts & game assignments
    std::map<std::string, int> bucketCounts;
    std::unordered_set<uint32_t> hiddenLookup(plan.hiddenAppIds.begin(), plan.hiddenAppIds.end());
    std::unordered_set<uint32_t> demoLookup(plan.demoAppIds.begin(), plan.demoAppIds.end());
    for (const auto& col : plan.collections) {
        bucketCounts[col.bucketCode] = static_cast<int>(col.appIds.size());
    }

    // Interactive A-Z + Demos + Hidden Ribbon
    beginDashedCard("##AZRibbonCard", ImVec2(-20.0f, 88.0f), false);
    ImGui::Indent(12.0f);
    ImGui::Spacing();

    char allLbl[32], demosLbl[32], hidLbl[32];
    std::snprintf(allLbl, sizeof(allLbl), "TOUS (%d)", plan.totalGames);
    std::snprintf(demosLbl, sizeof(demosLbl), "DEMOS (%d)", plan.demoCount);
    std::snprintf(hidLbl, sizeof(hidLbl), "MASQUES (%d)", plan.hiddenCount);

    if (drawNavPill(allLbl, selectedBucket == "ALL", ImVec2(105.0f, 28.0f))) {
        selectedBucket = "ALL";
    }
    ImGui::SameLine(0.0f, 6.0f);
    if (drawNavPill(demosLbl, selectedBucket == "DEMOS", ImVec2(112.0f, 28.0f))) {
        selectedBucket = "DEMOS";
    }
    ImGui::SameLine(0.0f, 6.0f);
    if (drawNavPill(hidLbl, selectedBucket == "HIDDEN", ImVec2(124.0f, 28.0f))) {
        selectedBucket = "HIDDEN";
    }
    ImGui::SameLine(0.0f, 14.0f);
    ImGui::SetNextItemWidth(220.0f);
    ImGui::InputTextWithHint("##SorterSearch", "Filtrer un jeu ou AppID...", searchBuf, sizeof(searchBuf));

    // Bulk visibility actions on current filter
    ImGui::SameLine(0.0f, 12.0f);
    if (ImGui::SmallButton("Tout masquer (filtre)")) {
        for (auto& g : allGames) {
            if (searchBuf[0] != '\0' && !icontainsStr(g.name, searchBuf) &&
                std::to_string(g.appId).find(searchBuf) == std::string::npos) continue;
            bool isD = demoLookup.count(g.appId) > 0;
            if (selectedBucket == "DEMOS" && !isD) continue;
            if (selectedBucket != "ALL" && selectedBucket != "DEMOS" && selectedBucket != "HIDDEN") {
                if (isD || LibraryOrganizer::computeAlphabetBucket(g.name, state.config.sortStripLeadingArticle) != selectedBucket) continue;
            }
            state.db.updateOwnedGameFlags(g.appId, g.isDemo, true);
        }
        state.reloadFromDatabase();
    }
    ImGui::SameLine(0.0f, 6.0f);
    if (ImGui::SmallButton("Tout reafficher (filtre)")) {
        for (auto& g : allGames) {
            if (searchBuf[0] != '\0' && !icontainsStr(g.name, searchBuf) &&
                std::to_string(g.appId).find(searchBuf) == std::string::npos) continue;
            state.db.updateOwnedGameFlags(g.appId, g.isDemo, false);
        }
        state.reloadFromDatabase();
    }

    ImGui::Spacing();

    // Second line of ribbon: 0-9 + A..Z compact pills
    std::vector<std::string> letters = {"0-9"};
    for (char c = 'A'; c <= 'Z'; ++c) letters.emplace_back(1, c);

    for (size_t i = 0; i < letters.size(); ++i) {
        if (i > 0) ImGui::SameLine(0.0f, 4.0f);
        const std::string& b = letters[i];
        int cnt = bucketCounts[b];
        bool active = (selectedBucket == b);
        float w = (b == "0-9") ? 46.0f : 31.0f;
        if (cnt == 0 && !active) {
            ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 0.42f);
        }
        if (drawNavPill(b.c_str(), active, ImVec2(w, 26.0f))) {
            selectedBucket = (selectedBucket == b) ? "ALL" : b;
        }
        if (cnt == 0 && !active) {
            ImGui::PopStyleVar();
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Categorie %s%s : %d jeu(x)",
                              state.config.sortCategoryPrefix.c_str(), b.c_str(), cnt);
        }
    }

    ImGui::Unindent(12.0f);
    endDashedCard();

    ImGui::Spacing();

    // Filter & sort preview rows alphabetically by title
    struct PreviewRow {
        OwnedGame game;
        bool isDemo = false;
        bool willHide = false;
        std::string bucket;
        std::string targetLabel;
    };

    std::vector<PreviewRow> rows;
    rows.reserve(allGames.size());

    for (const auto& g : allGames) {
        if (g.appId == 0) continue;
        if (searchBuf[0] != '\0' && !icontainsStr(g.name, searchBuf) &&
            std::to_string(g.appId).find(searchBuf) == std::string::npos) {
            continue;
        }

        bool isD = demoLookup.count(g.appId) > 0;
        bool isH = hiddenLookup.count(g.appId) > 0;
        std::string azBucket = LibraryOrganizer::computeAlphabetBucket(g.name, state.config.sortStripLeadingArticle);

        if (selectedBucket == "DEMOS" && !isD) continue;
        if (selectedBucket == "HIDDEN" && !isH) continue;
        if (selectedBucket != "ALL" && selectedBucket != "DEMOS" && selectedBucket != "HIDDEN") {
            if (isD || g.isHidden || azBucket != selectedBucket) continue;
        }

        PreviewRow r;
        r.game = g;
        r.isDemo = isD;
        r.willHide = isH;
        r.bucket = azBucket;

        if (g.isHidden) {
            r.targetLabel = "Masque (manuel)";
        } else if (isD) {
            switch (state.config.demoSortMode) {
                case DemoSortMode::SeparateCategory:
                    r.targetLabel = state.config.sortDemosCategoryName.empty() ? "Demos" : state.config.sortDemosCategoryName;
                    break;
                case DemoSortMode::HideGames:
                    r.targetLabel = "Masque (Demo)";
                    break;
                case DemoSortMode::CategoryAndHide:
                    r.targetLabel = (state.config.sortDemosCategoryName.empty() ? "Demos" : state.config.sortDemosCategoryName) + " + Masque";
                    break;
            }
        } else if (state.config.sortEnableAZ) {
            r.targetLabel = state.config.sortCategoryPrefix + azBucket;
        } else {
            r.targetLabel = "Non modifie";
        }

        rows.push_back(std::move(r));
    }

    std::sort(rows.begin(), rows.end(), [](const PreviewRow& a, const PreviewRow& b) {
        std::string la = a.game.name;
        std::string lb = b.game.name;
        for (char& c : la) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        for (char& c : lb) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return la < lb;
    });

    // Virtualized 60 FPS Preview Table
    beginDashedCard("##SorterPreviewTableCard", ImVec2(-20.0f, -12.0f), false);
    ImGui::Indent(10.0f);
    ImGui::Spacing();

    if (rows.empty()) {
        ImGui::Spacing();
        ImGui::TextColored(colors::TextMuted,
                           allGames.empty()
                               ? "Aucun jeu dans la base locale. Clique sur 'Sync Bibliotheque (Jeux + Demos)' ou connecte-toi a Steam."
                               : "Aucun jeu ne correspond au filtre selectionne.");
    } else {
        ImGuiTableFlags tFlags = ImGuiTableFlags_RowBg |
                                 ImGuiTableFlags_BordersInnerH |
                                 ImGuiTableFlags_ScrollY |
                                 ImGuiTableFlags_Resizable;

        if (ImGui::BeginTable("##SorterPreviewTable", 6, tFlags, ImVec2(-10.0f, -10.0f))) {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("AppID", ImGuiTableColumnFlags_WidthFixed, 82.0f);
            ImGui::TableSetupColumn("Titre du jeu", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, 105.0f);
            ImGui::TableSetupColumn("Destination Steam", ImGuiTableColumnFlags_WidthFixed, 190.0f);
            ImGui::TableSetupColumn("Temps", ImGuiTableColumnFlags_WidthFixed, 85.0f);
            ImGui::TableSetupColumn("Actions rapides", ImGuiTableColumnFlags_WidthFixed, 210.0f);
            ImGui::TableHeadersRow();

            ImGuiListClipper clipper;
            clipper.Begin(static_cast<int>(rows.size()));
            while (clipper.Step()) {
                for (int idx = clipper.DisplayStart; idx < clipper.DisplayEnd; ++idx) {
                    const auto& r = rows[idx];
                    ImGui::TableNextRow(ImGuiTableRowFlags_None, 30.0f);
                    ImGui::PushID(static_cast<int>(r.game.appId));

                    ImGui::TableSetColumnIndex(0);
                    ImGui::TextColored(colors::TextMuted, "%u", r.game.appId);

                    ImGui::TableSetColumnIndex(1);
                    ImGui::TextColored(r.willHide ? colors::TextMuted : colors::TextPrimary, "%s", r.game.name.c_str());

                    ImGui::TableSetColumnIndex(2);
                    if (r.isDemo) {
                        drawBadge("DEMO", colors::AccentPurple);
                    } else {
                        drawBadge("JEU", colors::SteamBlue);
                    }

                    ImGui::TableSetColumnIndex(3);
                    ImVec4 destCol = colors::AccentGreen;
                    if (r.willHide) destCol = colors::AccentAmber;
                    else if (r.isDemo) destCol = colors::AccentPurple;
                    drawBadge(r.targetLabel.c_str(), destCol);

                    ImGui::TableSetColumnIndex(4);
                    ImGui::TextColored(colors::TextMuted, "%.1f h", r.game.playtimeHours());

                    ImGui::TableSetColumnIndex(5);
                    if (ImGui::SmallButton(r.game.isHidden ? "Reafficher" : "Masquer")) {
                        state.db.updateOwnedGameFlags(r.game.appId, r.game.isDemo, !r.game.isHidden);
                        state.reloadFromDatabase();
                    }
                    ImGui::SameLine();
                    if (ImGui::SmallButton(r.isDemo ? "Marquer Jeu" : "Marquer Demo")) {
                        state.db.updateOwnedGameFlags(r.game.appId, !r.isDemo, r.game.isHidden);
                        state.reloadFromDatabase();
                    }

                    ImGui::PopID();
                }
            }
            ImGui::EndTable();
        }
    }

    ImGui::Unindent(10.0f);
    endDashedCard();
}

} // namespace steamvault::ui
