//! Stand-ins for the mods the menu shares the screen with.

use crate::win::Ptr;
use std::cell::Cell;
use std::ffi::{c_char, c_void};
use std::sync::atomic::{AtomicUsize, Ordering::Relaxed};
use windows::Win32::Foundation::{E_FAIL, E_NOTIMPL, S_OK};
use windows::Win32::Graphics::Dxgi::{DXGI_PRESENT, DXGI_SWAP_CHAIN_DESC, IDXGISwapChain};
use windows::core::{HRESULT, IUnknown, Interface};

// ReShade, as far as an add-on sees it: this program exports its functions, and does with the events what ReShade 6.9.1
// does (seen with its real DLL): reshade_overlay on every frame once someone listens, reshade_open_overlay when it opens
// or closes.
std::arch::global_asm!(
    r#".section .drectve,"yn""#,
    r#".ascii " -export:ReShadeRegisterAddon -export:ReShadeUnregisterAddon -export:ReShadeRegisterEvent""#,
    r#".ascii " -export:ReShadeRegisterOverlay -export:ReShadeGetImGuiFunctionTable""#,
    ".text",
);

type Callback = AtomicUsize;
static WINDOW: Callback = AtomicUsize::new(0);
static EVERY_FRAME: Callback = AtomicUsize::new(0);
static OPENED: Callback = AtomicUsize::new(0);
static GONE: Callback = AtomicUsize::new(0);

unsafe extern "C" {
    fn materia_test_table() -> *const c_void;
    fn materia_test_frame(width: i32, height: i32, window: extern "C" fn(Ptr));
}

#[unsafe(no_mangle)]
extern "C" fn ReShadeRegisterAddon(_module: Ptr, version: u32) -> bool {
    version == 20
}
#[unsafe(no_mangle)]
extern "C" fn ReShadeUnregisterAddon(_module: Ptr) {}
#[unsafe(no_mangle)]
extern "C" fn ReShadeGetImGuiFunctionTable(version: u32) -> *const c_void {
    assert_eq!(version, 19250, "the Dear ImGui of ReShade's table");
    // SAFETY: no arguments.
    unsafe { materia_test_table() }
}
#[unsafe(no_mangle)]
extern "C" fn ReShadeRegisterOverlay(_title: *const c_char, draw: usize) {
    WINDOW.store(draw, Relaxed);
}
#[unsafe(no_mangle)]
extern "C" fn ReShadeRegisterEvent(event: u32, callback: usize) {
    match event {
        10 => GONE.store(callback, Relaxed),
        81 => EVERY_FRAME.store(callback, Relaxed),
        86 => OPENED.store(callback, Relaxed),
        _ => panic!("event {event}"),
    }
}

pub mod reshade {
    use super::*;

    fn call<F: Copy>(callback: &Callback, call: impl FnOnce(F)) -> bool {
        let at = callback.load(Relaxed);
        if at != 0 {
            // SAFETY: an address and its type, as ReShadeRegisterEvent and ReShadeRegisterOverlay got it.
            call(unsafe { std::mem::transmute_copy::<usize, F>(&at) });
        }
        at != 0
    }
    pub fn is_watched() -> bool {
        OPENED.load(Relaxed) != 0 && GONE.load(Relaxed) != 0
    }
    pub fn open(open: bool) {
        assert!(call(&OPENED, |f: extern "C" fn(Ptr, bool, i32) -> bool| assert!(!f(std::ptr::null_mut(), open, 2))));
    }
    /// Its effect runtime goes without closing the window.
    pub fn starts_over() {
        assert!(call(&GONE, |f: extern "C" fn(Ptr)| f(std::ptr::null_mut())));
    }
    pub fn frame() {
        call(&EVERY_FRAME, |f: extern "C" fn(Ptr)| f(std::ptr::null_mut()));
    }
    /// A frame with Materia's window in ReShade's. The menu's Dear ImGui has to run on DX11.
    pub fn draw(width: i32, height: i32) {
        // SAFETY: the callback has the type ReShade calls.
        assert!(call(&WINDOW, |f: extern "C" fn(Ptr)| unsafe { materia_test_frame(width, height, f) }));
    }
}

/// A mod's own factory or swap chain (ReShade, Luma) with the system's one behind it, 19 fields in as Luma 3.1 has it.
/// Its Present counts a frame and calls the system's; the menu must not draw on its buffer.
#[repr(C)]
pub struct StandIn {
    table: *const [usize; 40],
    fields: [usize; 18],
    real: IUnknown,
    pub presents: Cell<u32>,
    pub buffers: Cell<u32>,
}

impl StandIn {
    pub fn new(real: IUnknown) -> Box<Self> {
        let mut table = [none as *const () as usize; 40];
        table[0] = query_interface as *const () as usize;
        (table[1], table[2]) = (count as *const () as usize, count as *const () as usize);
        // A swap chain's.
        (table[7], table[9]) = (buffer as *const () as usize, buffer as *const () as usize);
        table[8] = present as *const () as usize;
        table[12] = description as *const () as usize;
        let mut fields = [0; 18];
        // A mod that hooks keeps the system's method table too: that is no object.
        // SAFETY: an object starts with its table.
        fields[0] = unsafe { *real.as_raw().cast::<usize>() };
        let table = Box::leak(Box::new(table));
        Box::new(Self { table, fields, real, presents: Cell::new(0), buffers: Cell::new(0) })
    }
    pub fn object(&self) -> Ptr {
        std::ptr::from_ref(self).cast_mut().cast()
    }
}

/// # Safety
/// `this` must be a stand-in's.
unsafe fn stand_in<'a>(this: Ptr) -> &'a StandIn {
    // SAFETY: as promised by the caller.
    unsafe { &*this.cast::<StandIn>() }
}
/// The system's swap chain behind it.
fn real(this: &StandIn) -> IDXGISwapChain {
    this.real.cast().unwrap()
}

unsafe extern "system" fn query_interface(this: Ptr, _id: Ptr, out: *mut Ptr) -> HRESULT {
    // SAFETY: the caller's variable.
    unsafe { *out = this };
    S_OK
}
unsafe extern "system" fn count(_this: Ptr) -> u32 {
    2
}
unsafe extern "system" fn none(_this: Ptr) -> HRESULT {
    E_NOTIMPL
}
unsafe extern "system" fn buffer(this: Ptr) -> HRESULT {
    // SAFETY: called on a stand-in.
    let this = unsafe { stand_in(this) };
    this.buffers.set(this.buffers.get() + 1);
    E_FAIL
}
unsafe extern "system" fn present(this: Ptr, interval: u32, flags: u32) -> HRESULT {
    // SAFETY: called on a stand-in, whose real swap chain is alive.
    unsafe {
        let this = stand_in(this);
        this.presents.set(this.presents.get() + 1);
        real(this).Present(interval, DXGI_PRESENT(flags))
    }
}
unsafe extern "system" fn description(this: Ptr, out: *mut DXGI_SWAP_CHAIN_DESC) -> HRESULT {
    // SAFETY: called on a stand-in, whose real swap chain is alive; `out` is the caller's variable.
    match unsafe { real(stand_in(this)).GetDesc() } {
        Ok(description) => {
            // SAFETY: as above.
            unsafe { *out = description };
            S_OK
        }
        Err(e) => e.code(),
    }
}
