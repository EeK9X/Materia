// materia_gui.h -- Materia's own in-game menu: a Dear ImGui overlay on the game's DX11 swap chain (experimental).
//
// materia_gui.cpp is built together with Dear ImGui (third_party/imgui) under the namespace MGui (-DImGui=MGui), so it
// never meets ReShade's ImGui wrappers in the loader. The loader hands in the contents of the window (the same draw
// code the ReShade window uses, called through function_table()) and the game's device; nothing here hooks anything.
#pragma once
#include <windows.h>
#include <d3d11.h>

namespace mgui {

enum ColorMode { CM_SDR, CM_SCRGB, CM_HDR10 };   // swap chain: 8 bit, FP16 linear (scRGB), 10 bit PQ (HDR10)

// What the window shows. Pages are tabs; the callbacks draw through the function table (see function_table()).
struct Content {
    int         pages;
    const char* (*page_name)(int page);
    void        (*header)();
    void        (*page)(int page);
    void        (*footer)();
};

// ReShade's ImGui function table, filled from this ImGui: the shared draw code (materia_window.inc) calls ImGui through
// it. Only the functions that code uses are set; the rest stay null. Valid for the process lifetime.
const void* function_table();

bool init(HWND window, ID3D11Device* dev, ID3D11DeviceContext* ctx);   // false: nothing is left behind
void shutdown();
bool ready();
// Text height in pixels, the output's color mode and the white level for it (nits). Cheap when nothing changed.
void configure(float text_px, ColorMode mode, float paper_white_nits);
// One frame up to the draw lists. back_* is the swap chain size, client_* the window's. False: closed by its [x].
bool frame(int client_w, int client_h, int back_w, int back_h, const Content& c);
void render(ID3D11RenderTargetView* rtv);         // draws the last frame()
LRESULT wndproc(HWND h, UINT m, WPARAM w, LPARAM l);   // feed the mouse and keyboard; 0 = not ours

// Headless (tests): a context without a renderer. frame_headless() runs the same window and returns the number of
// vertices the frame drew, or -1 when the context is not up.
bool init_headless(float text_px);
int  frame_headless(int w, int h, const Content& c);
void shutdown_headless();

// Pure color helpers (tests): sRGB 0..1 to what the swap chain shows for a pixel of that color.
float srgb_to_linear(float c);
float pq_encode(float nits);                           // SMPTE ST 2084 inverse EOTF, 0..10000 nits -> 0..1

}   // namespace mgui
