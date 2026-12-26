//! Settings and mod manager for FINAL FANTASY VII REMAKE INTERGRADE.
#![windows_subsystem = "windows"]

mod apply;
mod cli;
mod core;
mod detect;
mod game;
mod ini;
mod mods;
mod options;
mod output;
mod tools;
mod ui;
mod util;

use appkit::AppInfo;
use appkit::portable::{self, Hooks};
use appkit::theme::Mode;
use appkit::window;

pub static INFO: AppInfo = AppInfo {
    name: "Materia (Rust preview)",
    id: "Materia-Rust",
    version: core::VERSION,
    settings_file: "Materia.ini",
    data_files: &["checked.txt", "cli.log", "+ff7r_loader.ini", "+ff7_cvars_user.txt"],
    shipped: &[
        (mods::defs::LOADER_SHIPPED, ""),
        ("README.txt", "Materia (Rust preview)"),
        ("LICENSE.txt", "License of Materia (Rust preview)"),
        ("THIRD-PARTY.txt", "Third-party software in Materia (Rust preview)"),
    ],
    import_from: &["Materia"],
    update_repo: "EeK9X/Materia",
    update_branch: "rust-builds",
};
/// The settings files in the game folder that belong to the settings.
pub const GAME_SETTINGS: [&str; 2] = [output::LOADER_INI_NAME, output::USER_FILE_NAME];
/// Data\Materia.ini at the first start.
pub const NEW_SETTINGS: &str = "[Materia]\r\n";

/// On the About tab.
pub const PREVIEW: &str = "Materia rewritten in Rust, to compare with the normal Materia. So far only automatic tests have run it, not a real PC. It has its own settings and updates, and it leaves a game alone that the normal Materia manages.";

/// The look saved in the settings.
pub fn look(text: &str) -> (Mode, u32) {
    let get = |key| ini::get(text, "Materia", key).unwrap_or_default();
    (Mode::parse(get("Theme")).unwrap_or_default(), get("TextSize").parse().unwrap_or(100))
}
pub fn valid(text: &str) -> bool {
    text.lines().any(|l| l.trim().eq_ignore_ascii_case("[Materia]"))
}

fn main() {
    // Never a DLL from the game folder.
    // SAFETY: a constant.
    unsafe {
        use windows::Win32::System::LibraryLoader::*;
        _ = SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    }
    let first: Vec<String> = std::env::args_os().skip(1).take(2).map(|a| a.to_string_lossy().into_owned()).collect();
    match first.iter().map(String::as_str).collect::<Vec<_>>()[..] {
        [game::HDR_RESTORE, ..] => return game::hdr_restore_watch(),
        ["--dlss-indicator", v] => std::process::exit(i32::from(!tools::set_indicator(v))),
        _ => {}
    }
    let args = cli::Args::read();
    if args.no_window() {
        let home = util::folder(&util::text(appkit::sys::exe_path().parent().unwrap_or(std::path::Path::new(""))));
        std::process::exit(cli::run(&home, &args));
    }
    let Some(started) = portable::start(&INFO, Hooks { valid, look, revert: ui::revert }) else { return };
    window::run(&INFO, ui::OPTIONS, |host| {
        host.show();
        ui::Main::new(host, started, &args)
    });
}
