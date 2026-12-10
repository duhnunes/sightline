#pragma once

// TSPE's interface tables, set by plugin.cpp in tspe_plugin_load and valid until
// the plugin unloads.

#include "tspe/tspe_ui.h"

namespace sl::tspe {

extern tspe_plugin* self;
extern const tspe_core_v1* core;
extern const tspe_input_v1* input;
extern const tspe_console_v1* console;
extern const tspe_ui_v1* ui;

} // namespace sl::tspe
