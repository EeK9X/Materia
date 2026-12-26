//! How the menu gets onto the game's swap chain:
//!
//! 1. A DXGI factory of the system's own dxgi.dll (never a proxy in the game folder, and no device or swap chain of
//!    ours) gets its CreateSwapChain and CreateSwapChainForHwnd hooked. Whoever creates the game's swap chain (the game,
//!    ReShade, Luma) ends up there. ReShade answers with a factory of its own: the hooks go on the system's one behind
//!    it, or the menu would be drawn before ReShade and Luma, and under their image. A DX12 swap chain is made with the
//!    command queue it presents from: the hook keeps that queue on the swap chain, and the menu's work goes there.
//! 2. Once the first swap chain exists, its Present and Present1 are hooked. The system's Present runs after ReShade's
//!    or Luma's own drawing (they hand the game a stand-in and call the real one last), so the menu lands on the finished
//!    image. A stand-in's Present is hooked too, but only used while the system's is not seen.

use super::overlay;
use crate::config::config;
use crate::hooks::{self, Original, original};
use crate::image::peek;
use crate::logln;
use crate::safety::{Part, shielded};
use crate::win::{Ptr, lock, module_path, sleep, system_folder, wide_path};
use std::ffi::c_void;
use std::ptr;
use std::sync::Mutex;
use std::sync::atomic::{AtomicBool, AtomicPtr, AtomicU32, Ordering::Relaxed};
use windows::Win32::Foundation::{HMODULE, HWND};
use windows::Win32::Graphics::Direct3D12::ID3D12CommandQueue;
use windows::Win32::Graphics::Dxgi::{
    DXGI_ADAPTER_FLAG_SOFTWARE, DXGI_PRESENT_PARAMETERS, DXGI_PRESENT_TEST, DXGI_SWAP_CHAIN_DESC,
    DXGI_SWAP_CHAIN_DESC1, DXGI_SWAP_CHAIN_FULLSCREEN_DESC, IDXGIFactory1, IDXGIFactory2, IDXGIObject, IDXGISwapChain,
    IDXGISwapChain1,
};
use windows::Win32::System::LibraryLoader::{
    GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, GetModuleHandleExW,
    GetModuleHandleW, GetProcAddress, LoadLibraryW,
};
use windows::core::{GUID, HRESULT, IUnknown, Interface, PCWSTR, s, w};

/// A DX12 swap chain's command queue is kept on it under this id (Materia's own).
pub const QUEUE_ID: GUID = GUID::from_u128(0x5d3a6c0e_8f41_4b7a_9e52_1c6d30a74f18);

/// A factory from a loaded dxgi.dll (or a mod's stand-in for it). Looked up by name: the loader doesn't link DXGI.
pub fn factory(dxgi: HMODULE) -> Option<IDXGIFactory1> {
    type Create = unsafe extern "system" fn(*const GUID, *mut Ptr) -> HRESULT;
    let mut made = ptr::null_mut();
    // SAFETY: CreateDXGIFactory1 has this type; it returns an object of the interface asked for, which is ours then.
    unsafe {
        let create = GetProcAddress(dxgi, s!("CreateDXGIFactory1"))?;
        let create = std::mem::transmute::<unsafe extern "system" fn() -> isize, Create>(create);
        create(&IDXGIFactory1::IID, &mut made).ok().ok()?;
        (!made.is_null()).then(|| IDXGIFactory1::from_raw(made))
    }
}

/// The memory of the graphics card with the most, in MB.
pub fn largest_card(dxgi: HMODULE) -> Option<u64> {
    let factory = factory(dxgi)?;
    // SAFETY: a live factory and its adapters.
    let cards = (0..).map_while(|i| unsafe { factory.EnumAdapters1(i) }.ok());
    // SAFETY: as above.
    let descriptions = cards.filter_map(|card| unsafe { card.GetDesc1() }.ok());
    let real = descriptions.filter(|d| d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE.0 as u32 == 0);
    real.map(|d| (d.DedicatedVideoMemory >> 20) as u64).max()
}

/// The system's dxgi.dll.
static SYSTEM: AtomicPtr<c_void> = AtomicPtr::new(ptr::null_mut());

/// The module that holds this code or table; null for none.
fn module_of(address: usize) -> HMODULE {
    let mut module = HMODULE::default();
    let flags = GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT;
    // SAFETY: with these flags the "name" is an address, which is only looked up.
    let found = unsafe { GetModuleHandleExW(flags, PCWSTR(address as *const u16), &mut module) };
    if found.is_ok() { module } else { HMODULE::default() }
}

fn is_system(address: usize) -> bool {
    let system = SYSTEM.load(Relaxed);
    !system.is_null() && module_of(address).0 == system
}

/// The system's object behind a mod's stand-in: ReShade hands out its own factories and swap chains, Luma and Streamline
/// their own swap chains. A stand-in keeps a pointer to the real one among its first fields. A system object is itself.
/// `None` when there is none to be found.
///
/// # Safety
/// `object` must be a COM object.
pub unsafe fn system_object<T: Interface>(object: Ptr) -> Option<T> {
    /// The table of what could be an object: it leads to code.
    fn table(object: usize) -> Option<usize> {
        let pointer = |at: usize| at.is_multiple_of(8).then(|| peek::<usize>(at)).flatten();
        let table = pointer(object)?;
        (!module_of(pointer(table)?).is_invalid()).then_some(table)
    }
    fn search<T: Interface>(object: usize, depth: u32) -> Option<T> {
        if is_system(table(object)?) {
            let object = object as Ptr;
            // SAFETY: an object with a method table of the system's dxgi.dll. The cast fails when it is of another kind
            // (an adapter, an output).
            return unsafe { IUnknown::from_raw_borrowed(&object) }?.cast().ok();
        }
        if depth == 3 {
            return None;
        }
        let fields = (1..=32).map_while(|i| peek::<usize>(object + i * 8));
        fields.filter(|&field| field != object).find_map(|field| search(field, depth + 1))
    }
    search(object as usize, 0)
}

fn module_name(code: usize) -> String {
    if is_system(code) {
        return "the system".into();
    }
    let module = module_of(code);
    let path = if module.is_invalid() { None } else { module_path(module) };
    path.and_then(|p| Some(p.file_name()?.to_string_lossy().into_owned())).unwrap_or("?".into())
}

// Present and Present1 of each kind of swap chain met (DX11 and DX12 ones can be different code): a detour of its own
// each.
const KINDS: usize = 4;

type Present = unsafe extern "system" fn(Ptr, u32, u32) -> HRESULT;
type Present1 = unsafe extern "system" fn(Ptr, u32, u32, *const DXGI_PRESENT_PARAMETERS) -> HRESULT;

/// The hooks on one method of the swap chains.
pub struct Hooked {
    what: &'static str,
    originals: [Original; KINDS],
    /// The system's own code, not a stand-in's.
    system: [AtomicBool; KINDS],
    /// Addresses of the hooked code.
    targets: Mutex<[usize; KINDS]>,
    detours: fn() -> [usize; KINDS],
}

impl Hooked {
    const fn new(what: &'static str, detours: fn() -> [usize; KINDS]) -> Self {
        Self {
            what,
            originals: [const { Original::new() }; KINDS],
            system: [const { AtomicBool::new(false) }; KINDS],
            targets: Mutex::new([0; KINDS]),
            detours,
        }
    }

    /// Hooks the method at `target`, unless that code is hooked already. `Some(true)`: hooked now, `None`: failed.
    ///
    /// # Safety
    /// `target` must be the code of this method.
    unsafe fn add(&'static self, target: usize) -> Option<bool> {
        let mut targets = lock(&self.targets);
        if targets.contains(&target) {
            return Some(false);
        }
        let Some(free) = targets.iter().position(|&t| t == 0) else {
            logln!("menu: more kinds of swap chain than expected; {} not hooked", self.what);
            return None;
        };
        self.system[free].store(is_system(target), Relaxed);
        // SAFETY: the caller promises the method; the detour has its type and calls it through this slot.
        let hooked = unsafe { hook(target, (self.detours)()[free], &self.originals[free], self.what) };
        hooked.then(|| targets[free] = target).map(|()| true)
    }

    #[cfg(test)]
    pub fn has(&self, target: usize) -> bool {
        lock(&self.targets).contains(&target)
    }
}

pub static PRESENT: Hooked = Hooked::new("Present", || {
    [
        present::<0> as *const () as usize,
        present::<1> as *const () as usize,
        present::<2> as *const () as usize,
        present::<3> as *const () as usize,
    ]
});
pub static PRESENT1: Hooked = Hooked::new("Present1", || {
    [
        present1::<0> as *const () as usize,
        present1::<1> as *const () as usize,
        present1::<2> as *const () as usize,
        present1::<3> as *const () as usize,
    ]
});

/// # Safety
/// As for `hooks::hook_now`.
unsafe fn hook(target: usize, detour: usize, slot: &'static Original, what: &str) -> bool {
    // SAFETY: as promised by the caller.
    match unsafe { hooks::hook_now(target, detour, slot) } {
        Ok(_) => true,
        Err(status) => {
            logln!("menu: hook {what} failed ({status})");
            false
        }
    }
}

/// Stand-in frames since the last system one.
static ALONE: AtomicU32 = AtomicU32::new(0);

/// One frame can pass two hooked Presents: a mod's stand-in (ReShade, Luma) and then the system's own. The menu belongs
/// on the last one; a stand-in is only used when 30 of its frames in a row brought none of the system's. Frames, not
/// time: after a hitch the stand-in's comes first again.
fn use_this_present(system: bool) -> bool {
    if system {
        ALONE.store(0, Relaxed);
        return true;
    }
    let alone = (ALONE.load(Relaxed) + 1).min(30);
    ALONE.store(alone, Relaxed);
    alone == 30
}

fn before_present(swap_chain: Ptr, flags: u32, system: bool) {
    if flags & DXGI_PRESENT_TEST.0 != 0 || !use_this_present(system) {
        return;
    }
    // SAFETY: Present was called on this swap chain, so it is alive.
    if let Some(swap_chain) = unsafe { IDXGISwapChain::from_raw_borrowed(&swap_chain) } {
        overlay::on_present(swap_chain);
    }
}

unsafe extern "system" fn present<const KIND: usize>(this: Ptr, interval: u32, flags: u32) -> HRESULT {
    shielded(Part::Menu, || before_present(this, flags, PRESENT.system[KIND].load(Relaxed)));
    // SAFETY: the original has this type and gets the caller's own arguments.
    unsafe { original::<Present>(&PRESENT.originals[KIND])(this, interval, flags) }
}

unsafe extern "system" fn present1<const KIND: usize>(
    this: Ptr,
    interval: u32,
    flags: u32,
    parameters: *const DXGI_PRESENT_PARAMETERS,
) -> HRESULT {
    shielded(Part::Menu, || before_present(this, flags, PRESENT1.system[KIND].load(Relaxed)));
    // SAFETY: the original has this type and gets the caller's own arguments.
    unsafe { original::<Present1>(&PRESENT1.originals[KIND])(this, interval, flags, parameters) }
}

/// Keeps the command queue a DX12 swap chain was made with on the swap chain (it is released with it). The first one
/// stays: the innermost creation call comes first, and its queue is the system's own.
fn keep_queue(device: &IUnknown, swap_chain: &IDXGISwapChain) {
    let (Ok(queue), Ok(object)) = (device.cast::<ID3D12CommandQueue>(), swap_chain.cast::<IDXGIObject>()) else {
        return;
    };
    // SAFETY: live objects; the first call only asks for the size.
    let kept = unsafe {
        object.GetPrivateData(&QUEUE_ID, &mut 0, ptr::null_mut()).is_err()
            && object.SetPrivateDataInterface(&QUEUE_ID, &queue).is_ok()
    };
    if kept {
        logln!("menu: DX12 swap chain; its command queue noted");
    }
}

/// The command queue of a DX12 swap chain that was made while the hooks were in place.
pub fn kept_queue(swap_chain: &IDXGISwapChain) -> Option<ID3D12CommandQueue> {
    let mut queue: Option<ID3D12CommandQueue> = None;
    let mut size = size_of::<Ptr>() as u32;
    // SAFETY: under this id there is only ever a command queue, and reading it adds a reference, which `queue` owns.
    unsafe { swap_chain.GetPrivateData(&QUEUE_ID, &mut size, (&raw mut queue).cast()) }.ok()?;
    queue
}

fn hook_present(swap_chain: &IDXGISwapChain) {
    let code = swap_chain.vtable().Present as *const () as usize;
    // SAFETY: Present of a live swap chain.
    let first = unsafe { PRESENT.add(code) };
    let second = swap_chain.cast::<IDXGISwapChain1>().map_or(Some(false), |swap_chain| {
        // SAFETY: Present1 of a live swap chain.
        unsafe { PRESENT1.add(swap_chain.vtable().Present1 as *const () as usize) }
    });
    if first == Some(true) || second == Some(true) {
        let errors = if first.is_none() || second.is_none() { " (with errors)" } else { "" };
        logln!("menu: swap chain found; Present hooked ({}){errors}", module_name(code));
    }
}

/// The game's swap chain, as whoever made it got it: its Present is hooked, and that of the system's one behind it.
///
/// # Safety
/// `swap_chain` must be null or a live swap chain, `device` null or the device or queue it was made with.
pub unsafe fn swap_chain_made(device: Ptr, swap_chain: Ptr) {
    // SAFETY: as promised by the caller; both are only borrowed.
    let (device, made) = unsafe { (IUnknown::from_raw_borrowed(&device), IUnknown::from_raw_borrowed(&swap_chain)) };
    let Some(made) = made.and_then(|made| made.cast::<IDXGISwapChain>().ok()) else { return };
    // SAFETY: a live swap chain.
    let system = unsafe { system_object::<IDXGISwapChain>(made.as_raw()) }.filter(|system| *system != made);
    for swap_chain in [Some(&made), system.as_ref()].into_iter().flatten() {
        if let Some(device) = device {
            keep_queue(device, swap_chain);
        }
        hook_present(swap_chain);
    }
}

type CreateSwapChain = unsafe extern "system" fn(Ptr, Ptr, *const DXGI_SWAP_CHAIN_DESC, *mut Ptr) -> HRESULT;
type CreateSwapChainForHwnd = unsafe extern "system" fn(
    Ptr,
    Ptr,
    HWND,
    *const DXGI_SWAP_CHAIN_DESC1,
    *const DXGI_SWAP_CHAIN_FULLSCREEN_DESC,
    Ptr,
    *mut Ptr,
) -> HRESULT;
static CREATE: Original = Original::new();
static CREATE_FOR_HWND: Original = Original::new();

unsafe extern "system" fn create_swap_chain(
    this: Ptr,
    device: Ptr,
    description: *const DXGI_SWAP_CHAIN_DESC,
    out: *mut Ptr,
) -> HRESULT {
    // SAFETY: the original has this type and gets the caller's own arguments; it filled in `out` when it succeeded.
    unsafe {
        let result = original::<CreateSwapChain>(&CREATE)(this, device, description, out);
        if result.is_ok() && !out.is_null() {
            shielded(Part::Menu, || swap_chain_made(device, *out));
        }
        result
    }
}

unsafe extern "system" fn create_swap_chain_for_hwnd(
    this: Ptr,
    device: Ptr,
    window: HWND,
    description: *const DXGI_SWAP_CHAIN_DESC1,
    fullscreen: *const DXGI_SWAP_CHAIN_FULLSCREEN_DESC,
    output: Ptr,
    out: *mut Ptr,
) -> HRESULT {
    // SAFETY: as above.
    unsafe {
        let create = original::<CreateSwapChainForHwnd>(&CREATE_FOR_HWND);
        let result = create(this, device, window, description, fullscreen, output, out);
        if result.is_ok() && !out.is_null() {
            shielded(Part::Menu, || swap_chain_made(device, *out));
        }
        result
    }
}

/// Hooks the creation of swap chains, before the game makes its own.
pub fn install() {
    // Wait until the process has loaded a dxgi.dll by name (the game's import, or ReShade's or Luma's in the game
    // folder): loading the system's copy first could make a later load by name return it instead of theirs.
    let loaded = || {
        // SAFETY: a NUL-terminated name.
        unsafe { GetModuleHandleW(w!("dxgi.dll")) }.is_ok()
    };
    if !(0..12000).any(|_| {
        let loaded = loaded();
        if !loaded {
            sleep(50);
        }
        loaded
    }) {
        return logln!("menu: the game loaded no dxgi.dll; menu off");
    }
    let Some(folder) = system_folder() else { return };
    let path = wide_path(&folder.join("dxgi.dll"));
    // SAFETY: a NUL-terminated path of a Windows DLL. It stays loaded.
    let system = unsafe { LoadLibraryW(PCWSTR(path.as_ptr())) }.ok();
    let Some((system, made)) = system.and_then(|dll| Some((dll, factory(dll)?))) else {
        return logln!("menu: no DXGI factory; menu off");
    };
    hook_creation(system, made);
}

/// `made`: what the system's dxgi.dll answered when asked for a factory, maybe through another mod.
pub fn hook_creation(system: HMODULE, made: IDXGIFactory1) {
    SYSTEM.store(system.0, Relaxed);
    // SAFETY: a live factory.
    let real = unsafe { system_object::<IDXGIFactory1>(made.as_raw()) };
    logln!(
        "menu: {}",
        match &real {
            Some(real) if *real == made => "the system's DXGI factory",
            Some(_) => "another mod's DXGI factory, with the system's behind it",
            None => "another mod's DXGI factory",
        }
    );
    let factory = real.unwrap_or(made);
    if !hooks::start() {
        return logln!("menu: hooks can't be made; menu off");
    }
    // SAFETY: two methods of live factories; the detours have their types.
    let mut ok = unsafe {
        let create = factory.vtable().base__.CreateSwapChain as *const () as usize;
        hook(create, create_swap_chain as *const () as usize, &CREATE, "CreateSwapChain")
    };
    if let Ok(factory) = factory.cast::<IDXGIFactory2>() {
        // SAFETY: as above.
        ok &= unsafe {
            let create = factory.vtable().CreateSwapChainForHwnd as *const () as usize;
            let detour = create_swap_chain_for_hwnd as *const () as usize;
            hook(create, detour, &CREATE_FOR_HWND, "CreateSwapChainForHwnd")
        };
    }
    overlay::hook_cursor();
    let incomplete = if ok { "" } else { " [hooks incomplete]" };
    logln!("menu: waiting for the game's swap chain (key 0x{:02X}){incomplete}", config().own_menu_key);
}
