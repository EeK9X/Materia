//! Materia's own in-game menu (experimental, off by default, DX11 and DX12). The ReShade window only exists when
//! ReShade's overlay does; this one needs neither ReShade nor Luma. It opens with a key (End by default, [Features]
//! OwnMenuKey), and while it is open, mouse and keyboard go to it instead of the game.
//!
//! It steps aside for ReShade's overlay (it closes, and the key does nothing while that is open) and closes when Luma's
//! own is opened (Insert).

use super::gui::{ColorMode, Gui};
use super::{dxgi, reshade_is_open, window};
use crate::config::{config, ini};
use crate::hooks::{self, Original, original};
use crate::logln;
use crate::safety::{Part, is_off, shielded, switch_off};
use crate::stack::mods;
use crate::win::lock;
use std::sync::Mutex;
use std::sync::atomic::{AtomicBool, AtomicIsize, Ordering::Relaxed};
use windows::Win32::Foundation::{HWND, LPARAM, LRESULT, RECT, WPARAM};
use windows::Win32::Graphics::Direct3D11::{
    D3D11_RENDER_TARGET_VIEW_DESC, D3D11_RTV_DIMENSION_TEXTURE2D, D3D11_TEXTURE2D_DESC, ID3D11Device, ID3D11Texture2D,
};
use windows::Win32::Graphics::Direct3D12::{ID3D12CommandQueue, ID3D12Resource};
use windows::Win32::Graphics::Dxgi::Common::*;
use windows::Win32::Graphics::Dxgi::{IDXGIOutput6, IDXGISwapChain, IDXGISwapChain3};
use windows::Win32::System::LibraryLoader::{GetModuleHandleW, GetProcAddress};
use windows::Win32::System::SystemInformation::GetTickCount64;
use windows::Win32::UI::Input::KeyboardAndMouse::{GetAsyncKeyState, VK_INSERT};
use windows::Win32::UI::WindowsAndMessaging::*;
use windows::core::{BOOL, Interface, PCSTR, s, w};

// ---- decisions ----

/// What happened since the last frame.
#[derive(Clone, Copy, Default, Debug)]
pub struct Input {
    pub key: bool,
    pub insert: bool,
    pub reshade_open: bool,
    pub luma: bool,
}

/// True: the menu is open after this frame.
pub fn stays_open(open: bool, input: Input) -> bool {
    let another = input.reshade_open || input.insert && input.luma; // another overlay takes the screen
    !another && open != input.key
}

fn is_mouse(message: u32) -> bool {
    (WM_MOUSEFIRST..=WM_MOUSELAST).contains(&message) // with the wheels and the X buttons
}

/// Messages the game does not get while the menu is open: mouse, key presses (not releases: a key or button held when
/// the menu opened must still end for the game; not Alt combinations: Alt+F4 works), characters and raw input.
pub fn is_kept_from_game(message: u32) -> bool {
    let release = matches!(message, WM_LBUTTONUP | WM_RBUTTONUP | WM_MBUTTONUP | WM_XBUTTONUP);
    is_mouse(message) && !release
        || matches!(message, WM_KEYDOWN | WM_CHAR | WM_UNICHAR | WM_DEADCHAR | WM_INPUT | WM_SETCURSOR)
}

pub fn is_for_menu(message: u32) -> bool {
    is_mouse(message) || (WM_KEYFIRST..=WM_KEYLAST).contains(&message) || matches!(message, WM_KILLFOCUS | WM_SETFOCUS)
}

/// scRGB and HDR10 get converted, everything else is drawn as it is.
pub fn color_mode(format: DXGI_FORMAT, output_is_hdr: bool) -> ColorMode {
    match format {
        DXGI_FORMAT_R16G16B16A16_FLOAT | DXGI_FORMAT_R16G16B16A16_TYPELESS => ColorMode::ScRgb,
        DXGI_FORMAT_R10G10B10A2_UNORM | DXGI_FORMAT_R10G10B10A2_TYPELESS if output_is_hdr => ColorMode::Hdr10,
        _ => ColorMode::Sdr,
    }
}

/// The view format for a back buffer: no sRGB conversion on top of the palette; typeless formats get their usual one.
pub fn view_format(format: DXGI_FORMAT) -> DXGI_FORMAT {
    match format {
        DXGI_FORMAT_R8G8B8A8_TYPELESS | DXGI_FORMAT_R8G8B8A8_UNORM_SRGB => DXGI_FORMAT_R8G8B8A8_UNORM,
        DXGI_FORMAT_B8G8R8A8_TYPELESS | DXGI_FORMAT_B8G8R8A8_UNORM_SRGB => DXGI_FORMAT_B8G8R8A8_UNORM,
        DXGI_FORMAT_B8G8R8X8_TYPELESS | DXGI_FORMAT_B8G8R8X8_UNORM_SRGB => DXGI_FORMAT_B8G8R8X8_UNORM,
        DXGI_FORMAT_R10G10B10A2_TYPELESS => DXGI_FORMAT_R10G10B10A2_UNORM,
        DXGI_FORMAT_R16G16B16A16_TYPELESS => DXGI_FORMAT_R16G16B16A16_FLOAT,
        other => other,
    }
}

/// Text height in pixels: 14 at 100% of the text size slider (70 to 150), larger with the window (1080 lines = 1x,
/// never below).
pub fn text_height(percent: i32, window_height: i32) -> f32 {
    let scale = (window_height as f32 / 1080.0).max(1.0);
    (14.0 * scale * percent.clamp(70, 150) as f32 / 100.0).clamp(10.0, 64.0)
}

/// Nits for white UI in HDR (BT.2408).
pub const WHITE: f32 = 203.0;

// ---- input ----

/// Read by the input hooks on the game's threads.
static OPEN: AtomicBool = AtomicBool::new(false);

pub fn takes_input() -> bool {
    OPEN.load(Relaxed) && !is_off(Part::Menu)
}

/// The window procedure runs on the game's thread, and Dear ImGui is only touched on the render thread: messages wait
/// here for the next frame.
struct Message(HWND, u32, WPARAM, LPARAM);
// SAFETY: plain values; the messages the menu takes hold no pointers.
unsafe impl Send for Message {}
static MESSAGES: Mutex<Vec<Message>> = Mutex::new(Vec::new());

/// The game's window with the menu's window procedure, and the game's own one.
static WINDOW: AtomicIsize = AtomicIsize::new(0);
static GAME_PROC: AtomicIsize = AtomicIsize::new(0);

unsafe extern "system" fn window_proc(window: HWND, message: u32, w: WPARAM, l: LPARAM) -> LRESULT {
    if takes_input() {
        if is_for_menu(message) {
            shielded(Part::Menu, || {
                let mut messages = lock(&MESSAGES);
                if messages.len() < 256 {
                    messages.push(Message(window, message, w, l));
                }
            });
        }
        if is_kept_from_game(message) {
            return match message {
                // SAFETY: the caller's own arguments. Windows frees the raw input there.
                WM_INPUT => unsafe { DefWindowProcW(window, message, w, l) },
                WM_SETCURSOR => LRESULT(1),
                _ => LRESULT(0),
            };
        }
    }
    // SAFETY: set before this procedure was put on the window.
    unsafe {
        let game = std::mem::transmute::<isize, WNDPROC>(GAME_PROC.load(Relaxed));
        CallWindowProcW(game, window, message, w, l)
    }
}

/// Puts the menu's window procedure on the game's window, once.
fn hook_window(window: HWND) {
    let before = WINDOW.swap(window.0 as isize, Relaxed);
    if before == window.0 as isize {
        return;
    }
    let ours = window_proc as *const () as isize;
    // SAFETY: windows of this process; each gets a valid window procedure. The game made a new window: the old one, if
    // it is still there, gets its own back.
    unsafe {
        let old = HWND(before as _);
        if before != 0 && GetWindowLongPtrW(old, GWLP_WNDPROC) == ours {
            SetWindowLongPtrW(old, GWLP_WNDPROC, GAME_PROC.load(Relaxed));
        }
        let game = GetWindowLongPtrW(window, GWLP_WNDPROC);
        if game != 0 && game != ours {
            GAME_PROC.store(game, Relaxed);
            SetWindowLongPtrW(window, GWLP_WNDPROC, ours);
        }
    }
}

type SetCursorPosFn = unsafe extern "system" fn(i32, i32) -> BOOL;
type ClipCursorFn = unsafe extern "system" fn(*const RECT) -> BOOL;
static SET_CURSOR_POS: Original = Original::new();
static CLIP_CURSOR: Original = Original::new();

/// The game keeps the mouse still.
unsafe extern "system" fn set_cursor_pos(x: i32, y: i32) -> BOOL {
    if takes_input() {
        return true.into();
    }
    // SAFETY: the original has this type.
    unsafe { original::<SetCursorPosFn>(&SET_CURSOR_POS)(x, y) }
}

/// And traps it in its window.
unsafe extern "system" fn clip_cursor(area: *const RECT) -> BOOL {
    let area = if takes_input() { std::ptr::null() } else { area };
    // SAFETY: the original has this type and gets the caller's own argument, or null: no trap.
    unsafe { original::<ClipCursorFn>(&CLIP_CURSOR)(area) }
}

pub fn hook_cursor() {
    let hook = |name: PCSTR, detour: usize, slot| {
        // SAFETY: a function of a DLL that stays loaded, and a detour of its type.
        let hooked = unsafe {
            let function = GetModuleHandleW(w!("user32.dll")).ok().and_then(|user32| GetProcAddress(user32, name));
            function.map(|function| hooks::hook_now(function as usize, detour, slot))
        };
        if !matches!(hooked, Some(Ok(_))) {
            logln!("menu: hook on the cursor failed ({hooked:?})");
        }
    };
    hook(s!("SetCursorPos"), set_cursor_pos as *const () as usize, &SET_CURSOR_POS);
    hook(s!("ClipCursor"), clip_cursor as *const () as usize, &CLIP_CURSOR);
}

// ---- frames ----

/// What the menu was built on. Compared only: Dear ImGui holds the references.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Target {
    Dx11 {
        device: usize,
    },
    /// The pipeline is built for one target format.
    Dx12 {
        queue: usize,
        format: DXGI_FORMAT,
    },
}

/// The game's back buffer.
#[derive(Clone, Copy)]
struct Back {
    width: u32,
    height: u32,
    format: DXGI_FORMAT,
}

pub struct Menu {
    pub open: bool,
    key_down: bool,
    insert_down: bool,
    pub gui: Option<(Target, Gui)>,
    /// Text size (%) and the output's HDR state are read again a second after this.
    checked: Option<u64>,
    /// Frames in a row that could not be drawn.
    failed: u32,
    text_percent: i32,
    output_is_hdr: bool,
    /// The keys and overlays of the next frames, and the frames that were drawn.
    #[cfg(test)]
    pub script: Option<Input>,
    #[cfg(test)]
    pub frames: u32,
}

pub static MENU: Mutex<Menu> = Mutex::new(Menu::new());

/// The game presents a frame. Present and Present1 can nest: the inner one finds the menu busy.
pub fn on_present(swap_chain: &IDXGISwapChain) {
    if let Ok(mut menu) = MENU.try_lock() {
        menu.frame(swap_chain);
    }
}

impl Menu {
    const fn new() -> Self {
        Self {
            open: false,
            key_down: false,
            insert_down: false,
            gui: None,
            checked: None,
            failed: 0,
            text_percent: 100,
            output_is_hdr: false,
            #[cfg(test)]
            script: None,
            #[cfg(test)]
            frames: 0,
        }
    }

    fn input(&mut self, window: HWND) -> Input {
        // SAFETY: plain queries.
        let (key, insert) = unsafe {
            let focused = GetForegroundWindow() == window;
            let down = |key: u16| focused && key != 0 && GetAsyncKeyState(key.into()) < 0;
            (down(config().own_menu_key), down(VK_INSERT.0))
        };
        let input = Input {
            key: key && !self.key_down,
            insert: insert && !self.insert_down,
            reshade_open: reshade_is_open(),
            luma: mods().luma || mods().luma3,
        };
        (self.key_down, self.insert_down) = (key, insert);
        if input.key && input.reshade_open {
            logln!("menu: the key was pressed, but ReShade's window is open");
        }
        #[cfg(test)]
        if let Some(script) = self.script {
            return Input { reshade_open: input.reshade_open || script.reshade_open, ..script };
        }
        input
    }

    fn frame(&mut self, swap_chain: &IDXGISwapChain) {
        // SAFETY: a live swap chain.
        let Ok(description) = (unsafe { swap_chain.GetDesc() }) else { return };
        let window = description.OutputWindow;
        if window.is_invalid() {
            return;
        }
        let input = self.input(window);
        match (self.open, stays_open(self.open, input)) {
            (false, true) => {
                if !window::start() {
                    return self.turn_off("no thread to save changes");
                }
                hook_window(window);
                self.checked = None;
                self.open = true;
                OPEN.store(true, Relaxed);
                // SAFETY: no pointers. The mouse is free while the menu is open.
                let _ = unsafe { ClipCursor(None) };
                logln!("menu: opened");
            }
            (true, false) => self.close(),
            _ => {}
        }
        if self.open {
            self.draw(swap_chain, window);
        }
    }

    fn close(&mut self) {
        OPEN.store(false, Relaxed);
        lock(&MESSAGES).clear();
        self.open = false;
        logln!("menu: closed");
    }

    /// For the rest of the session.
    fn turn_off(&mut self, why: &str) {
        logln!("menu: {why}; menu off");
        self.close();
        self.gui = None;
        switch_off(Part::Menu);
    }

    fn draw(&mut self, swap_chain: &IDXGISwapChain, window: HWND) {
        // SAFETY: a live swap chain.
        let drawn = if let Ok(device) = unsafe { swap_chain.GetDevice::<ID3D11Device>() } {
            self.draw11(swap_chain, window, &device)
        } else if let Some(queue) = dxgi::kept_queue(swap_chain) {
            self.draw12(swap_chain, window, &queue)
        } else {
            logln!("menu: a swap chain the menu cannot draw on (no DX11 device, no DX12 queue known)");
            return self.close();
        };
        match drawn {
            Ok(()) => self.failed = 0,
            // A resize or a mode switch can cost a frame. An open menu that never shows would only keep the keys and
            // the mouse from the game.
            Err(e) => {
                self.failed += 1;
                if self.failed == 60 {
                    self.turn_off(&format!("could not draw ({e})"));
                }
            }
        }
    }

    /// Dear ImGui on this device or queue: built again when the game has another one, or another format (HDR switched).
    fn gui_on(&mut self, target: Target, back: Back, start: impl FnOnce() -> Option<Gui>) -> bool {
        if self.gui.as_ref().is_none_or(|(on, _)| *on != target) {
            self.gui = None; // ends the old one first: there can only be one
            let Some(gui) = start() else {
                self.turn_off("could not start Dear ImGui");
                return false;
            };
            self.gui = Some((target, gui));
            let api = if matches!(target, Target::Dx11 { .. }) { "DX11" } else { "DX12" };
            logln!("menu: ready on {api} ({}x{}, back buffer format {})", back.width, back.height, back.format.0);
        }
        true
    }

    /// One Dear ImGui frame. False: nothing to draw (the window is too small, or the menu was closed with its [x]).
    fn build(&mut self, swap_chain: &IDXGISwapChain, window: HWND, back: Back) -> bool {
        let mut area = RECT::default();
        // SAFETY: the call only fills in the rectangle.
        let known = unsafe { GetClientRect(window, &mut area) }.is_ok();
        if !known || area.right < 64 || area.bottom < 64 {
            return false;
        }
        // SAFETY: no arguments.
        let now = unsafe { GetTickCount64() };
        if self.checked.is_none_or(|then| now - then > 1000) {
            self.checked = Some(now);
            self.text_percent = ini().int("Configurator", "TextSize", 100);
            self.output_is_hdr = output_is_hdr(swap_chain);
        }
        let Some((_, gui)) = &mut self.gui else { return false };
        gui.configure(text_height(self.text_percent, area.bottom), color_mode(back.format, self.output_is_hdr), WHITE);
        // On its own line: the game's thread doesn't wait for the lock while they are handled.
        let messages = std::mem::take(&mut *lock(&MESSAGES));
        for Message(window, message, w, l) in messages {
            gui.message(window, message, w, l);
        }
        let size = (back.width as i32, back.height as i32);
        let open =
            window::show(&window::PAGES, |view, changes| gui.frame((area.right, area.bottom), size, view, changes));
        if !open {
            self.close();
        }
        open
    }

    fn draw11(
        &mut self,
        swap_chain: &IDXGISwapChain,
        window: HWND,
        device: &ID3D11Device,
    ) -> windows::core::Result<()> {
        let mut size = D3D11_TEXTURE2D_DESC::default();
        let mut view = None;
        // SAFETY: live objects of the game's device; the calls fill in our variables.
        let context = unsafe {
            let buffer: ID3D11Texture2D = swap_chain.GetBuffer(0)?;
            buffer.GetDesc(&mut size);
            let description = D3D11_RENDER_TARGET_VIEW_DESC {
                Format: view_format(size.Format),
                ViewDimension: D3D11_RTV_DIMENSION_TEXTURE2D,
                ..Default::default()
            };
            device.CreateRenderTargetView(&buffer, Some(&description), Some(&mut view))?;
            device.GetImmediateContext()?
        };
        let back = Back { width: size.Width, height: size.Height, format: size.Format };
        let target = Target::Dx11 { device: device.as_raw() as usize };
        if self.gui_on(target, back, || Gui::on_dx11(window, device, &context))
            && self.build(swap_chain, window, back)
            && let (Some((_, gui)), Some(view)) = (&mut self.gui, &view)
        {
            gui.render11(&context, view);
            self.drawn();
        }
        Ok(())
    }

    fn draw12(
        &mut self,
        swap_chain: &IDXGISwapChain,
        window: HWND,
        queue: &ID3D12CommandQueue,
    ) -> windows::core::Result<()> {
        // SAFETY: a live swap chain and its back buffer.
        let (buffer, size) = unsafe {
            let swap_chain: IDXGISwapChain3 = swap_chain.cast()?;
            let buffer: ID3D12Resource = swap_chain.GetBuffer(swap_chain.GetCurrentBackBufferIndex())?;
            let size = buffer.GetDesc();
            (buffer, size)
        };
        let format = view_format(size.Format);
        let back = Back { width: size.Width as u32, height: size.Height, format: size.Format };
        let target = Target::Dx12 { queue: queue.as_raw() as usize, format };
        if self.gui_on(target, back, || Gui::on_dx12(window, queue, format))
            && self.build(swap_chain, window, back)
            && let Some((_, gui)) = &mut self.gui
            && gui.render12(&buffer)
        {
            self.drawn();
        }
        Ok(())
    }

    fn drawn(&mut self) {
        #[cfg(test)]
        {
            self.frames += 1;
        }
    }
}

fn output_is_hdr(swap_chain: &IDXGISwapChain) -> bool {
    // SAFETY: a live swap chain and its output.
    unsafe {
        let output = swap_chain.GetContainingOutput().and_then(|output| output.cast::<IDXGIOutput6>());
        output.and_then(|o| o.GetDesc1()).is_ok_and(|d| d.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020)
    }
}
