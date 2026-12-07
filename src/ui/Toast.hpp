#pragma once

#include <deque>
#include <mutex>
#include <string>

namespace steamvault::ui {

enum class ToastKind {
    Info = 0,
    Success = 1,
    Warning = 2,
    Error = 3
};

class ToastManager {
public:
    static ToastManager& instance();

    void push(ToastKind kind, const std::string& title, const std::string& message, float durationSec = 4.2f);
    void renderOverlay();

private:
    struct ToastItem {
        ToastKind kind;
        std::string title;
        std::string message;
        float elapsed = 0.0f;
        float duration = 4.2f;
    };

    ToastManager() = default;
    std::mutex mutex_;
    std::deque<ToastItem> toasts_;
};

} // namespace steamvault::ui
