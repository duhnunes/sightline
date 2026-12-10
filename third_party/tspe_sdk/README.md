# TSPE SDK {{VERSION}}

Build plugins for **TSPE** (Truck Simulator Plugin Extender), the shared plugin layer for American Truck Simulator and Euro Truck Simulator 2.

Official page: https://tspe.duhnunes.dev

## What is in here

| Folder | What it is |
|---|---|
| `include/tspe/tspe.h` | The plugin API: plugin entry points, logging, rendering, input, console commands, profile data. Start here: the comments are the reference. |
| `include/tspe/tspe_ui.h` | The UI API: Dear ImGui windows drawn in the game's own ImGui, fonts. |
| `include/tspe/tspe_game_imconfig.h` | The game's ImGui configuration. Every UI plugin must build with it. |
| `imgui/` | Dear ImGui 1.91.9b headers, the version the game uses (MIT, see `imgui/LICENSE.txt`). |
| `lib/tspe_ui.lib` | Import library for `tspe_ui.dll`: UI plugins link it to use ImGui. |
| `examples/hello_plugin` | A plugin without UI: logging, a render callback, console commands. |
| `examples/hello_ui` | A plugin with a window, a hotkey, mouse and keyboard capture, fonts. |
| `CMakeLists.txt` | Builds both examples, with two functions to copy into your project. |

## Build the examples

You need Visual Studio 2022 (or its Build Tools) with the C++ x64 tools, and CMake. In an **x64 Native Tools Command Prompt**, in this folder:

```
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

You get `build\bin\hello.dll` and `build\bin\hello_ui.dll`. With TSPE installed, each goes in a folder of its own, named after its ID, in the game's `bin\win_x64\tspe\`: `tspe\hello\hello.dll` and `tspe\hello_ui\hello_ui.dll`. Start the game and open the console:

- `tspe list` shows the loaded plugins.
- `hello say hi` answers from the hello plugin.
- `Ctrl+Shift+H` opens the hello_ui window.

The log is in `Documents\<game>\.tspe\`: TSPE's in `tspe\tspe.log`, each plugin's in `<id>\<id>.log`.

## Your own plugin

1. Pick an ID: letters, digits, `_`, `-`, `.`. The DLL's file name must be the ID (`<id>.dll`), and it installs in a folder of the same name: `bin\win_x64\tspe\<id>\<id>.dll`. Everything else your plugin ships (helper DLLs, fonts, assets) goes in that folder too.
2. Export the three entry points `tspe_plugin_query`, `tspe_plugin_load` and `tspe_plugin_unload` (see the top of `tspe.h`).
3. Set `min_tspe_version` to `TSPE_VERSION`: TSPE refuses a plugin that needs a newer TSPE, and says so in the log.
4. Never hook the game yourself: register through TSPE. TSPE removes everything you registered when your plugin unloads, which is what makes `tspe reload <id>` safe while the game runs.
5. Build with `tspe_plugin()` (no UI) or `tspe_ui_plugin()` (UI) from `CMakeLists.txt`.

Ship only your DLL, and link players to the official TSPE page. Never ship TSPE's own files with your plugin: an older copy would replace a newer TSPE and break other plugins.

## Versions

- A plugin loads on any 1.x that is not older than its `min_tspe_version`. Published functions never change; new ones are added at the end of their table, so check `struct_size` before calling a function newer than your minimum (the examples show how).

## Licence

This SDK (headers, examples, build files) is under the MIT license, see `LICENSE.txt`: use it in open or closed plugins. TSPE itself (`tspe.dll`, `tspe_ui.dll`, `winmm.dll`) is not part of the SDK and has its own terms.

TSPE is an unofficial community project. It is not affiliated with, endorsed by or supported by SCS Software.
