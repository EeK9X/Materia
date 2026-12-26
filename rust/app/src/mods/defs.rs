use crate::options::*;
use crate::util::*;

/// Our folder in the game folder. The normal Materia's is `materia`.
pub const STATE_FOLDER: &str = "materia-rust";
/// Windows preloads its own version.dll for a game with a compatibility setting, so a loader with that name would never
/// run. xinput1_3.dll always does.
pub const LOADER_FILE: &str = "xinput1_3.dll";
/// Its name beside the program.
pub const LOADER_SHIPPED: &str = "materia_loader.dll";

#[derive(Clone, Copy, PartialEq, Eq)]
pub enum Kind {
    Files,
    /// An installer the user runs; nothing goes into the game folder.
    Installer,
    /// Part of Materia.
    Status,
}
/// The Mods list shows the mods in groups, in the order of `MODS`.
#[derive(Clone, Copy, PartialEq, Eq)]
pub enum Group {
    Main,
    Shared,
    Extras,
}
pub const GROUPS: [(Group, &str); 3] =
    [(Group::Main, "Main"), (Group::Shared, "Shared files"), (Group::Extras, "Extras")];

pub struct ModDef {
    /// Folder name under Mods, and key in ff7r_loader.ini `[Mods]` (1 = on).
    pub id: &'static str,
    pub name: &'static str,
    pub role: &'static str,
    /// Graphics modes that load it.
    pub modes: u8,
    pub kind: Kind,
    pub group: Group,
    /// Its download page, and what to get there.
    pub page: &'static str,
    pub get: &'static str,
    /// Files that identify it: one of every group.
    pub main: &'static [&'static [&'static str]],
    /// Files it installs, as paths in the download.
    pub files: &'static [&'static str],
}
pub const LOADER: usize = 0;
pub const LUMA_MOD: usize = 1;
pub const RENODX: usize = 2;
pub const ASYNC: usize = 3;
pub const RESHADE: usize = 4;
pub const NVIDIA: usize = 5;
pub const SCSKILLER: usize = 6;
pub const FF7FIX: usize = 7;

pub static MODS: [ModDef; 8] = [
    ModDef {
        id: "Loader",
        name: "FF7R Loader",
        role: "Runs Materia in the game",
        modes: ALL,
        kind: Kind::Status,
        group: Group::Main,
        page: "",
        get: "",
        main: &[],
        files: &[],
    },
    ModDef {
        id: "Luma",
        name: "Luma",
        role: "Upscaling, frame gen, HDR",
        modes: LUMA,
        kind: Kind::Files,
        group: Group::Main,
        page: "https://www.nexusmods.com/finalfantasy7remake/mods/1974?tab=files",
        get: "the main file (Luma 3.x zip)",
        main: &[&["dxgi.dll"], &["dxcompiler.dll"]],
        files: &["dxgi.dll", "Luma\\*"],
    },
    ModDef {
        id: "RenoDX",
        name: "RenoDX",
        role: "HDR, DLAA, DLSS 5 (DX12)",
        modes: M_DX12,
        kind: Kind::Files,
        group: Group::Main,
        page: "https://github.com/clshortfuse/renodx/wiki/Mods",
        get: "renodx-ff7remake.addon64 (Snapshot: HDR only; DLAA, FG, DLSS 5: RenoDX Discord)",
        main: &[&["renodx-ff7*.addon64"]],
        files: &["renodx-ff7*"],
    },
    ModDef {
        id: "Async",
        name: "Async Shader Compile",
        role: "Fewer stutters (DX12)",
        modes: M_DX12,
        kind: Kind::Files,
        group: Group::Main,
        page: "https://www.nexusmods.com/finalfantasy7remake/mods/2130?tab=files",
        get: "the main file (zip)",
        main: &[&["d3d12.dll"]],
        files: &["d3d12.dll", "d3d12*.ini", "*AsyncShader*"],
    },
    ModDef {
        id: "ReShade",
        name: "ReShade",
        role: "Loads RenoDX",
        modes: LUMA | M_DX12,
        kind: Kind::Files,
        group: Group::Shared,
        page: "https://reshade.me/#download",
        get: "the setup \"with full add-on support\" (don't run it)",
        main: &[&["ReShade64.dll", "dxgi.dll"]],
        files: &["ReShade64.dll", "dxgi.dll"],
    },
    ModDef {
        id: "NVIDIA",
        name: "NVIDIA files",
        role: "DLSS and Streamline",
        modes: LUMA | M_DX12,
        kind: Kind::Files,
        group: Group::Shared,
        page: "https://github.com/NVIDIA-RTX/Streamline/releases",
        get: "the Streamline SDK zip; newer DLSS from NVIDIA's DLSS SDK or DLSSX; DLSS 5 (nvngx_dlssnr.dll) from RHI, the \
              patched one for RTX 20-40",
        main: &[&["nvngx_dlss.dll", "nvngx_dlssg.dll", "nvngx_dlssnr.dll", "sl.interposer.dll"]],
        files: &["sl.*.dll", "sl.*.json", "nvngx_dlss.dll", "nvngx_dlssg.dll", "nvngx_dlssnr.dll"],
    },
    ModDef {
        id: "SCSKiller",
        name: "SCSKiller",
        role: "Compiles shaders ahead",
        modes: 0,
        kind: Kind::Installer,
        group: Group::Extras,
        page: "https://github.com/BlueHeisenberg/SCSKiller/releases/latest",
        get: "SCSKiller-Setup.exe",
        main: &[&["SCSKiller*.exe"]],
        files: &["SCSKiller*.exe"],
    },
    ModDef {
        id: "FF7RemakeFix",
        name: "FF7RemakeFix",
        role: "Ultrawide, HUD, camera",
        modes: ALL,
        kind: Kind::Files,
        group: Group::Extras,
        page: "https://codeberg.org/Lyall/FF7RemakeFix/releases",
        get: "FF7RemakeFix_*.zip",
        main: &[&["FF7RemakeFix*.asi"]],
        files: &["*.asi", "FF7RemakeFix*.ini", "dsound.dll", "winmm.dll", "dinput8.dll", "scripts\\*", "plugins\\*"],
    },
];
pub fn mod_index(id: &str) -> Option<usize> {
    MODS.iter().position(|d| ieq(d.id, id))
}

/// Audited builds: each passed a static audit, without running it, before its hash was added.
pub struct Known {
    pub m: usize,
    pub file: &'static str,
    pub sha: &'static str,
    /// The build this hash names; empty for a file of somebody else that a mod carries.
    pub build: &'static str,
}
const fn known(m: usize, file: &'static str, sha: &'static str, build: &'static str) -> Known {
    Known { m, file, sha, build }
}
pub const LUMA_NEWEST: &str = "3.1, Nexus 2026-12-13";
#[rustfmt::skip]
pub const KNOWN: &[Known] = &[
    known(ASYNC, "d3d12.dll", "3ef1cb2cf5515e633b1e7a23a889d38f200095201492fb5d96d3baa2316ff905", "Nexus 2130"),
    known(RENODX, "renodx-ff7remake.addon64", "819e91392bc7b7f1246e56854c6c01d2ae6869cd9897865d0d600aca58e3fc3b", "2026-10-30 Discord build"),
    known(RENODX, "renodx-ff7remake.addon64", "e3536164367dec23f0a54a402b093e19b3dbf9874f012c78e4b2a4f215b91b44", "Snapshot 2026-11-12"),
    // Luma 3.1. NVIDIA's files in it are accepted by their signature. The files below Luma\Bin are AMD's, Intel's and
    // Microsoft's.
    known(LUMA_MOD, "dxgi.dll", "4fd8d9f907b5d3deaec29a93220f4eaae111fd28cd2397419e1b5b33a7a09854", LUMA_NEWEST),
    known(LUMA_MOD, "Luma\\Bin\\FidelityFXFG\\amd_fidelityfx_framegeneration_dx12.dll", "e6843252f58b0341a0d80f6a20bc0d840643ee95bc48c22cac08745344577bb6", ""),
    known(LUMA_MOD, "Luma\\Bin\\FidelityFXFG\\amd_fidelityfx_loader_dx12.dll", "e2191d3c0828be45eb8affd4e3ec0378f2293adc345b772a7170edcf3b021ecb", ""),
    known(LUMA_MOD, "Luma\\Bin\\FidelityFXSR\\amd_fidelityfx_loader_dx12.dll", "e2191d3c0828be45eb8affd4e3ec0378f2293adc345b772a7170edcf3b021ecb", ""),
    known(LUMA_MOD, "Luma\\Bin\\FidelityFXSR\\amd_fidelityfx_upscaler_dx12.dll", "aad4fccccb29084a655f9a4f9f613bd22c8c03fb4a0f8840148cc6543b4ccace", ""),
    known(LUMA_MOD, "Luma\\Bin\\XeSS\\libxell.dll", "d2030dcd694fda8f2ec7e044b13e6db8f0b56d4ba9113a5efad334e3f3ded8c7", ""),
    known(LUMA_MOD, "Luma\\Bin\\XeSS\\libxess.dll", "251659dd84a3e84de67c886a4186e01f3eca49b00641906fe38bb6b807e5d5b7", ""),
    known(LUMA_MOD, "Luma\\Bin\\XeSS\\libxess_dx11.dll", "c7cfe86f0c9d94e4fb3696d3cd5035e2bbb6a8b1b0572f8b7395a4cdfd0c625e", ""),
    known(LUMA_MOD, "Luma\\Bin\\XeSS\\libxess_fg.dll", "ec5e0c65e075570c6ede72618bb666d0be0c2e10b2ea9762c0fe8cb8e375ab27", ""),
    known(LUMA_MOD, "Luma\\Bin\\DXC\\dxcompiler.dll", "5da37a35d53123274e2e4e7e247148350871df8ae9ecc05778bf2ac2057932be", ""),
    known(LUMA_MOD, "Luma\\Bin\\DXC\\dxil.dll", "ba2f78f784b39b6e1af3a90ec99ab794953b09f4f617a5db765f800bec22d360", ""),
    // RHI's patched DLSS 5 runtime for RTX 20-40, 310.9.16: not signed by NVIDIA.
    known(NVIDIA, "nvngx_dlssnr.dll", "cdfa6c1ec784867182164c7836f324f087b5c9f374d0c9fe46f54999feabf3ed", ""),
];
/// The newest audited build of a mod and where it is, when `build` is an older one.
pub fn newer_build(m: usize, build: &str) -> Option<&'static str> {
    (m == LUMA_MOD && !build.is_empty() && build != LUMA_NEWEST).then_some("Luma 3.1 on Nexus")
}

pub const PROGRAM_EXT: &[&str] = &[
    "*.exe", "*.bat", "*.cmd", "*.ps1", "*.vbs", "*.js", "*.msi", "*.scr", "*.com", "*.reg", "*.lnk", "*.hta", "*.jar",
];
pub const DOC_EXT: &[&str] = &[
    "*.txt", "*.md", "*.pdf", "*.url", "*.htm*", "*.jpg", "*.jpeg", "*.png", "*.webp", "*.gif", "LICENSE*", "README*",
    "*.json",
];
pub const ARCHIVE_EXT: &[&str] = &["*.zip", "*.7z", "*.rar"];
pub const BINARY_EXT: &[&str] = &["*.dll", "*.addon", "*.addon64", "*.asi", "*.exe"];
pub const CONFIG_EXT: &[&str] = &["*.ini", "*.cfg", "*.json", "*.yml", "*.toml"];
/// ReShade's own settings and logs in the game folder: each graphics mode has its own.
pub const RESHADE_PROFILE: &[&str] =
    &["ReShade.ini", "ReShade.ini.bak", "ReShadePreset.ini", "ReShade.log", "ReShade64.log", "dxgi.log"];
/// What Restore vanilla sets aside from the game folder: files of mods, also ones Materia doesn't know as a mod of its
/// own (FFVIIHook, UE4SS, OptiScaler, script loaders). The game's own files all start with "ff7remake".
pub const MOD_FILES: &[&str] = &[
    "Luma*",
    "renodx-dlss5*",
    "dlss5*",
    "amd_fidelityfx*.dll",
    "ffx_*.dll",
    "d3d11.dll",
    "d3d12.dll",
    "d3d12*.ini",
    "*AsyncShader*",
    "renodx-ff7*",
    "dxgi.dll",
    "dxgi.ini",
    "dxgi.log",
    "ReShade*",
    "reshade-shaders",
    "reshade-presets",
    "nvngx_*.dll",
    "sl.*.dll",
    "version.dll",
    "xinput1_3.dll",
    "FFVIIHook*",
    "dwmapi.dll",
    "ue4ss",
    "UE4SS*",
    "OptiScaler*",
    "nvngx.dll",
    "libxess*.dll",
    "REMAKE.ini",
    "scskiller*",
    "*.scskiller-next.dll",
    "steam_appid.txt",
    "dsound.dll",
    "winmm.dll",
    "dinput8.dll",
    "FF7RemakeFix*",
    "*.asi",
    "usefullscreen.txt",
];
/// What Materia and its loader make in the game folder.
pub const APP_FILES: &[&str] = &["ff7r_*", "ff7_*"];
/// What Uninstall takes out: only the names this app and its loader create. Another ff7_ file is somebody's own.
pub const CVAR_FILES: &[&str] =
    &["ff7_cvars.txt", "ff7_cvars_dx11.txt", "ff7_cvars_dx12.txt", "ff7_cvars_user.txt", "ff7_cvars_test.txt"];
pub const LOADER_FILES: &[&str] = &["ff7r_loader.ini", "ff7r_loader.ini.tmp", "ff7r_loader.log", "ff7r_loader.state"];

/// NVIDIA's runtimes by file name: Super Resolution, Frame Generation, Ray Reconstruction, DLSS 5 (Neural Rendering).
pub fn ngx_feature(name: &str) -> Option<&'static str> {
    [("nvngx_dlss.dll", "SR"), ("nvngx_dlssg.dll", "FG"), ("nvngx_dlssd.dll", "RR"), ("nvngx_dlssnr.dll", "NR")]
        .iter()
        .find(|(f, _)| ieq(f, name))
        .map(|f| f.1)
}
/// Whether all identifying files of a mod are among `names`.
pub fn has_main(d: &ModDef, mut has: impl FnMut(&str) -> bool) -> bool {
    !d.main.is_empty() && d.main.iter().all(|any| any.iter().any(|p| has(p)))
}
