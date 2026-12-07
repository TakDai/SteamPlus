#include "ui/Theme.hpp"
#include "ui/SeeWorldFonts.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <implot.h>
#include <unordered_map>
#include <vector>

namespace steamvault::ui {

namespace {

SeeWorldTypography gFonts{};

struct ActiveCardState {
    ImVec2 rectMin{};
    ImVec2 rectMax{};
    bool interactive = false;
};

std::vector<ActiveCardState> gCardStack;

ImFont* addEmbeddedFont(const unsigned char* data, size_t dataSize, float pixelSize) {
    ImGuiIO& io = ImGui::GetIO();
    ImFontConfig cfg;
    cfg.FontDataOwnedByAtlas = false; // Static constexpr buffer
    cfg.OversampleH = 3;
    cfg.OversampleV = 3;
    cfg.PixelSnapH = true;
    cfg.RasterizerMultiply = 1.12f; // Slightly crisper glyph stems on dark background

    static const ImWchar kUnicodeRanges[] = {
        0x0020, 0x00FF, // Basic Latin + Latin-1 Supplement (all French accents éèêëàâùûîïôçœ...)
        0x0100, 0x024F, // Latin Extended-A & B (Œ, œ, Š, Ž, game titles...)
        0x2000, 0x206F, // General Punctuation (•, —, –, …, ’)
        0x20A0, 0x20CF, // Currency Symbols (€)
        0x2100, 0x214F, // Letterlike Symbols (™)
        0x2190, 0x21FF, // Arrows (← → ↑ ↓ ↗)
        0x25A0, 0x25FF, // Geometric Shapes
        0,
    };

    return io.Fonts->AddFontFromMemoryTTF(
        const_cast<unsigned char*>(data),
        static_cast<int>(dataSize),
        std::round(pixelSize),
        &cfg,
        kUnicodeRanges);
}

void addPerimeterSegment(ImDrawList* dl, const std::vector<ImVec2>& pts, const std::vector<float>& cumDist,
                         float d0, float d1, ImU32 col, float thickness) {
    if (d1 <= d0 || pts.size() < 2) return;
    auto interpAt = [&](float d) -> ImVec2 {
        d = std::clamp(d, 0.0f, cumDist.back());
        auto it = std::lower_bound(cumDist.begin(), cumDist.end(), d);
        if (it == cumDist.begin()) return pts.front();
        if (it == cumDist.end()) return pts.back();
        size_t i = static_cast<size_t>(std::distance(cumDist.begin(), it));
        float segLen = cumDist[i] - cumDist[i - 1];
        float t = (segLen > 0.0001f) ? (d - cumDist[i - 1]) / segLen : 0.0f;
        return ImVec2(pts[i - 1].x + (pts[i].x - pts[i - 1].x) * t,
                      pts[i - 1].y + (pts[i].y - pts[i - 1].y) * t);
    };

    ImVec2 pStart = interpAt(d0);
    ImVec2 pEnd = interpAt(d1);
    dl->PathClear();
    dl->PathLineTo(pStart);
    for (size_t i = 1; i < cumDist.size(); ++i) {
        if (cumDist[i] > d0 && cumDist[i] < d1) {
            dl->PathLineTo(pts[i]);
        }
    }
    dl->PathLineTo(pEnd);
    dl->PathStroke(col, ImDrawFlags_None, thickness);
}

} // namespace

void loadSeeWorldFonts(float dpiScale) {
    dpiScale = std::clamp(dpiScale, 1.0f, 2.5f);
    gFonts.regular   = addEmbeddedFont(fontdata::kGlacialRegularTtf, sizeof(fontdata::kGlacialRegularTtf), 16.5f * dpiScale);
    gFonts.bold      = addEmbeddedFont(fontdata::kGlacialBoldTtf,    sizeof(fontdata::kGlacialBoldTtf),    16.0f * dpiScale);
    gFonts.title     = addEmbeddedFont(fontdata::kGlacialBoldTtf,    sizeof(fontdata::kGlacialBoldTtf),    23.0f * dpiScale);
    gFonts.kpi       = addEmbeddedFont(fontdata::kGlacialBoldTtf,    sizeof(fontdata::kGlacialBoldTtf),    25.0f * dpiScale);
    gFonts.smallBold = addEmbeddedFont(fontdata::kGlacialBoldTtf,    sizeof(fontdata::kGlacialBoldTtf),    13.5f * dpiScale);

    if (gFonts.regular) {
        ImGui::GetIO().FontDefault = gFonts.regular;
    }
}

const SeeWorldTypography& fonts() {
    return gFonts;
}

// Clean UTF-8 uppercase converter (transliterates French accented lowercase into crisp uppercase
// without inserting artificial spaces between letters, ensuring instant readability!)
std::string trackedUpper(const char* text) {
    if (!text) return "";
    std::string out;
    const auto* p = reinterpret_cast<const unsigned char*>(text);
    while (*p) {
        if (*p < 0x80) {
            out.push_back(static_cast<char>(std::toupper(*p)));
            ++p;
        } else if (*p == 0xC3 && p[1] != 0) {
            // UTF-8 Latin-1 Supplement (U+00C0 .. U+00FF)
            unsigned char c2 = p[1];
            // Map French lowercase accents (àâäçéèêëîïôöùûü -> AACEEEEIIOOUUU) cleanly so even fonts missing
            // precomposed uppercase accents never show missing-glyph boxes!
            switch (c2) {
                case 0xA0: case 0xA1: case 0xA2: case 0xA3: case 0xA4: case 0xA5:
                case 0x80: case 0x81: case 0x82: case 0x83: case 0x84: case 0x85:
                    out.push_back('A'); break;
                case 0xA7: case 0x87:
                    out.push_back('C'); break;
                case 0xA8: case 0xA9: case 0xAA: case 0xAB:
                case 0x88: case 0x89: case 0x8A: case 0x8B:
                    out.push_back('E'); break;
                case 0xAC: case 0xAD: case 0xAE: case 0xAF:
                case 0x8C: case 0x8D: case 0x8E: case 0x8F:
                    out.push_back('I'); break;
                case 0xB2: case 0xB3: case 0xB4: case 0xB6:
                case 0x92: case 0x93: case 0x94: case 0x96:
                    out.push_back('O'); break;
                case 0xB9: case 0xBA: case 0xBB: case 0xBC:
                case 0x99: case 0x9A: case 0x9B: case 0x9C:
                    out.push_back('U'); break;
                default:
                    out.push_back(static_cast<char>(*p));
                    out.push_back(static_cast<char>(c2));
                    break;
            }
            p += 2;
        } else if (*p == 0xC5 && (p[1] == 0x93 || p[1] == 0x92)) {
            // œ / Œ -> OE
            out += "OE";
            p += 2;
        } else {
            // Preserve valid multi-byte UTF-8 sequence (•, —, ↗, €...)
            out.push_back(static_cast<char>(*p));
            ++p;
        }
    }
    return out;
}

void applySteamVaultTheme() {
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowPadding     = ImVec2(18.0f, 16.0f);
    style.FramePadding      = ImVec2(14.0f, 7.0f);
    style.CellPadding       = ImVec2(10.0f, 7.0f);
    style.ItemSpacing       = ImVec2(12.0f, 10.0f);
    style.ItemInnerSpacing  = ImVec2(8.0f, 6.0f);
    style.ScrollbarSize     = 10.0f;
    style.GrabMinSize       = 10.0f;

    // SEEWORLD Geometric Radii: 12px cards, 15px interactive pills
    style.WindowRounding    = 0.0f;
    style.ChildRounding     = 12.0f;
    style.FrameRounding     = 15.0f; // Pill buttons & inputs
    style.PopupRounding     = 12.0f;
    style.ScrollbarRounding = 12.0f;
    style.GrabRounding      = 12.0f;
    style.TabRounding       = 15.0f;

    style.WindowBorderSize  = 0.0f;
    style.ChildBorderSize   = 1.0f;
    style.FrameBorderSize   = 1.0f;
    style.PopupBorderSize   = 1.5f;

    ImVec4* c = style.Colors;
    c[ImGuiCol_Text]                 = colors::TextPrimary;
    c[ImGuiCol_TextDisabled]         = colors::TextMuted;
    c[ImGuiCol_WindowBg]             = colors::BgDark;
    c[ImGuiCol_ChildBg]              = colors::BgCard;
    c[ImGuiCol_PopupBg]              = ImVec4(0.118f, 0.129f, 0.149f, 0.98f);
    c[ImGuiCol_Border]               = ImVec4(0.933f, 0.941f, 0.957f, 0.18f);
    c[ImGuiCol_BorderShadow]         = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);

    c[ImGuiCol_FrameBg]              = ImVec4(0.110f, 0.120f, 0.138f, 1.00f);
    c[ImGuiCol_FrameBgHovered]       = colors::BgCardHover;
    c[ImGuiCol_FrameBgActive]        = ImVec4(0.205f, 0.224f, 0.259f, 1.00f);

    c[ImGuiCol_TitleBg]              = colors::BgDark;
    c[ImGuiCol_TitleBgActive]        = colors::BgPanel;
    c[ImGuiCol_MenuBarBg]            = colors::BgPanel;

    c[ImGuiCol_ScrollbarBg]          = colors::BgDark;
    c[ImGuiCol_ScrollbarGrab]        = ImVec4(0.28f, 0.30f, 0.35f, 1.00f);
    c[ImGuiCol_ScrollbarGrabHovered] = ImVec4(0.38f, 0.41f, 0.47f, 1.00f);
    c[ImGuiCol_ScrollbarGrabActive]  = colors::TextPrimary;

    c[ImGuiCol_CheckMark]            = colors::TextPrimary;
    c[ImGuiCol_SliderGrab]           = colors::SteamBlue;
    c[ImGuiCol_SliderGrabActive]     = colors::TextPrimary;

    // Minimalist SEEWORLD pill buttons: subtle pale surface, crisp brighter hover
    c[ImGuiCol_Button]               = ImVec4(0.184f, 0.200f, 0.231f, 1.00f);
    c[ImGuiCol_ButtonHovered]        = ImVec4(0.247f, 0.267f, 0.310f, 1.00f);
    c[ImGuiCol_ButtonActive]         = ImVec4(0.300f, 0.325f, 0.376f, 1.00f);

    c[ImGuiCol_Header]               = ImVec4(0.200f, 0.220f, 0.255f, 0.85f);
    c[ImGuiCol_HeaderHovered]        = ImVec4(0.255f, 0.280f, 0.325f, 0.95f);
    c[ImGuiCol_HeaderActive]         = ImVec4(0.300f, 0.330f, 0.380f, 1.00f);

    c[ImGuiCol_Separator]            = colors::DashBorder;
    c[ImGuiCol_Tab]                  = colors::BgPanel;
    c[ImGuiCol_TabHovered]           = colors::BgCardHover;
    c[ImGuiCol_TabSelected]          = ImVec4(0.227f, 0.247f, 0.286f, 1.00f);

    c[ImGuiCol_TableHeaderBg]        = colors::BgPanel;
    c[ImGuiCol_TableBorderStrong]    = ImVec4(0.933f, 0.941f, 0.957f, 0.20f);
    c[ImGuiCol_TableBorderLight]     = ImVec4(0.933f, 0.941f, 0.957f, 0.08f);
    c[ImGuiCol_TableRowBg]           = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    c[ImGuiCol_TableRowBgAlt]        = ImVec4(1.0f, 1.0f, 1.0f, 0.022f);

    c[ImGuiCol_PlotHistogram]        = colors::SteamBlue;
    c[ImGuiCol_PlotHistogramHovered] = colors::SteamCyan;

    ImPlot::StyleColorsDark();
    ImPlotStyle& pStyle = ImPlot::GetStyle();
    pStyle.Colors[ImPlotCol_PlotBg]    = colors::BgCard;
    pStyle.Colors[ImPlotCol_FrameBg]   = colors::BgPanel;
    pStyle.Colors[ImPlotCol_PlotBorder]= colors::DashBorder;
    pStyle.Colors[ImPlotCol_AxisGrid]  = ImVec4(1.0f, 1.0f, 1.0f, 0.07f);
}

void drawSeeWorldLogo(ImVec2 pos, float size, ImU32 color) {
    if (color == 0) color = ImGui::ColorConvertFloat4ToU32(colors::TextPrimary);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    // Official SEEWORLD SVG:
    // <path d="M 4 50 Q 50 16 96 50 Q 50 84 4 50 Z" stroke-width="5.5" />
    // <circle cx="50" cy="50" r="12" fill="currentColor" />
    auto mapPt = [&](float x, float y) -> ImVec2 {
        return ImVec2(pos.x + (x / 100.0f) * size, pos.y + (y / 100.0f) * size);
    };

    // Convert quadratic Bezier (P0, Q, P2) to cubic Bezier (P0, C1, C2, P2)
    auto quadToCubic1 = [](ImVec2 p0, ImVec2 q) -> ImVec2 {
        return ImVec2(p0.x + (2.0f / 3.0f) * (q.x - p0.x), p0.y + (2.0f / 3.0f) * (q.y - p0.y));
    };

    ImVec2 pLeft  = mapPt(4.0f, 50.0f);
    ImVec2 pRight = mapPt(96.0f, 50.0f);
    ImVec2 qTop   = mapPt(50.0f, 16.0f);
    ImVec2 qBot   = mapPt(50.0f, 84.0f);

    float strokeW = std::max(1.8f, (5.5f / 100.0f) * size);

    dl->PathClear();
    dl->PathLineTo(pLeft);
    dl->PathBezierCubicCurveTo(quadToCubic1(pLeft, qTop), quadToCubic1(pRight, qTop), pRight, 20);
    dl->PathBezierCubicCurveTo(quadToCubic1(pRight, qBot), quadToCubic1(pLeft, qBot), pLeft, 20);
    dl->PathStroke(color, ImDrawFlags_Closed, strokeW);

    // Dense pupil
    ImVec2 center = mapPt(50.0f, 50.0f);
    float radius = std::max(2.2f, (12.0f / 100.0f) * size);
    dl->AddCircleFilled(center, radius, color, 24);
}

void drawDashedLine(ImVec2 p1, ImVec2 p2, ImU32 col, float thickness, float dashLen, float gapLen) {
    if (col == 0) col = ImGui::ColorConvertFloat4ToU32(colors::DashBorder);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    float dx = p2.x - p1.x;
    float dy = p2.y - p1.y;
    float totalLen = std::sqrt(dx * dx + dy * dy);
    if (totalLen < 1.0f) return;

    float ux = dx / totalLen;
    float uy = dy / totalLen;
    float step = dashLen + gapLen;

    for (float d = 0.0f; d < totalLen; d += step) {
        float dEnd = std::min(d + dashLen, totalLen);
        dl->AddLine(ImVec2(p1.x + ux * d, p1.y + uy * d),
                    ImVec2(p1.x + ux * dEnd, p1.y + uy * dEnd),
                    col, thickness);
    }
}

void drawDashedRect(ImVec2 pMin, ImVec2 pMax, ImU32 col, float rounding, float thickness, float dashLen, float gapLen) {
    if (col == 0) col = ImGui::ColorConvertFloat4ToU32(colors::DashBorder);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    float w = pMax.x - pMin.x;
    float h = pMax.y - pMin.y;
    if (w <= 2.0f || h <= 2.0f) return;

    rounding = std::min({rounding, w * 0.5f, h * 0.5f});

    // Sample rounded rectangle perimeter into polyline
    std::vector<ImVec2> pts;
    pts.reserve(44);
    const int arcSegs = 6;
    const float pi = 3.1415926535f;

    auto addArc = [&](ImVec2 c, float r, float a0, float a1) {
        if (r <= 0.5f) {
            pts.push_back(c);
            return;
        }
        for (int i = 0; i <= arcSegs; ++i) {
            float a = a0 + (a1 - a0) * (static_cast<float>(i) / static_cast<float>(arcSegs));
            pts.push_back(ImVec2(c.x + std::cos(a) * r, c.y + std::sin(a) * r));
        }
    };

    addArc(ImVec2(pMax.x - rounding, pMin.y + rounding), rounding, -pi * 0.5f, 0.0f);
    addArc(ImVec2(pMax.x - rounding, pMax.y - rounding), rounding, 0.0f, pi * 0.5f);
    addArc(ImVec2(pMin.x + rounding, pMax.y - rounding), rounding, pi * 0.5f, pi);
    addArc(ImVec2(pMin.x + rounding, pMin.y + rounding), rounding, pi, pi * 1.5f);
    pts.push_back(pts.front());

    std::vector<float> cumDist(pts.size(), 0.0f);
    for (size_t i = 1; i < pts.size(); ++i) {
        float dx = pts[i].x - pts[i - 1].x;
        float dy = pts[i].y - pts[i - 1].y;
        cumDist[i] = cumDist[i - 1] + std::sqrt(dx * dx + dy * dy);
    }

    float totalPerim = cumDist.back();
    float step = dashLen + gapLen;
    for (float d = 0.0f; d < totalPerim; d += step) {
        addPerimeterSegment(dl, pts, cumDist, d, std::min(d + dashLen, totalPerim), col, thickness);
    }
}

void drawDashedSeparator() {
    ImGui::Spacing();
    ImVec2 p = ImGui::GetCursorScreenPos();
    float w = ImGui::GetContentRegionAvail().x;
    drawDashedLine(ImVec2(p.x, p.y + 1.0f), ImVec2(p.x + w, p.y + 1.0f),
                   ImGui::ColorConvertFloat4ToU32(colors::DashBorder), 2.0f, 5.0f, 5.0f);
    ImGui::Dummy(ImVec2(w, 5.0f));
}

bool beginDashedCard(const char* id, ImVec2 size, bool hoverInteractive) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, colors::BgCard);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 12.0f);
    bool visible = ImGui::BeginChild(id, size, ImGuiChildFlags_None);
    ActiveCardState st;
    st.rectMin = ImGui::GetWindowPos();
    st.rectMax = ImVec2(st.rectMin.x + ImGui::GetWindowWidth(), st.rectMin.y + ImGui::GetWindowHeight());
    st.interactive = hoverInteractive;
    gCardStack.push_back(st);
    return visible;
}

void endDashedCard() {
    bool hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows);
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();

    if (!gCardStack.empty()) {
        ActiveCardState st = gCardStack.back();
        gCardStack.pop_back();

        ImDrawList* dl = ImGui::GetWindowDrawList();
        if (st.interactive && hovered) {
            dl->AddRect(st.rectMin, st.rectMax,
                        ImGui::ColorConvertFloat4ToU32(colors::SolidHover), 12.0f, 0, 2.0f);
        } else {
            drawDashedRect(st.rectMin, st.rectMax,
                           ImGui::ColorConvertFloat4ToU32(colors::DashBorder), 12.0f, 2.0f, 5.0f, 5.0f);
        }
    }
}

void drawSectionHeading(const char* title, ImVec4 squareColor) {
    ImVec2 pos = ImGui::GetCursorScreenPos();
    float lineH = ImGui::GetTextLineHeight();
    float sq = 8.0f;
    float yOff = (lineH - sq) * 0.5f;

    // 8x8px geometric square marker (SEEWORLD .prose-card h2::before)
    ImGui::GetWindowDrawList()->AddRectFilled(
        ImVec2(pos.x, pos.y + yOff),
        ImVec2(pos.x + sq, pos.y + yOff + sq),
        ImGui::ColorConvertFloat4ToU32(squareColor),
        1.5f);

    ImGui::Dummy(ImVec2(sq + 6.0f, lineH));
    ImGui::SameLine(0.0f, 4.0f);

    if (gFonts.bold) ImGui::PushFont(gFonts.bold);
    std::string up = trackedUpper(title);
    ImGui::TextColored(colors::TextPrimary, "%s", up.c_str());
    if (gFonts.bold) ImGui::PopFont();
}

bool drawNavPill(const char* label, bool active, ImVec2 size) {
    ImGui::PushID(label);
    if (gFonts.smallBold) ImGui::PushFont(gFonts.smallBold);

    ImGui::PushStyleColor(ImGuiCol_Button,
                          active ? ImVec4(0.200f, 0.220f, 0.255f, 1.0f) : ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, colors::BgCardHover);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.235f, 0.259f, 0.300f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_Text, active ? colors::TextPrimary : colors::TextMuted);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 15.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(0.08f, 0.5f));

    std::string up = trackedUpper(label);
    bool clicked = ImGui::Button(up.c_str(), size);
    bool hovered = ImGui::IsItemHovered();
    ImVec2 rMin = ImGui::GetItemRectMin();
    ImVec2 rMax = ImGui::GetItemRectMax();

    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor(4);
    if (gFonts.smallBold) ImGui::PopFont();

    // Signature SEEWORLD 15px pill border: solid on active/hover, 2px dashed at rest
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (active || hovered) {
        dl->AddRect(rMin, rMax, ImGui::ColorConvertFloat4ToU32(colors::SolidHover), 15.0f, 0, 2.0f);
        if (active) {
            // Circular dot indicator on the right (50% border-radius per SEEWORLD spec)
            dl->AddCircleFilled(ImVec2(rMax.x - 14.0f, (rMin.y + rMax.y) * 0.5f),
                                3.5f, ImGui::ColorConvertFloat4ToU32(colors::TextPrimary));
        }
    } else {
        drawDashedRect(rMin, rMax, ImGui::ColorConvertFloat4ToU32(colors::DashBorder), 15.0f, 1.6f, 4.5f, 4.5f);
    }

    ImGui::PopID();
    return clicked;
}

void drawMetricCard(const char* id, const char* label, const char* value, const char* subtitle, ImVec4 accentColor, float width) {
    static std::unordered_map<ImGuiID, float> sHoverAnim;
    ImGuiID wid = ImGui::GetID(id);
    float& anim = sHoverAnim[wid];

    ImVec2 baseCursor = ImGui::GetCursorPos();
    // Subtle SEEWORLD hover elevation (translateY(-3px))
    ImGui::SetCursorPosY(baseCursor.y - anim * 3.0f);

    ImGui::PushStyleColor(ImGuiCol_ChildBg, anim > 0.1f ? colors::BgCardHover : colors::BgCard);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 12.0f);
    ImGui::BeginChild(id, ImVec2(width, 94.0f), ImGuiChildFlags_None);

    bool hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows);
    float target = hovered ? 1.0f : 0.0f;
    anim += (target - anim) * 0.25f;

    ImVec2 rMin = ImGui::GetWindowPos();
    ImVec2 rMax = ImVec2(rMin.x + ImGui::GetWindowWidth(), rMin.y + ImGui::GetWindowHeight());

    // Header row: 6px square + uppercase tracked label
    ImGui::SetCursorPos(ImVec2(14.0f, 12.0f));
    ImVec2 sqPos = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddRectFilled(
        ImVec2(sqPos.x, sqPos.y + 3.0f),
        ImVec2(sqPos.x + 6.0f, sqPos.y + 9.0f),
        ImGui::ColorConvertFloat4ToU32(accentColor), 1.0f);
    ImGui::Dummy(ImVec2(10.0f, 12.0f));
    ImGui::SameLine(0.0f, 2.0f);

    if (gFonts.smallBold) ImGui::PushFont(gFonts.smallBold);
    std::string up = trackedUpper(label);
    ImGui::TextColored(colors::TextMuted, "%s", up.c_str());
    if (gFonts.smallBold) ImGui::PopFont();

    // Big geometric value
    ImGui::SetCursorPos(ImVec2(14.0f, 34.0f));
    if (gFonts.kpi) ImGui::PushFont(gFonts.kpi);
    ImGui::TextColored(colors::TextPrimary, "%s", value);
    if (gFonts.kpi) ImGui::PopFont();

    // Subtitle
    if (subtitle && subtitle[0] != '\0') {
        ImGui::SetCursorPos(ImVec2(14.0f, 66.0f));
        ImGui::TextColored(accentColor, "%s", subtitle);
    }

    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();

    // Draw signature SEEWORLD border (2px dashed -> solid on hover)
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (hovered) {
        dl->AddRect(rMin, rMax, ImGui::ColorConvertFloat4ToU32(colors::SolidHover), 12.0f, 0, 2.0f);
    } else {
        drawDashedRect(rMin, rMax, ImGui::ColorConvertFloat4ToU32(colors::DashBorder), 12.0f, 2.0f, 5.0f, 5.0f);
    }
}

void drawBadge(const char* text, ImVec4 accentColor) {
    if (gFonts.smallBold) ImGui::PushFont(gFonts.smallBold);
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(accentColor.x, accentColor.y, accentColor.z, 0.16f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(accentColor.x, accentColor.y, accentColor.z, 0.26f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(accentColor.x, accentColor.y, accentColor.z, 0.26f));
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(accentColor.x, accentColor.y, accentColor.z, 0.55f));
    ImGui::PushStyleColor(ImGuiCol_Text, accentColor);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 15.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(9.0f, 2.0f));
    std::string up = trackedUpper(text);
    ImGui::SmallButton(up.c_str());
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor(5);
    if (gFonts.smallBold) ImGui::PopFont();
}

} // namespace steamvault::ui
