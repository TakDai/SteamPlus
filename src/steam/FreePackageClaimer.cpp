#include "steam/FreePackageClaimer.hpp"
#include "core/Logger.hpp"

#include <chrono>
#include <nlohmann/json.hpp>
#include <regex>
#include <unordered_set>

namespace steamvault {

using json = nlohmann::json;

namespace {

int64_t nowUnix() {
    return std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

} // namespace

FreePackageClaimer::FreePackageClaimer(const HttpClient& http, const SteamApi& steamApi, Database& db)
    : http_(http), steamApi_(steamApi), db_(db) {}

FreePackageClaimer::~FreePackageClaimer() {
    stopDiscovery();
    stopBatchClaim();
}

std::vector<FreePackage> FreePackageClaimer::discoverFromSteamStore(int maxPages) {
    std::vector<FreePackage> allDiscovered;
    std::unordered_set<uint32_t> seenSubs;
    int64_t now = nowUnix();

    static const std::regex kAppIdRe(R"re(/app/(\d+)/)re");
    static const std::regex kSubIdRe(R"re(/sub/(\d+)/)re");
    static const std::regex kDataSubRe(R"re(data-ds-packageid="(\d+)")re");
    static const std::regex kDataAppRe(R"re(data-ds-appid="(\d+)")re");
    static const std::regex kTitleRe(R"re(class="title">([^<]+)<)re");

    int start = 0;
    int page = 0;
    int totalCount = 0;
    int consecutiveErrors = 0;

    while (!stopDiscoveryRequested_) {
        if (maxPages > 0 && page >= maxPages) break;

        std::string url = "https://store.steampowered.com/search/results/?query&start=" +
                          std::to_string(start) + "&count=100&maxprice=free&infinite=1&json=1";

        auto resp = http_.get(url, {{"X-Requested-With", "XMLHttpRequest"}}, "", 25);
        if (!resp.ok()) {
            consecutiveErrors++;
            if (consecutiveErrors >= 3) {
                Logger::instance().warning("FreePackages", "Arret du scan apres 3 erreurs HTTP consecutives.");
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1500));
            continue;
        }
        consecutiveErrors = 0;

        std::vector<FreePackage> pageBatch;
        int rowsOnPage = 0;

        try {
            auto j = json::parse(resp.body);
            totalCount = j.value("total_count", totalCount);
            std::string html = j.value("results_html", "");
            if (html.empty()) break;

            size_t pos = 0;
            const std::string rowMarker = "search_result_row";
            while ((pos = html.find(rowMarker, pos)) != std::string::npos) {
                size_t nextPos = html.find(rowMarker, pos + rowMarker.size());
                std::string row = (nextPos == std::string::npos)
                    ? html.substr(pos)
                    : html.substr(pos, nextPos - pos);
                pos += rowMarker.size();
                rowsOnPage++;

                uint32_t appId = 0;
                uint32_t subId = 0;
                std::smatch m;
                if (std::regex_search(row, m, kDataAppRe)) appId = static_cast<uint32_t>(std::stoul(m[1].str()));
                else if (std::regex_search(row, m, kAppIdRe)) appId = static_cast<uint32_t>(std::stoul(m[1].str()));

                if (std::regex_search(row, m, kDataSubRe)) subId = static_cast<uint32_t>(std::stoul(m[1].str()));
                else if (std::regex_search(row, m, kSubIdRe)) subId = static_cast<uint32_t>(std::stoul(m[1].str()));

                if (subId == 0 && appId > 0) subId = appId;
                if (subId == 0 || !seenSubs.insert(subId).second) continue;

                FreePackage pkg;
                pkg.subId = subId;
                pkg.appId = appId;
                pkg.packageType = "Game";
                pkg.source = "SteamStore";
                pkg.status = PackageStatus::Pending;
                pkg.discoveredAt = now;

                if (std::regex_search(row, m, kTitleRe)) {
                    pkg.name = m[1].str();
                } else {
                    pkg.name = "Free Package #" + std::to_string(subId);
                }

                pageBatch.push_back(pkg);
                allDiscovered.push_back(std::move(pkg));
            }
        } catch (const std::exception& e) {
            Logger::instance().error("FreePackages", std::string("Erreur JSON Steam Store: ") + e.what());
            break;
        }

        if (!pageBatch.empty()) {
            db_.upsertFreePackages(pageBatch);
        }

        page++;
        start += std::max(rowsOnPage, 100);

        {
            std::lock_guard<std::mutex> lock(discoveryMutex_);
            discoveryProgress_.scannedCount = static_cast<int>(allDiscovered.size());
            discoveryProgress_.totalStoreCount = totalCount;
            discoveryProgress_.pagesFetched = page;
        }

        if (rowsOnPage == 0 || (totalCount > 0 && start >= totalCount)) {
            break;
        }

        // Small polite pause so Steam Store doesn't throttle pagination
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
    }

    Logger::instance().success("FreePackages",
        "Scan termine : " + std::to_string(allDiscovered.size()) + " packages gratuits trouves sur Steam Store.");
    return allDiscovered;
}

void FreePackageClaimer::startDiscovery(int maxPages, std::function<void()> onBatchSaved) {
    stopDiscovery();
    stopDiscoveryRequested_ = false;

    {
        std::lock_guard<std::mutex> lock(discoveryMutex_);
        discoveryProgress_ = DiscoveryProgress{};
        discoveryProgress_.running = true;
    }

    discoveryWorker_ = std::thread([this, maxPages, onBatchSaved = std::move(onBatchSaved)]() {
        Logger::instance().info("FreePackages",
            maxPages == 0
                ? "Demarrage du scan ILLIMITE de tout le catalogue gratuit Steam..."
                : ("Demarrage du scan Steam Store (" + std::to_string(maxPages) + " pages)..."));

        std::unordered_set<uint32_t> seenSubs;
        int64_t now = nowUnix();

        static const std::regex kAppIdRe(R"re(/app/(\d+)/)re");
        static const std::regex kSubIdRe(R"re(/sub/(\d+)/)re");
        static const std::regex kDataSubRe(R"re(data-ds-packageid="(\d+)")re");
        static const std::regex kDataAppRe(R"re(data-ds-appid="(\d+)")re");
        static const std::regex kTitleRe(R"re(class="title">([^<]+)<)re");

        int start = 0;
        int page = 0;
        int totalCount = 0;
        int totalFound = 0;
        int consecutiveErrors = 0;

        while (!stopDiscoveryRequested_) {
            if (maxPages > 0 && page >= maxPages) break;

            std::string url = "https://store.steampowered.com/search/results/?query&start=" +
                              std::to_string(start) + "&count=100&maxprice=free&infinite=1&json=1";

            auto resp = http_.get(url, {{"X-Requested-With", "XMLHttpRequest"}}, "", 25);
            if (!resp.ok()) {
                consecutiveErrors++;
                if (consecutiveErrors >= 4) {
                    Logger::instance().warning("FreePackages", "Pause/arret du scan apres erreurs reseau repetees.");
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(2000));
                continue;
            }
            consecutiveErrors = 0;

            std::vector<FreePackage> pageBatch;
            int rowsOnPage = 0;

            try {
                auto j = json::parse(resp.body);
                totalCount = j.value("total_count", totalCount);
                std::string html = j.value("results_html", "");
                if (html.empty()) break;

                size_t pos = 0;
                const std::string rowMarker = "search_result_row";
                while ((pos = html.find(rowMarker, pos)) != std::string::npos) {
                    size_t nextPos = html.find(rowMarker, pos + rowMarker.size());
                    std::string row = (nextPos == std::string::npos)
                        ? html.substr(pos)
                        : html.substr(pos, nextPos - pos);
                    pos += rowMarker.size();
                    rowsOnPage++;

                    uint32_t appId = 0;
                    uint32_t subId = 0;
                    std::smatch m;
                    if (std::regex_search(row, m, kDataAppRe)) appId = static_cast<uint32_t>(std::stoul(m[1].str()));
                    else if (std::regex_search(row, m, kAppIdRe)) appId = static_cast<uint32_t>(std::stoul(m[1].str()));

                    if (std::regex_search(row, m, kDataSubRe)) subId = static_cast<uint32_t>(std::stoul(m[1].str()));
                    else if (std::regex_search(row, m, kSubIdRe)) subId = static_cast<uint32_t>(std::stoul(m[1].str()));

                    if (subId == 0 && appId > 0) subId = appId;
                    if (subId == 0 || !seenSubs.insert(subId).second) continue;

                    FreePackage pkg;
                    pkg.subId = subId;
                    pkg.appId = appId;
                    pkg.packageType = "Game";
                    pkg.source = "SteamStore";
                    pkg.status = PackageStatus::Pending;
                    pkg.discoveredAt = now;

                    if (std::regex_search(row, m, kTitleRe)) {
                        pkg.name = m[1].str();
                    } else {
                        pkg.name = "Free Package #" + std::to_string(subId);
                    }
                    pageBatch.push_back(std::move(pkg));
                }
            } catch (const std::exception& e) {
                Logger::instance().error("FreePackages", std::string("Erreur JSON Steam Store: ") + e.what());
                break;
            }

            if (!pageBatch.empty()) {
                db_.upsertFreePackages(pageBatch);
                totalFound += static_cast<int>(pageBatch.size());
            }

            page++;
            start += std::max(rowsOnPage, 100);

            {
                std::lock_guard<std::mutex> lock(discoveryMutex_);
                discoveryProgress_.scannedCount = totalFound;
                discoveryProgress_.totalStoreCount = totalCount;
                discoveryProgress_.pagesFetched = page;
            }

            // Refresh UI every 3 pages (~300 games) so user sees live growth without choking SQLite reads
            if (onBatchSaved && (page % 3 == 0 || page == 1)) {
                onBatchSaved();
            }

            if (rowsOnPage == 0 || (totalCount > 0 && start >= totalCount)) {
                break;
            }

            std::this_thread::sleep_for(std::chrono::milliseconds(150));
        }

        // Cross-reference owned games at the end
        auto owned = db_.getOwnedGames();
        if (!owned.empty()) {
            markAlreadyOwned(owned);
        }

        {
            std::lock_guard<std::mutex> lock(discoveryMutex_);
            discoveryProgress_.running = false;
        }
        if (onBatchSaved) onBatchSaved();

        Logger::instance().success("FreePackages",
            "Scan termine : " + std::to_string(totalFound) + " jeux/packages gratuits indexes dans SteamPlus !");
    });
}

void FreePackageClaimer::stopDiscovery() {
    stopDiscoveryRequested_ = true;
    if (discoveryWorker_.joinable()) {
        discoveryWorker_.join();
    }
    std::lock_guard<std::mutex> lock(discoveryMutex_);
    discoveryProgress_.running = false;
}

DiscoveryProgress FreePackageClaimer::getDiscoveryProgress() const {
    std::lock_guard<std::mutex> lock(discoveryMutex_);
    return discoveryProgress_;
}

std::vector<FreePackage> FreePackageClaimer::importPackageList(const std::string& content) {
    std::vector<FreePackage> imported;
    std::unordered_set<uint32_t> seen;
    int64_t now = nowUnix();

    try {
        auto j = json::parse(content);
        if (j.is_array()) {
            for (const auto& item : j) {
                FreePackage pkg;
                pkg.source = "SteamDB Import";
                pkg.packageType = "Game";
                pkg.discoveredAt = now;
                if (item.is_number_unsigned()) {
                    pkg.subId = item.get<uint32_t>();
                    pkg.name = "SteamDB Sub #" + std::to_string(pkg.subId);
                } else if (item.is_object()) {
                    pkg.subId = item.value("subid", item.value("subId", item.value("id", uint32_t{0})));
                    pkg.appId = item.value("appid", item.value("appId", uint32_t{0}));
                    pkg.name = item.value("name", "SteamDB Sub #" + std::to_string(pkg.subId));
                    pkg.packageType = item.value("type", "Game");
                }
                if (pkg.subId > 0 && seen.insert(pkg.subId).second) {
                    imported.push_back(std::move(pkg));
                }
            }
        }
    } catch (...) {
        static const std::regex kNumRe(R"(\b(\d{4,8})\b)");
        auto begin = std::sregex_iterator(content.begin(), content.end(), kNumRe);
        auto end = std::sregex_iterator();
        for (auto it = begin; it != end; ++it) {
            uint32_t subId = static_cast<uint32_t>(std::stoul((*it)[1].str()));
            if (seen.insert(subId).second) {
                FreePackage pkg;
                pkg.subId = subId;
                pkg.name = "Package #" + std::to_string(subId);
                pkg.packageType = "Game";
                pkg.source = "Imported";
                pkg.discoveredAt = now;
                imported.push_back(std::move(pkg));
            }
        }
    }

    if (!imported.empty()) {
        db_.upsertFreePackages(imported);
        Logger::instance().success("FreePackages", std::to_string(imported.size()) + " packages importes.");
    }
    return imported;
}

int FreePackageClaimer::markAlreadyOwned(const std::vector<OwnedGame>& ownedGames) {
    std::unordered_set<uint32_t> ownedApps;
    for (const auto& g : ownedGames) ownedApps.insert(g.appId);

    auto packages = db_.getFreePackages();
    int marked = 0;
    for (const auto& p : packages) {
        if (p.status == PackageStatus::Pending && p.appId > 0 && ownedApps.count(p.appId)) {
            db_.updateFreePackageStatus(p.subId, PackageStatus::AlreadyOwned, "Deja dans la bibliotheque", 0);
            ++marked;
        }
    }
    return marked;
}

void FreePackageClaimer::startBatchClaim(const AppConfig& config, std::function<void()> onUpdated) {
    stopBatchClaim();
    stopRequested_ = false;

    worker_ = std::thread([this, config, onUpdated = std::move(onUpdated)]() {
        auto allPackages = db_.getFreePackages();

        std::unordered_set<uint32_t> ownedApps, ownedSubs;
        if (config.hasSessionCookies()) {
            steamApi_.fetchDynamicUserData(config, ownedApps, ownedSubs);
        }

        std::vector<FreePackage> queue;
        for (const auto& p : allPackages) {
            if (p.status != PackageStatus::Pending && p.status != PackageStatus::RateLimited) continue;
            if (config.skipDemosAndTools && (p.packageType == "Demo" || p.packageType == "Tool")) continue;
            if (ownedSubs.count(p.subId) || (p.appId > 0 && ownedApps.count(p.appId))) {
                db_.updateFreePackageStatus(p.subId, PackageStatus::AlreadyOwned, "Deja possede (Steam)", 0);
                continue;
            }
            queue.push_back(p);
            if (config.claimBatchSize > 0 && static_cast<int>(queue.size()) >= config.claimBatchSize) {
                break;
            }
        }

        {
            std::lock_guard<std::mutex> lock(progressMutex_);
            progress_ = ClaimProgress{};
            progress_.running = true;
            progress_.totalToClaim = static_cast<int>(queue.size());
        }

        Logger::instance().info("FreePackages",
            "Demarrage du claim " +
            std::string(config.claimBatchSize == 0 ? "ILLIMITE" : "par batch") +
            " (" + std::to_string(queue.size()) + " packages en file).");

        for (size_t idx = 0; idx < queue.size() && !stopRequested_; ++idx) {
            const auto& pkg = queue[idx];

            {
                std::lock_guard<std::mutex> lock(progressMutex_);
                progress_.currentPackageName = pkg.name;
                progress_.cooldownSecondsRemaining = 0;
            }

            auto res = steamApi_.claimFreeLicense(config, pkg.subId, pkg.appId);
            int64_t ts = (res.status == PackageStatus::Claimed) ? nowUnix() : 0;
            db_.updateFreePackageStatus(pkg.subId, res.status, res.message, ts);

            if (res.status == PackageStatus::RateLimited) {
                if (config.autoCooldownOnRateLimit) {
                    int waitSec = std::max(60, config.rateLimitCooldownMinutes * 60);
                    Logger::instance().warning("FreePackages",
                        "Rate-limit Steam (~50/h) atteint ! Reprise automatique dans " +
                        std::to_string(config.rateLimitCooldownMinutes) + " min (Mode Marathon actif)...");
                    {
                        std::lock_guard<std::mutex> lock(progressMutex_);
                        progress_.hitRateLimit = true;
                        progress_.cooldownSecondsRemaining = waitSec;
                    }
                    if (onUpdated) onUpdated();

                    for (int s = waitSec; s > 0 && !stopRequested_; --s) {
                        {
                            std::lock_guard<std::mutex> lock(progressMutex_);
                            progress_.cooldownSecondsRemaining = s;
                        }
                        std::this_thread::sleep_for(std::chrono::seconds(1));
                    }
                    if (!stopRequested_) {
                        // Retry this same package after cooldown
                        if (idx > 0) --idx;
                        else {
                            // Re-run idx 0 by continuing with manual retry
                            auto retryRes = steamApi_.claimFreeLicense(config, pkg.subId, pkg.appId);
                            db_.updateFreePackageStatus(pkg.subId, retryRes.status, retryRes.message,
                                                        retryRes.status == PackageStatus::Claimed ? nowUnix() : 0);
                        }
                    }
                    continue;
                } else {
                    {
                        std::lock_guard<std::mutex> lock(progressMutex_);
                        progress_.hitRateLimit = true;
                        progress_.processed++;
                        progress_.failed++;
                    }
                    Logger::instance().warning("FreePackages", "Rate-limit Steam atteint (~50/h). Arret demande.");
                    break;
                }
            }

            {
                std::lock_guard<std::mutex> lock(progressMutex_);
                progress_.hitRateLimit = false;
                progress_.processed++;
                if (res.status == PackageStatus::Claimed) progress_.succeeded++;
                else if (res.status == PackageStatus::AlreadyOwned) progress_.alreadyOwned++;
                else progress_.failed++;
            }

            if (res.status == PackageStatus::Claimed) {
                Logger::instance().success("FreePackages", "Recupere : " + pkg.name + " (AppID " + std::to_string(pkg.appId) + ")");
            } else {
                Logger::instance().info("FreePackages", pkg.name + " -> " + res.message);
            }

            if (onUpdated && (idx % 5 == 0 || res.status == PackageStatus::Claimed)) {
                onUpdated();
            }

            for (int slept = 0; slept < config.claimDelayMs && !stopRequested_; slept += 100) {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
        }

        {
            std::lock_guard<std::mutex> lock(progressMutex_);
            progress_.running = false;
            progress_.currentPackageName.clear();
            progress_.cooldownSecondsRemaining = 0;
        }
        if (onUpdated) onUpdated();
        Logger::instance().info("FreePackages", "Session de recuperation terminee.");
    });
}

void FreePackageClaimer::stopBatchClaim() {
    stopRequested_ = true;
    if (worker_.joinable()) {
        worker_.join();
    }
}

ClaimProgress FreePackageClaimer::getProgress() const {
    std::lock_guard<std::mutex> lock(progressMutex_);
    return progress_;
}

} // namespace steamvault
