#include "core/HttpClient.hpp"
#include "ui/AppUI.hpp"
#include "ui/Theme.hpp"

#include <GLFW/glfw3.h>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#include <implot.h>
#include <iostream>

int main() {
    steamvault::HttpClient::globalInit();

    if (!glfwInit()) {
        std::cerr << "Erreur: impossible d'initialiser GLFW.\n";
        steamvault::HttpClient::globalCleanup();
        return 1;
    }

    const char* glslVersion = "#version 130";
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);

    GLFWwindow* window = glfwCreateWindow(1480, 900, "STEAMPLUS  •  SEEWORLD EDITION", nullptr, nullptr);
    if (!window) {
        std::cerr << "Erreur: impossible de creer la fenetre GLFW.\n";
        glfwTerminate();
        steamvault::HttpClient::globalCleanup();
        return 1;
    }

    glfwMakeContextCurrent(window);
    glfwSwapInterval(1); // VSync

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImPlot::CreateContext();

    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

    steamvault::ui::loadSeeWorldFonts();
    steamvault::ui::applySteamVaultTheme();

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
