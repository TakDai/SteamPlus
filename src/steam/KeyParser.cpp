#include "steam/KeyParser.hpp"

#include <algorithm>
#include <cctype>
#include <regex>
#include <unordered_set>

namespace steamvault {

bool KeyParser::isValidKeyFormat(const std::string& key) {
    static const std::regex kPattern(
        R"(^[A-Za-z0-9]{5}-[A-Za-z0-9]{5}-[A-Za-z0-9]{5}(-[A-Za-z0-9]{5}-[A-Za-z0-9]{5})?$)");
    return std::regex_match(key, kPattern);
}

std::vector<std::string> KeyParser::extractKeys(const std::string& rawText) {
    static const std::regex kExtractPattern(
        R"(\b([A-Za-z0-9]{5}-[A-Za-z0-9]{5}-[A-Za-z0-9]{5}(?:-[A-Za-z0-9]{5}-[A-Za-z0-9]{5})?)\b)");

    std::vector<std::string> result;
    std::unordered_set<std::string> seen;

    auto begin = std::sregex_iterator(rawText.begin(), rawText.end(), kExtractPattern);
    auto end = std::sregex_iterator();

    for (auto it = begin; it != end; ++it) {
        std::string key = (*it)[1].str();
        std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) {
            return static_cast<char>(std::toupper(c));
        });
        if (seen.insert(key).second) {
            result.push_back(std::move(key));
        }
    }
    return result;
}

} // namespace steamvault
