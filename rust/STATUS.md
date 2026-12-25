# Status of the Rust version

A separate version of Materia, written in Rust. It lives on this branch only and doesn't touch the C++ version.

Works:
- Presets, settings and every file Materia writes for the game
- Mods: import, install, enable, download matching, checks
- Tools: shader cache, SCSKiller, DLSS indicator
- Starting the game, Windows HDR, the report
- Command line

Not finished:
- The app's window
- The in-game part (`ff7r_loader.ini` reader, engine hooks, in-game menu)
- Preview download

Tests: `cargo test -p materia` and `tests/app_tests.sh`.
Nothing here has been tried in the real game yet.
