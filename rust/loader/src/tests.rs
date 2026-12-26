//! Checks of the whole start on a stand-in game image: what the scanner finds, which features go on, and what the hooks
//! do. The checks against the game's own code need its exe and are done with the C++ loader's test program.

mod engine_hooks;
mod game_updates;
mod payload;
mod settings;
mod stand_in;

use crate::config::{self, Config};
use crate::engine::{self, LISTED};
use crate::features::{self, Installed};
use crate::image::{Image, set_image};
use crate::sigs::Slot;
use crate::{fov, game, hooks, logln, win};
use stand_in::StandIn;
use std::path::PathBuf;
use std::sync::atomic::Ordering::Relaxed;
use std::sync::{Mutex, MutexGuard, Once};

/// Tests that use the loader's shared state run one at a time, in a folder of their own.
pub fn alone() -> MutexGuard<'static, ()> {
    static ALONE: Mutex<()> = Mutex::new(());
    static FOLDER: Once = Once::new();
    let guard = win::lock(&ALONE);
    FOLDER.call_once(|| {
        let folder = std::env::temp_dir().join(format!("materia-loader-test-{}", std::process::id()));
        std::fs::create_dir_all(&folder).unwrap();
        crate::log::set_path(win::wide_path(&folder.join("test.log")));
        config::set_folder(folder);
    });
    config::set_config(Config::DEFAULT);
    guard
}

pub fn file(name: &str) -> PathBuf {
    config::folder().join(name)
}

pub fn write(name: &str, contents: impl AsRef<[u8]>) {
    std::fs::write(file(name), contents).unwrap();
}

pub fn delete(names: &[&str]) {
    for name in names {
        std::fs::remove_file(file(name)).unwrap();
    }
}

/// One "game update": a fresh image, the change, then the loader's whole pass over it.
struct Scenario {
    game: StandIn,
    installed: Installed,
}

impl Scenario {
    /// Fallbacks are on here; `run_with` takes other settings.
    fn run(what: &str, listed: bool, change: impl FnOnce(&mut StandIn)) -> Self {
        Self::run_with(what, listed, Config { fallbacks: true, ..Config::DEFAULT }, change)
    }

    fn run_with(what: &str, listed: bool, settings: Config, change: impl FnOnce(&mut StandIn)) -> Self {
        hooks::stop();
        engine::reset();
        fov::set_hooked(false);
        let stamp = if listed { game::BUILDS[0].0 } else { 0x7000_0001 };
        let mut game = StandIn::new(stamp);
        change(&mut game);
        // SAFETY: the stand-in is laid out like a mapped exe and never freed.
        let image = unsafe { Image::parse(game.address(0)) }.expect("the stand-in's headers");
        LISTED.store(game::build_name(image.stamp).is_some(), Relaxed);
        logln!("--- stand-in image: {what} ({} build)", if listed { "listed" } else { "unlisted" });
        set_image(image);
        let settings = Config { exclusive_fullscreen: true, ..settings };
        config::set_config(settings.clone());
        let installed = features::install(crate::image::image(), &settings);
        features::log_summary(installed.counts, false);
        Self { game, installed }
    }

    /// Where a slot was found, relative to the image.
    fn found(&self, slot: Slot) -> Option<usize> {
        self.installed.scan.address(slot).map(|a| a - self.game.address(0))
    }

    fn found_right(&self, slot: Slot) -> bool {
        self.found(slot) == Some(self.game.at(slot))
    }
}
