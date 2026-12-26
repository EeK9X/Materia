//! Materia's window: tabs, footer, and work that runs beside it.

mod about;
mod flows;
mod mods;
mod options;
mod settings;
mod setup;
mod tools;

pub use options::revert;

use std::sync::{Arc, Mutex};

use appkit::canvas::{CENTER, Canvas, Font, LEFT, RIGHT, WRAP};
use appkit::dialog::{self, Dialog};
use appkit::geom::{Rect, rect};
use appkit::portable::{Home, Started};
use appkit::settings::Store;
use appkit::theme::{self, Color, Palette};
use appkit::ui::{Kind, TextBox, TextEvent, Ui};
use appkit::update::{self, Updater};
use appkit::window::{App, Event, Host, Options};
use windows::Win32::Foundation::HWND;
use windows::Win32::UI::Shell::{DragAcceptFiles, DragFinish, DragQueryFileW, HDROP};
use windows::Win32::UI::WindowsAndMessaging::{ChangeWindowMessageFilterEx, MSGFLT_ALLOW, WM_COPYDATA, WM_DROPFILES};

use crate::cli::Args;
use crate::core::*;
use crate::detect;
use crate::mods::defs::*;
use crate::mods::list::{Overview, Tone};
use crate::options::*;
use crate::util::*;
use crate::{INFO, tools as shaders};

pub const OPTIONS: Options = Options {
    design: (W, 620.0),
    min_h: 380.0,
    fluid: false,
    resizable: true,
    maximize: true,
    largest: 3.0,
    forward: &[WM_DROPFILES],
};

const W: f32 = 960.0;
const TABS_H: f32 = 44.0;
const FOOT_H: f32 = 60.0;
const PAGE_H: f32 = 516.0;
const TABS: [&str; 6] = ["Setup", "Mods", "Settings", "Tools", "Options", "About"];
const T_SETUP: usize = 0;
const T_MODS: usize = 1;
const T_SETTINGS: usize = 2;
const T_TOOLS: usize = 3;
const T_OPTIONS: usize = 4;
const T_ABOUT: usize = 5;

// Controls. Tests press them by number.
const ID_TABS: u32 = 10;
const ID_PAGE: u32 = 30;
const ID_APPLY: u32 = 40;
const ID_PLAY: u32 = 41;
const ID_NAME: u32 = 50; // panel, box, save, cancel

// Messages from other threads.
const DONE: u32 = 1;
const LOOKED: u32 = 2;
const CACHE_MOVED: u32 = 3;
const START: u32 = 4;
const BUSY_TIMER: u32 = 1;

pub fn style(p: &Palette, t: Tone) -> Color {
    match t {
        Tone::None => p.text,
        Tone::Good => p.success,
        Tone::Warn => p.warning,
        Tone::Bad => p.danger,
        Tone::Info => p.accent_hi,
        Tone::Dim => p.text2,
    }
}

/// What the pages show that takes files or the registry to find out. Worked out beside the window.
#[derive(Clone, Default)]
struct Look {
    over: Overview,
    pc: String,
    report: String,
    indicator: &'static str,
    test_on: bool,
    has_fix: bool,
    /// Materia started the game and the loader didn't run.
    missed: bool,
}
impl Look {
    fn at(c: &Core) -> Look {
        c.forget_scans();
        Look {
            over: c.overview(),
            pc: c.sys_text().replace("\r\n", "\n"),
            report: c.log_report().replace("\r\n", "\n"),
            indicator: c.indicator_label(),
            test_on: c.test_on(),
            has_fix: c.fix_ini().is_some(),
            missed: c.loader_missed(),
        }
    }
}

type Slot<T> = Arc<Mutex<Option<T>>>;
type Then = Box<dyn FnOnce(&mut Main)>;
struct Job {
    what: String,
    since: u64,
    then: Then,
}
#[derive(Clone, Copy, PartialEq, Eq)]
pub enum After {
    Stay,
    Play,
    Close,
    Update,
}
/// The panel that asks for a preset's name.
pub struct Naming {
    rename: bool,
    name: String,
    error: &'static str,
}

pub struct Main {
    host: &'static Host,
    home: Home,
    /// `--docs`: another Documents folder, for the tests.
    docs: Option<String>,
    store: Store,
    /// Data\Materia.ini as last saved.
    saved: String,
    core: Core,
    up: Updater,
    tab: usize,
    page: usize,
    /// False until the game's folder is known.
    ready: bool,
    /// The first look since the start isn't in yet.
    starting: bool,
    look: Look,
    looking: Slot<(Core, Look)>,
    /// A look is under way; `again`: something changed since it began.
    is_looking: bool,
    again: bool,
    job: Option<Job>,
    moving: Slot<tools::CacheMoved>,
    is_moving: bool,
    status: String,
    dirty: bool,
    /// The last Custom settings, to get them back after trying a preset.
    stash: Option<UserPreset>,
    /// Under the preset instead of its description, until something else is chosen.
    note: String,
    row: Option<usize>,
    naming: Option<Naming>,
    drops: bool,
    /// After Uninstall: nothing writes a file any more.
    gone: bool,
}

impl Main {
    pub fn new(host: &'static Host, s: Started, args: &Args) -> Main {
        let home = folder(&text(&s.home.dir));
        let saved = s.settings.unwrap_or_default();
        let app = if saved.trim().is_empty() { crate::NEW_SETTINGS.to_string() } else { saved.clone() };
        // Restarting with administrator rights passes the tab along, an update doesn't.
        let status =
            if s.updated && args.get("--tab").is_empty() { format!("Updated to {VERSION}.") } else { String::new() };
        let mut m = Main {
            host,
            up: Updater::new(host, &s.home),
            home: s.home,
            docs: Some(args.get("--docs")).filter(|d| !d.is_empty()),
            store: s.store,
            saved,
            core: Core::new(home, app),
            tab: args.get("--tab").parse().ok().filter(|&t: &usize| t < TABS.len()).unwrap_or(0),
            page: 0,
            ready: false,
            starting: true,
            look: Look::default(),
            looking: Slot::default(),
            is_looking: false,
            again: false,
            job: None,
            moving: Slot::default(),
            is_moving: false,
            status,
            dirty: false,
            stash: None,
            note: String::new(),
            row: None,
            naming: None,
            drops: false,
            gone: false,
        };
        match m.core.find_game(&args.get("--dir")) {
            Some(g) => m.open_game(&g),
            None => _ = host.sender().send(START, 0),
        }
        m
    }
    fn open_game(&mut self, game: &str) {
        self.core.set_game(game, self.docs.as_deref());
        self.core.app_put("Materia", "Game", Some(game));
        self.core.make_mod_folders();
        self.core.load_settings();
        self.save();
        self.ready = true;
        self.dirty = false;
        self.refresh();
    }
    /// No game folder yet: what the stores know, or the user picks it.
    fn ask_game(&mut self) {
        let found = detect::find_installs();
        let game = match &found[..] {
            [] => self.pick_game("Materia needs to know where the game is."),
            [one] => Some(one.0.clone()),
            many => {
                let mut d = Dialog::new(INFO.name, "Which copy of the game?", "Materia found more than one.");
                for (i, (path, store)) in many.iter().enumerate() {
                    d = d.choice(100 + i as i32, store, path, Kind::Normal);
                }
                let id = d
                    .button(dialog::CANCEL, "Cancel", Kind::Normal)
                    .default(100)
                    .cancel(dialog::CANCEL)
                    .show(self.owner())
                    .id;
                many.get((id - 100).max(-1) as usize).map(|m| m.0.clone())
            }
        };
        match game {
            Some(g) => self.open_game(&g),
            None => self.host.exit(),
        }
    }
    fn pick_game(&mut self, why: &str) -> Option<String> {
        let mut why = why.to_string();
        loop {
            let text = format!("{why}\n\nPick ff7remake_.exe in the game's folder, under End\\Binaries\\Win64.");
            if !self.ask("Where is FINAL FANTASY VII REMAKE INTERGRADE?", &text, "Browse\u{2026}", "Quit", true) {
                return None;
            }
            let f = appkit::sys::pick_file(self.owner(), "Find ff7remake_.exe", "The game", detect::GAME_EXE);
            if let Some(f) = f.map(|f| crate::util::text(&f)) {
                let dir = folder(parent_of(&f));
                // Also right: the game's top folder, with the small ff7remake.exe.
                let deep = format!("{dir}End\\Binaries\\Win64\\");
                if let Some(d) = [dir, deep].into_iter().find(|d| is_file(&format!("{d}{}", detect::GAME_EXE))) {
                    return Some(d);
                }
                why = "The game isn't in that folder.".into();
            }
        }
    }

    // ---- work beside the window ----

    /// Runs `job` with the settings on another thread, then `then` here. Until then the pages can be read, not changed.
    fn run<T: Send + 'static>(
        &mut self,
        what: impl Into<String>,
        job: impl FnOnce(&mut Core) -> T + Send + 'static,
        then: impl FnOnce(&mut Main, T) + 'static,
    ) {
        let slot: Slot<(Core, T)> = Slot::default();
        let (out, sender, mut core) = (slot.clone(), self.host.sender(), self.core.clone());
        self.job = Some(Job {
            what: what.into(),
            since: appkit::sys::ticks(),
            then: Box::new(move |s| {
                let done = slot.lock().unwrap().take();
                if let Some((core, r)) = done {
                    // The shader cache moves beside other work and leaves its mark on the settings here.
                    let moved = s.core.app_get("Materia", tools::MOVED);
                    s.core = core;
                    s.core.app_put("Materia", tools::MOVED, (!moved.is_empty()).then_some(&moved));
                    s.save();
                    then(s, r);
                }
            }),
        });
        self.host.timer(BUSY_TIMER, 80, 0); // short work shows nothing
        std::thread::spawn(move || {
            let r = job(&mut core);
            *out.lock().unwrap() = Some((core, r));
            sender.send(DONE, 0);
        });
    }
    /// Looks at the game, the mods and the last start again.
    fn refresh(&mut self) {
        if !self.ready {
            return;
        }
        if self.is_looking {
            self.again = true;
            return;
        }
        self.is_looking = true;
        self.again = false;
        let (out, sender, c) = (self.looking.clone(), self.host.sender(), self.core.clone());
        std::thread::spawn(move || {
            let l = Look::at(&c);
            *out.lock().unwrap() = Some((c, l));
            sender.send(LOOKED, 0);
        });
    }
    fn looked(&mut self) {
        self.is_looking = false;
        let Some((c, l)) = self.looking.lock().unwrap().take() else { return };
        if self.job.is_some() {
            return; // its end looks again
        }
        self.core.hashes = c.hashes;
        if self.again {
            return self.refresh();
        }
        self.look = l;
        if std::mem::take(&mut self.starting) && self.status.is_empty() {
            self.status = match () {
                _ if self.look.missed => {
                    "At the last launch the game didn't load FF7R Loader, so DX11 and the settings didn't apply. Tools: Copy report.".into()
                }
                _ if !self.look.over.loader_note.is_empty() => self.look.over.loader_note.clone(),
                _ if self.core.cfg("Version").is_empty() => "First run: Recommended settings selected. Press Apply.".into(),
                _ => "Loaded your saved choices.".into(),
            };
        }
        self.host.repaint();
    }
    fn busy(&self) -> bool {
        self.job.is_some()
    }

    // ---- questions and messages ----

    fn owner(&self) -> Option<HWND> {
        self.host.main_window()
    }
    fn say(&self, heading: &str, text: &str) {
        dialog::info(self.owner(), INFO.name, heading, text);
    }
    /// Two buttons that say what they do. Esc is `no`.
    fn ask(&self, heading: &str, text: &str, yes: &str, no: &str, yes_default: bool) -> bool {
        Dialog::new(INFO.name, heading, text)
            .button(dialog::OK, yes, if yes_default { Kind::Primary } else { Kind::Normal })
            .button(dialog::CANCEL, no, Kind::Normal)
            .default(if yes_default { dialog::OK } else { dialog::CANCEL })
            .cancel(dialog::CANCEL)
            .show(self.owner())
            .id
            == dialog::OK
    }
    fn tell(&mut self, status: impl Into<String>) {
        self.status = flat(&status.into());
        self.host.repaint();
    }
    fn changed(&mut self, status: impl Into<String>) {
        self.dirty = true;
        self.tell(status);
    }
    /// Data\Materia.ini, when something in it changed.
    fn save(&mut self) {
        if self.gone || self.core.app == self.saved {
            return;
        }
        if self.store.save(&self.core.app).is_ok() {
            self.saved = self.core.app.clone();
        } else {
            self.status = format!("Could not write {}.", self.store.file().display());
        }
    }
    fn set_look(&mut self, ui: &mut Ui, key: &str, value: &str) {
        self.core.app_put("Materia", key, Some(value));
        self.save();
        let (mode, size) = crate::look(&self.core.app);
        ui.apply_look(mode, size);
    }
    /// The settings files in the game folder go along with the settings copy.
    fn keep_game_settings(&mut self) {
        self.core.keep_game_settings();
        for f in crate::GAME_SETTINGS {
            if is_file(&self.core.kept(f)) {
                self.home.extra_changed(f);
            }
        }
    }
    /// Files are on their way: what would end the program has to wait. Says so.
    fn cache_on_its_way(&self) -> bool {
        if self.is_moving {
            self.say("The shader cache is still moving", "Try again when it's done.");
        }
        self.is_moving
    }
    fn close(&mut self) {
        if let Some(j) = &mut self.job {
            // Stuck on a bad disk or a blocked file: nobody is trapped in it.
            if appkit::sys::ticks() - j.since > 10_000 {
                j.since = appkit::sys::ticks();
                if self.ask(
                    "Close Materia now?",
                    "It is still working on your files. Closing stops it halfway.",
                    "Close now",
                    "Keep waiting",
                    false,
                ) {
                    std::process::exit(1);
                }
            }
            return;
        }
        if self.is_moving
            && !self.ask(
                "Close Materia now?",
                "The shader cache is still moving. Closing stops it halfway.",
                "Close now",
                "Keep waiting",
                false,
            )
        {
            return;
        }
        match self.ask_unsaved("Save your changes before closing?") {
            Some(true) => self.apply(After::Close),
            Some(false) => self.host.exit(),
            None => {}
        }
    }
    /// Choices that aren't in the game yet: apply them first? None: neither, stay here.
    fn ask_unsaved(&self, heading: &str) -> Option<bool> {
        const NO: i32 = 100;
        if !self.dirty {
            return Some(false);
        }
        let a = Dialog::new(INFO.name, heading, "Apply puts them in the game.")
            .button(dialog::OK, "Apply", Kind::Primary)
            .button(NO, "Don't save", Kind::Normal)
            .button(dialog::CANCEL, "Cancel", Kind::Normal)
            .default(dialog::OK)
            .cancel(dialog::CANCEL)
            .show(self.owner());
        match a.id {
            dialog::OK => Some(true),
            NO => Some(false),
            _ => None,
        }
    }
    fn install_update(&mut self) {
        self.keep_game_settings();
        self.up.restart(self.host);
    }

    // ---- the page around the tabs ----

    fn footer(&mut self, ui: &mut Ui, r: Rect) {
        let p = ui.colors();
        ui.divider(24.0, r.y, W - 48.0);
        let about = self.tab == T_ABOUT;
        let text_w = if about { W - 48.0 } else { W - 48.0 - 260.0 - 16.0 };
        let busy = self.job.as_ref().filter(|j| appkit::sys::ticks() - j.since >= 60).map(|j| j.what.as_str());
        let line = busy.unwrap_or(&self.status);
        let h = ui.c.wrapped(line, Font::Body, text_w).1;
        let at = rect(24.0, r.y + 1.0, text_w, FOOT_H - 1.0);
        if h <= 42.0 {
            ui.text(line, at.v_center(text_w, h + 1.0), Font::Body, p.text2, WRAP);
        } else {
            ui.text_cut(line, at, Font::Body, p.text2, LEFT);
        }
        if about {
            return;
        }
        let y = r.y + 14.0;
        let label = if self.dirty { "Apply \u{2022}" } else { "Apply" };
        if ui.button(ID_APPLY, rect(W - 284.0, y, 104.0, 32.0), label, Kind::Normal) {
            self.apply(After::Stay);
        }
        ui.tip("Saves your settings and puts the mods in the game.");
        if ui.button(ID_PLAY, rect(W - 172.0, y, 148.0, 32.0), "Apply and play", Kind::Primary) {
            self.apply(After::Play);
        }
    }
    fn name_panel(&mut self, ui: &mut Ui) {
        let Some(mut n) = self.naming.take() else { return };
        let p = ui.colors();
        let (mut go, mut close) = (false, false);
        ui.panel(ID_NAME, 360.0, 196.0, |ui, b| {
            let title = if n.rename { "Rename preset" } else { "Save as preset" };
            ui.text(title, rect(b.x + 24.0, b.y + 16.0, 312.0, 24.0), Font::Heading, p.text, LEFT);
            let t = TextBox { hint: "Preset name", max: 32, ..Default::default() };
            match ui.text_box(ID_NAME + 1, rect(b.x + 24.0, b.y + 56.0, 312.0, 32.0), &mut n.name, t) {
                Some(TextEvent::Enter) => go = true,
                Some(TextEvent::Changed) => n.error = "",
                None => {}
            }
            ui.text(n.error, rect(b.x + 24.0, b.y + 92.0, 312.0, 36.0), Font::Small, p.danger, WRAP);
            let b2 = rect(b.x + 136.0, b.y + 140.0, 96.0, 32.0);
            go |= ui.button(ID_NAME + 2, b2, if n.rename { "Rename" } else { "Save" }, Kind::Primary);
            close = ui.button(ID_NAME + 3, b2.moved(104.0, 0.0), "Cancel", Kind::Normal);
        });
        if go {
            match self.take_name(&n) {
                Ok(()) => close = true,
                Err(why) => n.error = why,
            }
        }
        if close { self.host.repaint() } else { self.naming = Some(n) }
    }
}

impl App for Main {
    /// For the tests: 0 the tab, plus 10 while something is under way; 1 the row of the mods list; 2 unsaved changes.
    fn query(&mut self, _: &Ui, what: usize) -> Option<isize> {
        let busy = self.busy() || self.is_looking || !self.ready;
        [self.tab + 10 * usize::from(busy), self.row.map_or(0, |r| r + 1), self.dirty.into()]
            .get(what)
            .map(|&v| v as isize)
    }
    fn frame(&mut self, ui: &mut Ui) {
        if !self.drops
            && let Some(w) = self.owner()
        {
            self.drops = true;
            accept_drops(w);
        }
        let p = ui.colors();
        ui.block_page(self.naming.is_some());
        let b = ui.bounds();
        let dot = self.up.news().is_some().then_some(T_ABOUT);
        if let Some(t) = ui.tabs(ID_TABS, rect(12.0, 0.0, W - 24.0, TABS_H), &TABS, self.tab, dot) {
            self.tab = t;
            ui.scroll_to(ID_PAGE, 0.0);
            self.refresh();
        }
        ui.divider(0.0, TABS_H - 1.0, W);
        if !self.ready {
            let text = rect(24.0, TABS_H, W - 48.0, b.h - TABS_H);
            return ui.text("Looking for the game\u{2026}", text, Font::Body, p.text2, CENTER);
        }
        // Work under way: a click does nothing, and after a moment the controls turn gray.
        let slow = self.job.as_ref().is_some_and(|j| appkit::sys::ticks() - j.since >= 60);
        let on = !if ui.painting() { slow } else { self.busy() };
        let view = rect(0.0, TABS_H, W, b.h - TABS_H - FOOT_H);
        ui.enabled(on, |ui| {
            ui.scroll(ID_PAGE, view, |ui, v| {
                let v = rect(v.x, v.y, v.w, v.h.max(PAGE_H));
                match self.tab {
                    T_SETUP => self.setup_page(ui, v),
                    T_MODS => self.mods_page(ui, v),
                    T_SETTINGS => self.settings_page(ui, v),
                    T_TOOLS => self.tools_page(ui, v),
                    T_OPTIONS => self.options_page(ui, v),
                    _ => self.about_page(ui, v),
                }
                PAGE_H
            });
            self.footer(ui, rect(0.0, b.h - FOOT_H, W, FOOT_H));
        });
        ui.block_page(false);
        self.name_panel(ui);
        self.save();
    }

    fn event(&mut self, host: &'static Host, event: Event) {
        match event {
            Event::Posted(DONE, _) => {
                if let Some(j) = self.job.take() {
                    (j.then)(self);
                    if self.job.is_none() {
                        self.refresh();
                    }
                }
                host.repaint();
            }
            Event::Posted(LOOKED, _) => self.looked(),
            Event::Posted(CACHE_MOVED, _) => {
                self.is_moving = false;
                let r = self.moving.lock().unwrap().take();
                let none = || (false, Err("The shader cache could not be moved.".into()));
                self.cache_moved(r.unwrap_or_else(none));
            }
            Event::Posted(START, _) => self.ask_game(),
            Event::Posted(update::CHANGED, _) if self.up.changed(host) => {
                if self.busy() || self.is_moving {
                    self.tell("The update is ready: install it on the About tab when Materia is done.");
                } else {
                    match self.ask_unsaved("Save your changes before updating?") {
                        Some(true) => self.apply(After::Update),
                        Some(false) => self.install_update(),
                        None => self.tell("The update is ready: install it on the About tab."),
                    }
                }
            }
            Event::Timer(BUSY_TIMER) => {
                host.timer(BUSY_TIMER, 0, 0);
                host.repaint();
            }
            Event::Activated if !self.busy() => self.refresh(),
            Event::Message { msg: WM_DROPFILES, wp, .. } => {
                let paths = dropped(HDROP(wp as *mut _));
                if self.ready && !self.busy() && self.naming.is_none() {
                    self.tab = T_MODS;
                    self.add_downloads(paths);
                }
            }
            Event::SecondStart => host.show(),
            Event::Escape if self.naming.is_some() => {
                self.naming = None;
                host.repaint();
            }
            Event::Close => self.close(),
            Event::Exit if self.ready && !self.gone => {
                self.core.hashes.borrow_mut().save();
                self.keep_game_settings();
                self.save();
            }
            _ => {}
        }
    }
}

/// Files dropped on the window; also from Explorer when Materia runs as administrator.
fn accept_drops(w: HWND) {
    const WM_COPYGLOBALDATA: u32 = 0x49;
    // SAFETY: our own window; plain numbers.
    unsafe {
        for m in [WM_DROPFILES, WM_COPYDATA, WM_COPYGLOBALDATA] {
            _ = ChangeWindowMessageFilterEx(w, m, MSGFLT_ALLOW, None);
        }
        DragAcceptFiles(w, true);
    }
}
fn dropped(d: HDROP) -> Vec<String> {
    let mut out = Vec::new();
    // SAFETY: the handle came with the message and is ours until DragFinish.
    unsafe {
        for i in 0..DragQueryFileW(d, u32::MAX, None) {
            let mut b = vec![0u16; DragQueryFileW(d, i, None) as usize + 1];
            DragQueryFileW(d, i, Some(&mut b));
            out.push(appkit::sys::from_wide(&b));
        }
        DragFinish(d);
    }
    out
}
