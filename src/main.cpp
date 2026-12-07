#include "core/HttpClient.hpp"
#include "ui/AppUI.hpp"
#include "ui/Theme.hpp"
#include "ui/WindowIcon.hpp"

#include <GLFW/glfw3.h>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#include <implot.h>
#include <iostream>

#ifdef _WIN32
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#include <dwmapi.h>
#pragma comment(lib, "dwmapi.lib")

namespace {

// Style native Windows 10/11 frame to seamlessly match SEEWORLD Pale Dark (#17191C / #1E2126)
void applyWindowsNativeFrameStyling(GLFWwindow* window) {
    HWND hwnd = glfwGetWin32Window(window);
    if (!hwnd) return;

    // 1. Immersive Dark Mode titlebar (Windows 10 20H1+ & Windows 11)
    BOOL useDark = TRUE;
    DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &useDark, sizeof(useDark));

    // 2. Exact SEEWORLD Pale Dark Caption Color (#1E2126 -> COLORREF 0x0026211E) & Text (#F6F8FC -> 0x00FCF8F6)
    COLORREF captionCol = RGB(30, 33, 38);
    COLORREF textCol    = RGB(246, 248, 252);
    COLORREF borderCol  = RGB(52, 57, 66);
    DwmSetWindowAttribute(hwnd, 35 /* DWMWA_CAPTION_COLOR */, &captionCol, sizeof(captionCol));
    DwmSetWindowAttribute(hwnd, 36 /* DWMWA_TEXT_COLOR */, &textCol, sizeof(textCol));
    DwmSetWindowAttribute(hwnd, 34 /* DWMWA_BORDER_COLOR */, &borderCol, sizeof(borderCol));

    // 3. Windows 11 Rounded Corners (DWMWCP_ROUND = 2)
    DWORD cornerPref = 2;
    DwmSetWindowAttribute(hwnd, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &cornerPref, sizeof(cornerPref));
}

} // namespace
#endif

int main() {
#ifdef _WIN32
    // Crisp native font rendering on Windows 125% / 150% / 200% HiDPI screens (no OS bitmap blur!)
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
#endif

    steamvault::HttpClient::globalInit();

    if (!glfwInit()) {
        std::cerr << "Erreur: impossible d'initialiser GLFW.\n";
        steamvault::HttpClient::globalCleanup();
        return 1;
    }

    const char* glslVersion = "#version 130";
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);
    glfwWindowHint(GLFW_SCALE_TO_MONITOR, GLFW_TRUE);

    GLFWwindow* window = glfwCreateWindow(1500, 920, "SteamPlus  -  SEEWORLD Edition", nullptr, nullptr);
    if (!window) {
        std::cerr << "Erreur: impossible de creer la fenetre GLFW.\n";
        glfwTerminate();
        steamvault::HttpClient::globalCleanup();
        return 1;
    }

    // Set embedded SEEWORLD window & taskbar icon
    GLFWimage iconImg{};
    iconImg.width = steamvault::ui::kAppIconSize;
    iconImg.height = steamvault::ui::kAppIconSize;
    iconImg.pixels = const_cast<unsigned char*>(steamvault::ui::kAppIconRgba);
    glfwSetWindowIcon(window, 1, &iconImg);

#ifdef _WIN32
    applyWindowsNativeFrameStyling(window);
#endif

    glfwMakeContextCurrent(window);
    glfwSwapInterval(1); // VSync

    float xscale = 1.0f, yscale = 1.0f;
    glfwGetWindowContentScale(window, &xscale, &yscale);
    float dpiScale = (xscale > 1.0f) ? xscale : 1.0f;

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImPlot::CreateContext();

    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

    steamvault::ui::loadSeeWorldFonts(dpiScale);
    steamvault::ui::applySteamVaultTheme();
    if (dpiScale > 1.01f) {
        ImGui::GetStyle().ScaleAllSizes(dpiScale);
    }

    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init(glslVersion);

    steamvault::ui::AppUI app;
    if (!app.init()) {
        std::cerr << "Erreur: initialisation de la base de donnees SteamVault echouee.\n";
    }

    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        app.render();

        ImGui::Render();
        int displayW = 0, displayH = 0;
        glfwGetFramebufferSize(window, &displayW, &displayH);
        glViewport(0, 0, displayW, displayH);
        glClearColor(0.090f, 0.098f, 0.112f, 1.0f); // #17191C — SEEWORLD Pale Dark
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

        glfwSwapBuffers(window);
    }

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImPlot::DestroyContext();
    ImGui::DestroyContext();

    glfwDestroyWindow(window);
    glfwTerminate();
    steamvault::HttpClient::globalCleanup();
    return 0;
}
