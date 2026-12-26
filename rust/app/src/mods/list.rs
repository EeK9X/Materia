//! What the Mods tab says about each mod, and enabling and disabling one.

use super::defs::*;
use super::hash::version_text;
use super::scan::{ModScan, ScanState};
use super::sync::{Held, Installed, Use};
use crate::core::*;
use crate::detect;
use crate::options::*;
use crate::util::*;

#[derive(Clone, Copy, PartialEq, Eq, Default, Debug)]
pub enum Tone {
    #[default]
    None,
    Good,
    Warn,
    Bad,
    Info,
    Dim,
}
#[derive(Clone, Copy, PartialEq, Eq, PartialOrd, Ord, Default, Debug)]
pub enum Need {
    #[default]
    NotUsed,
    Optional,
    Required,
}
/// A row of the Mods list.
#[derive(Clone, Default)]
pub struct Row {
    pub need: Need,
    pub need_text: (String, Tone),
    pub files: (String, Tone),
    pub state: (String, Tone),
    /// Enabled, or in the game: the button says Disable.
    pub on: bool,
    pub has_files: bool,
    /// How to get it, and anything odd in its folder.
    pub help: String,
}
/// Everything the window shows about the mods, worked out in one go.
#[derive(Clone, Default)]
pub struct Overview {
    pub rows: Vec<Row>,
    pub summary: (String, Tone),
    /// Beside each graphics mode on Setup: "Ready" or "Needs Luma".
    pub tags: Vec<Option<(String, Tone)>>,
    pub loader_note: String,
}

/// What has to be settled before a mod can go into the game.
pub enum Check {
    Ready,
    /// Files of it lie loose in the Mods folder.
    Loose(Vec<String>),
    /// Its folder holds another mod's files, and that one's is free.
    Wrong(usize),
    Unverified(Held),
    Problem(String),
}

fn modes_text(m: usize) -> &'static str {
    const BOTH: u8 = LUMA | M_DX12;
    match MODS[m].modes {
        ALL => "every mode",
        BOTH => "the modes with mods",
        LUMA => "a Luma mode",
        _ => "DX12 + Async",
    }
}

impl Core {
    /// Why each mod would stay out in this mode if it were on.
    fn left_out(&self, st: &Installed) -> [&'static str; MODS.len()] {
        std::array::from_fn(|m| {
            // The mods it needs count only when they are on themselves.
            let u: Use = self.decide_use(st, Some(m), None);
            u.why[m]
        })
    }
    fn need(&self, m: usize, out: &[&str]) -> Need {
        let used = MODS[m].modes & STACKS[self.stack].mask != 0;
        match m {
            LOADER => Need::Required,
            _ if !out[m].is_empty() => Need::NotUsed,
            LUMA_MOD | ASYNC if used => Need::Required,
            // RenoDX is a ReShade add-on.
            RESHADE if self.stack == ST_DX12 && self.mod_on(RENODX) => Need::Required,
            SCSKILLER => Need::Optional,
            _ if used => Need::Optional,
            _ => Need::NotUsed,
        }
    }
    fn scan_problem(&self, m: usize, s: &ModScan) -> String {
        let (f, get) = (self.mod_label(m), MODS[m].get);
        match s.state {
            ScanState::Empty => format!("{f} is empty. Get {get} with Download, then use Install\u{2026} with it."),
            ScanState::Zip => format!("Unzip {} here, or use Install\u{2026} with it.", s.archive),
            ScanState::Missing if !s.loose.is_empty() => {
                format!("{f} needs {}, which is loose in the Mods folder. Enable moves it in.", list_text(&s.loose, 3))
            }
            ScanState::Missing => format!("{f} has no {}. Check the download: {get}.", s.missing.join(", ")),
            ScanState::Wrong => {
                let o = &MODS[s.other.unwrap_or(m)];
                format!("{f} holds {} files. Enable moves them to Mods\\{}.", o.name, o.id)
            }
            ScanState::OldLuma => format!(
                "{f} holds the old, ReShade-based Luma, which Materia no longer uses. Get Luma 3.x with Download, then \
                 Install\u{2026}."
            ),
            ScanState::Ready => String::new(),
        }
    }
    fn files_text(&self, m: usize, s: &ModScan, need: Need) -> (String, Tone) {
        if MODS[m].kind == Kind::Status {
            return ("Included".into(), Tone::Dim);
        }
        let build = if s.build.is_empty() { String::new() } else { format!(" ({})", s.build) };
        match s.state {
            ScanState::Empty if need == Need::Required => ("Empty: Download, then Install".into(), Tone::Bad),
            ScanState::Empty => ("Empty".into(), Tone::Dim),
            ScanState::Zip => (format!("Unzip {} here", s.archive), Tone::Warn),
            ScanState::Missing if s.loose.is_empty() => (format!("Missing {}", s.missing.join(", ")), Tone::Bad),
            ScanState::Missing => (format!("{} is loose in Mods", s.loose[0]), Tone::Bad),
            ScanState::Wrong => (format!("Wrong folder: {} files", MODS[s.other.unwrap_or(m)].name), Tone::Bad),
            ScanState::OldLuma => ("Old Luma: get Luma 3.x".into(), Tone::Bad),
            ScanState::Ready if !s.unverified.is_empty() => {
                (format!("Unverified: {}{build}", list_text(&s.unverified, 1)), Tone::Warn)
            }
            ScanState::Ready if m == SCSKILLER => ("Setup found".into(), Tone::Good),
            ScanState::Ready if s.approved > 0 => (format!("Trusted by you{build}"), Tone::Info),
            ScanState::Ready => match newer_build(m, &s.build) {
                Some(place) => (format!("Newer: {place}"), Tone::Info),
                None => (format!("Verified{build}"), Tone::Good),
            },
        }
    }
    /// "Enabled" means that it is in the game.
    fn state_text(&self, m: usize, s: &ModScan, st: &Installed, out: &str, need: Need) -> (String, Tone) {
        let (d, vanilla) = (&MODS[m], self.vanilla());
        let used = d.modes & STACKS[self.stack].mask != 0;
        let t = |t: &str, tone| (t.to_string(), tone);
        if m == LOADER {
            return match self.sys.loader.as_str() {
                _ if vanilla => t("Off (vanilla): Apply", Tone::Dim),
                "" => t("Not in the game: Apply", Tone::Bad),
                "other" => t("Another mod's xinput1_3.dll: Apply", Tone::Bad),
                v => (format!("In the game, v{v}"), Tone::Good),
            };
        }
        if m == SCSKILLER {
            return if self.scs_folder().is_empty() {
                t("Not installed", Tone::Dim)
            } else {
                t("Installed", Tone::Good)
            };
        }
        let on = self.mod_on(m);
        if st.has(m) {
            let stays = on && s.state != ScanState::OldLuma && (out.is_empty() || !used || vanilla);
            return if stays { t("Enabled", Tone::Good) } else { t("Apply removes it", Tone::Warn) };
        }
        if on {
            return match () {
                _ if vanilla => t("Off (vanilla): Apply", Tone::Dim),
                _ if !out.is_empty() && used => t("Enabled, not used here", Tone::Info),
                _ if !used => (format!("Enabled for {}", modes_text(m)), Tone::Info),
                _ if s.state == ScanState::Ready => t("Enabled: press Apply", Tone::Warn),
                _ => t("Enabled, files missing", Tone::Warn),
            };
        }
        // RenoDX takes ReShade's download when its row is off.
        if m == RESHADE && self.stack == ST_DX12 && st.owner("G\\dxgi.dll") == Some(RENODX) {
            return t("In the game, for RenoDX", Tone::Good);
        }
        if need == Need::Required { t("Needed for this mode", Tone::Bad) } else { t("Off", Tone::Dim) }
    }
    fn help_text(&self, m: usize, s: &ModScan, out: &str) -> String {
        let d = &MODS[m];
        if m == LOADER {
            return "FF7R Loader comes with Materia. Apply installs it; Restore vanilla takes it out.".into();
        }
        let mut t = if out.is_empty() {
            format!("{}: get {} with Download, then Install\u{2026} it (or drop it on this window).", d.name, d.get)
        } else {
            format!("{}: not used now ({out}).", d.name)
        };
        if let Some(place) = newer_build(m, &s.build) {
            t += &format!(" You have {}; newer: {place} (Download).", s.build);
        }
        if !ieq(&self.mod_dir(m), &format!("{}{}\\", self.mods_dir(), d.id)) {
            t += &format!(" Found in {}.", self.mod_label(m));
        }
        if !matches!(s.state, ScanState::Ready | ScanState::Empty) {
            t += &format!(" {}", self.scan_problem(m, s));
        }
        for (what, v) in [
            ("Not on the audited list", &s.unverified),
            ("Never put in the game", &s.programs),
            ("Not recognized, left out", &s.unknown),
        ] {
            if !v.is_empty() {
                t += &format!(" {what}: {}.", list_text(v, 3));
            }
        }
        t
    }
    pub fn overview(&self) -> Overview {
        let st = self.installed();
        let out = self.left_out(&st);
        let rows: Vec<Row> = (0..MODS.len())
            .map(|m| {
                let s = self.scan(m);
                let need = self.need(m, &out);
                let need_text = match need {
                    Need::NotUsed if !out[m].is_empty() => (out[m].to_string(), Tone::Info),
                    Need::NotUsed => ("Not in this mode".into(), Tone::Dim),
                    Need::Optional => ("Optional".into(), Tone::None),
                    Need::Required => ("Required".into(), Tone::None),
                };
                Row {
                    need,
                    need_text,
                    files: self.files_text(m, &s, need),
                    state: self.state_text(m, &s, &st, out[m], need),
                    on: if m == SCSKILLER { !self.scs_folder().is_empty() } else { self.mod_on(m) || st.has(m) },
                    has_files: m != LOADER,
                    help: self.help_text(m, &s, out[m]),
                }
            })
            .collect();
        let missing: Vec<&str> = (0..MODS.len())
            .filter(|&m| rows[m].need == Need::Required && rows[m].state.1 == Tone::Bad)
            .map(|m| MODS[m].name)
            .collect();
        let short = STACKS[self.stack].short;
        let summary = if self.vanilla() {
            ("Vanilla: Apply puts your mods back.".into(), Tone::Warn)
        } else if missing.is_empty() {
            (format!("{short}: ready."), Tone::Good)
        } else {
            (format!("{short}: needs {}.", missing.join(", ")), Tone::Bad)
        };
        let tags = (0..STACKS.len())
            .map(|s| {
                let lacks = match s {
                    _ if self.vanilla() => return None,
                    ST_DX12 => (!st.has(ASYNC) && !self.scs_recorder()).then_some("Async"),
                    _ if luma_mode(s) => (!st.has(LUMA_MOD)).then_some("Luma"),
                    _ => return None,
                };
                Some(lacks.map_or(("Ready".into(), Tone::Good), |n| (format!("Needs {n}"), Tone::Warn)))
            })
            .collect();
        Overview { rows, summary, tags, loader_note: self.loader_note() }
    }

    // ---- enable and disable ----

    pub fn check_mod(&self, m: usize) -> Check {
        if m == LOADER {
            return Check::Problem("FF7R Loader comes with Materia: Apply puts it in the game.".into());
        }
        let s = self.scan(m);
        if s.state == ScanState::Missing && !s.loose.is_empty() {
            return Check::Loose(s.loose);
        }
        if let (ScanState::Wrong, Some(o)) = (s.state, s.other)
            && ieq(&self.mod_dir(m), &self.own_folder(m))
            && list_dir(&self.own_folder(o)).is_empty()
        {
            return Check::Wrong(o);
        }
        if s.state != ScanState::Ready {
            return Check::Problem(self.scan_problem(m, &s));
        }
        if !s.unverified.is_empty() {
            return Check::Unverified(Held { m, root: s.root, files: s.unverified });
        }
        Check::Ready
    }
    pub fn own_folder(&self, m: usize) -> String {
        format!("{}{}\\", self.mods_dir(), MODS[m].id)
    }
    /// Files of the mod that lie loose in the Mods folder go beside its others.
    pub fn move_loose(&self, m: usize, files: &[String]) -> Result<(), String> {
        let root = self.scan(m).root;
        let bad = files.iter().find(|n| !self.move_file(&format!("{}{n}", self.mods_dir()), &format!("{root}{n}")));
        self.forget_scans();
        bad.map_or(Ok(()), |n| Err(format!("Could not move {n} into {}.", self.mod_label(m))))
    }
    /// Another mod's download goes to that mod's folder.
    pub fn move_wrong(&self, m: usize, o: usize) -> Result<String, String> {
        let r = self.move_all(&self.own_folder(m), &self.own_folder(o));
        self.forget_scans();
        let (d, o) = (&MODS[m], &MODS[o]);
        r.map_err(|bad| format!("Could not move {bad} to Mods\\{}.", o.id))?;
        Ok(format!(
            "{0} files moved to Mods\\{1}. Enable {0} from its row; {2} still needs its own download.",
            o.name, o.id, d.name
        ))
    }
    /// Everything in `from` into `to`; the name of the first that won't move.
    pub fn move_all(&self, from: &str, to: &str) -> Result<(), String> {
        list_dir(from)
            .into_iter()
            .find(|n| !self.move_file(&format!("{from}{n}"), &format!("{to}{n}")))
            .map_or(Ok(()), Err)
    }
    pub fn setup_program(&self, m: usize) -> Option<String> {
        self.scan(m).items.into_iter().map(|i| i.src).find(|s| wild("*.exe", s))
    }
    /// Turns the mod on and puts it in the game when this mode uses it. Everything was checked before.
    pub fn enable_mod(&mut self, m: usize) -> Result<String, String> {
        if let Some(why) = self.other_materia() {
            return Err(why.into());
        }
        let d = &MODS[m];
        let update = !self.vanilla() && (self.mod_on(m) || self.installed().has(m));
        self.put("Mods", d.id, "1");
        let mut notes = Notes::default();
        if self.vanilla() {
            self.apply_all().map_err(|e| format!("{}: {e}", d.name))?;
        } else {
            self.sync_mods(false, false, &mut notes).map_err(|e| format!("{}: {e}", d.name))?;
        }
        let mut msg = if d.modes & STACKS[self.stack].mask == 0 {
            format!("{} is enabled. It goes in when you use {}.", d.name, modes_text(m))
        } else {
            self.mode_notes(&mut notes);
            format!("{}{}", d.name, if update { ": the game now has the new files." } else { " enabled." })
        };
        msg += &notes.0;
        Ok(msg)
    }
    pub fn disable_mod(&mut self, m: usize) -> Result<String, String> {
        let d = &MODS[m];
        if d.kind != Kind::Files {
            return Err(format!("{} can't be disabled here.", d.name));
        }
        if let Some(why) = self.other_materia() {
            return Err(why.into());
        }
        self.put("Mods", d.id, "0");
        let mut notes = Notes::default();
        self.sync_mods(self.vanilla(), false, &mut notes).map_err(|e| format!("{}: {e}", d.name))?;
        Ok(format!("{} disabled.{}", d.name, notes.0))
    }

    // ---- Quick setup ----

    /// Mods this mode needs that are ready and not in the game yet. An optional one that is off stays off.
    pub fn quick_ready(&self) -> Vec<usize> {
        let st = self.installed();
        let out = self.left_out(&st);
        (0..MODS.len())
            .filter(|&m| {
                MODS[m].kind == Kind::Files
                    && self.need(m, &out) == Need::Required
                    && self.mod_ready(m)
                    && !(self.mod_on(m) && st.has(m))
            })
            .collect()
    }
    /// Mods this mode needs, or that are on, without a usable download.
    pub fn quick_missing(&self) -> Vec<usize> {
        let out = self.left_out(&self.installed());
        let on = |m: usize| self.mod_on(m) && MODS[m].modes & STACKS[self.stack].mask != 0 && out[m].is_empty();
        (0..MODS.len())
            .filter(|&m| {
                MODS[m].kind == Kind::Files && !self.mod_ready(m) && (self.need(m, &out) == Need::Required || on(m))
            })
            .collect()
    }

    /// For Copy report and `--status`: a line for each mod, and what else is in the game folder.
    pub fn mods_text(&self) -> String {
        let mut s = format!("Mods folder: {}\r\n", self.mods_dir());
        if !self.dlss_cfg.is_empty() {
            s += &format!("DLSS folder: {}\r\n", self.dlss_cfg);
        }
        if self.vanilla() {
            s += "VANILLA: Restore vanilla is on; Apply puts the mods back.\r\n";
        }
        let o = self.overview();
        let out = self.left_out(&self.installed());
        for (m, r) in o.rows.iter().enumerate() {
            s += &format!("{}: {} | {}", MODS[m].id, r.files.0, r.state.0);
            if !out[m].is_empty() {
                s += &format!(" | {}", out[m]);
            }
            if m != LOADER && !ieq(&self.mod_dir(m), &self.own_folder(m)) {
                s += &format!(" | in {}", self.mod_label(m));
            }
            let sc = self.scan(m);
            for (what, v) in [("left out", &sc.unknown), ("programs", &sc.programs)] {
                if !v.is_empty() {
                    s += &format!(" | {what}: {}", list_text(v, 3));
                }
            }
            s += "\r\n";
        }
        let dlss = self.dlss_in_game();
        if !dlss.is_empty() {
            s += &format!("DLSS in the game: {dlss}\r\n");
        }
        if self.scs_recorder() {
            s += "SCSKiller's recorder is on (d3d12.dll).\r\n";
        }
        for c in crate::tools::shader_caches() {
            s += &format!("Shader cache: {}{}\r\n", c.now, if c.moved { " (moved)" } else { "" });
        }
        if is_file(&self.in_game("OptiScaler.ini")) {
            s += "OptiScaler: in the game folder (Materia no longer uses it)\r\n";
        }
        if self.ffviihook() {
            s += "FFVIIHook (xinput1_3.dll): PRESENT. Remove it: FF7R Loader replaces it.\r\n";
        }
        if self.ue4ss() {
            s += "UE4SS: present. Not needed with FF7R Loader.\r\n";
        }
        if self.test_on() {
            s += "ANTI-PLACEBO TEST IS ON (Tools).\r\n";
        }
        s
    }
    pub fn ffviihook(&self) -> bool {
        // Our loader has the name in its texts too.
        let f = self.in_game(LOADER_FILE);
        has_bytes(&f, b"FFVIIHook") && !has_bytes(&f, b"FF7R Loader ")
    }
    pub fn ue4ss(&self) -> bool {
        is_file(&self.in_game("dwmapi.dll")) || is_dir(&self.in_game("ue4ss"))
    }

    // ---- versions of a download ----

    /// The file that stands for the mod's version.
    pub fn main_file(&self, m: usize, s: &ModScan) -> String {
        let of = |p: &&str| s.items.iter().find(|i| wild(p, file_part(&i.src))).map(|i| i.src.clone());
        MODS[m].main.first().and_then(|any| any.iter().find_map(of)).unwrap_or_default()
    }
    /// "3.1" (an audited build's name), "6.9.1" (the file's own version, `full` with its last part), or nothing.
    pub fn download_version(&self, m: usize, s: &ModScan, full: bool) -> String {
        if !s.build.is_empty() {
            return s.build.split(',').next().unwrap_or_default().into();
        }
        let v = self.version(&self.main_file(m, s));
        version_text(if full { v } else { v & !0xFFFF })
    }
    pub fn gpu_text(&self) -> String {
        let g = detect::gpu();
        if g.name.is_empty() {
            return "not detected".into();
        }
        let driver =
            if g.driver != 0 { format!(", driver {}.{:02}", g.driver / 100, g.driver % 100) } else { String::new() };
        format!("{} ({} GB){driver}", g.name, (g.vram_mb + 512) / 1024)
    }
}
