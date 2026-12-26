//! Options: how Materia looks, where its settings are kept, and the two ways to undo everything.

use std::path::Path;

use super::*;

const ID_THEME: u32 = 150;
const ID_SIZE: u32 = 155;
const ID_BACKUP: u32 = 165;
const ID_RESTORE: u32 = 166;
const ID_COPY: u32 = 167;
const ID_VANILLA: u32 = 168;
const ID_UNINSTALL: u32 = 169;

impl Main {
    pub fn options_page(&mut self, ui: &mut Ui, v: Rect) {
        let p = ui.colors();
        let y = v.y + 16.0;
        setup::card(ui, rect(24.0, y, 452.0, 148.0), "Appearance");
        ui.text("Theme", rect(40.0, y + 42.0, 84.0, 36.0), Font::Body, p.text, LEFT);
        if let Some(mode) = ui.theme_choice(ID_THEME, rect(124.0, y + 42.0, 336.0, 36.0)) {
            self.set_look(ui, "Theme", mode.name());
        }
        ui.divider(40.0, y + 88.0, 420.0);
        ui.text("Text size", rect(40.0, y + 98.0, 84.0, 36.0), Font::Body, p.text, LEFT);
        if let Some(size) = ui.text_size_choice(ID_SIZE, rect(124.0, y + 98.0, 336.0, 36.0)) {
            self.set_look(ui, "TextSize", &size.to_string());
        }
        ui.tip("Makes all text and controls larger. Dragging the window wider does too, until you reopen it.");

        setup::card(ui, rect(492.0, y, 444.0, 148.0), "Your settings");
        if ui.button(ID_BACKUP, rect(508.0, y + 42.0, 202.0, 32.0), "Back up settings\u{2026}", Kind::Normal) {
            self.back_up();
        }
        ui.tip("Saves Materia's and the game's settings to a folder.");
        if ui.button(ID_RESTORE, rect(718.0, y + 42.0, 202.0, 32.0), "Restore settings\u{2026}", Kind::Normal) {
            self.restore();
        }
        ui.tip("From a backup, a settings copy, or the folder of the normal Materia. The source is only read.");
        ui.divider(508.0, y + 88.0, 412.0);
        if ui.button(ID_COPY, rect(508.0, y + 100.0, 202.0, 32.0), "Settings copy\u{2026}", Kind::Normal) {
            self.home.ask_copy(ui.host().main_window());
            if self.store.set_copy(self.home.copy.clone()).is_err() {
                self.say("Couldn't keep a copy there", "Your settings are saved in Materia's own folder only.");
            }
            self.keep_game_settings();
        }
        ui.tip("Keep a copy of your settings outside Materia's folder.");
        let copy =
            self.home.copy.as_ref().map_or("No copy".into(), |c| crate::game::compact_path(&crate::util::text(c), 30));
        ui.text_cut(&copy, rect(718.0, y + 100.0, 202.0, 32.0), Font::Body, p.text2, LEFT);

        let y = v.y + 180.0;
        setup::card(ui, rect(24.0, y, 912.0, 168.0), "Undo");
        ui.text("Restore vanilla", rect(40.0, y + 42.0, 600.0, 22.0), Font::Bold, p.text, LEFT);
        let text = "Takes every mod and the loader out of the game. Apply puts them back.";
        ui.text(text, rect(40.0, y + 64.0, 660.0, 22.0), Font::Body, p.text2, LEFT);
        if ui.button(ID_VANILLA, rect(724.0, y + 48.0, 196.0, 32.0), "Restore vanilla\u{2026}", Kind::Normal) {
            self.vanilla();
        }
        ui.divider(40.0, y + 98.0, 880.0);
        ui.text("Uninstall Materia", rect(40.0, y + 110.0, 600.0, 22.0), Font::Bold, p.text, LEFT);
        let text = "Undoes every change, then deletes Materia. You choose whether to keep your settings.";
        ui.text(text, rect(40.0, y + 132.0, 660.0, 22.0), Font::Body, p.text2, LEFT);
        if ui.button(ID_UNINSTALL, rect(724.0, y + 116.0, 196.0, 32.0), "Uninstall\u{2026}", Kind::Danger)
            && !self.cache_on_its_way()
        {
            self.save();
            self.keep_game_settings();
            if self.home.uninstall(self.owner()) {
                self.gone = true;
                self.host.exit();
            } else {
                // Stopped half way: what is still there?
                self.refresh();
            }
        }
    }

    fn vanilla(&mut self) {
        let text = "Every mod and the loader come out of the game. Materia, your settings and the Mods folder stay. Apply puts everything back.";
        if self.ask("Restore the game to vanilla?", text, "Restore vanilla", "Cancel", false) {
            self.run(
                "Restoring vanilla\u{2026}",
                |c| c.restore_vanilla(),
                |s, r| match r {
                    Ok(t) => s.tell(t),
                    Err(why) => s.mod_result(Err(format!("Not finished: {why}"))),
                },
            );
        }
    }

    fn back_up(&mut self) {
        let Some(to) = appkit::sys::pick_folder(self.owner(), "Back up settings to") else { return };
        self.save();
        let dir = unique_path(&format!("{}Materia backup {}", folder(&text(&to)), local_time()));
        mkdirs(&dir);
        let mut ok = copy(&text(self.store.file()), &format!("{dir}\\{}", INFO.settings_file));
        for f in crate::GAME_SETTINGS {
            let from = self.core.in_game(f);
            ok &= !is_file(&from) || copy(&from, &format!("{dir}\\{f}"));
        }
        if ok {
            self.say("Settings saved", &dir);
        } else {
            self.say("Not saved", &format!("Some files could not be copied to {dir}."));
        }
    }
    fn restore(&mut self) {
        let Some(from) = appkit::sys::pick_folder(self.owner(), "Pick a Materia backup or settings copy") else {
            return;
        };
        let Some((dir, new)) = self.home.find_settings(&from) else {
            return self.say("No Materia settings there", "Pick the folder that has Materia.ini in it.");
        };
        if detect::game_running() {
            return self.say("Close the game first", "Nothing was changed.");
        }
        if !self.ask("Replace your current settings?", &text(&dir), "Replace", "Cancel", true) {
            return;
        }
        // The folders of this PC stay: a backup can come from another one.
        let old = std::mem::replace(&mut self.core.app, new);
        self.core.app_put("Materia", "Game", Some(&self.core.game.clone()));
        if !is_dir(&self.core.app_get("Materia", "ModsFolder")) {
            let v = crate::ini::get(&old, "Materia", "ModsFolder").filter(|v| !v.is_empty());
            self.core.app_put("Materia", "ModsFolder", v);
        }
        self.save();
        let mut ok = true;
        // Never into the folder of a game that the normal Materia manages.
        if self.core.other_materia().is_none() {
            for f in crate::GAME_SETTINGS {
                let p = format!("{}{f}", folder(&text(&dir)));
                ok &= !is_file(&p) || copy(&p, &self.core.in_game(f));
            }
        }
        if !ok {
            self.say("Some files could not be restored", "Your other settings are back.");
        }
        let game = self.core.game.clone();
        self.core = Core::new(self.core.home.clone(), self.core.app.clone());
        let (mode, size) = crate::look(&self.core.app);
        theme::set(mode, size);
        self.host.apply_look();
        self.open_game(&game);
        self.tell("Settings restored. Press Apply to put them in the game.");
        self.dirty = true;
    }
}

/// Uninstall takes Materia's changes out of the game and Windows first. Called by the window and by `--uninstall`.
pub fn revert(home: &Home) -> Result<(), String> {
    let dir = folder(&text(&home.dir));
    let file = format!("{dir}Data\\{}", INFO.settings_file);
    let mut core = Core::new(dir, read_text(&file).map_or(String::new(), |t| t.0));
    let owner = appkit::sys::find_window(&INFO.main_class());
    let ask = |heading: &str, text: &str, yes: &str, no: &str| {
        Dialog::new(INFO.name, heading, text)
            .button(dialog::OK, yes, Kind::Normal)
            .button(dialog::CANCEL, no, Kind::Normal)
            .default(dialog::CANCEL)
            .cancel(dialog::CANCEL)
            .show(owner)
            .id
            == dialog::OK
    };
    let game = core.app_get("Materia", "Game");
    let there = is_file(&format!("{}{}", with_slash(&game), detect::GAME_EXE));
    if there && detect::game_running() {
        return Err("Close the game first. Nothing was removed.".into());
    }
    // The questions first, then the work.
    let (full, _) = core.mod_downloads();
    let mods = core.mods_dir();
    let text = format!(
        "{mods}\n{}\n\nThese folders go to the Recycle Bin. Everything else in there stays.",
        list_text(&full, 8)
    );
    let with_mods = !full.is_empty() && ask("Also delete your mod downloads?", &text, "Delete", "Keep them");
    let text = "Materia turned it on in every game. Windows asks for admin rights.";
    let label_off = !core.app_get("Materia", "DlssIndicatorWas").is_empty()
        && shaders::indicator_everywhere()
        && ask("Turn NVIDIA's DLSS indicator back off?", text, "Turn off", "Leave it");
    let text = "To its default place. This can take a few minutes.";
    let cache_back = core.app_get("Materia", "ShaderCacheMoved") == "1"
        && shaders::shader_caches().iter().any(|c| c.moved)
        && ask("Move the shader cache back?", text, "Move back", "Leave it");

    if there {
        core.set_game(&game, None);
        core.keep_game_settings();
        core.uninstall_game()?;
    }
    if label_off {
        core.switch_indicator(false);
    }
    if cache_back {
        core.move_shader_cache("").map_err(|e| format!("Shader cache: {e}"))?;
    }
    let left = core.clean_mods(with_mods);
    if !left.is_empty() {
        dialog::info(owner, INFO.name, "Some mod downloads stay", &left.join("\n"));
    }
    Ok(())
}

fn local_time() -> String {
    // SAFETY: only reads the clock.
    let t = unsafe { windows::Win32::System::SystemInformation::GetLocalTime() };
    format!("{:04}-{:02}-{:02} {:02}{:02}", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute)
}
fn text(p: &Path) -> String {
    crate::util::text(p)
}
