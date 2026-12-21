Materia 4.14.1  -  FINAL FANTASY VII REMAKE INTERGRADE (Steam and Epic)

Settings, presets and a mod manager, with FF7R Loader (replaces FFVIIHook; goes into the game as xinput1_3.dll). Two setups:

  DX11 + Luma (recommended)    DLSS upscaling (TAA replaced), HDR. DLSS 5 and Frame Generation with OptiScaler.
  DX12 + Async Shader Compile  Fewer stutters. RenoDX: HDR, DLAA, Frame Generation. No DLSS upscaling.

Materia is portable: keep its folder anywhere (not inside the game). Its settings stay in that folder (Data).
Every change it makes can be undone, and Uninstall removes it completely.


START
1. Extract the zip to a folder of your own, for example D:\Materia.
2. Run Materia.exe from its folder. It finds the game. First start: one screen sets the settings copy, Mods folder and DLSS folder.
   - "Windows protected your PC": More info, Run anyway (the files aren't code-signed).
   - Game in Program Files: say Yes to restart as administrator.
3. Game launch options: leave them empty, or -dx11. Materia sets the mode itself. On the first DX11 launch Steam asks to allow -dx11; once the loader is confirmed, launches skip that. Remove FFVIIHook (Materia offers to) and UE4SS.
Coming from FF7R Configurator 3.x: say Yes when Materia offers to move the old files aside (to materia\old).


MODS
Each mod has a folder in Mods, named for it. For each one you want:
1. Mods tab: select it, press Mod page, download the file named under the list.
2. Press Add download and pick what you downloaded (zip, 7z, rar or a single file), or drop it or its unzipped
   folder on the window. Materia finds which mod it is and puts it in that mod's folder; an older download there
   moves to Mods\_replaced. 7z and rar need a recent Windows 11; otherwise extract them first and add the folder.
3. Say Yes to Install (or press Install later).
Delete old downloads (Mods tab, shown while Mods\_replaced has files) sends those earlier downloads to the Recycle Bin.
Unzipping into the mod's folder yourself works too, in any layout. A file of a mod lying loose in Mods, or another
mod's download in a mod's folder, is shown on its row; Install moves it where it belongs.
The Needed column says when a mod isn't used beside another (Luma 3.x includes Streamline, for example; Apply
takes such a mod's files out of the game), and
Download says when a newer build exists elsewhere ("Newer: Luma 3.1 on Nexus").
Materia checks the folder first: files it recognizes are installed, anything else is left out and listed.
"Verified" means the file matches a build that was security-checked; anything else asks before installing.
A download you change later (a newer build) is asked about again on Apply; until then the installed one stays.
NVIDIA files count as verified when NVIDIA's signature is valid. Remove takes a mod out and puts back any file
it replaced. Mods of the other graphics mode wait and go in when you switch (Apply).
Keep your downloads between Materia versions: pick a folder outside Materia's (e.g. D:\Mod Library) on first start,
or later with Mods, Change Mods folder (it offers to move what's there). Any folder names work; Materia finds each
mod by its files (DLSS Sorter's SR/RR/FG output too).
DLSS folder: keep NVIDIA's DLSS files in one folder for all games (e.g. DLSS Sorter's output) and point Materia to it
on first start or with Mods, DLSS folder. DLSS updates then come from there.

  Mod                 Download                                                      Folder
  Async Shader        nexusmods.com/finalfantasy7remake/mods/2130, main file        Mods\Async
  ReShade Async PSO   RenoDX Discord (Ritsu), dxgi.dll; instead of Async Shader     Mods\AsyncPSO
  RenoDX              github.com/clshortfuse/renodx/wiki/Mods, FF7 Remake snapshot  Mods\RenoDX
                      (HDR only; DLAA, FG and DLSS 5 build: RenoDX Discord)
  Luma                nexusmods.com/finalfantasy7remake/mods/1974, main file (3.x)  Mods\Luma
                      (GitHub's Luma-Framework zip is the older ReShade line)
  OptiScaler          github.com/wilsjo2/OptiScaler-DLSSNR-PreSR-Multipass/releases  Mods\OptiScaler
                      (OptiScaler-NR-<version>.zip; its nvfp4 folder is optional)
  DLSS-NR (DLSS 5)    github.com/RankFTW/rhi-repo/releases, newest dlssnr release   Mods\DLSS-NR
  DLSS updates        github.com/NVIDIA/DLSS/releases (or any NVIDIA-signed copy)   Mods\DLSS
  DLSS 5 add-on       nexusmods.com/finalfantasy7remake/mods/2231, main file        Mods\DLSS5
  Streamline          github.com/NVIDIA-RTX/Streamline/releases, SDK zip            Mods\Streamline
  ReShade (optional)  reshade.me, setup "with full add-on support"; don't run it:    Mods\ReShade
                      Add download takes ReShade64.dll out of it
  FF7RemakeFix        codeberg.org/Lyall/FF7RemakeFix/releases                      Mods\FF7RemakeFix
  FOV Plus            nexusmods.com/finalfantasy7remake/mods/788                    Mods\FOVPlus
  SCSKiller           github.com/BlueHeisenberg/SCSKiller/releases, setup .exe      Mods\SCSKiller

Recommended setup (RTX): DX11 + Luma + OptiScaler + DLSS-NR, then SCSKiller (Compile shaders).
  Each mod does one job; shared files are installed once:
  Luma        Replaces TAA with DLSS (Super Resolution) and adds HDR. Two lines: GitHub (ReShade + add-on, DX11) and
              Nexus 1974 3.x (standalone, no ReShade; also DX12, frame generation, a stutter fix, AO choices). With 3.x
              Materia leaves OptiScaler and the DLSS 5 add-on out (both need dxgi.dll or ReShade) and does not write its
              settings: Luma's own menu (Insert key) wins, so Materia's Bloom, Vignette and DLSS model settings are grayed
              out while it is in use. Streamline stays out too (3.x brings its own), and DLSS updates go into Luma\Bin,
              where 3.x loads them. Performance > Luma renderer (experimental) starts it on DX12. DX12 Luma has not
              beaten RenoDX DLAA in speed so far, so DX11 stays the default.
  OptiScaler  DX11 only. Takes Luma's DLSS and adds DLSS 5 and Frame Generation. Insert opens its menu. Materia sets DLSS as
              its upscaler, loads ReShade through it and turns its update check off. Its engine.ini is not used.
  DLSS-NR     The DLSS 5 model, nvngx_dlssnr.dll, used by OptiScaler and the DLSS 5 add-on. RHI releases
              (github.com/RankFTW/rhi-repo). RTX 20-40: the patched one. RTX 50: the normal one.
  DLSS        Newer DLSS files: nvngx_dlss.dll (SR), nvngx_dlssg.dll (FG), nvngx_dlssnr.dll (DLSS 5).
              Keep one subfolder per version if you like. The newest version is always used, from any mod;
              to go back, delete the newer one and Apply. Setup and Tools show the versions in use.
  ReShade     Included with Luma. One copy serves every add-on: dxgi.dll, or ReShade64.dll with OptiScaler.
              Mods\ReShade is only for a newer ReShade (add-on version).
Other DLSS 5 route: the DLSS 5 add-on (Nexus 2231, F6 toggles it) with Streamline. It stays out while OptiScaler
  is installed. Streamline: unzip NVIDIA's SDK as it is (Materia takes bin\x64), or the 2.13 set from the Discord.
DX12: RenoDX gives DLAA (native resolution), Frame Generation and DLSS 5 with Streamline and DLSS-NR.
DLSS render scale (Display): DLAA 100, Quality 67, Balanced 58, Performance 50, Ultra Performance 33, or Custom
  (33-67%, or 100). The scale is fixed, so it never drops under load; "Game default" lets the game lower it.
  The Materia tab in game shows the scale actually used ("Rendering: 67%"). A change there applies within a second.
DLSS model (Display): Auto (K; M at Performance; L at Ultra Performance), or a letter. L and M need DLSS 310.5+.
  Materia sets it in Luma (ReShade.ini [Luma]) and OptiScaler. Letters newer DLLs add (N, O) are listed already.
OptiScaler: Materia runs its DLSS through D3D12 in DX11 (needed for its frame generation and DLSS 5) and sets
  Frame generation (Display): Off, 2x, 3x or 4x.
  Settings you save in OptiScaler's menu stay; the ones Materia sets (upscaler, DLSS model, frame generation) follow Materia.
DLSS indicator (Tools): NVIDIA's on-screen label with the DLSS version, preset and real render size. Asks for admin.
SCSKiller: precompiles shaders, DX11 and DX12. Tools, Shaders: Compile shaders, Shader cache, Frame times.
  Portable SCSKiller works too: pick its SCSKiller.exe once. Materia never touches its recorder files.
  While its recorder is on it uses d3d12.dll, so Async Shader Compile waits. ReShade Async PSO works beside it.
ReShade Async PSO (DX12): a ReShade build that compiles shaders in the background, in place of Async Shader Compile.
  One or the other: turning one on turns the other off. Materia turns its update check off (it would offer ReShade
  builds without the async part).
  Shaders go to the GPU driver's cache (NVIDIA: %LOCALAPPDATA%\NVIDIA\DXCache), shared by all games.
  Shader cache... moves it to another folder (a link stays in its place) or back, and raises its size limit.
Mods stay installed when Materia runs without them (another folder, Mods moved). Turn a mod off to remove it.


SETTINGS
Presets: Vanilla + fixes, Recommended (high-end, the default). A preset fills every settings page.
Any change makes the preset Custom. Save as preset (Setup) keeps it under your name, with the graphics mode;
saved presets are in Materia.ini. Picking Custom again brings back your last changes.
Rename and Delete (next to Save as preset) change your saved presets. Built-in presets stay.
Text size (Options): a slider with 5 stops, 70% to 150%. A wider window makes everything larger; Materia opens at the default size again.
Pages too tall for the window scroll (mouse wheel, Page Up/Down).
"(preset)" marks the preset's value. A changed setting turns amber with a dot and gets a reset button. Apply saves.
In game     Home opens ReShade; the Materia tab changes render scale, frame cap, FOV and more while you play.
            Changes are saved for Materia. "After restart" ones apply at the next start. Needs ReShade (Luma, or
            RenoDX in DX12: install RenoDX first).
Own menu    Fixes, "Materia menu in game (experimental)", off by default, DX11 mode only. Opens the same pages with a
            key (End; change it under "Menu key") without ReShade. Mouse and keyboard go to the menu while it is open;
            the gamepad still plays the game. It closes when ReShade's overlay opens. If Luma's own menu (Insert) is open,
            the key waits. Turn it off if the game crashes or the key clashes.
Frame rate  The engine maxes out at 120. With G-Sync/FreeSync: 120 for 144 Hz+, 116 for 120 Hz, V-Sync on.
HDR         Display page, HDR (Windows): On at launch turns Windows HDR on when you use Apply and launch, and off
            when the game closes. HDR settings in the game, Luma and RenoDX stay at their defaults.
FOV         Display page, Field of view: gameplay only, cutscenes keep theirs (game: 55). In game: F7 / F8
            adjust (saved), F9 back to the game's FOV (F7/F8 step on from it), F10 recommended 90 and back. Change the keys under FOV keys.
            Don't combine with FOV Plus.
In-game     Quality, In-game options: Set recommended writes the game's Graphics options on Apply (HDR ones are
            left alone; backup: ff7remakedevice.sav.ff7r-backup).
Vignette    Image page: Off removes it completely (the game's and Luma's). Chromatic aberration Off too.
Theme       Options: Dark (default), Light or Match Windows.


LIMITS
- 120 fps engine maximum. Exclusive fullscreen: DX11 only.
- Shadows break above a 4096 px render size (e.g. 5120x2880 with DLAA). Materia warns.
- The in-game menu stops at 2160p: use Resolution override for 5K or ultrawide (ultrawide also needs FF7RemakeFix).


CHECK THAT IT WORKS
Tools shows what the loader did at the last start. Anti-placebo test (Tools): the next start locks to 30 fps and
blurs, proving settings reach the game. Log: ff7r_loader.log in the game folder, or %LOCALAPPDATA%\FF7R Loader.


TROUBLESHOOTING
- Won't start after adding a mod: Remove that mod (Mods tab), or pick Game default and Apply.
- DLSS 5 does nothing: DLSS-NR installed? OptiScaler: Insert, Neural Rendering on. Add-on: F6. RenoDX: tick Neural Rendering.
- Settings change nothing: Apply again (Materia replaces FFVIIHook and old version.dll copies), then run the
  anti-placebo test. No ff7r_loader.log after a start = the loader did not run.
- After a game update: the loader checks every place it changes in the game and leaves off any feature it can't
  match safely; Materia tells you at its next start. If the game then fails to start, the start after that runs
  without the loader's features (safe mode) until you update Materia or press Apply. Experimental, Settings, Fixes,
  After a game update: backup patterns can bring features back before Materia is updated.
- What Materia changed: materia\materia.log in the game folder. Replaced files: materia\backup.
- Asking for help: Tools, Copy report, paste it.


UNDO
Remove (Mods tab)    One mod out; what it replaced goes back.
Restore vanilla      Every mod and the loader out of the game; other mods' files go to materia\set-aside.
(Options)            Materia, your settings and Mods stay. Apply puts everything back. Saves stay.
Uninstall            Options, Uninstall (or Materia.exe --uninstall). Undoes every Materia change, then deletes
                     Materia's own files. Choose: keep my settings (copied to the settings copy folder or one you
                     pick), or delete everything (also the settings copy). Your mod downloads stay unless you
                     choose to delete them. It offers to turn the DLSS indicator off and move a moved shader
                     cache back. Close the game first.
Back up settings     Options, Back up settings: copies Materia.ini, ff7r_loader.ini and ff7_cvars_user.txt to a folder. Restore
                     puts them back (a settings copy works too).


SETTINGS COPY
Off by default. Options, Settings copy: keep a copy in %APPDATA%\Materia Settings or a folder you choose. It is
updated on every save (not logs). A new Materia offers to restore it on first start; for
another folder use Options, Restore settings. Coming from Materia 4.3-4.7: say Yes when Materia offers to move the settings
from %LOCALAPPDATA%\Materia into its folder.


UPDATES
Materia never checks on its own. About: Check for updates. If there is a newer version you see
its notes: Install update downloads it, checks its SHA-256, backs up your settings (Data\settings.pre-update.*),
replaces Materia's files and restarts. Your settings and Mods folder stay. On any failure the old version
is put back. Updates come from github.com/EeK9X/Materia; no account needed.


FILES
Materia folder   Materia.exe, version.dll (FF7R Loader), Mods\<mod>, Data\Materia.ini (game folder, Mods folder,
                 presets)
Settings copy    Only if you turn it on: %APPDATA%\Materia Settings or your folder
Game folder      xinput1_3.dll (FF7R Loader), ff7r_loader.ini (settings), ff7_cvars*.txt (written by Apply; ff7_cvars_user.txt is
                 yours), materia\ (installed.txt, backup, ReShade settings per mode, materia.log).
                 Your ReShade keys and screenshot settings follow you from mode to mode.
Engine.ini       Documents\My Games\FINAL FANTASY VII REMAKE\Saved\Config\WindowsNoEditor (Materia's blocks are marked)


LICENSE
Materia and FF7R Loader: Copyright (c) 2026 EeK9X, free software under the GNU General Public License v3
(LICENSE.txt, or gnu.org/licenses/gpl-3.0). No warranty. Source: github.com/EeK9X/Materia
Includes MinHook (BSD 2-Clause), ReShade add-on headers (BSD 3-Clause) and Dear ImGui (MIT).
Not affiliated with Square Enix. Mods named here belong to their authors; Materia links to them and bundles none.
