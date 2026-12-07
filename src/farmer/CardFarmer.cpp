#include "farmer/CardFarmer.hpp"
#include "core/Logger.hpp"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <unordered_set>

#ifdef _WIN32
#include <windows.h>
#else
#include <csignal>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace steamvault {

namespace {

int64_t nowUnix() {
    return std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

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

} // namespace

CardFarmer::CardFarmer(const SteamApi& steamApi, Database& db)
    : steamApi_(steamApi), db_(db) {}

CardFarmer::~CardFarmer() {
    stop();
}

std::vector<CardDropItem> CardFarmer::scanBadges(const AppConfig& config) {
    auto drops = steamApi_.scanRemainingCardDrops(config);
    if (!drops.empty()) {
        db_.upsertCardDrops(drops);
    }
    return db_.getCardDrops();
}

std::vector<uint32_t> CardFarmer::selectAppsToIdle(const std::vector<CardDropItem>& queue,
                                                   FarmStrategy strategy,
                                                   int maxConcurrent) {
    maxConcurrent = std::clamp(maxConcurrent, 1, 32);

    std::vector<CardDropItem> eligible;
    for (const auto& item : queue) {
        if (!item.blacklisted && item.cardsRemaining > 0) {
            eligible.push_back(item);
        }
    }
    if (eligible.empty()) return {};

    std::vector<uint32_t> selected;

    switch (strategy) {
        case FarmStrategy::SmartHybrid: {
            // Phase 1: If any eligible games are below 2.0h, idle them together up to maxConcurrent
            std::vector<CardDropItem> under2h;
            std::vector<CardDropItem> over2h;
            for (const auto& e : eligible) {
                if (e.playtimeHours < 2.0) under2h.push_back(e);
                else over2h.push_back(e);
            }

            if (!over2h.empty()) {
                // Games past 2h drop cards immediately in solo mode!
                std::sort(over2h.begin(), over2h.end(),
                          [](const CardDropItem& a, const CardDropItem& b) {
                              return a.cardsRemaining > b.cardsRemaining;
                          });
                selected.push_back(over2h.front().appId);
            } else {
                // Fast-forward all <2h games simultaneously to unlock drops faster
                std::sort(under2h.begin(), under2h.end(),
                          [](const CardDropItem& a, const CardDropItem& b) {
                              return a.playtimeHours > b.playtimeHours;
                          });
                for (size_t i = 0; i < under2h.size() && static_cast<int>(i) < maxConcurrent; ++i) {
                    selected.push_back(under2h[i].appId);
                }
            }
            break;
        }
        case FarmStrategy::FastMultiIdle: {
            std::sort(eligible.begin(), eligible.end(),
                      [](const CardDropItem& a, const CardDropItem& b) {
                          return a.cardsRemaining > b.cardsRemaining;
                      });
            for (size_t i = 0; i < eligible.size() && static_cast<int>(i) < maxConcurrent; ++i) {
                selected.push_back(eligible[i].appId);
            }
            break;
        }
        case FarmStrategy::SoloMostCards: {
            auto it = std::max_element(eligible.begin(), eligible.end(),
                                       [](const CardDropItem& a, const CardDropItem& b) {
                                           return a.cardsRemaining < b.cardsRemaining;
                                       });
            selected.push_back(it->appId);
            break;
        }
        case FarmStrategy::SoloLeastTime: {
            auto it = std::max_element(eligible.begin(), eligible.end(),
                                       [](const CardDropItem& a, const CardDropItem& b) {
                                           return a.playtimeHours < b.playtimeHours;
                                       });
            selected.push_back(it->appId);
            break;
        }
    }

    return selected;
}

int64_t CardFarmer::spawnIdlerProcess(uint32_t appId, const std::string& steamApiLibPath) {
    std::string exe = findIdlerExecutable();
    std::string appStr = std::to_string(appId);

#ifdef _WIN32
    std::string cmd = "\"" + exe + "\" " + appStr;
    if (!steamApiLibPath.empty()) {
        cmd += " \"" + steamApiLibPath + "\"";
    }
    SetEnvironmentVariableA("SteamAppId", appStr.c_str());
    SetEnvironmentVariableA("SteamGameId", nullptr);
    STARTUPINFOA si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessA(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        Logger::instance().error("CardFarmer", "Impossible de lancer steamvault-idler.exe pour AppID " + appStr);
        return -1;
    }
    // Verify after 300ms that steamvault-idler connected to the local Steam client and didn't exit with error 2
    WaitForSingleObject(pi.hProcess, 300);
    DWORD exitCode = STILL_ACTIVE;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (exitCode != STILL_ACTIVE) {
        Logger::instance().error("CardFarmer",
            "Le client Steam Windows doit etre ouvert et connecte sur ton PC pour simuler le jeu (code " +
            std::to_string(exitCode) + ").");
        return -1;
    }
    return static_cast<int64_t>(pi.dwProcessId);
#else
    pid_t pid = fork();
    if (pid == 0) {
        setenv("SteamAppId", appStr.c_str(), 1);
        unsetenv("SteamGameId");
        if (!steamApiLibPath.empty()) {
            execlp(exe.c_str(), exe.c_str(), appStr.c_str(), steamApiLibPath.c_str(), nullptr);
        } else {
            execlp(exe.c_str(), exe.c_str(), appStr.c_str(), nullptr);
        }
        _exit(127);
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(250));
    int st = 0;
    if (pid > 0 && waitpid(pid, &st, WNOHANG) == pid) {
        Logger::instance().error("CardFarmer",
            "Le client Steam local doit etre lance et connecte pour simuler l'idling (AppID " + appStr + ").");
        return -1;
    }
    return static_cast<int64_t>(pid);
#endif
}

void CardFarmer::killIdlerProcess(int64_t pid) {
    if (pid <= 0) return;
#ifdef _WIN32
    HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, static_cast<DWORD>(pid));
    if (h) {
        TerminateProcess(h, 0);
        CloseHandle(h);
    }
#else
    kill(static_cast<pid_t>(pid), SIGTERM);
    int st = 0;
    waitpid(static_cast<pid_t>(pid), &st, WNOHANG);
#endif
}

void CardFarmer::syncIdlerProcesses(const std::vector<uint32_t>& targetAppIds, const std::string& steamApiLibPath) {
    std::unordered_set<uint32_t> targetSet(targetAppIds.begin(), targetAppIds.end());

    // Stop idlers no longer needed
    for (auto it = activePids_.begin(); it != activePids_.end();) {
        if (!targetSet.count(it->first)) {
            killIdlerProcess(it->second);
            it = activePids_.erase(it);
        } else {
            ++it;
        }
    }

    // Spawn new idlers
    for (uint32_t appId : targetAppIds) {
        if (!activePids_.count(appId)) {
            int64_t pid = spawnIdlerProcess(appId, steamApiLibPath);
            if (pid > 0) {
                activePids_[appId] = pid;
            }
        }
    }
}

void CardFarmer::stopAllIdlers() {
    for (const auto& [appId, pid] : activePids_) {
        killIdlerProcess(pid);
    }
    activePids_.clear();
}

void CardFarmer::start(const AppConfig& config, std::function<void()> onStateChanged) {
    stop();
    stopRequested_ = false;
    running_ = true;

    worker_ = std::thread([this, config, onStateChanged = std::move(onStateChanged)]() {
        // Auto-scan badges first if queue is currently empty!
        auto initialQueue = db_.getCardDrops();
        if (initialQueue.empty() && config.hasSessionCookies() && !config.steamId64.empty()) {
            Logger::instance().info("CardFarmer", "File vide : scan automatique de tes badges Steam...");
            auto scanned = steamApi_.scanRemainingCardDrops(config);
            if (!scanned.empty()) {
                db_.upsertCardDrops(scanned);
                initialQueue = db_.getCardDrops();
            }
        }

        int initialTotalCards = 0;
        for (const auto& item : initialQueue) {
            if (!item.blacklisted) initialTotalCards += item.cardsRemaining;
        }

        {
            std::lock_guard<std::mutex> lock(statusMutex_);
            status_ = FarmSessionStatus{};
            status_.running = true;
            status_.sessionStartedAt = nowUnix();
            status_.totalCardsRemaining = initialTotalCards;
        }

        Logger::instance().success("CardFarmer", "Session de farm de cartes demarree (" +
                                                 std::string(farmStrategyToString(config.farmStrategy)) + ").");

        int pollSeconds = std::max(60, config.badgePollIntervalMinutes * 60);

        while (!stopRequested_) {
            auto queue = db_.getCardDrops();
            auto targetApps = selectAppsToIdle(queue, config.farmStrategy, config.maxConcurrentIdle);

            if (targetApps.empty()) {
                Logger::instance().warning("CardFarmer",
                    "Aucun jeu avec cartes restantes dans la file (clique sur 'Scanner mes Badges' ou verifie ta connexion Steam).");
                break;
            }

            syncIdlerProcesses(targetApps, config.steamApiLibPath);
            if (activePids_.empty()) {
                Logger::instance().error("CardFarmer",
                    "Arret du farm : ouvre ton client Steam sur ton PC et connecte-toi pour permettre l'idling IPC.");
                break;
            }

            // Update status snapshot
            int totalRem = 0;
            double totalVal = 0.0;
            std::vector<std::string> names;
            std::unordered_set<uint32_t> targetSet(targetApps.begin(), targetApps.end());
            for (const auto& item : queue) {
                if (!item.blacklisted && item.cardsRemaining > 0) {
                    totalRem += item.cardsRemaining;
                    totalVal += item.cardsRemaining * item.estimatedCardValueEur;
                }
                if (targetSet.count(item.appId)) {
                    names.push_back(item.gameName);
                }
            }

            {
                std::lock_guard<std::mutex> lock(statusMutex_);
                status_.activeAppIds = targetApps;
                status_.activeGameNames = names;
                status_.totalCardsRemaining = totalRem;
                status_.cardsFarmedThisSession = std::max(0, initialTotalCards - totalRem);
                status_.estimatedRemainingValueEur = totalVal;
                status_.phaseLabel = (targetApps.size() > 1)
                    ? ("Phase Multi-Idle (" + std::to_string(targetApps.size()) + " jeux)")
                    : "Phase Solo Drop";
            }
            if (onStateChanged) onStateChanged();

            // Wait until next badge poll
            for (int sec = pollSeconds; sec > 0 && !stopRequested_; --sec) {
                {
                    std::lock_guard<std::mutex> lock(statusMutex_);
                    status_.secondsUntilNextPoll = sec;
                }
                std::this_thread::sleep_for(std::chrono::seconds(1));
            }

            if (stopRequested_) break;

            // Refresh badges from Steam if session cookies are configured
            if (config.hasSessionCookies() && !config.steamId64.empty()) {
                Logger::instance().info("CardFarmer", "Verification des drops de cartes sur Steam...");
                auto freshDrops = steamApi_.scanRemainingCardDrops(config);
                if (!freshDrops.empty()) {
                    db_.upsertCardDrops(freshDrops);
                }
            }
        }

        stopAllIdlers();
        {
            std::lock_guard<std::mutex> lock(statusMutex_);
            status_.running = false;
            status_.activeAppIds.clear();
            status_.activeGameNames.clear();
            status_.phaseLabel = "Arrete";
            status_.secondsUntilNextPoll = 0;
        }
        running_ = false;
        if (onStateChanged) onStateChanged();
        Logger::instance().info("CardFarmer", "Session de farm de cartes arretee.");
    });
}

void CardFarmer::stop() {
    stopRequested_ = true;
    if (worker_.joinable()) {
        worker_.join();
    }
    stopAllIdlers();
    running_ = false;
}

FarmSessionStatus CardFarmer::getStatus() const {
    std::lock_guard<std::mutex> lock(statusMutex_);
    return status_;
}

} // namespace steamvault
