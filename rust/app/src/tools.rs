//! SCSKiller, the place of the graphics driver's shader cache, and NVIDIA's DLSS indicator.

use std::ffi::c_void;

use appkit::sys::{self, Wide};
use windows::Win32::Foundation::*;
use windows::Win32::Storage::FileSystem::*;
use windows::Win32::System::Diagnostics::ToolHelp::*;
use windows::Win32::System::IO::DeviceIoControl;
use windows::Win32::System::Ioctl::{FSCTL_GET_REPARSE_POINT, FSCTL_SET_REPARSE_POINT};
use windows::Win32::System::Registry::*;
use windows::Win32::System::SystemServices::IO_REPARSE_TAG_MOUNT_POINT;
use windows::Win32::System::Threading::WaitForSingleObject;
use windows::Win32::UI::Shell::*;
use windows::core::{PCWSTR, w};

use crate::core::*;
use crate::detect;
use crate::util::*;

pub const SCS_PAGE: &str = "https://github.com/BlueHeisenberg/SCSKiller/releases/latest";

impl Core {
    /// SCSKiller's folder, or "" when it isn't there. Its setup puts it under the user's local app data; a portable copy can
    /// be anywhere, so the user picks SCSKiller.exe once. Kept in Materia's own settings only: some of it runs as admin.
    pub fn scs_folder(&self) -> String {
        let saved = self.app_get("Materia", "SCSKillerFolder");
        let local = known(&FOLDERID_LocalAppData);
        let mut places = Vec::new();
        if !saved.is_empty() {
            places.push(with_slash(&saved));
        }
        if !local.is_empty() {
            places.extend(
                ["SCSKiller\\current\\", "SCSKiller\\", "Programs\\SCSKiller\\"].map(|d| format!("{local}{d}")),
            );
        }
        for d in places {
            // The portable zip has <folder>\current\cli.
            if is_file(&format!("{d}current\\cli\\scskiller.exe")) {
                return format!("{d}current\\");
            }
            if is_file(&format!("{d}cli\\scskiller.exe")) || is_file(&format!("{d}SCSKiller.exe")) {
                return d;
            }
        }
        String::new()
    }
    /// Runs SCSKiller's command line in a console that stays open. Ok(false): this copy has none, so its window opened.
    pub fn scs_run(&self, args: &str, admin: bool) -> Result<bool, String> {
        let d = self.scs_folder();
        let cli = format!("{d}cli\\scskiller.exe");
        if !is_file(&cli) {
            detect::shell_open(&format!("{d}SCSKiller.exe"), "", &d, false);
            return Ok(false);
        }
        let args = args.replace("{cli}", &format!("\"{cli}\""));
        if detect::shell_open(&system_file("cmd.exe"), &format!("/k \"title SCSKiller & {args}\""), &d, admin) {
            Ok(true)
        } else {
            Err("SCSKiller could not be started.".into())
        }
    }

    /// Moves every cache of the graphics driver into `dest` (a folder each), or back to its own place when `dest` is empty.
    /// The driver has no setting for the place, so a folder link stays where the cache was. After an error everything is
    /// as before.
    pub fn move_shader_cache(&self, dest: &str) -> Result<String, String> {
        if let Some(ms) = test_env("MATERIA_TEST_SLOW_CACHE_MS").and_then(|v| v.parse().ok()) {
            std::thread::sleep(std::time::Duration::from_millis(ms));
        }
        if scs_busy() {
            return Err("Close the game and SCSKiller first.".into());
        }
        let caches = shader_caches();
        if caches.is_empty() {
            return Err("No GPU shader cache found yet. Run the game once, then try again.".into());
        }
        let home = local_appdata();
        let mut done = 0;
        for c in &caches {
            // "NVIDIA DXCache"
            let name = c.path[home.len()..].replace('\\', " ");
            let to = if dest.is_empty() { with_slash(&c.path) } else { format!("{}{name}\\", with_slash(dest)) };
            if ieq(&full_path(&to), &full_path(&c.now)) {
                continue;
            }
            if !dest.is_empty() && (is_under(dest, &c.path) || is_under(dest, &c.now)) {
                return Err("Pick a folder outside the shader cache.".into());
            }
            let aside = format!("{}{ASIDE}", c.path);
            // Left by a move that was cut off.
            if is_link(&aside) {
                remove_dir(&aside);
            } else if exists(&aside) {
                _ = move_tree(&aside, &c.now);
                remove_dir(&aside);
            }
            // 1. The cache's name out of use. A plain folder can't be renamed while a program holds a file in it.
            if !rename(&c.path, &aside, MOVE_FILE_FLAGS(0)) {
                return Err(
                    "Windows is using the shader cache. Close programs that use the GPU (browsers, Discord, Steam, \
                            overlays), or sign out and back in, then try again."
                        .into(),
                );
            }
            let from = if c.moved { c.now.clone() } else { with_slash(&aside) };
            // 2. The files to their new place, then the cache's name to them.
            let moved = move_tree(&from, &to);
            let linked = moved.is_ok() && if dest.is_empty() { mkdirs(&c.path) } else { make_junction(&c.path, &to) };
            if !linked {
                _ = move_tree(&to, &from);
                if !dest.is_empty() {
                    remove_dir(&to);
                }
                if is_dir(&c.path) && !is_link(&c.path) {
                    remove_dir(&c.path); // only if empty
                }
                if !exists(&c.path) {
                    rename(&aside, &c.path, MOVE_FILE_FLAGS(0));
                }
                return Err(match moved {
                    Ok(()) => format!("Could not link {} to {to}.", c.path),
                    Err(bad) => format!("Could not move {bad}. Nothing was changed."),
                });
            }
            remove_dir(&aside); // the old link, or the emptied folder
            if c.moved {
                remove_dir(&c.now); // the place before, if empty
            }
            self.log(&format!("shader cache {} -> {to}", c.path));
            done += 1;
        }
        Ok(match (done, dest) {
            (0, _) => "The shader cache is already there.".into(),
            (_, "") => "Shader cache moved back to its default place.".into(),
            _ => format!("Shader cache moved to {}.", with_slash(dest)),
        })
    }

    // ---- NVIDIA's DLSS indicator: version, preset and real render size in a corner of the screen ----

    /// On in this game only: the loader shows it, nothing in Windows changes.
    pub fn indicator_here(&self) -> bool {
        self.ini.get("Features", "DLSSIndicator") == "1"
    }
    pub fn indicator_label(&self) -> &'static str {
        if indicator_everywhere() {
            "DLSS indicator: Every game\u{2026}"
        } else if self.indicator_here() {
            "DLSS indicator: This game\u{2026}"
        } else {
            "DLSS indicator: Off\u{2026}"
        }
    }
    /// The switch for every game: on, or back to what it was before. Without admin rights Windows asks for them, and that
    /// start of Materia writes only this value.
    pub fn switch_indicator(&mut self, on: bool) -> bool {
        const WAS: &str = "DlssIndicatorWas";
        if indicator_everywhere() == on {
            return true;
        }
        let was = self.app_get("Materia", WAS);
        let v = match (on, was.is_empty()) {
            (true, _) => "on".to_string(),
            (false, true) => "off".into(),
            (false, false) => was,
        };
        if on {
            self.app_put("Materia", WAS, Some(&indicator_value()));
        }
        if !set_indicator(&v) {
            run_elevated(&format!("--dlss-indicator {v}"));
        }
        let now = indicator_everywhere();
        if !now {
            self.app_put("Materia", WAS, None);
        }
        now == on
    }
}

/// The caches of the graphics drivers, which the game and SCSKiller share.
const SHADER_CACHES: [&str; 3] = ["NVIDIA\\DXCache", "AMD\\DxCache", "AMD\\DxcCache"];
/// Behind the name of a cache while it moves.
const ASIDE: &str = ".materia-rust-move";

/// A driver cache: its usual path, and where its files are now.
pub struct ShaderCache {
    pub path: String,
    pub now: String,
    pub moved: bool,
}
fn local_appdata() -> String {
    test_env("MATERIA_TEST_LOCALAPPDATA").map_or_else(|| known(&FOLDERID_LocalAppData), |p| with_slash(&p))
}
pub fn shader_caches() -> Vec<ShaderCache> {
    let home = local_appdata();
    let mut v = Vec::new();
    for c in SHADER_CACHES {
        let path = format!("{home}{c}");
        if home.is_empty() || !is_dir(&path) {
            continue;
        }
        let target = link_target(&path);
        let moved = target.is_some();
        v.push(ShaderCache { now: target.unwrap_or_else(|| with_slash(&path)), path, moved });
    }
    v
}
pub fn shader_cache_text(caches: &[ShaderCache]) -> String {
    if caches.is_empty() {
        return "No GPU shader cache found yet (it appears after the first game runs).".into();
    }
    let gb = |c: &ShaderCache| tree_size(&c.now) as f64 / (1u64 << 30) as f64;
    let line = |c: &ShaderCache| format!("{}  ({:.1} GB{})", c.now, gb(c), if c.moved { ", moved" } else { "" });
    caches.iter().map(line).collect::<Vec<_>>().join("\n")
}
fn scs_busy() -> bool {
    let mut e = PROCESSENTRY32W { dwSize: size_of::<PROCESSENTRY32W>() as u32, ..Default::default() };
    // SAFETY: the structure says its size; the snapshot is closed at the end.
    unsafe {
        let Ok(s) = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0) else { return false };
        let mut busy = false;
        let mut more = Process32FirstW(s, &mut e).is_ok();
        while more && !busy {
            let name = sys::from_wide(&e.szExeFile);
            busy = starts_with_i(&name, "scskiller") || ieq(&name, detect::GAME_EXE);
            more = Process32NextW(s, &mut e).is_ok();
        }
        _ = CloseHandle(s);
        busy
    }
}
/// Everything inside `from` into `to`; newer copies replace. The error is the first path that couldn't be moved.
fn move_tree(from: &str, to: &str) -> Result<(), String> {
    if !mkdirs(to) {
        return Err(to.into());
    }
    for n in list_dir(from) {
        let (s, d) = (format!("{}{n}", with_slash(from)), format!("{}{n}", with_slash(to)));
        if is_dir(&s) && !is_link(&s) {
            // On the same drive it's one rename.
            if !is_dir(&d) && rename(&s, &d, MOVE_FILE_FLAGS(0)) {
                continue;
            }
            move_tree(&s, &d)?;
            remove_dir(&s);
        } else if !rename(&s, &d, MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED | MOVEFILE_WRITE_THROUGH) {
            return Err(s);
        }
    }
    Ok(())
}
fn open_link(p: &str, access: u32) -> Option<HANDLE> {
    let w = Wide::new(p);
    let share = if access == 0 { FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE } else { FILE_SHARE_NONE };
    let flags = FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT;
    // SAFETY: `w` outlives the call.
    unsafe { CreateFileW(w.p(), access, share, None, OPEN_EXISTING, flags, None) }.ok()
}
/// Where a folder link points. None for a plain folder.
fn link_target(p: &str) -> Option<String> {
    if !is_link(p) {
        return None;
    }
    let h = open_link(p, 0)?;
    let mut b = vec![0u8; MAXIMUM_REPARSE_DATA_BUFFER_SIZE as usize];
    let mut got = 0;
    // SAFETY: the buffer's length is given; the handle is closed after it.
    let r = unsafe {
        let out = Some(b.as_mut_ptr() as *mut c_void);
        let r = DeviceIoControl(h, FSCTL_GET_REPARSE_POINT, None, 0, out, b.len() as u32, Some(&mut got), None);
        _ = CloseHandle(h);
        r
    };
    r.ok()?;
    b.truncate(got as usize);
    let tag = b.first_chunk::<4>().map(|t| u32::from_le_bytes(*t))?;
    if tag != IO_REPARSE_TAG_MOUNT_POINT {
        return None;
    }
    let num = |at: usize| Some(u16::from_le_bytes([*b.get(at)?, *b.get(at + 1)?]) as usize);
    let (off, len) = (num(8)?, num(10)?);
    let name: Vec<u16> =
        b.get(16 + off..16 + off + len)?.as_chunks::<2>().0.iter().map(|c| u16::from_le_bytes(*c)).collect();
    let t = String::from_utf16_lossy(&name);
    Some(with_slash(t.strip_prefix("\\??\\").unwrap_or(&t)))
}
/// Makes `link`, which must not exist, a folder link to `target`.
fn make_junction(link: &str, target: &str) -> bool {
    let target = if target.len() > 3 { target.trim_end_matches('\\') } else { target };
    if std::fs::create_dir(link).is_err() {
        return false;
    }
    let bytes = |s: &str| s.encode_utf16().flat_map(u16::to_le_bytes).collect::<Vec<u8>>();
    let (sub, print) = (bytes(&format!("\\??\\{target}")), bytes(target));
    let mut b = IO_REPARSE_TAG_MOUNT_POINT.to_le_bytes().to_vec();
    let all = 8 + sub.len() + 2 + print.len() + 2;
    for n in [all, 0, 0, sub.len(), sub.len() + 2, print.len()] {
        b.extend((n as u16).to_le_bytes());
    }
    b.extend(sub);
    b.extend([0, 0]);
    b.extend(print);
    b.extend([0, 0]);
    let ok = open_link(link, GENERIC_WRITE.0).is_some_and(|h| {
        let mut got = 0;
        let input = Some(b.as_ptr() as *const c_void);
        // SAFETY: the buffer holds a whole mount point structure of the length given; the handle is closed after it.
        unsafe {
            let r = DeviceIoControl(h, FSCTL_SET_REPARSE_POINT, input, b.len() as u32, None, 0, Some(&mut got), None);
            _ = CloseHandle(h);
            r.is_ok()
        }
    });
    if !ok {
        remove_dir(link);
    }
    ok
}

const NGX_KEY: PCWSTR = w!("SOFTWARE\\NVIDIA Corporation\\Global\\NGXCore");
const INDICATOR: PCWSTR = w!("ShowDlssIndicator");

fn ngx_key(access: REG_SAM_FLAGS) -> Option<HKEY> {
    let mut k = HKEY::default();
    // SAFETY: constant names and a place for the key.
    let r = unsafe { RegOpenKeyExW(HKEY_LOCAL_MACHINE, NGX_KEY, None, access | KEY_WOW64_64KEY, &mut k) };
    (r == ERROR_SUCCESS).then_some(k)
}
/// "" without an NVIDIA driver, "none" when it isn't set, else the number.
pub fn indicator_value() -> String {
    let Some(k) = ngx_key(KEY_READ) else { return String::new() };
    let (mut v, mut n, mut kind) = (0u32, 4u32, REG_VALUE_TYPE(0));
    // SAFETY: the buffer is the four bytes that `n` says.
    let r = unsafe {
        let r = RegQueryValueExW(k, INDICATOR, None, Some(&mut kind), Some(&raw mut v as *mut u8), Some(&mut n));
        _ = RegCloseKey(k);
        r
    };
    if r == ERROR_SUCCESS && kind == REG_DWORD { v.to_string() } else { "none".into() }
}
/// 0x400 shows it in every game.
pub fn indicator_everywhere() -> bool {
    leading_number(&indicator_value()) & 0x400 != 0
}
/// `on`, `off`, `none` (the value goes) or a number.
pub fn set_indicator(v: &str) -> bool {
    let Some(k) = ngx_key(KEY_SET_VALUE) else { return false };
    let n = if v == "on" { 0x400 } else { leading_number(v) as u32 };
    // SAFETY: an open key, closed at the end.
    unsafe {
        let r = if v == "none" {
            RegDeleteValueW(k, INDICATOR)
        } else {
            RegSetValueExW(k, INDICATOR, None, REG_DWORD, Some(&n.to_le_bytes()))
        };
        _ = RegCloseKey(k);
        r == ERROR_SUCCESS || r == ERROR_FILE_NOT_FOUND
    }
}
fn run_elevated(args: &str) {
    let (file, args) = (Wide::new(sys::exe_path()), Wide::new(args));
    let mut i = SHELLEXECUTEINFOW {
        cbSize: size_of::<SHELLEXECUTEINFOW>() as u32,
        fMask: SEE_MASK_NOCLOSEPROCESS,
        lpVerb: w!("runas"),
        lpFile: file.p(),
        lpParameters: args.p(),
        ..Default::default()
    };
    // SAFETY: the texts outlive the call; the process handle is closed after the wait.
    unsafe {
        if ShellExecuteExW(&mut i).is_ok() && !i.hProcess.is_invalid() {
            WaitForSingleObject(i.hProcess, 15000);
            _ = CloseHandle(i.hProcess);
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_folder_link_points_where_it_should_and_goes_alone() {
        let d = test_dir("junction");
        let (real, link) = (format!("{d}real\\"), format!("{d}link"));
        mkdirs(&real);
        write(&format!("{real}a.bin"), "x");
        if !make_junction(&link, &real) {
            return; // this drive has no folder links
        }
        assert_eq!(link_target(&link).as_deref(), Some(real.as_str()));
        delete_tree(&link);
        assert!(!exists(&link) && is_file(&format!("{real}a.bin")));
    }

    #[test]
    fn moving_a_tree_merges_and_replaces() {
        let d = test_dir("movetree");
        for (p, t) in [("a\\x\\1", "new"), ("a\\2", "two"), ("b\\x\\1", "old"), ("b\\x\\3", "three")] {
            mkdirs(parent_of(&format!("{d}{p}")));
            write(&format!("{d}{p}"), t);
        }
        move_tree(&format!("{d}a"), &format!("{d}b")).unwrap();
        assert_eq!(read(&format!("{d}b\\x\\1")).unwrap(), b"new");
        assert!(is_file(&format!("{d}b\\2")) && is_file(&format!("{d}b\\x\\3")) && !exists(&format!("{d}a\\x")));
    }
}
