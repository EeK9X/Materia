# Materia 4.17.1 and the Rust preview, side by side

**Same**, **changed** (on purpose) or **left out**. Tests: `cli` = `tests/app_tests.sh`, the C++ version's own scenario tests (T1 to T70) run against the Rust program; `ui` = `app/examples/uitest.rs`, the real window under Wine and on GitHub's Windows; `compare` = `tests/compare.py`, both versions with the same choices in the same made-up game; `unit` = `cargo test -p materia`; `loader` = `cargo test` in `loader/`; `appkit` = the shared parts' own tests. No test has run in the real game.

## What "Materia works" means (docs/golden-paths.md)

| Lines | Status | Test |
|---|---|---|
| Finding the game, checks of a picked folder | same | cli T1, T2 |
| Luma 3.x: folder layouts, its own DLSS and Streamline, Luma.toml, own ReShade settings per mode | same | cli T3, T38, T40, T52, T60 |
| The old, ReShade-based Luma is shown as old, never installed, and comes out | same | cli T39 |
| RenoDX and ReShade: keys and screenshot settings follow from mode to mode | same | cli T5, T35 |
| NVIDIA files: nested folders, SDKs, the newest copy wins, DLSS folder, signature check | same | cli T7, T7b, T7d, T7e, T23, T49, T50, T58, T59 |
| Async Shader Compile, SCSKiller, FF7RemakeFix | same | cli T4, T8, T24 |
| Install: archives, setup programs, single files, folders, links refused, same/newer/older | same | cli T41, T42, T43, T51, T61, T70; ui `mods` |
| Quick setup, held downloads, files changed by hand | same | cli T31, T33, T46, T48, T55 |
| Mods folder anywhere, moving it, running without downloads | same | cli T17, T19, T22, T47; ui `mods` |
| A stop in the middle of an install loses no original | same | cli T34 |
| Every setting writes the same lines to the same files | same | compare (60 sets of choices in each of the five graphics modes); unit; cli T11 to T14, T44 |
| Engine.ini: UTF-16, existing sections, unreadable or without a backup is left alone | same | cli T11, T54, T68 |
| Presets: built-in, saved, renamed, deleted, any script | same | cli T13, T13b, T53; ui `setup` |
| Start through Steam or Epic, `-dx11` only when needed, Windows HDR on and off | same | cli T18; HDR switch: not testable under Wine |
| After a game update: note from the loader, Apply is the retry | same | cli T37 |
| Shader cache: move, back, undone when Windows refuses; closing and Uninstall wait | same | cli T20; ui `tools` (moved and back on Windows; Wine can't link folders, there only the undo runs) |
| DLSS indicator in this game or every game | same | cli T23; ui `tools`; loader |
| Restore vanilla and Uninstall: only Materia's files, originals back, the user's stay | same | cli T10, T15, T32, T62, T63, T66, T67; ui `uninstall` |
| Settings copy, backup and restore | same, other names: `Materia-Rust Settings` | ui `options`, `first`; appkit |
| Updates: checksum, once a day, the old version comes back | same | ui `update`; appkit. A check that finds nothing to install is appkit's test |
| Big files are hashed once | same | cli T57 |
| X asks about unsaved changes and long work | same | ui `setup`, `tools` |

## In the game (FF7R Loader)

| What | Status |
|---|---|
| Finding the game's functions by signature, cross-checks, safe mode after a failed start | same; logs and state files compared with the C++ DLL in the same stand-in game |
| Console, loose files, ini priority, exit fix, process priority, FOV and its keys | same |
| CVar files: applied, held, changed live | same; two waiting changes of one option become one |
| Materia's tab in ReShade | same |
| Own menu in DX11 and DX12, SDR, scRGB and HDR10, behind another mod's swap chain | same; drawing stays C++ (Dear ImGui), pages and hooks are Rust |
| A crash in one feature | changed: that feature turns itself off and the log says so |
| CVar files in UTF-16 | changed: read, saved back as UTF-8 |
| Order of saving from the menu | changed: the CVar file first, so Materia never shows a choice that wasn't saved |
| Changing an option in the menu while the test profile is on | changed: also goes into the CVar file, so it's there when the test ends |

## Window

| What | Status |
|---|---|
| Six tabs, five settings pages, every button and question | same |
| Dark, Light, Match Windows; text size 70 to 150% | same |
| Window size | changed: it grows and shrinks with the text, so nothing is squeezed |
| Mods list | changed: rows with the status and what the mod does; no column dividers to drag |
| Labels | changed: a few shorter names and values, so none is cut. The files keep the same lines |
| "(preset)" beside a value | changed: a changed setting has a dot and a reset button, whose tip names the preset's value |
| About | changed: updates have a row of their own |
| Restart after an update | changed: the footer says "Updated to" instead of a message |

## Files

| What | Status |
|---|---|
| Folder in the game | changed: `materia-rust` instead of `materia` |
| Engine.ini block and backups | changed: own marks and own ending, so the two versions can't mix them up |
| `xinput1_3.dll`, `ff7r_loader.ini`, `ff7_cvars*.txt` | same names, because the game and other mods look for them. When the normal Materia is in the game, the preview changes nothing there (ui `guard`: every file and date unchanged) |
| `Data\Materia.ini` | same format, in the preview's own folder; it won't start in the normal version's; the first start offers to read the normal version's |
| `ff7r_loader.ini` | changed: comments and the loader's own default values are written too |
| Loader file beside the program | changed: `materia_loader.dll` |

## Left out

| What | Why |
|---|---|
| Moving from FF7R Configurator 3.x, and shared settings of 4.3 to 4.7 | the normal Materia does it |
| Settings, folders and preset names of retired versions | nothing writes them any more |
| Command line: `--check-update`, `--install-update`, `--auto-check`, `--settings-copy`, `--restore-from`, `--update-base`, `--screenshot-demo` | only the C++ version's tests used them; every other option is there |
