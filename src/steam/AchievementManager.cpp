#include "steam/AchievementManager.hpp"
#include "core/Logger.hpp"

#include <array>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <regex>
#include <unordered_set>

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace steamvault {

namespace {

std::string findIdlerExecutable() {
#ifdef _WIN32
    const std::string name = "steamvault-idler.exe";
    char modPath[MAX_PATH]{};
    if (GetModuleFileNameA(nullptr, modPath, MAX_PATH) > 0) {
        auto exeDir = std::filesystem::path(modPath).parent_path();
        if (std::filesystem::exists(exeDir / name)) {
            return (exeDir / name).string();
        }
    }
#else
    const std::string name = "steamvault-idler";
    std::error_code ec;
    auto selfExe = std::filesystem::read_symlink("/proc/self/exe", ec);
    if (!ec && std::filesystem::exists(selfExe.parent_path() / name)) {
        return (selfExe.parent_path() / name).string();
    }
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

#ifdef _WIN32
// Silent hidden Windows process execution capturing stdout/stderr without cmd.exe quoting bugs or console popups!
int runHiddenProcessCapture(const std::string& exePath,
                            const std::vector<std::string>& args,
                            std::string& outStdout) {
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE hRead = nullptr;
    HANDLE hWrite = nullptr;
    if (!CreatePipe(&hRead, &hWrite, &sa, 0)) {
        return -1;
    }
    SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);

    std::string cmdLine = "\"" + exePath + "\"";
    for (const auto& a : args) {
        cmdLine += " \"" + a + "\"";
    }

    STARTUPINFOA si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.hStdOutput = hWrite;
    si.hStdError = hWrite;
    si.wShowWindow = SW_HIDE;

    PROCESS_INFORMATION pi{};
    BOOL ok = CreateProcessA(nullptr, cmdLine.data(), nullptr, nullptr, TRUE,
                             CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(hWrite);

    if (!ok) {
        CloseHandle(hRead);
        return -1;
    }

    char buffer[512];
    DWORD bytesRead = 0;
    while (ReadFile(hRead, buffer, sizeof(buffer) - 1, &bytesRead, nullptr) && bytesRead > 0) {
        buffer[bytesRead] = '\0';
        outStdout += buffer;
    }
    CloseHandle(hRead);

    WaitForSingleObject(pi.hProcess, 8000);
    DWORD exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return static_cast<int>(exitCode);
}
#endif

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
    std::string output;
    int exitCode = -1;

#ifdef _WIN32
    std::vector<std::string> args = {std::to_string(appId), flag};
    if (!arg.empty()) args.push_back(arg);
    if (!steamApiLibPath.empty()) args.push_back(steamApiLibPath);
    exitCode = runHiddenProcessCapture(exe, args, output);
    if (exitCode == -1) {
        return {false, 0, "Impossible de lancer steamvault-idler.exe (verifie l'installation)"};
    }
#else
    std::string cmd = "\"" + exe + "\" " + std::to_string(appId) + " " + flag;
    if (!arg.empty()) cmd += " \"" + arg + "\"";
    if (!steamApiLibPath.empty()) cmd += " \"" + steamApiLibPath + "\"";
    cmd += " 2>&1";

    FILE* pipe = popen(cmd.c_str(), "r");
    if (!pipe) {
        return {false, 0, "Impossible de lancer le binaire helper steamvault-idler"};
    }
    std::array<char, 256> buf{};
    while (std::fgets(buf.data(), static_cast<int>(buf.size()), pipe) != nullptr) {
        output += buf.data();
    }
    exitCode = pclose(pipe);
#endif

    if (output.find("ERR_NO_STEAM_CLIENT_INSTALLATION") != std::string::npos ||
        output.find("ERR_LOAD_STEAMCLIENT_FAILED") != std::string::npos) {
        return {false, 0, "Installation du client Steam introuvable sur ce PC"};
    }
    if (output.find("ERR_STEAM_CLIENT_NOT_RUNNING") != std::string::npos ||
        output.find("ERR_STEAM_USER_NOT_LOGGED_IN") != std::string::npos) {
        return {false, 0, "Ouvre ton client Steam sur ton PC et connecte-toi d'abord !"};
    }
    if (output.find("ERR_STEAM_STATS_INTERFACE_UNAVAILABLE") != std::string::npos) {
        return {false, 0, "Interface ISteamUserStats indisponible pour ce jeu"};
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
    return {false, modified, "Aucun succes modifiable ou jeu non possede sur ce compte Steam"};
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
                if (res.modifiedCount > 0) {
                    if (g.achievementsTotal > 0) {
                        g.achievementsUnlocked = g.achievementsTotal;
                    } else {
                        g.achievementsTotal = res.modifiedCount;
                        g.achievementsUnlocked = res.modifiedCount;
                    }
                    db_.upsertOwnedGame(g);
                    Logger::instance().success("Achievements",
                        "100% complete : " + g.name + " (" + std::to_string(res.modifiedCount) + " succes)");
                }
            } else {
                // Stop immediately if Steam client itself isn't running
                if (res.message.find("introuvable") != std::string::npos ||
                    res.message.find("Ouvre ton client Steam") != std::string::npos) {
                    Logger::instance().error("Achievements", res.message);
                    break;
                }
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
