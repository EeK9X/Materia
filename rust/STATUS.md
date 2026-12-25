# Status of the Rust version

A separate version of Materia, written in Rust. It lives on this branch only and doesn't touch the C++ version. It can't be used yet, and there is no download.

Works (tested under Wine, not on a real PC or in the real game):
- Presets, settings and every file Materia writes for the game
- Mods: import, install, enable, download matching, checks
- Tools: shader cache, SCSKiller, DLSS indicator
- Starting the game, Windows HDR, the report
- Command line
- In-game part (`loader/`): settings, CVars, FOV, engine hooks, mod chain, safe mode, log

Started:
- The app's window: a first draft of all six tabs is in `app/src/ui/`. It isn't part of the build yet and was never compiled.

Not started:
- The in-game menu (`loader/src/menu/` is empty)
- Window tests, measurements, `PARITY.md`, `THREAT_MODEL.md`, the preview download

How close to a preview: roughly halfway. The window has to be compiled, finished and tested first, then the in-game menu, or a preview that says it has none. Work is paused for now.

Tests: `cargo test -p materia` and `tests/app_tests.sh` for the app, `cargo test` in `loader/` for the in-game part.
