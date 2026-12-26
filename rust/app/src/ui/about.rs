//! About: version, updates, links, credits, and what this preview doesn't have.

use super::*;

const ID_UPDATE: u32 = 180;
const ID_LINK: u32 = 190;
const REPO: &str = "github.com/EeK9X/Materia";

const ADMIN: &str = "Windows asks for them only when you:\n\
\u{2022}  change a game in a protected folder, such as Program Files\n\
\u{2022}  show NVIDIA's DLSS indicator in every game\n\
\u{2022}  raise SCSKiller's cache limit\n\n\
Materia installs no service or driver and never starts with Windows.";
const CREDITS: [&str; 5] = [
    "MinHook: BSD 2-Clause, Tsuda Kageyu",
    "ReShade add-on headers: BSD 3-Clause, Patrick Mours",
    "Dear ImGui: MIT, Omar Cornut",
    "windows for Rust: MIT, Microsoft",
    "Mods belong to their authors. Materia bundles none.",
];

impl Main {
    pub fn about_page(&mut self, ui: &mut Ui, v: Rect) {
        let p = ui.colors();
        let y = v.y + 16.0;
        ui.card(rect(24.0, y, 452.0, 136.0));
        ui.text("Materia", rect(40.0, y + 12.0, 420.0, 30.0), Font::Title, p.text, LEFT);
        let lines = [
            format!("Version {VERSION}, a preview of the Rust version"),
            "Settings and mods for FINAL FANTASY VII REMAKE INTERGRADE".into(),
            "\u{00A9} 2026 EeK9X. Free software under the GPL.".into(),
        ];
        for (i, t) in lines.iter().enumerate() {
            ui.text(t, rect(40.0, y + 48.0 + i as f32 * 24.0, 430.0, 22.0), Font::Body, p.text2, LEFT);
        }
        let r = rect(492.0, y, 444.0, 136.0);
        setup::card(ui, r, "This preview");
        ui.text(crate::PREVIEW, rect(r.x + 16.0, y + 40.0, r.w - 32.0, 90.0), Font::Body, p.text2, WRAP);

        // As wide as the page: the line about a new version needs the room.
        let r = rect(24.0, v.y + 168.0, 912.0, update::UPDATE_ROW_H + 8.0);
        ui.card(r);
        update::row(ui, ID_UPDATE, rect(r.x, r.y + 4.0, r.w, update::UPDATE_ROW_H), &mut self.up);

        let y = v.y + 288.0;
        setup::card(ui, rect(24.0, y, 452.0, 204.0), "Links");
        let links = [
            ("Source code", REPO, "Opens the source code in your browser"),
            ("License", "GNU GPL v3", "Opens the license on GitHub in your browser"),
            (
                "Bug or idea",
                "Send feedback",
                "Opens a new GitHub issue with your Materia and Windows versions filled in. Nothing is sent until you submit it there.",
            ),
            ("Administrator", "When Windows asks, and why", "Materia runs without administrator rights."),
            ("Support", "Buy me a coffee on Ko-fi", "Opens ko-fi.com/eek9x in your browser"),
        ];
        for (i, (label, link, tip)) in links.into_iter().enumerate() {
            let y = y + 42.0 + i as f32 * 31.0;
            ui.text(label, rect(40.0, y, 120.0, 20.0), Font::Body, p.text2, LEFT);
            let hit = ui.link(ID_LINK + i as u32, 160.0, y, link, Font::Body).0;
            ui.tip(tip);
            if hit {
                match i {
                    0 => crate::output::open(&format!("https://{REPO}/tree/rust")),
                    1 => crate::output::open(&format!("https://{REPO}/blob/main/LICENSE")),
                    2 => crate::output::open(&crate::game::feedback_url()),
                    3 => self.say("Materia runs without administrator rights", ADMIN),
                    _ => crate::output::open("https://ko-fi.com/eek9x"),
                }
            }
        }
        setup::card(ui, rect(492.0, y, 444.0, 204.0), "Credits");
        for (i, t) in CREDITS.iter().enumerate() {
            ui.text(t, rect(508.0, y + 42.0 + i as f32 * 31.0, 412.0, 20.0), Font::Body, p.text2, LEFT);
        }
    }
}
