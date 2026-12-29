# Materia guide

For FINAL FANTASY VII REMAKE INTERGRADE (Steam and Epic).

Settings, presets and a mod manager, with FF7R Loader (replaces FFVIIHook; goes into the game as xinput1_3.dll). The setups:

- **DX11 + Luma** (recommended): DLSS, FSR or XeSS upscaling (TAA replaced), frame generation and HDR (Luma 3.x).
- **DX12 + Luma** (experimental): the same Luma in DX12. DX11 is better tested.
- **DX12 + Async Shader Compile:** fewer stutters. RenoDX: HDR, DLAA, frame generation and DLSS 5. No upscaling.

Materia is portable: keep its folder anywhere (not inside the game). Its settings stay in that folder (Data). Every change it makes can be undone, and Uninstall removes it completely.

## Start

1. Extract the zip to a folder of your own, for example `D:\Materia`.
2. Run Materia.exe from its folder. It finds the game. First start: one screen sets the settings copy, Mods folder and DLSS folder.
   - "Windows protected your PC": More info, Run anyway (the files aren't code-signed).
   - Game in Program Files: say Yes to restart as administrator.
3. Game launch options: leave them empty, or `-dx11`. Materia sets the mode itself. On the first DX11 launch Steam asks to allow `-dx11`; once the loader is confirmed, launches skip that. Remove FFVIIHook (Materia offers to) and UE4SS.

Administrator rights: Materia runs without them. Windows asks when the game is in a protected folder such as Program Files, when you show NVIDIA's DLSS indicator in every game, and when you raise SCSKiller's cache limit. Materia installs no service or driver and never starts with Windows.

## Mods

The Mods tab lists every supported mod by job: Main, Shared files, Extras. For each one you want:

1. Select it and press Download. Its page opens; get the file named under the list.
2. Press Install and pick what you downloaded (zip, 7z, rar or a single file), or drop it or its unzipped folder on the window. Materia finds which mod it is and puts the files the game needs in that mod's folder in Mods. If you already have that mod, Materia says whether the download is newer, older or the same version and asks before replacing yours; the old files go to the Recycle Bin. NVIDIA downloads stay side by side: only the older copies of the same files go. 7z and rar need a recent Windows 11; otherwise extract them first and add the folder.
3. Press Enable when Materia asks (or later, on the Mods tab). Disable takes it out of the game again. A mod you already use is updated in the game right away.

Quick setup enables the downloaded mods the selected graphics mode needs and opens the pages of what's missing.

Unzipping into the mod's folder yourself works too, in any layout. A file of a mod lying loose in Mods, or another mod's download in a mod's folder, is shown on its row; Enable moves it where it belongs.

The Status column says when a mod isn't used in this graphics mode and why ("Needs Luma"); Apply takes such a mod's files out of the game. Download says when a newer build exists elsewhere.

"Verified" means the file matches a build that was security-checked; anything else asks before it goes in. A download you change later (a newer build) is asked about again on Apply; until then the installed one stays. NVIDIA files count as verified when NVIDIA's signature is valid.

Keep your downloads between Materia versions: pick a folder outside Materia's (e.g. `D:\Mod Library`) on first start, or later with Mods, Change Mods folder (it offers to move your mods there). Any folder names work; Materia finds each mod by its files.

DLSS folder: keep NVIDIA's DLSS files in one folder for all games (e.g. DLSSX's output) and point Materia to it on first start or with Mods, DLSS folder. NVIDIA files then also come from there. Mods, DLSS folder again: change it or stop using it.

| Mod | Download | Folder |
| --- | --- | --- |
| **Main** | | |
| Luma | nexusmods.com/finalfantasy7remake/mods/1974, main file (3.x) | `Mods\Luma` |
| RenoDX | github.com/clshortfuse/renodx/wiki/Mods, FF7 Remake snapshot (HDR only; DLAA, frame generation and DLSS 5: RenoDX Discord build) | `Mods\RenoDX` |
| Async Shader | nexusmods.com/finalfantasy7remake/mods/2130, main file | `Mods\Async` |
| **Shared files** | | |
| ReShade | reshade.me, setup "with full add-on support"; don't run it: Install takes ReShade64.dll out of it | `Mods\ReShade` |
| NVIDIA files | github.com/NVIDIA-RTX/Streamline/releases (SDK zip), DLSS files (github.com/NVIDIA/DLSS/releases, or DLSSX), nvngx_dlssnr.dll (from RHI) | `Mods\NVIDIA` |
| **Extras** | | |
| SCSKiller | github.com/BlueHeisenberg/SCSKiller/releases, setup .exe | `Mods\SCSKiller` |
| FF7RemakeFix | codeberg.org/Lyall/FF7RemakeFix/releases (ultrawide, 16:10) | `Mods\FF7RemakeFix` |

Mods belong to their authors. Materia links to them and bundles none.

Each mod does one job; shared files go in once:

- **Luma:** Luma 3.x (Nexus 1974): a standalone dxgi.dll that replaces TAA with DLSS, FSR or XeSS, adds frame generation (DLSS, FSR or XeSS) and HDR. Insert opens its menu. Materia's Bloom, Vignette and DLSS model win: each Apply writes them into `Luma\Luma.toml`, so a change in Luma's menu lasts until the next Apply. Use it with DX11 + Luma or DX12 + Luma on Setup. The older, ReShade-based Luma (GitHub) is no longer used: its row says so, and Apply removes a copy an older Materia installed.
- **RenoDX:** DX12: HDR, and with the Discord build DLAA (native resolution), frame generation and DLSS 5. It is a ReShade add-on, so it needs the ReShade row's download.
- **ReShade:** loads RenoDX. Beside Luma it is optional and goes in as ReShade64.dll, which Luma loads.
- **NVIDIA files:** any NVIDIA files: Streamline SDK (unzip it as it is; Materia takes `bin\x64`), nvngx_dlss.dll (SR), nvngx_dlssg.dll (FG), nvngx_dlssnr.dll (DLSS 5; RTX 20-40 need the patched one). Subfolders are fine; the newest of each file is used. With Luma 3.x only DLSS goes in (into `Luma\Bin`, if newer than Luma's own); with RenoDX, Streamline and DLSS 5 go in too. DLSS 5 needs NVIDIA driver 616.64 or newer and Streamline 2.14 or newer.

No longer supported: OptiScaler, the DLSS 5 add-on and FOV Plus (Luma 3.x, RenoDX and Materia's own FOV cover them). Apply removes copies an older Materia installed; downloads left in Mods stay until you delete them.

**DLSS render scale** (Display): DLAA 100, Quality 67, Balanced 58, Performance 50, Ultra Performance 33, or Custom (33-67%, or 100). The scale is fixed, so it never drops under load; "Game default" lets the game lower it. The Materia tab in game shows the scale actually used ("Rendering: 67%"). A change there applies within a second.

**DLSS model** (Display): Auto (K; M at Performance; L at Ultra Performance), or a letter. L and M need DLSS 310.5+. Materia sets it in Luma (`Luma\Luma.toml`). Letters newer DLLs add (N, O) are listed already; they need newer NVIDIA files.

**DLSS indicator** (Tools): NVIDIA's on-screen label with the DLSS version, preset and real render size. Only in this game: no admin rights, and nothing in Windows changes. In every game: an NVIDIA setting for the whole PC that stays on until you turn it off there. Asks for admin rights.

**SCSKiller:** precompiles shaders, DX11 and DX12, so the game stutters less. Tools, Shaders: Compile shaders, Shader cache, Frame times. Portable SCSKiller works too: pick its SCSKiller.exe once. Materia never touches its recorder files. While its recorder is on it uses d3d12.dll, so Async Shader Compile waits: don't run the two together. In DX12, Async Shader Compile catches the stutters that are left.

Shaders go to the GPU driver's cache (NVIDIA: `%LOCALAPPDATA%\NVIDIA\DXCache`), shared by all games. Shader cache... moves it to another folder (a link stays in its place) or back, and raises its size limit.

ReShade Async PSO is no longer supported: Async Shader Compile does the same job and is kept up to date. Apply removes a copy an older Materia installed; delete `Mods\AsyncPSO` yourself.

Mods stay installed when Materia runs without them (another folder, Mods moved). Turn a mod off to remove it.

## Settings

Presets: Vanilla + fixes, Recommended (the default). A preset fills every settings page. Recommended is for high-end PCs (RTX 4080 class and up): DLSS Quality (Luma) or native, 16x filtering, 120 fps cap, V-Sync, Windows HDR at launch, 4096 shadows, longer view distance and sharper fog.

Any change makes the preset Custom. Save as preset (Setup) keeps it under your name, with the graphics mode; saved presets are in Materia.ini. Picking Custom again brings back your last changes. Rename and Delete (next to Save as preset) change your saved presets. Built-in presets stay.

Text size (Options): a slider with 5 stops, 70% to 150%. A wider window makes everything larger; Materia opens at the default size again. Pages too tall for the window scroll (mouse wheel, Page Up/Down).

"(preset)" marks the preset's value. A changed setting turns amber with a dot and gets a reset button. Apply saves.

- **In game:** Home opens ReShade; the Materia tab changes render scale, frame cap, FOV and more while you play. Changes are saved for Materia. "After restart" ones apply at the next start. Needs ReShade (Luma, or RenoDX in DX12: install RenoDX first).
- **Own menu:** Fixes, "Materia menu in game (experimental)", off by default, DX11 and DX12. Opens the same pages with a key (End; change it under "Menu key") without ReShade. Mouse and keyboard go to the menu while it is open; the gamepad still plays the game. It closes when ReShade's overlay (Home) or Luma's menu (Insert) opens. Turn it off if the game crashes or the key clashes.
- **Frame rate:** the engine maxes out at 120. With G-Sync/FreeSync: 120 for 144 Hz+, 116 for 120 Hz, V-Sync on.
- **HDR:** Display page, HDR (Windows): On at launch turns Windows HDR on when you use Apply and launch, and off when the game closes. HDR settings in the game, Luma and RenoDX stay at their defaults.
- **FOV:** Display page, Field of view: gameplay only, cutscenes keep theirs (game: 55). In game: F7 / F8 adjust (saved), F9 back to the game's FOV (F7/F8 step on from it), F10 recommended 90 and back. Change the keys under FOV keys.
- **Resolution override:** for sizes the game's menu lacks, such as 5K and ultrawide.
- **Bloom and Vignette:** Materia's choice also sets Luma's and RenoDX's, and wins at each Apply. Sharpness and grain stay in their own menus.
- **Vignette:** Image page: Off removes it completely (the game's and Luma's). Chromatic aberration Off too.
- **Theme:** Options: Dark (default), Light or Match Windows (follows Windows' light or dark mode).

### In-game options

Quality page, In-game options: Set recommended writes the game's Graphics options on Apply (HDR ones are left alone; backup: ff7remakedevice.sav.ff7r-backup). To set them yourself, in the game's Options, Graphics:

| Option | Value |
| --- | --- |
| Display Mode | Borderless Full Screen |
| Screen Resolution | your screen's (3840x2160 for 4K) |
| Texture Resolution | High |
| Shadow Resolution | High |
| Framerate | 120 fps (Materia's cap overrides it) |
| Characters Displayed | 10 |
| HDR settings | leave them at their defaults |

## Limits

- 120 fps engine maximum. Exclusive fullscreen: DX11 only.
- Shadows break above a 4096 px render size (e.g. 5120x2880 with DLAA). Materia warns.
- The in-game menu stops at 2160p: use Resolution override for 5K or ultrawide (ultrawide also needs FF7RemakeFix).

## Check that it works

Tools shows what the loader did at the last start. Anti-placebo test (Tools): the next start locks to 30 fps and blurs, proving settings reach the game. Log: ff7r_loader.log in the game folder, or `%LOCALAPPDATA%\FF7R Loader`.

## Troubleshooting

- Won't start after adding a mod: Disable that mod (Mods tab), or pick Game default and Apply.
- DLSS 5 does nothing: DX12 with RenoDX's Discord build, nvngx_dlssnr.dll in NVIDIA files, driver 616.64+, and Neural Rendering ticked in RenoDX.
- Settings change nothing: Apply again (Materia replaces FFVIIHook and old version.dll copies), then run the anti-placebo test. No ff7r_loader.log after a start = the loader did not run.
- After a game update: the loader checks every place it changes in the game and leaves off any feature it can't match safely; Materia tells you at its next start. If the game then fails to start, the start after that runs without the loader's features (safe mode) until you update Materia or press Apply. Experimental, Settings, Fixes, After a game update: backup patterns can bring features back before Materia is updated.
- What Materia changed: `materia\materia.log` in the game folder. Replaced files: `materia\backup`.
- Asking for help: Tools, Copy report, paste it.

## Undo

- **Disable** (Mods tab): one mod out; what it replaced goes back.
- **Restore vanilla** (Options): every mod and the loader out of the game; other mods' files go to `materia\set-aside`. `Luma\Luma.toml` (Luma's settings) stays, so Apply brings your Luma back as it was. Materia, your settings and Mods stay. Apply puts everything back. Saves stay.
- **Uninstall** (Options, Uninstall, or `Materia.exe --uninstall`): undoes every Materia change, then deletes Materia's own files. Choose: keep my settings (copied to the settings copy folder or one you pick), or delete everything (also the settings copy). Your mod downloads stay unless you choose to send them to the Recycle Bin; from a Mods folder you picked, only the mods' own folders go. It offers to turn a DLSS indicator that is on in every game off and move a moved shader cache back. Close the game first.
- **Back up settings** (Options, Back up settings): copies Materia.ini, ff7r_loader.ini and ff7_cvars_user.txt to a folder. Restore puts them back (a settings copy works too).

## Settings copy

Off by default. Options, Settings copy: keep a copy in `%APPDATA%\Materia Settings` or a folder you choose. It is updated on every save (not logs). A new Materia offers to restore it on first start; for another folder use Options, Restore settings.

## Updates

At most once a day, a few seconds after it starts, Materia asks GitHub for the newest version number. With a newer one, Check for updates on the Setup tab turns solid and reads "Update to" with its number; offline, nothing happens. GitHub sees your IP address, as with any website. Turn it off with About, Check at startup. It never downloads anything by itself.

Check for updates, at the bottom of the Setup tab (on About in 4.17.3 and older), looks right away. If there is a newer version you see its notes: Install update downloads it, checks its SHA-256, backs up your settings (`Data\settings.pre-update.*`), replaces Materia's files and restarts. Your settings and Mods folder stay. On any failure the old version is put back. Updates come from github.com/EeK9X/Materia; no account needed.

About, Send feedback opens a GitHub issue with your Materia and Windows versions filled in; nothing is sent until you submit it there.

## Files

- **Materia folder:** Materia.exe, version.dll (FF7R Loader), `Mods\<mod>`, `Data\Materia.ini` (game folder, Mods folder, presets)
- **Settings copy:** only if you turn it on: `%APPDATA%\Materia Settings` or your folder
- **Game folder:** xinput1_3.dll (FF7R Loader), ff7r_loader.ini (settings), ff7_cvars*.txt (written by Apply; ff7_cvars_user.txt is yours), `materia\` (installed.txt, backup, ReShade settings per mode, materia.log). Your ReShade keys and screenshot settings follow you from mode to mode.
- **Engine.ini:** `Documents\My Games\FINAL FANTASY VII REMAKE\Saved\Config\WindowsNoEditor` (Materia's blocks are marked)

## License

Materia and FF7R Loader: Copyright (c) 2026 EeK9X, free software under the GNU General Public License v3 (LICENSE.txt, or gnu.org/licenses/gpl-3.0). No warranty. Source: github.com/EeK9X/Materia. Licenses of the code it includes: THIRD-PARTY-NOTICES.txt.

Not affiliated with Square Enix.
