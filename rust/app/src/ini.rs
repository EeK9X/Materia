//! Reads and changes single lines of ini and toml texts; every other line stays as it is. And [`Ini`], one ini file that
//! is read again when it changes on the disk.

use std::cell::RefCell;

use crate::util::*;

/// Where one key of a section is (`at`, `len`: the line without its end), or where it would go.
struct Spot {
    at: usize,
    len: usize,
    val: (usize, usize),
    found: bool,
}
/// Section and key names match in upper and lower case. None: the section isn't there.
fn find(t: &str, sec: &str, key: &str) -> Option<Spot> {
    let mut goes = None;
    let mut inside = false;
    let mut p = 0;
    while p < t.len() {
        let e = t[p..].find('\n').map_or(t.len(), |i| p + i);
        let line = t[p..e].trim_end_matches(['\r', ' ', '\t']);
        let body = line.trim_start_matches([' ', '\t']);
        if let Some(rest) = body.strip_prefix('[') {
            if inside {
                break;
            }
            inside = rest.split_once(']').is_some_and(|(n, _)| ieq(n, sec));
        } else if inside
            && let Some((k, v)) = body.split_once('=')
            && ieq(k.trim_end_matches([' ', '\t']), key)
        {
            let v = v.trim_start_matches([' ', '\t']);
            return Some(Spot { at: p, len: line.len(), val: (p + line.len() - v.len(), v.len()), found: true });
        }
        p = (e + 1).min(t.len());
        if inside && !body.is_empty() {
            goes = Some(p); // after the section's last line that isn't blank
        }
        if e == t.len() {
            break;
        }
    }
    goes.map(|at| Spot { at, len: 0, val: (0, 0), found: false })
}
/// The value as Windows gives it: without the quotes around it.
pub fn get<'a>(t: &'a str, sec: &str, key: &str) -> Option<&'a str> {
    let s = find(t, sec, key).filter(|s| s.found)?;
    let v = &t[s.val.0..s.val.0 + s.val.1];
    Some(v.strip_prefix('"').and_then(|v| v.strip_suffix('"')).unwrap_or(v))
}
/// Sets one key, or removes it (None). `sep` stands between a new line's key and value. True when the text changed.
pub fn put(t: &mut String, sec: &str, key: &str, val: Option<&str>, sep: &str) -> bool {
    let nl = if t.contains("\r\n") || t.is_empty() { "\r\n" } else { "\n" };
    let spot = find(t, sec, key);
    if let Some(s) = spot.as_ref().filter(|s| s.found) {
        let Some(v) = val else {
            let end = t[s.at..].find('\n').map_or(t.len(), |i| s.at + i + 1);
            t.replace_range(s.at..end, "");
            return true;
        };
        let want = format!("{key}{sep}{v}");
        if t[s.at..s.at + s.len] == want {
            return false;
        }
        t.replace_range(s.at..s.at + s.len, &want);
        return true;
    }
    let Some(v) = val else { return false };
    let mut at = spot.map(|s| s.at);
    if !t.is_empty() && !t.ends_with('\n') {
        if at == Some(t.len()) {
            at = Some(t.len() + nl.len());
        }
        *t += nl;
    }
    match at {
        Some(at) => t.insert_str(at, &format!("{key}{sep}{v}{nl}")),
        None => {
            let gap = !t.is_empty() && !t.ends_with("\n\n") && !t.ends_with("\n\r\n");
            *t += &format!("{}[{sec}]{nl}{key}{sep}{v}{nl}", if gap { nl } else { "" });
        }
    }
    true
}
/// Removes a whole section with the lines under it.
pub fn drop_section(t: &mut String, sec: &str) {
    let mut out = String::with_capacity(t.len());
    let mut inside = false;
    for l in t.split_inclusive('\n') {
        if let Some(rest) = l.trim_start().strip_prefix('[') {
            inside = rest.split_once(']').is_some_and(|(n, _)| ieq(n, sec));
        }
        if !inside {
            out += l;
        }
    }
    *t = out;
}

/// An ini file as Windows and the loader read it: in the PC's code page, or UTF-16 as soon as a letter needs it.
#[derive(Clone, Default)]
pub struct Ini {
    pub path: String,
    /// Used while there is no file: the settings that came back with a copy.
    pub start: String,
    seen: RefCell<Seen>,
}
#[derive(Clone, Default, PartialEq)]
struct Seen {
    size: u64,
    time: u64,
    text: String,
    wide: bool,
}
impl Ini {
    pub fn new(path: String) -> Ini {
        Ini { path, ..Default::default() }
    }
    fn look(&self) {
        let Some(s) = stat(&self.path) else {
            let text = self.start.clone();
            self.seen.replace(Seen { text, ..Default::default() });
            return;
        };
        if let Ok(seen) = self.seen.try_borrow()
            && (seen.size, seen.time) == (s.size, s.time)
        {
            return;
        }
        // Held by another program for a moment: the last text goes on.
        if let Some(raw) = read(&self.path) {
            let (mut text, enc) = decode(&raw);
            if enc == Enc::Bytes {
                text = from_code_page(&raw);
            }
            self.seen.replace(Seen { size: s.size, time: s.time, text, wide: enc == Enc::Utf16 });
        }
    }
    pub fn text(&self) -> String {
        self.look();
        self.seen.borrow().text.clone()
    }
    pub fn get(&self, sec: &str, key: &str) -> String {
        self.look();
        get(&self.seen.borrow().text, sec, key).unwrap_or_default().to_string()
    }
    /// Several changes, written once. False when the file couldn't be read or written.
    pub fn edit(&self, change: impl FnOnce(&mut String)) -> bool {
        self.look();
        let old = self.seen.borrow().clone();
        if old.time == 0 && stat(&self.path).is_some_and(|s| s.size > 0) {
            return false; // there, but unreadable: never written over
        }
        let mut text = old.text.clone();
        change(&mut text);
        if text == old.text && old.time != 0 {
            return true;
        }
        let wide = old.wide || !text.is_ascii();
        if !write(&self.path, encode(&text, if wide { Enc::Utf16 } else { Enc::Utf8 })) {
            return false;
        }
        let s = stat(&self.path);
        self.seen.replace(Seen { size: s.as_ref().map_or(0, |s| s.size), time: s.map_or(0, |s| s.time), text, wide });
        true
    }
    pub fn set(&self, sec: &str, key: &str, val: &str) -> bool {
        self.edit(|t| {
            put(t, sec, key, Some(val), "=");
        })
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn changes_one_line_and_leaves_the_rest() {
        let mut t = "; note\r\n[A]\r\nx = 1 \r\ny=2\r\n\r\n[B]\r\nx=3".to_string();
        assert_eq!((get(&t, "a", "X"), get(&t, "B", "x"), get(&t, "B", "y")), (Some("1"), Some("3"), None));
        assert!(put(&mut t, "A", "x", Some("5"), " = "));
        assert!(!put(&mut t, "A", "x", Some("5"), " = "));
        assert!(put(&mut t, "A", "z", Some("9"), "="));
        assert!(put(&mut t, "B", "y", Some("4"), "="));
        assert!(put(&mut t, "C", "k", Some("v"), "="));
        assert_eq!(t, "; note\r\n[A]\r\nx = 5 \r\ny=2\r\nz=9\r\n\r\n[B]\r\nx=3\r\ny=4\r\n\r\n[C]\r\nk=v\r\n");
        assert!(put(&mut t, "A", "x", None, "=") && !put(&mut t, "A", "x", None, "="));
        drop_section(&mut t, "b");
        assert_eq!(t, "; note\r\n[A]\r\ny=2\r\nz=9\r\n\r\n[C]\r\nk=v\r\n");
    }

    #[test]
    fn an_empty_section_and_an_empty_text() {
        let mut t = "[A]\n\n[B]\nq=1\n".to_string();
        put(&mut t, "A", "k", Some("1"), "=");
        assert_eq!(t, "[A]\nk=1\n\n[B]\nq=1\n");
        let mut t = String::new();
        put(&mut t, "A", "k", Some(""), "=");
        assert_eq!((t.as_str(), get(&t, "A", "k")), ("[A]\r\nk=\r\n", Some("")));
    }

    #[test]
    fn a_name_in_another_script_turns_the_file_into_utf_16() {
        let d = test_dir("ini");
        let i = Ini::new(format!("{d}a.ini"));
        assert!(i.set("A", "k", "plain") && std::fs::read(&i.path).unwrap().is_ascii());
        assert!(i.set("A", "n", "設定"));
        assert!(std::fs::read(&i.path).unwrap().starts_with(&[0xFF, 0xFE]));
        let again = Ini::new(i.path.clone());
        assert_eq!((again.get("a", "N"), again.get("A", "k")), ("設定".into(), "plain".into()));
        delete_tree(&d);
    }

    #[test]
    fn a_change_from_outside_is_seen() {
        let d = test_dir("outside");
        let i = Ini::new(format!("{d}a.ini"));
        i.set("FOV", "Value", "90");
        std::fs::write(&i.path, "[FOV]\r\nValue=105\r\n").unwrap();
        assert_eq!(i.get("FOV", "Value"), "105");
        i.set("FOV", "Enabled", "1");
        assert_eq!(i.get("FOV", "Value"), "105");
        delete_tree(&d);
    }
}
