//! Apply, Restore vanilla and Uninstall: everything that changes the game folder as a whole.

use windows::Win32::UI::Shell::*;

use crate::core::*;
use crate::detect::{self, GAME_EXE};
use crate::mods::defs::*;
use crate::mods::sync::is_config;
use crate::options::*;
use crate::output::{BACKUP, GENERATED, USER_FILE_NAME};
use crate::util::*;

/// What Apply did: the first line, and points worth reading after it.
pub struct Applied {
    pub head: String,
    pub notes: String,
}

const OTHER: &str = "The normal Materia (or FF7R Loader on its own) is installed in this game, and only one version can be at \
                     a time. Open the normal Materia and choose Uninstall on its Options tab, with \"keep my settings\" if you \
                     like, then come back. Nothing was changed.";

impl Core {
    /// The normal Materia is in this game: this preview then changes nothing in it.
    pub fn other_materia(&self) -> Option<&'static str> {
        if self.game.is_empty() || test_env("MATERIA_TEST_ADOPT").is_some() {
            return None;
        }
        let v = if exists(&self.ini.path) { self.cfg("Version") } else { String::new() };
        let theirs = (!v.is_empty() && !v.contains("rust"))
            || is_file(&self.in_game("materia\\installed.txt"))
            || has_bytes(&self.in_game(LOADER_FILE), b"FF7R Loader v")
            || self.engine_ini_taken();
        theirs.then_some(OTHER)
    }
    /// Writes a value to the game's settings file, unless that file is the normal Materia's.
    pub fn put(&self, section: &str, key: &str, value: &str) -> bool {
        self.other_materia().is_none() && self.ini.set(section, key, value)
    }
    /// The loader's note about a start that failed after a game update, next to its log.
    pub fn loader_state_files(&self) -> [String; 2] {
        [self.in_game("ff7r_loader.state"), format!("{}ff7r_loader.state", loader_data())]
    }

    pub fn apply_all(&mut self) -> Result<Applied, String> {
        clear_denied();
        if detect::game_running() {
            return Err("Close the game first: its files can't be changed while it runs.".into());
        }
        if !is_file(&self.in_game(GAME_EXE)) {
            return Err(format!("{GAME_EXE} not found in {}", self.game));
        }
        if let Some(why) = self.other_materia() {
            return Err(why.into());
        }
        // Wrong input stops it before anything is touched.
        for m in [M_DX11, M_DX12, M_OFF, STACKS[self.stack].mask] {
            self.collect(Tgt::Run, m, false)?;
        }
        let mut notes = Notes::default();
        self.sync_mods(false, false, &mut notes)?;
        self.luma_settings(&mut notes);
        self.renodx_settings(&mut notes);
        self.mode_notes(&mut notes);
        self.write_outputs(&mut notes)?;
        self.put("Configurator", "Vanilla", "0");
        if self.picked("GameMenu") == 1 {
            self.set_game_options(&mut notes);
        }
        let startup = self.collect(Tgt::Start, STACKS[self.stack].mask, false).unwrap_or_default();
        if self.picked("LooseFiles") == 1 && !startup.is_empty() {
            notes.say("Engine.ini support is off, so the Engine.ini settings won't apply.");
        }
        if let Some((w, h)) = self.render_size().filter(|(w, h)| *w > 4096 || *h > 4096) {
            notes.say(format!(
                "The render size (about {w}x{h}) is above the 4096 px limit, which breaks shadows. Pick DLSS or a lower render \
                 resolution."
            ));
        }
        if self.test_on() {
            notes.say("The anti-placebo test is still on (Tools), so only the test settings apply.");
        }
        self.sys.loader = self.installed_loader();
        match self.sys.loader.as_str() {
            "" => notes.say("FF7R Loader (xinput1_3.dll) isn't in the game folder, so none of this applies yet."),
            "other" => notes.say("The xinput1_3.dll in the game folder belongs to another mod, not FF7R Loader."),
            _ => {}
        }
        if self.ffviihook() {
            notes.say("FFVIIHook (xinput1_3.dll) is still in the game folder. Remove it: FF7R Loader replaces it.");
        }
        if self.ue4ss() {
            notes.say("UE4SS (dwmapi.dll, ue4ss folder) isn't needed with FF7R Loader. You can remove it.");
        }
        // Safe mode after a game update: Apply means "try again".
        let failed = |f: &&String| read(f).is_some_and(|d| find_bytes(&d, b"phase=ok").is_none());
        if self.loader_state_files().iter().filter(failed).filter(|f| delete_file(f)).count() > 0 {
            notes.say("The loader tries its features again at the next game start.");
        }
        Ok(Applied { head: format!("Saved for {}.", STACKS[self.stack].label), notes: notes.0 })
    }

    /// Every file of ours comes out, other mods' files go to `materia-rust\set-aside`, and the Engine.ini block goes.
    /// Settings, the Mods folder and the originals stay; Apply puts everything of ours back.
    pub fn restore_vanilla(&mut self) -> Result<String, String> {
        clear_denied();
        if let Some(why) = self.other_materia() {
            return Err(why.into());
        }
        self.sync_mods(true, false, &mut Notes::default())?;
        let aside = format!("{}set-aside\\{}\\", self.state_dir(), stamp());
        let mut n = 0;
        for f in list_dir(&self.game) {
            // With only Luma's settings left in its folder, it waits for Apply.
            let settings = ieq(&f, "Luma") && !is_dir(&format!("{}Bin", self.luma_dir()));
            let scripts = ieq(&f, "scripts") && !list_files(&self.in_game(&f), "*.asi").is_empty();
            if settings || matches(&f, APP_FILES) || self.scs_file(&f) || !(matches(&f, MOD_FILES) || scripts) {
                continue;
            }
            if !self.move_file(&self.in_game(&f), &format!("{aside}{f}")) {
                return Err(format!("Could not move {}.", self.in_game(&f)));
            }
            n += 1;
        }
        let paks = self.paks_dir();
        for f in list_dir(&paks) {
            n += usize::from(self.move_file(&format!("{paks}{f}"), &format!("{aside}Paks\\{f}")));
        }
        self.update_engine_ini(&[])?;
        self.put("Configurator", "Vanilla", "1");
        self.sys.loader = self.installed_loader();
        self.log(&format!("restore vanilla ({n} other entries set aside)"));
        let mut msg = "The game is vanilla. Apply puts Materia's mods and settings back.".to_string();
        if n > 0 {
            msg += &format!(" {n} other mod file{} moved to {STATE_FOLDER}\\set-aside.", plural(n));
        }
        Ok(msg)
    }

    /// Undoes everything in the game: our files out, the originals back, settings, logs and the Engine.ini block gone.
    /// Files that were set aside stay where they are.
    pub fn uninstall_game(&mut self) -> Result<String, String> {
        clear_denied();
        let st = self.installed();
        // The normal Materia came in afterwards: its settings files have the same names and are no longer ours.
        let theirs = self.other_materia().is_some();
        let luma = self.mod_on(LUMA_MOD) || st.has(LUMA_MOD) || self.cfg("LumaUsed") == "1";
        self.sync_mods(true, true, &mut Notes::default())?;
        let mut failed = Vec::new();
        let mut remove = |p: String| {
            if is_dir(&p) {
                delete_tree(&p)
            } else {
                _ = delete_file(&p)
            }
            if exists(&p) {
                failed.push(p);
            }
        };
        if !theirs {
            if luma {
                for f in ["Luma.toml", "Luma.log", "Cache", "Dump"] {
                    remove(format!("{}{f}", self.luma_dir()));
                }
                remove_dir(&self.luma_dir()); // unless something else is in it
            }
            for f in LOADER_FILES {
                remove(self.in_game(f));
            }
            for f in CVAR_FILES {
                let p = self.in_game(f);
                remove(format!("{p}.tmp"));
                // Somebody's own file in the place of Materia's stays.
                if *f != USER_FILE_NAME && is_file(&p) && !has_bytes(&p, GENERATED.as_bytes()) {
                    continue;
                }
                remove(p.clone());
                let mine = format!("{p}.bak");
                if *f != USER_FILE_NAME && !exists(&p) && is_file(&mine) {
                    rename(&mine, &p, Default::default()); // the user's own file from before the first Apply
                }
            }
        }
        // Mod files changed by hand that waited for their mod are the user's: they stay, with the other set-aside files.
        let mut stuck = false;
        for m in list_dir(&format!("{}keep", self.state_dir())) {
            let from = format!("{}keep\\{m}\\", self.state_dir());
            for r in walk(&from).iter().filter(|r| !is_config(r)) {
                let to = unique_path(&format!("{}set-aside\\{r}", self.state_dir()));
                stuck |= !self.move_file(&format!("{from}{r}"), &to);
            }
        }
        for f in ["installed.txt", "installed.txt.tmp", "materia.log", "reshade"] {
            remove(format!("{}{f}", self.state_dir()));
        }
        let keep = format!("{}keep", self.state_dir());
        if !stuck {
            remove(keep.clone());
        }
        remove_empty_tree(&self.state_dir()); // set-aside and originals that couldn't go back stay
        for f in ["ff7r_loader.log", "ff7r_loader.state"] {
            remove(format!("{}{f}", loader_data()));
        }
        remove_dir(&loader_data());
        if let Err(e) = self.update_engine_ini(&[]) {
            failed.push(e);
        } else {
            remove(format!("{}{BACKUP}", self.engine_ini()));
        }
        if stuck {
            failed.push(keep);
        }
        self.sys.loader = self.installed_loader();
        if !failed.is_empty() {
            return Err(format!(
                "These could not be removed (close any program using them, then try again):\n{}",
                failed.join("\n")
            ));
        }
        let mut msg = "Materia is removed from the game.".to_string();
        if is_dir(&self.state_dir()) {
            msg += &format!(" Files you set aside are still in {}", self.state_dir());
        }
        Ok(msg)
    }
    /// Another program in the loader's place: out of the way, where the user finds it.
    pub fn set_aside_hook(&self) -> bool {
        let p = self.in_game(LOADER_FILE);
        self.move_file(&p, &unique_path(&format!("{}set-aside\\{LOADER_FILE}", self.state_dir())))
    }
}
/// Where the loader keeps its log and state when it can't write in the game folder.
pub fn loader_data() -> String {
    format!("{}FF7R Loader Rust\\", known(&FOLDERID_LocalAppData))
}
