//! Turns the features on: finds every place in the game, checks it, hooks or patches it, and logs what works.

use crate::config::Config;
use crate::cvars;
use crate::engine::{self, LISTED};
use crate::fov;
use crate::hooks::{self, Original};
use crate::image::{Image, patch};
use crate::logln;
use crate::sigs::{Expected, Scan, Slot};
use crate::win::{Ptr, Published};
use std::borrow::Cow;
use std::sync::atomic::Ordering::Relaxed;
use std::time::Instant;

type State = Cow<'static, str>;
const OFF: State = Cow::Borrowed("off");
const ON: State = Cow::Borrowed("ON");
const UNAVAILABLE: State = Cow::Borrowed("unavailable");

/// What each feature says in the log.
#[derive(Clone, Debug)]
pub struct States {
    pub console: State,
    pub input: State,
    pub loose_files: State,
    pub resolution: State,
    pub max_fps: State,
    pub fullscreen: State,
    pub fov: State,
}

static ALL_OFF: States =
    States { console: OFF, input: OFF, loose_files: OFF, resolution: OFF, max_fps: OFF, fullscreen: OFF, fov: OFF };
static STATES: Published<States> = Published::new(&ALL_OFF);

/// The features' states at this start (all off in safe mode).
#[cfg_attr(not(test), allow(dead_code))]
pub fn states() -> &'static States {
    STATES.get()
}

/// Counts for the log's summary.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Counts {
    /// Features that are on in the ini but could not start.
    pub off: usize,
    /// Patch points found by a fallback signature.
    pub fallbacks: usize,
    /// Patch points only a fallback has, with [Advanced] Fallbacks off.
    pub held: usize,
}

pub struct Installed {
    pub counts: Counts,
    /// Address of the console manager's global.
    pub manager: Option<usize>,
    #[cfg_attr(not(test), allow(dead_code))]
    pub scan: Scan,
}

/// Creates a hook that is switched on with the others at the end.
fn hook(image: &Image, scan: &Scan, slot: Slot, ours: usize, original: &'static Original) -> bool {
    let Some(target) = scan.address(slot) else { return false };
    // SAFETY: the address is the start of the function this hook was written for (`sigs`).
    match unsafe { hooks::queue(target, ours, original) } {
        Ok(()) => {
            logln!("  hook {:<22} at RVA 0x{:X}", slot.name(), image.rva(target));
            true
        }
        Err(call) => {
            logln!("  hook {}: {call} failed", slot.name());
            false
        }
    }
}

/// Runs in DllMain, before the game's WinMain.
pub fn install(image: &Image, c: &Config) -> Installed {
    let started = Instant::now();
    let scan = Scan::new(image, LISTED.load(Relaxed), c.fallbacks);
    logln!("signature scan: {} ms over {} MB of code", started.elapsed().as_millis(), image.text.len() >> 20);
    let mut counts = Counts::default();
    log_signatures(image, &scan, &mut counts);
    let manager = find_console_manager(image, &scan, c.fallbacks, &mut counts);
    cvars::set_manager(manager);

    let mut states = ALL_OFF.clone();
    if !hooks::start() {
        logln!("FATAL: MinHook init failed; no game features");
        counts.off = 7;
        STATES.set(states);
        return Installed { counts, manager, scan };
    }
    logln!("features:");
    if c.dev_console {
        dev_console(image, &scan, c, &mut states);
    }
    if c.loose_files {
        states.loose_files = loose_files(image, &scan);
    }
    if c.keep_ini_resolution {
        states.resolution = keep_ini_resolution(image, &scan, c.fallbacks, manager.is_some(), &mut counts);
    }
    if c.max_fps_ini_priority {
        states.max_fps = if max_fps_priority(image, &scan) { ON } else { UNAVAILABLE };
    }
    if c.exclusive_fullscreen {
        states.fullscreen = if exclusive_fullscreen(image, &scan) { ON } else { UNAVAILABLE };
    }
    if c.fov.enabled || c.fov.hotkeys {
        states.fov = field_of_view(image, &scan, c);
    }
    if let Err(status) = hooks::apply_queued() {
        logln!("  WARNING: MH_ApplyQueued returned {status}; hooked features may be inactive");
    }

    let list = [
        ("DevConsole .............", &states.console),
        ("ConsoleBlocksInput .....", &states.input),
        ("LooseFiles (Engine.ini) ", &states.loose_files),
        ("KeepIniResolution ......", &states.resolution),
        ("MaxFPSIniPriority ......", &states.max_fps),
        ("ExclusiveFullscreen ....", &states.fullscreen),
        ("FOV ....................", &states.fov),
    ];
    for (name, state) in list {
        logln!("  {name} {state}");
        counts.off += usize::from(state.starts_with("unavailable") || state.starts_with("PARTIAL"));
    }
    counts.off += usize::from(c.cvar_payload && manager.is_none());
    STATES.set(states);
    Installed { counts, manager, scan }
}

fn log_signatures(image: &Image, scan: &Scan, counts: &mut Counts) {
    let mut missing = false;
    for slot in Slot::ALL {
        let (name, f) = (slot.name(), scan.found(slot));
        if slot.expects() == Expected::CallSites {
            logln!("  sig {name:<22} {} matching site(s)", scan.primary_hits(slot));
            continue;
        }
        let Some(address) = f.address else {
            missing = true;
            counts.held += usize::from(f.held);
            let why = match f {
                _ if f.taken => "HOOKED by another mod (skipped)",
                _ if f.held => "NOT FOUND (a fallback has it; fallbacks are off)",
                _ if f.conflict => "CONFLICT (skipped)",
                _ if scan.primary_hits(slot) > 1 => "AMBIGUOUS (skipped)",
                _ => "NOT FOUND (skipped)",
            };
            logln!("  sig {name:<22} {why}");
            continue;
        };
        let rva = image.rva(address);
        if f.nth == 0 {
            logln!("  sig {name:<22} found  RVA 0x{rva:X}");
        } else {
            counts.fallbacks += 1;
            logln!("  sig {name:<22} found  RVA 0x{rva:X} (fallback {})", f.nth);
        }
        if f.conflict {
            logln!("  note: {name}: a fallback signature points elsewhere; the listed build's own signature is used");
        }
    }
    if missing && crate::stack::mods().ffviihook {
        logln!(
            "  note: FFVIIHook (xinput1_3.dll) patches the same functions; remove it and the missing signatures should \
             return"
        );
    }
}

/// The call sites vote for the global. Without a full call site, the short form (name and call) still proves the
/// engine's lookup slot, and the global comes from the CVar Set function; that one is also the cross-check.
fn find_console_manager(image: &Image, scan: &Scan, fallbacks: bool, counts: &mut Counts) -> Option<usize> {
    let globals = scan.sites.iter().filter_map(|&at| image.rip_target(at, 3, 7)).filter(|&at| image.in_data(at));
    let globals: Vec<usize> = globals.collect();
    let voted = globals.first().copied();
    let conflicts = globals.iter().filter(|&&g| Some(g) != voted).count();
    let lookups: usize = crate::sigs::signatures_of(Slot::FindSite)
        .filter(|(_, s)| matches!(s.kind, crate::sigs::Kind::Sites { .. }))
        .map(|(i, _)| scan.hits[i].count)
        .sum();
    let from_set = scan.found(Slot::FindSite);
    let from_set = if from_set.conflict { None } else { from_set.seen };
    if conflicts > 0 {
        logln!("console manager: {conflicts} conflicting call sites; CVar payload disabled");
        return None;
    }
    match (voted, from_set.filter(|_| lookups > 0)) {
        (Some(global), _) if from_set.is_some_and(|other| other != global) && !LISTED.load(Relaxed) => {
            logln!("console manager: the call sites and the CVar Set function disagree; CVar payload disabled");
            None
        }
        (Some(global), _) => {
            let rva = image.rva(global);
            logln!("console manager: global at RVA 0x{rva:X} ({} call site(s) agree)", globals.len());
            voted
        }
        (None, Some(global)) if fallbacks => {
            counts.fallbacks += 1;
            let rva = image.rva(global);
            logln!(
                "console manager: global at RVA 0x{rva:X} (fallback: from the CVar Set function, {lookups} lookup(s) \
                 seen)"
            );
            Some(global)
        }
        (None, Some(_)) => {
            counts.held += 1;
            logln!("console manager: not found (a fallback has it; fallbacks are off); CVar payload disabled");
            None
        }
        (None, None) => {
            logln!("console manager: not found; CVar payload disabled");
            None
        }
    }
}

fn dev_console(image: &Image, scan: &Scan, c: &Config, states: &mut States) {
    let places = (scan.address(Slot::ConstructObject), scan.address(Slot::GEngine), scan.address(Slot::ViewportInit));
    // the init registers engine delegates, so it must use the GEngine that was found
    let on = if let (Some(construct), Some(engine), Some(init)) = places
        && image.code_refers(init, engine, false)
    {
        engine::CONSTRUCT_OBJECT.set(construct as Ptr);
        engine::GENGINE.store(engine, Relaxed);
        let ours = engine::viewport_init_hook as engine::ViewportInit as usize;
        hook(image, scan, Slot::ViewportInit, ours, &engine::VIEWPORT_INIT)
    } else {
        false
    };
    states.console = if on { ON } else { UNAVAILABLE };
    if !c.console_blocks_input {
        return;
    }
    if !on {
        states.input = "needs DevConsole".into();
        return;
    }
    let hook = |slot, ours: extern "C" fn(), original| hook(image, scan, slot, ours as usize, original);
    states.input = if !hook(Slot::ConsoleState, engine::console_state_hook, &engine::CONSOLE_STATE) {
        UNAVAILABLE
    } else {
        let a = hook(Slot::InputA, engine::input_a_hook, &engine::INPUT_A);
        let b = hook(Slot::InputB, engine::input_b_hook, &engine::INPUT_B);
        match (a, b) {
            (true, true) => ON,
            (false, false) => UNAVAILABLE,
            _ => "PARTIAL".into(),
        }
    };
}

/// AllowLooseFile is what lets Engine.ini through. PakFileExists alone would hide pak files behind loose copies the
/// engine then refuses, so it is only hooked together with it.
fn loose_files(image: &Image, scan: &Scan) -> State {
    let ours = engine::loose_file_hook as extern "C" fn(Ptr, Ptr) -> u64 as usize;
    if !hook(image, scan, Slot::LooseFile, ours, &engine::LOOSE_FILE) {
        return UNAVAILABLE;
    }
    let ours = engine::pak_exists_hook as engine::PakExists as usize;
    if hook(image, scan, Slot::PakExists, ours, &engine::PAK_EXISTS) {
        ON
    } else {
        "PARTIAL (Engine.ini works; loose game files do not)".into()
    }
}

fn keep_ini_resolution(image: &Image, scan: &Scan, fallbacks: bool, manager: bool, counts: &mut Counts) -> State {
    let own_pointer = scan.address(Slot::SetRes);
    engine::SETRES.store(own_pointer.unwrap_or(0), Relaxed);
    let Some(set) = scan.address(Slot::CVarSet) else { return UNAVAILABLE };
    let layout = engine::find_layout(image, set);
    engine::set_layout(layout);
    // it is the Set of a CVar class, at the slot the payload calls
    let in_vtable = image.vtable_has(set, engine::SET_SLOT);
    let by_name = own_pointer.is_none() && manager;
    let mut possible =
        (own_pointer.is_some() || by_name) && (layout.flags.is_some() || layout.value.is_some()) && in_vtable;
    if possible && by_name && !fallbacks {
        possible = false;
        counts.held += 1;
    }
    let ours = engine::cvar_set_hook as engine::CVarSet as usize;
    let on = possible && hook(image, scan, Slot::CVarSet, ours, &engine::CVAR_SET);
    let hex = |offset: Option<usize>| offset.map_or("?".into(), |o| format!("+0x{o:X}"));
    let note = if in_vtable { "" } else { "; not in a CVar vtable" };
    logln!("  cvar layout: flags {}, value {}{note}", hex(layout.flags), hex(layout.value));
    if !on {
        UNAVAILABLE
    } else if by_name {
        counts.fallbacks += 1;
        "ON (r.SetRes looked up by name)".into()
    } else if layout.flags.is_some() {
        ON
    } else {
        "ON (fallback rule)".into()
    }
}

/// The game's t.MaxFPS writer always uses ECVF_SetByScalability (the lowest real priority) instead of the current
/// priority, so Engine.ini and ff7_cvars values win over the menu.
fn max_fps_priority(image: &Image, scan: &Scan) -> bool {
    const GAME: [u8; 3] = [0x0F, 0x44, 0xC1]; // cmove eax,ecx
    const OURS: [u8; 3] = [0x90, 0x89, 0xC8]; // nop; mov eax,ecx
    scan.address(Slot::MaxFps).is_some_and(|at| image.bytes(at, 3) == Some(&GAME) && patch(at, &OURS))
}

/// The window mode suffix "wf" (borderless) becomes "f" (exclusive fullscreen).
fn exclusive_fullscreen(image: &Image, scan: &Scan) -> bool {
    scan.address(Slot::WindowMode).is_some_and(|at| image.wide_eq(at, "wf") && patch(at, &[b'f', 0, 0, 0]))
}

fn field_of_view(image: &Image, scan: &Scan, c: &Config) -> State {
    fov::start(&c.fov);
    let (camera, cutscene) = (scan.address(Slot::Camera), scan.address(Slot::CutsceneCamera));
    let (Some(camera), Some(cutscene)) = (camera, cutscene) else {
        let half = camera.is_some();
        return if half { "unavailable (cutscene camera not found)".into() } else { UNAVAILABLE };
    };
    // the cutscene camera's function calls the camera function (Super::GetCameraView): the pair belongs together
    if !image.code_refers(cutscene, camera, true) {
        return "unavailable (cutscene camera does not call the camera function)".into();
    }
    if !hook(image, scan, Slot::Camera, fov::camera_hook as fov::GetCameraView as usize, &fov::CAMERA) {
        return UNAVAILABLE;
    }
    if !hook(image, scan, Slot::CutsceneCamera, fov::cutscene_hook as fov::GetCameraView as usize, &fov::CUTSCENE) {
        hooks::remove(camera);
        return UNAVAILABLE;
    }
    fov::set_hooked(true);
    let on = if c.fov.enabled { "ON" } else { "game FOV," };
    let keys = if c.fov.hotkeys { ", hotkeys" } else { "" };
    format!("{on} {:.0} (game {:.0}){keys}", c.fov.value, c.fov.game).into()
}

/// The lines Materia reads to tell the user about a game update.
pub fn log_summary(counts: Counts, safe: bool) {
    let listed = LISTED.load(Relaxed);
    let Counts { off, fallbacks, held } = counts;
    let build = if listed { "listed" } else { "unlisted" };
    logln!("summary: build={build} off={off} fallback={fallbacks} held={held} safe={}", u8::from(safe));
    if !listed && !safe && (off > 0 || fallbacks > 0) {
        logln!(
            "note: this loader does not know this game version. {off} feature(s) are off, {fallbacks} patch point(s) \
             were found by fallback. Update Materia."
        );
    }
    if held > 0 {
        logln!(
            "note: fallbacks have {held} more patch point(s). To use them: [Advanced] Fallbacks=1 (Materia: Fixes, \
             After a game update)."
        );
    }
}
