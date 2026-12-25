//! Everything that is specific to FINAL FANTASY VII REMAKE INTERGRADE (UE4.18, SQEX fork). The signatures are in
//! `sigs`.

pub const EXE: &str = "ff7remake_.exe";
pub const TITLE: &str = "FINAL FANTASY VII REMAKE INTERGRADE";
/// Documents\My Games\<this>\Saved\Config\WindowsNoEditor
pub const DOCS_FOLDER: &str = "FINAL FANTASY VII REMAKE";
pub const INI_NAME: &str = "ff7r_loader.ini";
pub const LOG_NAME: &str = "ff7r_loader.log";
/// The last start on a game build that isn't in `BUILDS` (safe mode).
pub const STATE_NAME: &str = "ff7r_loader.state";
/// CVar files: <this>.txt, _dx11.txt, _dx12.txt, _user.txt, _test.txt
pub const CVAR_BASE: &str = "ff7_cvars";
/// %LOCALAPPDATA%\<this> takes the log when the game folder is read-only.
pub const APPDATA_FOLDER: &str = "FF7R Loader";

/// Builds the signatures were made for or checked on, by the exe's TimeDateStamp.
pub const BUILDS: [(u32, &str); 2] = [(0x698B_A49C, "Steam, 10 Feb 2026"), (0x698C_80FE, "Epic, 11 Feb 2026")];

// Offsets into engine objects.
pub const ENGINE_CONSOLE_CLASS: usize = 0xF8; // UEngine::ConsoleClass
pub const VIEWPORT_CONSOLE: usize = 0x38; // UGameViewportClient::ViewportConsole
pub const VIEW_FOV: usize = 0x18; // FMinimalViewInfo::FOV (horizontal degrees)
/// FOV of the game's standard gameplay camera.
pub const GAME_FOV: f32 = 55.0;

/// Names that prove a FindConsoleVariable call site.
pub const PROBE_CVARS: [&str; 2] = ["t.MaxFPS", "r.VSync"];
/// CVars that must exist before the payload is applied.
pub const REGISTRY_GATE: [&str; 3] = ["r.VSync", "r.TemporalAASamples", "r.MotionBlur.Max"];
pub const SETRES: &str = "r.SetRes";
/// The engine's own r.SetRes values (KeepIniResolution's fallback rule).
pub const SETRES_DEFAULTS: [&str; 2] = ["1920x1080wf", "1280x720w"];

/// The payload when there is no CVar file.
pub const BUILTIN_COMMON: &str = "\
r.VSync 0
t.MaxFPS 120
s.MaxIncomingRequestsToStall 1
r.MaxAnisotropy 16
r.TemporalAASamples 16
r.MotionBlur.Amount 0.25
r.MotionBlur.Max 0.40
r.SceneColorFringe.Max 0
r.SceneColorFringeQuality 0
";
/// DX11 (Luma): a fixed 67% render scale is Luma's DLSS Quality. OperationMode 2, because 1 follows a user setting the
/// game leaves off and then renders at 100%.
pub const BUILTIN_DX11: &str = "\
r.D3D11.UseAllowTearing 1
r.DynamicRes.OperationMode 2
r.DynamicRes.PausingDenied 1
r.DynamicRes.MinScreenPercentage 67
r.DynamicRes.MaxScreenPercentage 67
r.DynamicRes.CPUBoundScreenPercentage 67
";
/// DX12: native resolution, no dynamic resolution.
pub const BUILTIN_DX12: &str = "\
r.DynamicRes.OperationMode 0
r.DynamicRes.MinScreenPercentage 100
r.DynamicRes.MaxScreenPercentage 100
r.ScreenPercentage 100
";

/// The name of a listed build, `None` for any other.
pub fn build_name(stamp: u32) -> Option<&'static str> {
    BUILDS.iter().find(|(s, _)| *s == stamp).map(|(_, name)| *name)
}
