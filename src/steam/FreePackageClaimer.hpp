#pragma once

#include "core/Config.hpp"
#include "core/Database.hpp"
#include "core/HttpClient.hpp"
#include "core/Types.hpp"
#include "steam/SteamApi.hpp"

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace steamvault {

struct DiscoveryProgress {
    bool running = false;
    int scannedCount = 0;
    int totalStoreCount = 0;
    int pagesFetched = 0;
};

struct ClaimProgress {
    bool running = false;
    int totalToClaim = 0;
    int processed = 0;
    int succeeded = 0;
    int alreadyOwned = 0;
    int failed = 0;
    bool hitRateLimit = false;
    int cooldownSecondsRemaining = 0;
    std::string currentPackageName;
};

class FreePackageClaimer {
public:
    FreePackageClaimer(const HttpClient& http, const SteamApi& steamApi, Database& db);
    ~FreePackageClaimer();

    // Synchronous discovery (maxPages = 0 means UNLIMITED: scans all 73,000+ free items)
    std::vector<FreePackage> discoverFromSteamStore(int maxPages = 0);

    // Async streaming discovery with live progress & stop support (maxPages = 0 = UNLIMITED!)
    void startDiscovery(int maxPages = 0, std::function<void()> onBatchSaved = nullptr);
    void stopDiscovery();
    DiscoveryProgress getDiscoveryProgress() const;

    // Import SteamDB-style free packages from JSON or plain list of SubIDs
    std::vector<FreePackage> importPackageList(const std::string& content);

    // Cross-reference pending packages against user's owned library
    int markAlreadyOwned(const std::vector<OwnedGame>& ownedGames);

    // Start async batch claiming (0 = UNLIMITED + auto-cooldown marathon on Steam rate limit)
    void startBatchClaim(const AppConfig& config, std::function<void()> onUpdated = nullptr);
    void stopBatchClaim();

    ClaimProgress getProgress() const;

private:
    const HttpClient& http_;
    const SteamApi& steamApi_;
    Database& db_;

    std::atomic<bool> stopDiscoveryRequested_{false};
    std::thread discoveryWorker_;
    mutable std::mutex discoveryMutex_;
    DiscoveryProgress discoveryProgress_;

    std::atomic<bool> stopRequested_{false};
    std::thread worker_;
    mutable std::mutex progressMutex_;
    ClaimProgress progress_;
};

} // namespace steamvault
