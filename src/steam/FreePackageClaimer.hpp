#pragma once

#include "core/Config.hpp"
#include "core/Database.hpp"
#include "core/HttpClient.hpp"
#include "core/Types.hpp"
#include "steam/SteamApi.hpp"

#include <atomic>
#include <functional>
#include <string>
#include <thread>
#include <vector>

namespace steamvault {

struct ClaimProgress {
    bool running = false;
    int totalToClaim = 0;
    int processed = 0;
    int succeeded = 0;
    int alreadyOwned = 0;
    int failed = 0;
    bool hitRateLimit = false;
    std::string currentPackageName;
};

class FreePackageClaimer {
public:
    FreePackageClaimer(const HttpClient& http, const SteamApi& steamApi, Database& db);
    ~FreePackageClaimer();

    // Fetch free games/packages from Steam Store search API (paginated)
    std::vector<FreePackage> discoverFromSteamStore(int maxPages = 5);

    // Import SteamDB-style free packages from JSON or plain list of SubIDs
    std::vector<FreePackage> importPackageList(const std::string& content);

    // Cross-reference pending packages against user's owned library
    int markAlreadyOwned(const std::vector<OwnedGame>& ownedGames);

    // Start async batch claiming of pending free packages
    void startBatchClaim(const AppConfig& config, std::function<void()> onUpdated = nullptr);
    void stopBatchClaim();

    ClaimProgress getProgress() const;

private:
    const HttpClient& http_;
    const SteamApi& steamApi_;
    Database& db_;

    std::atomic<bool> stopRequested_{false};
    std::thread worker_;
    mutable std::mutex progressMutex_;
    ClaimProgress progress_;
};

} // namespace steamvault
