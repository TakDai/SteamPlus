#include "ui/AppUI.hpp"
#include "steam/KeyParser.hpp"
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

void renderFreePackagesView(AppState& state, AppUI& app) {
    static char searchBuf[128] = "";
    static int statusFilter = 0; // 0=All, 1=Pending, 2=Claimed, 3=AlreadyOwned, 4=Failed/RateLimited
    static char importBuf[16384] = "";
    static char keysBuf[16384] = "";

    if (fonts().title) ImGui::PushFont(fonts().title);
    ImGui::TextColored(colors::TextPrimary, "F R E E   P A C K A G E S   &   C L E S   S T E A M");
    if (fonts().title) ImGui::PopFont();
    ImGui::TextColored(colors::TextMuted,
        "Scan illimite de tout le catalogue gratuit Steam (73 000+ jeux/DLC) et Mode Marathon avec reprise automatique.");
    drawDashedSeparator();
    ImGui::Spacing();

    if (ImGui::BeginTabBar("##FreePkgTabs")) {
        // ============================================================
        // TAB 1: FREE PACKAGES (UNLIMITED)
        // ============================================================
        if (ImGui::BeginTabItem("CATALOGUE GRATUIT (ILLIMITE)")) {
            ImGui::Spacing();

            auto disc = state.claimer->getDiscoveryProgress();
            auto prog = state.claimer->getProgress();

            // Controls Card (SEEWORLD 2px dashed box)
            beginDashedCard("##PkgControls", ImVec2(-20.0f, 138.0f), false);
            ImGui::Indent(14.0f);
            ImGui::Spacing();

            if (!disc.running) {
                if (drawNavPill("Scanner TOUS les Gratuits", false, ImVec2(260, 34))) {
                    state.claimer->startDiscovery(0, [&state]() {
                        state.reloadFromDatabase();
                    });
                }
            } else {
                if (drawNavPill("Arreter le Scan", true, ImVec2(180, 34))) {
                    state.claimer->stopDiscovery();
                }
            }

            ImGui::SameLine();

            if (!prog.running) {
                if (drawNavPill("TOUT RECUPERER (Marathon)", true, ImVec2(270, 34))) {
                    state.claimer->startBatchClaim(state.config, [&state]() {
                        state.reloadFromDatabase();
                    });
                }
            } else {
                if (drawNavPill("Stopper Recuperation", true, ImVec2(210, 34))) {
                    state.claimer->stopBatchClaim();
                }
            }

            ImGui::SameLine();
            if (drawNavPill("SteamDB", false, ImVec2(125, 34))) {
                app.openUrlInBrowser("https://steamdb.info/freepackages/?no_filters=1");
            }

            ImGui::Spacing();

            if (disc.running) {
                float frac = (disc.totalStoreCount > 0)
                    ? std::clamp(static_cast<float>(disc.scannedCount) / static_cast<float>(disc.totalStoreCount), 0.0f, 1.0f)
                    : 0.0f;
                char dOverlay[128];
                if (disc.totalStoreCount > 0) {
                    std::snprintf(dOverlay, sizeof(dOverlay), "SCAN EN COURS : %d / %d JEUX GRATUITS (PAGE %d)",
                                  disc.scannedCount, disc.totalStoreCount, disc.pagesFetched);
                } else {
                    std::snprintf(dOverlay, sizeof(dOverlay), "SCAN EN COURS : %d JEUX TROUVES (PAGE %d)...",
                                  disc.scannedCount, disc.pagesFetched);
                }
                ImGui::ProgressBar(frac, ImVec2(-18.0f, 22.0f), dOverlay);
            }

            if (prog.running || prog.processed > 0) {
                float frac = (prog.totalToClaim > 0)
                    ? static_cast<float>(prog.processed) / static_cast<float>(prog.totalToClaim)
                    : 0.0f;
                char overlay[160];
                std::snprintf(overlay, sizeof(overlay), "CLAIM : %d / %d  (%d AJOUTES  •  %d POSSEDES  •  %d ECHECS)",
                              prog.processed, prog.totalToClaim, prog.succeeded, prog.alreadyOwned, prog.failed);
                ImGui::ProgressBar(frac, ImVec2(-18.0f, 22.0f), overlay);

                if (prog.cooldownSecondsRemaining > 0) {
                    int mins = prog.cooldownSecondsRemaining / 60;
                    int secs = prog.cooldownSecondsRemaining % 60;
                    ImGui::TextColored(colors::AccentAmber,
                        "Limite Steam (~50/h) atteinte — Reprise automatique dans %dm %02ds...",
                        mins, secs);
                } else if (prog.running && !prog.currentPackageName.empty()) {
                    ImGui::TextColored(colors::SteamCyan, "En cours : %s", prog.currentPackageName.c_str());
                }
            } else if (!disc.running) {
                ImGui::TextColored(colors::TextMuted,
                    "Aucune limite : indexation integrale du Steam Store et reprise automatique apres chaque plafond horaire Steam.");
            }

            ImGui::Unindent(14.0f);
            endDashedCard();

            ImGui::Spacing();

            // Gather & filter packages
            std::vector<FreePackage> packages;
            int cntPending = 0, cntClaimed = 0, cntOwned = 0;
            {
                std::lock_guard<std::mutex> lock(state.dataMutex);
                packages = state.freePackages;
            }

            std::vector<const FreePackage*> filtered;
            filtered.reserve(packages.size());
            for (const auto& p : packages) {
                if (p.status == PackageStatus::Pending) cntPending++;
                else if (p.status == PackageStatus::Claimed) cntClaimed++;
                else if (p.status == PackageStatus::AlreadyOwned) cntOwned++;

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
                filtered.push_back(&p);
            }

            ImGui::SetNextItemWidth(260.0f);
            ImGui::InputTextWithHint("##PkgSearch", "Rechercher nom, AppID ou SubID...", searchBuf, sizeof(searchBuf));
            ImGui::SameLine();
            const char* statuses[] = {"Tous les statuts", "En attente", "Recuperes", "Deja possedes", "Rate-limit / Echecs"};
            ImGui::SetNextItemWidth(185.0f);
            ImGui::Combo("##PkgStatus", &statusFilter, statuses, IM_ARRAYSIZE(statuses));
            ImGui::SameLine();
            ImGui::TextColored(colors::TextMuted,
                "TOTAL: %zu   •   ATTENTE: %d   •   RECUPERES: %d   •   POSSEDES: %d",
                packages.size(), cntPending, cntClaimed, cntOwned);

            ImGui::Spacing();

            // Virtualized 60 FPS SEEWORLD Table
            beginDashedCard("##PkgTableRegion", ImVec2(-20.0f, -14.0f), false);
            if (ImGui::BeginTable("##FreePkgTable", 6,
                                  ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                                  ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable)) {
                ImGui::TableSetupScrollFreeze(0, 1);
                ImGui::TableSetupColumn("ID", ImGuiTableColumnFlags_WidthFixed, 90.0f);
                ImGui::TableSetupColumn("NOM DU PACKAGE", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableSetupColumn("TYPE", ImGuiTableColumnFlags_WidthFixed, 80.0f);
                ImGui::TableSetupColumn("SOURCE", ImGuiTableColumnFlags_WidthFixed, 105.0f);
                ImGui::TableSetupColumn("STATUT", ImGuiTableColumnFlags_WidthFixed, 130.0f);
                ImGui::TableSetupColumn("ACTION", ImGuiTableColumnFlags_WidthFixed, 145.0f);
                ImGui::TableHeadersRow();

                ImGuiListClipper clipper;
                clipper.Begin(static_cast<int>(filtered.size()));
                while (clipper.Step()) {
                    for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
                        const FreePackage& p = *filtered[row];
                        ImGui::TableNextRow();
                        ImGui::TableSetColumnIndex(0);
                        ImGui::TextColored(colors::TextMuted, "%u", p.subId);

                        ImGui::TableSetColumnIndex(1);
                        ImGui::TextUnformatted(p.name.c_str());

                        ImGui::TableSetColumnIndex(2);
                        ImGui::TextColored(colors::TextMuted, "%s", p.packageType.c_str());

                        ImGui::TableSetColumnIndex(3);
                        ImGui::TextColored(colors::SteamBlue, "%s", p.source.c_str());

                        ImGui::TableSetColumnIndex(4);
                        ImVec4 col = colors::TextMuted;
                        if (p.status == PackageStatus::Claimed) col = colors::AccentGreen;
                        else if (p.status == PackageStatus::Pending) col = colors::SteamBlue;
                        else if (p.status == PackageStatus::RateLimited) col = colors::AccentAmber;
                        else if (p.status == PackageStatus::Failed) col = colors::AccentRed;
                        drawBadge(packageStatusToString(p.status), col);

                        ImGui::TableSetColumnIndex(5);
                        ImGui::PushID(static_cast<int>(p.subId));
                        if (ImGui::SmallButton("STEAM://")) {
                            app.openUrlInBrowser("steam://subscriptioninstall/" + std::to_string(p.subId));
                        }
                        ImGui::SameLine();
                        if (p.appId > 0 && ImGui::SmallButton("STORE")) {
                            app.openUrlInBrowser("https://store.steampowered.com/app/" + std::to_string(p.appId) + "/");
                        }
                        ImGui::PopID();
                    }
                }
                ImGui::EndTable();
            }
            endDashedCard();
            ImGui::EndTabItem();
        }

        // ============================================================
        // TAB 2: IMPORT STEAMDB LIST
        // ============================================================
        if (ImGui::BeginTabItem("IMPORTER STEAMDB / SUBIDS")) {
            ImGui::Spacing();
            beginDashedCard("##ImportCard", ImVec2(-20.0f, 360.0f), false);
            ImGui::Indent(14.0f);
            ImGui::Spacing();
            drawSectionHeading("Import JSON SteamDB ou liste brute de SubIDs", colors::SteamBlue);
            ImGui::Spacing();
            ImGui::InputTextMultiline("##ImportSubIds", importBuf, sizeof(importBuf), ImVec2(-18.0f, 235.0f));
            ImGui::Spacing();
            if (drawNavPill("Importer dans la file", true, ImVec2(240, 36))) {
                auto imported = state.claimer->importPackageList(importBuf);
                if (!imported.empty()) {
                    state.reloadFromDatabase();
                    importBuf[0] = '\0';
                }
            }
            ImGui::Unindent(14.0f);
            endDashedCard();
            ImGui::EndTabItem();
        }

        // ============================================================
        // TAB 3: BULK KEY REDEEMER (SMART WAIT & AUTO-RETRY)
        // ============================================================
        if (ImGui::BeginTabItem("ACTIVATION DE CLES EN MASSE")) {
            ImGui::Spacing();

            auto keyProg = state.keyRedeemer->getProgress();

            beginDashedCard("##BulkKeysCard", ImVec2(-20.0f, keyProg.running || keyProg.processed > 0 ? 295.0f : 245.0f), false);
            ImGui::Indent(14.0f);
            ImGui::Spacing();
            drawSectionHeading("Activateur Intelligent avec Attente & Reessai Automatique", colors::AccentGreen);
            ImGui::InputTextMultiline("##BulkKeysInput", keysBuf, sizeof(keysBuf), ImVec2(-18.0f, 115.0f));

            auto detected = KeyParser::extractKeys(keysBuf);
            ImGui::TextColored(colors::SteamCyan, "%zu CLE(S) DETECTEE(S)", detected.size());
            ImGui::SameLine();

            if (!keyProg.running) {
                ImGui::BeginDisabled(detected.empty());
                if (drawNavPill("Activer toutes les cles", true, ImVec2(225, 32))) {
                    app.triggerRedeemKeys(keysBuf, "Activation en masse");
                    keysBuf[0] = '\0';
                }
                ImGui::EndDisabled();
            } else {
                if (drawNavPill("Stopper l'activation", true, ImVec2(205, 32))) {
                    state.keyRedeemer->stop();
                }
            }

            ImGui::SameLine();
            ImGui::SetNextItemWidth(115.0f);
            if (ImGui::SliderInt("Delai (ms)", &state.config.keyRedeemDelayMs, 1000, 10000)) {
                state.config.save("config.json");
            }
            ImGui::SameLine();
            if (ImGui::Checkbox("Attendre & reessayer auto si cooldown Steam", &state.config.keyAutoRetryOnRateLimit)) {
                state.config.save("config.json");
            }

            if (keyProg.running || keyProg.processed > 0) {
                ImGui::Spacing();
                float kFrac = (keyProg.totalKeys > 0)
                    ? static_cast<float>(keyProg.processed) / static_cast<float>(keyProg.totalKeys)
                    : 0.0f;
                char kOv[180];
                std::snprintf(kOv, sizeof(kOv),
                              "CLES : %d / %d  (%d ACTIVEES  •  %d DEJA POSSEDEES  •  %d DOUBLONS/INVALIDES)",
                              keyProg.processed, keyProg.totalKeys,
                              keyProg.succeeded, keyProg.alreadyOwned, keyProg.duplicateOrInvalid);
                ImGui::ProgressBar(kFrac, ImVec2(-18.0f, 22.0f), kOv);

                if (keyProg.cooldownSecondsRemaining > 0) {
                    int mins = keyProg.cooldownSecondsRemaining / 60;
                    int secs = keyProg.cooldownSecondsRemaining % 60;
                    ImGui::TextColored(colors::AccentAmber,
                        "COOLDOWN STEAM EN COURS : Attente automatique de %dm %02ds avant de REESSAYER la cle %s...",
                        mins, secs, keyProg.currentKey.c_str());
                } else if (keyProg.running && !keyProg.currentKey.empty()) {
                    ImGui::TextColored(colors::SteamCyan, "Activation en cours : %s", keyProg.currentKey.c_str());
                }
            }

            ImGui::Unindent(14.0f);
            endDashedCard();

            ImGui::Spacing();
            beginDashedCard("##KeyHistoryRegion", ImVec2(-20.0f, -14.0f), false);
            if (ImGui::BeginTable("##KeyHistTable", 4,
                                  ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_ScrollY)) {
                ImGui::TableSetupScrollFreeze(0, 1);
                ImGui::TableSetupColumn("CLE", ImGuiTableColumnFlags_WidthFixed, 195.0f);
                ImGui::TableSetupColumn("STATUT", ImGuiTableColumnFlags_WidthFixed, 125.0f);
                ImGui::TableSetupColumn("SOURCE", ImGuiTableColumnFlags_WidthFixed, 140.0f);
                ImGui::TableSetupColumn("REPONSE STEAM", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableHeadersRow();

                std::vector<SteamKeyEntry> history;
                {
                    std::lock_guard<std::mutex> lock(state.dataMutex);
                    history = state.keyHistory;
                }
                for (const auto& k : history) {
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    ImGui::TextUnformatted(k.key.c_str());

                    ImGui::TableSetColumnIndex(1);
                    ImVec4 col = colors::TextMuted;
                    if (k.status == KeyRedeemStatus::Success) col = colors::AccentGreen;
                    else if (k.status == KeyRedeemStatus::Pending) col = colors::SteamCyan;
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
            endDashedCard();
            ImGui::EndTabItem();
        }

        ImGui::EndTabBar();
    }
}

} // namespace steamvault::ui
