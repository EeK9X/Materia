//! Materia's settings table, shared by the app and the in-game loader (in-game settings pages).
//!
//! Each option: key (saved in ff7r_loader.ini `[Configurator]` as the choice label), page, label, help, target, modes,
//! preset choices and the choices with the lines they write. Keep labels stable: both programs match them.
//!
//! Lines are "name value" (`Run`, `Start`) or "Section.Key=Value" (`Loader`). A `Start` line may start with "[Section]"
//! to go to that Engine.ini section instead of `[SystemSettings]`. Placeholders: {MODE} f or wf (fullscreen choice),
//! {CUSTOM} the custom resolution box, {SCALE} the render scale box, {AUTOPOOL} pool from VRAM. `Mod` lines are read by
//! the code that writes the mods' own settings (Luma, RenoDX).
#![allow(dead_code)] // each program uses its part

/// The Settings pages; the in-game window shows four of them.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Page {
    Display,
    Image,
    Quality,
    Performance,
    Fixes,
}
pub const PAGES: [(Page, &str); 5] = [
    (Page::Display, "Display"),
    (Page::Image, "Image"),
    (Page::Quality, "Quality"),
    (Page::Performance, "Performance"),
    (Page::Fixes, "Fixes"),
];

/// Where an option's lines go: CVar files, Engine.ini, ff7r_loader.ini, the game's options file, the mods' settings.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Tgt {
    Run,
    Start,
    Loader,
    Game,
    Mod,
}

// Graphics modes, as bits.
pub const M_DX11: u8 = 1;
pub const M_DX12: u8 = 2;
pub const M_DX12N: u8 = 4;
pub const M_OFF: u8 = 8;
pub const M_LUMA12: u8 = 16;
pub const ALL: u8 = 31;
pub const LUMA: u8 = M_DX11 | M_LUMA12;
pub const NO_LUMA: u8 = M_DX12 | M_DX12N | M_OFF;
pub const D3D12: u8 = M_DX12 | M_DX12N | M_LUMA12;

// Places in `STACKS`.
pub const ST_DX11: usize = 0;
pub const ST_DX12: usize = 1;
pub const ST_DX12N: usize = 2;
pub const ST_OFF: usize = 3;
pub const ST_LUMA12: usize = 4;

// Built-in presets: places in `Opt::pre`.
pub const PR_VANILLA: usize = 0;
pub const PR_RECOMMENDED: usize = 1;
pub const PR_COUNT: usize = 2;

pub struct Choice {
    pub label: &'static str,
    pub lines: &'static str,
}

pub struct Opt {
    pub key: &'static str,
    pub page: Page,
    pub label: &'static str,
    pub help: &'static str,
    pub tgt: Tgt,
    /// Graphics modes the option applies to.
    pub modes: u8,
    /// The choice for Vanilla and Recommended.
    pub pre: [usize; PR_COUNT],
    pub ch: &'static [Choice],
}

/// A graphics mode. `folder`: whose ReShade settings it uses (the two Luma modes share them). `mode`: ff7r_loader.ini
/// `[Stack] Mode`.
pub struct Stack {
    pub id: &'static str,
    pub label: &'static str,
    pub short: &'static str,
    pub desc: &'static str,
    pub folder: Option<&'static str>,
    pub mode: &'static str,
    pub mask: u8,
}

pub const STACKS: [Stack; 5] = [
    Stack {
        id: "DX11",
        label: "DX11 + Luma",
        short: "DX11 + Luma",
        desc: "DLSS, FSR or XeSS upscaling, frame gen and HDR.",
        folder: Some("DX11"),
        mode: "DX11",
        mask: M_DX11,
    },
    Stack {
        id: "DX12",
        label: "DX12 + Async Shader Compile",
        short: "DX12 + Async",
        desc: "Fewer stutters. HDR, DLAA and DLSS 5 via RenoDX.",
        folder: Some("DX12"),
        mode: "DX12",
        mask: M_DX12,
    },
    Stack {
        id: "DX12N",
        label: "DX12, no mods",
        short: "DX12, no mods",
        desc: "Plain DX12 with Materia's settings.",
        folder: None,
        mode: "DX12",
        mask: M_DX12N,
    },
    Stack {
        id: "OFF",
        label: "Game default",
        short: "Game default",
        desc: "The loader leaves the renderer alone.",
        folder: None,
        mode: "Off",
        mask: M_OFF,
    },
    Stack {
        id: "LumaDX12",
        label: "DX12 + Luma (experimental)",
        short: "DX12 + Luma",
        desc: "The same Luma in DX12. DX11 is better tested.",
        folder: Some("DX11"),
        mode: "DX12",
        mask: M_LUMA12,
    },
];

pub fn opt_index(key: &str) -> Option<usize> {
    OPTS.iter().position(|o| o.key == key)
}

pub static OPTS: &[Opt] = &[
    // Fixed render scale = the engine's dynamic resolution pinned to one value (Luma's DLSS reads its viewport).
    // OperationMode must be 2: 1 means "only if GameUserSettings bUseDynamicResolution", which this game leaves
    // off, so 1 silently rendered at 100% (DLAA) whatever the scale. PausingDenied keeps it on in menus/loads;
    // CPUBoundScreenPercentage stops the CPU-bound path from jumping back to 100%. r.ScreenPercentage multiplies with
    // the dynamic fraction and the game writes it itself ("r.ScreenPercentage %s"), so it is pinned to 100.
    Opt {
        key: "Upscale",
        page: Page::Display,
        label: "DLSS render scale (Luma)",
        help: "Render resolution for Luma's DLSS. DLAA = native. Custom: 33 to 67%, or 100. Luma's DLSS can't use 68-99%.",
        tgt: Tgt::Run,
        modes: LUMA,
        pre: [0, 2],
        ch: &[
            Choice { label: "Game default (dynamic)", lines: "" },
            Choice {
                label: "DLAA (100%)",
                lines: "r.DynamicRes.OperationMode 0\nr.DynamicRes.MinScreenPercentage 100\nr.DynamicRes.MaxScreenPercentage 100\nr.ScreenPercentage 100\n",
            },
            Choice {
                label: "Quality (67%)",
                lines: "r.DynamicRes.OperationMode 2\nr.DynamicRes.PausingDenied 1\nr.DynamicRes.MinScreenPercentage 67\nr.DynamicRes.MaxScreenPercentage 67\nr.DynamicRes.CPUBoundScreenPercentage 67\nr.ScreenPercentage 100\n",
            },
            Choice {
                label: "Balanced (58%)",
                lines: "r.DynamicRes.OperationMode 2\nr.DynamicRes.PausingDenied 1\nr.DynamicRes.MinScreenPercentage 58\nr.DynamicRes.MaxScreenPercentage 58\nr.DynamicRes.CPUBoundScreenPercentage 58\nr.ScreenPercentage 100\n",
            },
            Choice {
                label: "Performance (50%)",
                lines: "r.DynamicRes.OperationMode 2\nr.DynamicRes.PausingDenied 1\nr.DynamicRes.MinScreenPercentage 50\nr.DynamicRes.MaxScreenPercentage 50\nr.DynamicRes.CPUBoundScreenPercentage 50\nr.ScreenPercentage 100\n",
            },
            Choice {
                label: "Ultra Performance (33%)",
                lines: "r.DynamicRes.OperationMode 2\nr.DynamicRes.PausingDenied 1\nr.DynamicRes.MinScreenPercentage 33\nr.DynamicRes.MaxScreenPercentage 33\nr.DynamicRes.CPUBoundScreenPercentage 33\nr.ScreenPercentage 100\n",
            },
            Choice { label: "Custom (box below)", lines: "{SCALE}" },
        ],
    },
    Opt {
        key: "DLSSPreset",
        page: Page::Display,
        label: "DLSS model (Luma)",
        help: "Also sets Luma's. Auto: K, M at Performance, L at Ultra Performance. L and M need DLSS 310.5+; newer letters need newer NVIDIA files.",
        tgt: Tgt::Mod,
        modes: LUMA,
        pre: [0, 1],
        ch: &[
            Choice { label: "DLL default", lines: "preset 0" },
            Choice { label: "Auto (for the render scale)", lines: "preset auto" },
            Choice { label: "K (Transformer)", lines: "preset 11" },
            Choice { label: "M (Transformer 2)", lines: "preset 13" },
            Choice { label: "L (Transformer 2, Ultra Perf.)", lines: "preset 12" },
            Choice { label: "J (Transformer)", lines: "preset 10" },
            Choice { label: "F (CNN)", lines: "preset 6" },
            Choice { label: "E (CNN)", lines: "preset 5" },
            Choice { label: "N (newer DLLs)", lines: "preset 14" },
            Choice { label: "O (newer DLLs)", lines: "preset 15" },
        ],
    },
    Opt {
        key: "ResScale",
        page: Page::Display,
        label: "Render resolution (no Luma)",
        help: "Dynamic resolution blurs the image under load. Native 100% turns it off; fixed values trade sharpness for fps.",
        tgt: Tgt::Run,
        modes: NO_LUMA,
        pre: [0, 1],
        ch: &[
            Choice { label: "Game default (dynamic)", lines: "" },
            Choice {
                label: "Native 100% (dynamic off)",
                lines: "r.DynamicRes.OperationMode 0\nr.DynamicRes.MinScreenPercentage 100\nr.DynamicRes.MaxScreenPercentage 100\nr.ScreenPercentage 100\n",
            },
            Choice {
                label: "Fixed 85%",
                lines: "r.DynamicRes.OperationMode 2\nr.DynamicRes.PausingDenied 1\nr.DynamicRes.MinScreenPercentage 85\nr.DynamicRes.MaxScreenPercentage 85\nr.DynamicRes.CPUBoundScreenPercentage 85\nr.ScreenPercentage 100\n",
            },
            Choice {
                label: "Fixed 75%",
                lines: "r.DynamicRes.OperationMode 2\nr.DynamicRes.PausingDenied 1\nr.DynamicRes.MinScreenPercentage 75\nr.DynamicRes.MaxScreenPercentage 75\nr.DynamicRes.CPUBoundScreenPercentage 75\nr.ScreenPercentage 100\n",
            },
            Choice {
                label: "Fixed 67%",
                lines: "r.DynamicRes.OperationMode 2\nr.DynamicRes.PausingDenied 1\nr.DynamicRes.MinScreenPercentage 67\nr.DynamicRes.MaxScreenPercentage 67\nr.DynamicRes.CPUBoundScreenPercentage 67\nr.ScreenPercentage 100\n",
            },
            Choice { label: "Custom (box below)", lines: "{SCALE}" },
        ],
    },
    Opt {
        key: "FrameCap",
        page: Page::Display,
        label: "Frame rate cap",
        help: "Replaces the in-game Frame Rate. The engine maxes out at 120. VRR: 120 for 144 Hz+, 116 for 120 Hz.",
        tgt: Tgt::Run,
        modes: ALL,
        pre: [0, 4],
        ch: &[
            Choice { label: "Use the in-game setting", lines: "" },
            Choice { label: "30 fps", lines: "t.MaxFPS 30\n" },
            Choice { label: "60 fps", lines: "t.MaxFPS 60\n" },
            Choice { label: "90 fps", lines: "t.MaxFPS 90\n" },
            Choice { label: "120 fps (max, for 144 Hz+ VRR)", lines: "t.MaxFPS 120\n" },
            Choice { label: "116 fps (120 Hz VRR displays)", lines: "t.MaxFPS 116\n" },
        ],
    },
    Opt {
        key: "VSync",
        page: Page::Display,
        label: "V-Sync",
        help: "Keep it on, also with G-Sync/FreeSync: with a cap under the refresh rate it stops all tearing. Off = lowest latency.",
        tgt: Tgt::Run,
        modes: ALL,
        pre: [0, 2],
        ch: &[
            Choice { label: "Use the in-game setting", lines: "" },
            Choice { label: "Off (lowest latency, tears)", lines: "r.VSync 0\n" },
            Choice { label: "On (recommended, with VRR too)", lines: "r.VSync 1\n" },
        ],
    },
    Opt {
        key: "Tearing",
        page: Page::Display,
        label: "DX12 tearing support (VRR)",
        help: "Lets DX12 run V-Sync off and VRR properly in borderless. Set at startup.",
        tgt: Tgt::Start,
        modes: D3D12 | M_OFF,
        pre: [0, 1],
        ch: &[
            Choice { label: "Off (game default)", lines: "" },
            Choice { label: "On", lines: "r.D3D12.UseAllowTearing 1\n" },
        ],
    },
    Opt {
        key: "HDR",
        page: Page::Display,
        label: "HDR (Windows)",
        help: "On: Windows HDR turns on when you launch from Materia and off when the game closes.",
        tgt: Tgt::Loader,
        modes: ALL,
        pre: [0, 1],
        ch: &[
            Choice { label: "Leave as it is", lines: "Configurator.WindowsHDR=0\n" },
            Choice { label: "On at launch (if supported)", lines: "Configurator.WindowsHDR=1\n" },
        ],
    },
    Opt {
        key: "Fullscreen",
        page: Page::Display,
        label: "Fullscreen type",
        help: "Exclusive fullscreen (DX11 only) can lower latency, but alt-tab is slower.",
        tgt: Tgt::Loader,
        modes: M_DX11 | M_OFF,
        pre: [0, 0],
        ch: &[
            Choice { label: "Borderless (game default)", lines: "Features.ExclusiveFullscreen=0\n" },
            Choice { label: "Exclusive fullscreen", lines: "Features.ExclusiveFullscreen=1\n" },
        ],
    },
    Opt {
        key: "Resolution",
        page: Page::Display,
        label: "Resolution override",
        help: "Locks the resolution at startup, for sizes the menu lacks (5K, ultrawide). Ultrawide needs FF7RemakeFix. Keep the render size at 4096 px or less.",
        tgt: Tgt::Run,
        modes: ALL,
        pre: [0, 0],
        ch: &[
            Choice { label: "Use the in-game setting", lines: "" },
            Choice { label: "2560 x 1440", lines: "once: r.SetRes 2560x1440{MODE}\n" },
            Choice { label: "3440 x 1440 (ultrawide)", lines: "once: r.SetRes 3440x1440{MODE}\n" },
            Choice { label: "3840 x 1600 (ultrawide)", lines: "once: r.SetRes 3840x1600{MODE}\n" },
            Choice { label: "3840 x 2160", lines: "once: r.SetRes 3840x2160{MODE}\n" },
            Choice { label: "5120 x 2160 (ultrawide)", lines: "once: r.SetRes 5120x2160{MODE}\n" },
            Choice { label: "5120 x 2880 (5K)", lines: "once: r.SetRes 5120x2880{MODE}\n" },
            Choice { label: "Custom (box below)", lines: "once: r.SetRes {CUSTOM}{MODE}\n" },
        ],
    },
    Opt {
        key: "FOV",
        page: Page::Display,
        label: "Field of view",
        help: "Horizontal FOV in gameplay; cutscenes keep theirs. In-game keys below.",
        tgt: Tgt::Loader,
        modes: ALL,
        pre: [0, 4],
        ch: &[
            Choice { label: "Game default (55)", lines: "FOV.Enabled=0\n" },
            Choice { label: "75", lines: "FOV.Enabled=1\nFOV.Value=75\n" },
            Choice { label: "80", lines: "FOV.Enabled=1\nFOV.Value=80\n" },
            Choice { label: "85", lines: "FOV.Enabled=1\nFOV.Value=85\n" },
            Choice { label: "90 (recommended)", lines: "FOV.Enabled=1\nFOV.Value=90\n" },
            Choice { label: "95", lines: "FOV.Enabled=1\nFOV.Value=95\n" },
            Choice { label: "100", lines: "FOV.Enabled=1\nFOV.Value=100\n" },
            Choice { label: "105", lines: "FOV.Enabled=1\nFOV.Value=105\n" },
            Choice { label: "110", lines: "FOV.Enabled=1\nFOV.Value=110\n" },
        ],
    },
    Opt {
        key: "ThreadLag",
        page: Page::Display,
        label: "Render thread buffering",
        help: "Off removes one frame of input latency; can cost fps when the CPU is the limit.",
        tgt: Tgt::Run,
        modes: ALL,
        pre: [0, 0],
        ch: &[
            Choice { label: "Game default (1 frame)", lines: "" },
            Choice { label: "Off (lower latency)", lines: "r.OneFrameThreadLag 0\n" },
        ],
    },
    Opt {
        key: "FrameQueue",
        page: Page::Display,
        label: "Frames queued to the GPU",
        help: "Frames the CPU prepares ahead. Fewer = lower latency; 1 can cost fps. Set at startup.",
        tgt: Tgt::Start,
        modes: ALL,
        pre: [0, 0],
        ch: &[
            Choice { label: "Game default (3)", lines: "" },
            Choice { label: "2", lines: "RHI.MaximumFrameLatency 2\nD3D12.MaximumFrameLatency 2\n" },
            Choice { label: "1 (lowest latency)", lines: "RHI.MaximumFrameLatency 1\nD3D12.MaximumFrameLatency 1\n" },
        ],
    },
    Opt {
        key: "GTSync",
        page: Page::Display,
        label: "Game thread sync",
        help: "What the game thread waits for each frame. RHI thread or swap chain lowers latency.",
        tgt: Tgt::Run,
        modes: ALL,
        pre: [0, 0],
        ch: &[
            Choice { label: "Game default (render thread)", lines: "" },
            Choice { label: "RHI thread", lines: "r.GTSyncType 1\n" },
            Choice { label: "Swap chain", lines: "r.GTSyncType 2\n" },
        ],
    },
    Opt {
        key: "Sharpen",
        page: Page::Image,
        label: "Sharpening (no Luma)",
        help: "Sharpening after TAA (no Luma). With Luma, use its Sharpness slider.",
        tgt: Tgt::Run,
        modes: NO_LUMA,
        pre: [0, 2],
        ch: &[
            Choice { label: "Game default (off)", lines: "" },
            Choice { label: "Light (0.3)", lines: "r.Tonemapper.Sharpen 0.3\n" },
            Choice { label: "Medium (0.5)", lines: "r.Tonemapper.Sharpen 0.5\n" },
            Choice { label: "Strong (1.0)", lines: "r.Tonemapper.Sharpen 1.0\n" },
        ],
    },
    Opt {
        key: "MotionBlur",
        page: Page::Image,
        label: "Motion blur",
        help: "Reduced keeps light blur on fast turns. Off removes it.",
        tgt: Tgt::Run,
        modes: ALL,
        pre: [0, 1],
        ch: &[
            Choice { label: "Game default", lines: "" },
            Choice { label: "Reduced", lines: "r.MotionBlur.Amount 0.25\nr.MotionBlur.Max 0.40\n" },
            Choice { label: "Off", lines: "r.MotionBlurQuality 0\n" },
        ],
    },
    Opt {
        key: "ChromAb",
        page: Page::Image,
        label: "Chromatic aberration",
        help: "Color fringing at the screen edges. Off removes it completely.",
        tgt: Tgt::Run,
        modes: ALL,
        pre: [0, 1],
        ch: &[
            Choice { label: "Game default", lines: "" },
            Choice { label: "Off", lines: "r.SceneColorFringeQuality 0\nr.SceneColorFringe.Max 0\n" },
        ],
    },
    Opt {
        key: "Vignette",
        page: Page::Image,
        label: "Vignette",
        help: "Darker screen corners. Off removes it completely. Also sets Luma's and RenoDX's slider.",
        tgt: Tgt::Run,
        modes: ALL,
        pre: [0, 0],
        ch: &[Choice { label: "Game default", lines: "" }, Choice { label: "Off", lines: "ShowFlag.Vignette 0\n" }],
    },
    Opt {
        key: "Grain",
        page: Page::Image,
        label: "Grain / dither noise (no Luma)",
        help: "Noise that hides banding. Off is cleaner but skies may band. Luma has its own slider.",
        tgt: Tgt::Run,
        modes: NO_LUMA,
        pre: [0, 0],
        ch: &[
            Choice { label: "Game default", lines: "" },
            Choice { label: "Off", lines: "r.Tonemapper.GrainQuantization 0\n" },
        ],
    },
    Opt {
        key: "DoF",
        page: Page::Image,
        label: "Depth of field",
        help: "Background blur in cutscenes and close-ups.",
        tgt: Tgt::Run,
        modes: ALL,
        pre: [0, 0],
        ch: &[Choice { label: "Game default", lines: "" }, Choice { label: "Off", lines: "r.DepthOfFieldQuality 0\n" }],
    },
    Opt {
        key: "LensFlare",
        page: Page::Image,
        label: "Lens flares",
        help: "Flares from bright lights.",
        tgt: Tgt::Run,
        modes: ALL,
        pre: [0, 0],
        ch: &[Choice { label: "Game default", lines: "" }, Choice { label: "Off", lines: "r.LensFlareQuality 0\n" }],
    },
    Opt {
        key: "Bloom",
        page: Page::Image,
        label: "Bloom",
        help: "Glow around bright areas. Also sets Luma's and RenoDX's bloom slider.",
        tgt: Tgt::Run,
        modes: ALL,
        pre: [0, 0],
        ch: &[Choice { label: "Game default", lines: "" }, Choice { label: "Off", lines: "r.BloomQuality 0\n" }],
    },
    Opt {
        key: "TAASamples",
        page: Page::Image,
        label: "Temporal jitter samples",
        help: "Jitter samples for TAA and DLSS. 16 gives DLSS a steadier image.",
        tgt: Tgt::Run,
        modes: ALL,
        pre: [0, 1],
        ch: &[
            Choice { label: "Game default (8)", lines: "" },
            Choice { label: "16", lines: "r.TemporalAASamples 16\n" },
        ],
    },
    Opt {
        key: "GameMenu",
        page: Page::Quality,
        label: "In-game options",
        help: "Writes the game's own Graphics options: Borderless, native resolution, High textures and shadows, 120 fps, 10 characters. HDR options are left alone.",
        tgt: Tgt::Game,
        modes: ALL,
        pre: [0, 1],
        ch: &[Choice { label: "Leave as they are", lines: "" }, Choice { label: "Set recommended", lines: "" }],
    },
    Opt {
        key: "Shadows",
        page: Page::Quality,
        label: "Shadow resolution",
        help: "Shadow sharpness. 4096 is the engine's cinematic value.",
        tgt: Tgt::Run,
        modes: ALL,
        pre: [0, 1],
        ch: &[
            Choice { label: "Game default (2048)", lines: "" },
            Choice { label: "4096", lines: "r.Shadow.MaxResolution 4096\nr.Shadow.MaxCSMResolution 4096\n" },
        ],
    },
    Opt {
        key: "ShadowDist",
        page: Page::Quality,
        label: "Shadow distance",
        help: "How far sharp dynamic shadows reach. Higher spreads the same detail over more ground. Costs GPU time.",
        tgt: Tgt::Run,
        modes: ALL,
        pre: [0, 1],
        ch: &[
            Choice { label: "Game default", lines: "" },
            Choice { label: "1.5x", lines: "r.Shadow.DistanceScale 1.5\n" },
            Choice { label: "2x", lines: "r.Shadow.DistanceScale 2\n" },
        ],
    },
    Opt {
        key: "ShadowDetail",
        page: Page::Quality,
        label: "Small object shadows",
        help: "Lets smaller objects cast shadows.",
        tgt: Tgt::Run,
        modes: ALL,
        pre: [0, 1],
        ch: &[
            Choice { label: "Game default", lines: "" },
            Choice { label: "More", lines: "r.Shadow.RadiusThreshold 0.005\n" },
            Choice { label: "Most", lines: "r.Shadow.RadiusThreshold 0.002\n" },
        ],
    },
    Opt {
        key: "ShadowFar",
        page: Page::Quality,
        label: "Distant shadow detail",
        help: "Keeps character and object shadows sharp further away and softens the switch to blurrier ones. Best with Shadow resolution 4096.",
        tgt: Tgt::Run,
        modes: ALL,
        pre: [0, 1],
        ch: &[
            Choice { label: "Game default", lines: "" },
            Choice {
                label: "High",
                lines: "r.Shadow.TexelsPerPixel 2\nr.Shadow.MinResolution 64\nr.Shadow.FadeResolution 32\nr.Shadow.CSM.TransitionScale 2\n",
            },
            Choice {
                label: "Ultra",
                lines: "r.Shadow.TexelsPerPixel 3\nr.Shadow.MinResolution 128\nr.Shadow.FadeResolution 16\nr.Shadow.PreShadowResolutionFactor 2\nr.Shadow.CSM.TransitionScale 2\n",
            },
        ],
    },
    Opt {
        key: "ViewDist",
        page: Page::Quality,
        label: "View distance",
        help: "How far objects and effects are drawn.",
        tgt: Tgt::Run,
        modes: ALL,
        pre: [0, 1],
        ch: &[
            Choice { label: "Game default", lines: "" },
            Choice { label: "1.5x", lines: "r.ViewDistanceScale 1.5\n" },
            Choice { label: "2x", lines: "r.ViewDistanceScale 2\n" },
            Choice { label: "3x", lines: "r.ViewDistanceScale 3\n" },
        ],
    },
    Opt {
        key: "MeshLOD",
        page: Page::Quality,
        label: "Object detail at distance",
        help: "Keeps detailed buildings and props longer. Less pop-in.",
        tgt: Tgt::Run,
        modes: ALL,
        pre: [0, 1],
        ch: &[
            Choice { label: "Game default", lines: "" },
            Choice { label: "High", lines: "r.StaticMeshLODDistanceScale 0.75\n" },
            Choice { label: "Ultra", lines: "r.StaticMeshLODDistanceScale 0.5\n" },
        ],
    },
    Opt {
        key: "CharLOD",
        page: Page::Quality,
        label: "Character detail",
        help: "More detailed characters at a distance.",
        tgt: Tgt::Run,
        modes: ALL,
        pre: [0, 1],
        ch: &[
            Choice { label: "Game default", lines: "" },
            Choice { label: "High", lines: "r.SkeletalMeshLODBias -1\n" },
            Choice { label: "Ultra", lines: "r.SkeletalMeshLODBias -2\n" },
        ],
    },
    Opt {
        key: "FoliageLOD",
        page: Page::Quality,
        label: "Foliage detail",
        help: "Detailed plants and grass farther away.",
        tgt: Tgt::Run,
        modes: ALL,
        pre: [0, 1],
        ch: &[
            Choice { label: "Game default", lines: "" },
            Choice { label: "2x", lines: "foliage.LODDistanceScale 2\n" },
            Choice { label: "3x", lines: "foliage.LODDistanceScale 3\n" },
        ],
    },
    Opt {
        key: "Aniso",
        page: Page::Quality,
        label: "Texture filtering",
        help: "Keeps textures sharp at shallow angles. Nearly free.",
        tgt: Tgt::Run,
        modes: ALL,
        pre: [0, 2],
        ch: &[
            Choice { label: "Game default (4x)", lines: "" },
            Choice { label: "8x", lines: "r.MaxAnisotropy 8\n" },
            Choice { label: "16x", lines: "r.MaxAnisotropy 16\n" },
        ],
    },
    Opt {
        key: "SSS",
        page: Page::Quality,
        label: "Skin shading",
        help: "Softer, more natural skin in close-ups.",
        tgt: Tgt::Run,
        modes: ALL,
        pre: [0, 1],
        ch: &[
            Choice { label: "Game default", lines: "" },
            Choice { label: "High (full resolution)", lines: "r.SSS.Quality 1\nr.SSS.HalfRes 0\n" },
        ],
    },
    Opt {
        key: "VolFog",
        page: Page::Quality,
        label: "Volumetric fog resolution",
        help: "Fog and light-shaft resolution. High removes blocky edges; Ultra is expensive.",
        tgt: Tgt::Run,
        modes: ALL,
        pre: [0, 1],
        ch: &[
            Choice { label: "Game default", lines: "" },
            Choice { label: "High", lines: "r.VolumetricFog.GridPixelSize 8\nr.VolumetricFog.GridSizeZ 128\n" },
            Choice { label: "Ultra", lines: "r.VolumetricFog.GridPixelSize 4\nr.VolumetricFog.GridSizeZ 128\n" },
        ],
    },
    Opt {
        key: "TexBoost",
        page: Page::Quality,
        label: "Texture detail boost",
        help: "Loads sharper textures earlier. Needs a large texture pool, or textures flicker.",
        tgt: Tgt::Run,
        modes: ALL,
        pre: [0, 0],
        ch: &[
            Choice { label: "Game default", lines: "" },
            Choice { label: "1.5x", lines: "r.Streaming.Boost 1.5\n" },
            Choice { label: "2x", lines: "r.Streaming.Boost 2\n" },
        ],
    },
    Opt {
        key: "Pool",
        page: Page::Performance,
        label: "Texture streaming pool",
        help: "VRAM for streamed textures. Larger = less pop-in. Auto uses about half your VRAM (max 12 GB).",
        tgt: Tgt::Run,
        modes: ALL,
        pre: [0, 1],
        ch: &[
            Choice { label: "Game default", lines: "" },
            Choice { label: "Auto (from your VRAM)", lines: "r.Streaming.PoolSize {AUTOPOOL}\n" },
            Choice { label: "3 GB", lines: "r.Streaming.PoolSize 3072\n" },
            Choice { label: "4 GB", lines: "r.Streaming.PoolSize 4096\n" },
            Choice { label: "6 GB", lines: "r.Streaming.PoolSize 6144\n" },
            Choice { label: "8 GB", lines: "r.Streaming.PoolSize 8192\n" },
            Choice { label: "10 GB", lines: "r.Streaming.PoolSize 10240\n" },
            Choice { label: "12 GB", lines: "r.Streaming.PoolSize 12288\n" },
        ],
    },
    Opt {
        key: "TempMem",
        page: Page::Performance,
        label: "Streaming upload memory",
        help: "Memory for uploading textures (game: 50 MB). 1000-2000 MB streams more smoothly.",
        tgt: Tgt::Run,
        modes: ALL,
        pre: [0, 2],
        ch: &[
            Choice { label: "Game default (50 MB)", lines: "" },
            Choice { label: "500 MB", lines: "r.Streaming.MaxTempMemoryAllowed 500\n" },
            Choice { label: "1000 MB", lines: "r.Streaming.MaxTempMemoryAllowed 1000\n" },
            Choice { label: "2000 MB", lines: "r.Streaming.MaxTempMemoryAllowed 2000\n" },
        ],
    },
    Opt {
        key: "UploadPacing",
        page: Page::Performance,
        label: "Texture upload pacing",
        help: "Spreads texture uploads over frames. Fewer streaming hitches; Strong may add pop-in.",
        tgt: Tgt::Run,
        modes: ALL,
        pre: [0, 0],
        ch: &[
            Choice { label: "Off (game default)", lines: "" },
            Choice {
                label: "Balanced",
                lines: "r.Streaming.AmortizeCPUToGPUCopy 1\nr.Streaming.MaxNumTexturesToStreamPerFrame 3\n",
            },
            Choice {
                label: "Strong",
                lines: "r.Streaming.AmortizeCPUToGPUCopy 1\nr.Streaming.MaxNumTexturesToStreamPerFrame 3\nr.Streaming.NumStaticComponentsProcessedPerFrame 3\n",
            },
        ],
    },
    Opt {
        key: "Streaming",
        page: Page::Performance,
        label: "Level streaming time budget",
        help: "Time per frame for loading level pieces. Smoother = fewer hitches, slower pop-in.",
        tgt: Tgt::Run,
        modes: ALL,
        pre: [0, 0],
        ch: &[
            Choice { label: "Game default", lines: "" },
            Choice {
                label: "Smoother frames",
                lines: "s.AsyncLoadingTimeLimit 2\ns.PriorityAsyncLoadingExtraTime 10\ns.LevelStreamingActorsUpdateTimeLimit 2\ns.LevelStreamingComponentsRegistrationGranularity 5\ns.UnregisterComponentsTimeLimit 0.5\n",
            },
            Choice {
                label: "Faster loading",
                lines: "s.AsyncLoadingTimeLimit 10\ns.PriorityAsyncLoadingExtraTime 40\ns.LevelStreamingActorsUpdateTimeLimit 10\ns.LevelStreamingComponentsRegistrationGranularity 20\ns.UnregisterComponentsTimeLimit 2\n",
            },
        ],
    },
    Opt {
        key: "ShaderLoad",
        page: Page::Performance,
        label: "Create shaders while loading",
        help: "Builds shaders while a level loads, not on first use. Fewer hitches (mostly DX11), longer loads.",
        tgt: Tgt::Start,
        modes: ALL,
        pre: [0, 0],
        ch: &[
            Choice { label: "Off (game default)", lines: "" },
            Choice { label: "On", lines: "r.CreateShadersOnLoad 1\n" },
        ],
    },
    Opt {
        key: "PSOCache",
        page: Page::Performance,
        label: "D3D12 pipeline disk cache",
        help: "Experimental: keeps DX12 pipelines on disk. Turn off if you see crashes or glitches.",
        tgt: Tgt::Start,
        modes: D3D12,
        pre: [0, 0],
        ch: &[
            Choice { label: "Off (game default)", lines: "" },
            Choice {
                label: "On (experimental)",
                lines: "D3D12.PSO.DiskCache 1\nD3D12.PSO.DriverOptimizedDiskCache 1\n",
            },
        ],
    },
    Opt {
        key: "ALT",
        page: Page::Performance,
        label: "Async loading thread",
        help: "Experimental: loads packages on their own thread. Can cut hitches, or crash. Turn off if anything breaks.",
        tgt: Tgt::Start,
        modes: ALL,
        pre: [0, 0],
        ch: &[
            Choice { label: "Off (game default)", lines: "" },
            Choice {
                label: "On (experimental)",
                lines: "[/Script/Engine.StreamingSettings]s.AsyncLoadingThreadEnabled True\n",
            },
        ],
    },
    Opt {
        key: "Precache",
        page: Page::Performance,
        label: "Pak precache speed (advanced)",
        help: "s.MaxIncomingRequestsToStall. Effect unproven; presets leave it alone.",
        tgt: Tgt::Run,
        modes: ALL,
        pre: [0, 0],
        ch: &[
            Choice { label: "Game default (100)", lines: "" },
            Choice { label: "1 (earlier proxy value)", lines: "s.MaxIncomingRequestsToStall 1\n" },
        ],
    },
    Opt {
        key: "Background",
        page: Page::Performance,
        label: "When alt-tabbed",
        help: "Pause rendering lets the GPU rest while alt-tabbed.",
        tgt: Tgt::Run,
        modes: ALL,
        pre: [0, 0],
        ch: &[
            Choice { label: "Keep running (game default)", lines: "" },
            Choice { label: "Pause rendering", lines: "t.IdleWhenNotForeground 1\n" },
        ],
    },
    Opt {
        key: "DevConsole",
        page: Page::Fixes,
        label: "Developer console (~ key)",
        help: "Unreal's console (~ key), e.g. stat fps.",
        tgt: Tgt::Loader,
        modes: ALL,
        pre: [0, 0],
        ch: &[
            Choice { label: "On", lines: "Features.DevConsole=1\n" },
            Choice { label: "Off", lines: "Features.DevConsole=0\n" },
        ],
    },
    Opt {
        key: "ConsoleInput",
        page: Page::Fixes,
        label: "Freeze game controls in console",
        help: "Your character stays still while you type in the console.",
        tgt: Tgt::Loader,
        modes: ALL,
        pre: [0, 0],
        ch: &[
            Choice { label: "On", lines: "Features.ConsoleBlocksInput=1\n" },
            Choice { label: "Off", lines: "Features.ConsoleBlocksInput=0\n" },
        ],
    },
    Opt {
        key: "LooseFiles",
        page: Page::Fixes,
        label: "Engine.ini support",
        help: "Lets the game read Engine.ini and loose files. Needed for Materia's Engine.ini settings.",
        tgt: Tgt::Loader,
        modes: ALL,
        pre: [0, 0],
        ch: &[
            Choice { label: "On", lines: "Features.LooseFiles=1\n" },
            Choice { label: "Off", lines: "Features.LooseFiles=0\n" },
        ],
    },
    Opt {
        key: "KeepRes",
        page: Page::Fixes,
        label: "Keep Engine.ini resolution",
        help: "Stops the game from replacing an r.SetRes from Engine.ini.",
        tgt: Tgt::Loader,
        modes: ALL,
        pre: [0, 0],
        ch: &[
            Choice { label: "On", lines: "Features.KeepIniResolution=1\n" },
            Choice { label: "Off", lines: "Features.KeepIniResolution=0\n" },
        ],
    },
    Opt {
        key: "FpsPrio",
        page: Page::Fixes,
        label: "Frame cap override fix",
        help: "Makes the game's frame-rate menu lose to Materia's cap. Keep it on.",
        tgt: Tgt::Loader,
        modes: ALL,
        pre: [0, 0],
        ch: &[
            Choice { label: "On", lines: "Features.MaxFPSIniPriority=1\n" },
            Choice { label: "Off", lines: "Features.MaxFPSIniPriority=0\n" },
        ],
    },
    Opt {
        key: "ExitGuard",
        page: Page::Fixes,
        label: "Exit fix",
        help: "Ends the game process if it keeps running after you quit.",
        tgt: Tgt::Loader,
        modes: ALL,
        pre: [0, 0],
        ch: &[
            Choice { label: "On (3 s)", lines: "Features.ExitGuard=1\nAdvanced.ExitGuardSeconds=3\n" },
            Choice { label: "On (5 s)", lines: "Features.ExitGuard=1\nAdvanced.ExitGuardSeconds=5\n" },
            Choice { label: "On (10 s)", lines: "Features.ExitGuard=1\nAdvanced.ExitGuardSeconds=10\n" },
            Choice { label: "Off", lines: "Features.ExitGuard=0\n" },
        ],
    },
    Opt {
        key: "CpuPrio",
        page: Page::Fixes,
        label: "Game process priority",
        help: "Above normal gives the game a small edge. High can starve audio and capture apps.",
        tgt: Tgt::Loader,
        modes: ALL,
        pre: [0, 1],
        ch: &[
            Choice { label: "Normal", lines: "Performance.ProcessPriority=Normal\n" },
            Choice { label: "Above normal", lines: "Performance.ProcessPriority=AboveNormal\n" },
            Choice { label: "High", lines: "Performance.ProcessPriority=High\n" },
        ],
    },
    Opt {
        key: "CCD",
        page: Page::Fixes,
        label: "Ryzen X3D cache affinity",
        help: "On 7900X3D/7950X3D/9900X3D/9950X3D, keeps the game on the V-Cache cores. No effect elsewhere.",
        tgt: Tgt::Loader,
        modes: ALL,
        pre: [0, 0],
        ch: &[
            Choice { label: "Auto", lines: "Performance.CacheCCDAffinity=Auto\n" },
            Choice { label: "Off", lines: "Performance.CacheCCDAffinity=Off\n" },
        ],
    },
    Opt {
        key: "Payload",
        page: Page::Fixes,
        label: "Use Materia's graphics settings",
        help: "Off skips every CVar file, to compare against the plain game.",
        tgt: Tgt::Loader,
        modes: ALL,
        pre: [0, 0],
        ch: &[
            Choice { label: "On", lines: "Features.CVarPayload=1\n" },
            Choice { label: "Off", lines: "Features.CVarPayload=0\n" },
        ],
    },
    Opt {
        key: "Fallbacks",
        page: Page::Fixes,
        label: "After a game update",
        help: "Experimental. Until Materia is updated, backup patterns can find game code that a game update moved.",
        tgt: Tgt::Loader,
        modes: ALL,
        pre: [0, 0],
        ch: &[
            Choice { label: "Exact matches only", lines: "Advanced.Fallbacks=0\n" },
            Choice { label: "Backup patterns (experimental)", lines: "Advanced.Fallbacks=1\n" },
        ],
    },
    Opt {
        key: "OwnMenu",
        page: Page::Fixes,
        label: "Materia menu in game (experimental)",
        help: "Experimental. Opens Materia's settings in game with a key, no ReShade needed.",
        tgt: Tgt::Loader,
        modes: ALL,
        pre: [0, 0],
        ch: &[
            Choice { label: "Off", lines: "Features.OwnMenu=0\n" },
            Choice { label: "On (experimental)", lines: "Features.OwnMenu=1\n" },
        ],
    },
    Opt {
        key: "OwnMenuKey",
        page: Page::Fixes,
        label: "Menu key",
        help: "Opens and closes Materia's menu in game. Luma uses Insert, ReShade uses Home.",
        tgt: Tgt::Loader,
        modes: ALL,
        pre: [0, 0],
        ch: &[
            Choice { label: "End", lines: "Features.OwnMenuKey=End\n" },
            Choice { label: "Delete", lines: "Features.OwnMenuKey=Delete\n" },
            Choice { label: "Page Down", lines: "Features.OwnMenuKey=PageDown\n" },
            Choice { label: "Pause", lines: "Features.OwnMenuKey=Pause\n" },
            Choice { label: "Scroll Lock", lines: "Features.OwnMenuKey=ScrollLock\n" },
        ],
    },
];
