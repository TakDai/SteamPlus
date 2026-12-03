#pragma once

#include "core/Config.hpp"
#include "core/Database.hpp"
#include "core/Types.hpp"
#include "steam/SteamApi.hpp"

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace steamvault {

struct FarmSessionStatus {
    bool running = false;
    std::string phaseLabel;
    std::vector<uint32_t> activeAppIds;
    std::vector<std::string> activeGameNames;
    int totalCardsRemaining = 0;
    int cardsFarmedThisSession = 0;
    int64_t sessionStartedAt = 0;
    int secondsUntilNextPoll = 0;
    double estimatedRemainingValueEur = 0.0;
};

class CardFarmer {
public:
    CardFarmer(const SteamApi& steamApi, Database& db);
    ~CardFarmer();

    // Scan Steam badges and refresh SQLite queue
    std::vector<CardDropItem> scanBadges(const AppConfig& config);

    // Pure selection algorithm (exposed for unit testing)
    static std::vector<uint32_t> selectAppsToIdle(const std::vector<CardDropItem>& queue,
                                                  FarmStrategy strategy,
                                                  int maxConcurrent);

    void start(const AppConfig& config, std::function<void()> onStateChanged = nullptr);
    void stop();

    bool isRunning() const { return running_.load(); }
    FarmSessionStatus getStatus() const;

private:
    void syncIdlerProcesses(const std::vector<uint32_t>& targetAppIds, const std::string& steamApiLibPath);
    void stopAllIdlers();
    int64_t spawnIdlerProcess(uint32_t appId, const std::string& steamApiLibPath);
    void killIdlerProcess(int64_t pid);

    const SteamApi& steamApi_;
    Database& db_;

    std::atomic<bool> running_{false};
    std::atomic<bool> stopRequested_{false};
    std::thread worker_;

    mutable std::mutex statusMutex_;
    FarmSessionStatus status_;
    std::unordered_map<uint32_t, int64_t> activePids_; // appId -> OS pid
};

} // namespace steamvault
