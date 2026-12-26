//! What Materia knows: folders, the choices on the Settings pages, presets, and where they are saved. The window and
//! the command line work on one [`Core`]; long work gets a copy of it on another thread and gives it back.

use std::cell::RefCell;

use windows::Win32::UI::Shell::*;

use crate::detect::{self, Sys};
use crate::ini::{self, Ini};
use crate::mods::defs::*;
use crate::mods::hash::Hashes;
use crate::mods::scan::{Library, ModScan, ScanState};
use crate::options::*;
use crate::output::LOADER_INI_NAME;
use crate::util::*;

pub const VERSION: &str = env!("CARGO_PKG_VERSION");
pub const PRESET_IDS: [&str; PR_COUNT] = ["Vanilla", "Recommended"];
pub const PRESET_LABELS: [&str; PR_COUNT] = ["Vanilla + fixes", "Recommended (high-end)"];
/// In-game field of view keys (ff7r_loader.ini `[FOV]`); not part of presets.
pub const FOV_KEYS: [(&str, &str); 4] =
    [("KeyDown", "F7"), ("KeyUp", "F8"), ("KeyToggle", "F9"), ("KeyRecommended", "F10")];
pub const RES_DEFAULT: &str = "3440x1440";
pub const SCALE_DEFAULT: &str = "67";

/// A preset the user saved: every option, the graphics mode, the custom resolution and render scale.
#[derive(Clone, PartialEq)]
pub struct UserPreset {
    pub name: String,
    pub sel: Vec<usize>,
    pub stack: usize,
    pub res: String,
    pub scale: i32,
}

#[derive(Clone)]
pub struct Core {
    /// Folder of the program; ends with `\`, like every folder here.
    pub home: String,
    pub game: String,
    /// The game's `Saved\Config\WindowsNoEditor` in Documents.
    pub docs: String,
    /// ff7r_loader.ini in the game folder: the choices in use, read by the loader too.
    pub ini: Ini,
    /// The text of Data\Materia.ini. Whoever owns the settings file saves it when it changed.
    pub app: String,
    pub sys: Sys,
    pub sel: Vec<usize>,
    pub stack: usize,
    /// The preset the choices start from; one that differs from it is "changed".
    pub base: usize,
    pub user: Vec<UserPreset>,
    /// The custom resolution and render scale as typed.
    pub res: String,
    pub scale: String,
    pub keys: [String; 4],
    /// A Mods folder the user picked, and one with DLSS files for all games. Empty: none.
    pub mods_cfg: String,
    pub dlss_cfg: String,
    pub hashes: RefCell<Hashes>,
    pub scans: RefCell<Vec<Option<ModScan>>>,
    pub library: RefCell<Option<Library>>,
}

/// More than anybody saves: a damaged count can't keep Materia busy.
const MAX_PRESETS: usize = 9999;

/// Settings that came from the normal Materia get this program's version: its own would mark the game as managed by it,
/// and without one they would pass for a first run.
pub fn not_theirs(loader_ini: &mut String) {
    if ini::get(loader_ini, "Configurator", "Version").is_some_and(|v| !v.contains("rust")) {
        ini::put(loader_ini, "Configurator", "Version", Some(VERSION), "=");
    }
}

impl Core {
    pub fn new(home: String, app: String) -> Core {
        let hashes = Hashes::load(&format!("{home}Data\\checked.txt"));
        let mut c = Core {
            home,
            game: String::new(),
            docs: String::new(),
            ini: Ini::default(),
            app,
            sys: Sys::default(),
            sel: OPTS.iter().map(|o| o.pre[PR_RECOMMENDED]).collect(),
            stack: ST_OFF,
            base: PR_RECOMMENDED,
            user: Vec::new(),
            res: RES_DEFAULT.into(),
            scale: SCALE_DEFAULT.into(),
            keys: FOV_KEYS.map(|k| k.1.to_string()),
            mods_cfg: String::new(),
            dlss_cfg: String::new(),
            hashes: hashes.into(),
            scans: Default::default(),
            library: Default::default(),
        };
        c.load_folders();
        c
    }
    /// The user's Mods and DLSS folders, when they are there.
    pub fn load_folders(&mut self) {
        let get = |key| {
            let v = self.app_get("Materia", key);
            if !v.is_empty() && is_dir(&v) { folder(&v) } else { String::new() }
        };
        (self.mods_cfg, self.dlss_cfg) = (get("Mods"), get("DLSS"));
        self.forget_scans();
    }
    /// Works on this game folder from now on. `documents`: the user's, or the one the tests use.
    pub fn set_game(&mut self, game: &str, documents: Option<&str>) {
        self.game = folder(game);
        let d = documents.map_or_else(|| known(&FOLDERID_Documents), folder);
        self.docs = format!("{d}My Games\\FINAL FANTASY VII REMAKE\\Saved\\Config\\WindowsNoEditor\\");
        self.ini = Ini::new(self.in_game(LOADER_INI_NAME));
        self.read_kept();
        self.sys = Sys::detect(&self.game);
        self.sys.loader = self.installed_loader();
    }

    /// What a game without a settings file starts with: the one kept in Data.
    pub fn read_kept(&mut self) {
        let mut t = read_text(&self.kept(LOADER_INI_NAME)).map_or(String::new(), |t| t.0);
        not_theirs(&mut t);
        self.ini.start = t;
    }

    // ---- the app's own settings, Data\Materia.ini ----

    pub fn app_get(&self, sec: &str, key: &str) -> String {
        ini::get(&self.app, sec, key).unwrap_or_default().to_string()
    }
    pub fn app_put(&mut self, sec: &str, key: &str, val: Option<&str>) {
        ini::put(&mut self.app, sec, key, val, "=");
    }
    pub fn cfg(&self, key: &str) -> String {
        self.ini.get("Configurator", key)
    }

    // ---- choices ----

    pub fn choice(&self, key: &str) -> Option<&'static Choice> {
        opt_index(key).map(|o| &OPTS[o].ch[self.sel[o]])
    }
    pub fn picked(&self, key: &str) -> usize {
        opt_index(key).map_or(0, |o| self.sel[o])
    }
    pub fn picks(&self, key: &str, mark: &str) -> bool {
        self.choice(key).is_some_and(|c| c.lines.contains(mark))
    }
    pub fn is_user(&self, p: usize) -> bool {
        p >= PR_COUNT && p < self.preset_count()
    }
    pub fn preset_count(&self) -> usize {
        PR_COUNT + self.user.len()
    }
    /// The saved preset with this number.
    fn saved(&self, p: usize) -> Option<&UserPreset> {
        self.user.get(p.checked_sub(PR_COUNT)?)
    }
    pub fn preset_value(&self, p: usize, opt: usize) -> usize {
        self.saved(p).map_or_else(|| OPTS[opt].pre[p.min(PR_COUNT - 1)], |u| u.sel[opt])
    }
    pub fn preset_id(&self, p: usize) -> String {
        self.saved(p).map_or_else(|| PRESET_IDS[p.min(PR_COUNT - 1)].into(), |u| u.name.clone())
    }
    pub fn preset_label(&self, p: usize) -> String {
        self.saved(p).map_or_else(|| PRESET_LABELS[p.min(PR_COUNT - 1)].into(), |u| u.name.clone())
    }
    /// Takes the preset's options; a saved preset also sets the graphics mode and the custom boxes.
    pub fn load_preset(&mut self, p: usize) {
        self.base = p;
        self.sel = (0..OPTS.len()).map(|i| self.preset_value(p, i)).collect();
        if let Some(u) = self.saved(p).cloned() {
            self.take_boxes(&u);
        }
    }
    pub fn take(&mut self, u: &UserPreset) {
        self.sel.clone_from(&u.sel);
        self.take_boxes(u);
    }
    fn take_boxes(&mut self, u: &UserPreset) {
        self.stack = u.stack;
        if !u.res.is_empty() {
            self.res.clone_from(&u.res);
        }
        if (33..=100).contains(&u.scale) {
            self.scale = u.scale.to_string();
        }
    }
    pub fn current_as(&self, name: &str) -> UserPreset {
        UserPreset {
            name: name.into(),
            sel: self.sel.clone(),
            stack: self.stack,
            res: self.res.clone(),
            scale: self.render_scale().unwrap_or(0),
        }
    }
    pub fn matching_preset(&self) -> Option<usize> {
        (0..PR_COUNT).find(|&p| OPTS.iter().zip(&self.sel).all(|(o, &s)| o.pre[p] == s))
    }
    /// Differences from a saved preset outside the option lists: mode, custom resolution and scale (when used).
    pub fn extra_changes(&self) -> usize {
        let Some(u) = self.saved(self.base) else { return 0 };
        let scaled = self.picks("Upscale", "{SCALE}") || self.picks("ResScale", "{SCALE}");
        usize::from(u.stack != self.stack)
            + usize::from(self.picks("Resolution", "{CUSTOM}") && !ieq(self.res.trim(), u.res.trim()))
            + usize::from(scaled && self.render_scale().unwrap_or(0) != u.scale)
    }
    pub fn changed(&self, opt: usize) -> bool {
        self.sel[opt] != self.preset_value(self.base, opt)
    }
    pub fn changes(&self) -> usize {
        (0..OPTS.len()).filter(|&i| self.changed(i)).count() + self.extra_changes()
    }
    /// The custom render scale in percent; None when the box doesn't hold a whole number.
    pub fn render_scale(&self) -> Option<i32> {
        let v = self.scale.trim_end_matches(['%', ' ']);
        if v.is_empty() || v.len() > 3 || !v.bytes().all(|b| b.is_ascii_digit()) { None } else { v.parse().ok() }
    }

    // ---- saved presets ----

    fn load_user_presets(&mut self) {
        let n: usize = self.app_get("Presets", "Count").parse().unwrap_or(0);
        self.user = (1..=n.min(MAX_PRESETS))
            .filter_map(|k| {
                let get = |key: &str| self.app_get(&format!("Preset{k}"), key);
                let name = get("Name");
                (!name.is_empty()).then(|| UserPreset {
                    name,
                    sel: OPTS.iter().map(|o| choice_of(o, &get(o.key)).unwrap_or(o.pre[PR_RECOMMENDED])).collect(),
                    stack: stack_by_id(&get("Stack")).unwrap_or(ST_DX11),
                    res: get("CustomResolution"),
                    scale: get("RenderScale").parse().unwrap_or(0),
                })
            })
            .collect();
    }
    fn save_user_presets(&mut self) {
        let old: usize = self.app_get("Presets", "Count").parse().unwrap_or(0);
        for k in 1..=old.min(MAX_PRESETS).max(self.user.len()) {
            ini::drop_section(&mut self.app, &format!("Preset{k}"));
        }
        let count = self.user.len().to_string();
        self.app_put("Presets", "Count", Some(&count));
        for (k, u) in self.user.clone().iter().enumerate() {
            let sec = format!("Preset{}", k + 1);
            let mut put = |key: &str, v: &str| self.app_put(&sec, key, Some(v));
            put("Name", &u.name);
            put("Stack", STACKS[u.stack].id);
            put("CustomResolution", &u.res);
            put("RenderScale", &u.scale.to_string());
            for (o, &s) in OPTS.iter().zip(&u.sel) {
                put(o.key, o.ch[s].label);
            }
        }
    }
    pub fn find_user(&self, name: &str) -> Option<usize> {
        self.user.iter().position(|u| ieq(&u.name, name)).map(|k| PR_COUNT + k)
    }
    /// Saves the choices as a preset (in place of one with that name) and selects it.
    pub fn save_as_preset(&mut self, name: &str) {
        let u = self.current_as(name);
        match self.find_user(name) {
            Some(p) => {
                self.user[p - PR_COUNT] = u;
                self.base = p;
            }
            None => {
                self.user.push(u);
                self.base = self.preset_count() - 1;
            }
        }
        self.save_user_presets();
        self.remember_preset();
    }
    /// The game's settings file names the preset in use; there is none before the first Apply.
    fn remember_preset(&self) {
        if exists(&self.ini.path) {
            self.put("Configurator", "Preset", &self.preset_id(self.base));
        }
    }
    /// The settings stay; the selection becomes the preset they match, else Recommended.
    pub fn delete_preset(&mut self, p: usize) {
        self.user.remove(p - PR_COUNT);
        self.save_user_presets();
        if self.base == p {
            self.base = self.matching_preset().unwrap_or(PR_RECOMMENDED);
        } else if self.base > p {
            self.base -= 1;
        }
        self.remember_preset();
    }
    pub fn rename_preset(&mut self, p: usize, name: &str) -> bool {
        if preset_name_error(name).is_some() || self.find_user(name).is_some_and(|k| k != p) {
            return false;
        }
        self.user[p - PR_COUNT].name = name.into();
        self.save_user_presets();
        self.remember_preset();
        true
    }

    // ---- loading ----

    /// The choices last applied to this game; on a first run the mode whose mod is ready.
    pub fn load_settings(&mut self) {
        self.load_user_presets();
        self.load_preset(PR_RECOMMENDED);
        let have = !self.cfg("Version").is_empty();
        self.stack = match stack_by_id(&self.cfg("Stack")) {
            Some(s) => s,
            None if self.mod_ready(LUMA_MOD) => ST_DX11,
            None if self.mod_ready(ASYNC) => ST_DX12,
            None => ST_OFF,
        };
        let or = |v: String, default: &str| if v.is_empty() { default.to_string() } else { v };
        self.res = or(self.cfg("CustomResolution"), RES_DEFAULT);
        self.scale = or(self.cfg("RenderScale"), SCALE_DEFAULT);
        self.keys = FOV_KEYS.map(|(id, default)| or(self.ini.get("FOV", id).trim().into(), default));
        if !have {
            return;
        }
        let id = self.cfg("Preset");
        if let Some(p) = (0..self.preset_count()).find(|&p| ieq(&id, &self.preset_id(p))) {
            self.base = p;
        }
        for (i, o) in OPTS.iter().enumerate() {
            // What the file doesn't have, or this version doesn't know, follows the preset.
            self.sel[i] = choice_of(o, &self.cfg(o.key)).unwrap_or_else(|| self.preset_value(self.base, i));
        }
        // Changed in the game (the loader saves [FOV] Value): show it when it is one of the choices.
        if let Some(f) = opt_index("FOV")
            && self.ini.get("FOV", "Enabled") == "1"
        {
            let want = format!("FOV.Value={}\n", self.ini.get("FOV", "Value"));
            if let Some(c) = OPTS[f].ch.iter().rposition(|c| c.lines.contains(&want)) {
                self.sel[f] = c;
            }
        }
        if id.is_empty()
            && let Some(p) = self.matching_preset()
        {
            self.base = p;
        }
    }

    // ---- folders ----

    /// The user's Mods folder, or the one beside the program.
    pub fn mods_dir(&self) -> String {
        if self.mods_cfg.is_empty() { format!("{}Mods\\", self.home) } else { self.mods_cfg.clone() }
    }
    pub fn set_mods_folder(&mut self, p: &str) {
        let own = format!("{}Mods\\", self.home);
        let v = if p.is_empty() || ieq(&folder(p), &own) { String::new() } else { folder(p) };
        self.app_put("Materia", "Mods", Some(v.as_str()).filter(|v| !v.is_empty()));
        self.mods_cfg = v;
        self.forget_scans();
    }
    pub fn set_dlss_folder(&mut self, p: &str) {
        let v = if p.is_empty() { String::new() } else { folder(p) };
        self.app_put("Materia", "DLSS", Some(v.as_str()).filter(|v| !v.is_empty()));
        self.dlss_cfg = v;
        self.forget_scans();
    }
    /// A folder for each mod, named after it: where its download goes.
    pub fn make_mod_folders(&self) {
        let dir = self.mods_dir();
        for d in MODS.iter().filter(|d| d.kind != Kind::Status) {
            mkdirs(&format!("{dir}{}\\", d.id));
        }
    }
    /// Materia's own folder in the game: the list of what it installed, originals, log.
    pub fn state_dir(&self) -> String {
        format!("{}{STATE_FOLDER}\\", self.game)
    }
    pub fn paks_dir(&self) -> String {
        full_path(&format!("{}..\\..\\Content\\Paks\\~mods\\", self.game))
    }
    pub fn in_game(&self, name: &str) -> String {
        format!("{}{name}", self.game)
    }
    pub fn vanilla(&self) -> bool {
        self.cfg("Vanilla") == "1"
    }
    pub fn mod_on(&self, m: usize) -> bool {
        let v = self.ini.get("Mods", MODS[m].id);
        !v.is_empty() && v != "0"
    }
    pub fn mod_ready(&self, m: usize) -> bool {
        self.scan(m).state == ScanState::Ready
    }

    // ---- the loader ----

    /// The loader that ships with this program.
    pub fn own_loader(&self) -> String {
        format!("{}{LOADER_SHIPPED}", self.home)
    }
    /// The version of our loader in the game; "" none, "other" somebody else's file with that name.
    pub fn installed_loader(&self) -> String {
        detect::loader_version(&self.in_game(LOADER_FILE))
    }
    pub fn loader_ready(&self) -> bool {
        !matches!(self.sys.loader.as_str(), "" | "other")
    }
}

pub fn stack_by_id(id: &str) -> Option<usize> {
    STACKS.iter().position(|s| ieq(s.id, id))
}
pub fn luma_mode(stack: usize) -> bool {
    STACKS[stack].mask & LUMA != 0
}
/// "DLSS Quality (67%)" and "Quality" are one choice: a label may get or lose these in a later version.
fn label_stem(l: &str) -> &str {
    let t = l.strip_prefix("DLSS ").unwrap_or(l);
    t.split(" (").next().unwrap_or(t)
}
/// The choice saved as `v`: its label or its number.
pub fn choice_of(o: &Opt, v: &str) -> Option<usize> {
    if v.is_empty() {
        return None;
    }
    let by = |f: &dyn Fn(&str) -> bool| o.ch.iter().position(|c| f(c.label));
    by(&|l| ieq(l, v))
        .or_else(|| by(&|l| ieq(label_stem(l), label_stem(v))))
        .or_else(|| v.parse().ok().filter(|&n| n < o.ch.len()))
}
/// Why a preset can't have this name.
pub fn preset_name_error(n: &str) -> Option<&'static str> {
    if n.is_empty() {
        Some("Enter a name.")
    } else if n.chars().count() > 32 {
        Some("Use 32 characters or fewer.")
    } else if n.contains(['"', '[', ']', '=', '\r', '\n']) {
        Some("Don't use quotes, brackets or =.")
    } else if ieq(n, "Custom") || PRESET_IDS.iter().chain(&PRESET_LABELS).any(|p| ieq(p, n)) {
        Some("That name is already used.")
    } else {
        None
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn core() -> Core {
        Core::new("Z:\\none\\".into(), "[Materia]\r\nTheme=Dark\r\n".into())
    }

    #[test]
    fn more_than_a_hundred_presets() {
        let mut c = core();
        for i in 0..101 {
            c.user.push(c.current_as(&format!("P{i}")));
        }
        c.save_user_presets();
        let mut d = Core::new(c.home.clone(), c.app.clone());
        d.load_user_presets();
        assert_eq!(d.user.len(), 101);
    }

    #[test]
    fn a_saved_preset_comes_back() {
        let mut c = core();
        c.load_preset(PR_VANILLA);
        c.stack = ST_DX12;
        (c.res, c.scale) = ("2560x1080".into(), "50".into());
        c.save_as_preset("Mine é");
        c.save_as_preset("Second");
        assert_eq!((c.base, c.preset_label(3)), (3, "Second".into()));
        let mut d = Core::new(c.home.clone(), c.app.clone());
        d.load_user_presets();
        assert!(d.user == c.user);
        assert!(!d.rename_preset(2, "second") && !d.rename_preset(2, "Custom") && d.rename_preset(2, "MINE É"));
        d.base = 3;
        d.delete_preset(2);
        assert_eq!((d.base, d.preset_id(2), d.app_get("Presets", "Count")), (2, "Second".into(), "1".into()));
        assert!(!d.app.contains("[Preset2]") && d.app.contains("Theme=Dark"));
    }

    #[test]
    fn renamed_labels_still_match() {
        let o = &OPTS[opt_index("Upscale").unwrap()];
        for (i, c) in o.ch.iter().enumerate() {
            assert_eq!(choice_of(o, c.label), Some(i), "{}", c.label);
            assert_eq!(choice_of(o, &i.to_string()), Some(i));
        }
        assert_eq!(choice_of(o, "99"), None);
        assert_eq!(choice_of(o, "no such label"), None);
    }

    #[test]
    fn a_change_counts_until_it_is_undone() {
        let mut c = core();
        c.load_preset(PR_RECOMMENDED);
        assert_eq!((c.changes(), c.matching_preset()), (0, Some(PR_RECOMMENDED)));
        let i = opt_index("Bloom").unwrap();
        c.sel[i] ^= 1;
        assert_eq!((c.changes(), c.matching_preset()), (1, None));
    }

    #[test]
    fn the_scale_box_takes_whole_numbers() {
        let mut c = core();
        for (t, want) in [("67", Some(67)), ("50 %", Some(50)), ("", None), ("6.7", None), ("1000", None), ("-5", None)]
        {
            c.scale = t.into();
            assert_eq!(c.render_scale(), want, "{t}");
        }
    }
}
