//! Files, paths and texts. Paths are texts, folders end with `\`, as in the lists the game folder keeps.

use std::io;
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicBool, Ordering};

use appkit::fsx;
use appkit::sys::{self, Wide};
use windows::Win32::Globalization::*;
use windows::Win32::Storage::FileSystem::*;
use windows::Win32::System::SystemInformation::GetLocalTime;
use windows::core::GUID;

/// The largest file read whole into memory.
const MAX_READ: usize = 256 << 20;

/// A write failed with "access denied" since the flag was last cleared: the user may want to restart as administrator.
static DENIED: AtomicBool = AtomicBool::new(false);

pub fn denied() -> bool {
    DENIED.load(Ordering::Relaxed)
}
pub fn clear_denied() {
    DENIED.store(false, Ordering::Relaxed);
}
/// Remembers an "access denied"; true when it worked.
pub fn worked<T>(r: io::Result<T>) -> bool {
    if let Err(e) = &r
        && e.raw_os_error() == Some(5)
    {
        DENIED.store(true, Ordering::Relaxed);
    }
    r.is_ok()
}

// ---- texts ----

pub fn ieq(a: &str, b: &str) -> bool {
    a.eq_ignore_ascii_case(b) || (!(a.is_ascii() && b.is_ascii()) && a.to_lowercase() == b.to_lowercase())
}
pub fn starts_with_i(s: &str, prefix: &str) -> bool {
    s.get(..prefix.len()).is_some_and(|h| ieq(h, prefix))
}
pub fn contains_i(hay: &str, needle: &str) -> bool {
    hay.to_lowercase().contains(&needle.to_lowercase())
}
/// Wildcards: `*` matches any run of characters (path separators too), `?` one character. Upper and lower case match.
pub fn wild(pattern: &str, s: &str) -> bool {
    let low = |t: &str| t.chars().flat_map(char::to_lowercase).collect::<Vec<char>>();
    let (p, s) = (low(pattern), low(s));
    let (mut i, mut k) = (0, 0);
    let mut star = None;
    while k < s.len() {
        match p.get(i) {
            Some('*') => {
                star = Some((i, k));
                i += 1;
            }
            Some(&c) if c == '?' || c == s[k] => {
                i += 1;
                k += 1;
            }
            _ => match &mut star {
                Some((at, from)) => {
                    *from += 1;
                    i = *at + 1;
                    k = *from;
                }
                None => return false,
            },
        }
    }
    p[i..].iter().all(|&c| c == '*')
}
pub fn matches(name: &str, patterns: &[&str]) -> bool {
    patterns.iter().any(|p| wild(p, name))
}
/// `a, b, c and 2 more`.
pub fn list_text<S: AsRef<str>>(v: &[S], most: usize) -> String {
    let mut t = v.iter().take(most).map(AsRef::as_ref).collect::<Vec<_>>().join(", ");
    if v.len() > most {
        t += &format!(" and {} more", v.len() - most);
    }
    t
}
pub fn plural(n: usize) -> &'static str {
    if n == 1 { "" } else { "s" }
}
/// The number a text starts with; 0 without one.
pub fn leading_number(s: &str) -> u64 {
    let s = s.trim_start();
    s[..s.bytes().take_while(u8::is_ascii_digit).count()].parse().unwrap_or(0)
}

/// Notes from Apply and Install, one point per line. A line that starts with this only confirms routine work
/// ("Engine.ini updated."): the log and the status line keep it, the result dialog leaves it out.
const QUIET: char = '\u{1F}';
#[derive(Default, Clone)]
pub struct Notes(pub String);
impl Notes {
    pub fn say(&mut self, t: impl AsRef<str>) {
        self.0 += "\n";
        self.0 += t.as_ref();
    }
    pub fn quiet(&mut self, t: impl AsRef<str>) {
        self.0 += "\n";
        self.0.push(QUIET);
        self.0 += t.as_ref();
    }
}
/// On one line, for the status line.
pub fn flat(s: &str) -> String {
    s.chars().filter(|&c| c != QUIET).map(|c| if c == '\n' { ' ' } else { c }).collect()
}
pub fn without_marks(s: &str) -> String {
    s.replace(QUIET, "")
}
/// The points worth reading, for a dialog.
pub fn points(notes: &str) -> String {
    let v: Vec<&str> =
        notes.split('\n').map(str::trim_start).filter(|l| !l.is_empty() && !l.starts_with(QUIET)).collect();
    match v[..] {
        [] => String::new(),
        [one] => one.to_string(),
        _ => v.iter().map(|p| format!("\u{2022}  {p}")).collect::<Vec<_>>().join("\n"),
    }
}

// ---- text files ----

/// How a text file was written, so it can be written back the same way.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Enc {
    Utf8,
    Utf8Bom,
    Utf16,
    /// Neither: every byte is one character, so it comes back as it was.
    Bytes,
}
pub fn decode(raw: &[u8]) -> (String, Enc) {
    match raw {
        [0xFF, 0xFE, rest @ ..] => {
            let units: Vec<u16> = rest.as_chunks::<2>().0.iter().map(|c| u16::from_le_bytes(*c)).collect();
            (String::from_utf16_lossy(&units), Enc::Utf16)
        }
        [0xEF, 0xBB, 0xBF, rest @ ..] if std::str::from_utf8(rest).is_ok() => {
            (String::from_utf8_lossy(rest).into_owned(), Enc::Utf8Bom)
        }
        _ => match std::str::from_utf8(raw) {
            Ok(s) => (s.to_string(), Enc::Utf8),
            Err(_) => (raw.iter().map(|&b| b as char).collect(), Enc::Bytes),
        },
    }
}
pub fn encode(text: &str, enc: Enc) -> Vec<u8> {
    match enc {
        Enc::Utf8 => text.into(),
        Enc::Utf8Bom => [&[0xEF, 0xBB, 0xBF], text.as_bytes()].concat(),
        Enc::Utf16 => {
            let mut out = vec![0xFF, 0xFE];
            out.extend(text.encode_utf16().flat_map(u16::to_le_bytes));
            out
        }
        // What is added to such a file is ASCII.
        Enc::Bytes => text.chars().map(|c| u8::try_from(c as u32).unwrap_or(b'?')).collect(),
    }
}
/// Text in the PC's code page, as Windows writes ini files. (The program's own code page is UTF-8.)
pub fn from_code_page(raw: &[u8]) -> String {
    let mut page = [0u16; 16];
    // SAFETY: the buffers and their lengths belong together.
    unsafe {
        GetLocaleInfoW(LOCALE_SYSTEM_DEFAULT, LOCALE_IDEFAULTANSICODEPAGE, Some(&mut page));
        let cp = sys::from_wide(&page).parse().unwrap_or(1252);
        let n = MultiByteToWideChar(cp, MULTI_BYTE_TO_WIDE_CHAR_FLAGS(0), raw, None);
        let mut w = vec![0u16; n.max(0) as usize];
        MultiByteToWideChar(cp, MULTI_BYTE_TO_WIDE_CHAR_FLAGS(0), raw, Some(&mut w));
        String::from_utf16_lossy(&w)
    }
}

// ---- paths ----

pub struct Stat {
    pub attr: u32,
    pub size: u64,
    /// Last write, as a Windows file time.
    pub time: u64,
}
pub fn stat(p: &str) -> Option<Stat> {
    let w = Wide::new(p);
    let mut d = WIN32_FILE_ATTRIBUTE_DATA::default();
    // SAFETY: `d` is the structure this information level fills.
    unsafe { GetFileAttributesExW(w.p(), GetFileExInfoStandard, (&raw mut d).cast()) }.ok()?;
    let two = |hi: u32, lo: u32| (hi as u64) << 32 | lo as u64;
    Some(Stat {
        attr: d.dwFileAttributes,
        size: two(d.nFileSizeHigh, d.nFileSizeLow),
        time: two(d.ftLastWriteTime.dwHighDateTime, d.ftLastWriteTime.dwLowDateTime),
    })
}
pub fn exists(p: &str) -> bool {
    stat(p).is_some()
}
pub fn is_dir(p: &str) -> bool {
    stat(p).is_some_and(|s| s.attr & FILE_ATTRIBUTE_DIRECTORY.0 != 0)
}
pub fn is_file(p: &str) -> bool {
    stat(p).is_some_and(|s| s.attr & FILE_ATTRIBUTE_DIRECTORY.0 == 0)
}
/// A junction or symbolic link. OneDrive and drives without duplicate files mark ordinary files in a similar way: only a
/// tag that names another place counts.
pub fn is_link(p: &str) -> bool {
    if stat(p).is_none_or(|s| s.attr & FILE_ATTRIBUTE_REPARSE_POINT.0 == 0) {
        return false;
    }
    let (w, mut d) = (Wide::new(no_slash(p)), WIN32_FIND_DATAW::default());
    // SAFETY: a text that ends with 0 and the structure this call fills; the search is closed.
    unsafe {
        let Ok(h) = FindFirstFileW(w.p(), &mut d) else { return true };
        _ = FindClose(h);
    }
    d.dwReserved0 == 0 || d.dwReserved0 & 0x2000_0000 != 0
}
/// A link: `p` itself, or anything in it.
pub fn has_link(p: &str) -> bool {
    is_link(p) || (is_dir(p) && list_dir(p).iter().any(|n| has_link(&format!("{}{n}", with_slash(p)))))
}
/// A Windows program by its full path, never by its name alone.
pub fn system_file(name: &str) -> String {
    sys::system_folder().map_or(String::new(), |d| text(&d.join(name)))
}
pub fn text(p: &Path) -> String {
    p.to_string_lossy().into_owned()
}
pub fn with_slash(p: &str) -> String {
    match p {
        "" => String::new(),
        p if p.ends_with(['\\', '/']) => p.to_string(),
        p => format!("{p}\\"),
    }
}
pub fn no_slash(p: &str) -> &str {
    let t = p.trim_end_matches('\\');
    if t.len() < 3 { p } else { t }
}
/// The whole path, with `..` worked out and `\` between the parts.
pub fn full_path(p: &str) -> String {
    std::path::absolute(p).map_or_else(|_| p.to_string(), |f| text(&f))
}
pub fn folder(p: &str) -> String {
    with_slash(&full_path(p))
}
pub fn file_part(p: &str) -> &str {
    p.rsplit(['\\', '/']).next().unwrap_or(p)
}
pub fn parent_of(p: &str) -> &str {
    p.rfind('\\').map_or("", |i| &p[..i])
}
/// Whether folder `a` is `b` or inside it.
pub fn is_under(a: &str, b: &str) -> bool {
    starts_with_i(&folder(a), &folder(b))
}
pub fn known(id: &GUID) -> String {
    sys::known_folder(id).map_or(String::new(), |p| with_slash(&text(&p)))
}
/// `p`, or `p.2`, `p.3`, ... when it is taken.
pub fn unique_path(p: &str) -> String {
    if !exists(p) {
        return p.to_string();
    }
    (2..1000).map(|i| format!("{p}.{i}")).find(|q| !exists(q)).unwrap_or_else(|| p.to_string())
}

// ---- files ----

pub fn list_dir(dir: &str) -> Vec<String> {
    let Ok(items) = std::fs::read_dir(dir) else { return Vec::new() };
    items.flatten().map(|e| e.file_name().to_string_lossy().into_owned()).collect()
}
pub fn list_files(dir: &str, pattern: &str) -> Vec<String> {
    let Ok(items) = std::fs::read_dir(dir) else { return Vec::new() };
    items
        .flatten()
        .filter(|e| !e.file_type().is_ok_and(|t| t.is_dir()))
        .map(|e| e.file_name().to_string_lossy().into_owned())
        .filter(|n| wild(pattern, n))
        .collect()
}
/// Every file under `dir`, as paths from there. Links are not followed.
pub fn walk(dir: &str) -> Vec<String> {
    fn go(dir: &str, rel: &str, out: &mut Vec<String>, depth: u32) {
        let Ok(items) = std::fs::read_dir(dir) else { return };
        for e in items.flatten() {
            let n = e.file_name().to_string_lossy().into_owned();
            let r = if rel.is_empty() { n.clone() } else { format!("{rel}\\{n}") };
            match e.file_type() {
                Ok(t) if t.is_dir() && depth < 100 => go(&format!("{}{n}", with_slash(dir)), &r, out, depth + 1),
                Ok(t) if t.is_file() => out.push(r),
                _ => {}
            }
        }
    }
    let mut out = Vec::new();
    go(dir, "", &mut out, 0);
    out
}
pub fn tree_size(dir: &str) -> u64 {
    let dir = with_slash(dir);
    walk(&dir).iter().filter_map(|f| stat(&format!("{dir}{f}"))).map(|s| s.size).sum()
}
pub fn mkdirs(dir: &str) -> bool {
    is_dir(dir) || worked(std::fs::create_dir_all(no_slash(dir)))
}
pub fn read(p: &str) -> Option<Vec<u8>> {
    fsx::read_limited(Path::new(p), MAX_READ).ok()
}
pub fn read_text(p: &str) -> Option<(String, Enc)> {
    read(p).map(|b| decode(&b))
}
pub fn has_bytes(p: &str, needle: &[u8]) -> bool {
    read(p).is_some_and(|d| find_bytes(&d, needle).is_some())
}
pub fn find_bytes(d: &[u8], needle: &[u8]) -> Option<usize> {
    let first = *needle.first()?;
    let mut at = 0;
    while let Some(i) = d[at..].iter().position(|&b| b == first) {
        if d[at + i..].starts_with(needle) {
            return Some(at + i);
        }
        at += i + 1;
    }
    None
}
/// Written beside it, then swapped in: never half a file. Through a link the file it points to is written.
pub fn write(p: &str, data: impl AsRef<[u8]>) -> bool {
    let (path, data) = (Path::new(p), data.as_ref());
    worked(if is_link(p) { std::fs::write(path, data) } else { fsx::write_replace(path, data) })
}
/// Deletes a file, read-only ones too. True when it is gone.
pub fn delete_file(p: &str) -> bool {
    worked(fsx::delete_file(Path::new(p)))
}
/// Copies a file, making the folder it goes to.
pub fn copy(from: &str, to: &str) -> bool {
    mkdirs(parent_of(to)) && {
        _ = fsx::make_writable(Path::new(to));
        worked(std::fs::copy(from, to))
    }
}
/// Copies a folder with everything in it. False when any of it can't be copied, a link too.
pub fn copy_tree(from: &str, to: &str) -> bool {
    let (from, to) = (with_slash(from), with_slash(to));
    let Ok(items) = std::fs::read_dir(&from) else { return false };
    mkdirs(&to)
        && items.into_iter().all(|e| {
            let Ok(e) = e else { return false };
            let n = e.file_name().to_string_lossy().into_owned();
            let (f, t) = (format!("{from}{n}"), format!("{to}{n}"));
            match e.file_type() {
                _ if is_link(&f) => false,
                Ok(k) if k.is_dir() => copy_tree(&f, &t),
                Ok(k) if k.is_file() => copy(&f, &t),
                _ => false,
            }
        })
}
/// Moves a file or folder, making the folder it goes to. Files can go to another drive.
pub fn move_to(from: &str, to: &str) -> bool {
    if !mkdirs(parent_of(no_slash(to))) {
        return false;
    }
    // Windows refuses these two for folders.
    let flags = if is_dir(from) {
        MOVE_FILE_FLAGS(0)
    } else {
        MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED | MOVEFILE_WRITE_THROUGH
    };
    rename(from, to, flags)
}
pub fn rename(from: &str, to: &str, flags: MOVE_FILE_FLAGS) -> bool {
    let (f, t) = (Wide::new(from), Wide::new(to));
    // SAFETY: two texts that end with 0.
    let r = unsafe { MoveFileExW(f.p(), t.p(), flags) };
    worked(r.map_err(|e| io::Error::from_raw_os_error(e.code().0 & 0xFFFF)))
}
/// Deletes a folder and everything in it. A link inside goes as a link: what it points to is never touched.
pub fn delete_tree(dir: &str) {
    fsx::remove_work_folder(Path::new(no_slash(dir)));
    if is_link(no_slash(dir)) {
        remove_dir(dir);
    }
}
/// Only when it is empty (or a link).
pub fn remove_dir(dir: &str) -> bool {
    std::fs::remove_dir(no_slash(dir)).is_ok()
}
/// Removes `dir` when it holds nothing but empty folders.
pub fn remove_empty_tree(dir: &str) -> bool {
    if is_link(no_slash(dir)) {
        return false;
    }
    let mut empty = true;
    for n in list_dir(dir) {
        let p = format!("{}{n}", with_slash(dir));
        empty &= is_dir(&p) && remove_empty_tree(&p);
    }
    empty && remove_dir(dir)
}
pub fn stamp() -> String {
    // SAFETY: no arguments.
    let t = unsafe { GetLocalTime() };
    format!("{:04}{:02}{:02}-{:02}{:02}{:02}", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond)
}
/// A switch only the tests set.
pub fn test_env(name: &str) -> Option<String> {
    std::env::var(name).ok().filter(|v| !v.is_empty())
}
pub fn path(p: &str) -> PathBuf {
    PathBuf::from(p)
}

#[cfg(test)]
pub fn test_dir(name: &str) -> String {
    let d = std::env::temp_dir().join(format!("materia-test-{}-{name}", std::process::id()));
    fsx::remove_work_folder(&d);
    std::fs::create_dir_all(&d).unwrap();
    with_slash(&text(&d))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn wildcards() {
        assert!(wild("Luma\\*", "luma\\Bin\\a.dll"));
        assert!(wild("*.dll", "A.DLL"));
        assert!(wild("a*b*c", "axxbxxbc"));
        assert!(!wild("a*b", "axxbx"));
        assert!(wild("ff7r_?.txt", "FF7R_1.txt"));
        assert!(!wild("", "a") && wild("*", ""));
    }

    #[test]
    fn a_text_file_comes_back_byte_for_byte() {
        for raw in [&b"a=1\r\n"[..], b"\xEF\xBB\xBFa=\xC3\xA9", b"\xFF\xFEa\0=\0", b"a=\xE9\x80\xFF\r\n", b""] {
            let (t, e) = decode(raw);
            assert_eq!(encode(&t, e), raw, "{e:?}");
        }
    }

    #[test]
    fn notes_for_the_dialog_leave_out_routine_work() {
        let mut n = Notes::default();
        n.quiet("Engine.ini updated.");
        assert_eq!(points(&n.0), "");
        n.say("One.");
        assert_eq!(points(&n.0), "One.");
        n.say("Two.");
        assert_eq!(points(&n.0), "\u{2022}  One.\n\u{2022}  Two.");
        assert_eq!(flat(&n.0), " Engine.ini updated. One. Two.");
    }

    #[test]
    fn a_link_inside_a_deleted_folder_is_not_followed() {
        let d = test_dir("tree");
        std::fs::create_dir_all(format!("{d}theirs")).unwrap();
        std::fs::write(format!("{d}theirs\\a.txt"), "x").unwrap();
        std::fs::create_dir_all(format!("{d}ours\\sub")).unwrap();
        if std::os::windows::fs::symlink_dir(format!("{d}theirs"), format!("{d}ours\\link")).is_err() {
            eprintln!("SKIP: this system can't make links");
        }
        delete_tree(&format!("{d}ours\\"));
        assert!(!exists(&format!("{d}ours")) && is_file(&format!("{d}theirs\\a.txt")));
        delete_tree(&d);
    }

    #[test]
    fn names_that_are_taken_get_a_number() {
        let d = test_dir("unique");
        let f = format!("{d}a.dll");
        assert_eq!(unique_path(&f), f);
        std::fs::write(&f, "x").unwrap();
        assert_eq!(unique_path(&f), format!("{f}.2"));
        delete_tree(&d);
    }
}
