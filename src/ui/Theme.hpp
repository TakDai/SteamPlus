#pragma once

#include <imgui.h>

namespace steamvault::ui {

namespace colors {
inline constexpr ImVec4 BgDark       = {0.067f, 0.090f, 0.122f, 1.0f}; // #11171f
inline constexpr ImVec4 BgPanel      = {0.098f, 0.129f, 0.173f, 1.0f}; // #19212c
inline constexpr ImVec4 BgCard       = {0.125f, 0.165f, 0.220f, 1.0f}; // #202a38
inline constexpr ImVec4 SteamBlue    = {0.102f, 0.624f, 1.000f, 1.0f}; // #1a9fff
inline constexpr ImVec4 SteamCyan    = {0.400f, 0.753f, 0.957f, 1.0f}; // #66c0f4
inline constexpr ImVec4 AccentGreen  = {0.180f, 0.800f, 0.443f, 1.0f}; // #2ecc71
inline constexpr ImVec4 AccentAmber  = {0.953f, 0.612f, 0.071f, 1.0f}; // #f39c12
inline constexpr ImVec4 AccentRed    = {0.906f, 0.298f, 0.235f, 1.0f}; // #e74c3c
inline constexpr ImVec4 AccentPurple = {0.608f, 0.349f, 0.714f, 1.0f}; // #9b59b6
inline constexpr ImVec4 TextPrimary  = {0.925f, 0.945f, 0.969f, 1.0f};
inline constexpr ImVec4 TextMuted    = {0.560f, 0.620f, 0.690f, 1.0f};
} // namespace colors

void applySteamVaultTheme();
void drawMetricCard(const char* id, const char* label, const char* value, const char* subtitle, ImVec4 accentColor, float width = 0.0f);
void drawBadge(const char* text, ImVec4 bgColor);

} // namespace steamvault::ui
