<div align="center">
  <img src="./web/public/images/icons/web-app-manifest-192x192.png" width="128" alt="Sightline logo" />
  <h1>Sightline</h1>
  <p>An in-game multi-monitor editor for American Truck Simulator and Euro Truck Simulator 2</p>
  <p>
    <a href="https://duhnunes.dev/orbit#sightline"><img src="https://img.shields.io/github/v/release/duhnunes/sightline?display_name=tag&style=for-the-badge&color=28C8FF&label=release" alt="Latest release" /></a>
  </p>
</div>

> **Unofficial community project.** Sightline is not affiliated with or endorsed by SCS Software. Euro Truck Simulator 2, American Truck Simulator and SCS Software are trademarks of their respective owners.

Sightline lets you build and tune your multi-monitor setup from inside the game: move sliders and drag your views on the screen, and every change applies live. No console commands, no restarts.

## Features

- **Live editing** of every `multimon_config.sii` attribute: view position and size, camera heading, FOV, camera offset, interior and exterior.
- **On-screen editor:** each view is outlined over the game. Drag it to move it, pull its edges to resize it. Edges snap to the window, your physical monitors, the other views and the HUD (hold **Alt** to place freely).
- **Eyefinity / NVIDIA Surround:** tell Sightline how many identical screens sit side by side and views snap to where they meet.
- **Panorama:** 2 to 4 views turned to cover an angle of the horizon, up to a full **360°** around the truck.
- **HUD:** place it on any view or screen, or across the whole screen with one click.
- **Layouts:** save named setups and switch between them. A layout is a plain `multimon_config.sii`, so you can share it.
- **Safe:** your file only changes when you press **Save**. Every Save keeps the previous file as a backup.
- **10 languages**, following the language of your game profile.

## Requirements

- American Truck Simulator or Euro Truck Simulator 2 (64-bit) on the **DirectX 11** renderer, the game's default.
- [TSPE](https://tspe.duhnunes.dev), the plugin layer Sightline runs on.
- `uset r_multimon_mode "4"` in `config.cfg` (custom multi-monitor mode). The game reads it only at startup, so change it with the game closed.

## Download and install

Get the zip from [Sightline's page](https://duhnunes.dev/orbit#sightline). With TSPE installed, close the game, copy the `tspe` folder from the zip into `<game folder>\bin\win_x64\`, start the game and press **Ctrl+Shift+M**.

Coming from Sightline 0.x: delete `bin\win_x64\plugins\sightline.dll` and `sightline.ini` first; while the old one is there, Sightline 1.0 stays off and says so in the game console. Your layouts, backups and settings are copied from `Documents\<game>\.sightline\` to `Documents\<game>\.tspe\sightline\` the first time Sightline 1.0 starts.

## This repository

| Folder | What it is |
|---|---|
| `src/` | The plugin (C++, Dear ImGui through TSPE). |
| `tests/` | Offline tests (`run_*_test.cmd`) and the window preview renderer. |
| `tools/translations/` | The translations (`.tsv`); `python tools\translations.py` writes `src/lang_tables.cpp`. |
| `third_party/` | The TSPE SDK and the Dear ImGui headers. |
| `packaging/` | The release zip. |
| `web/` | The old documentation site, to be removed. |

### Build the plugin

Requires Visual Studio 2022 Build Tools (MSVC, CMake, Ninja). Run `build.cmd`; the plugin is written to `build\sightline.dll`.

### Run the site

Requires Node.js 22.18+ or 24.11+ and pnpm. The site is built with [RDX](https://rdx-tool.vercel.app/).

```bash
cd web
pnpm install
pnpm dev
```

## License

[MIT](LICENSE), for the plugin and the site. Versions 0.x were closed source; their downloads stay on the [releases page](../../releases). Bundled code keeps its own license: Dear ImGui and the TSPE SDK (both MIT), see [THIRD-PARTY-NOTICES.txt](packaging/THIRD-PARTY-NOTICES.txt).
