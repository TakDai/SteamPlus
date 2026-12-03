#include "steam/SteamAuth.hpp"
#include "core/Logger.hpp"

#include <chrono>
#include <iomanip>
#include <nlohmann/json.hpp>
#include <openssl/bn.h>
#include <openssl/core_names.h>
#include <openssl/evp.h>
#include <openssl/param_build.h>
#include <openssl/rand.h>
#include <openssl/rsa.h>
#include <qrcodegen.hpp>
#include <sstream>

namespace steamvault {

using json = nlohmann::json;

namespace {

std::string base64Encode(const unsigned char* data, size_t len) {
    if (!data || len == 0) return "";
    std::string out(((len + 2) / 3) * 4, '\0');
    int written = EVP_EncodeBlock(reinterpret_cast<unsigned char*>(out.data()), data, static_cast<int>(len));
    if (written < 0) return "";
    out.resize(static_cast<size_t>(written));
    return out;
}

std::string base64UrlDecode(std::string input) {
    for (char& c : input) {
        if (c == '-') c = '+';
        else if (c == '_') c = '/';
    }
    while (input.size() % 4 != 0) input.push_back('=');

    std::string out((input.size() * 3) / 4 + 4, '\0');
    int len = EVP_DecodeBlock(reinterpret_cast<unsigned char*>(out.data()),
                              reinterpret_cast<const unsigned char*>(input.data()),
                              static_cast<int>(input.size()));
    if (len < 0) return "";
    // Remove padding bytes counted by EVP_DecodeBlock
    size_t pad = 0;
    if (!input.empty() && input.back() == '=') pad++;
    if (input.size() >= 2 && input[input.size() - 2] == '=') pad++;
    if (static_cast<size_t>(len) >= pad) len -= static_cast<int>(pad);
    out.resize(static_cast<size_t>(len));
    return out;
}

} // namespace

SteamAuth::SteamAuth(const HttpClient& http) : http_(http) {}

SteamAuth::~SteamAuth() {
    cancel();
}

void SteamAuth::cancel() {
    cancelRequested_ = true;
    if (worker_.joinable()) {
        worker_.join();
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (info_.state != AuthState::Authenticated) {
        info_ = AuthSessionInfo{};
    }
}

AuthSessionInfo SteamAuth::getStatus() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return info_;
}

std::string SteamAuth::generateRandomSessionId() {
    unsigned char buf[12]{};
    RAND_bytes(buf, sizeof(buf));
    std::ostringstream oss;
    oss << std::hex << std::setfill('0');
    for (unsigned char b : buf) {
        oss << std::setw(2) << static_cast<int>(b);
    }
    return oss.str();
}

std::string SteamAuth::extractSteamIdFromJwt(const std::string& jwt) {
    auto dot1 = jwt.find('.');
    if (dot1 == std::string::npos) return "";
    auto dot2 = jwt.find('.', dot1 + 1);
    if (dot2 == std::string::npos) return "";

    std::string payloadJson = base64UrlDecode(jwt.substr(dot1 + 1, dot2 - dot1 - 1));
    try {
        auto j = json::parse(payloadJson);
        return j.value("sub", "");
    } catch (...) {
        return "";
    }
}

std::string SteamAuth::extractCookieValue(const std::vector<std::string>& setCookies,
                                          const std::string& cookieName) {
    std::string prefix = cookieName + "=";
    for (const auto& header : setCookies) {
        if (header.rfind(prefix, 0) == 0) {
            size_t end = header.find(';');
            std::string val = (end == std::string::npos)
                ? header.substr(prefix.size())
                : header.substr(prefix.size(), end - prefix.size());
            if (!val.empty() && val != "deleted") {
                return val;
            }
        }
    }
    return "";
}

std::string SteamAuth::encryptPasswordRsa(const std::string& password,
                                          const std::string& modHex,
                                          const std::string& expHex) {
    BIGNUM* n = nullptr;
    BIGNUM* e = nullptr;
    if (!BN_hex2bn(&n, modHex.c_str()) || !BN_hex2bn(&e, expHex.c_str())) {
        BN_free(n);
        BN_free(e);
        return "";
    }

    OSSL_PARAM_BLD* bld = OSSL_PARAM_BLD_new();
    OSSL_PARAM_BLD_push_BN(bld, OSSL_PKEY_PARAM_RSA_N, n);
    OSSL_PARAM_BLD_push_BN(bld, OSSL_PKEY_PARAM_RSA_E, e);
    OSSL_PARAM* params = OSSL_PARAM_BLD_to_param(bld);

    EVP_PKEY_CTX* fromCtx = EVP_PKEY_CTX_new_from_name(nullptr, "RSA", nullptr);
    EVP_PKEY* pkey = nullptr;
    if (fromCtx && EVP_PKEY_fromdata_init(fromCtx) > 0) {
        EVP_PKEY_fromdata(fromCtx, &pkey, EVP_PKEY_PUBLIC_KEY, params);
    }

    std::string encoded;
    if (pkey) {
        EVP_PKEY_CTX* encCtx = EVP_PKEY_CTX_new(pkey, nullptr);
        if (encCtx && EVP_PKEY_encrypt_init(encCtx) > 0 &&
            EVP_PKEY_CTX_set_rsa_padding(encCtx, RSA_PKCS1_PADDING) > 0) {
            size_t outLen = 0;
            const auto* inPtr = reinterpret_cast<const unsigned char*>(password.data());
            if (EVP_PKEY_encrypt(encCtx, nullptr, &outLen, inPtr, password.size()) > 0) {
                std::vector<unsigned char> encrypted(outLen);
                if (EVP_PKEY_encrypt(encCtx, encrypted.data(), &outLen, inPtr, password.size()) > 0) {
                    encoded = base64Encode(encrypted.data(), outLen);
                }
            }
        }
        EVP_PKEY_CTX_free(encCtx);
        EVP_PKEY_free(pkey);
    }

    EVP_PKEY_CTX_free(fromCtx);
    OSSL_PARAM_free(params);
    OSSL_PARAM_BLD_free(bld);
    BN_free(n);
    BN_free(e);
    return encoded;
}

void SteamAuth::updateQrMatrix(const std::string& url) {
    try {
        auto qr = qrcodegen::QrCode::encodeText(url.c_str(), qrcodegen::QrCode::Ecc::MEDIUM);
        int sz = qr.getSize();
        std::vector<uint8_t> mods(static_cast<size_t>(sz * sz), 0);
        for (int y = 0; y < sz; ++y) {
            for (int x = 0; x < sz; ++x) {
                mods[static_cast<size_t>(y * sz + x)] = qr.getModule(x, y) ? 1 : 0;
            }
        }
        std::lock_guard<std::mutex> lock(mutex_);
        info_.challengeUrl = url;
        info_.qrSize = sz;
        info_.qrModules = std::move(mods);
    } catch (...) {}
}

bool SteamAuth::finalizeTokensToConfig(const std::string& refreshToken,
                                       const std::string& accessToken,
                                       const std::string& accountName,
                                       AppConfig& config) {
    std::string steamId = extractSteamIdFromJwt(refreshToken);
    if (steamId.empty()) steamId = extractSteamIdFromJwt(accessToken);
    if (steamId.empty()) return false;

    std::string sessionId = generateRandomSessionId();
    std::string loginSecure;

    // Finalize web login to get official steamLoginSecure cookies for Store & Community
    auto finResp = http_.postForm(
        "https://login.steampowered.com/jwt/finalizelogin",
        {
            {"nonce", refreshToken},
            {"sessionid", sessionId},
            {"redir", "https://steamcommunity.com/login/home/?goto="}
        },
        {{"Origin", "https://steamcommunity.com"}, {"Referer", "https://steamcommunity.com/"}},
        "sessionid=" + sessionId,
        20);

    if (finResp.ok()) {
        try {
            auto j = json::parse(finResp.body);
            if (j.contains("steamID") && j["steamID"].is_string()) {
                steamId = j["steamID"].get<std::string>();
            }
            if (j.contains("transfer_info") && j["transfer_info"].is_array()) {
                for (const auto& t : j["transfer_info"]) {
                    std::string tUrl = t.value("url", "");
                    if (tUrl.empty() || !t.contains("params")) continue;
                    std::map<std::string, std::string> fields;
                    fields["steamID"] = steamId;
                    for (auto it = t["params"].begin(); it != t["params"].end(); ++it) {
                        if (it.value().is_string()) fields[it.key()] = it.value().get<std::string>();
                    }
                    auto setResp = http_.postForm(tUrl, fields, {}, "sessionid=" + sessionId, 15);
                    std::string cookieVal = extractCookieValue(setResp.setCookies, "steamLoginSecure");
                    if (!cookieVal.empty()) {
                        loginSecure = cookieVal;
                    }
                }
            }
        } catch (...) {}
    }

    // Fallback: Steam's standard steamLoginSecure cookie format is "<steamId64>%7C%7C<accessToken>"
    if (loginSecure.empty() && !accessToken.empty()) {
        loginSecure = steamId + "%7C%7C" + accessToken;
    }

    config.steamId64 = steamId;
    config.accountName = accountName.empty() ? steamId : accountName;
    config.refreshToken = refreshToken;
    config.accessToken = accessToken;
    config.sessionId = sessionId;
    config.steamLoginSecure = loginSecure;
    config.save("config.json");

    Logger::instance().success("SteamAuth",
        "Connecte a Steam : " + config.accountName + " (SteamID64: " + config.steamId64 + ")");
    return true;
}

void SteamAuth::runPollLoop(const std::string& clientId,
                            const std::string& requestId,
                            int intervalSec,
                            AppConfig& config,
                            std::function<void(bool)> onFinished) {
    intervalSec = std::clamp(intervalSec, 2, 10);

    for (int attempt = 0; attempt < 90 && !cancelRequested_; ++attempt) {
        for (int s = 0; s < intervalSec * 10 && !cancelRequested_; ++s) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        if (cancelRequested_) break;

        json payload = {
            {"client_id", clientId},
            {"request_id", requestId}
        };

        auto resp = http_.postForm(
            "https://api.steampowered.com/IAuthenticationService/PollAuthSessionStatus/v1/",
            {{"input_json", payload.dump()}},
            {}, "", 15);

        if (!resp.ok()) continue;

        try {
            auto j = json::parse(resp.body);
            if (!j.contains("response")) continue;
            const auto& r = j["response"];

            if (r.contains("new_challenge_url") && r["new_challenge_url"].is_string()) {
                std::string newUrl = r["new_challenge_url"].get<std::string>();
                if (!newUrl.empty()) {
                    updateQrMatrix(newUrl);
                }
            }

            if (r.value("had_remote_interaction", false)) {
                std::lock_guard<std::mutex> lock(mutex_);
                info_.hadRemoteInteraction = true;
                info_.statusMessage = "QR scanne ! Confirme la connexion dans l'application mobile Steam...";
            }

            std::string refreshToken = r.value("refresh_token", "");
            std::string accessToken = r.value("access_token", "");
            std::string accName = r.value("account_name", "");

            if (!refreshToken.empty()) {
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    info_.state = AuthState::Finalizing;
                    info_.statusMessage = "Finalisation de la session Steam...";
                }

                bool ok = finalizeTokensToConfig(refreshToken, accessToken, accName, config);
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    if (ok) {
                        info_.state = AuthState::Authenticated;
                        info_.accountName = config.accountName;
                        info_.steamId64 = config.steamId64;
                        info_.statusMessage = "Connecte avec succes !";
                    } else {
                        info_.state = AuthState::Error;
                        info_.statusMessage = "Echec lors de la finalisation de la session Steam.";
                    }
                }
                if (onFinished) onFinished(ok);
                return;
            }
        } catch (...) {}
    }

    if (!cancelRequested_) {
        std::lock_guard<std::mutex> lock(mutex_);
        info_.state = AuthState::Error;
        info_.statusMessage = "Delai d'attente expire. Reessaie de te connecter.";
        if (onFinished) onFinished(false);
    }
}

void SteamAuth::startQrLogin(AppConfig& config, std::function<void(bool)> onFinished) {
    cancel();
    cancelRequested_ = false;

    {
        std::lock_guard<std::mutex> lock(mutex_);
        info_ = AuthSessionInfo{};
        info_.state = AuthState::WaitingForQrScan;
        info_.statusMessage = "Generation du QR Code Steam...";
    }

    worker_ = std::thread([this, &config, onFinished = std::move(onFinished)]() {
        json req = {
            {"device_friendly_name", "SteamPlus Desktop"},
            {"platform_type", 2} // WebBrowser
        };

        auto resp = http_.postForm(
            "https://api.steampowered.com/IAuthenticationService/BeginAuthSessionViaQR/v1/",
            {{"input_json", req.dump()}},
            {}, "", 15);

        if (!resp.ok()) {
            std::lock_guard<std::mutex> lock(mutex_);
            info_.state = AuthState::Error;
            info_.statusMessage = "Impossible de joindre les serveurs Steam (HTTP " + std::to_string(resp.statusCode) + ").";
            if (onFinished) onFinished(false);
            return;
        }

        try {
            auto j = json::parse(resp.body);
            const auto& r = j["response"];
            std::string clientId = r.value("client_id", "");
            std::string requestId = r.value("request_id", "");
            std::string challengeUrl = r.value("challenge_url", "");
            int interval = r.value("interval", 5);

            if (clientId.empty() || requestId.empty() || challengeUrl.empty()) {
                throw std::runtime_error("Reponse Steam incomplete");
            }

            updateQrMatrix(challengeUrl);
            {
                std::lock_guard<std::mutex> lock(mutex_);
                info_.state = AuthState::WaitingForQrScan;
                info_.statusMessage = "Scanne ce QR code avec l'application mobile Steam.";
            }

            runPollLoop(clientId, requestId, interval, config, std::move(onFinished));
        } catch (const std::exception& e) {
            std::lock_guard<std::mutex> lock(mutex_);
            info_.state = AuthState::Error;
            info_.statusMessage = std::string("Erreur QR Steam : ") + e.what();
            if (onFinished) onFinished(false);
        }
    });
}

void SteamAuth::startCredentialsLogin(const std::string& username,
                                      const std::string& password,
                                      AppConfig& config,
                                      std::function<void(bool)> onFinished) {
    cancel();
    cancelRequested_ = false;

    {
        std::lock_guard<std::mutex> lock(mutex_);
        info_ = AuthSessionInfo{};
        info_.state = AuthState::WaitingForDeviceConfirm;
        info_.statusMessage = "Chiffrement RSA et connexion a Steam...";
    }

    worker_ = std::thread([this, username, password, &config, onFinished = std::move(onFinished)]() {
        // 1. Fetch RSA public key
        std::string rsaUrl = "https://api.steampowered.com/IAuthenticationService/GetPasswordRSAPublicKey/v1/?account_name=" +
                             HttpClient::urlEncode(username);
        auto rsaResp = http_.get(rsaUrl, {}, "", 15);
        if (!rsaResp.ok()) {
            std::lock_guard<std::mutex> lock(mutex_);
            info_.state = AuthState::Error;
            info_.statusMessage = "Impossible de recuperer la cle RSA Steam.";
            if (onFinished) onFinished(false);
            return;
        }

        std::string modHex, expHex, timestamp;
        try {
            auto rj = json::parse(rsaResp.body);
            modHex = rj["response"].value("publickey_mod", "");
            expHex = rj["response"].value("publickey_exp", "");
            timestamp = rj["response"].value("timestamp", "");
        } catch (...) {}

        std::string encPassword = encryptPasswordRsa(password, modHex, expHex);
        if (encPassword.empty()) {
            std::lock_guard<std::mutex> lock(mutex_);
            info_.state = AuthState::Error;
            info_.statusMessage = "Echec du chiffrement du mot de passe.";
            if (onFinished) onFinished(false);
            return;
        }

        // 2. Begin auth session via credentials
        json req = {
            {"device_friendly_name", "SteamPlus Desktop"},
            {"account_name", username},
            {"encrypted_password", encPassword},
            {"encryption_timestamp", timestamp},
            {"remember_login", true},
            {"platform_type", 2},
            {"persistence", 1},
            {"website_id", "Community"}
        };

        auto authResp = http_.postForm(
            "https://api.steampowered.com/IAuthenticationService/BeginAuthSessionViaCredentials/v1/",
            {{"input_json", req.dump()}},
            {}, "", 20);

        if (!authResp.ok()) {
            std::lock_guard<std::mutex> lock(mutex_);
            info_.state = AuthState::Error;
            info_.statusMessage = "Identifiant ou mot de passe refuse par Steam.";
            if (onFinished) onFinished(false);
            return;
        }

        try {
            auto aj = json::parse(authResp.body);
            const auto& r = aj["response"];
            std::string clientId = r.value("client_id", "");
            std::string requestId = r.value("request_id", "");
            std::string steamId = r.value("steamid", "");
            int interval = r.value("interval", 5);

            if (clientId.empty() || requestId.empty()) {
                std::lock_guard<std::mutex> lock(mutex_);
                info_.state = AuthState::Error;
                info_.statusMessage = "Identifiant ou mot de passe incorrect.";
                if (onFinished) onFinished(false);
                return;
            }

            bool allowsDeviceConfirm = false;
            int codeType = 0;
            if (r.contains("allowed_confirmations") && r["allowed_confirmations"].is_array()) {
                for (const auto& c : r["allowed_confirmations"]) {
                    int t = c.value("confirmation_type", 0);
                    if (t == 4) allowsDeviceConfirm = true;
                    else if (t == 3 && codeType == 0) codeType = 3; // Mobile Guard code
                    else if (t == 2 && codeType == 0) codeType = 2; // Email Guard code
                }
            }

            {
                std::lock_guard<std::mutex> lock(mutex_);
                activeClientId_ = clientId;
                activeSteamId_ = steamId;
                activeGuardType_ = codeType;
                info_.guardCodeType = codeType;
                if (allowsDeviceConfirm) {
                    info_.state = AuthState::WaitingForDeviceConfirm;
                    info_.statusMessage = "Confirme la connexion sur ton application mobile Steam (ou entre le code Steam Guard).";
                } else if (codeType == 3) {
                    info_.state = AuthState::WaitingForGuardCode;
                    info_.statusMessage = "Entre ton code Steam Guard Mobile (5 caracteres) :";
                } else if (codeType == 2) {
                    info_.state = AuthState::WaitingForGuardCode;
                    info_.statusMessage = "Entre le code Steam Guard recu par e-mail (5 caracteres) :";
                }
            }

            runPollLoop(clientId, requestId, interval, config, std::move(onFinished));
        } catch (const std::exception& e) {
            std::lock_guard<std::mutex> lock(mutex_);
            info_.state = AuthState::Error;
            info_.statusMessage = std::string("Erreur authentification : ") + e.what();
            if (onFinished) onFinished(false);
        }
    });
}

void SteamAuth::submitSteamGuardCode(const std::string& code) {
    std::string clientId, steamId;
    int codeType = 3;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        clientId = activeClientId_;
        steamId = activeSteamId_;
        codeType = activeGuardType_ > 0 ? activeGuardType_ : 3;
    }
    if (clientId.empty() || steamId.empty() || code.empty()) return;

    json payload = {
        {"client_id", clientId},
        {"steamid", steamId},
        {"code", code},
        {"code_type", codeType}
    };

    auto resp = http_.postForm(
        "https://api.steampowered.com/IAuthenticationService/UpdateAuthSessionWithSteamGuardCode/v1/",
        {{"input_json", payload.dump()}},
        {}, "", 15);

    std::lock_guard<std::mutex> lock(mutex_);
    if (resp.ok()) {
        info_.statusMessage = "Code Steam Guard envoye, validation en cours...";
    } else {
        info_.statusMessage = "Code Steam Guard invalide, reessaie.";
    }
}

bool SteamAuth::refreshSession(AppConfig& config) {
    if (config.refreshToken.empty() || config.steamId64.empty()) return false;

    json payload = {
        {"refresh_token", config.refreshToken},
        {"steamid", config.steamId64}
    };
    auto resp = http_.postForm(
        "https://api.steampowered.com/IAuthenticationService/GenerateAccessTokenForApp/v1/",
        {{"input_json", payload.dump()}},
        {}, "", 15);

    if (!resp.ok()) return false;

    try {
        auto j = json::parse(resp.body);
        std::string newAccess = j["response"].value("access_token", "");
        if (newAccess.empty()) return false;
        return finalizeTokensToConfig(config.refreshToken, newAccess, config.accountName, config);
    } catch (...) {
        return false;
    }
}

} // namespace steamvault
