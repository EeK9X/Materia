//! Settings: five pages of options in two columns, each with a way back to the preset, and the help line below.

use super::*;

const ID_SUB: u32 = 200;
const ID_PAGE_RESET: u32 = 206;
const ID_RES: u32 = 207;
const ID_SCALE: u32 = 208;
const ID_SCALE_BOX: u32 = 209;
const ID_KEY: u32 = 1100; // + 40 for each key
const ID_OPT: u32 = 2000; // + 40 for each option
const ID_OPT_RESET: u32 = 500;

const ROW: f32 = 40.0;
const COL: f32 = 424.0;
const LABEL: f32 = 193.0;
const FIELD_X: f32 = 226.0;
const FIELD: f32 = 198.0;

const KEYS: [&str; 31] = [
    "None", "F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "F11", "F12", "NumPlus", "NumMinus", "Num0",
    "Num1", "Num2", "Num3", "Num4", "Num5", "Num6", "Num7", "Num8", "Num9", "PageUp", "PageDown", "Insert", "Delete",
    "Home", "End",
];
const KEY_TIPS: [&str; 4] = [
    "Narrower FOV in game (saved).",
    "Wider FOV in game (saved).",
    "Back to the game's FOV. \u{2212} / + adjust from there.",
    "Switches to the recommended 90 and back to yours.",
];

/// A row of the page: an option, or one of the boxes that belong to one.
#[derive(Clone, Copy)]
enum Row {
    Opt(usize),
    Resolution,
    Scale,
    Keys(usize),
}

fn page_note(p: Page) -> &'static str {
    match p {
        Page::Image => {
            "Bloom and Vignette also set Luma's and RenoDX's, and Materia's choice wins at each Apply. Sharpness and grain stay in their menus."
        }
        Page::Performance => {
            "Stutter: compile shaders with SCSKiller (Tools) before playing. In DX12, Async Shader Compile catches the rest. Don't run SCSKiller's recorder with Async: both use d3d12.dll."
        }
        _ => "Point at a setting to see what it does. Grayed out: not used in this graphics mode.",
    }
}
fn help(i: usize) -> String {
    let o = &OPTS[i];
    let mut t = format!("{}: {}", o.label, o.help);
    if o.modes != ALL {
        let used: Vec<&str> = STACKS.iter().filter(|s| o.modes & s.mask != 0).map(|s| s.short).collect();
        t += &format!(" Used in: {}.", used.join(", "));
    }
    t
}

/// A choice as its box shows it. The files keep the label, which has to stay what the normal Materia writes.
fn shown(label: &str) -> &str {
    match label {
        "Auto (for the render scale)" => "Auto (by render scale)",
        "L (Transformer 2, Ultra Perf.)" => "L (for Ultra Perf.)",
        "120 fps (max, for 144 Hz+ VRR)" => "120 fps (144 Hz+ VRR)",
        "116 fps (120 Hz VRR displays)" => "116 fps (120 Hz VRR)",
        "On (recommended, with VRR too)" => "On (recommended)",
        "Off (lowest latency, tears)" => "Off (tears)",
        "Native 100% (dynamic off)" => "Native (dynamic off)",
        "On at launch (if supported)" => "On at launch",
        "Borderless (game default)" => "Borderless (default)",
        "Game default (render thread)" => "Default (render thread)",
        "Keep running (game default)" => "Keep running (default)",
        "Backup patterns (experimental)" => "Backup patterns",
        l => l,
    }
}

impl Main {
    pub fn settings_page(&mut self, ui: &mut Ui, v: Rect) {
        let p = ui.colors();
        let names = PAGES.map(|p| p.1);
        if let Some(i) = ui.segmented(ID_SUB, rect(24.0, v.y + 16.0, 540.0, 36.0), &names, self.page) {
            self.page = i;
            self.row = None;
        }
        let page = PAGES[self.page].0;
        let of_page = || (0..OPTS.len()).filter(|&i| OPTS[i].page == page);
        let n = of_page().filter(|&i| self.core.changed(i)).count();
        let base = self.core.preset_id(self.core.base);
        let (state, ink) = match n {
            0 => (format!("Matches {base}"), p.text2),
            n => (format!("{n} changed from {base}"), p.warning),
        };
        let reset = rect(830.0, v.y + 18.0, 106.0, 32.0);
        let right = if n > 0 { reset.x - 10.0 } else { reset.right() };
        ui.text_cut(&state, rect(572.0, v.y + 16.0, right - 572.0, 36.0), Font::Body, ink, RIGHT);
        if n > 0 {
            if ui.button(ID_PAGE_RESET, reset, "Reset page", Kind::Normal) {
                for i in of_page() {
                    self.core.sel[i] = self.core.preset_value(self.core.base, i);
                }
                self.changed(format!("{} page is back to the preset.", PAGES[self.page].1));
            }
            ui.tip("Puts every setting on this page back to the preset.");
        }

        let card = rect(24.0, v.y + 64.0, 912.0, v.h - 80.0);
        ui.card(card);
        let mut rows = Vec::new();
        for i in of_page() {
            rows.push(Row::Opt(i));
            match OPTS[i].key {
                "Resolution" => rows.push(Row::Resolution),
                "ResScale" => rows.push(Row::Scale),
                "FOV" => rows.extend([Row::Keys(0), Row::Keys(2)]),
                _ => {}
            }
        }
        let half = rows.len().div_ceil(2);
        let mut at = None;
        for (k, &row) in rows.iter().enumerate() {
            let x = 40.0 + (k / half) as f32 * (COL + 32.0);
            let r = rect(x, card.y + 12.0 + (k % half) as f32 * ROW, COL, ROW);
            if k % half > 0 {
                ui.divider(x, r.y, COL);
            }
            if ui.track(r) {
                at = Some(k);
            }
            if self.option_row(ui, r, row) {
                at = at.or(Some(k));
            }
        }
        let foot = card.bottom() - 56.0;
        ui.divider(40.0, foot, 880.0);
        let text = match at.map(|k| rows[k]) {
            Some(Row::Opt(i)) => help(i),
            Some(Row::Resolution) => {
                "Width x height, for example 3440x1440. Used when Resolution override is Custom.".into()
            }
            Some(Row::Scale) => "Used when a render scale is Custom. DLSS (Luma): 33-67% or 100.".into(),
            _ => page_note(page).into(),
        };
        ui.text(&text, rect(40.0, foot + 6.0, 880.0, 46.0), Font::Body, p.text2, WRAP);
    }

    /// True when the keyboard is on it.
    fn option_row(&mut self, ui: &mut Ui, r: Rect, row: Row) -> bool {
        let p = ui.colors();
        let label = rect(r.x, r.y + 4.0, LABEL, 32.0);
        let field = rect(r.x + FIELD_X, r.y + 4.0, FIELD, 32.0);
        match row {
            Row::Opt(i) => {
                let o = &OPTS[i];
                let on = o.modes & STACKS[self.core.stack].mask != 0;
                let base = self.core.preset_value(self.core.base, i);
                let off = self.core.sel[i] != base;
                let ink = if !on {
                    p.text3
                } else if off {
                    p.warning
                } else {
                    p.text
                };
                ui.text(o.label, label, Font::Body, ink, LEFT);
                if off {
                    let b = rect(r.x + LABEL + 2.0, r.y + 6.0, 28.0, 28.0);
                    if reset_button(ui, ID_OPT_RESET + i as u32, b) {
                        self.core.sel[i] = base;
                        self.changed(format!("{} is back to the preset value.", o.label));
                    }
                    ui.tip(&format!("Back to the preset's value: {}.", o.ch[base].label));
                }
                let items: Vec<&str> = o.ch.iter().map(|c| shown(c.label)).collect();
                let id = ID_OPT + i as u32 * 40;
                if let Some(k) = ui.enabled(on, |ui| ui.dropdown(id, field, &items, self.core.sel[i])) {
                    self.core.sel[i] = k;
                    self.changed("Changed. Press Apply to save.");
                }
                ui.focused(id)
            }
            Row::Resolution => {
                let on = self.core.picks("Resolution", "{CUSTOM}");
                ui.text("Custom resolution", label, Font::Body, if on { p.text } else { p.text3 }, LEFT);
                if !on {
                    gray_box(ui, ID_RES, field, &self.core.res);
                    return false;
                }
                let t = TextBox { hint: "3440x1440", max: 11, ..Default::default() };
                if ui.text_box(ID_RES, field, &mut self.core.res, t).is_some() {
                    self.changed("Changed. Press Apply to save.");
                }
                ui.focused(ID_RES)
            }
            Row::Scale => {
                let key = if luma_mode(self.core.stack) { "Upscale" } else { "ResScale" };
                let on = self.core.picks(key, "{SCALE}");
                ui.text("Custom render scale (%)", label, Font::Body, if on { p.text } else { p.text3 }, LEFT);
                let now = self.core.render_scale().unwrap_or(67).clamp(33, 100);
                ui.enabled(on, |ui| {
                    // Its number is in the box, not beside it.
                    let bar = rect(field.x - 8.0, field.y, FIELD - 54.0 + 58.0, 32.0);
                    if let Some(to) = ui.slider(ID_SCALE, bar, (33.0, 100.0), 1.0, now as f32, "") {
                        self.core.scale = format!("{to:.0}");
                        self.changed(format!("Render scale {to:.0}%. Press Apply to save."));
                    }
                    let b = rect(field.right() - 54.0, field.y, 54.0, 32.0);
                    if !on {
                        return gray_box(ui, ID_SCALE_BOX, b, &self.core.scale);
                    }
                    let t = TextBox { number: true, max: 3, ..Default::default() };
                    if ui.text_box(ID_SCALE_BOX, b, &mut self.core.scale, t).is_some() {
                        self.changed("Changed. Press Apply to save.");
                    }
                });
                ui.focused(ID_SCALE) || ui.focused(ID_SCALE_BOX)
            }
            Row::Keys(first) => {
                let text = if first == 0 { "FOV keys: \u{2212} / +" } else { "FOV keys: reset / 90" };
                ui.text(text, label, Font::Body, p.text, LEFT);
                for k in [first, first + 1] {
                    let mut items = KEYS.to_vec();
                    let now = self.core.keys[k].clone();
                    let sel = items.iter().position(|i| ieq(i, &now)).unwrap_or_else(|| {
                        items.push(&now); // set by hand in the file
                        items.len() - 1
                    });
                    let b = rect(field.x + (k - first) as f32 * 103.0, field.y, 95.0, 32.0);
                    if let Some(i) = ui.dropdown(ID_KEY + k as u32 * 40, b, &items, sel) {
                        self.core.keys[k] = items[i].to_string();
                        self.changed("Changed. Press Apply to save.");
                    }
                    ui.tip(KEY_TIPS[k]);
                }
                false
            }
        }
    }
}

/// A text box that isn't used now.
fn gray_box(ui: &mut Ui, id: u32, r: Rect, text: &str) {
    ui.enabled(false, |ui| ui.text_box(id, r, &mut String::new(), TextBox { hint: text, ..Default::default() }));
}
/// A round arrow.
fn reset_button(ui: &mut Ui, id: u32, r: Rect) -> bool {
    use appkit::canvas::{Canvas, Path, Place};
    let hit = ui.click(id, r);
    if ui.painting() {
        let p = ui.colors();
        if ui.hovered(id) {
            ui.c.fill_round(r, 6.0, p.surface2);
        }
        // Three quarters of a circle and its head, in a box of 16.
        let arrow = Path::parse(
            "M 3 8 C 3 10.8 5.2 13 8 13 C 10.8 13 13 10.8 13 8 C 13 5.2 10.8 3 8 3 C 6.2 3 4.7 3.9 3.8 5.3 M 3.4 2.4 L 3.4 5.7 L 6.7 5.7",
        );
        ui.c.stroke_path(&arrow, Place { x: r.x + 6.0, y: r.y + 6.0, scale: 1.0 }, p.warning, 1.5);
        ui.ring(id, r, 6.0);
    }
    hit
}
