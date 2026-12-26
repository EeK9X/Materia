//! The C++ side of the menu: gui.cpp (Materia's own Dear ImGui) and reshade.cpp (ReShade's add-on API and its Dear
//! ImGui). None of it calls back into Rust while a frame is drawn. The structs are those of rows.h.

use crate::win::Ptr;
use std::ffi::{c_char, c_int};
use windows::Win32::Foundation::{HMODULE, HWND, LPARAM, WPARAM};
use windows::Win32::Graphics::Direct3D11::{ID3D11Device, ID3D11DeviceContext, ID3D11RenderTargetView};
use windows::Win32::Graphics::Direct3D12::{ID3D12CommandQueue, ID3D12Resource};
use windows::Win32::Graphics::Dxgi::Common::DXGI_FORMAT;
use windows::core::Interface;

#[repr(C)]
pub struct Row {
    pub id: c_int,
    pub label: *const c_char,
    pub help: *const c_char,
    /// Null: a switch (on: `chosen` = 1) with the slider beside it.
    pub choices: *const *const c_char,
    pub choice_count: c_int,
    pub chosen: c_int,
    pub has_slider: c_int,
    pub value: c_int,
    pub min: c_int,
    pub max: c_int,
}

#[repr(C)]
pub struct Page {
    pub name: *const c_char,
    /// The ones that work at once, then the ones for the next start.
    pub rows: *const Row,
    pub live_count: c_int,
    pub count: c_int,
}

#[repr(C)]
pub struct View {
    /// Or null, like `note`.
    pub status: *const c_char,
    pub note: *const c_char,
    pub pages: *const Page,
    pub page_count: c_int,
}

pub const PICKED: c_int = 0;
pub const SWITCHED: c_int = 1;
/// The slider while it is dragged.
pub const MOVED: c_int = 2;
/// The slider's last value.
pub const RELEASED: c_int = 3;

#[repr(C)]
#[derive(Clone, Copy, Default, Debug, PartialEq)]
pub struct Change {
    pub row: c_int,
    pub kind: c_int,
    pub value: c_int,
}

#[repr(C)]
#[derive(Default)]
pub struct Changes {
    pub count: c_int,
    pub list: [Change; 8],
}

/// How the swap chain wants its colors.
#[repr(i32)]
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum ColorMode {
    Sdr,
    /// FP16, linear.
    ScRgb,
    /// 10 bit, PQ.
    Hdr10,
}

unsafe extern "C" {
    fn materia_gui_start11(window: HWND, device: Ptr, context: Ptr) -> c_int;
    fn materia_gui_start12(window: HWND, queue: Ptr, format: DXGI_FORMAT) -> c_int;
    fn materia_gui_stop();
    fn materia_gui_configure(text: f32, mode: ColorMode, white: f32);
    fn materia_gui_message(window: HWND, message: u32, w: WPARAM, l: LPARAM);
    fn materia_gui_frame(cw: c_int, ch: c_int, bw: c_int, bh: c_int, view: *const View, out: *mut Changes) -> c_int;
    fn materia_gui_render11(context: Ptr, target: Ptr);
    fn materia_gui_render12(back_buffer: Ptr) -> c_int;

    fn materia_reshade_join(this: HMODULE, reshade: HMODULE) -> c_int;
    fn materia_reshade_leave(this: HMODULE, reshade: HMODULE);
    fn materia_reshade_watch(open: extern "C" fn(c_int));
    fn materia_reshade_add_window(draw: extern "C" fn());
    fn materia_reshade_draw(view: *const View, out: *mut Changes);
}

/// Materia's own Dear ImGui on the game's device. Only the render thread has it; C++ holds its state, so there is one.
/// Dropping it ends it.
pub struct Gui(());

impl Gui {
    pub fn on_dx11(window: HWND, device: &ID3D11Device, context: &ID3D11DeviceContext) -> Option<Self> {
        // SAFETY: a live device and its context; Dear ImGui keeps references of its own.
        (unsafe { materia_gui_start11(window, device.as_raw(), context.as_raw()) } != 0).then_some(Self(()))
    }

    /// On the queue the swap chain presents from. `format`: of the view the menu is drawn through.
    pub fn on_dx12(window: HWND, queue: &ID3D12CommandQueue, format: DXGI_FORMAT) -> Option<Self> {
        // SAFETY: a live queue; the C++ side keeps a reference of its own.
        (unsafe { materia_gui_start12(window, queue.as_raw(), format) } != 0).then_some(Self(()))
    }

    /// Text height in pixels, the output's colors and how bright white is (nits).
    pub fn configure(&mut self, text: f32, mode: ColorMode, white: f32) {
        // SAFETY: plain values.
        unsafe { materia_gui_configure(text, mode, white) };
    }

    pub fn message(&mut self, window: HWND, message: u32, w: WPARAM, l: LPARAM) {
        // SAFETY: only mouse, key and focus messages come here, and their parameters hold no pointers.
        unsafe { materia_gui_message(window, message, w, l) };
    }

    /// One frame up to the draw lists, for a window and a swap chain of these sizes. False: closed with its [x].
    pub fn frame(&mut self, window: (i32, i32), back: (i32, i32), view: &View, out: &mut Changes) -> bool {
        // SAFETY: `view` holds valid pointers (`window::Drawn` makes it) and is only read during the call.
        unsafe { materia_gui_frame(window.0, window.1, back.0, back.1, view, out) != 0 }
    }

    pub fn render11(&mut self, context: &ID3D11DeviceContext, target: &ID3D11RenderTargetView) {
        // SAFETY: live objects of the device the menu was started on.
        unsafe { materia_gui_render11(context.as_raw(), target.as_raw()) };
    }

    /// Into a back buffer that is ready to be presented. False: not drawn.
    pub fn render12(&mut self, back_buffer: &ID3D12Resource) -> bool {
        // SAFETY: a live back buffer of the swap chain that presents from the menu's queue.
        unsafe { materia_gui_render12(back_buffer.as_raw()) != 0 }
    }
}

impl Drop for Gui {
    fn drop(&mut self) {
        // SAFETY: no arguments.
        unsafe { materia_gui_stop() };
    }
}

/// ReShade, with this DLL registered as an add-on.
#[derive(Clone, Copy)]
pub struct ReShade {
    this: HMODULE,
    reshade: HMODULE,
}

impl ReShade {
    /// `None`: ReShade refused.
    ///
    /// # Safety
    /// `reshade` must be ReShade's DLL, and both modules must stay loaded.
    pub unsafe fn join(this: HMODULE, reshade: HMODULE) -> Option<Self> {
        // SAFETY: as promised by the caller.
        (unsafe { materia_reshade_join(this, reshade) } != 0).then_some(Self { this, reshade })
    }
    /// `open` hears 1 when ReShade's own window opens and 0 when it closes.
    pub fn watch(self, open: extern "C" fn(c_int)) {
        // SAFETY: this DLL is registered (`join`).
        unsafe { materia_reshade_watch(open) };
    }
    /// `draw` runs on the render thread while ReShade shows Materia's window.
    pub fn add_window(self, draw: extern "C" fn()) {
        // SAFETY: this DLL is registered (`join`).
        unsafe { materia_reshade_add_window(draw) };
    }
    pub fn leave(self) {
        // SAFETY: the two modules of `join`.
        unsafe { materia_reshade_leave(self.this, self.reshade) };
    }
}

/// Draws the window into ReShade's.
///
/// # Safety
/// Only from the function given to `ReShade::add_window`, while ReShade calls it.
pub unsafe fn draw_in_reshade(view: &View, out: &mut Changes) {
    // SAFETY: `view` holds valid pointers, and ReShade's Dear ImGui has a frame open.
    unsafe { materia_reshade_draw(view, out) };
}
