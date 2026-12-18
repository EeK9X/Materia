# Materia

Settings and mod manager for FINAL FANTASY VII REMAKE INTERGRADE on PC (Steam and Epic), with its own loader that
replaces FFVIIHook.

- **Presets and settings:** graphics mode (DX11 + Luma or DX12), frame cap, render scale, field of view with in-game
  hotkeys, shadows, shader cache and more. They're applied through the game's own config files.
- **Mods, done safely:** you download each mod from its own page, and Materia checks it, installs it and removes it
  again, restoring every file it replaced. It bundles no mods.
- **FF7R Loader** (`version.dll`, installed into the game as `xinput1_3.dll`): developer console, loose files,
  ini priority, exclusive fullscreen, FOV and an in-game settings window (ReShade overlay, or Materia's own menu, experimental). Every game address is
  found by signature and cross-checked, so after a game update a feature it can't match safely stays off instead
  of crashing the game.
- **Undo everything:** Restore vanilla takes every Materia file out of the game, and Uninstall removes Materia
  completely.

## Download and install

1. Download `Materia-<version>-portable.zip` from [Releases](../../releases).
2. Unzip it to a folder of your own, for example `D:\Materia`. Don't use the game folder.
3. Run `Materia.exe`. It finds the game. If Windows warns you, see First run on Windows below.

The full guide is `Materia README.txt` in the zip ([docs/Materia README.txt](docs/Materia%20README.txt)).

**Portable:** everything Materia keeps is in its own `Data` folder. A settings copy in `%APPDATA%\Materia Settings`
(or a folder you pick) is opt-in.
**Updates:** Materia only checks when you ask (About, Check for updates). It downloads the new version from this
repo's `builds` branch, checks its SHA-256 and keeps your settings.
**Uninstall:** Options, Uninstall. It undoes every change and you choose whether to keep your settings.
**Admin rights:** only when the game is in a protected folder such as Program Files, because Materia has to write
there.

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
