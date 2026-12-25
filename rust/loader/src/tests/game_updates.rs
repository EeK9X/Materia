use super::stand_in::*;
use super::{Scenario, alone};
use crate::config::Config;
use crate::engine;
use crate::features::{Counts, states};
use crate::fov;
use crate::sigs::{Expected, Kind, SIGNATURES, Slot, signatures_of};
use std::sync::atomic::Ordering::Relaxed;

const FUNCTIONS: [Slot; 10] = [
    Slot::ConstructObject,
    Slot::ViewportInit,
    Slot::PakExists,
    Slot::LooseFile,
    Slot::InputA,
    Slot::InputB,
    Slot::CVarSet,
    Slot::ConsoleState,
    Slot::Camera,
    Slot::CutsceneCamera,
];
const NO_FALLBACKS: Config = Config::DEFAULT;

#[test]
fn as_shipped() {
    let _alone = alone();
    let s = Scenario::run("as shipped", true, |_| {});
    let (g, scan, image) = (&s.game, &s.installed.scan, crate::image::image());
    assert_eq!(g.clashes, 0, "no two signatures contradict each other");
    for slot in Slot::ALL.into_iter().filter(|s| s.expects() != Expected::CallSites) {
        let f = scan.found(slot);
        assert!(f.address.is_some() && f.nth == 0 && !f.conflict, "{slot:?} is found by its primary signature");
    }
    for (i, signature) in SIGNATURES.iter().enumerate().filter(|(_, s)| !matches!(s.kind, Kind::Sites { .. })) {
        let same = scan.candidate(image, i) == scan.found(signature.slot).seen;
        assert!(same, "entry {i} ({:?}) alone gives the primary's address", signature.slot);
    }
    assert!(s.found_right(Slot::ConstructObject) && s.found_right(Slot::Camera));
    assert_eq!(s.found(Slot::GEngine), Some(G_ENGINE));
    assert_eq!(s.found(Slot::SetRes), Some(G_SETRES));
    assert_eq!(s.found(Slot::WindowMode), Some(R_WF));
    assert_eq!(s.found(Slot::MaxFps), Some(g.at(Slot::MaxFps) + 0x2B));
    assert_eq!(s.installed.manager, Some(g.address(G_MANAGER)));
    assert_eq!(scan.primary_hits(Slot::FindSite), 3, "three call sites vote, the one for another CVar is ignored");

    let set = g.address(g.at(Slot::CVarSet));
    let loose = g.address(g.at(Slot::LooseFile));
    assert_eq!(image.function_start(set + 0x80), Some(set), "a chunk leads to its function");
    assert_eq!(image.function_start(loose + 5), Some(loose));
    assert_eq!(image.function_start(loose + g.size(Slot::LooseFile as usize) + 8), None, "between functions");

    let on = states();
    for state in [&on.console, &on.input, &on.loose_files, &on.resolution, &on.max_fps, &on.fullscreen] {
        assert_eq!(state, "ON");
    }
    assert_eq!(on.fov, "game FOV, 90 (game 55), hotkeys");
    assert_eq!(s.installed.counts, Counts::default(), "every feature on, no fallback used");
    let hooked: Vec<Slot> = Slot::ALL.into_iter().filter(|&slot| g.hooked(slot)).collect();
    assert_eq!(hooked, FUNCTIONS[1..], "nine hooks in place");
    let layout = engine::Layout { flags: Some(0x18), value: Some(0x68) };
    assert_eq!(engine::find_layout(image, set), layout, "read from the stand-in's code");
    assert_eq!(g.get::<3>(g.at(Slot::MaxFps) + 0x2B), [0x90, 0x89, 0xC8], "frame cap patch");
    assert_eq!(g.get::<4>(R_WF), *b"f\0\0\0", "window mode string");
}

#[test]
fn stack_frames_grew() {
    let _alone = alone();
    // an immediate of sub rsp / lea rbp in each prologue
    let frames = [
        (Slot::ConstructObject, 0x13),
        (Slot::PakExists, 0x19),
        (Slot::InputA, 0x1B),
        (Slot::InputB, 0x1B),
        (Slot::Camera, 0x10),
    ];
    let s = Scenario::run("stack frames grew", false, |g| {
        frames.iter().for_each(|(slot, at)| g.flip(g.at(*slot) + at, 0x40));
    });
    for (slot, _) in frames {
        assert!(
            s.found_right(slot) && s.installed.scan.found(slot).nth == 1,
            "{slot:?}: the relaxed prologue finds it"
        );
    }
    assert_eq!(s.installed.counts, Counts { off: 0, fallbacks: 5, held: 0 });
    assert!(s.game.hooked(Slot::InputB) && states().fov.starts_with("game FOV"));
}

#[test]
fn prologues_recompiled() {
    let _alone = alone();
    let s =
        Scenario::run("prologues recompiled", false, |g| FUNCTIONS.map(|f| g.new_prologue(f)).into_iter().collect());
    for slot in FUNCTIONS {
        let f = s.installed.scan.found(slot);
        assert!(s.found_right(slot) && f.nth >= 1, "{slot:?}: an anchor inside leads back to its start");
    }
    assert_eq!(s.installed.counts.off, 0);
    assert!(s.game.hooked(Slot::CVarSet) && s.game.hooked(Slot::CutsceneCamera));

    let s = Scenario::run_with("prologues recompiled, fallbacks off", false, NO_FALLBACKS, |g| {
        FUNCTIONS.map(|f| g.new_prologue(f)).into_iter().collect()
    });
    assert!(FUNCTIONS.iter().all(|&f| s.found(f).is_none() && !s.game.hooked(f)), "a fallback is never hooked");
    let on = states();
    assert!(on.console == "unavailable" && on.fov == "unavailable" && on.max_fps == "ON");
    let f = s.installed.scan.found(Slot::ConstructObject);
    assert!(f.held && f.seen == Some(s.game.address(s.game.at(Slot::ConstructObject))));
    assert_eq!((s.installed.counts.held, s.installed.counts.fallbacks), (10, 0), "the log counts what they would add");
}

#[test]
fn missing_functions() {
    let _alone = alone();
    let s = Scenario::run("one input handler gone", false, |g| g.wipe(Slot::InputB));
    let on = states();
    assert!(s.found(Slot::InputB).is_none() && on.input == "PARTIAL");
    assert!(
        on.console == "ON" && on.loose_files == "ON" && on.fov.starts_with("game FOV"),
        "only its own feature is off"
    );
    assert_eq!(s.installed.counts.off, 1);

    let s = Scenario::run("AllowLooseFile gone", false, |g| g.wipe(Slot::LooseFile));
    assert_eq!(states().loose_files, "unavailable");
    assert!(s.found_right(Slot::PakExists) && !s.game.hooked(Slot::PakExists), "not hooked on its own");

    let s = Scenario::run("PakFileExists gone", false, |g| g.wipe(Slot::PakExists));
    assert!(states().loose_files.starts_with("PARTIAL") && s.game.hooked(Slot::LooseFile), "Engine.ini still works");
}

/// StaticConstructObject's in-function anchor now sits in another function.
fn move_anchor(g: &mut StandIn) {
    let anchor = signatures_of(Slot::ConstructObject).find(|(_, s)| s.kind == Kind::Function).unwrap().1;
    g.fill(g.at(Slot::ConstructObject) + anchor.host.1, 0x90, 8);
    g.overlay(g.decoy() + 0x20, anchor.pattern);
}

#[test]
fn signatures_disagree() {
    let _alone = alone();
    let slot = Slot::ConstructObject;
    let s = Scenario::run("signatures disagree", true, move_anchor);
    assert!(s.found_right(slot) && s.installed.scan.found(slot).conflict, "listed build: the primary stands");
    assert_eq!(states().console, "ON");

    for fallbacks in [true, false] {
        let settings = Config { fallbacks, ..Config::DEFAULT };
        let s = Scenario::run_with("signatures disagree", false, settings, move_anchor);
        assert!(s.found(slot).is_none() && s.installed.scan.found(slot).conflict, "unlisted build: neither is used");
        assert!(
            states().console == "unavailable" && !s.game.hooked(Slot::ViewportInit) && states().loose_files == "ON"
        );
    }

    let s = Scenario::run("primary gone, fallbacks disagree", true, |g| {
        g.flip(g.at(slot) + 0x13, 0x40);
        move_anchor(g);
    });
    assert!(s.found(slot).is_none() && s.installed.scan.found(slot).conflict, "listed build, no primary: none is used");
    assert_eq!(states().console, "unavailable");
}

#[test]
fn checks_before_a_hook() {
    let _alone = alone();
    let s = Scenario::run("another mod's hook on AllowLooseFile", true, |g| {
        let at = g.at(Slot::LooseFile);
        g.put(at, &[0xE9, 0, 0x10, 0, 0]);
    });
    assert!(s.installed.scan.found(Slot::LooseFile).taken && s.found(Slot::LooseFile).is_none());
    assert!(engine::LOOSE_FILE.get().is_null() && states().loose_files == "unavailable", "not hooked a second time");
    assert!(!s.game.hooked(Slot::PakExists));

    let s = Scenario::run("prologue bytes inside another function", false, |g| {
        g.wipe(Slot::LooseFile);
        g.fill(g.decoy(), 0x90, g.size(DECOY));
        g.overlay(g.decoy() + 0x10, signatures_of(Slot::LooseFile).next().unwrap().1.pattern);
    });
    assert!(s.found(Slot::LooseFile).is_none(), "a match that is not a function start is never hooked");
    assert_eq!(states().loose_files, "unavailable");

    let s = Scenario::run("Set left the CVar vtable", false, |g| {
        g.put64(R_VTABLE + 12 * 8, g.address(g.at(Slot::ConstructObject)));
    });
    assert!(s.found_right(Slot::CVarSet) && !s.game.hooked(Slot::CVarSet));
    assert_eq!(states().resolution, "unavailable");

    let s = Scenario::run("cutscene camera calls something else", false, |g| {
        let at = g.at(Slot::CutsceneCamera);
        g.rel32(at + 39, at + 43, g.decoy());
    });
    assert!(!s.game.hooked(Slot::Camera) && !s.game.hooked(Slot::CutsceneCamera) && !fov::is_hooked());
    assert_eq!(states().fov, "unavailable");

    let other_engine = |g: &mut StandIn| {
        let at = g.at(Slot::GEngine);
        g.rel32(at + 3, at + 7, G_OTHER);
    };
    let s = Scenario::run("GEngine site loads another global", true, other_engine);
    assert_eq!(s.found(Slot::GEngine), Some(G_OTHER));
    assert!(states().console == "unavailable" && !s.game.hooked(Slot::ViewportInit), "the init must use the same one");
    let s = Scenario::run("GEngine site loads another global", false, other_engine);
    assert!(s.found(Slot::GEngine).is_none() && states().console == "unavailable", "unlisted build: none is used");
}

#[test]
fn console_manager() {
    let _alone = alone();
    // mov rax,[rcx] became another register form
    let reshape = |g: &mut StandIn| (0..4).for_each(|i| g.put(g.at(Slot::FindSite) + i * 0x20 + 7, &[0x49]));
    let s = Scenario::run("call sites reshaped", false, reshape);
    assert_eq!(s.installed.scan.primary_hits(Slot::FindSite), 0);
    assert_eq!(s.installed.manager, Some(s.game.address(G_MANAGER)), "from the CVar Set function");
    assert_eq!(s.installed.counts, Counts { off: 0, fallbacks: 1, held: 0 });

    let s = Scenario::run_with("call sites reshaped, fallbacks off", false, NO_FALLBACKS, reshape);
    assert_eq!(s.installed.manager, None);
    assert_eq!(s.installed.counts, Counts { off: 1, fallbacks: 0, held: 1 });

    let s = Scenario::run("lookup call changed", false, |g| {
        (0..4).for_each(|i| g.put(g.at(Slot::FindSite) + i * 0x20 + 19, &[0x98])); // call [rax+98h]
    });
    assert_eq!(s.installed.manager, None, "the lookup slot is not proven: no CVar calls at all");
    assert_eq!(s.installed.counts.off, 1);

    let one_site_elsewhere = |g: &mut StandIn| {
        let at = g.at(Slot::FindSite) + 0x20;
        g.rel32(at + 3, at + 7, G_OTHER);
    };
    let s = Scenario::run("call sites disagree", true, one_site_elsewhere);
    assert_eq!(s.installed.manager, None);

    let sites_elsewhere = |g: &mut StandIn| {
        for i in 0..3 {
            let at = g.at(Slot::FindSite) + i * 0x20;
            g.rel32(at + 3, at + 7, G_OTHER);
        }
    };
    let s = Scenario::run("call sites and Set disagree", false, sites_elsewhere);
    assert_eq!(s.installed.manager, None);
}

#[test]
fn every_change_is_logged() {
    let _alone = alone();
    let log = super::file("test.log");
    let _ = std::fs::remove_file(&log);
    let s = Scenario::run_with("log", false, NO_FALLBACKS, |g| {
        g.wipe(Slot::InputB);
        g.new_prologue(Slot::Camera);
    });
    let text = std::fs::read_to_string(&log).unwrap();
    let lines: Vec<&str> = text.lines().map(|l| l.split_once("] ").unwrap().1).collect();
    for line in [
        "  sig StaticConstructObject  found  RVA 0x1100",
        "  sig InputB                 NOT FOUND (skipped)",
        "  sig CameraGetView          NOT FOUND (a fallback has it; fallbacks are off)",
        "  sig FindCVarCallSite       3 matching site(s)",
        "console manager: global at RVA 0x40110 (3 call site(s) agree)",
        "features:",
        "  hook ViewportInit           at RVA 0x11C0",
        "  cvar layout: flags +0x18, value +0x68",
        "  DevConsole ............. ON",
        "  ConsoleBlocksInput ..... PARTIAL",
        "  LooseFiles (Engine.ini)  ON",
        "  FOV .................... unavailable",
        "summary: build=unlisted off=2 fallback=0 held=1 safe=0",
        "note: this loader does not know this game version. 2 feature(s) are off, 0 patch point(s) were found by \
         fallback. Update Materia.",
        "note: fallbacks have 1 more patch point(s). To use them: [Advanced] Fallbacks=1 (Materia: Fixes, After a game \
         update).",
    ] {
        assert!(lines.contains(&line), "the log has: {line}\n{text}");
    }
    assert!(text.ends_with("\r\n") && s.installed.counts.held == 1);
}

#[test]
fn setres_by_name() {
    let _alone = alone();
    let s = Scenario::run("settings code rewritten", false, |g| g.wipe(Slot::SetRes));
    let mut g = s.game;
    assert_eq!(engine::SETRES.load(Relaxed), 0);
    assert!(g.hooked(Slot::CVarSet) && states().fullscreen == "unavailable");
    assert_eq!(states().resolution, "ON (r.SetRes looked up by name)");

    // a console manager whose FindConsoleVariable returns the stand-in CVar: mov rax,imm64; ret
    let (cvar, manager, find) = (DATA + 0x200, DATA + 0x280, g.decoy() + 0x40);
    let text = DATA + 0x700;
    g.put_wide(text, "3440x1440f");
    g.put32(cvar + 0x18, 0x0500_0000);
    g.put64(cvar + 0x68, g.address(text));
    g.put(find, &[0x48, 0xB8]);
    g.put64(find + 2, g.address(cvar));
    g.put(find + 10, &[0xC3]);
    (0..20).for_each(|i| g.put64(R_FREE + i * 8, g.address(find)));
    g.put64(manager, g.address(R_FREE));
    g.put64(G_MANAGER, g.address(manager));
    use super::engine_hooks::set_through_hook;
    assert!(!set_through_hook(g.object(cvar), "1920x1080wf", crate::cvars::SET_BY_CODE), "the game's write is dropped");
    assert!(set_through_hook(g.object(cvar + 8), "1", crate::cvars::SET_BY_CODE), "other CVars pass");
}
