// SteamVault Native Idler Helper Process
// Registers a Steam AppID with the locally running Steam client via Steamworks API
// (dynamically loading libsteam_api.so / steam_api64.dll when available), without downloading the game.

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <iostream>
#include <string>
#include <thread>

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
} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "Usage: steamvault-idler <app_id> [path_to_steam_api_lib]\n";
        return 1;
    }

    std::string appId = argv[1];
    std::string customLibPath = (argc >= 3) ? argv[2] : "";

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

    SteamShutdownFn steamShutdown = nullptr;
    SteamRunCallbacksFn steamRunCallbacks = nullptr;
    bool steamConnected = false;

#ifdef _WIN32
    HMODULE lib = LoadLibraryA(customLibPath.empty() ? "steam_api64.dll" : customLibPath.c_str());
    if (lib) {
        auto initFn = reinterpret_cast<SteamInitFn>(GetProcAddress(lib, "SteamAPI_Init"));
        steamShutdown = reinterpret_cast<SteamShutdownFn>(GetProcAddress(lib, "SteamAPI_Shutdown"));
        steamRunCallbacks = reinterpret_cast<SteamRunCallbacksFn>(GetProcAddress(lib, "SteamAPI_RunCallbacks"));
        if (initFn && initFn()) {
            steamConnected = true;
        }
    }
#else
    const char* libName = customLibPath.empty() ? "libsteam_api.so" : customLibPath.c_str();
    void* lib = dlopen(libName, RTLD_NOW);
    if (lib) {
        auto initFn = reinterpret_cast<SteamInitFn>(dlsym(lib, "SteamAPI_Init"));
        steamShutdown = reinterpret_cast<SteamShutdownFn>(dlsym(lib, "SteamAPI_Shutdown"));
        steamRunCallbacks = reinterpret_cast<SteamRunCallbacksFn>(dlsym(lib, "SteamAPI_RunCallbacks"));
        if (initFn && initFn()) {
            steamConnected = true;
        }
    }
#endif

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
