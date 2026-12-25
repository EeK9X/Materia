//! MinHook (src/minhook, C).

use crate::win::Ptr;
use std::mem::size_of;
use std::sync::atomic::{AtomicPtr, Ordering};

unsafe extern "system" {
    fn MH_Initialize() -> i32;
    #[cfg(test)]
    fn MH_Uninitialize() -> i32;
    fn MH_CreateHook(target: Ptr, detour: Ptr, original: *mut Ptr) -> i32;
    fn MH_RemoveHook(target: Ptr) -> i32;
    fn MH_EnableHook(target: Ptr) -> i32;
    fn MH_QueueEnableHook(target: Ptr) -> i32;
    fn MH_ApplyQueued() -> i32;
}

const OK: i32 = 0;
const ALREADY_INITIALIZED: i32 = 1;
const ALREADY_CREATED: i32 = 3;

/// Where MinHook puts the way to a hooked function's own code. Null: not hooked.
#[repr(transparent)]
pub struct Original(AtomicPtr<std::ffi::c_void>);

impl Original {
    pub const fn new() -> Self {
        Self(AtomicPtr::new(std::ptr::null_mut()))
    }
    pub fn get(&self) -> Ptr {
        self.0.load(Ordering::Acquire)
    }
    #[cfg(test)]
    pub fn set(&self, to: Ptr) {
        self.0.store(to, Ordering::Release);
    }
}

/// The hooked function's own code, as a function pointer.
///
/// # Safety
/// `F` must be the function's type, and the hook must be in place.
pub unsafe fn original<F: Copy>(slot: &Original) -> F {
    const { assert!(size_of::<F>() == size_of::<Ptr>()) };
    // SAFETY: the caller promises the type; hooks only run after MinHook filled in the slot.
    unsafe { std::mem::transmute_copy::<Ptr, F>(&slot.get()) }
}

/// Starts MinHook; true when it runs already.
pub fn start() -> bool {
    // SAFETY: no arguments.
    matches!(unsafe { MH_Initialize() }, OK | ALREADY_INITIALIZED)
}

/// Creates a hook that `apply_queued` switches on. `Err` names the call that failed.
///
/// # Safety
/// `target` must be the start of a function, `detour` a function of the same type that calls it through `slot`.
pub unsafe fn queue(target: usize, detour: usize, slot: &'static Original) -> Result<(), &'static str> {
    // SAFETY: the caller promises matching functions; `slot` is where MinHook writes the pointer.
    unsafe {
        if MH_CreateHook(target as Ptr, detour as Ptr, slot.0.as_ptr()) != OK {
            return Err("MH_CreateHook");
        }
        if MH_QueueEnableHook(target as Ptr) != OK {
            return Err("MH_QueueEnableHook");
        }
    }
    Ok(())
}

/// Switches on every queued hook in one pass over the game's threads. `Err` has MinHook's status.
pub fn apply_queued() -> Result<(), i32> {
    // SAFETY: no arguments.
    match unsafe { MH_ApplyQueued() } {
        OK => Ok(()),
        status => Err(status),
    }
}

pub fn remove(target: usize) {
    // SAFETY: MinHook ignores an address it hasn't hooked.
    unsafe { MH_RemoveHook(target as Ptr) };
}

/// Creates a hook and switches it on at once (after `start`). `Ok(false)`: that function is hooked already, and `slot`
/// stays as it is. `Err` has MinHook's status.
///
/// # Safety
/// As for `queue`.
pub unsafe fn hook_now(target: usize, detour: usize, slot: &'static Original) -> Result<bool, i32> {
    // SAFETY: the caller promises matching functions; `slot` is where MinHook writes the pointer.
    unsafe {
        match MH_CreateHook(target as Ptr, detour as Ptr, slot.0.as_ptr()) {
            OK => {}
            ALREADY_CREATED => return Ok(false),
            status => return Err(status),
        }
        match MH_EnableHook(target as Ptr) {
            OK => Ok(true),
            status => Err(status),
        }
    }
}

/// Removes every hook.
#[cfg(test)]
pub fn stop() {
    // SAFETY: no arguments.
    unsafe { MH_Uninitialize() };
}
