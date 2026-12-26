# Threat model

What Materia protects, from whom, and what it leaves to others. Read it before changing updates, uninstall, downloads or anything that writes files.

## What must be protected
- The game's files. Every file Materia replaces is backed up first and goes back with Restore vanilla or Uninstall.
- The user's own files: mod downloads, saves, hand-made settings files, and anything else that lies in a folder Materia uses. Materia deletes only files it made or put there, and never follows a link out of a folder.
- Settings and presets. A write that fails or is cut short leaves the earlier file.
- The PC. Materia runs without administrator rights, except where the README says it asks for them.
- The app itself: an update must be the one EeK published, and a failed update leaves the old version working.

## Where outside input comes in
- `latest.json` and the update zip from this repository's `builds` branch. HTTPS only; the zip must match the SHA-256 in `latest.json` or nothing is installed.
- Mods the user downloads and picks: zip, 7z, rar, setup programs with a zip inside, folders. They are unpacked in a folder of their own; downloads with links in them are refused. Files Materia doesn't know are named, and it asks before using them.
- Files in the game folder and `Documents`: `Engine.ini`, the loader's settings, ReShade and Luma settings, the in-game settings file, and Materia's list of installed files. Other programs write some of these too. Paths in the list must stay inside the game folder.
- `Data\Materia.ini`, presets and the settings copy. Odd values fall back to defaults.
- Command line options, the same actions as the buttons.
- The loader reads its settings inside the game and changes only addresses it recognizes.

## What is trusted
- Windows, its own programs (Materia starts them by full path) and the user's Windows account.
- NVIDIA's signature on NVIDIA files.
- EeK's GitHub account and GitHub, which build and publish Materia.

## What Materia deliberately does not defend against
- **Someone, or a program, already running as the same Windows user or as administrator.** They can change everything Materia can, the game included.
- **A harmful mod the user chose to install.** A mod is a program that runs inside the game. "Verified" says the file is a build that was checked; for anything else Materia asks, and the user decides.
- **EeK's GitHub account being taken over.** The checksum comes from the same place as the zip, so it catches damaged or swapped downloads, not a thief with the account.
- **Other tools that change the same game files while Materia works.** Close them first.
- **Bans or damage in online games.** Materia is for one single-player game without anti-cheat.
