//! Starting the game, Windows HDR, and what the loader's log says about the last start.

use std::time::Duration;

use appkit::sys::{self, Wide};
use windows::Win32::Devices::Display::*;
use windows::Win32::Foundation::*;
use windows::Win32::System::SystemInformation::GetSystemTimeAsFileTime;
use windows::Win32::System::Threading::*;
use windows::Win32::UI::Input::KeyboardAndMouse::*;
use windows::Win32::UI::Shell::PathCompactPathExW;
use windows::core::w;

use crate::apply::loader_data;
use crate::core::*;
use crate::detect::{self, EPIC, LOADER_MARK, STEAM};
use crate::options::*;
use crate::util::*;

pub const HDR_RESTORE: &str = "--hdr-restore";

// ---- Windows HDR on the primary display ----

/// Windows 11 24H2 and later can use advanced color without HDR, so the older flag can't tell. There the type 15 question
/// gives the color mode in use and type 16 switches HDR itself (wingdi.h, Windows SDK 10.0.26100). On older Windows
/// advanced color is HDR.
#[repr(C)]
#[derive(Default)]
struct ColorInfo2 {
    header: DISPLAYCONFIG_DEVICE_INFO_HEADER,
    /// Bit 4: HDR supported.
    flags: u32,
    encoding: u32,
    bits: u32,
    /// 0 SDR, 1 wide color, 2 HDR.
    mode: u32,
}
#[repr(C)]
struct SetHdr {
    header: DISPLAYCONFIG_DEVICE_INFO_HEADER,
    on: u32,
}
fn header<T>(kind: i32, p: &DISPLAYCONFIG_PATH_INFO) -> DISPLAYCONFIG_DEVICE_INFO_HEADER {
    DISPLAYCONFIG_DEVICE_INFO_HEADER {
        r#type: DISPLAYCONFIG_DEVICE_INFO_TYPE(kind),
        size: size_of::<T>() as u32,
        adapterId: p.targetInfo.adapterId,
        id: p.targetInfo.id,
    }
}
/// The display whose desktop starts at 0,0, or the only one.
fn primary_display() -> Option<DISPLAYCONFIG_PATH_INFO> {
    let (mut np, mut nm) = (0, 0);
    // SAFETY: the lists have the lengths Windows asked for, and only the entries it filled are read.
    unsafe {
        GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &mut np, &mut nm).ok().ok()?;
        let mut paths = vec![DISPLAYCONFIG_PATH_INFO::default(); np as usize];
        let mut modes = vec![DISPLAYCONFIG_MODE_INFO::default(); nm as usize];
        QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &mut np, paths.as_mut_ptr(), &mut nm, modes.as_mut_ptr(), None)
            .ok()
            .ok()?;
        paths.truncate(np as usize);
        modes.truncate(nm as usize);
        let first = |p: &DISPLAYCONFIG_PATH_INFO| {
            modes.get(p.sourceInfo.Anonymous.modeInfoIdx as usize).is_some_and(|m| {
                m.infoType == DISPLAYCONFIG_MODE_INFO_TYPE_SOURCE
                    && (m.Anonymous.sourceMode.position.x, m.Anonymous.sourceMode.position.y) == (0, 0)
            })
        };
        paths.iter().find(|p| paths.len() == 1 || first(p)).copied()
    }
}
/// Whether HDR is on, and whether Windows answered in the new way. None: the display has no HDR.
fn hdr_state(p: &DISPLAYCONFIG_PATH_INFO) -> Option<(bool, bool)> {
    let mut i = ColorInfo2 { header: header::<ColorInfo2>(15, p), ..Default::default() };
    // SAFETY: both structures start with a header that says their size.
    unsafe {
        if DisplayConfigGetDeviceInfo(&mut i.header) == 0 {
            return (i.flags & 0x10 != 0).then_some((i.mode == 2, true));
        }
        type Old = DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO;
        let kind = DISPLAYCONFIG_DEVICE_INFO_GET_ADVANCED_COLOR_INFO.0;
        let mut c = Old { header: header::<Old>(kind, p), ..Default::default() };
        let r = DisplayConfigGetDeviceInfo(&mut c.header);
        let v = c.Anonymous.value; // bit 0: supported, bit 1: on
        (r == 0 && v & 1 != 0).then_some((v & 2 != 0, false))
    }
}
/// Some(true): switched now. Some(false): it was so already. None: this display has no HDR, or it couldn't be switched.
pub fn set_windows_hdr(on: bool) -> Option<bool> {
    let p = primary_display()?;
    let (now, new_way) = hdr_state(&p)?;
    if now == on {
        return Some(false);
    }
    // The display takes a moment.
    let switched = || {
        (0..20).any(|_| {
            std::thread::sleep(Duration::from_millis(250));
            hdr_state(&p).is_some_and(|s| s.0 == on)
        })
    };
    // SAFETY: both structures start with a header that says their size.
    unsafe {
        if new_way {
            DisplayConfigSetDeviceInfo(&SetHdr { header: header::<SetHdr>(16, &p), on: on.into() }.header);
        } else {
            type Old = DISPLAYCONFIG_SET_ADVANCED_COLOR_STATE;
            let kind = DISPLAYCONFIG_DEVICE_INFO_SET_ADVANCED_COLOR_STATE.0;
            let mut s = Old { header: header::<Old>(kind, &p), ..Default::default() };
            s.Anonymous.value = on.into();
            DisplayConfigSetDeviceInfo(&s.header);
        }
    }
    if !switched() {
        press_win_alt_b();
        if !switched() {
            return None;
        }
    }
    std::thread::sleep(Duration::from_secs(1));
    Some(true)
}
/// Windows' own HDR shortcut (needs Xbox Game Bar): the last resort when the call is refused.
fn press_win_alt_b() {
    let keys = [VK_LWIN, VK_MENU, VK_B];
    let key = |k: &VIRTUAL_KEY, flags| INPUT {
        r#type: INPUT_KEYBOARD,
        Anonymous: INPUT_0 { ki: KEYBDINPUT { wVk: *k, dwFlags: flags, ..Default::default() } },
    };
    let down = keys.iter().map(|k| key(k, KEYBD_EVENT_FLAGS(0)));
    let input: Vec<INPUT> = down.chain(keys.iter().rev().map(|k| key(k, KEYEVENTF_KEYUP))).collect();
    // SAFETY: a list of valid structures and their size.
    unsafe { SendInput(&input, size_of::<INPUT>() as i32) };
}
/// `--hdr-restore`: started without a window when Materia turned HDR on for the game. Waits for the game to start (up to 5
/// minutes: Steam updates, shader compiling) and to close, then turns HDR off again.
pub fn hdr_restore_watch() {
    let Some(_one) = sys::SingleInstance::take("Local\\Materia-Rust.HdrRestore", 0) else { return };
    let mut pid = (0..150).find_map(|_| {
        let p = detect::game_pid();
        if p.is_none() {
            std::thread::sleep(Duration::from_secs(2));
        }
        p
    });
    while let Some(p) = pid {
        // SAFETY: a handle made here, closed after the wait.
        unsafe {
            match OpenProcess(PROCESS_SYNCHRONIZE, false, p) {
                Ok(h) => {
                    WaitForSingleObject(h, INFINITE);
                    _ = CloseHandle(h);
                }
                Err(_) => std::thread::sleep(Duration::from_secs(2)),
            }
        }
        // The game sometimes restarts itself.
        pid = (0..3).find_map(|_| {
            std::thread::sleep(Duration::from_secs(1));
            detect::game_pid()
        });
    }
    set_windows_hdr(false);
}
fn start_hdr_watch() -> bool {
    let exe = sys::exe_path();
    std::process::Command::new(exe).arg(HDR_RESTORE).spawn().is_ok()
}

fn log_line_after<'a>(log: &'a str, mark: &str) -> Option<&'a str> {
    log.rfind(mark).map(|i| log[i..].lines().next().unwrap_or_default())
}
fn has_flag(opts: &str, flags: [&str; 2]) -> bool {
    opts.split_whitespace().any(|w| flags.iter().any(|f| ieq(f, w)))
}

impl Core {
    // ---- start the game ----

    pub fn wants_hdr(&self) -> bool {
        self.picked("HDR") == 1
    }
    fn epic_url(&self) -> Option<String> {
        let root = no_slash(&self.sys.root);
        detect::epic_manifests().find_map(|m| {
            let get = |key| detect::quoted_value(&m, key, 0).map(|v| v.0).filter(|v| !v.is_empty());
            // Ids are letters and digits: nothing else goes into the address.
            let plain = |v: &String| v.bytes().all(|c| c.is_ascii_alphanumeric() || b"-_.".contains(&c));
            let id = |key| get(key).filter(plain);
            let loc = get("InstallLocation")?.replace('/', "\\");
            if !ieq(no_slash(&loc), root) {
                return None;
            }
            let (ns, id, app) = (id("CatalogNamespace")?, id("CatalogItemId")?, id("AppName")?);
            Some(format!("com.epicgames.launcher://apps/{ns}%3A{id}%3A{app}?action=launch&silent=true"))
        })
    }
    fn mode_flag(&self) -> &'static str {
        match self.stack {
            ST_DX11 => "-dx11",
            ST_OFF => "",
            _ => "-dx12",
        }
    }
    /// Starts the game through its store and says so. `hdr`: Windows HDR was turned on for it just now.
    pub fn launch(&self, hdr: bool) -> Result<String, String> {
        let mut note = String::new();
        if hdr {
            note += if start_hdr_watch() {
                " Windows HDR is on until the game closes."
            } else {
                " Windows HDR turned on (turn it off yourself after playing)."
            };
        }
        // The loader sets the renderer flag itself. The address has -dx11 only until a start has shown that the loader runs:
        // Steam asks to allow every argument in it.
        let (flag, _) = self.launch_flag();
        let steam = self.sys.store == STEAM;
        let url = match self.sys.store {
            STEAM if !flag.is_empty() => Some(format!("steam://run/1462040//{flag}/")),
            STEAM => Some("steam://rungameid/1462040".into()),
            EPIC => self.epic_url(),
            _ => None,
        };
        if steam && !flag.is_empty() {
            note += " Allow -dx11 in Steam once: later launches skip it.";
        }
        if let Some(c) = self.steam_conflict() {
            note += &format!(" {c}");
        }
        let (target, args) = match url {
            Some(u) => (u, ""),
            None => (format!("{}ff7remake.exe", self.sys.root), self.mode_flag()),
        };
        let started = match test_env("MATERIA_TEST_LINKS") {
            Some(_) => {
                crate::output::open(format!("{target} {args}").trim());
                true
            }
            None => detect::shell_open(&target, args, &self.sys.root, false),
        };
        if !started {
            return Err(format!("Could not start the game: {target}"));
        }
        // Looked at in the next start: did the loader run?
        self.put("Configurator", "LastLaunch", &now().to_string());
        Ok(format!("Starting the game through {}...{note}", self.sys.store))
    }
    /// The flag for the store's address, and why. DX12 modes need none: without the loader the game starts in DX12 anyway.
    pub fn launch_flag(&self) -> (&'static str, &'static str) {
        if self.stack != ST_DX11 {
            return ("", "not needed for this mode");
        }
        if self.steam_conflict().is_some() {
            return ("-dx11", "Steam's launch options conflict");
        }
        if self.sys.store == STEAM && has_flag(&steam_options(), ["-dx11", "-d3d11"]) {
            return ("", "already in Steam's launch options");
        }
        match self.loader_doubt() {
            Some(why) => ("-dx11", why),
            None => ("", "loader confirmed at the last start"),
        }
    }
    /// A renderer flag in Steam's launch options that fights the chosen mode when the loader doesn't run.
    pub fn steam_conflict(&self) -> Option<String> {
        if self.sys.store != STEAM || self.mode_flag().is_empty() {
            return None;
        }
        let o = steam_options();
        let wrong = if self.stack == ST_DX11 { ["-dx12", "-d3d12"] } else { ["-dx11", "-d3d11"] };
        has_flag(&o, wrong)
            .then(|| format!("Steam's launch options have {}: clear them (Materia sets the mode).", wrong[0]))
    }

    // ---- the loader's log ----

    /// In the game folder, or in the user's folder when the loader can't write there: the newer one.
    pub fn log_path(&self) -> String {
        let (a, b) = (self.in_game("ff7r_loader.log"), format!("{}ff7r_loader.log", loader_data()));
        let time = |p: &str| stat(p).map(|s| s.time);
        if time(&b) > time(&a) { b } else { a }
    }
    fn last_launch(&self) -> u64 {
        self.cfg("LastLaunch").parse().unwrap_or(0)
    }
    /// Why it isn't sure that the installed loader sets the renderer flag. None: the last start showed it.
    fn loader_doubt(&self) -> Option<&'static str> {
        let lv = self.installed_loader();
        if matches!(lv.as_str(), "" | "other") {
            return Some("loader not installed");
        }
        let mine = detect::loader_version(&self.own_loader());
        if !matches!(mine.as_str(), "" | "other") && mine != lv {
            return Some("loader not installed yet (press Apply)");
        }
        let p = self.log_path();
        let (Some((log, _)), Some(s)) = (read_text(&p), stat(&p)) else { return Some("no loader log yet") };
        let t = self.last_launch();
        if detect::version_after(log.as_bytes(), LOADER_MARK) != Some(lv) {
            Some("loader updated since the last start")
        } else if !log.contains("launch flag forced") {
            Some("loader didn't set the flag at the last start")
        } else if t != 0 && s.time < t {
            Some("the last launch didn't load the loader")
        } else {
            None
        }
    }
    /// Materia started the game and the loader wrote no log afterwards: Windows didn't load it.
    pub fn loader_missed(&self) -> bool {
        let t = self.last_launch();
        if t == 0 || !self.loader_ready() || detect::game_running() || now().saturating_sub(t) < 600_000_000 {
            return false; // under a minute: still starting
        }
        stat(&self.log_path()).is_none_or(|s| s.time < t)
    }
    /// What the last start says about a game version this Materia doesn't know. A log of another game build or loader than
    /// the ones there now is out of date.
    pub fn loader_note(&self) -> String {
        let note = || {
            let (log, _) = read_text(&self.log_path())?;
            let sum = log_line_after(&log, "summary: build=")?;
            let tds = log.split_once("TimeDateStamp 0x")?.1;
            let hex = tds.split(|c: char| !c.is_ascii_hexdigit()).next()?;
            if u32::from_str_radix(hex, 16).ok()? != self.sys.tds
                || detect::version_after(log.as_bytes(), LOADER_MARK)? != self.installed_loader()
            {
                return None;
            }
            let num = |key: &str| sum.split_once(key).map_or(0, |(_, r)| leading_number(r));
            if num(" safe=") != 0 {
                return self.loader_state_files().iter().any(|f| is_file(f)).then(|| {
                    "The game failed to start with the loader (game update?), so the loader's features are off. Check for \
                     updates (About) or Apply to retry."
                        .to_string()
                });
            }
            let off = num(" off=") as usize;
            if off == 0 || !sum.contains("build=unlisted") {
                return None;
            }
            Some(format!(
                "Materia doesn't know this game version (game update?): {off} loader feature{} off. Check for updates (About){}",
                if off == 1 { " is" } else { "s are" },
                if num(" held=") != 0 { ", or try After a game update (Fixes)." } else { "." }
            ))
        };
        note().unwrap_or_default()
    }
    /// The parts of the log that matter, for the report.
    pub fn log_report(&self) -> String {
        const KEYS: [&str; 27] = [
            "FF7R Loader",
            "stack:",
            "mods:",
            "cpu:",
            "DevConsole ..",
            "ConsoleBlocksInput ..",
            "LooseFiles (",
            "KeepIniResolution ..",
            "MaxFPSIniPriority ..",
            "ExclusiveFullscreen ..",
            "console manager",
            "cvars:",
            "FOV ....",
            "WARNING",
            "note:",
            "FATAL",
            "MISMATCH",
            "[miss]",
            "exit-guard",
            "KeepIniResolution: ",
            "dev console:",
            "SAFE MODE",
            "patch guard",
            "summary:",
            "window:",
            "menu:",
            "panic",
        ];
        let p = self.log_path();
        let Some((log, _)) = read_text(&p) else {
            return "No ff7r_loader.log yet. Start the game once with FF7R Loader installed; this box then shows what the loader \
                    did."
                .into();
        };
        let mut out = format!("Last game start: {}\r\n", local_time(stat(&p).map_or(0, |s| s.time)));
        let shown =
            log.lines()
                .map(|l| {
                    if l.starts_with('[') && l.as_bytes().get(9) == Some(&b']') { l.get(11..).unwrap_or("") } else { l }
                })
                .filter(|l| (l.starts_with("sig ") && !l.contains("found  RVA")) || KEYS.iter().any(|k| l.contains(k)));
        for l in shown.take(80) {
            out += &format!("{l}\r\n");
        }
        out
    }
    pub fn sys_text(&self) -> String {
        let s = &self.sys;
        let game = if s.build.contains(s.store) { s.build.clone() } else { format!("{}, {}", s.store, s.build) };
        let cpu = detect::cpu();
        format!(
            "Game: {game}\r\nFolder: {}\r\nGPU: {}\r\nCPU: {}{}",
            compact_path(&self.game, 64),
            self.gpu_text(),
            if cpu.name.is_empty() { "unknown" } else { &cpu.name },
            if cpu.vcache { " (two cache dies: the X3D affinity fix applies)" } else { "" }
        )
    }
    pub fn full_report(&self) -> String {
        let text = format!(
            "Materia (Rust preview) {VERSION}\r\n{}\r\nSelected mode: {}\r\n\r\n{}\r\n{}",
            self.sys_text(),
            STACKS[self.stack].label,
            self.mods_text(),
            self.log_report()
        );
        short_folders(&text, &std::env::var("USERPROFILE").unwrap_or_default())
    }
    pub fn fix_ini(&self) -> Option<String> {
        ["", "scripts\\", "plugins\\"]
            .iter()
            .map(|d| self.in_game(&format!("{d}FF7RemakeFix.ini")))
            .find(|p| is_file(p))
    }
}
/// Shortens the user's own folder in a text that is made to be shared.
fn short_folders(text: &str, profile: &str) -> String {
    if profile.len() < 4 {
        return text.into();
    }
    let (low, find) = (text.to_ascii_lowercase(), profile.to_ascii_lowercase());
    let (mut out, mut at) = (String::new(), 0);
    while let Some(i) = low[at..].find(&find) {
        out += &text[at..at + i];
        out += "%USERPROFILE%";
        at += i + find.len();
    }
    out + &text[at..]
}
/// Steam's own launch options for the game, from the account used last.
pub fn steam_options() -> String {
    let find = || {
        let ud = format!("{}userdata\\", detect::steam_folder()?);
        let files = list_dir(&ud).into_iter().map(|id| format!("{ud}{id}\\config\\localconfig.vdf"));
        let (_, newest) = files.filter_map(|f| Some((stat(&f)?.time, f))).max()?;
        launch_options(&read_text(&newest)?.0)
    };
    find().unwrap_or_default()
}
fn launch_options(vdf: &str) -> Option<String> {
    let key = "\"1462040\"";
    let mut at = 0;
    while let Some(i) = vdf[at..].find(key) {
        at += i + key.len();
        let body = vdf[at..].trim_start();
        if !body.starts_with('{') {
            continue;
        }
        // To the end of this app's block; braces inside quotes don't count.
        let (mut depth, mut quoted, mut skip) = (0, false, false);
        let end = body.char_indices().find(|&(_, c)| {
            match c {
                _ if skip => skip = false,
                '\\' if quoted => skip = true,
                '"' => quoted = !quoted,
                '{' if !quoted => depth += 1,
                '}' if !quoted => depth -= 1,
                _ => {}
            }
            depth == 0
        });
        let block = &body[..end.map_or(body.len(), |e| e.0)];
        if let Some((v, _)) = detect::quoted_value(block, "LaunchOptions", 0) {
            return Some(v);
        }
    }
    None
}
/// Now, as a Windows file time.
fn now() -> u64 {
    // SAFETY: no arguments.
    let t = unsafe { GetSystemTimeAsFileTime() };
    (t.dwHighDateTime as u64) << 32 | t.dwLowDateTime as u64
}
fn local_time(t: u64) -> String {
    use windows::Win32::Storage::FileSystem::FileTimeToLocalFileTime;
    use windows::Win32::System::Time::FileTimeToSystemTime;
    let f = FILETIME { dwLowDateTime: t as u32, dwHighDateTime: (t >> 32) as u32 };
    let (mut l, mut s) = Default::default();
    // SAFETY: valid structures.
    unsafe {
        _ = FileTimeToLocalFileTime(&f, &mut l);
        _ = FileTimeToSystemTime(&l, &mut s);
    }
    format!("{:04}-{:02}-{:02} {:02}:{:02}", s.wYear, s.wMonth, s.wDay, s.wHour, s.wMinute)
}
/// A path with its middle left out when it is longer than this many letters.
pub fn compact_path(p: &str, chars: u32) -> String {
    let mut b = [0u16; 520];
    let w = Wide::new(p);
    // SAFETY: Windows gets the length of the buffer.
    let ok = unsafe { PathCompactPathExW(&mut b[..(chars as usize + 1).min(520)], w.p(), 0) };
    if ok.as_bool() { sys::from_wide(&b) } else { p.into() }
}
/// A new GitHub issue with Materia's and Windows' version filled in, and nothing else.
pub fn feedback_url() -> String {
    let body = format!(
        "**What happened, or what would you like?**\n\n\n**Steps to see it (for a bug)**\n\n\n---\nMateria {VERSION} (Rust \
         preview)\nWindows build {}\n",
        sys::windows_build()
    );
    let mut enc = String::new();
    for b in body.bytes() {
        match b {
            b'a'..=b'z' | b'A'..=b'Z' | b'0'..=b'9' | b'-' | b'.' | b'_' => enc.push(b as char),
            _ => enc += &format!("%{b:02X}"),
        }
    }
    format!("https://github.com/EeK9X/Materia/issues/new?body={enc}")
}
/// The game's window is open.
pub fn game_window() -> bool {
    // SAFETY: a constant class name.
    unsafe { windows::Win32::UI::WindowsAndMessaging::FindWindowW(w!("UnrealWindow"), None) }.is_ok()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn folders_are_short_in_a_report() {
        let t = r"Game: d:\profiles\somebody\Games\ Log: D:\Profiles\Somebody\AppData";
        let short = r"Game: %USERPROFILE%\Games\ Log: %USERPROFILE%\AppData";
        assert_eq!(short_folders(t, r"D:\Profiles\Somebody"), short);
        assert_eq!(short_folders(t, ""), t);
    }

    #[test]
    fn launch_options_of_this_game_only() {
        let v = r#""a" { "1462040" "x" "apps" { "10" { "LaunchOptions" "no" } "1462040" { "z" "}" "LaunchOptions" "-dx12 \"q\"" } } }"#;
        assert_eq!(launch_options(v).as_deref(), Some("-dx12 \"q\""));
        assert_eq!(launch_options(r#""1462040" { "a" { } } "LaunchOptions" "no""#), None);
        assert!(has_flag("-foo -DX12", ["-dx12", "-d3d12"]) && !has_flag("-dx12x", ["-dx12", "-d3d12"]));
    }

    #[test]
    fn hdr_is_asked_without_harm() {
        if let Some(p) = primary_display() {
            hdr_state(&p);
        }
    }

    #[test]
    fn the_feedback_address_names_only_versions() {
        let u = feedback_url();
        assert!(u.contains("Windows%20build%20") && !u.contains(' ') && u.is_ascii());
    }
}
