#pragma once

#include "core/Config.hpp"
#include "core/HttpClient.hpp"

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace steamvault {

enum class AuthState {
    Idle = 0,
    WaitingForQrScan = 1,
    WaitingForDeviceConfirm = 2,
    WaitingForGuardCode = 3,    // 2FA TOTP or Email code required
    Finalizing = 4,
    Authenticated = 5,
    Error = 6
};

struct AuthSessionInfo {
    AuthState state = AuthState::Idle;
    std::string statusMessage;
    std::string challengeUrl;
    std::string accountName;
    std::string steamId64;
    int guardCodeType = 0;      // 2 = Email, 3 = Mobile TOTP
    bool hadRemoteInteraction = false;

    // QR matrix (size x size, true = dark module)
    int qrSize = 0;
    std::vector<uint8_t> qrModules;
};

class SteamAuth {
public:
    explicit SteamAuth(const HttpClient& http);
    ~SteamAuth();

    // Start QR Code login flow (Steam Mobile App scan)
    void startQrLogin(AppConfig& config, std::function<void(bool success)> onFinished = nullptr);

    // Start Username + Password login flow
    void startCredentialsLogin(const std::string& username,
                               const std::string& password,
                               AppConfig& config,
                               std::function<void(bool success)> onFinished = nullptr);

    // Submit 5-char Steam Guard code (Email or Mobile TOTP)
    void submitSteamGuardCode(const std::string& code);

    // Refresh access_token & store cookies silently using saved refreshToken
    bool refreshSession(AppConfig& config);

    void cancel();
    AuthSessionInfo getStatus() const;

    // Pure helpers exposed for unit testing
    static std::string extractSteamIdFromJwt(const std::string& jwt);
    static std::string encryptPasswordRsa(const std::string& password,
                                          const std::string& modHex,
                                          const std::string& expHex);
    static std::string extractCookieValue(const std::vector<std::string>& setCookies,
                                          const std::string& cookieName);
    static std::string generateRandomSessionId();

private:
    void runPollLoop(const std::string& clientId,
                     const std::string& requestId,
                     int intervalSec,
                     AppConfig& config,
                     std::function<void(bool)> onFinished);

    bool finalizeTokensToConfig(const std::string& refreshToken,
                                const std::string& accessToken,
                                const std::string& accountName,
                                AppConfig& config);

    void updateQrMatrix(const std::string& url);

    const HttpClient& http_;

    std::atomic<bool> cancelRequested_{false};
    std::thread worker_;
    mutable std::mutex mutex_;
    AuthSessionInfo info_;

    // Active credentials auth identifiers for submitting 2FA code
    std::string activeClientId_;
    std::string activeSteamId_;
    int activeGuardType_ = 0;
};

} // namespace steamvault
