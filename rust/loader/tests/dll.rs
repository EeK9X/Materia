//! The finished DLL in a program: as a plain forwarder, and in a program with the game's name. Every DLL is tested as
//! version.dll and as xinput1_3.dll. LOADER_TEST_DLL names the DLL file to test; without it, the one of this build.
//! Under Wine, WINEDLLOVERRIDES="version,xinput1_3=n,b" makes it take these files rather than its own.

use std::ffi::{CStr, c_void};
use std::os::windows::ffi::OsStrExt;
use std::path::{Path, PathBuf};
use std::process::Command;
use std::time::Duration;
use windows::Win32::Foundation::{FreeLibrary, HMODULE};
use windows::Win32::System::LibraryLoader::{GetModuleHandleW, GetProcAddress, LoadLibraryW};
use windows::core::{PCSTR, PCWSTR};

fn wide(path: &Path) -> Vec<u16> {
    path.as_os_str().encode_wide().chain([0]).collect()
}

fn dll() -> PathBuf {
    if let Some(path) = std::env::var_os("LOADER_TEST_DLL") {
        return path.into();
    }
    let program = std::env::current_exe().unwrap();
    let mut places = program.ancestors().map(|folder| folder.join("materia_loader.dll"));
    places.find(|p| p.exists()).expect("build the DLL first, or name it in LOADER_TEST_DLL")
}

/// A new folder with our DLL in it, deleted at the end.
struct Folder(PathBuf);

impl Folder {
    fn new(name: &str) -> Self {
        let folder = std::env::temp_dir().join(format!("materia-loader-{name}-{}", std::process::id()));
        std::fs::create_dir_all(&folder).unwrap();
        Self(folder)
    }
    fn add_dll(&self, name: &str) -> PathBuf {
        let path = self.0.join(name);
        std::fs::copy(dll(), &path).unwrap();
        path
    }
    fn text(&self, name: &str) -> String {
        std::fs::read_to_string(self.0.join(name)).unwrap_or_default()
    }
}

impl Drop for Folder {
    fn drop(&mut self) {
        let _ = std::fs::remove_dir_all(&self.0);
    }
}

fn load(path: &Path) -> HMODULE {
    // SAFETY: a NUL-terminated path of our own DLL or the system's.
    unsafe { LoadLibraryW(PCWSTR(wide(path).as_ptr())) }.unwrap()
}

/// An export by name or ordinal.
fn export(module: HMODULE, name: Result<&CStr, usize>) -> Option<usize> {
    let name = name.map_or_else(|n| PCSTR(std::ptr::without_provenance(n)), |n| PCSTR(n.as_ptr().cast()));
    // SAFETY: a loaded module, and a NUL-terminated name or an ordinal.
    unsafe { GetProcAddress(module, name) }.map(|f| f as usize)
}

/// Threads start and end while the DLL is loaded; each one also uses thread-local storage.
fn run_threads() {
    thread_local!(static COUNT: std::cell::RefCell<Vec<u32>> = const { std::cell::RefCell::new(Vec::new()) });
    let threads: Vec<_> = (0..16)
        .map(|i| std::thread::spawn(move || COUNT.with_borrow_mut(|c| (0..=i).for_each(|n| c.push(n)))))
        .collect();
    threads.into_iter().for_each(|t| t.join().unwrap());
}

#[test]
fn forwards_version_dll() {
    type Size = unsafe extern "system" fn(PCWSTR, *mut u32) -> u32;
    type Info = unsafe extern "system" fn(PCWSTR, u32, u32, *mut c_void) -> i32;
    let folder = Folder::new("version");
    let system = PathBuf::from(std::env::var_os("SystemRoot").unwrap()).join("System32");
    let kernel = wide(&system.join("kernel32.dll"));
    let info = |module: HMODULE| {
        // SAFETY: the two exports have these types, and the buffer has the size the first one gave.
        unsafe {
            let size: Size = std::mem::transmute(export(module, Ok(c"GetFileVersionInfoSizeW")).unwrap());
            let get: Info = std::mem::transmute(export(module, Ok(c"GetFileVersionInfoW")).unwrap());
            let mut data = vec![0u8; size(PCWSTR(kernel.as_ptr()), &mut 0) as usize];
            assert_ne!(get(PCWSTR(kernel.as_ptr()), 0, data.len() as u32, data.as_mut_ptr().cast()), 0);
            data
        }
    };
    for round in 0..3 {
        let path = folder.add_dll("version.dll");
        let module = load(&path);
        let real = info(load(&system.join("version.dll")));
        assert!(real.len() > 100 && info(module) == real, "round {round}: the system's answer");
        for name in
            [c"VerQueryValueA", c"VerQueryValueW", c"VerLanguageNameW", c"VerFindFileW", c"NAME", c"DESCRIPTION"]
        {
            assert!(export(module, Ok(name)).is_some(), "{name:?}");
        }
        run_threads();
        // SAFETY: nothing of the DLL is in use any more.
        unsafe { FreeLibrary(module) }.unwrap();
        // SAFETY: a NUL-terminated path.
        assert!(unsafe { GetModuleHandleW(PCWSTR(wide(&path).as_ptr())) }.is_err(), "round {round}: gone");
        run_threads();
    }
    assert_eq!(std::fs::read_dir(&folder.0).unwrap().count(), 1, "not the game: no log, no other file");
}

#[test]
fn forwards_xinput() {
    type GetState = unsafe extern "system" fn(u32, *mut [u32; 8]) -> u32;
    const NOT_CONNECTED: u32 = 1167;
    let folder = Folder::new("xinput");
    let module = load(&folder.add_dll("xinput1_3.dll"));
    let named = export(module, Ok(c"XInputGetState")).unwrap();
    assert_eq!(export(module, Err(2)), Some(named), "ordinal 2, as in the system's");
    let extended = export(module, Err(100)).expect("ordinal 100 has no name");
    assert_eq!(export(module, Ok(c"XInputGetStateEx")), None);
    for ordinal in [3, 4, 5, 6, 7, 8, 101, 102, 103] {
        assert!(export(module, Err(ordinal)).is_some(), "ordinal {ordinal}");
    }
    for get in [named, extended] {
        let mut state = [0; 8];
        // SAFETY: both have this type; the buffer is larger than XINPUT_STATE.
        let result = unsafe { std::mem::transmute::<usize, GetState>(get)(3, &mut state) };
        assert!(result == NOT_CONNECTED || result == 0, "the system's answer: {result}");
    }
    run_threads();
    // SAFETY: nothing of the DLL is in use any more.
    unsafe { FreeLibrary(module) }.unwrap();
}

#[test]
fn exports_have_the_same_ordinals_as_the_game_expects() {
    let bytes = std::fs::read(dll()).unwrap();
    let has = |text: &str| bytes.windows(text.len()).any(|w| w == text.as_bytes());
    assert!(has("FF7R Loader Rust v3.9 "), "Materia reads the version here");
    assert!(!has("FF7R Loader v"), "not taken for the C++ loader");
    // SAFETY: loaded for its export table only.
    let module = load(&dll());
    let names = [c"GetFileVersionInfoA", c"GetFileVersionInfoByHandle", c"GetFileVersionInfoExA"];
    for (i, name) in names.into_iter().enumerate() {
        assert_eq!(export(module, Ok(name)), export(module, Err(20 + i)));
    }
    assert_eq!(export(module, Ok(c"VerQueryValueW")), export(module, Err(36)));
    assert_eq!(export(module, Ok(c"DllMain")), None);
}

/// Not a test of its own: `in_the_game` runs it in a copy of this program that has the game's name.
#[test]
fn as_the_game() {
    let Some(plan) = std::env::var_os("LOADER_TEST_PLAN") else { return };
    let plan = plan.into_string().unwrap();
    let folder = std::env::current_exe().unwrap().parent().unwrap().to_path_buf();
    for name in plan.split(',') {
        match name {
            "wait" => std::thread::sleep(Duration::from_millis(1500)),
            "die" => std::process::abort(),
            dll => drop(load(&folder.join(dll))),
        }
    }
    run_threads();
    println!("command line: {}", std::env::args_os().map(|a| a.into_string().unwrap()).collect::<Vec<_>>().join("|"));
}

/// Runs a copy of this program as ff7remake_.exe in `folder`.
fn play(folder: &Folder, plan: &str) -> bool {
    let game = folder.0.join("ff7remake_.exe");
    if !game.exists() {
        std::fs::copy(std::env::current_exe().unwrap(), &game).unwrap();
    }
    let mut run = Command::new(&game);
    run.args(["as_the_game", "--exact", "--nocapture"]).env("LOADER_TEST_PLAN", plan);
    run.env("LOCALAPPDATA", folder.0.join("Local"));
    run.output().unwrap().status.success()
}

#[test]
fn in_the_game() {
    let folder = Folder::new("game");
    folder.add_dll("xinput1_3.dll");
    folder.add_dll("version.dll");
    let ini = "[Stack]\r\nMode=DX12\r\n[Performance]\r\nProcessPriority=AboveNormal\r\n";
    std::fs::write(folder.0.join("ff7r_loader.ini"), ini).unwrap();

    assert!(play(&folder, "xinput1_3.dll,version.dll,wait"), "the program goes on");
    let log = folder.text("ff7r_loader.log");
    let lines: Vec<&str> = log.lines().map(|l| l.split_once("] ").unwrap_or_default().1).collect();
    let has = |start: &str| lines.iter().any(|l| l.starts_with(start));
    assert!(
        lines[0].starts_with(
            "FF7R Loader Rust v3.9 (xinput1_3.dll) | FINAL FANTASY VII REMAKE INTERGRADE | TimeDateStamp 0x"
        ),
        "{log}"
    );
    assert!(lines[0].contains(" (unlisted build) | base 0x"));
    for line in [
        "system: Windows ",
        "mods: ",
        "stack: DX12 (Mode=DX12) -> launch flag forced",
        "cpu: process priority AboveNormal -> set",
        "cpu: ",
        "signature scan: ",
        "  sig StaticConstructObject  NOT FOUND (skipped)",
        "console manager: not found; CVar payload disabled",
        "  DevConsole ............. unavailable",
        "  ExclusiveFullscreen .... off",
        "summary: build=unlisted off=6 fallback=0 held=0 safe=0",
        "note: this loader does not know this game version. 6 feature(s) are off, ",
        "exit-guard: armed (3 s)",
    ] {
        assert!(has(line), "the log has \"{line}\":\n{log}");
    }
    assert_eq!(lines.iter().filter(|l| l.starts_with("FF7R Loader")).count(), 1, "the second copy only forwards");
    assert!(!has("internal:"), "{log}");
    assert!(folder.text("ff7r_loader.state").ends_with(" phase=quit tries=1\r\n"), "a quit before the start was good");

    assert!(!play(&folder, "xinput1_3.dll,wait,die"), "the program dies");
    assert!(folder.text("ff7r_loader.state").ends_with(" phase=starting tries=2\r\n"));
    assert!(play(&folder, "xinput1_3.dll,wait"));
    let log = folder.text("ff7r_loader.log");
    assert!(log.contains("] SAFE MODE: ") && log.contains("] summary: build=unlisted off=0 fallback=0 held=0 safe=1"));
    assert!(!log.contains("signature scan"), "nothing of the game is touched: {log}");
    assert!(folder.text("ff7r_loader.state").contains(" phase=safe "));

    // Every start is a new log. As version.dll it does the same.
    std::fs::remove_file(folder.0.join("ff7r_loader.state")).unwrap();
    assert!(play(&folder, "version.dll,wait"));
    assert!(folder.text("ff7r_loader.log").contains("] FF7R Loader Rust v3.9 (version.dll) | "));
}

#[test]
fn log_in_local_appdata_when_the_folder_is_protected() {
    let folder = Folder::new("protected");
    folder.add_dll("xinput1_3.dll");
    // A folder with the log's name: the file can't be made.
    std::fs::create_dir(folder.0.join("ff7r_loader.log")).unwrap();
    std::fs::create_dir(folder.0.join("Local")).unwrap();
    assert!(play(&folder, "xinput1_3.dll,wait"));
    assert!(folder.text(r"Local\FF7R Loader\ff7r_loader.log").contains("] FF7R Loader Rust v3.9 "));
    assert!(folder.text(r"Local\FF7R Loader\ff7r_loader.state").contains("phase=quit"));
}
