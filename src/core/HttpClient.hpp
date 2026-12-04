#pragma once

#include <map>
#include <string>
#include <vector>

namespace steamvault {

struct HttpResponse {
    long statusCode = 0;
    std::string body;
    std::string error;
    std::vector<std::string> setCookies;

    bool ok() const { return error.empty() && statusCode >= 200 && statusCode < 300; }
};

class HttpClient {
public:
    HttpClient();
    ~HttpClient();

    static void globalInit();
    static void globalCleanup();

    HttpResponse get(const std::string& url,
                     const std::map<std::string, std::string>& headers = {},
                     const std::string& cookieHeader = "",
                     long timeoutSeconds = 20) const;

    HttpResponse postForm(const std::string& url,
                          const std::map<std::string, std::string>& formFields,
                          const std::map<std::string, std::string>& headers = {},
                          const std::string& cookieHeader = "",
                          long timeoutSeconds = 20) const;

    HttpResponse postJson(const std::string& url,
                          const std::string& jsonBody,
                          long timeoutSeconds = 15) const;

    static std::string urlEncode(const std::string& value);
    static std::string buildSteamCookieHeader(const std::string& sessionId,
                                              const std::string& steamLoginSecure);
};

} // namespace steamvault
