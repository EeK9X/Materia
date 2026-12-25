//! The graphics stack (DX11 or DX12): chosen from the ini and the mods in the game folder, forced through the game's
//! command line.

use crate::config::{config, folder};
use crate::image::Image;
use crate::logln;
use crate::win::{file_exists, folder_exists, wide, wide_path};
use std::sync::atomic::{AtomicPtr, Ordering};
use windows::Win32::Storage::FileSystem::{
    FILE_ATTRIBUTE_DIRECTORY, FindClose, FindFirstFileW, FindNextFileW, WIN32_FIND_DATAW,
};
use windows::Win32::System::Environment::GetCommandLineW;
use windows::core::PCWSTR;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Stack {
    /// The launch flags stay as they are.
    Untouched,
    Dx11,
    Dx12,
}

/// Mod files found in the game folder.
#[derive(Clone, Debug, Default)]
pub struct Mods {
    pub d3d12: bool,
    pub scskiller: bool,
    /// SCSKiller's "Record alongside": the mod's d3d12.dll, renamed.
    pub scskiller_next: bool,
    pub dxgi: bool,
    pub luma: bool,
    pub luma3: bool,
    pub renodx: bool,
    pub dlss5: bool,
    pub dlssnr: bool,
    pub streamline: bool,
    pub optiscaler: bool,
    pub ffviihook: bool,
    pub ue4ss: bool,
    pub asi_dsound: bool,
    pub asi_winmm: bool,
}

static NO_MODS: Mods = Mods {
    d3d12: false,
    scskiller: false,
    scskiller_next: false,
    dxgi: false,
    luma: false,
    luma3: false,
    renodx: false,
    dlss5: false,
    dlssnr: false,
    streamline: false,
    optiscaler: false,
    ffviihook: false,
    ue4ss: false,
    asi_dsound: false,
    asi_winmm: false,
};
static MODS: crate::win::Published<Mods> = crate::win::Published::new(&NO_MODS);

/// The mods found at this start.
pub fn mods() -> &'static Mods {
    MODS.get()
}

pub fn set_mods(mods: Mods) {
    MODS.set(mods);
}

fn has(name: &str) -> bool {
    file_exists(&folder().join(name))
}

/// True when a file (not a folder) in the DLL's folder matches a wildcard pattern.
fn has_match(pattern: &str) -> bool {
    let pattern = wide_path(&folder().join(pattern));
    let mut found = WIN32_FIND_DATAW::default();
    // SAFETY: the pattern ends with a NUL, `found` outlives the calls, and the handle is closed once.
    unsafe {
        let Ok(search) = FindFirstFileW(PCWSTR(pattern.as_ptr()), &mut found) else {
            return false;
        };
        let mut file = found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY.0 == 0;
        while !file && FindNextFileW(search, &mut found).is_ok() {
            file = found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY.0 == 0;
        }
        let _ = FindClose(search);
        file
    }
}

/// Looks for mods next to the DLL. `we_are_xinput`: this DLL is the xinput1_3.dll there.
pub fn scan_mods(we_are_xinput: bool) -> Mods {
    Mods {
        d3d12: has("d3d12.dll"),
        // .cfg since SCSKiller 1.4.7; with either, d3d12.dll is SCSKiller's recorder, not Async Shader Compile
        scskiller: has("scskiller.cfg") || has("scskiller.ini"),
        scskiller_next: has("d3d12.scskiller-next.dll"),
        dxgi: has("dxgi.dll"),
        luma: has_match("Luma*.addon*"),
        // Luma 3.x: its dxgi.dll needs no add-on. Not Luma.toml: that stays when Luma leaves.
        luma3: folder_exists(&folder().join(r"Luma\Bin")),
        renodx: has_match("renodx-ff7*.addon*"), // the game's HDR add-on only
        dlss5: has_match("renodx-dlss5*.addon*"),
        dlssnr: has("nvngx_dlssnr.dll"),
        streamline: has("sl.interposer.dll"),
        optiscaler: has("OptiScaler.ini"),
        ffviihook: !we_are_xinput && has("xinput1_3.dll"),
        ue4ss: has("dwmapi.dll") || has(r"ue4ss\UE4SS.dll"),
        asi_dsound: has("dsound.dll"),
        asi_winmm: has("winmm.dll"),
    }
}

/// The stack for [Stack] Mode and the mods found, and why.
pub fn choose(mode: &str, mods: &Mods) -> (Stack, &'static str) {
    match mode.to_ascii_lowercase().as_str() {
        "dx11" => (Stack::Dx11, "Mode=DX11"),
        "dx12" => (Stack::Dx12, "Mode=DX12"),
        "off" => (Stack::Untouched, "Mode=Off; launch flags untouched"),
        _ if mods.d3d12 && !mods.scskiller => (Stack::Dx12, "Auto: d3d12.dll (Async Shader Compile) present"),
        _ if mods.luma => (Stack::Dx11, "Auto: Luma add-on present"),
        _ if mods.luma3 => (Stack::Dx11, "Auto: Luma 3.x present"),
        _ if mods.d3d12 => (Stack::Untouched, "Auto: d3d12.dll is SCSKiller's recorder; launch flags untouched"),
        _ => (Stack::Untouched, "Auto: no Luma or Async Shader Compile found; launch flags untouched"),
    }
}

pub fn report_mods() {
    let m = mods();
    let when = |found: bool, text: &'static str| if found { text } else { "" };
    logln!(
        "mods: {}{}{}{}{}{}{}{}{}",
        match m {
            _ if m.luma3 && has("ReShade64.dll") => "Luma 3.x with ReShade ",
            _ if m.luma3 => "Luma 3.x ",
            _ if m.luma => "Luma ",
            _ => "",
        },
        when(m.dlss5, "DLSS5 "),
        when(m.d3d12, if m.scskiller { "d3d12.dll(SCSKiller recorder) " } else { "d3d12.dll(AsyncShaderCompile) " }),
        when(m.renodx, "RenoDX "),
        when(m.dxgi && !m.luma && !m.luma3, "dxgi.dll(ReShade) "),
        when(m.asi_dsound, "dsound.dll(ASI loader, e.g. FF7RemakeFix) "),
        when(m.asi_winmm, "winmm.dll(ASI loader) "),
        when(m.ffviihook, "xinput1_3.dll(FFVIIHook!) "),
        when(m.ue4ss, "UE4SS ")
    );
    if m.luma && !m.dxgi {
        logln!("WARNING: Luma add-on found but no dxgi.dll (ReShade); Luma will not load");
    }
    if m.luma && m.renodx {
        logln!("WARNING: Luma and RenoDX are both present. Both replace the HDR output; keep one.");
    }
    if m.dlss5 && !m.luma {
        logln!("WARNING: DLSS 5 add-on found but no Luma; it works on top of Luma's DLSS (DX11)");
    }
    if m.dlss5 && !m.dlssnr {
        logln!(
            "WARNING: DLSS 5 add-on found but no nvngx_dlssnr.dll; add it to NVIDIA files on Materia's Mods tab and press Apply"
        );
    }
    if m.renodx {
        let there = |found: bool| if found { "yes" } else { "NO" };
        logln!(
            "RenoDX: Streamline {}, nvngx_dlssnr.dll {} (needed for its DLAA / Frame Generation / Neural Rendering)",
            there(m.streamline),
            there(m.dlssnr)
        );
    }
    if m.scskiller && m.scskiller_next {
        logln!("note: SCSKiller's recorder runs alongside d3d12.scskiller-next.dll (the d3d12.dll mod it renamed)");
    }
    if m.optiscaler {
        logln!("note: OptiScaler found; its dxgi.dll replaces the ReShade that Luma and RenoDX load through");
    }
    if m.ffviihook {
        logln!("WARNING: xinput1_3.dll (FFVIIHook) is in the game folder. Remove it; this loader replaces it.");
    }
    if m.ue4ss {
        logln!("note: UE4SS files found (dwmapi.dll / ue4ss). Not needed for this loader.");
    }
}

/// The original command line without its renderer flags, and `flag` at the end. The program's path and all other
/// arguments stay as they are.
pub fn build_command_line(original: &str, flag: &str) -> String {
    const RENDERERS: [&str; 7] = ["-dx11", "-dx12", "-d3d11", "-d3d12", "-sm5", "-vulkan", "-opengl"];
    let blank = |c: char| c == ' ' || c == '\t';
    let program = match original.strip_prefix('"') {
        Some(rest) => rest.find('"').map_or(original.len(), |end| end + 2),
        None => original.find(blank).unwrap_or(original.len()),
    };
    let (program, mut rest) = original.split_at(program);
    let mut line = program.to_string();
    while !rest.is_empty() {
        let start = rest.find(|c| !blank(c)).unwrap_or(rest.len());
        let mut quoted = false;
        let length = rest[start..].find(|c| {
            quoted ^= c == '"';
            !quoted && blank(c)
        });
        let end = length.map_or(rest.len(), |n| start + n);
        if start == end {
            break; // only blanks left
        }
        if !RENDERERS.iter().any(|r| rest[start..end].eq_ignore_ascii_case(r)) {
            line.push_str(&rest[..end]);
        }
        rest = &rest[end..];
    }
    line + " " + flag
}

/// The command line the game sees (NUL-terminated, never freed).
static COMMAND_LINE: AtomicPtr<u16> = AtomicPtr::new(std::ptr::null_mut());

unsafe extern "system" fn command_line_hook() -> *mut u16 {
    COMMAND_LINE.load(Ordering::Acquire)
}

/// Forces the chosen renderer: the game reads its command line through its GetCommandLineW import, which then returns
/// our line.
pub fn apply(image: &Image) {
    let (c, m) = (config(), mods());
    let (flag, name) = match c.stack {
        Stack::Untouched => return logln!("stack: {}", c.stack_why),
        Stack::Dx11 => ("-dx11", "DX11"),
        Stack::Dx12 => ("-dx12", "DX12"),
    };
    // SAFETY: GetCommandLineW returns a NUL-terminated text that stays valid for the life of the process.
    let original = String::from_utf16_lossy(unsafe { crate::win::wide_at(GetCommandLineW().0) });
    let line: &'static mut [u16] = wide(&build_command_line(&original, flag)).leak();
    COMMAND_LINE.store(line.as_mut_ptr(), Ordering::Release);
    let hook = command_line_hook as unsafe extern "system" fn() -> *mut u16;
    let forced = image.replace_import("KERNEL32.dll", "GetCommandLineW", hook as usize);
    logln!(
        "stack: {name} ({}) -> {}",
        c.stack_why,
        if forced { "launch flag forced" } else { "IAT patch FAILED, set the flag in the launcher instead" }
    );
    if c.stack == Stack::Dx12 && m.luma {
        logln!("WARNING: Luma only works in DX11 but the stack is DX12. Switch the graphics mode in Materia.");
    }
    if c.stack == Stack::Dx12 && m.dlss5 {
        logln!(
            "WARNING: the DLSS 5 add-on needs Luma (DX11) but the stack is DX12. Switch the graphics mode in Materia."
        );
    }
    if c.stack == Stack::Dx11 && m.d3d12 && m.scskiller {
        logln!("note: SCSKiller's recorder (d3d12.dll) records DX12 sessions only; in DX11 it does nothing.");
    } else if c.stack == Stack::Dx11 && m.d3d12 {
        logln!("note: d3d12.dll (Async Shader Compile) has no effect in DX11.");
    }
    if c.stack == Stack::Dx11 && m.renodx && !m.luma && !m.luma3 {
        logln!("note: RenoDX in DX11 needs its \"Force HDR\" option; Luma is the usual DX11 HDR choice.");
    }
}
