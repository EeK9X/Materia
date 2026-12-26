//! What this PC has: the game and its store, the graphics card, the processor.

use std::sync::OnceLock;

use appkit::sys::{self, Wide, from_wide};
use windows::Win32::Foundation::*;
use windows::Win32::Graphics::Dxgi::*;
use windows::Win32::System::Diagnostics::ToolHelp::*;
use windows::Win32::System::LibraryLoader::*;
use windows::Win32::System::SystemInformation::*;
use windows::Win32::UI::Shell::FOLDERID_ProgramData;
use windows::core::{GUID, HRESULT, Interface, s, w};

use crate::util::*;

pub const GAME_EXE: &str = "ff7remake_.exe";
pub const STEAM: &str = "Steam";
pub const EPIC: &str = "Epic Games Store";
/// In the loader file of this version only; the C++ version's says "FF7R Loader v".
pub const LOADER_MARK: &[u8] = b"FF7R Loader Rust v";

#[derive(Clone, Default)]
pub struct Sys {
    /// The game's root folder: four up from the exe.
    pub root: String,
    pub store: &'static str,
    /// The link time in the game's exe, which names its build.
    pub tds: u32,
    pub build: String,
    pub loader: String,
}
impl Sys {
    pub fn detect(game: &str) -> Sys {
        let root = folder(&format!("{game}..\\..\\..\\"));
        let store = if is_dir(&format!("{root}.egstore")) {
            EPIC
        } else if contains_i(&root, "\\steamapps\\common\\") {
            STEAM
        } else {
            "unknown store"
        };
        let tds = pe_timestamp(&format!("{game}{GAME_EXE}"));
        let build = match tds {
            0x698B_A49C => "Steam build of 10 Feb 2026".into(),
            0x698C_80FE => "Epic build of 11 Feb 2026".into(),
            0 => format!("{GAME_EXE} not found"),
            t => format!("build 0x{t:08X} (not a tested build: the loader leaves off what it can't match)"),
        };
        Sys { root, store, tds, build, loader: String::new() }
    }
}

#[derive(Clone, Default, Debug)]
pub struct Gpu {
    pub name: String,
    pub vram_mb: u64,
    pub nvidia: bool,
    /// 61088 is 610.88; 0 unknown.
    pub driver: u32,
}
/// Asking takes a moment the first time, so the window does it on another thread.
pub fn gpu() -> &'static Gpu {
    static GPU: OnceLock<Gpu> = OnceLock::new();
    GPU.get_or_init(|| {
        let mut g = find_gpu().unwrap_or_default();
        // Tests: an NVIDIA card with this driver version; 0 is another card.
        if let Some(v) = test_env("MATERIA_TEST_NVDRIVER") {
            g.driver = v.parse().unwrap_or(0);
            g.nvidia = g.driver != 0;
        }
        g
    })
}
fn find_gpu() -> Option<Gpu> {
    type Create = unsafe extern "system" fn(*const GUID, *mut *mut core::ffi::c_void) -> HRESULT;
    const DEVICE: GUID = GUID::from_u128(0x54ec77fa_1377_44e6_8c32_88fd5f44c84c);
    let mut best = Gpu::default();
    // SAFETY: Windows' own dxgi.dll, never the one a mod puts beside the game, and the documented signature.
    unsafe {
        let m = LoadLibraryExW(w!("dxgi.dll"), None, LOAD_LIBRARY_SEARCH_SYSTEM32).ok()?;
        let create: Create = std::mem::transmute(GetProcAddress(m, s!("CreateDXGIFactory1"))?);
        let mut p = std::ptr::null_mut();
        create(&IDXGIFactory1::IID, &mut p).ok().ok()?;
        let factory = IDXGIFactory1::from_raw(p);
        let mut i = 0;
        while let Ok(a) = factory.EnumAdapters1(i) {
            i += 1;
            let Ok(d) = a.GetDesc1() else { continue };
            let mb = d.DedicatedVideoMemory as u64 >> 20;
            if d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE.0 as u32 != 0 || mb <= best.vram_mb {
                continue;
            }
            best = Gpu { name: from_wide(&d.Description), vram_mb: mb, nvidia: d.VendorId == 0x10DE, driver: 0 };
            if best.nvidia
                && let Ok(v) = a.CheckInterfaceSupport(&DEVICE)
            {
                let low = v as u32; // 32.0.16.1088 is NVIDIA's 610.88
                best.driver = (low >> 16) % 10 * 10000 + (low & 0xFFFF);
            }
        }
    }
    Some(best)
}
/// The texture pool for "Auto": half the video memory, 1.5 to 12 GB. None: the memory is unknown.
pub fn auto_pool_mb(vram: u64) -> Option<u64> {
    let rest = if vram > 3584 { vram - 3584 } else { 1024 };
    (vram != 0).then(|| (vram / 2).min(rest).clamp(1536, 12288) / 256 * 256)
}

#[derive(Default)]
pub struct Cpu {
    pub name: String,
    /// Two dies with caches of different size: the X3D processors the loader's affinity fix is for.
    pub vcache: bool,
}
pub fn cpu() -> &'static Cpu {
    static CPU: OnceLock<Cpu> = OnceLock::new();
    CPU.get_or_init(|| {
        use std::arch::x86_64::__cpuid;
        let mut raw = Vec::new();
        if __cpuid(0x8000_0000).eax >= 0x8000_0004 {
            for i in 2..5 {
                let r = __cpuid(0x8000_0000 + i);
                raw.extend([r.eax, r.ebx, r.ecx, r.edx].iter().flat_map(|v| v.to_le_bytes()));
            }
        }
        let name = String::from_utf8_lossy(&raw).trim_matches(['\0', ' ']).to_string();
        let l3 = l3_sizes();
        Cpu { name, vcache: l3.len() >= 2 && l3.iter().any(|s| *s != l3[0]) }
    })
}
fn l3_sizes() -> Vec<u32> {
    let mut out = Vec::new();
    let mut len = 0;
    // SAFETY: the first call asks for the size, the second fills a buffer of that size (u64s: aligned for the
    // records); every record is read inside what came back.
    unsafe {
        _ = GetLogicalProcessorInformationEx(RelationCache, None, &mut len);
        let mut buf = vec![0u64; (len as usize).div_ceil(8)];
        if GetLogicalProcessorInformationEx(RelationCache, Some(buf.as_mut_ptr().cast()), &mut len).is_err() {
            return out;
        }
        let base = buf.as_ptr().cast::<u8>();
        let mut at = 0;
        while at + size_of::<SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>() <= len as usize {
            let e = &*base.add(at).cast::<SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>();
            if e.Relationship == RelationCache && e.Anonymous.Cache.Level == 3 {
                out.push(e.Anonymous.Cache.CacheSize);
            }
            if e.Size == 0 {
                break;
            }
            at += e.Size as usize;
        }
    }
    out
}

/// The link time in an exe's header; 0 when it isn't one.
pub fn pe_timestamp(exe: &str) -> u32 {
    use std::io::Read;
    let mut h = Vec::new();
    if std::fs::File::open(exe).and_then(|f| f.take(0x400).read_to_end(&mut h)).is_err() || !h.starts_with(b"MZ") {
        return 0;
    }
    let at = |i: usize| h.get(i..i + 4).map_or(0, |b| u32::from_le_bytes([b[0], b[1], b[2], b[3]]));
    let e = at(0x3C) as usize;
    if h.get(e..e.saturating_add(4)) == Some(b"PE\0\0") { at(e + 8) } else { 0 }
}
/// "" no file, "other" not our loader, else its version ("3.9").
pub fn loader_version(dll: &str) -> String {
    let Some(d) = read(dll) else { return String::new() };
    version_after(&d, LOADER_MARK).unwrap_or_else(|| "other".into())
}
pub fn version_after(d: &[u8], mark: &[u8]) -> Option<String> {
    let rest = &d[find_bytes(d, mark)? + mark.len()..];
    let n = rest.iter().take_while(|b| b.is_ascii_digit() || **b == b'.').count();
    (n > 0).then(|| String::from_utf8_lossy(&rest[..n]).into_owned())
}

/// The running game's process, if any.
pub fn game_pid() -> Option<u32> {
    // SAFETY: the list of processes, closed again below; the structure's size is set.
    unsafe {
        let s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0).ok()?;
        let mut e = PROCESSENTRY32W { dwSize: size_of::<PROCESSENTRY32W>() as u32, ..Default::default() };
        let mut ok = Process32FirstW(s, &mut e).is_ok();
        let mut pid = None;
        while ok && pid.is_none() {
            if ieq(&from_wide(&e.szExeFile), GAME_EXE) {
                pid = Some(e.th32ProcessID);
            }
            ok = Process32NextW(s, &mut e).is_ok();
        }
        _ = CloseHandle(s);
        pid
    }
}
pub fn game_running() -> bool {
    game_pid().is_some()
}

/// The value after `"key"` in JSON or Valve's text format, and where it ends.
pub fn quoted_value(s: &str, key: &str, from: usize) -> Option<(String, usize)> {
    let k = format!("\"{key}\"");
    let start = from + s.get(from..)?.find(&k)? + k.len();
    let rest = s[start..].trim_start_matches([' ', '\t', ':', '\r', '\n']);
    let body = rest.strip_prefix('"')?;
    let at = s.len() - body.len();
    let mut out = String::new();
    let mut it = body.char_indices();
    while let Some((i, c)) = it.next() {
        match c {
            '"' => return Some((out, at + i)),
            '\\' => out.extend(it.next().map(|(_, c)| c)),
            c => out.push(c),
        }
    }
    Some((out, s.len()))
}
fn text_of(p: &str) -> String {
    read_text(p).map_or(String::new(), |t| t.0)
}
pub fn steam_folder() -> Option<String> {
    let p = sys::reg_text("Software\\Valve\\Steam", "SteamPath")?;
    Some(with_slash(&p.replace('/', "\\")))
}
/// The Epic launcher's notes about installed games, as texts.
pub fn epic_manifests() -> impl Iterator<Item = String> {
    let dir = format!("{}Epic\\EpicGamesLauncher\\Data\\Manifests\\", known(&FOLDERID_ProgramData));
    list_files(&dir, "*.item").into_iter().map(move |f| text_of(&format!("{dir}{f}")))
}
/// Copies of the game that Steam and Epic know, each with its store.
pub fn find_installs() -> Vec<(String, &'static str)> {
    let mut out: Vec<(String, &'static str)> = Vec::new();
    let mut add = |dir: String, store| {
        let d = folder(&format!("{}End\\Binaries\\Win64\\", with_slash(&dir.replace('/', "\\"))));
        if is_file(&format!("{d}{GAME_EXE}")) && !out.iter().any(|o| ieq(&o.0, &d)) {
            out.push((d, store));
        }
    };
    if let Some(steam) = steam_folder() {
        let mut libs = vec![steam.clone()];
        let vdf = text_of(&format!("{steam}steamapps\\libraryfolders.vdf"));
        let mut at = 0;
        while let Some((v, end)) = quoted_value(&vdf, "path", at) {
            libs.push(with_slash(&v));
            at = end;
        }
        for lib in libs {
            let acf = text_of(&format!("{lib}steamapps\\appmanifest_1462040.acf"));
            let dir = quoted_value(&acf, "installdir", 0).map(|v| v.0).filter(|v| !v.is_empty());
            let dir = dir.unwrap_or_else(|| "FINAL FANTASY VII REMAKE".into());
            add(format!("{lib}steamapps\\common\\{dir}"), STEAM);
        }
    }
    for m in epic_manifests() {
        if let Some((loc, _)) = quoted_value(&m, "InstallLocation", 0) {
            add(loc, EPIC);
        }
    }
    out
}
pub fn elevated() -> bool {
    use windows::Win32::Security::*;
    use windows::Win32::System::Threading::*;
    // SAFETY: this process's own token, closed again; the buffer has the size it is said to have.
    unsafe {
        let mut t = HANDLE::default();
        if OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &mut t).is_err() {
            return false;
        }
        let mut e = TOKEN_ELEVATION::default();
        let mut n = 0;
        let size = size_of::<TOKEN_ELEVATION>() as u32;
        let ok = GetTokenInformation(t, TokenElevation, Some((&raw mut e).cast()), size, &mut n).is_ok();
        _ = CloseHandle(t);
        ok && e.TokenIsElevated != 0
    }
}
/// Starts a program or opens an address, with an optional verb such as "runas". True when Windows took it.
pub fn shell_open(target: &str, args: &str, dir: &str, admin: bool) -> bool {
    use windows::Win32::UI::Shell::ShellExecuteW;
    use windows::Win32::UI::WindowsAndMessaging::SW_SHOWNORMAL;
    let (t, a, d) = (Wide::new(target), Wide::new(args), Wide::new(dir));
    let verb = if admin { w!("runas") } else { w!("open") };
    // SAFETY: texts that end with 0 and live until the call returns.
    unsafe { ShellExecuteW(None, verb, t.p(), a.p(), d.p(), SW_SHOWNORMAL).0 as isize > 32 }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_texture_pool_follows_the_video_memory() {
        let want =
            [(0, None), (2048, Some(1536)), (6144, Some(2560)), (8192, Some(4096)), (16376, Some(8000 / 256 * 256))];
        for (v, p) in want {
            assert_eq!(auto_pool_mb(v), p, "{v} MB");
        }
        assert_eq!(auto_pool_mb(49152), Some(12288));
    }

    #[test]
    fn values_in_store_files() {
        let t = "{ \"a\": \"C:\\\\Games\\\\FF7\", \"path\"\t\t\"D:\\\\x\" }";
        assert_eq!(quoted_value(t, "a", 0).unwrap().0, "C:\\Games\\FF7");
        assert_eq!(quoted_value(t, "path", 0).unwrap().0, "D:\\x");
        assert!(quoted_value(t, "b", 0).is_none() && quoted_value("\"a\" 1", "a", 0).is_none());
        assert_eq!(quoted_value("\"a\" \"open", "a", 0).unwrap().0, "open");
    }

    #[test]
    fn loader_versions() {
        let v = |b: &[u8]| version_after(b, LOADER_MARK);
        assert_eq!(v(b"xx FF7R Loader Rust v3.9 (x64)").as_deref(), Some("3.9"));
        assert_eq!(v(b"FF7R Loader v3.9"), None);
    }

    #[test]
    fn this_pc_answers() {
        gpu();
        assert!(!cpu().name.is_empty());
        assert!(!game_running());
        assert_eq!(pe_timestamp("Z:\\none.exe"), 0);
        assert_ne!(pe_timestamp(&text(&sys::exe_path())), 0);
    }
}
