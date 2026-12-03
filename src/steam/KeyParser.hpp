#pragma once

#include <string>
#include <vector>

namespace steamvault {

class KeyParser {
public:
    // Extracts unique valid Steam CD keys (XXXXX-XXXXX-XXXXX or 5-segment keys) from arbitrary text
    static std::vector<std::string> extractKeys(const std::string& rawText);
    static bool isValidKeyFormat(const std::string& key);
};

} // namespace steamvault
