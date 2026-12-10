#pragma once

// Run game console commands, exactly like typing them (TSPE's tspe.console).

namespace sl::console {

// False when TSPE cannot run console commands on this game version (a game
// update can do that until TSPE is updated): editing is disabled then.
bool available();

// Results of execute().
constexpr int kFailed = 0;   // not run: not available, invalid input, or it failed
constexpr int kAccepted = 1; // the game found and ran the command
constexpr int kUnknown = 2;  // no such command

// Main thread only. Logs the command and its result to the plugin's log; with
// quiet = true only failures are logged (used while dragging: ~60 commands/s).
int execute(const char* line, bool quiet = false);

} // namespace sl::console
