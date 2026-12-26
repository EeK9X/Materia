# Materia

Settings and mod manager for FINAL FANTASY VII REMAKE INTERGRADE on PC (Steam and Epic), with its own loader that
replaces FFVIIHook.

- **Presets and settings:** graphics mode (DX11 or DX12, with or without Luma), frame cap, render scale, field of view with in-game
  hotkeys, shadows, shader cache and more. They're applied through the game's own config files.
- **Mods, done safely:** each mod row has Download (opens its page), Install… (hand Materia the zip, or drop it on
  the window) and Enable. Materia puts the download in the right folder, checks it, enables and disables it, and
  restores every file it replaced. Quick setup opens the pages of whatever your graphics mode still needs. It
  bundles no mods and downloads nothing itself.
- **FF7R Loader** (`version.dll`, installed into the game as `xinput1_3.dll`): developer console, loose files,
  ini priority, exclusive fullscreen, FOV and an in-game settings window (ReShade overlay, or Materia's own menu, experimental). Every game address is
  found by signature and cross-checked, so after a game update a feature it can't match safely stays off instead
  of crashing the game.
- **Undo everything:** Restore vanilla takes every Materia file out of the game, and Uninstall removes Materia
  completely.

## Screenshots

<table>
<tr>
<td><a href="docs/screenshots/setup.png"><img src="docs/screenshots/setup.png" width="400" alt="Setup tab: graphics mode DX11 + Luma selected, the Recommended preset, mods ready and this PC's game build, GPU and CPU"></a><br>Setup: pick a graphics mode and preset; Materia checks the mods it needs.</td>
<td><a href="docs/screenshots/mods.png"><img src="docs/screenshots/mods.png" width="400" alt="Mods tab: list of supported mods with what each does, where to get it and whether it is installed"></a><br>Mods: every supported mod, what it does, where to get it and its status.</td>
</tr>
<tr>
<td><a href="docs/screenshots/settings-display.png"><img src="docs/screenshots/settings-display.png" width="400" alt="Settings tab, Display page: render scale, frame rate cap, V-Sync, HDR, fullscreen type, field of view and FOV hotkeys"></a><br>Settings, Display: render scale, frame cap, V-Sync, HDR, field of view and hotkeys.</td>
<td><a href="docs/screenshots/settings-quality.png"><img src="docs/screenshots/settings-quality.png" width="400" alt="Settings tab, Quality page: shadows, view distance, texture filtering, fog and detail settings"></a><br>Settings, Quality: shadows, view distance, filtering and detail beyond the in-game menu.</td>
</tr>
<tr>
<td><a href="docs/screenshots/tools.png"><img src="docs/screenshots/tools.png" width="400" alt="Tools tab: shader compiling, troubleshooting buttons, folder shortcuts and what the loader did at the last game start"></a><br>Tools: compile shaders, open folders and see what the loader did at the last start.</td>
<td><a href="docs/screenshots/options.png"><img src="docs/screenshots/options.png" width="400" alt="Options tab: theme, text size, settings backup, Restore vanilla and Uninstall"></a><br>Options: theme, text size, settings backup, Restore vanilla and Uninstall.</td>
</tr>
</table>

The pictures use made-up sample data: no real PC, account or mod files. To make them again: `bash tools/screenshots.sh <wine prefix>`.

## Download and install

1. Download `Materia-<version>-portable.zip` from [Releases](../../releases).
2. Unzip it to a folder of your own, for example `D:\Materia`. Don't use the game folder.
3. Run `Materia.exe`. It finds the game. If Windows warns you, see First run on Windows below.

The full guide is `Materia README.txt` in the zip ([docs/Materia README.txt](docs/Materia%20README.txt)).

**Portable:** everything Materia keeps is in its own `Data` folder. A settings copy in `%APPDATA%\Materia Settings`
(or a folder you pick) is opt-in.
**Updates:** at most once a day, when it starts, Materia asks GitHub for the newest version number (GitHub sees your IP
address). A newer version shows as a dot on About. To turn it off: About, Check at startup. Nothing is downloaded until you
press Check for updates and then Install update; that comes from this repo's `builds` branch, its SHA-256 is checked, and
your settings stay.
**Uninstall:** Options, Uninstall. It undoes every change and you choose whether to keep your settings.
**Admin rights:** Materia runs without them. Windows asks when the game is in a protected folder such as Program Files,
because Materia has to write there, and when you turn on NVIDIA's DLSS indicator for every game or raise SCSKiller's cache limit.
**Feedback:** About, Send feedback opens a new GitHub issue with your Materia and Windows versions filled in. You can edit it
first, and nothing is sent until you submit it.

## First run on Windows

Materia isn't code-signed yet, so Windows may warn you the first time you run it.

- **"Windows protected your PC"** (Microsoft Defender SmartScreen): click **More info**, then **Run anyway**.
- **Smart App Control** (Windows 11): when it's on, Windows blocks apps that aren't signed. There's no Run anyway button and no way to allow a single app, so Materia can't run on a PC with Smart App Control on.
- **Administrator prompt** (games in a protected folder): it shows "Publisher: Unknown". That's expected for an app that isn't signed.

## Build from source

You need MinGW-w64 (Linux, WSL or MSYS2). On Ubuntu: `sudo apt install mingw-w64`.

```
bash src/build.sh out
```

This builds `out/Materia.exe` and `out/version.dll`. To run the tests (Wine, Xvfb and ImageMagick; Ubuntu:
`sudo apt install wine64 xvfb imagemagick`):

```
GAME_EXE=stub bash src/build.sh out test   # without the game (the loader is tested on a stand-in game image)
bash src/build.sh out test                 # with a copy of the game's ff7remake_.exe in out/: adds the checks against the game's own code
bash tools/lint.sh                         # rule checks
bash tools/package.sh out                  # Materia-<version>-portable.zip, SHA256SUMS.txt, latest.json
```

## License

Copyright (c) 2026 EeK9X. Materia and FF7R Loader are free software under the
[GNU General Public License v3](LICENSE).

Includes [MinHook](https://github.com/TsudaKageyu/minhook) (BSD 2-Clause), the
[ReShade](https://github.com/crosire/reshade) add-on API headers (BSD 3-Clause) and
[Dear ImGui](https://github.com/ocornut/imgui) (MIT). Their license files are in `src/` and `third_party/`.

FINAL FANTASY VII REMAKE is a trademark of Square Enix. This project isn't affiliated with Square Enix or with the
authors of the mods it manages.
