// SteamPlus Native Idler & Achievement Unlocker Helper (SAM-style)
// Modes:
//   1. Idling (Card Farming):   steamvault-idler <app_id> [path_to_steam_api_lib]
//   2. Unlock all achievements: steamvault-idler <app_id> --unlock-all [path_to_steam_api_lib]
//   3. Unlock specific IDs:     steamvault-idler <app_id> --unlock <ID1,ID2,...> [path_to_steam_api_lib]
//   4. Reset all achievements:  steamvault-idler <app_id> --reset-all [path_to_steam_api_lib]

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace {

std::atomic<bool> gRunning{true};

void handleSignal(int) {
    gRunning = false;
}

std::vector<std::string> splitCsv(const std::string& csv) {
    std::vector<std::string> out;
    std::istringstream iss(csv);
    std::string tok;
    while (std::getline(iss, tok, ',')) {
        if (!tok.empty()) out.push_back(tok);
    }
    return out;
}

#ifdef _WIN32
using LibHandle = HMODULE;
LibHandle openLib(const std::string& path) { return LoadLibraryA(path.c_str()); }
void* getSym(LibHandle h, const char* name) { return reinterpret_cast<void*>(GetProcAddress(h, name)); }
#else
using LibHandle = void*;
LibHandle openLib(const std::string& path) { return dlopen(path.c_str(), RTLD_NOW); }
void* getSym(LibHandle h, const char* name) { return dlsym(h, name); }
#endif

LibHandle loadSteamApiLibrary(const std::string& customPath) {
    std::vector<std::string> candidates;
    if (!customPath.empty()) candidates.push_back(customPath);

#ifdef _WIN32
    candidates.push_back("steam_api64.dll");
    candidates.push_back("steam_api.dll");
    const char* pf86 = std::getenv("ProgramFiles(x86)");
    if (pf86) {
        candidates.push_back(std::string(pf86) + "\\Steam\\steam_api64.dll");
    }
#else
    candidates.push_back("libsteam_api.so");
    candidates.push_back("./libsteam_api.so");
    const char* home = std::getenv("HOME");
    if (home) {
        candidates.push_back(std::string(home) + "/.steam/sdk64/libsteam_api.so");
        candidates.push_back(std::string(home) + "/.local/share/Steam/linux64/libsteam_api.so");
    }
#endif

    for (const auto& c : candidates) {
        LibHandle h = openLib(c);
        if (h) return h;
    }
    return nullptr;
}

// Resolve ISteamUserStats* across Steamworks SDK v011 - v013 flat C exports
struct SteamStatsBindings {
    void* userStats = nullptr;
    using RequestCurrentStatsFn = bool (*)(void*);
    using GetNumAchievementsFn = uint32_t (*)(void*);
    using GetAchievementNameFn = const char* (*)(void*, uint32_t);
    using SetAchievementFn = bool (*)(void*, const char*);
    using ClearAchievementFn = bool (*)(void*, const char*);
    using StoreStatsFn = bool (*)(void*);
    using ResetAllStatsFn = bool (*)(void*, bool);

    RequestCurrentStatsFn requestCurrentStats = nullptr;
    GetNumAchievementsFn getNumAchievements = nullptr;
    GetAchievementNameFn getAchievementName = nullptr;
    SetAchievementFn setAchievement = nullptr;
    ClearAchievementFn clearAchievement = nullptr;
    StoreStatsFn storeStats = nullptr;
    ResetAllStatsFn resetAllStats = nullptr;

    bool valid() const {
        return userStats && getNumAchievements && getAchievementName &&
               setAchievement && storeStats;
    }
};

SteamStatsBindings resolveStatsBindings(LibHandle lib) {
    SteamStatsBindings b;
    const char* accessorNames[] = {
        "SteamAPI_SteamUserStats_v013",
        "SteamAPI_SteamUserStats_v012",
        "SteamAPI_SteamUserStats_v011",
        "SteamUserStats"
    };
    for (const char* acc : accessorNames) {
        using AccessorFn = void* (*)();
        auto fn = reinterpret_cast<AccessorFn>(getSym(lib, acc));
        if (fn) {
            b.userStats = fn();
            if (b.userStats) break;
        }
    }

    b.requestCurrentStats = reinterpret_cast<SteamStatsBindings::RequestCurrentStatsFn>(
        getSym(lib, "SteamAPI_ISteamUserStats_RequestCurrentStats"));
    b.getNumAchievements = reinterpret_cast<SteamStatsBindings::GetNumAchievementsFn>(
        getSym(lib, "SteamAPI_ISteamUserStats_GetNumAchievements"));
    b.getAchievementName = reinterpret_cast<SteamStatsBindings::GetAchievementNameFn>(
        getSym(lib, "SteamAPI_ISteamUserStats_GetAchievementName"));
    b.setAchievement = reinterpret_cast<SteamStatsBindings::SetAchievementFn>(
        getSym(lib, "SteamAPI_ISteamUserStats_SetAchievement"));
    b.clearAchievement = reinterpret_cast<SteamStatsBindings::ClearAchievementFn>(
        getSym(lib, "SteamAPI_ISteamUserStats_ClearAchievement"));
    b.storeStats = reinterpret_cast<SteamStatsBindings::StoreStatsFn>(
        getSym(lib, "SteamAPI_ISteamUserStats_StoreStats"));
    b.resetAllStats = reinterpret_cast<SteamStatsBindings::ResetAllStatsFn>(
        getSym(lib, "SteamAPI_ISteamUserStats_ResetAllStats"));

    return b;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "Usage:\n"
                  << "  steamvault-idler <app_id> [steam_api_lib]\n"
                  << "  steamvault-idler <app_id> --unlock-all [steam_api_lib]\n"
                  << "  steamvault-idler <app_id> --unlock <ID1,ID2,...> [steam_api_lib]\n"
                  << "  steamvault-idler <app_id> --reset-all [steam_api_lib]\n";
        return 1;
    }

    std::string appId = argv[1];
    std::string mode = "idle";
    std::string targetIdsCsv;
    std::string customLibPath;

    if (argc >= 3) {
        std::string arg2 = argv[2];
        if (arg2 == "--unlock-all" || arg2 == "--reset-all") {
            mode = arg2;
            if (argc >= 4) customLibPath = argv[3];
        } else if (arg2 == "--unlock" && argc >= 4) {
            mode = "--unlock";
            targetIdsCsv = argv[3];
            if (argc >= 5) customLibPath = argv[4];
        } else {
            customLibPath = arg2;
        }
    }

    std::signal(SIGINT, handleSignal);
    std::signal(SIGTERM, handleSignal);

#ifdef _WIN32
    SetEnvironmentVariableA("SteamAppId", appId.c_str());
    SetEnvironmentVariableA("SteamGameId", appId.c_str());
#else
    setenv("SteamAppId", appId.c_str(), 1);
    setenv("SteamGameId", appId.c_str(), 1);
#endif

    using SteamInitFn = bool (*)();
    using SteamShutdownFn = void (*)();
    using SteamRunCallbacksFn = void (*)();

    LibHandle lib = loadSteamApiLibrary(customLibPath);
    SteamShutdownFn steamShutdown = nullptr;
    SteamRunCallbacksFn steamRunCallbacks = nullptr;
    bool steamConnected = false;

    if (lib) {
        auto initFn = reinterpret_cast<SteamInitFn>(getSym(lib, "SteamAPI_Init"));
        steamShutdown = reinterpret_cast<SteamShutdownFn>(getSym(lib, "SteamAPI_Shutdown"));
        steamRunCallbacks = reinterpret_cast<SteamRunCallbacksFn>(getSym(lib, "SteamAPI_RunCallbacks"));
        if (initFn && initFn()) {
            steamConnected = true;
        }
    }

    // One-shot Achievement Manager modes (SAM-style)
    if (mode != "idle") {
        if (!lib) {
            std::cerr << "ERR_NO_STEAM_API_LIB\n";
            return 2;
        }
        if (!steamConnected) {
            std::cerr << "ERR_STEAM_CLIENT_NOT_RUNNING\n";
            return 3;
        }

        auto stats = resolveStatsBindings(lib);
        if (!stats.valid()) {
            std::cerr << "ERR_STEAM_STATS_INTERFACE_UNAVAILABLE\n";
            if (steamShutdown) steamShutdown();
            return 4;
        }

        if (stats.requestCurrentStats) {
            stats.requestCurrentStats(stats.userStats);
        }
        for (int i = 0; i < 6; ++i) {
            if (steamRunCallbacks) steamRunCallbacks();
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
        }

        int modified = 0;
        if (mode == "--unlock-all") {
            uint32_t count = stats.getNumAchievements(stats.userStats);
            for (uint32_t i = 0; i < count; ++i) {
                const char* name = stats.getAchievementName(stats.userStats, i);
                if (name && name[0] != '\0') {
                    if (stats.setAchievement(stats.userStats, name)) {
                        ++modified;
                    }
                }
            }
        } else if (mode == "--unlock") {
            for (const auto& id : splitCsv(targetIdsCsv)) {
                if (stats.setAchievement(stats.userStats, id.c_str())) {
                    ++modified;
                }
            }
        } else if (mode == "--reset-all") {
            if (stats.resetAllStats) {
                stats.resetAllStats(stats.userStats, true);
                modified = static_cast<int>(stats.getNumAchievements(stats.userStats));
            } else if (stats.clearAchievement) {
                uint32_t count = stats.getNumAchievements(stats.userStats);
                for (uint32_t i = 0; i < count; ++i) {
                    const char* name = stats.getAchievementName(stats.userStats, i);
                    if (name && stats.clearAchievement(stats.userStats, name)) ++modified;
                }
            }
        }

        bool stored = stats.storeStats(stats.userStats);
        for (int i = 0; i < 4; ++i) {
            if (steamRunCallbacks) steamRunCallbacks();
            std::this_thread::sleep_for(std::chrono::milliseconds(120));
        }

        std::cout << "OK_ACHIEVEMENTS_MODIFIED=" << modified << " STORED=" << (stored ? 1 : 0) << std::endl;
        if (steamShutdown) steamShutdown();
        return stored ? 0 : 5;
    }

    // Continuous Card Farming Idler mode
    std::cout << "[steamvault-idler] AppID=" << appId
              << " steamworks=" << (steamConnected ? "connected" : "standby") << std::endl;

    while (gRunning) {
        if (steamConnected && steamRunCallbacks) {
            steamRunCallbacks();
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
    }

    if (steamConnected && steamShutdown) {
        steamShutdown();
    }
    return 0;
}
