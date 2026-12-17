#pragma once

// The one place the version lives: the plugin's log, the window footer, the
// DLL's version resource (sightline.rc), the version TSPE shows in
// "tspe list" (plugin.cpp) and the release (packaging\package.cmd <version>)
// should all say the same thing. On a version bump, change the string AND
// the three numbers below together.
#define SIGHTLINE_VERSION "1.1.0"
#define SIGHTLINE_VERSION_MAJOR 1
#define SIGHTLINE_VERSION_MINOR 1
#define SIGHTLINE_VERSION_PATCH 0
