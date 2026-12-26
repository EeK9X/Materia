//! What the window shows and what happens when the user changes something, the same in ReShade's overlay and in
//! Materia's own menu.
//!
//! * Options the engine picks up while running are set at once, at console priority, like the CVar files. "Game default"
//!   puts back the value from before the loader first set it.
//! * Every option is saved the way Materia saves it, so Materia shows the choice and the next start uses it.
//! * ReShade.ini is never written while the game runs, and the DLSS model stays in Materia (Luma owns it).

use super::gui::{Change, Changes, MOVED, PICKED, Page as PageRows, RELEASED, Row, SWITCHED, View};
use super::save;
use crate::config::{FOV_MAX, FOV_MIN, config, ini};
use crate::options::{self, OPTS, Opt, PR_RECOMMENDED, PR_VANILLA, Page, Tgt};
use crate::safety::{Part, is_off, spawn};
use crate::stack::{Stack, mods};
use crate::win::lock;
use crate::{cvars, fov};
use std::ffi::{CStr, CString, c_char, c_int};
use std::ptr;
use std::sync::{Condvar, Mutex, OnceLock};

/// Options the engine picks up while running. The others apply at the next start: LOD distances are cached per mesh,
/// foliage has cull distances of its own, sampler states are made once, and the streaming pool gets its size at startup.
pub const LIVE_KEYS: [&str; 28] = [
    "Upscale",
    "ResScale",
    "FrameCap",
    "VSync",
    "ThreadLag",
    "GTSync",
    "Sharpen",
    "MotionBlur",
    "ChromAb",
    "Vignette",
    "Grain",
    "DoF",
    "LensFlare",
    "Bloom",
    "TAASamples",
    "Shadows",
    "ShadowDist",
    "ShadowDetail",
    "ShadowFar",
    "ViewDist",
    "CharLOD",
    "SSS",
    "VolFog",
    "TexBoost",
    "TempMem",
    "Streaming",
    "Precache",
    "Background",
];

pub const PAGES: [(Page, &CStr); 4] = [
    (Page::Display, c"Display"),
    (Page::Image, c"Image"),
    (Page::Quality, c"Quality"),
    (Page::Performance, c"Performance"),
];

/// The graphics mode Materia set up, else the closest one to how the game was started.
pub fn mode_mask() -> u8 {
    let id = ini().text("Configurator", "Stack", "");
    if let Some(stack) = options::STACKS.iter().find(|s| s.id.eq_ignore_ascii_case(&id)) {
        return stack.mask;
    }
    match config().stack {
        Stack::Dx11 => options::M_DX11,
        Stack::Dx12 if mods().d3d12 => options::M_DX12,
        Stack::Dx12 => options::M_DX12N,
        Stack::Untouched => options::M_OFF,
    }
}

/// CVar options and the FOV. Not the resolution: the game's own menu does that one.
pub fn shows(option: &Opt, mask: u8) -> bool {
    option.modes & mask != 0 && (option.key == "FOV" || option.tgt == Tgt::Run && option.key != "Resolution")
}

pub fn is_live(option: &Opt, mask: u8) -> bool {
    match option.key {
        "FOV" => fov::is_hooked(),
        "Vignette" => mask & options::LUMA == 0, // Luma reads its own from Luma.toml at the start
        key => LIVE_KEYS.contains(&key),
    }
}

/// The largest custom scale: Luma's DLSS takes 33 to 67%, or 100.
fn largest_scale(option: &Opt) -> i32 {
    if option.key == "Upscale" { 67 } else { 100 }
}

/// The stored choice as Materia reads it: the label, its first words, or a number; else the preset's choice.
pub fn stored_choice(option: &Opt, stored: &str, preset: usize) -> usize {
    fn stem(label: &str) -> &str {
        let label = label.strip_prefix("DLSS ").unwrap_or(label);
        label.split(" (").next().unwrap_or(label)
    }
    let find = |same: &dyn Fn(&str) -> bool| option.ch.iter().position(|c| same(c.label));
    let preset = option.pre.get(preset).copied().unwrap_or(0);
    if stored.is_empty() {
        return preset;
    }
    find(&|label| label.eq_ignore_ascii_case(stored))
        .or_else(|| find(&|label| stem(label).eq_ignore_ascii_case(stem(stored))))
        .or_else(|| stored.parse().ok().filter(|&n| n < option.ch.len()))
        .unwrap_or(preset)
}

/// What the window knows about the settings.
pub struct Window {
    pub mask: u8,
    /// The choice of each option in `OPTS`, as saved.
    pub picked: Vec<usize>,
    /// The custom render scale in percent.
    pub scale: i32,
    /// The last problem, or empty.
    pub note: String,
}

const DEFAULT_SCALE: i32 = 67;
static WINDOW: Mutex<Window> =
    Mutex::new(Window { mask: 0, picked: Vec::new(), scale: DEFAULT_SCALE, note: String::new() });

impl Window {
    /// The choices as saved now.
    pub fn load() -> Self {
        let ini = ini();
        let text = |key: &str| ini.text("Configurator", key, "");
        let preset = if text("Preset").eq_ignore_ascii_case("Vanilla") { PR_VANILLA } else { PR_RECOMMENDED };
        let scale = ini.int("Configurator", "RenderScale", DEFAULT_SCALE);
        Self {
            mask: mode_mask(),
            picked: OPTS.iter().map(|o| stored_choice(o, &text(o.key), preset)).collect(),
            scale: if (33..=100).contains(&scale) { scale } else { DEFAULT_SCALE },
            note: String::new(),
        }
    }

    fn row(&self, id: usize, option: &Opt, texts: &Texts) -> Row {
        let mut row = Row {
            id: id as c_int,
            label: texts.label.as_ptr(),
            help: texts.help.as_ptr(),
            choices: ptr::null(),
            choice_count: 0,
            chosen: 0,
            has_slider: 1,
            value: 0,
            min: 0,
            max: 0,
        };
        if option.key == "FOV" {
            row.chosen = fov::is_live().into();
            (row.value, row.min, row.max) = (fov::value().round() as c_int, FOV_MIN as c_int, FOV_MAX as c_int);
        } else {
            let chosen = self.picked.get(id).copied().filter(|&c| c < option.ch.len()).unwrap_or(0);
            row.choices = texts.choice_pointers.0.as_ptr();
            row.choice_count = texts.choice_pointers.0.len() as c_int;
            row.chosen = chosen as c_int;
            row.has_slider = option.ch.get(chosen).is_some_and(|c| c.lines.contains("{SCALE}")).into();
            row.max = largest_scale(option);
            (row.value, row.min) = (self.scale.min(row.max), 33);
        }
        row
    }

    /// Takes over a change from the window. A change that has to be saved comes back as a job.
    pub fn change(&mut self, change: Change) -> Option<Job> {
        let id = usize::try_from(change.row).ok()?;
        let option = OPTS.get(id)?;
        if option.key == "FOV" {
            // The window's FOV is the user's own value from here on, as with the Down / Up keys.
            match change.kind {
                SWITCHED => {
                    if change.value != 0 {
                        fov::set_manual(fov::value());
                    }
                    fov::set_live(change.value != 0);
                }
                MOVED => fov::set_manual(change.value as f32), // at once while dragging: it is only a number
                _ => {}
            }
            return (change.kind != MOVED).then_some(Job::Fov);
        }
        match change.kind {
            PICKED => {
                let choice = usize::try_from(change.value).ok().filter(|&c| c < option.ch.len())?;
                *self.picked.get_mut(id)? = choice;
                if option.ch[choice].lines.contains("{SCALE}") {
                    self.scale = self.scale.min(largest_scale(option));
                }
            }
            MOVED | RELEASED => self.scale = change.value.clamp(33, largest_scale(option)),
            _ => {}
        }
        let choice = self.picked.get(id).copied()?;
        let live = is_live(option, self.mask);
        (change.kind != MOVED).then_some(Job::Option { id, choice, scale: self.scale, live })
    }
}

/// An option's texts for the window.
struct Texts {
    label: CString,
    help: CString,
    #[allow(dead_code)] // owns what `choice_pointers` points to
    choices: Vec<CString>,
    choice_pointers: Pointers,
}
struct Pointers(Vec<*const c_char>);
// SAFETY: they point into `Texts::choices` beside them, which never changes.
unsafe impl Send for Pointers {}
// SAFETY: as above.
unsafe impl Sync for Pointers {}

/// The texts of every option, without what only makes sense in Materia: "(Luma)" and "(advanced)" (the window shows its
/// own mode only) and "(box below)" (the slider here).
fn texts() -> &'static [Texts] {
    static TEXTS: OnceLock<Vec<Texts>> = OnceLock::new();
    TEXTS.get_or_init(|| {
        let of = |option: &Opt| {
            let choices: Vec<_> = option.ch.iter().map(|c| c_text(cut(c.label, " (box below)"))).collect();
            let choice_pointers = Pointers(choices.iter().map(|c| c.as_ptr()).collect());
            Texts { label: c_text(cut(option.label, " (")), help: c_text(option.help), choices, choice_pointers }
        };
        OPTS.iter().map(of).collect()
    })
}

fn cut<'a>(text: &'a str, from: &str) -> &'a str {
    text.split(from).next().unwrap_or(text)
}

fn c_text(text: &str) -> CString {
    CString::new(text).unwrap_or_default()
}

/// Shows the window with `draw`, which gets the contents and fills in what the user changed. `pages`: which of `PAGES`.
pub fn show<R>(pages: &[(Page, &CStr)], draw: impl FnOnce(&View, &mut Changes) -> R) -> R {
    let mut window = lock(&WINDOW);
    let mask = window.mask;
    let status = match cvars::render_percent() {
        0 => None,
        percent if percent > 0 => Some(c_text(&format!("Rendering: {percent}%"))),
        _ => Some(c"Rendering: dynamic (game default)".into()),
    };
    let note = Some(c_text(&window.note)).filter(|n| !n.is_empty());
    let rows: Vec<(Vec<Row>, usize)> = pages
        .iter()
        .map(|(page, _)| {
            let shown = || {
                let options = OPTS.iter().zip(texts()).enumerate();
                options.filter(|(_, (o, _))| o.page == *page && shows(o, mask))
            };
            let live = |yes: bool| shown().filter(move |(_, (o, _))| is_live(o, mask) == yes);
            let row = |(id, (option, texts))| window.row(id, option, texts);
            (live(true).chain(live(false)).map(row).collect(), live(true).count())
        })
        .collect();
    let pages: Vec<PageRows> = pages
        .iter()
        .zip(&rows)
        .map(|((_, name), (rows, live))| PageRows {
            name: name.as_ptr(),
            rows: rows.as_ptr(),
            live_count: *live as c_int,
            count: rows.len() as c_int,
        })
        .collect();
    let view = View {
        status: status.as_ref().map_or(ptr::null(), |t| t.as_ptr()),
        note: note.as_ref().map_or(ptr::null(), |t| t.as_ptr()),
        pages: pages.as_ptr(),
        page_count: pages.len() as c_int,
    };
    let mut changes = Changes::default();
    let result = draw(&view, &mut changes);
    for change in changes.list.into_iter().take(changes.count.max(0) as usize) {
        if let Some(job) = window.change(change) {
            post(job);
        }
    }
    result
}

/// Something to save. This is done on a thread of its own: CVar changes and file writes stay off the frame.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Job {
    Fov,
    Option { id: usize, choice: usize, scale: i32, live: bool },
}

impl Job {
    fn same_setting(self, other: Self) -> bool {
        match (self, other) {
            (Self::Fov, Self::Fov) => true,
            (Self::Option { id: a, .. }, Self::Option { id: b, .. }) => a == b,
            _ => false,
        }
    }

    pub fn run(self) {
        let note = match self {
            Self::Fov => save::commit_fov(),
            Self::Option { id, choice, scale, live } => {
                let Some(option) = OPTS.get(id) else { return };
                let Some(choice) = option.ch.get(choice) else { return };
                save::commit(option, choice, scale, live, config().stack)
            }
        };
        lock(&WINDOW).note = note;
    }
}

static JOBS: Mutex<Vec<Job>> = Mutex::new(Vec::new());
static POSTED: Condvar = Condvar::new();

/// A newer change of the same setting takes the place of one that still waits.
fn queue(jobs: &mut Vec<Job>, job: Job) {
    jobs.retain(|waiting| !waiting.same_setting(job));
    jobs.push(job);
}

fn post(job: Job) {
    queue(&mut lock(&JOBS), job);
    POSTED.notify_one();
}

fn save_changes() {
    loop {
        let job = {
            let waiting = POSTED.wait_while(lock(&JOBS), |jobs| jobs.is_empty());
            waiting.unwrap_or_else(|poisoned| poisoned.into_inner()).remove(0)
        };
        job.run();
    }
}

/// Reads the saved choices, and starts the thread that saves changes the first time. False: there is none, so the
/// window can't work.
pub fn start() -> bool {
    static STARTED: OnceLock<bool> = OnceLock::new();
    *lock(&WINDOW) = Window::load();
    *STARTED.get_or_init(|| spawn(Part::Window, save_changes)) && !is_off(Part::Window)
}

#[cfg(test)]
pub mod testing {
    use super::*;

    pub fn note() -> String {
        lock(&WINDOW).note.clone()
    }

    #[test]
    fn newer_changes_replace_waiting_ones() {
        let pick = |id, choice| Job::Option { id, choice, scale: 67, live: true };
        let mut jobs = Vec::new();
        for job in [pick(1, 0), Job::Fov, pick(2, 0), pick(1, 3), Job::Fov] {
            queue(&mut jobs, job);
        }
        assert_eq!(jobs, [pick(2, 0), pick(1, 3), Job::Fov]);
    }
}
