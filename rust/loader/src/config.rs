//! ff7r_loader.ini: what is switched on, the field of view, keys, and Materia's saved choices.

use crate::game;
use crate::stack::{self, Mods, Stack};
use crate::win::{self, Published, wide, wide_path};
use std::path::{Path, PathBuf};
use windows::Win32::System::Threading::{
    ABOVE_NORMAL_PRIORITY_CLASS, HIGH_PRIORITY_CLASS, PROCESS_CREATION_FLAGS as PriorityClass,
};
use windows::Win32::System::WindowsProgramming::{
    GetPrivateProfileIntW, GetPrivateProfileStringW, WritePrivateProfileStringW,
};
use windows::Win32::UI::Input::KeyboardAndMouse::*;
use windows::core::PCWSTR;

pub const FOV_MIN: f32 = 40.0;
pub const FOV_MAX: f32 = 130.0;

/// [FOV]: the gameplay field of view (cutscene cameras keep theirs). Horizontal degrees at 16:9; keys are virtual-key
/// codes, 0 = none.
#[derive(Clone, Debug, PartialEq)]
pub struct FovConfig {
    pub enabled: bool,
    pub hotkeys: bool,
    pub value: f32,
    pub step: f32,
    pub game: f32,
    pub recommended: f32,
    pub key_down: u16,
    pub key_up: u16,
    pub key_toggle: u16,
    pub key_recommended: u16,
}

#[derive(Clone, Debug)]
pub struct Config {
    pub dev_console: bool,
    pub console_blocks_input: bool,
    pub loose_files: bool,
    pub keep_ini_resolution: bool,
    pub max_fps_ini_priority: bool,
    pub exclusive_fullscreen: bool,
    pub cvar_payload: bool,
    pub exit_guard: bool,
    pub exit_guard_seconds: u32,
    pub reassert_seconds: u32,
    /// `None`: leave the process priority alone.
    pub priority: Option<PriorityClass>,
    pub cache_ccd_affinity: bool,
    /// The Materia window in the ReShade overlay.
    pub in_game_window: bool,
    /// On a game build that isn't listed: no game features at the start after a failed one.
    pub safe_mode: bool,
    /// [Advanced] Fallbacks: a fallback signature may stand in for a primary that finds nothing.
    pub fallbacks: bool,
    /// Materia's own in-game menu (experimental, DX11 and DX12) and its key.
    pub own_menu: bool,
    pub own_menu_key: u16,
    /// NVIDIA's on-screen DLSS label, in this game only.
    pub dlss_indicator: bool,
    pub fov: FovConfig,
    pub stack: Stack,
    /// Why this stack was chosen, for the log.
    pub stack_why: &'static str,
}

impl Config {
    pub const DEFAULT: Self = Self {
        dev_console: true,
        console_blocks_input: true,
        loose_files: true,
        keep_ini_resolution: true,
        max_fps_ini_priority: true,
        exclusive_fullscreen: false,
        cvar_payload: true,
        exit_guard: true,
        exit_guard_seconds: 3,
        reassert_seconds: 20,
        priority: None,
        cache_ccd_affinity: true,
        in_game_window: true,
        safe_mode: true,
        fallbacks: false,
        own_menu: false,
        own_menu_key: VK_END.0,
        dlss_indicator: false,
        fov: FovConfig {
            enabled: false,
            hotkeys: true,
            value: 90.0,
            step: 5.0,
            game: game::GAME_FOV,
            recommended: 90.0,
            key_down: VK_F7.0,
            key_up: VK_F8.0,
            key_toggle: VK_F9.0,
            key_recommended: VK_F10.0,
        },
        stack: Stack::Untouched,
        stack_why: "no stack files found; launch flags untouched",
    };
}

static DEFAULTS: Config = Config::DEFAULT;
static CONFIG: Published<Config> = Published::new(&DEFAULTS);
static NO_FOLDER: PathBuf = PathBuf::new();
static FOLDER: Published<PathBuf> = Published::new(&NO_FOLDER);
static NO_INI: Ini = Ini { path: Vec::new() };
static INI: Published<Ini> = Published::new(&NO_INI);

/// The settings of this start.
pub fn config() -> &'static Config {
    CONFIG.get()
}

pub fn set_config(config: Config) {
    CONFIG.set(config);
}

/// The folder of this DLL (End\Binaries\Win64).
pub fn folder() -> &'static Path {
    FOLDER.get()
}

/// ff7r_loader.ini in `folder()`.
pub fn ini() -> &'static Ini {
    INI.get()
}

pub fn set_folder(folder: PathBuf) {
    INI.set(Ini::at(&folder.join(game::INI_NAME)));
    FOLDER.set(folder);
}

/// An INI file, read and written through Windows like Materia does.
pub struct Ini {
    path: Vec<u16>,
}

impl Ini {
    pub fn at(path: &Path) -> Self {
        Self { path: wide_path(path) }
    }

    /// A value without its inline comment (`;` or `#`) and trailing blanks; `default` when it is missing.
    pub fn text(&self, section: &str, key: &str, default: &str) -> String {
        let mut buffer = [0u16; 512];
        let (section, key, default) = (wide(section), wide(key), wide(default));
        // SAFETY: all texts end with a NUL and the buffer's size goes along with it.
        unsafe {
            GetPrivateProfileStringW(
                PCWSTR(section.as_ptr()),
                PCWSTR(key.as_ptr()),
                PCWSTR(default.as_ptr()),
                Some(&mut buffer),
                PCWSTR(self.path.as_ptr()),
            )
        };
        let value = String::from_utf16_lossy(win::until_nul(&buffer));
        let end = value.find([';', '#']).unwrap_or(value.len());
        value[..end].trim_end_matches([' ', '\t']).to_string()
    }

    pub fn int(&self, section: &str, key: &str, default: i32) -> i32 {
        let (section, key) = (wide(section), wide(key));
        // SAFETY: all texts end with a NUL.
        unsafe {
            GetPrivateProfileIntW(PCWSTR(section.as_ptr()), PCWSTR(key.as_ptr()), default, PCWSTR(self.path.as_ptr()))
                as i32
        }
    }

    pub fn switch(&self, section: &str, key: &str, default: bool) -> bool {
        self.int(section, key, default.into()) != 0
    }

    pub fn number(&self, section: &str, key: &str, default: f32) -> f32 {
        leading_number(&self.text(section, key, "")).map_or(default, |(value, _)| value as f32)
    }

    fn key(&self, section: &str, key: &str, default: VIRTUAL_KEY) -> u16 {
        parse_key(&self.text(section, key, ""), default.0)
    }

    /// Writes one value; other lines of the file stay as they are.
    pub fn set(&self, section: &str, key: &str, value: &str) -> bool {
        let (section, key, value) = (wide(section), wide(key), wide(value));
        // SAFETY: all texts end with a NUL.
        unsafe {
            WritePrivateProfileStringW(
                PCWSTR(section.as_ptr()),
                PCWSTR(key.as_ptr()),
                PCWSTR(value.as_ptr()),
                PCWSTR(self.path.as_ptr()),
            )
            .is_ok()
        }
    }
}

/// The decimal number a text starts with, and what follows it (like C's strtod, without inf, nan and hex).
pub fn leading_number(text: &str) -> Option<(f64, &str)> {
    let bytes = text.as_bytes();
    let digits = |mut i: usize| {
        while bytes.get(i).is_some_and(u8::is_ascii_digit) {
            i += 1;
        }
        i
    };
    let sign = usize::from(matches!(bytes.first(), Some(b'+' | b'-')));
    let whole = digits(sign);
    let mut end = whole;
    if bytes.get(whole) == Some(&b'.') {
        end = digits(whole + 1);
        if end == whole + 1 && whole == sign {
            return None; // a lone point
        }
    } else if whole == sign {
        return None;
    }
    if matches!(bytes.get(end), Some(b'e' | b'E')) {
        let start = end + 1 + usize::from(matches!(bytes.get(end + 1), Some(b'+' | b'-')));
        let after = digits(start);
        if after > start {
            end = after;
        }
    }
    Some((text[..end].parse().ok()?, &text[end..]))
}

/// Key names: F1-F24, A-Z, 0-9, Num0-Num9, NumPlus, NumMinus, PageUp, PageDown, Insert, Delete, Home, End, Pause,
/// ScrollLock, or a virtual-key code (0x76). None or 0 = no key; anything else = `default`.
pub fn parse_key(name: &str, default: u16) -> u16 {
    const NAMED: [(&str, VIRTUAL_KEY); 10] = [
        ("NumPlus", VK_ADD),
        ("NumMinus", VK_SUBTRACT),
        ("PageUp", VK_PRIOR),
        ("PageDown", VK_NEXT),
        ("Insert", VK_INSERT),
        ("Delete", VK_DELETE),
        ("Home", VK_HOME),
        ("End", VK_END),
        ("Pause", VK_PAUSE),
        ("ScrollLock", VK_SCROLL),
    ];
    if name.eq_ignore_ascii_case("None") || name == "0" {
        return 0;
    }
    let number = |text: &str, radix: u32| -> Option<u16> {
        let end = text.find(|c: char| !c.is_digit(radix)).unwrap_or(text.len());
        u16::from_str_radix(&text[..end], radix).ok()
    };
    if let Some(n) = name.strip_prefix(['F', 'f']).and_then(|rest| number(rest, 10))
        && (1..=24).contains(&n)
    {
        return VK_F1.0 + n - 1;
    }
    if let &[c] = name.as_bytes()
        && c.is_ascii_alphanumeric()
    {
        return c.to_ascii_uppercase().into();
    }
    if let &[n, u, m, digit @ b'0'..=b'9'] = name.as_bytes()
        && [n, u, m].eq_ignore_ascii_case(b"num")
    {
        return VK_NUMPAD0.0 + u16::from(digit - b'0');
    }
    if let Some((_, key)) = NAMED.iter().find(|(n, _)| name.eq_ignore_ascii_case(n)) {
        return key.0;
    }
    match name.strip_prefix("0x").or(name.strip_prefix("0X")).and_then(|rest| number(rest, 16)) {
        Some(code @ 1..=255) => code,
        _ => default,
    }
}

/// Reads the settings from ff7r_loader.ini; what is missing or out of range gets its default.
pub fn load(mods: &Mods) -> Config {
    let ini = ini();
    let d = &Config::DEFAULT;
    let feature = |key, default| ini.switch("Features", key, default);
    let in_range = |value: f32, min: f32, max: f32, default: f32| {
        if (min..=max).contains(&value) { value } else { default }
    };
    let mut c = Config {
        dev_console: feature("DevConsole", d.dev_console),
        console_blocks_input: feature("ConsoleBlocksInput", d.console_blocks_input),
        loose_files: feature("LooseFiles", d.loose_files),
        keep_ini_resolution: feature("KeepIniResolution", d.keep_ini_resolution),
        max_fps_ini_priority: feature("MaxFPSIniPriority", d.max_fps_ini_priority),
        exclusive_fullscreen: feature("ExclusiveFullscreen", d.exclusive_fullscreen) || use_fullscreen_file(),
        cvar_payload: feature("CVarPayload", d.cvar_payload),
        exit_guard: feature("ExitGuard", d.exit_guard),
        in_game_window: feature("InGameWindow", d.in_game_window),
        own_menu: feature("OwnMenu", d.own_menu),
        own_menu_key: ini.key("Features", "OwnMenuKey", VK_END),
        dlss_indicator: feature("DLSSIndicator", d.dlss_indicator),
        exit_guard_seconds: ini.int("Advanced", "ExitGuardSeconds", 3).clamp(1, 60) as u32,
        reassert_seconds: ini.int("Advanced", "ReassertSeconds", 20).clamp(0, 600) as u32,
        safe_mode: ini.switch("Advanced", "SafeMode", d.safe_mode),
        fallbacks: ini.switch("Advanced", "Fallbacks", d.fallbacks),
        priority: match ini.text("Performance", "ProcessPriority", "Normal").to_ascii_lowercase().as_str() {
            "abovenormal" => Some(ABOVE_NORMAL_PRIORITY_CLASS),
            "high" => Some(HIGH_PRIORITY_CLASS),
            _ => None,
        },
        cache_ccd_affinity: !matches!(
            ini.text("Performance", "CacheCCDAffinity", "Auto").to_ascii_lowercase().as_str(),
            "off" | "0"
        ),
        fov: FovConfig {
            enabled: ini.switch("FOV", "Enabled", d.fov.enabled),
            hotkeys: ini.switch("FOV", "Hotkeys", d.fov.hotkeys),
            value: ini.number("FOV", "Value", d.fov.value).clamp(FOV_MIN, FOV_MAX),
            step: in_range(ini.number("FOV", "Step", d.fov.step), 0.5, 20.0, d.fov.step),
            game: in_range(ini.number("FOV", "GameFOV", d.fov.game), 20.0, 120.0, d.fov.game),
            recommended: in_range(
                ini.number("FOV", "Recommended", d.fov.recommended),
                FOV_MIN,
                FOV_MAX,
                d.fov.recommended,
            ),
            key_down: ini.key("FOV", "KeyDown", VK_F7),
            key_up: ini.key("FOV", "KeyUp", VK_F8),
            key_toggle: ini.key("FOV", "KeyToggle", VK_F9),
            key_recommended: ini.key("FOV", "KeyRecommended", VK_F10),
        },
        ..Config::DEFAULT
    };
    (c.stack, c.stack_why) = stack::choose(&ini.text("Stack", "Mode", "Auto"), mods);
    c
}

/// usefullscreen.txt, kept from FFVIIHook setups: next to the DLL, in the game's root or in the working folder.
fn use_fullscreen_file() -> bool {
    let (here, root) = (Path::new("usefullscreen.txt"), Path::new(r"..\..\..\usefullscreen.txt"));
    [&folder().join(here), &folder().join(root), here, root].into_iter().any(win::file_exists)
}
