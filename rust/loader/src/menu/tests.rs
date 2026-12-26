//! The menu's checks. `graphics` needs a display and Direct3D 11 and 12 devices; under Wine that is Xvfb and a Vulkan
//! driver, which can be a software one (mesa-vulkan-drivers).

mod graphics;
mod stand_ins;

use super::gui::{Change, ColorMode, MOVED, PICKED, RELEASED, SWITCHED};
use super::overlay::{Input, color_mode, is_for_menu, is_kept_from_game, stays_open, text_height, view_format};
use super::save::{all_names, auto_pool, choice_lines, commit, rewrite, update_file};
use super::window::{Job, LIVE_KEYS, Window, is_live, shows, stored_choice};
use crate::config::{Config, config, ini, set_config};
use crate::options::{LUMA, M_DX11, M_DX12, M_DX12N, M_LUMA12, OPTS, Opt, PR_RECOMMENDED, PR_VANILLA, Tgt, opt_index};
use crate::stack::Stack;
use crate::tests::{alone, delete, file, write};
use crate::{fov, game};
use windows::Win32::Graphics::Dxgi::Common::*;
use windows::Win32::UI::WindowsAndMessaging::*;

fn id(key: &str) -> usize {
    opt_index(key).unwrap()
}
fn option(key: &str) -> &'static Opt {
    &OPTS[id(key)]
}

#[test]
fn opens_and_closes() {
    let none = Input::default();
    let key = Input { key: true, ..none };
    assert!(!stays_open(false, none) && stays_open(false, key), "closed until the key");
    assert!(stays_open(true, none) && !stays_open(true, key), "stays open until the key");
    let reshade = Input { reshade_open: true, ..none };
    assert!(!stays_open(true, reshade), "ReShade's overlay closes it");
    assert!(!stays_open(false, Input { key: true, ..reshade }), "and the key does nothing while that is open");
    let insert = Input { insert: true, ..none };
    assert!(stays_open(true, insert), "Insert means nothing without Luma");
    assert!(!stays_open(true, Input { luma: true, ..insert }), "Luma's key closes it");
}

#[test]
fn messages() {
    for kept in [WM_MOUSEMOVE, WM_LBUTTONDOWN, WM_XBUTTONDOWN, WM_MOUSEWHEEL, WM_MOUSEHWHEEL, WM_KEYDOWN, WM_CHAR] {
        assert!(is_kept_from_game(kept) && is_for_menu(kept), "{kept:#x}");
    }
    assert!(is_kept_from_game(WM_INPUT) && is_kept_from_game(WM_SETCURSOR));
    for release in [WM_KEYUP, WM_LBUTTONUP, WM_RBUTTONUP, WM_MBUTTONUP, WM_XBUTTONUP, WM_SYSKEYDOWN, WM_SYSKEYUP] {
        assert!(!is_kept_from_game(release) && is_for_menu(release), "what was held ends for both: {release:#x}");
    }
    for other in [WM_PAINT, WM_SIZE, WM_CLOSE, WM_ACTIVATEAPP, WM_SYSCOMMAND, WM_USER] {
        assert!(!is_kept_from_game(other) && !is_for_menu(other), "{other:#x}");
    }
}

#[test]
fn colors_and_text_size() {
    assert_eq!(color_mode(DXGI_FORMAT_R8G8B8A8_UNORM, true), ColorMode::Sdr);
    assert_eq!(color_mode(DXGI_FORMAT_R10G10B10A2_UNORM, false), ColorMode::Sdr);
    assert_eq!(color_mode(DXGI_FORMAT_R10G10B10A2_UNORM, true), ColorMode::Hdr10);
    assert_eq!(color_mode(DXGI_FORMAT_R16G16B16A16_FLOAT, false), ColorMode::ScRgb);
    assert_eq!(view_format(DXGI_FORMAT_R8G8B8A8_UNORM_SRGB), DXGI_FORMAT_R8G8B8A8_UNORM);
    assert_eq!(view_format(DXGI_FORMAT_R10G10B10A2_TYPELESS), DXGI_FORMAT_R10G10B10A2_UNORM);
    assert_eq!(view_format(DXGI_FORMAT_R16G16B16A16_FLOAT), DXGI_FORMAT_R16G16B16A16_FLOAT);
    let sizes = [(100, 720, 14.0), (100, 2160, 28.0), (150, 1080, 21.0), (200, 1080, 21.0), (70, 1080, 10.0)];
    for (percent, height, pixels) in sizes {
        assert_eq!(text_height(percent, height), pixels, "{percent}% in {height} lines");
    }
}

#[test]
fn which_options() {
    let _alone = alone();
    for key in LIVE_KEYS {
        assert_eq!(option(key).tgt, Tgt::Run, "{key}");
    }
    let shown = |mask| OPTS.iter().filter(|o| shows(o, mask)).map(|o| o.key).collect::<Vec<_>>();
    let dx11 = shown(M_DX11);
    for key in ["Upscale", "FOV", "Bloom", "Vignette", "FrameCap"] {
        assert!(dx11.contains(&key), "{key}");
    }
    for key in ["ResScale", "Resolution", "DLSSPreset", "HDR"] {
        assert!(!dx11.contains(&key), "{key}");
    }
    let dx12 = shown(M_DX12);
    assert!(dx12.contains(&"ResScale") && !dx12.contains(&"Upscale"));
    assert!(is_live(option("Upscale"), M_DX11) && is_live(option("FrameCap"), M_DX11));
    assert!(!is_live(option("Aniso"), M_DX11));
    assert!(!is_live(option("Vignette"), M_DX11) && !is_live(option("Vignette"), M_LUMA12), "Luma reads its own");
    assert!(is_live(option("Vignette"), M_DX12) && LUMA & M_DX12 == 0);
}

#[test]
fn stored_choices() {
    let upscale = option("Upscale");
    let cases = [("Quality (67%)", 2), ("quality", 2), ("DLSS Quality (old)", 2), ("5", 5), ("99", 2), ("?", 2)];
    for (stored, choice) in cases {
        assert_eq!(stored_choice(upscale, stored, PR_RECOMMENDED), choice, "{stored}");
    }
    assert_eq!(stored_choice(upscale, "", PR_VANILLA), 0);
    assert_eq!(stored_choice(upscale, "", PR_RECOMMENDED), 2);
}

#[test]
fn lines_of_choices() {
    let custom = option("Upscale").ch.last().unwrap();
    let half = choice_lines(custom, 50).unwrap();
    assert!(half.contains("OperationMode 2\n") && half.contains("MinScreenPercentage 50\n"));
    assert!(choice_lines(custom, 100).unwrap().contains("OperationMode 0\n"), "100% is DLAA");
    assert_eq!(choice_lines(custom, 20), None);
    assert_eq!(choice_lines(&option("Resolution").ch[1], 67), None, "only Materia sets the resolution");
    let names = all_names(option("Upscale"));
    assert_eq!(names.len(), 6, "{names:?}");
    assert!(names.iter().any(|n| n == "r.DynamicRes.CPUBoundScreenPercentage"));
    for option in OPTS.iter().filter(|o| shows(o, M_DX11) || shows(o, M_DX12N)) {
        assert!(option.key == "FOV" || !all_names(option).is_empty(), "{}", option.key);
    }
    let pools = [(0, None), (2048, Some(1536)), (8192, Some(4096)), (12288, Some(6144)), (32768, Some(12288))];
    for (memory, pool) in pools {
        assert_eq!(auto_pool(memory), pool, "{memory} MB");
    }
}

const CVARS: &str = "; Generated by Materia\r\n\r\n; DLSS render scale (Luma): Quality (67%)\r\n\
    r.DynamicRes.OperationMode 2\r\nr.DynamicRes.PausingDenied 1\r\nr.DynamicRes.MinScreenPercentage 67\r\n\
    r.DynamicRes.MaxScreenPercentage 67\r\nr.DynamicRes.CPUBoundScreenPercentage 67\r\n\
    ; Frame rate cap: 120 fps (max, for 144 Hz+ VRR)\r\nt.MaxFPS 120\r\nr.VSync 1\r\n";

#[test]
fn blocks_in_a_file() {
    let cap = option("FrameCap");
    let change = |text: &[u8], choice: usize| {
        String::from_utf8(rewrite(text, cap, &cap.ch[choice], cap.ch[choice].lines)).unwrap()
    };
    let block = "; Frame rate cap: 60 fps\r\nt.MaxFPS 60\r\n";
    assert_eq!(change(b"", 2), block);
    assert_eq!(change(b"r.VSync 1", 2), format!("r.VSync 1\r\n{block}"), "a last line without an end");
    assert_eq!(change(b"T.maxfps=30 ; mine\nr.VSync 1\n", 0), "r.VSync 1\n", "any spelling of the CVar");
    assert_eq!(change(b"; t.MaxFPS 30\r\n", 0), "; t.MaxFPS 30\r\n", "a comment stays");
    assert_eq!(change(b"\xEF\xBB\xBFt.MaxFPS 30\r\nr.X 1\r\n", 0), "r.X 1\r\n", "with a UTF-8 mark");
    let wide: Vec<u8> = "\u{feff}t.MaxFPS 30\r\nr.X \u{e4}\r\n".encode_utf16().flat_map(u16::to_le_bytes).collect();
    assert_eq!(change(&wide, 2), format!("r.X \u{e4}\r\n{block}"), "Notepad's Unicode");
    let odd = b"; \xE4\xFF\r\n";
    assert_eq!(rewrite(odd, cap, &cap.ch[0], ""), odd, "bytes that are no text stay as they are");
}

fn commit_choice(key: &str, choice: usize, scale: i32) -> String {
    let option = option(key);
    commit(option, &option.ch[choice], scale, is_live(option, M_DX11), config().stack)
}

#[test]
fn saving() {
    let _alone = alone();
    const FILE: &str = "ff7_cvars_dx11.txt";
    set_config(Config { stack: Stack::Dx11, ..Config::DEFAULT });
    crate::cvars::set_manager(None);
    let read = || std::fs::read_to_string(file(FILE)).unwrap();
    write(FILE, CVARS);
    write(game::INI_NAME, "[Configurator]\r\nStack=DX11\r\nUpscale=Quality (67%)\r\n");

    let note = commit_choice("Upscale", 6, 50);
    assert_eq!(note, "Game not ready: saved, applies at the next start.");
    let text = read();
    assert!(text.starts_with("; Generated by Materia\r\n\r\n; Frame rate cap: ") && !text.contains("Percentage 67"));
    assert!(text.contains("t.MaxFPS 120\r\nr.VSync 1\r\n"), "other lines stay: {text}");
    assert!(text.contains("; DLSS render scale (Luma): Custom (box below)\r\nr.DynamicRes.OperationMode 2\r\n"));
    assert!(text.contains("CPUBoundScreenPercentage 50\r\n"));
    assert_eq!(ini().text("Configurator", "Upscale", ""), "Custom (box below)");
    assert_eq!(ini().int("Configurator", "RenderScale", 0), 50);

    assert_eq!(commit_choice("Aniso", 1, 50), "", "one for the next start needs no game");
    commit_choice("FrameCap", 0, 50);
    let text = read();
    assert!(!text.contains("MaxFPS") && !text.contains("Frame rate cap") && text.contains("r.VSync 1"), "{text}");
    assert_eq!(commit_choice("Resolution", 1, 50), "Resolution override: set this one in Materia.");
    assert_eq!(read(), text);

    let window = Window::load();
    let picked = |key| window.picked[id(key)];
    assert_eq!((window.mask, window.scale), (M_DX11, 50), "the window reads the saved choices");
    assert_eq!((picked("Upscale"), picked("Aniso"), picked("FrameCap")), (6, 1, 0));

    write("ff7_cvars_test.txt", "t.MaxFPS 30\r\n");
    assert_eq!(commit_choice("FrameCap", 2, 50), "Saved. The test profile is on, so the next start ignores it.");
    assert!(read().contains("t.MaxFPS 60\r\n"));

    delete(&["ff7_cvars_test.txt", FILE]);
    write("ff7_cvars.txt", "r.Mine 7\r\nt.MaxFPS 30\r\n");
    commit_choice("FrameCap", 2, 50);
    let text = read();
    assert!(text.starts_with("; Generated by Materia\r\nr.Mine 7\r\n") && text.contains("t.MaxFPS 60\r\n"), "{text}");
    assert!(!text.contains("MaxFPS 30"), "a new file starts from the settings in use: {text}");
    delete(&["ff7_cvars.txt", FILE, game::INI_NAME]);
    assert!(!file("ff7_cvars_dx11.txt.materia-tmp").exists());
}

/// A settings file that is there but can't be read is never replaced, and the window says so.
#[test]
fn files_that_cannot_be_read() {
    use std::os::windows::fs::OpenOptionsExt;
    let _alone = alone();
    const FILE: &str = "ff7_cvars_dx11.txt";
    const NOT_SAVED: &str = "Could not save to the game folder.";
    set_config(Config { stack: Stack::Dx11, ..Config::DEFAULT });
    write(game::INI_NAME, "[Configurator]\r\nFrameCap=30 fps\r\n");

    let big = CVARS.to_string() + &";".repeat(5 << 20);
    write(FILE, &big);
    assert_eq!(commit_choice("FrameCap", 0, 67), NOT_SAVED);
    assert!(std::fs::read_to_string(file(FILE)).unwrap() == big, "every other setting is still there");
    assert_eq!(ini().text("Configurator", "FrameCap", ""), "30 fps", "the choice stays what the file has");

    write(FILE, CVARS);
    let locked = std::fs::OpenOptions::new().read(true).share_mode(0).open(file(FILE)).unwrap();
    assert_eq!(commit_choice("FrameCap", 0, 67), NOT_SAVED, "in use by another program");
    drop(locked);
    assert_eq!(std::fs::read_to_string(file(FILE)).unwrap(), CVARS);
    assert_eq!(commit_choice("FrameCap", 0, 67), "Game not ready: saved, applies at the next start.");
    delete(&[FILE]);

    std::fs::create_dir(file(FILE)).unwrap(); // the file can't be made
    let cap = option("FrameCap");
    assert!(update_file(&file(FILE), String::new, cap, &cap.ch[2], cap.ch[2].lines).is_err());
    std::fs::remove_dir(file(FILE)).unwrap();
    assert!(!file("ff7_cvars_dx11.txt.materia-tmp").exists());
    delete(&[game::INI_NAME]);
}

#[test]
fn changes_in_the_window() {
    let _alone = alone();
    write(game::INI_NAME, "[Configurator]\r\nStack=DX11\r\nRenderScale=80\r\n");
    let mut window = Window::load();
    let upscale = id("Upscale");
    let row = upscale as i32;
    let mut change = |row, kind, value| window.change(Change { row, kind, value });
    let live = true;
    let job = |choice, scale| Some(Job::Option { id: upscale, choice, scale, live });
    assert_eq!(change(row, PICKED, 6), job(6, 67), "a scale that Luma's DLSS can't use");
    assert_eq!(change(row, MOVED, 50), None, "saved when the slider is released");
    assert_eq!(change(row, RELEASED, 50), job(6, 50));
    assert_eq!(change(row, PICKED, 3), job(3, 50));
    for (row, kind, value) in [(-1, PICKED, 0), (9999, PICKED, 0), (row, PICKED, 99), (row, PICKED, -1)] {
        assert_eq!(change(row, kind, value), None);
    }

    let row = id("FOV") as i32;
    fov::start(&config().fov);
    assert_eq!(change(row, SWITCHED, 1), Some(Job::Fov));
    assert_eq!(change(row, MOVED, 95), None);
    assert!(fov::is_live() && fov::value() == 95.0, "at once while dragging");
    Job::Fov.run();
    let saved =
        || (ini().int("FOV", "Enabled", 9), ini().int("FOV", "Value", 0), ini().text("Configurator", "FOV", ""));
    let matching = option("FOV").ch.iter().find(|c| c.lines.contains("FOV.Value=95\n")).unwrap();
    assert_eq!(saved(), (1, 95, matching.label.into()));
    change(row, MOVED, 97);
    Job::Fov.run();
    assert_eq!(saved(), (1, 97, matching.label.into()), "no choice in Materia matches: it keeps its own");
    assert_eq!(change(row, SWITCHED, 0), Some(Job::Fov));
    Job::Fov.run();
    assert!(!fov::is_live());
    assert_eq!(saved(), (0, 97, option("FOV").ch[0].label.into()));
    fov::start(&Config::DEFAULT.fov);
    delete(&[game::INI_NAME]);
}
