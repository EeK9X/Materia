// Materia's own in-game menu on the game's DX11 or DX12 swap chain: Dear ImGui (third_party/imgui, unmodified), its look,
// and the drawing. Nothing here hooks anything; overlay.rs calls it from the game's Present.
//
// Dear ImGui is built under the namespace MGui (-DImGui=MGui), so it never meets ReShade's in reshade.cpp. The DX11 and
// DX12 backends get D3DCompile from here (the compiler DLL is loaded when the menu first opens, and the pixel shader gets
// the output's color math), and the DX12 one CreateDXGIFactory1 (the system's dxgi.dll, never a proxy, and no import).
#include <windows.h>
#include <d3d11.h>
#include <d3d12.h>
#include <dxgi.h>
#include <d3dcompiler.h>
#include <dwmapi.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_dx12.h"
#include "rows.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

// The Win32 backend links these three for a transparent-window helper that is never called here. Stubs keep dwmapi.dll
// out of the loader's imports.
extern "C" {
HRESULT WINAPI DwmIsCompositionEnabled(WINBOOL*) { return E_NOTIMPL; }
HRESULT WINAPI DwmGetColorizationColor(DWORD*, WINBOOL*) { return E_NOTIMPL; }
HRESULT WINAPI DwmEnableBlurBehindWindow(HWND, const DWM_BLURBEHIND*) { return E_NOTIMPL; }
}

// The DX12 backend has two small arrays; the rest of Dear ImGui uses malloc. These keep libstdc++ out of the DLL.
void* operator new[](size_t size) { return malloc(size); }
void operator delete[](void* memory) noexcept { free(memory); }

enum ColorMode { SDR, SCRGB, HDR10 };  // swap chain: 8 bit, FP16 linear (scRGB), 10 bit PQ (HDR10); also in overlay.rs

static ImGuiContext* g_ctx;
static bool g_win32, g_dx11, g_dx12;
static float g_px = 14.0f, g_nits = 203.0f;
static int g_mode = SDR;

template <class T> static void release(T*& object) {
    if (object) object->Release();
    object = nullptr;
}

// ---------------------------------------------------------------- what the backends load
static void* system_function(const wchar_t* dll, const char* name) {
    wchar_t path[MAX_PATH];
    UINT n = GetSystemDirectoryW(path, MAX_PATH);
    if (!n || n + 1 + wcslen(dll) >= MAX_PATH) return nullptr;
    wcscat(path, L"\\");
    wcscat(path, dll);
    HMODULE module = LoadLibraryW(path);
    return module ? (void*)GetProcAddress(module, name) : nullptr;
}

// The backend's pixel shader with the output's color math: the palette is sRGB; scRGB wants linear at the white level,
// HDR10 wants BT.2020 PQ. Blending then happens on the encoded value, which is fine for flat UI colors. Returns the
// length, 0 when the shader isn't the expected one.
static size_t shader_for_output(const char* source, size_t length, char* out, size_t size) {
    static const char MAIN[] = "float4 main(PS_INPUT input)", RETURN[] = "return out_col;";
    static const char LINEAR[] = "float3 lin(float3 c){ return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4); }\n";
    if (length + 2048 > size) return 0;
    memcpy(out, source, length);
    out[length] = 0;
    char* at = strstr(out, MAIN);
    char* ret = strstr(out, RETURN);
    if (!at || !ret || ret < at) return 0;
    char math[1024];
    if (g_mode == SCRGB)
        snprintf(math, sizeof(math), "%sfloat3 outc(float3 c){ return lin(c) * %.6f; }\n", LINEAR, g_nits / 80.0);
    else
        snprintf(math, sizeof(math),
                 "%sfloat3 outc(float3 c){\n"
                 "  float3 l = lin(c);\n"
                 "  float3 b = float3(0.627404 * l.r + 0.329283 * l.g + 0.043313 * l.b,\n"
                 "                    0.069097 * l.r + 0.919540 * l.g + 0.011362 * l.b,\n"
                 "                    0.016391 * l.r + 0.088013 * l.g + 0.895595 * l.b);\n"
                 "  float3 p = pow(saturate(b * %.8f), 0.1593017578125);\n"
                 "  return pow((0.8359375 + 18.8515625 * p) / (1.0 + 18.6875 * p), 78.84375);\n"
                 "}\n", LINEAR, g_nits / 10000.0);
    int n = snprintf(out, size, "%.*s%s%.*sout_col.rgb = outc(out_col.rgb); %s", (int)(at - out), source, math,
                     (int)(ret - at), source + (at - out), source + (ret - out));
    return n > 0 && (size_t)n < size ? (size_t)n : 0;
}

extern "C" HRESULT WINAPI Materia_D3DCompile(LPCVOID source, SIZE_T length, LPCSTR name, const D3D_SHADER_MACRO* defines,
                                             ID3DInclude* include, LPCSTR entry, LPCSTR target, UINT flags1, UINT flags2,
                                             ID3DBlob** code, ID3DBlob** errors) {
    static decltype(&D3DCompile) compile;
    if (!compile) compile = (decltype(&D3DCompile))system_function(L"d3dcompiler_47.dll", "D3DCompile");
    if (!compile) return E_FAIL;
    char changed[8192];
    if (g_mode != SDR && target && !strncmp(target, "ps_", 3)) {
        size_t n = shader_for_output((const char*)source, strnlen((const char*)source, length), changed, sizeof(changed));
        if (n) { source = changed; length = n; }
    }
    return compile(source, length, name, defines, include, entry, target, flags1, flags2, code, errors);
}

extern "C" HRESULT WINAPI Materia_CreateDXGIFactory1(REFIID iid, void** out) {
    static decltype(&CreateDXGIFactory1) create;
    if (!create) create = (decltype(&CreateDXGIFactory1))system_function(L"dxgi.dll", "CreateDXGIFactory1");
    if (out) *out = nullptr;
    return create ? create(iid, out) : E_FAIL;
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
    st.ScaleAllSizes(px / 14.0f);  // paddings and rounding follow the text size
    st.FontSizeBase = px;          // 14 px at 100%
}

static void load_font() {
    ImGuiIO& io = ImGui::GetIO();
    wchar_t path[MAX_PATH];
    char utf8[MAX_PATH * 3];
    UINT n = GetWindowsDirectoryW(path, MAX_PATH);
    if (n && n + 20 < MAX_PATH) {
        wcscat(path, L"\\Fonts\\segoeui.ttf");  // Materia's own font; Dear ImGui can't read the variable one
        if (GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES &&
            WideCharToMultiByte(CP_UTF8, 0, path, -1, utf8, sizeof(utf8), nullptr, nullptr) > 0 &&
            io.Fonts->AddFontFromFileTTF(utf8, 0.0f)) return;
    }
    io.Fonts->AddFontDefault();
}

static bool make_context(HWND window) {
    IMGUI_CHECKVERSION();
    g_ctx = ImGui::CreateContext();
    if (!g_ctx) return false;
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;   // nothing is written next to the game
    io.LogFilename = nullptr;
    io.MouseDrawCursor = true;  // the game hides the system cursor; the menu draws its own
    load_font();
    apply_style(g_px);
    g_win32 = ImGui_ImplWin32_Init(window);
    return g_win32;
}

// ---------------------------------------------------------------- DX12: the menu's own command list, on the game's queue
// The menu records one command list a frame into the back buffer (PRESENT -> RENDER_TARGET -> PRESENT) and runs it on the
// queue the swap chain presents from, just before Present. FRAMES contexts take turns; before one is used again, its last
// run must be done on the GPU (that also keeps the backend's per-frame vertex buffers safe: it gets NumFramesInFlight =
// FRAMES). No back buffer is held between frames, so the game's ResizeBuffers is never blocked by the menu.
static const int FRAMES = 3, SRV_SLOTS = 64;
static struct Dx12 {
    ID3D12Device* dev; ID3D12CommandQueue* queue;
    ID3D12DescriptorHeap* rtv_heap; ID3D12DescriptorHeap* srv_heap;
    ID3D12CommandAllocator* alloc[FRAMES]; UINT64 done_at[FRAMES];
    ID3D12GraphicsCommandList* list; ID3D12Fence* fence; HANDLE event; UINT64 fence_value; int next;
    DXGI_FORMAT format; UINT srv_step; bool srv_used[SRV_SLOTS];
} g12;

// Waits until the fence has reached v. False: not within ms.
extern "C" int materia_gui_wait_fence(ID3D12Fence* fence, HANDLE event, UINT64 v, DWORD ms) {
    if (!v || fence->GetCompletedValue() >= v) return true;
    if (FAILED(fence->SetEventOnCompletion(v, event))) return false;
    const ULONGLONG end = GetTickCount64() + ms;
    for (;;) {  // an earlier wait that ran out still signals the event later
        ULONGLONG now = GetTickCount64();
        bool signaled = WaitForSingleObject(event, now < end ? (DWORD)(end - now) : 0) == WAIT_OBJECT_0;
        if (fence->GetCompletedValue() >= v) return true;
        if (!signaled) return false;
    }
}
static bool wait12(UINT64 v, DWORD ms) { return !g12.fence || materia_gui_wait_fence(g12.fence, g12.event, v, ms); }

static void srv_alloc(ImGui_ImplDX12_InitInfo*, D3D12_CPU_DESCRIPTOR_HANDLE* cpu, D3D12_GPU_DESCRIPTOR_HANDLE* gpu) {
    int i = 0;
    while (i < SRV_SLOTS - 1 && g12.srv_used[i]) ++i;  // the menu has one texture (its font): there is always room
    g12.srv_used[i] = true;
    cpu->ptr = g12.srv_heap->GetCPUDescriptorHandleForHeapStart().ptr + (SIZE_T)i * g12.srv_step;
    gpu->ptr = g12.srv_heap->GetGPUDescriptorHandleForHeapStart().ptr + (UINT64)i * g12.srv_step;
}
static void srv_free(ImGui_ImplDX12_InitInfo*, D3D12_CPU_DESCRIPTOR_HANDLE cpu, D3D12_GPU_DESCRIPTOR_HANDLE) {
    SIZE_T i = (cpu.ptr - g12.srv_heap->GetCPUDescriptorHandleForHeapStart().ptr) / g12.srv_step;
    if (i < (SIZE_T)SRV_SLOTS) g12.srv_used[i] = false;
}
static void release12() {
    for (ID3D12CommandAllocator*& a : g12.alloc) release(a);
    release(g12.list);
    release(g12.fence);
    if (g12.event) CloseHandle(g12.event);
    release(g12.rtv_heap);
    release(g12.srv_heap);
    release(g12.queue);
    release(g12.dev);
    memset(&g12, 0, sizeof(g12));
}
static bool make12(ID3D12CommandQueue* queue, DXGI_FORMAT format) {
    if (queue->GetDesc().Type != D3D12_COMMAND_LIST_TYPE_DIRECT) return false;  // drawing needs a direct queue (a present queue is one)
    if (FAILED(queue->GetDevice(IID_PPV_ARGS(&g12.dev)))) return false;
    g12.queue = queue;
    queue->AddRef();
    g12.format = format;
    D3D12_DESCRIPTOR_HEAP_DESC hd = {};
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV; hd.NumDescriptors = 1;
    if (FAILED(g12.dev->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&g12.rtv_heap)))) return false;
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; hd.NumDescriptors = SRV_SLOTS; hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (FAILED(g12.dev->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&g12.srv_heap)))) return false;
    g12.srv_step = g12.dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    for (ID3D12CommandAllocator*& a : g12.alloc)
        if (FAILED(g12.dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&a)))) return false;
    if (FAILED(g12.dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, g12.alloc[0], nullptr, IID_PPV_ARGS(&g12.list)))) return false;
    g12.list->Close();
    if (FAILED(g12.dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&g12.fence)))) return false;
    g12.event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    return g12.event != nullptr;
}

// ---------------------------------------------------------------- the window
static bool draw_window(int cw, int ch, const View& v, Changes& out) {
    const float em = ImGui::GetFontSize();
    ImGui::SetNextWindowPos(ImVec2(cw * 0.5f, ch * 0.5f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(fminf(44.0f * em, cw * 0.92f), fminf(36.0f * em, ch * 0.86f)), ImGuiCond_Appearing);
    bool open = true;
    if (ImGui::Begin("Materia", &open, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings)) {
        draw_header(v);
        if (ImGui::BeginTabBar("##pages", 0)) {
            const float foot = ImGui::GetTextLineHeightWithSpacing() * 2.0f + ImGui::GetStyle().ItemSpacing.y;
            for (int p = 0; p < v.page_count; ++p) {
                if (!ImGui::BeginTabItem(v.pages[p].name, nullptr, 0)) continue;
                if (ImGui::BeginChild("##page", ImVec2(0, -foot), 0, 0)) draw_page(v.pages[p], out);
                ImGui::EndChild();
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
        draw_footer(v);
    }
    ImGui::End();
    return open;
}

// ---------------------------------------------------------------- called from Rust (gui.rs)
extern "C" {

// Ends Dear ImGui. DX12: waits for the menu's own work on the GPU first.
void materia_gui_stop() {
    if (!g_ctx) return;
    if (g_dx11) ImGui_ImplDX11_Shutdown();
    if (g_dx12) { wait12(g12.fence_value, 5000); ImGui_ImplDX12_Shutdown(); }
    release12();
    if (g_win32) ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext(g_ctx);
    g_ctx = nullptr;
    g_dx11 = g_dx12 = g_win32 = false;
}

// The two starts return 0 when it didn't work; nothing is left behind then.
int materia_gui_start11(HWND window, ID3D11Device* dev, ID3D11DeviceContext* ctx) {
    g_dx11 = make_context(window) && ImGui_ImplDX11_Init(dev, ctx);
    if (!g_dx11) materia_gui_stop();
    return g_dx11;
}
// The queue the swap chain presents from: the menu's work goes there, before Present. `format`: of the view it draws through.
int materia_gui_start12(HWND window, ID3D12CommandQueue* queue, DXGI_FORMAT format) {
    if (make_context(window) && make12(queue, format)) {
        ImGui_ImplDX12_InitInfo info;
        info.Device = g12.dev; info.CommandQueue = g12.queue; info.NumFramesInFlight = FRAMES;
        info.RTVFormat = format; info.DSVFormat = DXGI_FORMAT_UNKNOWN;
        info.SrvDescriptorHeap = g12.srv_heap; info.SrvDescriptorAllocFn = srv_alloc; info.SrvDescriptorFreeFn = srv_free;
        g_dx12 = ImGui_ImplDX12_Init(&info);
    }
    if (!g_dx12) materia_gui_stop();
    return g_dx12;
}

// Text height in pixels, the output's color mode and the white level for it. Cheap when nothing changed.
void materia_gui_configure(float text_px, int mode, float white_nits) {
    if (!g_ctx) return;
    if (fabsf(text_px - g_px) > 0.01f) apply_style(g_px = text_px);
    if (mode != g_mode || (mode != SDR && fabsf(white_nits - g_nits) > 0.5f)) {
        if (g_dx12 && !wait12(g12.fence_value, 1000)) return;  // only once the GPU is done with the old shaders (else next frame)
        g_mode = mode;
        g_nits = white_nits;
        if (g_dx11) ImGui_ImplDX11_InvalidateDeviceObjects();  // the shaders are rebuilt on the next frame
        if (g_dx12) ImGui_ImplDX12_InvalidateDeviceObjects();
    }
}

void materia_gui_message(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (g_ctx) ImGui_ImplWin32_WndProcHandler(h, m, w, l);
}

// One frame up to the draw lists: c = the window's size, b = the swap chain's. 0: closed with its [x].
int materia_gui_frame(int cw, int ch, int bw, int bh, const View* view, Changes* out) {
    if (!g_ctx) return 1;
    if (g_dx12) ImGui_ImplDX12_NewFrame(); else ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2((float)cw, (float)ch);
    io.DisplayFramebufferScale = ImVec2(bw / (float)cw, bh / (float)ch);  // a swap chain that is not the window's size
    ImGui::NewFrame();
    bool open = draw_window(cw, ch, *view, *out);
    ImGui::Render();
    return open;
}

// Draws the last frame into the given target, then puts the game's targets back.
void materia_gui_render11(ID3D11DeviceContext* dc, ID3D11RenderTargetView* rtv) {
    ImDrawData* dd = g_ctx && g_dx11 ? ImGui::GetDrawData() : nullptr;
    if (!dd || !dd->Valid || dd->CmdListsCount == 0) return;
    ID3D11RenderTargetView* old = nullptr;
    ID3D11DepthStencilView* old_depth = nullptr;
    dc->OMGetRenderTargets(1, &old, &old_depth);
    dc->OMSetRenderTargets(1, &rtv, nullptr);
    ImGui_ImplDX11_RenderDrawData(dd);
    dc->OMSetRenderTargets(1, &old, old_depth);
    release(old);
    release(old_depth);
}

// Draws the last frame into a back buffer in the PRESENT state and leaves it there. 0: not drawn.
int materia_gui_render12(ID3D12Resource* back_buffer) {
    ImDrawData* dd = g_ctx && g_dx12 ? ImGui::GetDrawData() : nullptr;
    if (!dd || !dd->Valid || dd->CmdListsCount == 0) return 0;
    const int f = g12.next;
    if (!wait12(g12.done_at[f], 1000)) return 0;  // the GPU is that far behind: skip the menu this frame
    if (FAILED(g12.alloc[f]->Reset()) || FAILED(g12.list->Reset(g12.alloc[f], nullptr))) return 0;
    D3D12_RENDER_TARGET_VIEW_DESC rd = {};
    rd.Format = g12.format; rd.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
    D3D12_CPU_DESCRIPTOR_HANDLE rtv = g12.rtv_heap->GetCPUDescriptorHandleForHeapStart();
    g12.dev->CreateRenderTargetView(back_buffer, &rd, rtv);  // read when recorded: one view serves every frame
    D3D12_RESOURCE_BARRIER b = {};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = back_buffer; b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT; b.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
    g12.list->ResourceBarrier(1, &b);
    g12.list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
    g12.list->SetDescriptorHeaps(1, &g12.srv_heap);
    ImGui_ImplDX12_RenderDrawData(dd, g12.list);  // a new font texture is uploaded (and waited for) here
    b.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET; b.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
    g12.list->ResourceBarrier(1, &b);
    if (FAILED(g12.list->Close())) return 0;
    ID3D12CommandList* list = g12.list;
    g12.queue->ExecuteCommandLists(1, &list);
    g12.queue->Signal(g12.fence, ++g12.fence_value);
    g12.done_at[f] = g12.fence_value;
    g12.next = (f + 1) % FRAMES;
    return 1;
}

}
