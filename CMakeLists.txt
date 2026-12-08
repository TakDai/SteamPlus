cmake_minimum_required(VERSION 3.20)
project(SteamVault VERSION 0.8.0 LANGUAGES CXX)

if(WIN32)
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(STEAMVAULT_BUILD_TESTS "Build unit tests" ON)

include(FetchContent)

# 1. nlohmann/json
FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.11.3
    GIT_SHALLOW TRUE
)
set(JSON_BuildTests OFF CACHE INTERNAL "")
FetchContent_MakeAvailable(nlohmann_json)

# 2. Dear ImGui
FetchContent_Declare(
    imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG v1.91.5
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(imgui)

# 3. ImPlot
FetchContent_Declare(
    implot
    GIT_REPOSITORY https://github.com/epezent/implot.git
    GIT_TAG v0.16
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(implot)

# 4. Nayuki QR Code generator (MIT, 2 files)
FetchContent_Declare(
    qrcodegen
    GIT_REPOSITORY https://github.com/nayuki/QR-Code-generator.git
    GIT_TAG v1.8.0
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(qrcodegen)

# 5. stb_image single header (public domain) for game header/avatar GPU textures
set(STB_DIR "${CMAKE_BINARY_DIR}/_deps/stb")
file(MAKE_DIRECTORY "${STB_DIR}")
if(NOT EXISTS "${STB_DIR}/stb_image.h")
    file(DOWNLOAD
        "https://raw.githubusercontent.com/nothings/stb/master/stb_image.h"
        "${STB_DIR}/stb_image.h"
        SHOW_PROGRESS
    )
endif()

# System packages
find_package(CURL REQUIRED)
find_package(SQLite3 REQUIRED)
find_package(OpenSSL REQUIRED)
find_package(OpenGL REQUIRED)
find_package(Threads REQUIRED)

# GLFW: prefer system package, fallback to FetchContent (helpful on Windows)
find_package(glfw3 QUIET)
if(NOT glfw3_FOUND)
    FetchContent_Declare(
        glfw
        GIT_REPOSITORY https://github.com/glfw/glfw.git
        GIT_TAG 3.4
        GIT_SHALLOW TRUE
    )
    set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
    set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(glfw)
endif()

# Build Dear ImGui + ImPlot static library
add_library(imgui_implot STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp
    ${implot_SOURCE_DIR}/implot.cpp
    ${implot_SOURCE_DIR}/implot_items.cpp
)
target_include_directories(imgui_implot PUBLIC
    ${imgui_SOURCE_DIR}
    ${imgui_SOURCE_DIR}/backends
    ${implot_SOURCE_DIR}
)
target_link_libraries(imgui_implot PUBLIC glfw OpenGL::GL)
if(WIN32)
    target_compile_definitions(imgui_implot PUBLIC IMGUI_IMPL_OPENGL_LOADER_GL3W=0)
endif()

# Core backend library (headless, testable without OpenGL)
add_library(steamvault_core STATIC
    src/core/Logger.cpp
    src/core/Config.cpp
    src/core/HttpClient.cpp
    src/core/Database.cpp
    src/steam/KeyParser.cpp
    src/steam/KeyRedeemer.cpp
    src/steam/SteamAuth.cpp
    src/steam/SteamApi.cpp
    src/steam/FreePackageClaimer.cpp
    src/steam/WishlistScanner.cpp
    src/steam/AchievementManager.cpp
    src/steam/LibraryOrganizer.cpp
    src/giveaways/GiveawayAggregator.cpp
    src/stats/LibraryAnalyzer.cpp
    src/farmer/CardFarmer.cpp
    ${qrcodegen_SOURCE_DIR}/cpp/qrcodegen.cpp
)
target_include_directories(steamvault_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${qrcodegen_SOURCE_DIR}/cpp
)
target_link_libraries(steamvault_core PUBLIC
    nlohmann_json::nlohmann_json
    CURL::libcurl
    SQLite::SQLite3
    OpenSSL::Crypto
    Threads::Threads
)
if(UNIX AND NOT APPLE)
    target_link_libraries(steamvault_core PUBLIC ${CMAKE_DL_LIBS})
endif()

# Native Steam Idler & SAM Achievement Helper Binary
add_executable(steamvault-idler src/idler_main.cpp)
if(UNIX AND NOT APPLE)
    target_link_libraries(steamvault-idler PRIVATE ${CMAKE_DL_LIBS} Threads::Threads)
endif()

# Main Native GUI Application (WIN32 flag hides the background console window on Windows!)
set(STEAMPLUS_WIN_RES "")
if(WIN32)
    enable_language(RC)
    set(STEAMPLUS_WIN_RES src/win32_app.rc)
endif()

add_executable(SteamVault WIN32
    src/main.cpp
    src/ui/Theme.cpp
    src/ui/Toast.cpp
    src/ui/TextureCache.cpp
    src/ui/AppUI.cpp
    src/ui/DashboardView.cpp
    src/ui/FreePackagesView.cpp
    src/ui/GiveawaysView.cpp
    src/ui/WishlistDealsView.cpp
    src/ui/AchievementsView.cpp
    src/ui/LibrarySorterView.cpp
    src/ui/StatsView.cpp
    src/ui/CardFarmerView.cpp
    src/ui/SettingsView.cpp
    ${STEAMPLUS_WIN_RES}
)
target_include_directories(SteamVault PRIVATE "${STB_DIR}")
target_link_libraries(SteamVault PRIVATE
    steamvault_core
    imgui_implot
)
if(WIN32)
    target_link_libraries(SteamVault PRIVATE dwmapi)
endif()

if(MSVC)
    target_compile_options(steamvault_core PRIVATE /W4 /utf-8)
    target_compile_options(SteamVault PRIVATE /W4 /utf-8)
    target_compile_options(steamvault-idler PRIVATE /W4 /utf-8)
    target_link_options(SteamVault PRIVATE "/ENTRY:mainCRTStartup")
else()
    target_compile_options(steamvault_core PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(SteamVault PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(steamvault-idler PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Unit Tests
if(STEAMVAULT_BUILD_TESTS)
    enable_testing()
    add_executable(steamvault_tests tests/test_core.cpp)
    target_link_libraries(steamvault_tests PRIVATE steamvault_core)
    add_test(NAME SteamVaultCoreTests COMMAND steamvault_tests)
endif()
