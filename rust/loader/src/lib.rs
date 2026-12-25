//! Materia's in-game loader for FINAL FANTASY VII REMAKE INTERGRADE. One DLL that forwards version.dll or xinput1_3.dll
//! (whichever name it has) to the system's and adds Materia's features to the game.
//!
//! Everything starts in `DllMain`, before the game's WinMain: the game's code has to be patched and its command line
//! replaced before it runs. Threads made there begin once the game's other DLLs are loaded.

mod config;
mod cpu;
mod cvars;
mod engine;
mod exit;
mod features;
mod fov;
mod game;
mod guard;
mod hooks;
mod image;
mod log;
mod menu;
#[path = "../../app/src/options.rs"]
mod options;
mod proxy;
mod safety;
mod sigs;
mod stack;
#[cfg(test)]
mod tests;
mod win;

use config::{Config, config};
use image::image;
use proxy::Proxy;
use safety::{Part, shielded, spawn};
use std::path::PathBuf;
use std::sync::atomic::{AtomicPtr, Ordering};
use windows::Win32::Foundation::HMODULE;
use windows::Win32::System::LibraryLoader::{DisableThreadLibraryCalls, GetModuleHandleW, GetProcAddress};
use windows::Win32::System::SystemInformation::{GetSystemInfo, OSVERSIONINFOW, SYSTEM_INFO};
use windows::Win32::System::Threading::GetCurrentProcessId;
use windows::core::{s, w};

/// Materia reads the version from the DLL and from the log: "FF7R Loader Rust v<version> ".
macro_rules! loader_version {
    () => {
        "3.9"
    };
}
pub(crate) use loader_version;

static MODULE: AtomicPtr<std::ffi::c_void> = AtomicPtr::new(std::ptr::null_mut());

/// This DLL.
pub(crate) fn module() -> HMODULE {
    HMODULE(MODULE.load(Ordering::Relaxed))
}

// The C runtime calls the name DllMain. As an assembly label it stays out of the export table.
#[cfg(not(test))]
std::arch::global_asm!(".text", ".globl DllMain", "DllMain: jmp {main}", main = sym dll_main);

#[cfg_attr(test, allow(dead_code))]
extern "system" fn dll_main(module: HMODULE, reason: u32, reserved: *const std::ffi::c_void) -> i32 {
    const DETACH: u32 = 0;
    const ATTACH: u32 = 1;
    match reason {
        DETACH if !reserved.is_null() => {
            shielded(Part::Start, guard::clean_exit); // the process is exiting by itself
        }
        ATTACH => {
            MODULE.store(module.0, Ordering::Relaxed);
            // SAFETY: our own handle.
            let _ = unsafe { DisableThreadLibraryCalls(module) };
            shielded(Part::Start, || start(proxy::forward(module)));
        }
        _ => {}
    }
    1
}

/// True once per process: a second copy (version.dll and xinput1_3.dll both present) only forwards.
fn is_first_copy() -> bool {
    const NAME: &str = "FF7R_LOADER_PID";
    // SAFETY: no arguments.
    let process = unsafe { GetCurrentProcessId() }.to_string();
    if std::env::var(NAME).is_ok_and(|v| v == process) {
        return false;
    }
    // SAFETY: Windows locks the environment itself.
    unsafe { std::env::set_var(NAME, process) };
    true
}

fn start(proxy: Proxy) {
    let program = win::module_path(HMODULE::default()).unwrap_or_default();
    // launcher shims, crash reporter etc.: only a forwarder
    if !program.file_name().is_some_and(|name| name.eq_ignore_ascii_case(game::EXE)) || !is_first_copy() {
        return;
    }
    safety::log_panics();
    let folder = win::module_path(module()).and_then(|p| p.parent().map(PathBuf::from)).unwrap_or_default();
    let log_folder = open_log(folder.clone());
    config::set_folder(folder);

    // SAFETY: the game's exe is mapped for the life of the process.
    let parsed = unsafe { GetModuleHandleW(None).ok().and_then(|exe| image::Image::parse(exe.0 as usize)) };
    let Some(parsed) = parsed else {
        return logln!("FATAL: could not parse game headers");
    };
    image::set_image(parsed);
    stack::set_mods(stack::scan_mods(proxy == Proxy::XInput));
    config::set_config(config::load(stack::mods()));
    show_dlss_indicator(config());
    let build = game::build_name(image().stamp);
    engine::LISTED.store(build.is_some(), Ordering::Relaxed);
    let safe = guard::start(&log_folder.join(game::STATE_NAME), image().stamp, build.is_some(), config());
    logln!(
        concat!("FF7R Loader Rust v", loader_version!(), " ({}) | {} | TimeDateStamp 0x{:08X} ({}) | base 0x{:X}"),
        proxy.file_name(),
        game::TITLE,
        image().stamp,
        build.unwrap_or("unlisted build"),
        image().base
    );
    log_system();
    stack::report_mods();
    stack::apply(image());
    cpu::apply();
    let mut counts = features::Counts::default();
    let mut manager = false;
    if safe {
        logln!(
            "SAFE MODE: the game did not get through its last start with this loader, which does not know this game \
             version, so the loader's game features are off. Update Materia, or press Apply in Materia to try again."
        );
    } else {
        let installed = features::install(image(), config());
        (counts, manager) = (installed.counts, installed.manager.is_some());
    }
    features::log_summary(counts, safe);
    start_threads(config(), safe, manager);
}

fn start_threads(c: &Config, safe: bool, manager: bool) {
    if !safe {
        if c.cvar_payload && manager {
            spawn(Part::CVars, cvars::run);
        } else if !c.cvar_payload {
            logln!("cvars: CVarPayload=0, payload disabled");
        }
        if fov::is_hooked() && c.fov.hotkeys {
            spawn(Part::Fov, fov::watch_keys);
        }
        if c.in_game_window || c.own_menu {
            spawn(Part::Window, menu::run_window);
        } else {
            logln!("window: InGameWindow=0, no Materia window");
        }
        if c.own_menu {
            spawn(Part::Menu, menu::run_overlay);
        }
    }
    if guard::is_watching() {
        spawn(Part::PatchGuard, guard::confirm);
    }
    if c.exit_guard {
        spawn(Part::ExitGuard, exit::watch);
        logln!("exit-guard: armed ({} s)", c.exit_guard_seconds);
    }
}

/// Starts a new log next to the DLL, or in %LOCALAPPDATA% when the game's folder is protected (Program Files). Returns
/// its folder.
fn open_log(folder: PathBuf) -> PathBuf {
    let open = |folder: &PathBuf| {
        let path = win::wide_path(&folder.join(game::LOG_NAME));
        win::delete_file(&path);
        log::set_path(path);
        log::writable()
    };
    if open(&folder) {
        return folder;
    }
    match std::env::var_os("LOCALAPPDATA").filter(|v| !v.is_empty()) {
        Some(local) => {
            let other = PathBuf::from(local).join(game::APPDATA_FOLDER);
            let _ = std::fs::create_dir(&other);
            open(&other);
            other
        }
        None => folder,
    }
}

/// NVIDIA's DLSS DLLs show their label when this variable is 1024, whatever the Windows-wide registry value says. Their C
/// runtime copies the environment when they load, long after this. Only this process sees it, so nothing stays behind.
fn show_dlss_indicator(c: &Config) {
    if c.dlss_indicator {
        // SAFETY: Windows locks the environment itself.
        unsafe { std::env::set_var("__NGX_SHOW_INDICATOR", "1024") };
    }
}

fn log_system() {
    type RtlGetVersion = unsafe extern "system" fn(*mut OSVERSIONINFOW) -> i32;
    let mut version = OSVERSIONINFOW { dwOSVersionInfoSize: size_of::<OSVERSIONINFOW>() as u32, ..Default::default() };
    let mut system = SYSTEM_INFO::default();
    // SAFETY: RtlGetVersion has this type since Windows 2000; both calls only fill in the structs. (GetVersionExW would
    // answer Windows 8 without a manifest.)
    unsafe {
        let get = GetModuleHandleW(w!("ntdll.dll")).ok().and_then(|ntdll| GetProcAddress(ntdll, s!("RtlGetVersion")));
        if let Some(get) = get {
            std::mem::transmute::<unsafe extern "system" fn() -> isize, RtlGetVersion>(get)(&mut version);
        }
        GetSystemInfo(&mut system);
    }
    logln!(
        "system: Windows {}.{} build {}, {} logical processors",
        version.dwMajorVersion,
        version.dwMinorVersion,
        version.dwBuildNumber,
        system.dwNumberOfProcessors
    );
}
