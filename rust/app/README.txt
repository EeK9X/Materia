Materia (Rust preview) @VERSION@
================================

Materia for FINAL FANTASY VII REMAKE INTERGRADE, rewritten in the Rust
programming language. It has the same graphics modes, presets, settings, mods
and tools as the normal Materia @BASE@, and its own FF7R Loader with the
in-game window.

This is a preview. Automated tests have run it, but nobody has tried it on a
real PC or in the real game yet. Keep your normal Materia.

Try it
  1. Unzip this folder somewhere permanent, for example D:\Materia-Rust. Don't
     put it inside the game or inside your normal Materia folder.
  2. Only one of the two versions can be in the game at a time. In the normal
     Materia open Options and click Uninstall. Choose "keep my settings" if you
     want to go back later. Until then the preview opens, but it changes
     nothing in your game.
  3. Double-click Materia-Rust.exe. It finds the game.
  4. Pick a graphics mode on Setup, get its mods on the Mods tab, then click
     Apply and play.
  The first start offers to read the settings that the normal Materia kept, or
  those of a folder named Materia beside this one. It only reads them. For any
  other folder or a backup use Options, Restore settings.

First run on Windows
  The app isn't code-signed yet. If Windows shows "Windows protected your PC",
  click "More info", then "Run anyway". Smart App Control has no such button:
  while it is on, it blocks the app.

Administrator rights
  Materia runs without them. Windows asks only when you
  - change a game in a protected folder, such as Program Files,
  - show NVIDIA's DLSS indicator in every game, or
  - raise SCSKiller's cache limit.
  If you say No, everything else still works. Materia installs no service or
  driver and never starts with Windows.

Mods
  Materia bundles no mods. On the Mods tab select one, click Download to open
  its page, then Install to pick the file you got. You can also drop the file
  on the window. Quick setup does what your graphics mode still needs. Files
  that weren't security-checked are named, and Materia asks before using them.

In the game
  Home opens ReShade with the Materia tab in it, where you change render
  scale, frame cap, field of view and more while you play. Materia also has a
  menu of its own that needs no ReShade: turn on "In-game menu (experimental)"
  under Settings, Fixes, and press End in the game. The field of view keys are
  F7, F8, F9 and F10.
  If a mod or the menu keeps the game from starting, pick Game default on Setup
  and click Apply.

What is different from the normal Materia
  - Its files in the game are in materia-rust. The normal version uses materia.
  - The window grows and shrinks with the text size.
  - A few setting names are shorter. What they do is the same.
  - It no longer takes over installs of FF7R Configurator 3.x or settings of
    Materia 4.3 to 4.7. Use the normal Materia for those.
  - The two versions never update to each other.

Updates
  When it starts, at most once a day, it asks GitHub for one small file with
  the newest preview's number. GitHub sees your IP address, as with any
  website. It never downloads or installs by itself. To stop it, turn off
  "Check for updates once a day" on the About tab.

Where things are
  This folder   the program, Mods and your settings in Data
  Game folder   xinput1_3.dll, ff7r_loader.ini, ff7_cvars*.txt, the mods you
                enabled, and materia-rust with the files they replaced and
                the log
  Engine.ini    a marked block in the game's own settings under Documents
  Outside these there is a copy of your settings only if you turn it on.

Going back
  Options, Restore vanilla takes the mods and the loader out of the game and
  leaves Materia here. Options, Uninstall also deletes Materia. It can keep
  your settings in a folder you pick, and it asks about your mod downloads.
  Close the game first. Don't just delete this folder: the files in the game
  would stay.

Copyright (c) 2026 EeK9X. Free software under the GNU General Public License
v3, see LICENSE.txt. No warranty. Source: github.com/EeK9X/Materia, branch rust.
THIRD-PARTY.txt lists the other software in it. Not affiliated with Square
Enix. The mods belong to their authors.
Support me on Ko-fi: ko-fi.com/eek9x
