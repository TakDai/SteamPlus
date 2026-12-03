#include "ui/Theme.hpp"

#include <implot.h>

namespace steamvault::ui {

void applySteamVaultTheme() {
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowPadding = ImVec2(14.0f, 14.0f);
    style.FramePadding = ImVec2(10.0f, 6.0f);
    style.CellPadding = ImVec2(8.0f, 6.0f);
    style.ItemSpacing = ImVec2(10.0f, 8.0f);
    style.ItemInnerSpacing = ImVec2(6.0f, 6.0f);
    style.ScrollbarSize = 12.0f;
    style.GrabMinSize = 10.0f;

    style.WindowRounding = 0.0f;
    style.ChildRounding = 8.0f;
    style.FrameRounding = 6.0f;
    style.PopupRounding = 6.0f;
    style.ScrollbarRounding = 6.0f;
    style.GrabRounding = 6.0f;
    style.TabRounding = 6.0f;

    style.WindowBorderSize = 0.0f;
    style.ChildBorderSize = 1.0f;
    style.FrameBorderSize = 0.0f;

    ImVec4* c = style.Colors;
    c[ImGuiCol_Text]                 = colors::TextPrimary;
    c[ImGuiCol_TextDisabled]         = colors::TextMuted;
    c[ImGuiCol_WindowBg]             = colors::BgDark;
    c[ImGuiCol_ChildBg]              = colors::BgPanel;
    c[ImGuiCol_PopupBg]              = colors::BgCard;
    c[ImGuiCol_Border]               = ImVec4(0.20f, 0.27f, 0.35f, 0.55f);
    c[ImGuiCol_FrameBg]              = ImVec4(0.14f, 0.19f, 0.25f, 1.00f);
    c[ImGuiCol_FrameBgHovered]       = ImVec4(0.19f, 0.26f, 0.35f, 1.00f);
    c[ImGuiCol_FrameBgActive]        = ImVec4(0.22f, 0.31f, 0.42f, 1.00f);
    c[ImGuiCol_TitleBg]              = colors::BgDark;
    c[ImGuiCol_TitleBgActive]        = colors::BgPanel;
    c[ImGuiCol_MenuBarBg]            = colors::BgPanel;
    c[ImGuiCol_ScrollbarBg]          = colors::BgDark;
    c[ImGuiCol_ScrollbarGrab]        = ImVec4(0.22f, 0.29f, 0.38f, 1.00f);
    c[ImGuiCol_ScrollbarGrabHovered] = ImVec4(0.28f, 0.38f, 0.50f, 1.00f);
    c[ImGuiCol_ScrollbarGrabActive]  = colors::SteamBlue;
    c[ImGuiCol_CheckMark]            = colors::SteamBlue;
    c[ImGuiCol_SliderGrab]           = colors::SteamBlue;
    c[ImGuiCol_SliderGrabActive]     = colors::SteamCyan;
    c[ImGuiCol_Button]               = ImVec4(0.10f, 0.45f, 0.78f, 0.85f);
    c[ImGuiCol_ButtonHovered]        = colors::SteamBlue;
    c[ImGuiCol_ButtonActive]         = ImVec4(0.08f, 0.50f, 0.85f, 1.00f);
    c[ImGuiCol_Header]               = ImVec4(0.14f, 0.33f, 0.55f, 0.65f);
    c[ImGuiCol_HeaderHovered]        = ImVec4(0.16f, 0.42f, 0.70f, 0.80f);
    c[ImGuiCol_HeaderActive]         = colors::SteamBlue;
    c[ImGuiCol_Separator]            = ImVec4(0.20f, 0.27f, 0.35f, 0.65f);
    c[ImGuiCol_Tab]                  = ImVec4(0.12f, 0.17f, 0.23f, 1.00f);
    c[ImGuiCol_TabHovered]           = ImVec4(0.16f, 0.40f, 0.66f, 0.90f);
    c[ImGuiCol_TabSelected]          = ImVec4(0.10f, 0.48f, 0.82f, 1.00f);
    c[ImGuiCol_TableHeaderBg]        = ImVec4(0.13f, 0.18f, 0.25f, 1.00f);
    c[ImGuiCol_TableBorderStrong]    = ImVec4(0.20f, 0.27f, 0.36f, 0.80f);
    c[ImGuiCol_TableBorderLight]     = ImVec4(0.18f, 0.24f, 0.32f, 0.45f);
    c[ImGuiCol_TableRowBg]           = ImVec4(0.00f, 0.00f, 0.00f, 0.00f);
    c[ImGuiCol_TableRowBgAlt]        = ImVec4(1.00f, 1.00f, 1.00f, 0.025f);
    c[ImGuiCol_PlotHistogram]        = colors::SteamBlue;
    c[ImGuiCol_PlotHistogramHovered] = colors::SteamCyan;

    ImPlot::StyleColorsDark();
    ImPlotStyle& pStyle = ImPlot::GetStyle();
    pStyle.Colors[ImPlotCol_PlotBg] = colors::BgCard;
    pStyle.Colors[ImPlotCol_FrameBg] = colors::BgPanel;
}

void drawMetricCard(const char* id, const char* label, const char* value, const char* subtitle, ImVec4 accentColor, float width) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, colors::BgCard);
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(accentColor.x, accentColor.y, accentColor.z, 0.45f));
    ImGui::BeginChild(id, ImVec2(width, 86.0f), ImGuiChildFlags_Borders);

    ImGui::TextColored(colors::TextMuted, "%s", label);
    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_Text, accentColor);
    ImGui::SetWindowFontScale(1.45f);
    ImGui::TextUnformatted(value);
    ImGui::SetWindowFontScale(1.0f);
    ImGui::PopStyleColor();

    if (subtitle && subtitle[0] != '\0') {
        ImGui::TextColored(colors::TextMuted, "%s", subtitle);
    }

    ImGui::EndChild();
    ImGui::PopStyleColor(2);
}

void drawBadge(const char* text, ImVec4 bgColor) {
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(bgColor.x, bgColor.y, bgColor.z, 0.25f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(bgColor.x, bgColor.y, bgColor.z, 0.35f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(bgColor.x, bgColor.y, bgColor.z, 0.35f));
    ImGui::PushStyleColor(ImGuiCol_Text, bgColor);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(7.0f, 2.0f));
    ImGui::SmallButton(text);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(4);
}

} // namespace steamvault::ui
