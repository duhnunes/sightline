cmake_minimum_required(VERSION 3.24)
project(Sightline LANGUAGES CXX RC)

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "Sightline targets 64-bit ATS/ETS2 only. Use the x64 toolchain.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# Static CRT: the plugin must not depend on a VC++ redistributable on the player's PC.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(TSPE_SDK ${CMAKE_SOURCE_DIR}/third_party/tspe_sdk)

# A TSPE plugin with a window (tspe_ui_plugin() in the TSPE SDK). The DLL's name is
# the plugin's ID: sightline.dll. Dear ImGui is the game's own, inside
# tspe_ui.dll (1.91.9b): its headers come from third_party/imgui, built with
# the game's ImGui configuration and imported from tspe_ui.dll.
add_library(sightline SHARED
  src/plugin.cpp
  src/app.cpp
  src/console.cpp
  src/hotkey.cpp
  src/i18n.cpp
  src/lang_tables.cpp
  src/layout.cpp
  src/log.cpp
  src/migrate.cpp
  src/multimon.cpp
  src/store.cpp
  src/theme.cpp
  src/sightline.rc)  # version info (Properties -> Details)
target_include_directories(sightline PRIVATE src ${TSPE_SDK}/include ${CMAKE_SOURCE_DIR}/third_party/imgui)
target_compile_definitions(sightline PRIVATE
  WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE
  "IMGUI_USER_CONFIG=\"tspe/tspe_game_imconfig.h\""
  "IMGUI_API=__declspec(dllimport)")
# /utf-8: the translations are written with their accents (lang_tables.cpp).
target_compile_options(sightline PRIVATE /W4 /permissive- /utf-8)
target_link_libraries(sightline PRIVATE ${TSPE_SDK}/lib/tspe_ui.lib shell32 ole32)
