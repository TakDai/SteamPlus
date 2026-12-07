#pragma once

#include "core/Config.hpp"
#include "core/Database.hpp"
#include "core/Types.hpp"
#include "steam/SteamApi.hpp"

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace steamvault {

struct KeyRedeemProgress {
    bool running = false;
    int totalKeys = 0;
    int processed = 0;
    int succeeded = 0;
    int alreadyOwned = 0;
    int duplicateOrInvalid = 0;
    int cooldownSecondsRemaining = 0;
    std::string currentKey;
    std::string statusNote;
};

// Dedicated Queue-Based Steam CD Key Redeemer with Automatic Cooldown & Retry!
// When Steam returns code 53 / HTTP 429 (~10 bad keys or ~50 activations/hour),
// KeyRedeemer automatically pauses with a live countdown and RETRIES the exact same key
// instead of failing or skipping it.
class KeyRedeemer {
public:
    KeyRedeemer(const SteamApi& steamApi, Database& db);
    ~KeyRedeemer();

    // Enqueue raw text containing 1 or 1000+ Steam keys and start/continue processing
    int startRedeemText(const std::string& rawText,
                        const std::string& sourceLabel,
                        const AppConfig& config,
                        std::function<void()> onUpdated = nullptr);

    void stop();
    KeyRedeemProgress getProgress() const;

    // Mask middle segment for safe display if desired
    static std::string maskKey(const std::string& key);

private:
    const SteamApi& steamApi_;
    Database& db_;

    std::atomic<bool> stopRequested_{false};
    std::thread worker_;
    mutable std::mutex mutex_;
    KeyRedeemProgress progress_;
};

} // namespace steamvault
