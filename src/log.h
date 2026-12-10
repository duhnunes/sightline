#pragma once

// Sightline's log: Documents\<game>\.tspe\sightline\sightline.log, written by
// TSPE (plugin.cpp sets where the lines go). Works from any thread.

namespace sl::log {

using Sink = void (*)(const char* line);
void set_sink(Sink sink); // null: lines are dropped

void line(const char* fmt, ...);

} // namespace sl::log
