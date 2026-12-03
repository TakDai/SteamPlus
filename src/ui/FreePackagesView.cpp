#include "ui/AppUI.hpp"
#include "steam/KeyParser.hpp"
#include "ui/Theme.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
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

void renderFreePackagesView(AppState& state, AppUI& app) {
    static char searchBuf[128] = "";
    static int statusFilter = 0; // 0=All, 1=Pending, 2=Claimed, 3=AlreadyOwned, 4=Failed/RateLimited
    static int scanPages = 5;
    static char importBuf[8192] = "";
    static char keysBuf[8192] = "";

    ImGui::SetWindowFontScale(1.35f);
    ImGui::TextUnformatted("Free Packages (facon SteamDB) & Activation de Cles");
    ImGui::SetWindowFontScale(1.0f);
    ImGui::TextColored(colors::TextMuted,
        "Recupere automatiquement tous les jeux gratuits disponibles sur Steam et active tes cles en masse.");
    ImGui::Spacing();

    if (ImGui::BeginTabBar("##FreePkgTabs")) {
        // ============================================================
        // TAB 1: FREE PACKAGES (SteamDB Style)
        // ============================================================
        if (ImGui::BeginTabItem("Free Packages Steam")) {
            ImGui::Spacing();

            // Controls bar
            ImGui::BeginChild("##PkgControls", ImVec2(-16.0f, 108.0f), ImGuiChildFlags_Borders);
            ImGui::SetNextItemWidth(100.0f);
            ImGui::InputInt("Pages Store", &scanPages);
            scanPages = std::clamp(scanPages, 1, 50);
            ImGui::SameLine();

            if (ImGui::Button("Scanner Steam Store (Gratuit)", ImVec2(220, 32))) {
                app.triggerDiscoverFreePackages(scanPages);
            }
            ImGui::SameLine();

            auto prog = state.claimer->getProgress();
            if (!prog.running) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14f, 0.58f, 0.32f, 1.0f));
                if (ImGui::Button("Tout Recuperer (Batch Auto)", ImVec2(220, 32))) {
                    state.claimer->startBatchClaim(state.config, [&state]() {
                        state.reloadFromDatabase();
                    });
                }
                ImGui::PopStyleColor();
            } else {
                ImGui::PushStyleColor(ImGuiCol_Button, colors::AccentRed);
                if (ImGui::Button("Arreter le Claim", ImVec2(160, 32))) {
                    state.claimer->stopBatchClaim();
                }
                ImGui::PopStyleColor();
            }

            ImGui::SameLine();
            if (ImGui::Button("Ouvrir SteamDB FreePackages", ImVec2(210, 32))) {
                app.openUrlInBrowser("https://steamdb.info/freepackages/?no_filters=1");
            }

            ImGui::Spacing();
            if (prog.running || prog.processed > 0) {
                float frac = (prog.totalToClaim > 0)
                    ? static_cast<float>(prog.processed) / static_cast<float>(prog.totalToClaim)
                    : 0.0f;
                char overlay[128];
                std::snprintf(overlay, sizeof(overlay), "%d / %d (%d ajoutes, %d deja possedes, %d echecs)",
                              prog.processed, prog.totalToClaim, prog.succeeded, prog.alreadyOwned, prog.failed);
                ImGui::ProgressBar(frac, ImVec2(-1.0f, 22.0f), overlay);
                if (prog.running && !prog.currentPackageName.empty()) {
                    ImGui::TextColored(colors::SteamCyan, "En cours : %s", prog.currentPackageName.c_str());
                } else if (prog.hitRateLimit) {
                    ImGui::TextColored(colors::AccentAmber, "Limite Steam atteinte (~50 packages/h). Patientez avant le prochain batch.");
                }
            } else {
                ImGui::TextColored(colors::TextMuted,
                    "Astuce : configure tes cookies Steam dans Parametres pour activer le claim 1-clic (respecte la limite Steam de 50/h).");
            }
            ImGui::EndChild();

            ImGui::Spacing();

            // Search & Filter row
            ImGui::SetNextItemWidth(260.0f);
            ImGui::InputTextWithHint("##PkgSearch", "Rechercher nom, AppID ou SubID...", searchBuf, sizeof(searchBuf));
            ImGui::SameLine();
            const char* statuses[] = {"Tous les statuts", "En attente", "Recuperes", "Deja possedes", "Rate-limit / Echecs"};
            ImGui::SetNextItemWidth(190.0f);
            ImGui::Combo("##PkgStatus", &statusFilter, statuses, IM_ARRAYSIZE(statuses));

            ImGui::Spacing();

            // Packages Table
            std::vector<FreePackage> packages;
            {
                std::lock_guard<std::mutex> lock(state.dataMutex);
                packages = state.freePackages;
            }

            ImGui::BeginChild("##PkgTableRegion", ImVec2(-16.0f, -12.0f), ImGuiChildFlags_Borders);
            if (ImGui::BeginTable("##FreePkgTable", 6,
                                  ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                                  ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable)) {
                ImGui::TableSetupScrollFreeze(0, 1);
                ImGui::TableSetupColumn("SubID", ImGuiTableColumnFlags_WidthFixed, 85.0f);
                ImGui::TableSetupColumn("Nom du Package", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, 80.0f);
                ImGui::TableSetupColumn("Source", ImGuiTableColumnFlags_WidthFixed, 110.0f);
                ImGui::TableSetupColumn("Statut", ImGuiTableColumnFlags_WidthFixed, 120.0f);
                ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthFixed, 140.0f);
                ImGui::TableHeadersRow();

                for (const auto& p : packages) {
                    if (statusFilter == 1 && p.status != PackageStatus::Pending) continue;
                    if (statusFilter == 2 && p.status != PackageStatus::Claimed) continue;
                    if (statusFilter == 3 && p.status != PackageStatus::AlreadyOwned) continue;
                    if (statusFilter == 4 && p.status != PackageStatus::Failed && p.status != PackageStatus::RateLimited) continue;

                    if (searchBuf[0] != '\0') {
                        bool match = icontains(p.name, searchBuf) ||
                                     std::to_string(p.subId).find(searchBuf) != std::string::npos ||
                                     std::to_string(p.appId).find(searchBuf) != std::string::npos;
                        if (!match) continue;
                    }

                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    ImGui::Text("%u", p.subId);

                    ImGui::TableSetColumnIndex(1);
                    ImGui::TextUnformatted(p.name.c_str());

                    ImGui::TableSetColumnIndex(2);
                    ImGui::TextColored(colors::TextMuted, "%s", p.packageType.c_str());

                    ImGui::TableSetColumnIndex(3);
                    ImGui::TextColored(colors::SteamCyan, "%s", p.source.c_str());

                    ImGui::TableSetColumnIndex(4);
                    ImVec4 col = colors::TextMuted;
                    if (p.status == PackageStatus::Claimed) col = colors::AccentGreen;
                    else if (p.status == PackageStatus::Pending) col = colors::SteamBlue;
                    else if (p.status == PackageStatus::RateLimited) col = colors::AccentAmber;
                    else if (p.status == PackageStatus::Failed) col = colors::AccentRed;
                    drawBadge(packageStatusToString(p.status), col);

                    ImGui::TableSetColumnIndex(5);
                    ImGui::PushID(static_cast<int>(p.subId));
                    if (ImGui::SmallButton("Steam://")) {
                        app.openUrlInBrowser("steam://subscriptioninstall/" + std::to_string(p.subId));
                    }
                    ImGui::SameLine();
                    if (p.appId > 0 && ImGui::SmallButton("Store")) {
                        app.openUrlInBrowser("https://store.steampowered.com/app/" + std::to_string(p.appId) + "/");
                    }
                    ImGui::PopID();
                }

                ImGui::EndTable();
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }

        // ============================================================
        // TAB 2: IMPORT STEAMDB LIST
        // ============================================================
        if (ImGui::BeginTabItem("Importer liste SteamDB / SubIDs")) {
            ImGui::Spacing();
            ImGui::TextWrapped(
                "Colle ici un export JSON SteamDB (tableau d'objets {subid, appid, name}) ou simplement une liste de SubIDs separes par des lignes ou virgules :");
            ImGui::Spacing();
            ImGui::InputTextMultiline("##ImportSubIds", importBuf, sizeof(importBuf), ImVec2(-16.0f, 260.0f));
            ImGui::Spacing();
            if (ImGui::Button("Importer dans la file Free Packages", ImVec2(270, 36))) {
                auto imported = state.claimer->importPackageList(importBuf);
                if (!imported.empty()) {
                    state.reloadFromDatabase();
                    importBuf[0] = '\0';
                }
            }
            ImGui::EndTabItem();
        }

        // ============================================================
        // TAB 3: BULK KEY REDEEMER
        // ============================================================
        if (ImGui::BeginTabItem("Activation de Cles en Masse")) {
            ImGui::Spacing();
            ImGui::TextWrapped(
                "Colle n'importe quel texte (mail, Discord, liste de dev keys, giveaway...) : SteamVault detecte et dedoublonne automatiquement toutes les cles Steam (XXXXX-XXXXX-XXXXX).");
            ImGui::Spacing();

            ImGui::InputTextMultiline("##BulkKeysInput", keysBuf, sizeof(keysBuf), ImVec2(-16.0f, 150.0f));

            auto detected = KeyParser::extractKeys(keysBuf);
            ImGui::TextColored(colors::SteamCyan, "%zu cle(s) Steam valide(s) detectee(s)", detected.size());
            ImGui::SameLine();

            ImGui::BeginDisabled(detected.empty() || state.busyRedeemingKeys.load());
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14f, 0.58f, 0.32f, 1.0f));
            if (ImGui::Button("Activer toutes les cles", ImVec2(210, 32))) {
                app.triggerRedeemKeys(keysBuf, "Activation en masse");
                keysBuf[0] = '\0';
            }
            ImGui::PopStyleColor();
            ImGui::EndDisabled();

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::TextColored(colors::SteamCyan, "Historique des activations");

            std::vector<SteamKeyEntry> history;
            {
                std::lock_guard<std::mutex> lock(state.dataMutex);
                history = state.keyHistory;
            }

            ImGui::BeginChild("##KeyHistoryRegion", ImVec2(-16.0f, -12.0f), ImGuiChildFlags_Borders);
            if (ImGui::BeginTable("##KeyHistTable", 4,
                                  ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_ScrollY)) {
                ImGui::TableSetupColumn("Cle", ImGuiTableColumnFlags_WidthFixed, 190.0f);
                ImGui::TableSetupColumn("Statut", ImGuiTableColumnFlags_WidthFixed, 120.0f);
                ImGui::TableSetupColumn("Source", ImGuiTableColumnFlags_WidthFixed, 130.0f);
                ImGui::TableSetupColumn("Reponse Steam", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableHeadersRow();

                for (const auto& k : history) {
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    ImGui::TextUnformatted(k.key.c_str());

                    ImGui::TableSetColumnIndex(1);
                    ImVec4 col = colors::TextMuted;
                    if (k.status == KeyRedeemStatus::Success) col = colors::AccentGreen;
                    else if (k.status == KeyRedeemStatus::AlreadyOwned) col = colors::SteamBlue;
                    else if (k.status == KeyRedeemStatus::RateLimited) col = colors::AccentAmber;
                    else col = colors::AccentRed;
                    drawBadge(keyStatusToString(k.status), col);

                    ImGui::TableSetColumnIndex(2);
                    ImGui::TextColored(colors::TextMuted, "%s", k.source.c_str());

                    ImGui::TableSetColumnIndex(3);
                    ImGui::TextUnformatted(k.responseMessage.c_str());
                }
                ImGui::EndTable();
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }

        ImGui::EndTabBar();
    }
}

} // namespace steamvault::ui
