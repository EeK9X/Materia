// materia_overlay.inc -- Materia's own in-game menu (experimental, off by default, DX11 and DX12; part of ff7r_loader.cpp)
//
//   The ReShade window (materia_window.inc) only exists when ReShade's overlay does. This menu does not need ReShade or
//   Luma: it draws the same pages with its own Dear ImGui (materia_gui.cpp) on the game's swap chain, opened with a key
//   (End by default, [Features] OwnMenuKey).
//
//   How it gets there, in order:
//     1. A DXGI factory of the system's own dxgi.dll (never a proxy in the game folder, and no device or swap chain of
//        ours) gets its CreateSwapChain / CreateSwapChainForHwnd hooked. Whoever creates the game's swap chain (the game,
//        ReShade, Luma) ends up there. ReShade answers with a factory of its own: the hooks go on the system's one
//        behind it (ovl_system_object), or the menu would be drawn before ReShade and Luma, and under their image.
//        A DX12 swap chain is made with the command queue it presents from: the hook keeps that queue on the swap chain
//        (SetPrivateDataInterface; released with it), and the menu's DX12 work goes to that queue.
//     2. Once the first swap chain exists, its Present / Present1 are hooked. The system's Present runs after ReShade's or
//        Luma's own drawing (they hand the game a stand-in and call the real one last), so the menu lands on the finished
//        image. A stand-in's Present is hooked too, but only used while the system's is not seen (ovl_use_this_present).
//     3. Each Present: the key is polled. While the menu is open, a frame is drawn on the back buffer (converted for
//        scRGB or HDR10 output), and mouse and keyboard go to the menu instead of the game.
//   The menu steps aside for ReShade's overlay (it closes, and the key does nothing while that is open) and closes when
//   Luma's own overlay is opened (Insert).
//   Nothing is hooked or loaded unless OwnMenu=1.

// ---- decisions (pure; the tests drive them) ----
struct OvlState { bool open; };
struct OvlInput { bool key_edge, insert_edge, rs_open, luma_present; };
// One frame of the open/close rules. True: the menu is open after it.
static bool ovl_step(OvlState& s, const OvlInput& in) {
    if (in.rs_open || (in.insert_edge && in.luma_present)) s.open = false;  // another overlay takes the screen
    else if (in.key_edge) s.open = !s.open;
    return s.open;
}
// Messages the game does not get while the menu is open: mouse, key presses (not releases: a key or button held when the
// menu opened must still end for the game; not Alt combinations: Alt+F4 works), characters and raw input.
static bool ovl_swallow(UINT m) {
    if (m == WM_LBUTTONUP || m == WM_RBUTTONUP || m == WM_MBUTTONUP || m == WM_XBUTTONUP) return false;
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
static OvlState g_ovl = { false };
static bool     g_ovl_key_prev = false, g_ovl_ins_prev = false;
static HWND     g_ovl_wnd = nullptr;
static WNDPROC  g_ovl_orig_proc = nullptr;
static void*    g_ovl_dev = nullptr;                               // the DX11 device or DX12 queue the menu was built on (no reference held)
static DXGI_FORMAT g_ovl_fmt = DXGI_FORMAT_UNKNOWN;                // DX12: the view format its pipeline was built for
// The DX12 swap chain's command queue, kept on the swap chain by the creation hook ({5d3a6c0e-...}: Materia's own id).
static const GUID OVL_QUEUE_ID = { 0x5d3a6c0e, 0x8f41, 0x4b7a, { 0x9e, 0x52, 0x1c, 0x6d, 0x30, 0xa7, 0x4f, 0x18 } };
static int      g_ovl_pct = 100;
static bool     g_ovl_hdr = false;                                 // the output is in HDR (checked with the text size, once a second)
static ULONGLONG g_ovl_pct_tick = 0;
static volatile LONG g_ovl_busy = 0;                               // Present and Present1 can nest
static volatile LONG g_ovl_open_flag = 0;                          // read by the input hooks on other threads
static volatile LONG g_ovl_frames = 0;                             // frames drawn (log and tests)
#ifdef FF7R_TEST
static const OvlInput* g_ovl_script = nullptr;                     // tests: the keys and overlays of the next frames
#endif

static bool ovl_luma_here() { return g_mods.luma || g_mods.luma3; }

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
// What both renderers share: the window's size, the text size and HDR (checked once a second), the queued input, and one
// Dear ImGui frame. False: nothing to draw (the window is too small, or the menu was closed with its [x]).
static bool ovl_build_frame(IDXGISwapChain* sc, HWND hwnd, UINT bw, UINT bh, DXGI_FORMAT bf) {
    RECT cr; if (!GetClientRect(hwnd, &cr) || cr.right < 64 || cr.bottom < 64) return false;
    ULONGLONG now = GetTickCount64();
    if (!g_ovl_pct_tick || now - g_ovl_pct_tick > 1000) { g_ovl_pct = ini_int(L"Configurator", L"TextSize", 100); g_ovl_hdr = ovl_output_hdr(sc); g_ovl_pct_tick = now; }
    mgui::configure(ovl_text_px(g_ovl_pct, cr.bottom), ovl_pick_mode(bf, g_ovl_hdr), OVL_PAPER_WHITE);
    ovl_drain();
    if (!mgui::frame(cr.right, cr.bottom, (int)bw, (int)bh, OVL_CONTENT)) { ovl_close(); return false; }   // its [x]
    return true;
}
static void ovl_start_failed() { logln("menu: could not start Dear ImGui; menu off"); ovl_close(); g_cfg.OwnMenu = 0; }
static void ovl_draw11(IDXGISwapChain* sc, HWND hwnd, ID3D11Device* dev) {
    ID3D11DeviceContext* ctx = nullptr;
    dev->GetImmediateContext(&ctx);
    ID3D11Texture2D* tex = nullptr;
    ID3D11RenderTargetView* rtv = nullptr;
    do {
        if (!ctx || FAILED(sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&tex)) || !tex) break;
        D3D11_TEXTURE2D_DESC td; tex->GetDesc(&td);
        if (mgui::ready() && (g_ovl_dev != dev || mgui::is12())) mgui::shutdown();   // another device: build again
        if (!mgui::ready()) {
            if (!mgui::init(hwnd, dev, ctx)) { ovl_start_failed(); break; }
            g_ovl_dev = dev;
            logln("menu: ready on DX11 (%ux%u, back buffer format %d)", td.Width, td.Height, (int)td.Format);
        }
        D3D11_RENDER_TARGET_VIEW_DESC rd = {};
        rd.Format = ovl_view_format(td.Format);
        rd.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
        if (FAILED(dev->CreateRenderTargetView(tex, &rd, &rtv)) || !rtv) break;
        if (!ovl_build_frame(sc, hwnd, td.Width, td.Height, td.Format)) break;
        mgui::render(rtv);
        InterlockedIncrement(&g_ovl_frames);
    } while (0);
    if (rtv) rtv->Release();
    if (tex) tex->Release();
    if (ctx) ctx->Release();
}
static void ovl_draw12(IDXGISwapChain* sc, HWND hwnd, ID3D12CommandQueue* q) {
    IDXGISwapChain3* sc3 = nullptr;
    ID3D12Resource* bb = nullptr;
    do {
        if (FAILED(sc->QueryInterface(__uuidof(IDXGISwapChain3), (void**)&sc3)) || !sc3) break;
        if (FAILED(sc3->GetBuffer(sc3->GetCurrentBackBufferIndex(), __uuidof(ID3D12Resource), (void**)&bb)) || !bb) break;
        D3D12_RESOURCE_DESC rd = bb->GetDesc();
        DXGI_FORMAT vf = ovl_view_format(rd.Format);
        // another queue, or a new format (HDR switched): the pipeline is built for one target format, so build again
        if (mgui::ready() && (g_ovl_dev != q || g_ovl_fmt != vf || !mgui::is12())) mgui::shutdown();
        if (!mgui::ready()) {
            if (!mgui::init12(hwnd, q, vf)) { ovl_start_failed(); break; }
            g_ovl_dev = q; g_ovl_fmt = vf;
            logln("menu: ready on DX12 (%llux%u, back buffer format %d)", (unsigned long long)rd.Width, rd.Height, (int)rd.Format);
        }
        if (!ovl_build_frame(sc, hwnd, (UINT)rd.Width, rd.Height, rd.Format)) break;
        if (mgui::render12(bb)) InterlockedIncrement(&g_ovl_frames);
    } while (0);
    if (bb) bb->Release();
    if (sc3) sc3->Release();
}
static void ovl_draw(IDXGISwapChain* sc, HWND hwnd) {
    ID3D11Device* dev = nullptr;
    if (SUCCEEDED(sc->GetDevice(__uuidof(ID3D11Device), (void**)&dev)) && dev) { ovl_draw11(sc, hwnd, dev); dev->Release(); return; }
    ID3D12CommandQueue* q = nullptr;
    UINT n = sizeof(q);
    if (SUCCEEDED(sc->GetPrivateData(OVL_QUEUE_ID, &n, &q)) && q) { ovl_draw12(sc, hwnd, q); q->Release(); return; }
    logln("menu: a swap chain the menu cannot draw on (no DX11 device, no DX12 queue known)");
    ovl_close();
}
static void ovl_frame(IDXGISwapChain* sc) {
    DXGI_SWAP_CHAIN_DESC sd;
    if (FAILED(sc->GetDesc(&sd)) || !sd.OutputWindow) return;
    HWND hwnd = sd.OutputWindow;
    bool fg = GetForegroundWindow() == hwnd;
    bool kd = fg && g_cfg.OwnMenuKey && (GetAsyncKeyState(g_cfg.OwnMenuKey) & 0x8000) != 0;
    bool id = fg && (GetAsyncKeyState(VK_INSERT) & 0x8000) != 0;
    OvlInput in = { kd && !g_ovl_key_prev, id && !g_ovl_ins_prev, g_rs_open != 0, ovl_luma_here() };
    g_ovl_key_prev = kd; g_ovl_ins_prev = id;
    if (in.key_edge && in.rs_open) logln("menu: the key was pressed, but ReShade's window is open");
#ifdef FF7R_TEST
    if (g_ovl_script) { in = *g_ovl_script; in.rs_open = in.rs_open || g_rs_open; }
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
    ovl_draw(sc, hwnd);
    inst = saved;
}

// ---- hooks ----
typedef HRESULT (STDMETHODCALLTYPE *PresentFn)(IDXGISwapChain*, UINT, UINT);
typedef HRESULT (STDMETHODCALLTYPE *Present1Fn)(IDXGISwapChain1*, UINT, const DXGI_PRESENT_PARAMETERS*, UINT);
typedef HRESULT (STDMETHODCALLTYPE *CreateSwapChainFn)(IDXGIFactory*, IUnknown*, DXGI_SWAP_CHAIN_DESC*, IDXGISwapChain**);
typedef HRESULT (STDMETHODCALLTYPE *CreateSwapChainHwndFn)(IDXGIFactory2*, IUnknown*, HWND, const DXGI_SWAP_CHAIN_DESC1*, const DXGI_SWAP_CHAIN_FULLSCREEN_DESC*, IDXGIOutput*, IDXGISwapChain1**);
// Present and Present1 of each kind of swap chain met (DX11 and DX12 ones can be different code): a detour of its own each.
static const int OVL_KINDS = 4;
static PresentFn             o_Present[OVL_KINDS];
static Present1Fn            o_Present1[OVL_KINDS];
static void*                 g_ovl_present_at[OVL_KINDS];
static void*                 g_ovl_present1_at[OVL_KINDS];
static bool                  g_ovl_present_sys[OVL_KINDS], g_ovl_present1_sys[OVL_KINDS];   // the system's own code, not a stand-in's
static SRWLOCK               g_ovl_hook_lock = SRWLOCK_INIT;
static CreateSwapChainFn     o_CreateSwapChain = nullptr;
static CreateSwapChainHwndFn o_CreateSwapChainHwnd = nullptr;

// One frame can pass two hooked Presents: a mod's stand-in for the swap chain (ReShade, Luma) and then the system's own.
// The menu belongs on the last one; a stand-in is only used when 30 of its frames in a row brought none of the system's.
// Frames, not time: after a hitch the stand-in's comes first again.
static HMODULE g_ovl_sys = nullptr;                                // the system's dxgi.dll
static volatile LONG g_ovl_alone = 0;                              // stand-in frames since the last system one
static HMODULE ovl_module_of(const void* code) {
    HMODULE m = nullptr;
    return GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)code, &m) ? m : nullptr;
}
static bool ovl_use_this_present(bool system) {
    if (system) { InterlockedExchange(&g_ovl_alone, 0); return true; }
    if (g_ovl_alone < 30) InterlockedIncrement(&g_ovl_alone);
    return g_ovl_alone >= 30;
}
static void ovl_present_hook(IDXGISwapChain* sc, UINT flags, bool system) {
    if ((flags & DXGI_PRESENT_TEST) || !g_cfg.OwnMenu) return;
    if (!ovl_use_this_present(system)) return;
    if (InterlockedCompareExchange(&g_ovl_busy, 1, 0) != 0) return;
    ovl_frame(sc);
    InterlockedExchange(&g_ovl_busy, 0);
}
template <int N> static HRESULT STDMETHODCALLTYPE hk_Present(IDXGISwapChain* sc, UINT si, UINT fl) { ovl_present_hook(sc, fl, g_ovl_present_sys[N]); return o_Present[N](sc, si, fl); }
template <int N> static HRESULT STDMETHODCALLTYPE hk_Present1(IDXGISwapChain1* sc, UINT si, const DXGI_PRESENT_PARAMETERS* pp, UINT fl) {
    ovl_present_hook(sc, fl, g_ovl_present1_sys[N]); return o_Present1[N](sc, si, pp, fl);
}
static void* const HK_PRESENT[OVL_KINDS] = { (void*)hk_Present<0>, (void*)hk_Present<1>, (void*)hk_Present<2>, (void*)hk_Present<3> };
static void* const HK_PRESENT1[OVL_KINDS] = { (void*)hk_Present1<0>, (void*)hk_Present1<1>, (void*)hk_Present1<2>, (void*)hk_Present1<3> };
// A hook on a code address, enabled at once. Another swap chain of the same implementation shares the code.
static bool ovl_hook_fn(void* target, void* detour, void** orig, const char* what) {
    MH_STATUS st = MH_CreateHook(target, detour, orig);
    if (st == MH_ERROR_ALREADY_CREATED) return true;
    if (st != MH_OK || MH_EnableHook(target) != MH_OK) { logln("menu: hook %s failed (%d)", what, (int)st); return false; }
    return true;
}
static bool ovl_readable(const void* p, size_t n) {
    MEMORY_BASIC_INFORMATION mi;
    return p && !((uintptr_t)p & 7) && VirtualQuery(p, &mi, sizeof(mi)) && mi.State == MEM_COMMIT && !(mi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) &&
           (const char*)p + n <= (const char*)mi.BaseAddress + mi.RegionSize;
}
// The system's object behind a mod's stand-in (ReShade hands out its own factories and swap chains, Luma and Streamline
// their own swap chains): a stand-in keeps a pointer to the real one among its first fields. A system object is itself.
// Null when there is none to be found. A reference is added, as with QueryInterface.
static IUnknown* ovl_system_object(void* o, REFIID iid, int depth = 0) {
    if (!ovl_readable(o, 8) || !ovl_readable(*(void**)o, 8) || !ovl_module_of(**(void***)o)) return nullptr;   // an object's table leads to code
    if (ovl_module_of(*(void**)o) == g_ovl_sys) {
        void* same = nullptr;                                                 // the right kind (it may be an adapter or output)
        return SUCCEEDED(((IUnknown*)o)->QueryInterface(iid, &same)) ? (IUnknown*)same : nullptr;
    }
    if (depth == 3) return nullptr;
    for (int i = 1; i <= 32; ++i) {
        void** field = (void**)o + i;
        if (!ovl_readable(field, 8)) break;
        if (*field == o) continue;
        if (IUnknown* r = ovl_system_object(*field, iid, depth + 1)) return r;
    }
    return nullptr;
}
static const wchar_t* ovl_module_name(const void* code) {
    static wchar_t p[MAX_PATH];
    HMODULE m = ovl_module_of(code);
    if (!m || !GetModuleFileNameW(m, p, MAX_PATH)) return L"?";
    const wchar_t* b = wcsrchr(p, L'\\');
    return m == g_ovl_sys ? L"the system" : b ? b + 1 : p;
}
// A DX12 swap chain's "device" is its command queue: keep it on the swap chain for the menu (it is released with it). The
// first one stays: the innermost creation call comes first, and its queue is the system's own.
static void ovl_keep_queue(IUnknown* dev, IUnknown* sc) {
    ID3D12CommandQueue* q = nullptr;
    IDXGIObject* o = nullptr;
    if (!dev || !sc || FAILED(dev->QueryInterface(__uuidof(ID3D12CommandQueue), (void**)&q)) || !q) return;
    if (SUCCEEDED(sc->QueryInterface(__uuidof(IDXGIObject), (void**)&o)) && o) {
        UINT n = 0;
        if (FAILED(o->GetPrivateData(OVL_QUEUE_ID, &n, nullptr)) && SUCCEEDED(o->SetPrivateDataInterface(OVL_QUEUE_ID, q))) logln("menu: DX12 swap chain; its command queue noted");
        o->Release();
    }
    q->Release();
}
// Hooks one vtable slot unless that code is hooked already. 1: hooked now, 0: already, -1: failed or no slot left.
static int ovl_hook_slot(void* target, void* const* detours, void** at, bool* sys, void** origs, const char* what) {
    int i = 0;
    for (; i < OVL_KINDS && at[i]; ++i) if (at[i] == target) return 0;
    if (i == OVL_KINDS) { logln("menu: more kinds of swap chain than expected; %s not hooked", what); return -1; }
    sys[i] = ovl_module_of(target) == g_ovl_sys;
    if (!ovl_hook_fn(target, detours[i], &origs[i], what)) return -1;
    at[i] = target;
    return 1;
}
static void ovl_hook_present(IDXGISwapChain* sc) {
    AcquireSRWLockExclusive(&g_ovl_hook_lock);
    int a = ovl_hook_slot((*(void***)sc)[8], HK_PRESENT, g_ovl_present_at, g_ovl_present_sys, (void**)o_Present, "Present"), b = 0;
    IDXGISwapChain1* sc1 = nullptr;
    if (SUCCEEDED(sc->QueryInterface(__uuidof(IDXGISwapChain1), (void**)&sc1)) && sc1) {
        b = ovl_hook_slot((*(void***)sc1)[22], HK_PRESENT1, g_ovl_present1_at, g_ovl_present1_sys, (void**)o_Present1, "Present1");
        sc1->Release();
    }
    if (a > 0 || b > 0) logln("menu: swap chain found; Present hooked (%ls)%s", ovl_module_name((*(void***)sc)[8]), a < 0 || b < 0 ? " (with errors)" : "");
    ReleaseSRWLockExclusive(&g_ovl_hook_lock);
}
// The game's swap chain, as whoever made it got it: its Present is hooked, and that of the system's one behind it.
static void ovl_swapchain_made(IUnknown* dev, IUnknown* any) {
    IDXGISwapChain* sc = nullptr;
    if (FAILED(any->QueryInterface(__uuidof(IDXGISwapChain), (void**)&sc)) || !sc) return;
    ovl_keep_queue(dev, sc);
    ovl_hook_present(sc);
    IDXGISwapChain* real = (IDXGISwapChain*)ovl_system_object(sc, __uuidof(IDXGISwapChain));
    if (real && real != sc) { ovl_keep_queue(dev, real); ovl_hook_present(real); }
    if (real) real->Release();
    sc->Release();
}
static HRESULT STDMETHODCALLTYPE hk_CreateSwapChain(IDXGIFactory* f, IUnknown* dev, DXGI_SWAP_CHAIN_DESC* d, IDXGISwapChain** out) {
    HRESULT hr = o_CreateSwapChain(f, dev, d, out);
    if (SUCCEEDED(hr) && out && *out) ovl_swapchain_made(dev, *out);
    return hr;
}
static HRESULT STDMETHODCALLTYPE hk_CreateSwapChainHwnd(IDXGIFactory2* f, IUnknown* dev, HWND w, const DXGI_SWAP_CHAIN_DESC1* d,
                                                        const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* fs, IDXGIOutput* o, IDXGISwapChain1** out) {
    HRESULT hr = o_CreateSwapChainHwnd(f, dev, w, d, fs, o, out);
    if (SUCCEEDED(hr) && out && *out) ovl_swapchain_made(dev, *out);
    return hr;
}

static DWORD WINAPI ovl_thread(LPVOID) {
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
    g_ovl_sys = d;
    IDXGIFactory1* real = (IDXGIFactory1*)ovl_system_object(f, __uuidof(IDXGIFactory1));
    logln("menu: %s", real == f ? "the system's DXGI factory" : real ? "another mod's DXGI factory, with the system's behind it" : "another mod's DXGI factory");
    if (real) { f->Release(); f = real; }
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
