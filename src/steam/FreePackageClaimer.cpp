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
    stopBatchClaim();
}

std::vector<FreePackage> FreePackageClaimer::discoverFromSteamStore(int maxPages) {
    std::vector<FreePackage> discovered;
    std::unordered_set<uint32_t> seenSubs;
    int64_t now = nowUnix();

    static const std::regex kAppIdRe(R"re(/app/(\d+)/)re");
    static const std::regex kSubIdRe(R"re(/sub/(\d+)/)re");
    static const std::regex kDataSubRe(R"re(data-ds-packageid="(\d+)")re");
    static const std::regex kDataAppRe(R"re(data-ds-appid="(\d+)")re");
    static const std::regex kTitleRe(R"re(class="title">([^<]+)<)re");

    for (int page = 0; page < maxPages; ++page) {
        int start = page * 50;
        std::string url = "https://store.steampowered.com/search/results/?query&start=" +
                          std::to_string(start) + "&count=50&maxprice=free&infinite=1&json=1";

        auto resp = http_.get(url, {{"X-Requested-With", "XMLHttpRequest"}}, "", 20);
        if (!resp.ok()) {
            Logger::instance().warning("FreePackages", "Erreur Steam Store page " + std::to_string(page + 1));
            break;
        }

        try {
            auto j = json::parse(resp.body);
            std::string html = j.value("results_html", "");
            if (html.empty()) break;

            // Parse search_result_row blocks
            size_t pos = 0;
            const std::string rowMarker = "search_result_row";
            while ((pos = html.find(rowMarker, pos)) != std::string::npos) {
                size_t nextPos = html.find(rowMarker, pos + rowMarker.size());
                std::string row = (nextPos == std::string::npos)
                    ? html.substr(pos)
                    : html.substr(pos, nextPos - pos);
                pos += rowMarker.size();

                uint32_t appId = 0;
                uint32_t subId = 0;
                std::smatch m;
                if (std::regex_search(row, m, kDataAppRe)) appId = static_cast<uint32_t>(std::stoul(m[1].str()));
                else if (std::regex_search(row, m, kAppIdRe)) appId = static_cast<uint32_t>(std::stoul(m[1].str()));

                if (std::regex_search(row, m, kDataSubRe)) subId = static_cast<uint32_t>(std::stoul(m[1].str()));
                else if (std::regex_search(row, m, kSubIdRe)) subId = static_cast<uint32_t>(std::stoul(m[1].str()));

                if (subId == 0 && appId > 0) subId = appId; // Fallback identifier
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

                discovered.push_back(std::move(pkg));
            }
        } catch (const std::exception& e) {
            Logger::instance().error("FreePackages", std::string("Erreur JSON Steam Store: ") + e.what());
            break;
        }
    }

    if (!discovered.empty()) {
        db_.upsertFreePackages(discovered);
        Logger::instance().success("FreePackages",
            std::to_string(discovered.size()) + " packages gratuits decouverts sur Steam Store.");
    }
    return discovered;
}

std::vector<FreePackage> FreePackageClaimer::importPackageList(const std::string& content) {
    std::vector<FreePackage> imported;
    std::unordered_set<uint32_t> seen;
    int64_t now = nowUnix();

    // Try JSON format first (array of objects or array of ints, compatible with SteamDB export)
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
        // Fallback: extract numbers (e.g. "sub/12345", "12345, Name", or newline-separated SubIDs)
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

        // Optional: fetch live owned apps/subs from Steam dynamicstore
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
            if (static_cast<int>(queue.size()) >= config.claimBatchSize) break;
        }

        {
            std::lock_guard<std::mutex> lock(progressMutex_);
            progress_ = ClaimProgress{};
            progress_.running = true;
            progress_.totalToClaim = static_cast<int>(queue.size());
        }

        Logger::instance().info("FreePackages",
            "Demarrage du claim automatique (" + std::to_string(queue.size()) + " packages en file).");

        for (const auto& pkg : queue) {
            if (stopRequested_) {
                Logger::instance().warning("FreePackages", "Claim interrompu par l'utilisateur.");
                break;
            }

            {
                std::lock_guard<std::mutex> lock(progressMutex_);
                progress_.currentPackageName = pkg.name;
            }

            auto res = steamApi_.claimFreeLicense(config, pkg.subId);
            int64_t ts = (res.status == PackageStatus::Claimed) ? nowUnix() : 0;
            db_.updateFreePackageStatus(pkg.subId, res.status, res.message, ts);

            {
                std::lock_guard<std::mutex> lock(progressMutex_);
                progress_.processed++;
                if (res.status == PackageStatus::Claimed) progress_.succeeded++;
                else if (res.status == PackageStatus::AlreadyOwned) progress_.alreadyOwned++;
                else if (res.status == PackageStatus::RateLimited) {
                    progress_.hitRateLimit = true;
                    progress_.failed++;
                } else {
                    progress_.failed++;
                }
            }

            if (res.status == PackageStatus::Claimed) {
                Logger::instance().success("FreePackages", "Recupere : " + pkg.name + " (sub " + std::to_string(pkg.subId) + ")");
            } else if (res.status == PackageStatus::RateLimited) {
                Logger::instance().warning("FreePackages", "Rate-limit Steam atteint ! Arret du batch pour preserver le compte.");
                break;
            } else {
                Logger::instance().info("FreePackages", pkg.name + " -> " + res.message);
            }

            if (onUpdated) onUpdated();

            // Respect Steam rate limits
            for (int slept = 0; slept < config.claimDelayMs && !stopRequested_; slept += 100) {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
        }

        {
            std::lock_guard<std::mutex> lock(progressMutex_);
            progress_.running = false;
            progress_.currentPackageName.clear();
        }
        if (onUpdated) onUpdated();
        Logger::instance().info("FreePackages", "Batch de recuperation termine.");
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
