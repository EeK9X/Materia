# Materia in Rust, preview builds

This branch holds test builds of a version of Materia rewritten in Rust. It does what Materia 4.17.1 does. Automated tests pass, but nobody has tried it on a real PC or in the real game yet, so keep your normal Materia.

**[Download Materia-Rust-4.17.1-rust.2-portable.zip](https://github.com/EeK9X/Materia/raw/rust-builds/Materia-Rust-4.17.1-rust.2-portable.zip)**

## Try it

1. Only one of the two versions can be in the game at a time. In the normal Materia, open Options and click Uninstall. Keep your settings if you want to go back later.
2. Unzip the download somewhere permanent, outside the game's folder and your normal Materia's folder.
3. Start `Materia-Rust.exe`, pick a graphics mode, get its mods on the Mods tab and click Apply.

The app isn't code-signed yet. If Windows shows "Windows protected your PC", click "More info", then "Run anyway". Smart App Control blocks it while it is on.

## Remove it

Close the game, then click Uninstall on the Options tab. That takes its files out of the game and deletes the app. You can put the normal version back afterwards.

## About these files

Built from commit 78ac357 of the [`rust` branch](https://github.com/EeK9X/Materia/tree/rust/rust), where the list of what is the same and what changed is in `rust/PARITY.md`. The preview only looks for updates here, and the normal Materia never does. License: GPL-3.0. The other licenses are in the zip.
