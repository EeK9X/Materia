// materia_overlay.inc -- Materia's own in-game menu (experimental, off by default, DX11 only; part of ff7r_loader.cpp)
//
//   The ReShade window (materia_window.inc) only exists when ReShade's overlay does. This menu does not need ReShade or
//   Luma: it draws the same pages with its own Dear ImGui (materia_gui.cpp) on the game's swap chain, opened with a key
//   (End by default, [Features] OwnMenuKey).
//
//   How it gets there, in order:
//     1. A DXGI factory of the system's own dxgi.dll (never a proxy in the game folder, and no device or swap chain of
//        ours) gets its CreateSwapChain / CreateSwapChainForHwnd hooked. Whoever creates the game's swap chain (the game,
//        ReShade, Luma) ends up there.
//     2. Once the first swap chain exists, its Present / Present1 are hooked. The hook runs after ReShade's or Luma's own
//        drawing (they wrap the swap chain and call the system's Present last), so it lands on the finished image.
//     3. Each Present: the key is polled. While the menu is open, a frame is drawn on the back buffer (converted for
//        scRGB or HDR10 output), and mouse and keyboard go to the menu instead of the game.
//   The menu steps aside for ReShade's overlay (it closes, and the key does nothing while that is open) and for Luma's own
//   overlay (Insert; the loader cannot see it, so it counts Insert presses while Luma is installed).
//   Nothing is hooked or loaded unless OwnMenu=1 and the graphics mode is DX11.

// ---- decisions (pure; the tests drive them) ----
struct OvlState { bool open, luma_open; };
struct OvlInput { bool key_edge, insert_edge, rs_active, luma_present; };
// One frame of the open/close rules. True: the menu is open after it.
static bool ovl_step(OvlState& s, const OvlInput& in) {
    if (in.insert_edge && in.luma_present) s.luma_open = !s.luma_open;     // Luma's own key; a guess that Insert again closes it
    if (in.rs_active || s.luma_open) { s.open = false; return false; }      // another overlay has the screen
    if (in.key_edge) s.open = !s.open;
    return s.open;
}
// Messages the game does not get while the menu is open: mouse, key presses (not releases: a key held when the menu opened
// must still end for the game; not Alt combinations: Alt+F4 works), characters and raw input.
static bool ovl_swallow(UINT m) {
    return (m >= WM_MOUSEFIRST && m <= WM_MOUSELAST) || m == WM_KEYDOWN || m == WM_CHAR || m == WM_UNICHAR || m == WM_DEADCHAR ||
           m == WM_INPUT || m == WM_SETCURSOR || (m >= WM_XBUTTONDOWN && m <= WM_XBUTTONDBLCLK) || m == WM_MOUSEHWHEEL;
}
// What the menu's Dear ImGui is told about (the window procedure runs on the game's thread, the menu draws on the render thread).
static bool ovl_menu_wants(UINT m) {
    return (m >= WM_MOUSEFIRST && m <= WM_MOUSELAST) || (m >= WM_KEYFIRST && m <= WM_KEYLAST) || (m >= WM_XBUTTONDOWN && m <= WM_XBUTTONDBLCLK) ||
           m == WM_MOUSEHWHEEL || m == WM_KILLFOCUS || m == WM_SETFOCUS;
}
// The swap chain's color math: scRGB and HDR10 get converted, everything else is drawn as is.
static mgui::ColorMode ovl_pick_mode(DXGI_FORMAT f, bool output_hdr) {
    if (f == DXGI_FORMAT_R16G16B16A16_FLOAT || f == DXGI_FORMAT_R16G16B16A16_TYPELESS) return mgui::CM_SCRGB;
    if ((f == DXGI_FORMAT_R10G10B10A2_UNORM || f == DXGI_FORMAT_R10G10B10A2_TYPELESS) && output_hdr) return mgui::CM_HDR10;
    return mgui::CM_SDR;
}
// The view format for a back buffer: no sRGB conversion on top of the palette, typeless formats get their usual one.
static DXGI_FORMAT ovl_view_format(DXGI_FORMAT f) {
    switch (f) {
    case DXGI_FORMAT_R8G8B8A8_TYPELESS: case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: return DXGI_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_B8G8R8A8_TYPELESS: case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: return DXGI_FORMAT_B8G8R8A8_UNORM;
    case DXGI_FORMAT_B8G8R8X8_TYPELESS: case DXGI_FORMAT_B8G8R8X8_UNORM_SRGB: return DXGI_FORMAT_B8G8R8X8_UNORM;
    case DXGI_FORMAT_R10G10B10A2_TYPELESS: return DXGI_FORMAT_R10G10B10A2_UNORM;
    case DXGI_FORMAT_R16G16B16A16_TYPELESS: return DXGI_FORMAT_R16G16B16A16_FLOAT;
    default: return f;
    }
}
// Text height in pixels: 14 px at 100% of the text size slider, larger with the window (1080 lines = 1x, never below).
static float ovl_text_px(int text_pct, int client_h) {
    if (text_pct < 70) text_pct = 70;                                  // the slider's range (a saved 175 or 200 shows as 150)
    if (text_pct > 150) text_pct = 150;
    float s = client_h > 1080 ? client_h / 1080.0f : 1.0f;
    float px = 14.0f * s * text_pct / 100.0f;
    return px < 10.0f ? 10.0f : px > 64.0f ? 64.0f : px;
}
static const float OVL_PAPER_WHITE = 203.0f;                       // nits for white UI in HDR (BT.2408)

// ---- state ----
static OvlState g_ovl = { false, false };
static bool     g_ovl_key_prev = false, g_ovl_ins_prev = false;
static HWND     g_ovl_wnd = nullptr;
static WNDPROC  g_ovl_orig_proc = nullptr;
static ID3D11Device* g_ovl_dev = nullptr;                          // the device the menu was built on (no reference held)
static int      g_ovl_pct = 100;
static bool     g_ovl_hdr = false;                                 // the output is in HDR (checked with the text size, once a second)
static ULONGLONG g_ovl_pct_tick = 0;
static volatile LONG g_ovl_busy = 0;                               // Present and Present1 can nest
static volatile LONG g_ovl_open_flag = 0;                          // read by the input hooks on other threads
static bool     g_ovl_hooked = false;
static volatile LONG g_ovl_frames = 0;                             // frames drawn (log and tests)
#ifdef FF7R_TEST
static const OvlInput* g_ovl_script = nullptr;                     // tests: the keys and overlays of the next frames
#endif

static bool ovl_rs_active() {
    ULONGLONG t = g_rs_overlay_tick;
    return t && GetTickCount64() - t < 300;
}
static bool g_ovl_luma = false;                                    // Luma is installed (found once, at start)

// ---- input ----
// The window procedure runs on the game's thread; Dear ImGui is only touched on the render thread. Messages wait here.
struct OvlMsg { HWND h; UINT m; WPARAM w; LPARAM l; };
static OvlMsg   g_ovl_q[256];
static int      g_ovl_q_n = 0;
static SRWLOCK  g_ovl_q_lock = SRWLOCK_INIT;
static void ovl_queue(HWND h, UINT m, WPARAM w, LPARAM l) {
    AcquireSRWLockExclusive(&g_ovl_q_lock);
    if (g_ovl_q_n < 256) g_ovl_q[g_ovl_q_n++] = { h, m, w, l };
    ReleaseSRWLockExclusive(&g_ovl_q_lock);
}
static void ovl_drain() {                                           // render thread, before the frame
    OvlMsg q[256]; int n;
    AcquireSRWLockExclusive(&g_ovl_q_lock);
    n = g_ovl_q_n; memcpy(q, g_ovl_q, n * sizeof(OvlMsg)); g_ovl_q_n = 0;
    ReleaseSRWLockExclusive(&g_ovl_q_lock);
    for (int i = 0; i < n; ++i) mgui::wndproc(q[i].h, q[i].m, q[i].w, q[i].l);
}
static LRESULT CALLBACK ovl_wndproc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (g_ovl_open_flag) {
        if (ovl_menu_wants(m)) ovl_queue(h, m, w, l);
        if (ovl_swallow(m)) return m == WM_INPUT ? DefWindowProcW(h, m, w, l) : (m == WM_SETCURSOR ? TRUE : 0);
    }
    return CallWindowProcW(g_ovl_orig_proc, h, m, w, l);
}
static BOOL (WINAPI *o_SetCursorPos)(int, int) = nullptr;
static BOOL (WINAPI *o_ClipCursor)(const RECT*) = nullptr;
static BOOL WINAPI hk_SetCursorPos(int x, int y) { return g_ovl_open_flag ? TRUE : o_SetCursorPos(x, y); }     // the game keeps the mouse still
static BOOL WINAPI hk_ClipCursor(const RECT* r) { return o_ClipCursor(g_ovl_open_flag ? nullptr : r); }       // and does not trap it
static void ovl_hook_window(HWND h) {
    if (h == g_ovl_wnd) return;
    g_ovl_wnd = h;
    WNDPROC cur = (WNDPROC)GetWindowLongPtrW(h, GWLP_WNDPROC);
    if (cur == ovl_wndproc) return;
    g_ovl_orig_proc = cur;
    SetWindowLongPtrW(h, GWLP_WNDPROC, (LONG_PTR)ovl_wndproc);
}

// ---- one frame ----
static bool ovl_output_hdr(IDXGISwapChain* sc) {
    bool hdr = false;
    IDXGIOutput* out = nullptr;
    if (SUCCEEDED(sc->GetContainingOutput(&out)) && out) {
        IDXGIOutput6* o6 = nullptr;
        if (SUCCEEDED(out->QueryInterface(__uuidof(IDXGIOutput6), (void**)&o6)) && o6) {
            DXGI_OUTPUT_DESC1 d;
            if (SUCCEEDED(o6->GetDesc1(&d))) hdr = d.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
            o6->Release();
        }
        out->Release();
    }
    return hdr;
}
static const char* ovl_page_name(int p) { static char n[WIN_PAGE_COUNT][32]; if (!n[p][0]) u8(PAGE_NAMES[WIN_PAGES[p]], n[p], 32); return n[p]; }
static void ovl_page(int p) { win_draw_page(WIN_PAGES[p]); }
static const mgui::Content OVL_CONTENT = { WIN_PAGE_COUNT, ovl_page_name, win_draw_header, ovl_page, win_draw_footer };

static void ovl_close() {
    InterlockedExchange(&g_ovl_open_flag, 0);
    AcquireSRWLockExclusive(&g_ovl_q_lock); g_ovl_q_n = 0; ReleaseSRWLockExclusive(&g_ovl_q_lock);
    g_ovl.open = false;
    logln("menu: closed");
}
static void ovl_draw(IDXGISwapChain* sc, HWND hwnd, const DXGI_SWAP_CHAIN_DESC& sd) {
    ID3D11Device* dev = nullptr;
    if (FAILED(sc->GetDevice(__uuidof(ID3D11Device), (void**)&dev)) || !dev) { ovl_close(); return; }   // not a DX11 swap chain
    ID3D11DeviceContext* ctx = nullptr;
    dev->GetImmediateContext(&ctx);
    ID3D11Texture2D* tex = nullptr;
    ID3D11RenderTargetView* rtv = nullptr;
    do {
        if (!ctx || FAILED(sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&tex)) || !tex) break;
        D3D11_TEXTURE2D_DESC td; tex->GetDesc(&td);
        if (mgui::ready() && g_ovl_dev != dev) { mgui::shutdown(); }       // another device: build again
        if (!mgui::ready()) {
            if (!mgui::init(hwnd, dev, ctx)) { logln("menu: could not start Dear ImGui; menu off"); ovl_close(); g_cfg.OwnMenu = 0; break; }
            g_ovl_dev = dev;
            logln("menu: ready (%ux%u, back buffer format %d)", td.Width, td.Height, (int)td.Format);
        }
        RECT cr; if (!GetClientRect(hwnd, &cr) || cr.right < 64 || cr.bottom < 64) break;
        ULONGLONG now = GetTickCount64();
        if (!g_ovl_pct_tick || now - g_ovl_pct_tick > 1000) { g_ovl_pct = ini_int(L"Configurator", L"TextSize", 100); g_ovl_hdr = ovl_output_hdr(sc); g_ovl_pct_tick = now; }
        DXGI_FORMAT bf = td.Format;
        mgui::configure(ovl_text_px(g_ovl_pct, cr.bottom), ovl_pick_mode(bf, g_ovl_hdr), OVL_PAPER_WHITE);
        D3D11_RENDER_TARGET_VIEW_DESC rd = {};
        rd.Format = ovl_view_format(bf);
        rd.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
        if (FAILED(dev->CreateRenderTargetView(tex, &rd, &rtv)) || !rtv) break;
        ovl_drain();
        if (!mgui::frame(cr.right, cr.bottom, (int)td.Width, (int)td.Height, OVL_CONTENT)) { ovl_close(); break; }   // its [x]
        mgui::render(rtv);
        InterlockedIncrement(&g_ovl_frames);
    } while (0);
    if (rtv) rtv->Release();
    if (tex) tex->Release();
    if (ctx) ctx->Release();
    dev->Release();
}
static void ovl_frame(IDXGISwapChain* sc) {
    DXGI_SWAP_CHAIN_DESC sd;
    if (FAILED(sc->GetDesc(&sd)) || !sd.OutputWindow) return;
    HWND hwnd = sd.OutputWindow;
    bool fg = GetForegroundWindow() == hwnd;
    bool kd = fg && g_cfg.OwnMenuKey && (GetAsyncKeyState(g_cfg.OwnMenuKey) & 0x8000) != 0;
    bool id = fg && (GetAsyncKeyState(VK_INSERT) & 0x8000) != 0;
    OvlInput in = { kd && !g_ovl_key_prev, id && !g_ovl_ins_prev, ovl_rs_active(), g_ovl_luma };
    g_ovl_key_prev = kd; g_ovl_ins_prev = id;
#ifdef FF7R_TEST
    if (g_ovl_script) in = *g_ovl_script;
#endif
    bool was = g_ovl.open;
    bool open = ovl_step(g_ovl, in);
    if (open && !was) {
        if (!win_start()) { g_ovl.open = false; return; }
        win_load();                                                   // the choices as saved now (Materia may have changed them)
        ovl_hook_window(hwnd);
        g_ovl_pct_tick = 0;
        InterlockedExchange(&g_ovl_open_flag, 1);
        ClipCursor(nullptr);
        logln("menu: opened");
    } else if (!open && was) { ovl_close(); }
    if (!open) return;
    // the shared draw code calls ImGui through ReShade's function table: point it at ours for this frame
    const imgui_function_table*& inst = imgui_function_table_instance();
    const imgui_function_table* saved = inst;
    inst = (const imgui_function_table*)mgui::function_table();
    ovl_draw(sc, hwnd, sd);
    inst = saved;
}

// ---- hooks ----
typedef HRESULT (STDMETHODCALLTYPE *PresentFn)(IDXGISwapChain*, UINT, UINT);
typedef HRESULT (STDMETHODCALLTYPE *Present1Fn)(IDXGISwapChain1*, UINT, const DXGI_PRESENT_PARAMETERS*, UINT);
typedef HRESULT (STDMETHODCALLTYPE *CreateSwapChainFn)(IDXGIFactory*, IUnknown*, DXGI_SWAP_CHAIN_DESC*, IDXGISwapChain**);
typedef HRESULT (STDMETHODCALLTYPE *CreateSwapChainHwndFn)(IDXGIFactory2*, IUnknown*, HWND, const DXGI_SWAP_CHAIN_DESC1*, const DXGI_SWAP_CHAIN_FULLSCREEN_DESC*, IDXGIOutput*, IDXGISwapChain1**);
static PresentFn             o_Present = nullptr;
static Present1Fn            o_Present1 = nullptr;
static CreateSwapChainFn     o_CreateSwapChain = nullptr;
static CreateSwapChainHwndFn o_CreateSwapChainHwnd = nullptr;

static void ovl_present_hook(IDXGISwapChain* sc, UINT flags) {
    if ((flags & DXGI_PRESENT_TEST) || !g_cfg.OwnMenu) return;
    if (InterlockedCompareExchange(&g_ovl_busy, 1, 0) != 0) return;
    ovl_frame(sc);
    InterlockedExchange(&g_ovl_busy, 0);
}
static HRESULT STDMETHODCALLTYPE hk_Present(IDXGISwapChain* sc, UINT si, UINT fl) { ovl_present_hook(sc, fl); return o_Present(sc, si, fl); }
static HRESULT STDMETHODCALLTYPE hk_Present1(IDXGISwapChain1* sc, UINT si, const DXGI_PRESENT_PARAMETERS* pp, UINT fl) {
    ovl_present_hook(sc, fl); return o_Present1(sc, si, pp, fl);
}
// A hook on a code address, enabled at once. Another swap chain of the same implementation shares the code.
static bool ovl_hook_fn(void* target, void* detour, void** orig, const char* what) {
    MH_STATUS st = MH_CreateHook(target, detour, orig);
    if (st == MH_ERROR_ALREADY_CREATED) return true;
    if (st != MH_OK || MH_EnableHook(target) != MH_OK) { logln("menu: hook %s failed (%d)", what, (int)st); return false; }
    return true;
}
static void ovl_hook_swapchain(IUnknown* any) {
    if (!any || g_ovl_hooked) return;
    g_ovl_hooked = true;
    IDXGISwapChain* sc = nullptr;
    if (FAILED(any->QueryInterface(__uuidof(IDXGISwapChain), (void**)&sc)) || !sc) { g_ovl_hooked = false; return; }
    void** vt = *(void***)sc;
    bool ok = ovl_hook_fn(vt[8], (void*)hk_Present, (void**)&o_Present, "Present");
    IDXGISwapChain1* sc1 = nullptr;
    if (SUCCEEDED(sc->QueryInterface(__uuidof(IDXGISwapChain1), (void**)&sc1)) && sc1) {
        void** vt1 = *(void***)sc1;
        ok = ovl_hook_fn(vt1[22], (void*)hk_Present1, (void**)&o_Present1, "Present1") && ok;
        sc1->Release();
    }
    sc->Release();
    logln("menu: swap chain found; Present hooked%s", ok ? "" : " (with errors)");
}
static HRESULT STDMETHODCALLTYPE hk_CreateSwapChain(IDXGIFactory* f, IUnknown* dev, DXGI_SWAP_CHAIN_DESC* d, IDXGISwapChain** out) {
    HRESULT hr = o_CreateSwapChain(f, dev, d, out);
    if (SUCCEEDED(hr) && out && *out) ovl_hook_swapchain(*out);
    return hr;
}
static HRESULT STDMETHODCALLTYPE hk_CreateSwapChainHwnd(IDXGIFactory2* f, IUnknown* dev, HWND w, const DXGI_SWAP_CHAIN_DESC1* d,
                                                        const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* fs, IDXGIOutput* o, IDXGISwapChain1** out) {
    HRESULT hr = o_CreateSwapChainHwnd(f, dev, w, d, fs, o, out);
    if (SUCCEEDED(hr) && out && *out) ovl_hook_swapchain(*out);
    return hr;
}

static DWORD WINAPI ovl_thread(LPVOID) {
    g_ovl_luma = g_mods.luma || dir_has(L"Luma.toml") || dir_has(L"Luma\\Bin");
    // Wait until the process has loaded a dxgi.dll by name (the game's import, or ReShade's / Luma's in the game folder):
    // loading the system's copy first could make a later load by name return it instead of the one in the game folder.
    for (int t = 0; t < 12000 && !GetModuleHandleW(L"dxgi.dll"); ++t) Sleep(50);
    wchar_t p[MAX_PATH];
    UINT n = GetSystemDirectoryW(p, MAX_PATH);
    if (!n || n + 12 >= MAX_PATH) return 0;
    wcscat(p, L"\\dxgi.dll");
    HMODULE d = LoadLibraryW(p);                                       // the system's own, whatever dxgi.dll sits in the game folder
    typedef HRESULT (WINAPI *CreateFactoryFn)(REFIID, void**);
    CreateFactoryFn cf = d ? (CreateFactoryFn)(void*)GetProcAddress(d, "CreateDXGIFactory1") : nullptr;
    IDXGIFactory1* f = nullptr;
    if (!cf || FAILED(cf(__uuidof(IDXGIFactory1), (void**)&f)) || !f) { logln("menu: no DXGI factory; menu off"); return 0; }
    bool ok = ovl_hook_fn((*(void***)f)[10], (void*)hk_CreateSwapChain, (void**)&o_CreateSwapChain, "CreateSwapChain");
    IDXGIFactory2* f2 = nullptr;
    if (SUCCEEDED(f->QueryInterface(__uuidof(IDXGIFactory2), (void**)&f2)) && f2) {
        ok = ovl_hook_fn((*(void***)f2)[15], (void*)hk_CreateSwapChainHwnd, (void**)&o_CreateSwapChainHwnd, "CreateSwapChainForHwnd") && ok;
        f2->Release();
    }
    f->Release();
    HMODULE u = GetModuleHandleW(L"user32.dll");
    if (u) {
        ovl_hook_fn((void*)GetProcAddress(u, "SetCursorPos"), (void*)hk_SetCursorPos, (void**)&o_SetCursorPos, "SetCursorPos");
        ovl_hook_fn((void*)GetProcAddress(u, "ClipCursor"), (void*)hk_ClipCursor, (void**)&o_ClipCursor, "ClipCursor");
    }
    logln("menu: waiting for the game's swap chain (key 0x%02X)%s", (unsigned)g_cfg.OwnMenuKey, ok ? "" : " [hooks incomplete]");
    return 0;
}
