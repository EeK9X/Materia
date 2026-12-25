//! Settings and mod manager for FINAL FANTASY VII REMAKE INTERGRADE.
#![windows_subsystem = "windows"]
#![allow(dead_code)]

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
mod util;

use appkit::AppInfo;

pub static INFO: AppInfo = AppInfo {
    name: "Materia (Rust preview)",
    id: "Materia-Rust",
    version: core::VERSION,
    settings_file: "Materia.ini",
    data_files: &["checked.txt", "cli.log", "+ff7r_loader.ini", "+ff7_cvars_user.txt"],
    shipped: &[
        (mods::defs::LOADER_SHIPPED, ""),
        ("README.txt", "Materia (Rust preview)"),
        ("LICENSE.txt", "GNU GENERAL PUBLIC LICENSE"),
        ("THIRD-PARTY.txt", "Third-party software in this app"),
    ],
    import_from: &["Materia"],
    update_repo: "EeK9X/Materia",
    update_branch: "rust-builds",
};
/// The settings files in the game folder that belong to the settings.
pub const GAME_SETTINGS: [&str; 2] = [output::LOADER_INI_NAME, output::USER_FILE_NAME];
/// Data\Materia.ini at the first start.
pub const NEW_SETTINGS: &str = "[Materia]\r\n";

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
}
