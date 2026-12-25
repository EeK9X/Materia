//! Field of view.
//!
//! UCameraComponent::GetCameraView fills FMinimalViewInfo for every camera the player camera manager uses. The hook
//! widens View.FOV after the original ran, so FF7RemakeFix's ultrawide correction inside it still applies: both are
//! tangent scales and commute. Cutscene cameras (UCineCameraComponent, whose GetCameraView calls this one) keep theirs.
//! Scaling is done on tan(FOV/2), so the game's own zooms keep their proportions: the standard gameplay camera (55)
//! becomes the chosen value, a 40 degree close-up becomes proportionally wider.
//!
//! The camera hooks run for every camera and frame: plain loads and stores only, no lock, no allocation.

use crate::config::{FOV_MAX, FOV_MIN, FovConfig, config, ini};
use crate::game;
use crate::hooks::{Original, original};
use crate::logln;
use crate::safety::{Part, shielded};
use crate::win::{G, Ptr, sleep};
use std::sync::atomic::{AtomicBool, AtomicI32, AtomicU32, AtomicUsize, Ordering::Relaxed};
use windows::Win32::System::SystemInformation::GetTickCount;
use windows::Win32::System::Threading::{GetCurrentProcessId, GetCurrentThreadId};
use windows::Win32::UI::Input::KeyboardAndMouse::GetAsyncKeyState;
use windows::Win32::UI::WindowsAndMessaging::{GetForegroundWindow, GetWindowThreadProcessId};

/// An f32 that threads share.
struct Shared(AtomicU32);

impl Shared {
    const fn new(value: f32) -> Self {
        Self(AtomicU32::new(value.to_bits()))
    }
    fn get(&self) -> f32 {
        f32::from_bits(self.0.load(Relaxed))
    }
    fn set(&self, value: f32) {
        self.0.store(value.to_bits(), Relaxed);
    }
}

/// The custom FOV is on (else the game's).
static LIVE: AtomicBool = AtomicBool::new(false);
static VALUE: Shared = Shared::new(90.0);
/// tan(value / 2) / tan(game / 2)
static SCALE: Shared = Shared::new(1.0);
/// The user's own value (Down / Up keys, the window's slider): what [FOV] Value holds.
static MANUAL: Shared = Shared::new(90.0);
/// The recommended FOV is shown instead of the manual one.
static RECOMMENDED: AtomicBool = AtomicBool::new(false);
/// The hooks are in place.
static HOOKED: AtomicBool = AtomicBool::new(false);
/// The thread inside a cutscene camera's GetCameraView.
static CUTSCENE_THREAD: AtomicU32 = AtomicU32::new(0);
/// When the camera hook first came back from the game (patch guard); 0: not yet.
static FIRST_CAMERA: AtomicU32 = AtomicU32::new(0);

pub static CAMERA: Original = Original::new();
pub static CUTSCENE: Original = Original::new();

pub type GetCameraView = unsafe extern "C-unwind" fn(Ptr, f32, Ptr);

pub fn is_live() -> bool {
    LIVE.load(Relaxed)
}
pub fn set_live(on: bool) {
    LIVE.store(on, Relaxed);
}
/// The FOV that is set, also while it isn't live.
pub fn value() -> f32 {
    VALUE.get()
}
pub fn is_hooked() -> bool {
    HOOKED.load(Relaxed)
}
pub fn set_hooked(on: bool) {
    HOOKED.store(on, Relaxed);
}
pub fn first_camera_tick() -> u32 {
    FIRST_CAMERA.load(Relaxed)
}

/// Shows a FOV; the user's own value stays.
fn show(value: f32) {
    let value = value.clamp(FOV_MIN, FOV_MAX);
    VALUE.set(value);
    SCALE.set(scale_for(value, config().fov.game));
}

/// Sets the user's own value, as the Down / Up keys and the window's slider do. The recommended key goes back to it.
pub fn set_manual(value: f32) {
    show(value);
    MANUAL.set(VALUE.get());
    RECOMMENDED.store(false, Relaxed);
}

/// Settings at the start: the saved value, shown when [FOV] Enabled is on.
pub fn start(fov: &FovConfig) {
    set_manual(fov.value);
    set_live(fov.enabled);
}

fn scale_for(value: f32, game: f32) -> f32 {
    let half = |degrees: f32| (f64::from(degrees).to_radians() / 2.0).tan();
    (half(value) / half(game)) as f32
}

fn scaled(fov: f32, scale: f32) -> f32 {
    if !(fov > 1.0 && fov < 170.0) {
        return fov;
    }
    let half = (f64::from(fov).to_radians() / 2.0).tan() * f64::from(scale);
    (half.atan().to_degrees() * 2.0).clamp(5.0, 170.0) as f32
}

/// The first distinct FOVs seen, logged once each, so the game's own values can be checked on a real PC.
struct Seen {
    count: AtomicUsize,
    values: [AtomicI32; 16],
}

impl Seen {
    const fn new() -> Self {
        Self { count: AtomicUsize::new(0), values: [const { AtomicI32::new(0) }; 16] }
    }
    fn is_new(&self, fov: f32) -> bool {
        let tenths = (fov * 10.0).round() as i32;
        let count = self.count.load(Relaxed);
        let (seen, free) = self.values.split_at(count.min(self.values.len()));
        let Some(slot) = free.first() else { return false };
        if seen.iter().any(|v| v.load(Relaxed) == tenths) {
            return false;
        }
        slot.store(tenths, Relaxed);
        self.count.store(count + 1, Relaxed);
        true
    }
}

static SEEN_GAMEPLAY: Seen = Seen::new();
static SEEN_CUTSCENE: Seen = Seen::new();

/// # Safety
/// Called by the game in place of UCameraComponent::GetCameraView.
pub unsafe extern "C-unwind" fn camera_hook(camera: Ptr, delta: f32, view: Ptr) {
    // SAFETY: the original has this type and gets the game's own arguments.
    unsafe { original::<GetCameraView>(&CAMERA)(camera, delta, view) };
    shielded(Part::Fov, || {
        if FIRST_CAMERA.load(Relaxed) == 0 {
            // SAFETY: no arguments.
            FIRST_CAMERA.store(unsafe { GetTickCount() } | 1, Relaxed);
        }
        if view.is_null() {
            return;
        }
        // SAFETY: the original just filled in this FMinimalViewInfo; FOV is a float in it.
        let fov = unsafe { &mut *view.byte_add(game::VIEW_FOV).cast::<f32>() };
        // SAFETY: no arguments.
        if CUTSCENE_THREAD.load(Relaxed) == unsafe { GetCurrentThreadId() } {
            if SEEN_CUTSCENE.is_new(*fov) {
                logln!("fov: cutscene camera {:.1} (kept)", *fov);
            }
        } else if is_live() {
            let game = *fov;
            *fov = scaled(game, SCALE.get());
            if SEEN_GAMEPLAY.is_new(game) {
                logln!("fov: gameplay camera {game:.1} -> {:.1}", *fov);
            }
        }
    });
}

/// # Safety
/// Called by the game in place of UCineCameraComponent::GetCameraView.
pub unsafe extern "C-unwind" fn cutscene_hook(camera: Ptr, delta: f32, view: Ptr) {
    // SAFETY: no arguments.
    let before = CUTSCENE_THREAD.swap(unsafe { GetCurrentThreadId() }, Relaxed);
    // SAFETY: the original has this type and gets the game's own arguments.
    unsafe { original::<GetCameraView>(&CUTSCENE)(camera, delta, view) };
    CUTSCENE_THREAD.store(before, Relaxed);
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Key {
    Down,
    Up,
    /// Back to the game's FOV (saved), so Down / Up step on from there.
    Reset,
    /// Switches between the recommended FOV and the user's own (not saved).
    Recommended,
}

/// One key press; true when the user's own value changed and has to be saved.
pub fn press(key: Key) -> bool {
    let fov = &config().fov;
    match key {
        Key::Reset => set_manual(fov.game),
        Key::Up => set_manual(value() + fov.step), // from what is on screen
        Key::Down => set_manual(value() - fov.step),
        Key::Recommended => {
            let on = !(is_live() && RECOMMENDED.load(Relaxed));
            show(if on { fov.recommended } else { MANUAL.get() });
            RECOMMENDED.store(on, Relaxed);
        }
    }
    set_live(true);
    match key {
        Key::Reset => logln!("fov: reset to the game's {:.1} (key)", value()),
        Key::Up | Key::Down => logln!("fov: {:.1} (key)", value()),
        Key::Recommended => {
            let which = if RECOMMENDED.load(Relaxed) { "recommended" } else { "manual" };
            logln!("fov: {:.1} ({which}, key)", value());
        }
    }
    key != Key::Recommended
}

/// Saves the user's own value.
pub fn save() {
    ini().set("FOV", "Value", &G(MANUAL.get().into()).to_string());
}

/// When a held key fires: at once, then after 400 ms every 100 ms for keys that repeat.
#[derive(Default)]
struct Hold {
    down: bool,
    since: u32,
    last: u32,
}

impl Hold {
    fn fires(&mut self, down: bool, repeats: bool, now: u32) -> bool {
        let first = down && !self.down;
        let again =
            down && self.down && repeats && now.wrapping_sub(self.since) > 400 && now.wrapping_sub(self.last) > 100;
        if first {
            self.since = now;
        }
        if first || again {
            self.last = now;
        }
        self.down = down;
        first || again
    }
}

/// Hotkeys, read only while the game's window has focus. The value is saved 1.5 s after the last change.
pub fn watch_keys() {
    let fov = &config().fov;
    let mut keys = [
        (Key::Down, fov.key_down),
        (Key::Up, fov.key_up),
        (Key::Reset, fov.key_toggle),
        (Key::Recommended, fov.key_recommended),
    ]
    .map(|(key, code)| (key, code, Hold::default()));
    let mut unsaved: Option<u32> = None;
    loop {
        sleep(25);
        // SAFETY: plain queries.
        let (now, focused) = unsafe {
            let mut process = 0;
            GetWindowThreadProcessId(GetForegroundWindow(), Some(&mut process));
            (GetTickCount(), process == GetCurrentProcessId())
        };
        if unsaved.is_some_and(|since| now.wrapping_sub(since) > 1500) {
            save();
            unsaved = None;
        }
        for (key, code, hold) in &mut keys {
            // SAFETY: a plain query.
            let down = focused && *code != 0 && unsafe { GetAsyncKeyState((*code).into()) } < 0;
            if hold.fires(down, matches!(key, Key::Down | Key::Up), now) && press(*key) {
                unsaved = Some(now);
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn math() {
        let scale = scale_for(90.0, 55.0);
        assert!((scaled(55.0, scale) - 90.0).abs() < 0.01);
        assert!((scaled(40.0, scale) - 69.92).abs() < 0.01, "a zoomed camera stays narrower");
        assert!((scaled(70.0, scale_for(55.0, 55.0)) - 70.0).abs() < 0.01, "the game's own value changes nothing");
        for odd in [0.0, 1.0, 170.0, 175.0, -5.0, f32::INFINITY] {
            assert_eq!(scaled(odd, scale), odd, "not a camera's FOV: untouched");
        }
        assert!(scaled(f32::NAN, scale).is_nan());
        assert_eq!(scaled(169.0, 50.0), 170.0);
        assert_eq!(scaled(2.0, 0.1), 5.0);
    }

    #[test]
    fn each_value_is_logged_once() {
        let seen = Seen::new();
        assert!(seen.is_new(55.0) && !seen.is_new(55.01) && seen.is_new(55.1));
        let more = (0..40).filter(|i| seen.is_new(60.0 + *i as f32)).count();
        assert_eq!(more, 14, "sixteen at most");
    }

    #[test]
    fn held_keys_repeat() {
        let fired = |repeats| {
            let mut hold = Hold::default();
            let ticks = (0..40).map(|i| 1000 + i * 25);
            ticks.filter(|&now| hold.fires(now < 1800, repeats, now)).collect::<Vec<u32>>()
        };
        assert_eq!(fired(false), [1000]);
        assert_eq!(fired(true), [1000, 1425, 1550, 1675]);
    }
}
