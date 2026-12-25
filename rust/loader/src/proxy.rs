//! Export forwarding. The same DLL works as version.dll or xinput1_3.dll: it forwards the exports of the system's DLL
//! with its own file name. Materia installs it as xinput1_3.dll, because a Windows compatibility setting on the game's
//! exe (like "Disable fullscreen optimizations") makes Windows load its version.dll before the game, and a version.dll
//! next to the game then never loads.
//!
//! exports.def gives the exports their names and ordinals; each one is a jump through `TARGETS`.

use crate::win::{Ptr, module_path, system_folder, wide_path};
use std::ffi::CString;
use std::sync::atomic::{AtomicPtr, Ordering};
use windows::Win32::Foundation::HMODULE;
use windows::Win32::System::LibraryLoader::{GetProcAddress, LoadLibraryW};
use windows::core::{PCSTR, PCWSTR};

const COUNT: usize = 28;
const FIRST_XINPUT: usize = 17;

/// Where the exports jump: the system's functions, or `nothing` until they are found.
static TARGETS: [AtomicPtr<std::ffi::c_void>; COUNT] = [const { AtomicPtr::new(nothing as Ptr) }; COUNT];

/// Stands in for a function the system doesn't have: returns 0.
extern "system" fn nothing() -> usize {
    0
}

/// `index name`: writes the jump `thunk_<name>` that exports.def refers to, and lists the name.
macro_rules! forwards {
    ($($index:literal $name:ident)*) => {
        std::arch::global_asm!(
            ".text",
            $(concat!(
                ".balign 16\n.globl thunk_", stringify!($name), "\nthunk_", stringify!($name),
                ":\njmp qword ptr [rip + {targets} + 8 * ", $index, "]"
            ),)*
            targets = sym TARGETS
        );
        const NAMES: [&str; COUNT] = [$(stringify!($name)),*];
    };
}
forwards! {
    0 GetFileVersionInfoA
    1 GetFileVersionInfoByHandle
    2 GetFileVersionInfoExA
    3 GetFileVersionInfoExW
    4 GetFileVersionInfoSizeA
    5 GetFileVersionInfoSizeExA
    6 GetFileVersionInfoSizeExW
    7 GetFileVersionInfoSizeW
    8 GetFileVersionInfoW
    9 VerFindFileA
    10 VerFindFileW
    11 VerInstallFileA
    12 VerInstallFileW
    13 VerLanguageNameA
    14 VerLanguageNameW
    15 VerQueryValueA
    16 VerQueryValueW
    17 XInputGetState
    18 XInputSetState
    19 XInputGetCapabilities
    20 XInputEnable
    21 XInputGetDSoundAudioDeviceGuids
    22 XInputGetBatteryInformation
    23 XInputGetKeystroke
    24 XInputGetStateEx
    25 XInputWaitForGuideButton
    26 XInputCancelGuideButtonWait
    27 XInputPowerOffController
}

/// The last four have no names in the system's xinput1_3.dll, only these ordinals.
const NAMELESS: [(usize, u16); 4] = [(24, 100), (25, 101), (26, 102), (27, 103)];

// ReShade shows these two for the add-on (exports.def: NAME, DESCRIPTION).
#[cfg(not(test))]
std::arch::global_asm!(
    ".section .rdata,\"dr\"",
    "2: .asciz \"Materia\"",
    "3: .asciz \"Materia's settings in game: render scale, frame cap, FOV and more.\"",
    ".data",
    ".balign 8",
    ".globl NAME",
    "NAME: .quad 2b",
    ".globl DESCRIPTION",
    "DESCRIPTION: .quad 3b",
    ".text",
);

/// The file name this DLL was loaded as.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Proxy {
    Version,
    XInput,
}

impl Proxy {
    pub fn file_name(self) -> &'static str {
        match self {
            Self::Version => "version.dll",
            Self::XInput => "xinput1_3.dll",
        }
    }

    fn of(module: HMODULE) -> Self {
        let name = module_path(module).and_then(|path| path.file_name().map(|n| n.to_ascii_lowercase()));
        if name.is_some_and(|n| n == "xinput1_3.dll") { Self::XInput } else { Self::Version }
    }
}

/// Loads the system's DLL of our own name and points the exports at it.
pub fn forward(module: HMODULE) -> Proxy {
    let proxy = Proxy::of(module);
    let Some(system) = system_folder() else { return proxy };
    let path = wide_path(&system.join(proxy.file_name()));
    // SAFETY: a NUL-terminated full path in the system folder.
    let Ok(real) = (unsafe { LoadLibraryW(PCWSTR(path.as_ptr())) }) else { return proxy };
    let range = if proxy == Proxy::Version { 0..FIRST_XINPUT } else { FIRST_XINPUT..COUNT };
    for i in range {
        let ordinal = NAMELESS.iter().find(|(n, _)| *n == i).map(|(_, ordinal)| *ordinal);
        let name = CString::new(NAMES[i]).unwrap_or_default();
        // An ordinal goes in place of the name's address.
        let wanted = PCSTR(ordinal.map_or(name.as_ptr().cast(), |o| std::ptr::without_provenance(o.into())));
        // SAFETY: `real` stays loaded; `wanted` is a NUL-terminated name or an ordinal.
        if let Some(function) = unsafe { GetProcAddress(real, wanted) } {
            TARGETS[i].store(function as Ptr, Ordering::Release);
        }
    }
    proxy
}
