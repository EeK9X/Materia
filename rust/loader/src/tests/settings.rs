use super::{alone, delete, file, write};
use crate::config::{self, Config, load, parse_key};
use crate::image::{Image, image};
use crate::stack::{self, Mods, Stack, build_command_line};
use crate::win::{G, wide_at};
use crate::{game, guard};
use windows::Win32::System::Environment::GetCommandLineW;
use windows::Win32::System::LibraryLoader::GetModuleHandleW;
use windows::Win32::System::Threading::{ABOVE_NORMAL_PRIORITY_CLASS, HIGH_PRIORITY_CLASS};
use windows::Win32::UI::Input::KeyboardAndMouse::*;

fn loaded(ini: &str) -> Config {
    write(game::INI_NAME, ini);
    let c = load(&Mods::default());
    delete(&[game::INI_NAME]);
    c
}

#[test]
fn key_names() {
    let keys = [
        ("F7", VK_F7.0),
        ("f12", VK_F12.0),
        ("F24", VK_F24.0),
        ("NumPlus", VK_ADD.0),
        ("k", b'K'.into()),
        ("0x76", 0x76),
        ("0XC0", 0xC0),
        ("None", 0),
        ("0", 0),
        ("", 5),
        ("Num4", VK_NUMPAD4.0),
        ("pageup", VK_PRIOR.0),
        ("ScrollLock", VK_SCROLL.0),
        ("7", b'7'.into()),
        ("F", b'F'.into()),
        ("Nonsense", 5),
        ("F25", 5),
        ("0x100", 5),
        ("0x", 5),
        ("\u{e4}", 5),
    ];
    for (name, key) in keys {
        assert_eq!(parse_key(name, 5), key, "{name}");
    }
}

#[test]
fn ini_values() {
    let _alone = alone();
    let d = load(&Mods::default());
    assert!(!d.own_menu && d.own_menu_key == VK_END.0, "Materia's menu: off by default, key End");
    assert!(!d.fallbacks && d.safe_mode && !d.exclusive_fullscreen && !d.dlss_indicator && d.cvar_payload);
    assert_eq!(d.fov, Config::DEFAULT.fov);
    assert_eq!(d.stack, Stack::Untouched);

    let c = loaded("[FOV]\r\nEnabled=1\r\nValue=100 ; comment\r\nKeyUp=PageUp\r\nStep=2.5\r\n");
    assert!(c.fov.enabled && c.fov.value == 100.0 && c.fov.step == 2.5);
    assert_eq!((c.fov.key_up, c.fov.key_down, c.fov.key_recommended), (VK_PRIOR.0, VK_F7.0, VK_F10.0));
    assert_eq!(c.fov.recommended, 90.0);
    let c = loaded("[FOV]\r\nKeyRecommended=F11\r\nRecommended=95\r\n");
    assert_eq!((c.fov.key_recommended, c.fov.recommended), (VK_F11.0, 95.0));
    let c = loaded("[FOV]\r\nValue=999\r\nStep=0\r\nGameFOV=5\r\nRecommended=x\r\n");
    assert_eq!((c.fov.value, c.fov.step, c.fov.game, c.fov.recommended), (130.0, 5.0, 55.0, 90.0), "out of range");

    let c = loaded("[Features]\r\nOwnMenu=1\r\nOwnMenuKey=Delete\r\nDevConsole=0\r\n");
    assert!(c.own_menu && c.own_menu_key == VK_DELETE.0 && !c.dev_console);
    let c = loaded("[Features]\r\nOwnMenu=1\r\nOwnMenuKey=Nonsense\r\n");
    assert_eq!(c.own_menu_key, VK_END.0, "an unknown key name falls back to End");

    let c = loaded("[Advanced]\r\nExitGuardSeconds=0\r\nReassertSeconds=9999\r\nSafeMode=0\r\nFallbacks=1\r\n");
    assert_eq!((c.exit_guard_seconds, c.reassert_seconds), (1, 600));
    assert!(!c.safe_mode && c.fallbacks);

    let ini = "[Stack]\r\nMode=DX12 ; comment\r\n[Performance]\r\nProcessPriority=High\r\nCacheCCDAffinity=Off\r\n";
    let c = loaded(ini);
    assert_eq!((c.stack, c.stack_why, c.priority), (Stack::Dx12, "Mode=DX12", Some(HIGH_PRIORITY_CLASS)));
    assert!(!c.cache_ccd_affinity);
    assert_eq!(loaded("[Performance]\r\nProcessPriority=abovenormal").priority, Some(ABOVE_NORMAL_PRIORITY_CLASS));

    write("usefullscreen.txt", "");
    assert!(load(&Mods::default()).exclusive_fullscreen, "usefullscreen.txt from an FFVIIHook setup");
    delete(&["usefullscreen.txt"]);

    write(game::INI_NAME, "; note\r\n[Other]\r\nA=1\r\n");
    assert!(config::ini().set("Configurator", "RenderScale", "50"));
    assert_eq!(config::ini().int("Configurator", "RenderScale", 0), 50);
    let text = std::fs::read_to_string(file(game::INI_NAME)).unwrap();
    assert!(text.starts_with("; note\r\n[Other]\r\nA=1\r\n"), "other lines stay: {text}");
    delete(&[game::INI_NAME]);
}

#[test]
fn dlss_indicator() {
    let _alone = alone();
    const NAME: &str = "__NGX_SHOW_INDICATOR";
    crate::show_dlss_indicator(&Config::DEFAULT);
    assert!(std::env::var_os(NAME).is_none(), "off by default: the game's environment is left alone");
    crate::show_dlss_indicator(&loaded("[Features]\r\nDLSSIndicator=1\r\n"));
    assert_eq!(std::env::var(NAME).as_deref(), Ok("1024"), "on: tells NVIDIA's DLLs in this process");
    // SAFETY: Windows locks the environment itself.
    unsafe { std::env::remove_var(NAME) };
}

#[test]
fn stack_from_mods() {
    let _alone = alone();
    let chosen = || {
        let mods = stack::scan_mods(true);
        let (stack, why) = stack::choose("Auto", &mods);
        (mods, stack, why)
    };
    const LUMA: &str = "Luma-Final Fantasy VII Remake.addon";
    write(LUMA, "x");
    let (mods, stack, why) = chosen();
    assert!(mods.luma && stack == Stack::Dx11, "Luma: {why}");
    write("d3d12.dll", "x");
    assert_eq!(chosen().1, Stack::Dx12, "Async Shader Compile");
    write("scskiller.ini", "x"); // d3d12.dll is SCSKiller's recorder now
    let (mods, stack, _) = chosen();
    assert!(mods.scskiller && stack == Stack::Dx11, "SCSKiller's recorder does not override Luma");
    delete(&[LUMA]);
    std::fs::create_dir(file("Luma")).unwrap();
    write(r"Luma\Luma.toml", "x");
    assert!(!chosen().0.luma3, "Luma.toml left behind doesn't count as Luma");
    std::fs::create_dir(file(r"Luma\Bin")).unwrap();
    let (mods, stack, why) = chosen();
    assert!(mods.luma3 && stack == Stack::Dx11, "Luma 3.x is found by its Bin folder: {why}");
    std::fs::remove_dir_all(file("Luma")).unwrap();
    let (_, stack, why) = chosen();
    assert_eq!(stack, Stack::Untouched, "SCSKiller's recorder alone does not force DX12: {why}");
    delete(&["d3d12.dll", "scskiller.ini"]);
    write("dxgi.dll", "x");
    assert_eq!(chosen().1, Stack::Untouched, "plain ReShade does not force a stack");
    delete(&["dxgi.dll"]);
    write("renodx-dlss5.addon64", "x");
    let (mods, stack, _) = chosen();
    assert!(mods.dlss5 && !mods.renodx && stack == Stack::Untouched, "the DLSS 5 add-on is not RenoDX HDR");
    delete(&["renodx-dlss5.addon64"]);
    write("xinput1_3.dll", "x");
    assert!(!stack::scan_mods(true).ffviihook && stack::scan_mods(false).ffviihook, "our own file isn't FFVIIHook");
    delete(&["xinput1_3.dll"]);
    std::fs::create_dir(file("dsound.dll")).unwrap();
    assert!(!chosen().0.asi_dsound, "a folder is no mod file");
    std::fs::remove_dir(file("dsound.dll")).unwrap();
}

#[test]
fn command_line() {
    let line = r#""G:\Epic\FF7\ff7remake_.exe" -dx11 -EpicPortal  -epicusername="A B" -DX12 -sm5"#;
    let expected = r#""G:\Epic\FF7\ff7remake_.exe" -EpicPortal  -epicusername="A B" -dx12"#;
    assert_eq!(build_command_line(line, "-dx12"), expected);
    assert_eq!(build_command_line("ff7remake_.exe", "-dx11"), "ff7remake_.exe -dx11");
    assert_eq!(build_command_line("ff7remake_.exe\t-vulkan  ", "-dx11"), "ff7remake_.exe -dx11");
    assert_eq!(build_command_line(r#""C:\a b\x.exe"#, "-dx11"), r#""C:\a b\x.exe -dx11"#, "a quote that never ends");
    assert_eq!(build_command_line(r#"x.exe -a="b -dx11" -dx11x"#, "-dx12"), r#"x.exe -a="b -dx11" -dx11x -dx12"#);
    assert_eq!(build_command_line("", "-dx12"), " -dx12");
}

/// This test program stands in for the game: a real exe with imports and a function table.
fn this_program() -> Image {
    // SAFETY: our own exe is mapped for the life of the process.
    unsafe { Image::parse(GetModuleHandleW(None).unwrap().0 as usize) }.expect("our own headers")
}

#[test]
fn forces_the_renderer() {
    let _alone = alone();
    config::set_config(Config { stack: Stack::Dx11, stack_why: "test", ..Config::DEFAULT });
    // SAFETY: the call returns a NUL-terminated text that stays valid.
    let line = || String::from_utf16_lossy(unsafe { wide_at(GetCommandLineW().0) });
    let before = line();
    let program = this_program();
    let slots = ["kernel32.dll", "KERNEL32.DLL"].map(|dll| program.import_slot(dll, "GetCommandLineW"));
    assert!(slots[0].is_some() && slots[0] == slots[1], "found by any case");
    assert_eq!(program.import_slot("kernel32.dll", "NoSuchFunction"), None);
    assert_eq!(program.import_slot("nosuch.dll", "GetCommandLineW"), None);
    let original = program.read::<usize>(slots[0].unwrap()).unwrap();
    stack::apply(&program);
    let after = line();
    assert!(program.replace_import("kernel32.dll", "GetCommandLineW", original));
    assert_eq!(after, build_command_line(&before, "-dx11"), "the program's own calls get the new line");
    assert_eq!(line(), before);
}

#[test]
fn own_function_table() {
    let program = this_program();
    let function = command_line as fn() as usize;
    assert!(program.has_functions() && program.text.contains(&function));
    assert_eq!(program.function_start(function), Some(function));
    assert_eq!(program.function_start(function + 9), Some(function));
    assert_eq!(program.function_start(0), None);
    assert!(program.read::<u32>(program.end - 3).is_none() && program.read::<u8>(program.base - 1).is_none());
    assert!(image().base == 0 || image().base != program.base);
}

#[test]
fn damaged_headers() {
    let mut page = vec![0u64; 0x2000 / 8];
    let base = page.as_mut_ptr() as usize;
    // SAFETY: the page is mapped, and nothing outside it is read while the headers are wrong.
    let parse = || unsafe { Image::parse(base) }.is_some();
    assert!(!parse(), "no MZ");
    page[0] = 0x5A4D;
    assert!(!parse(), "no PE");
    page[7] = 0xFFFF_FFF0 << 32;
    assert!(!parse(), "headers outside the first page");
    page[7] = 0x80 << 32;
    page[0x80 / 8] = 0xFFFF_0000_0000_4550;
    page[0x98 / 8 + 7] = 0x2000;
    assert!(!parse(), "no sections worth reading");
}

#[test]
fn numbers_like_c() {
    let cases: [(f64, &str); 14] = [
        (0.0, "0"),
        (90.0, "90"),
        (57.5, "57.5"),
        (0.1f32 as f64, "0.1"),
        (100.0, "100"),
        (123456.0, "123456"),
        (1234567.0, "1.23457e+06"),
        (999999.5, "1e+06"),
        (0.0001, "0.0001"),
        (0.00001234, "1.234e-05"),
        (-2.5, "-2.5"),
        (0.333333333, "0.333333"),
        (1e10, "1e+10"),
        (1e100, "1e+100"),
    ];
    for (number, text) in cases {
        assert_eq!(G(number).to_string(), text);
    }
}

#[test]
fn guard_start() {
    let _alone = alone();
    let path = file(game::STATE_NAME);
    let c = &Config::DEFAULT;
    assert!(!guard::start(&path, 7, true, c) && !path.exists(), "listed build: no file");
    assert!(!guard::start(&path, 7, false, c) && guard::is_watching() && path.exists(), "first start");
    assert!(guard::start(&path, 7, false, c) && !guard::is_watching(), "the first one died: safe mode");
    std::fs::remove_file(&path).unwrap(); // Materia's Apply
    for start in 1..=3 {
        assert!(!guard::start(&path, 7, false, c), "start {start}");
        guard::clean_exit();
    }
    assert!(guard::start(&path, 7, false, c), "three early quits in a row: safe mode");
    let other = Config { fallbacks: true, ..Config::DEFAULT };
    assert!(!guard::start(&path, 7, false, &other), "other switches: watched again");
    assert!(!guard::start(&path, 7, true, c) && !path.exists(), "the build is listed now: the file goes");
}
