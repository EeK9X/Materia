//! Patch guard, for game builds that aren't in `game::BUILDS`.
//!
//! A game update can change code so far that a hook in the wrong place kills the game while it starts. The loader can't
//! see that coming, but it can see it afterwards. On an unlisted build it notes "starting" in a small state file next to
//! the log and marks the build good ("ok") once the game's window has been up for 30 seconds and the camera hook (it
//! first runs in play) for 10, or 5 minutes without it. A good build is not watched again.
//!
//! A start that finds "starting" left over from the same build and loader (the game died first) runs in safe mode: no
//! hooks, no patches, no CVar calls, only what needs no game code (launch flag, CPU options, exit guard). A quit before
//! the start was confirmed proves nothing either way: it is noted as "quit", and three of those in a row count as a
//! failed start too (a game that gives up in an orderly way looks like a quit). Safe mode stays until the game or the
//! loader changes, or Materia's Apply deletes the file.

use crate::config::Config;
use crate::win::{self, LineBuffer, Published, sleep};
use crate::{exit, fov, logln};
use std::fmt::Write;
use std::path::Path;
use std::sync::atomic::{AtomicU8, Ordering::Relaxed};
use windows::Win32::System::SystemInformation::GetTickCount;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u8)]
pub enum Phase {
    /// No state is kept (no file).
    None,
    Starting,
    Quit,
    Ok,
    Safe,
}

impl Phase {
    const ALL: [Self; 5] = [Self::None, Self::Starting, Self::Quit, Self::Ok, Self::Safe];

    fn name(self) -> &'static str {
        match self {
            Self::None => "none",
            Self::Starting => "starting",
            Self::Quit => "quit",
            Self::Ok => "ok",
            Self::Safe => "safe",
        }
    }
}

/// What the state file holds.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct State {
    /// The game build's TimeDateStamp.
    pub stamp: u32,
    /// This loader's version and switches.
    pub loader: String,
    pub phase: Phase,
    /// Starts in a row without a verdict.
    pub tries: u32,
}

static NO_STATE: State = State { stamp: 0, loader: String::new(), phase: Phase::None, tries: 0 };
/// What this start wrote. The phase can change later; it is kept apart so that nothing is allocated while the process
/// ends.
static STATE: Published<State> = Published::new(&NO_STATE);
static PHASE: AtomicU8 = AtomicU8::new(Phase::None as u8);
static NO_PATH: Vec<u16> = Vec::new();
static PATH: Published<Vec<u16>> = Published::new(&NO_PATH);

const WINDOW_MS: u32 = 30_000;
const CAMERA_MS: u32 = 10_000;
const NO_CAMERA_MS: u32 = 300_000;
const MAX_QUITS: u32 = 3;

/// What to note for the next start; phase `Safe` means that this one runs in safe mode.
fn decide(previous: Option<&State>, stamp: u32, loader: &str, listed: bool, enabled: bool) -> State {
    let note = |phase, tries| State { stamp, loader: loader.into(), phase, tries };
    if listed || !enabled {
        return note(Phase::None, 0);
    }
    match previous.filter(|p| p.stamp == stamp && p.loader == loader) {
        Some(State { phase: Phase::Starting | Phase::Safe, .. }) => note(Phase::Safe, 0),
        Some(State { phase: Phase::Quit, tries, .. }) if *tries >= MAX_QUITS => note(Phase::Safe, 0),
        Some(State { phase: Phase::Quit, tries, .. }) => note(Phase::Starting, tries + 1),
        Some(State { phase: Phase::Ok, .. }) => note(Phase::Ok, 0),
        _ => note(Phase::Starting, 1),
    }
}

/// The verdict is for this loader with these switches: another choice in the ini is a new start to watch.
fn tag(c: &Config) -> String {
    let switches = [
        c.dev_console,
        c.console_blocks_input,
        c.loose_files,
        c.keep_ini_resolution,
        c.max_fps_ini_priority,
        c.exclusive_fullscreen,
        c.cvar_payload,
        c.in_game_window,
        c.fov.enabled || c.fov.hotkeys,
        c.fallbacks,
        c.own_menu,
    ];
    let bits = switches.iter().enumerate().fold(0u32, |bits, (i, on)| bits | u32::from(*on) << i);
    format!("{}-{bits:X}", crate::loader_version!())
}

/// A start is good once the window has been up long enough and the camera hook, which first runs in play, has run
/// (`None`: not yet). Without it, a long time in the menus is enough.
fn is_good(window_ms: u32, camera_hooked: bool, camera_ms: Option<u32>) -> bool {
    window_ms >= WINDOW_MS
        && (!camera_hooked || camera_ms.is_some_and(|ms| ms >= CAMERA_MS) || window_ms >= NO_CAMERA_MS)
}

/// Reads "build=698BA49C loader=3.9-1FF phase=starting tries=1".
fn parse(text: &str) -> Option<State> {
    let mut words = text.split_ascii_whitespace();
    let mut value = |key: &str| words.next()?.strip_prefix(key)?.strip_prefix('=');
    let stamp = u32::from_str_radix(value("build")?, 16).ok()?;
    let loader = value("loader")?.to_string();
    let phase = value("phase")?;
    let phase = Phase::ALL.into_iter().skip(1).find(|p| p.name() == phase)?;
    Some(State { stamp, loader, phase, tries: value("tries")?.parse().ok()? })
}

fn read(path: &Path) -> Option<State> {
    parse(std::str::from_utf8(&win::read_file(path)?).ok()?)
}

/// Writes the state file, or deletes it when no state is kept. Allocates nothing: it also runs while the process ends.
fn write(phase: Phase) {
    let (state, path) = (STATE.get(), PATH.get());
    PHASE.store(phase as u8, Relaxed);
    if phase == Phase::None {
        return win::delete_file(path);
    }
    let mut line = LineBuffer::<128>::new();
    let State { stamp, loader, tries, .. } = state;
    let _ = write!(line, "build={stamp:08X} loader={loader} phase={} tries={tries}\r\n", phase.name());
    win::overwrite(path, line.bytes());
}

fn phase() -> Phase {
    Phase::ALL[usize::from(PHASE.load(Relaxed)) % Phase::ALL.len()]
}

/// Decides how this start runs and notes it in the state file; true: safe mode.
pub fn start(path: &Path, stamp: u32, listed: bool, c: &Config) -> bool {
    PATH.set(win::wide_path(path));
    let state = decide(read(path).as_ref(), stamp, &tag(c), listed, c.safe_mode);
    let phase = state.phase;
    STATE.set(state);
    write(phase);
    phase == Phase::Safe
}

/// This start has to be watched (`confirm`).
pub fn is_watching() -> bool {
    phase() == Phase::Starting
}

/// Watches until the start can be called good.
pub fn confirm() {
    while exit::main_window().is_none() {
        sleep(500);
    }
    // SAFETY: no arguments.
    let ticks = || unsafe { GetTickCount() };
    let shown = ticks();
    loop {
        sleep(1000);
        let camera = Some(fov::first_camera_tick()).filter(|&t| t != 0).map(|t| ticks().wrapping_sub(t));
        if is_good(ticks().wrapping_sub(shown), fov::is_hooked(), camera) {
            break;
        }
    }
    if exit::main_window().is_some() {
        write(Phase::Ok);
        logln!("patch guard: start confirmed on this game version");
    }
}

/// The game was quit: before the start was confirmed, that is noted.
pub fn clean_exit() {
    if phase() == Phase::Starting {
        write(Phase::Quit);
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::config;

    const NEW: u32 = 0x7000_0001;

    #[test]
    fn safe_mode_rules() {
        let state = |phase, tries| State { stamp: NEW, loader: "3.9".into(), phase, tries };
        let run = |previous: Option<&State>, stamp, loader: &str, listed, enabled| {
            let next = decide(previous, stamp, loader, listed, enabled);
            assert_eq!((next.stamp, next.loader.as_str()), (stamp, loader));
            (next.phase, next.tries)
        };
        let died = state(Phase::Starting, 1);
        assert_eq!(run(Some(&died), 0x698B_A49C, "3.9", true, true), (Phase::None, 0), "listed build: no state kept");
        assert_eq!(run(None, NEW, "3.9", false, true), (Phase::Starting, 1), "unlisted build, first start");
        assert_eq!(run(Some(&died), NEW, "3.9", false, true).0, Phase::Safe, "the start before never finished");
        let safe = state(Phase::Safe, 0);
        assert_eq!(run(Some(&safe), NEW, "3.9", false, true).0, Phase::Safe, "safe mode stays");
        assert_eq!(run(Some(&safe), NEW, "4.0", false, true), (Phase::Starting, 1), "a new loader tries again");
        assert_eq!(run(Some(&safe), NEW + 1, "3.9", false, true).0, Phase::Starting, "another build tries again");
        assert_eq!(run(Some(&safe), NEW, "3.9", false, false).0, Phase::None, "[Advanced] SafeMode=0: never");
        let quit = state(Phase::Quit, 1);
        assert_eq!(run(Some(&quit), NEW, "3.9", false, true), (Phase::Starting, 2), "a quit is watched and counted");
        let quits = state(Phase::Quit, MAX_QUITS);
        assert_eq!(run(Some(&quits), NEW, "3.9", false, true).0, Phase::Safe, "three early quits in a row");
        let good = state(Phase::Ok, 0);
        assert_eq!(run(Some(&good), NEW, "3.9", false, true).0, Phase::Ok, "a good build is not watched again");
        assert_eq!(run(Some(&good), NEW + 1, "3.9", false, true), (Phase::Starting, 1), "the next build is");
    }

    #[test]
    fn verdict_per_version_and_switches() {
        let base = Config::DEFAULT;
        let first = tag(&base);
        assert!(first.starts_with(concat!(crate::loader_version!(), "-")));
        let fallbacks = tag(&Config { fallbacks: true, ..base.clone() });
        let menu = tag(&Config { own_menu: true, ..base });
        assert!(first != fallbacks && first != menu && fallbacks != menu, "{first} {fallbacks} {menu}");
        assert!(menu.len() < 15, "older loaders read 15 characters");
    }

    #[test]
    fn good_start() {
        assert!(!is_good(29_000, false, None) && is_good(30_000, false, None), "the window has been up for 30 s");
        assert!(!is_good(90_000, true, None) && !is_good(90_000, true, Some(9_000)), "camera hook: not yet");
        assert!(is_good(90_000, true, Some(10_000)), "the camera hook has also run for 10 s");
        assert!(!is_good(299_000, true, None) && is_good(300_000, true, None), "5 minutes in the menus are enough");
    }

    #[test]
    fn state_file() {
        let _alone = crate::tests::alone();
        let path = config::folder().join(crate::game::STATE_NAME);
        PATH.set(win::wide_path(&path));
        STATE.set(State { stamp: NEW, loader: "3.9-1FF".into(), phase: Phase::Starting, tries: 2 });
        write(Phase::Starting);
        let read_phase = || read(&path).map(|s| (s.phase, s.tries));
        assert_eq!(read(&path), Some(STATE.get().clone()), "round trip");
        assert_eq!(std::fs::read(&path).unwrap(), b"build=70000001 loader=3.9-1FF phase=starting tries=2\r\n");
        clean_exit();
        assert_eq!(read_phase(), Some((Phase::Quit, 2)), "quitting before the start is confirmed");
        write(Phase::Safe);
        clean_exit();
        assert_eq!(read_phase(), Some((Phase::Safe, 2)), "quitting in safe mode keeps safe mode");
        write(Phase::None);
        assert!(!win::file_exists(&path), "no state: the file is removed");
        for damaged in ["garbage", "", "build=zz loader=3.9 phase=ok tries=1", "build=1 loader=3.9 phase=none tries=1"]
        {
            std::fs::write(&path, damaged).unwrap();
            assert_eq!(read(&path), None, "a damaged state file counts as none: {damaged}");
        }
        std::fs::remove_file(&path).unwrap();
        PATH.set(Vec::new());
    }
}
