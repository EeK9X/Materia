//! What a mod's folder holds: its files, whether they are complete, and whether each one was checked.

use super::defs::*;
use super::hash::version_text;
use crate::core::Core;
use crate::util::*;

#[derive(Clone, Copy, PartialEq, Eq, Default, Debug)]
pub enum ScanState {
    #[default]
    Empty,
    /// Only an archive that wasn't unpacked.
    Zip,
    Missing,
    /// Another mod's files.
    Wrong,
    /// The older Luma that ran in ReShade, which Materia doesn't use.
    OldLuma,
    Ready,
}
#[derive(Clone, Debug)]
pub struct Item {
    pub src: String,
    /// Its path in the mod as packed.
    pub rel: String,
    /// Where it goes: `G\` and a path in the game folder.
    pub dest: String,
    /// A program file, so it is checked; and whether it passed.
    pub checked: bool,
    pub verified: bool,
}
#[derive(Clone, Default)]
pub struct ModScan {
    pub state: ScanState,
    pub root: String,
    pub items: Vec<Item>,
    /// The name of the build: an audited one's, or the versions of NVIDIA's files.
    pub build: String,
    pub missing: Vec<String>,
    pub other: Option<usize>,
    pub archive: String,
    pub unknown: Vec<String>,
    pub programs: Vec<String>,
    pub unverified: Vec<String>,
    /// Missing files that lie loose in the Mods folder.
    pub loose: Vec<String>,
    /// Files the user chose to trust.
    pub approved: usize,
}
/// Which mods the other folders in the Mods folder hold, by their files.
#[derive(Clone, Default)]
pub struct Library {
    found: Vec<String>,
    /// Every folder with NVIDIA files: that mod takes the newest of all.
    nvidia: Vec<String>,
}

/// Development builds and other processors' files in an SDK are never used.
fn dev_path(rel: &str) -> bool {
    const DEV: [&str; 5] = ["development", "dev", "debug", "symbols", "x86"];
    rel.split('\\').any(|p| DEV.iter().any(|d| ieq(d, p)) || contains_i(p, "arm64") || contains_i(p, "aarch64"))
}
/// The source code of a Git LFS repository (NVIDIA's DLSS SDK) holds small texts in place of the files.
fn lfs_pointer(p: &str) -> bool {
    stat(p).is_some_and(|s| s.size <= 1024) && read(p).is_some_and(|d| d.starts_with(b"version https://git-lfs."))
}
/// A path as the user sees it: from `root`, or whole when it is elsewhere (the DLSS folder).
pub fn rel_to(root: &str, src: &str) -> String {
    if starts_with_i(src, root) { src[root.len()..].into() } else { src.into() }
}
pub fn from_rel(root: &str, rel: &str) -> String {
    if rel.get(1..2) == Some(":") || rel.starts_with("\\\\") { rel.into() } else { format!("{root}{rel}") }
}
/// Which mod a folder holds. The most specific first: dxgi.dll alone is ReShade, with Luma's files it is Luma, and the
/// NVIDIA files in a Luma download belong to Luma.
pub fn detect_folder(dir: &str) -> Option<usize> {
    let all = walk(dir);
    // Luma 3.x carries Streamline and DLSS too. An add-on of the older Luma: its row says that it isn't used.
    if all.iter().any(|r| wild("*Bin\\DXC\\dxcompiler.dll", r)) {
        return Some(LUMA_MOD);
    }
    let names: Vec<&str> = all.iter().filter(|r| !dev_path(r)).map(|r| file_part(r)).collect();
    if names.iter().any(|n| wild("Luma*.addon*", n)) {
        return Some(LUMA_MOD);
    }
    [LUMA_MOD, RENODX, ASYNC, FF7FIX, SCSKILLER, NVIDIA, RESHADE]
        .into_iter()
        .find(|&m| has_main(&MODS[m], |p| names.iter().any(|n| wild(p, n))))
}

impl Core {
    pub fn forget_scans(&self) {
        self.scans.replace(vec![None; MODS.len()]);
        self.library.take();
    }
    /// What the mod's folder holds. Kept until [`Core::forget_scans`].
    pub fn scan(&self, m: usize) -> ModScan {
        if let Some(Some(s)) = self.scans.borrow().get(m) {
            return s.clone();
        }
        let s = self.scan_dir(m, &self.mod_dir(m), true);
        self.scans.borrow_mut()[m] = Some(s.clone());
        s
    }
    pub fn scan_all(&self) -> Vec<ModScan> {
        (0..MODS.len()).map(|m| self.scan(m)).collect()
    }
    fn library(&self) -> Library {
        self.library
            .borrow_mut()
            .get_or_insert_with(|| {
                let mut lib = Library { found: vec![String::new(); MODS.len()], nvidia: Vec::new() };
                let mut when = [0; MODS.len()];
                let dir = self.mods_dir();
                for n in list_dir(&dir) {
                    let p = format!("{dir}{n}\\");
                    // A folder named after a mod is that mod's; "_adding" is Materia's own.
                    if !is_dir(&p) || mod_index(&n).is_some() || n.starts_with('_') {
                        continue;
                    }
                    let Some(m) = detect_folder(&p) else { continue };
                    if m == NVIDIA {
                        lib.nvidia.push(p.clone());
                    }
                    // Several: the newest.
                    let t = stat(&p).map_or(0, |s| s.time);
                    if lib.found[m].is_empty() || t > when[m] {
                        (lib.found[m], when[m]) = (p, t);
                    }
                }
                lib
            })
            .clone()
    }
    /// The mod's folder: the one named after it, or one in the Mods folder that holds its files.
    pub fn mod_dir(&self, m: usize) -> String {
        let own = format!("{}{}\\", self.mods_dir(), MODS[m].id);
        if !list_dir(&own).is_empty() {
            return own;
        }
        let found = self.library().found.swap_remove(m);
        if found.is_empty() { own } else { found }
    }
    /// That folder as the user sees it: "Mods\Luma".
    pub fn mod_label(&self, m: usize) -> String {
        format!("Mods\\{}", file_part(no_slash(&self.mod_dir(m))))
    }
    /// The folders in `dir` that are mods: named after one or, with `recognized`, with a mod's files. Everything else in
    /// a picked folder is the user's own, and so is the DLSS folder, which other games use too.
    pub fn mod_folders(&self, dir: &str, recognized: bool) -> Vec<String> {
        let dir = with_slash(dir);
        let mut v = list_dir(&dir);
        v.retain(|n| {
            let p = format!("{dir}{n}\\");
            let shared = !self.dlss_cfg.is_empty() && is_under(&self.dlss_cfg, &p);
            !shared
                && is_dir(&p)
                && match mod_index(n) {
                    Some(m) => MODS[m].kind != Kind::Status,
                    None => recognized && !n.starts_with('_') && detect_folder(&p).is_some(),
                }
        });
        v
    }
    /// What `dir` holds of mod `m`. `library`: the other folders with NVIDIA files count too.
    pub fn scan_dir(&self, m: usize, dir: &str, library: bool) -> ModScan {
        let mut s = ModScan::default();
        let d = &MODS[m];
        if d.kind == Kind::Status || !is_dir(dir) {
            return s;
        }
        // Start where the mod's files start: past single folders around them and the game's own folder layout.
        let mut root = with_slash(dir);
        for _ in 0..4 {
            let win64 = format!("{root}End\\Binaries\\Win64\\");
            if is_dir(&win64) {
                root = win64;
                break;
            }
            let mut real = list_dir(&root);
            real.retain(|n| !matches(n, DOC_EXT) && !matches(n, ARCHIVE_EXT));
            match &real[..] {
                [n] if is_dir(&format!("{root}{n}")) && !matches(&format!("{n}\\x"), d.files) => {
                    root = format!("{root}{n}\\");
                }
                _ => break,
            }
        }
        s.root.clone_from(&root);
        let there = |p: &str| is_dir(&format!("{root}{p}"));
        // Luma packs dxgi.dll beside a Luma folder. When that folder's insides lie here on their own, they still go there.
        let inner = m == LUMA_MOD && !there("Luma") && there("Bin") && (there("Shaders") || there("Bin\\DXC"));
        let beside =
            |r: &str| ieq(r, "dxgi.dll") || !r.contains('\\') && (matches(r, DOC_EXT) || matches(r, PROGRAM_EXT));
        let packed = |r: &str| if inner && !beside(r) { format!("Luma\\{r}") } else { r.to_string() };
        let flat = m == NVIDIA; // taken by name from anywhere and installed side by side
        let own = |r: &str| if flat { matches(file_part(r), d.files) } else { matches(&packed(r), d.files) };

        let all = walk(&root);
        let outside = walk(dir);
        for r in &outside {
            let name = file_part(r);
            if matches(name, PROGRAM_EXT) && !matches(name, d.files) {
                s.programs.push(r.clone());
            }
            if matches(name, ARCHIVE_EXT) && s.archive.is_empty() {
                s.archive = name.into();
            }
        }
        let mut srcs: Vec<String> = all.iter().map(|r| format!("{root}{r}")).collect();
        if library && flat {
            let extra =
                self.library().nvidia.into_iter().chain((!self.dlss_cfg.is_empty()).then(|| self.dlss_cfg.clone()));
            for x in extra.filter(|x| !ieq(x, dir) && !ieq(x, &root)) {
                srcs.extend(walk(&x).iter().map(|r| format!("{x}{r}")));
            }
        }
        if srcs.is_empty() && outside.is_empty() {
            return s;
        }
        if m == LUMA_MOD
            && !inner
            && all.iter().any(|r| wild("Luma*.addon*", file_part(r)))
            && !all.iter().any(|r| wild("Luma\\Bin\\*", r))
        {
            s.state = ScanState::OldLuma;
            return s;
        }

        for src in srcs {
            let r = rel_to(&root, &src);
            let name = file_part(&r).to_string();
            let extra = matches(&name, DOC_EXT) || matches(&name, ARCHIVE_EXT) || matches(&name, PROGRAM_EXT);
            if wild("Luma\\Licenses\\*", &packed(&r)) {
                continue;
            }
            if flat && wild("nvngx_*.dll", &name) && !matches(&name, d.files) {
                continue; // Ray Reconstruction and others: the game has no use for them
            }
            if matches(&name, BINARY_EXT) && lfs_pointer(&src) {
                s.unknown.push(format!("{r} (Git LFS placeholder, not the file)"));
                continue;
            }
            if flat && (dev_path(&r) || !matches(&name, d.files)) {
                if !r.contains('\\') && !extra {
                    s.unknown.push(r);
                }
                continue;
            }
            if !own(&r) || matches(&name, ARCHIVE_EXT) {
                if !extra {
                    s.unknown.push(r);
                }
                continue;
            }
            let rel = packed(&r);
            let to = match () {
                _ if ieq(&name, "ReShade64.dll") => "dxgi.dll", // ReShade's own name, and the one the game loads
                _ if flat => &name,
                _ => &rel,
            };
            let dest = format!("G\\{to}");
            if let Some(o) = s.items.iter_mut().find(|o| ieq(&o.dest, &dest)) {
                // Several versions of one NVIDIA file: the newest.
                let mut h = self.hashes.borrow_mut();
                if flat && h.version(&src) > h.version(&o.src) {
                    o.src = src;
                }
                continue;
            }
            s.items.push(Item { src, rel, dest, checked: false, verified: false });
        }

        for any in d.main {
            if any.iter().any(|p| s.items.iter().any(|i| wild(p, file_part(&i.src)))) {
                continue;
            }
            s.missing.push(any.join(" or "));
            if !s.items.is_empty() {
                let loose = |p: &&&str| !p.contains('*') && is_file(&format!("{}{p}", self.mods_dir()));
                s.loose.extend(any.iter().find(loose).map(|p| p.to_string()));
            }
        }
        if !s.missing.is_empty() {
            s.state = if s.items.is_empty() && !s.archive.is_empty() && s.unknown.is_empty() {
                ScanState::Zip
            } else {
                ScanState::Missing
            };
            if s.state == ScanState::Missing && s.loose.is_empty() {
                // Another mod's files? Files this mod packs itself don't count: Luma carries Streamline and DLSS.
                let has = |p: &str| all.iter().any(|r| wild(p, file_part(r)) && !own(r));
                s.other = (0..MODS.len()).find(|&o| o != m && MODS[o].kind == Kind::Files && has_main(&MODS[o], has));
                if s.other.is_some() {
                    s.state = ScanState::Wrong;
                } else if s.items.is_empty() && s.unknown.is_empty() && s.archive.is_empty() {
                    s.state = ScanState::Empty;
                }
            }
            return s;
        }
        s.state = ScanState::Ready;
        self.verify(m, &mut s);
        s
    }
    /// Checks each program file: an audited build, NVIDIA's signature, or one the user trusts.
    fn verify(&self, m: usize, s: &mut ModScan) {
        let mut h = self.hashes.borrow_mut();
        for i in &mut s.items {
            let name = file_part(&i.rel);
            if !matches(name, BINARY_EXT) {
                continue;
            }
            i.checked = true;
            let sha = h.sha256(&i.src).unwrap_or_default();
            let known =
                KNOWN.iter().find(|k| k.m == m && k.sha == sha && ieq(k.file, if m == NVIDIA { name } else { &i.rel }));
            if let Some(k) = known {
                i.verified = true;
                if s.build.is_empty() {
                    s.build = k.build.into();
                }
            } else if (wild("nvngx_*.dll", name) || wild("sl.*.dll", name)) && h.nvidia_signed(&i.src) {
                i.verified = true;
            } else if !sha.is_empty() && !self.app_get("Approved", &sha).is_empty() {
                i.verified = true;
                s.approved += 1;
            }
            if !i.verified {
                s.unverified.push(rel_to(&s.root, &i.src));
            }
        }
        if m == NVIDIA {
            let parts = s.items.iter().filter_map(|i| {
                let n = file_part(&i.src);
                let what = if ieq(n, "sl.interposer.dll") { Some("Streamline") } else { ngx_feature(n) }?;
                let v = version_text(h.version(&i.src));
                (!v.is_empty()).then(|| format!("{what} {v}"))
            });
            s.build = parts.collect::<Vec<_>>().join(", ");
        }
    }
    /// Remembers files the user trusts although nobody checked them.
    pub fn trust(&mut self, m: usize, root: &str, files: &[String]) {
        for r in files {
            let src = from_rel(root, r);
            let Some(sha) = self.hashes.borrow_mut().sha256(&src) else { continue };
            let what = format!("{}\\{}", MODS[m].id, if src == *r { file_part(r) } else { r });
            self.app_put("Approved", &sha, Some(&what));
        }
        self.forget_scans();
    }
}

#[cfg(test)]
pub mod tests {
    use super::*;

    pub fn put(p: &str, data: &str) {
        std::fs::create_dir_all(parent_of(p)).unwrap();
        std::fs::write(p, data).unwrap();
    }
    fn core(d: &str) -> Core {
        Core::new(d.into(), String::new())
    }

    #[test]
    fn luma_with_and_without_its_folder() {
        let d = test_dir("scan-luma");
        let c = core(&d);
        let m = format!("{d}Mods\\Luma\\");
        assert_eq!(c.scan(LUMA_MOD).state, ScanState::Empty);
        for (sub, n) in [("Luma 3.1\\", "Luma\\Bin"), ("", "Bin")] {
            delete_tree(&m);
            put(&format!("{m}{sub}dxgi.dll"), "luma");
            put(&format!("{m}{sub}{n}\\DXC\\dxcompiler.dll"), "dxc");
            put(&format!("{m}{sub}{n}\\Streamline\\sl.interposer.dll"), "sl");
            put(&format!("{m}{sub}README.txt"), "x");
            put(&format!("{m}{sub}evil.exe"), "x");
            c.forget_scans();
            let s = c.scan(LUMA_MOD);
            assert_eq!((s.state, s.items.len(), s.unverified.len()), (ScanState::Ready, 3, 3), "{sub}");
            assert!(s.items.iter().any(|i| i.dest == "G\\Luma\\Bin\\DXC\\dxcompiler.dll"));
            assert_eq!(s.programs.len(), 1);
        }
        delete_tree(&d);
    }

    #[test]
    fn a_folder_with_another_name_or_another_mod() {
        let d = test_dir("scan-other");
        let mut c = core(&d);
        put(&format!("{d}Mods\\my reno\\renodx-ff7remake.addon64"), "r");
        put(&format!("{d}Mods\\Async\\renodx-ff7remake.addon64"), "r");
        put(&format!("{d}Mods\\ReShade\\ReShade.zip"), "z");
        put(&format!("{d}Mods\\FF7RemakeFix\\FF7RemakeFix.ini"), "i");
        assert_eq!(c.scan(RENODX).state, ScanState::Ready);
        assert_eq!((c.scan(ASYNC).state, c.scan(ASYNC).other), (ScanState::Wrong, Some(RENODX)));
        assert_eq!(c.scan(RESHADE).state, ScanState::Zip);
        assert_eq!(
            (c.scan(FF7FIX).state, c.scan(FF7FIX).missing[0].as_str()),
            (ScanState::Missing, "FF7RemakeFix*.asi")
        );
        let s = c.scan(RENODX);
        c.trust(RENODX, &s.root, &s.unverified);
        assert_eq!((c.scan(RENODX).unverified.len(), c.scan(RENODX).approved), (0, 1));
        delete_tree(&d);
    }

    #[test]
    fn nvidia_files_come_from_every_folder_with_them() {
        let d = test_dir("scan-nv");
        let mut c = core(&d);
        put(&format!("{d}Mods\\NVIDIA\\sdk\\bin\\x64\\sl.interposer.dll"), "s");
        put(&format!("{d}Mods\\NVIDIA\\sdk\\bin\\x64\\development\\sl.common.dll"), "s");
        put(&format!("{d}Mods\\NVIDIA\\sdk\\bin\\x64\\nvngx_dlssd.dll"), "s");
        put(&format!("{d}shared\\nvngx_dlss.dll"), "s");
        put(&format!("{d}Mods\\NVIDIA\\nvngx_dlssg.dll"), "version https://git-lfs.github.com/spec/v1");
        c.set_dlss_folder(&format!("{d}shared"));
        let s = c.scan(NVIDIA);
        let mut dest: Vec<&str> = s.items.iter().map(|i| i.dest.as_str()).collect();
        dest.sort();
        assert_eq!(dest, ["G\\nvngx_dlss.dll", "G\\sl.interposer.dll"]);
        assert!(s.unknown[0].contains("Git LFS"));
        delete_tree(&d);
    }
}
