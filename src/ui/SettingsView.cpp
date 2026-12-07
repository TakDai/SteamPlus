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

    // Soft chalk-white QR frame (12px SEEWORLD radius) for instant mobile scanning
    draw->AddRectFilled(pos, ImVec2(pos.x + displaySize, pos.y + displaySize),
                        IM_COL32(244, 245, 248, 255), 12.0f);

    for (int y = 0; y < info.qrSize; ++y) {
        for (int x = 0; x < info.qrSize; ++x) {
            if (info.qrModules[static_cast<size_t>(y * info.qrSize + x)]) {
                float x0 = pos.x + static_cast<float>(x + quietZone) * cellSize;
                float y0 = pos.y + static_cast<float>(y + quietZone) * cellSize;
                draw->AddRectFilled(ImVec2(x0, y0),
                                    ImVec2(x0 + cellSize + 0.35f, y0 + cellSize + 0.35f),
                                    IM_COL32(20, 22, 26, 255));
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
        ImVec2 dotPos = ImGui::GetCursorScreenPos();
        ImGui::GetWindowDrawList()->AddCircleFilled(
            ImVec2(dotPos.x + 5.0f, dotPos.y + 8.0f), 4.5f,
            ImGui::ColorConvertFloat4ToU32(colors::AccentGreen));
        ImGui::Dummy(ImVec2(14.0f, 16.0f));
        ImGui::SameLine(0.0f, 4.0f);

        if (fonts().bold) ImGui::PushFont(fonts().bold);
        ImGui::TextColored(colors::AccentGreen, "SESSION STEAM ACTIVE  •  %s", state.config.accountName.c_str());
        if (fonts().bold) ImGui::PopFont();

        ImGui::TextColored(colors::TextMuted, "SteamID64 : %s   |   Bibliotheque, Free Packages, Cles & Cartes debloques.",
                           state.config.steamId64.c_str());
        ImGui::Spacing();
        if (drawNavPill("Rafraichir Session", false, ImVec2(180, 32))) {
            app.triggerRefreshSession();
        }
        ImGui::SameLine();
        if (drawNavPill("Sync mes Jeux", true, ImVec2(160, 32))) {
            app.triggerSyncLibrary(false);
        }
        ImGui::SameLine();
        if (drawNavPill("Deconnexion", false, ImVec2(145, 32))) {
            app.logoutSteam();
        }
        return;
    }

    ImGui::TextWrapped("Connecte-toi simplement a ton compte Steam : aucune cle API ni cookie manuel a copier.");
    ImGui::Spacing();

    if (ImGui::BeginTabBar("##SteamAuthTabs")) {
        if (ImGui::BeginTabItem("QR CODE (MOBILE)")) {
            ImGui::Spacing();

            if (authInfo.state == AuthState::WaitingForQrScan && authInfo.qrSize > 0) {
                float qrDisplaySize = inModal ? 205.0f : 185.0f;
                float availX = ImGui::GetContentRegionAvail().x;
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, (availX - qrDisplaySize) * 0.5f));
                drawQrCodeWidget(authInfo, qrDisplaySize);

                ImGui::Spacing();
                ImGui::TextColored(authInfo.hadRemoteInteraction ? colors::AccentGreen : colors::SteamCyan,
                                   "%s", authInfo.statusMessage.c_str());
                ImGui::Spacing();
                if (drawNavPill("Regenerer QR Code", false, ImVec2(195, 32))) {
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
                if (drawNavPill("Generer le QR Code Steam", true, ImVec2(245, 38))) {
                    state.steamAuth->startQrLogin(state.config, [&app](bool ok) {
                        if (ok) app.triggerSyncLibrary(false);
                    });
                }

                if (authInfo.state == AuthState::Error && !authInfo.statusMessage.empty()) {
                    ImGui::Spacing();
                    ImGui::TextColored(colors::AccentRed, "%s", authInfo.statusMessage.c_str());
                }
            }
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("IDENTIFIANT & MOT DE PASSE")) {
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
            if (drawNavPill("Se connecter", true, ImVec2(175, 34))) {
                std::string u = userBuf;
                std::string p = passBuf;
                std::memset(passBuf, 0, sizeof(passBuf));
                state.steamAuth->startCredentialsLogin(u, p, state.config, [&app](bool ok) {
                    if (ok) app.triggerSyncLibrary(false);
                });
            }
            ImGui::EndDisabled();

            if (!authInfo.statusMessage.empty()) {
                ImGui::Spacing();
                ImGui::TextWrapped("%s", authInfo.statusMessage.c_str());
            }

            if (authInfo.state == AuthState::WaitingForGuardCode ||
                (authInfo.state == AuthState::WaitingForDeviceConfirm && authInfo.guardCodeType > 0)) {
                ImGui::Spacing();
                ImGui::SetNextItemWidth(160.0f);
                ImGui::InputTextWithHint("##GuardCode", "Code 5 car.", guardBuf, sizeof(guardBuf));
                ImGui::SameLine();
                if (drawNavPill("Valider", true, ImVec2(125, 30)) && guardBuf[0] != '\0') {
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
    static char sessionIdBuf[128] = "";
    static char loginSecureBuf[1024] = "";
    static char steamLibBuf[256] = "";
    static char discordHookBuf[512] = "";

    if (!initialized) {
        std::strncpy(apiKeyBuf, state.config.steamApiKey.c_str(), sizeof(apiKeyBuf) - 1);
        std::strncpy(steamIdBuf, state.config.steamId64.c_str(), sizeof(steamIdBuf) - 1);
        std::strncpy(sessionIdBuf, state.config.sessionId.c_str(), sizeof(sessionIdBuf) - 1);
        std::strncpy(loginSecureBuf, state.config.steamLoginSecure.c_str(), sizeof(loginSecureBuf) - 1);
        std::strncpy(steamLibBuf, state.config.steamApiLibPath.c_str(), sizeof(steamLibBuf) - 1);
        std::strncpy(discordHookBuf, state.config.discordWebhookUrl.c_str(), sizeof(discordHookBuf) - 1);
        initialized = true;
    }

    if (fonts().title) ImGui::PushFont(fonts().title);
    ImGui::TextColored(colors::TextPrimary, "P A R A M E T R E S   &   C O M P T E   S T E A M");
    if (fonts().title) ImGui::PopFont();
    ImGui::TextColored(colors::TextMuted, "Identite visuelle SEEWORLD (Sombre Pale • Glacial Indifference • Pointilles 2px).");
    drawDashedSeparator();
    ImGui::Spacing();

    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
    ImGui::BeginChild("##SettingsScroll", ImVec2(-20.0f, -14.0f), ImGuiChildFlags_None);

    // Section 1: 1-Click Native Steam Login
    beginDashedCard("##SecNativeLogin", ImVec2(0.0f, state.config.isLoggedIn() ? 148.0f : 365.0f), false);
    ImGui::Indent(16.0f);
    ImGui::Spacing();
    drawSectionHeading("1. Connexion directe a Steam", colors::SteamBlue);
    ImGui::Spacing();
    renderSteamLoginPanel(state, app, false);
    ImGui::Unindent(16.0f);
    endDashedCard();

    ImGui::Spacing();

    // Section 2: Modules Tuning
    beginDashedCard("##SecModules", ImVec2(0.0f, 325.0f), false);
    ImGui::Indent(16.0f);
    ImGui::Spacing();
    drawSectionHeading("2. Reglages des Modules (Packages, Cles & Succes)", colors::AccentAmber);
    ImGui::Spacing();

    ImGui::SetNextItemWidth(130.0f);
    ImGui::InputInt("Limite batch Free Packages (0 = ILLIMITE)", &state.config.claimBatchSize);
    if (state.config.claimBatchSize < 0) state.config.claimBatchSize = 0;
    ImGui::SameLine();
    ImGui::SetNextItemWidth(130.0f);
    ImGui::SliderInt("Delai Packages (ms)", &state.config.claimDelayMs, 300, 5000);
    ImGui::Checkbox("Mode Marathon Packages : pause & reprise auto si limite Steam (~50/h)", &state.config.autoCooldownOnRateLimit);

    drawDashedSeparator();
    ImGui::SetNextItemWidth(130.0f);
    ImGui::SliderInt("Delai entre Cles Steam (ms)", &state.config.keyRedeemDelayMs, 1000, 10000);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(130.0f);
    ImGui::SliderInt("Attente Cooldown Cles (min)", &state.config.keyCooldownMinutes, 15, 90);
    ImGui::Checkbox("Activateur de Cles : attendre & reessayer automatiquement la meme cle apres cooldown", &state.config.keyAutoRetryOnRateLimit);

    drawDashedSeparator();
    ImGui::Checkbox("GamerPower API", &state.config.enableGamerPower);
    ImGui::SameLine();
    ImGui::Checkbox("Sources Reddit", &state.config.enableRedditFeeds);
    ImGui::SameLine();
    ImGui::Checkbox("Promotions Steam -100%", &state.config.enableSteam100Off);
    ImGui::SameLine();
    ImGui::Checkbox("Exclure jeux VAC (Succes Masse)", &state.config.skipProtectedVacGames);

    drawDashedSeparator();
    ImGui::SetNextItemWidth(140.0f);
    ImGui::SliderInt("Intervalle scan badges (min)", &state.config.badgePollIntervalMinutes, 5, 60);
    ImGui::SetNextItemWidth(360.0f);
    ImGui::InputTextWithHint("libsteam_api.so / steam_api64.dll",
                             "Optionnel (auto-detection)", steamLibBuf, sizeof(steamLibBuf));
    ImGui::Unindent(16.0f);
    endDashedCard();

    ImGui::Spacing();

    // Section 3: Auto-Pilot 24/7 & Discord Webhook
    beginDashedCard("##SecAutoPilot", ImVec2(0.0f, 175.0f), false);
    ImGui::Indent(16.0f);
    ImGui::Spacing();
    drawSectionHeading("3. Mode Auto-Pilote 24/7 & Alertes Discord", colors::AccentGreen);
    ImGui::Spacing();

    ImGui::Checkbox("Activer Auto-Pilote au demarrage", &state.config.autoPilotEnabled);
    ImGui::SameLine();
    ImGui::Checkbox("Claim auto des promotions Steam -100%", &state.config.autoClaimFree100Off);

    ImGui::SetNextItemWidth(140.0f);
    ImGui::SliderInt("Cycle de veille (minutes)", &state.config.autoPilotIntervalMinutes, 5, 180);

    ImGui::SetNextItemWidth(420.0f);
    ImGui::InputTextWithHint("Discord Webhook URL", "https://discord.com/api/webhooks/...", discordHookBuf, sizeof(discordHookBuf));
    ImGui::SameLine();
    if (drawNavPill("Tester Webhook", false, ImVec2(145, 28)) && discordHookBuf[0] != '\0') {
        std::string url = discordHookBuf;
        if (state.wishlist->sendDiscordAlert(url, "Test SteamPlus v0.5", "Les alertes Discord SteamPlus sont operationnelles !")) {
            Logger::instance().success("Discord", "Message de test envoye sur Discord !");
        } else {
            Logger::instance().error("Discord", "Echec de l'envoi sur le Webhook Discord.");
        }
    }
    ImGui::Unindent(16.0f);
    endDashedCard();

    ImGui::Spacing();

    if (ImGui::CollapsingHeader("CONFIGURATION AVANCEE / MANUELLE (OPTIONNELLE)")) {
        beginDashedCard("##SecAdvanced", ImVec2(0.0f, 215.0f), false);
        ImGui::Indent(16.0f);
        ImGui::Spacing();
        ImGui::SetNextItemWidth(340.0f);
        ImGui::InputText("Cle Steam Web API", apiKeyBuf, sizeof(apiKeyBuf), ImGuiInputTextFlags_Password);
        ImGui::SetNextItemWidth(250.0f);
        ImGui::InputText("SteamID64", steamIdBuf, sizeof(steamIdBuf));
        ImGui::SetNextItemWidth(340.0f);
        ImGui::InputText("Cookie sessionid", sessionIdBuf, sizeof(sessionIdBuf));
        ImGui::SetNextItemWidth(450.0f);
        ImGui::InputText("Cookie steamLoginSecure", loginSecureBuf, sizeof(loginSecureBuf), ImGuiInputTextFlags_Password);
        ImGui::Unindent(16.0f);
        endDashedCard();
    }

    ImGui::Spacing();

    if (drawNavPill("Sauvegarder les Parametres", true, ImVec2(250, 38))) {
        if (apiKeyBuf[0] != '\0') state.config.steamApiKey = apiKeyBuf;
        if (steamIdBuf[0] != '\0' && state.config.steamId64.empty()) state.config.steamId64 = steamIdBuf;
        if (sessionIdBuf[0] != '\0' && state.config.sessionId.empty()) state.config.sessionId = sessionIdBuf;
        if (loginSecureBuf[0] != '\0' && state.config.steamLoginSecure.empty()) state.config.steamLoginSecure = loginSecureBuf;
        state.config.steamApiLibPath = steamLibBuf;
        state.config.discordWebhookUrl = discordHookBuf;
        if (state.config.save("config.json")) {
            Logger::instance().success("Config", "Parametres sauvegardes dans config.json.");
        }
    }

    ImGui::SameLine();
    if (drawNavPill("Charger Donnees Demo", false, ImVec2(220, 38))) {
        state.db.populateDemoData();
        state.reloadFromDatabase();
    }

    ImGui::EndChild();
    ImGui::PopStyleColor();
}

} // namespace steamvault::ui
