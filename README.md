# Materia

Settings and mod manager for FINAL FANTASY VII REMAKE INTERGRADE on PC (Steam and Epic), with its own loader that
replaces FFVIIHook.

- **Presets and settings:** graphics mode (DX11 + Luma or DX12), frame cap, render scale, field of view with in-game
  hotkeys, shadows, shader cache and more. They're applied through the game's own config files.
- **Mods, done safely:** you download each mod from its own page, and Materia checks it, installs it and removes it
  again, restoring every file it replaced. It bundles no mods.
- **FF7R Loader** (`version.dll`, installed into the game as `xinput1_3.dll`): developer console, loose files,
  ini priority, exclusive fullscreen, FOV and an in-game settings window (ReShade overlay). Every game address is
  found by signature, so it keeps working across game updates.
- **Undo everything:** Restore vanilla takes every Materia file out of the game, and Uninstall removes Materia
  completely.

## Download and install

1. Download `Materia-<version>-portable.zip` from [Releases](../../releases).
2. Unzip it to a folder of your own, for example `D:\Materia`. Don't use the game folder.
3. Run `Materia.exe`. It finds the game. If Windows says "Windows protected your PC", click More info, then Run anyway
   (the files aren't code-signed).

The full guide is `Materia README.txt` in the zip ([docs/Materia README.txt](docs/Materia%20README.txt)).

**Portable:** everything Materia keeps is in its own `Data` folder. A settings copy in `%APPDATA%\Materia Settings`
(or a folder you pick) is opt-in.
**Updates:** Materia only checks when you ask (Tools, Check for updates). It downloads the new version from this
repo's `builds` branch, checks its SHA-256 and keeps your settings.
**Uninstall:** Tools, Uninstall all. It undoes every change and you choose whether to keep your settings.
**Admin rights:** only when the game is in a protected folder such as Program Files, because Materia has to write
there.

## Build from source

You need MinGW-w64 (Linux, WSL or MSYS2). On Ubuntu: `sudo apt install mingw-w64`.

```
bash src/build.sh out
```

This builds `out/Materia.exe` and `out/version.dll`. To run the tests (Wine, Xvfb and ImageMagick; Ubuntu:
`sudo apt install wine64 xvfb imagemagick`):

```
GAME_EXE=stub bash src/build.sh out test   # without the game
bash src/build.sh out test                 # with a copy of the game's ff7remake_.exe in out/: adds the loader's signature tests
bash tools/lint.sh                         # rule checks
bash tools/package.sh out                  # Materia-<version>-portable.zip, SHA256SUMS.txt, latest.json
```

## License

Copyright (c) 2026 EeK9X. Materia and FF7R Loader are free software under the
[GNU General Public License v3](LICENSE).

Includes [MinHook](https://github.com/TsudaKageyu/minhook) (BSD 2-Clause), the
[ReShade](https://github.com/crosire/reshade) add-on API headers (BSD 3-Clause) and
[Dear ImGui](https://github.com/ocornut/imgui) headers (MIT). Their license files are in `src/`.

FINAL FANTASY VII REMAKE is a trademark of Square Enix. This project isn't affiliated with Square Enix or with the
authors of the mods it manages.
