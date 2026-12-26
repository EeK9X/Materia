//! What is known about files that were read before: SHA-256, NVIDIA's signature and the version. A file is read again
//! when its size or time changed. Big files are remembered in Data\checked.txt, so the program starts without reading
//! hundreds of megabytes.

use std::collections::BTreeMap;
use std::io::Read;

use appkit::sys::{Wide, from_wide};
use windows::Win32::Foundation::HWND;
use windows::Win32::Security::Cryptography::*;
use windows::Win32::Security::WinTrust::*;
use windows::Win32::System::LibraryLoader::*;
use windows::core::PCWSTR;

use crate::util::*;

const KEEP_SIZE: u64 = 1 << 20;

#[derive(Clone, Default)]
struct Entry {
    size: u64,
    time: u64,
    sha: String,
    /// None: not asked yet.
    nvidia: Option<bool>,
    version: Option<u64>,
}
#[derive(Clone, Default)]
pub struct Hashes {
    file: String,
    known: BTreeMap<String, Entry>,
    changed: bool,
}

impl Hashes {
    pub fn load(file: &str) -> Hashes {
        let text = read_text(file).map_or(String::new(), |t| t.0);
        let known = text.lines().filter_map(|l| {
            let f: Vec<&str> = l.split('\t').collect();
            let [size, time, sha, nvidia, path] = f[..] else { return None };
            let ok = sha.len() == 64 && !path.is_empty();
            // Only a yes is remembered: a no is asked again, since Windows may learn a certificate.
            let nvidia = (nvidia == "1").then_some(true);
            let e =
                Entry { size: size.parse().ok()?, time: time.parse().ok()?, sha: sha.into(), nvidia, version: None };
            ok.then(|| (path.to_string(), e))
        });
        Hashes { file: file.into(), known: known.collect(), changed: false }
    }
    pub fn save(&mut self) {
        if !std::mem::take(&mut self.changed) || !is_dir(parent_of(&self.file)) {
            return;
        }
        let mut t = String::new();
        for (p, e) in self.known.iter().filter(|(p, e)| e.size >= KEEP_SIZE && !e.sha.is_empty() && is_file(p)) {
            let signed = if e.nvidia == Some(true) { "1" } else { "-1" };
            t += &format!("{}\t{}\t{}\t{signed}\t{p}\r\n", e.size, e.time, e.sha);
        }
        write(&self.file, t);
    }
    /// The entry for the file as it is now.
    fn entry(&mut self, p: &str) -> Option<&mut Entry> {
        let s = stat(p)?;
        let e = self.known.entry(p.to_lowercase()).or_default();
        if (e.size, e.time) != (s.size, s.time) {
            *e = Entry { size: s.size, time: s.time, ..Default::default() };
        }
        Some(e)
    }
    pub fn sha256(&mut self, p: &str) -> Option<String> {
        let e = self.entry(p)?;
        if e.sha.is_empty() {
            e.sha = sha256_file(p)?;
            self.changed |= e.size >= KEEP_SIZE;
            return self.entry(p).map(|e| e.sha.clone());
        }
        Some(e.sha.clone())
    }
    /// Signed by NVIDIA, with a signature Windows accepts.
    pub fn nvidia_signed(&mut self, p: &str) -> bool {
        // The answer goes with the hash of the file it was asked for.
        if self.sha256(p).is_none() {
            return false;
        }
        let Some(e) = self.entry(p) else { return false };
        let ok = *e.nvidia.get_or_insert_with(|| nvidia_signature(p));
        let keep = ok && e.size >= KEEP_SIZE;
        self.changed |= keep;
        ok
    }
    /// 0: none. Compares as a number: major, minor, build, revision.
    pub fn version(&mut self, p: &str) -> u64 {
        self.entry(p).map_or(0, |e| *e.version.get_or_insert_with(|| file_version(p)))
    }
    /// After a copy or a move of a file or folder: what is known at `from` counts at `to`. Size and time are still
    /// compared, so a file that changed is read again.
    pub fn carry(&mut self, from: &str, to: &str) {
        let (a, b) = (from.to_lowercase(), to.to_lowercase());
        let add: Vec<(String, Entry)> = self
            .known
            .range(a.clone()..)
            .take_while(|(p, _)| p.starts_with(&a))
            .filter(|(p, _)| p.len() == a.len() || a.ends_with('\\') || p[a.len()..].starts_with('\\'))
            .map(|(p, e)| (format!("{b}{}", &p[a.len()..]), e.clone()))
            .collect();
        self.changed |= add.iter().any(|(_, e)| e.size >= KEEP_SIZE);
        self.known.extend(add);
    }
}

/// Reads in blocks: DLSS runtimes are over 256 MB.
fn sha256_file(p: &str) -> Option<String> {
    let mut f = std::fs::File::open(p).ok()?;
    let mut buf = vec![0u8; 1 << 20];
    let mut out = [0u8; 32];
    // SAFETY: the handle is made here and closed on every way out; the buffers outlive the calls.
    unsafe {
        let mut h = BCRYPT_HASH_HANDLE::default();
        BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE, &mut h, None, None, 0).ok().ok()?;
        let ok = loop {
            match f.read(&mut buf) {
                Ok(0) => break BCryptFinishHash(h, &mut out, 0).is_ok(),
                Ok(n) if BCryptHashData(h, &buf[..n], 0).is_ok() => {}
                Err(e) if e.kind() == std::io::ErrorKind::Interrupted => {}
                _ => break false,
            }
        };
        _ = BCryptDestroyHash(h);
        ok.then(|| out.iter().map(|b| format!("{b:02x}")).collect())
    }
}
/// From the version resource. The file is mapped as data: no code in it runs.
fn file_version(p: &str) -> u64 {
    let w = Wide::new(p);
    // SAFETY: the resource's bytes are read inside its size, before the file is let go.
    unsafe {
        let Ok(m) = LoadLibraryExW(w.p(), None, LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE) else {
            return 0;
        };
        let r = FindResourceW(Some(m), PCWSTR(1 as _), PCWSTR(16 as _));
        let bytes = if r.is_invalid() {
            &[][..]
        } else {
            let at = LoadResource(Some(m), r).map_or(std::ptr::null(), |g| LockResource(g).cast_const().cast::<u8>());
            let n = SizeofResource(Some(m), r) as usize;
            if at.is_null() { &[][..] } else { std::slice::from_raw_parts(at, n) }
        };
        let words = bytes.as_chunks::<4>().0;
        let at = |i: usize| words.get(i).map_or(0, |b| u32::from_le_bytes(*b) as u64);
        // VS_FIXEDFILEINFO starts with this number.
        let v = words.iter().position(|b| u32::from_le_bytes(*b) == 0xFEEF_04BD);
        let v = v.map_or(0, |i| at(i + 2) << 32 | at(i + 3));
        _ = windows::Win32::Foundation::FreeLibrary(m);
        v
    }
}
pub fn version_text(v: u64) -> String {
    let part = |n: u32| (v >> (48 - 16 * n)) & 0xFFFF;
    match (v, part(3)) {
        (0, _) => String::new(),
        (_, 0) => format!("{}.{}.{}", part(0), part(1), part(2)),
        (_, d) => format!("{}.{}.{}.{d}", part(0), part(1), part(2)),
    }
}
pub const fn version_number(major: u64, minor: u64) -> u64 {
    major << 48 | minor << 32
}

fn nvidia_signature(p: &str) -> bool {
    let w = Wide::new(p);
    let mut file = WINTRUST_FILE_INFO {
        cbStruct: size_of::<WINTRUST_FILE_INFO>() as u32,
        pcwszFilePath: w.p(),
        ..Default::default()
    };
    let mut d = WINTRUST_DATA {
        cbStruct: size_of::<WINTRUST_DATA>() as u32,
        dwUIChoice: WTD_UI_NONE,
        fdwRevocationChecks: WTD_REVOKE_NONE,
        dwUnionChoice: WTD_CHOICE_FILE,
        Anonymous: WINTRUST_DATA_0 { pFile: &mut file },
        dwStateAction: WTD_STATEACTION_VERIFY,
        dwProvFlags: WTD_CACHE_ONLY_URL_RETRIEVAL,
        ..Default::default()
    };
    let mut action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    let no_window = HWND(-1isize as _);
    // SAFETY: the structures say their sizes and live until the state is closed at the end; what Windows gives back is
    // checked for null and read before that.
    unsafe {
        let r = WinVerifyTrust(no_window, &mut action, (&raw mut d).cast());
        let mut ok = false;
        if r == 0 {
            let data = WTHelperProvDataFromStateData(d.hWVTStateData);
            let signer =
                if data.is_null() { std::ptr::null_mut() } else { WTHelperGetProvSignerFromChain(data, 0, false, 0) };
            let cert = if signer.is_null() { std::ptr::null_mut() } else { WTHelperGetProvCertFromChain(signer, 0) };
            if !cert.is_null() && !(*cert).pCert.is_null() {
                let mut name = [0u16; 256];
                CertGetNameStringW((*cert).pCert, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0, None, Some(&mut name));
                ok = starts_with_i(&from_wide(&name), "NVIDIA Corporation");
            }
        }
        d.dwStateAction = WTD_STATEACTION_CLOSE;
        WinVerifyTrust(no_window, &mut action, (&raw mut d).cast());
        ok
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_changed_file_is_read_again() {
        let d = test_dir("hash");
        let f = format!("{d}a.dll");
        let mut h = Hashes::load(&format!("{d}checked.txt"));
        assert_eq!(h.sha256(&f), None);
        std::fs::write(&f, "abc").unwrap();
        let abc = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
        assert_eq!(h.sha256(&f).as_deref(), Some(abc));
        std::fs::write(&f, "abcd").unwrap();
        assert_ne!(h.sha256(&f).as_deref(), Some(abc));
        assert_eq!((h.version(&f), h.nvidia_signed(&f)), (0, false));
        delete_tree(&d);
    }

    #[test]
    fn big_files_are_remembered_and_follow_a_copy() {
        let d = test_dir("big");
        let (f, g, list) = (format!("{d}big.dll"), format!("{d}sub\\big.dll"), format!("{d}checked.txt"));
        std::fs::write(&f, vec![1u8; KEEP_SIZE as usize]).unwrap();
        let mut h = Hashes::load(&list);
        let sha = h.sha256(&f).unwrap();
        assert!(copy(&f, &g));
        h.carry(&f, &g);
        h.save();
        let mut h = Hashes::load(&list);
        assert_eq!(h.known.len(), 2);
        let e = h.known.get_mut(&g.to_lowercase()).unwrap();
        e.sha.replace_range(..1, "f"); // shows below that the remembered value is used
        assert_eq!(h.sha256(&g).unwrap()[1..], sha[1..]);
        assert!(h.sha256(&g).unwrap().starts_with('f'));
        delete_tree(&d);
    }

    #[test]
    fn versions() {
        assert_eq!(version_text(version_number(310, 5)), "310.5.0");
        assert_eq!(version_text(version_number(2, 14) | 7), "2.14.0.7");
        assert_eq!(version_text(0), "");
        assert_ne!(file_version("C:\\windows\\system32\\kernel32.dll"), 0);
    }
}
