Sightline edits your multi-monitor setup inside American Truck Simulator and Euro Truck Simulator 2: drag your views, see every change live, save when it looks right.

> **Sightline 1.0 needs [TSPE](https://tspe.duhnunes.dev)** (Truck Simulator Plugin Extender) 1.0 or newer. Install TSPE first, then Sightline.

## Download

Get **Sightline.zip** below. Installation steps are on [Sightline's page](https://duhnunes.dev/orbit#sightline) and in the zip's `README.txt`.

## Coming from Sightline 0.x

Sightline 1.0 is a TSPE plugin, so it lives in a new place:

1. Delete the old `bin\win_x64\plugins\sightline.dll` (and `sightline.ini` next to it). While it is there, Sightline 1.0 stays off and says so in the game console.
2. Copy the `tspe` folder from the zip into `bin\win_x64`.

The first time it starts, Sightline 1.0 copies your profiles, backups and settings from `Documents\<game>\.sightline\` to `Documents\<game>\.tspe\sightline\`. The old folder is left exactly as it was.

## What's new

- **A TSPE plugin:** Sightline now runs on TSPE, in `bin\win_x64\tspe\sightline\`.
- **Profiles are now layouts:** the same saved setups, under a name that no longer clashes with the game's player profiles.
- **A new hotkey field:** click it and press the combination. It tells you when another plugin already uses that combination, or when a key needs Ctrl or Alt.
- **Open source:** Sightline's code is now public under the MIT license.

## Requirements

- Windows, 64-bit, DirectX 11 renderer
- [TSPE](https://tspe.duhnunes.dev) 1.0 or newer
- Tested on ATS 1.62.2.2 and ETS2 1.62.3.3

---

Unofficial community project, not affiliated with or endorsed by SCS Software. Euro Truck Simulator 2, American Truck Simulator and SCS Software are trademarks of their respective owners. Please share the link to [Sightline's page](https://duhnunes.dev/orbit#sightline) instead of re-uploading the files.
