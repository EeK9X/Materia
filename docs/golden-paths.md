# Golden paths

What "works" means for Materia, one test per line. Started with 4.17.0; older behavior is covered by
`src/tests/configurator_tests.sh` (T1-T38), `src/tests/golden_tests.sh` and `src/tests/ui_tests.sh`.

- Luma 3.x whose Luma folder was moved into Mods\Luma and dxgi.dll left loose in Mods is still Luma, and Install moves dxgi.dll in (T40)
- Luma 3.x's own Streamline and DLSS files never mark its folder "Wrong folder" (T40)
- With Luma 3.x, a newer DLSS from NVIDIA files goes into Luma\Bin, an older one never replaces Luma's, and Streamline stays out (T40)
- A mod's download in another mod's empty folder: Install moves it there, never over another download (T41)
- Install…: zip, ReShade's setup exe, a single file, a folder and a file loose in Mods each land in their mod's folder; only the newest download stays (the old one goes to the Recycle Bin); unknown or unreadable archives say what to do (T42)
- An older audited build shows where the newer one is (T43, needs local fixtures)
- Every mod has its folder in the Mods folder, also in a picked one (T17)
- Mods list: each column name starts where its cells' text starts (UI "column names line up with their cells")
- Streamline and DLSS-NR an older Materia installed: their downloads move into Mods\NVIDIA, NVIDIA files takes over the same files, the rest comes out (T45)
- Luma 3.1's own build shows on its row, never "Newer" (T43, needs local fixtures from the Nexus zip)
- Your ReShade keys and screenshot settings follow you from one graphics mode to the next (T5)
- Materia's Bloom, Vignette and DLSS model win over Luma 3.x and RenoDX: Apply writes them into Luma.toml and every RenoDX preset, Game default restores the mod's own default, their other settings stay (T38, T5); the in-game tab shows them with Luma 3.x (loader test)
- Install… over a mod's earlier download asks first: No keeps it, Yes keeps only the new one (UI "Install over an earlier download asks first")
- Mods list: column dividers always show; double-clicking one fits the column to its text (UI "column dividers are drawn", "double-click on a divider fits the column")
- DLSS 5 set up on an NVIDIA driver older than 616.64, or with Streamline older than 2.14: Apply says what to update (T7b)
- Materia's own in-game menu works in DX12 too: drawn on the game's queue in SDR, scRGB and HDR10, Present and Present1, survives a resize and an HDR format change (overlay tests "menu DX12"); the option reaches the loader in DX12 (T44)
- ReShade Async PSO retired: a copy an older Materia installed comes out on Apply (T25)
- OptiScaler, the DLSS 5 add-on and FOV Plus retired: what an older Materia installed comes out on Apply, their settings go, a download left in Mods stays (T6)
- Old Mods\DLSS, Mods\Streamline and Mods\DLSS-NR downloads move into Mods\NVIDIA; empty retired folders go (T1, T45)
- NVIDIA files: the newest copy of each file wins, from nested folders, an SDK and the DLSS folder; used by RenoDX (DX12) and Luma 3.x (DX11), otherwise its row says what it needs (T7, T7e, T17, T23)
- RenoDX loads ReShade from the ReShade row; without one, Apply says where to get it; the ReShade row says "In the game, for RenoDX" (T5, T31)
- The old, ReShade-based Luma: its row says "Old Luma: get Luma 3.x", Enable never installs it, a copy an older Materia installed comes out on Apply (T39, T43)
- Quick setup enables the downloaded mods the mode needs (never an optional one) and opens the download pages of what it still lacks (T46)
- Mods list: grouped Main, Shared files, Extras; buttons Download ↗, Install…, Enable/Disable, Open folder, Quick setup (UI "Mods tab buttons", "column names line up with their cells")
