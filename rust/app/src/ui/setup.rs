//! Setup: graphics mode and preset, then the mods' state and this PC.

use super::*;

const ID_MODE: u32 = 100;
const ID_PRESET: u32 = 1000;
const ID_SAVE: u32 = 111;
const ID_RESET: u32 = 112;
const ID_RENAME: u32 = 113;
const ID_DELETE: u32 = 114;
const ID_MODS: u32 = 115;

/// Best first.
const MODE_ORDER: [usize; STACKS.len()] = [ST_DX11, ST_LUMA12, ST_DX12, ST_DX12N, ST_OFF];
const DESC: [&str; PR_COUNT] = [
    "The game's own look, plus the loader's fixes.",
    "For high-end PCs (RTX 4080 class and up):\n\u{2022}  DLSS Quality (Luma) or native, 16x filtering\n\u{2022}  120 fps cap, V-Sync, Windows HDR at launch\n\u{2022}  4096 shadows, longer view distance, sharper fog",
];

/// A card with its heading.
pub fn card(ui: &mut Ui, r: Rect, title: &str) {
    ui.card(r);
    let p = ui.colors();
    ui.text(title, rect(r.x + 16.0, r.y + 10.0, r.w - 32.0, 24.0), Font::Heading, p.text, LEFT);
}

impl Main {
    pub fn setup_page(&mut self, ui: &mut Ui, v: Rect) {
        self.modes(ui, rect(24.0, v.y + 16.0, 452.0, 324.0));
        self.presets(ui, rect(492.0, v.y + 16.0, 444.0, 324.0));
        let p = ui.colors();

        let r = rect(24.0, v.y + 356.0, 452.0, 144.0);
        card(ui, r, "Mods");
        let (text, tone) = self.look.over.summary.clone();
        ui.text_cut(&text, rect(40.0, r.y + 40.0, 420.0, 22.0), Font::Bold, style(p, tone), LEFT);
        let hint = "Quick setup on the Mods tab sets up what this mode needs.";
        ui.text(hint, rect(40.0, r.y + 64.0, 420.0, 22.0), Font::Body, p.text2, LEFT);
        if ui.button(ID_MODS, rect(40.0, r.y + 98.0, 148.0, 32.0), "Manage mods", Kind::Normal) {
            self.tab = T_MODS;
        }

        let r = rect(492.0, v.y + 356.0, 444.0, 144.0);
        card(ui, r, "This PC");
        for (i, line) in self.look.pc.lines().enumerate() {
            let y = r.y + 40.0 + i as f32 * 23.0;
            ui.text_cut(line, rect(508.0, y, 412.0, 22.0), Font::Body, p.text2, LEFT);
        }
    }

    fn modes(&mut self, ui: &mut Ui, r: Rect) {
        let p = ui.colors();
        card(ui, r, "Graphics mode");
        for (k, &s) in MODE_ORDER.iter().enumerate() {
            let (id, on) = (ID_MODE + s as u32, self.core.stack == s);
            let b = rect(r.x + 8.0, r.y + 38.0 + k as f32 * 56.0, r.w - 16.0, 54.0);
            if ui.click(id, b) && !on {
                self.core.stack = s;
                self.changed(format!("{} selected. Apply moves the mod files and sets the renderer.", STACKS[s].label));
                self.refresh();
            }
            if !ui.painting() {
                continue;
            }
            use appkit::canvas::Canvas;
            if on || ui.hovered(id) {
                ui.c.fill_round(b, 8.0, if on { p.accent_dim } else { p.surface2 });
            }
            let (x, y) = (b.x + 20.0, b.y + 27.0);
            ui.c.stroke_circle(x, y, 8.0, if on { p.accent } else { p.control }, 1.5);
            if on {
                ui.c.fill_circle(x, y, 4.5, p.accent);
            }
            ui.text(STACKS[s].label, rect(b.x + 40.0, b.y + 6.0, 270.0, 21.0), Font::Bold, p.text, LEFT);
            if s == ST_DX11 {
                let x = b.x + 48.0 + ui.c.text_width(STACKS[s].label, Font::Bold);
                ui.text("Recommended", rect(x, b.y + 6.0, 120.0, 21.0), Font::Small, p.accent, LEFT);
            }
            ui.text(STACKS[s].desc, rect(b.x + 40.0, b.y + 27.0, b.w - 50.0, 20.0), Font::Body, p.text2, LEFT);
            if let Some(Some((t, tone))) = self.look.over.tags.get(s) {
                ui.text(t, rect(b.x + 310.0, b.y + 6.0, b.w - 322.0, 21.0), Font::Small, style(p, *tone), RIGHT);
            }
            ui.ring(id, b, 8.0);
        }
    }

    fn presets(&mut self, ui: &mut Ui, r: Rect) {
        let p = ui.colors();
        card(ui, r, "Preset");
        let (x, w) = (r.x + 16.0, r.w - 32.0);
        let (base, n) = (self.core.base, self.core.changes());
        let mut names: Vec<String> = (0..self.core.preset_count()).map(|i| self.core.preset_label(i)).collect();
        let custom = names.len();
        if n > 0 || self.stash.is_some() {
            names.push("Custom".into());
        }
        let items: Vec<&str> = names.iter().map(String::as_str).collect();
        if let Some(i) = ui.dropdown(ID_PRESET, rect(x, r.y + 42.0, w, 32.0), &items, if n > 0 { custom } else { base })
        {
            self.choose_preset(i, custom);
        }
        ui.tip("Any change makes it Custom. Save as preset keeps your settings under a name.");

        let (state, tone) = match n {
            0 => ("Matches this preset".to_string(), Tone::Good),
            n => (format!("{n} setting{} changed", plural(n)), Tone::Warn),
        };
        ui.text(&state, rect(x, r.y + 82.0, w, 24.0), Font::Bold, style(p, tone), LEFT);
        let user = self.core.is_user(base);
        let desc = if n > 0 && !self.note.is_empty() {
            self.note.clone()
        } else if n > 0 {
            format!("{} with your changes. Save as preset to keep them.", self.core.preset_label(base))
        } else if user {
            format!("Your preset. Graphics mode: {}.", STACKS[self.core.user[base - PR_COUNT].stack].label)
        } else {
            DESC[base].to_string()
        };
        ui.text(&desc, rect(x, r.y + 112.0, w, 130.0), Font::Body, p.text2, WRAP);

        let b = rect(x, r.bottom() - 48.0, 148.0, 32.0);
        if ui.button(ID_SAVE, b, "Save as preset\u{2026}", Kind::Normal) {
            let name = if user { self.core.preset_id(base) } else { String::new() };
            self.naming = Some(Naming { rename: false, name, error: "" });
            ui.set_focus(ID_NAME + 1);
        }
        ui.tip("Saves every setting, the graphics mode and the custom boxes under a name.");
        let b = rect(b.right() + 8.0, b.y, 104.0, 32.0);
        if n > 0 {
            if ui.button(ID_RESET, b, "Reset all", Kind::Normal) {
                self.core.load_preset(base);
                self.changed("Every setting is back to the preset. Press Apply to save.");
                self.refresh();
            }
            ui.tip("Puts every setting back to this preset.");
        } else if user {
            if ui.button(ID_RENAME, b, "Rename\u{2026}", Kind::Normal) {
                self.naming = Some(Naming { rename: true, name: self.core.preset_id(base), error: "" });
                ui.set_focus(ID_NAME + 1);
            }
            if ui.button(ID_DELETE, b.moved(112.0, 0.0), "Delete\u{2026}", Kind::Danger) {
                let name = self.core.preset_id(base);
                if self.ask(
                    &format!("Delete preset \u{201C}{name}\u{201D}?"),
                    "Your current settings stay.",
                    "Delete",
                    "Cancel",
                    false,
                ) {
                    self.core.delete_preset(base);
                    self.note = "Settings from the deleted preset. Save as preset to keep them.".into();
                    self.tell(format!("Deleted preset \u{201C}{name}\u{201D}."));
                }
            }
            ui.tip("Deletes this saved preset. Your settings stay.");
        }
    }
    fn choose_preset(&mut self, i: usize, custom: usize) {
        self.note.clear();
        let n = self.core.changes();
        if i < custom {
            if n > 0 {
                self.stash = Some(self.core.current_as(""));
            }
            self.core.load_preset(i);
            self.changed("Preset loaded into every page. Press Apply to save.");
        } else if n == 0
            && let Some(u) = &self.stash
        {
            self.core.take(u);
            self.changed("Your custom settings are back. Press Apply to save.");
        }
        self.refresh();
    }
    /// From the name panel.
    pub fn take_name(&mut self, n: &Naming) -> Result<(), &'static str> {
        let name = n.name.trim();
        if let Some(why) = preset_name_error(name) {
            return Err(why);
        }
        let base = self.core.base;
        if n.rename {
            if self.core.find_user(name).is_some_and(|i| i != base) {
                return Err("Another preset has that name.");
            }
            self.core.rename_preset(base, name);
            self.tell(format!("Renamed to \u{201C}{name}\u{201D}."));
            return Ok(());
        }
        if self.core.find_user(name).is_some_and(|i| i != base)
            && !self.ask(
                &format!("Replace preset \u{201C}{name}\u{201D}?"),
                "It gets your current settings.",
                "Replace",
                "Cancel",
                false,
            )
        {
            return Err("Pick another name.");
        }
        self.core.save_as_preset(name);
        self.note.clear();
        self.tell(format!("Saved as preset \u{201C}{name}\u{201D}."));
        Ok(())
    }
}
