#include "steam/KeyRedeemer.hpp"
#include "core/Logger.hpp"
#include "steam/KeyParser.hpp"

#include <algorithm>
#include <chrono>

namespace steamvault {

namespace {

int64_t nowUnix() {
    return std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

} // namespace

KeyRedeemer::KeyRedeemer(const SteamApi& steamApi, Database& db)
    : steamApi_(steamApi), db_(db) {}

KeyRedeemer::~KeyRedeemer() {
    stop();
}

std::string KeyRedeemer::maskKey(const std::string& key) {
    if (key.size() < 17) return key;
    std::string out = key;
    for (size_t i = 6; i < 11 && i < out.size(); ++i) {
        if (out[i] != '-') out[i] = '*';
    }
    return out;
}

void KeyRedeemer::stop() {
    stopRequested_ = true;
    if (worker_.joinable()) {
        worker_.join();
    }
    std::lock_guard<std::mutex> lock(mutex_);
    progress_.running = false;
    progress_.cooldownSecondsRemaining = 0;
}

KeyRedeemProgress KeyRedeemer::getProgress() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return progress_;
}

int KeyRedeemer::startRedeemText(const std::string& rawText,
                                 const std::string& sourceLabel,
                                 const AppConfig& config,
                                 std::function<void()> onUpdated) {
    auto keys = KeyParser::extractKeys(rawText);
    if (keys.empty()) {
        Logger::instance().warning("Keys", "Aucune cle Steam valide detectee (format XXXXX-XXXXX-XXXXX).");
        return 0;
    }

    stop();
    stopRequested_ = false;
    int count = static_cast<int>(keys.size());

    {
        std::lock_guard<std::mutex> lock(mutex_);
        progress_ = KeyRedeemProgress{};
        progress_.running = true;
        progress_.totalKeys = count;
        progress_.statusNote = "Initialisation de la file d'activation...";
    }

    // Record all keys immediately as Pending in SQLite history so none are ever lost!
    for (const auto& k : keys) {
        SteamKeyEntry pending;
        pending.key = k;
        pending.source = sourceLabel;
        pending.status = KeyRedeemStatus::Pending;
        pending.responseMessage = "En file d'attente...";
        pending.timestamp = nowUnix();
        db_.upsertKeyEntry(pending);
    }
    if (onUpdated) onUpdated();

    worker_ = std::thread([this, cfg = config, keys = std::move(keys), sourceLabel, onUpdated = std::move(onUpdated)]() {
        Logger::instance().info("Keys",
            "Demarrage de l'activateur intelligent pour " + std::to_string(keys.size()) +
            " cle(s) Steam (delai " + std::to_string(cfg.keyRedeemDelayMs) + " ms).");

        for (size_t idx = 0; idx < keys.size() && !stopRequested_; ++idx) {
            const std::string& key = keys[idx];

            {
                std::lock_guard<std::mutex> lock(mutex_);
                progress_.currentKey = key;
                progress_.cooldownSecondsRemaining = 0;
                progress_.statusNote = "Activation de " + key + "...";
            }

            auto res = steamApi_.redeemSteamKey(cfg, key);

            // SMART RATE-LIMIT WAIT & RETRY ON THE SAME KEY!
            if (res.status == KeyRedeemStatus::RateLimited && cfg.keyAutoRetryOnRateLimit) {
                int waitSec = std::max(60, cfg.keyCooldownMinutes * 60);

                SteamKeyEntry waitingEntry;
                waitingEntry.key = key;
                waitingEntry.source = sourceLabel;
                waitingEntry.status = KeyRedeemStatus::RateLimited;
                waitingEntry.responseMessage = "Cooldown Steam actif — Nouvel essai automatique prevu...";
                waitingEntry.timestamp = nowUnix();
                db_.upsertKeyEntry(waitingEntry);
                if (onUpdated) onUpdated();

                Logger::instance().warning("Keys",
                    "Cooldown Steam atteint sur " + key + " ! Pause automatique de " +
                    std::to_string(cfg.keyCooldownMinutes) + " min avant de reessayer cette meme cle...");

                for (int s = waitSec; s > 0 && !stopRequested_; --s) {
                    {
                        std::lock_guard<std::mutex> lock(mutex_);
                        progress_.cooldownSecondsRemaining = s;
                        progress_.statusNote = "Cooldown Steam — Reessai auto de " + key;
                    }
                    std::this_thread::sleep_for(std::chrono::seconds(1));
                }

                if (!stopRequested_) {
                    // Decrement idx so the loop immediately retries this exact key!
                    if (idx == 0) {
                        // Retry idx 0 directly
                        res = steamApi_.redeemSteamKey(cfg, key);
                    } else {
                        --idx;
                        continue;
                    }
                } else {
                    break;
                }
            }

            SteamKeyEntry entry;
            entry.key = key;
            entry.label = res.productName;
            entry.source = sourceLabel;
            entry.status = res.status;
            entry.responseMessage = res.message;
            entry.timestamp = nowUnix();
            db_.upsertKeyEntry(entry);

            {
                std::lock_guard<std::mutex> lock(mutex_);
                progress_.processed++;
                progress_.cooldownSecondsRemaining = 0;
                if (res.status == KeyRedeemStatus::Success) progress_.succeeded++;
                else if (res.status == KeyRedeemStatus::AlreadyOwned) progress_.alreadyOwned++;
                else progress_.duplicateOrInvalid++;
                progress_.statusNote = key + " -> " + res.message;
            }

            if (res.status == KeyRedeemStatus::Success) {
                Logger::instance().success("Keys", key + " -> " + res.message);
            } else if (res.status == KeyRedeemStatus::RateLimited) {
                Logger::instance().warning("Keys", "Cooldown Steam atteint (reessai auto desactive). Arret.");
                if (onUpdated) onUpdated();
                break;
            } else {
                Logger::instance().info("Keys", key + " -> " + res.message);
            }

            if (onUpdated) onUpdated();

            // Safe delay between consecutive keys to minimize hitting Steam's anti-spam limiter
            if (idx + 1 < keys.size() && !stopRequested_) {
                int delayMs = std::max(500, cfg.keyRedeemDelayMs);
                for (int slept = 0; slept < delayMs && !stopRequested_; slept += 100) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
                }
            }
        }

        {
            std::lock_guard<std::mutex> lock(mutex_);
            progress_.running = false;
            progress_.cooldownSecondsRemaining = 0;
            progress_.currentKey.clear();
            progress_.statusNote = "File d'activation terminee.";
        }
        if (onUpdated) onUpdated();
        Logger::instance().info("Keys", "Session d'activation de cles terminee.");
    });

    return count;
}

} // namespace steamvault
