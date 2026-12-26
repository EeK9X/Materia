//! Window tests: starts the real Materia-Rust.exe from a fresh folder and uses it like a person would, on a made-up game
//! folder with made-up mods. Nothing outside the work folder is read or changed, apart from the registry of the Wine
//! folder it runs in.
//!
//!   uitest <folder with Materia-Rust.exe, materia_loader.dll and ff7remake_.exe> <work folder> all|sizes|shots [pictures]
//!
//! The window is drawn by the app itself, so it answers two test messages (appkit `window::query`).
#![allow(dead_code)]

use std::fs;
use std::path::{Path, PathBuf};
use std::process::{Child, Command};
use std::thread::sleep;
use std::time::{Duration, Instant};

use appkit::window::{WM_TEST_PRESS, WM_TEST_QUERY, query};
use windows::Win32::Foundation::{HGLOBAL, HWND, LPARAM, RECT, WPARAM};
use windows::Win32::System::DataExchange::{CloseClipboard, GetClipboardData, OpenClipboard};
use windows::Win32::System::Memory::{GlobalLock, GlobalUnlock};
use windows::Win32::UI::Input::KeyboardAndMouse::{VK_DOWN, VK_END, VK_ESCAPE, VK_HOME, VK_RETURN};
use windows::Win32::UI::WindowsAndMessaging::*;
use windows::core::{HSTRING, PCWSTR};

/// Control numbers, as in src/ui.
const TABS: usize = 10;
const APPLY: usize = 40;
const PLAY: usize = 41;
const NAME_SAVE: usize = 52;
const MODE: usize = 100;
const SAVE_AS: usize = 111;
const RESET_ALL: usize = 112;
const RENAME: usize = 113;
const DELETE: usize = 114;
const PRESET: usize = 1000;
const REFRESH: usize = 121;
const DLSS_FOLDER: usize = 122;
const MODS_FOLDER: usize = 123;
const DOWNLOAD: usize = 124;
const INSTALL: usize = 125;
const SWITCH: usize = 126;
const QUICK: usize = 128;
const CACHE: usize = 131;
const REPORT: usize = 133;
const TEST: usize = 135;
const INDICATOR: usize = 136;
const LOG: usize = 142;
const THEME: usize = 150;
const TEXT_SIZE: usize = 155;
const BACKUP: usize = 165;
const RESTORE: usize = 166;
const COPY: usize = 167;
const VANILLA: usize = 168;
const UNINSTALL: usize = 169;
const UPDATE: usize = 180;
const LINK: usize = 190;
const SUB: usize = 200;
const PAGE_RESET: usize = 206;
const OPT: usize = 2000;

const TAB_NAMES: [&str; 6] = ["Setup", "Mods", "Settings", "Tools", "Options", "About"];
const SETUP: usize = 0;
const MODS: usize = 1;
const SETTINGS: usize = 2;
const TOOLS: usize = 3;
const OPTIONS: usize = 4;
const ABOUT: usize = 5;
const VERSION: &str = env!("CARGO_PKG_VERSION");
const EXE: &str = "Materia-Rust.exe";
const CLASS: &str = "Materia-Rust.Main";
const CANCEL: i32 = 2;
const OK: i32 = 1;

fn wait(ms: u64) {
    sleep(Duration::from_millis(ms));
}
fn until(ms: u64, mut ok: impl FnMut() -> bool) -> bool {
    let end = Instant::now() + Duration::from_millis(ms);
    loop {
        if ok() {
            return true;
        }
        if Instant::now() > end {
            return false;
        }
        wait(30);
    }
}
fn send(w: HWND, msg: u32, wp: usize, lp: isize) -> isize {
    // SAFETY: a message with plain numbers.
    unsafe { SendMessageW(w, msg, Some(WPARAM(wp)), Some(LPARAM(lp))).0 }
}
fn post(w: HWND, msg: u32, wp: usize, lp: isize) {
    // SAFETY: a message with plain numbers.
    _ = unsafe { PostMessageW(Some(w), msg, WPARAM(wp), LPARAM(lp)) };
}
fn find(class: &str) -> Option<HWND> {
    // SAFETY: only looks for a window.
    unsafe { FindWindowW(&HSTRING::from(class), PCWSTR::null()).ok().filter(|w| IsWindowVisible(*w).as_bool()) }
}
fn is_window(w: HWND) -> bool {
    // SAFETY: only asks.
    unsafe { IsWindow(Some(w)).as_bool() }
}
fn read(p: impl AsRef<Path>) -> String {
    let b = fs::read(p).unwrap_or_default();
    match b.strip_prefix(&[0xFF, 0xFE]) {
        Some(w) => {
            String::from_utf16_lossy(&w.as_chunks().0.iter().map(|c| u16::from_le_bytes(*c)).collect::<Vec<_>>())
        }
        None => String::from_utf8_lossy(&b).into_owned(),
    }
}
fn write(p: impl AsRef<Path>, text: impl AsRef<[u8]>) {
    fs::create_dir_all(p.as_ref().parent().unwrap()).unwrap();
    fs::write(p, text).unwrap();
}

struct Test {
    /// Where the files under test are.
    from: PathBuf,
    work: PathBuf,
    shots: Option<PathBuf>,
    /// The app that is running: its folder, the game's and the documents.
    dir: PathBuf,
    game: PathBuf,
    docs: PathBuf,
    env: Vec<(&'static str, String)>,
    app: Option<Child>,
    fails: u32,
}

impl Test {
    fn check(&mut self, ok: bool, what: &str) -> bool {
        println!("{} {what}", if ok { "PASS" } else { "FAIL" });
        self.fails += u32::from(!ok);
        ok
    }

    // ---- the app ----

    /// A new folder with only the app's files, and a game folder.
    fn fresh(&mut self, name: &str) {
        self.stop();
        let at = self.work.join(name);
        _ = fs::remove_dir_all(&at);
        self.dir = at.join("Materia Rust");
        self.game = at.join("game/End/Binaries/Win64");
        self.docs = at.join("docs");
        for d in [&self.dir, &self.game, &self.docs] {
            fs::create_dir_all(d).unwrap();
        }
        fs::create_dir_all(at.join("game/End/Content/Paks/~mods")).unwrap();
        for f in [EXE, "materia_loader.dll"] {
            fs::copy(self.from.join(f), self.dir.join(f)).unwrap();
        }
        write(self.dir.join("README.txt"), "Materia (Rust preview)\r\n");
        fs::copy(self.from.join("ff7remake_.exe"), self.game.join("ff7remake_.exe")).unwrap();
        let local = at.join("local");
        fs::create_dir_all(&local).unwrap();
        self.env = vec![
            ("APPKIT_TEST_NO_AUTO_CHECK", "1".into()),
            ("MATERIA_TEST_NVDRIVER", "61664".into()),
            ("MATERIA_TEST_LINKS", at.join("links.txt").display().to_string()),
            ("APPKIT_TEST_LINKS", at.join("links.txt").display().to_string()),
            ("MATERIA_TEST_LOCALAPPDATA", local.display().to_string()),
        ];
    }
    /// Settings, so the first questions don't come.
    fn settled(&mut self, more: &str) {
        write(
            self.data("about this folder.txt"),
            "Settings and data of Materia-Rust. Uninstall in the app removes them.\r\n",
        );
        write(self.data("Materia.ini"), format!("[Materia]\r\n{more}"));
    }
    fn at(&self, name: &str) -> PathBuf {
        self.dir.parent().unwrap().join(name)
    }
    fn command(&self, args: &[&str]) -> Command {
        let mut c = Command::new(self.dir.join(EXE));
        c.arg("--dir").arg(&self.game).arg("--docs").arg(&self.docs).args(args).current_dir(&self.dir);
        c.envs(self.env.iter().map(|(k, v)| (k, v)));
        c
    }
    fn run(&mut self, args: &[&str]) {
        self.app = Some(self.command(args).spawn().unwrap());
    }
    /// Without a window, to the end.
    fn cli(&self, args: &[&str]) -> bool {
        self.command(args).status().unwrap().success()
    }
    fn window(&mut self) -> HWND {
        let mut w = None;
        until(20_000, || {
            w = find(CLASS);
            w.is_some()
        });
        let w = w.expect("the window opens");
        self.idle(w, 20_000);
        w
    }
    fn open(&mut self, name: &str, settings: &str) -> HWND {
        self.fresh(name);
        self.settled(settings);
        self.run(&[]);
        self.window()
    }
    /// Closes the window; changes that weren't applied are dropped.
    fn stop(&mut self) {
        if let Some(w) = find(CLASS) {
            self.idle(w, 10_000);
            let unsaved = self.own(w, 2) == 1;
            post(w, WM_CLOSE, 0, 0);
            if unsaved {
                self.answer("Save your changes before closing?", 100, "X asks about changes that aren't applied");
            }
            until(8000, || !is_window(w));
        }
        if let Some(mut a) = self.app.take()
            && !until(8000, || matches!(a.try_wait(), Ok(Some(_))))
        {
            self.check(false, "the app ends when its window is closed");
            _ = a.kill();
            _ = a.wait();
        }
        wait(100);
    }
    fn data(&self, name: &str) -> PathBuf {
        self.dir.join("Data").join(name)
    }
    fn settings(&self) -> String {
        read(self.data("Materia.ini"))
    }
    fn loader_ini(&self) -> String {
        read(self.game.join("ff7r_loader.ini"))
    }
    fn links(&self) -> String {
        read(self.at("links.txt"))
    }

    // ---- its window ----

    fn press(&mut self, w: HWND, id: usize, what: &str) {
        if send(w, WM_TEST_PRESS, id, 0) != 1 {
            self.check(false, &format!("press {what}"));
        }
        wait(60);
        self.idle(w, 20_000);
    }
    /// For a control that opens a dialog: the press ends when the dialog does.
    fn press_later(&mut self, w: HWND, id: usize) {
        post(w, WM_TEST_PRESS, id, 0);
        wait(120);
    }
    fn go(&mut self, w: HWND, tab: usize) {
        self.press(w, TABS + tab, TAB_NAMES[tab]);
    }
    fn q(&self, w: HWND, what: usize) -> isize {
        send(w, WM_TEST_QUERY, what, 0)
    }
    fn own(&self, w: HWND, what: usize) -> isize {
        self.q(w, query::OWN + what)
    }
    fn tab(&self, w: HWND) -> isize {
        self.own(w, 0) % 10
    }
    fn drawn(&self, w: HWND, id: usize) -> bool {
        self.q(w, query::DRAWN + id) == 1
    }
    fn idle(&self, w: HWND, ms: u64) -> bool {
        until(ms, || !is_window(w) || find("TDialog").is_some() || self.own(w, 0) < 10)
    }
    fn fits(&mut self, w: HWND, what: &str) {
        let (cut, out, twice) = (self.q(w, query::CLIPPED), self.q(w, query::OUTSIDE), self.q(w, query::DUPLICATE_IDS));
        let ok = (cut, out, twice) == (0, 0, 0);
        self.check(ok, &format!("{what}: all text and controls fit ({cut} cut, {out} outside, {twice} double)"));
    }
    fn shot(&self, name: &str) {
        let Some(dir) = &self.shots else { return };
        // The run script takes the picture and deletes the request.
        let ask = dir.join(format!("{}.ask", name.replace([' ', ':', ',', '\'', '?', '\\', '/', '.'], "-")));
        wait(80);
        fs::write(&ask, "").unwrap();
        until(5000, || !ask.exists());
    }

    // ---- dialogs ----

    /// Waits for a dialog and returns its text.
    fn dialog(&mut self) -> Option<(HWND, String)> {
        let mut d = None;
        until(20_000, || {
            d = find("TDialog");
            d.is_some()
        });
        let d = d?;
        wait(150);
        send(d, WM_COPY, 0, 0);
        Some((d, clipboard()))
    }
    /// Checks a dialog's text and presses one of its buttons.
    fn answer(&mut self, want: &str, id: i32, what: &str) {
        match self.dialog() {
            None => {
                self.check(false, &format!("{what} (no dialog)"));
            }
            Some((d, text)) => {
                let ok = text.contains(want);
                self.check(ok, &if ok { what.to_string() } else { format!("{what}: {text:?}") });
                self.shot(&format!("dialog {what}"));
                post(d, WM_COMMAND, id as usize, 0);
                until(5000, || !is_window(d));
                wait(150);
            }
        }
    }
    /// Closes the dialogs that come up, for a step whose messages aren't the point.
    fn dismiss(&mut self, w: HWND) {
        while until(700, || find("TDialog").is_some()) {
            if let Some(d) = find("TDialog") {
                post(d, WM_COMMAND, CANCEL as usize, 0);
                until(3000, || !is_window(d));
            }
        }
        self.idle(w, 20_000);
    }
}

fn clipboard() -> String {
    // SAFETY: the text is copied while the clipboard is open and the block is locked; it ends with a 0.
    unsafe {
        if OpenClipboard(None).is_err() {
            return String::new();
        }
        let text = GetClipboardData(13).ok().map(|h| {
            let block = HGLOBAL(h.0);
            let t = PCWSTR(GlobalLock(block) as *const u16).to_string().unwrap_or_default();
            _ = GlobalUnlock(block);
            t
        });
        _ = CloseClipboard();
        text.unwrap_or_default().replace("\r\n", "\n")
    }
}
fn has_focus(w: HWND) -> Option<HWND> {
    let mut g = GUITHREADINFO { cbSize: size_of::<GUITHREADINFO>() as u32, ..Default::default() };
    // SAFETY: fills `g`, whose size is set.
    unsafe { GetGUIThreadInfo(GetWindowThreadProcessId(w, None), &mut g) }.ok()?;
    Some(g.hwndFocus)
}
fn type_text(w: HWND, text: &str) {
    // SAFETY: only looks for a child window.
    let edit = unsafe { FindWindowExW(Some(w), None, windows::core::w!("Edit"), PCWSTR::null()) }.unwrap_or(w);
    text.encode_utf16().for_each(|c| _ = send(edit, WM_CHAR, c as usize, 1));
}
fn key(w: HWND, vk: u16) {
    let to = has_focus(w).filter(|f| !f.is_invalid()).unwrap_or(w);
    // Posted, as a keyboard does: the app sees keys before the text boxes do.
    post(to, WM_KEYDOWN, vk as usize, 1);
    post(to, WM_KEYUP, vk as usize, 1);
    wait(120);
}
/// A real click, at a place in units of the 960 wide page.
fn click(w: HWND, x: f32, y: f32) {
    let mut r = RECT::default();
    // SAFETY: fills `r`.
    _ = unsafe { GetClientRect(w, &mut r) };
    let s = r.right as f32 / 960.0;
    let at = ((y * s) as isize) << 16 | (x * s) as isize;
    send(w, WM_MOUSEMOVE, 0, at);
    send(w, WM_LBUTTONDOWN, 1, at);
    send(w, WM_LBUTTONUP, 0, at);
    wait(80);
}

/// A made-up Luma 3 download.
fn luma(to: &Path) {
    write(to.join("dxgi.dll"), "LUMADXGI");
    write(to.join("Luma/Bin/DXC/dxcompiler.dll"), "DXC");
    write(to.join("Luma/Bin/DLSS/nvngx_dlss.dll"), "LUMADLSS");
    write(to.join("Luma/Shaders/a.hlsl"), "hlsl");
}

fn main() {
    let args: Vec<String> = std::env::args().skip(1).collect();
    let [from, work, what, shots @ ..] = &args[..] else {
        panic!("uitest <files> <work folder> all|sizes|shots [pictures]")
    };
    let mut t = Test {
        from: from.replace('/', "\\").into(),
        work: work.replace('/', "\\").into(),
        shots: shots.first().map(|s| s.replace('/', "\\").into()),
        dir: PathBuf::new(),
        game: PathBuf::new(),
        docs: PathBuf::new(),
        env: Vec::new(),
        app: None,
        fails: 0,
    };
    let start = Instant::now();
    type Part = fn(&mut Test);
    let parts: [(&str, Part); 9] = [
        ("first", first_start),
        ("setup", setup),
        ("mods", mods),
        ("tools", tools),
        ("options", options),
        ("guard", guard),
        ("uninstall", uninstall),
        ("update", update),
        ("sizes", sizes),
    ];
    for (_, run) in parts.iter().filter(|p| what == "all" || what.split(',').any(|w| w == p.0)) {
        run(&mut t);
        t.stop();
    }
    println!("{} failed, {} s", t.fails, start.elapsed().as_secs());
    std::process::exit(t.fails.min(1) as i32);
}

fn title(w: HWND) -> String {
    let mut t = [0u16; 100];
    // SAFETY: fills the buffer.
    let n = unsafe { GetWindowTextW(w, &mut t) } as usize;
    String::from_utf16_lossy(&t[..n])
}
fn names(dir: &Path) -> Vec<String> {
    let mut v: Vec<String> = fs::read_dir(dir)
        .into_iter()
        .flatten()
        .flatten()
        .map(|e| e.file_name().to_string_lossy().into_owned())
        .collect();
    v.sort();
    v
}
/// Every file under a folder with its bytes and date.
fn picture(dir: &Path) -> Vec<(PathBuf, Vec<u8>, std::time::SystemTime)> {
    let mut out = Vec::new();
    for e in fs::read_dir(dir).into_iter().flatten().flatten() {
        let p = e.path();
        if p.is_dir() {
            out.extend(picture(&p));
        } else {
            out.push((p.clone(), fs::read(&p).unwrap_or_default(), e.metadata().unwrap().modified().unwrap()));
        }
    }
    out.sort();
    out
}

fn first_start(t: &mut Test) {
    // The normal Materia is in the folder beside this one.
    t.fresh("first");
    let old = t.at("Materia");
    write(old.join("Data/Materia.ini"), "[Materia]\r\nTheme=Light\r\n[Preset1]\r\nName=My look\r\nStack=DX12\r\n");
    write(old.join("Data/checked.txt"), "x");
    // Files with the names of Windows' own DLLs in the app's folder: loading one would end the start. Wine always looks
    // there first, so this is for Windows.
    let windows = std::env::var_os("WINEPREFIX").is_none();
    if windows {
        let planted = [
            "uxtheme.dll",
            "dwmapi.dll",
            "version.dll",
            "winmm.dll",
            "comctl32.dll",
            "bcrypt.dll",
            "winhttp.dll",
            "userenv.dll",
        ];
        planted.iter().for_each(|f| write(t.dir.join(f), "not a program"));
    }
    let before = picture(&old);
    t.run(&[]);
    t.answer("Restore saved settings?", 100, "first start: finds the normal Materia's settings");
    t.answer("Keep a copy of your settings", 102, "first start: asks about a copy outside the folder");
    let w = t.window();
    if windows {
        t.check(true, "DLLs lying beside the exe are never loaded");
    }
    t.check(t.settings().contains("My look") && t.q(w, query::DARK) == 0, "its presets and theme are here now");
    t.check(picture(&old) == before, "the normal Materia's files are as they were, dates too");
    let name = title(w);
    t.check(name == format!("Materia (Rust preview) {VERSION}"), &format!("the title has the version: {name}"));
    t.shot("first start");
    t.check(names(&t.dir.join("Mods")).len() == 7, "the Mods folder has a folder for each mod");
    // A second start shows the window that is there.
    let mut second = t.command(&[]).spawn().unwrap();
    t.check(until(8000, || matches!(second.try_wait(), Ok(Some(_)))), "a second start ends by itself");
    t.stop();
    t.run(&[]);
    let w = t.window();
    t.check(t.q(w, query::DARK) == 0, "opens again without questions");
}

fn setup(t: &mut Test) {
    let w = t.open("setup", "");
    t.press(w, MODE + 2, "DX12, no mods");
    t.check(t.own(w, 2) == 1, "another graphics mode is a change to apply");
    t.shot("mode picked");
    t.press(w, APPLY, "Apply");
    t.dismiss(w);
    t.check(
        t.own(w, 2) == 0 && t.game.join("xinput1_3.dll").is_file() && t.loader_ini().contains("Mode=DX12"),
        "Apply puts the loader and the settings in the game",
    );
    t.check(t.game.join("ff7_cvars_dx12.txt").is_file(), "and the settings files of the modes");
    t.shot("applied");

    // A setting, by mouse and keyboard.
    t.go(w, SETTINGS);
    t.press(w, SUB + 2, "Quality");
    let pages = |t: &Test| (0..60).filter(|i| t.drawn(w, OPT + i * 40)).collect::<Vec<_>>();
    let opts = pages(t);
    t.check(opts.len() > 8, "the Quality page has its settings");
    let first = OPT + opts[1] * 40;
    post(w, WM_TEST_PRESS, first, 0);
    wait(100);
    t.press(w, first, "a choice");
    t.check(t.own(w, 2) == 1 && t.drawn(w, PAGE_RESET), "a changed setting can be put back");
    t.shot("setting changed");
    t.press(w, PAGE_RESET, "Reset page");
    t.check(!t.drawn(w, PAGE_RESET), "Reset page puts the preset's values back");
    t.press(w, first, "a choice");

    // Presets.
    t.go(w, SETUP);
    t.press(w, SAVE_AS, "Save as preset");
    t.shot("name panel");
    t.fits(w, "the name panel");
    type_text(w, "My night look");
    t.shot("name typed");
    key(w, VK_RETURN.0);
    t.check(until(3000, || t.settings().contains("My night look")), "a preset is saved under its name");
    t.press(w, RENAME, "Rename");
    key(w, VK_ESCAPE.0);
    t.check(!t.drawn(w, NAME_SAVE), "Esc closes the name panel");
    t.press(w, PRESET + 1, "the first own preset is third");
    t.check(t.own(w, 2) == 1, "picking another preset is a change");
    t.press(w, PRESET + 2, "the saved preset");
    t.press_later(w, DELETE);
    t.answer("Delete preset", CANCEL, "Delete asks first");
    t.check(t.settings().contains("My night look"), "Cancel keeps it");
    t.press_later(w, DELETE);
    t.answer("Delete preset", OK, "Delete asks again");
    t.check(until(3000, || !t.settings().contains("My night look")), "the preset is gone");
    t.press(w, RESET_ALL, "Reset all");
    t.press(w, MODE + 2, "DX12, no mods");

    // X with changes.
    t.press(w, PRESET, "Vanilla");
    t.check(t.own(w, 2) == 1, "Vanilla is a change");
    post(w, WM_CLOSE, 0, 0);
    t.answer("Save your changes before closing?", CANCEL, "X asks about changes");
    t.check(is_window(w), "Cancel keeps the window");
    post(w, WM_CLOSE, 0, 0);
    t.answer("Save your changes before closing?", OK, "X asks again");
    t.dismiss(w);
    t.check(until(10_000, || !is_window(w)), "Apply, then it closes");
    t.app = None;
    t.check(t.data("ff7r_loader.ini").is_file(), "the game's settings are kept in Data too");
    t.run(&[]);
    let w = t.window();
    t.press(w, PLAY, "Apply and play");
    t.dismiss(w);
    t.check(until(5000, || t.links().contains("ff7remake.exe")), "Apply and play starts the game");
    // The game's folder is there no more at the next start.
    t.stop();
}

/// Rows of the mods list start at 135 and are 28 high; row 2 is Luma.
fn mods(t: &mut Test) {
    t.fresh("mods");
    t.settled("");
    luma(&t.dir.join("Mods/Luma"));
    let down = t.at("downloads/Luma new");
    luma(&down);
    write(down.join("Luma/Shaders/b.hlsl"), "more");
    write(down.join("readme.txt"), "read me");
    t.env.push(("APPKIT_TEST_PICK", down.join("dxgi.dll").display().to_string()));
    t.run(&[]);
    let w = t.window();
    t.press(w, MODE, "DX11 + Luma");
    t.go(w, MODS);
    t.check(send(w, WM_TEST_PRESS, SWITCH, 0) == 0, "no mod picked: Enable is off");
    click(w, 100.0, 205.0);
    t.check(t.own(w, 1) == 3, "a click picks Luma's row");
    t.shot("mods Luma picked");
    t.fits(w, "Mods with a mod picked");
    t.press_later(w, SWITCH);
    t.answer("Use this build of Luma?", CANCEL, "files nobody checked: Materia asks");
    t.idle(w, 5000);
    t.check(!t.game.join("dxgi.dll").exists(), "Not now changes nothing");
    t.press_later(w, SWITCH);
    t.answer("Use this build of Luma?", OK, "asks again");
    t.idle(w, 20_000);
    t.dismiss(w);
    t.check(read(t.game.join("dxgi.dll")) == "LUMADXGI", "Enable puts Luma in the game");
    t.shot("mods Luma on");
    t.press(w, SWITCH, "Disable");
    t.dismiss(w);
    t.check(!t.game.join("dxgi.dll").exists(), "Disable takes it out");
    // The keyboard: headings are skipped.
    click(w, 100.0, 205.0);
    key(w, VK_END.0);
    let last = t.own(w, 1);
    key(w, VK_HOME.0);
    t.check(last == 11 && t.own(w, 1) == 2, &format!("End and Home reach the last and the first mod ({last})"));
    key(w, VK_DOWN.0);
    t.check(t.own(w, 1) == 3, "Down goes to the next");
    t.press(w, DOWNLOAD, "Download");
    t.check(t.links().contains("https://"), "Download opens the mod's page");
    t.press_later(w, QUICK);
    t.idle(w, 20_000);
    t.dismiss(w);
    t.check(t.game.join("dxgi.dll").is_file(), "Quick setup enables what is there");
    t.shot("quick setup");
    t.press(w, REFRESH, "Refresh");

    // Another Mods folder, with the mods.
    t.stop();
    let to = t.at("other mods");
    fs::create_dir_all(&to).unwrap();
    t.env.retain(|e| e.0 != "APPKIT_TEST_PICK");
    t.env.push(("APPKIT_TEST_PICK", to.display().to_string()));
    t.run(&[]);
    let w = t.window();
    t.go(w, MODS);
    t.press_later(w, MODS_FOLDER);
    t.answer("Move your mods to the new folder?", OK, "Change Mods folder offers to move the mods");
    t.idle(w, 20_000);
    t.check(to.join("Luma/dxgi.dll").is_file() && !t.dir.join("Mods/Luma/dxgi.dll").exists(), "the mods moved along");
    t.press(w, DLSS_FOLDER, "DLSS folder");
    t.dismiss(w);
    t.check(t.settings().contains("DLSS") || t.loader_ini().contains("DLSS"), "the DLSS folder is remembered");
    t.press_later(w, DLSS_FOLDER);
    t.answer("DLSS folder", 100, "DLSS folder: Stop using it");

    // A download, picked with Install.
    t.stop();
    t.env.retain(|e| e.0 != "APPKIT_TEST_PICK");
    write(t.at("downloads/renodx-ff7remake.addon64"), "reno");
    t.env.push(("APPKIT_TEST_PICK", t.at("downloads/renodx-ff7remake.addon64").display().to_string()));
    t.run(&[]);
    let w = t.window();
    t.go(w, MODS);
    t.press_later(w, INSTALL);
    t.answer("is ready to use", CANCEL, "Install adds the download and offers to enable it");
    t.idle(w, 10_000);
    t.check(to.join("RenoDX/renodx-ff7remake.addon64").is_file(), "the download is in the mod's folder");
    t.check(t.at("downloads/renodx-ff7remake.addon64").is_file(), "and the picked file stays where it was");
    t.press_later(w, INSTALL);
    t.answer("You already have", CANCEL, "the same download again: Keep mine");
    t.idle(w, 10_000);
    t.check(!to.join("_adding").exists(), "nothing is left in Mods\\_adding");
    write(t.at("downloads/renodx-ff7remake.addon64"), "another build");
    t.press_later(w, INSTALL);
    t.answer("Recycle Bin", OK, "another build asks, and says where the old one goes");
    t.answer("is ready to use", CANCEL, "and takes its place");
    t.idle(w, 10_000);
    t.check(read(to.join("RenoDX/renodx-ff7remake.addon64")) == "another build", "the new build is there");
    t.check(!to.join("_adding").exists(), "and nothing else stays in the Mods folder");
}

fn tools(t: &mut Test) {
    t.fresh("tools");
    t.settled("");
    let wine = std::env::var_os("WINEPREFIX").is_some();
    let disk = t.at("disk");
    _ = fs::remove_dir_all(&disk);
    let cache = disk.join("local\\NVIDIA\\DXCache");
    write(cache.join("a.nvph"), "cache");
    t.env.push(("MATERIA_TEST_LOCALAPPDATA", disk.join("local").display().to_string()));
    let dest = disk.join("fast disk");
    fs::create_dir_all(&dest).unwrap();
    t.env.push(("APPKIT_TEST_PICK", dest.display().to_string()));
    t.env.push(("MATERIA_TEST_SLOW_CACHE_MS", "7000".into()));
    t.run(&[]);
    let w = t.window();
    t.press(w, APPLY, "Apply");
    t.dismiss(w);
    t.go(w, TOOLS);
    t.press(w, REPORT, "Copy report");
    let text = clipboard();
    t.check(text.contains(VERSION) && text.contains("GPU"), "Copy report puts the report on the clipboard");
    t.press(w, TEST, "anti-placebo test");
    t.check(t.game.join("ff7_cvars_test.txt").is_file(), "the anti-placebo test is on");
    t.shot("test on");
    t.press(w, TEST, "anti-placebo test");
    t.check(!t.game.join("ff7_cvars_test.txt").exists(), "and off again");
    t.press_later(w, INDICATOR);
    let (d, text) = t.dialog().expect("a dialog");
    t.shot("dialog indicator");
    let here = text.contains("Only in this game");
    post(d, WM_COMMAND, if here { 100 } else { 2 }, 0);
    until(5000, || !is_window(d));
    t.idle(w, 5000);
    t.check(!here || t.loader_ini().contains("DLSSIndicator=1"), "the DLSS indicator, only in this game");
    t.press(w, LOG, "Open log file");

    t.press_later(w, CACHE);
    t.answer("Where shaders are saved", 100, "Shader cache asks what to do");
    wait(400);
    t.shot("cache moving");
    post(w, WM_CLOSE, 0, 0);
    t.answer("still moving", CANCEL, "X while the cache moves: asks");
    t.check(is_window(w), "Keep waiting keeps the window");
    t.go(w, OPTIONS);
    t.press_later(w, UNINSTALL);
    t.answer("Try again when it's done", OK, "Uninstall waits for the cache");
    let there = |d: &Path| picture(d).iter().any(|f| f.0.ends_with("a.nvph"));
    if wine {
        t.answer("wasn't moved", OK, "says that Wine can't link folders");
        t.check(read(cache.join("a.nvph")) == "cache" && !there(&dest), "and the cache is where it was");
        return;
    }
    t.answer("Shader cache", OK, "says when it is moved");
    t.check(there(&dest), "the cache is in the new folder");
    t.check(t.settings().contains("ShaderCacheMoved=1"), "and Materia knows that it moved it");
    t.go(w, TOOLS);
    t.press_later(w, CACHE);
    t.answer("Move back", 101, "Shader cache offers to move it back");
    t.answer("Shader cache", OK, "moved back");
    t.check(read(cache.join("a.nvph")) == "cache" && !there(&dest), "the cache is where it was");
}

fn options(t: &mut Test) {
    t.fresh("options");
    t.settled("Later=5\r\nTextSize=200\r\n[FromLater]\r\nx=1\r\n");
    let outside = t.at("outside");
    fs::create_dir_all(&outside).unwrap();
    t.env.push(("APPKIT_TEST_PICK", outside.display().to_string()));
    t.run(&[]);
    let w = t.window();
    t.check(t.q(w, query::TEXT_SIZE) == 150, "an old text size of 200% loads as 150%");
    t.go(w, OPTIONS);
    t.press(w, THEME + 1, "Light");
    t.press(w, TEXT_SIZE + 3, "125%");
    t.check(t.q(w, query::DARK) == 0 && t.q(w, query::TEXT_SIZE) == 125, "theme and text size apply at once");
    let s = t.settings();
    t.check(s.contains("Theme=Light") && s.contains("TextSize=125"), "and are saved");
    t.check(s.contains("Later=5") && s.contains("[FromLater]"), "settings of a later version stay in the file");
    t.shot("options light 125");
    t.press(w, APPLY, "Apply");
    t.dismiss(w);

    t.press_later(w, BACKUP);
    t.answer("Settings saved", OK, "Back up settings says where");
    let made = names(&outside);
    let dir = outside.join(made.first().cloned().unwrap_or_default());
    t.check(
        dir.join("Materia.ini").is_file() && dir.join("ff7r_loader.ini").is_file(),
        "the backup has both settings files",
    );
    t.press(w, THEME, "Dark");
    t.stop();
    t.env.retain(|e| e.0 != "APPKIT_TEST_PICK");
    t.env.push(("APPKIT_TEST_PICK", dir.display().to_string()));
    t.run(&[]);
    let w = t.window();
    t.check(t.q(w, query::DARK) == 1 && t.q(w, query::TEXT_SIZE) == 125, "both are there after a restart");
    let before = picture(&dir);
    t.go(w, OPTIONS);
    t.press_later(w, RESTORE);
    t.answer("Replace your current settings?", OK, "Restore asks before it replaces anything");
    t.idle(w, 10_000);
    t.check(t.q(w, query::DARK) == 0 && t.settings().contains("Theme=Light"), "the restored theme shows at once");
    t.check(picture(&dir) == before, "the backup is only read");
    t.press(w, APPLY, "Apply");
    t.dismiss(w);
    // Settings of the normal Materia, from a PC with other folders.
    t.stop();
    let theirs = t.at("normal/Data");
    write(theirs.join("Materia.ini"), "[Materia]\r\nTheme=Light\r\nMods=Q:\\Mods\\\r\n");
    write(
        theirs.join("ff7r_loader.ini"),
        "[Configurator]\r\nVersion=4.17.1\r\nStack=DX12\r\nPreset=Custom\r\nFrameCap=60 fps\r\n",
    );
    t.env.retain(|e| e.0 != "APPKIT_TEST_PICK");
    t.env.push(("APPKIT_TEST_PICK", theirs.display().to_string()));
    let mine = t.settings().replacen(
        "[Materia]",
        &format!("[Materia]\r\nShaderCacheMoved=1\r\nMods={}", outside.display()),
        1,
    );
    write(t.data("Materia.ini"), mine);
    t.run(&[]);
    let w = t.window();
    let before = picture(&theirs);
    t.go(w, OPTIONS);
    t.press_later(w, RESTORE);
    t.answer("Replace your current settings?", OK, "Restore takes the normal Materia's settings");
    t.idle(w, 10_000);
    t.check(picture(&theirs) == before, "they are only read");
    t.check(
        t.settings().contains(&format!("Mods={}", outside.display())),
        "a Mods folder that isn't here is not taken",
    );
    t.press(w, APPLY, "Apply");
    t.dismiss(w);
    t.check(t.loader_ini().contains(&format!("Version={VERSION}")), "and Apply works with them");
    t.check(t.loader_ini().contains("FrameCap=60 fps"), "with their choices");
    t.check(t.settings().contains("ShaderCacheMoved=1"), "Uninstall still knows what to undo in Windows");
    t.stop();
    t.env.retain(|e| e.0 != "APPKIT_TEST_PICK");
    t.env.push(("APPKIT_TEST_PICK", dir.display().to_string()));
    t.run(&[]);
    let w = t.window();
    t.go(w, OPTIONS);
    t.press_later(w, COPY);
    t.answer("Keep a copy of your settings", 101, "Settings copy asks where");
    let copy = dir.join("Materia-Rust Settings");
    t.check(
        until(3000, || copy.join("Materia.ini").is_file() && copy.join("ff7r_loader.ini").is_file()),
        "the copy is there",
    );
    t.press(w, THEME, "Dark");
    t.check(until(2000, || read(copy.join("Materia.ini")).contains("Theme=Dark")), "a change goes into the copy too");
    t.shot("options with a copy");
    t.fits(w, "Options with a copy");

    t.press_later(w, VANILLA);
    t.answer("Restore the game to vanilla?", OK, "Restore vanilla asks first");
    t.idle(w, 20_000);
    t.check(!t.game.join("xinput1_3.dll").exists(), "the loader is out of the game");
    t.shot("vanilla");
    t.press(w, APPLY, "Apply");
    t.dismiss(w);
    t.check(t.game.join("xinput1_3.dll").is_file(), "Apply puts it back");
    t.go(w, ABOUT);
    for i in 0..3 {
        t.press(w, LINK + i, "a link");
    }
    let l = t.links();
    t.check(
        l.contains("Materia/tree/rust") && l.contains("LICENSE") && l.contains("issues/new"),
        "the links open their pages",
    );
    t.press_later(w, LINK + 3);
    t.answer("without administrator rights", OK, "About says when Windows asks for administrator rights");
}

/// The normal Materia manages the game: nothing of it may change.
fn guard(t: &mut Test) {
    // Unzipped into the normal Materia's own folder.
    t.fresh("inside the normal one");
    write(t.dir.join("Materia.exe"), "the normal one");
    write(t.data("Materia.ini"), "[Materia]\r\nTheme=Light\r\n");
    let before = picture(&t.dir);
    t.run(&[]);
    t.answer("used by another program", OK, "in the normal Materia's folder: asks for a folder of its own");
    t.check(until(5000, || find(CLASS).is_none()) && picture(&t.dir) == before, "and changes nothing there");
    t.stop();

    t.fresh("guard");
    t.settled("");
    let files = [
        ("materia/installed.txt", "# Materia\r\nF\tLoader\tG\\xinput1_3.dll\t00\r\n"),
        ("materia/backup/G/dxgi.dll", "an original"),
        ("xinput1_3.dll", "xx FF7R Loader v3.9 xx"),
        ("ff7r_loader.ini", "[Configurator]\r\nVersion=4.17.1\r\n[Stack]\r\nMode=DX11\r\n"),
        ("ff7_cvars_dx11.txt", "; Generated by Materia 4.17.1\r\nr.A 1\r\n"),
    ];
    files.iter().for_each(|(f, text)| write(t.game.join(f), text));
    let engine = t.docs.join("My Games/FINAL FANTASY VII REMAKE/Saved/Config/WindowsNoEditor/Engine.ini");
    write(&engine, "[SystemSettings]\r\nr.Mine=1\r\n");
    let (game, docs) = (t.game.clone(), t.docs.clone());
    let before = (picture(&game), picture(&docs));
    write(t.at("downloads/renodx-ff7remake.addon64"), "reno");
    t.env.push(("APPKIT_TEST_PICK", t.at("downloads/renodx-ff7remake.addon64").display().to_string()));
    t.run(&[]);
    let w = t.window();
    t.press(w, MODE + 2, "DX12, no mods");
    t.press_later(w, APPLY);
    t.answer("Not saved", OK, "Apply refuses a game the normal Materia manages");
    t.shot("guard");
    t.go(w, MODS);
    t.press_later(w, INSTALL);
    t.answer("is ready to use", CANCEL, "a download can be added");
    t.idle(w, 10_000);
    t.go(w, OPTIONS);
    t.press_later(w, VANILLA);
    t.answer("Restore the game to vanilla?", OK, "Restore vanilla");
    t.dismiss(w);
    t.go(w, TOOLS);
    t.press_later(w, TEST);
    t.answer("Not turned on", OK, "the anti-placebo test stays off");
    t.press_later(w, INDICATOR);
    t.answer("DLSS indicator", 100, "the DLSS indicator asks where");
    if let Some((d, _)) = t.dialog() {
        post(d, WM_COMMAND, OK as usize, 0);
        until(3000, || !is_window(d));
    }
    t.go(w, OPTIONS);
    t.press_later(w, UNINSTALL);
    t.answer("Uninstall?", 101, "Uninstall");
    t.answer("Also delete your mod downloads?", CANCEL, "keeps the download");
    t.answer("has been removed", OK, "it says that it is gone");
    t.check(until(20_000, || !t.dir.join(EXE).exists()), "Uninstall works beside the normal Materia");
    t.app = None;
    let after = (picture(&game), picture(&docs));
    t.check(after == before, "every file of the normal Materia is as it was, dates too");
}

fn uninstall(t: &mut Test) {
    t.fresh("remove 100% new");
    t.settled("");
    luma(&t.dir.join("Mods/Luma"));
    // Another portable program shares the folder and its Data folder.
    for (f, text) in [
        ("Data/settings.ini", "s"),
        ("Data/saves/1.sav", "s"),
        ("notes.txt", "n"),
        ("LICENSE.txt", "GNU GENERAL PUBLIC LICENSE"),
    ] {
        write(t.dir.join(f), text);
    }
    write(t.game.join("dxgi.dll"), "MINE");
    let before = picture(&t.game);
    t.run(&[]);
    let w = t.window();
    t.press(w, MODE + 2, "DX12, no mods");
    t.press(w, APPLY, "Apply");
    t.dismiss(w);
    t.go(w, OPTIONS);
    t.press_later(w, UNINSTALL);
    t.answer("Uninstall?", CANCEL, "Uninstall asks first");
    t.check(t.dir.join(EXE).is_file() && t.game.join("xinput1_3.dll").is_file(), "Cancel changes nothing");
    t.press_later(w, UNINSTALL);
    t.answer("Uninstall?", 101, "Uninstall, delete everything");
    t.answer("Also delete your mod downloads?", CANCEL, "asks about the mod downloads");
    t.answer("has been removed", OK, "it says that it is gone");
    t.check(until(20_000, || !t.dir.join(EXE).exists()), "the exe is gone, from a folder with a % in its name");
    t.app = None;
    t.check(
        picture(&t.game).iter().map(|f| (&f.0, &f.1)).eq(before.iter().map(|f| (&f.0, &f.1))),
        "the game folder is as it was before",
    );
    let left: Vec<_> =
        picture(&t.dir).into_iter().map(|f| f.0.strip_prefix(&t.dir).unwrap().display().to_string()).collect();
    let mods = left.iter().filter(|f| f.starts_with("Mods")).count();
    let rest: Vec<_> = left.iter().filter(|f| !f.starts_with("Mods")).collect();
    t.check(mods == 4, "the mod downloads stay");
    t.check(
        rest == ["Data\\saves\\1.sav", "Data\\settings.ini", "LICENSE.txt", "notes.txt"],
        &format!("only the other program's files are left: {rest:?}"),
    );

    // Keep the settings.
    t.fresh("keep");
    t.settled("Theme=Light\r\n");
    let outside = t.at("kept");
    fs::create_dir_all(&outside).unwrap();
    t.env.push(("APPKIT_TEST_PICK", outside.display().to_string()));
    t.run(&[]);
    let w = t.window();
    t.press(w, APPLY, "Apply");
    t.dismiss(w);
    t.go(w, OPTIONS);
    t.press_later(w, UNINSTALL);
    t.answer("Uninstall?", 100, "Uninstall and keep the settings");
    t.answer("Your settings are kept", OK, "it says where they are");
    t.check(until(20_000, || !t.dir.exists()), "the app's folder is gone");
    t.app = None;
    let kept = outside.join("Materia-Rust Settings");
    t.check(
        kept.join("Materia.ini").is_file() && kept.join("ff7r_loader.ini").is_file(),
        "both settings files are kept",
    );
    t.check(names(&t.game) == ["ff7remake_.exe"], "nothing of Materia is left in the game");
}

/// An older copy updates itself from a server on this PC.
fn update(t: &mut Test) {
    let older = VERSION.strip_suffix(char::is_numeric).unwrap().to_string() + "0";
    t.fresh("update");
    t.settled("Later=5\r\n");
    let exe = fs::read(t.from.join(EXE)).unwrap();
    fs::write(t.dir.join(EXE), renumber(&exe, VERSION, &older)).unwrap();
    let dll = fs::read(t.from.join("materia_loader.dll")).unwrap();
    let new_dll = [&dll[..], b"new"].concat();
    let zip = appkit::zip::build_stored(&[
        (EXE, &exe),
        ("materia_loader.dll", &new_dll),
        ("README.txt", b"Materia (Rust preview)\r\nnew\r\n"),
    ]);
    let hash = appkit::sys::sha256(&zip).unwrap();
    let latest = format!(r#"{{"version":"{VERSION}","notes":"A test.","zip":"new.zip","sha256":"{hash}"}}"#);
    t.env.push(("APPKIT_TEST_UPDATE_SERVER", serve(latest.into_bytes(), zip)));
    t.run(&[]);
    let w = t.window();
    t.go(w, ABOUT);
    t.press(w, UPDATE, "Check for updates");
    t.check(until(8000, || t.drawn(w, UPDATE + 3)), "a newer version shows, with its notes");
    t.shot("about update");
    t.fits(w, "About with an update");
    t.go(w, SETUP);
    t.press(w, MODE + 2, "DX12, no mods");
    t.go(w, ABOUT);
    t.press_later(w, UPDATE);
    t.answer("Save your changes before updating?", CANCEL, "asks about choices that aren't in the game yet");
    t.idle(w, 5000);
    t.press_later(w, UPDATE);
    t.answer("Save your changes before updating?", 100, "asks again");
    t.check(until(20_000, || !is_window(w)), "the old version closes");
    let w = t.window();
    t.shot("updated");
    let now = fs::read(t.dir.join(EXE)).unwrap();
    t.check(
        now == exe && fs::read(t.dir.join("materia_loader.dll")).unwrap() == new_dll,
        "the exe and the loader are the new ones",
    );
    t.check(t.settings().contains("Later=5"), "the settings are as they were");
    t.app = None;
    post(w, WM_CLOSE, 0, 0);
    t.check(until(5000, || !is_window(w)), "the new version closes");
}
fn renumber(exe: &[u8], from: &str, to: &str) -> Vec<u8> {
    let wide = |s: &str| s.encode_utf16().flat_map(u16::to_le_bytes).collect::<Vec<u8>>();
    let mut out = exe.to_vec();
    for (a, b) in [(from.as_bytes().to_vec(), to.as_bytes().to_vec()), (wide(from), wide(to))] {
        let mut i = 0;
        while i + a.len() <= out.len() {
            if out[i..].starts_with(&a) {
                out[i..i + a.len()].copy_from_slice(&b);
            }
            i += 1;
        }
    }
    out
}
fn serve(latest: Vec<u8>, zip: Vec<u8>) -> String {
    use std::io::{Read, Write};
    let l = std::net::TcpListener::bind("127.0.0.1:0").unwrap();
    let at = format!("http://{}", l.local_addr().unwrap());
    std::thread::spawn(move || {
        for mut s in l.incoming().flatten() {
            let mut head = Vec::new();
            let mut b = [0; 1024];
            while !head.windows(4).any(|w| w == b"\r\n\r\n") {
                match s.read(&mut b) {
                    Ok(n) if n > 0 => head.extend(&b[..n]),
                    _ => break,
                }
            }
            let body = if String::from_utf8_lossy(&head).contains(".zip") { &zip } else { &latest };
            _ = write!(s, "HTTP/1.1 200 OK\r\nContent-Length: {}\r\nConnection: close\r\n\r\n", body.len());
            _ = s.write_all(body);
        }
    });
    at
}

/// Every tab and settings page at every text size.
fn sizes(t: &mut Test) {
    let w = t.open("sizes", "");
    for (i, size) in [70, 85, 100, 125, 150].into_iter().enumerate() {
        t.go(w, OPTIONS);
        t.press(w, TEXT_SIZE + i, "a text size");
        t.check(t.q(w, query::TEXT_SIZE) == size, &format!("the text size is {size}%"));
        for (n, tab) in TAB_NAMES.into_iter().enumerate() {
            t.go(w, n);
            if n == SETTINGS {
                for page in 0..5 {
                    t.press(w, SUB + page, "a settings page");
                    t.fits(w, &format!("Settings page {} at {size}%", page + 1));
                    t.shot(&format!("{size} {tab} {}", page + 1));
                }
                continue;
            }
            t.fits(w, &format!("{tab} at {size}%"));
            t.shot(&format!("{size} {tab}"));
        }
        let mut r = RECT::default();
        // SAFETY: fills `r`; asks for the screen's size.
        let (sw, sh) = unsafe {
            _ = GetWindowRect(w, &mut r);
            (GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN))
        };
        let inside = r.left >= 0 && r.top >= 0 && r.right <= sw && r.bottom <= sh;
        t.check(inside, &format!("the window is inside the screen at {size}%"));
    }
}
