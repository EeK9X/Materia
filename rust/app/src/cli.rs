//! The command line: the same steps as in the window, without one. The answers go to Data\cli.log. The tests use it.

use appkit::settings::Store;

use crate::core::*;
use crate::detect;
use crate::mods::defs::*;
use crate::mods::downloads::recycle;
use crate::mods::list::Check;
use crate::options::*;
use crate::util::*;

const LOG: &str = "cli.log";

struct Cli {
    core: Core,
    out: String,
    failed: bool,
    /// Data\Materia.ini, and its text as last saved.
    file: String,
    saved: String,
    /// `--allow-unverified`: files nobody checked are trusted.
    trust: bool,
}
impl Cli {
    fn say(&mut self, line: impl AsRef<str>) {
        self.out += line.as_ref();
        self.out += "\r\n";
    }
    fn save(&mut self) {
        if self.core.app == self.saved {
            return;
        }
        let mut store = Store::new(path(&self.file), None, crate::valid);
        _ = store.load();
        if store.save(&self.core.app).is_ok() {
            self.saved = self.core.app.clone();
        } else {
            self.failed = true;
            self.say(format!("Could not write {}.", self.file));
        }
    }
    /// "<what>: OK: <text>"
    fn result(&mut self, what: &str, r: Result<String, String>) {
        let (word, text) = match r {
            Ok(t) => ("OK", t),
            Err(t) => {
                self.failed = true;
                ("FAILED", t)
            }
        };
        self.say(format!("{what}: {word}: {text}"));
    }
    fn enable(&mut self, m: usize) -> Result<String, String> {
        for _ in 0..4 {
            match self.core.check_mod(m) {
                Check::Loose(files) => self.core.move_loose(m, &files)?,
                Check::Wrong(o) => return self.core.move_wrong(m, o),
                Check::Unverified(h) if self.trust => {
                    self.core.trust(h.m, &h.root, &h.files);
                    self.save();
                }
                Check::Unverified(h) => {
                    return Err(format!(
                        "{} not enabled: unverified files ({}).",
                        MODS[m].name,
                        list_text(&h.files, 3)
                    ));
                }
                Check::Problem(p) => return Err(p),
                Check::Ready if m == SCSKILLER => {
                    return Err(format!("Could not start {}", self.core.setup_program(m).unwrap_or_default()));
                }
                Check::Ready => return self.core.enable_mod(m),
            }
        }
        Err(format!("{} not enabled.", MODS[m].name))
    }
    fn add(&mut self, path: &str) {
        let name = file_part(no_slash(path)).to_string();
        // The command line replaces what is there without a question.
        let r = self.core.open_download(&full_path(path)).and_then(|d| {
            let text = self.core.place_download(&d)?;
            Ok((d, text))
        });
        match r {
            Ok((d, text)) => {
                self.say(format!("add compared: {}", d.verdict.text()));
                self.say(format!("add {name}: OK {}: {text}", MODS[d.m].id));
            }
            Err(e) => {
                self.failed = true;
                self.say(format!("add {name}: FAILED: {e}"));
            }
        }
    }
    fn quick_setup(&mut self) {
        let (mut done, mut bad) = (Vec::new(), Vec::new());
        for m in self.core.quick_ready() {
            match self.enable(m) {
                Ok(_) => done.push(m),
                Err(e) => bad.push(e),
            }
        }
        let missing = self.core.quick_missing();
        let text = self.core.quick_text(&done, &bad.join(" "), &missing);
        self.result("quick-setup", if bad.is_empty() { Ok(text) } else { Err(text) });
        for m in missing {
            self.say(format!("quick setup: open {}", MODS[m].page));
        }
    }
    fn apply(&mut self, a: &Args) {
        let c = &mut self.core;
        let preset = a.get("--preset");
        let base = match preset.as_str() {
            "" => None,
            p if ieq(p, "vanilla") => Some(PR_VANILLA),
            p if ieq(p, "recommended") => Some(PR_RECOMMENDED),
            p => match c.find_user(p) {
                Some(i) => Some(i),
                None => {
                    self.out += &format!("unknown preset {p}\r\n");
                    None
                }
            },
        };
        if let Some(p) = base {
            c.load_preset(p);
            c.base = p;
            c.stack = stack_by_id(&a.get("--stack")).unwrap_or(c.stack);
        }
        for kv in a.all("--set") {
            let hit = kv.split_once('=').and_then(|(k, v)| {
                let (i, v) = (opt_index(k)?, v.parse::<usize>().ok()?);
                (v < OPTS[i].ch.len()).then_some((i, v))
            });
            match hit {
                Some((i, v)) => c.sel[i] = v,
                None => self.out += &format!("bad --set {kv}\r\n"),
            }
        }
        let name = a.get("--save-preset").trim().to_string();
        if !name.is_empty() || a.has("--save-preset") {
            match preset_name_error(&name) {
                None => {
                    self.core.save_as_preset(&name);
                    self.say("save-preset: OK");
                }
                Some(e) => {
                    self.failed = true;
                    self.say(format!("save-preset: FAILED: {e}"));
                }
            }
        }
        if self.trust {
            for h in self.core.held() {
                self.core.trust(h.m, &h.root, &h.files);
            }
            self.save();
        }
        let r = self.core.apply_all();
        self.say(if r.is_ok() { "result: OK" } else { "result: FAILED" });
        match r {
            Ok(a) => self.say(format!("summary: {}{}", a.head, a.notes)),
            Err(e) => {
                self.failed = true;
                self.say(format!("summary: {e}"));
            }
        }
        let c = &self.core;
        let matching = c.matching_preset().map_or("-1".into(), |p| p.to_string());
        let (id, g) = (STACKS[c.stack].id, detect::gpu());
        let pool = detect::auto_pool_mb(g.vram_mb).unwrap_or(0);
        self.say(format!("stack: {id}, preset match {matching}"));
        self.say(format!("gpu: {} {} MB, auto pool {pool} MB", g.name, g.vram_mb));
    }
}

/// The options that take a value.
const VALUED: &[&str] = &[
    "--dir",
    "--docs",
    "--preset",
    "--save-preset",
    "--delete-preset",
    "--key",
    "--stack",
    "--set",
    "--custom",
    "--scale",
    "--mod-install",
    "--mod-remove",
    "--add",
    "--mods-dir",
    "--move-mods",
    "--dlss-dir",
    "--shader-cache",
    "--tab",
    "--after",
];
/// What makes a start one without a window.
const ACTIONS: &[&str] = &[
    "--apply",
    "--uninstall-game",
    "--restore-vanilla",
    "--status",
    "--quick-setup",
    "--add",
    "--mod-install",
    "--mod-remove",
    "--shader-cache",
    "--delete-preset",
    "--rename-preset",
    "--move-mods",
];

pub struct Args(Vec<(String, String)>);
impl Args {
    pub fn read() -> Args {
        let mut v = Vec::new();
        let mut it = std::env::args_os().skip(1).map(|a| a.to_string_lossy().into_owned());
        while let Some(a) = it.next() {
            let mut val = String::new();
            if VALUED.contains(&a.as_str()) {
                val = it.next().unwrap_or_default();
            } else if a == "--rename-preset" {
                val = format!("{}\n{}", it.next().unwrap_or_default(), it.next().unwrap_or_default());
            }
            v.push((a, val));
        }
        Args(v)
    }
    pub fn has(&self, name: &str) -> bool {
        self.0.iter().any(|a| a.0 == name)
    }
    /// The last one's value.
    pub fn get(&self, name: &str) -> String {
        self.0.iter().rfind(|a| a.0 == name).map(|a| a.1.clone()).unwrap_or_default()
    }
    fn all(&self, name: &str) -> Vec<&str> {
        self.0.iter().filter(|a| a.0 == name).map(|a| a.1.as_str()).collect()
    }
    pub fn no_window(&self) -> bool {
        self.0.iter().any(|a| ACTIONS.contains(&a.0.as_str()))
    }
}

/// Runs the command line and returns the exit code: 0 done, 1 something failed, 2 no game.
pub fn run(home: &str, a: &Args) -> i32 {
    let file = format!("{home}Data\\{}", crate::INFO.settings_file);
    // As a start with the window does: another program's Data folder, such as the normal Materia's, is left alone.
    let note = format!("{home}Data\\about this folder.txt");
    let ours = format!("Settings and data of {}.", crate::INFO.id);
    if !has_bytes(&note, ours.as_bytes()) {
        if exists(&file) || exists(&note) {
            return 2;
        }
        mkdirs(&format!("{home}Data"));
        write(&note, format!("{ours} Uninstall in the app removes them.\r\n"));
    }
    let old = read_text(&file).map_or(String::new(), |t| t.0);
    let blank = old.trim().is_empty();
    let mut cli = Cli {
        core: Core::new(home.into(), old.clone()),
        out: String::new(),
        failed: false,
        file,
        saved: old,
        trust: a.has("--allow-unverified"),
    };
    if blank {
        cli.core.app = crate::NEW_SETTINGS.into();
    }
    let c = &mut cli.core;
    if a.has("--dlss-dir") {
        c.set_dlss_folder(&a.get("--dlss-dir"));
    }
    if a.has("--mods-dir") {
        c.set_mods_folder(&a.get("--mods-dir"));
    }
    if a.has("--move-mods") {
        let to = folder(&a.get("--move-mods"));
        let r = c.move_mods_to(&to, true).map(|()| c.mods_dir());
        cli.result("move-mods", r);
    }
    let c = &mut cli.core;
    let Some(game) = c.find_game(&a.get("--dir")) else { return 2 };
    let docs = a.get("--docs");
    c.set_game(&game, (!docs.is_empty()).then_some(docs.as_str()));
    c.app_put("Materia", "Game", Some(&game));
    c.make_mod_folders();
    c.load_settings();
    c.stack = stack_by_id(&a.get("--stack")).unwrap_or(c.stack);
    if a.has("--custom") {
        c.res = a.get("--custom");
    }
    if a.has("--scale") {
        c.scale = a.get("--scale");
    }
    for kv in a.all("--key") {
        if let Some((k, v)) = kv.split_once('=')
            && let Some(i) = FOV_KEYS.iter().position(|f| ieq(f.0, k))
        {
            c.keys[i] = v.into();
        }
    }
    if a.has("--shader-cache") {
        let to = a.get("--shader-cache");
        let r = c.move_shader_cache(&if ieq(&to, "default") { String::new() } else { full_path(&to) });
        cli.result("shader-cache", r);
    }
    for p in a.all("--add") {
        cli.add(p);
    }
    for (name, on) in [("--mod-install", true), ("--mod-remove", false)] {
        let id = a.get(name);
        if id.is_empty() || cli.failed {
            continue;
        }
        let r = match mod_index(&id) {
            None => Err("unknown mod".into()),
            Some(m) if on => cli.enable(m),
            Some(m) => cli.core.disable_mod(m),
        };
        cli.result(&format!("{} {id}", &name[2..]), r);
    }
    if a.has("--quick-setup") && !cli.failed {
        cli.quick_setup();
    }
    if a.has("--apply") && !cli.failed {
        cli.apply(a);
    }
    if a.has("--restore-vanilla") && !cli.failed {
        let r = cli.core.restore_vanilla();
        cli.result("restore-vanilla", r);
    } else if a.has("--uninstall-game") && !cli.failed {
        let r = cli.core.uninstall_game();
        cli.result("uninstall", r);
    }
    if a.has("--rename-preset") {
        let v = a.get("--rename-preset");
        let (from, to) = v.split_once('\n').unwrap_or_default();
        let c = &mut cli.core;
        let ok = c.find_user(from).is_some_and(|i| c.rename_preset(i, to.trim()));
        cli.say(format!("rename-preset: {}", if ok { "OK" } else { "FAILED" }));
        cli.failed |= !ok;
    }
    if a.has("--delete-preset") {
        let c = &mut cli.core;
        let hit = c.find_user(&a.get("--delete-preset"));
        if let Some(i) = hit {
            c.delete_preset(i);
        }
        cli.say(format!("delete-preset: {}", if hit.is_some() { "OK" } else { "FAILED" }));
        cli.failed |= hit.is_none();
    }
    if a.has("--status") || a.has("--move-mods") {
        let c = &cli.core;
        let (flag, why) = c.launch_flag();
        let note = c.loader_note();
        let lines = [
            c.mods_text(),
            format!("launch flag: {} ({why})", if flag.is_empty() { "none" } else { flag }),
            format!("steam options: {}", crate::game::steam_options()),
            format!("loader note: {}", if note.is_empty() { "none" } else { &note }),
        ];
        lines.iter().for_each(|l| cli.say(l));
    }
    cli.core.hashes.borrow_mut().save();
    if !a.has("--uninstall-game") {
        cli.core.keep_game_settings();
    }
    cli.save();
    write(&format!("{home}Data\\{LOG}"), &cli.out);
    cli.failed.into()
}

impl Core {
    /// The game's folder: the one given, the one used last, or the one this program is in. "" and no: None.
    pub fn find_game(&self, given: &str) -> Option<String> {
        let last = self.app_get("Materia", "Game");
        let near = [self.home.clone(), format!("{}..\\", self.home)];
        let places = if given.is_empty() { vec![last] } else { vec![given.to_string()] };
        places
            .into_iter()
            .filter(|p| !p.is_empty())
            .chain(near)
            .map(|p| folder(&p))
            .find(|p| is_file(&format!("{p}{}", detect::GAME_EXE)))
    }
    /// The settings files in the game folder, copied to Data so they go along with the settings.
    pub fn keep_game_settings(&self) {
        if self.other_materia().is_some() {
            return; // not ours
        }
        for f in crate::GAME_SETTINGS {
            let (from, to) = (self.in_game(f), self.kept(f));
            if let Some(d) = read(&from)
                && read(&to).as_ref() != Some(&d)
            {
                write(&to, d);
            }
        }
    }
    /// Puts the game's settings of a backup into the game. False when some could not be copied.
    pub fn restore_game_settings(&self, from: &str) -> bool {
        if self.other_materia().is_some() {
            return true; // never into the folder of a game that the normal Materia manages
        }
        let mut ok = true;
        for f in crate::GAME_SETTINGS {
            let p = format!("{from}{f}");
            ok &= match read_text(&p) {
                Some((mut t, enc)) => {
                    if f == crate::output::LOADER_INI_NAME {
                        not_theirs(&mut t);
                    }
                    write(&self.in_game(f), encode(&t, enc))
                }
                None => !is_file(&p),
            };
        }
        ok
    }
    /// Uses another Mods folder. `along`: the downloads move there. Out of a folder the user picked only the mods go: it
    /// can hold their own files too.
    pub fn move_mods_to(&mut self, to: &str, along: bool) -> Result<(), String> {
        let from = self.mods_dir();
        if ieq(to, &from) {
            return Ok(());
        }
        if along {
            let names = self.movable_mods(to);
            let moved = |n: &String| self.move_any(&format!("{from}{n}"), &format!("{to}{n}"));
            if let Some(i) = names.iter().position(|n| !moved(n)) {
                // All or nothing, so that it can be tried again.
                let back = names[..i].iter().filter(|n| !self.move_any(&format!("{to}{n}"), &format!("{from}{n}")));
                let stuck: Vec<String> = back.cloned().collect();
                let n = &names[i];
                let link = has_link(&format!("{from}{n}"));
                let why = if link { "It holds a link to another folder." } else { "Is a program using it?" };
                let rest = if stuck.is_empty() {
                    "Nothing was moved.".to_string()
                } else {
                    format!("These are in {to} now: {}.", stuck.join(", "))
                };
                self.forget_scans();
                return Err(format!("{n} could not be moved. {why} Materia still uses {from}. {rest}"));
            }
        }
        self.set_mods_folder(to);
        Ok(())
    }
    /// What would move to a new Mods folder; nothing when that one has something in it or is inside the old one.
    pub fn movable_mods(&self, to: &str) -> Vec<String> {
        let from = self.mods_dir();
        if is_under(to, &from) || !list_dir(to).is_empty() {
            return Vec::new();
        }
        if self.mods_cfg.is_empty() { list_dir(&from) } else { self.mod_folders(&from, true) }
    }
    /// Also to another drive: copied first, then the old one goes.
    fn move_any(&self, from: &str, to: &str) -> bool {
        if move_to(from, to) {
            return true;
        }
        if !is_dir(from) || exists(to) {
            return false;
        }
        let whole = copy_tree(from, to);
        if whole {
            delete_tree(from)
        } else {
            delete_tree(to)
        }
        whole
    }
    pub fn quick_text(&self, done: &[usize], bad: &str, missing: &[usize]) -> String {
        let names = |v: &[usize]| v.iter().map(|&m| MODS[m].name).collect::<Vec<_>>().join(", ");
        let mut parts = Vec::new();
        if !done.is_empty() {
            parts.push(format!("Enabled: {}.", names(done)));
        }
        if !bad.is_empty() {
            parts.push(bad.to_string());
        }
        if !missing.is_empty() {
            parts.push(format!("Still needed: {}.", names(missing)));
        }
        if parts.is_empty() {
            return format!("{}: nothing missing.", STACKS[self.stack].short);
        }
        parts.join(" ")
    }
    /// The mod folders with files in them, and the empty ones Materia made. For Uninstall.
    pub fn mod_downloads(&self) -> (Vec<String>, Vec<String>) {
        let dir = self.mods_dir();
        let mut names = self.mod_folders(&dir, false);
        if is_dir(&format!("{dir}_adding")) {
            names.push("_adding".into()); // left by an Install that was cut off
        }
        names.into_iter().partition(|n| !walk(&format!("{dir}{n}\\")).is_empty())
    }
    /// Uninstall: the empty mod folders go, those with files only when asked, to the Recycle Bin. Nothing else in the Mods
    /// folder is touched.
    pub fn clean_mods(&self, with_files: bool) -> Vec<String> {
        let dir = self.mods_dir();
        let (full, empty) = self.mod_downloads();
        for n in &empty {
            let p = format!("{dir}{n}");
            if is_link(&p) {
                remove_dir(&p);
            } else {
                remove_empty_tree(&p);
            }
        }
        let mut left = Vec::new();
        for n in full.iter().filter(|_| with_files) {
            let p = format!("{dir}{n}");
            // A link goes alone, not what it points to.
            if !(if is_link(&p) { remove_dir(&p) } else { recycle(&p) }) {
                left.push(p);
            }
        }
        remove_dir(&dir); // only when nothing else is in it
        left
    }
}
