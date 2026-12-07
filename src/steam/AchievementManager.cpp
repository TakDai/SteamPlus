#include "steam/AchievementManager.hpp"
#include "core/Logger.hpp"

#include <array>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <regex>
#include <unordered_set>

namespace steamvault {

namespace {

std::string findIdlerExecutable() {
#ifdef _WIN32
    const std::string name = "steamvault-idler.exe";
#else
    const std::string name = "steamvault-idler";
#endif
    namespace fs = std::filesystem;
    if (fs::exists(fs::current_path() / name)) {
        return (fs::current_path() / name).string();
    }
    if (fs::exists(fs::current_path() / "build" / name)) {
        return (fs::current_path() / "build" / name).string();
    }
    return name;
}

} // namespace

AchievementManager::AchievementManager(const SteamApi& steamApi, Database& db)
    : steamApi_(steamApi), db_(db) {}

AchievementManager::~AchievementManager() {
    stopMassUnlock();
}

bool AchievementManager::isKnownVacProtectedGame(uint32_t appId) {
    static const std::unordered_set<uint32_t> kVacApps = {
        730,    // Counter-Strike 2 / CS:GO
        570,    // Dota 2
        440,    // Team Fortress 2
        240,    // Counter-Strike: Source
        10,     // Counter-Strike 1.6
        550,    // Left 4 Dead 2
        500,    // Left 4 Dead
        320,    // Half-Life 2: Deathmatch
        252490, // Rust
        1172470,// Apex Legends
        578080  // PUBG
    };
    return kVacApps.count(appId) > 0;
}

SingleUnlockResult AchievementManager::runHelperCommand(uint32_t appId,
                                                        const std::string& flag,
                                                        const std::string& arg,
                                                        const std::string& steamApiLibPath) const {
    std::string exe = findIdlerExecutable();
    std::string cmd = "\"" + exe + "\" " + std::to_string(appId) + " " + flag;
    if (!arg.empty()) {
        cmd += " \"" + arg + "\"";
    }
    if (!steamApiLibPath.empty()) {
        cmd += " \"" + steamApiLibPath + "\"";
    }
    cmd += " 2>&1";

    std::string output;
#ifdef _WIN32
    FILE* pipe = _popen(cmd.c_str(), "r");
#else
    FILE* pipe = popen(cmd.c_str(), "r");
#endif
    if (!pipe) {
        return {false, 0, "Impossible de lancer le binaire helper steamvault-idler"};
    }

    std::array<char, 256> buf{};
    while (std::fgets(buf.data(), static_cast<int>(buf.size()), pipe) != nullptr) {
        output += buf.data();
    }
#ifdef _WIN32
    int exitCode = _pclose(pipe);
#else
    int exitCode = pclose(pipe);
#endif

    if (output.find("ERR_NO_STEAM_API_LIB") != std::string::npos) {
        return {false, 0, "Bibliotheque Steamworks (steam_api64.dll / libsteam_api.so) introuvable — renseigne son chemin dans Parametres"};
    }
    if (output.find("ERR_STEAM_CLIENT_NOT_RUNNING") != std::string::npos) {
        return {false, 0, "Le client Steam local doit etre ouvert et connecte sur ton PC"};
    }
    if (output.find("ERR_STEAM_STATS_INTERFACE_UNAVAILABLE") != std::string::npos) {
        return {false, 0, "Interface ISteamUserStats indisponible dans cette version de steam_api"};
    }

    int modified = 0;
    static const std::regex kModRe(R"(OK_ACHIEVEMENTS_MODIFIED=(\d+))");
    std::smatch m;
    if (std::regex_search(output, m, kModRe)) {
        try { modified = std::stoi(m[1].str()); } catch (...) {}
    }

    if (exitCode == 0 || output.find("STORED=1") != std::string::npos) {
        return {true, modified, std::to_string(modified) + " succes synchronise(s) avec Steam !"};
    }
    return {false, modified, "Echec StoreStats Steam (jeu non possede ou serveurs occupes)"};
}

SingleUnlockResult AchievementManager::unlockAllForGame(uint32_t appId, const std::string& steamApiLibPath) const {
    return runHelperCommand(appId, "--unlock-all", "", steamApiLibPath);
}

SingleUnlockResult AchievementManager::unlockSelectedForGame(uint32_t appId,
                                                             const std::vector<std::string>& apiNames,
                                                             const std::string& steamApiLibPath) const {
    if (apiNames.empty()) return {false, 0, "Aucun succes selectionne"};
    std::string csv;
    for (size_t i = 0; i < apiNames.size(); ++i) {
        if (i > 0) csv += ",";
        csv += apiNames[i];
    }
    return runHelperCommand(appId, "--unlock", csv, steamApiLibPath);
}

SingleUnlockResult AchievementManager::resetAllForGame(uint32_t appId, const std::string& steamApiLibPath) const {
    return runHelperCommand(appId, "--reset-all", "", steamApiLibPath);
}

void AchievementManager::startMassUnlock(const std::vector<OwnedGame>& games,
                                         const AppConfig& config,
                                         std::function<void()> onUpdated) {
    stopMassUnlock();
    stopRequested_ = false;

    std::vector<OwnedGame> queue;
    for (const auto& g : games) {
        // Skip games already 100% completed when we know their totals
        if (g.achievementsTotal > 0 && g.achievementsUnlocked >= g.achievementsTotal) continue;
        if (config.skipProtectedVacGames && isKnownVacProtectedGame(g.appId)) continue;
        queue.push_back(g);
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        progress_ = MassAchievementProgress{};
        progress_.running = true;
        progress_.totalGames = static_cast<int>(queue.size());
    }

    worker_ = std::thread([this, cfg = config, queue = std::move(queue), onUpdated = std::move(onUpdated)]() {
        Logger::instance().info("Achievements",
            "Demarrage du Completeur de Succes de Masse sur " + std::to_string(queue.size()) + " jeux...");

        for (size_t i = 0; i < queue.size() && !stopRequested_; ++i) {
            OwnedGame g = queue[i];
            {
                std::lock_guard<std::mutex> lock(mutex_);
                progress_.currentAppId = g.appId;
                progress_.currentGameName = g.name;
            }

            auto res = unlockAllForGame(g.appId, cfg.steamApiLibPath);

            {
                std::lock_guard<std::mutex> lock(mutex_);
                progress_.processedGames++;
                if (res.ok) {
                    progress_.succeededGames++;
                    progress_.totalAchievementsUnlocked += res.modifiedCount;
                    progress_.lastError.clear();
                } else {
                    progress_.skippedOrFailedGames++;
                    progress_.lastError = res.message;
                }
            }

            if (res.ok) {
                if (g.achievementsTotal > 0) {
                    g.achievementsUnlocked = g.achievementsTotal;
                } else if (res.modifiedCount > 0) {
                    g.achievementsTotal = res.modifiedCount;
                    g.achievementsUnlocked = res.modifiedCount;
                }
                db_.upsertOwnedGame(g);
                Logger::instance().success("Achievements",
                    "100% complete : " + g.name + " (" + std::to_string(res.modifiedCount) + " succes)");
            } else {
                // Stop early if Steam client or steam_api DLL is missing so we don't spam 500 errors
                if (res.message.find("introuvable") != std::string::npos ||
                    res.message.find("doit etre ouvert") != std::string::npos) {
                    Logger::instance().error("Achievements", res.message);
                    break;
                }
                Logger::instance().warning("Achievements", g.name + " -> " + res.message);
            }

            if (onUpdated && (i % 3 == 0 || res.ok)) {
                onUpdated();
            }

            int delay = std::max(250, cfg.achievementUnlockDelayMs);
            for (int s = 0; s < delay && !stopRequested_; s += 50) {
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
            }
        }

        {
            std::lock_guard<std::mutex> lock(mutex_);
            progress_.running = false;
            progress_.currentAppId = 0;
            progress_.currentGameName.clear();
        }
        if (onUpdated) onUpdated();
        Logger::instance().info("Achievements", "Session de completion de succes de masse terminee.");
    });
}

void AchievementManager::stopMassUnlock() {
    stopRequested_ = true;
    if (worker_.joinable()) {
        worker_.join();
    }
    std::lock_guard<std::mutex> lock(mutex_);
    progress_.running = false;
}

MassAchievementProgress AchievementManager::getProgress() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return progress_;
}

std::vector<AchievementItem> AchievementManager::buildDemoAchievements(uint32_t appId) {
    (void)appId;
    return {
        {"ACH_FIRST_STEPS", "Premiers Pas", "Terminer le prologue d'introduction.", 89.4, true, 1700000100, false},
        {"ACH_EXPLORER", "Cartographe de l'Ombre", "Decouvrir toutes les zones secretes de la carte.", 34.2, true, 1700050000, false},
        {"ACH_BOSS_NO_HIT", "Intouchable", "Vaincre un boss majeur sans subir le moindre degat.", 8.7, false, 0, true},
        {"ACH_SPEEDRUN", "Plus Vite que la Lumiere", "Terminer l'aventure principale en moins de 3 heures.", 4.1, false, 0, true},
        {"ACH_COLLECT_ALL", "Collectionneur Absolu", "Obtenir 100% des reliques et artefacts anciens.", 2.3, false, 0, true},
        {"ACH_TRUE_ENDING", "L'Aube Nouvelle", "Debloquer la veritable fin secrete.", 14.9, false, 0, true}
    };
}

} // namespace steamvault
