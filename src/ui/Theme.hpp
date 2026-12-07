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

// Encre & Pointilles signatures SEEWORLD (contraste renforce pour une lisibilite optimale!)
inline constexpr ImVec4 TextPrimary  = {0.965f, 0.973f, 0.988f, 1.0f}; // #F6F8FC — Blanc Craie Pur
inline constexpr ImVec4 TextMuted    = {0.737f, 0.773f, 0.824f, 1.0f}; // #BCC5D2 — Gris Clair Haute Lisibilite
inline constexpr ImVec4 DashBorder   = {0.933f, 0.941f, 0.957f, 0.34f}; // rgba(238,240,244,0.34) — Pointille 2px
inline constexpr ImVec4 SolidHover   = {0.965f, 0.973f, 0.988f, 0.96f}; // Trait plein au survol / actif

// Accents pastel lumineux (lisibles du premier coup d'oeil sur Sombre Pale)
inline constexpr ImVec4 SteamBlue    = {0.580f, 0.765f, 0.945f, 1.0f}; // #94C3F1 — Bleu Glacial Clair
inline constexpr ImVec4 SteamCyan    = {0.675f, 0.855f, 0.925f, 1.0f}; // #ACDAEC — Brume Arctique
inline constexpr ImVec4 AccentGreen  = {0.545f, 0.847f, 0.663f, 1.0f}; // #8BD8A9 — Sauge Lumineuse
inline constexpr ImVec4 AccentAmber  = {0.945f, 0.784f, 0.510f, 1.0f}; // #F1C882 — Ambre Clair
inline constexpr ImVec4 AccentRed    = {0.937f, 0.576f, 0.576f, 1.0f}; // #EF9393 — Corail Clair
inline constexpr ImVec4 AccentPurple = {0.769f, 0.675f, 0.925f, 1.0f}; // #C4ACEC — Lavande Claire
} // namespace colors

struct SeeWorldTypography {
    ImFont* regular = nullptr;   // Glacial Indifference 400 (16.5px * dpi)
    ImFont* bold = nullptr;      // Glacial Indifference 700 (16px * dpi)
    ImFont* title = nullptr;     // Glacial Indifference 700 (23px * dpi)
    ImFont* kpi = nullptr;       // Glacial Indifference 700 (25px * dpi)
    ImFont* smallBold = nullptr; // Glacial Indifference 700 (13.5px * dpi)
};

// Load embedded Glacial Indifference fonts into ImGui atlas (HiDPI aware!)
void loadSeeWorldFonts(float dpiScale = 1.0f);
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
