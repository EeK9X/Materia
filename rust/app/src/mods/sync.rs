//! Makes the game folder hold exactly what the enabled mods need. Every file put there is on the list in
//! `materia-rust\installed.txt` with the hash of its source. A game file it replaced waits in `materia-rust\backup` and
//! goes back when nothing needs its place any more. The list is saved as the work goes on, so a stop half way loses
//! nothing.

use std::io::Write;

use windows::Win32::Storage::FileSystem::MOVEFILE_REPLACE_EXISTING;

use super::defs::*;
use super::hash::{version_number, version_text};
use super::scan::{Item, ScanState, rel_to};
use crate::core::*;
use crate::detect;
use crate::ini;
use crate::options::*;
use crate::util::*;

#[derive(Clone)]
pub struct Owned {
    /// The mod's id.
    pub id: String,
    pub dest: String,
    /// Of the source; the file in the game may since hold the user's changes.
    pub sha: String,
}
#[derive(Clone)]
pub struct Backed {
    pub dest: String,
    /// Where it is, under our folder in the game.
    pub saved: String,
}
#[derive(Clone, Default)]
pub struct Installed {
    pub files: Vec<Owned>,
    pub backups: Vec<Backed>,
    /// The graphics mode whose ReShade settings are in the game folder.
    pub profile: String,
    /// The list is there but can't be read now. It knows where the game's own files are, so nothing may replace it.
    pub unread: bool,
}
impl Installed {
    pub fn has(&self, m: usize) -> bool {
        self.files.iter().any(|f| ieq(&f.id, MODS[m].id))
    }
    pub fn owned(&self, dest: &str) -> Option<usize> {
        self.files.iter().position(|f| ieq(&f.dest, dest))
    }
    pub fn backed(&self, dest: &str) -> Option<usize> {
        self.backups.iter().position(|b| ieq(&b.dest, dest))
    }
    pub fn owner(&self, dest: &str) -> Option<usize> {
        self.owned(dest).and_then(|i| mod_index(&self.files[i].id))
    }
}

/// Which enabled mods go into the game, and for the others why nothing in this mode loads them.
#[derive(Clone, Default)]
pub struct Use {
    pub on: [bool; MODS.len()],
    pub why: [&'static str; MODS.len()],
}
/// A mod whose download has files nobody checked, as paths from `root`. Apply asks about it; until the user says yes,
/// what is installed stays as it is.
#[derive(Clone)]
pub struct Held {
    pub m: usize,
    pub root: String,
    pub files: Vec<String>,
}
struct Want {
    dest: String,
    src: String,
    m: usize,
    /// The mod folder it comes from: RenoDX takes ReShade from ReShade's.
    from: usize,
    checked: bool,
    /// The file it takes the place of (Luma's own DLSS), used while this one is held.
    instead_of: Option<(String, usize)>,
    sha: String,
}

const LOADER_DEST: &str = "G\\xinput1_3.dll";
const RESHADE_DEST: &str = "G\\dxgi.dll";
const LUMA_RESHADE_DEST: &str = "G\\ReShade64.dll";
fn active_in(m: usize, stack: usize) -> bool {
    MODS[m].kind == Kind::Files && MODS[m].modes & STACKS[stack].mask != 0
}
pub fn is_config(p: &str) -> bool {
    matches(file_part(p), CONFIG_EXT)
}

impl Core {
    fn list_file(&self) -> String {
        format!("{}installed.txt", self.state_dir())
    }
    pub fn installed(&self) -> Installed {
        let mut st = Installed::default();
        let Some((t, _)) = read_text(&self.list_file()) else {
            st.unread = exists(&self.list_file());
            return st;
        };
        for l in t.lines() {
            match l.split('\t').collect::<Vec<_>>()[..] {
                ["F", id, dest, sha, ..] if safe_name(id) && safe_dest(dest) => {
                    st.files.push(Owned { id: id.into(), dest: dest.into(), sha: sha.into() });
                }
                ["B", dest, saved, ..] if safe_dest(dest) && safe_part(saved) && starts_with_i(saved, "backup\\") => {
                    st.backups.push(Backed { dest: dest.into(), saved: saved.into() });
                }
                ["R", profile, ..] if safe_name(profile) => st.profile = profile.into(),
                _ => {}
            }
        }
        st
    }
    fn save_installed(&self, st: &Installed) -> bool {
        let p = self.list_file();
        if st.files.is_empty() && st.backups.is_empty() && st.profile.is_empty() {
            return delete_file(&p);
        }
        let mut t =
            "# Materia: files it put in the game (F mod dest sha256-of-source), originals it kept (B dest saved), \
                     ReShade profile (R)\r\n"
                .to_string();
        for f in &st.files {
            t += &format!("F\t{}\t{}\t{}\r\n", f.id, f.dest, f.sha);
        }
        for b in &st.backups {
            t += &format!("B\t{}\t{}\r\n", b.dest, b.saved);
        }
        if !st.profile.is_empty() {
            t += &format!("R\t{}\r\n", st.profile);
        }
        mkdirs(&self.state_dir()) && write(&p, t)
    }
    /// One line in `materia-rust\materia.log`, which keeps its newest half when it gets long.
    pub fn log(&self, line: &str) {
        let p = format!("{}materia.log", self.state_dir());
        // Nothing goes into the folder of a game that Materia hasn't changed, or that the normal one manages.
        if !is_dir(&self.state_dir()) || self.other_materia().is_some() {
            return;
        }
        if stat(&p).is_some_and(|s| s.size > 512 * 1024)
            && let Some(d) = read(&p)
        {
            let half = &d[d.len() - 256 * 1024..];
            write(&p, &half[half.iter().position(|&b| b == b'\n').map_or(0, |i| i + 1)..]);
        }
        if let Ok(mut f) = std::fs::OpenOptions::new().append(true).create(true).open(&p) {
            _ = f.write_all(format!("{}  {line}\r\n", stamp()).as_bytes());
        }
    }
    /// `G\` is the game folder.
    pub fn dest_path(&self, dest: &str) -> String {
        format!("{}{}", self.game, &dest[2..])
    }
    pub fn put_file(&self, from: &str, to: &str) -> bool {
        // Never half a file under its own name: a stop during the copy leaves only this.
        let part = format!("{to}.materia-part");
        let ok = copy(from, &part) && rename(&part, to, MOVEFILE_REPLACE_EXISTING);
        if ok {
            self.hashes.borrow_mut().carry(from, to);
        } else {
            _ = std::fs::remove_file(&part);
        }
        ok
    }
    pub fn move_file(&self, from: &str, to: &str) -> bool {
        let ok = move_to(from, to);
        if ok {
            self.hashes.borrow_mut().carry(from, to);
        }
        ok
    }
    fn sha(&self, p: &str) -> String {
        self.hashes.borrow_mut().sha256(p).unwrap_or_default()
    }
    pub fn version(&self, p: &str) -> u64 {
        self.hashes.borrow_mut().version(p)
    }
    fn is_our_loader(&self, p: &str) -> bool {
        !matches!(detect::loader_version(p).as_str(), "" | "other")
    }
    /// Moves the game's file at `dest` into our backup. It goes on the list first, so a stop half way still knows it (an
    /// entry whose file never arrived is dropped by the next run).
    fn keep_original(&self, st: &mut Installed, dest: &str) -> bool {
        let dir = self.state_dir();
        let saved = unique_path(&format!("{dir}backup\\{dest}"))[dir.len()..].to_string();
        st.backups.push(Backed { dest: dest.into(), saved: saved.clone() });
        if self.save_installed(st) && self.move_file(&self.dest_path(dest), &format!("{dir}{saved}")) {
            self.log(&format!("kept original {dest} -> {STATE_FOLDER}\\{saved}"));
            return true;
        }
        st.backups.pop();
        false
    }

    /// `assume` counts as on and ready: the list asks what would happen if that mod were added. A mod whose download is
    /// gone but whose files are in the game counts too: they stay, so what it loads has to stay as well.
    pub fn decide_use(&self, st: &Installed, assume: Option<usize>, notes: Option<&mut Notes>) -> Use {
        let mut u = Use::default();
        for (m, on) in u.on.iter_mut().enumerate() {
            let there = || match self.scan(m).state {
                ScanState::Ready => true,
                ScanState::OldLuma => false,
                _ => st.has(m),
            };
            *on = active_in(m, self.stack) && (Some(m) == assume || (self.mod_on(m) && there()));
        }
        let mut say = Notes::default();
        let mut out = |m: usize, needs: usize, why: &'static str, note: &str| {
            if u.on[m] && !u.on[needs] {
                u.on[m] = false;
                u.why[m] = why;
                say.say(note);
            }
        };
        // Luma loads DLSS from its own folder; RenoDX loads Streamline, DLSS and DLSS 5. ReShade loads RenoDX, or runs
        // beside Luma.
        if luma_mode(self.stack) {
            out(NVIDIA, LUMA_MOD, "Needs Luma", "NVIDIA files aren't used: in this mode only Luma loads them.");
            out(RESHADE, LUMA_MOD, "Needs Luma", "ReShade isn't used: in this mode it runs beside Luma.");
        } else if self.stack == ST_DX12 {
            out(NVIDIA, RENODX, "Needs RenoDX", "NVIDIA files aren't used: in this mode only RenoDX loads them.");
            out(RESHADE, RENODX, "Needs RenoDX", "ReShade isn't used: in this mode it loads RenoDX.");
        }
        if let Some(n) = notes {
            n.0 += &say.0;
        }
        u
    }

    /// Every file the enabled mods put in the game in this mode, and the mods that wait for the user's word.
    fn wanted(&self, st: &Installed, notes: &mut Notes) -> (Vec<Want>, Vec<Held>) {
        let mut w: Vec<Want> = Vec::new();
        let sc = self.scan_all();
        let mut put = |dest: String, i: &Item, m: usize, from: usize| {
            let new = Want {
                dest,
                src: i.src.clone(),
                m,
                from,
                checked: !i.checked || i.verified,
                instead_of: None,
                sha: String::new(),
            };
            match w.iter_mut().find(|x| ieq(&x.dest, &new.dest)) {
                // Later mods win, but never with an older DLSS.
                Some(x)
                    if ngx_feature(file_part(&x.dest)).is_some() && self.version(&new.src) < self.version(&x.src) => {}
                Some(x) => {
                    let old = std::mem::replace(x, new);
                    x.instead_of = Some((old.src, old.m));
                }
                None => w.push(new),
            }
        };
        let loader = self.own_loader();
        if self.is_our_loader(&loader) {
            let i = Item { src: loader, rel: String::new(), dest: String::new(), checked: false, verified: false };
            put(LOADER_DEST.into(), &i, LOADER, LOADER);
        }
        let used = self.decide_use(st, None, Some(notes));
        let ready = |m: usize| sc[m].state == ScanState::Ready;
        for m in (0..MODS.len()).filter(|&m| used.on[m] && m != RESHADE && ready(m)) {
            for i in &sc[m].items {
                let name = file_part(&i.dest);
                if matches(name, RESHADE_PROFILE) {
                    continue; // ReShade's own settings: see sync_profile
                }
                if m == NVIDIA && used.on[LUMA_MOD] {
                    // Where Luma loads DLSS; it has its own Streamline.
                    let dir = match () {
                        _ if ieq(name, "nvngx_dlss.dll") => "DLSS",
                        _ if ieq(name, "nvngx_dlssg.dll") => "Streamline",
                        _ => continue,
                    };
                    let dest = format!("G\\Luma\\Bin\\{dir}\\{name}");
                    // Without Luma's download there is nothing to compare with: its own file stays.
                    if ready(LUMA_MOD) || st.owner(&dest) != Some(LUMA_MOD) {
                        put(dest, i, m, m);
                    }
                    continue;
                }
                put(i.dest.clone(), i, m, m);
            }
        }
        let reshade = sc[RESHADE].items.iter().find(|i| ready(RESHADE) && ieq(&i.dest, RESHADE_DEST));
        if used.on[LUMA_MOD]
            && self.mod_on(RESHADE)
            && let Some(i) = reshade
        {
            put(LUMA_RESHADE_DEST.into(), i, RESHADE, RESHADE);
        }
        if used.on[RENODX] {
            let row = if self.mod_on(RESHADE) { RESHADE } else { RENODX };
            let has = st.owner(RESHADE_DEST); // one that stays without its download
            match reshade {
                Some(i) => put(RESHADE_DEST.into(), i, row, RESHADE),
                None if has == Some(RESHADE) && row == RESHADE => {}
                None if has == Some(RENODX) && !ready(RENODX) => {}
                None => notes.say(
                    "RenoDX needs ReShade, and none is in the Mods folder. Get it with Download, then Install\u{2026} \
                     (ReShade row).",
                ),
            }
        }
        if self.scs_recorder() {
            w.retain(|x| !recorder_file(&x.dest));
            if used.on[ASYNC] {
                if is_file(&self.in_game("d3d12.scskiller-next.dll")) {
                    notes.quiet("SCSKiller's recorder runs in front of Async Shader Compile.");
                } else {
                    notes.say(
                        "Async Shader Compile is paused while SCSKiller's recorder uses d3d12.dll. Turn the recorder off and \
                         Apply.",
                    );
                }
            }
        }
        // One unchecked file holds everything from its folder: builds never mix.
        let mut held: Vec<Held> = Vec::new();
        for x in w.iter().filter(|x| !x.checked) {
            let file = rel_to(&sc[x.from].root, &x.src);
            match held.iter_mut().find(|h| h.m == x.from) {
                Some(h) => h.files.push(file),
                None => held.push(Held { m: x.from, root: sc[x.from].root.clone(), files: vec![file] }),
            }
        }
        (w, held)
    }
    /// The mods Apply has to ask about.
    pub fn held(&self) -> Vec<Held> {
        self.wanted(&self.installed(), &mut Notes::default()).1
    }

    /// `vanilla`: everything out; the originals stay in the backup, since Apply puts the mods back. `undo_all`: everything
    /// out and every original back.
    pub fn sync_mods(&self, vanilla: bool, undo_all: bool, notes: &mut Notes) -> Result<(), String> {
        if detect::game_running() {
            return Err("Close the game first.".into());
        }
        // Uninstalling still takes out what this preview put in before.
        if let Some(why) = self.other_materia().filter(|_| !undo_all) {
            return Err(why.into());
        }
        let dir = self.state_dir();
        let mut st = self.installed();
        if st.unread {
            return Err(format!(
                "Could not read {} (is another program using it?). Nothing was changed.",
                self.list_file()
            ));
        }
        // An entry whose file never arrived: an earlier run stopped half way.
        st.backups.retain(|b| exists(&format!("{dir}{}", b.saved)));
        let none = vanilla || undo_all;
        let (mut w, held) = if none { Default::default() } else { self.wanted(&st, notes) };
        let is_held = |m: usize| held.iter().any(|h| h.m == m);
        for x in &mut w {
            x.sha = self.sha(&x.src);
            if x.sha.is_empty() {
                return Err(format!("Could not read {}.", x.src));
            }
        }
        // What is held isn't copied. A file that is installed stays as it is; otherwise the one it would have replaced goes
        // there, or nothing.
        w.retain_mut(|x| {
            if !is_held(x.from) {
                return true;
            }
            if let Some(o) = st.owned(&x.dest)
                && is_file(&self.dest_path(&x.dest))
            {
                x.sha.clone_from(&st.files[o].sha);
                return true;
            }
            match x.instead_of.take() {
                Some((src, m)) if !is_held(m) => {
                    (x.sha, x.src, x.m) = (self.sha(&src), src, m);
                    !x.sha.is_empty()
                }
                _ => false,
            }
        });
        let (mut removed, mut added, mut restored) = (0, 0, 0);
        let mut failed = None;

        // A mod that is on for this mode but has no usable download keeps what it has installed (the program started from
        // another folder, the Mods folder moved): only turning it off or changing the mode takes it out. One that nothing in
        // this mode loads isn't kept.
        let stays = |m: usize| {
            !none
                && self.mod_on(m)
                && active_in(m, self.stack)
                && !matches!(self.scan(m).state, ScanState::OldLuma)
                && (self.scan(m).state != ScanState::Ready || is_held(m))
                && self.decide_use(&st, Some(m), None).why[m].is_empty()
        };
        let stays: Vec<bool> = (0..MODS.len()).map(stays).collect();
        let mut kept_reshade = false;
        let mut kept = [false; MODS.len()];

        // 1. Files of ours that nothing wants any more, or that now come from another copy.
        let mut i = 0;
        while i < st.files.len() {
            let f = st.files[i].clone();
            let want = w.iter().find(|x| ieq(&x.dest, &f.dest));
            let owner = mod_index(&f.id);
            if let Some(x) = want
                && x.sha == f.sha
            {
                st.files[i].id = MODS[x.m].id.into(); // the same file, maybe for another mod
                i += 1;
                continue;
            }
            if let Some(m) = owner.filter(|&m| want.is_none() && m != LOADER && stays[m]) {
                kept[m] = self.scan(m).state != ScanState::Ready;
                kept_reshade |= (ieq(&f.dest, RESHADE_DEST) && m != LUMA_MOD) || ieq(&f.dest, LUMA_RESHADE_DEST);
                i += 1;
                continue;
            }
            if self.scs_recorder() && recorder_file(&f.dest) {
                i += 1;
                continue; // the recorder's now
            }
            let p = self.dest_path(&f.dest);
            if is_file(&p) {
                let mine = self.sha(&p) == f.sha || (owner == Some(LOADER) && self.is_our_loader(&p));
                let ok = if mine {
                    delete_file(&p)
                } else if undo_all && owner == Some(LOADER) {
                    true // another program's loader by now: it stays
                } else if (want.is_some() || undo_all) && !is_config(&p) {
                    // Somebody replaced it by hand: theirs isn't ours to delete.
                    let aside = unique_path(&format!("{dir}set-aside\\{}", f.dest));
                    let ok = self.move_file(&p, &aside);
                    if ok {
                        self.log(&format!("set aside {} (changed by hand)", f.dest));
                    }
                    ok
                } else {
                    // The user's changes wait until the mod comes back.
                    self.move_file(&p, &format!("{dir}keep\\{}\\{}", f.id, f.dest))
                };
                if !ok {
                    failed = Some(format!("Could not remove {p}. Close any program using it, then try again."));
                    i += 1;
                    continue;
                }
            }
            st.files.remove(i);
            removed += 1;
            self.log(&format!("removed {} ({})", f.dest, f.id));
            if want.is_none() {
                self.prune(parent_of(&p));
            }
        }
        self.drop_own_luma_toml();
        self.save_installed(&st);

        // 2. What the mods need.
        for x in &w {
            let p = self.dest_path(&x.dest);
            let id = MODS[x.m].id;
            if let Some(o) = st.owned(&x.dest) {
                let taken = x.m == LOADER && is_file(&p) && !self.is_our_loader(&p);
                if is_file(&p) && !taken {
                    continue; // there already, maybe with the user's changes
                }
                st.files.remove(o); // deleted by hand, or another mod took the loader's name
            }
            let entry = Owned { id: id.into(), dest: x.dest.clone(), sha: x.sha.clone() };
            if exists(&p) {
                if self.sha(&p) == x.sha {
                    st.files.push(entry);
                    continue;
                }
                let older = x.m == LOADER && self.is_our_loader(&p);
                if !older {
                    let ok = if st.backed(&x.dest).is_none() {
                        self.keep_original(&mut st, &x.dest)
                    } else {
                        self.move_file(&p, &unique_path(&format!("{dir}set-aside\\{}", x.dest)))
                    };
                    if !ok {
                        failed = Some(format!("Could not move aside {p}."));
                        continue;
                    }
                    if test_env("MATERIA_TEST_STOP").as_deref() == Some("after-backup") {
                        self.log("stopped by MATERIA_TEST_STOP");
                        std::process::exit(99);
                    }
                }
            }
            // On the list first: a stop here leaves an entry without a file, which the next run copies again.
            st.files.push(entry);
            if !self.save_installed(&st) || !self.put_file(&x.src, &p) {
                st.files.pop();
                failed = Some(format!("Could not copy {} to {p}.", x.src));
                continue;
            }
            added += 1;
            self.log(&format!("installed {} ({id})", x.dest));
            let edited = format!("{dir}keep\\{id}\\{}", x.dest);
            if is_file(&edited) && delete_file(&p) {
                self.move_file(&edited, &p);
                self.prune(parent_of(&edited));
            }
        }

        // 3. ReShade's settings follow the mode.
        let reshade = kept_reshade
            || w.iter().any(|x| (ieq(&x.dest, RESHADE_DEST) && x.m != LUMA_MOD) || ieq(&x.dest, LUMA_RESHADE_DEST));
        let profile = STACKS[self.stack].folder.filter(|_| reshade).unwrap_or_default();
        self.sync_profile(&mut st, profile);
        // 4. Originals whose place is free go back. ReShade's own settings wait while one of ours is in the game.
        if undo_all || !vanilla {
            let mut i = 0;
            while i < st.backups.len() {
                let Backed { dest, saved } = st.backups[i].clone();
                let p = self.dest_path(&dest);
                let needed = st.owned(&dest).is_some()
                    || (!st.profile.is_empty() && matches(&dest[2..], RESHADE_PROFILE))
                    || w.iter().any(|x| ieq(&x.dest, &dest));
                if needed || exists(&p) || !self.move_file(&format!("{dir}{saved}"), &p) {
                    i += 1;
                    continue;
                }
                self.log(&format!("put back {dest}"));
                st.backups.remove(i);
                restored += 1;
            }
        }
        if !self.save_installed(&st) {
            return Err(format!("Could not write {}.", self.list_file()));
        }
        let names = |on: &dyn Fn(usize) -> bool| {
            (0..MODS.len()).filter(|&m| on(m)).map(|m| MODS[m].name).collect::<Vec<_>>().join(", ")
        };
        let kept = names(&|m| kept[m]);
        if !kept.is_empty() {
            let from = self.mods_dir();
            notes.say(format!("Still in the game, though missing from {from}: {kept}. Turn the mod off to remove it."));
        }
        let waiting = names(&is_held);
        if !waiting.is_empty() {
            notes.say(format!("Not updated yet (unverified files): {waiting}. Apply asks about them."));
        }
        if added + removed + restored > 0 {
            notes.quiet(format!("Mod files: {added} added, {removed} removed, {restored} originals put back."));
        }
        failed.map_or(Ok(()), Err)
    }
    /// Removes empty folders from `dir` up to the game folder.
    fn prune(&self, mut dir: &str) {
        let game = no_slash(&self.game);
        while dir.len() > game.len() && starts_with_i(dir, &self.game) && remove_dir(dir) {
            dir = parent_of(dir);
        }
    }

    /// Each mode has its own ReShade settings: those of a mode that isn't in use wait in `materia-rust\reshade\<mode>`.
    /// Settings the user had before are originals, and a mode's first ones start as a copy of them.
    fn sync_profile(&self, st: &mut Installed, target: &str) {
        if ieq(&st.profile, target) {
            return;
        }
        let store = |mode: &str| format!("{}reshade\\{mode}\\", self.state_dir());
        let was = st.profile.clone();
        if !was.is_empty() {
            for n in list_files(&self.game, "*").iter().filter(|n| matches(n, RESHADE_PROFILE)) {
                self.move_file(&self.in_game(n), &format!("{}{n}", store(&was)));
            }
        }
        if !target.is_empty() {
            if was.is_empty() {
                for n in RESHADE_PROFILE {
                    let dest = format!("G\\{n}");
                    if is_file(&self.in_game(n)) && st.backed(&dest).is_none() {
                        self.keep_original(st, &dest);
                    }
                }
            }
            let from = store(target);
            if is_dir(&from) {
                for n in list_files(&from, "*").iter().filter(|n| !exists(&self.in_game(n))) {
                    self.move_file(&format!("{from}{n}"), &self.in_game(n));
                }
                remove_dir(&from);
            } else {
                for n in ["ReShade.ini", "ReShadePreset.ini"] {
                    if let Some(b) = st.backed(&format!("G\\{n}"))
                        && !exists(&self.in_game(n))
                    {
                        self.put_file(&format!("{}{}", self.state_dir(), st.backups[b].saved), &self.in_game(n));
                    }
                }
            }
            if !was.is_empty() {
                self.carry_reshade_keys(&format!("{}ReShade.ini", store(&was)));
            }
        }
        let name = |p: &str| if p.is_empty() { "-".to_string() } else { p.to_string() };
        self.log(&format!("ReShade settings: {} -> {}", name(&was), name(target)));
        st.profile = target.into();
    }
    /// The keys and the screenshot folder belong to the player, not to a mode: they follow from the mode just left.
    fn carry_reshade_keys(&self, from: &str) {
        let to = self.in_game("ReShade.ini");
        let Some((a, ea)) = read_text(from) else { return };
        let (old, eb) = if is_file(&to) {
            let Some(t) = read_text(&to) else { return };
            t
        } else {
            (String::new(), ea)
        };
        if ea == Enc::Utf16 || eb == Enc::Utf16 {
            return;
        }
        let mut b = old.clone();
        for name in ["INPUT", "SCREENSHOT"] {
            if let Some(r) = section(&a, name) {
                let mut sec = a[r].to_string();
                if !sec.ends_with('\n') {
                    sec += "\r\n";
                }
                match section(&b, name) {
                    Some(r) => b.replace_range(r, &sec),
                    None => {
                        if !b.is_empty() && !b.ends_with('\n') {
                            b += "\r\n";
                        }
                        b += &sec;
                    }
                }
            }
        }
        if b != old && write(&to, encode(&b, eb)) {
            self.log("ReShade keys carried over");
        }
    }

    // ---- settings of the mods themselves ----

    pub fn luma_dir(&self) -> String {
        self.in_game("Luma\\")
    }
    /// Bloom and Vignette win over Luma's and RenoDX's own sliders: Off writes 0, Game default takes the key out. A change
    /// in their menus lasts until the next Apply.
    fn effect(&self, key: &str) -> Option<&'static str> {
        (self.picked(key) == 1).then_some("0")
    }
    /// Before Luma's first run there is no Luma.toml: Materia starts it, and Luma adds the rest.
    fn write_luma_toml(&self, notes: &mut Notes) {
        let f = format!("{}Luma.toml", self.luma_dir());
        let (mut t, enc) = if is_file(&f) {
            let Some(t) = read_text(&f) else { return };
            t
        } else if is_dir(&format!("{}Bin", self.luma_dir())) {
            (String::new(), Enc::Utf8)
        } else {
            return;
        };
        let model = letter(self.dlss_preset()).map(|c| format!("\"{c}\""));
        if !put_luma_keys(&mut t, self.effect("Bloom"), self.effect("Vignette"), model.as_deref()) {
            return;
        }
        if !t.contains('=') {
            delete_file(&f); // no settings left in it
        } else if !write(&f, encode(&t, enc)) {
            notes.say("Couldn't update Luma\\Luma.toml, so Luma keeps its own bloom, vignette and DLSS model.");
        }
    }
    /// Luma is out and its Luma.toml holds nothing but our keys: it never ran, so the file goes too. With settings of
    /// Luma's in it, it waits for Luma's return.
    fn drop_own_luma_toml(&self) {
        let dir = self.luma_dir();
        let f = format!("{dir}Luma.toml");
        if is_dir(&format!("{dir}Bin")) || !is_file(&f) {
            return;
        }
        if let Some((mut t, _)) = read_text(&f) {
            put_luma_keys(&mut t, None, None, None);
            if !t.contains('=') {
                delete_file(&f);
                remove_dir(&dir);
            }
        }
    }
    pub fn luma_settings(&self, notes: &mut Notes) {
        if !self.mod_on(LUMA_MOD) {
            return;
        }
        self.put("Configurator", "LumaUsed", "1"); // so that uninstalling takes its settings and log too
        self.write_luma_toml(notes);
        let model = self.dlss_preset();
        let v = self.version(&format!("{}Bin\\DLSS\\nvngx_dlss.dll", self.luma_dir()));
        if luma_mode(self.stack) && matches!(model, 12 | 13) && v != 0 && v < version_number(310, 5) {
            notes.say(format!(
                "DLSS model {} needs DLSS 310.5 or newer. Add a newer nvngx_dlss.dll to NVIDIA files (Mods tab).",
                letter(model).unwrap_or_default()
            ));
        }
    }
    /// RenoDX keeps its sliders in the DX12 mode's ReShade.ini, in every `[renodx-preset<n>]`.
    pub fn renodx_settings(&self, notes: &mut Notes) {
        if !self.mod_on(RENODX) {
            return;
        }
        let ini = if ieq(&self.installed().profile, "DX12") {
            self.in_game("ReShade.ini")
        } else {
            format!("{}reshade\\DX12\\ReShade.ini", self.state_dir())
        };
        let Some((mut t, enc)) = read_text(&ini) else { return }; // ReShade makes it on the first DX12 run
        let old = t.clone();
        let names = |l: &str| Some(l.strip_prefix('[')?.split_once(']')?.0.to_string());
        let mut secs: Vec<String> = t.lines().filter_map(names).filter(|n| n.starts_with("renodx-preset")).collect();
        if secs.is_empty() {
            secs.push("renodx-preset1".into());
        }
        for s in &secs {
            ini::put(&mut t, s, "FXBloom", self.effect("Bloom"), "=");
            ini::put(&mut t, s, "FXVignette", self.effect("Vignette"), "=");
        }
        if t != old && !write(&ini, encode(&t, enc)) {
            notes.say("Couldn't update ReShade.ini for RenoDX, so it keeps its own bloom and vignette.");
        }
    }

    /// What the chosen mode still lacks after a sync.
    pub fn mode_notes(&self, notes: &mut Notes) {
        let st = self.installed();
        if luma_mode(self.stack) && !st.has(LUMA_MOD) {
            notes.say(if self.scan(LUMA_MOD).state == ScanState::OldLuma {
                "Mods\\Luma holds the old, ReShade-based Luma, which Materia no longer uses. Get Luma 3.x with Download on its row."
            } else {
                "Luma isn't enabled, so this mode has no DLSS or HDR yet. Set it up on the Mods tab."
            });
        }
        if self.stack != ST_DX12 {
            return;
        }
        if !st.has(ASYNC) && !self.scs_recorder() {
            notes.say("Async Shader Compile isn't enabled, so DX12 may stutter. Set it up on the Mods tab.");
        }
        if !st.has(RENODX) || !detect::gpu().nvidia {
            return; // nothing to add on another card
        }
        let sl = self.in_game("sl.interposer.dll");
        if !is_file(&sl) {
            notes.say(
                "RenoDX's DLAA, frame generation and DLSS 5 need NVIDIA Streamline (NVIDIA files), which isn't in the game. \
                 HDR works without it.",
            );
            return;
        }
        if !is_file(&self.in_game("nvngx_dlssnr.dll")) {
            notes.say(
                "RenoDX's DLSS 5 needs nvngx_dlssnr.dll in NVIDIA files, which isn't there. RTX 20-40 cards need the patched \
                 one.",
            );
            return;
        }
        let driver = detect::gpu().driver;
        if driver != 0 && driver < 61664 {
            notes.say(format!(
                "DLSS 5 needs NVIDIA driver 616.64 or newer, and this PC has {}.{:02}. Update it in the NVIDIA app.",
                driver / 100,
                driver % 100
            ));
        }
        let v = self.version(&sl);
        if v != 0 && v < version_number(2, 14) {
            notes.say(
                "DLSS 5 needs NVIDIA Streamline 2.14 or newer, and the one in the game is older. Add a newer one to NVIDIA files \
                 (Mods tab).",
            );
        }
    }
    /// The DLSS files the game loads: "SR 310.6.0 (Luma)".
    pub fn dlss_in_game(&self) -> String {
        const PLACES: [&str; 6] = [
            "nvngx_dlss.dll",
            "nvngx_dlssg.dll",
            "nvngx_dlssd.dll",
            "nvngx_dlssnr.dll",
            "Luma\\Bin\\DLSS\\nvngx_dlss.dll",
            "Luma\\Bin\\Streamline\\nvngx_dlssg.dll",
        ];
        let st = self.installed();
        let one = |n: &&str| {
            let p = self.in_game(n);
            let what = ngx_feature(file_part(n)).filter(|_| is_file(&p))?;
            let v = version_text(self.version(&p));
            let from = st.owned(&format!("G\\{n}")).map_or(String::new(), |o| format!(" ({})", st.files[o].id));
            Some(format!("{what} {}{from}", if v.is_empty() { "?" } else { &v }))
        };
        PLACES.iter().filter_map(one).collect::<Vec<_>>().join(", ")
    }

    // ---- SCSKiller's files in the game folder ----

    /// Its recorder is on: then d3d12.dll and d3d11.dll are its own.
    pub fn scs_recorder(&self) -> bool {
        is_file(&self.in_game("scskiller.cfg")) || is_file(&self.in_game("scskiller.ini"))
    }
    /// Files SCSKiller owns; Materia never moves or deletes them.
    pub fn scs_file(&self, f: &str) -> bool {
        const PRELOAD: &str = "SCSKiller recorder preloader";
        let preloader = || {
            let wide: Vec<u8> = PRELOAD.encode_utf16().flat_map(u16::to_le_bytes).collect();
            read(&self.in_game(f))
                .is_some_and(|d| find_bytes(&d, PRELOAD.as_bytes()).is_some() || find_bytes(&d, &wide).is_some())
        };
        matches(f, &["scskiller*", "*.scskiller-next.dll", "amd_ags_x64_scskiller.dll"])
            || (self.scs_recorder() && matches(f, &["d3d12.dll", "d3d11.dll", "d3d12-original.dll"]))
            || (matches(f, &["version.dll", "winmm.dll", "dinput8.dll"]) && preloader())
    }
}

fn recorder_file(dest: &str) -> bool {
    ieq(dest, "G\\d3d12.dll") || ieq(dest, "G\\d3d11.dll")
}
/// The list is a text file anybody can edit: a path in it never leads out of the folder it belongs to.
fn safe_part(p: &str) -> bool {
    // A name that ends with a dot or a space is another one to Windows; ".." is one of those.
    !p.contains(['/', ':', '*', '?', '"', '<', '>', '|'])
        && p.split('\\').all(|x| !x.is_empty() && !x.ends_with(['.', ' ']))
}
fn safe_name(p: &str) -> bool {
    safe_part(p) && !p.contains('\\')
}
fn safe_dest(d: &str) -> bool {
    d.strip_prefix("G\\").is_some_and(safe_part)
}
fn letter(model: u32) -> Option<char> {
    (1..=26).contains(&model).then(|| (b'A' + model as u8 - 1) as char)
}
fn put_luma_keys(t: &mut String, bloom: Option<&str>, vignette: Option<&str>, model: Option<&str>) -> bool {
    let a = ini::put(t, "Game.PostProcessing", "FXBloom", bloom, " = ");
    let b = ini::put(t, "Game.PostProcessing", "FXVignette", vignette, " = ");
    ini::put(t, "Luma.SuperResolution", "DlssPreset", model, " = ") || a || b
}
/// Where a section is in an ini text, from its header to the next one.
fn section(t: &str, name: &str) -> Option<std::ops::Range<usize>> {
    let head = format!("[{name}]");
    let at = if t.starts_with(&head) { 0 } else { t.find(&format!("\n{head}"))? + 1 };
    Some(at..t[at + 1..].find("\n[").map_or(t.len(), |i| at + 1 + i + 1))
}
