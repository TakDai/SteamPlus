#include "ui/Toast.hpp"
#include "ui/Theme.hpp"

#include <algorithm>
#include <imgui.h>
#include <vector>

namespace steamvault::ui {

ToastManager& ToastManager::instance() {
    static ToastManager inst;
    return inst;
}

void ToastManager::push(ToastKind kind, const std::string& title, const std::string& message, float durationSec) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (toasts_.size() >= 5) {
        toasts_.pop_front();
    }
    toasts_.push_back({kind, title, message, 0.0f, durationSec});
}

void ToastManager::renderOverlay() {
    float dt = ImGui::GetIO().DeltaTime;
    std::vector<ToastItem> snapshot;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto it = toasts_.begin(); it != toasts_.end();) {
            it->elapsed += dt;
            if (it->elapsed >= it->duration) {
                it = toasts_.erase(it);
            } else {
                snapshot.push_back(*it);
                ++it;
            }
        }
    }
    if (snapshot.empty()) return;

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float cardW = 355.0f;
    const float cardH = 72.0f;
    const float margin = 18.0f;
    float curY = vp->WorkPos.y + vp->WorkSize.y - 46.0f - cardH;

    ImDrawList* fg = ImGui::GetForegroundDrawList();

    for (auto it = snapshot.rbegin(); it != snapshot.rend(); ++it) {
        float fadeIn = std::clamp(it->elapsed / 0.18f, 0.0f, 1.0f);
        float fadeOut = std::clamp((it->duration - it->elapsed) / 0.35f, 0.0f, 1.0f);
        float alpha = std::min(fadeIn, fadeOut);
        float slideOffset = (1.0f - fadeIn) * 28.0f;

        ImVec2 pMin(vp->WorkPos.x + vp->WorkSize.x - cardW - margin + slideOffset, curY);
        ImVec2 pMax(pMin.x + cardW, pMin.y + cardH);

        ImVec4 accent = colors::SteamBlue;
        if (it->kind == ToastKind::Success) accent = colors::AccentGreen;
        else if (it->kind == ToastKind::Warning) accent = colors::AccentAmber;
        else if (it->kind == ToastKind::Error) accent = colors::AccentRed;

        // Card background
        fg->AddRectFilled(pMin, pMax,
                          ImGui::ColorConvertFloat4ToU32(ImVec4(0.118f, 0.129f, 0.149f, 0.96f * alpha)),
                          12.0f);

        // SEEWORLD 2px solid accent border on toast
        fg->AddRect(pMin, pMax,
                    ImGui::ColorConvertFloat4ToU32(ImVec4(accent.x, accent.y, accent.z, 0.78f * alpha)),
                    12.0f, 0, 2.0f);

        // 8x8 square marker
        fg->AddRectFilled(ImVec2(pMin.x + 14.0f, pMin.y + 15.0f),
                          ImVec2(pMin.x + 22.0f, pMin.y + 23.0f),
                          ImGui::ColorConvertFloat4ToU32(ImVec4(accent.x, accent.y, accent.z, alpha)),
                          1.5f);

        // Title
        ImFont* titleFont = fonts().smallBold ? fonts().smallBold : ImGui::GetFont();
        std::string upTitle = trackedUpper(it->title.c_str());
        fg->AddText(titleFont, titleFont->FontSize,
                    ImVec2(pMin.x + 30.0f, pMin.y + 12.0f),
                    ImGui::ColorConvertFloat4ToU32(ImVec4(colors::TextPrimary.x, colors::TextPrimary.y, colors::TextPrimary.z, alpha)),
                    upTitle.c_str());

        // Message (clipped cleanly)
        std::string msg = it->message;
        if (msg.size() > 54) msg = msg.substr(0, 51) + "...";
        ImFont* bodyFont = fonts().regular ? fonts().regular : ImGui::GetFont();
        fg->AddText(bodyFont, bodyFont->FontSize,
                    ImVec2(pMin.x + 14.0f, pMin.y + 36.0f),
                    ImGui::ColorConvertFloat4ToU32(ImVec4(colors::TextMuted.x, colors::TextMuted.y, colors::TextMuted.z, alpha)),
                    msg.c_str());

        // Bottom progress bar
        float remFrac = std::clamp(1.0f - (it->elapsed / it->duration), 0.0f, 1.0f);
        fg->AddLine(ImVec2(pMin.x + 12.0f, pMax.y - 4.0f),
                    ImVec2(pMin.x + 12.0f + (cardW - 24.0f) * remFrac, pMax.y - 4.0f),
                    ImGui::ColorConvertFloat4ToU32(ImVec4(accent.x, accent.y, accent.z, 0.65f * alpha)),
                    2.0f);

        curY -= (cardH + 10.0f);
    }
}

} // namespace steamvault::ui
