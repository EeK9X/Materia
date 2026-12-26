//! Install...: a downloaded archive (zip, 7z, rar; ReShade's setup is a zip inside an exe), a single mod file or an
//! unpacked folder goes into the folder of the mod it holds, without the files the game has no use for. Archives are
//! opened with Windows' own tar.exe: zip on every Windows 10 and 11, 7z and rar on newer Windows 11.
//!
//! Only the newest download of a mod is kept: what was in its folder goes to the Recycle Bin, after a question. NVIDIA
//! files are several downloads side by side: only the copies the new one brings in the same or a newer version go.

use std::collections::HashMap;
use std::os::windows::process::CommandExt;
use std::process::Command;

use appkit::sys::{Wide, system_folder};
use windows::Win32::Globalization::GetDateFormatEx;
use windows::Win32::System::Com::{COINIT_APARTMENTTHREADED, CoInitializeEx, CoUninitialize};
use windows::Win32::System::Time::FileTimeToSystemTime;
use windows::Win32::UI::Shell::*;
use windows::core::{PCWSTR, w};

use super::defs::*;
use super::scan::{ModScan, ScanState, detect_folder};
use crate::core::Core;
use crate::util::*;

/// NVIDIA's SDKs, the largest downloads, are about 1 GB.
const MAX_DOWNLOAD: u64 = 4 << 30;
/// Files the game has no use for, out of a folder that was moved here: the user's only copy, so they go to the Recycle
/// Bin with the old files.
const EXTRA: &str = "_old\\_extra\\";
const CREATE_NO_WINDOW: u32 = 0x0800_0000;

/// What a download is beside the one already there.
#[derive(Clone, Copy, PartialEq, Eq, Default, Debug)]
pub enum Verdict {
    /// Nothing there.
    #[default]
    New,
    SameFiles,
    SameVersion,
    Newer,
    Older,
    Unknown,
}
impl Verdict {
    pub fn text(self) -> &'static str {
        match self {
            Verdict::New => "new",
            Verdict::SameFiles => "same files",
            Verdict::SameVersion => "same version",
            Verdict::Newer => "newer",
            Verdict::Older => "older",
            Verdict::Unknown => "unknown version",
        }
    }
}

/// A download on its way in: opened, compared, asked about, then placed or dropped.
#[derive(Clone, Default)]
pub struct Download {
    path: String,
    pub name: String,
    pub m: usize,
    pub verdict: Verdict,
    /// Where it is unpacked, and the folder around that.
    unpacked: String,
    work: String,
    /// It was in the Mods folder already, so it was moved, not copied: from here back to `path` when it isn't used.
    moved: Option<String>,
    now: ModScan,
    new: ModScan,
    /// What it replaces, as paths in the mod's folder, and what the game has no use for.
    old: Vec<String>,
    dropped: Vec<String>,
    to: String,
}
/// A question with the two answers.
pub struct Ask {
    pub heading: String,
    pub text: String,
    pub yes: &'static str,
    pub no: &'static str,
    pub yes_default: bool,
}

fn untar(archive: &str, into: &str) -> bool {
    let Some(tar) = system_folder().map(|d| d.join("tar.exe")).filter(|t| t.is_file()) else { return false };
    if !mkdirs(into) {
        return false;
    }
    // tar refuses paths that lead out of the folder.
    let ok = Command::new(tar)
        .args(["-xf", archive, "-C", no_slash(into)])
        .creation_flags(CREATE_NO_WINDOW)
        .status()
        .is_ok_and(|s| s.success());
    ok && !list_dir(into).is_empty()
}
/// To the Recycle Bin. Windows asks first when it can only delete it for good.
pub fn recycle(path: &str) -> bool {
    let mut from: Vec<u16> = no_slash(path).encode_utf16().collect();
    from.extend([0, 0]);
    let flags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI | FOF_WANTNUKEWARNING;
    let mut op = SHFILEOPSTRUCTW {
        wFunc: FO_DELETE,
        pFrom: PCWSTR(from.as_ptr()),
        fFlags: flags.0 as u16,
        ..Default::default()
    };
    // SAFETY: the list of names ends with two zeros and outlives the call. The shell wants COM on the thread; it is
    // undone only when it was done here.
    let r = unsafe {
        let com = CoInitializeEx(None, COINIT_APARTMENTTHREADED);
        let r = SHFileOperationW(&mut op);
        if com.is_ok() {
            CoUninitialize();
        }
        r
    };
    r == 0 && !op.fAnyOperationsAborted.as_bool() && !exists(path)
}
fn file_date(p: &str) -> String {
    let Some(s) = stat(p) else { return String::new() };
    let ft =
        windows::Win32::Foundation::FILETIME { dwLowDateTime: s.time as u32, dwHighDateTime: (s.time >> 32) as u32 };
    let mut t = Default::default();
    let mut b = [0u16; 64];
    let format = Wide::new("MMM d, yyyy");
    // SAFETY: valid structures and a buffer whose length goes along.
    unsafe {
        if FileTimeToSystemTime(&ft, &mut t).is_ok() {
            GetDateFormatEx(w!("en-US"), Default::default(), Some(&t), format.p(), Some(&mut b), PCWSTR::null());
        }
    }
    appkit::sys::from_wide(&b)
}

impl Core {
    /// Unpacks the download beside the mods, finds out what it is and compares it with what is there.
    pub fn open_download(&self, path: &str) -> Result<Download, String> {
        let path = no_slash(&full_path(path)).to_string();
        let name = file_part(&path).to_string();
        let mods = self.mods_dir();
        let inside = ieq(&with_slash(parent_of(&path)), &mods);
        if !exists(&path) {
            return Err(format!("Not found: {path}"));
        }
        if ieq(&with_slash(&path), &mods) || (inside && mod_index(&name).is_some()) {
            return Err(format!("{name} is already a Mods folder. Pick its download instead."));
        }
        let linked = format!(
            "{name} has a link to another folder in it, so Materia didn't add it. Extract the download again and add that \
             folder."
        );
        if inside && has_link(&path) {
            return Err(linked); // it would be moved as it is, and tidied up behind the link
        }
        let work = format!("{mods}_adding\\");
        // A run that stopped half way may have left a download there.
        if exists(&work) && !recycle(&work) {
            return Err(
                "Couldn't clear Mods\\_adding, left from an interrupted Install\u{2026}. Move or delete that folder, \
                        then try again."
                    .into(),
            );
        }
        let is_folder = is_dir(&path);
        let stem = if is_folder { &name } else { name.rsplit_once('.').map_or(name.as_str(), |s| s.0) };
        let mut a = Download {
            unpacked: format!("{work}{stem}\\"),
            path: path.clone(),
            name: name.clone(),
            work,
            ..Default::default()
        };
        if is_folder {
            let d = with_slash(&path); // looked at before anything is copied
            if [&mods, &self.game, &self.home].iter().any(|x| starts_with_i(x, &d)) {
                return Err(format!("{name} holds more than one mod's download. Pick the mod's own folder."));
            }
            if detect_folder(&d).is_none() {
                return Err(format!(
                    "{name} isn't a mod Materia knows. Pick the folder you extracted the download to."
                ));
            }
            if tree_size(&d) > MAX_DOWNLOAD {
                return Err(format!("{name} is too big for one mod's download. Pick the mod's own folder."));
            }
        }
        let archive = matches(&name, ARCHIVE_EXT);
        let take = |a: &mut Download, at: String| {
            if inside {
                let ok = self.move_file(&path, &at);
                a.moved = ok.then_some(at);
                ok
            } else if is_folder {
                walk(&path).iter().all(|r| self.put_file(&format!("{path}\\{r}"), &format!("{}{r}", a.unpacked)))
            } else {
                self.put_file(&path, &at)
            }
        };
        let ok = if is_folder {
            let at = no_slash(&a.unpacked).to_string();
            take(&mut a, at)
        } else if (archive || wild("*.exe", &name)) && untar(&path, &a.unpacked) {
            true
        } else if archive {
            false
        } else {
            // A mod that is one file: an add-on, a setup.
            delete_tree(&a.work);
            let at = format!("{}{name}", a.unpacked);
            take(&mut a, at)
        };
        if !ok {
            let why = if archive {
                format!(
                    "Windows couldn't open {name}. Extract it (7-Zip, or right-click it and Extract All), then add the folder."
                )
            } else {
                format!("Could not copy {name} into the Mods folder.")
            };
            return Err(self.drop_download(&a, why));
        }
        if has_link(&a.unpacked) {
            return Err(self.drop_download(&a, linked));
        }
        let Some(m) = detect_folder(&a.unpacked) else {
            let why = format!(
                "{name} isn't a mod Materia knows. If it's an archive Windows can't open, extract it first and add the folder."
            );
            return Err(self.drop_download(&a, why));
        };
        a.m = m;
        a.new = self.scan_dir(m, &a.unpacked, false);
        if a.new.state == ScanState::Ready {
            // Only the files the game uses go on.
            for r in walk(&a.unpacked) {
                let p = format!("{}{r}", a.unpacked);
                if a.new.items.iter().any(|i| ieq(&i.src, &p)) {
                    continue;
                }
                let gone = if a.moved.is_some() {
                    self.move_file(&p, &format!("{}{EXTRA}{r}", a.work))
                } else {
                    delete_file(&p)
                };
                if gone {
                    a.dropped.push(r);
                }
            }
            for n in list_dir(&a.unpacked) {
                let p = format!("{}{n}", a.unpacked);
                if is_dir(&p) {
                    remove_empty_tree(&p);
                }
            }
        }
        let dest = self.own_folder(m);
        self.forget_scans();
        a.now = self.scan(m);
        a.verdict = self.compare(m, &a.now, &a.new);
        a.to = dest.clone();
        if m == NVIDIA {
            a.old = self.superseded(&dest, &a.unpacked);
            a.to = with_slash(&unique_path(&format!("{dest}{}", file_part(no_slash(&a.unpacked)))));
        } else {
            a.old = list_dir(&dest);
            if !a.old.is_empty() && a.verdict == Verdict::New {
                a.verdict = Verdict::Unknown; // something is there, whatever it is
            }
        }
        Ok(a)
    }
    /// The download isn't used: nothing of it stays, and one that was moved goes back whole. Gives `why` back.
    pub fn drop_download(&self, a: &Download, why: String) -> String {
        let mut back = true;
        if let Some(at) = &a.moved {
            for r in &a.dropped {
                back &= self.move_file(&format!("{}{EXTRA}{r}", a.work), &format!("{}{r}", a.unpacked));
            }
            back &= self.move_file(at, &a.path);
        }
        self.forget_scans();
        // The user's own files, and what the download was to replace, are never deleted.
        if !back || !walk(&format!("{}_old", a.work)).is_empty() {
            return format!("{why} Some files are still in Mods\\_adding.");
        }
        if exists(&a.work) {
            delete_tree(&a.work);
        }
        why
    }
    fn compare(&self, m: usize, now: &ModScan, new: &ModScan) -> Verdict {
        if now.state != ScanState::Ready || new.state != ScanState::Ready {
            return Verdict::New;
        }
        let sha = |p: &str| self.hashes.borrow_mut().sha256(p);
        let mut same = m == NVIDIA || now.items.len() == new.items.len();
        let (mut newer, mut older) = (false, false);
        for i in &new.items {
            let o = now.items.iter().find(|o| ieq(&o.dest, &i.dest));
            let (a, b) = (o.map_or(0, |o| self.version(&o.src)), self.version(&i.src));
            same &= o.is_some_and(|o| sha(&o.src).is_some_and(|h| Some(h) == sha(&i.src)));
            newer |= o.is_none() || b > a;
            older |= o.is_some() && b < a;
        }
        if same {
            return Verdict::SameFiles;
        }
        if m == NVIDIA {
            return match (newer, older) {
                (true, _) => Verdict::Newer,
                (_, true) => Verdict::Older,
                _ => Verdict::SameVersion,
            };
        }
        if newer_build(m, &now.build).is_some() && new.build == LUMA_NEWEST {
            return Verdict::Newer;
        }
        if newer_build(m, &new.build).is_some() && now.build == LUMA_NEWEST {
            return Verdict::Older;
        }
        match (self.version(&self.main_file(m, now)), self.version(&self.main_file(m, new))) {
            (0, _) | (_, 0) => Verdict::Unknown,
            (a, b) if b > a => Verdict::Newer,
            (a, b) if b < a => Verdict::Older,
            _ => Verdict::SameVersion,
        }
    }
    /// NVIDIA files in `dir` that the new download brings in the same or a newer version. A download with nothing else
    /// left goes whole.
    fn superseded(&self, dir: &str, new: &str) -> Vec<String> {
        let ours = |r: &String| matches(file_part(r), MODS[NVIDIA].files);
        let mut fresh: HashMap<String, u64> = HashMap::new();
        for r in walk(new).iter().filter(|r| ours(r)) {
            let v = fresh.entry(file_part(r).to_lowercase()).or_default();
            *v = (*v).max(self.version(&format!("{new}{r}")));
        }
        let mut out = Vec::new();
        for top in list_dir(dir) {
            let p = format!("{dir}{top}");
            let all: Vec<String> =
                if is_dir(&p) { walk(&p).iter().map(|r| format!("{top}\\{r}")).collect() } else { vec![top.clone()] };
            let have: Vec<String> = all.into_iter().filter(ours).collect();
            let gone: Vec<String> = have
                .iter()
                .filter(|r| {
                    let v = fresh.get(&file_part(r).to_lowercase());
                    v.is_some_and(|&v| v >= self.version(&format!("{dir}{r}")))
                })
                .cloned()
                .collect();
            if !gone.is_empty() && gone.len() == have.len() { out.push(top) } else { out.extend(gone) }
        }
        out
    }
    /// Replace what is there? None: nothing to ask, since nothing is there or NVIDIA files only add to each other.
    pub fn ask_replace(&self, a: &Download) -> Option<Ask> {
        let ask =
            |heading: String, text: String, yes, no, yes_default| Some(Ask { heading, text, yes, no, yes_default });
        let bin = if a.old.is_empty() { "" } else { " The old files go to the Recycle Bin." };
        let name = MODS[a.m].name;
        if a.m == NVIDIA {
            return match a.verdict {
                Verdict::New => None,
                Verdict::Newer if a.old.is_empty() => None,
                Verdict::Newer => ask(
                    "Update NVIDIA files?".into(),
                    format!("This download has: {}.\nIt replaces: {}.{bin}", a.new.build, list_text(&a.old, 4)),
                    "Update",
                    "Not now",
                    true,
                ),
                Verdict::Older => ask(
                    "You already have newer NVIDIA files".into(),
                    format!("Nothing in {} is newer than what you have. Add it anyway?", a.name),
                    "Add anyway",
                    "Keep mine",
                    false,
                ),
                _ => ask(
                    "You already have these NVIDIA files".into(),
                    format!("This download has the same versions: {}. Replace them anyway?", a.new.build),
                    "Replace anyway",
                    "Keep mine",
                    false,
                ),
            };
        }
        let versions = |full| (self.download_version(a.m, &a.now, full), self.download_version(a.m, &a.new, full));
        let (mut was, mut is) = versions(false);
        if was == is && !matches!(a.verdict, Verdict::SameFiles | Verdict::SameVersion) {
            (was, is) = versions(true);
        }
        let mine = format!("{name} {was}").trim_end().to_string();
        match a.verdict {
            Verdict::New => None,
            Verdict::SameFiles => ask(
                format!("You already have {}", if was.is_empty() { format!("this {name} download") } else { mine }),
                "These are the same files. Replace them anyway?".into(),
                "Replace anyway",
                "Keep mine",
                false,
            ),
            Verdict::SameVersion => ask(
                format!("You already have {mine}"),
                format!("This download is the same version, but some files are different. Replace yours anyway?{bin}"),
                "Replace anyway",
                "Keep mine",
                false,
            ),
            Verdict::Newer => ask(
                format!("Update {mine} to {is}?"),
                format!("This download is newer.{bin}"),
                "Update",
                "Not now",
                true,
            ),
            Verdict::Older => ask(
                format!("Replace {mine} with the older {is}?"),
                format!("Yours is newer.{bin}"),
                "Use the older one",
                "Keep mine",
                false,
            ),
            Verdict::Unknown => {
                let date = |s| file_date(&self.main_file(a.m, s));
                let (d1, d2) = (date(&a.now), date(&a.new));
                let when = if d1.is_empty() || d2.is_empty() || d1 == d2 {
                    "Materia can't tell which one is newer.".into()
                } else {
                    format!("Materia can't read its version. Its files are from {d2}, yours are from {d1}.")
                };
                let with = if is.is_empty() { &a.name } else { &is };
                ask(format!("Replace {mine} with {with}?"), format!("{when}{bin}"), "Replace", "Keep mine", true)
            }
        }
    }
    /// Puts the download in the mod's folder. When any step fails, the folder is as it was.
    pub fn place_download(&self, a: &Download) -> Result<String, String> {
        let d = &MODS[a.m];
        let dest = self.own_folder(a.m);
        let kept = format!("{}_old\\", a.work);
        let undo = |out: bool| {
            if out {
                _ = self.move_all(&a.to, &a.unpacked);
            }
            if !ieq(&a.to, &dest) {
                remove_dir(&a.to);
            }
            for n in a.old.iter().filter(|n| exists(&format!("{kept}{n}"))) {
                self.move_file(&format!("{kept}{n}"), &format!("{dest}{n}"));
            }
        };
        let stuck = a.old.iter().find(|n| !self.move_file(&format!("{dest}{n}"), &format!("{kept}{n}")));
        let placed = match stuck {
            Some(n) => Err(n.clone()),
            None => self.move_all(&a.unpacked, &a.to),
        };
        if let Err(bad) = placed {
            undo(stuck.is_none());
            let why =
                format!("Could not move {bad} in Mods\\{} (is a program using it?). Nothing changed there.", d.id);
            return Err(self.drop_download(a, why));
        }
        if exists(&kept) && !recycle(&kept) {
            undo(true);
            let why =
                format!("Couldn't send the old files in Mods\\{} to the Recycle Bin, so nothing changed there.", d.id);
            return Err(self.drop_download(a, why));
        }
        delete_tree(&a.work);
        self.forget_scans();
        let extra =
            if a.dropped.is_empty() { String::new() } else { format!(", not needed: {}", list_text(&a.dropped, 40)) };
        self.log(&format!("add download: {} -> Mods\\{} ({}){extra}", a.name, d.id, a.verdict.text()));
        let bin = match (a.old.is_empty(), a.moved.is_none() || a.dropped.is_empty()) {
            (true, true) => "",
            (false, true) => " The old files are in the Recycle Bin.",
            (true, false) => " The files the game doesn't use are in the Recycle Bin.",
            _ => " The old files and those the game doesn't use are in the Recycle Bin.",
        };
        Ok(format!("{} added to Mods\\{}.{bin}", d.name, d.id))
    }
}
