#include "core/Logger.hpp"

#include <chrono>
#include <ctime>
#include <iomanip>
#include <iostream>
#include <sstream>

namespace steamvault {

Logger& Logger::instance() {
    static Logger inst;
    return inst;
}

void Logger::log(LogLevel level, const std::string& category, const std::string& message) {
    auto now = std::chrono::system_clock::now();
    std::time_t t = std::chrono::system_clock::to_time_t(now);
    std::tm tmBuf{};
#ifdef _WIN32
    localtime_s(&tmBuf, &t);
#else
    localtime_r(&t, &tmBuf);
#endif
    std::ostringstream oss;
    oss << std::put_time(&tmBuf, "%H:%M:%S");

    LogEntry entry{oss.str(), level, category, message};

    {
        std::lock_guard<std::mutex> lock(mutex_);
        entries_.push_back(entry);
        while (entries_.size() > kMaxEntries) {
            entries_.pop_front();
        }
    }

    const char* lvlStr = "INFO";
    switch (level) {
        case LogLevel::Info:    lvlStr = "INFO"; break;
        case LogLevel::Success: lvlStr = "OK  "; break;
        case LogLevel::Warning: lvlStr = "WARN"; break;
        case LogLevel::Error:   lvlStr = "ERR "; break;
    }
    std::cout << "[" << entry.timestamp << "] [" << lvlStr << "] [" << category << "] " << message << "\n";
}

void Logger::info(const std::string& category, const std::string& message) {
    log(LogLevel::Info, category, message);
}

void Logger::success(const std::string& category, const std::string& message) {
    log(LogLevel::Success, category, message);
}

void Logger::warning(const std::string& category, const std::string& message) {
    log(LogLevel::Warning, category, message);
}

void Logger::error(const std::string& category, const std::string& message) {
    log(LogLevel::Error, category, message);
}

std::vector<LogEntry> Logger::getEntries(size_t maxCount) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<LogEntry> out;
    size_t count = std::min(maxCount, entries_.size());
    out.reserve(count);
    auto it = entries_.end() - static_cast<std::ptrdiff_t>(count);
    for (; it != entries_.end(); ++it) {
        out.push_back(*it);
    }
    return out;
}

void Logger::clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    entries_.clear();
}

} // namespace steamvault
