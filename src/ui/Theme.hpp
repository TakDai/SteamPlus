#pragma once

#include <imgui.h>
#include <string>

namespace steamvault::ui {

// ============================================================================
// SEEWORLD DESIGN SYSTEM — PALE DARK ("Ardoise Pale" / Soft Charcoal)
// Official Glacial Indifference typography + 2px dashed borders + 12px/15px radii
// ============================================================================
namespace colors {
// Surfaces (Pale Dark — soft low-glare slate charcoal, never pitch black)
inline constexpr ImVec4 BgDark       = {0.090f, 0.098f, 0.112f, 1.0f}; // #17191C — Toile Ardoise Pale
inline constexpr ImVec4 BgPanel      = {0.118f, 0.129f, 0.149f, 1.0f}; // #1E2126 — Surface Panneau
inline constexpr ImVec4 BgCard       = {0.145f, 0.157f, 0.180f, 1.0f}; // #25282E — Carte Projet (repos)
inline constexpr ImVec4 BgCardHover  = {0.176f, 0.192f, 0.220f, 1.0f}; // #2D3138 — Survol Doux

// Encre & Pointilles signatures SEEWORLD (inverses sur fond sombre pale)
inline constexpr ImVec4 TextPrimary  = {0.933f, 0.941f, 0.957f, 1.0f}; // #EEF0F4 — Blanc Craie Doux
inline constexpr ImVec4 TextMuted    = {0.596f, 0.627f, 0.675f, 1.0f}; // #98A0AC — Gris Brume
inline constexpr ImVec4 DashBorder   = {0.933f, 0.941f, 0.957f, 0.30f}; // rgba(238,240,244,0.30) — Pointille 2px
inline constexpr ImVec4 SolidHover   = {0.933f, 0.941f, 0.957f, 0.92f}; // Trait plein au survol / actif

// Accents pastel desatures (sobres & harmonieux avec le sombre pale)
inline constexpr ImVec4 SteamBlue    = {0.545f, 0.722f, 0.898f, 1.0f}; // #8BB8E5 — Bleu Glacial Pale
inline constexpr ImVec4 SteamCyan    = {0.635f, 0.808f, 0.878f, 1.0f}; // #A2CEE0 — Brume Arctique
inline constexpr ImVec4 AccentGreen  = {0.510f, 0.788f, 0.620f, 1.0f}; // #82C99E — Sauge Pale
inline constexpr ImVec4 AccentAmber  = {0.910f, 0.745f, 0.478f, 1.0f}; // #E8BE7A — Ambre Sable
inline constexpr ImVec4 AccentRed    = {0.898f, 0.525f, 0.525f, 1.0f}; // #E58686 — Corail Doux
inline constexpr ImVec4 AccentPurple = {0.722f, 0.624f, 0.878f, 1.0f}; // #B89FE0 — Lavande Pale
} // namespace colors

struct SeeWorldTypography {
    ImFont* regular = nullptr;   // Glacial Indifference 400 (15px)
    ImFont* bold = nullptr;      // Glacial Indifference 700 (14px)
    ImFont* title = nullptr;     // Glacial Indifference 700 (22px)
    ImFont* kpi = nullptr;       // Glacial Indifference 700 (24px)
    ImFont* smallBold = nullptr; // Glacial Indifference 700 (12px)
};

// Load embedded Glacial Indifference fonts into ImGui atlas (call before backend Init)
void loadSeeWorldFonts();
const SeeWorldTypography& fonts();

// Apply SEEWORLD Pale Dark style to ImGui & ImPlot
void applySteamVaultTheme();

// Format uppercase spaced label ("BIBLIOTHEQUE" -> "B I B L I O T H E Q U E" subtle tracking)
std::string trackedUpper(const char* text);

// Signature SEEWORLD vector primitives
void drawSeeWorldLogo(ImVec2 pos, float size, ImU32 color = 0);
void drawDashedLine(ImVec2 p1, ImVec2 p2, ImU32 col = 0, float thickness = 2.0f, float dashLen = 5.0f, float gapLen = 5.0f);
void drawDashedRect(ImVec2 pMin, ImVec2 pMax, ImU32 col = 0, float rounding = 12.0f, float thickness = 2.0f, float dashLen = 5.0f, float gapLen = 5.0f);
void drawDashedSeparator();

// Begin/End a SEEWORLD dashed card container (12px radius, 2px dashed border -> solid on hover)
bool beginDashedCard(const char* id, ImVec2 size, bool hoverInteractive = false);
void endDashedCard();

// Section heading with 8x8 geometric square prefix (per SEEWORLD .prose-card h2::before)
void drawSectionHeading(const char* title, ImVec4 squareColor = colors::TextPrimary);

// Interactive SEEWORLD navigation pill (15px radius, 2px dashed -> solid when active/hovered)
bool drawNavPill(const char* label, bool active, ImVec2 size = ImVec2(-1.0f, 36.0f));

// SEEWORLD KPI Metric Card (12px radius, 2px dashed border -> solid + -2px lift on hover)
void drawMetricCard(const char* id, const char* label, const char* value, const char* subtitle, ImVec4 accentColor, float width = 0.0f);

// SEEWORLD Pill Badge (15px radius)
void drawBadge(const char* text, ImVec4 accentColor);

} // namespace steamvault::ui
