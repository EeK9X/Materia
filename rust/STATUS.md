# Status of the Rust version

A separate version of Materia, written in Rust. It lives on this branch only and doesn't touch the C++ version. Previews are on the `rust-builds` branch.

It matches Materia 4.17.1: the app with all six tabs, and the in-game loader with its window in ReShade and its own menu. `PARITY.md` compares the two line by line.

Tested only by automated tests, with stand-ins for the game and the mods: all of them under Wine, the window's also on GitHub's Windows Server (`.github/workflows/rust.yml`). Not tried on a real PC, in the real game, with a real graphics driver or on an HDR display.

- `app/`: the program. `appkit/`: window, dialogs, settings, updates and uninstall, shared with other apps and never edited here.
- `loader/`: the DLL that runs in the game, a workspace of its own because it is built differently.
- `check.sh`: all checks except the window. `tests/ui_tests.sh`: the window. `package.sh`: the download.
- Under Wine the loader's menu tests need a display and a Vulkan driver, for example Xvfb and mesa-vulkan-drivers.
