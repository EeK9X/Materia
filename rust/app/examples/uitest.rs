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
        Some(w) => String::from_utf16_lossy(&w.chunks_exact(2).map(|c| u16::from_le_bytes([c[0], c[1]])).collect::<Vec<_>>()),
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
    let [from, work, what, shots @ ..] = &args[..] else { panic!("uitest <files> <work folder> all|sizes|shots [pictures]") };
    let mut t = Test {
        from: from.into(),
        work: work.into(),
        shots: shots.first().map(PathBuf::from),
        dir: PathBuf::new(),
        game: PathBuf::new(),
        docs: PathBuf::new(),
        env: Vec::new(),
        app: None,
        fails: 0,
    };
    let start = Instant::now();
    let parts: [(&str, fn(&mut Test)); 1] = [("sizes", sizes)];
    for (_, run) in parts.iter().filter(|p| what == "all" || what.split(',').any(|w| w == p.0)) {
        run(&mut t);
        t.stop();
    }
    println!("{} failed, {} s", t.fails, start.elapsed().as_secs());
    std::process::exit(t.fails.min(1) as i32);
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
                for page in 0..4 {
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
