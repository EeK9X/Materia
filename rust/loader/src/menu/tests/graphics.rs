//! The menu on real Direct3D 11 and 12 devices: drawn into 8 bit, FP16 (scRGB) and 10 bit (HDR10) targets and read back,
//! then the whole way from the game's swap chain to a frame on it. MENU_TEST_SHOTS=<folder> keeps pictures (.ppm).

use super::stand_ins::{StandIn, reshade};
use super::*;
use crate::menu::gui::{Changes, Gui, View};
use crate::menu::overlay::{MENU, Target, WHITE, takes_input};
use crate::menu::window::PAGES;
use crate::menu::{add_to_reshade, dxgi, reshade_is_open, window};
use crate::win::{lock, sleep};
use std::mem::ManuallyDrop;
use std::sync::atomic::{AtomicU32, Ordering::Relaxed};
use windows::Win32::Foundation::{CloseHandle, HANDLE, HMODULE, HWND, LPARAM, LRESULT, POINT, WPARAM};
use windows::Win32::Graphics::Direct3D::{D3D_DRIVER_TYPE_HARDWARE, D3D_FEATURE_LEVEL_11_0};
use windows::Win32::Graphics::Direct3D11::*;
use windows::Win32::Graphics::Direct3D12::*;
use windows::Win32::Graphics::Dxgi::*;
use windows::Win32::System::LibraryLoader::GetModuleHandleW;
use windows::Win32::System::Threading::{CreateEventW, ResetEvent, SetEvent, WaitForSingleObject};
use windows::core::{Interface, w};

const WIDTH: u32 = 1280;
const HEIGHT: u32 = 720;
const SIZE: (i32, i32) = (WIDTH as i32, HEIGHT as i32);
const OUTPUTS: [(DXGI_FORMAT, ColorMode); 3] = [
    (DXGI_FORMAT_R8G8B8A8_UNORM, ColorMode::Sdr),
    (DXGI_FORMAT_R16G16B16A16_FLOAT, ColorMode::ScRgb),
    (DXGI_FORMAT_R10G10B10A2_UNORM, ColorMode::Hdr10),
];

// ---- the game's window ----

static KEYS: AtomicU32 = AtomicU32::new(0);
static MICE: AtomicU32 = AtomicU32::new(0);
static OTHERS: AtomicU32 = AtomicU32::new(0);
const OTHER: u32 = WM_USER + 1;

unsafe extern "system" fn game_proc(window: HWND, message: u32, w: WPARAM, l: LPARAM) -> LRESULT {
    match message {
        WM_KEYDOWN => drop(KEYS.fetch_add(1, Relaxed)),
        WM_MOUSEMOVE => drop(MICE.fetch_add(1, Relaxed)),
        OTHER => drop(OTHERS.fetch_add(1, Relaxed)),
        _ => {}
    }
    // SAFETY: the caller's own arguments.
    unsafe { DefWindowProcW(window, message, w, l) }
}

fn received() -> (u32, u32, u32) {
    (KEYS.swap(0, Relaxed), MICE.swap(0, Relaxed), OTHERS.swap(0, Relaxed))
}

struct GameWindow(HWND);

impl GameWindow {
    fn new() -> Self {
        let class =
            WNDCLASSW { lpfnWndProc: Some(game_proc), lpszClassName: w!("MateriaMenuTest"), ..Default::default() };
        // SAFETY: a static class name and a window procedure of the right type.
        let window = unsafe {
            RegisterClassW(&class); // fails the second time: the class is there
            let style = WS_POPUP | WS_VISIBLE;
            CreateWindowExW(
                Default::default(),
                class.lpszClassName,
                w!("t"),
                style,
                0,
                0,
                SIZE.0,
                SIZE.1,
                None,
                None,
                None,
                None,
            )
        };
        Self(window.unwrap())
    }
    fn send(&self, message: u32, w: usize, l: isize) {
        // SAFETY: our own window, and messages without pointers.
        unsafe { SendMessageW(self.0, message, Some(WPARAM(w)), Some(LPARAM(l))) };
    }
    fn mouse(&self, message: u32, (x, y): (i32, i32)) {
        let held = usize::from(message == WM_LBUTTONDOWN);
        self.send(message, held, (y << 16 | x) as isize);
    }
}
impl Drop for GameWindow {
    fn drop(&mut self) {
        // SAFETY: our own window.
        unsafe { DestroyWindow(self.0) }.unwrap();
    }
}

fn set_cursor(x: i32, y: i32) -> (i32, i32) {
    let mut at = POINT::default();
    // SAFETY: the call fills in our variable.
    unsafe {
        let _ = SetCursorPos(x, y);
        GetCursorPos(&mut at).unwrap();
    }
    (at.x, at.y)
}

// ---- pictures ----

struct Shot {
    format: DXGI_FORMAT,
    width: usize,
    pixels: Vec<u8>,
}

fn half(bits: u16) -> f32 {
    let (exponent, fraction) = (i32::from(bits >> 10 & 31), f32::from(bits & 1023) / 1024.0);
    let value = if exponent == 0 { fraction / 16384.0 } else { (1.0 + fraction) * 2f32.powi(exponent - 15) };
    if bits & 0x8000 != 0 { -value } else { value }
}

impl Shot {
    /// # Safety
    /// `data` must hold HEIGHT lines of `pitch` bytes.
    unsafe fn copy(format: DXGI_FORMAT, data: *const u8, pitch: usize) -> Self {
        let line = WIDTH as usize * if format == DXGI_FORMAT_R16G16B16A16_FLOAT { 8 } else { 4 };
        // SAFETY: as promised by the caller.
        let lines = (0..HEIGHT as usize).flat_map(|y| unsafe { std::slice::from_raw_parts(data.add(y * pitch), line) });
        Self { format, width: WIDTH as usize, pixels: lines.copied().collect() }
    }

    /// What the pixel holds: sRGB, linear, or PQ, as numbers.
    fn at(&self, x: usize, y: usize) -> [f32; 3] {
        let i = y * self.width + x;
        match self.format {
            DXGI_FORMAT_R16G16B16A16_FLOAT => {
                let p = &self.pixels[i * 8..];
                [0, 1, 2].map(|c| half(u16::from_le_bytes([p[c * 2], p[c * 2 + 1]])))
            }
            DXGI_FORMAT_R10G10B10A2_UNORM => {
                let p = u32::from_le_bytes(self.pixels[i * 4..][..4].try_into().unwrap());
                [0, 10, 20].map(|shift| (p >> shift & 1023) as f32 / 1023.0)
            }
            _ => [0, 1, 2].map(|c| f32::from(self.pixels[i * 4 + c]) / 255.0),
        }
    }

    fn difference(a: [f32; 3], b: [f32; 3]) -> f32 {
        a.iter().zip(b).map(|(a, b)| (a - b).abs()).sum()
    }

    /// How many points in this area are not the background: text and controls.
    fn lit(&self, x: std::ops::Range<usize>, y: std::ops::Range<usize>, background: [f32; 3]) -> usize {
        let points = y.step_by(4).flat_map(|y| x.clone().step_by(4).map(move |x| (x, y)));
        points.filter(|&(x, y)| Self::difference(self.at(x, y), background) > 0.08).count()
    }

    /// The window's background (palette 30, 33, 39, alpha 0.97 over black) in this output, and things on it.
    fn check(&self, mode: ColorMode, what: &str) {
        const PALETTE: [f32; 3] = [30.0 / 255.0, 33.0 / 255.0, 39.0 / 255.0];
        let linear = PALETTE.map(|c| ((c + 0.055) / 1.055).powf(2.4)); // all above the linear part
        let want = match mode {
            ColorMode::Sdr => PALETTE,
            ColorMode::ScRgb => linear.map(|c| c * WHITE / 80.0),
            ColorMode::Hdr10 => {
                const TO_2020: [[f32; 3]; 3] =
                    [[0.627404, 0.329283, 0.043313], [0.069097, 0.919540, 0.011362], [0.016391, 0.088013, 0.895595]];
                TO_2020.map(|row| {
                    let light: f32 = row.iter().zip(linear).map(|(m, c)| m * c).sum::<f32>() * WHITE / 10000.0;
                    let p = light.powf(0.159_301_76);
                    ((0.8359375 + 18.8515625 * p) / (1.0 + 18.6875 * p)).powf(78.84375)
                })
            }
        }
        .map(|c| c * 0.97);
        let background = self.at(338, 360); // left padding of the centered window
        let close = background.iter().zip(want).all(|(have, want)| (have - want).abs() <= 0.012 + 0.03 * want);
        assert!(close, "{what}: the window is {background:?}, not {want:?}");
        let lit = self.lit(330..950, 100..620, background);
        assert!(lit > 300, "{what}: text and controls are on the window ({lit} points)");
    }

    fn save(&self, name: &str) {
        if let Some(folder) = std::env::var_os("MENU_TEST_SHOTS").filter(|_| self.format == DXGI_FORMAT_R8G8B8A8_UNORM)
        {
            let mut file = format!("P6\n{WIDTH} {HEIGHT}\n255\n").into_bytes();
            self.pixels.chunks_exact(4).for_each(|p| file.extend_from_slice(&p[..3]));
            std::fs::write(std::path::Path::new(&folder).join(name).with_extension("ppm"), file).unwrap();
        }
    }
}

// ---- Direct3D 11 ----

struct Dx11 {
    device: ID3D11Device,
    context: ID3D11DeviceContext,
}

impl Dx11 {
    fn new() -> Self {
        let (mut device, mut context) = (None, None);
        // SAFETY: the calls fill in our variables.
        let made = unsafe {
            D3D11CreateDevice(
                None,
                D3D_DRIVER_TYPE_HARDWARE,
                HMODULE::default(),
                Default::default(),
                None,
                D3D11_SDK_VERSION,
                Some(&mut device),
                None,
                Some(&mut context),
            )
        };
        made.expect("a Direct3D 11 device");
        Self { device: device.unwrap(), context: context.unwrap() }
    }

    fn target(&self, format: DXGI_FORMAT) -> (ID3D11Texture2D, ID3D11RenderTargetView) {
        let description = D3D11_TEXTURE2D_DESC {
            Width: WIDTH,
            Height: HEIGHT,
            MipLevels: 1,
            ArraySize: 1,
            Format: format,
            SampleDesc: DXGI_SAMPLE_DESC { Count: 1, Quality: 0 },
            BindFlags: D3D11_BIND_RENDER_TARGET.0 as u32,
            ..Default::default()
        };
        let (mut texture, mut view) = (None, None);
        // SAFETY: the calls fill in our variables.
        unsafe {
            self.device.CreateTexture2D(&description, None, Some(&mut texture)).unwrap();
            self.device.CreateRenderTargetView(texture.as_ref().unwrap(), None, Some(&mut view)).unwrap();
            self.context.ClearRenderTargetView(view.as_ref().unwrap(), &[0.0, 0.0, 0.0, 1.0]);
        }
        (texture.unwrap(), view.unwrap())
    }

    fn read(&self, texture: &ID3D11Texture2D) -> Shot {
        let mut description = D3D11_TEXTURE2D_DESC::default();
        let mut copy = None;
        let mut mapped = D3D11_MAPPED_SUBRESOURCE::default();
        // SAFETY: a copy that the CPU can read, mapped while it is read.
        unsafe {
            texture.GetDesc(&mut description);
            description.Usage = D3D11_USAGE_STAGING;
            description.CPUAccessFlags = D3D11_CPU_ACCESS_READ.0 as u32;
            (description.BindFlags, description.MiscFlags) = (0, 0);
            self.device.CreateTexture2D(&description, None, Some(&mut copy)).unwrap();
            let copy = copy.unwrap();
            self.context.CopyResource(&copy, texture);
            self.context.Map(&copy, 0, D3D11_MAP_READ, 0, Some(&mut mapped)).unwrap();
            let shot = Shot::copy(description.Format, mapped.pData.cast(), mapped.RowPitch as usize);
            self.context.Unmap(&copy, 0);
            shot
        }
    }
}

/// A frame with all of the window, or some of its pages.
fn frame(gui: &mut Gui, pages: std::ops::Range<usize>) -> bool {
    window::show(&PAGES[pages], |view: &View, changes: &mut Changes| gui.frame(SIZE, SIZE, view, changes))
}

fn prepare() -> Config {
    write(game::INI_NAME, "[Configurator]\r\nStack=DX11\r\nUpscale=Custom (box below)\r\nRenderScale=50\r\n");
    let settings = Config { own_menu: true, stack: Stack::Dx11, ..Config::DEFAULT };
    set_config(settings.clone());
    fov::start(&settings.fov);
    crate::cvars::set_manager(None);
    assert!(window::start());
    settings
}

/// Waits for the thread that saves.
fn wait_for(what: &str, done: impl Fn() -> bool) {
    assert!((0..200).any(|_| done() || (sleep(10), false).1), "{what}");
}

#[test]
fn dx11_pictures_and_mouse() {
    let _alone = alone();
    prepare();
    let game = GameWindow::new();
    let dx11 = Dx11::new();
    let mut gui = Gui::on_dx11(game.0, &dx11.device, &dx11.context).expect("Dear ImGui starts");
    let draw = |gui: &mut Gui, pages: std::ops::Range<usize>, format| {
        let (texture, view) = dx11.target(format);
        (0..3).for_each(|_| assert!(frame(gui, pages.clone()))); // the tab bar lays out on the second frame
        gui.render11(&dx11.context, &view);
        dx11.read(&texture)
    };
    for (format, mode) in OUTPUTS {
        gui.configure(14.0, mode, WHITE);
        let shot = draw(&mut gui, 0..PAGES.len(), format);
        shot.check(mode, &format!("DX11, {mode:?}"));
        shot.save("menu");
    }
    gui.configure(14.0, ColorMode::Sdr, WHITE);
    for (page, (_, name)) in PAGES.iter().enumerate() {
        let name = name.to_str().unwrap();
        let shot = draw(&mut gui, page..page + 1, DXGI_FORMAT_R8G8B8A8_UNORM);
        shot.save(name);
        shot.check(ColorMode::Sdr, name);
    }
    draw(&mut gui, 0..PAGES.len(), DXGI_FORMAT_R8G8B8A8_UNORM);

    // The mouse, on the Display page.
    let mut mouse = |message, at: (i32, i32)| {
        let l = LPARAM((at.1 << 16 | at.0) as isize);
        gui.message(game.0, message, WPARAM(usize::from(message == WM_LBUTTONDOWN)), l);
        (0..2).for_each(|_| assert!(frame(&mut gui, 0..PAGES.len())));
    };
    let mut drag = |from: (i32, i32), to: (i32, i32)| {
        mouse(WM_MOUSEMOVE, from);
        mouse(WM_LBUTTONDOWN, from);
        mouse(WM_MOUSEMOVE, to);
        mouse(WM_LBUTTONUP, to);
    };
    let places = Places::find();
    drag(places.scale(0.0), places.scale(1.0));
    wait_for("the scale's last value is saved", || ini().int("Configurator", "RenderScale", 0) == 67);
    assert_eq!(ini().text("Configurator", "Upscale", ""), "Custom (box below)");
    wait_for("the window says what happened", || window::testing::note().starts_with("Game not ready: saved"));
    drag(places.fov_switch, places.fov_switch);
    assert!(fov::is_live());
    wait_for("the FOV is saved", || ini().int("FOV", "Enabled", 0) == 1);
    drag(places.fov(0.5), places.fov(1.0));
    assert_eq!(fov::value(), 130.0);
    wait_for("the FOV's last value is saved", || ini().int("FOV", "Value", 0) == 130);
    drag(places.cap, places.cap); // opens the list
    drag(places.cap_list_first, places.cap_list_first);
    wait_for("the choice is saved", || !ini().text("Configurator", "FrameCap", "").is_empty());
    assert_eq!(ini().text("Configurator", "FrameCap", ""), option("FrameCap").ch[0].label);
    let text = std::fs::read_to_string(file("ff7_cvars_dx11.txt")).unwrap();
    assert!(text.contains("r.DynamicRes.MinScreenPercentage 67\r\n"), "{text}");

    // Materia's window in ReShade's.
    let exe = this_program();
    // SAFETY: a name that is always loaded.
    let other = unsafe { GetModuleHandleW(w!("kernel32.dll")) }.unwrap();
    add_to_reshade(other, exe);
    let (texture, view) = dx11.target(DXGI_FORMAT_R8G8B8A8_UNORM);
    (0..3).for_each(|_| reshade::draw(SIZE.0, SIZE.1));
    gui.render11(&dx11.context, &view);
    let shot = dx11.read(&texture);
    shot.save("reshade");
    assert!(shot.lit(0..WIDTH as usize, 0..HEIGHT as usize, shot.at(5, 700)) > 300, "Materia's window in ReShade's");

    fov::start(&Config::DEFAULT.fov);
    delete(&["ff7_cvars_dx11.txt", game::INI_NAME]);
}

fn this_program() -> HMODULE {
    // SAFETY: no name: this program.
    unsafe { GetModuleHandleW(None) }.unwrap()
}

/// Where things are on the Display page at 14 px, from the order of its rows.
struct Places {
    scale_row: i32,
    fov_row: i32,
    fov_switch: (i32, i32),
    cap: (i32, i32),
    cap_list_first: (i32, i32),
}

impl Places {
    const ROW: i32 = 31; // 14 px text, 2 x 5 padding, 7 between rows
    fn find() -> Self {
        let live: Vec<&str> = OPTS
            .iter()
            .filter(|o| o.page == PAGES[0].0 && shows(o, M_DX11) && is_live(o, M_DX11))
            .map(|o| o.key)
            .collect();
        assert_eq!(&live[..2], ["Upscale", "FrameCap"], "the slider is the second row, the cap the third");
        assert!(!fov::is_hooked(), "without the game the FOV is one for the next start");
        todo!()
    }
    fn scale(&self, part: f32) -> (i32, i32) {
        (Self::on_slider(560.0, 930.0, part), self.scale_row)
    }
    fn fov(&self, part: f32) -> (i32, i32) {
        (Self::on_slider(590.0, 930.0, part), self.fov_row)
    }
    fn on_slider(left: f32, right: f32, part: f32) -> i32 {
        (left + (right - left) * part) as i32
    }
}

// ---- the way from the game's swap chain ----

fn script(input: Input) {
    lock(&MENU).script = Some(input);
}
fn is_open() -> bool {
    let open = lock(&MENU).open;
    assert_eq!(open, takes_input());
    open
}
fn frames() -> u32 {
    lock(&MENU).frames
}
fn is_loaded() -> bool {
    lock(&MENU).gui.is_some()
}
const NONE: Input = Input { key: false, insert: false, reshade_open: false, luma: false };
const KEY: Input = Input { key: true, ..NONE };

fn present(swap_chain: &IDXGISwapChain) {
    // SAFETY: a live swap chain.
    unsafe { swap_chain.Present(0, DXGI_PRESENT(0)) }.unwrap();
}

#[test]
fn on_the_games_swap_chain() {
    let _alone = alone();
    prepare();
    let game = GameWindow::new();
    // ReShade is there, and it answers with a DXGI factory of its own.
    // SAFETY: a name that is always loaded.
    let other = unsafe { GetModuleHandleW(w!("kernel32.dll")) }.unwrap();
    add_to_reshade(other, this_program());
    assert!(reshade::is_watched(), "told when ReShade's window opens and closes");
    // SAFETY: this program uses DXGI, so it is loaded.
    let system = unsafe { GetModuleHandleW(w!("dxgi.dll")) }.unwrap();
    let factory = dxgi::factory(system).unwrap();
    let theirs = StandIn::new(factory.cast().unwrap());
    // SAFETY: the stand-in answers like a factory, and its count of references is made up.
    let made = ManuallyDrop::new(unsafe { IDXGIFactory1::from_raw(theirs.object()) });
    dxgi::hook_creation(system, (*made).clone());
    // SAFETY: a stand-in is a COM object.
    let found = unsafe { dxgi::system_object::<IDXGIFactory1>(theirs.object()) };
    assert_eq!(found, Some(factory), "the system's one behind it");
    // SAFETY: as above.
    assert!(unsafe { dxgi::system_object::<IDXGISwapChain>(theirs.object()) }.is_none(), "not of another kind");

    dx11_swap_chain(&game);
    dx12_swap_chain(&game);
    let mut menu = lock(&MENU);
    (menu.script, menu.gui) = (None, None);
    drop(menu);
    delete(&[game::INI_NAME]);
}

fn dx11_swap_chain(game: &GameWindow) {
    let description = DXGI_SWAP_CHAIN_DESC {
        BufferDesc: DXGI_MODE_DESC {
            Width: WIDTH,
            Height: HEIGHT,
            Format: DXGI_FORMAT_R8G8B8A8_UNORM,
            ..Default::default()
        },
        SampleDesc: DXGI_SAMPLE_DESC { Count: 1, Quality: 0 },
        BufferUsage: DXGI_USAGE_RENDER_TARGET_OUTPUT,
        BufferCount: 2,
        OutputWindow: game.0,
        Windowed: true.into(),
        SwapEffect: DXGI_SWAP_EFFECT_DISCARD,
        Flags: 0,
    };
    let (mut swap_chain, mut device) = (None, None);
    // SAFETY: the call fills in our variables.
    unsafe {
        D3D11CreateDeviceAndSwapChain(
            None,
            D3D_DRIVER_TYPE_HARDWARE,
            HMODULE::default(),
            Default::default(),
            None,
            D3D11_SDK_VERSION,
            Some(&description),
            Some(&mut swap_chain),
            Some(&mut device),
            None,
            None,
        )
    }
    .unwrap();
    let (swap_chain, device) = (swap_chain.unwrap(), device.unwrap());
    assert!(dxgi::PRESENT.has(swap_chain.vtable().Present as *const () as usize), "its Present is hooked");

    script(NONE);
    reshade::frame();
    present(&swap_chain);
    assert!(!is_open() && frames() == 0 && !is_loaded(), "without the key nothing is drawn or loaded");
    script(KEY);
    present(&swap_chain);
    script(NONE);
    assert!(is_open() && frames() == 1 && is_loaded(), "the key opens the menu, and a frame is drawn");
    present(&swap_chain);
    assert_eq!(frames(), 2, "and again each Present while it is open");

    received();
    let input = || {
        game.send(WM_KEYDOWN, b'W'.into(), 0);
        game.mouse(WM_MOUSEMOVE, (10, 10));
        game.send(OTHER, 0, 0);
    };
    input();
    assert_eq!(received(), (0, 0, 1), "open: the game gets no keys or mouse, but its other messages");
    let before = set_cursor(100, 100);
    assert_eq!(set_cursor(300, 300), before, "the game can't move the cursor");

    reshade::open(true);
    present(&swap_chain);
    assert!(!is_open() && frames() == 2, "ReShade's overlay closes it");
    assert_eq!(set_cursor(300, 300), (300, 300), "closed: the cursor moves as the game asks");
    input();
    assert_eq!(received(), (1, 1, 1), "closed: keys and mouse reach the game again");
    script(KEY);
    present(&swap_chain);
    assert!(!is_open(), "the key does nothing while ReShade's window is open");
    reshade::starts_over();
    assert!(!reshade_is_open(), "ReShade starting over counts as its window closed");

    // The game got another mod's swap chain: each frame passes that one's Present and then the system's.
    let theirs = StandIn::new(swap_chain.cast().unwrap());
    // SAFETY: a stand-in that answers like a swap chain, and the device its real one was made with.
    unsafe { dxgi::swap_chain_made(device.as_raw(), theirs.object()) };
    let object = theirs.object();
    // SAFETY: as above.
    let stand_in = unsafe { IDXGISwapChain::from_raw_borrowed(&object) }.unwrap();
    let start = frames();
    present(stand_in);
    script(NONE);
    assert!(is_open() && frames() == start + 1, "the key opens it, drawn once per frame");
    present(stand_in);
    assert_eq!((frames(), theirs.presents.get()), (start + 2, 2));
    sleep(700);
    present(stand_in);
    assert_eq!((frames(), theirs.buffers.get()), (start + 3, 0), "after a hitch too, never on the other mod's buffer");

    // Its [x].
    let corner = close_button();
    for message in [WM_MOUSEMOVE, WM_LBUTTONDOWN, WM_LBUTTONUP] {
        game.mouse(message, corner);
        present(&swap_chain);
    }
    present(&swap_chain);
    assert!(!is_open(), "the [x] closes it");
    script(KEY);
    present(&swap_chain);
    assert!(is_open());
    present(&swap_chain);
    assert!(!is_open(), "and so does the key");
}

fn close_button() -> (i32, i32) {
    todo!()
}

// ---- Direct3D 12 ----

unsafe extern "C" {
    fn materia_gui_wait_fence(fence: *mut std::ffi::c_void, event: HANDLE, value: u64, ms: u32) -> i32;
}

struct Dx12 {
    device: ID3D12Device,
    queue: ID3D12CommandQueue,
    allocator: ID3D12CommandAllocator,
    list: ID3D12GraphicsCommandList,
    fence: ID3D12Fence,
    event: HANDLE,
}

impl Dx12 {
    fn new() -> Self {
        let mut device: Option<ID3D12Device> = None;
        // SAFETY: the calls fill in our variables.
        unsafe {
            D3D12CreateDevice(None, D3D_FEATURE_LEVEL_11_0, &mut device)
                .expect("a Direct3D 12 device (Wine needs a Vulkan driver)");
            let device = device.unwrap();
            let queue = D3D12_COMMAND_QUEUE_DESC { Type: D3D12_COMMAND_LIST_TYPE_DIRECT, ..Default::default() };
            let queue = device.CreateCommandQueue(&queue).unwrap();
            let allocator: ID3D12CommandAllocator =
                device.CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT).unwrap();
            let list: ID3D12GraphicsCommandList =
                device.CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, &allocator, None).unwrap();
            list.Close().unwrap();
            let fence = device.CreateFence(0, D3D12_FENCE_FLAG_NONE).unwrap();
            let event = CreateEventW(None, false, false, None).unwrap();
            Self { device, queue, allocator, list, fence, event }
        }
    }

    /// Runs what was recorded and waits for all of the queue's work.
    fn finish(&self, value: u64) {
        // SAFETY: live objects of one device.
        unsafe {
            self.queue.Signal(&self.fence, value).unwrap();
            assert!(self.reached(value, 10000));
            self.device.GetDeviceRemovedReason().expect("the device is fine");
        }
    }
    fn reached(&self, value: u64, ms: u32) -> bool {
        // SAFETY: a live fence and event.
        unsafe { materia_gui_wait_fence(self.fence.as_raw(), self.event, value, ms) != 0 }
    }

    fn resource(
        &self,
        heap: D3D12_HEAP_TYPE,
        description: &D3D12_RESOURCE_DESC,
        state: D3D12_RESOURCE_STATES,
    ) -> ID3D12Resource {
        let mut resource = None;
        let heap = D3D12_HEAP_PROPERTIES { Type: heap, ..Default::default() };
        // SAFETY: the call fills in our variable.
        unsafe {
            self.device
                .CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, description, state, None, &mut resource)
                .unwrap()
        };
        resource.unwrap()
    }

    fn target(&self, format: DXGI_FORMAT) -> ID3D12Resource {
        let description = D3D12_RESOURCE_DESC {
            Dimension: D3D12_RESOURCE_DIMENSION_TEXTURE2D,
            Width: WIDTH.into(),
            Height: HEIGHT,
            DepthOrArraySize: 1,
            MipLevels: 1,
            Format: format,
            SampleDesc: DXGI_SAMPLE_DESC { Count: 1, Quality: 0 },
            Flags: D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
            ..Default::default()
        };
        self.resource(D3D12_HEAP_TYPE_DEFAULT, &description, D3D12_RESOURCE_STATE_COMMON)
    }

    fn change_state(&self, texture: &ID3D12Resource, before: D3D12_RESOURCE_STATES, after: D3D12_RESOURCE_STATES) {
        let mut barrier = D3D12_RESOURCE_BARRIER { Type: D3D12_RESOURCE_BARRIER_TYPE_TRANSITION, ..Default::default() };
        barrier.Anonymous.Transition = ManuallyDrop::new(D3D12_RESOURCE_TRANSITION_BARRIER {
            pResource: ManuallyDrop::new(Some(texture.clone())),
            Subresource: 0,
            StateBefore: before,
            StateAfter: after,
        });
        // SAFETY: a list that is being recorded; the barrier's reference is given back after the call.
        unsafe {
            self.list.ResourceBarrier(std::slice::from_ref(&barrier));
            ManuallyDrop::drop(&mut (*barrier.Anonymous.Transition).pResource);
        }
    }

    /// Of a texture that is ready to be presented.
    fn read(&self, texture: &ID3D12Resource, value: u64) -> Shot {
        // SAFETY: live objects of one device; the copy is mapped once the GPU is done with it.
        unsafe {
            let description = texture.GetDesc();
            let mut place = D3D12_PLACED_SUBRESOURCE_FOOTPRINT::default();
            let mut size = 0;
            self.device.GetCopyableFootprints(&description, 0, 1, 0, Some(&mut place), None, None, Some(&mut size));
            let buffer = D3D12_RESOURCE_DESC {
                Dimension: D3D12_RESOURCE_DIMENSION_BUFFER,
                Width: size,
                Height: 1,
                DepthOrArraySize: 1,
                MipLevels: 1,
                SampleDesc: DXGI_SAMPLE_DESC { Count: 1, Quality: 0 },
                Layout: D3D12_TEXTURE_LAYOUT_ROW_MAJOR,
                ..Default::default()
            };
            let copy = self.resource(D3D12_HEAP_TYPE_READBACK, &buffer, D3D12_RESOURCE_STATE_COPY_DEST);
            self.allocator.Reset().unwrap();
            self.list.Reset(&self.allocator, None).unwrap();
            self.change_state(texture, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_SOURCE);
            let to = D3D12_TEXTURE_COPY_LOCATION {
                pResource: ManuallyDrop::new(Some(copy.clone())),
                Type: D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT,
                Anonymous: D3D12_TEXTURE_COPY_LOCATION_0 { PlacedFootprint: place },
            };
            let from = D3D12_TEXTURE_COPY_LOCATION {
                pResource: ManuallyDrop::new(Some(texture.clone())),
                Type: D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX,
                Anonymous: D3D12_TEXTURE_COPY_LOCATION_0 { SubresourceIndex: 0 },
            };
            self.list.CopyTextureRegion(&to, 0, 0, 0, &from, None);
            (ManuallyDrop::into_inner(to.pResource), ManuallyDrop::into_inner(from.pResource));
            self.change_state(texture, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COMMON);
            self.list.Close().unwrap();
            self.queue.ExecuteCommandLists(&[Some(self.list.cast().unwrap())]);
            self.finish(value);
            let mut data = std::ptr::null_mut();
            copy.Map(0, None, Some(&mut data)).unwrap();
            let start = data.cast::<u8>().add(place.Offset as usize);
            let shot = Shot::copy(description.Format, start, place.Footprint.RowPitch as usize);
            copy.Unmap(0, None);
            shot
        }
    }
}

impl Drop for Dx12 {
    fn drop(&mut self) {
        // SAFETY: our own event.
        unsafe { CloseHandle(self.event) }.unwrap();
    }
}

#[test]
fn dx12_pictures() {
    let _alone = alone();
    prepare();
    let game = GameWindow::new();
    let dx12 = Dx12::new();
    // SAFETY: our own event and fence.
    unsafe {
        SetEvent(dx12.event).unwrap(); // left over from a wait that ran out
        assert!(!dx12.reached(1, 100), "a late signal of an earlier wait isn't taken for this one");
        dx12.fence.Signal(1).unwrap();
        assert!(dx12.reached(1, 1000));
        let _ = ResetEvent(dx12.event);
        let _ = WaitForSingleObject(dx12.event, 0);
    }
    for (i, (format, mode)) in OUTPUTS.into_iter().enumerate() {
        let texture = dx12.target(format);
        let mut gui = Gui::on_dx12(game.0, &dx12.queue, format).expect("Dear ImGui starts on the game's queue");
        gui.configure(14.0, mode, WHITE);
        for _ in 0..4 {
            assert!(frame(&mut gui, 0..PAGES.len()) && gui.render12(&texture)); // one more than there are contexts
        }
        dx12.read(&texture, 2 + 2 * i as u64).check(mode, &format!("DX12, {mode:?}"));
        drop(gui);
        dx12.finish(3 + 2 * i as u64);
    }
    delete(&[game::INI_NAME]);
}

fn dx12_swap_chain(game: &GameWindow) {
    let dx12 = Dx12::new();
    let description = DXGI_SWAP_CHAIN_DESC1 {
        Width: WIDTH,
        Height: HEIGHT,
        Format: DXGI_FORMAT_R16G16B16A16_FLOAT,
        SampleDesc: DXGI_SAMPLE_DESC { Count: 1, Quality: 0 },
        BufferUsage: DXGI_USAGE_RENDER_TARGET_OUTPUT,
        BufferCount: 2,
        SwapEffect: DXGI_SWAP_EFFECT_FLIP_DISCARD,
        ..Default::default()
    };
    // SAFETY: a queue and a window of ours.
    let swap_chain: IDXGISwapChain1 = unsafe {
        let factory: IDXGIFactory2 = CreateDXGIFactory1().unwrap();
        factory.CreateSwapChainForHwnd(&dx12.queue, game.0, &description, None, None).unwrap()
    };
    let as_first: IDXGISwapChain = swap_chain.cast().unwrap();
    assert_eq!(dxgi::kept_queue(&as_first).as_ref(), Some(&dx12.queue), "the queue is kept on the swap chain");
    assert!(dxgi::PRESENT.has(as_first.vtable().Present as *const () as usize));
    assert!(dxgi::PRESENT1.has(swap_chain.vtable().Present1 as *const () as usize));

    lock(&MENU).gui = None;
    let start = frames();
    script(NONE);
    present(&as_first);
    assert!(!is_open() && frames() == start && !is_loaded(), "without the key nothing is drawn or loaded");
    script(KEY);
    present(&as_first);
    script(NONE);
    present(&as_first);
    // SAFETY: a live swap chain, and parameters without lists.
    unsafe { swap_chain.Present1(0, DXGI_PRESENT(0), &DXGI_PRESENT_PARAMETERS::default()) }.unwrap();
    assert!(is_open() && frames() == start + 3, "the key opens it, Present and Present1 draw it: {}", frames() - start);
    let format = || match lock(&MENU).gui {
        Some((Target::Dx12 { format, .. }, _)) => format,
        _ => DXGI_FORMAT_UNKNOWN,
    };
    assert_eq!(format(), DXGI_FORMAT_R16G16B16A16_FLOAT);
    // The game resizes or switches HDR: the menu may hold no back buffer, and its pipeline follows the new format.
    dx12.finish(1);
    // SAFETY: the GPU is done with the buffers.
    unsafe { swap_chain.ResizeBuffers(0, 1920, 1080, DXGI_FORMAT_R10G10B10A2_UNORM, DXGI_SWAP_CHAIN_FLAG(0)) }
        .expect("the game can resize while the menu is open");
    present(&as_first);
    assert!(format() == DXGI_FORMAT_R10G10B10A2_UNORM && frames() == start + 4, "built again for the new format");
    script(KEY);
    present(&as_first);
    assert!(!is_open() && frames() == start + 4, "the key closes it");
    dx12.finish(2);
}
