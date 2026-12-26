//! CVar payload: the ff7_cvars files, applied at console priority once the engine is up, held for a while, and changed
//! live by the Materia window. The render scale is guarded for the whole session.

use crate::config::{config, folder, leading_number};
use crate::image::{image, peek};
use crate::stack::Stack;
use crate::win::{G, Ptr, W, file_exists, lock, read_file, sleep, wide};
use crate::{game, logln};
use std::fmt;
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicBool, AtomicI32, AtomicUsize, Ordering};
use std::sync::{Condvar, Mutex};
use std::time::Duration;
use windows::core::PCWSTR;

// Virtual methods of the engine's console objects (UE4.18).
const FIND: usize = 0x90; // IConsoleManager::FindConsoleVariable
pub const SET: usize = 0x60; // IConsoleVariable::Set
const GET_FLOAT: usize = 0x70; // IConsoleVariable::GetFloat

// Who set a CVar last: the top byte of its flags (ECVF_SetBy...).
pub const SET_BY_MASK: u32 = 0xFF00_0000;
pub const SET_BY_SCALABILITY: u32 = 0x0100_0000;
pub const SET_BY_CODE: u32 = 0x0800_0000;
pub const SET_BY_CONSOLE: u32 = 0x0900_0000;

const MAX_ENTRIES: usize = 512;

/// A NUL-terminated UTF-16 text for the engine.
#[derive(Clone, PartialEq, Eq)]
pub struct Text(Vec<u16>);

impl Text {
    pub fn new(text: &str) -> Self {
        Self(wide(text))
    }
    fn same_name(&self, other: &Self) -> bool {
        let lower = |c: &u16| u8::try_from(*c).map_or(*c, |b| b.to_ascii_lowercase().into());
        self.0.iter().map(lower).eq(other.0.iter().map(lower))
    }
}

impl fmt::Display for Text {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        W(&self.0).fmt(f)
    }
}

impl fmt::Debug for Text {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        fmt::Display::fmt(self, f)
    }
}

/// One CVar the loader sets.
#[derive(Clone, Debug)]
pub struct Entry {
    pub name: Text,
    pub value: Text,
    /// The value as a number; `None` for a text value.
    pub number: Option<f64>,
    /// Set once, not held.
    pub once: bool,
    pub applied: bool,
    /// The value before the loader first set it (numeric CVars), so the Materia window can put "Game default" back.
    pub original: Option<f32>,
}

/// What the loader sets, and where it came from (for the log).
#[derive(Clone, Debug, Default)]
pub struct Payload {
    pub entries: Vec<Entry>,
    pub sources: String,
}

/// Shared by the payload thread and the Materia window. The hooks never take this lock.
static PAYLOAD: Mutex<Payload> = Mutex::new(Payload { entries: Vec::new(), sources: String::new() });

impl Payload {
    pub fn find(&mut self, name: &Text) -> Option<&mut Entry> {
        self.entries.iter_mut().find(|e| e.name.same_name(name))
    }

    /// Adds a CVar; a later one with the same name replaces the value.
    fn put(&mut self, name: Text, value: &str, once: bool) {
        let number =
            leading_number(value).filter(|(_, rest)| rest.trim_matches([' ', '\t']).is_empty()).map(|(n, _)| n);
        let value = Text::new(value);
        if let Some(entry) = self.find(&name) {
            (entry.value, entry.number, entry.once) = (value, number, once);
        } else if self.entries.len() < MAX_ENTRIES {
            self.entries.push(Entry { name, value, number, once, applied: false, original: None });
        }
    }

    /// Reads a file's lines and returns how many CVars they set.
    fn add(&mut self, text: &str) -> usize {
        let lines = parse(text);
        let count = lines.len();
        for line in lines {
            self.put(Text::new(line.name), line.value, line.once);
        }
        count
    }

    fn note(&mut self, source: fmt::Arguments<'_>) {
        if !self.sources.is_empty() {
            self.sources.push_str(", ");
        }
        self.sources.push_str(&source.to_string());
    }

    /// Adds a file; `None` when it doesn't exist.
    fn add_file(&mut self, tag: &str, path: &Path) -> Option<usize> {
        let count = self.add(&decode(&read_file(path)?));
        let name = path.file_name().unwrap_or_default().to_string_lossy();
        self.note(format_args!("{tag} {name} ({count})"));
        Some(count)
    }
}

/// Text of a file in UTF-8 (with or without BOM) or UTF-16 (Notepad's "Unicode").
pub fn decode(bytes: &[u8]) -> String {
    let utf16 = |from: fn([u8; 2]) -> u16, rest: &[u8]| {
        String::from_utf16_lossy(&rest.as_chunks().0.iter().copied().map(from).collect::<Vec<_>>())
    };
    match bytes {
        [0xFF, 0xFE, rest @ ..] => utf16(u16::from_le_bytes, rest),
        [0xFE, 0xFF, rest @ ..] => utf16(u16::from_be_bytes, rest),
        [0xEF, 0xBB, 0xBF, rest @ ..] => String::from_utf8_lossy(rest).into_owned(),
        _ => String::from_utf8_lossy(bytes).into_owned(),
    }
}

#[derive(Debug, PartialEq, Eq)]
pub struct Line<'a> {
    pub name: &'a str,
    pub value: &'a str,
    pub once: bool,
}

/// Reads "name value", "name=value" and "once: name value" lines. ';', '#', '//' and '[' start comment lines; " ;",
/// " #" and " //" start inline comments.
pub fn parse(text: &str) -> Vec<Line<'_>> {
    const BLANK: [char; 2] = [' ', '\t'];
    let comment = |rest: &str| rest.starts_with([';', '#']) || rest.starts_with("//");
    text.split(['\r', '\n'])
        .filter_map(|line| {
            let line = line.trim_start_matches(BLANK);
            if comment(line) || line.starts_with('[') {
                return None;
            }
            let inline = line.match_indices(BLANK).map(|(i, _)| i + 1).find(|&i| comment(&line[i..]));
            let mut line = line[..inline.unwrap_or(line.len())].trim_end_matches(BLANK);
            let once = line.len() > 5 && line.as_bytes()[..5].eq_ignore_ascii_case(b"once:");
            if once {
                line = line[5..].trim_start_matches(BLANK);
            }
            let (name, value) = line.split_at(line.find([' ', '\t', '='])?);
            let value = value.trim_start_matches([' ', '\t', '=']);
            let value = value.strip_prefix('"').and_then(|v| v.strip_suffix('"')).unwrap_or(value);
            (!name.is_empty() && !value.is_empty()).then_some(Line { name, value, once })
        })
        .collect()
}

/// The CVar file of a stack: what Materia writes on Apply, and the Materia window changes.
pub fn payload_path(stack: Stack) -> PathBuf {
    folder().join(match stack {
        Stack::Untouched => format!("{}.txt", game::CVAR_BASE),
        Stack::Dx11 => format!("{}_dx11.txt", game::CVAR_BASE),
        Stack::Dx12 => format!("{}_dx12.txt", game::CVAR_BASE),
    })
}

/// The test profile's file; while it exists, the other CVar files are ignored at the start.
fn test_profile_path() -> PathBuf {
    folder().join(format!("{}_test.txt", game::CVAR_BASE))
}

pub fn test_profile_on() -> bool {
    file_exists(&test_profile_path())
}

/// The payload for a stack: <base>_test.txt alone when it is there. Otherwise the first that exists of the stack's
/// file, <base>.txt here, <base>.txt in Documents, and the built-in one; then <base>_user.txt on top.
fn load(stack: Stack) -> Payload {
    let mut p = Payload::default();
    if p.add_file("TEST", &test_profile_path()).is_some_and(|count| count > 0) {
        return p;
    }
    let mut base = stack != Stack::Untouched && p.add_file("stack", &payload_path(stack)).is_some();
    base = base || p.add_file("base", &payload_path(Stack::Untouched)).is_some();
    base = base || documents_file().is_some_and(|path| p.add_file("base", &path).is_some());
    if !base {
        let (extra, name) = match stack {
            Stack::Dx11 => (game::BUILTIN_DX11, "DX11"),
            _ => (game::BUILTIN_DX12, "DX12/native"),
        };
        let count = p.add(game::BUILTIN_COMMON) + p.add(extra);
        p.note(format_args!("built-in {name} defaults ({count})"));
    }
    p.add_file("user", &folder().join(format!("{}_user.txt", game::CVAR_BASE)));
    p
}

/// What a stack without its own file runs on, for the menu to start that file from. Marked as Materia's.
pub fn base_text(stack: Stack) -> String {
    let files = [Some(payload_path(Stack::Untouched)), documents_file()];
    let text = files.iter().flatten().find_map(|p| std::fs::read(p).ok()).map_or_else(
        || {
            let extra = if stack == Stack::Dx11 { game::BUILTIN_DX11 } else { game::BUILTIN_DX12 };
            format!("{}{extra}", game::BUILTIN_COMMON)
        },
        |bytes| decode(&bytes),
    );
    format!("; Generated by Materia\r\n{text}")
}

/// Materia resolves a moved Documents folder and writes next to the DLL instead.
fn documents_file() -> Option<PathBuf> {
    let mut path = PathBuf::from(std::env::var_os("USERPROFILE").filter(|v| !v.is_empty())?);
    path.extend(["Documents", "My Games", game::DOCS_FOLDER, "Saved", "Config", "WindowsNoEditor"]);
    path.push(format!("{}.txt", game::CVAR_BASE));
    Some(path)
}

/// Address of the engine's IConsoleManager* global; 0: not found.
static MANAGER: AtomicUsize = AtomicUsize::new(0);

pub fn set_manager(global: Option<usize>) {
    MANAGER.store(global.unwrap_or(0), Ordering::Relaxed);
}

/// The engine's console manager.
#[derive(Clone, Copy)]
pub struct Manager(Ptr);

impl Manager {
    /// `None` until the engine has made it.
    pub fn get() -> Option<Self> {
        let global = Some(MANAGER.load(Ordering::Relaxed)).filter(|&at| at != 0)?;
        let manager = peek::<usize>(global)? as Ptr;
        image().is_object(manager, FIND).then_some(Self(manager))
    }

    /// The CVar with this name; `None` when this build doesn't have it.
    pub fn find(self, name: &Text) -> Option<CVar> {
        // SAFETY: the text ends with a NUL.
        unsafe { self.find_at(PCWSTR(name.0.as_ptr())) }
    }

    /// # Safety
    /// The name must end with a NUL.
    pub unsafe fn find_at(self, name: PCWSTR) -> Option<CVar> {
        type Find = unsafe extern "C-unwind" fn(Ptr, PCWSTR, u8) -> Ptr;
        let find = image().method(self.0, FIND)?;
        // SAFETY: a live console manager (its vtable and this method were just checked) and a NUL-terminated name.
        let cvar = unsafe { std::mem::transmute::<usize, Find>(find)(self.0, name, 0) };
        (!cvar.is_null()).then_some(CVar(cvar))
    }

    fn number(self, name: &Text, default: f32) -> f32 {
        self.find(name).and_then(CVar::read).unwrap_or(default)
    }
}

#[derive(Clone, Copy)]
pub struct CVar(Ptr);

impl CVar {
    pub fn address(self) -> Ptr {
        self.0
    }

    /// Sets the value as if typed into the console; false when this isn't a CVar.
    pub fn set(self, value: &Text) -> bool {
        type Set = unsafe extern "C-unwind" fn(Ptr, PCWSTR, u32);
        let Some(set) = image().method(self.0, SET) else { return false };
        // SAFETY: a live CVar (checked) and a NUL-terminated value, which the engine copies.
        unsafe { std::mem::transmute::<usize, Set>(set)(self.0, PCWSTR(value.0.as_ptr()), SET_BY_CONSOLE) };
        true
    }

    pub fn read(self) -> Option<f32> {
        type GetFloat = unsafe extern "C-unwind" fn(Ptr) -> f32;
        let get = image().method(self.0, GET_FLOAT)?;
        // SAFETY: a live CVar (checked).
        Some(unsafe { std::mem::transmute::<usize, GetFloat>(get)(self.0) })
    }
}

fn close_enough(live: f64, want: f64) -> bool {
    (live - want).abs() <= want.abs() * 1e-4 + 1e-4
}

/// Sets option lines now and holds them like the payload. `all` names every CVar the option can write: the ones that
/// are not in `lines` get the value they had before the loader first set them. False: the game isn't ready.
pub fn apply_live(all: &[String], lines: &[(String, String)]) -> bool {
    let Some(manager) = Manager::get() else { return false };
    let mut payload = lock(&PAYLOAD);
    for name in all.iter().filter(|a| !lines.iter().any(|(n, _)| n.eq_ignore_ascii_case(a))) {
        let Some(entry) = payload.find(&Text::new(name)) else { continue };
        if let Some(original) = entry.original {
            entry.value = Text::new(&G(original.into()).to_string());
            entry.number = Some(original.into());
            if let Some(cvar) = manager.find(&entry.name) {
                cvar.set(&entry.value);
            }
            logln!("window: {} = {} (original)", entry.name, entry.value);
        } else {
            logln!("window: {} keeps {} (original value unknown)", entry.name, entry.value);
        }
    }
    for (name, value) in lines {
        let name = Text::new(name);
        let cvar = manager.find(&name);
        let is_new = payload.find(&name).is_none();
        let before = cvar.and_then(CVar::read);
        payload.put(name.clone(), value, false);
        let Some(entry) = payload.find(&name) else { continue };
        if is_new && entry.number.is_some() {
            entry.original = before;
        }
        entry.applied = cvar.is_some_and(|c| c.set(&entry.value));
        logln!("window: {name} = {value}{}", if entry.applied { "" } else { "  (no such CVar)" });
    }
    true
}

/// The render scale in percent for the Materia window; 0 = unknown yet, -1 = dynamic.
static RENDER_PERCENT: AtomicI32 = AtomicI32::new(0);
static GUARD_ON: AtomicBool = AtomicBool::new(false);
/// True: restart dynamic resolution now.
static KICK: Mutex<bool> = Mutex::new(false);
static KICKED: Condvar = Condvar::new();

pub fn render_percent() -> i32 {
    RENDER_PERCENT.load(Ordering::Relaxed)
}

/// After a live change to a fixed scale: switches dynamic resolution off, and the render guard switches it on again at
/// the new scale a moment later. The engine takes over new bounds at once only when the mode changes between ticks.
pub fn restart_dynamic_resolution() {
    if !GUARD_ON.load(Ordering::Relaxed) {
        return;
    }
    if let Some(manager) = Manager::get() {
        {
            let _payload = lock(&PAYLOAD);
            if let Some(cvar) = manager.find(&Text::new("r.DynamicRes.OperationMode")) {
                cvar.set(&Text::new("0"));
            }
        }
        *lock(&KICK) = true;
        KICKED.notify_one();
    }
}

/// Waits a second, or until `restart_dynamic_resolution`; true for that.
fn wait_for_kick() -> bool {
    let waited = KICKED.wait_timeout_while(lock(&KICK), Duration::from_secs(1), |kick| !*kick);
    let (mut kick, _) = waited.unwrap_or_else(|poisoned| poisoned.into_inner());
    std::mem::take(&mut *kick)
}

/// Render scale guard, for the whole session. The game writes r.ScreenPercentage itself, and it multiplies with the
/// dynamic resolution fraction, so a fixed scale could end up far below what Materia set. Every second the render CVars
/// the loader set are read back; a value the game changed is logged and set back.
fn guard_render_scale() {
    let guarded @ [screen, mode, min, max] = &[
        "r.ScreenPercentage",
        "r.DynamicRes.OperationMode",
        "r.DynamicRes.MinScreenPercentage",
        "r.DynamicRes.MaxScreenPercentage",
    ]
    .map(Text::new);
    let mut logs = 0;
    let mut last_screen = None;
    GUARD_ON.store(true, Ordering::Relaxed);
    loop {
        let kick = wait_for_kick();
        if kick {
            sleep(150);
            logln!("render: restarting dynamic res at the new scale");
        }
        let Some(manager) = Manager::get() else { continue };
        for e in lock(&PAYLOAD).entries.iter().filter(|e| e.applied && guarded.iter().any(|g| g.same_name(&e.name))) {
            let Some(want) = e.number else { continue };
            let Some(cvar) = manager.find(&e.name) else { continue };
            let Some(live) = cvar.read().map(f64::from).filter(|&live| !close_enough(live, want)) else { continue };
            if !kick && logs < 40 {
                logs += 1;
                logln!("render: game changed {} to {}, set back to {}", e.name, G(live), e.value);
            }
            cvar.set(&e.value);
        }
        let (screen, mode) = (manager.number(screen, 100.0), manager.number(mode, 0.0));
        let (min, max) = (manager.number(min, 100.0), manager.number(max, 100.0));
        let percent = render_percent_of(screen, mode, min, max);
        RENDER_PERCENT.store(percent, Ordering::Relaxed);
        if last_screen != Some(screen) && logs < 40 {
            logs += 1;
            last_screen = Some(screen);
            let g = |v: f32| G(v.into());
            logln!(
                "render: r.ScreenPercentage {}, dynamic res mode {} ({}-{}%) -> {percent}%",
                g(screen),
                g(mode),
                g(min),
                g(max)
            );
        }
    }
}

fn render_percent_of(screen: f32, mode: f32, min: f32, max: f32) -> i32 {
    if mode < 0.5 {
        screen.round() as i32
    } else if (min - max).abs() < 0.5 {
        (min * screen / 100.0).round() as i32
    } else {
        -1
    }
}

/// Checks `ready` every 100 ms, up to `tries` times.
fn poll<T>(tries: u32, mut ready: impl FnMut() -> Option<T>) -> Option<T> {
    for _ in 0..tries {
        if let Some(result) = ready() {
            return Some(result);
        }
        sleep(100);
    }
    None
}

/// The payload's thread: waits for the engine, applies, holds, then guards the render scale.
pub fn run() {
    let loaded = load(config().stack);
    let (all, once) = (loaded.entries.len(), loaded.entries.iter().filter(|e| e.once).count());
    logln!("cvars: {all} entries ({} keep, {once} once) from {}", all - once, loaded.sources);
    if all == 0 {
        logln!("cvars: nothing to apply"); // the render guard still runs: the Materia window needs it
    }
    *lock(&PAYLOAD) = loaded;
    let Some(manager) = poll(6000, Manager::get) else {
        return logln!("cvars: console manager never initialized; payload not applied");
    };
    let gate = game::REGISTRY_GATE.map(Text::new);
    if poll(1200, || gate.iter().all(|name| manager.find(name).is_some()).then_some(())).is_none() {
        logln!("cvars: WARNING registry not populated after 2 min; applying anyway");
    }
    apply(manager);
    for second in 1..=config().reassert_seconds {
        sleep(1000);
        let Some(manager) = Manager::get() else { continue };
        for e in lock(&PAYLOAD).entries.iter_mut().filter(|e| !(e.once && e.applied)) {
            let set = manager.find(&e.name).is_some_and(|cvar| cvar.set(&e.value));
            if set && !e.applied {
                e.applied = true;
                logln!("  late apply (second {second}): {} = {}", e.name, e.value);
            }
        }
    }
    {
        let payload = lock(&PAYLOAD);
        let held = payload.entries.iter().filter(|e| e.applied).count();
        logln!("cvars: done, {held}/{} held at console priority", payload.entries.len());
    }
    guard_render_scale();
}

/// Sets every entry for the first time and reads it back.
fn apply(manager: Manager) {
    let (mut ok, mut missing, mut matches, mut mismatches, mut unread, mut texts) = (0, 0, 0, 0, 0, 0);
    for e in &mut lock(&PAYLOAD).entries {
        let once = if e.once { " once" } else { "" };
        let cvar = manager.find(&e.name);
        if e.number.is_some() {
            e.original = cvar.and_then(CVar::read);
        }
        let Some(cvar) = cvar.filter(|c| c.set(&e.value)) else {
            missing += 1;
            logln!("  [miss]{once} {} = {}  (no such CVar in this build)", e.name, e.value);
            continue;
        };
        e.applied = true;
        ok += 1;
        match (e.number, cvar.read()) {
            (None, _) => {
                texts += 1;
                logln!("  [ok  ]{once} {} = {}  (text value)", e.name, e.value);
            }
            (Some(want), Some(live)) => {
                let same = close_enough(live.into(), want);
                *(if same { &mut matches } else { &mut mismatches }) += 1;
                let verdict = if same { "match" } else { "MISMATCH" };
                logln!("  [ok  ]{once} {} = {}  -> live {}  [{verdict}]", e.name, e.value, G(live.into()));
            }
            (Some(_), None) => {
                unread += 1;
                logln!("  [ok  ]{once} {} = {}  -> (readback slot failed validation)", e.name, e.value);
            }
        }
    }
    logln!(
        "cvars: initial apply {ok} ok, {missing} missing | readback {matches} match, {mismatches} MISMATCH, {unread} \
         unread, {texts} text"
    );
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::tests::alone;

    fn value(payload: &mut Payload, name: &str) -> Option<String> {
        payload.find(&Text::new(name)).map(|e| e.value.to_string())
    }

    #[test]
    fn lines() {
        let line = |name, value, once| Line { name, value, once };
        let text = "r.VSync 0\r\n; comment\r\n\t t.MaxFPS=120 ; inline\nr.SetRes \"3840x2160f\"\ronce: r.Foo 1 // c\n[x]\n\n\
                    ONCE:r.Bar = 2\t#x\n# c\n// c\n/r.Odd 1\nr.NoValue\nr.Empty \"\"\n=1\nonce:\nr.A a;b\nr.Quote \"";
        assert_eq!(
            parse(text),
            [
                line("r.VSync", "0", false),
                line("t.MaxFPS", "120", false),
                line("r.SetRes", "3840x2160f", false),
                line("r.Foo", "1", true),
                line("r.Bar", "2", true),
                line("/r.Odd", "1", false),
                line("r.A", "a;b", false),
                line("r.Quote", "\"", false),
            ]
        );
    }

    #[test]
    fn numbers() {
        let number = |value: &str| {
            let mut p = Payload::default();
            p.put(Text::new("x"), value, false);
            p.entries[0].number
        };
        for (text, expected) in [("0", 0.0), ("0.40", 0.4), (".5", 0.5), ("-1.", -1.0), ("1e3", 1000.0), ("+2 ", 2.0)] {
            assert_eq!(number(text), Some(expected), "{text}");
        }
        for text in ["3840x2160f", "nan", "inf", "", "-", ".", "1e", "True", "0x10", "1 2"] {
            assert_eq!(number(text), None, "{text}");
        }
    }

    #[test]
    fn layers() {
        let _alone = alone();
        let write = |name: &str, bytes: &[u8]| std::fs::write(folder().join(name), bytes).unwrap();
        let delete = |name: &str| std::fs::remove_file(folder().join(name)).unwrap();
        let base = "\u{feff}r.VSync 0\r\n; comment\r\nt.MaxFPS=120 ; inline\r\nr.SetRes \"3840x2160f\"\r\nonce: r.Foo 1 // c\r\n[x]\r\n";
        write("ff7_cvars_dx11.txt", base.as_bytes());
        write("ff7_cvars_user.txt", b"T.MAXFPS 90\nr.Bar 2\n");
        let mut p = load(Stack::Dx11);
        assert_eq!(value(&mut p, "r.VSync").as_deref(), Some("0"), "BOM skipped, first line parsed");
        assert_eq!(value(&mut p, "t.MaxFPS").as_deref(), Some("90"), "the user's file is on top");
        let resolution = p.find(&Text::new("r.setres")).unwrap();
        assert!(resolution.number.is_none() && resolution.value.to_string() == "3840x2160f", "quoted text value");
        assert!(p.find(&Text::new("r.Foo")).unwrap().once);
        assert_eq!(p.entries.len(), 5);
        assert_eq!(p.sources, "stack ff7_cvars_dx11.txt (4), user ff7_cvars_user.txt (2)");
        delete("ff7_cvars_user.txt");

        let utf16 = "\u{feff}r.Tonemapper.Sharpen 0.5\r\nr.VSync 1\r\n".encode_utf16();
        for bytes in
            [utf16.clone().flat_map(u16::to_le_bytes).collect::<Vec<_>>(), utf16.flat_map(u16::to_be_bytes).collect()]
        {
            write("ff7_cvars_dx11.txt", &bytes);
            let mut p = load(Stack::Dx11);
            assert_eq!(p.entries.len(), 2);
            assert_eq!(p.find(&Text::new("r.Tonemapper.Sharpen")).unwrap().number, Some(0.5));
        }

        write("ff7_cvars_test.txt", b"t.MaxFPS 60\n");
        assert!(test_profile_on());
        let p = load(Stack::Dx11);
        assert_eq!((p.entries.len(), p.sources.as_str()), (1, "TEST ff7_cvars_test.txt (1)"), "the test file alone");
        delete("ff7_cvars_test.txt");

        write("ff7_cvars.txt", b"r.Base 1");
        assert_eq!(load(Stack::Dx12).sources, "base ff7_cvars.txt (1)", "no file for this stack: the base file");
        assert_eq!(load(Stack::Untouched).sources, "base ff7_cvars.txt (1)");
        delete("ff7_cvars.txt");
        delete("ff7_cvars_dx11.txt");

        let mut p = load(Stack::Dx12);
        assert_eq!(value(&mut p, "r.DynamicRes.OperationMode").as_deref(), Some("0"));
        assert!(p.find(&Text::new("r.D3D11.UseAllowTearing")).is_none());
        assert_eq!(p.sources, "built-in DX12/native defaults (13)");
        let mut p = load(Stack::Dx11);
        assert_eq!(value(&mut p, "r.DynamicRes.OperationMode").as_deref(), Some("2"));
        assert_eq!(p.sources, "built-in DX11 defaults (15)");
    }

    #[test]
    fn too_many_lines() {
        let mut p = Payload::default();
        let many: String = (0..600).map(|i| format!("r.X{i} {i}\n")).collect();
        assert_eq!(p.add(&many), 600);
        assert_eq!(p.entries.len(), MAX_ENTRIES);
        assert_eq!(p.add("r.X0 9"), 1);
        assert_eq!(value(&mut p, "r.X0").as_deref(), Some("9"), "known ones can still change");
    }

    #[test]
    fn render_percent_shown() {
        assert_eq!(render_percent_of(67.0, 67.0, 67.0, 67.0), 45);
        assert_eq!(render_percent_of(100.0, 0.0, 50.0, 100.0), 100, "dynamic resolution off");
        assert_eq!(render_percent_of(100.0, 2.0, 50.0, 50.0), 50);
        assert_eq!(render_percent_of(100.0, 2.0, 50.0, 100.0), -1, "dynamic");
    }
}
