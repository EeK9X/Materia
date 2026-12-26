//! What takes several steps with questions in between: Apply, enabling mods, adding downloads, Quick setup.

use super::*;
use crate::mods::downloads::{Download, Verdict};
use crate::mods::list::Check;
use crate::mods::scan::ScanState;
use crate::mods::sync::Held;

type Outcome = Result<String, String>;
type AndThen = Box<dyn FnOnce(&mut Main, Outcome)>;

impl Main {
    /// Files that aren't on the audited list: the user decides.
    fn ask_trust(&mut self, h: &Held) -> bool {
        let text = format!(
            "These files aren't on Materia's audited list, maybe because they're newer:\n{}\n\nIf you got them from the mod's own page, you can trust them.",
            list_text(&h.files, 6)
        );
        let yes = self.ask(&format!("Use this build of {}?", MODS[h.m].name), &text, "Trust and use", "Not now", false);
        if yes {
            self.core.trust(h.m, &h.root, &h.files); // exactly the files shown
            self.save();
        }
        yes
    }
    /// A failed change: says why, or offers administrator rights when Windows refused.
    fn failed(&mut self, heading: &str, why: &str) {
        if denied() && !detect::elevated() {
            let again = if self.dirty { " Choices you haven't applied have to be made again." } else { "" };
            let text =
                format!("{why}\n\nWindows refused access to the game folder. Restart Materia as administrator?{again}");
            if self.ask(heading, &text, "Restart as administrator", "Not now", true) {
                self.restart_elevated();
            }
        } else if !why.is_empty() {
            self.say(heading, &without_marks(why));
        }
    }
    fn restart_elevated(&mut self) {
        if self.cache_on_its_way() {
            return;
        }
        let exe = crate::util::text(&appkit::sys::exe_path());
        // `/updated`: waits until this one has ended.
        if detect::shell_open(&exe, &format!("/updated --tab {}", self.tab), &self.core.home, true) {
            self.host.exit();
        }
    }

    // ---- Apply ----

    pub fn apply(&mut self, after: After) {
        if self.core.other_materia().is_none() && self.core.ffviihook() {
            const LEAVE: i32 = 100;
            let text = "FF7R Loader replaces it. Materia can move xinput1_3.dll to materia-rust\\set-aside in the game folder.";
            let a = Dialog::new(INFO.name, "FFVIIHook is still in the game folder", text)
                .button(dialog::OK, "Move it", Kind::Primary)
                .button(LEAVE, "Leave it", Kind::Normal)
                .button(dialog::CANCEL, "Cancel", Kind::Normal)
                .default(dialog::OK)
                .cancel(dialog::CANCEL)
                .show(self.owner());
            match a.id {
                dialog::OK if !self.core.set_aside_hook() => {
                    return self.failed("Not moved", "Could not move xinput1_3.dll.");
                }
                dialog::OK | LEAVE => {}
                _ => return,
            }
        }
        let held = |c: &mut Core| {
            c.forget_scans();
            // With the game running, or the normal Materia there, Apply stops and says so.
            if detect::game_running() || c.other_materia().is_some() { Vec::new() } else { c.held() }
        };
        self.run("Checking your mods\u{2026}", held, move |s, held| {
            for h in &held {
                s.ask_trust(h);
            }
            s.run(
                "Applying\u{2026}",
                |c| {
                    c.forget_scans();
                    c.apply_all()
                },
                move |s, r| s.applied(r, after),
            );
        });
    }
    fn applied(&mut self, r: Result<crate::apply::Applied, String>, after: After) {
        match r {
            Err(why) => {
                self.tell(format!("Not saved: {why}"));
                self.failed("Not saved", &why);
            }
            Ok(a) => {
                self.keep_game_settings();
                self.dirty = false;
                self.tell(format!("{} Your settings take effect the next time you start the game.", a.head));
                let more = points(&a.notes);
                if !more.is_empty() {
                    self.say(&a.head, &more);
                }
                match after {
                    After::Stay => {}
                    After::Play => self.play(),
                    After::Close => self.host.exit(),
                    After::Update => self.install_update(),
                }
            }
        }
    }
    fn play(&mut self) {
        if !self.core.wants_hdr() {
            return self.launch(false);
        }
        self.run("Turning Windows HDR on\u{2026}", |_| crate::game::set_windows_hdr(true), |s, r| {
            let text = "Turn it on yourself (Win+Alt+B, or Settings, System, Display, Use HDR), then start the game. Without it, HDR mods look washed out.";
            if r.is_none() && !s.ask("Windows HDR could not be turned on", text, "Start the game", "Cancel", true) {
                return s.tell("Launch canceled.");
            }
            s.launch(r == Some(true));
        });
    }
    fn launch(&mut self, hdr: bool) {
        match self.core.launch(hdr) {
            Ok(t) | Err(t) => self.tell(t),
        }
    }

    // ---- enable and disable ----

    /// Settles what is odd about the download, puts it in the game, then calls `then` with how it went.
    pub fn enable(&mut self, m: usize, then: impl FnOnce(&mut Main, Outcome) + 'static) {
        self.enable_step(m, Box::new(then));
    }
    fn enable_step(&mut self, m: usize, then: AndThen) {
        let name = MODS[m].name;
        let check = move |c: &mut Core| {
            c.forget_scans();
            c.check_mod(m)
        };
        self.run(format!("Checking {name}\u{2026}"), check, move |s, r| match r {
            Check::Problem(t) => then(s, Err(t)),
            Check::Loose(files) => {
                let text = format!("{}\n\nThey lie loose in the Mods folder.", list_text(&files, 6));
                if !s.ask(&format!("Move these files into {}?", s.core.mod_label(m)), &text, "Move", "Not now", true) {
                    return then(s, Err(String::new()));
                }
                s.run(
                    "Moving files\u{2026}",
                    move |c| c.move_loose(m, &files),
                    move |s, r| match r {
                        Ok(()) => s.enable_step(m, then),
                        Err(why) => then(s, Err(why)),
                    },
                );
            }
            Check::Wrong(o) => {
                let other = &MODS[o];
                let heading = format!("Move these files to Mods\\{}?", other.id);
                let text = format!("{} holds {} files.", s.core.mod_label(m), other.name);
                if !s.ask(&heading, &text, "Move", "Not now", true) {
                    return then(s, Err(String::new()));
                }
                s.run("Moving files\u{2026}", move |c| c.move_wrong(m, o), then);
            }
            Check::Unverified(h) => {
                if s.ask_trust(&h) {
                    return s.put_in(m, then);
                }
                then(s, Ok(format!("{name} not enabled: unverified files ({}).", list_text(&h.files, 6))));
            }
            Check::Ready => s.put_in(m, then),
        });
    }
    fn put_in(&mut self, m: usize, then: AndThen) {
        let name = MODS[m].name;
        if m == SCSKILLER {
            let r = match self.core.setup_program(m) {
                Some(exe) if detect::shell_open(&exe, "", parent_of(&exe), false) => {
                    Ok("SCSKiller's setup is running. Then use Tools, Compile shaders.".into())
                }
                _ => Err("Could not start SCSKiller's setup.".into()),
            };
            return then(self, r);
        }
        let job = move |c: &mut Core| {
            clear_denied();
            c.forget_scans();
            c.enable_mod(m)
        };
        self.run(format!("Putting {name} in the game\u{2026}"), job, then);
    }
    pub fn disable(&mut self, m: usize) {
        if m == SCSKILLER {
            crate::output::open("ms-settings:appsfeatures");
            return self.tell("Uninstall SCSKiller in Windows Settings, Apps.");
        }
        let job = move |c: &mut Core| {
            clear_denied();
            c.disable_mod(m)
        };
        self.run(format!("Taking {} out of the game\u{2026}", MODS[m].name), job, Main::mod_result);
    }
    /// An empty error: the user said no.
    pub fn mod_result(&mut self, r: Outcome) {
        match r {
            Ok(t) => self.tell(t),
            Err(why) if why.is_empty() => self.tell("Nothing was changed."),
            Err(why) => {
                self.tell(why.as_str());
                self.failed("That didn't work", &why);
            }
        }
    }

    // ---- downloads ----

    pub fn pick_downloads(&mut self) {
        let kinds = "*.zip;*.7z;*.rar;*.exe;*.dll;*.addon;*.addon64;*.asi;*.pak";
        let files = appkit::sys::pick_files(self.owner(), "Install a mod you downloaded", "Mod downloads", kinds);
        self.add_downloads(files.iter().map(|f| crate::util::text(f)).collect());
    }
    /// Each goes to its mod's folder. A mod in use is updated in the game right away; for another one Materia asks.
    pub fn add_downloads(&mut self, mut paths: Vec<String>) {
        if paths.is_empty() {
            return;
        }
        let path = paths.remove(0);
        let what = format!("Opening {}\u{2026}", file_part(&path));
        self.run(
            what,
            move |c| c.open_download(&path),
            move |s, r| {
                let a = match r {
                    Ok(a) => a,
                    Err(why) => return s.added(Err(why), paths),
                };
                let Some(q) = s.core.ask_replace(&a) else { return s.place(a, paths) };
                if s.ask(&q.heading, &q.text, q.yes, q.no, q.yes_default) {
                    return s.place(a, paths);
                }
                let kept = format!("{}: kept the one you had.", MODS[a.m].name);
                s.run(
                    "Tidying up\u{2026}",
                    move |c| c.drop_download(&a, String::new()),
                    move |s, _| {
                        s.tell(kept);
                        s.add_downloads(paths);
                    },
                );
            },
        );
    }
    fn place(&mut self, a: Download, rest: Vec<String>) {
        let what = format!("Adding {} to the Mods folder\u{2026}", a.name);
        let job = move |c: &mut Core| c.place_download(&a).map(|t| (a.m, a.verdict, t));
        self.run(what, job, move |s, r| s.added(r, rest));
    }
    fn added(&mut self, r: Result<(usize, Verdict, String), String>, rest: Vec<String>) {
        let (m, text) = match r {
            Err(why) => {
                self.tell(why.as_str());
                self.say("Not added", &why);
                return self.add_downloads(rest);
            }
            Ok((m, _, text)) => (m, text),
        };
        self.tell(text);
        self.select_mod(m);
        self.core.forget_scans();
        let d = &MODS[m];
        let setup = m == SCSKILLER;
        let s = self.core.scan(m);
        let in_use = !setup && !self.core.vanilla() && (self.core.mod_on(m) || self.core.installed().has(m));
        if !in_use && s.state == ScanState::Ready {
            let version = self.core.download_version(m, &s, false);
            let what = if version.is_empty() { d.name.to_string() } else { format!("{} {version}", d.name) };
            let (text, yes) = if setup {
                ("Run its setup now?", "Run setup")
            } else {
                ("Put it in the game now? You can also do it later with Enable.", "Enable")
            };
            if !self.ask(&format!("{what} is ready to use"), text, yes, "Not now", true) {
                return self.add_downloads(rest);
            }
        }
        self.enable(m, move |s, r| {
            s.mod_result(r);
            s.add_downloads(rest);
        });
    }

    // ---- Quick setup ----

    /// Enables every mod this mode needs whose download is ready, then offers the download pages of the others.
    pub fn quick_setup(&mut self) {
        let ready = |c: &mut Core| {
            c.forget_scans();
            c.quick_ready()
        };
        self.run("Checking your mods\u{2026}", ready, |s, todo| s.quick_next(todo, Vec::new(), String::new()));
    }
    fn quick_next(&mut self, mut todo: Vec<usize>, mut done: Vec<usize>, mut bad: String) {
        if todo.is_empty() {
            return self.quick_end(done, bad);
        }
        let m = todo.remove(0);
        self.enable(m, move |s, r| {
            match r {
                Ok(_) if s.core.mod_on(m) => done.push(m),
                Ok(why) | Err(why) if !why.is_empty() => bad += &format!("{why} "),
                _ => {}
            }
            s.quick_next(todo, done, bad);
        });
    }
    fn quick_end(&mut self, done: Vec<usize>, bad: String) {
        self.core.forget_scans();
        let missing = self.core.quick_missing();
        let text = self.core.quick_text(&done, bad.trim(), &missing);
        self.tell(text);
        if !bad.is_empty() {
            self.failed("Not everything could be enabled", bad.trim());
        }
        if missing.is_empty() {
            return;
        }
        let list: Vec<String> =
            missing.iter().map(|&m| format!("\u{2022}  {}: {}", MODS[m].name, MODS[m].get)).collect();
        let pages = if missing.len() > 1 { "their download pages" } else { "its download page" };
        let text = format!("{}\n\nOpen {pages}? Then use Install\u{2026} with each download.", list.join("\n"));
        if self.ask(&format!("{} still needs", STACKS[self.core.stack].short), &text, "Open", "Not now", true) {
            for m in missing {
                crate::output::open(MODS[m].page);
            }
        }
    }
}
