//! Materia's own menu from the finished DLL, in a program with the game's name that draws with DX11 or DX12: the real
//! key opens it and a click changes a setting. Needs a display and Direct3D 11 and 12 devices (Wine: Xvfb and a Vulkan
//! driver, which can be a software one). The pictures are checked in src/menu/tests.

mod common;

use common::{Folder, load, play};
use std::path::Path;
use std::time::{Duration, Instant};
use windows::Win32::Foundation::{HMODULE, HWND, LPARAM, LRESULT, WPARAM};
use windows::Win32::Graphics::Direct3D::{D3D_DRIVER_TYPE_HARDWARE, D3D_FEATURE_LEVEL_11_0};
use windows::Win32::Graphics::Direct3D11::{D3D11_SDK_VERSION, D3D11CreateDevice, ID3D11Device};
use windows::Win32::Graphics::Direct3D12::*;
use windows::Win32::Graphics::Dxgi::Common::{DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_SAMPLE_DESC};
use windows::Win32::Graphics::Dxgi::*;
use windows::Win32::UI::Input::KeyboardAndMouse::*;
use windows::Win32::UI::WindowsAndMessaging::*;
use windows::core::{IUnknown, Interface, w};

unsafe extern "system" fn game_proc(window: HWND, message: u32, w: WPARAM, l: LPARAM) -> LRESULT {
    // SAFETY: the caller's own arguments.
    unsafe { DefWindowProcW(window, message, w, l) }
}

/// The game's window and swap chain.
struct Game {
    window: HWND,
    swap_chain: IDXGISwapChain1,
}

impl Game {
    fn new(dx12: bool) -> Self {
        let class = WNDCLASSW { lpfnWndProc: Some(game_proc), lpszClassName: w!("Game"), ..Default::default() };
        let description = DXGI_SWAP_CHAIN_DESC1 {
            Width: 1280,
            Height: 720,
            Format: DXGI_FORMAT_R8G8B8A8_UNORM,
            SampleDesc: DXGI_SAMPLE_DESC { Count: 1, Quality: 0 },
            BufferUsage: DXGI_USAGE_RENDER_TARGET_OUTPUT,
            BufferCount: 2,
            SwapEffect: DXGI_SWAP_EFFECT_FLIP_DISCARD,
            ..Default::default()
        };
        // SAFETY: a window of ours, and objects that the calls fill in.
        unsafe {
            RegisterClassW(&class);
            let style = WS_POPUP | WS_VISIBLE;
            let window = CreateWindowExW(
                Default::default(),
                w!("Game"),
                w!("g"),
                style,
                0,
                0,
                1280,
                720,
                None,
                None,
                None,
                None,
            );
            let window = window.unwrap();
            let _ = SetForegroundWindow(window);
            let factory: IDXGIFactory2 = CreateDXGIFactory1().unwrap();
            let device = if dx12 { queue() } else { device() };
            let swap_chain = factory.CreateSwapChainForHwnd(&device, window, &description, None, None).unwrap();
            Self { window, swap_chain }
        }
    }

    fn frames(&self, count: u32) {
        for _ in 0..count {
            let mut message = MSG::default();
            // SAFETY: our own window, swap chain and variable.
            unsafe {
                while PeekMessageW(&mut message, None, 0, 0, PM_REMOVE).as_bool() {
                    DispatchMessageW(&message);
                }
                self.swap_chain.Present(0, DXGI_PRESENT(0)).unwrap();
            }
            std::thread::sleep(Duration::from_millis(10));
        }
    }

    fn press_end(&self) {
        for flags in [KEYBD_EVENT_FLAGS(0), KEYEVENTF_KEYUP] {
            let key = KEYBDINPUT { wVk: VK_END, dwFlags: flags, ..Default::default() };
            let input = INPUT { r#type: INPUT_KEYBOARD, Anonymous: INPUT_0 { ki: key } };
            // SAFETY: one whole input.
            assert_eq!(unsafe { SendInput(&[input], size_of::<INPUT>() as i32) }, 1);
            self.frames(5);
        }
    }

    fn click(&self, x: i32, y: i32) {
        for (message, held) in [(WM_MOUSEMOVE, 0), (WM_LBUTTONDOWN, 1), (WM_LBUTTONUP, 0)] {
            let l = LPARAM((y << 16 | x) as isize);
            // SAFETY: our own window, and messages without pointers.
            unsafe { SendMessageW(self.window, message, Some(WPARAM(held)), Some(l)) };
            self.frames(2);
        }
    }
}

fn device() -> IUnknown {
    let mut device: Option<ID3D11Device> = None;
    // SAFETY: the call fills in our variable.
    unsafe {
        D3D11CreateDevice(
            None,
            D3D_DRIVER_TYPE_HARDWARE,
            HMODULE::default(),
            Default::default(),
            None,
            D3D11_SDK_VERSION,
            Some(&mut device),
            None,
            None,
        )
    }
    .unwrap();
    device.unwrap().cast().unwrap()
}

fn queue() -> IUnknown {
    let mut device: Option<ID3D12Device> = None;
    let description = D3D12_COMMAND_QUEUE_DESC { Type: D3D12_COMMAND_LIST_TYPE_DIRECT, ..Default::default() };
    // SAFETY: the calls fill in our variables.
    unsafe {
        D3D12CreateDevice(None, D3D_FEATURE_LEVEL_11_0, &mut device).unwrap();
        device.unwrap().CreateCommandQueue::<ID3D12CommandQueue>(&description).unwrap().cast().unwrap()
    }
}

fn wait_for(what: &str, file: &Path, text: &str) {
    let start = Instant::now();
    while !std::fs::read_to_string(file).unwrap_or_default().contains(text) {
        assert!(start.elapsed() < Duration::from_secs(20), "{what}: no \"{text}\"");
        std::thread::sleep(Duration::from_millis(20));
    }
}

/// Not a test of its own: `opens_in_the_game` runs it in a copy of this program that has the game's name.
#[test]
fn as_the_game() {
    let Ok(plan) = std::env::var("LOADER_TEST_PLAN") else { return };
    let folder = std::env::current_exe().unwrap().parent().unwrap().to_path_buf();
    let log = folder.join("ff7r_loader.log");
    load(&folder.join("version.dll"));
    wait_for("the hooks are in place", &log, "menu: waiting for the game's swap chain (key 0x23)");
    let game = Game::new(plan == "dx12");
    game.frames(5);
    game.press_end();
    wait_for("the key opens the menu", &log, "menu: opened");
    game.frames(3);
    game.click(700, 240); // the frame rate cap: its list opens
    game.click(700, 313); // the third choice
    wait_for("the choice is saved", &folder.join("ff7_cvars_dx11.txt"), "t.MaxFPS ");
    game.frames(3);
    game.press_end();
    wait_for("the key closes it", &log, "menu: closed");
    println!("done");
}

fn plays(api: &str) {
    let folder = Folder::new(api);
    folder.add_dll("version.dll");
    let ini = "[Stack]\r\nMode=DX11\r\n[Features]\r\nOwnMenu=1\r\n[Configurator]\r\nStack=DX11\r\n";
    std::fs::write(folder.0.join("ff7r_loader.ini"), ini).unwrap();
    let ok = play(&folder, "as_the_game", api);
    let log = folder.text("ff7r_loader.log");
    assert!(ok, "{log}");
    let ready = format!("menu: ready on {}", api.to_uppercase());
    for line in ["menu: the system's DXGI factory", "menu: swap chain found; Present hooked (the system)", &ready] {
        assert!(log.contains(line), "the log has \"{line}\":\n{log}");
    }
    assert!(!log.contains("internal:"), "{log}");
    let (cvars, ini) = (folder.text("ff7_cvars_dx11.txt"), folder.text("ff7r_loader.ini"));
    assert!(cvars.ends_with("; Frame rate cap: 60 fps\r\nt.MaxFPS 60\r\n"), "{cvars}");
    assert!(cvars.contains("r.MotionBlur.Max "), "the new file starts from the settings in use: {cvars}");
    assert!(ini.contains("FrameCap=60 fps"), "{ini}");
}

/// One after the other: only the window in front hears the key.
#[test]
fn opens_in_the_game() {
    plays("dx11");
    plays("dx12");
}
