use super::stand_in::*;
use super::{Scenario, alone};
use crate::config::{Config, config, set_config};
use crate::cvars::{SET_BY_CODE, SET_BY_CONSOLE};
use crate::engine::{self, LISTED, Layout};
use crate::fov::{self, Key};
use crate::hooks::Original;
use crate::win::{Ptr, wide};
use crate::{game, safety};
use std::ptr::null_mut;
use std::sync::atomic::{AtomicPtr, AtomicU32, AtomicUsize, Ordering::Relaxed};

/// Calls the hook of the CVar's Set as the game would; true when the original was called.
pub fn set_through_hook(cvar: Ptr, value: &str, flags: u32) -> bool {
    static CALLED: AtomicPtr<std::ffi::c_void> = AtomicPtr::new(null_mut());
    unsafe extern "C-unwind" fn original(cvar: Ptr, _: *const u16, _: u32) {
        CALLED.store(cvar, Relaxed);
    }
    CALLED.store(null_mut(), Relaxed);
    let _original = replace(&engine::CVAR_SET, original as engine::CVarSet as Ptr);
    let value = wide(value);
    // SAFETY: the stand-in has the type of the original, and the value ends with a NUL.
    unsafe { engine::cvar_set_hook(cvar, value.as_ptr(), flags) };
    CALLED.load(Relaxed) == cvar
}

/// Another function in place of a hook's original, until the result is dropped.
fn replace(slot: &'static Original, with: Ptr) -> impl Drop {
    struct Restore(&'static Original, Ptr);
    impl Drop for Restore {
        fn drop(&mut self) {
            self.0.set(self.1);
        }
    }
    let before = Restore(slot, slot.get());
    slot.set(with);
    before
}

#[test]
fn resolution_from_an_ini_stays() {
    let _alone = alone();
    engine::reset();
    let mut cvar = [0u64; 0x20];
    let object = cvar.as_mut_ptr().cast::<std::ffi::c_void>();
    let pointer = Box::leak(Box::new(object as usize));
    // the game's pointer to r.SetRes, in an image that is all there is
    crate::image::set_image(crate::image::Image::everything());
    engine::SETRES.store(std::ptr::from_ref(pointer) as usize, Relaxed);
    engine::set_layout(Layout { flags: Some(0x18), value: Some(0x68) });
    let mut set = |by: u32, now: &str, flags: u32| {
        let now = wide(now);
        cvar[0x18 / 8] = by.into();
        cvar[0x68 / 8] = now.as_ptr() as u64;
        set_through_hook(object, "1920x1080wf", flags)
    };
    assert!(set(0x0000_0000, "1280x720w", SET_BY_CODE), "constructor value: the game may set");
    assert!(set(0x0800_0000, "2560x1440wf", SET_BY_CODE), "previous game value: the menu keeps working");
    assert!(!set(0x0500_0000, "3440x1440f", SET_BY_CODE), "Engine.ini value: the game's write is dropped");
    assert!(!set(0x0600_0000, "3440x1440f", SET_BY_CODE), "ConsoleVariables.ini value: dropped");
    assert!(set(0x0500_0000, "3440x1440f", SET_BY_CONSOLE), "a console write always passes");
    assert!(set(0x0100_0000, "1920x1080wf", SET_BY_CODE), "scalability value: the game may set");
    engine::set_layout(Layout { flags: None, value: Some(0x68) });
    assert!(!set(0, "3440x1440f", SET_BY_CODE), "fallback rule: a custom current value blocks");
    assert!(set(0, "1280x720w", SET_BY_CODE), "fallback rule: a default current value passes");
    engine::set_layout(Layout { flags: None, value: None });
    assert!(set(0, "3440x1440f", SET_BY_CODE), "nothing known about the CVar: the game may set");
    engine::reset();
}

#[test]
fn developer_console() {
    let _alone = alone();
    static BUILT: AtomicUsize = AtomicUsize::new(0);
    static CONSOLE: AtomicPtr<std::ffi::c_void> = AtomicPtr::new(null_mut());
    unsafe extern "C-unwind" fn construct(
        _: Ptr,
        _: Ptr,
        _: u64,
        _: u32,
        _: u32,
        _: Ptr,
        _: u64,
        _: Ptr,
        _: u64,
    ) -> Ptr {
        BUILT.fetch_add(1, Relaxed);
        CONSOLE.load(Relaxed)
    }
    static INITS: AtomicU32 = AtomicU32::new(0);
    unsafe extern "C-unwind" fn init(_: Ptr, _: Ptr) {
        INITS.fetch_add(1, Relaxed);
    }
    let mut g = Scenario::run("as shipped", true, |_| {}).game;
    let (engine_object, viewport, class, console) = (DATA + 0x400, DATA + 0x500, DATA + 0x600, DATA + 0x300);
    let slot = viewport + game::VIEWPORT_CONSOLE;
    let object = g.address(R_VTABLE);
    g.put64(class, object);
    g.put64(console, object);
    g.put64(engine_object + game::ENGINE_CONSOLE_CLASS, g.address(class));
    g.put64(G_ENGINE, g.address(engine_object));
    CONSOLE.store(g.object(console), Relaxed);
    let _init = replace(&engine::VIEWPORT_INIT, init as engine::ViewportInit as Ptr);
    let _construct = replace(&engine::CONSTRUCT_OBJECT, construct as engine::ConstructObject as Ptr);
    let run = |g: &StandIn| {
        // SAFETY: the originals are the stand-ins above; the viewport is in the stand-in image.
        unsafe { engine::viewport_init_hook(g.object(viewport), null_mut()) };
        let stored = g.get64(slot);
        (BUILT.load(Relaxed), if stored == 0 { 0 } else { stored - g.address(0) })
    };
    assert_eq!(run(&g), (1, console), "built and stored in the empty slot");
    assert_eq!(run(&g), (1, console), "the same viewport again: its console stays");
    g.put64(slot, g.address(engine_object));
    assert_eq!(run(&g), (2, console), "listed build: it replaces somebody else's console");
    g.put64(slot, g.address(engine_object));
    LISTED.store(false, Relaxed);
    assert_eq!(run(&g), (2, engine_object), "unlisted build: a slot that is not empty is left alone");
    LISTED.store(true, Relaxed);
    g.put64(slot, 0);
    g.put64(class, g.address(DATA));
    assert_eq!(run(&g), (2, 0), "the class is no object (the layout moved): nothing built, nothing written");
    g.put64(class, object);
    g.put64(console, 0);
    assert_eq!(run(&g), (3, 0), "a result that is no object is not stored");
    assert_eq!(INITS.load(Relaxed), 6, "the game's own init always runs");
}

#[test]
fn hooks_run_in_place() {
    let _alone = alone();
    let mut g = Scenario::run("as shipped", true, |_| {}).game;
    // The hooked functions are called where the game calls them. Their own code is replaced by `mov eax, 7; ret`.
    let own_code = g.decoy() + 0x20;
    g.put(own_code, &[0xB8, 7, 0, 0, 0, 0xC3]);
    let own_code = g.object(own_code);
    let _originals = [&engine::INPUT_A, &engine::INPUT_B, &engine::CONSOLE_STATE, &engine::PAK_EXISTS]
        .map(|slot| replace(slot, own_code));
    type Any = unsafe extern "C" fn(usize, usize, usize) -> usize;
    let call = |slot: crate::sigs::Slot, a: usize, b: usize, c: usize| {
        // SAFETY: MinHook's jump at that address leads to the hook, and the hook to `own_code`.
        unsafe { std::mem::transmute::<usize, Any>(g.address(g.at(slot)))(a, b, c) as u32 }
    };
    use crate::sigs::Slot;
    assert_eq!((call(Slot::InputA, 1, 2, 3), call(Slot::InputB, 1, 2, 3)), (7, 7), "input reaches the game");
    call(Slot::ConsoleState, 0, 1, 0);
    assert_eq!((call(Slot::InputA, 1, 2, 3), call(Slot::InputB, 1, 2, 3)), (0, 0), "not while the console is open");
    call(Slot::ConsoleState, 0, 0, 0);
    assert_eq!(call(Slot::InputA, 1, 2, 3), 7, "closed again");

    // loose files
    super::write("loose.ini", "x");
    let here = std::env::current_dir().unwrap();
    std::fs::create_dir_all(super::file(r"a\b\c")).unwrap();
    std::env::set_current_dir(super::file(r"a\b\c")).unwrap();
    let exists = |path: &str| {
        let (path, mut pak) = (wide(path), 5usize);
        let found = call(Slot::PakExists, 1, path.as_ptr() as usize, &raw mut pak as usize);
        (found, pak)
    };
    assert_eq!(exists("../../../loose.ini"), (0, 0), "a loose file: not in the pak");
    assert_eq!(exists("../../../missing.ini"), (7, 0), "no such file: the pak is asked");
    assert_eq!(exists("loose.ini"), (7, 0), "another kind of path: the pak is asked");
    assert_eq!(call(Slot::PakExists, 1, 0, 0), 7, "no path");
    assert_eq!(call(Slot::LooseFile, 1, 2, 3), 1, "loose files are allowed");
    std::env::set_current_dir(here).unwrap();
    super::delete(&["loose.ini"]);
}

#[repr(C)]
struct View {
    before: [u8; game::VIEW_FOV],
    fov: f32,
    after: [u8; 0x40],
}

unsafe extern "C-unwind" fn game_camera(_: Ptr, _: f32, view: Ptr) {
    // SAFETY: the tests pass a `View`.
    unsafe { (*view.cast::<View>()).fov = 55.0 };
}
unsafe extern "C-unwind" fn game_cutscene_camera(camera: Ptr, delta: f32, view: Ptr) {
    // SAFETY: as the game does: Super::GetCameraView, which is hooked.
    unsafe { fov::camera_hook(camera, delta, view) };
}

#[test]
fn field_of_view_hooks() {
    let _alone = alone();
    let _camera = replace(&fov::CAMERA, game_camera as fov::GetCameraView as Ptr);
    let _cutscene = replace(&fov::CUTSCENE, game_cutscene_camera as fov::GetCameraView as Ptr);
    let run = |hook: fov::GetCameraView| {
        let mut view = View { before: [0xAA; _], fov: 0.0, after: [0xAA; _] };
        // SAFETY: the originals are the stand-ins above, and they get a `View`.
        unsafe { hook(null_mut(), 0.0, (&raw mut view).cast()) };
        assert!(view.before == [0xAA; _] && view.after == [0xAA; _], "nothing else in the view changes");
        view.fov
    };
    fov::set_manual(90.0);
    fov::set_live(true);
    assert!((run(fov::camera_hook) - 90.0).abs() < 0.01, "gameplay camera widened");
    assert!(fov::first_camera_tick() != 0, "the patch guard sees the first camera");
    assert_eq!(run(fov::cutscene_hook), 55.0, "cutscene camera kept");
    assert!((run(fov::camera_hook) - 90.0).abs() < 0.01, "and gameplay after it is widened again");
    fov::set_live(false);
    assert_eq!(run(fov::camera_hook), 55.0, "off: the game's FOV");
    fov::set_manual(500.0);
    assert_eq!(fov::value(), 130.0, "clamped");
    // SAFETY: the stand-in for the cutscene camera only passes the null on; `game_camera` would write to it, so the
    // originals are ones that do nothing.
    unsafe {
        unsafe extern "C-unwind" fn nothing(_: Ptr, _: f32, _: Ptr) {}
        let _camera = replace(&fov::CAMERA, nothing as fov::GetCameraView as Ptr);
        fov::camera_hook(null_mut(), 0.0, null_mut());
    }
}

#[test]
fn field_of_view_keys() {
    let _alone = alone();
    let set = |step| {
        let mut c = Config::DEFAULT;
        c.fov.step = step;
        set_config(c);
    };
    set(2.5);
    fov::set_manual(100.0);
    fov::set_live(true);
    assert!(!fov::press(Key::Recommended), "not saved");
    assert_eq!(fov::value(), 90.0);
    fov::press(Key::Recommended);
    assert_eq!(fov::value(), 100.0, "twice: back to the user's own");
    assert!(fov::press(Key::Reset) && fov::is_live());
    assert_eq!(fov::value(), 55.0, "reset: the game's FOV, saved");
    fov::press(Key::Up);
    assert_eq!(fov::value(), 57.5, "up steps on from there");
    fov::press(Key::Recommended);
    fov::press(Key::Recommended);
    assert_eq!(fov::value(), 57.5, "recommended twice: back to 57.5");
    fov::press(Key::Recommended);
    assert!(fov::press(Key::Up));
    assert_eq!(fov::value(), 92.5, "up from the recommended one");
    fov::press(Key::Recommended);
    fov::press(Key::Recommended);
    assert_eq!(fov::value(), 92.5, "is the new manual value");
    fov::set_live(false);
    fov::press(Key::Recommended);
    assert!(fov::is_live() && fov::value() == 90.0, "recommended from the game's FOV");
    fov::set_manual(100.0); // the window's slider
    fov::press(Key::Recommended);
    fov::press(Key::Recommended);
    assert_eq!(fov::value(), 100.0, "recommended twice after the slider: back to the slider's value");
    assert!(fov::press(Key::Down));
    assert_eq!(fov::value(), 97.5);
    super::write(game::INI_NAME, "[FOV]\r\nStep=2.5\r\n");
    fov::save();
    let saved = std::fs::read_to_string(super::file(game::INI_NAME)).unwrap();
    assert_eq!(saved.replace("\r\n", "\n").trim_end(), "[FOV]\nStep=2.5\nValue=97.5", "saved, other lines kept");
    super::delete(&[game::INI_NAME]);
    fov::set_live(false);
    assert_eq!(config().fov.game, 55.0);
}

#[test]
fn a_panic_switches_its_part_off() {
    use safety::{Part, is_off, shielded, switch_on};
    let _alone = alone();
    assert_eq!(shielded(Part::Window, || 5), Some(5));
    assert_eq!(shielded(Part::Window, || -> i32 { panic!("on purpose") }), None);
    assert!(is_off(Part::Window) && !is_off(Part::Fov));
    assert_eq!(shielded(Part::Window, || 5), None, "it stays off");
    switch_on(Part::Window);
}
