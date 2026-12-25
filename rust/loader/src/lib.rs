//! Materia's in-game loader for FINAL FANTASY VII REMAKE INTERGRADE. One DLL that forwards version.dll or xinput1_3.dll
//! (whichever name it has) to the system's and adds Materia's features to the game.

mod config;
mod cvars;
mod fov;
mod game;
mod hooks;
mod image;
mod log;
mod menu;
#[path = "../../app/src/options.rs"]
mod options;
mod safety;
mod stack;
mod win;

use std::sync::atomic::{AtomicPtr, Ordering};
use windows::Win32::Foundation::HMODULE;

/// The version Materia reads from the DLL and the log ("FF7R Loader Rust v<version> ").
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
