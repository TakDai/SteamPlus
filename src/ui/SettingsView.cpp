#include "ui/AppUI.hpp"
#include "core/Logger.hpp"
#include "ui/Theme.hpp"

#include <cstring>
#include <imgui.h>

namespace steamvault::ui {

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
    ImGui::TextUnformatted("Parametres & Connexion Steam");
    ImGui::SetWindowFontScale(1.0f);
    ImGui::TextColored(colors::TextMuted,
        "Configure ta cle Steam Web API et tes cookies de session pour debloquer toutes les automatisations.");
    ImGui::Spacing();

    // Section 1: Steam Web API
    ImGui::BeginChild("##SettingsScroll", ImVec2(-16.0f, -12.0f), ImGuiChildFlags_None);

    ImGui::BeginChild("##SecApi", ImVec2(0.0f, 185.0f), ImGuiChildFlags_Borders);
    ImGui::TextColored(colors::SteamCyan, "1. Steam Web API (Bibliotheque, Profil & Statistiques)");
    ImGui::Spacing();

    ImGui::SetNextItemWidth(380.0f);
    ImGui::InputText("Cle Steam Web API", apiKeyBuf, sizeof(apiKeyBuf), ImGuiInputTextFlags_Password);
    ImGui::SameLine();
    if (ImGui::SmallButton("Obtenir ma cle")) {
        app.openUrlInBrowser("https://steamcommunity.com/dev/apikey");
    }

    ImGui::SetNextItemWidth(260.0f);
    ImGui::InputText("SteamID64", steamIdBuf, sizeof(steamIdBuf));

    ImGui::SetNextItemWidth(260.0f);
    ImGui::InputTextWithHint("Pseudo URL personnalisee", "ex: gabelogannewell", vanityBuf, sizeof(vanityBuf));
    ImGui::SameLine();
    if (ImGui::Button("Resoudre en SteamID64", ImVec2(180, 26))) {
        auto resolved = state.steamApi->resolveVanityUrl(apiKeyBuf, vanityBuf);
        if (resolved) {
            std::strncpy(steamIdBuf, resolved->c_str(), sizeof(steamIdBuf) - 1);
            Logger::instance().success("Config", "SteamID64 resolu : " + *resolved);
        } else {
            Logger::instance().error("Config", "Impossible de resoudre ce pseudo Steam.");
        }
    }
    ImGui::EndChild();

    ImGui::Spacing();

    // Section 2: Steam Session Cookies
    ImGui::BeginChild("##SecCookies", ImVec2(0.0f, 185.0f), ImGuiChildFlags_Borders);
    ImGui::TextColored(colors::AccentGreen, "2. Session Store / Community (Claim Free Packages, Cles & Scan Badges)");
    ImGui::TextColored(colors::TextMuted,
        "Sur store.steampowered.com (connecte), ouvre F12 -> Application -> Cookies et copie 'sessionid' et 'steamLoginSecure'.");
    ImGui::Spacing();

    ImGui::SetNextItemWidth(380.0f);
    ImGui::InputText("Cookie sessionid", sessionIdBuf, sizeof(sessionIdBuf));
    ImGui::SetNextItemWidth(520.0f);
    ImGui::InputText("Cookie steamLoginSecure", loginSecureBuf, sizeof(loginSecureBuf), ImGuiInputTextFlags_Password);
    ImGui::EndChild();

    ImGui::Spacing();

    // Section 3: Modules Tuning
    ImGui::BeginChild("##SecModules", ImVec2(0.0f, 225.0f), ImGuiChildFlags_Borders);
    ImGui::TextColored(colors::AccentAmber, "3. Reglages des Modules");
    ImGui::Spacing();

    ImGui::SetNextItemWidth(140.0f);
    ImGui::SliderInt("Taille batch Free Packages (max ~50/h)", &state.config.claimBatchSize, 5, 50);
    ImGui::SetNextItemWidth(140.0f);
    ImGui::SliderInt("Delai entre requetes (ms)", &state.config.claimDelayMs, 1000, 10000);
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

    // Save button
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14f, 0.58f, 0.32f, 1.0f));
    if (ImGui::Button("Sauvegarder la Configuration", ImVec2(240, 38))) {
        state.config.steamApiKey = apiKeyBuf;
        state.config.steamId64 = steamIdBuf;
        state.config.vanityName = vanityBuf;
        state.config.sessionId = sessionIdBuf;
        state.config.steamLoginSecure = loginSecureBuf;
        state.config.steamApiLibPath = steamLibBuf;
        if (state.config.save("config.json")) {
            Logger::instance().success("Config", "Configuration sauvegardee dans config.json.");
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
