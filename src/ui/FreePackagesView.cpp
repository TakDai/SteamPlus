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

    ImGui::SetWindowFontScale(1.35f);
    ImGui::TextUnformatted("Free Packages (TOUS les jeux gratuits Steam) & Activation de Cles");
    ImGui::SetWindowFontScale(1.0f);
    ImGui::TextColored(colors::TextMuted,
        "Scan illimite de tout le catalogue gratuit Steam (73 000+ jeux/DLC) + mode Marathon avec reprise auto apres limite Steam.");
    ImGui::Spacing();

    if (ImGui::BeginTabBar("##FreePkgTabs")) {
        // ============================================================
        // TAB 1: FREE PACKAGES (UNLIMITED)
        // ============================================================
        if (ImGui::BeginTabItem("Free Packages Steam (Illimite)")) {
            ImGui::Spacing();

            auto disc = state.claimer->getDiscoveryProgress();
            auto prog = state.claimer->getProgress();

            // Controls bar
            ImGui::BeginChild("##PkgControls", ImVec2(-16.0f, 134.0f), ImGuiChildFlags_Borders);

            // Row 1: Unlimited Scanner + Unlimited Claimer
            if (!disc.running) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.10f, 0.50f, 0.85f, 1.0f));
                if (ImGui::Button("Scanner TOUS les jeux gratuits (Illimite)", ImVec2(290, 34))) {
                    state.claimer->startDiscovery(0, [&state]() {
                        state.reloadFromDatabase();
                    });
                }
                ImGui::PopStyleColor();
            } else {
                ImGui::PushStyleColor(ImGuiCol_Button, colors::AccentAmber);
                if (ImGui::Button("Arreter le Scan", ImVec2(170, 34))) {
                    state.claimer->stopDiscovery();
                }
                ImGui::PopStyleColor();
            }

            ImGui::SameLine();

            if (!prog.running) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14f, 0.58f, 0.32f, 1.0f));
                if (ImGui::Button("TOUT RECUPERER (Mode Marathon Illimite)", ImVec2(300, 34))) {
                    state.claimer->startBatchClaim(state.config, [&state]() {
                        state.reloadFromDatabase();
                    });
                }
                ImGui::PopStyleColor();
            } else {
                ImGui::PushStyleColor(ImGuiCol_Button, colors::AccentRed);
                if (ImGui::Button("Arreter la Recuperation", ImVec2(195, 34))) {
                    state.claimer->stopBatchClaim();
                }
                ImGui::PopStyleColor();
            }

            ImGui::SameLine();
            if (ImGui::Button("Ouvrir SteamDB", ImVec2(130, 34))) {
                app.openUrlInBrowser("https://steamdb.info/freepackages/?no_filters=1");
            }

            ImGui::Spacing();

            // Live Discovery Progress Bar
            if (disc.running) {
                float frac = (disc.totalStoreCount > 0)
                    ? std::clamp(static_cast<float>(disc.scannedCount) / static_cast<float>(disc.totalStoreCount), 0.0f, 1.0f)
                    : 0.0f;
                char dOverlay[128];
                if (disc.totalStoreCount > 0) {
                    std::snprintf(dOverlay, sizeof(dOverlay), "Scan en cours : %d / %d jeux gratuits (page %d)",
                                  disc.scannedCount, disc.totalStoreCount, disc.pagesFetched);
                } else {
                    std::snprintf(dOverlay, sizeof(dOverlay), "Scan en cours : %d jeux trouves (page %d)...",
                                  disc.scannedCount, disc.pagesFetched);
                }
                ImGui::ProgressBar(frac, ImVec2(-1.0f, 22.0f), dOverlay);
            }

            // Live Claim Progress Bar
            if (prog.running || prog.processed > 0) {
                float frac = (prog.totalToClaim > 0)
                    ? static_cast<float>(prog.processed) / static_cast<float>(prog.totalToClaim)
                    : 0.0f;
                char overlay[160];
                std::snprintf(overlay, sizeof(overlay), "Claim : %d / %d  (%d ajoutes | %d deja possedes | %d echecs)",
                              prog.processed, prog.totalToClaim, prog.succeeded, prog.alreadyOwned, prog.failed);
                ImGui::ProgressBar(frac, ImVec2(-1.0f, 22.0f), overlay);

                if (prog.cooldownSecondsRemaining > 0) {
                    int mins = prog.cooldownSecondsRemaining / 60;
                    int secs = prog.cooldownSecondsRemaining % 60;
                    ImGui::TextColored(colors::AccentAmber,
                        "Limite Steam (~50/h) atteinte — Reprise automatique dans %dm %02ds (laisse l'appli ouverte)...",
                        mins, secs);
                } else if (prog.running && !prog.currentPackageName.empty()) {
                    ImGui::TextColored(colors::SteamCyan, "Recuperation en cours : %s", prog.currentPackageName.c_str());
                }
            } else if (!disc.running) {
                ImGui::TextColored(colors::TextMuted,
                    "Aucune limite : le scan recupere tout le catalogue gratuit Steam et le mode Marathon reprend automatiquement apres chaque limite horaire Steam.");
            }
            ImGui::EndChild();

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

            // Search, Filter & Counters row
            ImGui::SetNextItemWidth(260.0f);
            ImGui::InputTextWithHint("##PkgSearch", "Rechercher nom, AppID ou SubID...", searchBuf, sizeof(searchBuf));
            ImGui::SameLine();
            const char* statuses[] = {"Tous les statuts", "En attente", "Recuperes", "Deja possedes", "Rate-limit / Echecs"};
            ImGui::SetNextItemWidth(185.0f);
            ImGui::Combo("##PkgStatus", &statusFilter, statuses, IM_ARRAYSIZE(statuses));
            ImGui::SameLine();
            ImGui::TextColored(colors::SteamCyan,
                "Total: %zu  |  En attente: %d  |  Recuperes: %d  |  Possedes: %d",
                packages.size(), cntPending, cntClaimed, cntOwned);

            ImGui::Spacing();

            // Virtualized Packages Table (60 FPS even with 73,000+ rows via ImGuiListClipper!)
            ImGui::BeginChild("##PkgTableRegion", ImVec2(-16.0f, -12.0f), ImGuiChildFlags_Borders);
            if (ImGui::BeginTable("##FreePkgTable", 6,
                                  ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                                  ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable)) {
                ImGui::TableSetupScrollFreeze(0, 1);
                ImGui::TableSetupColumn("App/SubID", ImGuiTableColumnFlags_WidthFixed, 90.0f);
                ImGui::TableSetupColumn("Nom du Package", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, 75.0f);
                ImGui::TableSetupColumn("Source", ImGuiTableColumnFlags_WidthFixed, 105.0f);
                ImGui::TableSetupColumn("Statut", ImGuiTableColumnFlags_WidthFixed, 120.0f);
                ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthFixed, 140.0f);
                ImGui::TableHeadersRow();

                ImGuiListClipper clipper;
                clipper.Begin(static_cast<int>(filtered.size()));
                while (clipper.Step()) {
                    for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
                        const FreePackage& p = *filtered[row];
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
                "Colle n'importe quel texte (mail, Discord, liste de dev keys, giveaway...) : SteamPlus detecte et dedoublonne automatiquement toutes les cles Steam (XXXXX-XXXXX-XXXXX).");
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
