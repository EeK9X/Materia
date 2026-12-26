// materia_gui.cpp -- Materia's own in-game menu: Dear ImGui on the game's DX11 or DX12 swap chain (see materia_gui.h).
//
// Built with Dear ImGui (third_party/imgui, unmodified) under the namespace MGui (-DImGui=MGui): the loader also holds
// ReShade's ImGui wrappers, and the two must not meet. Also built with -DD3DCompile=Materia_D3DCompile for the DX11 and
// DX12 backends: the compiler DLL is loaded when the menu first opens (never at start), and the pixel shader gets the
// output's color math. The DX12 backend's CreateDXGIFactory1 is Materia_CreateDXGIFactory1 below (the system's dxgi.dll,
// never a proxy, and no import). The loader's draw code reaches this ImGui through the function table below.
#include <windows.h>
#include <d3d11.h>
#include <d3d12.h>
#include <dxgi.h>
#include <d3dcompiler.h>
#include <dwmapi.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <string>
#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_dx12.h"
#include "mgui_table.h"                 // generated from reshade/reshade_overlay.hpp by build.sh
#include "materia_gui.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

// The Win32 backend links these three for a transparent-window helper Materia never calls. Stubs keep dwmapi.dll out of
// the loader's imports.
extern "C" {
HRESULT WINAPI DwmIsCompositionEnabled(WINBOOL*) { return E_NOTIMPL; }
HRESULT WINAPI DwmGetColorizationColor(DWORD*, WINBOOL*) { return E_NOTIMPL; }
HRESULT WINAPI DwmEnableBlurBehindWindow(HWND, const DWM_BLURBEHIND*) { return E_NOTIMPL; }
}

namespace mgui {

static ImGuiContext* g_ctx = nullptr;
static bool  g_win32 = false, g_dx11 = false, g_dx12 = false, g_headless = false;
static float g_px = 14.0f, g_nits = 203.0f;
static ColorMode g_mode = CM_SDR;

// ---------------------------------------------------------------- color math (also in the pixel shader below)
float srgb_to_linear(float c) { return c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f); }
float pq_encode(float nits) {
    const float m1 = 0.1593017578125f, m2 = 78.84375f, c1 = 0.8359375f, c2 = 18.8515625f, c3 = 18.6875f;
    float y = nits / 10000.0f; if (y < 0) y = 0; if (y > 1) y = 1;
    float p = powf(y, m1);
    return powf((c1 + c2 * p) / (1.0f + c3 * p), m2);
}

// ---------------------------------------------------------------- shader compiler (loaded on first use)
typedef HRESULT (WINAPI *CompileFn)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*, LPCSTR, LPCSTR, UINT, UINT, ID3DBlob**, ID3DBlob**);
static CompileFn compiler() {
    static CompileFn fn = nullptr; static bool tried = false;
    if (!tried) {
        tried = true;
        wchar_t p[MAX_PATH];
        UINT n = GetSystemDirectoryW(p, MAX_PATH);
        if (n && n + 22 < MAX_PATH) {
            wcscat(p, L"\\d3dcompiler_47.dll");
            if (HMODULE m = LoadLibraryW(p)) fn = (CompileFn)(void*)GetProcAddress(m, "D3DCompile");
        }
    }
    return fn;
}
// The backend's pixel shader with the output's color math: the palette is sRGB; scRGB wants linear at the white level,
// HDR10 wants BT.2020 PQ. Blending then happens on the encoded value, which is fine for flat UI colors.
static std::string shader_for(const char* src, ColorMode mode, float nits) {
    std::string s = src;
    if (mode == CM_SDR) return s;
    size_t at = s.find("float4 main(PS_INPUT input)");
    if (at == std::string::npos) return s;
    char fn[1400];
    if (mode == CM_SCRGB)
        _snprintf(fn, sizeof(fn),
            "float3 lin(float3 c){ return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4); }\n"
            "float3 outc(float3 c){ return lin(c) * %.6f; }\n", nits / 80.0f);
    else
        _snprintf(fn, sizeof(fn),
            "float3 lin(float3 c){ return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4); }\n"
            "float3 outc(float3 c){\n"
            "  float3 l = lin(c);\n"
            "  float3 b = float3(0.627404 * l.r + 0.329283 * l.g + 0.043313 * l.b,\n"
            "                    0.069097 * l.r + 0.919540 * l.g + 0.011362 * l.b,\n"
            "                    0.016391 * l.r + 0.088013 * l.g + 0.895595 * l.b);\n"
            "  float3 p = pow(saturate(b * %.8f), 0.1593017578125);\n"
            "  return pow((0.8359375 + 18.8515625 * p) / (1.0 + 18.6875 * p), 78.84375);\n"
            "}\n", nits / 10000.0f);
    fn[sizeof(fn) - 1] = 0;
    s.insert(at, fn);
    size_t r = s.find("return out_col;");
    if (r != std::string::npos) s.replace(r, 15, "out_col.rgb = outc(out_col.rgb); return out_col;");
    return s;
}
}   // namespace mgui

// The backend's D3DCompile (renamed by -DD3DCompile=Materia_D3DCompile): the pixel shader gets the color math.
extern "C" HRESULT WINAPI Materia_D3DCompile(LPCVOID src, SIZE_T n, LPCSTR name, const D3D_SHADER_MACRO* defs, ID3DInclude* inc,
                                             LPCSTR entry, LPCSTR target, UINT f1, UINT f2, ID3DBlob** code, ID3DBlob** err) {
    mgui::CompileFn fn = mgui::compiler();
    if (!fn) return E_FAIL;
    if (target && !strncmp(target, "ps_", 3) && src && n) {
        std::string s = mgui::shader_for(std::string((const char*)src, n).c_str(), mgui::g_mode, mgui::g_nits);
        return fn(s.data(), s.size(), name, defs, inc, entry, target, f1, f2, code, err);
    }
    return fn(src, n, name, defs, inc, entry, target, f1, f2, code, err);
}

// The DX12 backend's factory (renamed by -DCreateDXGIFactory1=Materia_CreateDXGIFactory1): the system's own dxgi.dll, the
// one the loader hooks, so the loader keeps its four imports and no proxy in the game folder is asked.
extern "C" HRESULT WINAPI Materia_CreateDXGIFactory1(REFIID riid, void** out) {
    typedef HRESULT (WINAPI *Fn)(REFIID, void**);
    static Fn fn = nullptr;
    if (!fn) {
        wchar_t p[MAX_PATH];
        UINT n = GetSystemDirectoryW(p, MAX_PATH);
        if (!n || n + 12 >= MAX_PATH) return E_FAIL;
        wcscat(p, L"\\dxgi.dll");
        HMODULE m = LoadLibraryW(p);
        fn = m ? (Fn)(void*)GetProcAddress(m, "CreateDXGIFactory1") : nullptr;
    }
    if (out) *out = nullptr;
    return fn ? fn(riid, out) : E_FAIL;
}

namespace mgui {

// ---------------------------------------------------------------- the function table for the shared draw code
static mgui_function_table g_tbl;
const void* function_table() {
    static bool done = false;
    if (!done) {
        done = true;
        memset(&g_tbl, 0, sizeof(g_tbl));
        g_tbl.GetIO = &ImGui::GetIO;
        g_tbl.GetStyle = &ImGui::GetStyle;
        g_tbl.GetVersion = &ImGui::GetVersion;
        g_tbl.GetFontSize = &ImGui::GetFontSize;
        g_tbl.SetNextItemWidth = &ImGui::SetNextItemWidth;
        g_tbl.AlignTextToFramePadding = &ImGui::AlignTextToFramePadding;
        g_tbl.TextUnformatted = &ImGui::TextUnformatted;
        g_tbl.TextV = &ImGui::TextV;
        g_tbl.TextDisabledV = &ImGui::TextDisabledV;
        g_tbl.TextWrappedV = &ImGui::TextWrappedV;
        g_tbl.SetTooltipV = &ImGui::SetTooltipV;
        g_tbl.SameLine = &ImGui::SameLine;
        g_tbl.Spacing = &ImGui::Spacing;
        g_tbl.PushID4 = static_cast<void (*)(int)>(&ImGui::PushID);
        g_tbl.PopID = &ImGui::PopID;
        g_tbl.BeginCombo = &ImGui::BeginCombo;
        g_tbl.EndCombo = &ImGui::EndCombo;
        g_tbl.Selectable = static_cast<bool (*)(const char*, bool, ImGuiSelectableFlags, const ImVec2&)>(&ImGui::Selectable);
        g_tbl.SetItemDefaultFocus = &ImGui::SetItemDefaultFocus;
        g_tbl.SliderInt = &ImGui::SliderInt;
        g_tbl.Checkbox = &ImGui::Checkbox;
        g_tbl.CollapsingHeader = static_cast<bool (*)(const char*, ImGuiTreeNodeFlags)>(&ImGui::CollapsingHeader);
        g_tbl.IsItemHovered = &ImGui::IsItemHovered;
        g_tbl.IsItemDeactivatedAfterEdit = &ImGui::IsItemDeactivatedAfterEdit;
        g_tbl.IsAnyItemActive = &ImGui::IsAnyItemActive;
        g_tbl.BeginDisabled = &ImGui::BeginDisabled;
        g_tbl.EndDisabled = &ImGui::EndDisabled;
    }
    return &g_tbl;
}

// ---------------------------------------------------------------- style: Materia's dark palette
static ImVec4 rgb(int r, int g, int b, float a = 1.0f) { return ImVec4(r / 255.0f, g / 255.0f, b / 255.0f, a); }
static void apply_style(float px) {
    ImGuiStyle& st = ImGui::GetStyle();
    st = ImGuiStyle();
    ImVec4* c = st.Colors;
    const ImVec4 page = rgb(30, 33, 39, 0.97f), surface = rgb(40, 44, 52), field = rgb(33, 37, 44), hover = rgb(52, 57, 67),
                 text = rgb(238, 241, 245), muted = rgb(166, 174, 187), divider = rgb(58, 63, 74),
                 accent = rgb(74, 166, 255), fill = rgb(36, 113, 204), hot = rgb(48, 128, 222), selected = rgb(52, 64, 84);
    c[ImGuiCol_Text] = text;                 c[ImGuiCol_TextDisabled] = muted;
    c[ImGuiCol_WindowBg] = page;             c[ImGuiCol_ChildBg] = rgb(0, 0, 0, 0);
    c[ImGuiCol_PopupBg] = surface;           c[ImGuiCol_Border] = divider;
    c[ImGuiCol_FrameBg] = field;             c[ImGuiCol_FrameBgHovered] = hover;       c[ImGuiCol_FrameBgActive] = selected;
    c[ImGuiCol_TitleBg] = surface;           c[ImGuiCol_TitleBgActive] = surface;      c[ImGuiCol_TitleBgCollapsed] = surface;
    c[ImGuiCol_ScrollbarBg] = rgb(0, 0, 0, 0); c[ImGuiCol_ScrollbarGrab] = hover;
    c[ImGuiCol_ScrollbarGrabHovered] = rgb(74, 80, 92); c[ImGuiCol_ScrollbarGrabActive] = accent;
    c[ImGuiCol_CheckMark] = accent;          c[ImGuiCol_SliderGrab] = accent;          c[ImGuiCol_SliderGrabActive] = hot;
    c[ImGuiCol_Button] = surface;            c[ImGuiCol_ButtonHovered] = hover;        c[ImGuiCol_ButtonActive] = selected;
    c[ImGuiCol_Header] = surface;            c[ImGuiCol_HeaderHovered] = hover;        c[ImGuiCol_HeaderActive] = selected;
    c[ImGuiCol_Separator] = divider;         c[ImGuiCol_SeparatorHovered] = accent;    c[ImGuiCol_SeparatorActive] = accent;
    c[ImGuiCol_ResizeGrip] = divider;        c[ImGuiCol_ResizeGripHovered] = accent;   c[ImGuiCol_ResizeGripActive] = hot;
    c[ImGuiCol_Tab] = surface;               c[ImGuiCol_TabHovered] = hot;             c[ImGuiCol_TabSelected] = fill;
    c[ImGuiCol_TabDimmed] = surface;         c[ImGuiCol_TabDimmedSelected] = fill;
    c[ImGuiCol_TextSelectedBg] = rgb(36, 113, 204, 0.5f);
    c[ImGuiCol_ModalWindowDimBg] = rgb(0, 0, 0, 0.5f);
    st.WindowRounding = 8; st.ChildRounding = 6; st.FrameRounding = 6; st.PopupRounding = 6; st.GrabRounding = 6;
    st.TabRounding = 6; st.ScrollbarRounding = 6;
    st.WindowBorderSize = 1; st.FrameBorderSize = 0; st.PopupBorderSize = 1;
    st.WindowPadding = ImVec2(14, 12); st.FramePadding = ImVec2(8, 5); st.ItemSpacing = ImVec2(8, 7);
    st.ScaleAllSizes(px / 14.0f);                      // paddings and rounding follow the text size
    st.FontSizeBase = px;                              // 14 px at 100%
}

static void load_font() {
    ImGuiIO& io = ImGui::GetIO();
    wchar_t w[MAX_PATH]; char u[MAX_PATH * 3] = "";
    UINT n = GetWindowsDirectoryW(w, MAX_PATH);
    if (n && n + 20 < MAX_PATH) {
        wcscat(w, L"\\Fonts\\segoeui.ttf");               // Segoe UI: Materia's own font; the variable font is not read by ImGui
        if (GetFileAttributesW(w) != INVALID_FILE_ATTRIBUTES && WideCharToMultiByte(CP_UTF8, 0, w, -1, u, sizeof(u), nullptr, nullptr) > 0 &&
            io.Fonts->AddFontFromFileTTF(u, 0.0f)) return;
    }
    io.Fonts->AddFontDefault();
}

static bool make_context() {
    IMGUI_CHECKVERSION();
    g_ctx = ImGui::CreateContext();
    if (!g_ctx) return false;
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;                          // nothing is written next to the game
    io.LogFilename = nullptr;
    io.MouseDrawCursor = true;                         // the game hides the system cursor; the menu draws its own
    load_font();
    apply_style(g_px);
    return true;
}

bool ready() { return g_ctx != nullptr; }

bool init(HWND window, ID3D11Device* dev, ID3D11DeviceContext* ctx) {
    if (g_ctx) return true;
    g_headless = false;
    if (!make_context()) return false;
    g_win32 = ImGui_ImplWin32_Init(window);
    g_dx11 = g_win32 && ImGui_ImplDX11_Init(dev, ctx);
    if (!g_dx11) { shutdown(); return false; }
    return true;
}
// ---------------------------------------------------------------- DX12: the menu's own command list, on the game's queue
// The menu records one command list a frame into the back buffer (PRESENT -> RENDER_TARGET -> PRESENT) and runs it on the
// queue the swap chain presents from, just before Present. FRAMES contexts take turns; before one is used again, its last
// run must be done on the GPU (that also keeps the backend's per-frame vertex buffers safe: it gets NumFramesInFlight =
// FRAMES). No back buffer is held between frames, so the game's ResizeBuffers is never blocked by the menu.
static const int FRAMES = 3, SRV_SLOTS = 64;
struct Dx12 {
    ID3D12Device* dev; ID3D12CommandQueue* queue;
    ID3D12DescriptorHeap* rtv_heap; ID3D12DescriptorHeap* srv_heap;
    ID3D12CommandAllocator* alloc[FRAMES]; UINT64 done_at[FRAMES];
    ID3D12GraphicsCommandList* list; ID3D12Fence* fence; HANDLE event; UINT64 fence_value; int next;
    DXGI_FORMAT format; UINT srv_step; bool srv_used[SRV_SLOTS];
};
static Dx12 g12;
bool wait_fence(ID3D12Fence* fence, HANDLE event, UINT64 v, DWORD ms) {
    if (!v || fence->GetCompletedValue() >= v) return true;
    if (FAILED(fence->SetEventOnCompletion(v, event))) return false;
    const ULONGLONG end = GetTickCount64() + ms;
    for (;;) {                                                   // an earlier wait that ran out still signals the event later
        ULONGLONG now = GetTickCount64();
        bool signaled = WaitForSingleObject(event, now < end ? (DWORD)(end - now) : 0) == WAIT_OBJECT_0;
        if (fence->GetCompletedValue() >= v) return true;
        if (!signaled) return false;
    }
}
static bool wait12(UINT64 v, DWORD ms) {                         // the menu's work up to v is done on the GPU
    return wait_fence(g12.fence, g12.event, v, ms);
}
static void srv_alloc(ImGui_ImplDX12_InitInfo*, D3D12_CPU_DESCRIPTOR_HANDLE* cpu, D3D12_GPU_DESCRIPTOR_HANDLE* gpu) {
    int i = 0;
    while (i < SRV_SLOTS && g12.srv_used[i]) ++i;
    if (i == SRV_SLOTS) i = SRV_SLOTS - 1;                         // never reached: the menu has one texture (its font)
    g12.srv_used[i] = true;
    cpu->ptr = g12.srv_heap->GetCPUDescriptorHandleForHeapStart().ptr + (SIZE_T)i * g12.srv_step;
    gpu->ptr = g12.srv_heap->GetGPUDescriptorHandleForHeapStart().ptr + (UINT64)i * g12.srv_step;
}
static void srv_free(ImGui_ImplDX12_InitInfo*, D3D12_CPU_DESCRIPTOR_HANDLE cpu, D3D12_GPU_DESCRIPTOR_HANDLE) {
    SIZE_T i = (cpu.ptr - g12.srv_heap->GetCPUDescriptorHandleForHeapStart().ptr) / g12.srv_step;
    if (i < (SIZE_T)SRV_SLOTS) g12.srv_used[i] = false;
}
static void release12() {
    if (g12.fence) wait12(g12.fence_value, 5000);              // nothing of ours may still run on the GPU
    for (int i = 0; i < FRAMES; ++i) if (g12.alloc[i]) g12.alloc[i]->Release();
    if (g12.list) g12.list->Release();
    if (g12.fence) g12.fence->Release();
    if (g12.event) CloseHandle(g12.event);
    if (g12.rtv_heap) g12.rtv_heap->Release();
    if (g12.srv_heap) g12.srv_heap->Release();
    if (g12.queue) g12.queue->Release();
    if (g12.dev) g12.dev->Release();
    memset(&g12, 0, sizeof(g12));
}
static bool make12(ID3D12CommandQueue* queue, DXGI_FORMAT fmt) {
    memset(&g12, 0, sizeof(g12));
    D3D12_COMMAND_QUEUE_DESC qd = queue->GetDesc();
    if (qd.Type != D3D12_COMMAND_LIST_TYPE_DIRECT) return false;    // drawing needs a direct queue (a present queue is one)
    if (FAILED(queue->GetDevice(__uuidof(ID3D12Device), (void**)&g12.dev)) || !g12.dev) return false;
    g12.queue = queue; queue->AddRef();
    g12.format = fmt;
    D3D12_DESCRIPTOR_HEAP_DESC hd = {};
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV; hd.NumDescriptors = 1;
    if (FAILED(g12.dev->CreateDescriptorHeap(&hd, __uuidof(ID3D12DescriptorHeap), (void**)&g12.rtv_heap))) return false;
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; hd.NumDescriptors = SRV_SLOTS; hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (FAILED(g12.dev->CreateDescriptorHeap(&hd, __uuidof(ID3D12DescriptorHeap), (void**)&g12.srv_heap))) return false;
    g12.srv_step = g12.dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    for (int i = 0; i < FRAMES; ++i)
        if (FAILED(g12.dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, __uuidof(ID3D12CommandAllocator), (void**)&g12.alloc[i]))) return false;
    if (FAILED(g12.dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, g12.alloc[0], nullptr, __uuidof(ID3D12GraphicsCommandList), (void**)&g12.list))) return false;
    g12.list->Close();
    if (FAILED(g12.dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, __uuidof(ID3D12Fence), (void**)&g12.fence))) return false;
    g12.event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    return g12.event != nullptr;
}

bool init12(HWND window, ID3D12CommandQueue* queue, DXGI_FORMAT view_format) {
    if (g_ctx) return true;
    g_headless = false;
    if (!queue || !make_context()) return false;
    g_win32 = ImGui_ImplWin32_Init(window);
    if (g_win32 && make12(queue, view_format)) {
        ImGui_ImplDX12_InitInfo ii;
        ii.Device = g12.dev; ii.CommandQueue = g12.queue; ii.NumFramesInFlight = FRAMES;
        ii.RTVFormat = view_format; ii.DSVFormat = DXGI_FORMAT_UNKNOWN;
        ii.SrvDescriptorHeap = g12.srv_heap; ii.SrvDescriptorAllocFn = srv_alloc; ii.SrvDescriptorFreeFn = srv_free;
        g_dx12 = ImGui_ImplDX12_Init(&ii);
    }
    if (!g_dx12) { shutdown(); return false; }
    return true;
}
bool is12() { return g_ctx && g_dx12; }

bool render12(ID3D12Resource* bb) {
    ImDrawData* dd = g_ctx && g_dx12 ? ImGui::GetDrawData() : nullptr;
    if (!dd || !dd->Valid || dd->CmdListsCount == 0 || !bb) return false;
    const int f = g12.next;
    if (!wait12(g12.done_at[f], 1000)) return false;               // the GPU is that far behind: skip the menu this frame
    if (FAILED(g12.alloc[f]->Reset()) || FAILED(g12.list->Reset(g12.alloc[f], nullptr))) return false;
    D3D12_RENDER_TARGET_VIEW_DESC rd = {};
    rd.Format = g12.format; rd.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
    D3D12_CPU_DESCRIPTOR_HANDLE rtv = g12.rtv_heap->GetCPUDescriptorHandleForHeapStart();
    g12.dev->CreateRenderTargetView(bb, &rd, rtv);                // read when recorded: one view serves every frame
    D3D12_RESOURCE_BARRIER b = {};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = bb; b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT; b.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
    g12.list->ResourceBarrier(1, &b);
    g12.list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
    g12.list->SetDescriptorHeaps(1, &g12.srv_heap);
    ImGui_ImplDX12_RenderDrawData(dd, g12.list);                    // a new font texture is uploaded (and waited for) here
    b.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET; b.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
    g12.list->ResourceBarrier(1, &b);
    if (FAILED(g12.list->Close())) return false;
    ID3D12CommandList* l = g12.list;
    g12.queue->ExecuteCommandLists(1, &l);
    g12.queue->Signal(g12.fence, ++g12.fence_value);
    g12.done_at[f] = g12.fence_value;
    g12.next = (f + 1) % FRAMES;
    return true;
}

void shutdown() {
    if (!g_ctx) return;
    if (g_dx11) ImGui_ImplDX11_Shutdown();
    if (g_dx12) { if (g12.fence) wait12(g12.fence_value, 5000); ImGui_ImplDX12_Shutdown(); }
    if (g12.dev) release12();
    if (g_win32) ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext(g_ctx);
    g_ctx = nullptr; g_dx11 = g_dx12 = g_win32 = false;
}

void configure(float text_px, ColorMode mode, float nits) {
    if (!g_ctx) return;
    if (text_px < 10.0f) text_px = 10.0f;
    if (text_px > 64.0f) text_px = 64.0f;
    if (fabsf(text_px - g_px) > 0.01f) { g_px = text_px; apply_style(g_px); }
    if (mode != g_mode || (mode != CM_SDR && fabsf(nits - g_nits) > 0.5f)) {
        if (g_dx12 && !wait12(g12.fence_value, 1000)) return;   // DX12: only once the GPU is done with the old ones (else next frame)
        g_mode = mode; g_nits = nits;
        if (g_dx11) ImGui_ImplDX11_InvalidateDeviceObjects();     // the shaders are rebuilt on the next frame
        if (g_dx12) ImGui_ImplDX12_InvalidateDeviceObjects();
    }
}

LRESULT wndproc(HWND h, UINT m, WPARAM w, LPARAM l) { return g_ctx ? ImGui_ImplWin32_WndProcHandler(h, m, w, l) : 0; }

// ---------------------------------------------------------------- the window
static bool window(int cw, int ch, const Content& c) {
    const float em = ImGui::GetFontSize();
    ImGui::SetNextWindowPos(ImVec2(cw * 0.5f, ch * 0.5f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    float ww = 44.0f * em, wh = 36.0f * em;
    if (ww > cw * 0.92f) ww = cw * 0.92f;
    if (wh > ch * 0.86f) wh = ch * 0.86f;
    ImGui::SetNextWindowSize(ImVec2(ww, wh), ImGuiCond_Appearing);
    bool open = true;
    if (ImGui::Begin("Materia", &open, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings)) {
        if (c.header) c.header();
        if (ImGui::BeginTabBar("##pages", 0)) {
            const float foot = ImGui::GetTextLineHeightWithSpacing() * 2.0f + ImGui::GetStyle().ItemSpacing.y;
            for (int p = 0; p < c.pages; ++p) {
                if (!ImGui::BeginTabItem(c.page_name(p), nullptr, 0)) continue;
                if (ImGui::BeginChild("##page", ImVec2(0, -foot), 0, 0) && c.page) c.page(p);
                ImGui::EndChild();
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
        if (c.footer) c.footer();
    }
    ImGui::End();
    return open;
}

bool frame(int cw, int ch, int bw, int bh, const Content& c) {
    if (!g_ctx || g_headless || cw < 64 || ch < 64) return false;
    if (g_dx12) ImGui_ImplDX12_NewFrame(); else ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2((float)cw, (float)ch);
    io.DisplayFramebufferScale = ImVec2(bw / (float)cw, bh / (float)ch);   // a swap chain that is not the window's size
    ImGui::NewFrame();
    bool open = window(cw, ch, c);
    ImGui::Render();
    return open;
}

void render(ID3D11RenderTargetView* rtv) {
    ImDrawData* dd = g_ctx && !g_headless ? ImGui::GetDrawData() : nullptr;
    if (!dd || !dd->Valid || dd->CmdListsCount == 0) return;
    ID3D11DeviceContext* dc = nullptr; ID3D11Device* dev = nullptr;
    // Render into the given target, then put the game's targets back.
    ID3D11RenderTargetView* old[1] = { nullptr }; ID3D11DepthStencilView* oldz = nullptr;
    rtv->GetDevice(&dev);
    if (!dev) return;
    dev->GetImmediateContext(&dc);
    dev->Release();
    if (!dc) return;
    dc->OMGetRenderTargets(1, old, &oldz);
    dc->OMSetRenderTargets(1, &rtv, nullptr);
    ImGui_ImplDX11_RenderDrawData(dd);
    dc->OMSetRenderTargets(1, old, oldz);
    if (old[0]) old[0]->Release();
    if (oldz) oldz->Release();
    dc->Release();
}

// ---------------------------------------------------------------- headless (tests)
bool init_headless(float px) {
    if (g_ctx) return true;
    g_headless = true; g_px = px;
    if (!make_context()) return false;
    ImGuiIO& io = ImGui::GetIO();
    io.Fonts->Build();
    return true;
}
int frame_headless(int w, int h, const Content& c) {
    if (!g_ctx || !g_headless) return -1;
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2((float)w, (float)h);
    io.DeltaTime = 1.0f / 60.0f;
    ImGui::NewFrame();
    window(w, h, c);
    ImGui::Render();
    ImDrawData* dd = ImGui::GetDrawData();
    return dd ? dd->TotalVtxCount : 0;
}
void shutdown_headless() {
    if (g_ctx && g_headless) { ImGui::DestroyContext(g_ctx); g_ctx = nullptr; g_headless = false; }
}

}   // namespace mgui
