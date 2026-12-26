//! Materia's window in the ReShade overlay and Materia's own in-game menu.
//!
//! `window`: the contents of both. `save`: the files. `overlay` and `dxgi`: Materia's own menu on the game's swap chain.
//! `gui`: the C++ side (Dear ImGui, and ReShade's add-on API).

mod dxgi;
mod gui;
mod overlay;
mod save;
#[cfg(test)]
mod tests;
mod window;

use crate::config::config;
use crate::safety::{Part, shielded};
use crate::win::{module_path, sleep};
use crate::{logln, module};
use gui::ReShade;
use std::ffi::c_int;
use std::sync::atomic::{AtomicBool, Ordering::Relaxed};
use windows::Win32::Foundation::HMODULE;
use windows::Win32::System::LibraryLoader::GetProcAddress;
use windows::Win32::System::ProcessStatus::K32EnumProcessModules;
use windows::Win32::System::Threading::GetCurrentProcess;
use windows::core::s;

/// ReShade's own window is open: Materia's menu steps aside.
static RESHADE_OPEN: AtomicBool = AtomicBool::new(false);

fn reshade_is_open() -> bool {
    RESHADE_OPEN.load(Relaxed)
}

extern "C" fn reshade_opened(open: c_int) {
    RESHADE_OPEN.store(open != 0, Relaxed);
}

extern "C" fn draw_in_reshade() {
    shielded(Part::Window, || {
        // SAFETY: ReShade calls this while its window shows Materia's.
        window::show(&window::PAGES, |view, changes| unsafe { gui::draw_in_reshade(view, changes) });
    });
}

/// The module that has ReShade's add-on functions, whatever its name is (dxgi.dll, d3d11.dll, ReShade64.dll).
fn find_reshade() -> Option<HMODULE> {
    let mut modules = [HMODULE::default(); 1024];
    let mut bytes = 0;
    // SAFETY: the array's size goes along with it.
    unsafe {
        K32EnumProcessModules(GetCurrentProcess(), modules.as_mut_ptr(), size_of_val(&modules) as u32, &mut bytes)
    }
    .ok()
    .ok()?;
    let count = bytes as usize / size_of::<HMODULE>();
    modules.into_iter().take(count).find(|&m| {
        // SAFETY: a loaded module; one that was unloaded since then has no functions.
        let has = |name| unsafe { GetProcAddress(m, name) }.is_some();
        m != module() && has(s!("ReShadeRegisterAddon")) && has(s!("ReShadeRegisterOverlay"))
    })
}

/// The thread that waits for ReShade and adds the Materia window to its overlay ([Features] InGameWindow, or OwnMenu,
/// which has to know when ReShade's own window is open). ReShade may load before or after the loader, also as
/// ReShade64.dll beside Luma.
pub fn run_window() {
    const TRIES: u32 = 12000; // 10 minutes
    let found = (0..TRIES).find_map(|_| {
        let found = find_reshade();
        if found.is_none() {
            sleep(50);
        }
        found
    });
    let Some(reshade) = found else {
        return logln!("window: ReShade not loaded; no Materia window");
    };
    sleep(250); // a ReShade that is still loading finishes its DllMain
    add_to_reshade(module(), reshade);
}

fn add_to_reshade(this: HMODULE, reshade: HMODULE) {
    let path = module_path(reshade).unwrap_or_default();
    let name = path.file_name().unwrap_or_default().to_string_lossy();
    // SAFETY: ReShade's functions were just found there; it stays loaded, and so does this DLL.
    let Some(addon) = (unsafe { ReShade::join(this, reshade) }) else {
        return logln!(
            "window: {name} refused the add-on (disabled in its Add-ons tab, or a ReShade older than 6.6); no Materia \
             window"
        );
    };
    if config().own_menu {
        addon.watch(reshade_opened);
    }
    if !config().in_game_window {
        return logln!("window: InGameWindow=0, no Materia window in {name}");
    }
    if !window::start() {
        addon.leave();
        return logln!("window: no worker thread; no Materia window");
    }
    addon.add_window(draw_in_reshade);
    logln!("window: Materia window added to {name} (Home opens the overlay)");
}

/// The thread that hooks the game's swap chain for Materia's own menu ([Features] OwnMenu).
pub fn run_overlay() {
    dxgi::install();
}
