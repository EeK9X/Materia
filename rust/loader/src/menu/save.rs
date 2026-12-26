//! Saves a choice the way Materia does: its label in ff7r_loader.ini, and its lines in this mode's CVar file.

use super::dxgi;
use crate::config::ini;
use crate::options::{Choice, OPTS, Opt, opt_index};
use crate::stack::Stack;
use crate::win::G;
use crate::{cvars, fov, logln};
use std::io::{self, ErrorKind, Write};
use std::path::Path;
use windows::Win32::System::LibraryLoader::GetModuleHandleW;
use windows::core::w;

const LARGEST_FILE: usize = 4 << 20;

/// A choice's lines with Materia's placeholders filled in; `None` when only Materia can set it. `scale` in percent.
pub fn choice_lines(choice: &Choice, scale: i32) -> Option<String> {
    let lines = choice.lines;
    if lines.contains("{MODE}") || lines.contains("{CUSTOM}") {
        return None;
    }
    if lines.contains("{SCALE}") {
        return scale_lines(scale).map(|s| lines.replace("{SCALE}", &s));
    }
    if lines.contains("{AUTOPOOL}") {
        return auto_pool(video_memory()).map(|mb| lines.replace("{AUTOPOOL}", &mb.to_string()));
    }
    Some(lines.to_string())
}

fn scale_lines(scale: i32) -> Option<String> {
    match scale {
        100 => Some(
            "r.DynamicRes.OperationMode 0\nr.DynamicRes.MinScreenPercentage 100\n\
             r.DynamicRes.MaxScreenPercentage 100\nr.ScreenPercentage 100\n"
                .into(),
        ),
        33..100 => Some(format!(
            "r.DynamicRes.OperationMode 2\nr.DynamicRes.PausingDenied 1\nr.DynamicRes.MinScreenPercentage {scale}\n\
             r.DynamicRes.MaxScreenPercentage {scale}\nr.DynamicRes.CPUBoundScreenPercentage {scale}\n\
             r.ScreenPercentage 100\n"
        )),
        _ => None,
    }
}

/// The same rule as Materia's Auto texture pool (MB): half the video memory, or all but 3.5 GB.
pub fn auto_pool(video_memory: u64) -> Option<u64> {
    let rest = video_memory.checked_sub(3584).filter(|&r| r > 0).unwrap_or(1024);
    let pool = (video_memory / 2).min(rest).clamp(1536, 12288) / 256 * 256;
    (video_memory > 0).then_some(pool)
}

/// The largest graphics card's memory in MB, 0 when unknown.
fn video_memory() -> u64 {
    // SAFETY: a NUL-terminated name; the game keeps its dxgi.dll loaded.
    unsafe { GetModuleHandleW(w!("dxgi.dll")) }.ok().and_then(dxgi::largest_card).unwrap_or(0)
}

/// Names and values of a choice's lines.
pub fn parse_lines(lines: &str) -> Vec<(String, String)> {
    cvars::parse(lines).into_iter().map(|l| (l.name.to_string(), l.value.to_string())).collect()
}

/// Every CVar that any choice of the option can write.
pub fn all_names(option: &Opt) -> Vec<String> {
    let mut names: Vec<String> = Vec::new();
    for choice in option.ch {
        let lines = match choice.lines {
            "{SCALE}" => scale_lines(50).unwrap_or_default(), // names all of them
            lines => lines.replace("{AUTOPOOL}", "0"),
        };
        for (name, _) in parse_lines(&lines) {
            if !names.iter().any(|n| n.eq_ignore_ascii_case(&name)) {
                names.push(name);
            }
        }
    }
    names
}

/// A CVar file with the option's block replaced: Materia's comment line for it and every line of its CVars go, the new
/// block comes at the end (none for a "Game default" choice). All other lines stay as they are, byte for byte.
pub fn rewrite(file: &[u8], option: &Opt, choice: &Choice, lines: &str) -> Vec<u8> {
    let converted;
    let file = match file {
        [0xFF, 0xFE, ..] | [0xFE, 0xFF, ..] => {
            converted = cvars::decode(file).into_bytes(); // Notepad's "Unicode": from here on UTF-8
            &converted
        }
        _ => file.strip_prefix(b"\xEF\xBB\xBF").unwrap_or(file),
    };
    let names = all_names(option);
    let tag = format!("; {}:", option.label);
    let mut out = Vec::with_capacity(file.len() + 512);
    for line in file.split_inclusive(|&b| b == b'\n') {
        let text = String::from_utf8_lossy(line);
        let ours =
            cvars::parse(&text).first().is_some_and(|line| names.iter().any(|n| n.eq_ignore_ascii_case(line.name)));
        if !ours && !line.starts_with(tag.as_bytes()) {
            out.extend_from_slice(line);
        }
    }
    if !out.is_empty() && !out.ends_with(b"\n") {
        out.extend_from_slice(b"\r\n");
    }
    if !lines.is_empty() {
        out.extend_from_slice(format!("{tag} {}\r\n", choice.label).as_bytes());
        for line in lines.lines().filter(|l| !l.is_empty()) {
            out.extend_from_slice(line.as_bytes());
            out.extend_from_slice(b"\r\n");
        }
    }
    out
}

/// Puts the option's block into a CVar file. A missing one starts as `base`. One that is there but can't be read is
/// never replaced: this option's lines would be all that is left in it.
pub fn update_file(path: &Path, base: impl FnOnce() -> String, option: &Opt, choice: &Choice, lines: &str) -> io::Result<()> {
    let old = match std::fs::metadata(path) {
        Ok(file) if file.len() > LARGEST_FILE as u64 => return Err(ErrorKind::FileTooLarge.into()),
        Ok(_) => std::fs::read(path)?,
        Err(e) if e.kind() == ErrorKind::NotFound => base().into_bytes(),
        Err(e) => return Err(e),
    };
    let new = rewrite(&old, option, choice, lines);
    let mut temporary = path.as_os_str().to_owned();
    temporary.push(".materia-tmp");
    let written = std::fs::File::create(&temporary)
        .and_then(|mut file| file.write_all(&new).and_then(|()| file.sync_all()))
        .and_then(|()| std::fs::rename(&temporary, path));
    if written.is_err() {
        let _ = std::fs::remove_file(&temporary);
    }
    written
}

/// Saves a choice for Materia and the next start, and sets it now when `live`. Returns what the window has to say.
pub fn commit(option: &'static Opt, choice: &'static Choice, scale: i32, live: bool, stack: Stack) -> String {
    let Some(lines) = choice_lines(choice, scale) else {
        let label = option.label.split(" (").next().unwrap_or(option.label);
        return format!("{label}: set this one in Materia.");
    };
    let mut note = "";
    if live {
        if !cvars::apply_live(&all_names(option), &parse_lines(&lines)) {
            note = "Game not ready: saved, applies at the next start.";
        } else if lines.contains("r.DynamicRes.OperationMode 2") {
            cvars::restart_dynamic_resolution();
        }
    }
    // The CVar file first: when that fails, Materia goes on showing the choice that is in it.
    let path = cvars::payload_path(stack);
    let saved = update_file(&path, || cvars::base_text(stack), option, choice, &lines);
    let saved = saved.map_err(|e| e.to_string()).and_then(|()| {
        let scale_too = !choice.lines.contains("{SCALE}") || set("Configurator", "RenderScale", &scale.to_string());
        (scale_too && set("Configurator", option.key, choice.label)).then_some(()).ok_or("ff7r_loader.ini".into())
    });
    let when = if live { "" } else { " (after restart)" };
    match saved {
        Ok(()) => {
            logln!("window: {} = {}{when}", option.key, choice.label);
            if cvars::test_profile_on() {
                note = "Saved. The test profile is on, so the next start ignores it.";
            }
        }
        Err(e) => {
            logln!("window: {} = {}{when} | SAVE FAILED: {e}", option.key, choice.label);
            note = NOT_SAVED;
        }
    }
    note.into()
}

const NOT_SAVED: &str = "Could not save to the game folder.";

fn set(section: &str, key: &str, value: &str) -> bool {
    ini().set(section, key, value)
}

/// Saves the FOV that is on screen, and Materia's choice for it when one matches.
pub fn commit_fov() -> String {
    let on = fov::is_live();
    let value = G(fov::value().into()).to_string();
    let mut ok = set("FOV", "Enabled", if on { "1" } else { "0" });
    ok &= set("FOV", "Value", &value);
    if let Some(option) = opt_index("FOV").and_then(|i| OPTS.get(i)) {
        let line = format!("FOV.Value={value}\n");
        let choice = if on { option.ch.iter().skip(1).find(|c| c.lines.contains(&line)) } else { option.ch.first() };
        if let Some(choice) = choice {
            ok &= set("Configurator", "FOV", choice.label);
        }
    }
    logln!("window: FOV {} {value}", if on { "on" } else { "off (game FOV)" });
    if ok { String::new() } else { NOT_SAVED.into() }
}
