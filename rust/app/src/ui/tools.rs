//! Tools: shaders, troubleshooting, folders, and what the loader did at the last start.

use super::*;

const ID_COMPILE: u32 = 130;
const ID_CACHE: u32 = 131;
const ID_FRAMES: u32 = 132;
const ID_COPY: u32 = 133;
const ID_INGAME: u32 = 134;
const ID_TEST: u32 = 135;
const ID_INDICATOR: u32 = 136;
const ID_GAME: u32 = 137;
const ID_ENGINE: u32 = 138;
const ID_MODS: u32 = 139;
const ID_USER: u32 = 140;
const ID_FIX: u32 = 141;
const ID_LOG: u32 = 142;
const ID_REPORT: u32 = 143;

const INGAME: &str = "Settings, Quality, In-game options, Set recommended writes most of these on Apply. The rest go in the game's Options, Graphics:\n\n\
\u{2022}  Display Mode: Borderless Full Screen\n\
\u{2022}  Screen Resolution: your screen's (3840x2160 for 4K)\n\
\u{2022}  Texture Resolution: High\n\
\u{2022}  Shadow Resolution: High\n\
\u{2022}  Framerate: 120 fps (Materia's cap overrides it)\n\
\u{2022}  Characters Displayed: 10\n\
\u{2022}  HDR settings: leave them at their defaults";

type Act = fn(&mut Main);
struct B {
    id: u32,
    label: &'static str,
    tip: &'static str,
    act: Act,
}
const fn b(id: u32, label: &'static str, tip: &'static str, act: Act) -> B {
    B { id, label, tip, act }
}

/// In Data\Materia.ini: this program moved the shader cache.
pub const MOVED: &str = "ShaderCacheMoved";
/// Whether more of the caches are elsewhere than before, and what to tell.
pub type CacheMoved = (bool, Result<String, String>);

impl Main {
    pub fn tools_page(&mut self, ui: &mut Ui, v: Rect) {
        let shaders = [
            b(
                ID_COMPILE,
                "Compile shaders",
                "SCSKiller compiles the game's shaders so they don't stutter. Again after game or driver updates.",
                Main::compile,
            ),
            b(
                ID_CACHE,
                "Shader cache\u{2026}",
                "Where compiled shaders are saved. Move them to another drive, or raise the size limit.",
                Main::shader_cache,
            ),
            b(ID_FRAMES, "Frame times", "Opens SCSKiller: frame times of the last session.", |s| {
                if s.find_scskiller() {
                    let d = s.core.scs_folder();
                    detect::shell_open(&format!("{d}SCSKiller.exe"), "", &d, false);
                }
            }),
        ];
        let test = if self.look.test_on { "Stop anti-placebo test" } else { "Start anti-placebo test" };
        let indicator = if self.look.indicator.is_empty() { "DLSS indicator\u{2026}" } else { self.look.indicator };
        let help = [
            b(ID_COPY, "Copy report", "PC details, mods and the loader report, ready to paste.", |s| {
                s.run(
                    "Writing the report\u{2026}",
                    |c| c.full_report(),
                    |s, text| {
                        appkit::sys::copy_to_clipboard(s.host.hidden_window(), &text);
                        s.tell("Report copied. Paste it into your message.");
                    },
                );
            }),
            b(ID_INGAME, "In-game settings", "What to set once in the game's own menu.", |s| {
                s.say("In-game settings", INGAME)
            }),
            b(
                ID_TEST,
                test,
                "Next start: 30 fps and a blurry image, to prove settings reach the game.",
                Main::anti_placebo,
            ),
            b(
                ID_INDICATOR,
                indicator,
                "NVIDIA's on-screen DLSS label: version, preset and real render size.",
                Main::dlss_indicator,
            ),
        ];
        let files = [
            b(ID_GAME, "Game folder", "", |s| crate::output::open(&s.core.game)),
            b(
                ID_ENGINE,
                "Engine.ini folder",
                "Documents\\My Games\\FINAL FANTASY VII REMAKE\\Saved\\Config\\WindowsNoEditor",
                |s| {
                    mkdirs(&s.core.docs);
                    crate::output::open(&s.core.docs);
                },
            ),
            b(ID_MODS, "Mods folder", "Unzip mod downloads here, one folder each.", |s| {
                let d = s.core.mods_dir();
                mkdirs(&d);
                crate::output::open(&d);
            }),
            b(ID_USER, "My CVars", "ff7_cvars_user.txt: your own lines, applied last.", |s| {
                if let Some(why) = s.core.other_materia() {
                    return s.say("Not opened", why);
                }
                s.core.make_user_file();
                s.open_text(&s.core.user_file());
            }),
            b(ID_FIX, "FF7RemakeFix.ini", "Ultrawide, HUD, movies, vignette. Needs FF7RemakeFix.", |s| {
                match s.core.fix_ini() {
                    Some(f) => s.open_text(&f),
                    None => s.tell("FF7RemakeFix isn't enabled. Set it up on the Mods tab."),
                }
            }),
        ];
        let mut hit: Option<Act> = None;
        let mut grid = |ui: &mut Ui, list: &[B], r: Rect, title: &str, cols: usize, w: f32, off: u32| {
            setup::card(ui, r, title);
            for (i, b) in list.iter().enumerate() {
                let at =
                    rect(r.x + 16.0 + (i % cols) as f32 * (w + 8.0), r.y + 40.0 + (i / cols) as f32 * 40.0, w, 32.0);
                if ui.enabled(b.id != off, |ui| ui.button(b.id, at, b.label, Kind::Normal)) {
                    hit = Some(b.act);
                }
                if !b.tip.is_empty() {
                    ui.tip(b.tip);
                }
            }
        };
        let y = v.y + 16.0;
        let cache_off = if self.is_moving { ID_CACHE } else { 0 };
        grid(ui, &shaders, rect(24.0, y, 452.0, 128.0), "Shaders", 2, 206.0, cache_off);
        grid(ui, &help, rect(492.0, y, 444.0, 128.0), "Troubleshoot", 2, 202.0, 0);
        let fix_off = if self.look.has_fix { 0 } else { ID_FIX };
        grid(ui, &files, rect(24.0, y + 144.0, 912.0, 88.0), "Open", 5, 169.0, fix_off);

        let p = ui.colors();
        let r = rect(24.0, y + 248.0, 912.0, v.bottom() - 16.0 - (y + 248.0));
        setup::card(ui, r, "Last game start");
        if ui.button(ID_LOG, rect(r.right() - 140.0, r.y + 8.0, 124.0, 32.0), "Open log file", Kind::Normal) {
            hit = Some(|s| {
                let log = s.core.log_path();
                if is_file(&log) { s.open_text(&log) } else { s.tell("No log yet: start the game once.") }
            });
        }
        ui.tip("ff7r_loader.log in the game folder.");
        let text = self.look.report.trim_end();
        ui.scroll(ID_REPORT, rect(r.x + 16.0, r.y + 46.0, r.w - 24.0, r.h - 58.0), |ui, v| {
            ui.paragraph(text, rect(v.x, v.y, v.w - 16.0, v.h), Font::Body, p.text2)
        });
        if let Some(act) = hit {
            act(self);
        }
    }
    fn open_text(&self, f: &str) {
        appkit::sys::open_in_notepad(std::path::Path::new(f));
    }

    fn anti_placebo(&mut self) {
        if let Some(why) = self.core.other_materia() {
            return self.say("Not turned on", why);
        }
        let on = !self.core.test_on();
        let t = match (self.core.set_test(on), on) {
            (false, _) => "Could not write ff7_cvars_test.txt.",
            (true, true) => {
                "Anti-placebo test is on: start the game and look for a 30 fps lock and a blurry image. Turn it off afterwards."
            }
            (true, false) => "Anti-placebo test is off. Your settings apply again at the next start.",
        };
        self.tell(t);
        self.refresh();
    }

    // ---- SCSKiller ----

    fn find_scskiller(&mut self) -> bool {
        if !self.core.scs_folder().is_empty() {
            return true;
        }
        const PICK: i32 = 100;
        let a = Dialog::new(INFO.name, "SCSKiller isn't installed", "It compiles shaders before you play.")
            .choice(dialog::OK, "Open its download page", "github.com/BlueHeisenberg/SCSKiller", Kind::Primary)
            .choice(PICK, "Pick SCSKiller.exe", "For a portable copy", Kind::Normal)
            .button(dialog::CANCEL, "Cancel", Kind::Normal)
            .default(dialog::OK)
            .cancel(dialog::CANCEL)
            .show(self.owner());
        if a.id == dialog::OK {
            crate::output::open(shaders::SCS_PAGE);
        }
        if a.id != PICK {
            return false;
        }
        let Some(f) = appkit::sys::pick_file(self.owner(), "Find SCSKiller.exe", "SCSKiller", "SCSKiller.exe") else {
            return false;
        };
        self.core.app_put("Materia", "SCSKillerFolder", Some(parent_of(&crate::util::text(&f))));
        self.save();
        !self.core.scs_folder().is_empty()
    }
    /// True: it runs in a console of its own.
    fn scskiller(&mut self, args: &str, admin: bool) -> bool {
        if !self.find_scskiller() {
            return false;
        }
        match self.core.scs_run(args, admin) {
            Ok(true) => return true,
            Ok(false) => self.tell("This SCSKiller copy has no cli\\scskiller.exe; opening the app instead."),
            Err(why) => self.tell(why),
        }
        false
    }
    fn compile(&mut self) {
        if crate::game::game_window() {
            return self.tell("Close the game first: SCSKiller compiles while the game is closed.");
        }
        // First a look around, so a fresh install or a game update is known; then this game only.
        if self.scskiller("{cli} scan && {cli} compile \"FINAL FANTASY VII REMAKE\"", false) {
            self.tell("SCSKiller is compiling the game's shaders in its own window. Start the game when it says done.");
        }
    }

    // ---- the graphics driver's shader cache ----

    fn shader_cache(&mut self) {
        let look = |_: &mut Core| {
            let v = shaders::shader_caches();
            (shaders::shader_cache_text(&v), v.is_empty(), v.iter().any(|c| c.moved))
        };
        self.run("Looking at the shader cache\u{2026}", look, |s, (text, none, moved)| {
            const MOVE: i32 = 100;
            const BACK: i32 = 101;
            const SIZE: i32 = 102;
            let text = format!(
                "SCSKiller compiles into your GPU driver's shader cache. The game reads it from there:\n\n{text}\n\nAll games share it. SCSKiller's own data stays in %LOCALAPPDATA%\\SCSKiller."
            );
            let mut d = Dialog::new(INFO.name, "Where shaders are saved", &text);
            if !none {
                d = d.choice(MOVE, "Move to another folder", "A fast SSD with free space. Takes a while for a big cache.", Kind::Normal);
            }
            if moved {
                d = d.choice(BACK, "Move back to the default place", "", Kind::Normal);
            }
            let size = "Through SCSKiller (admin), so compiled shaders aren't pushed out.";
            d = d.choice(SIZE, "Raise the size limit to 100 GB", size, Kind::Normal);
            let id = d.button(dialog::CANCEL, "Close", Kind::Normal).default(dialog::CANCEL).cancel(dialog::CANCEL).show(s.owner()).id;
            let dest = match id {
                SIZE => {
                    if s.scskiller("{cli} cache set 100", true) {
                        s.tell("SCSKiller is setting the shader cache size in its own window.");
                    }
                    return;
                }
                BACK => String::new(),
                MOVE => match appkit::sys::pick_folder(s.owner(), "Folder for the shader cache") {
                    Some(p) => crate::util::text(&p),
                    None => return,
                },
                _ => return,
            };
            s.move_cache(dest);
        });
    }
    /// Can take minutes, so the rest of Materia stays usable.
    fn move_cache(&mut self, dest: String) {
        self.is_moving = true;
        self.tell("Moving the shader cache. Keep games closed until it's done.");
        let (out, sender, c) = (self.moving.clone(), self.host.sender(), self.core.clone());
        std::thread::spawn(move || {
            let count = || shaders::shader_caches().iter().filter(|c| c.moved).count();
            let before = count();
            let r = c.move_shader_cache(&dest);
            *out.lock().unwrap() = Some((count() > before, r));
            sender.send(CACHE_MOVED, 0);
        });
    }
    pub fn cache_moved(&mut self, (more, r): CacheMoved) {
        // For Uninstall: only what this program moved goes back. After an error some of it may have.
        if r.is_ok() || more {
            let moved = shaders::shader_caches().iter().any(|c| c.moved);
            self.core.app_put("Materia", MOVED, moved.then_some("1"));
            self.save();
        }
        match r {
            Ok(t) => {
                self.tell(t.as_str());
                self.say("Shader cache", &t);
            }
            Err(why) => {
                self.tell(why.as_str());
                self.say("The shader cache wasn't moved", &why);
            }
        }
    }

    // ---- NVIDIA's DLSS indicator ----

    fn dlss_indicator(&mut self) {
        if shaders::indicator_value().is_empty() {
            return self.say("NVIDIA driver not found", "The DLSS indicator is part of NVIDIA's driver.");
        }
        const HERE: i32 = 100;
        const EVERYWHERE: i32 = 101;
        const OFF: i32 = 102;
        let all = shaders::indicator_everywhere();
        let now = if all {
            "on in every game"
        } else if self.core.indicator_here() {
            "on in this game only"
        } else {
            "off"
        };
        let text = format!(
            "A label in a corner of the screen with the DLSS version, preset and real render size.\n\nNow: {now}."
        );
        let here = if all {
            "Other games stop showing it. Asks for admin rights this once."
        } else {
            "No admin rights, no change to Windows."
        };
        let off = if all { "Off in every game again. Asks for admin rights." } else { "No label in any game." };
        let every =
            "Changes a Windows setting for all games, with admin rights. Stays on after the game and Materia close.";
        let id = Dialog::new(INFO.name, "Where should the DLSS indicator show?", &text)
            .choice(HERE, "Only in this game", here, Kind::Normal)
            .choice(EVERYWHERE, "In every game", every, Kind::Normal)
            .choice(OFF, "Off", off, Kind::Normal)
            .button(dialog::CANCEL, "Cancel", Kind::Normal)
            .default(if all { EVERYWHERE } else { HERE })
            .cancel(dialog::CANCEL)
            .show(self.owner())
            .id;
        if ![HERE, EVERYWHERE, OFF].contains(&id) {
            return;
        }
        if id == HERE && !is_file(&self.core.ini.path) {
            return self
                .say("Press Apply once first", "It puts Materia's loader in the game, which shows the indicator.");
        }
        if let Some(why) = self.core.other_materia().filter(|_| id == HERE) {
            return self.say("Not turned on", why);
        }
        let job = move |c: &mut Core| {
            if !c.switch_indicator(id == EVERYWHERE) {
                return "Windows didn't allow the change: the DLSS indicator stays as it was.".to_string();
            }
            let value = if id == HERE { "1" } else { "0" };
            if is_file(&c.ini.path) && c.other_materia().is_none() && !c.put("Features", "DLSSIndicator", value) {
                return format!("Could not write {}.", c.ini.path);
            }
            match id {
                OFF => "DLSS indicator: off from the next game start.",
                EVERYWHERE => "DLSS indicator: on in every game until you turn it off here.",
                _ if c.loader_ready() && !c.vanilla() => "DLSS indicator: on in this game from its next start.",
                _ => "DLSS indicator: on in this game. Press Apply, then start the game.",
            }
            .into()
        };
        self.run("Changing the DLSS indicator\u{2026}", job, |s, t| s.tell(t));
    }
}
