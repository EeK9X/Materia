//! The payload's thread and the window's live changes, on an engine with a handful of CVars.

use super::{alone, delete, write};
use crate::config::{Config, set_config};
use crate::cvars::{self, Manager, Text};
use crate::safety::{Part, spawn};
use crate::stack::Stack;
use crate::win::{Ptr, sleep, wide_at};
use std::ptr::null_mut;
use std::sync::atomic::{AtomicU32, AtomicUsize, Ordering::Relaxed};

#[repr(C)]
struct FakeCVar {
    vtable: AtomicUsize,
    value: AtomicU32,
    sets: AtomicU32,
    name: &'static str,
}

const fn cvar(name: &'static str) -> FakeCVar {
    FakeCVar { vtable: AtomicUsize::new(0), value: AtomicU32::new(0), sets: AtomicU32::new(0), name }
}

static CVARS: [FakeCVar; 8] = [
    cvar("r.VSync"),
    cvar("r.TemporalAASamples"),
    cvar("r.MotionBlur.Max"),
    cvar("r.ScreenPercentage"),
    cvar("r.DynamicRes.OperationMode"),
    cvar("r.DynamicRes.MinScreenPercentage"),
    cvar("r.DynamicRes.MaxScreenPercentage"),
    cvar("r.Text"),
];
static VTABLE: [AtomicUsize; 32] = [const { AtomicUsize::new(0) }; 32];

fn fake(name: &str) -> &'static FakeCVar {
    CVARS.iter().find(|c| c.name == name).unwrap()
}
fn value(name: &str) -> f32 {
    f32::from_bits(fake(name).value.load(Relaxed))
}
fn put(name: &str, value: f32) {
    fake(name).value.store(value.to_bits(), Relaxed);
}

unsafe extern "C-unwind" fn find(_: Ptr, name: *const u16, _: u8) -> Ptr {
    // SAFETY: the loader passes NUL-terminated names.
    let name = String::from_utf16_lossy(unsafe { wide_at(name) });
    let found = CVARS.iter().find(|c| c.name.eq_ignore_ascii_case(&name));
    found.map_or(null_mut(), |c| std::ptr::from_ref(c) as Ptr)
}
unsafe extern "C-unwind" fn set(this: Ptr, value: *const u16, flags: u32) {
    // SAFETY: `find` gave the loader this CVar, and values are NUL-terminated.
    let (cvar, value) = unsafe { (&*this.cast::<FakeCVar>(), String::from_utf16_lossy(wide_at(value))) };
    assert_eq!(flags, cvars::SET_BY_CONSOLE);
    cvar.value.store(value.parse::<f32>().unwrap_or(-1.0).to_bits(), Relaxed);
    cvar.sets.fetch_add(1, Relaxed);
}
unsafe extern "C-unwind" fn get_float(this: Ptr) -> f32 {
    // SAFETY: `find` gave the loader this CVar.
    f32::from_bits(unsafe { &*this.cast::<FakeCVar>() }.value.load(Relaxed))
}

/// The engine starts: its console manager and CVars become objects the loader accepts.
fn start_engine() {
    static MANAGER: AtomicUsize = AtomicUsize::new(0);
    static GLOBAL: AtomicUsize = AtomicUsize::new(0);
    VTABLE[0x90 / 8].store(find as unsafe extern "C-unwind" fn(_, _, _) -> _ as usize, Relaxed);
    VTABLE[0x60 / 8].store(set as unsafe extern "C-unwind" fn(_, _, _) as usize, Relaxed);
    VTABLE[0x70 / 8].store(get_float as unsafe extern "C-unwind" fn(_) -> _ as usize, Relaxed);
    let vtable = VTABLE.as_ptr() as usize;
    MANAGER.store(vtable, Relaxed);
    CVARS.iter().for_each(|c| c.vtable.store(vtable, Relaxed));
    GLOBAL.store(&raw const MANAGER as usize, Relaxed);
    crate::image::set_image(crate::image::Image::everything());
    cvars::set_manager(Some(&raw const GLOBAL as usize));
}

fn wait_until(what: &str, done: impl Fn() -> bool) {
    for _ in 0..200 {
        if done() {
            return;
        }
        sleep(25);
    }
    panic!("not within 5 seconds: {what}");
}

fn lines(of: &[(&str, &str)]) -> Vec<(String, String)> {
    of.iter().map(|(n, v)| (n.to_string(), v.to_string())).collect()
}

#[test]
fn applied_held_and_changed_live() {
    let _alone = alone();
    let (sp, mode) = ("r.ScreenPercentage", "r.DynamicRes.OperationMode");
    let (min, max) = ("r.DynamicRes.MinScreenPercentage", "r.DynamicRes.MaxScreenPercentage");
    set_config(Config { stack: Stack::Dx11, reassert_seconds: 0, ..Config::DEFAULT });
    assert!(!cvars::apply_live(&[], &lines(&[(sp, "50")])), "no engine yet: nothing is set");

    // Without CVars to set (every setting at "Game default") the render scale is still read for the window.
    CVARS.iter().for_each(|c| put(c.name, 67.0));
    write("ff7_cvars_dx11.txt", "; empty\r\n");
    spawn(Part::CVars, cvars::run);
    sleep(300);
    start_engine();
    wait_until("render scale", || cvars::render_percent() == 45); // 67% of 67%
    assert!(CVARS.iter().all(|c| c.sets.load(Relaxed) == 0), "nothing is set");

    // The window sets a fixed scale. A value the game changes is set back.
    put(sp, 100.0);
    put(mode, 1.0);
    let scale = |mode_value, percent| lines(&[(mode, mode_value), (min, percent), (max, percent), (sp, "100")]);
    let all = [mode, min, max, sp].map(String::from);
    assert!(cvars::apply_live(&all, &scale("2", "50")));
    assert_eq!((value(mode), value(min), value(max), value(sp)), (2.0, 50.0, 50.0, 100.0));
    wait_until("the new scale is shown", || cvars::render_percent() == 50);
    put(sp, 60.0);
    wait_until("the game's change is set back", || value(sp) == 100.0);

    // Dynamic resolution restarts at the new scale: off, and on again by the guard.
    let sets = fake(mode).sets.load(Relaxed);
    cvars::restart_dynamic_resolution();
    wait_until("dynamic resolution is on again", || value(mode) == 2.0 && fake(mode).sets.load(Relaxed) >= sets + 2);

    // "Game default" puts back what was there before the loader's first change.
    assert!(cvars::apply_live(&all, &[]));
    assert_eq!((value(mode), value(min), value(sp)), (1.0, 67.0, 100.0));
    assert!(
        cvars::apply_live(&[], &lines(&[("r.NoSuchCVar", "1"), ("r.Text", "abc")])),
        "unknown CVars are only logged"
    );
    assert_eq!(value("r.Text"), -1.0);

    // The first pass over a payload file.
    write("ff7_cvars_dx11.txt", "R.VSYNC 0\r\nonce: r.MotionBlur.Max 0.4\r\nr.NoSuchCVar 1\r\nr.Text hello\r\n");
    spawn(Part::CVars, cvars::run);
    wait_until("the payload is applied", || value("r.VSync") == 0.0 && value("r.MotionBlur.Max") == 0.4);
    let manager = Manager::get().unwrap();
    assert_eq!(manager.find(&Text::new("r.vsync")).and_then(|c| c.read()), Some(0.0));
    let log = || std::fs::read_to_string(super::file("test.log")).unwrap();
    wait_until("the log says so", || log().contains("cvars: done, 3/4 held at console priority"));
    for line in [
        "cvars: 4 entries (3 keep, 1 once) from stack ff7_cvars_dx11.txt (4)",
        "  [ok  ] R.VSYNC = 0  -> live 0  [match]",
        "  [ok  ] once r.MotionBlur.Max = 0.4  -> live 0.4  [match]",
        "  [miss] r.NoSuchCVar = 1  (no such CVar in this build)",
        "  [ok  ] r.Text = hello  (text value)",
        "cvars: initial apply 3 ok, 1 missing | readback 2 match, 0 MISMATCH, 0 unread, 1 text",
    ] {
        assert!(log().contains(line), "the log has: {line}");
    }
    cvars::set_manager(None); // the two threads of this test only wait from here on
    delete(&["ff7_cvars_dx11.txt"]);
}
