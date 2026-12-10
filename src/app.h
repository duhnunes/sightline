#pragma once

// Sightline: the multimon editor itself (state, actions and ImGui window).
// Everything here runs on the game's main thread (TSPE's callbacks).

#include <filesystem>

namespace sl::app {

// game_id: "ats" / "eut2". data_dir: Sightline's folder for this game,
// Documents\<game>\.tspe\sightline (settings, layouts, backups).
void start(const char* game_id, const std::filesystem::path& data_dir);
void stop();

void draw(); // the window, while open

} // namespace sl::app
