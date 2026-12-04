#include "core/HttpClient.hpp"

#include <curl/curl.h>
#include <sstream>

namespace steamvault {

namespace {

size_t writeCallback(char* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* out = static_cast<std::string*>(userdata);
    size_t total = size * nmemb;
    out->append(ptr, total);
    return total;
}

size_t headerCallback(char* buffer, size_t size, size_t nitems, void* userdata) {
    auto* cookies = static_cast<std::vector<std::string>*>(userdata);
    size_t total = size * nitems;
    std::string line(buffer, total);
    if (line.size() > 11) {
        std::string prefix = line.substr(0, 11);
        for (char& c : prefix) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (prefix == "set-cookie:") {
            std::string val = line.substr(11);
            while (!val.empty() && (val.front() == ' ' || val.front() == '\t')) val.erase(val.begin());
            while (!val.empty() && (val.back() == '\r' || val.back() == '\n')) val.pop_back();
            cookies->push_back(std::move(val));
        }
    }
    return total;
}

} // namespace

HttpClient::HttpClient() = default;
HttpClient::~HttpClient() = default;

void HttpClient::globalInit() {
    curl_global_init(CURL_GLOBAL_DEFAULT);
}

void HttpClient::globalCleanup() {
    curl_global_cleanup();
}

std::string HttpClient::urlEncode(const std::string& value) {
    CURL* curl = curl_easy_init();
    if (!curl) return value;
    char* encoded = curl_easy_escape(curl, value.c_str(), static_cast<int>(value.size()));
    std::string result = encoded ? encoded : value;
    if (encoded) curl_free(encoded);
    curl_easy_cleanup(curl);
    return result;
}

std::string HttpClient::buildSteamCookieHeader(const std::string& sessionId,
                                               const std::string& steamLoginSecure) {
    std::string cookie;
    if (!sessionId.empty()) {
        cookie += "sessionid=" + sessionId;
    }
    if (!steamLoginSecure.empty()) {
        if (!cookie.empty()) cookie += "; ";
        cookie += "steamLoginSecure=" + steamLoginSecure;
    }
    if (!cookie.empty()) {
        cookie += "; birthtime=631152001; lastagecheckage=1-0-1990; wants_mature_content=1";
    }
    return cookie;
}

HttpResponse HttpClient::get(const std::string& url,
                             const std::map<std::string, std::string>& headers,
                             const std::string& cookieHeader,
                             long timeoutSeconds) const {
    HttpResponse resp;
    CURL* curl = curl_easy_init();
    if (!curl) {
        resp.error = "Impossible d'initialiser libcurl";
        return resp;
    }

    struct curl_slist* headerList = nullptr;
    bool hasUserAgent = false;
    for (const auto& [k, v] : headers) {
        if (k == "User-Agent") hasUserAgent = true;
        headerList = curl_slist_append(headerList, (k + ": " + v).c_str());
    }
    if (!hasUserAgent) {
        headerList = curl_slist_append(headerList, "User-Agent: SteamVault/1.0 (+https://github.com/TakDai/SteamPlus)");
    }

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headerList);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &resp.body);
    curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, headerCallback);
    curl_easy_setopt(curl, CURLOPT_HEADERDATA, &resp.setCookies);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, timeoutSeconds);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, ""); // Enable gzip/deflate/br

    if (!cookieHeader.empty()) {
        curl_easy_setopt(curl, CURLOPT_COOKIE, cookieHeader.c_str());
    }

    CURLcode res = curl_easy_perform(curl);
    if (res != CURLE_OK) {
        resp.error = curl_easy_strerror(res);
    } else {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &resp.statusCode);
    }

    if (headerList) curl_slist_free_all(headerList);
    curl_easy_cleanup(curl);
    return resp;
}

HttpResponse HttpClient::postForm(const std::string& url,
                                  const std::map<std::string, std::string>& formFields,
                                  const std::map<std::string, std::string>& headers,
                                  const std::string& cookieHeader,
                                  long timeoutSeconds) const {
    HttpResponse resp;
    CURL* curl = curl_easy_init();
    if (!curl) {
        resp.error = "Impossible d'initialiser libcurl";
        return resp;
    }

    std::ostringstream payload;
    bool first = true;
    for (const auto& [k, v] : formFields) {
        if (!first) payload << "&";
        first = false;
        payload << urlEncode(k) << "=" << urlEncode(v);
    }
    std::string postData = payload.str();

    struct curl_slist* headerList = nullptr;
    bool hasUserAgent = false;
    bool hasContentType = false;
    for (const auto& [k, v] : headers) {
        if (k == "User-Agent") hasUserAgent = true;
        if (k == "Content-Type") hasContentType = true;
        headerList = curl_slist_append(headerList, (k + ": " + v).c_str());
    }
    if (!hasUserAgent) {
        headerList = curl_slist_append(headerList, "User-Agent: Mozilla/5.0 (Windows NT 10.0; Win64; x64) SteamVault/1.0");
    }
    if (!hasContentType) {
        headerList = curl_slist_append(headerList, "Content-Type: application/x-www-form-urlencoded; charset=UTF-8");
    }

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_POST, 1L);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, postData.c_str());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(postData.size()));
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headerList);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &resp.body);
    curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, headerCallback);
    curl_easy_setopt(curl, CURLOPT_HEADERDATA, &resp.setCookies);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, timeoutSeconds);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");

    if (!cookieHeader.empty()) {
        curl_easy_setopt(curl, CURLOPT_COOKIE, cookieHeader.c_str());
    }

    CURLcode res = curl_easy_perform(curl);
    if (res != CURLE_OK) {
        resp.error = curl_easy_strerror(res);
    } else {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &resp.statusCode);
    }

    if (headerList) curl_slist_free_all(headerList);
    curl_easy_cleanup(curl);
    return resp;
}

HttpResponse HttpClient::postJson(const std::string& url,
                                  const std::string& jsonBody,
                                  long timeoutSeconds) const {
    HttpResponse resp;
    CURL* curl = curl_easy_init();
    if (!curl) {
        resp.error = "Impossible d'initialiser libcurl";
        return resp;
    }

    struct curl_slist* headerList = nullptr;
    headerList = curl_slist_append(headerList, "Content-Type: application/json; charset=UTF-8");
    headerList = curl_slist_append(headerList, "User-Agent: SteamPlus/0.5 (+https://github.com/TakDai/SteamPlus)");

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_POST, 1L);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, jsonBody.c_str());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(jsonBody.size()));
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headerList);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &resp.body);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, timeoutSeconds);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L);

    CURLcode res = curl_easy_perform(curl);
    if (res != CURLE_OK) {
        resp.error = curl_easy_strerror(res);
    } else {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &resp.statusCode);
    }

    curl_slist_free_all(headerList);
    curl_easy_cleanup(curl);
    return resp;
}

} // namespace steamvault
