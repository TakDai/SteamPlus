#pragma once

#include <deque>
#include <mutex>
#include <string>
#include <vector>

namespace steamvault {

enum class LogLevel {
    Info,
    Success,
    Warning,
    Error
};

struct LogEntry {
    std::string timestamp;
    LogLevel level;
    std::string category;
    std::string message;
};

class Logger {
public:
    static Logger& instance();

    void log(LogLevel level, const std::string& category, const std::string& message);
    void info(const std::string& category, const std::string& message);
    void success(const std::string& category, const std::string& message);
    void warning(const std::string& category, const std::string& message);
    void error(const std::string& category, const std::string& message);

    std::vector<LogEntry> getEntries(size_t maxCount = 500) const;
    void clear();

private:
    Logger() = default;
    mutable std::mutex mutex_;
    std::deque<LogEntry> entries_;
    static constexpr size_t kMaxEntries = 2000;
};

} // namespace steamvault
