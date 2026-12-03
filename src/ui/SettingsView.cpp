#include "ui/AppUI.hpp"
#include "core/Logger.hpp"
#include "ui/Theme.hpp"

#include <cstring>
#include <imgui.h>

namespace steamvault::ui {

namespace {

void drawQrCodeWidget(const AuthSessionInfo& info, float displaySize) {
    if (info.qrSize <= 0 || info.qrModules.empty()) return;

    const int quietZone = 2;
    const int totalModules = info.qrSize + quietZone * 2;
    const float cellSize = displaySize / static_cast<float>(totalModules);

    ImVec2 pos = ImGui::GetCursorScreenPos();
    ImDrawList* draw = ImGui::GetWindowDrawList();

    // Crisp white background for instant phone camera scanning
    draw->AddRectFilled(pos, ImVec2(pos.x + displaySize, pos.y + displaySize),
                        IM_COL32(255, 255, 255, 255), 8.0f);

    for (int y = 0; y < info.qrSize; ++y) {
        for (int x = 0; x < info.qrSize; ++x) {
            if (info.qrModules[static_cast<size_t>(y * info.qrSize + x)]) {
                float x0 = pos.x + static_cast<float>(x + quietZone) * cellSize;
                float y0 = pos.y + static_cast<float>(y + quietZone) * cellSize;
                draw->AddRectFilled(ImVec2(x0, y0),
                                    ImVec2(x0 + cellSize + 0.35f, y0 + cellSize + 0.35f),
                                    IM_COL32(15, 23, 34, 255));
            }
        }
    }

    ImGui::Dummy(ImVec2(displaySize, displaySize));
}

} // namespace

void renderSteamLoginPanel(AppState& state, AppUI& app, bool inModal) {
    static char userBuf[128] = "";
    static char passBuf[128] = "";
    static char guardBuf[16] = "";

    auto authInfo = state.steamAuth->getStatus();

    if (state.config.isLoggedIn()) {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.09f, 0.20f, 0.14f, 0.85f));
        ImGui::BeginChild("##LoggedInCard", ImVec2(0.0f, 108.0f), ImGuiChildFlags_Borders);
        ImGui::TextColored(colors::AccentGreen, "Connecte a Steam !");
        ImGui::Spacing();
        ImGui::Text("Compte : %s", state.config.accountName.c_str());
        ImGui::TextColored(colors::TextMuted, "SteamID64 : %s  |  Tout est pret (Bibliotheque, Free Packages, Cles, Cartes)",
                           state.config.steamId64.c_str());
        ImGui::Spacing();
        if (ImGui::Button("Rafraichir la session", ImVec2(170, 28))) {
            app.triggerRefreshSession();
        }
        ImGui::SameLine();
        if (ImGui::Button("Synchroniser mes jeux", ImVec2(175, 28))) {
            app.triggerSyncLibrary(false);
        }
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Button, colors::AccentRed);
        if (ImGui::Button("Deconnexion", ImVec2(120, 28))) {
            app.logoutSteam();
        }
        ImGui::PopStyleColor();
        ImGui::EndChild();
        ImGui::PopStyleColor();
        return;
    }

    ImGui::TextWrapped("Connecte-toi simplement a ton compte Steam : aucune cle API ni cookie manuel a copier !");
    ImGui::Spacing();

    if (ImGui::BeginTabBar("##SteamAuthTabs")) {
        // ============================================================
        // TAB 1: QR CODE (1-scan via Steam Mobile App)
        // ============================================================
        if (ImGui::BeginTabItem("QR Code (Recommandé)")) {
            ImGui::Spacing();

            if (authInfo.state == AuthState::WaitingForQrScan && authInfo.qrSize > 0) {
                float qrDisplaySize = inModal ? 210.0f : 190.0f;
                float availX = ImGui::GetContentRegionAvail().x;
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, (availX - qrDisplaySize) * 0.5f));
                drawQrCodeWidget(authInfo, qrDisplaySize);

                ImGui::Spacing();
                ImGui::TextColored(authInfo.hadRemoteInteraction ? colors::AccentGreen : colors::SteamCyan,
                                   "%s", authInfo.statusMessage.c_str());
                ImGui::Spacing();
                if (ImGui::Button("Annuler / Regenerer QR", ImVec2(190, 28))) {
                    state.steamAuth->startQrLogin(state.config, [&app](bool ok) {
                        if (ok) app.triggerSyncLibrary(false);
                    });
                }
            } else if (authInfo.state == AuthState::Finalizing) {
                ImGui::TextColored(colors::AccentGreen, "%s", authInfo.statusMessage.c_str());
            } else {
                ImGui::TextColored(colors::TextMuted,
                    "Ouvre l'application mobile Steam -> onglet Steam Guard -> Scanner un code QR.");
                ImGui::Spacing();
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14f, 0.58f, 0.32f, 1.0f));
                if (ImGui::Button("Generer le QR Code Steam", ImVec2(230, 38))) {
                    state.steamAuth->startQrLogin(state.config, [&app](bool ok) {
                        if (ok) app.triggerSyncLibrary(false);
                    });
                }
                ImGui::PopStyleColor();

                if (authInfo.state == AuthState::Error && !authInfo.statusMessage.empty()) {
                    ImGui::Spacing();
                    ImGui::TextColored(colors::AccentRed, "%s", authInfo.statusMessage.c_str());
                }
            }
            ImGui::EndTabItem();
        }

        // ============================================================
        // TAB 2: IDENTIFIANT & MOT DE PASSE + STEAM GUARD
        // ============================================================
        if (ImGui::BeginTabItem("Identifiant & Mot de passe")) {
            ImGui::Spacing();
            ImGui::SetNextItemWidth(300.0f);
            ImGui::InputText("Nom de compte Steam", userBuf, sizeof(userBuf));
            ImGui::SetNextItemWidth(300.0f);
            ImGui::InputText("Mot de passe", passBuf, sizeof(passBuf), ImGuiInputTextFlags_Password);
            ImGui::Spacing();

            bool busy = (authInfo.state == AuthState::WaitingForDeviceConfirm ||
                         authInfo.state == AuthState::WaitingForGuardCode ||
                         authInfo.state == AuthState::Finalizing);

            ImGui::BeginDisabled(busy || userBuf[0] == '\0' || passBuf[0] == '\0');
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14f, 0.58f, 0.32f, 1.0f));
            if (ImGui::Button("Se connecter", ImVec2(170, 34))) {
                std::string u = userBuf;
                std::string p = passBuf;
                std::memset(passBuf, 0, sizeof(passBuf)); // Wipe password from UI buffer immediately
                state.steamAuth->startCredentialsLogin(u, p, state.config, [&app](bool ok) {
                    if (ok) app.triggerSyncLibrary(false);
                });
            }
            ImGui::PopStyleColor();
            ImGui::EndDisabled();

            if (!authInfo.statusMessage.empty()) {
                ImGui::Spacing();
                ImVec4 msgCol = (authInfo.state == AuthState::Error) ? colors::AccentRed : colors::SteamCyan;
                ImGui::TextWrapped("%s", authInfo.statusMessage.c_str());
                (void)msgCol;
            }

            if (authInfo.state == AuthState::WaitingForGuardCode ||
                (authInfo.state == AuthState::WaitingForDeviceConfirm && authInfo.guardCodeType > 0)) {
                ImGui::Spacing();
                ImGui::SetNextItemWidth(160.0f);
                ImGui::InputTextWithHint("##GuardCode", "Code 5 car.", guardBuf, sizeof(guardBuf));
                ImGui::SameLine();
                if (ImGui::Button("Valider le code", ImVec2(140, 28)) && guardBuf[0] != '\0') {
                    state.steamAuth->submitSteamGuardCode(guardBuf);
                    guardBuf[0] = '\0';
                }
            }
            ImGui::EndTabItem();
        }

        ImGui::EndTabBar();
    }
}

void renderSettingsView(AppState& state, AppUI& app) {
    static bool initialized = false;
    static char apiKeyBuf[128] = "";
    static char steamIdBuf[64] = "";
    static char vanityBuf[128] = "";
    static char sessionIdBuf[128] = "";
    static char loginSecureBuf[1024] = "";
    static char steamLibBuf[256] = "";

    if (!initialized) {
        std::strncpy(apiKeyBuf, state.config.steamApiKey.c_str(), sizeof(apiKeyBuf) - 1);
        std::strncpy(steamIdBuf, state.config.steamId64.c_str(), sizeof(steamIdBuf) - 1);
        std::strncpy(vanityBuf, state.config.vanityName.c_str(), sizeof(vanityBuf) - 1);
        std::strncpy(sessionIdBuf, state.config.sessionId.c_str(), sizeof(sessionIdBuf) - 1);
        std::strncpy(loginSecureBuf, state.config.steamLoginSecure.c_str(), sizeof(loginSecureBuf) - 1);
        std::strncpy(steamLibBuf, state.config.steamApiLibPath.c_str(), sizeof(steamLibBuf) - 1);
        initialized = true;
    }

    ImGui::SetWindowFontScale(1.35f);
    ImGui::TextUnformatted("Connexion Steam & Parametres");
    ImGui::SetWindowFontScale(1.0f);
    ImGui::Spacing();

    ImGui::BeginChild("##SettingsScroll", ImVec2(-16.0f, -12.0f), ImGuiChildFlags_None);

    // Section 1: 1-Click Native Steam Login
    ImGui::BeginChild("##SecNativeLogin", ImVec2(0.0f, state.config.isLoggedIn() ? 145.0f : 360.0f), ImGuiChildFlags_Borders);
    ImGui::TextColored(colors::SteamCyan, "1. Connexion directe a Steam (tout-en-un)");
    ImGui::Spacing();
    renderSteamLoginPanel(state, app, false);
    ImGui::EndChild();

    ImGui::Spacing();

    // Section 2: Modules Tuning
    ImGui::BeginChild("##SecModules", ImVec2(0.0f, 255.0f), ImGuiChildFlags_Borders);
    ImGui::TextColored(colors::AccentAmber, "2. Reglages des Modules");
    ImGui::Spacing();

    ImGui::SetNextItemWidth(140.0f);
    ImGui::InputInt("Limite batch Free Packages (0 = ILLIMITE)", &state.config.claimBatchSize);
    if (state.config.claimBatchSize < 0) state.config.claimBatchSize = 0;
    ImGui::SetNextItemWidth(140.0f);
    ImGui::SliderInt("Delai entre requetes (ms)", &state.config.claimDelayMs, 300, 5000);
    ImGui::Checkbox("Mode Marathon : pause auto si limite Steam (~50/h) puis reprise auto", &state.config.autoCooldownOnRateLimit);
    ImGui::Checkbox("Ignorer Demos & Outils lors du claim auto", &state.config.skipDemosAndTools);

    ImGui::Separator();
    ImGui::Checkbox("Source GamerPower API", &state.config.enableGamerPower);
    ImGui::SameLine();
    ImGui::Checkbox("Sources Reddit (FreeGamesOnSteam, FreeGameFindings...)", &state.config.enableRedditFeeds);
    ImGui::SameLine();
    ImGui::Checkbox("Promotions Steam -100%", &state.config.enableSteam100Off);

    ImGui::Separator();
    ImGui::SetNextItemWidth(140.0f);
    ImGui::SliderInt("Intervalle scan badges (min)", &state.config.badgePollIntervalMinutes, 5, 60);
    ImGui::SetNextItemWidth(380.0f);
    ImGui::InputTextWithHint("Chemin libsteam_api.so / steam_api64.dll (optionnel)",
                             "Laisser vide pour detection auto", steamLibBuf, sizeof(steamLibBuf));
    ImGui::EndChild();

    ImGui::Spacing();

    // Section 3: Optional Advanced Manual Overrides (collapsed by default)
    if (ImGui::CollapsingHeader("Configuration avancee / manuelle (optionnelle)")) {
        ImGui::BeginChild("##SecAdvanced", ImVec2(0.0f, 230.0f), ImGuiChildFlags_Borders);
        ImGui::TextColored(colors::TextMuted,
            "Uniquement si tu souhaites renseigner une cle Web API ou des cookies manuellement :");
        ImGui::Spacing();
        ImGui::SetNextItemWidth(360.0f);
        ImGui::InputText("Cle Steam Web API (optionnel)", apiKeyBuf, sizeof(apiKeyBuf), ImGuiInputTextFlags_Password);
        ImGui::SetNextItemWidth(260.0f);
        ImGui::InputText("SteamID64", steamIdBuf, sizeof(steamIdBuf));
        ImGui::SetNextItemWidth(360.0f);
        ImGui::InputText("Cookie sessionid", sessionIdBuf, sizeof(sessionIdBuf));
        ImGui::SetNextItemWidth(480.0f);
        ImGui::InputText("Cookie steamLoginSecure", loginSecureBuf, sizeof(loginSecureBuf), ImGuiInputTextFlags_Password);
        ImGui::EndChild();
    }

    ImGui::Spacing();

    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14f, 0.58f, 0.32f, 1.0f));
    if (ImGui::Button("Sauvegarder les Parametres", ImVec2(230, 38))) {
        if (apiKeyBuf[0] != '\0') state.config.steamApiKey = apiKeyBuf;
        if (steamIdBuf[0] != '\0' && state.config.steamId64.empty()) state.config.steamId64 = steamIdBuf;
        if (sessionIdBuf[0] != '\0' && state.config.sessionId.empty()) state.config.sessionId = sessionIdBuf;
        if (loginSecureBuf[0] != '\0' && state.config.steamLoginSecure.empty()) state.config.steamLoginSecure = loginSecureBuf;
        state.config.steamApiLibPath = steamLibBuf;
        if (state.config.save("config.json")) {
            Logger::instance().success("Config", "Parametres sauvegardes dans config.json.");
        }
    }
    ImGui::PopStyleColor();

    ImGui::SameLine();
    if (ImGui::Button("Charger Donnees de Demonstration", ImVec2(240, 38))) {
        state.db.populateDemoData();
        state.reloadFromDatabase();
    }

    ImGui::EndChild();
}

} // namespace steamvault::ui
