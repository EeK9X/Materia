//! The engine hooks: developer console, input while it is open, loose files, and the resolution from Engine.ini. They
//! replace FFVIIHook's.

use crate::cvars::{self, Manager, SET_BY_CODE, SET_BY_MASK, SET_BY_SCALABILITY};
use crate::hooks::{Original, original};
use crate::image::{Image, image, peek, readable};
use crate::safety::{Part, shielded};
use crate::win::{Ptr, W, file_exists_at, wide_at};
use crate::{game, logln};
use std::sync::atomic::{AtomicBool, AtomicPtr, AtomicU8, AtomicU32, AtomicUsize, Ordering::Relaxed};
use windows::core::{PCWSTR, w};

/// This game build is in `game::BUILDS`.
pub static LISTED: AtomicBool = AtomicBool::new(false);

// ---- developer console ----

/// StaticConstructObject_Internal: class, outer, name, flags, internal flags, template, copy transients, instance
/// graph, assume template is archetype.
pub type ConstructObject = unsafe extern "C-unwind" fn(Ptr, Ptr, u64, u32, u32, Ptr, u64, Ptr, u64) -> Ptr;
pub type ViewportInit = unsafe extern "C-unwind" fn(Ptr, Ptr);

pub static CONSTRUCT_OBJECT: Original = Original::new();
/// Address of the GEngine global; 0: not found.
pub static GENGINE: AtomicUsize = AtomicUsize::new(0);
pub static VIEWPORT_INIT: Original = Original::new();

/// The console built last, its count, and why it wasn't built.
static LAST_CONSOLE: AtomicPtr<std::ffi::c_void> = AtomicPtr::new(std::ptr::null_mut());
static CONSOLE_MADE: AtomicBool = AtomicBool::new(false);
static CONSOLE_SKIPS: AtomicU32 = AtomicU32::new(0);

fn console_skipped(why: &str) {
    if CONSOLE_SKIPS.fetch_add(1, Relaxed) < 3 {
        logln!("dev console: skipped, {why}");
    }
}

/// The engine's console class when this viewport needs a console. The class and the viewport's console slot are fixed
/// offsets into engine objects. They are checked before use, so an engine layout that moved (a game update) costs the
/// console, not the game: the class must be a live object, and the slot must be empty (a shipping game never fills it).
fn console_class(viewport: Ptr) -> Option<Ptr> {
    let engine = peek::<usize>(GENGINE.load(Relaxed)).filter(|&e| e != 0)?;
    if viewport.is_null() {
        return None;
    }
    let class = peek::<usize>(engine + game::ENGINE_CONSOLE_CLASS).unwrap_or(0) as Ptr;
    let current = peek::<usize>(viewport as usize + game::VIEWPORT_CONSOLE);
    let skip = match current {
        _ if !image().is_object(class, 0) => "the engine's console class is not where it was",
        None => "the viewport is not readable",
        Some(console) if console != 0 && console == LAST_CONSOLE.load(Relaxed) as usize => return None, // it stays
        // unknown build: the slot may be something else
        Some(console) if console != 0 && !LISTED.load(Relaxed) => "the viewport already has a console",
        Some(_) => return Some(class),
    };
    console_skipped(skip);
    None
}

fn store_console(viewport: Ptr, console: Ptr) {
    if !image().is_object(console, 0) {
        return console_skipped("the engine did not build a console object");
    }
    // SAFETY: `console_class` read this slot of the viewport just before.
    unsafe { viewport.byte_add(game::VIEWPORT_CONSOLE).cast::<Ptr>().write_unaligned(console) };
    LAST_CONSOLE.store(console, Relaxed);
    if !CONSOLE_MADE.swap(true, Relaxed) {
        logln!("dev console: created UConsole 0x{:X} for viewport 0x{:X}", console as usize, viewport as usize);
    }
}

/// # Safety
/// Called by the game in place of the viewport client's init.
pub unsafe extern "C-unwind" fn viewport_init_hook(viewport: Ptr, context: Ptr) {
    let null = std::ptr::null_mut();
    if let Some(class) = shielded(Part::Console, || console_class(viewport)).flatten() {
        // SAFETY: the engine's own function with a class and an outer object it knows.
        let console =
            unsafe { original::<ConstructObject>(&CONSTRUCT_OBJECT)(class, viewport, 0, 0, 0, null, 0, null, 0) };
        shielded(Part::Console, || store_console(viewport, console));
    }
    // SAFETY: the original has this type and gets the game's own arguments.
    unsafe { original::<ViewportInit>(&VIEWPORT_INIT)(viewport, context) };
}

// ---- input while the console is open ----
//
// These hooks pass any argument list on untouched, so they are written in assembly and jump to the original.

static CONSOLE_OPEN: AtomicU8 = AtomicU8::new(0);
pub static INPUT_A: Original = Original::new();
pub static INPUT_B: Original = Original::new();
pub static CONSOLE_STATE: Original = Original::new();

macro_rules! input_hook {
    ($name:ident, $original:ident) => {
        /// The game's input handler returns at once while the console is open.
        #[unsafe(naked)]
        pub extern "C" fn $name() {
            std::arch::naked_asm!(
                "cmp byte ptr [rip + {open}], 0",
                "jne 2f",
                "jmp qword ptr [rip + {original}]",
                "2: xor eax, eax",
                "ret",
                open = sym CONSOLE_OPEN,
                original = sym $original,
            )
        }
    };
}
input_hook!(input_a_hook, INPUT_A);
input_hook!(input_b_hook, INPUT_B);

/// Notes the console's new state (second argument, 0 = closed).
#[unsafe(naked)]
pub extern "C" fn console_state_hook() {
    std::arch::naked_asm!(
        "test edx, edx",
        "setne byte ptr [rip + {open}]",
        "jmp qword ptr [rip + {original}]",
        open = sym CONSOLE_OPEN,
        original = sym CONSOLE_STATE,
    )
}

// ---- loose files ----

pub type PakExists = unsafe extern "C-unwind" fn(Ptr, *const u16, *mut Ptr) -> u64;
pub static PAK_EXISTS: Original = Original::new();
pub static LOOSE_FILE: Original = Original::new();

/// True for a path that goes up out of the engine's folder, as the paths of Engine.ini and loose game files do.
fn goes_up(path: &[u16]) -> bool {
    const UP: [u16; 9] = [46, 46, 47, 46, 46, 47, 46, 46, 47]; // "../../../"
    path.windows(UP.len()).any(|w| w == UP)
}

/// A loose file reached through a "../../../" path is reported as not in the pak, so the engine reads the loose copy.
///
/// # Safety
/// Called by the game in place of FPakPlatformFile::FindFileInPakFiles.
pub unsafe extern "C-unwind" fn pak_exists_hook(this: Ptr, path: *const u16, pak: *mut Ptr) -> u64 {
    // SAFETY: `pak` is null or the game's variable for the pak file; `path` is null or a NUL-terminated path.
    let path_text = unsafe {
        if !pak.is_null() {
            pak.write(std::ptr::null_mut());
        }
        wide_at(path)
    };
    if shielded(Part::LooseFiles, || goes_up(path_text) && file_exists_at(PCWSTR(path))) == Some(true) {
        return 0;
    }
    // SAFETY: the original has this type and gets the game's own arguments.
    unsafe { original::<PakExists>(&PAK_EXISTS)(this, path, pak) }
}

/// FPakPlatformFile::IsNonPakFilenameAllowed: every loose file may be read (this lets Engine.ini through).
pub extern "C" fn loose_file_hook(_this: Ptr, _path: Ptr) -> u64 {
    1
}

// ---- resolution from Engine.ini ----
//
// FConsoleVariable<FString>::Set(this, value, flags) is hooked. The game's settings code writes r.SetRes at
// ECVF_SetByCode, which outranks Engine.ini (ECVF_SetBySystemSettingsIni). The write is dropped only while r.SetRes
// holds a value set by an ini file, a device profile or the command line, so the in-game resolution menu keeps working
// when no Engine.ini resolution is configured.

pub type CVarSet = unsafe extern "C-unwind" fn(Ptr, *const u16, u32);
pub static CVAR_SET: Original = Original::new();
/// Address of the game's own pointer to r.SetRes; 0: not found, the console manager is asked by name.
pub static SETRES: AtomicUsize = AtomicUsize::new(0);
/// r.SetRes as the console manager gave it, and how often it was asked.
static SETRES_BY_NAME: AtomicPtr<std::ffi::c_void> = AtomicPtr::new(std::ptr::null_mut());
static SETRES_TRIES: AtomicU32 = AtomicU32::new(0);
static SETRES_LOGS: AtomicU32 = AtomicU32::new(0);
/// Lookups by name before giving up (the CVar registers early).
const MAX_TRIES: u32 = 4096;

/// Where a CVar object keeps its flags and its text value; read from the hooked code at the start.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Layout {
    pub flags: Option<usize>,
    pub value: Option<usize>,
}

static NO_LAYOUT: Layout = Layout { flags: None, value: None };
static LAYOUT: crate::win::Published<Layout> = crate::win::Published::new(&NO_LAYOUT);

pub fn set_layout(layout: Layout) {
    LAYOUT.set(layout);
}

/// Reads the two offsets from the code of Set:
/// - CanChange (the first call in Set): `mov r32,[rcx+FLAGS]` ... `and r32,0FF000000h`
/// - Set itself: `cmp [rbp+VALUE],rsi` (rbp = this)
pub fn find_layout(image: &Image, set: usize) -> Layout {
    let code = image.bytes(set, 0x60).unwrap_or(&[]);
    let value = code.windows(4).find(|w| w[..3] == [0x48, 0x39, 0x75]).map(|w| usize::from(w[3]));
    let first_call = code[..code.len().min(0x30)].windows(5).position(|w| w[0] == 0xE8);
    let can_change = first_call.and_then(|at| image.rip_target(set + at, 1, 5)).filter(|at| image.text.contains(at));
    let flags = can_change.and_then(|at| flags_offset(image.bytes(at, 0x58)?));
    Layout { flags, value }
}

fn flags_offset(code: &[u8]) -> Option<usize> {
    (0..=0x3D).find_map(|j| {
        let &[0x8B, modrm, offset] = code.get(j..j + 3)? else { return None }; // mov r32,[rcx+disp8]
        let rex = j > 0 && code[j - 1] & 0xF0 == 0x40; // with a prefix it is another register or width
        if modrm & 0xC7 != 0x41 || rex {
            return None;
        }
        let and = [0x81, 0xE0 | (modrm >> 3 & 7), 0, 0, 0, 0xFF];
        code.get(j + 3..j + 24)?.windows(6).any(|w| w == and).then_some(offset.into())
    })
}

/// The r.SetRes CVar: the game's own pointer, or the console manager's answer, asked until it has one.
fn setres() -> Ptr {
    let own = SETRES.load(Relaxed);
    if own != 0 {
        return image().read::<usize>(own).unwrap_or(0) as Ptr;
    }
    let known = SETRES_BY_NAME.load(Relaxed);
    if !known.is_null() || SETRES_TRIES.load(Relaxed) >= MAX_TRIES {
        return known;
    }
    let Some(manager) = Manager::get() else { return known };
    // SAFETY: the name ends with a NUL.
    if let Some(cvar) = unsafe { manager.find_at(w!("r.SetRes")) } {
        SETRES_BY_NAME.store(cvar.address(), Relaxed);
        logln!("KeepIniResolution: r.SetRes found by name");
        return cvar.address();
    }
    if SETRES_TRIES.fetch_add(1, Relaxed) + 1 == MAX_TRIES {
        logln!("KeepIniResolution: r.SetRes not found by name; the feature is off");
    }
    known
}

/// The text value of r.SetRes.
fn current_value<'a>(cvar: Ptr) -> Option<&'a [u16]> {
    let text = peek::<usize>(cvar as usize + LAYOUT.get().value?)? as *const u16;
    // SAFETY: the engine keeps the value NUL-terminated, and the memory is readable.
    (!text.is_null() && readable(text as usize, 4)).then(|| unsafe { wide_at(text) })
}

/// True when r.SetRes holds a value the game must not replace.
fn holds_ini_value(cvar: Ptr) -> bool {
    if let Some(flags) = LAYOUT.get().flags {
        let by = peek::<u32>(cvar as usize + flags).unwrap_or(0) & SET_BY_MASK;
        return by > SET_BY_SCALABILITY && by < SET_BY_CODE;
    }
    // without the flags' offset: unless it is still one of the engine's defaults
    current_value(cvar)
        .is_some_and(|now| !game::SETRES_DEFAULTS.iter().any(|d| now.iter().copied().eq(d.encode_utf16())))
}

/// Whether the game's write is dropped; logs the first ones.
fn keeps_resolution(cvar: Ptr, asked: *const u16) -> bool {
    if cvar.is_null() || cvar != setres() {
        return false;
    }
    let keep = holds_ini_value(cvar);
    if SETRES_LOGS.fetch_add(1, Relaxed) < 12 {
        // SAFETY: null or the NUL-terminated value the game passed.
        let asked = if asked.is_null() { &[b'?'.into()] } else { unsafe { wide_at(asked) } };
        if keep {
            let now = current_value(cvar).unwrap_or(&[b'?' as u16]);
            logln!("KeepIniResolution: kept r.SetRes {} (game asked for {})", W(now), W(asked));
        } else {
            logln!("resolution: game set r.SetRes {}", W(asked));
        }
    }
    keep
}

/// # Safety
/// Called by the game in place of FConsoleVariable<FString>::Set.
pub unsafe extern "C-unwind" fn cvar_set_hook(cvar: Ptr, value: *const u16, flags: u32) {
    if flags & SET_BY_MASK == SET_BY_CODE && shielded(Part::Resolution, || keeps_resolution(cvar, value)) == Some(true)
    {
        return;
    }
    // SAFETY: the original has this type and gets the game's own arguments.
    unsafe { original::<CVarSet>(&CVAR_SET)(cvar, value, flags) };
}

/// The slot of Set in a CVar's vtable, which the payload calls.
pub const SET_SLOT: usize = cvars::SET;

/// Puts everything back as before the first start.
#[cfg(test)]
pub fn reset() {
    for original in
        [&CONSTRUCT_OBJECT, &VIEWPORT_INIT, &INPUT_A, &INPUT_B, &CONSOLE_STATE, &PAK_EXISTS, &LOOSE_FILE, &CVAR_SET]
    {
        original.set(std::ptr::null_mut());
    }
    GENGINE.store(0, Relaxed);
    SETRES.store(0, Relaxed);
    SETRES_BY_NAME.store(std::ptr::null_mut(), Relaxed);
    SETRES_TRIES.store(0, Relaxed);
    LAST_CONSOLE.store(std::ptr::null_mut(), Relaxed);
    CONSOLE_MADE.store(false, Relaxed);
    CONSOLE_SKIPS.store(0, Relaxed);
    LAYOUT.set(NO_LAYOUT);
}
