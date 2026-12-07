// ============================================================================
// SteamPlus Native IPC Bridge (steamvault-idler)
// Connects DIRECTLY to Valve's official installed Steam Client library
// (steamclient64.dll on Windows / steamclient.so on Linux) via CreateInterface!
//
// Zero external SDK DLLs required! Works out-of-the-box on any PC with Steam installed:
//   1. Card Farming Idler:      steamvault-idler <app_id>
//   2. Unlock all achievements: steamvault-idler <app_id> --unlock-all
//   3. Unlock specific IDs:     steamvault-idler <app_id> --unlock <ID1,ID2,...>
//   4. Reset all achievements:  steamvault-idler <app_id> --reset-all
// ============================================================================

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

namespace fs = std::filesystem;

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

std::string queryRegistryString(HKEY root, const char* subkey, const char* valueName) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExA(root, subkey, 0, KEY_READ, &hKey) != ERROR_SUCCESS) return "";
    char buf[1024]{};
    DWORD bufSize = sizeof(buf) - 1;
    DWORD type = 0;
    std::string result;
    if (RegQueryValueExA(hKey, valueName, nullptr, &type, reinterpret_cast<LPBYTE>(buf), &bufSize) == ERROR_SUCCESS) {
        if (type == REG_SZ || type == REG_EXPAND_SZ) {
            result = buf;
        }
    }
    RegCloseKey(hKey);
    return result;
}

void prependWindowsDllSearchDir(const fs::path& steamRoot) {
    SetDllDirectoryA(steamRoot.string().c_str());
    const char* curPath = std::getenv("PATH");
    std::string newPath = steamRoot.string() + ";" + (steamRoot / "bin").string();
    if (curPath && curPath[0] != '\0') {
        newPath += ";";
        newPath += curPath;
    }
    SetEnvironmentVariableA("PATH", newPath.c_str());
}

LibHandle openLib(const fs::path& path) {
    return LoadLibraryExA(path.string().c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
}

void* getSym(LibHandle h, const char* name) {
    return reinterpret_cast<void*>(GetProcAddress(h, name));
}
#else
using LibHandle = void*;
LibHandle openLib(const fs::path& path) { return dlopen(path.string().c_str(), RTLD_NOW); }
void* getSym(LibHandle h, const char* name) { return dlsym(h, name); }
#endif

// Locate official Steam client library (steamclient64.dll on Windows / steamclient.so on Linux)
fs::path findOfficialSteamClientLib(const std::string& customHint) {
    if (!customHint.empty() && fs::exists(customHint)) {
        fs::path p(customHint);
        if (fs::is_directory(p)) {
#ifdef _WIN32
            if (fs::exists(p / "steamclient64.dll")) return p / "steamclient64.dll";
#else
            if (fs::exists(p / "steamclient.so")) return p / "steamclient.so";
#endif
        } else {
            return p;
        }
    }

    std::vector<fs::path> candidates;

#ifdef _WIN32
    // 1. Official Windows Registry keys maintained by Steam client
    std::string activeDll = queryRegistryString(HKEY_CURRENT_USER, "Software\\Valve\\Steam\\ActiveProcess", "SteamClientDll64");
    if (!activeDll.empty()) candidates.emplace_back(activeDll);

    std::string hkcuPath = queryRegistryString(HKEY_CURRENT_USER, "Software\\Valve\\Steam", "SteamPath");
    if (!hkcuPath.empty()) candidates.push_back(fs::path(hkcuPath) / "steamclient64.dll");

    std::string hklmPath = queryRegistryString(HKEY_LOCAL_MACHINE, "SOFTWARE\\WOW6432Node\\Valve\\Steam", "InstallPath");
    if (!hklmPath.empty()) candidates.push_back(fs::path(hklmPath) / "steamclient64.dll");

    if (const char* pf86 = std::getenv("ProgramFiles(x86)")) {
        candidates.push_back(fs::path(pf86) / "Steam" / "steamclient64.dll");
    }
    if (const char* pf = std::getenv("ProgramFiles")) {
        candidates.push_back(fs::path(pf) / "Steam" / "steamclient64.dll");
    }
    candidates.emplace_back("C:\\Program Files (x86)\\Steam\\steamclient64.dll");
#else
    if (const char* home = std::getenv("HOME")) {
        fs::path h(home);
        candidates.push_back(h / ".steam" / "sdk64" / "steamclient.so");
        candidates.push_back(h / ".local" / "share" / "Steam" / "linux64" / "steamclient.so");
        candidates.push_back(h / ".steam" / "steam" / "linux64" / "steamclient.so");
        candidates.push_back(h / ".var" / "app" / "com.valvesoftware.Steam" / ".local" / "share" / "Steam" / "linux64" / "steamclient.so");
    }
#endif

    for (const auto& c : candidates) {
        std::error_code ec;
        if (fs::exists(c, ec)) return c;
    }
    return {};
}

// ============================================================================
// Direct VTable Bridge to ISteamClient / ISteamUser / ISteamUtils / ISteamUserStats
// ============================================================================
using HSteamPipe = int32_t;
using HSteamUser = int32_t;

#pragma pack(push, 1)
struct CallbackMsg {
    int32_t hSteamUser = 0;
    int32_t iCallback = 0;
    uint8_t* pubParam = nullptr;
    int32_t cubParam = 0;
};
#pragma pack(pop)

constexpr int32_t kCallbackUserStatsReceived = 1101;
constexpr int32_t kCallbackUserStatsStored   = 1102;

using CreateInterfaceFn       = void* (*)(const char* name, int* returnCode);
using SteamBGetCallbackFn     = bool (*)(HSteamPipe pipe, CallbackMsg* msg);
using SteamFreeLastCallbackFn = bool (*)(HSteamPipe pipe);

#ifdef _WIN32
#define STEAM_THISCALL __fastcall
#else
#define STEAM_THISCALL
#endif

// Helper to read virtual function pointer from C++ object's vtable
template <typename Fn>
Fn getVFunc(void* instance, size_t vtableIndex) {
    auto** vtable = *reinterpret_cast<void***>(instance);
    return reinterpret_cast<Fn>(vtable[vtableIndex]);
}

// ISteamClient018+ vtable function types
using FnCreateSteamPipe           = HSteamPipe(STEAM_THISCALL*)(void* self);
using FnBReleaseSteamPipe         = bool(STEAM_THISCALL*)(void* self, HSteamPipe pipe);
using FnConnectToGlobalUser       = HSteamUser(STEAM_THISCALL*)(void* self, HSteamPipe pipe);
using FnReleaseUser               = void(STEAM_THISCALL*)(void* self, HSteamPipe pipe, HSteamUser user);
using FnGetISteamUser             = void*(STEAM_THISCALL*)(void* self, HSteamUser user, HSteamPipe pipe, const char* ver);
using FnGetISteamUtils            = void*(STEAM_THISCALL*)(void* self, HSteamPipe pipe, const char* ver);
using FnGetISteamUserStats        = void*(STEAM_THISCALL*)(void* self, HSteamUser user, HSteamPipe pipe, const char* ver);
using FnBShutdownIfAllPipesClosed = bool(STEAM_THISCALL*)(void* self);

// ISteamUtils005+ vtable index 9: uint32 GetAppID()
using FnUtilsGetAppId = uint32_t(STEAM_THISCALL*)(void* self);

// ISteamUser012+ vtable index 2: CSteamID GetSteamID()
// Note: On Windows x64 MSVC ABI, returning a C++ class/struct (CSteamID) passes a hidden return pointer as 2nd arg!
// On Linux SystemV x86_64 ABI, an 8-byte trivial struct returns directly in RAX!
#ifdef _WIN32
using FnUserGetSteamId = uint64_t*(STEAM_THISCALL*)(void* self, uint64_t* outSteamId);
#else
using FnUserGetSteamId = uint64_t(STEAM_THISCALL*)(void* self);
#endif

// ISteamUserStats013 vtable indices:
// 6  = SetAchievement(const char*)
// 7  = ClearAchievement(const char*)
// 8  = GetAchievementAndUnlockTime(const char*, bool*, uint32*)
// 9  = StoreStats()
// 13 = GetNumAchievements()
// 14 = GetAchievementName(uint32)
// 15 = RequestUserStats(CSteamID)
// 20 = ResetAllStats(bool bAchievementsToo)
using FnStatsSetAchievement   = bool(STEAM_THISCALL*)(void* self, const char* name);
using FnStatsClearAchievement = bool(STEAM_THISCALL*)(void* self, const char* name);
using FnStatsStoreStats       = bool(STEAM_THISCALL*)(void* self);
using FnStatsGetNumAch        = uint32_t(STEAM_THISCALL*)(void* self);
using FnStatsGetAchName       = const char*(STEAM_THISCALL*)(void* self, uint32_t idx);
using FnStatsRequestUserStats = uint64_t(STEAM_THISCALL*)(void* self, uint64_t steamId);
using FnStatsResetAllStats    = bool(STEAM_THISCALL*)(void* self, bool achievementsToo);

struct DirectSteamSession {
    LibHandle lib = nullptr;
    void* steamClient = nullptr;
    void* steamUser = nullptr;
    void* steamUtils = nullptr;
    void* steamUserStats = nullptr;
    HSteamPipe pipe = 0;
    HSteamUser user = 0;
    SteamBGetCallbackFn bGetCallback = nullptr;
    SteamFreeLastCallbackFn freeLastCallback = nullptr;

    ~DirectSteamSession() {
        shutdown();
    }

    bool connect(uint32_t expectedAppId, const std::string& customLibPath, std::string& outErr) {
        fs::path clientLibPath = findOfficialSteamClientLib(customLibPath);
        if (clientLibPath.empty()) {
            outErr = "ERR_NO_STEAM_CLIENT_INSTALLATION";
            return false;
        }

#ifdef _WIN32
        prependWindowsDllSearchDir(clientLibPath.parent_path());
#endif

        lib = openLib(clientLibPath);
        if (!lib) {
            outErr = "ERR_LOAD_STEAMCLIENT_FAILED";
            return false;
        }

        auto createInterface = reinterpret_cast<CreateInterfaceFn>(getSym(lib, "CreateInterface"));
        bGetCallback = reinterpret_cast<SteamBGetCallbackFn>(getSym(lib, "Steam_BGetCallback"));
        freeLastCallback = reinterpret_cast<SteamFreeLastCallbackFn>(getSym(lib, "Steam_FreeLastCallback"));

        if (!createInterface) {
            outErr = "ERR_CREATEINTERFACE_MISSING";
            return false;
        }

        const char* clientVersions[] = {"SteamClient021", "SteamClient020", "SteamClient019", "SteamClient018", "SteamClient017"};
        for (const char* ver : clientVersions) {
            int rc = 0;
            steamClient = createInterface(ver, &rc);
            if (steamClient) break;
        }
        if (!steamClient) {
            outErr = "ERR_ISTEAMCLIENT_UNAVAILABLE";
            return false;
        }

        pipe = getVFunc<FnCreateSteamPipe>(steamClient, 0)(steamClient);
        if (pipe == 0) {
            outErr = "ERR_STEAM_CLIENT_NOT_RUNNING";
            return false;
        }

        user = getVFunc<FnConnectToGlobalUser>(steamClient, 2)(steamClient, pipe);
        if (user == 0) {
            outErr = "ERR_STEAM_USER_NOT_LOGGED_IN";
            return false;
        }

        auto getUtils = getVFunc<FnGetISteamUtils>(steamClient, 9);
        const char* utilsVersions[] = {"SteamUtils010", "SteamUtils009", "SteamUtils007", "SteamUtils005"};
        for (const char* uv : utilsVersions) {
            steamUtils = getUtils(steamClient, pipe, uv);
            if (steamUtils) break;
        }
        if (!steamUtils) {
            outErr = "ERR_ISTEAMUTILS_FAILED";
            return false;
        }

        uint32_t activeApp = getVFunc<FnUtilsGetAppId>(steamUtils, 9)(steamUtils);
        if (activeApp != expectedAppId && activeApp != 0) {
            outErr = "ERR_APPID_MISMATCH";
            return false;
        }

        auto getUser = getVFunc<FnGetISteamUser>(steamClient, 5);
        const char* userVersions[] = {"SteamUser023", "SteamUser021", "SteamUser020", "SteamUser019", "SteamUser012"};
        for (const char* usrV : userVersions) {
            steamUser = getUser(steamClient, user, pipe, usrV);
            if (steamUser) break;
        }

        auto getStats = getVFunc<FnGetISteamUserStats>(steamClient, 13);
        const char* statsVersions[] = {
            "STEAMUSERSTATS_INTERFACE_VERSION013",
            "STEAMUSERSTATS_INTERFACE_VERSION012",
            "STEAMUSERSTATS_INTERFACE_VERSION011"
        };
        for (const char* sv : statsVersions) {
            steamUserStats = getStats(steamClient, user, pipe, sv);
            if (steamUserStats) break;
        }

        return true;
    }

    uint64_t getSteamId64() const {
        if (!steamUser) return 0;
#ifdef _WIN32
        uint64_t sid = 0;
        getVFunc<FnUserGetSteamId>(steamUser, 2)(steamUser, &sid);
        return sid;
#else
        return getVFunc<FnUserGetSteamId>(steamUser, 2)(steamUser);
#endif
    }

    bool pumpCallbacksUntil(int32_t targetCallbackId, int timeoutMs) const {
        if (!bGetCallback || !freeLastCallback || pipe == 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(timeoutMs));
            return false;
        }
        auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
        while (std::chrono::steady_clock::now() < deadline) {
            CallbackMsg msg{};
            while (bGetCallback(pipe, &msg)) {
                bool matched = (msg.iCallback == targetCallbackId);
                freeLastCallback(pipe);
                if (matched) return true;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
        }
        return false;
    }

    void pumpIdleCallbacks() const {
        if (!bGetCallback || !freeLastCallback || pipe == 0) return;
        CallbackMsg msg{};
        while (bGetCallback(pipe, &msg)) {
            freeLastCallback(pipe);
        }
    }

    void shutdown() {
        if (steamClient) {
            if (user != 0 && pipe != 0) {
                getVFunc<FnReleaseUser>(steamClient, 4)(steamClient, pipe, user);
                user = 0;
            }
            if (pipe != 0) {
                getVFunc<FnBReleaseSteamPipe>(steamClient, 1)(steamClient, pipe);
                pipe = 0;
            }
            getVFunc<FnBShutdownIfAllPipesClosed>(steamClient, 23)(steamClient);
            steamClient = nullptr;
        }
    }
};

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "Usage:\n"
                  << "  steamvault-idler <app_id> [steam_client_path]\n"
                  << "  steamvault-idler <app_id> --unlock-all [steam_client_path]\n"
                  << "  steamvault-idler <app_id> --unlock <ID1,ID2,...> [steam_client_path]\n"
                  << "  steamvault-idler <app_id> --reset-all [steam_client_path]\n";
        return 1;
    }

    std::string appIdStr = argv[1];
    uint32_t appId = 0;
    try { appId = static_cast<uint32_t>(std::stoul(appIdStr)); } catch (...) {}
    if (appId == 0) {
        std::cerr << "ERR_INVALID_APPID\n";
        return 1;
    }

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

    // Crucial SAM / Idler environment setup BEFORE loading steamclient64.dll!
#ifdef _WIN32
    SetEnvironmentVariableA("SteamAppId", appIdStr.c_str());
    SetEnvironmentVariableA("SteamGameId", nullptr);
    SetEnvironmentVariableA("SteamOverlayGameId", nullptr);
#else
    setenv("SteamAppId", appIdStr.c_str(), 1);
    unsetenv("SteamGameId");
    unsetenv("SteamOverlayGameId");
#endif

    DirectSteamSession session;
    std::string err;
    bool connected = session.connect(appId, customLibPath, err);

    // ========================================================================
    // MODE A: ACHIEVEMENT UNLOCKER / RESETTER (SAM-style direct IPC)
    // ========================================================================
    if (mode != "idle") {
        if (!connected) {
            std::cerr << err << "\n";
            return 2;
        }
        if (!session.steamUserStats) {
            std::cerr << "ERR_STEAM_STATS_INTERFACE_UNAVAILABLE\n";
            return 3;
        }

        // Request current user stats & wait for UserStatsReceived_t (1101)
        uint64_t sid = session.getSteamId64();
        if (sid != 0) {
            getVFunc<FnStatsRequestUserStats>(session.steamUserStats, 15)(session.steamUserStats, sid);
            session.pumpCallbacksUntil(kCallbackUserStatsReceived, 2000);
        }

        auto fnGetNum   = getVFunc<FnStatsGetNumAch>(session.steamUserStats, 13);
        auto fnGetName  = getVFunc<FnStatsGetAchName>(session.steamUserStats, 14);
        auto fnSetAch   = getVFunc<FnStatsSetAchievement>(session.steamUserStats, 6);
        auto fnClearAch = getVFunc<FnStatsClearAchievement>(session.steamUserStats, 7);
        auto fnStore    = getVFunc<FnStatsStoreStats>(session.steamUserStats, 9);
        auto fnResetAll = getVFunc<FnStatsResetAllStats>(session.steamUserStats, 20);

        int modified = 0;
        if (mode == "--unlock-all") {
            uint32_t count = fnGetNum(session.steamUserStats);
            for (uint32_t i = 0; i < count; ++i) {
                const char* name = fnGetName(session.steamUserStats, i);
                if (name && name[0] != '\0') {
                    if (fnSetAch(session.steamUserStats, name)) {
                        ++modified;
                    }
                }
            }
        } else if (mode == "--unlock") {
            for (const auto& id : splitCsv(targetIdsCsv)) {
                if (fnSetAch(session.steamUserStats, id.c_str())) {
                    ++modified;
                }
            }
        } else if (mode == "--reset-all") {
            uint32_t count = fnGetNum(session.steamUserStats);
            if (fnResetAll(session.steamUserStats, true)) {
                modified = static_cast<int>(count);
            } else {
                for (uint32_t i = 0; i < count; ++i) {
                    const char* name = fnGetName(session.steamUserStats, i);
                    if (name && fnClearAch(session.steamUserStats, name)) ++modified;
                }
            }
        }

        bool stored = fnStore(session.steamUserStats);
        if (stored) {
            session.pumpCallbacksUntil(kCallbackUserStatsStored, 2000);
        }

        std::cout << "OK_ACHIEVEMENTS_MODIFIED=" << modified << " STORED=" << (stored ? 1 : 0) << std::endl;
        return stored ? 0 : 4;
    }

    // ========================================================================
    // MODE B: CARD FARMING IDLER (Keeps Steam IPC pipe open as "In-Game"!)
    // ========================================================================
    if (!connected) {
        std::cerr << "[steamvault-idler] AppID=" << appId << " ERROR=" << err << std::endl;
        return 2;
    }

    std::cout << "[steamvault-idler] AppID=" << appId << " IPC=CONNECTED" << std::endl;
    while (gRunning) {
        session.pumpIdleCallbacks();
        std::this_thread::sleep_for(std::chrono::milliseconds(400));
    }

    return 0;
}
