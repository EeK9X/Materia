//! Mods: the list, what to do for the selected mod, and the buttons for it.

use appkit::ui::{List, ListEvent};

use super::*;

pub const ID_LIST: u32 = 120;
const ID_REFRESH: u32 = 121;
const ID_DLSS: u32 = 122;
const ID_FOLDER: u32 = 123;
const ID_GET: u32 = 124;
const ID_ADD: u32 = 125;
const ID_SWITCH: u32 = 126;
const ID_OPEN: u32 = 127;
const ID_QUICK: u32 = 128;

const HEAD: f32 = 30.0;
const ROW: f32 = 28.0;
const COLS: [(&str, f32); 5] =
    [("Mod", 180.0), ("What it does", 272.0), ("Needed", 128.0), ("Download", 160.0), ("Status", 160.0)];

/// The rows of the list: a group's heading (None) or a mod.
fn entries() -> impl Iterator<Item = (Group, Option<usize>)> {
    GROUPS.iter().flat_map(|&(g, _)| {
        std::iter::once((g, None))
            .chain((0..MODS.len()).filter(move |&m| MODS[m].group == g).map(move |m| (g, Some(m))))
    })
}

impl Main {
    pub fn select_mod(&mut self, m: usize) {
        self.row = entries().position(|e| e.1 == Some(m));
    }
    fn selected_mod(&self) -> Option<usize> {
        entries().nth(self.row?)?.1
    }

    pub fn mods_page(&mut self, ui: &mut Ui, v: Rect) {
        let p = ui.colors();
        let y = v.y + 16.0;
        let (text, tone) = self.look.over.summary.clone();
        ui.text_cut(&text, rect(24.0, y, 450.0, 32.0), Font::Heading, style(p, tone), LEFT);
        if ui.button(ID_REFRESH, rect(484.0, y, 100.0, 32.0), "Refresh", Kind::Normal) {
            self.core.library.replace(None);
            self.refresh();
            self.tell("Mods list refreshed.");
        }
        ui.tip("Looks at the Mods folder again, after you add or remove files.");
        if ui.button(ID_DLSS, rect(592.0, y, 142.0, 32.0), "DLSS folder\u{2026}", Kind::Normal) {
            self.pick_dlss_folder();
        }
        ui.tip("A folder of NVIDIA DLSS files you share between games, like DLSSX's output.");
        if ui.button(ID_FOLDER, rect(742.0, y, 194.0, 32.0), "Change Mods folder\u{2026}", Kind::Normal) {
            self.pick_mods_folder();
        }
        ui.tip("Any folder for your mod downloads.");

        let bottom = v.bottom();
        let table = rect(24.0, v.y + 60.0, 912.0, bottom - 112.0 - v.y - 60.0);
        ui.card(table);
        let mut x = table.x + 16.0;
        for (name, w) in COLS {
            ui.text(name, rect(x, table.y, w - 8.0, HEAD), Font::Small, p.text2, LEFT);
            x += w;
        }
        ui.divider(table.x, table.y + HEAD, table.w);
        self.mod_list(ui, rect(table.x + 1.0, table.y + HEAD + 1.0, table.w - 2.0, table.h - HEAD - 2.0));

        let m = self.selected_mod();
        let row = m.and_then(|m| self.look.over.rows.get(m)).cloned().unwrap_or_default();
        let help = if m.is_none() { "Pick a mod to see where to get it." } else { &row.help };
        let at = rect(24.0, bottom - 106.0, 912.0, 52.0);
        // Everything odd about a folder can take more than two lines: smaller then.
        let small = ui.c.wrapped(help, Font::Body, at.w).1 > 42.0;
        ui.text(help, at, if small { Font::Small } else { Font::Body }, p.text2, WRAP);

        // In the order a mod is set up: get it, hand it to Materia, put it in the game.
        let y = bottom - 48.0;
        let files = m.filter(|_| row.has_files);
        if ui.enabled(files.is_some(), |ui| ui.button(ID_GET, rect(24.0, y, 136.0, 32.0), "Download", Kind::Normal))
            && let Some(m) = files
        {
            crate::output::open(MODS[m].page);
        }
        ui.tip("Opens the mod's download page.");
        if ui.button(ID_ADD, rect(168.0, y, 112.0, 32.0), "Install\u{2026}", Kind::Normal) {
            self.pick_downloads();
        }
        ui.tip(
            "Pick what you downloaded (zip, 7z, file). Materia puts it in the mod's folder. Or drop it on this window.",
        );
        let label = if row.on { "Disable" } else { "Enable" };
        if ui.enabled(files.is_some(), |ui| ui.button(ID_SWITCH, rect(288.0, y, 112.0, 32.0), label, Kind::Normal))
            && let Some(m) = files
        {
            if row.on { self.disable(m) } else { self.enable(m, Main::mod_result) }
        }
        ui.tip("Enable checks the mod's files and puts them in the game; Disable takes them out. Anything they replace comes back.");
        if ui
            .enabled(files.is_some(), |ui| ui.button(ID_OPEN, rect(646.0, y, 130.0, 32.0), "Open folder", Kind::Normal))
            && let Some(m) = files
        {
            self.open_mod_folder(m);
        }
        ui.tip("The mod's folder in the Mods folder.");
        if ui.button(ID_QUICK, rect(784.0, y, 152.0, 32.0), "Quick setup", Kind::Primary) {
            self.quick_setup();
        }
        ui.tip("Enables the mods this graphics mode needs, if they're downloaded, then opens the download pages of what's still missing.");
    }
    fn open_mod_folder(&self, m: usize) {
        let dir = self.core.mod_dir(m);
        mkdirs(&dir);
        crate::output::open(&dir);
    }

    fn mod_list(&mut self, ui: &mut Ui, r: Rect) {
        let p = ui.colors();
        let rows: Vec<_> = entries().collect();
        let l = List { count: rows.len(), row_h: ROW, selected: self.row, checks: false };
        let look = &self.look.over.rows;
        let hit = ui.list(ID_LIST, r, l, |ui, i, b, _| {
            let mut x = b.x + 15.0;
            let Some(m) = rows[i].1 else {
                let name = GROUPS.iter().find(|g| g.0 == rows[i].0).map_or("", |g| g.1);
                return ui.text(name, rect(x, b.y, 300.0, b.h), Font::Bold, p.text2, LEFT);
            };
            let d = &MODS[m];
            let Some(row) = look.get(m) else { return };
            let need = (row.need_text.0.as_str(), row.need_text.1);
            let cells = [
                (d.name, Tone::None),
                (d.role, Tone::Dim),
                need,
                (row.files.0.as_str(), row.files.1),
                (row.state.0.as_str(), row.state.1),
            ];
            for ((text, tone), (_, w)) in cells.into_iter().zip(COLS) {
                ui.text_cut(text, rect(x, b.y, w - 8.0, b.h), Font::Body, style(p, tone), LEFT);
                x += w;
            }
        });
        match hit {
            // A heading passes the selection on, the way it went.
            Some(ListEvent::Select(i)) => {
                let up = self.row.is_some_and(|was| i < was) && i > 0;
                self.row = Some(if rows[i].1.is_some() {
                    i
                } else if up {
                    i - 1
                } else {
                    i + 1
                });
            }
            Some(ListEvent::Open(_)) => {
                if let Some(m) = self.selected_mod().filter(|&m| m != LOADER) {
                    self.open_mod_folder(m);
                }
            }
            _ => {}
        }
    }

    // ---- folders ----

    fn pick_mods_folder(&mut self) {
        let Some(to) = appkit::sys::pick_folder(self.owner(), "Mods folder: where you unzip mod downloads") else {
            return;
        };
        let to = folder(&crate::util::text(&to));
        let from = self.core.mods_dir();
        if ieq(&to, &from) {
            return;
        }
        let mut along = false;
        let moving = self.core.movable_mods(&to);
        if !moving.is_empty() {
            const LEAVE: i32 = 100;
            let rest =
                if moving.len() < list_dir(&from).len() { "\n\nOther files in the old folder stay there." } else { "" };
            let a =
                Dialog::new(INFO.name, "Move your mods to the new folder?", &format!("{from}\n\u{2192} {to}{rest}"))
                    .button(dialog::OK, "Move", Kind::Primary)
                    .button(LEAVE, "Leave them there", Kind::Normal)
                    .button(dialog::CANCEL, "Cancel", Kind::Normal)
                    .default(dialog::OK)
                    .cancel(dialog::CANCEL)
                    .show(self.owner());
            match a.id {
                dialog::OK => along = true,
                LEAVE => {}
                _ => return,
            }
        }
        self.run(
            "Moving your mods\u{2026}",
            move |c| c.move_mods_to(&to, along),
            |s, r| {
                match r {
                    Ok(()) => s.core.make_mod_folders(),
                    Err(why) => s.say("Not all files could be moved", &why),
                }
                s.save();
                s.tell(format!("Mods folder: {}", s.core.mods_dir()));
            },
        );
    }
    fn pick_dlss_folder(&mut self) {
        if !self.core.dlss_cfg.is_empty() {
            const STOP: i32 = 100;
            let text = format!("{}\n\nNVIDIA files also takes DLSS files from this folder.", self.core.dlss_cfg);
            let a = Dialog::new(INFO.name, "DLSS folder", &text)
                .button(dialog::OK, "Change\u{2026}", Kind::Primary)
                .button(STOP, "Stop using it", Kind::Normal)
                .button(dialog::CANCEL, "Cancel", Kind::Normal)
                .default(dialog::OK)
                .cancel(dialog::CANCEL)
                .show(self.owner());
            if a.id == STOP {
                self.core.set_dlss_folder("");
                self.refresh();
                self.tell("No DLSS folder: NVIDIA files come from the Mods folder only.");
            }
            if a.id != dialog::OK {
                return;
            }
        }
        let picked =
            appkit::sys::pick_folder(self.owner(), "DLSS folder: NVIDIA DLSS files for all games (e.g. DLSSX output)");
        if let Some(d) = picked {
            self.core.set_dlss_folder(&crate::util::text(&d));
            self.refresh();
            self.tell(format!("DLSS folder: {}", self.core.dlss_cfg));
        }
    }
}
