// ff7r_loader.cpp -- FINAL FANTASY VII REMAKE INTERGRADE all-in-one loader (version.dll proxy)
//
// History
//   v2.0  replaces FFVIIHook with our own loader for every game build
//         and the v1.3 CVar proxy; every game address found by byte signature.
//   v2.1  switchable graphics stack ([Stack] Mode); the game's command line is
//         rewritten through its GetCommandLineW import.
//   v3.0  audit release:
//         - KeepIniResolution now matches the engine's own rule: the game's
//           settings code (ECVF_SetByCode) is blocked only while r.SetRes holds
//           a value that came from an ini file. v2.x compared the NEW value and
//           so blocked the in-game resolution menu entirely.
//         - all hooks enabled in one MH_ApplyQueued pass
//         - game profiles (exe name, file names, signatures, struct offsets) so
//           FFVII Rebirth / later games are a new table, not a new loader
//         - layered CVar files: stack file (or ff7_cvars.txt) + ff7_cvars_user.txt,
//           UTF-8 BOM / UTF-16 files and inline comments accepted
//         - stack Auto detects Luma by its .addon file, not by dxgi.dll
//         - optional process priority and V-Cache CCD affinity (dual-CCD X3D)
//         - exit guard only tracks the real game window (class UnrealWindow)
//         - usefullscreen.txt looked up next to the DLL and in the game root
//         - d3d12.dll next to scskiller.ini / scskiller.cfg is SCSKiller's recorder, not Async
//           Shader Compile: it is labeled as such and never forces DX12
//         - the log moves to %LOCALAPPDATA%\FF7R Loader when the game folder is
//           read-only (Epic's default Program Files install)
//         - FF7R Configurator.exe replaces the v2.1 .bat/.ps1 stack switcher
//   v3.1  DLSS 5: renodx-dlss5.addon64 is logged as DLSS 5, no longer as RenoDX HDR
//         (RenoDX means renodx-ff7*); warnings for DLSS 5 without Luma or
//         nvngx_dlssnr.dll, DLSS 5 in the DX12 stack, and OptiScaler; RenoDX line
//         reports Streamline and nvngx_dlssnr.dll (its DLAA / FG / Neural Rendering)
//   v3.2  RenoDX (DLAA, Frame Generation, Neural Rendering) support in the configurator:
//         NVIDIA DLLs shared by both modes, Luma's ReShade copied for RenoDX
//   v3.3  SCSKiller: "Record alongside" (d3d12.scskiller-next.dll) is logged
//   v3.4  configurator: shader cache button sets 100 GB (SCSKiller's default) instead of unlimited
//   v3.5  [FOV]: gameplay field of view (cutscenes untouched) with in-game hotkeys, saved to the ini
//         one DLL for two names: Materia installs it as xinput1_3.dll (a compatibility setting on the
//         exe makes Windows preload System32 version.dll, so a version.dll proxy never ran)
//   v3.6  Materia window in the ReShade overlay (Home): render scale, frame cap, FOV and the other live
//         settings change in game and are saved for Materia (ff7r_loader.ini, ff7_cvars_*.txt)
//         [FOV] KeyRecommended (F10) switches to [FOV] Recommended (90) and back to your own value
//   v3.7  render scale guard: r.ScreenPercentage pinned to 100 with a fixed scale (the game writes it too, and it
//         multiplies with the dynamic resolution fraction); changes logged and set back; window shows the scale.
//         F9 resets the FOV to the game's instead of toggling; SCSKiller 1.4.7 recorder (scskiller.cfg) recognized
//   v3.9  game updates: every patch point is checked before use (function start per the game's function table,
//         section, CVar vtable slot, cutscene camera calls the camera function, not already hooked by another mod)
//         and cross-checked by fallback signatures (relaxed prologues, in-function anchors, cross-references); on a
//         build not listed here a disagreement turns the feature off. [Advanced] Fallbacks=1 (experimental, off by
//         default) lets a fallback stand in for a primary that finds nothing. Safe mode: on an unlisted build, the
//         start after one the game did not survive runs without game features. "summary:" log line for Materia.
//
// What it does at startup (DllMain of the game process, before WinMain):
//   * Signatures: one pass over .text finds every function/global it needs.
//     A signature that is missing or ambiguous disables only its own feature;
//     fallback signatures cross-check every result and, with [Advanced] Fallbacks=1,
//     stand in for a primary that a game update broke.
//   * Engine features (they replace FFVIIHook's; its usefullscreen.txt is still read):
//       DevConsole          construct a UConsole (GEngine->ConsoleClass) and store
//                           it in UGameViewportClient->ViewportConsole when the
//                           viewport initializes
//       ConsoleBlocksInput  game input handlers return early while the console is open
//       LooseFiles          loose files (Engine.ini etc.) beat pak contents
//       KeepIniResolution   an r.SetRes from Engine.ini survives the game's settings code
//       MaxFPSIniPriority   the game's t.MaxFPS writer uses ECVF_SetByScalability
//                           (lowest real priority) instead of "current priority",
//                           so Engine.ini / ff7_cvars values win over the menu
//       ExclusiveFullscreen the window-mode suffix "wf" becomes "f"
//   * FOV: gameplay cameras widened (tangent scale from the game's 55), cutscene
//     cameras kept; in game F7 / F8 change it, F9 switches to the game's FOV,
//     F10 to the recommended 90 (keys set in [FOV]).
//   * Graphics stack: -dx11 / -dx12 forced through the GetCommandLineW import.
//   * CVar payload: applied at ECVF_SetByConsole with readback, re-asserted for 20 s.
//   * Exit guard: force-terminates a quit that stalls after the game window closes.
//
// Build (MinGW-w64 GCC 13-win32): bash build.sh [outdir] [test]   (loader, test harness and configurator)
//   x86_64-w64-mingw32-gcc -O2 -c minhook/buffer.c minhook/hook.c minhook/trampoline.c minhook/hde/hde64.c
//   x86_64-w64-mingw32-g++ -O2 -shared -s -static -static-libgcc -static-libstdc++
//     -o version.dll ff7r_loader.cpp buffer.o hook.o trampoline.o hde64.o version.def -luser32
//   Offline test harness: add -DFF7R_TEST, build an .exe, run under Wine with the game EXE as argument.

#define __USE_MINGW_ANSI_STDIO 0
#include <windows.h>
#include <cstdio>
#include <cstdarg>
#include <cstring>
#include <cstdlib>
#include <cwchar>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>
#include <dxgi1_6.h>
#include <d3d11.h>
#include "minhook/MinHook.h"
#include "materia_options.h"
#include "materia_gui.h"
// ReShade 6.8 add-on API and its Dear ImGui 1.92.5 function table (in-game Materia window). Vendored, see reshade/.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wignored-qualifiers"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wattributes"
#pragma GCC diagnostic ignored "-Wcast-function-type"
#define ImTextureID ImU64
#include "reshade/imgui.h"
#include "reshade/reshade.hpp"
#pragma GCC diagnostic pop

#define LOADER_VERSION "3.9"

// --- engine ABI (UE4.18, SQEX fork; same for every Remake build on PC) ---
static const unsigned VTBL_FIND         = 0x90;        // IConsoleManager::FindConsoleVariable
static const unsigned VTBL_SET          = 0x60;        // IConsoleVariable::Set
static const unsigned VTBL_GETINT       = 0x68;        // IConsoleVariable::GetInt   -> eax
static const unsigned VTBL_GETFLOAT     = 0x70;        // IConsoleVariable::GetFloat -> xmm0
static const unsigned ECVF_SetByMask        = 0xFF000000;
static const unsigned ECVF_SetByScalability = 0x01000000;
static const unsigned ECVF_SetByCode        = 0x08000000;
static const unsigned ECVF_SetByConsole     = 0x09000000;

static const int MANAGER_POLL_MS   = 100;
static const int MANAGER_POLL_MAX  = 6000;   // ~10 min
static const int REGISTRY_POLL_MS  = 100;
static const int REGISTRY_POLL_MAX = 1200;   // ~2 min

static const int GUARD_WATCH_MS      = 750;
static const int GUARD_GRACE_STEP_MS = 500;

static const int MAX_ENTRIES = 512;

// --- export forwarding ---
//   The same DLL works as version.dll or xinput1_3.dll: it forwards the exports
//   of the real System32 DLL with its own file name. Materia installs it as
//   xinput1_3.dll, because a Windows compatibility setting on the game exe
//   (e.g. "Disable fullscreen optimizations") makes the shim engine load
//   System32\version.dll before the game, and a version.dll proxy then never
//   loads (the shim DLLs import version.dll, not XInput).
extern "C" void safe_stub(void);

extern "C" {
void* real_GetFileVersionInfoA = (void*)&safe_stub;
void* real_GetFileVersionInfoByHandle = (void*)&safe_stub;
void* real_GetFileVersionInfoExA = (void*)&safe_stub;
void* real_GetFileVersionInfoExW = (void*)&safe_stub;
void* real_GetFileVersionInfoSizeA = (void*)&safe_stub;
void* real_GetFileVersionInfoSizeExA = (void*)&safe_stub;
void* real_GetFileVersionInfoSizeExW = (void*)&safe_stub;
void* real_GetFileVersionInfoSizeW = (void*)&safe_stub;
void* real_GetFileVersionInfoW = (void*)&safe_stub;
void* real_VerFindFileA = (void*)&safe_stub;
void* real_VerFindFileW = (void*)&safe_stub;
void* real_VerInstallFileA = (void*)&safe_stub;
void* real_VerInstallFileW = (void*)&safe_stub;
void* real_VerLanguageNameA = (void*)&safe_stub;
void* real_VerLanguageNameW = (void*)&safe_stub;
void* real_VerQueryValueA = (void*)&safe_stub;
void* real_VerQueryValueW = (void*)&safe_stub;
void* real_XInputGetState = (void*)&safe_stub;
void* real_XInputSetState = (void*)&safe_stub;
void* real_XInputGetCapabilities = (void*)&safe_stub;
void* real_XInputEnable = (void*)&safe_stub;
void* real_XInputGetDSoundAudioDeviceGuids = (void*)&safe_stub;
void* real_XInputGetBatteryInformation = (void*)&safe_stub;
void* real_XInputGetKeystroke = (void*)&safe_stub;
void* real_XInputGetStateEx = (void*)&safe_stub;
void* real_XInputWaitForGuideButton = (void*)&safe_stub;
void* real_XInputCancelGuideButtonWait = (void*)&safe_stub;
void* real_XInputPowerOffController = (void*)&safe_stub;
}

struct Fwd { const char* name; WORD ordinal; void** slot; };
static Fwd g_fwd_version[] = {
    { "GetFileVersionInfoA", 0, &real_GetFileVersionInfoA },
    { "GetFileVersionInfoByHandle", 0, &real_GetFileVersionInfoByHandle },
    { "GetFileVersionInfoExA", 0, &real_GetFileVersionInfoExA },
    { "GetFileVersionInfoExW", 0, &real_GetFileVersionInfoExW },
    { "GetFileVersionInfoSizeA", 0, &real_GetFileVersionInfoSizeA },
    { "GetFileVersionInfoSizeExA", 0, &real_GetFileVersionInfoSizeExA },
    { "GetFileVersionInfoSizeExW", 0, &real_GetFileVersionInfoSizeExW },
    { "GetFileVersionInfoSizeW", 0, &real_GetFileVersionInfoSizeW },
    { "GetFileVersionInfoW", 0, &real_GetFileVersionInfoW },
    { "VerFindFileA", 0, &real_VerFindFileA },
    { "VerFindFileW", 0, &real_VerFindFileW },
    { "VerInstallFileA", 0, &real_VerInstallFileA },
    { "VerInstallFileW", 0, &real_VerInstallFileW },
    { "VerLanguageNameA", 0, &real_VerLanguageNameA },
    { "VerLanguageNameW", 0, &real_VerLanguageNameW },
    { "VerQueryValueA", 0, &real_VerQueryValueA },
    { "VerQueryValueW", 0, &real_VerQueryValueW },
};
static Fwd g_fwd_xinput[] = {
    { "XInputGetState", 2, &real_XInputGetState },
    { "XInputSetState", 3, &real_XInputSetState },
    { "XInputGetCapabilities", 4, &real_XInputGetCapabilities },
    { "XInputEnable", 5, &real_XInputEnable },
    { "XInputGetDSoundAudioDeviceGuids", 6, &real_XInputGetDSoundAudioDeviceGuids },
    { "XInputGetBatteryInformation", 7, &real_XInputGetBatteryInformation },
    { "XInputGetKeystroke", 8, &real_XInputGetKeystroke },
    { nullptr, 100, &real_XInputGetStateEx },
    { nullptr, 101, &real_XInputWaitForGuideButton },
    { nullptr, 102, &real_XInputCancelGuideButtonWait },
    { nullptr, 103, &real_XInputPowerOffController },
};
struct ProxyDll { const wchar_t* name; Fwd* fwd; int count; };
static const ProxyDll PROXIES[] = {
    { L"version.dll",   g_fwd_version, (int)(sizeof(g_fwd_version)/sizeof(g_fwd_version[0])) },
    { L"xinput1_3.dll", g_fwd_xinput,  (int)(sizeof(g_fwd_xinput)/sizeof(g_fwd_xinput[0])) },
};

asm(R"ASM(
    .text
    .balign 16
    .globl safe_stub
safe_stub:
    xorl %eax, %eax
    ret
    .balign 16
    .globl thunk_GetFileVersionInfoA
thunk_GetFileVersionInfoA:
    jmp *real_GetFileVersionInfoA(%rip)
    .balign 16
    .globl thunk_GetFileVersionInfoByHandle
thunk_GetFileVersionInfoByHandle:
    jmp *real_GetFileVersionInfoByHandle(%rip)
    .balign 16
    .globl thunk_GetFileVersionInfoExA
thunk_GetFileVersionInfoExA:
    jmp *real_GetFileVersionInfoExA(%rip)
    .balign 16
    .globl thunk_GetFileVersionInfoExW
thunk_GetFileVersionInfoExW:
    jmp *real_GetFileVersionInfoExW(%rip)
    .balign 16
    .globl thunk_GetFileVersionInfoSizeA
thunk_GetFileVersionInfoSizeA:
    jmp *real_GetFileVersionInfoSizeA(%rip)
    .balign 16
    .globl thunk_GetFileVersionInfoSizeExA
thunk_GetFileVersionInfoSizeExA:
    jmp *real_GetFileVersionInfoSizeExA(%rip)
    .balign 16
    .globl thunk_GetFileVersionInfoSizeExW
thunk_GetFileVersionInfoSizeExW:
    jmp *real_GetFileVersionInfoSizeExW(%rip)
    .balign 16
    .globl thunk_GetFileVersionInfoSizeW
thunk_GetFileVersionInfoSizeW:
    jmp *real_GetFileVersionInfoSizeW(%rip)
    .balign 16
    .globl thunk_GetFileVersionInfoW
thunk_GetFileVersionInfoW:
    jmp *real_GetFileVersionInfoW(%rip)
    .balign 16
    .globl thunk_VerFindFileA
thunk_VerFindFileA:
    jmp *real_VerFindFileA(%rip)
    .balign 16
    .globl thunk_VerFindFileW
thunk_VerFindFileW:
    jmp *real_VerFindFileW(%rip)
    .balign 16
    .globl thunk_VerInstallFileA
thunk_VerInstallFileA:
    jmp *real_VerInstallFileA(%rip)
    .balign 16
    .globl thunk_VerInstallFileW
thunk_VerInstallFileW:
    jmp *real_VerInstallFileW(%rip)
    .balign 16
    .globl thunk_VerLanguageNameA
thunk_VerLanguageNameA:
    jmp *real_VerLanguageNameA(%rip)
    .balign 16
    .globl thunk_VerLanguageNameW
thunk_VerLanguageNameW:
    jmp *real_VerLanguageNameW(%rip)
    .balign 16
    .globl thunk_VerQueryValueA
thunk_VerQueryValueA:
    jmp *real_VerQueryValueA(%rip)
    .balign 16
    .globl thunk_VerQueryValueW
thunk_VerQueryValueW:
    jmp *real_VerQueryValueW(%rip)
    .balign 16
    .globl thunk_XInputGetState
thunk_XInputGetState:
    jmp *real_XInputGetState(%rip)
    .balign 16
    .globl thunk_XInputSetState
thunk_XInputSetState:
    jmp *real_XInputSetState(%rip)
    .balign 16
    .globl thunk_XInputGetCapabilities
thunk_XInputGetCapabilities:
    jmp *real_XInputGetCapabilities(%rip)
    .balign 16
    .globl thunk_XInputEnable
thunk_XInputEnable:
    jmp *real_XInputEnable(%rip)
    .balign 16
    .globl thunk_XInputGetDSoundAudioDeviceGuids
thunk_XInputGetDSoundAudioDeviceGuids:
    jmp *real_XInputGetDSoundAudioDeviceGuids(%rip)
    .balign 16
    .globl thunk_XInputGetBatteryInformation
thunk_XInputGetBatteryInformation:
    jmp *real_XInputGetBatteryInformation(%rip)
    .balign 16
    .globl thunk_XInputGetKeystroke
thunk_XInputGetKeystroke:
    jmp *real_XInputGetKeystroke(%rip)
    .balign 16
    .globl thunk_XInputGetStateEx
thunk_XInputGetStateEx:
    jmp *real_XInputGetStateEx(%rip)
    .balign 16
    .globl thunk_XInputWaitForGuideButton
thunk_XInputWaitForGuideButton:
    jmp *real_XInputWaitForGuideButton(%rip)
    .balign 16
    .globl thunk_XInputCancelGuideButtonWait
thunk_XInputCancelGuideButtonWait:
    jmp *real_XInputCancelGuideButtonWait(%rip)
    .balign 16
    .globl thunk_XInputPowerOffController
thunk_XInputPowerOffController:
    jmp *real_XInputPowerOffController(%rip)
)ASM");

// --- logging: raw Win32 file I/O, safe from DllMain and from any thread ---
static CRITICAL_SECTION g_logcs;
static wchar_t g_logpath[MAX_PATH] = L"";

static void log_raw(const char* line, int n) {
    if (!g_logpath[0]) return;
    HANDLE h = CreateFileW(g_logpath, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD wr = 0;
    WriteFile(h, line, (DWORD)n, &wr, nullptr);
    CloseHandle(h);
}
static bool log_writable() {
    HANDLE h = CreateFileW(g_logpath, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    CloseHandle(h);
    return true;
}
static void logln(const char* fmt, ...) {
    char buf[1024];
    SYSTEMTIME st; GetLocalTime(&st);
    int n = _snprintf(buf, sizeof(buf) - 3, "[%02d:%02d:%02d] ", st.wHour, st.wMinute, st.wSecond);
    if (n < 0) n = 0;
    va_list ap; va_start(ap, fmt);
    int m = _vsnprintf(buf + n, sizeof(buf) - 3 - n, fmt, ap);
    va_end(ap);
    if (m < 0) m = (int)(sizeof(buf) - 3 - n);
    n += m;
    buf[n++] = '\r'; buf[n++] = '\n'; buf[n] = 0;
    EnterCriticalSection(&g_logcs);
    log_raw(buf, n);
    LeaveCriticalSection(&g_logcs);
}

// --- module layout ---
static HMODULE   g_self = nullptr;
static const wchar_t* g_proxy_name = L"version.dll";   // the file name this DLL was loaded as
static uintptr_t g_base = 0;
static uintptr_t g_text_lo = 0, g_text_hi = 0;
static uintptr_t g_rdata_lo = 0, g_rdata_hi = 0;
static uintptr_t g_data_lo = 0, g_data_hi = 0;
static uintptr_t g_img_hi = 0;
static DWORD     g_tds = 0;
struct RtFunc { DWORD begin, end, unwind; };            // RUNTIME_FUNCTION
static const RtFunc* g_pdata = nullptr;                 // the game's function table (.pdata), sorted by begin
static int           g_pdata_n = 0;

static bool readable(const void* p, size_t n) {
    MEMORY_BASIC_INFORMATION mbi;
    if (VirtualQuery(p, &mbi, sizeof(mbi)) == 0) return false;
    if (mbi.State != MEM_COMMIT) return false;
    if (mbi.Protect & PAGE_GUARD) return false;
    if ((mbi.Protect & 0xFF) == PAGE_NOACCESS) return false;
    const BYTE* end  = (const BYTE*)p + n;
    const BYTE* rend = (const BYTE*)mbi.BaseAddress + mbi.RegionSize;
    return end <= rend;
}
static inline bool in_text(uintptr_t a)  { return a >= g_text_lo  && a < g_text_hi;  }
static inline bool in_rdata(uintptr_t a) { return a >= g_rdata_lo && a < g_rdata_hi; }
static inline bool in_image(uintptr_t a) { return a >= g_base && a < g_img_hi; }
static inline bool in_data(uintptr_t a)  { return g_data_lo ? a >= g_data_lo && a < g_data_hi : in_image(a); }
// A live engine object: readable, its vtable in .rdata, the method at methoff in .text.
static bool valid_obj(void* obj, unsigned methoff) {
    if (!obj || !readable(obj, sizeof(void*))) return false;
    uintptr_t vtbl = *(uintptr_t*)obj;
    if (!in_rdata(vtbl)) return false;
    if (!readable((void*)(vtbl + methoff), sizeof(void*))) return false;
    return in_text(*(uintptr_t*)(vtbl + methoff));
}

static bool parse_module(uintptr_t base) {
    g_text_lo = g_text_hi = g_rdata_lo = g_rdata_hi = g_data_lo = g_data_hi = 0; g_pdata = nullptr; g_pdata_n = 0;
    if (*(WORD*)base != 0x5A4D) return false;
    uintptr_t nt = base + (uintptr_t)*(LONG*)(base + 0x3C);
    if (*(DWORD*)nt != 0x00004550) return false;
    g_tds = *(DWORD*)(nt + 8);
    WORD nsec    = *(WORD*)(nt + 6);
    WORD optsize = *(WORD*)(nt + 0x14);
    DWORD imgsize = *(DWORD*)(nt + 0x18 + 0x38);      // SizeOfImage
    g_img_hi = base + imgsize;
    uintptr_t sec = nt + 0x18 + optsize;
    for (WORD i = 0; i < nsec; ++i) {
        uintptr_t sh = sec + (uintptr_t)i * 0x28;
        char nm[9]; memcpy(nm, (void*)sh, 8); nm[8] = 0;
        DWORD vsize = *(DWORD*)(sh + 8);
        DWORD va    = *(DWORD*)(sh + 0xC);
        if      (memcmp(nm, ".text", 6)  == 0) { g_text_lo  = base + va; g_text_hi  = g_text_lo  + vsize; }
        else if (memcmp(nm, ".rdata", 7) == 0) { g_rdata_lo = base + va; g_rdata_hi = g_rdata_lo + vsize; }
        else if (memcmp(nm, ".data", 6)  == 0) { g_data_lo  = base + va; g_data_hi  = g_data_lo  + vsize; }
    }
    if (optsize >= 0x70 + 4 * 8) {                    // exception directory (PE32+): the function table
        DWORD rva = *(DWORD*)(nt + 0x18 + 0x70 + 3 * 8), size = *(DWORD*)(nt + 0x18 + 0x70 + 3 * 8 + 4);
        if (rva && size >= sizeof(RtFunc) && rva < imgsize && size <= imgsize - rva) {
            g_pdata = (const RtFunc*)(base + rva); g_pdata_n = (int)(size / sizeof(RtFunc));
            while (g_pdata_n && !g_pdata[g_pdata_n - 1].begin) --g_pdata_n;       // zero padding at the end
        }
    }
    return g_text_lo && g_rdata_lo;
}
static const RtFunc* rt_find(uintptr_t addr) {
    if (addr < g_base || addr >= g_img_hi) return nullptr;
    DWORD rva = (DWORD)(addr - g_base);
    for (int lo = 0, hi = g_pdata_n - 1; lo <= hi; ) {
        int mid = (lo + hi) / 2;
        const RtFunc& f = g_pdata[mid];
        if (rva < f.begin) hi = mid - 1; else if (rva >= f.end) lo = mid + 1; else return &f;
    }
    return nullptr;
}
// Start of the function that contains addr, or 0. The compiler splits some functions into chunks; a chunk's unwind
// data then ends with its parent's table entry (UNW_FLAG_CHAININFO), followed here up to the function's first chunk.
static uintptr_t func_start(uintptr_t addr) {
    const RtFunc* f = rt_find(addr);
    if (!f) return 0;
    RtFunc cur = *f;
    for (int depth = 0; depth < 8; ++depth) {
        uintptr_t next;
        if (cur.unwind & 1) next = g_base + (cur.unwind & ~1u);                   // an entry that points at another entry
        else {
            uintptr_t u = g_base + cur.unwind;
            if (!in_image(u) || !in_image(u + 4)) return 0;
            if (!((*(BYTE*)u >> 3) & 4)) return g_base + cur.begin;
            next = u + 4 + (((uintptr_t)*(BYTE*)(u + 2) + 1) & ~(uintptr_t)1) * 2;
        }
        if (!in_image(next) || !in_image(next + sizeof(RtFunc) - 1)) return 0;
        memcpy(&cur, (void*)next, sizeof(cur));
    }
    return 0;
}

// --- game profiles ---
//   Everything game-specific lives here. A new game (FFVII Rebirth, ...) is a
//   new profile: its EXE name, file names, its signature table and the struct
//   offsets used by the detours.
enum Slot { S_SCO, S_VIEWPORT, S_PAKEXISTS, S_LOOSE, S_INPUTA, S_INPUTB, S_CVARSET, S_CONSTATE,
            S_MAXFPS, S_SETRES, S_WINMODE, S_GENGINE, S_FINDSITE, S_CAMVIEW, S_CINEVIEW, SLOT_COUNT };
// What a slot's address must be: a function start (hook target), a global in .data, a string in .rdata, a place in
// the code (byte patch), or the FindConsoleVariable call sites that give the console manager's global.
enum SlotType { ST_FUNC, ST_DATA, ST_RDATA, ST_CODE, ST_SITES };
static const struct { const char* name; SlotType type; } SLOTS[SLOT_COUNT] = {
    { "StaticConstructObject", ST_FUNC }, { "ViewportInit", ST_FUNC }, { "PakFileExists", ST_FUNC }, { "AllowLooseFile", ST_FUNC },
    { "InputA", ST_FUNC }, { "InputB", ST_FUNC }, { "CVarSet", ST_FUNC }, { "ConsoleState", ST_FUNC }, { "MaxFPSPriority", ST_CODE },
    { "SetResCVar", ST_DATA }, { "WindowModeStr", ST_RDATA }, { "GEngine", ST_DATA }, { "FindCVarCallSite", ST_SITES },
    { "CameraGetView", ST_FUNC }, { "CineCameraGetView", ST_FUNC } };

// One way to find a slot's address from a unique byte pattern:
//   K_AT      match + a
//   K_RIP     the target of the rip-relative operand or call: rel32 at match + a, next instruction at match + b
//   K_INFUNC  the start of the function that contains the match (the game's function table)
//   K_MULTI   every match that looks up a probe CVar is a FindConsoleVariable call site: the name's lea at match + a,
//             the load of the console manager's global at match + b (-1: not in the pattern; the site then only
//             confirms the engine's lookup call)
// A slot's first entry is its primary signature (the function's prologue or the exact site). The entries after it
// are fallbacks for game builds where the primary no longer matches: the prologue with frame sizes and struct
// offsets left open, anchors deeper in the function, and references from other code.
// host / at: the slot whose function holds the bytes and their offset in it (the tests lay out a stand-in image).
enum SigKind { K_AT, K_RIP, K_INFUNC, K_MULTI };
struct SigDef { int slot; SigKind kind; int a, b; int host, at; const char* pat; };
struct KnownBuild { DWORD tds; const char* name; };

struct GameProfile {
    const wchar_t* exe;                 // process name (with the underscore)
    const char*    title;
    const wchar_t* docs_folder;         // Documents\My Games\<docs_folder>\Saved\Config\WindowsNoEditor
    const wchar_t* ini_name;            // loader settings
    const wchar_t* log_name;
    const wchar_t* state_name;          // last start on a game build that is not listed below (safe mode)
    const wchar_t* cvar_base;           // <cvar_base>.txt, _dx11.txt, _dx12.txt, _user.txt, _test.txt
    const wchar_t* appdata_dir;         // %LOCALAPPDATA%\<appdata_dir> takes the log when the game folder is read-only
    const SigDef*  sigs;
    int            sig_count;
    unsigned       engine_console_class;     // UEngine::ConsoleClass
    unsigned       viewport_console;         // UGameViewportClient::ViewportConsole
    unsigned       view_fov;                 // FMinimalViewInfo::FOV (horizontal degrees)
    float          game_fov;                 // FOV of the game's standard gameplay camera
    const wchar_t* probe_cvars[2];           // names that validate FindConsoleVariable call sites
    const wchar_t* registry_gate[3];         // CVars that must exist before the payload is applied
    const wchar_t* setres_name;              // the resolution CVar (KeepIniResolution)
    const wchar_t* setres_defaults[2];       // fallback rule for KeepIniResolution
    KnownBuild     builds[4];                // builds the signatures were made for or checked on
    const char*    builtin_common;           // payload used when no file exists
    const char*    builtin_dx11;
    const char*    builtin_dx12;
};

// FINAL FANTASY VII REMAKE INTERGRADE (UE4.18, SQEX fork). Made from the Steam build of 10 Feb 2026; every entry is
// unique there and each slot's entries agree (ff7r_test.exe checks it against the game exe).
static const SigDef REMAKE_SIGS[] = {
  // StaticConstructObject_Internal
  { S_SCO, K_AT, 0, 0, S_SCO, 0, "48 89 5C 24 18 55 56 57 41 54 41 55 41 56 41 57 48 81 EC A0 01 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 84 24 98 01 00 00" },
  { S_SCO, K_AT, 0, 0, S_SCO, 0, "48 89 5C 24 18 55 56 57 41 54 41 55 41 56 41 57 48 81 EC ?? ?? ?? ?? 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 84 24 ?? ?? ?? ?? F7 81 ?? ?? ?? ?? 80 00 00 10 45 8B F1 44 8B AC 24 ?? ?? ?? ??" },
  { S_SCO, K_INFUNC, 0, 0, S_SCO, 0x60, "74 39 48 85 FF 74 30 48 8B C3 48 C1 E8 20" },
  // the viewport client's init: registers two GEngine delegates, then finds its world context
  { S_VIEWPORT, K_AT, 0, 0, S_VIEWPORT, 0, "48 89 5C 24 10 57 48 83 EC 30 48 8B D9 C6 41 78 00 48 8B 0D ?? ?? ?? ?? 48 8D 05 ?? ?? ?? ?? 48 89 44 24 20 4C 8D 4C 24 20 C7 44 24 28 00 00 00 00" },
  { S_VIEWPORT, K_INFUNC, 0, 0, S_VIEWPORT, 0x3E, "48 81 C1 60 0B 00 00 66 0F 7F 44 24 20 4C 8B C3 E8 ?? ?? ?? ??" },
  { S_VIEWPORT, K_INFUNC, 0, 0, S_VIEWPORT, 0xDC, "75 0D 33 C0 48 8B 5C 24 48 48 83 C4 30 5F" },
  // FPakPlatformFile::FindFileInPakFiles
  { S_PAKEXISTS, K_AT, 0, 0, S_PAKEXISTS, 0, "4C 89 44 24 18 55 53 56 57 41 54 41 55 41 56 41 57 48 8D 6C 24 E1 48 81 EC 88 00 00 00 45 33 E4 4C 8B F1" },
  { S_PAKEXISTS, K_AT, 0, 0, S_PAKEXISTS, 0, "4C 89 44 24 18 55 53 56 57 41 54 41 55 41 56 41 57 48 8D 6C 24 E1 48 81 EC ?? ?? ?? ?? 45 33 E4 4C 8B F1 48 83 C1 28" },
  { S_PAKEXISTS, K_INFUNC, 0, 0, S_PAKEXISTS, 0x6D, "49 8B 56 10 4C 8B C6 49 63 CF 48 C1 E1 04" },
  { S_PAKEXISTS, K_INFUNC, 0, 0, S_PAKEXISTS, 0xB2, "74 30 49 8B DE 48 FF C3 66 39 0C 5F 75 F7" },
  // FPakPlatformFile::IsNonPakFilenameAllowed
  { S_LOOSE, K_AT, 0, 0, S_LOOSE, 0, "48 89 5C 24 10 48 89 6C 24 20 56 57 41 56 48 83 EC 30 4C 8B F1 45 33 C0 48 8D 4C 24 20 48 8B F2" },
  { S_LOOSE, K_INFUNC, 0, 0, S_LOOSE, 0x73, "41 B8 01 00 00 00 48 8B CE 83 38 FF 40 0F 94 C7" },
  { S_LOOSE, K_INFUNC, 0, 0, S_LOOSE, 0x11B, "48 8B 03 48 8B D5 48 8B CB FF 50 60 EB 04" },
  // the game's two input handlers
  { S_INPUTA, K_AT, 0, 0, S_INPUTA, 0, "48 89 5C 24 20 55 56 57 41 54 41 55 41 56 41 57 48 8D AC 24 F0 FE FF FF 48 81 EC 10 02 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 85 F0 00 00 00 48 8B 99 38 52 00 00 45 33 ED" },
  { S_INPUTA, K_AT, 0, 0, S_INPUTA, 0, "48 89 5C 24 20 55 56 57 41 54 41 55 41 56 41 57 48 8D AC 24 ?? ?? ?? ?? 48 81 EC ?? ?? ?? ?? 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 85 ?? ?? ?? ?? 48 8B 99 ?? ?? ?? ?? 45 33 ED 41 0F B6 78 3C" },
  { S_INPUTA, K_INFUNC, 0, 0, S_INPUTA, 0xA3, "48 8D 0C 49 48 C1 E1 04 49 03 C8 40 38 39" },
  { S_INPUTA, K_INFUNC, 0, 0, S_INPUTA, 0x11D, "48 8D 53 10 39 02 74 0D FF C1 48 83 C2 04" },
  { S_INPUTB, K_AT, 0, 0, S_INPUTB, 0, "48 89 5C 24 10 55 56 57 41 54 41 55 41 56 41 57 48 8D AC 24 00 FF FF FF 48 81 EC 00 02 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 85 F0 00 00 00 48 8B 99 38 52 00 00 45 33 ED 45 0F B6 70 3C" },
  { S_INPUTB, K_AT, 0, 0, S_INPUTB, 0, "48 89 5C 24 10 55 56 57 41 54 41 55 41 56 41 57 48 8D AC 24 ?? ?? ?? ?? 48 81 EC ?? ?? ?? ?? 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 85 ?? ?? ?? ?? 48 8B 99 ?? ?? ?? ?? 45 33 ED 45 0F B6 70 3C" },
  { S_INPUTB, K_INFUNC, 0, 0, S_INPUTB, 0x93, "48 8D 0C 49 48 C1 E1 04 49 03 C8 44 38 31" },
  // FConsoleVariable<FString>::Set
  { S_CVARSET, K_AT, 0, 0, S_CVARSET, 0, "40 55 56 41 57 48 83 EC 20 48 8B F2 45 8B F8 41 8B D0 48 8B E9 E8 ?? ?? ?? ?? 84 C0 0F 84 ?? ?? ?? ?? 48 89 5C 24 40" },
  { S_CVARSET, K_INFUNC, 0, 0, S_CVARSET, 0x35, "74 67 33 C0 48 85 F6 74 1F 66 39 06 74 1A" },
  { S_CVARSET, K_INFUNC, 0, 0, S_CVARSET, 0xCC, "BA 08 00 00 00 48 8B 08 80 3C 0A 00 74 2E" },
  // the console's state change (open / closed)
  { S_CONSTATE, K_AT, 0, 0, S_CONSTATE, 0, "48 89 5C 24 18 48 89 7C 24 20 48 89 54 24 10 55 48 8B EC 48 83 EC 40 48 8B 05 ?? ?? ?? ?? 48 8B DA 48 8B F9" },
  { S_CONSTATE, K_INFUNC, 0, 0, S_CONSTATE, 0xDA, "48 8B CE FF 50 08 48 8B 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 8B 4F 20" },
  { S_CONSTATE, K_INFUNC, 0, 0, S_CONSTATE, 0x1E0, "48 85 C9 74 12 85 C0 74 07 FF C0 89 41 08" },
  // UEngine::SetMaxFPS: cmove eax,ecx picks ECVF_SetByScalability only for a constructor value. The fallback is the
  // mask and the cmove alone: and eax,0FF000000h; cmove eax,ecx.
  { S_MAXFPS, K_AT, 0, 0, S_MAXFPS, 0x2B, "0F 44 C1 48 8B CB 44 8B C0 0F 28 74 24 20 48 83 C4 30 5B E9 ?? ?? ?? ??" },
  { S_MAXFPS, K_AT, 5, 0, S_MAXFPS, 0x26, "25 00 00 00 FF 0F 44 C1" },
  // the game's settings code: cmp [r.SetRes CVar],0 ... lea rax,L"wf" ... Printf(L"%dx%d%s") ... Set(ECVF_SetByCode)
  { S_SETRES, K_RIP, 3, 7, S_SETRES, 0, "4C 39 25 ?? ?? ?? ?? 74 66 48 8D 0D ?? ?? ?? ?? 83 FB 02 48 8D 05 ?? ?? ?? ?? 45 8B CE 48 0F 44 C1 48 8D 15 ?? ?? ?? ?? 48 8D 4C 24 30 48 89 44 24 20" },
  { S_SETRES, K_RIP, 3, 7, S_SETRES, 0x3A, "48 8B 0D ?? ?? ?? ?? 48 8D 15 ?? ?? ?? ?? 44 39 64 24 38 41 B8 00 00 00 08 48 8B 5C 24 30 48 0F 45 D3 48 8B 01 FF 50 60" },
  { S_WINMODE, K_RIP, 3, 7, S_SETRES, 0x13, "48 8D 05 ?? ?? ?? ?? 45 8B CE 48 0F 44 C1 48 8D 15 ?? ?? ?? ?? 48 8D 4C 24 30 48 89 44 24 20 45 8B C7 E8 ?? ?? ?? ?? 48 8B 0D ?? ?? ?? ??" },
  { S_WINMODE, K_RIP, 13, 17, S_SETRES, 0x09, "48 8D 0D ?? ?? ?? ?? 83 FB 02 48 8D 05 ?? ?? ?? ?? 45 8B CE 48 0F 44 C1 48 8D 15 ?? ?? ?? ??" },
  // GEngine: a game function that loads it; fallback: the first load in the viewport client's init
  { S_GENGINE, K_RIP, 3, 7, S_GENGINE, 0, "48 8B 05 ?? ?? ?? ?? C6 43 68 00 48 8B 5C 24 30 C6 80 F9 0A 00 00 01 48 83 C4 20 5F C3" },
  { S_GENGINE, K_RIP, 3, 7, S_VIEWPORT, 0x11, "48 8B 0D ?? ?? ?? ?? 48 8D 05 ?? ?? ?? ?? 48 89 44 24 20 4C 8D 4C 24 20 C7 44 24 28 00 00 00 00 48 8B FA" },
  // FindConsoleVariable call site: mov rcx,[rip+mgr]; mov rax,[rcx]; lea rdx,[rip+name]; call [rax+0x90]
  // fallback: the lea and the call alone still prove the lookup slot (0x90), and the manager's global then comes
  // from FConsoleVariable<FString>::Set, which loads it too (IConsoleManager::Get())
  { S_FINDSITE, K_MULTI, 10, 0, S_FINDSITE, 0, "48 8B 0D ?? ?? ?? ?? 48 8B 01 48 8D 15 ?? ?? ?? ?? FF 90 90 00 00 00" },
  { S_FINDSITE, K_MULTI, 0, -1, S_FINDSITE, 10, "48 8D 15 ?? ?? ?? ?? FF 90 90 00 00 00" },
  { S_FINDSITE, K_RIP, 3, 7, S_CVARSET, 0x9E, "48 8B 1D ?? ?? ?? ?? 44 8B 75 18 48 85 DB 75 0C E8 ?? ?? ?? ?? 48 8B 1D ?? ?? ?? ??" },
  // UCameraComponent::GetCameraView(this, DeltaTime, FMinimalViewInfo& View): every camera's FOV passes here.
  // Third entry: the Super::GetCameraView call in UCineCameraComponent::GetCameraView.
  { S_CAMVIEW, K_AT, 0, 0, S_CAMVIEW, 0, "4C 8B DC 55 56 57 49 8D AB B8 FE FF FF 48 81 EC 30 02 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 85 80 00 00 00 F6 81 C4 02 00 00 04" },
  { S_CAMVIEW, K_AT, 0, 0, S_CAMVIEW, 0, "4C 8B DC 55 56 57 49 8D AB ?? ?? ?? ?? 48 81 EC ?? ?? ?? ?? 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 85 ?? ?? ?? ?? F6 81 ?? ?? ?? ?? 04 49 8B F0" },
  { S_CAMVIEW, K_RIP, 39, 43, S_CINEVIEW, 0, "48 89 5C 24 08 57 48 83 EC 30 0F 29 74 24 20 49 8B D8 0F 28 F1 48 8B F9 E8 ?? ?? ?? ?? 4C 8B C3 0F 28 CE 48 8B CF E8 ?? ?? ?? ??" },
  { S_CAMVIEW, K_INFUNC, 0, 0, S_CAMVIEW, 0x5E3, "0F C6 F5 FF 0F 28 C6 0F 59 C2 0F C6 D2 B1" },
  // UCineCameraComponent::GetCameraView: UpdateCameraLens(); Super::GetCameraView(); (cutscene cameras)
  { S_CINEVIEW, K_AT, 0, 0, S_CINEVIEW, 0, "48 89 5C 24 08 57 48 83 EC 30 0F 29 74 24 20 49 8B D8 0F 28 F1 48 8B F9 E8 ?? ?? ?? ?? 4C 8B C3 0F 28 CE 48 8B CF E8 ?? ?? ?? ?? 48 8B 07 4C 8B C3 0F 28 CE 48 8B CF" },
  { S_CINEVIEW, K_INFUNC, 0, 0, S_CINEVIEW, 0x3C, "0F 28 74 24 20 48 83 C4 30 5F 48 FF A0 28 05 00 00" },
};

static const GameProfile PROFILES[] = {
  {
    L"ff7remake_.exe", "FINAL FANTASY VII REMAKE INTERGRADE",
    L"FINAL FANTASY VII REMAKE", L"ff7r_loader.ini", L"ff7r_loader.log", L"ff7r_loader.state", L"ff7_cvars", L"FF7R Loader",
    REMAKE_SIGS, (int)(sizeof(REMAKE_SIGS)/sizeof(REMAKE_SIGS[0])),
    0xF8, 0x38, 0x18, 55.0f,
    { L"t.MaxFPS", L"r.VSync" },
    { L"r.VSync", L"r.TemporalAASamples", L"r.MotionBlur.Max" },
    L"r.SetRes", { L"1920x1080wf", L"1280x720w" },
    { { 0x698BA49C, "Steam, 10 Feb 2026" }, { 0x698C80FE, "Epic, 11 Feb 2026" }, { 0, nullptr }, { 0, nullptr } },
    "r.VSync 0\nt.MaxFPS 120\ns.MaxIncomingRequestsToStall 1\nr.MaxAnisotropy 16\nr.TemporalAASamples 16\n"
    "r.MotionBlur.Amount 0.25\nr.MotionBlur.Max 0.40\nr.SceneColorFringe.Max 0\nr.SceneColorFringeQuality 0\n",
    // DX11 (Luma): fixed 67% render scale = Luma DLSS Quality (OperationMode 2: 1 follows a user setting the game
    // leaves off, so it rendered at 100%). DX12: native resolution, no DRS.
    "r.D3D11.UseAllowTearing 1\n"
    "r.DynamicRes.OperationMode 2\nr.DynamicRes.PausingDenied 1\nr.DynamicRes.MinScreenPercentage 67\nr.DynamicRes.MaxScreenPercentage 67\nr.DynamicRes.CPUBoundScreenPercentage 67\n",
    "r.DynamicRes.OperationMode 0\nr.DynamicRes.MinScreenPercentage 100\nr.DynamicRes.MaxScreenPercentage 100\nr.ScreenPercentage 100\n",
  },
};
static const int PROFILE_COUNT = (int)(sizeof(PROFILES)/sizeof(PROFILES[0]));
static const GameProfile* g_prof = &PROFILES[0];
static bool g_listed = false;          // this game build is one of the profile's builds
static int  g_use_fallbacks = 0;       // [Advanced] Fallbacks: a fallback may stand in for a primary that finds nothing

// --- signature scanner ---
//   One pass over .text for every signature. Each is anchored on its rarest
//   run of 4 fixed bytes; a full masked compare follows only on an anchor hit.
struct Sig {
    const SigDef* def;
    BYTE  bytes[96];
    BYTE  mask[96];
    int   len;
    int   anchor;
    DWORD anchor_val;
    int   hits;
    uintptr_t match;
};
static const int MAX_SIGS = 64;
static Sig g_sigs[MAX_SIGS];
static int g_nsigs = 0;
static uintptr_t g_sites[64];          // K_MULTI matches: where each site loads the console manager's global
static int g_site_hits = 0;
// A slot's address (0 = not found) and the signature that gave it: nth 0 = the primary, 1.. = a fallback.
// seen: what the signatures say, used or not. held: only a fallback has it and fallbacks are off.
// taken: the function already starts with another mod's jump.
struct Found { uintptr_t addr; int nth; bool conflict; uintptr_t seen; bool held, taken; };
static Found g_found[SLOT_COUNT];

static int hexv(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}
// Rough weight of a byte in x64 code: anchors start on rare bytes, so the scan seldom stops for a compare.
static int byte_weight(BYTE b) {
    switch (b) {
        case 0x00: case 0x48: case 0x8B: case 0x89: case 0xFF: case 0x24: case 0x4C: case 0x0F: case 0xCC: return 4;
        case 0x41: case 0x8D: case 0x44: case 0xE8: case 0x40: case 0x49: case 0x45: case 0x85: case 0x83:
        case 0x01: case 0x10: case 0x20: case 0xC0: case 0x74: case 0x75: return 2;
    }
    return 1;
}
static bool compile_sig(Sig& s) {
    s.len = 0; s.anchor = -1; s.hits = 0; s.match = 0;
    const char* pat = s.def->pat;
    if (!pat) return false;
    for (const char* p = pat; *p; ) {
        if (*p == ' ') { ++p; continue; }
        if (s.len >= (int)sizeof(s.bytes)) return false;
        if (p[0] == '?' && p[1] == '?') { s.bytes[s.len] = 0; s.mask[s.len] = 0; ++s.len; p += 2; continue; }
        int h = hexv(p[0]), l = hexv(p[1]);
        if (h < 0 || l < 0) return false;
        s.bytes[s.len] = (BYTE)(h * 16 + l); s.mask[s.len] = 1; ++s.len; p += 2;
    }
    int best = 1 << 30;
    for (int i = 0; i + 4 <= s.len; ++i) {
        if (!(s.mask[i] && s.mask[i+1] && s.mask[i+2] && s.mask[i+3])) continue;
        int w = 2 * (byte_weight(s.bytes[i]) + byte_weight(s.bytes[i+1])) + byte_weight(s.bytes[i+2]) + byte_weight(s.bytes[i+3]);
        if (w < best) { best = w; s.anchor = i; }
    }
    if (s.anchor < 0) return false;
    memcpy(&s.anchor_val, s.bytes + s.anchor, 4);
    return true;
}
static uintptr_t rip_target(uintptr_t insn, int disp_off, int next_off) {
    int32_t d; memcpy(&d, (void*)(insn + disp_off), 4);
    return insn + next_off + (intptr_t)d;
}
static bool wide_eq_image(uintptr_t a, const wchar_t* s) {
    size_t n = wcslen(s) + 1;
    if (!in_image(a) || !in_image(a + n * 2)) return false;
    return memcmp((void*)a, s, n * 2) == 0;
}
// K_MULTI filter: keep only FindConsoleVariable call sites that look up one
// of the profile's probe CVars (lea rdx,[rip+name]).
static bool multi_accept(uintptr_t lea) {
    uintptr_t name = rip_target(lea, 3, 7);
    return wide_eq_image(name, g_prof->probe_cvars[0]) || wide_eq_image(name, g_prof->probe_cvars[1]);
}
static void scan_text() {
    const BYTE* lo = (const BYTE*)g_text_lo;
    size_t n = (size_t)(g_text_hi - g_text_lo);
    static BYTE key2[65536];                           // first two bytes of any anchor
    memset(key2, 0, sizeof(key2));
    for (int k = 0; k < g_nsigs; ++k) if (g_sigs[k].anchor >= 0) key2[(WORD)g_sigs[k].anchor_val] = 1;
    g_site_hits = 0;
    for (size_t i = 0; i + 4 <= n; ++i) {
        WORD k2; memcpy(&k2, lo + i, 2);
        if (!key2[k2]) continue;
        DWORD v; memcpy(&v, lo + i, 4);
        for (int r = 0; r < g_nsigs; ++r) {
            Sig& s = g_sigs[r];
            if (v != s.anchor_val || s.anchor < 0) continue;
            if (i < (size_t)s.anchor) continue;
            size_t st = i - (size_t)s.anchor;
            if (st + (size_t)s.len > n) continue;
            const BYTE* q = lo + st;
            bool ok = true;
            for (int j = 0; j < s.len; ++j) if (s.mask[j] && q[j] != s.bytes[j]) { ok = false; break; }
            if (!ok) continue;
            if (s.def->kind == K_MULTI) {
                if (!multi_accept((uintptr_t)q + s.def->a)) continue;
                if (s.def->b >= 0) { if (g_site_hits < 64) g_sites[g_site_hits] = (uintptr_t)q + s.def->b; ++g_site_hits; }
            } else if (s.hits == 0) s.match = (uintptr_t)q;
            ++s.hits;
        }
    }
}
// The address a signature gives, or 0: one match only, and the result must be what its slot calls for.
static uintptr_t candidate(const Sig& s) {
    const SigDef& d = *s.def;
    if (s.hits != 1 || d.kind == K_MULTI) return 0;
    uintptr_t a = d.kind == K_RIP ? rip_target(s.match, d.a, d.b) : d.kind == K_INFUNC ? func_start(s.match) : s.match + d.a;
    switch (SLOTS[d.slot].type) {
        case ST_FUNC:  return in_text(a) && (!g_pdata_n || func_start(a) == a) ? a : 0;   // a hook target starts a function
        case ST_DATA:
        case ST_SITES: return in_data(a) ? a : 0;
        case ST_RDATA: return in_rdata(a) ? a : 0;
        default:       return in_text(a) ? a : 0;
    }
}
// True when a function starts with a jump out: another mod's hook (FFVIIHook patches the same functions).
static bool is_detour(uintptr_t fn) {
    const BYTE* p = (const BYTE*)fn;
    return p[0] == 0xE9 || p[0] == 0xEB || (p[0] == 0xFF && p[1] == 0x25) || (p[0] == 0x48 && p[1] == 0xB8 && p[10] == 0xFF && p[11] == 0xE0);
}
// Every signature of a slot is asked. The primary gives the address; a fallback stands in when the primary finds
// nothing and [Advanced] Fallbacks is on. Signatures that resolve to different places are a conflict: on a listed
// build the primary stands (it was made on that build); in every other case nobody knows which is right, so the slot
// stays empty and its feature off. A function another mod has hooked is left to that mod.
static void resolve_slots() {
    for (int k = 0; k < SLOT_COUNT; ++k) {
        Found& f = g_found[k];
        memset(&f, 0, sizeof(f));
        int nth = 0, first = 0;
        for (int i = 0; i < g_nsigs; ++i) {
            if (g_sigs[i].def->slot != k) continue;
            int my = nth++;
            uintptr_t c = candidate(g_sigs[i]);
            if (!c) continue;
            if (!f.seen) { f.seen = c; first = my; }
            else if (c != f.seen) f.conflict = true;
        }
        if (!f.seen || (f.conflict && !(g_listed && first == 0))) continue;
        if (first > 0 && SLOTS[k].type == ST_FUNC && is_detour(f.seen)) { f.taken = true; continue; }
        if (first > 0 && !g_use_fallbacks) { f.held = true; continue; }
        f.addr = f.seen; f.nth = first;
    }
}
static inline uintptr_t resolved(int k) { return g_found[k].addr; }
// The primary signature of a slot (for the log: why nothing was found).
static const Sig* primary_sig(int k) {
    for (int i = 0; i < g_nsigs; ++i) if (g_sigs[i].def->slot == k) return &g_sigs[i];
    return nullptr;
}
// True when the code of fn (its first chunk) holds a rip-relative reference to target.
static bool code_refs(uintptr_t fn, uintptr_t target, bool calls_only) {
    const RtFunc* f = rt_find(fn);
    size_t len = f ? (size_t)(g_base + f->end - fn) : 0x80;
    if (len > 0x1000) len = 0x1000;
    if (fn + len > g_text_hi) len = (size_t)(g_text_hi - fn);
    const BYTE* p = (const BYTE*)fn;
    for (size_t i = calls_only ? 1 : 0; i + 4 <= len; ++i) {
        if (calls_only && p[i-1] != 0xE8 && p[i-1] != 0xE9) continue;
        int32_t d; memcpy(&d, p + i, 4);
        if (fn + i + 4 + (intptr_t)d == target) return true;
    }
    return false;
}
// True when fn sits in a virtual table (.rdata) at the slot for vtoff: the entries from the table's start to it all
// point into the code.
static bool vtable_has(uintptr_t fn, unsigned vtoff) {
    for (uintptr_t a = (g_rdata_lo + 7) & ~(uintptr_t)7; a + 8 <= g_rdata_hi; a += 8) {
        if (*(uintptr_t*)a != fn || a - g_rdata_lo < vtoff) continue;
        bool ok = true;
        for (uintptr_t q = a - vtoff; q < a && ok; q += 8) ok = in_text(*(uintptr_t*)q);
        if (ok) return true;
    }
    return false;
}

// --- config ---
struct Config {
    int DevConsole, ConsoleBlocksInput, LooseFiles, KeepIniResolution, MaxFPSIniPriority,
        ExclusiveFullscreen, CVarPayload, ExitGuard;
    int ExitGuardSeconds, ReassertSeconds;
    DWORD PriorityClass;          // 0 = leave alone
    int CacheCCDAffinity;         // 0 off, 1 auto
    int InGameWindow;             // Materia window in the ReShade overlay
    int SafeMode;                 // unlisted game build: no game features at the start after a failed start
    int OwnMenu;                  // Materia's own in-game menu (experimental, DX11 and DX12)
    int OwnMenuKey;               // its key (virtual-key code)
    int DLSSIndicator;            // NVIDIA's on-screen DLSS label in this game only
};
static Config g_cfg = { 1, 1, 1, 1, 1, 0, 1, 1,  3, 20,  0, 1,  1, 1,  0, VK_END, 0 };
// [FOV]: gameplay field of view (cutscene cameras keep theirs), adjustable in game
struct FovConfig {
    int   Enabled, Hotkeys;
    float Value, Step, GameFOV, Recommended;           // horizontal degrees at 16:9
    int   KeyDown, KeyUp, KeyToggle, KeyRecommended;   // virtual-key codes, 0 = none
};
static FovConfig g_fov = { 0, 1, 90.0f, 5.0f, 55.0f, 90.0f, VK_F7, VK_F8, VK_F9, VK_F10 };
static const float FOV_MIN = 40.0f, FOV_MAX = 130.0f;
enum StackMode { STACK_NONE, STACK_DX11, STACK_DX12 };
static StackMode g_stack = STACK_NONE;
static char g_stack_why[160] = "no stack files found; launch flags untouched";
static wchar_t g_dir[MAX_PATH] = L"";      // folder of version.dll (End\Binaries\Win64), with trailing backslash
static wchar_t g_ini[MAX_PATH] = L"";

static void dll_dir(wchar_t* out, size_t cap) {
    out[0] = 0;
    wchar_t path[MAX_PATH];
    DWORD n = GetModuleFileNameW(g_self, path, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return;
    wchar_t* slash = wcsrchr(path, L'\\');
    if (!slash) return;
    size_t len = (size_t)(slash - path) + 1;
    if (len >= cap) len = cap - 1;
    wmemcpy(out, path, len); out[len] = 0;
}
static bool file_exists(const wchar_t* p) {
    DWORD a = GetFileAttributesW(p);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}
static void in_dir(wchar_t* out, const wchar_t* name) {
    _snwprintf(out, MAX_PATH, L"%ls%ls", g_dir, name); out[MAX_PATH-1] = 0;
}
static bool dir_has(const wchar_t* name) {
    wchar_t p[MAX_PATH]; in_dir(p, name); return file_exists(p);
}
// First file in the DLL folder matching a wildcard pattern, or false.
static bool dir_match(const wchar_t* pattern, wchar_t* found = nullptr, size_t cap = 0) {
    wchar_t p[MAX_PATH]; in_dir(p, pattern);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(p, &fd);
    if (h == INVALID_HANDLE_VALUE) return false;
    bool ok = false;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (found && cap) { wcsncpy(found, fd.cFileName, cap - 1); found[cap-1] = 0; }
        ok = true; break;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return ok;
}
static void ini_str(const wchar_t* sec, const wchar_t* key, const wchar_t* def, wchar_t* out, DWORD cap);
static float ini_float(const wchar_t* sec, const wchar_t* key, float def) {
    wchar_t b[32]; ini_str(sec, key, L"", b, 32);
    if (!b[0]) return def;
    wchar_t* e = nullptr; double v = wcstod(b, &e);
    return (e && e != b) ? (float)v : def;
}
// Key names: F1-F24, A-Z, 0-9, Num0-Num9, NumPlus, NumMinus, PageUp, PageDown, Insert, Delete, Home, End,
// or a virtual-key code (0x76). None or 0 = no key.
static int parse_key(const wchar_t* v, int def) {
    if (!v[0]) return def;
    if (_wcsicmp(v, L"None") == 0 || wcscmp(v, L"0") == 0) return 0;
    if ((v[0] == L'F' || v[0] == L'f') && v[1] >= L'1' && v[1] <= L'9') {
        int n = _wtoi(v + 1); if (n >= 1 && n <= 24) return VK_F1 + n - 1;
    }
    if (!v[1]) {
        wchar_t c = towupper(v[0]);
        if ((c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9')) return (int)c;
    }
    if (_wcsnicmp(v, L"Num", 3) == 0 && v[3] >= L'0' && v[3] <= L'9' && !v[4]) return VK_NUMPAD0 + (v[3] - L'0');
    static const struct { const wchar_t* n; int vk; } named[] = {
        { L"NumPlus", VK_ADD }, { L"NumMinus", VK_SUBTRACT }, { L"PageUp", VK_PRIOR }, { L"PageDown", VK_NEXT },
        { L"Insert", VK_INSERT }, { L"Delete", VK_DELETE }, { L"Home", VK_HOME }, { L"End", VK_END },
        { L"Pause", VK_PAUSE }, { L"ScrollLock", VK_SCROLL } };
    for (const auto& k : named) if (_wcsicmp(v, k.n) == 0) return k.vk;
    if (v[0] == L'0' && (v[1] == L'x' || v[1] == L'X')) { long n = wcstol(v, nullptr, 16); if (n > 0 && n < 256) return (int)n; }
    return def;
}
static int ini_int(const wchar_t* sec, const wchar_t* key, int def) {
    return (int)GetPrivateProfileIntW(sec, key, def, g_ini);
}
static void ini_str(const wchar_t* sec, const wchar_t* key, const wchar_t* def, wchar_t* out, DWORD cap) {
    GetPrivateProfileStringW(sec, key, def, out, cap, g_ini);
    // strip an inline comment and trailing blanks
    for (wchar_t* c = out; *c; ++c) if (*c == L';' || *c == L'#') { *c = 0; break; }
    size_t n = wcslen(out);
    while (n && (out[n-1] == L' ' || out[n-1] == L'\t')) out[--n] = 0;
}

// Detected mod files in the game folder.
struct ModScan {
    bool d3d12, scskiller, scs_chain, dxgi, luma, luma3, renodx, dlss5, dlssnr, streamline, optiscaler, reshade_ini, ffviihook, ue4ss, asi_dsound, asi_winmm;
    wchar_t luma_name[MAX_PATH], renodx_name[MAX_PATH];
};
static ModScan g_mods;
static void scan_mods() {
    memset(&g_mods, 0, sizeof(g_mods));
    g_mods.d3d12  = dir_has(L"d3d12.dll");
    g_mods.scskiller = dir_has(L"scskiller.cfg") || dir_has(L"scskiller.ini");   // .cfg since SCSKiller 1.4.7
    g_mods.scs_chain = dir_has(L"d3d12.scskiller-next.dll");   // "Record alongside": the mod's d3d12.dll, renamed    // then d3d12.dll is SCSKiller's recorder, not Async Shader Compile
    g_mods.dxgi   = dir_has(L"dxgi.dll");
    g_mods.luma   = dir_match(L"Luma*.addon*", g_mods.luma_name, MAX_PATH);
    wchar_t bin[MAX_PATH]; in_dir(bin, L"Luma\\Bin");
    DWORD at = GetFileAttributesW(bin);
    g_mods.luma3  = at != INVALID_FILE_ATTRIBUTES && (at & FILE_ATTRIBUTE_DIRECTORY);               // Luma 3.x: its dxgi.dll needs no add-on. Not Luma.toml: that stays when Luma leaves
    g_mods.renodx = dir_match(L"renodx-ff7*.addon*", g_mods.renodx_name, MAX_PATH);   // the game's HDR add-on only
    g_mods.dlss5  = dir_match(L"renodx-dlss5*.addon*", nullptr, 0);                    // DLSS 5 Neural Rendering add-on
    g_mods.dlssnr = dir_has(L"nvngx_dlssnr.dll");
    g_mods.streamline = dir_has(L"sl.interposer.dll");
    g_mods.optiscaler = dir_has(L"OptiScaler.ini");
    g_mods.reshade_ini = dir_has(L"ReShade.ini");
    g_mods.ffviihook   = dir_has(L"xinput1_3.dll") && _wcsicmp(g_proxy_name, L"xinput1_3.dll") != 0;
    g_mods.ue4ss       = dir_has(L"dwmapi.dll") || dir_has(L"ue4ss\\UE4SS.dll");
    g_mods.asi_dsound  = dir_has(L"dsound.dll");
    g_mods.asi_winmm   = dir_has(L"winmm.dll");
}

static void load_config() {
    _snwprintf(g_ini, MAX_PATH, L"%ls%ls", g_dir, g_prof->ini_name); g_ini[MAX_PATH-1] = 0;
    const wchar_t* F = L"Features";
    g_cfg.DevConsole          = ini_int(F, L"DevConsole",          g_cfg.DevConsole);
    g_cfg.ConsoleBlocksInput  = ini_int(F, L"ConsoleBlocksInput",  g_cfg.ConsoleBlocksInput);
    g_cfg.LooseFiles          = ini_int(F, L"LooseFiles",          g_cfg.LooseFiles);
    g_cfg.KeepIniResolution   = ini_int(F, L"KeepIniResolution",   g_cfg.KeepIniResolution);
    g_cfg.MaxFPSIniPriority   = ini_int(F, L"MaxFPSIniPriority",   g_cfg.MaxFPSIniPriority);
    g_cfg.ExclusiveFullscreen = ini_int(F, L"ExclusiveFullscreen", g_cfg.ExclusiveFullscreen);
    g_cfg.CVarPayload         = ini_int(F, L"CVarPayload",         g_cfg.CVarPayload);
    g_cfg.ExitGuard           = ini_int(F, L"ExitGuard",           g_cfg.ExitGuard);
    g_cfg.InGameWindow        = ini_int(F, L"InGameWindow",        g_cfg.InGameWindow);
    g_cfg.OwnMenu             = ini_int(F, L"OwnMenu",             g_cfg.OwnMenu) != 0;
    g_cfg.DLSSIndicator       = ini_int(F, L"DLSSIndicator",       0) != 0;
    g_cfg.ExitGuardSeconds    = ini_int(L"Advanced", L"ExitGuardSeconds", g_cfg.ExitGuardSeconds);
    g_cfg.ReassertSeconds     = ini_int(L"Advanced", L"ReassertSeconds",  g_cfg.ReassertSeconds);
    g_cfg.SafeMode            = ini_int(L"Advanced", L"SafeMode",  g_cfg.SafeMode) != 0;
    g_use_fallbacks           = ini_int(L"Advanced", L"Fallbacks", g_use_fallbacks) != 0;
    if (g_cfg.ExitGuardSeconds < 1)  g_cfg.ExitGuardSeconds = 1;
    if (g_cfg.ExitGuardSeconds > 60) g_cfg.ExitGuardSeconds = 60;
    if (g_cfg.ReassertSeconds < 0)   g_cfg.ReassertSeconds = 0;
    if (g_cfg.ReassertSeconds > 600) g_cfg.ReassertSeconds = 600;

    wchar_t v[32];
    ini_str(L"Performance", L"ProcessPriority", L"Normal", v, 32);
    if      (_wcsicmp(v, L"AboveNormal") == 0) g_cfg.PriorityClass = ABOVE_NORMAL_PRIORITY_CLASS;
    else if (_wcsicmp(v, L"High") == 0)        g_cfg.PriorityClass = HIGH_PRIORITY_CLASS;
    else                                       g_cfg.PriorityClass = 0;
    ini_str(L"Performance", L"CacheCCDAffinity", L"Auto", v, 32);
    g_cfg.CacheCCDAffinity = (_wcsicmp(v, L"Off") == 0 || _wcsicmp(v, L"0") == 0) ? 0 : 1;

    g_fov.Enabled = ini_int(L"FOV", L"Enabled", g_fov.Enabled) != 0;
    g_fov.Hotkeys = ini_int(L"FOV", L"Hotkeys", g_fov.Hotkeys) != 0;
    g_fov.Value   = ini_float(L"FOV", L"Value", g_fov.Value);
    g_fov.Step    = ini_float(L"FOV", L"Step", g_fov.Step);
    g_fov.GameFOV = ini_float(L"FOV", L"GameFOV", g_prof->game_fov);
    g_fov.Recommended = ini_float(L"FOV", L"Recommended", g_fov.Recommended);
    if (!(g_fov.Recommended >= FOV_MIN && g_fov.Recommended <= FOV_MAX)) g_fov.Recommended = 90.0f;
    if (!(g_fov.Value >= FOV_MIN)) g_fov.Value = FOV_MIN;
    if (!(g_fov.Value <= FOV_MAX)) g_fov.Value = FOV_MAX;
    if (!(g_fov.Step >= 0.5f && g_fov.Step <= 20.0f)) g_fov.Step = 5.0f;
    if (!(g_fov.GameFOV >= 20.0f && g_fov.GameFOV <= 120.0f)) g_fov.GameFOV = g_prof->game_fov;
    ini_str(F, L"OwnMenuKey", L"", v, 32);     g_cfg.OwnMenuKey = parse_key(v, VK_END);
    ini_str(L"FOV", L"KeyDown", L"", v, 32);   g_fov.KeyDown   = parse_key(v, VK_F7);
    ini_str(L"FOV", L"KeyUp", L"", v, 32);     g_fov.KeyUp     = parse_key(v, VK_F8);
    ini_str(L"FOV", L"KeyToggle", L"", v, 32); g_fov.KeyToggle = parse_key(v, VK_F9);
    ini_str(L"FOV", L"KeyRecommended", L"", v, 32); g_fov.KeyRecommended = parse_key(v, VK_F10);

    // usefullscreen.txt (kept from FFVIIHook setups) next to the DLL, in the game root, or in the working folder
    if (!g_cfg.ExclusiveFullscreen) {
        wchar_t p[MAX_PATH];
        in_dir(p, L"usefullscreen.txt");               if (file_exists(p)) g_cfg.ExclusiveFullscreen = 1;
        in_dir(p, L"..\\..\\..\\usefullscreen.txt");   if (file_exists(p)) g_cfg.ExclusiveFullscreen = 1;
        if (file_exists(L"usefullscreen.txt") || file_exists(L"..\\..\\..\\usefullscreen.txt")) g_cfg.ExclusiveFullscreen = 1;
    }

    // graphics stack
    wchar_t mode[16];
    ini_str(L"Stack", L"Mode", L"Auto", mode, 16);
    g_stack = STACK_NONE;
    strcpy(g_stack_why, g_mods.d3d12 && g_mods.scskiller ? "Auto: d3d12.dll is SCSKiller's recorder; launch flags untouched"
                                                          : "Auto: no Luma or Async Shader Compile found; launch flags untouched");
    if      (_wcsicmp(mode, L"DX11") == 0) { g_stack = STACK_DX11; strcpy(g_stack_why, "Mode=DX11"); }
    else if (_wcsicmp(mode, L"DX12") == 0) { g_stack = STACK_DX12; strcpy(g_stack_why, "Mode=DX12"); }
    else if (_wcsicmp(mode, L"Off")  == 0) { g_stack = STACK_NONE; strcpy(g_stack_why, "Mode=Off; launch flags untouched"); }
    else if (g_mods.d3d12 && !g_mods.scskiller) { g_stack = STACK_DX12; strcpy(g_stack_why, "Auto: d3d12.dll (Async Shader Compile) present"); }
    else if (g_mods.luma)                  { g_stack = STACK_DX11; strcpy(g_stack_why, "Auto: Luma add-on present"); }
    else if (g_mods.luma3)                 { g_stack = STACK_DX11; strcpy(g_stack_why, "Auto: Luma 3.x present"); }
}

// --- engine feature detours ---
typedef void* (*StaticConstructObjectFn)(void* cls, void* outer, uint64_t name, uint32_t flags, uint32_t iflags,
                                         void* tmpl, uint64_t copy_transients, void* graph, uint64_t assume_archetype);
typedef void     (*ViewportInitFn)(void* vc, void* a2);
typedef uint64_t (*PakFileExistsFn)(void* self, const wchar_t* path, void** out);
typedef void     (*CVarSetFn)(void* cvar, const wchar_t* value, uint32_t flags);

static StaticConstructObjectFn p_StaticConstructObject = nullptr;
static uintptr_t       p_GEngine     = 0;     // address of the GEngine global
static uintptr_t       p_SetResCVar  = 0;     // address of the cached r.SetRes IConsoleVariable* global
static ViewportInitFn  o_ViewportInit  = nullptr;
static PakFileExistsFn o_PakFileExists = nullptr;
static void*           o_AllowLooseFile = nullptr;
static CVarSetFn       o_CVarSet       = nullptr;

static volatile LONG g_console_made = 0, g_console_skips = 0;
static void* volatile g_console_last = nullptr;

// The console class and the viewport's console slot are fixed offsets into engine objects. They are checked before
// use, so an engine layout that moved (a game update) costs the console, not the game: the class must be a live
// object, the slot must be empty (a shipping game never fills it), and what the engine built must be an object too.
static void hk_ViewportInit(void* vc, void* a2) {
    void* engine = p_GEngine ? *(void**)p_GEngine : nullptr;
    const char* skip = nullptr;
    if (engine && vc) {
        void** pcls = (void**)((uintptr_t)engine + g_prof->engine_console_class);
        void** slot = (void**)((uintptr_t)vc + g_prof->viewport_console);
        void* cls = readable(pcls, sizeof(void*)) ? *pcls : nullptr;
        if (!valid_obj(cls, 0)) skip = "the engine's console class is not where it was";
        else if (!readable(slot, sizeof(void*))) skip = "the viewport is not readable";
        else if (*slot == g_console_last && *slot) {}                    // this viewport again: its console stays
        else if (*slot && !g_listed) skip = "the viewport already has a console";   // unknown build: the slot may be something else
        else {
            void* con = p_StaticConstructObject(cls, vc, 0, 0, 0, nullptr, 0, nullptr, 0);
            if (!valid_obj(con, 0)) skip = "the engine did not build a console object";
            else {
                *slot = con; g_console_last = con;
                if (InterlockedExchange(&g_console_made, 1) == 0)
                    logln("dev console: created UConsole 0x%llX for viewport 0x%llX", (unsigned long long)con, (unsigned long long)vc);
            }
        }
    }
    if (skip && InterlockedIncrement(&g_console_skips) <= 3) logln("dev console: skipped, %s", skip);
    o_ViewportInit(vc, a2);
}

// A loose file reached through a "../../../" path is reported as not in the
// pak, so the engine reads the loose copy (this is what makes Engine.ini work).
static uint64_t hk_PakFileExists(void* self, const wchar_t* path, void** out) {
    if (out) *out = nullptr;
    if (path && wcsstr(path, L"../../../") && file_exists(path)) return 0;
    return o_PakFileExists(self, path, out);
}
static uint64_t hk_AllowLooseFile(void*, void*) { return 1; }

// KeepIniResolution. FConsoleVariable<FString>::Set(this, value, flags) is
// hooked; the game's settings code writes r.SetRes at ECVF_SetByCode, which
// outranks Engine.ini (ECVF_SetBySystemSettingsIni). The write is dropped only
// while r.SetRes currently holds a value set by an ini file, device profile or
// the command line, so the in-game resolution menu keeps working when no
// Engine.ini resolution is configured. Struct offsets are read from the hooked
// code itself at install time (see find_cvar_offsets).
static int g_cvar_flags_off = -1;      // FConsoleVariableBase::Flags
static int g_cvar_value_off = -1;      // FConsoleVariable<FString> value (TCHAR*)
static volatile LONG g_setres_logs = 0;
static void* volatile g_setres_obj = nullptr;      // r.SetRes looked up by name (no cached global found)
static volatile LONG g_setres_tries = 0;
static const LONG SETRES_TRIES = 4096;             // lookups before giving up (the CVar registers early)
static void* manager();
static inline bool manager_ok(void* m);
static void* find_cvar(void* m, const wchar_t* name);
// The r.SetRes CVar: the game's cached pointer, or (fallback) the console manager's answer, asked once.
static void* setres_cvar() {
    if (p_SetResCVar) return *(void**)p_SetResCVar;
    void* c = g_setres_obj;
    if (c || g_setres_tries >= SETRES_TRIES) return c;
    void* m = manager();
    if (!manager_ok(m)) return nullptr;
    if ((c = find_cvar(m, g_prof->setres_name)) != nullptr) { g_setres_obj = c; logln("KeepIniResolution: r.SetRes found by name"); }
    else if (InterlockedIncrement(&g_setres_tries) == SETRES_TRIES) logln("KeepIniResolution: r.SetRes not found by name; the feature is off");
    return c;
}

static const wchar_t* setres_current(void* cvar) {
    if (g_cvar_value_off < 0) return nullptr;
    const wchar_t* v = *(const wchar_t**)((uintptr_t)cvar + g_cvar_value_off);
    return (v && readable(v, 4)) ? v : nullptr;
}
static bool keepres_block(void* cvar) {
    if (g_cvar_flags_off >= 0) {
        uint32_t cur = *(uint32_t*)((uintptr_t)cvar + g_cvar_flags_off) & ECVF_SetByMask;
        return cur > ECVF_SetByScalability && cur < ECVF_SetByCode;
    }
    // fallback rule: block unless the current value is still an engine default
    const wchar_t* cur = setres_current(cvar);
    if (!cur) return false;
    return wcscmp(cur, g_prof->setres_defaults[0]) != 0 && wcscmp(cur, g_prof->setres_defaults[1]) != 0;
}
static void hk_CVarSet(void* cvar, const wchar_t* value, uint32_t flags) {
    if ((flags & ECVF_SetByMask) == ECVF_SetByCode && cvar == setres_cvar()) {
        if (keepres_block(cvar)) {
            if (InterlockedIncrement(&g_setres_logs) <= 12) {
                const wchar_t* cur = setres_current(cvar);
                logln("KeepIniResolution: kept r.SetRes %ls (game asked for %ls)", cur ? cur : L"?", value ? value : L"?");
            }
            return;
        }
        if (InterlockedIncrement(&g_setres_logs) <= 12) logln("resolution: game set r.SetRes %ls", value ? value : L"?");
    }
    o_CVarSet(cvar, value, flags);
}

// Input gating. These pass through any argument list untouched, so they are
// written in asm (tail-jump to the trampoline).
extern "C" {
BYTE  g_console_open = 0;
void* o_InputA = nullptr;
void* o_InputB = nullptr;
void* o_ConsoleState = nullptr;
void  hk_InputA(void);
void  hk_InputB(void);
void  hk_ConsoleState(void);
}
asm(R"ASM(
    .text
    .balign 16
    .globl hk_InputA
hk_InputA:
    cmpb $0, g_console_open(%rip)
    jne 1f
    jmp *o_InputA(%rip)
1:  xorl %eax, %eax
    ret
    .balign 16
    .globl hk_InputB
hk_InputB:
    cmpb $0, g_console_open(%rip)
    jne 1f
    jmp *o_InputB(%rip)
1:  xorl %eax, %eax
    ret
    .balign 16
    .globl hk_ConsoleState
hk_ConsoleState:
    testl %edx, %edx
    setne g_console_open(%rip)
    jmp *o_ConsoleState(%rip)
)ASM");

static bool patch_bytes(uintptr_t at, const void* data, size_t n) {
    DWORD old = 0;
    if (!VirtualProtect((void*)at, n, PAGE_EXECUTE_READWRITE, &old)) return false;
    memcpy((void*)at, data, n);
    VirtualProtect((void*)at, n, old, &old);
    FlushInstructionCache(GetCurrentProcess(), (void*)at, n);
    return true;
}
// Create and queue a hook; MH_ApplyQueued enables everything in one pass.
static bool hook(int k, void* detour, void** orig) {
    uintptr_t t = resolved(k);
    if (!t) return false;
    if (MH_CreateHook((void*)t, detour, orig) != MH_OK) { logln("  hook %s: MH_CreateHook failed", SLOTS[k].name); return false; }
    if (MH_QueueEnableHook((void*)t) != MH_OK)          { logln("  hook %s: MH_QueueEnableHook failed", SLOTS[k].name); return false; }
    logln("  hook %-22s at RVA 0x%llX", SLOTS[k].name, (unsigned long long)(t - g_base));
    return true;
}

// Reads the two struct offsets KeepIniResolution needs from the hooked code:
//   CanChange (first call in Set):  mov r32,[rcx+FLAGS] ... and r32,0FF000000h
//   Set itself:                     cmp [rbp+VALUE],rsi   (rbp = this)
static void find_cvar_offsets(uintptr_t set_fn) {
    const BYTE* s = (const BYTE*)set_fn;
    for (int i = 0; i + 4 <= 0x60; ++i)
        if (s[i] == 0x48 && s[i+1] == 0x39 && s[i+2] == 0x75) { g_cvar_value_off = s[i+3]; break; }
    for (int i = 0; i + 5 <= 0x30; ++i) {
        if (s[i] != 0xE8) continue;
        uintptr_t callee = rip_target(set_fn + i, 1, 5);
        if (!in_text(callee)) break;
        const BYTE* c = (const BYTE*)callee;
        for (int j = 0; j + 3 <= 0x40 && g_cvar_flags_off < 0; ++j) {
            if (c[j] != 0x8B || (c[j+1] & 0xC7) != 0x41) continue;      // mov r32,[rcx+disp8]
            int reg = (c[j+1] >> 3) & 7, disp = c[j+2];
            if (j > 0 && (c[j-1] & 0xF0) == 0x40) continue;              // REX-prefixed form: not this pattern
            for (int k = j + 3; k + 6 <= j + 24; ++k)
                if (c[k] == 0x81 && c[k+1] == (BYTE)(0xE0 | reg) && c[k+2] == 0 && c[k+3] == 0 && c[k+4] == 0 && c[k+5] == 0xFF) {
                    g_cvar_flags_off = disp; break;
                }
        }
        break;
    }
}

// --- field of view ---
//   UCameraComponent::GetCameraView fills FMinimalViewInfo for every camera the
//   player camera manager uses. The detour widens View.FOV after the original
//   ran, so FF7RemakeFix's ultrawide (hor+) correction inside it still applies:
//   both are tangent scales and commute. Cutscene cameras (UCineCameraComponent,
//   whose GetCameraView calls this one) are left alone. Scaling is done on
//   tan(FOV/2) so the game's own zooms keep their proportions: the standard
//   gameplay camera (GameFOV, 55) becomes Value, a 40 degree close-up becomes
//   proportionally wider, not a flat Value.
typedef void (*GetCameraViewFn)(void* comp, float dt, void* view);
static GetCameraViewFn o_CamView  = nullptr;
static GetCameraViewFn o_CineView = nullptr;
static volatile DWORD g_cine_tid = 0;            // thread inside a cutscene camera's GetCameraView
static volatile LONG  g_fov_live = 0;            // 1 = custom FOV active (toggle key)
static volatile float g_fov_scale = 1.0f;        // tan(Value/2) / tan(GameFOV/2)
static volatile float g_fov_value = 90.0f;
static bool g_fov_hooked = false;

static float fov_scale_for(float value, float game) {
    const double r = 3.14159265358979323846 / 360.0;
    return (float)(tan(value * r) / tan(game * r));
}
static float fov_apply(float in, float scale) {
    if (!(in > 1.0f && in < 170.0f)) return in;
    const double r = 3.14159265358979323846 / 360.0;
    double out = atan(tan(in * r) * scale) / r;
    if (out < 5.0) out = 5.0;
    if (out > 170.0) out = 170.0;
    return (float)out;
}
static void fov_set(float value) {
    if (value < FOV_MIN) value = FOV_MIN;
    if (value > FOV_MAX) value = FOV_MAX;
    g_fov_value = value;
    g_fov_scale = fov_scale_for(value, g_fov.GameFOV);
}

// The first distinct FOVs seen, logged once each, so the base (GameFOV) can be checked on a real PC.
static volatile LONG g_fov_seen_n[2] = { 0, 0 };
static int g_fov_seen[2][16];
static void fov_note(int cine, float in, float out) {
    int key = (int)lroundf(in * 10.0f);
    LONG n = g_fov_seen_n[cine];
    if (n >= 16) return;
    for (LONG i = 0; i < n; ++i) if (g_fov_seen[cine][i] == key) return;
    g_fov_seen[cine][n] = key; g_fov_seen_n[cine] = n + 1;
    if (cine) logln("fov: cutscene camera %.1f (kept)", in);
    else      logln("fov: gameplay camera %.1f -> %.1f", in, out);
}

static volatile DWORD g_cam_tick = 0;     // when the camera hook first came back from the game (patch guard)
static void hk_CamView(void* comp, float dt, void* view) {
    o_CamView(comp, dt, view);
    if (!g_cam_tick) g_cam_tick = GetTickCount() | 1;
    if (!view) return;
    float* f = (float*)((uintptr_t)view + g_prof->view_fov);
    if (g_cine_tid == GetCurrentThreadId()) { fov_note(1, *f, *f); return; }
    if (!g_fov_live) return;
    float in = *f;
    *f = fov_apply(in, g_fov_scale);
    fov_note(0, in, *f);
}
static void hk_CineView(void* comp, float dt, void* view) {
    DWORD tid = GetCurrentThreadId(), prev = g_cine_tid;
    g_cine_tid = tid;
    o_CineView(comp, dt, view);
    g_cine_tid = prev;
}

// In-game keys. Down / Up change the manual FOV (saved to the ini). Toggle (F9) resets it to the game's FOV (saved),
// so Down / Up step on from there. Recommended switches between the recommended FOV and the manual one (not saved).
static float g_fov_manual = 90.0f;        // the user's own value (Down / Up), what [FOV] Value holds
static bool  g_fov_rec = false;           // the recommended FOV is shown instead of the manual one
static void fov_save() {
    wchar_t b[32];
    _snwprintf(b, 32, L"%g", (double)g_fov_manual); b[31] = 0;
    WritePrivateProfileStringW(L"FOV", L"Value", b, g_ini);
}
enum { FK_DOWN, FK_UP, FK_TOGGLE, FK_REC, FK_COUNT };
// One key press; returns true when the manual value changed (to be saved).
static bool fov_key(int k) {
    if (k == FK_TOGGLE) {                                             // reset: the game's FOV, and Down / Up go on from it
        fov_set(g_fov.GameFOV);
        g_fov_manual = g_fov_value;
        g_fov_rec = false;
        g_fov_live = 1;
        logln("fov: reset to the game's %.1f (key)", (double)g_fov_value);
        return true;
    }
    if (k == FK_REC) {
        g_fov_rec = !(g_fov_live && g_fov_rec);
        fov_set(g_fov_rec ? g_fov.Recommended : g_fov_manual);
        g_fov_live = 1;
        logln("fov: %.1f (%s, key)", (double)g_fov_value, g_fov_rec ? "recommended" : "manual");
        return false;
    }
    fov_set(g_fov_value + (k == FK_UP ? g_fov.Step : -g_fov.Step));   // from what is on screen
    g_fov_manual = g_fov_value;
    g_fov_rec = false;
    g_fov_live = 1;
    logln("fov: %.1f (key)", (double)g_fov_value);
    return true;
}
// Hotkeys, read only while the game window has focus. Holding Down / Up repeats.
static DWORD WINAPI fov_keys(LPVOID) {
    const DWORD pid = GetCurrentProcessId();
    bool down[FK_COUNT] = {};
    DWORD held_since[FK_COUNT] = {}, last_rep[FK_COUNT] = {};
    DWORD dirty_at = 0;
    const int keys[FK_COUNT] = { g_fov.KeyDown, g_fov.KeyUp, g_fov.KeyToggle, g_fov.KeyRecommended };
    for (;;) {
        Sleep(25);
        DWORD now = GetTickCount();
        if (dirty_at && now - dirty_at > 1500) { fov_save(); dirty_at = 0; }
        HWND fg = GetForegroundWindow();
        DWORD fpid = 0;
        if (fg) GetWindowThreadProcessId(fg, &fpid);
        bool focus = fpid == pid;
        for (int k = 0; k < FK_COUNT; ++k) {
            bool d = focus && keys[k] && (GetAsyncKeyState(keys[k]) & 0x8000);
            bool fire = false;
            if (d && !down[k]) { fire = true; held_since[k] = last_rep[k] = now; }
            else if (d && k <= FK_UP && now - held_since[k] > 400 && now - last_rep[k] > 100) { fire = true; last_rep[k] = now; }
            down[k] = d;
            if (fire && fov_key(k)) dirty_at = now;
        }
    }
    return 0;
}

// --- IConsoleManager resolution ---
static uintptr_t g_mgr_slot = 0;   // address of the IConsoleManager* global
static int g_fallbacks = 0;        // patch points found by a fallback signature
static int g_held = 0;             // patch points only a fallback has, with [Advanced] Fallbacks off
static int g_feat_off = 0;         // features that are on in the ini but could not start

// The call sites vote for the global. Without a full call site, the short form (name + call) still proves the
// engine's lookup slot, and the global comes from the CVar Set function; that one is also the cross-check.
static void resolve_console_manager() {
    g_mgr_slot = 0;
    int cnt = g_site_hits < 64 ? g_site_hits : 64;
    int agree = 0, conflict = 0, lookups = 0;
    for (int i = 0; i < g_nsigs; ++i) if (g_sigs[i].def->slot == S_FINDSITE && g_sigs[i].def->kind == K_MULTI) lookups += g_sigs[i].hits;
    for (int i = 0; i < cnt; ++i) {
        uintptr_t slot = rip_target(g_sites[i], 3, 7);
        if (!in_data(slot)) continue;
        if (!g_mgr_slot) { g_mgr_slot = slot; ++agree; }
        else if (slot == g_mgr_slot) ++agree;
        else ++conflict;
    }
    uintptr_t alt = g_found[S_FINDSITE].conflict ? 0 : g_found[S_FINDSITE].seen;     // from the CVar Set function
    if (conflict) { logln("console manager: %d conflicting call sites; CVar payload disabled", conflict); g_mgr_slot = 0; }
    else if (g_mgr_slot && alt && alt != g_mgr_slot && !g_listed) {
        logln("console manager: the call sites and the CVar Set function disagree; CVar payload disabled"); g_mgr_slot = 0;
    }
    else if (g_mgr_slot) logln("console manager: global at RVA 0x%llX (%d call site(s) agree)", (unsigned long long)(g_mgr_slot - g_base), agree);
    else if (alt && lookups && g_use_fallbacks) {
        g_mgr_slot = alt; ++g_fallbacks;
        logln("console manager: global at RVA 0x%llX (fallback: from the CVar Set function, %d lookup(s) seen)", (unsigned long long)(alt - g_base), lookups);
    }
    else if (alt && lookups) { ++g_held; logln("console manager: not found (a fallback has it; fallbacks are off); CVar payload disabled"); }
    else logln("console manager: not found; CVar payload disabled");
}

// --- startup patching (runs in DllMain, before the game's WinMain) ---
enum Feat { F_CONSOLE, F_INPUT, F_LOOSE, F_RES, F_FPS, F_FS, F_FOV, FEAT_COUNT };
static const char* g_feat[FEAT_COUNT];
static void locate_all() {
    g_nsigs = 0;
    if (g_prof->sig_count > MAX_SIGS) logln("internal: %d signatures, room for %d; the last ones are not used", g_prof->sig_count, MAX_SIGS);
    for (int i = 0; i < g_prof->sig_count && g_nsigs < MAX_SIGS; ++i) {
        Sig& s = g_sigs[g_nsigs++];
        memset(&s, 0, sizeof(s));
        s.def = &g_prof->sigs[i];
        if (!compile_sig(s)) { s.anchor = -1; logln("internal: bad signature %d (%s)", i, SLOTS[s.def->slot].name); }
    }
    scan_text();
    resolve_slots();
}
static void install_features() {
    g_fallbacks = 0; g_held = 0; g_feat_off = 0;
    DWORD t0 = GetTickCount();
    locate_all();
    logln("signature scan: %lu ms over %llu MB of code", GetTickCount() - t0,
          (unsigned long long)((g_text_hi - g_text_lo) >> 20));
    int missing = 0;
    for (int k = 0; k < SLOT_COUNT; ++k) {
        const Found& f = g_found[k];
        const Sig* p = primary_sig(k);
        if (!p) continue;
        if (SLOTS[k].type == ST_SITES) { logln("  sig %-22s %d matching site(s)", SLOTS[k].name, p->hits); continue; }
        if (f.addr && !f.nth) logln("  sig %-22s found  RVA 0x%llX", SLOTS[k].name, (unsigned long long)(f.addr - g_base));
        else if (f.addr) { ++g_fallbacks; logln("  sig %-22s found  RVA 0x%llX (fallback %d)", SLOTS[k].name, (unsigned long long)(f.addr - g_base), f.nth); }
        else {
            ++missing; g_held += f.held;
            logln("  sig %-22s %s", SLOTS[k].name, f.taken ? "HOOKED by another mod (skipped)" : f.held ? "NOT FOUND (a fallback has it; fallbacks are off)" :
                  f.conflict ? "CONFLICT (skipped)" : p->hits > 1 ? "AMBIGUOUS (skipped)" : "NOT FOUND (skipped)");
        }
        if (f.addr && f.conflict) logln("  note: %s: a fallback signature points elsewhere; the listed build's own signature is used", SLOTS[k].name);
    }
    if (missing && g_mods.ffviihook)
        logln("  note: FFVIIHook (xinput1_3.dll) patches the same functions; remove it and the missing signatures should return");
    resolve_console_manager();

    for (int i = 0; i < FEAT_COUNT; ++i) g_feat[i] = "off";
    if (MH_Initialize() != MH_OK) { logln("FATAL: MinHook init failed; no game features"); g_feat_off = FEAT_COUNT; return; }

    logln("features:");
    if (g_cfg.DevConsole) {
        p_StaticConstructObject = (StaticConstructObjectFn)resolved(S_SCO);
        p_GEngine = resolved(S_GENGINE);
        uintptr_t vp = resolved(S_VIEWPORT);
        // the init registers engine delegates, so it must use the GEngine that was found
        bool ok = p_StaticConstructObject && p_GEngine && vp && code_refs(vp, p_GEngine, false) &&
                  hook(S_VIEWPORT, (void*)hk_ViewportInit, (void**)&o_ViewportInit);
        g_feat[F_CONSOLE] = ok ? "ON" : "unavailable";
        if (ok && g_cfg.ConsoleBlocksInput) {
            bool b = hook(S_CONSTATE, (void*)hk_ConsoleState, &o_ConsoleState);
            int n = 0;
            if (b) { n += hook(S_INPUTA, (void*)hk_InputA, &o_InputA); n += hook(S_INPUTB, (void*)hk_InputB, &o_InputB); }
            g_feat[F_INPUT] = (b && n == 2) ? "ON" : (b && n) ? "PARTIAL" : "unavailable";
        } else if (g_cfg.ConsoleBlocksInput) g_feat[F_INPUT] = "needs DevConsole";
    }
    if (g_cfg.LooseFiles) {
        // AllowLooseFile is what lets Engine.ini through. PakFileExists alone would hide pak files behind loose
        // copies the engine then refuses, so it is only hooked together with it.
        bool b = hook(S_LOOSE, (void*)hk_AllowLooseFile, &o_AllowLooseFile);
        bool a = b && hook(S_PAKEXISTS, (void*)hk_PakFileExists, (void**)&o_PakFileExists);
        g_feat[F_LOOSE] = a ? "ON" : b ? "PARTIAL (Engine.ini works; loose game files do not)" : "unavailable";
    }
    if (g_cfg.KeepIniResolution) {
        p_SetResCVar = resolved(S_SETRES);
        uintptr_t setfn = resolved(S_CVARSET);
        if (setfn) find_cvar_offsets(setfn);
        bool rule = g_cvar_flags_off >= 0 || g_cvar_value_off >= 0;
        bool virt = setfn && vtable_has(setfn, VTBL_SET);          // it is the Set of a CVar class, at the slot the payload calls
        bool byname = !p_SetResCVar && g_mgr_slot;                 // no cached pointer: the console manager is asked instead
        bool can = (p_SetResCVar || byname) && rule && virt;
        if (can && byname && !g_use_fallbacks) { can = false; ++g_held; }
        bool ok = can && hook(S_CVARSET, (void*)hk_CVarSet, (void**)&o_CVarSet);
        g_feat[F_RES] = !ok ? "unavailable" : byname ? "ON (r.SetRes looked up by name)" : g_cvar_flags_off >= 0 ? "ON" : "ON (fallback rule)";
        if (ok && byname) ++g_fallbacks;
        if (setfn) logln("  cvar layout: flags +0x%X, value +0x%X%s", g_cvar_flags_off, g_cvar_value_off, virt ? "" : "; not in a CVar vtable");
    }
    if (g_cfg.MaxFPSIniPriority) {
        uintptr_t at = resolved(S_MAXFPS);
        static const BYTE orig[3] = { 0x0F, 0x44, 0xC1 };   // cmove eax,ecx
        static const BYTE repl[3] = { 0x90, 0x89, 0xC8 };   // nop; mov eax,ecx  (always ECVF_SetByScalability)
        bool ok = at && memcmp((void*)at, orig, 3) == 0 && patch_bytes(at, repl, 3);
        g_feat[F_FPS] = ok ? "ON" : "unavailable";
    }
    if (g_cfg.ExclusiveFullscreen) {
        uintptr_t at = resolved(S_WINMODE);
        bool ok = at && in_rdata(at) && wide_eq_image(at, L"wf");
        if (ok) { static const wchar_t f[2] = { L'f', 0 }; ok = patch_bytes(at, f, 4); }
        g_feat[F_FS] = ok ? "ON" : "unavailable";
    }
    if (g_fov.Enabled || g_fov.Hotkeys) {
        fov_set(g_fov.Value);
        g_fov_manual = g_fov_value;
        g_fov_live = g_fov.Enabled;
        uintptr_t cam = resolved(S_CAMVIEW), cine = resolved(S_CINEVIEW);
        // the cutscene camera's function calls the camera function (Super::GetCameraView): the pair belongs together
        bool pair = cam && cine && code_refs(cine, cam, true);
        bool a = pair && hook(S_CAMVIEW, (void*)hk_CamView, (void**)&o_CamView);
        bool b = a && hook(S_CINEVIEW, (void*)hk_CineView, (void**)&o_CineView);
        static char fovst[96];
        if (a && b) _snprintf(fovst, sizeof(fovst), "%s %.0f (game %.0f)%s", g_fov.Enabled ? "ON" : "game FOV,", (double)g_fov.Value,
                              (double)g_fov.GameFOV, g_fov.Hotkeys ? ", hotkeys" : "");
        else {
            if (a) MH_RemoveHook((void*)cam);
            strcpy(fovst, cam && !cine ? "unavailable (cutscene camera not found)" :
                          cam && cine && !pair ? "unavailable (cutscene camera does not call the camera function)" : "unavailable");
        }
        fovst[sizeof(fovst)-1] = 0;
        g_feat[F_FOV] = fovst;
        g_fov_hooked = a && b;
    }
    MH_STATUS ap = MH_ApplyQueued();
    if (ap != MH_OK) logln("  WARNING: MH_ApplyQueued returned %d; hooked features may be inactive", (int)ap);

    logln("  DevConsole ............. %s", g_feat[F_CONSOLE]);
    logln("  ConsoleBlocksInput ..... %s", g_feat[F_INPUT]);
    logln("  LooseFiles (Engine.ini)  %s", g_feat[F_LOOSE]);
    logln("  KeepIniResolution ...... %s", g_feat[F_RES]);
    logln("  MaxFPSIniPriority ...... %s", g_feat[F_FPS]);
    logln("  ExclusiveFullscreen .... %s", g_feat[F_FS]);
    logln("  FOV .................... %s", g_feat[F_FOV]);
    for (int i = 0; i < FEAT_COUNT; ++i) if (!strncmp(g_feat[i], "unavailable", 11) || !strncmp(g_feat[i], "PARTIAL", 7)) ++g_feat_off;
    if (g_cfg.CVarPayload && !g_mgr_slot) ++g_feat_off;
}
// One line Materia reads to tell the user about a game update (ff7r_configurator.cpp, loader_note).
static void log_summary(bool safe) {
    logln("summary: build=%s off=%d fallback=%d held=%d safe=%d", g_listed ? "listed" : "unlisted", g_feat_off, g_fallbacks, g_held, safe ? 1 : 0);
    if (!g_listed && !safe && (g_feat_off || g_fallbacks))
        logln("note: this loader does not know this game version. %d feature(s) are off, %d patch point(s) were found by fallback. Update Materia.",
              g_feat_off, g_fallbacks);
    if (g_held) logln("note: fallbacks have %d more patch point(s). To use them: [Advanced] Fallbacks=1 (Materia: Fixes, After a game update).", g_held);
}

// --- CVar payload ---
typedef void* (*FindFn)  (void* mgr,  const wchar_t* name, char bTrack);
typedef void  (*SetFn)   (void* cvar, const wchar_t* value, unsigned flags);
typedef int   (*GetIntFn)(void* cvar);
typedef float (*GetFltFn)(void* cvar);

static void* manager() {
    if (!g_mgr_slot || !readable((void*)g_mgr_slot, sizeof(void*))) return nullptr;
    return *(void**)g_mgr_slot;
}
static inline bool manager_ok(void* m) { return valid_obj(m, VTBL_FIND); }
static void* find_cvar(void* m, const wchar_t* name) {
    FindFn f = (FindFn)*(void**)(*(uintptr_t*)m + VTBL_FIND);
    return f(m, name, 0);
}
static bool set_on(void* cv, const wchar_t* value) {
    if (!valid_obj(cv, VTBL_SET)) return false;
    SetFn s = (SetFn)*(void**)(*(uintptr_t*)cv + VTBL_SET);
    s(cv, value, ECVF_SetByConsole);
    return true;
}
static bool readback(void* cv, int& out_i, float& out_f) {
    if (!valid_obj(cv, VTBL_GETINT) || !valid_obj(cv, VTBL_GETFLOAT)) return false;
    uintptr_t vtbl = *(uintptr_t*)cv;
    out_i = ((GetIntFn)*(void**)(vtbl + VTBL_GETINT))(cv);
    out_f = ((GetFltFn)*(void**)(vtbl + VTBL_GETFLOAT))(cv);
    return true;
}

// orig: the value before the loader first set it (numeric CVars), so the Materia window can put "Game default" back.
struct Entry { const wchar_t* name; const wchar_t* val; bool once; bool applied; bool numeric; char src; bool has_orig; float orig; };
static SRWLOCK g_cvlock = SRWLOCK_INIT;   // g_entries: cvar_worker vs. the Materia window
static Entry   g_entries[MAX_ENTRIES];
static int     g_count = 0;
static wchar_t g_pool[1 << 16];
static size_t  g_pool_used = 0;
static char    g_sources[512] = "";

static const wchar_t* pool_dup(const char* s, int len) {
    int wn = MultiByteToWideChar(CP_UTF8, 0, s, len, nullptr, 0);
    if (wn <= 0 || g_pool_used + (size_t)wn + 1 >= (sizeof(g_pool)/sizeof(wchar_t))) return nullptr;
    wchar_t* dst = g_pool + g_pool_used;
    MultiByteToWideChar(CP_UTF8, 0, s, len, dst, wn);
    dst[wn] = 0;
    g_pool_used += (size_t)wn + 1;
    return dst;
}
static bool is_numeric(const wchar_t* v) {
    if (!*v) return false;
    wchar_t* end = nullptr;
    wcstod(v, &end);
    while (end && (*end == L' ' || *end == L'\t')) ++end;
    return end && *end == 0 && end != v;
}
static void add_entry(const wchar_t* name, const wchar_t* val, bool once, char src) {
    for (int i = 0; i < g_count; ++i)
        if (_wcsicmp(g_entries[i].name, name) == 0) {          // later layers override earlier ones
            g_entries[i].val = val; g_entries[i].once = once; g_entries[i].src = src;
            g_entries[i].numeric = is_numeric(val);
            return;
        }
    if (g_count >= MAX_ENTRIES) return;
    Entry& e = g_entries[g_count++];
    e.name = name; e.val = val; e.once = once; e.applied = false; e.numeric = is_numeric(val); e.src = src;
    e.has_orig = false; e.orig = 0.0f;
}
// Parses "name value", "name=value", "once: name value"; ';', '#', '//' and
// '[' start comment lines; " ;" / " #" / " //" start inline comments.
static int parse_utf8(const char* buf, long n, char src) {
    int added = 0;
    long i = 0;
    if (n >= 3 && (BYTE)buf[0] == 0xEF && (BYTE)buf[1] == 0xBB && (BYTE)buf[2] == 0xBF) i = 3;
    while (i < n) {
        long ls = i;
        while (i < n && buf[i] != '\n' && buf[i] != '\r') ++i;
        long le = i;
        while (i < n && (buf[i] == '\n' || buf[i] == '\r')) ++i;
        while (ls < le && (buf[ls] == ' ' || buf[ls] == '\t')) ++ls;
        if (le <= ls) continue;
        if (buf[ls] == ';' || buf[ls] == '#' || buf[ls] == '[' || (buf[ls] == '/' && ls + 1 < le && buf[ls+1] == '/')) continue;
        for (long c = ls + 1; c < le; ++c)
            if ((buf[c] == ';' || buf[c] == '#' || (buf[c] == '/' && c + 1 < le && buf[c+1] == '/')) &&
                (buf[c-1] == ' ' || buf[c-1] == '\t')) { le = c; break; }
        while (le > ls && (buf[le-1] == ' ' || buf[le-1] == '\t')) --le;
        if (le <= ls) continue;
        bool once = false;
        if (le - ls > 5 && _strnicmp(buf + ls, "once:", 5) == 0) {
            once = true; ls += 5;
            while (ls < le && (buf[ls] == ' ' || buf[ls] == '\t')) ++ls;
        }
        long ns = ls, ne = ls;
        while (ne < le && buf[ne] != ' ' && buf[ne] != '\t' && buf[ne] != '=') ++ne;
        long vs = ne;
        while (vs < le && (buf[vs] == ' ' || buf[vs] == '\t' || buf[vs] == '=')) ++vs;
        long ve = le;
        if (ve > vs + 1 && buf[vs] == '"' && buf[ve-1] == '"') { ++vs; --ve; }
        if (ne <= ns || vs >= ve) continue;
        const wchar_t* wn = pool_dup(buf + ns, (int)(ne - ns));
        const wchar_t* wv = pool_dup(buf + vs, (int)(ve - vs));
        if (!wn || !wv) continue;
        add_entry(wn, wv, once, src);
        ++added;
    }
    return added;
}
// Accepts UTF-8 (with or without BOM) and UTF-16 LE/BE (Notepad "Unicode").
static int parse_bytes(const char* buf, long n, char src) {
    if (n >= 2 && (((BYTE)buf[0] == 0xFF && (BYTE)buf[1] == 0xFE) || ((BYTE)buf[0] == 0xFE && (BYTE)buf[1] == 0xFF))) {
        bool be = (BYTE)buf[0] == 0xFE;
        long wn = (n - 2) / 2;
        wchar_t* w = (wchar_t*)malloc((size_t)(wn + 1) * sizeof(wchar_t));
        if (!w) return 0;
        for (long k = 0; k < wn; ++k) {
            BYTE a = (BYTE)buf[2 + 2*k], b = (BYTE)buf[3 + 2*k];
            w[k] = be ? (wchar_t)((a << 8) | b) : (wchar_t)((b << 8) | a);
        }
        int un = WideCharToMultiByte(CP_UTF8, 0, w, (int)wn, nullptr, 0, nullptr, nullptr);
        char* u = un > 0 ? (char*)malloc((size_t)un) : nullptr;
        int r = 0;
        if (u) { WideCharToMultiByte(CP_UTF8, 0, w, (int)wn, u, un, nullptr, nullptr); r = parse_utf8(u, un, src); free(u); }
        free(w);
        return r;
    }
    return parse_utf8(buf, n, src);
}
static bool read_whole(const wchar_t* path, char*& out, long& n) {
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz;
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart <= 0 || sz.QuadPart > (4 << 20)) { CloseHandle(h); return false; }
    n = (long)sz.QuadPart;
    out = (char*)malloc((size_t)n);
    DWORD got = 0;
    bool ok = out && ReadFile(h, out, (DWORD)n, &got, nullptr) && (long)got == n;
    CloseHandle(h);
    if (!ok) { free(out); out = nullptr; return false; }
    return true;
}
static void note_source(const char* tag, const wchar_t* path, int count) {
    const wchar_t* b = wcsrchr(path, L'\\'); b = b ? b + 1 : path;
    size_t len = strlen(g_sources);
    _snprintf(g_sources + len, sizeof(g_sources) - len - 1, "%s%s %ls (%d)", len ? ", " : "", tag, b, count);
}
// Returns entries read, or -1 when the file does not exist.
static int load_layer(const wchar_t* path, char src, const char* tag) {
    char* buf = nullptr; long n = 0;
    if (!read_whole(path, buf, n)) return -1;
    int c = parse_bytes(buf, n, src);
    free(buf);
    note_source(tag, path, c);
    return c;
}
static bool documents_path(wchar_t* out, const wchar_t* file) {
    // USERPROFILE\Documents (the configurator resolves redirected folders and writes next to the DLL instead)
    wchar_t up[MAX_PATH];
    DWORD got = GetEnvironmentVariableW(L"USERPROFILE", up, MAX_PATH);
    if (got == 0 || got >= MAX_PATH) return false;
    _snwprintf(out, MAX_PATH, L"%ls\\Documents\\My Games\\%ls\\Saved\\Config\\WindowsNoEditor\\%ls", up, g_prof->docs_folder, file);
    out[MAX_PATH-1] = 0;
    return true;
}
// Layering: <base>_test.txt alone when present (anti-placebo). Otherwise the
// base layer is the first that exists of <base>_dx11/_dx12.txt (by stack),
// <base>.txt, Documents\...\<base>.txt, built-in; then <base>_user.txt on top.
static void resolve_payload() {
    g_count = 0; g_pool_used = 0; g_sources[0] = 0;
    const wchar_t* B = g_prof->cvar_base;
    wchar_t p[MAX_PATH];
    _snwprintf(p, MAX_PATH, L"%ls%ls_test.txt", g_dir, B); p[MAX_PATH-1] = 0;
    if (load_layer(p, 't', "TEST") > 0) return;

    bool base = false;
    if (g_stack != STACK_NONE) {
        _snwprintf(p, MAX_PATH, L"%ls%ls_%ls.txt", g_dir, B, g_stack == STACK_DX12 ? L"dx12" : L"dx11"); p[MAX_PATH-1] = 0;
        base = load_layer(p, 's', "stack") >= 0;
    }
    if (!base) { _snwprintf(p, MAX_PATH, L"%ls%ls.txt", g_dir, B); p[MAX_PATH-1] = 0; base = load_layer(p, 'b', "base") >= 0; }
    if (!base) {
        wchar_t f[64]; _snwprintf(f, 64, L"%ls.txt", B); f[63] = 0;
        if (documents_path(p, f)) base = load_layer(p, 'b', "base") >= 0;
    }
    if (!base) {
        int c = parse_utf8(g_prof->builtin_common, (long)strlen(g_prof->builtin_common), 'i');
        const char* extra = g_stack == STACK_DX11 ? g_prof->builtin_dx11 : g_prof->builtin_dx12;
        c += parse_utf8(extra, (long)strlen(extra), 'i');
        size_t len = strlen(g_sources);
        _snprintf(g_sources + len, sizeof(g_sources) - len - 1, "built-in %s defaults (%d)", g_stack == STACK_DX11 ? "DX11" : "DX12/native", c);
    }
    _snwprintf(p, MAX_PATH, L"%ls%ls_user.txt", g_dir, B); p[MAX_PATH-1] = 0;
    load_layer(p, 'u', "user");
}
static bool close_enough(double live, double want) {
    return fabs(live - want) <= fabs(want) * 1e-4 + 1e-4;
}

// Render scale guard, for the whole session. The game writes r.ScreenPercentage itself ("r.ScreenPercentage %s"),
// and it multiplies with the dynamic resolution fraction, so a fixed scale could end up far below what Materia set.
// Every second the render CVars Materia set (payload or Materia window) are read back; a value the game changed is
// logged and set back. g_render_pct is what the Materia window shows (0 = unknown, -1 = dynamic).
static volatile LONG g_render_pct = 0, g_render_sp = 0;
// Set by the Materia window after a live scale change: the window has just switched dynamic res off; the guard turns
// it back on at the new scale a moment later. The engine only resets its dynamic-res state (and so picks up new
// min/max bounds right away) when the mode changes between game ticks.
static volatile LONG g_render_kick = 0, g_guard_on = 0;
static float cvar_now(void* m, const wchar_t* n, float dflt) {
    void* cv = find_cvar(m, n); int i; float f;
    return cv && readback(cv, i, f) ? f : dflt;
}
static void render_guard() {
    static const wchar_t* const GUARD[] = { L"r.ScreenPercentage", L"r.DynamicRes.OperationMode",
                                            L"r.DynamicRes.MinScreenPercentage", L"r.DynamicRes.MaxScreenPercentage" };
    int logs = 0; float last_sp = -1;
    InterlockedExchange(&g_guard_on, 1);
    for (;;) {
        for (int t = 0; t < 10 && !g_render_kick; ++t) Sleep(100);
        bool kick = InterlockedExchange(&g_render_kick, 0) != 0;
        if (kick) { Sleep(150); logln("render: restarting dynamic res at the new scale"); }
        void* m = manager();
        if (!manager_ok(m)) continue;
        AcquireSRWLockExclusive(&g_cvlock);
        for (int i = 0; i < g_count; ++i) {
            Entry& e = g_entries[i];
            if (!e.applied || !e.numeric) continue;
            bool guarded = false;
            for (const wchar_t* n : GUARD) if (!_wcsicmp(e.name, n)) guarded = true;
            if (!guarded) continue;
            void* cv = find_cvar(m, e.name); int li; float lf;
            if (!cv || !readback(cv, li, lf) || close_enough((double)lf, wcstod(e.val, nullptr))) continue;
            if (!kick && logs < 40) { ++logs; logln("render: game changed %ls to %g, set back to %ls", e.name, (double)lf, e.val); }
            set_on(cv, e.val);
        }
        ReleaseSRWLockExclusive(&g_cvlock);
        float sp = cvar_now(m, L"r.ScreenPercentage", 100), mode = cvar_now(m, L"r.DynamicRes.OperationMode", 0);
        float mn = cvar_now(m, L"r.DynamicRes.MinScreenPercentage", 100), mx = cvar_now(m, L"r.DynamicRes.MaxScreenPercentage", 100);
        LONG pct = mode < 0.5f ? lroundf(sp) : (fabsf(mn - mx) < 0.5f ? lroundf(mn * sp / 100.f) : -1);
        InterlockedExchange(&g_render_pct, pct); InterlockedExchange(&g_render_sp, lroundf(sp));
        if (sp != last_sp && logs < 40) { ++logs; logln("render: r.ScreenPercentage %g, dynamic res mode %g (%g-%g%%) -> %ld%%", (double)sp, (double)mode, (double)mn, (double)mx, (long)pct); last_sp = sp; }
    }
}

static DWORD WINAPI cvar_worker(LPVOID) {
    resolve_payload();
    int once_n = 0; for (int i = 0; i < g_count; ++i) if (g_entries[i].once) ++once_n;
    logln("cvars: %d entries (%d keep, %d once) from %s", g_count, g_count - once_n, once_n, g_sources);
    if (g_count == 0) logln("cvars: nothing to apply");     // the render guard still runs: the Materia window needs it

    void* m = nullptr;
    for (int i = 0; i < MANAGER_POLL_MAX; ++i) {
        m = manager();
        if (manager_ok(m)) break;
        m = nullptr;
        Sleep(MANAGER_POLL_MS);
    }
    if (!m) { logln("cvars: console manager never initialized; payload not applied"); return 0; }

    bool ready = false;
    for (int i = 0; i < REGISTRY_POLL_MAX; ++i) {
        const wchar_t* const* g = g_prof->registry_gate;
        if (find_cvar(m, g[0]) && find_cvar(m, g[1]) && find_cvar(m, g[2])) { ready = true; break; }
        Sleep(REGISTRY_POLL_MS);
    }
    if (!ready) logln("cvars: WARNING registry not populated after 2 min; applying anyway");

    int ok = 0, miss = 0, verified = 0, mismatch = 0, unread = 0, text = 0;
    AcquireSRWLockExclusive(&g_cvlock);
    for (int i = 0; i < g_count; ++i) {
        Entry& e = g_entries[i];
        void* cv = find_cvar(m, e.name);
        { int oi; float of; if (e.numeric && cv && readback(cv, oi, of)) { e.has_orig = true; e.orig = of; } }
        bool setok = set_on(cv, e.val);
        e.applied = setok;
        if (!setok) { ++miss; logln("  [miss]%s %ls = %ls  (no such CVar in this build)", e.once ? " once" : "", e.name, e.val); continue; }
        ++ok;
        if (!e.numeric) { ++text; logln("  [ok  ]%s %ls = %ls  (text value)", e.once ? " once" : "", e.name, e.val); continue; }
        int liveI; float liveF;
        if (readback(cv, liveI, liveF)) {
            bool match = close_enough((double)liveF, wcstod(e.val, nullptr));
            if (match) ++verified; else ++mismatch;
            logln("  [ok  ]%s %ls = %ls  -> live %g  [%s]", e.once ? " once" : "", e.name, e.val, (double)liveF, match ? "match" : "MISMATCH");
        } else {
            ++unread;
            logln("  [ok  ]%s %ls = %ls  -> (readback slot failed validation)", e.once ? " once" : "", e.name, e.val);
        }
    }
    ReleaseSRWLockExclusive(&g_cvlock);
    logln("cvars: initial apply %d ok, %d missing | readback %d match, %d MISMATCH, %d unread, %d text",
          ok, miss, verified, mismatch, unread, text);

    for (int c = 1; c <= g_cfg.ReassertSeconds; ++c) {
        Sleep(1000);
        void* mm = manager();
        if (!manager_ok(mm)) continue;
        AcquireSRWLockExclusive(&g_cvlock);
        for (int i = 0; i < g_count; ++i) {
            Entry& e = g_entries[i];
            if (e.once && e.applied) continue;
            bool was = e.applied;
            if (set_on(find_cvar(mm, e.name), e.val)) {
                e.applied = true;
                if (!was) logln("  late apply (second %d): %ls = %ls", c, e.name, e.val);
            }
        }
        ReleaseSRWLockExclusive(&g_cvlock);
    }
    int hold = 0; for (int i = 0; i < g_count; ++i) if (g_entries[i].applied) ++hold;
    logln("cvars: done, %d/%d held at console priority", hold, g_count);
    render_guard();
    return 0;
}

#include "materia_window.inc"
#include "materia_overlay.inc"

// --- exit guard ---
struct FindCtx { DWORD pid; HWND hwnd; };
static BOOL CALLBACK find_main_cb(HWND h, LPARAM lp) {
    FindCtx* c = (FindCtx*)lp;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid != c->pid || !IsWindowVisible(h) || GetWindow(h, GW_OWNER)) return TRUE;
    wchar_t cls[32];
    if (!GetClassNameW(h, cls, 32) || wcscmp(cls, L"UnrealWindow") != 0) return TRUE;   // not the splash or a helper window
    c->hwnd = h;
    return FALSE;
}
static HWND find_main_window(DWORD pid) {
    FindCtx c; c.pid = pid; c.hwnd = nullptr;
    EnumWindows(find_main_cb, (LPARAM)&c);
    return c.hwnd;
}
static void guard_clean_exit();
static DWORD WINAPI exit_guard(LPVOID) {
    const DWORD pid = GetCurrentProcessId();
    HWND w = nullptr;
    for (int i = 0; !w; ++i) {
        w = find_main_window(pid);
        if (!w) Sleep(i < 240 ? 250 : 1000);
    }
    logln("exit-guard: watching the game window");
    const int steps = g_cfg.ExitGuardSeconds * 1000 / GUARD_GRACE_STEP_MS;
    for (;;) {
        if (IsWindow(w)) { Sleep(GUARD_WATCH_MS); continue; }
        HWND nw = nullptr;
        for (int s = 0; s < steps && !nw; ++s) {
            Sleep(GUARD_GRACE_STEP_MS);
            nw = find_main_window(pid);
        }
        if (nw) { w = nw; continue; }
        char msg[192];
        SYSTEMTIME st; GetLocalTime(&st);
        int n = _snprintf(msg, sizeof(msg), "[%02d:%02d:%02d] exit-guard: game window closed and the process did not exit within %d s; forcing termination\r\n",
                          st.wHour, st.wMinute, st.wSecond, g_cfg.ExitGuardSeconds);
        if (n > 0) log_raw(msg, n);       // no critical section: another thread may hold it while the process hangs
        guard_clean_exit();               // the window closed first: a quit, not a crash
        TerminateProcess(GetCurrentProcess(), 0);
    }
}

// --- graphics stack: command-line override ---
//   The EXE calls ::GetCommandLineW() (KERNEL32 import) to build FCommandLine.
//   Its IAT slot is pointed at cmdline_hook, which returns the original line
//   with every renderer flag removed and the chosen one appended.
static wchar_t g_cmdline[4096];
static WINAPI LPWSTR cmdline_hook() { return g_cmdline; }

static bool is_renderer_flag(const wchar_t* t, size_t n) {
    static const wchar_t* flags[] = { L"-dx11", L"-dx12", L"-d3d11", L"-d3d12", L"-sm5", L"-vulkan", L"-opengl" };
    for (const wchar_t* f : flags) if (wcslen(f) == n && _wcsnicmp(t, f, n) == 0) return true;
    return false;
}
static void build_cmdline(const wchar_t* orig, const wchar_t* flag) {
    size_t o = 0, cap = sizeof(g_cmdline)/sizeof(g_cmdline[0]) - 16;
    const wchar_t* p = orig;
    // program path (possibly quoted) is copied verbatim
    if (*p == L'"') { do { if (o < cap) g_cmdline[o++] = *p; ++p; } while (*p && *p != L'"'); if (*p) { if (o < cap) g_cmdline[o++] = *p; ++p; } }
    else while (*p && *p != L' ' && *p != L'\t') { if (o < cap) g_cmdline[o++] = *p; ++p; }
    while (*p) {
        const wchar_t* ws = p;
        while (*p == L' ' || *p == L'\t') ++p;
        const wchar_t* ts = p;
        bool q = false;
        while (*p && (q || (*p != L' ' && *p != L'\t'))) { if (*p == L'"') q = !q; ++p; }
        if (p == ts) break;
        if (is_renderer_flag(ts, (size_t)(p - ts))) continue;
        for (const wchar_t* c = ws; c < p && o < cap; ++c) g_cmdline[o++] = *c;
    }
    g_cmdline[o++] = L' ';
    for (const wchar_t* c = flag; *c; ++c) g_cmdline[o++] = *c;
    g_cmdline[o] = 0;
}
static bool patch_iat(const char* dll, const char* fn, void* repl) {
    uintptr_t nt = g_base + (uintptr_t)*(LONG*)(g_base + 0x3C);
    DWORD rva = *(DWORD*)(nt + 0x18 + 0x70 + 8);      // import directory (PE32+)
    if (!rva) return false;
    for (IMAGE_IMPORT_DESCRIPTOR* d = (IMAGE_IMPORT_DESCRIPTOR*)(g_base + rva); d->Name; ++d) {
        if (_stricmp((const char*)(g_base + d->Name), dll) != 0) continue;
        IMAGE_THUNK_DATA64* name = (IMAGE_THUNK_DATA64*)(g_base + (d->OriginalFirstThunk ? d->OriginalFirstThunk : d->FirstThunk));
        IMAGE_THUNK_DATA64* addr = (IMAGE_THUNK_DATA64*)(g_base + d->FirstThunk);
        for (; name->u1.AddressOfData; ++name, ++addr) {
            if (IMAGE_SNAP_BY_ORDINAL64(name->u1.Ordinal)) continue;
            IMAGE_IMPORT_BY_NAME* ibn = (IMAGE_IMPORT_BY_NAME*)(g_base + name->u1.AddressOfData);
            if (strcmp((const char*)ibn->Name, fn) != 0) continue;
            uintptr_t v = (uintptr_t)repl;
            return patch_bytes((uintptr_t)&addr->u1.Function, &v, sizeof(v));
        }
    }
    return false;
}
static void report_mods() {
    logln("mods: %s%s%s%s%s%s%s%s%s",
          g_mods.luma3 ? dir_has(L"ReShade64.dll") ? "Luma 3.x with ReShade " : "Luma 3.x " : g_mods.luma ? "Luma " : "", g_mods.dlss5 ? "DLSS5 " : "",
          !g_mods.d3d12 ? "" : g_mods.scskiller ? "d3d12.dll(SCSKiller recorder) " : "d3d12.dll(AsyncShaderCompile) ",
          g_mods.renodx ? "RenoDX " : "", (g_mods.dxgi && !g_mods.luma && !g_mods.luma3) ? "dxgi.dll(ReShade) " : "",
          g_mods.asi_dsound ? "dsound.dll(ASI loader, e.g. FF7RemakeFix) " : "", g_mods.asi_winmm ? "winmm.dll(ASI loader) " : "",
          g_mods.ffviihook ? "xinput1_3.dll(FFVIIHook!) " : "", g_mods.ue4ss ? "UE4SS " : "");
    if (g_mods.luma && !g_mods.dxgi) logln("WARNING: Luma add-on found but no dxgi.dll (ReShade); Luma will not load");
    if (g_mods.luma && g_mods.renodx) logln("WARNING: Luma and RenoDX are both present. Both replace the HDR output; keep one.");
    if (g_mods.dlss5 && !g_mods.luma)   logln("WARNING: DLSS 5 add-on found but no Luma; it works on top of Luma's DLSS (DX11)");
    if (g_mods.dlss5 && !g_mods.dlssnr) logln("WARNING: DLSS 5 add-on found but no nvngx_dlssnr.dll; add it to NVIDIA files on Materia's Mods tab and press Apply");
    if (g_mods.renodx) logln("RenoDX: Streamline %s, nvngx_dlssnr.dll %s (needed for its DLAA / Frame Generation / Neural Rendering)",
                             g_mods.streamline ? "yes" : "NO", g_mods.dlssnr ? "yes" : "NO");
    if (g_mods.scskiller && g_mods.scs_chain) logln("note: SCSKiller's recorder runs alongside d3d12.scskiller-next.dll (the d3d12.dll mod it renamed)");
    if (g_mods.optiscaler) logln("note: OptiScaler found; its dxgi.dll replaces the ReShade that Luma and RenoDX load through");
    if (g_mods.ffviihook) logln("WARNING: xinput1_3.dll (FFVIIHook) is in the game folder. Remove it; this loader replaces it.");
    if (g_mods.ue4ss)     logln("note: UE4SS files found (dwmapi.dll / ue4ss). Not needed for this loader.");
}
static void apply_stack() {
    if (g_stack == STACK_NONE) { logln("stack: %s", g_stack_why); return; }
    const wchar_t* flag = g_stack == STACK_DX12 ? L"-dx12" : L"-dx11";
    build_cmdline(GetCommandLineW(), flag);
    bool ok = patch_iat("KERNEL32.dll", "GetCommandLineW", (void*)cmdline_hook);
    logln("stack: %s (%s) -> %s", g_stack == STACK_DX12 ? "DX12" : "DX11", g_stack_why,
          ok ? "launch flag forced" : "IAT patch FAILED, set the flag in the launcher instead");
    if (g_stack == STACK_DX12 && g_mods.luma)
        logln("WARNING: Luma only works in DX11 but the stack is DX12. Switch the graphics mode in Materia.");
    if (g_stack == STACK_DX12 && g_mods.dlss5)
        logln("WARNING: the DLSS 5 add-on needs Luma (DX11) but the stack is DX12. Switch the graphics mode in Materia.");
    if (g_stack == STACK_DX11 && g_mods.d3d12)
        logln(g_mods.scskiller ? "note: SCSKiller's recorder (d3d12.dll) records DX12 sessions only; in DX11 it does nothing."
                               : "note: d3d12.dll (Async Shader Compile) has no effect in DX11.");
    if (g_stack == STACK_DX11 && g_mods.renodx && !g_mods.luma && !g_mods.luma3)
        logln("note: RenoDX in DX11 needs its \"Force HDR\" option; Luma is the usual DX11 HDR choice.");
}

// --- CPU options ---
struct L3Cache { DWORD size; WORD group; KAFFINITY mask; };
// Index of the V-Cache CCD's L3 among the L3 caches, or -1 with a reason.
// Only acts when the L3 sizes differ (one CCD carries the stacked cache).
static int pick_vcache_l3(const L3Cache* l3, int n, const char** why) {
    if (n < 2) { *why = "one L3 cache; CCD affinity not needed"; return -1; }
    int big = 0, small = 0;
    for (int i = 1; i < n; ++i) { if (l3[i].size > l3[big].size) big = i; if (l3[i].size < l3[small].size) small = i; }
    if (l3[big].size == l3[small].size) { *why = "equal L3 caches (no V-Cache CCD); affinity unchanged"; return -1; }
    for (int i = 0; i < n; ++i)
        if (i != big && l3[i].size == l3[big].size) { *why = "more than one large L3; affinity unchanged"; return -1; }
    if (l3[big].group != 0) { *why = "V-Cache CCD is outside processor group 0; affinity unchanged"; return -1; }
    *why = "V-Cache CCD found";
    return big;
}
static void apply_cpu_options() {
    if (g_cfg.PriorityClass) {
        bool ok = SetPriorityClass(GetCurrentProcess(), g_cfg.PriorityClass) != 0;
        logln("cpu: process priority %s -> %s", g_cfg.PriorityClass == HIGH_PRIORITY_CLASS ? "High" : "AboveNormal", ok ? "set" : "FAILED");
    }
    if (!g_cfg.CacheCCDAffinity) return;
    DWORD len = 0;
    GetLogicalProcessorInformationEx(RelationCache, nullptr, &len);
    if (!len) return;
    BYTE* buf = (BYTE*)malloc(len);
    if (!buf) return;
    L3Cache l3[16];
    int n = 0;
    if (GetLogicalProcessorInformationEx(RelationCache, (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)buf, &len)) {
        for (DWORD off = 0; off < len; ) {
            PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX e = (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)(buf + off);
            if (e->Size == 0) break;
            if (e->Relationship == RelationCache && e->Cache.Level == 3 && n < 16) {
                l3[n].size = e->Cache.CacheSize; l3[n].group = e->Cache.GroupMask.Group; l3[n].mask = e->Cache.GroupMask.Mask; ++n;
            }
            off += e->Size;
        }
    }
    free(buf);
    const char* why = "";
    int big = pick_vcache_l3(l3, n, &why);
    if (big < 0) { logln("cpu: %s", why); return; }
    DWORD_PTR pmask = 0, smask = 0;
    GetProcessAffinityMask(GetCurrentProcess(), &pmask, &smask);
    DWORD_PTR want = (DWORD_PTR)l3[big].mask & smask;
    if (!want) return;
    bool ok = SetProcessAffinityMask(GetCurrentProcess(), want) != 0;
    logln("cpu: %s (%lu MB L3); affinity 0x%llX -> %s", why, l3[big].size >> 20, (unsigned long long)want, ok ? "set" : "FAILED");
}

// --- patch guard: game builds that are not listed in the profile ---
//   A game update can change code so far that a hook in the wrong place kills the game while it starts. The loader
//   cannot see that coming, but it can see it afterwards. On an unlisted build it notes "starting" in a small state
//   file next to the log and marks the build good ("ok") once the game window has been up for 30 seconds and the
//   camera hook (it first runs in play) for 10, or 5 minutes without it. A good build is not watched again.
//   A start that finds "starting" left over from the same build and loader (the game died first) runs in safe mode:
//   no hooks, no patches, no CVar calls, only what needs no game code (launch flag, CPU options, exit guard).
//   A quit before the start was confirmed proves nothing either way: it is noted as "quit", and three of those in a
//   row count as a failed start too (a game that gives up in an orderly way looks like a quit).
//   Safe mode stays until the game or the loader changes, or Materia's Apply deletes the file.
enum Phase { PH_NONE, PH_STARTING, PH_QUIT, PH_OK, PH_SAFE };
static const char* const PHASE_NAMES[] = { "none", "starting", "quit", "ok", "safe" };
struct GuardState { DWORD tds; char loader[16]; Phase phase; int tries; };   // tries: starts in a row without a verdict
static wchar_t g_statepath[MAX_PATH] = L"";
static GuardState g_guard = { 0, "", PH_NONE, 0 };                          // what this start wrote to the state file
static const DWORD GUARD_WINDOW_MS = 30000, GUARD_CAMERA_MS = 10000, GUARD_NO_CAMERA_MS = 300000;
static const int GUARD_QUITS = 3;

// Whether this start runs in safe mode, and what to note for the next one (PH_NONE: no file).
static bool guard_decide(const GuardState* prev, DWORD tds, const char* loader, bool listed, bool enabled, GuardState& note) {
    note.tds = tds; note.phase = PH_NONE; note.tries = 0;
    strncpy(note.loader, loader, sizeof(note.loader) - 1); note.loader[sizeof(note.loader) - 1] = 0;
    if (listed || !enabled) return false;
    bool same = prev && prev->tds == tds && strcmp(prev->loader, loader) == 0;
    Phase was = same ? prev->phase : PH_NONE;
    if (was == PH_STARTING || was == PH_SAFE || (was == PH_QUIT && prev->tries >= GUARD_QUITS)) { note.phase = PH_SAFE; return true; }
    if (was == PH_OK) { note.phase = PH_OK; return false; }
    note.phase = PH_STARTING;
    note.tries = (was == PH_QUIT ? prev->tries : 0) + 1;
    return false;
}
// The verdict is for this loader with these switches: another choice in the ini is a new start to watch.
static void guard_tag(char* out, size_t cap) {
    const int on[] = { g_cfg.DevConsole, g_cfg.ConsoleBlocksInput, g_cfg.LooseFiles, g_cfg.KeepIniResolution, g_cfg.MaxFPSIniPriority,
                       g_cfg.ExclusiveFullscreen, g_cfg.CVarPayload, g_cfg.InGameWindow, g_fov.Enabled || g_fov.Hotkeys, g_use_fallbacks, g_cfg.OwnMenu };
    unsigned bits = 0;
    for (size_t i = 0; i < sizeof(on) / sizeof(on[0]); ++i) if (on[i]) bits |= 1u << i;
    _snprintf(out, cap, "%s-%X", LOADER_VERSION, bits); out[cap - 1] = 0;
}
// A start is good once the window has been up long enough and the camera hook, which first runs in play, has run
// (cam_ms 0: not yet). Without it, a long time in the menus is enough.
static bool guard_good(DWORD window_ms, bool cam_hooked, DWORD cam_ms) {
    return window_ms >= GUARD_WINDOW_MS && (!cam_hooked || cam_ms >= GUARD_CAMERA_MS || window_ms >= GUARD_NO_CAMERA_MS);
}
static bool guard_parse(const char* text, GuardState& st) {
    unsigned tds = 0; char ver[16] = "", ph[16] = ""; int tries = 0;
    if (sscanf(text, "build=%x loader=%15s phase=%15s tries=%d", &tds, ver, ph, &tries) != 4) return false;
    st.tds = tds; strcpy(st.loader, ver); st.phase = PH_NONE; st.tries = tries;
    for (int i = PH_STARTING; i <= PH_SAFE; ++i) if (!strcmp(ph, PHASE_NAMES[i])) st.phase = (Phase)i;
    return st.phase != PH_NONE;
}
static bool guard_read(GuardState& st) {
    char* buf = nullptr; long n = 0;
    if (!g_statepath[0] || !read_whole(g_statepath, buf, n)) return false;
    std::string t(buf, (size_t)n);
    free(buf);
    return guard_parse(t.c_str(), st);
}
static void guard_write(const GuardState& st) {
    if (!g_statepath[0]) return;
    if (st.phase == PH_NONE) { DeleteFileW(g_statepath); return; }
    char line[96];
    int n = _snprintf(line, sizeof(line) - 1, "build=%08X loader=%s phase=%s tries=%d\r\n", (unsigned)st.tds, st.loader, PHASE_NAMES[st.phase], st.tries);
    HANDLE h = CreateFileW(g_statepath, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE || n <= 0) return;
    DWORD wr = 0;
    WriteFile(h, line, (DWORD)n, &wr, nullptr);
    CloseHandle(h);
}
static DWORD WINAPI guard_confirm(LPVOID) {
    const DWORD pid = GetCurrentProcessId();
    while (!find_main_window(pid)) Sleep(500);
    const DWORD t0 = GetTickCount();
    for (;;) {
        Sleep(1000);
        DWORD now = GetTickCount(), cam = g_cam_tick;
        if (guard_good(now - t0, g_fov_hooked, cam ? now - cam : 0)) break;
    }
    if (!find_main_window(pid)) return 0;
    g_guard.phase = PH_OK;
    guard_write(g_guard);
    logln("patch guard: start confirmed on this game version");
    return 0;
}
// The game was quit before the start was confirmed.
static void guard_clean_exit() {
    if (g_guard.phase == PH_STARTING) { g_guard.phase = PH_QUIT; guard_write(g_guard); }
}
// The state file sits next to the log (the game folder, or %LOCALAPPDATA% when that is read-only).
static void set_state_path() {
    wcscpy(g_statepath, g_logpath);
    wchar_t* slash = wcsrchr(g_statepath, L'\\');
    size_t dir = slash ? (size_t)(slash - g_statepath) + 1 : 0;
    if (dir + wcslen(g_prof->state_name) >= MAX_PATH) { g_statepath[0] = 0; return; }
    wcscpy(g_statepath + dir, g_prof->state_name);
}
static bool build_listed() {
    for (const KnownBuild& k : g_prof->builds) if (k.tds && k.tds == g_tds) return true;
    return false;
}

static const GameProfile* match_profile() {
    wchar_t exe[MAX_PATH];
    DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return nullptr;
    const wchar_t* b = wcsrchr(exe, L'\\'); b = b ? b + 1 : exe;
    for (int i = 0; i < PROFILE_COUNT; ++i) if (_wcsicmp(b, PROFILES[i].exe) == 0) return &PROFILES[i];
    return nullptr;
}
static const char* build_name() {
    for (const KnownBuild& k : g_prof->builds) if (k.tds && k.tds == g_tds) return k.name;
    return "unlisted build";
}
static void log_system() {
    typedef LONG (WINAPI *RtlGetVersionFn)(OSVERSIONINFOW*);
    OSVERSIONINFOW vi; memset(&vi, 0, sizeof(vi)); vi.dwOSVersionInfoSize = sizeof(vi);
    RtlGetVersionFn rgv = (RtlGetVersionFn)(void*)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
    if (rgv) rgv(&vi);
    SYSTEM_INFO si; GetSystemInfo(&si);
    logln("system: Windows %lu.%lu build %lu, %lu logical processors", vi.dwMajorVersion, vi.dwMinorVersion, vi.dwBuildNumber, si.dwNumberOfProcessors);
}

// NVIDIA's DLSS DLLs show their label when this variable is 1024, whatever the Windows-wide registry value says. Their C
// runtime copies the environment when they load, long after this. Only this process sees it, so nothing stays behind.
static void show_dlss_indicator() { if (g_cfg.DLSSIndicator) SetEnvironmentVariableW(L"__NGX_SHOW_INDICATOR", L"1024"); }

BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_DETACH && reserved) guard_clean_exit();      // the process is exiting by itself
    if (reason != DLL_PROCESS_ATTACH) return TRUE;
    g_self = (HMODULE)hinst;
    DisableThreadLibraryCalls(hinst);
    InitializeCriticalSection(&g_logcs);

    // forward to the real System32 DLL of our own file name (version.dll or xinput1_3.dll)
    const ProxyDll* px = &PROXIES[0];
    {
        wchar_t me[MAX_PATH];
        DWORD k = GetModuleFileNameW(hinst, me, MAX_PATH);
        const wchar_t* b = (k && k < MAX_PATH) ? wcsrchr(me, L'\\') : nullptr;
        for (const ProxyDll& p : PROXIES) if (b && _wcsicmp(b + 1, p.name) == 0) px = &p;
        g_proxy_name = px->name;
    }
    wchar_t sys[MAX_PATH];
    UINT n = GetSystemDirectoryW(sys, MAX_PATH);
    if (n > 0 && n < MAX_PATH) {
        wchar_t real[MAX_PATH];
        _snwprintf(real, MAX_PATH, L"%ls\\%ls", sys, px->name); real[MAX_PATH-1] = 0;
        HMODULE rv = LoadLibraryW(real);
        if (rv) for (int i = 0; i < px->count; ++i) {
            const Fwd& f = px->fwd[i];
            FARPROC p = GetProcAddress(rv, f.name ? f.name : (LPCSTR)(uintptr_t)f.ordinal);
            if (p) *f.slot = (void*)p;
        }
    }
    const GameProfile* prof = match_profile();
    if (!prof) return TRUE;                // launcher shims, crash reporter etc.: plain forwarder
    // A second copy (version.dll and xinput1_3.dll both present) only forwards.
    {
        wchar_t tag[32], cur[32];
        _snwprintf(cur, 32, L"%lu", GetCurrentProcessId()); cur[31] = 0;
        if (GetEnvironmentVariableW(L"FF7R_LOADER_PID", tag, 32) && wcscmp(tag, cur) == 0) return TRUE;
        SetEnvironmentVariableW(L"FF7R_LOADER_PID", cur);
    }
    g_prof = prof;

    dll_dir(g_dir, MAX_PATH);
    _snwprintf(g_logpath, MAX_PATH, L"%ls%ls", g_dir, g_prof->log_name); g_logpath[MAX_PATH-1] = 0;
    DeleteFileW(g_logpath);
    if (!log_writable()) {                 // protected game folder (Program Files): log to %LOCALAPPDATA% instead
        wchar_t la[MAX_PATH], dir[MAX_PATH];
        DWORD k = GetEnvironmentVariableW(L"LOCALAPPDATA", la, MAX_PATH);
        if (k > 0 && k < MAX_PATH - 64) {
            _snwprintf(dir, MAX_PATH, L"%ls\\%ls", la, g_prof->appdata_dir); dir[MAX_PATH-1] = 0;
            CreateDirectoryW(dir, nullptr);
            _snwprintf(g_logpath, MAX_PATH, L"%ls\\%ls", dir, g_prof->log_name); g_logpath[MAX_PATH-1] = 0;
            DeleteFileW(g_logpath);
        }
    }

    g_base = (uintptr_t)GetModuleHandleW(nullptr);
    if (!parse_module(g_base)) { logln("FATAL: could not parse game headers"); return TRUE; }
    scan_mods();
    load_config();
    show_dlss_indicator();
    g_listed = build_listed();
    set_state_path();
    GuardState prev;
    char tag[16];
    guard_tag(tag, sizeof(tag));
    bool have_prev = guard_read(prev);
    bool safe = guard_decide(have_prev ? &prev : nullptr, g_tds, tag, g_listed, g_cfg.SafeMode != 0, g_guard);
    guard_write(g_guard);
    logln("FF7R Loader v" LOADER_VERSION " (%ls) | %s | TimeDateStamp 0x%08X (%s) | base 0x%llX",
          g_proxy_name, g_prof->title, (unsigned)g_tds, build_name(), (unsigned long long)g_base);
    log_system();
    report_mods();
    apply_stack();
    apply_cpu_options();
    if (safe) logln("SAFE MODE: the game did not get through its last start with this loader, which does not know this game version, "
                    "so the loader's game features are off. Update Materia, or press Apply in Materia to try again.");
    else install_features();
    log_summary(safe);

    if (safe) {}
    else if (g_cfg.CVarPayload && g_mgr_slot) {
        HANDLE h = CreateThread(nullptr, 0, cvar_worker, nullptr, 0, nullptr);
        if (h) CloseHandle(h);
    } else if (!g_cfg.CVarPayload) logln("cvars: CVarPayload=0, payload disabled");
    if (g_fov_hooked && g_fov.Hotkeys) {
        HANDLE k = CreateThread(nullptr, 0, fov_keys, nullptr, 0, nullptr);
        if (k) CloseHandle(k);
    }
    const bool own = g_cfg.OwnMenu != 0;
    if (safe) {}
    else if (g_cfg.InGameWindow || own) {
        HANDLE w = CreateThread(nullptr, 0, win_thread, nullptr, 0, nullptr);
        if (w) CloseHandle(w);
    } else logln("window: InGameWindow=0, no Materia window");
    if (!safe && own) {
        HANDLE m = CreateThread(nullptr, 0, ovl_thread, nullptr, 0, nullptr);
        if (m) CloseHandle(m);
    }
    if (g_guard.phase == PH_STARTING) {
        HANDLE c = CreateThread(nullptr, 0, guard_confirm, nullptr, 0, nullptr);
        if (c) CloseHandle(c);
    }
    if (g_cfg.ExitGuard) {
        HANDLE g = CreateThread(nullptr, 0, exit_guard, nullptr, 0, nullptr);
        if (g) CloseHandle(g);
        logln("exit-guard: armed (%d s)", g_cfg.ExitGuardSeconds);
    }
    return TRUE;
}

#ifdef FF7R_TEST
// Offline test harness: maps a game EXE as an image (no imports resolved, no
// game code run) and exercises the scanner, the patches and the pure logic.
static int g_fail = 0;
#define CHECK(c, ...) do { if (c) logln("PASS " __VA_ARGS__); else { ++g_fail; logln("FAIL " __VA_ARGS__); } } while (0)

static void* g_last_set_cvar = nullptr;
static const wchar_t* g_last_set_val = nullptr;
static void stub_set(void* cvar, const wchar_t* value, uint32_t) { g_last_set_cvar = cvar; g_last_set_val = value; }

static const Entry* find_entry(const wchar_t* name) {
    for (int i = 0; i < g_count; ++i) if (_wcsicmp(g_entries[i].name, name) == 0) return &g_entries[i];
    return nullptr;
}
static void write_file(const wchar_t* name, const void* data, size_t n) {
    wchar_t p[MAX_PATH]; in_dir(p, name);
    HANDLE h = CreateFileW(p, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    DWORD wr; WriteFile(h, data, (DWORD)n, &wr, nullptr); CloseHandle(h);
}
static void del_file(const wchar_t* name) { wchar_t p[MAX_PATH]; in_dir(p, name); DeleteFileW(p); }
static void write_str(const wchar_t* name, const char* s) { write_file(name, s, strlen(s)); }


// ---- a stand-in game image, laid out from the profile's own signature table ----
//   Every host slot becomes a "function": each signature's fixed bytes at its offset (SigDef host / at), the
//   rip-relative operands wired to stand-in globals and strings, a function table (.pdata, with one chunked function)
//   and a CVar vtable. It lets the scanner, the checks and the degrade rules run without the game, and it fails when
//   two signatures of the table contradict each other.
namespace fake {
const DWORD TEXT = 0x1000, TEXT_SIZE = 0x20000, RDATA = 0x30000, DATA = 0x40000, PDATA = 0x50000, SEC = 0x8000, SIZE = 0x60000;
const DWORD G_ENGINE = DATA + 0x100, G_SETRES = DATA + 0x108, G_MGR = DATA + 0x110, G_OTHER = DATA + 0x180;
const DWORD R_MAXFPS = RDATA + 0x100, R_VSYNC = RDATA + 0x140, R_OTHERNAME = RDATA + 0x180, R_WF = RDATA + 0x1C0, R_UNWIND = RDATA + 0x200,
            R_VTABLE = RDATA + 0x400;
BYTE* img = nullptr;
BYTE* set = nullptr;                    // which image bytes a signature fixed
DWORD fn[SLOT_COUNT + 2];               // RVA of each host's function; [SLOT_COUNT] CanChange, [SLOT_COUNT + 1] a decoy
DWORD fsize[SLOT_COUNT + 2];
DWORD stamp = 0x698BA49C;
int   clashes = 0;
const int CANCHANGE = SLOT_COUNT, DECOY = SLOT_COUNT + 1;
// bytes of the game the signatures do not cover but the loader reads (find_cvar_offsets)
const struct { int host, at; const char* pat; } EXTRA[] = {
    { S_CVARSET, 0x31, "48 39 75 68" },                                  // cmp [rbp+68h],rsi: the value's offset
    { CANCHANGE, 0x00, "8B 69 18 44 8B FA 81 E5 00 00 00 FF C3" },       // mov ebp,[rcx+18h] ... and ebp,0FF000000h: the flags' offset
};
void put32(DWORD rva, DWORD v) { memcpy(img + rva, &v, 4); }
void put64(DWORD rva, uint64_t v) { memcpy(img + rva, &v, 8); }
void rel32(DWORD at, DWORD next, DWORD target) { put32(at, target - next); }
void wstr(DWORD rva, const wchar_t* w) { memcpy(img + rva, w, (wcslen(w) + 1) * sizeof(wchar_t)); }
void overlay(DWORD rva, const char* pat) {
    Sig t; SigDef d = { 0, K_AT, 0, 0, 0, 0, pat }; t.def = &d;
    if (!compile_sig(t)) { ++clashes; return; }
    for (int j = 0; j < t.len; ++j) {
        if (!t.mask[j]) continue;
        if (set[rva + j] && img[rva + j] != t.bytes[j]) ++clashes;
        img[rva + j] = t.bytes[j]; set[rva + j] = 1;
    }
}
int pat_len(const char* pat) { Sig t; SigDef d = { 0, K_AT, 0, 0, 0, 0, pat }; t.def = &d; compile_sig(t); return t.len; }
void site(DWORD rva, DWORD name) {       // a FindConsoleVariable call site
    overlay(rva, "48 8B 0D ?? ?? ?? ?? 48 8B 01 48 8D 15 ?? ?? ?? ?? FF 90 90 00 00 00");
    rel32(rva + 3, rva + 7, G_MGR); rel32(rva + 13, rva + 17, name);
}
void build() {
    if (!img) { img = (BYTE*)VirtualAlloc(nullptr, SIZE, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE); set = (BYTE*)malloc(SIZE); }
    memset(img, 0, SIZE); memset(set, 0, SIZE); clashes = 0;
    memset(img + TEXT, 0xCC, TEXT_SIZE);
    // headers
    img[0] = 'M'; img[1] = 'Z'; put32(0x3C, 0x80);
    DWORD nt = 0x80; put32(nt, 0x00004550);
    *(WORD*)(img + nt + 4) = 0x8664; *(WORD*)(img + nt + 6) = 4; put32(nt + 8, stamp); *(WORD*)(img + nt + 0x14) = 0xF0;
    *(WORD*)(img + nt + 0x18) = 0x20B; put32(nt + 0x18 + 0x38, SIZE);
    const struct { const char* n; DWORD va, size; } secs[4] = { { ".text", TEXT, TEXT_SIZE }, { ".rdata", RDATA, SEC }, { ".data", DATA, SEC }, { ".pdata", PDATA, 0x1000 } };
    for (int i = 0; i < 4; ++i) { BYTE* sh = img + nt + 0x108 + i * 0x28; strcpy((char*)sh, secs[i].n); memcpy(sh + 8, &secs[i].size, 4); memcpy(sh + 0xC, &secs[i].va, 4); }
    // functions: size from the signatures they host
    const GameProfile* P = g_prof;
    for (int h = 0; h < SLOT_COUNT + 2; ++h) fsize[h] = 0;
    for (int i = 0; i < P->sig_count; ++i) { DWORD e = P->sigs[i].at + pat_len(P->sigs[i].pat); if (e > fsize[P->sigs[i].host]) fsize[P->sigs[i].host] = e; }
    for (const auto& x : EXTRA) { DWORD e = x.at + pat_len(x.pat); if (e > fsize[x.host]) fsize[x.host] = e; }
    fsize[S_FINDSITE] = 0xC0; fsize[DECOY] = 0x80;
    DWORD cur = TEXT + 0x100, np = 0;
    put32(R_UNWIND, 0x00000001);                                           // UNWIND_INFO: version 1, no flags, no codes
    for (int h = 0; h < SLOT_COUNT + 2; ++h) {
        if (!fsize[h]) { fn[h] = 0; continue; }
        fsize[h] = (fsize[h] + 0x18) & ~0xFu;
        fn[h] = cur; memset(img + cur, 0x90, fsize[h]); img[cur + fsize[h] - 1] = 0xC3;
        if (h == S_CVARSET) {                                              // two chunks, like the game's: the second chained to the first
            DWORD un = R_UNWIND + 0x20;
            put32(un, 0x00000021); put32(un + 4, cur); put32(un + 8, cur + 0x22); put32(un + 12, R_UNWIND);
            put32(PDATA + np * 12, cur); put32(PDATA + np * 12 + 4, cur + 0x22); put32(PDATA + np * 12 + 8, R_UNWIND); ++np;
            put32(PDATA + np * 12, cur + 0x22); put32(PDATA + np * 12 + 4, cur + fsize[h]); put32(PDATA + np * 12 + 8, un); ++np;
        } else { put32(PDATA + np * 12, cur); put32(PDATA + np * 12 + 4, cur + fsize[h]); put32(PDATA + np * 12 + 8, R_UNWIND); ++np; }
        cur += fsize[h] + 0x40;
    }
    put32(nt + 0x18 + 0x70 + 3 * 8, PDATA); put32(nt + 0x18 + 0x70 + 3 * 8 + 4, np * 12);
    // the signatures' bytes, then their operands
    for (int i = 0; i < P->sig_count; ++i) if (P->sigs[i].kind != K_MULTI) overlay(fn[P->sigs[i].host] + P->sigs[i].at, P->sigs[i].pat);
    for (const auto& x : EXTRA) overlay(fn[x.host] + x.at, x.pat);
    for (int i = 0; i < P->sig_count; ++i) {
        const SigDef& d = P->sigs[i];
        if (d.kind != K_RIP) continue;
        DWORD at = fn[d.host] + d.at;
        DWORD target = d.slot == S_GENGINE ? G_ENGINE : d.slot == S_SETRES ? G_SETRES : d.slot == S_FINDSITE ? G_MGR :
                       d.slot == S_WINMODE ? R_WF : fn[d.slot];
        rel32(at + d.a, at + d.b, target);
    }
    rel32(fn[S_CVARSET] + 0x16, fn[S_CVARSET] + 0x1A, fn[CANCHANGE]);      // the Set function's first call: CanChange
    wstr(R_MAXFPS, P->probe_cvars[0]); wstr(R_VSYNC, P->probe_cvars[1]); wstr(R_OTHERNAME, L"r.Other"); wstr(R_WF, L"wf");
    site(fn[S_FINDSITE], R_MAXFPS); site(fn[S_FINDSITE] + 0x20, R_VSYNC); site(fn[S_FINDSITE] + 0x40, R_VSYNC);
    site(fn[S_FINDSITE] + 0x60, R_OTHERNAME);                              // another CVar: not a probe, must be ignored
    for (int i = 0; i < 16; ++i) put64(R_VTABLE + i * 8, (uint64_t)(uintptr_t)(img + fn[i == 12 ? S_CVARSET : S_SCO]));
}
void use() {                              // the loader now sees this image as the game
    g_base = (uintptr_t)img; parse_module(g_base); g_listed = build_listed();
}
inline uintptr_t va(DWORD rva) { return (uintptr_t)img + rva; }
void wipe(int host) { memset(img + fn[host], 0xCC, fsize[host]); }
// A changed prologue that still decodes: the first instruction uses another register.
void new_prologue(int host) { BYTE& b = img[fn[host]]; b = b == 0x48 ? 0x4C : b == 0x4C ? 0x48 : (BYTE)(b ^ 1); }
}

// Wine maps an exe that is loaded as a data image without applying its relocations, so the pointers in its tables
// (vtables) still name the preferred base. The game's own start relocates; this does the same for the test.
static void test_relocate(uintptr_t base) {
    uintptr_t nt = base + (uintptr_t)*(LONG*)(base + 0x3C);
    uint64_t* pref = (uint64_t*)(nt + 0x18 + 0x18);
    int64_t delta = (int64_t)(base - *pref);
    DWORD rva = *(DWORD*)(nt + 0x18 + 0x70 + 5 * 8), size = *(DWORD*)(nt + 0x18 + 0x70 + 5 * 8 + 4);
    if (!delta || !rva) return;
    for (BYTE* blk = (BYTE*)base + rva, *end = blk + size; blk + 8 <= end; ) {
        DWORD page = *(DWORD*)blk, bsz = *(DWORD*)(blk + 4), old = 0;
        if (bsz < 8) break;
        VirtualProtect((void*)(base + page), 0x1008, PAGE_EXECUTE_READWRITE, &old);
        for (WORD* e = (WORD*)(blk + 8); (BYTE*)e < blk + bsz; ++e)
            if ((*e >> 12) == IMAGE_REL_BASED_DIR64) *(int64_t*)(base + page + (*e & 0xFFF)) += delta;
        VirtualProtect((void*)(base + page), 0x1008, old, &old);
        blk += bsz;
    }
    DWORD old = 0;
    VirtualProtect(pref, 8, PAGE_READWRITE, &old); *pref = base; VirtualProtect(pref, 8, old, &old);
    logln("TEST relocated the mapped image by 0x%llX", (unsigned long long)delta);
}

static void test_reset() {
    MH_Uninitialize();
    p_StaticConstructObject = nullptr; p_GEngine = 0; p_SetResCVar = 0; g_mgr_slot = 0; g_setres_obj = nullptr;
    o_ViewportInit = nullptr; o_PakFileExists = nullptr; o_AllowLooseFile = nullptr; o_CVarSet = nullptr;
    o_InputA = o_InputB = o_ConsoleState = nullptr; o_CamView = o_CineView = nullptr;
    g_cvar_flags_off = g_cvar_value_off = -1; g_fov_hooked = false; g_setres_tries = 0;
    g_use_fallbacks = 1;               // the scenarios run with [Advanced] Fallbacks=1 unless they say otherwise
    g_console_made = 0; g_console_skips = 0; g_console_last = nullptr;
}
static bool hooked(int slot) { return fake::img[fake::fn[slot]] == 0xE9; }
static bool feat(int f, const char* starts) { return strncmp(g_feat[f], starts, strlen(starts)) == 0; }
// One "game update": a fresh image, the change, then the loader's whole startup pass over it.
template <class F> static void scenario(const char* what, bool listed, F change) {
    test_reset();
    fake::stamp = listed ? 0x698BA49C : 0x70000001;
    fake::build(); change(); fake::use();
    logln("--- stand-in image: %s (%s build)", what, listed ? "listed" : "unlisted");
    install_features();
    log_summary(false);
}
static int g_built = 0;
static void* fake_sco(void*, void*, uint64_t, uint32_t, uint32_t, void*, uint64_t, void*, uint64_t) { ++g_built; return (void*)(fake::va(fake::DATA + 0x300)); }

static void synthetic_tests() {
    using namespace fake;
    const GameProfile* P = g_prof;
    g_cfg.ExclusiveFullscreen = 1;

    // the table against itself
    scenario("as shipped", true, [] {});
    CHECK(clashes == 0, "signature table: no two entries contradict each other (%d clash(es))", clashes);
    { bool all = true, agree = true;
      for (int k = 0; k < SLOT_COUNT; ++k) if (SLOTS[k].type != ST_SITES && !(g_found[k].addr && g_found[k].nth == 0 && !g_found[k].conflict)) { all = false; logln("  slot %s", SLOTS[k].name); }
      for (int i = 0; i < g_nsigs; ++i) { const Sig& q = g_sigs[i]; if (q.def->kind == K_MULTI) continue;
          if (candidate(q) != g_found[q.def->slot].seen) { agree = false; logln("  entry %d (%s) hits %d", i, SLOTS[q.def->slot].name, q.hits); } }
      CHECK(all, "stand-in image: every slot found by its primary signature");
      CHECK(agree, "stand-in image: every fallback alone gives the same address as the primary"); }
    CHECK(resolved(S_SCO) == va(fn[S_SCO]) && resolved(S_GENGINE) == va(G_ENGINE) && resolved(S_SETRES) == va(G_SETRES) &&
          resolved(S_WINMODE) == va(R_WF) && resolved(S_MAXFPS) == va(fn[S_MAXFPS] + 0x2B) && resolved(S_CAMVIEW) == va(fn[S_CAMVIEW]),
          "functions, globals, the string and the patch site resolve to where they were put");
    CHECK(g_mgr_slot == va(G_MGR) && primary_sig(S_FINDSITE)->hits == 3, "console manager: 3 call sites vote, the non-probe site is ignored (%d)", primary_sig(S_FINDSITE)->hits);
    CHECK(func_start(va(fn[S_CVARSET] + 0x80)) == va(fn[S_CVARSET]) && func_start(va(fn[S_LOOSE] + 5)) == va(fn[S_LOOSE]) &&
          func_start(va(fn[S_LOOSE] + fsize[S_LOOSE] + 8)) == 0, "function table: chunk chained to its function, plain function, gap");
    CHECK(feat(F_CONSOLE, "ON") && feat(F_INPUT, "ON") && feat(F_LOOSE, "ON") && feat(F_RES, "ON") && !strcmp(g_feat[F_RES], "ON") &&
          feat(F_FPS, "ON") && feat(F_FS, "ON") && feat(F_FOV, "game FOV") && g_feat_off == 0 && g_fallbacks == 0, "as shipped: every feature on, no fallback used");
    CHECK(hooked(S_VIEWPORT) && hooked(S_CONSTATE) && hooked(S_INPUTA) && hooked(S_INPUTB) && hooked(S_LOOSE) && hooked(S_PAKEXISTS) &&
          hooked(S_CVARSET) && hooked(S_CAMVIEW) && hooked(S_CINEVIEW) && !hooked(S_SCO), "as shipped: nine hooks in place");
    CHECK(g_cvar_flags_off == 0x18 && g_cvar_value_off == 0x68, "cvar layout read from the stand-in code");
    CHECK(img[fn[S_MAXFPS] + 0x2B] == 0x90 && wcscmp((wchar_t*)(img + R_WF), L"f") == 0, "frame cap patch and window mode string applied");

    // game updates
    static const int FRAME[] = { S_SCO, S_PAKEXISTS, S_INPUTA, S_INPUTB, S_CAMVIEW };
    static const int FRAME_AT[] = { 0x13, 0x19, 0x1B, 0x1B, 0x10 };       // an immediate of sub rsp / lea rbp in each prologue
    scenario("stack frames grew", false, [] { for (int i = 0; i < 5; ++i) img[fn[FRAME[i]] + FRAME_AT[i]] ^= 0x40; });
    { bool fb = true; for (int k : FRAME) if (!(g_found[k].addr == va(fn[k]) && g_found[k].nth == 1)) fb = false;
      CHECK(fb && g_fallbacks == 5 && g_feat_off == 0 && hooked(S_INPUTB) && feat(F_FOV, "game FOV"), "frame sizes changed: the relaxed prologues find all five, features stay on (%d fallbacks)", g_fallbacks); }

    static const int FUNCS[] = { S_SCO, S_VIEWPORT, S_PAKEXISTS, S_LOOSE, S_INPUTA, S_INPUTB, S_CVARSET, S_CONSTATE, S_CAMVIEW, S_CINEVIEW };
    scenario("prologues recompiled", false, [] { for (int k : FUNCS) new_prologue(k); });
    { bool fb = true; for (int k : FUNCS) if (!(g_found[k].addr == va(fn[k]) && g_found[k].nth >= 1)) { fb = false; logln("  slot %s", SLOTS[k].name); }
      CHECK(fb && g_feat_off == 0 && hooked(S_CVARSET) && hooked(S_CINEVIEW), "prologues changed: anchors inside each function lead back to its start, features stay on"); }

    scenario("prologues recompiled, fallbacks off", false, [] { for (int k : FUNCS) new_prologue(k); g_use_fallbacks = 0; });
    CHECK(!resolved(S_SCO) && !resolved(S_CAMVIEW) && feat(F_CONSOLE, "unavailable") && feat(F_FOV, "unavailable") && !hooked(S_LOOSE) && feat(F_FPS, "ON"),
          "fallbacks off (the default): a fallback is never hooked");
    CHECK(g_found[S_SCO].held && g_found[S_SCO].seen == va(fn[S_SCO]) && g_held == 10 && g_fallbacks == 0, "fallbacks off: the log counts what they would add (%d)", g_held);

    scenario("one input handler gone", false, [] { wipe(S_INPUTB); });
    CHECK(!resolved(S_INPUTB) && feat(F_INPUT, "PARTIAL") && feat(F_CONSOLE, "ON") && feat(F_LOOSE, "ON") && feat(F_FOV, "game FOV") && g_feat_off == 1,
          "a function that is gone turns off its own feature only");

    scenario("AllowLooseFile gone", false, [] { wipe(S_LOOSE); });
    CHECK(feat(F_LOOSE, "unavailable") && !hooked(S_PAKEXISTS) && resolved(S_PAKEXISTS), "no AllowLooseFile: PakFileExists is not hooked on its own");
    scenario("PakFileExists gone", false, [] { wipe(S_PAKEXISTS); });
    CHECK(feat(F_LOOSE, "PARTIAL") && hooked(S_LOOSE), "no PakFileExists: Engine.ini still gets through");

    auto move_anchor = [] {                // SCO's in-function anchor now sits in another function
        const SigDef* a = nullptr; for (int i = 0; i < g_prof->sig_count; ++i) if (g_prof->sigs[i].slot == S_SCO && g_prof->sigs[i].kind == K_INFUNC) a = &g_prof->sigs[i];
        memset(img + fn[S_SCO] + a->at, 0x90, 8); overlay(fn[DECOY] + 0x20, a->pat); };
    scenario("signatures disagree", true, move_anchor);
    CHECK(resolved(S_SCO) == va(fn[S_SCO]) && g_found[S_SCO].conflict && feat(F_CONSOLE, "ON"), "listed build, signatures disagree: the primary stands");
    scenario("signatures disagree", false, move_anchor);
    CHECK(!resolved(S_SCO) && g_found[S_SCO].conflict && feat(F_CONSOLE, "unavailable") && !hooked(S_VIEWPORT) && feat(F_LOOSE, "ON"),
          "unlisted build, signatures disagree: the slot stays empty, its feature off");

    scenario("signatures disagree, fallbacks off", false, [&] { move_anchor(); g_use_fallbacks = 0; });
    CHECK(!resolved(S_SCO) && g_found[S_SCO].conflict && feat(F_CONSOLE, "unavailable") && !hooked(S_VIEWPORT), "fallbacks off: they still check the primary");
    scenario("primary gone, fallbacks disagree", true, [&] { img[fn[S_SCO] + 0x13] ^= 0x40; move_anchor(); });
    CHECK(!resolved(S_SCO) && g_found[S_SCO].conflict && feat(F_CONSOLE, "unavailable"), "listed build, no primary and two fallbacks disagree: none is used");

    scenario("another mod's hook on AllowLooseFile", true, [] { img[fn[S_LOOSE]] = 0xE9; put32(fn[S_LOOSE] + 1, 0x1000); });
    CHECK(g_found[S_LOOSE].taken && !resolved(S_LOOSE) && !o_AllowLooseFile && feat(F_LOOSE, "unavailable") && !hooked(S_PAKEXISTS),
          "a function another mod hooked is left alone, not hooked a second time");

    scenario("prologue bytes inside another function", false, [] {
        wipe(S_LOOSE); memset(img + fn[DECOY], 0x90, fsize[DECOY]); overlay(fn[DECOY] + 0x10, primary_sig(S_LOOSE)->def->pat); });
    CHECK(!resolved(S_LOOSE) && feat(F_LOOSE, "unavailable"), "a match that is not a function start is never hooked");

    scenario("Set left the CVar vtable", false, [] { put64(R_VTABLE + 12 * 8, (uint64_t)va(fn[S_SCO])); });
    CHECK(resolved(S_CVARSET) && feat(F_RES, "unavailable") && !hooked(S_CVARSET), "CVar Set not at its vtable slot: KeepIniResolution off");

    scenario("cutscene camera calls something else", false, [] { rel32(fn[S_CINEVIEW] + 39, fn[S_CINEVIEW] + 43, fn[DECOY]); });
    CHECK(resolved(S_CINEVIEW) && feat(F_FOV, "unavailable") && !hooked(S_CAMVIEW) && !hooked(S_CINEVIEW) && !g_fov_hooked,
          "cutscene camera does not call the camera function: FOV off, no hook (%s)", g_feat[F_FOV]);

    auto other_engine = [] { DWORD at = fn[S_GENGINE] + primary_sig(S_GENGINE)->def->at; rel32(at + 3, at + 7, G_OTHER); };
    scenario("GEngine site loads another global", true, other_engine);
    CHECK(resolved(S_GENGINE) == va(G_OTHER) && feat(F_CONSOLE, "unavailable") && !hooked(S_VIEWPORT), "listed build: the viewport init must use the GEngine that was found");
    scenario("GEngine site loads another global", false, other_engine);
    CHECK(!resolved(S_GENGINE) && feat(F_CONSOLE, "unavailable"), "unlisted build: two different GEngine globals, none used");

    scenario("call sites reshaped", false, [] { for (int i = 0; i < 4; ++i) img[fn[S_FINDSITE] + i * 0x20 + 7] = 0x49; });   // mov rax,[rcx] -> another register form
    CHECK(g_mgr_slot == va(G_MGR) && primary_sig(S_FINDSITE)->hits == 0 && g_fallbacks == 1 && g_feat_off == 0, "no full call site: the manager comes from the CVar Set function, the lookup call is still proven");
    scenario("lookup call changed", false, [] { for (int i = 0; i < 4; ++i) img[fn[S_FINDSITE] + i * 0x20 + 19] = 0x98; });   // call [rax+98h]
    CHECK(g_mgr_slot == 0 && g_feat_off == 1, "lookup slot not proven: no CVar calls at all");

    // r.SetRes by name when the game's cached pointer is not found
    scenario("settings code rewritten", false, [] { wipe(S_SETRES); });
    CHECK(!p_SetResCVar && feat(F_RES, "ON (r.SetRes looked up by name)") && hooked(S_CVARSET) && feat(F_FS, "unavailable"), "no cached r.SetRes pointer: looked up by name instead (%s)", g_feat[F_RES]);
    {
        // a console manager whose FindConsoleVariable returns the stand-in CVar: mov rax,imm64; ret
        BYTE* cv = img + DATA + 0x200; BYTE* mgr = img + DATA + 0x280; BYTE* stub = img + fn[DECOY] + 0x40;
        static wchar_t cur[32] = L"3440x1440f";
        *(uint32_t*)(cv + 0x18) = 0x05000000; *(wchar_t**)(cv + 0x68) = cur;
        stub[0] = 0x48; stub[1] = 0xB8; memcpy(stub + 2, &cv, 8); stub[10] = 0xC3;
        for (int i = 0; i < 20; ++i) put64(RDATA + 0x600 + i * 8, (uint64_t)(uintptr_t)stub);
        *(uintptr_t*)mgr = va(RDATA + 0x600); put64(G_MGR, (uint64_t)(uintptr_t)mgr);
        CVarSetFn so = o_CVarSet; o_CVarSet = stub_set;
        g_last_set_cvar = nullptr; hk_CVarSet(cv, L"1920x1080wf", ECVF_SetByCode);
        CHECK(g_last_set_cvar == nullptr && g_setres_obj == cv, "by name: the game's write over an ini resolution is dropped");
        g_last_set_cvar = nullptr; hk_CVarSet(cv + 8, L"1", ECVF_SetByCode);
        CHECK(g_last_set_cvar == cv + 8, "by name: other CVars pass");
        o_CVarSet = so;
    }

    // the console detour's own checks
    scenario("as shipped", true, [] {});
    {
        BYTE* engine = img + DATA + 0x400; BYTE* vc = img + DATA + 0x500; BYTE* cls = img + DATA + 0x600; BYTE* con = img + DATA + 0x300;
        *(uintptr_t*)cls = va(R_VTABLE); *(uintptr_t*)con = va(R_VTABLE);
        *(void**)(engine + P->engine_console_class) = cls; put64(G_ENGINE, (uint64_t)(uintptr_t)engine);
        ViewportInitFn so = o_ViewportInit; o_ViewportInit = [](void*, void*) {};
        p_StaticConstructObject = fake_sco; g_built = 0;
        hk_ViewportInit(vc, nullptr);
        CHECK(g_built == 1 && *(void**)(vc + P->viewport_console) == con, "console built and stored in the empty slot");
        hk_ViewportInit(vc, nullptr);
        CHECK(g_built == 1 && g_console_skips == 0, "second init of the same viewport: the console stays, nothing built");
        *(void**)(vc + P->viewport_console) = engine;                    // somebody else's console
        hk_ViewportInit(vc, nullptr);
        CHECK(g_built == 2 && *(void**)(vc + P->viewport_console) == con && g_console_skips == 0, "listed build: the console goes in as it always did");
        *(void**)(vc + P->viewport_console) = engine; g_listed = false; g_built = 1;
        hk_ViewportInit(vc, nullptr);
        g_listed = true;
        CHECK(g_built == 1 && *(void**)(vc + P->viewport_console) == engine && g_console_skips == 1, "unlisted build: a slot that is not empty is left alone");
        *(void**)(vc + P->viewport_console) = nullptr; *(uintptr_t*)cls = va(DATA);   // not an object: the layout moved
        hk_ViewportInit(vc, nullptr);
        CHECK(g_built == 1 && *(void**)(vc + P->viewport_console) == nullptr && g_console_skips == 2, "console class that is not an object: nothing built, nothing written");
        *(uintptr_t*)cls = va(R_VTABLE); *(uintptr_t*)con = 0;           // the engine returned something that is no object
        hk_ViewportInit(vc, nullptr);
        CHECK(g_built == 2 && *(void**)(vc + P->viewport_console) == nullptr, "a result that is not an object is not stored");
        o_ViewportInit = so;
    }

    // safe mode
    {
        const DWORD NEW = 0x70000001;
        GuardState n, st = { NEW, "3.9", PH_STARTING, 1 };
        CHECK(!guard_decide(&st, 0x698BA49C, "3.9", true, true, n) && n.phase == PH_NONE, "listed build: no state kept, never safe mode");
        CHECK(!guard_decide(nullptr, NEW, "3.9", false, true, n) && n.phase == PH_STARTING && n.tries == 1, "unlisted build, first start: noted as starting");
        CHECK(guard_decide(&st, NEW, "3.9", false, true, n) && n.phase == PH_SAFE, "the start before never finished: safe mode");
        st.phase = PH_SAFE;
        CHECK(guard_decide(&st, NEW, "3.9", false, true, n) && n.phase == PH_SAFE, "safe mode stays");
        CHECK(!guard_decide(&st, NEW, "4.0", false, true, n) && n.phase == PH_STARTING && n.tries == 1, "a new loader tries again");
        CHECK(!guard_decide(&st, NEW + 1, "3.9", false, true, n) && n.phase == PH_STARTING, "another game build tries again");
        CHECK(!guard_decide(&st, NEW, "3.9", false, false, n) && n.phase == PH_NONE, "[Advanced] SafeMode=0: never");
        st.phase = PH_QUIT; st.tries = 1;
        CHECK(!guard_decide(&st, NEW, "3.9", false, true, n) && n.phase == PH_STARTING && n.tries == 2, "quit before the verdict: the next start is watched again and counted");
        st.tries = GUARD_QUITS;
        CHECK(guard_decide(&st, NEW, "3.9", false, true, n) && n.phase == PH_SAFE, "three early quits in a row count as a failed start: safe mode");
        st.phase = PH_OK;
        CHECK(!guard_decide(&st, NEW, "3.9", false, true, n) && n.phase == PH_OK, "a build marked good is not watched again");
        CHECK(!guard_decide(&st, NEW + 1, "3.9", false, true, n) && n.phase == PH_STARTING && n.tries == 1, "the next game build is watched again");
        { char t1[16], t2[16]; int fb = g_use_fallbacks;
          g_use_fallbacks = 0; guard_tag(t1, sizeof(t1)); g_use_fallbacks = 1; guard_tag(t2, sizeof(t2)); g_use_fallbacks = fb;
          CHECK(strcmp(t1, t2) != 0 && !strncmp(t1, LOADER_VERSION "-", strlen(LOADER_VERSION) + 1) && strlen(t2) < 16,
                "the verdict is kept per loader version and feature switches (%s, %s)", t1, t2);
          int om = g_cfg.OwnMenu;
          g_cfg.OwnMenu = 0; guard_tag(t1, sizeof(t1)); g_cfg.OwnMenu = 1; guard_tag(t2, sizeof(t2)); g_cfg.OwnMenu = om;
          CHECK(strcmp(t1, t2) != 0 && strlen(t2) < 15, "Materia's own menu is one of the switches (%s, %s)", t1, t2); }
        CHECK(!guard_good(29000, false, 0) && guard_good(30000, false, 0), "good start: the window has been up for 30 s");
        CHECK(!guard_good(90000, true, 0) && !guard_good(90000, true, 9000) && guard_good(90000, true, 10000),
              "good start with the FOV hooks: the camera hook has also run for 10 s");
        CHECK(!guard_good(299000, true, 0) && guard_good(300000, true, 0), "camera hook never ran: 5 minutes in the menus are enough");
        in_dir(g_statepath, P->state_name);
        g_guard = GuardState{ NEW, LOADER_VERSION, PH_STARTING, 2 };
        guard_write(g_guard);
        GuardState rd = {};
        CHECK(guard_read(rd) && rd.tds == NEW && !strcmp(rd.loader, LOADER_VERSION) && rd.phase == PH_STARTING && rd.tries == 2, "state file round trip");
        guard_clean_exit();
        CHECK(guard_read(rd) && rd.phase == PH_QUIT && rd.tries == 2, "quitting before the start is confirmed is noted as a quit");
        g_guard.phase = PH_SAFE; guard_write(g_guard); guard_clean_exit();
        CHECK(guard_read(rd) && rd.phase == PH_SAFE, "quitting in safe mode keeps safe mode");
        g_guard.phase = PH_NONE; guard_write(g_guard);
        CHECK(!guard_read(rd) && !file_exists(g_statepath), "no state: the file is removed");
        write_str(P->state_name, "garbage");
        CHECK(!guard_read(rd), "a damaged state file counts as none");
        del_file(P->state_name); g_statepath[0] = 0;
    }
    test_reset();
    g_cfg.ExclusiveFullscreen = 0;
}

// ---- Materia's own menu: rules, Dear ImGui, and (under Wine on Xvfb, --overlay) the real swap chain path ----
static const mgui::Content* ovl_test_content(int which) {      // one page per frame: every page's widgets draw
    static int cur = 0;
    cur = which;
    static const mgui::Content c = { 1, [](int) { return "Test"; }, win_draw_header, [](int) { win_draw_page(WIN_PAGES[cur]); }, win_draw_footer };
    return &c;
}
static void ovl_logic_tests() {
    OvlState s = { false };
    OvlInput none = { false, false, false, false }, key = { true, false, false, false };
    CHECK(!ovl_step(s, none) && !s.open, "menu: closed until the key");
    CHECK(ovl_step(s, key) && s.open, "menu: the key opens it");
    CHECK(ovl_step(s, none) && s.open, "menu: stays open");
    CHECK(!ovl_step(s, key) && !s.open, "menu: the key closes it");
    ovl_step(s, key);
    OvlInput rs = { false, false, true, false };
    CHECK(!ovl_step(s, rs) && !s.open, "menu: ReShade's overlay closes it");
    OvlInput rskey = { true, false, true, false };
    CHECK(!ovl_step(s, rskey) && !s.open, "menu: the key does nothing while ReShade's overlay is open");
    CHECK(ovl_step(s, key) && s.open, "menu: opens again once ReShade's overlay is gone");
    OvlInput ins_no_luma = { false, true, false, false }, ins_luma = { false, true, false, true };
    CHECK(ovl_step(s, ins_no_luma) && s.open, "menu: Insert means nothing without Luma");
    CHECK(!ovl_step(s, ins_luma) && !s.open, "menu: Luma's key (Insert) closes it");
    CHECK(ovl_step(s, key) && s.open, "menu: and the key opens it, however often Insert was pressed");
    CHECK(ovl_swallow(WM_MOUSEMOVE) && ovl_swallow(WM_LBUTTONDOWN) && ovl_swallow(WM_MOUSEWHEEL) && ovl_swallow(WM_XBUTTONDOWN) &&
          ovl_swallow(WM_KEYDOWN) && ovl_swallow(WM_CHAR) && ovl_swallow(WM_INPUT) && ovl_swallow(WM_SETCURSOR),
          "menu: mouse, key presses and raw input are kept from the game");
    CHECK(!ovl_swallow(WM_KEYUP) && !ovl_swallow(WM_SYSKEYDOWN) && !ovl_swallow(WM_SYSKEYUP),
          "menu: key releases and Alt combinations (Alt+F4) still reach the game");
    CHECK(!ovl_swallow(WM_LBUTTONUP) && !ovl_swallow(WM_RBUTTONUP) && !ovl_swallow(WM_MBUTTONUP) && !ovl_swallow(WM_XBUTTONUP) && ovl_menu_wants(WM_LBUTTONUP),
          "menu: a mouse button held when the menu opened is released for the game too");
    CHECK(ovl_menu_wants(WM_KEYUP) && ovl_menu_wants(WM_MOUSEMOVE) && ovl_menu_wants(WM_CHAR) && !ovl_menu_wants(WM_PAINT),
          "menu: the menu hears keys (also releases) and the mouse");
    CHECK(!ovl_swallow(WM_PAINT) && !ovl_swallow(WM_SIZE) && !ovl_swallow(WM_ACTIVATE) && !ovl_swallow(WM_CLOSE) && !ovl_swallow(WM_DESTROY) && !ovl_swallow(WM_KILLFOCUS),
          "menu: window messages still reach the game");
    CHECK(ovl_pick_mode(DXGI_FORMAT_R8G8B8A8_UNORM, true) == mgui::CM_SDR && ovl_pick_mode(DXGI_FORMAT_R16G16B16A16_FLOAT, false) == mgui::CM_SCRGB &&
          ovl_pick_mode(DXGI_FORMAT_R10G10B10A2_UNORM, true) == mgui::CM_HDR10 && ovl_pick_mode(DXGI_FORMAT_R10G10B10A2_UNORM, false) == mgui::CM_SDR,
          "menu: color mode follows the swap chain format and the output's HDR state");
    CHECK(ovl_view_format(DXGI_FORMAT_R8G8B8A8_UNORM_SRGB) == DXGI_FORMAT_R8G8B8A8_UNORM && ovl_view_format(DXGI_FORMAT_R10G10B10A2_TYPELESS) == DXGI_FORMAT_R10G10B10A2_UNORM &&
          ovl_view_format(DXGI_FORMAT_R16G16B16A16_FLOAT) == DXGI_FORMAT_R16G16B16A16_FLOAT, "menu: back buffer view formats carry no extra sRGB");
    CHECK(fabsf(ovl_text_px(100, 1080) - 14.0f) < 0.01f && fabsf(ovl_text_px(150, 1080) - 21.0f) < 0.01f && ovl_text_px(70, 1080) == 10.0f &&
          fabsf(ovl_text_px(100, 2160) - 28.0f) < 0.01f && ovl_text_px(100, 720) == 14.0f && ovl_text_px(5, 1080) == 10.0f && ovl_text_px(200, 1080) == 21.0f,
          "menu: text is 14 px at 100%%, follows the slider (70 to 150%%, 10 px floor) and the window height (never smaller for a small window)");
    CHECK(fabsf(mgui::srgb_to_linear(0.5f) - 0.21404f) < 0.001f && mgui::srgb_to_linear(0) == 0 && fabsf(mgui::srgb_to_linear(1) - 1) < 0.0001f,
          "menu: sRGB to linear");
    CHECK(fabsf(mgui::pq_encode(203.0f) - 0.5807f) < 0.002f && mgui::pq_encode(0) < 0.00001f && fabsf(mgui::pq_encode(10000.0f) - 1.0f) < 0.0001f,
          "menu: PQ encode (203 nits = %.4f)", (double)mgui::pq_encode(203.0f));
    // config: off by default, key End
    del_file(L"ff7r_loader.ini");
    load_config();
    CHECK(g_cfg.OwnMenu == 0 && g_cfg.OwnMenuKey == VK_END, "menu: off by default, key End");
    write_str(L"ff7r_loader.ini", "[Features]\r\nOwnMenu=1\r\nOwnMenuKey=Delete\r\n");
    load_config();
    CHECK(g_cfg.OwnMenu == 1 && g_cfg.OwnMenuKey == VK_DELETE, "menu: OwnMenu=1 and its key read from the ini");
    write_str(L"ff7r_loader.ini", "[Features]\r\nOwnMenu=1\r\nOwnMenuKey=Nonsense\r\n");
    load_config();
    CHECK(g_cfg.OwnMenuKey == VK_END, "menu: an unknown key name falls back to End");
    del_file(L"ff7r_loader.ini");
    load_config();
    {   // DLSS indicator: only in this process, and only when asked for
        const wchar_t* const V = L"__NGX_SHOW_INDICATOR"; wchar_t e[16] = L"";
        SetEnvironmentVariableW(V, nullptr); show_dlss_indicator();
        CHECK(!GetEnvironmentVariableW(V, e, 16), "DLSS indicator: off by default, the game's environment is left alone");
        write_str(L"ff7r_loader.ini", "[Features]\r\nDLSSIndicator=1\r\n"); load_config(); show_dlss_indicator();
        CHECK(GetEnvironmentVariableW(V, e, 16) && !wcscmp(e, L"1024"), "DLSS indicator: DLSSIndicator=1 tells NVIDIA's DLLs in this process");
        SetEnvironmentVariableW(V, nullptr); del_file(L"ff7r_loader.ini"); load_config();
    }
}
// Dear ImGui without a renderer: every page draws through the function table, and the table has every function the draw code calls.
static void ovl_imgui_tests() {
    CHECK(mgui::init_headless(14.0f), "menu: Dear ImGui context starts");
    const imgui_function_table* t = (const imgui_function_table*)mgui::function_table();
    CHECK(t && t->GetVersion && !strcmp(t->GetVersion(), "1.92.5"), "menu: Dear ImGui is 1.92.5 (the ReShade table's version)");
    const imgui_function_table*& inst = imgui_function_table_instance();
    const imgui_function_table* saved = inst;
    inst = t;
    g_win_mask = M_DX11;
    win_load();
    int verts[WIN_PAGE_COUNT];
    bool all = true;
    for (int p = 0; p < WIN_PAGE_COUNT; ++p) { verts[p] = mgui::frame_headless(1280, 720, *ovl_test_content(p)); all = all && verts[p] > 400; }
    CHECK(all, "menu: all four pages draw (vertices %d, %d, %d, %d)", verts[0], verts[1], verts[2], verts[3]);
    int win = mgui::frame_headless(1280, 720, OVL_CONTENT);
    CHECK(win > 400, "menu: the window with its tabs draws (%d vertices)", win);
    inst = saved;
    mgui::shutdown_headless();
    CHECK(!mgui::ready(), "menu: Dear ImGui context ends");
}

// ---- graphics (Wine on Xvfb) ----
static bool half_to_float(WORD h, float& f) {
    int e = (h >> 10) & 31, m = h & 1023; float v;
    if (e == 0) v = m / 1024.0f / 16384.0f; else if (e == 31) return false; else v = (1.0f + m / 1024.0f) * powf(2.0f, (float)(e - 15));
    f = (h & 0x8000) ? -v : v; return true;
}
struct Shot { UINT w, h; DXGI_FORMAT f; std::vector<BYTE> px; };
static bool shot_read(ID3D11Device* dev, ID3D11DeviceContext* ctx, ID3D11Texture2D* tex, Shot& out) {
    D3D11_TEXTURE2D_DESC d; tex->GetDesc(&d);
    d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ; d.MiscFlags = 0;
    ID3D11Texture2D* st = nullptr;
    if (FAILED(dev->CreateTexture2D(&d, nullptr, &st))) return false;
    ctx->CopyResource(st, tex);
    D3D11_MAPPED_SUBRESOURCE mp;
    bool ok = SUCCEEDED(ctx->Map(st, 0, D3D11_MAP_READ, 0, &mp));
    if (ok) {
        UINT bpp = d.Format == DXGI_FORMAT_R16G16B16A16_FLOAT ? 8 : 4;
        out.w = d.Width; out.h = d.Height; out.f = d.Format; out.px.assign((size_t)d.Width * d.Height * bpp, 0);
        for (UINT y = 0; y < d.Height; ++y) memcpy(&out.px[(size_t)y * d.Width * bpp], (BYTE*)mp.pData + (size_t)y * mp.RowPitch, (size_t)d.Width * bpp);
        ctx->Unmap(st, 0);
    }
    st->Release();
    return ok;
}
static void shot_rgb(const Shot& s, UINT x, UINT y, float rgb[3]) {      // what the pixel holds, as a 0..1 number per channel (PQ code, linear, or sRGB)
    size_t i = ((size_t)y * s.w + x);
    if (s.f == DXGI_FORMAT_R16G16B16A16_FLOAT) { for (int k = 0; k < 3; ++k) half_to_float(((const WORD*)&s.px[i * 8])[k], rgb[k]); }
    else if (s.f == DXGI_FORMAT_R10G10B10A2_UNORM) { DWORD v = ((const DWORD*)&s.px[i * 4])[0]; rgb[0] = (v & 1023) / 1023.0f; rgb[1] = ((v >> 10) & 1023) / 1023.0f; rgb[2] = ((v >> 20) & 1023) / 1023.0f; }
    else { for (int k = 0; k < 3; ++k) rgb[k] = s.px[i * 4 + k] / 255.0f; }
}
static void shot_save(const Shot& s, const wchar_t* name) {            // 8-bit shots only: a PPM that the test script turns into a PNG
    if (s.f != DXGI_FORMAT_R8G8B8A8_UNORM) return;
    char hdr[64]; int n = _snprintf(hdr, sizeof(hdr), "P6\n%u %u\n255\n", s.w, s.h);
    std::string o(hdr, n);
    for (size_t i = 0; i < (size_t)s.w * s.h; ++i) o.append((const char*)&s.px[i * 4], 3);
    write_file(name, o.data(), o.size());
}
static volatile LONG g_test_keys = 0, g_test_mice = 0, g_test_other = 0;
static LRESULT CALLBACK test_wndproc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_KEYDOWN) InterlockedIncrement(&g_test_keys);
    else if (m == WM_MOUSEMOVE) InterlockedIncrement(&g_test_mice);
    else if (m == WM_USER + 1) InterlockedIncrement(&g_test_other);
    return DefWindowProcW(h, m, w, l);
}
// The menu's pixels: the window's background in each output (sRGB, linear FP16 at 203 nits, PQ 10 bit; palette 30,33,39,
// window alpha 0.97 over black), and text and controls on it.
static void ovl_check_shot(const Shot& sh, mgui::ColorMode m, const char* api) {
    float v[3]; shot_rgb(sh, 338, 360, v);                     // left padding of the centered window
    float lin[3]; const float pal[3] = { 30 / 255.0f, 33 / 255.0f, 39 / 255.0f };
    for (int k = 0; k < 3; ++k) lin[k] = mgui::srgb_to_linear(pal[k]);
    float want[3];
    if (m == mgui::CM_SDR) for (int k = 0; k < 3; ++k) want[k] = pal[k] * 0.97f;
    else if (m == mgui::CM_SCRGB) for (int k = 0; k < 3; ++k) want[k] = lin[k] * (203.0f / 80.0f) * 0.97f;
    else {
        const float b[3] = { 0.627404f * lin[0] + 0.329283f * lin[1] + 0.043313f * lin[2], 0.069097f * lin[0] + 0.919540f * lin[1] + 0.011362f * lin[2],
                             0.016391f * lin[0] + 0.088013f * lin[1] + 0.895595f * lin[2] };
        for (int k = 0; k < 3; ++k) want[k] = mgui::pq_encode(b[k] * 203.0f) * 0.97f;
    }
    bool close_ok = true;
    for (int k = 0; k < 3; ++k) close_ok = close_ok && fabsf(v[k] - want[k]) <= 0.012f + 0.03f * want[k];
    CHECK(close_ok, "menu %s: window color in format %d is %.4f %.4f %.4f (want %.4f %.4f %.4f)", api, (int)sh.f, (double)v[0], (double)v[1], (double)v[2], (double)want[0], (double)want[1], (double)want[2]);
    // the accent (checkbox and slider colors) shows somewhere: the frame is not just a flat panel
    int lit = 0;
    for (UINT y = 100; y < 620; y += 4) for (UINT x = 330; x < 950; x += 4) { float c[3]; shot_rgb(sh, x, y, c); if (fabsf(c[0] - v[0]) + fabsf(c[1] - v[1]) + fabsf(c[2] - v[2]) > 0.08f) ++lit; }
    CHECK(lit > 300, "menu %s: text and controls are on the window (%d sample points differ from the background)", api, lit);
}
// ---- stand-ins for the mods the menu shares the screen with ----
// ReShade, as far as an add-on sees it: this exe exports its functions and does with the events what ReShade 6.9.1 does
// (seen with its real dll): reshade_overlay on every frame once someone listens, reshade_open_overlay when it opens or closes.
static void (*g_test_rs_every_frame)(reshade::api::effect_runtime*) = nullptr;
static void (*g_test_rs_gone)(reshade::api::effect_runtime*) = nullptr;
static bool (*g_test_rs_open)(reshade::api::effect_runtime*, bool, reshade::api::input_source) = nullptr;
extern "C" {
__declspec(dllexport) bool ReShadeRegisterAddon(void*, uint32_t) { return true; }
__declspec(dllexport) void ReShadeUnregisterAddon(void*) {}
__declspec(dllexport) const void* ReShadeGetImGuiFunctionTable(uint32_t) { return mgui::function_table(); }
__declspec(dllexport) void ReShadeRegisterOverlay(const char*, void (*)(reshade::api::effect_runtime*)) {}
__declspec(dllexport) void ReShadeRegisterEvent(reshade::addon_event ev, void* cb) {
    if (ev == reshade::addon_event::reshade_overlay) g_test_rs_every_frame = (void (*)(reshade::api::effect_runtime*))cb;
    if (ev == reshade::addon_event::destroy_effect_runtime) g_test_rs_gone = (void (*)(reshade::api::effect_runtime*))cb;
    if (ev == reshade::addon_event::reshade_open_overlay) g_test_rs_open = (bool (*)(reshade::api::effect_runtime*, bool, reshade::api::input_source))cb;
}
}
static void test_rs_open(bool open) { if (g_test_rs_open) g_test_rs_open(nullptr, open, reshade::api::input_source::keyboard); }
// A mod that hands out its own factory and swap chain (ReShade, Luma): objects of its own with the system's one behind them,
// 19 fields in as Luma 3.1 has it. Its Present counts a frame and calls the system's; the menu must not draw on its buffer.
struct StandIn { void** table; void* pad[18]; IUnknown* real; int presents, buffers; };
static StandIn g_test_fac, g_test_sc;
static HRESULT STDMETHODCALLTYPE si_qi(StandIn* s, REFIID, void** out) { *out = s; return S_OK; }
static ULONG STDMETHODCALLTYPE si_ref(StandIn*) { return 2; }
static HRESULT STDMETHODCALLTYPE si_none(StandIn*) { return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE si_buffer(StandIn* s) { ++s->buffers; return E_FAIL; }
static HRESULT STDMETHODCALLTYPE si_desc(StandIn* s, DXGI_SWAP_CHAIN_DESC* d) { return ((IDXGISwapChain*)s->real)->GetDesc(d); }
static HRESULT STDMETHODCALLTYPE si_present(StandIn* s, UINT a, UINT b) { ++s->presents; return ((IDXGISwapChain*)s->real)->Present(a, b); }
static void* g_test_table[40];
static void stand_in(StandIn& s, IUnknown* real) {
    for (void*& f : g_test_table) f = (void*)si_none;
    g_test_table[0] = (void*)si_qi; g_test_table[1] = g_test_table[2] = (void*)si_ref;
    g_test_table[7] = g_test_table[9] = (void*)si_buffer; g_test_table[8] = (void*)si_present; g_test_table[12] = (void*)si_desc;    // a swap chain's
    s = {}; s.table = g_test_table; s.real = real;
    s.pad[0] = *(void**)real;                                         // a hooking mod keeps the system's method table too: not an object
}
static HRESULT (WINAPI *o_test_factory)(REFIID, void**) = nullptr;
static HRESULT WINAPI hk_test_factory(REFIID iid, void** out) {
    HRESULT hr = o_test_factory(iid, out);
    if (SUCCEEDED(hr)) { stand_in(g_test_fac, (IUnknown*)*out); *out = &g_test_fac; }
    return hr;
}
static void ovl_graphics_tests() {
    HMODULE d3d = LoadLibraryA("d3d11.dll");
    typedef HRESULT (WINAPI *CreateDevFn)(IDXGIAdapter*, D3D_DRIVER_TYPE, HMODULE, UINT, const D3D_FEATURE_LEVEL*, UINT, UINT, ID3D11Device**, D3D_FEATURE_LEVEL*, ID3D11DeviceContext**);
    typedef HRESULT (WINAPI *CreateDevSwapFn)(IDXGIAdapter*, D3D_DRIVER_TYPE, HMODULE, UINT, const D3D_FEATURE_LEVEL*, UINT, UINT, const DXGI_SWAP_CHAIN_DESC*, IDXGISwapChain**, ID3D11Device**, D3D_FEATURE_LEVEL*, ID3D11DeviceContext**);
    CreateDevFn cd = d3d ? (CreateDevFn)(void*)GetProcAddress(d3d, "D3D11CreateDevice") : nullptr;
    CreateDevSwapFn cds = d3d ? (CreateDevSwapFn)(void*)GetProcAddress(d3d, "D3D11CreateDeviceAndSwapChain") : nullptr;
    ID3D11Device* dev = nullptr; ID3D11DeviceContext* ctx = nullptr; D3D_FEATURE_LEVEL fl;
    if (!cd || FAILED(cd(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev, &fl, &ctx)) || !dev) {
        logln("NOT RUN: menu drawing tests (no Direct3D 11 device here)"); return;
    }
    WNDCLASSW wc = {}; wc.lpfnWndProc = test_wndproc; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"MateriaMenuTest";
    RegisterClassW(&wc);
    HWND wnd = CreateWindowW(L"MateriaMenuTest", L"t", WS_POPUP | WS_VISIBLE, 0, 0, 1280, 720, nullptr, nullptr, wc.hInstance, nullptr);
    CHECK(wnd != nullptr, "menu: test window");
    g_win_mask = M_DX11;
    win_load();
    const imgui_function_table*& inst = imgui_function_table_instance();
    const imgui_function_table* saved = inst;
    inst = (const imgui_function_table*)mgui::function_table();
    CHECK(mgui::init(wnd, dev, ctx), "menu: Dear ImGui starts on a Direct3D 11 device");
    // The window's background pixel in each output: sRGB, linear FP16 at 203 nits, PQ 10 bit. Palette 30,33,39, window alpha 0.97 over black.
    const struct { DXGI_FORMAT f; mgui::ColorMode m; const wchar_t* shot; } modes[] = {
        { DXGI_FORMAT_R8G8B8A8_UNORM, mgui::CM_SDR, L"menu-sdr.ppm" }, { DXGI_FORMAT_R16G16B16A16_FLOAT, mgui::CM_SCRGB, nullptr },
        { DXGI_FORMAT_R10G10B10A2_UNORM, mgui::CM_HDR10, nullptr } };
    for (const auto& md : modes) {
        D3D11_TEXTURE2D_DESC td = {}; td.Width = 1280; td.Height = 720; td.MipLevels = 1; td.ArraySize = 1; td.Format = md.f; td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_RENDER_TARGET;
        ID3D11Texture2D* tex = nullptr; ID3D11RenderTargetView* rtv = nullptr;
        bool made = SUCCEEDED(dev->CreateTexture2D(&td, nullptr, &tex)) && SUCCEEDED(dev->CreateRenderTargetView(tex, nullptr, &rtv));
        CHECK(made, "menu: render target (format %d)", (int)md.f);
        if (!made) { if (tex) tex->Release(); continue; }
        const float clear[4] = { 0, 0, 0, 1 };
        ctx->ClearRenderTargetView(rtv, clear);
        mgui::configure(14.0f, md.m, 203.0f);
        bool open = true;
        for (int f = 0; f < 3; ++f) open = mgui::frame(1280, 720, 1280, 720, OVL_CONTENT) && open;   // the tab bar lays out on the second frame
        mgui::render(rtv);
        Shot sh;
        bool read = shot_read(dev, ctx, tex, sh);
        CHECK(open && read, "menu: frame drawn and read back (format %d)", (int)md.f);
        if (read) {
            ovl_check_shot(sh, md.m, "DX11");
            if (md.shot) shot_save(sh, md.shot);
        }
        rtv->Release(); tex->Release();
    }
    mgui::shutdown();
    CHECK(!mgui::ready(), "menu: Dear ImGui stops");

    // The real path: ReShade is there, another mod answers with its own DXGI factory, then a swap chain is made while the
    // factory hooks are in place: the key, ReShade's overlay.
    g_cfg.OwnMenu = 1;
    {
        HMODULE self = g_self;
        g_self = GetModuleHandleW(L"kernel32.dll");                  // so that this exe is found as ReShade
        win_thread(nullptr);
        g_self = self;
        inst = (const imgui_function_table*)mgui::function_table();
        CHECK(g_test_rs_open != nullptr, "menu: it is told when ReShade's window opens and closes");
        void* cf = (void*)GetProcAddress(GetModuleHandleW(L"dxgi.dll"), "CreateDXGIFactory1");
        MH_CreateHook(cf, (void*)hk_test_factory, (void**)&o_test_factory); MH_EnableHook(cf);
        ovl_thread(nullptr);
        MH_DisableHook(cf);
        CHECK(g_test_fac.table && o_CreateSwapChain && ovl_module_of(((void***)g_test_fac.real)[0][10]) == g_ovl_sys && !ovl_system_object(&g_test_sc, __uuidof(IDXGISwapChain)),
              "menu: behind another mod's DXGI factory, the system's is found");
    }
    DXGI_SWAP_CHAIN_DESC sd = {};
    sd.BufferDesc.Width = 1280; sd.BufferDesc.Height = 720; sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM; sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.BufferCount = 2; sd.OutputWindow = wnd; sd.Windowed = TRUE; sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    IDXGISwapChain* sc = nullptr; ID3D11Device* dev2 = nullptr; ID3D11DeviceContext* ctx2 = nullptr;
    bool made = cds && SUCCEEDED(cds(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &sd, &sc, &dev2, &fl, &ctx2)) && sc;
    CHECK(made, "menu: swap chain created");
    if (made) {
        CHECK(g_ovl_present_at[0] == (*(void***)sc)[8], "menu: the factory hook caught the game's swap chain and hooked Present");
        OvlInput none = { false, false, false, false }, key = { true, false, false, false };
        g_ovl_script = &none;
        if (g_test_rs_every_frame) g_test_rs_every_frame(nullptr);
        sc->Present(0, 0);
        CHECK(!g_ovl.open && g_ovl_frames == 0 && !mgui::ready(), "menu: a Present without the key draws nothing and loads nothing");
        g_ovl_script = &key;
        sc->Present(0, 0);
        g_ovl_script = &none;
        CHECK(g_ovl.open && g_ovl_open_flag == 1 && g_ovl_frames == 1 && mgui::ready(), "menu: the key opens the menu on a Present and a frame is drawn");
        sc->Present(0, 0);
        CHECK(g_ovl_frames == 2, "menu: and again each Present while open");
        // input: the game's window procedure no longer sees the mouse or keyboard while open, and the cursor stays where the user put it
        SendMessageW(wnd, WM_KEYDOWN, 'W', 0); SendMessageW(wnd, WM_MOUSEMOVE, 0, MAKELPARAM(10, 10)); SendMessageW(wnd, WM_USER + 1, 0, 0);
        CHECK(g_test_keys == 0 && g_test_mice == 0 && g_test_other == 1, "menu: while open the game's window gets no keys or mouse, but its other messages");
        SetCursorPos(100, 100);
        POINT p0; GetCursorPos(&p0);
        SetCursorPos(300, 300);
        POINT p1; GetCursorPos(&p1);
        CHECK(p1.x == p0.x && p1.y == p0.y, "menu: the game cannot move the cursor while the menu is open");
        test_rs_open(true);
        sc->Present(0, 0);
        g_ovl_script = nullptr;
        CHECK(!g_ovl.open && g_ovl_open_flag == 0 && g_ovl_frames == 2, "menu: ReShade's overlay closes it and nothing is drawn");
        SetCursorPos(300, 300);
        GetCursorPos(&p1);
        CHECK(p1.x == 300 && p1.y == 300, "menu: closed, the cursor moves as the game asks");
        SendMessageW(wnd, WM_KEYDOWN, 'W', 0); SendMessageW(wnd, WM_MOUSEMOVE, 0, MAKELPARAM(10, 10));
        CHECK(g_test_keys == 1 && g_test_mice == 1, "menu: closed, keys and mouse reach the game again");
        g_ovl_script = &key;
        sc->Present(0, 0);
        CHECK(!g_ovl.open, "menu: the key does nothing while ReShade's window is open");
        if (g_test_rs_gone) g_test_rs_gone(nullptr);
        CHECK(!g_rs_open, "menu: ReShade starting over counts as its window closed");
        test_rs_open(false);
        // The game got another mod's swap chain: each frame passes that one's Present and then the system's.
        stand_in(g_test_sc, sc);
        ovl_swapchain_made(dev2, (IUnknown*)&g_test_sc);
        IDXGISwapChain* theirs = (IDXGISwapChain*)&g_test_sc;
        LONG f0 = g_ovl_frames;
        theirs->Present(0, 0);
        g_ovl_script = &none;
        CHECK(g_ovl.open && g_ovl_frames == f0 + 1, "menu: with ReShade's window closed again the key opens it, once per frame behind another mod's swap chain");
        theirs->Present(0, 0);
        CHECK(g_ovl_frames == f0 + 2 && g_test_sc.presents == 2 && g_test_sc.buffers == 0, "menu: it is drawn on the finished image, never on the other mod's buffer");
        Sleep(700);
        theirs->Present(0, 0);
        CHECK(g_ovl_frames == f0 + 3 && g_test_sc.buffers == 0, "menu: after a hitch too");
        g_ovl_script = &key;
        theirs->Present(0, 0);
        g_ovl_script = nullptr;
        CHECK(!g_ovl.open, "menu: and the key closes it");
        sc->Release(); ctx2->Release(); dev2->Release();
    }
    inst = saved;
    mgui::shutdown();
    DestroyWindow(wnd);
    ctx->Release(); dev->Release();
}

// ---- DX12: the menu on a Direct3D 12 device (vkd3d under Wine), then the swap chain path ----
struct T12 { ID3D12Device* dev; ID3D12CommandQueue* q; ID3D12CommandAllocator* al; ID3D12GraphicsCommandList* cl; ID3D12Fence* f; HANDLE ev; UINT64 v; };
static void t12_wait(T12& t) { t.q->Signal(t.f, ++t.v); if (t.f->GetCompletedValue() < t.v) { t.f->SetEventOnCompletion(t.v, t.ev); WaitForSingleObject(t.ev, 10000); } }
static bool shot_read12(T12& t, ID3D12Resource* tex, Shot& out) {          // tex in the COMMON (PRESENT) state
    D3D12_RESOURCE_DESC d = tex->GetDesc();
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp; UINT64 total = 0;
    t.dev->GetCopyableFootprints(&d, 0, 1, 0, &fp, nullptr, nullptr, &total);
    D3D12_HEAP_PROPERTIES hp = {}; hp.Type = D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC bd = {}; bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; bd.Width = total; bd.Height = 1; bd.DepthOrArraySize = 1; bd.MipLevels = 1;
    bd.SampleDesc.Count = 1; bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ID3D12Resource* rb = nullptr;
    if (FAILED(t.dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, __uuidof(ID3D12Resource), (void**)&rb))) return false;
    t.al->Reset(); t.cl->Reset(t.al, nullptr);
    D3D12_RESOURCE_BARRIER b = {}; b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; b.Transition.pResource = tex;
    b.Transition.Subresource = 0; b.Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON; b.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
    t.cl->ResourceBarrier(1, &b);
    D3D12_TEXTURE_COPY_LOCATION dst = {}, src = {};
    dst.pResource = rb; dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; dst.PlacedFootprint = fp;
    src.pResource = tex; src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX; src.SubresourceIndex = 0;
    t.cl->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    b.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE; b.Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
    t.cl->ResourceBarrier(1, &b);
    t.cl->Close();
    ID3D12CommandList* l = t.cl; t.q->ExecuteCommandLists(1, &l);
    t12_wait(t);
    void* mp = nullptr; D3D12_RANGE r = { 0, (SIZE_T)total };
    bool ok = SUCCEEDED(rb->Map(0, &r, &mp)) && mp;
    if (ok) {
        UINT bpp = d.Format == DXGI_FORMAT_R16G16B16A16_FLOAT ? 8 : 4;
        out.w = (UINT)d.Width; out.h = d.Height; out.f = d.Format; out.px.assign((size_t)out.w * out.h * bpp, 0);
        for (UINT y = 0; y < out.h; ++y) memcpy(&out.px[(size_t)y * out.w * bpp], (BYTE*)mp + fp.Offset + (size_t)y * fp.Footprint.RowPitch, (size_t)out.w * bpp);
        D3D12_RANGE none = { 0, 0 }; rb->Unmap(0, &none);
    }
    rb->Release();
    return ok;
}
static void ovl_dx12_tests() {
    HMODULE d3d = LoadLibraryA("d3d12.dll");
    PFN_D3D12_CREATE_DEVICE cd = d3d ? (PFN_D3D12_CREATE_DEVICE)(void*)GetProcAddress(d3d, "D3D12CreateDevice") : nullptr;
    T12 t = {};
    if (!cd || FAILED(cd(nullptr, D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device), (void**)&t.dev)) || !t.dev) {
        logln("NOT RUN: DX12 menu tests (no Direct3D 12 device here; Wine needs a Vulkan driver)"); return;
    }
    D3D12_COMMAND_QUEUE_DESC qd = {}; qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    bool base = SUCCEEDED(t.dev->CreateCommandQueue(&qd, __uuidof(ID3D12CommandQueue), (void**)&t.q)) &&
                SUCCEEDED(t.dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, __uuidof(ID3D12CommandAllocator), (void**)&t.al)) &&
                SUCCEEDED(t.dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, t.al, nullptr, __uuidof(ID3D12GraphicsCommandList), (void**)&t.cl)) &&
                SUCCEEDED(t.dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, __uuidof(ID3D12Fence), (void**)&t.f));
    CHECK(base, "menu DX12: device, queue and command list");
    if (!base) return;
    t.cl->Close();
    t.ev = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    SetEvent(t.ev);                                              // left over from a wait that ran out
    CHECK(!mgui::wait_fence(t.f, t.ev, 1, 100), "menu DX12: a late signal of an earlier wait isn't taken for this one");
    t.f->Signal(1); t.v = 1;
    CHECK(mgui::wait_fence(t.f, t.ev, 1, 1000), "menu DX12: a wait ends once the GPU is done");
    ResetEvent(t.ev);
    HWND wnd = CreateWindowW(L"MateriaMenuTest", L"t12", WS_POPUP | WS_VISIBLE, 0, 0, 1280, 720, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    const imgui_function_table*& inst = imgui_function_table_instance();
    const imgui_function_table* saved = inst;
    inst = (const imgui_function_table*)mgui::function_table();
    // 1. Drawing: a back buffer stand-in in each output format, drawn and read back.
    const struct { DXGI_FORMAT f; mgui::ColorMode m; } modes[] = {
        { DXGI_FORMAT_R8G8B8A8_UNORM, mgui::CM_SDR }, { DXGI_FORMAT_R16G16B16A16_FLOAT, mgui::CM_SCRGB }, { DXGI_FORMAT_R10G10B10A2_UNORM, mgui::CM_HDR10 } };
    for (const auto& md : modes) {
        D3D12_HEAP_PROPERTIES hp = {}; hp.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC rd = {}; rd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; rd.Width = 1280; rd.Height = 720; rd.DepthOrArraySize = 1; rd.MipLevels = 1;
        rd.Format = md.f; rd.SampleDesc.Count = 1; rd.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        D3D12_CLEAR_VALUE cv = {}; cv.Format = md.f; cv.Color[3] = 1;
        ID3D12Resource* tex = nullptr;
        bool made = SUCCEEDED(t.dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_COMMON, &cv, __uuidof(ID3D12Resource), (void**)&tex)) && tex;
        CHECK(made, "menu DX12: render target (format %d)", (int)md.f);
        if (!made) continue;
        bool up = mgui::init12(wnd, t.q, md.f);                    // one pipeline per target format, as in the game
        CHECK(up && mgui::is12(), "menu DX12: Dear ImGui starts on the game's queue (format %d)", (int)md.f);
        if (!up) { tex->Release(); continue; }
        mgui::configure(14.0f, md.m, 203.0f);
        bool open = true, drawn = true;
        for (int f = 0; f < 4; ++f) { open = mgui::frame(1280, 720, 1280, 720, OVL_CONTENT) && open; drawn = mgui::render12(tex) && drawn; }   // more frames than FRAMES: contexts are reused
        Shot sh;
        bool read = drawn && shot_read12(t, tex, sh);
        CHECK(open && read, "menu DX12: frames drawn and read back (format %d)", (int)md.f);
        if (read) ovl_check_shot(sh, md.m, "DX12");
        mgui::shutdown();
        CHECK(!mgui::ready() && t.dev->GetDeviceRemovedReason() == S_OK, "menu DX12: stops cleanly, the device is fine (format %d)", (int)md.f);
        tex->Release();
    }
    // 2. The real path: a DX12 swap chain made through the hooked factory (ovl_thread ran in the DX11 tests).
    HMODULE dx = GetModuleHandleW(L"dxgi.dll");
    typedef HRESULT (WINAPI *CreateFactoryFn)(REFIID, void**);
    CreateFactoryFn cf = dx ? (CreateFactoryFn)(void*)GetProcAddress(dx, "CreateDXGIFactory1") : nullptr;
    IDXGIFactory2* fac = nullptr;
    IDXGISwapChain1* sc1 = nullptr;
    DXGI_SWAP_CHAIN_DESC1 sd = {}; sd.Width = 1280; sd.Height = 720; sd.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.BufferCount = 2; sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    bool made = cf && SUCCEEDED(cf(__uuidof(IDXGIFactory2), (void**)&fac)) && fac && SUCCEEDED(fac->CreateSwapChainForHwnd(t.q, wnd, &sd, nullptr, nullptr, &sc1)) && sc1;
    CHECK(made, "menu DX12: swap chain created");
    if (made) {
        ID3D12CommandQueue* kept = nullptr; UINT n = sizeof(kept);
        CHECK(SUCCEEDED(sc1->GetPrivateData(OVL_QUEUE_ID, &n, &kept)) && kept == t.q, "menu DX12: the creation hook kept the swap chain's queue");
        if (kept) kept->Release();
        int kinds = 0; for (int i = 0; i < OVL_KINDS; ++i) kinds += g_ovl_present_at[i] != nullptr;
        bool hooked = false; for (int i = 0; i < OVL_KINDS; ++i) hooked = hooked || g_ovl_present_at[i] == (*(void***)sc1)[8];
        CHECK(hooked, "menu DX12: its Present is hooked (%d kind(s) of swap chain hooked)", kinds);
        OvlInput none = { false, false, false, false }, key = { true, false, false, false };
        LONG f0 = g_ovl_frames;
        g_ovl_script = &none;
        HRESULT h1 = sc1->Present(0, 0);
        CHECK(SUCCEEDED(h1) && !g_ovl.open && g_ovl_frames == f0 && !mgui::ready(), "menu DX12: a Present without the key draws nothing and loads nothing");
        g_ovl_script = &key; h1 = sc1->Present(0, 0);
        g_ovl_script = &none; HRESULT h2 = sc1->Present(0, 0);
        DXGI_PRESENT_PARAMETERS pp = {}; HRESULT h3 = sc1->Present1(0, 0, &pp);
        CHECK(SUCCEEDED(h1) && SUCCEEDED(h2) && SUCCEEDED(h3) && g_ovl.open && mgui::is12() && g_ovl_frames == f0 + 3,
              "menu DX12: the key opens it, Present and Present1 draw it (%ld frames)", (long)(g_ovl_frames - f0));
        CHECK(g_ovl_fmt == DXGI_FORMAT_R16G16B16A16_FLOAT, "menu DX12: built for the FP16 (scRGB) back buffer");
        // The game resizes or switches HDR: no back buffer may be held by the menu, and its pipeline follows the new format.
        t12_wait(t);
        HRESULT rs = sc1->ResizeBuffers(0, 1920, 1080, DXGI_FORMAT_R10G10B10A2_UNORM, 0);
        CHECK(SUCCEEDED(rs), "menu DX12: the game can resize its buffers while the menu is open (0x%08lX)", (unsigned long)rs);
        sc1->Present(0, 0);
        CHECK(g_ovl_fmt == DXGI_FORMAT_R10G10B10A2_UNORM && g_ovl_frames == f0 + 4, "menu DX12: after a format change it builds again and draws");
        g_ovl_script = &key; sc1->Present(0, 0);
        g_ovl_script = nullptr;
        CHECK(!g_ovl.open && g_ovl_frames == f0 + 4, "menu DX12: the key closes it");
        t12_wait(t);
        CHECK(t.dev->GetDeviceRemovedReason() == S_OK, "menu DX12: the device is fine after all of it");
        sc1->Release();
    }
    if (fac) fac->Release();
    inst = saved;
    mgui::shutdown();
    DestroyWindow(wnd);
    t.cl->Release(); t.al->Release(); t.f->Release(); t.q->Release(); t.dev->Release(); CloseHandle(t.ev);
}

int wmain(int argc, wchar_t** argv) {
    // ff7r_test.exe [game exe]: without the game, the stand-in image and the pure logic only
    const bool real = argc >= 2 && wcscmp(argv[1], L"--overlay") != 0;
    InitializeCriticalSection(&g_logcs);
    g_self = GetModuleHandleW(nullptr);
    dll_dir(g_dir, MAX_PATH);
    _snwprintf(g_logpath, MAX_PATH, L"%lsff7r_loader_test.log", g_dir);
    DeleteFileW(g_logpath);
    g_prof = &PROFILES[0];
    scan_mods();
    load_config();                       // no ini next to the test exe: defaults
    if (argc >= 2 && !wcscmp(argv[1], L"--overlay")) {         // the drawing tests: run on a display (Xvfb)
        g_prof = &PROFILES[0];
        MH_Initialize();
        ovl_graphics_tests();
        ovl_dx12_tests();
        logln("OVERLAY TEST RESULT: %d failure(s)", g_fail);
        printf("%d failure(s)\n", g_fail);
        return g_fail ? 1 : 0;
    }
    synthetic_tests();
    ovl_logic_tests();
    ovl_imgui_tests();
    if (!real) logln("NOT RUN: the checks against the game's own code (no game exe given)");
    else {
    HMODULE m = LoadLibraryExW(argv[1], nullptr, DONT_RESOLVE_DLL_REFERENCES);
    if (!m) { printf("map failed %lu\n", GetLastError()); return 1; }
    g_base = (uintptr_t)m;
    if (!parse_module(g_base)) return 1;
    test_relocate(g_base);
    g_listed = build_listed();
    g_cfg.ExclusiveFullscreen = 1;
    logln("TEST image TimeDateStamp 0x%08X (%s) base 0x%llX", (unsigned)g_tds, build_name(), (unsigned long long)g_base);
    log_system();
    g_use_fallbacks = 0;               // as shipped
    install_features();
    log_summary(false);

    // signatures and patches
    for (int k = 0; k < SLOT_COUNT; ++k)
        CHECK(SLOTS[k].type == ST_SITES ? primary_sig(k)->hits > 0 : g_found[k].addr && g_found[k].nth == 0 && !g_found[k].conflict, "signature %s", SLOTS[k].name);
    for (int i = 0; i < g_nsigs; ++i) {       // each fallback on its own must lead to the same place as the primary
        const Sig& q = g_sigs[i];
        if (q.def->kind == K_MULTI) { CHECK(q.hits > 0, "entry %d (%s): %d lookup site(s)", i, SLOTS[q.def->slot].name, q.hits); continue; }
        CHECK(q.hits == 1 && candidate(q) == g_found[q.def->slot].seen, "entry %d (%s): unique, same address as the primary (%d match(es))", i, SLOTS[q.def->slot].name, q.hits);
    }
    CHECK(g_pdata_n > 100000 && g_data_lo, "function table and .data found (%d functions)", g_pdata_n);
    CHECK(g_feat_off == 0 && g_fallbacks == 0 && g_held == 0, "every feature on with fallbacks off (off %d, fallbacks %d, held %d)", g_feat_off, g_fallbacks, g_held);
    CHECK(vtable_has(resolved(S_CVARSET), VTBL_SET) && !vtable_has(resolved(S_SCO), VTBL_SET), "CVar Set sits at its vtable slot");
    CHECK(code_refs(resolved(S_VIEWPORT), p_GEngine, false) && code_refs(resolved(S_CINEVIEW), resolved(S_CAMVIEW), true) &&
          !code_refs(resolved(S_CAMVIEW), resolved(S_CINEVIEW), true), "viewport init uses GEngine; the cutscene camera calls the camera function");
    CHECK(g_mgr_slot && g_mgr_slot - g_base == 0x57F9CA0, "console manager global 0x57F9CA0");
    BYTE* fps = (BYTE*)resolved(S_MAXFPS);
    CHECK(fps && fps[0] == 0x90 && fps[1] == 0x89 && fps[2] == 0xC8, "MaxFPS priority patch bytes");
    CHECK(wcscmp((wchar_t*)resolved(S_WINMODE), L"f") == 0, "window mode string patched to f");
    CHECK(*(BYTE*)resolved(S_VIEWPORT) == 0xE9 && *(BYTE*)resolved(S_CVARSET) == 0xE9 && *(BYTE*)resolved(S_PAKEXISTS) == 0xE9, "hooks enabled (E9 at prologues)");
    CHECK(g_cvar_flags_off == 0x18 && g_cvar_value_off == 0x68, "cvar layout read from code (flags 0x%X value 0x%X)", g_cvar_flags_off, g_cvar_value_off);
    CHECK(p_SetResCVar && p_SetResCVar - g_base == 0x59CD3D8, "r.SetRes cached global 0x59CD3D8");
    CHECK(resolved(S_CAMVIEW) - g_base == 0x2DC9770 && resolved(S_CINEVIEW) - g_base == 0x29A11A0, "camera GetCameraView functions");
    CHECK(*(BYTE*)resolved(S_CAMVIEW) == 0xE9 && *(BYTE*)resolved(S_CINEVIEW) == 0xE9 && g_fov_hooked, "FOV hooks enabled");
    {   // FF7RemakeFix's mid-hook site stores View.FOV: movss [rsi+disp8],xmm0 must use the profile offset
        static const BYTE store[4] = { 0xF3, 0x0F, 0x11, 0x46 };
        const BYTE* st = (const BYTE*)(g_base + 0x2DCA74C);
        CHECK(memcmp(st, store, 4) == 0 && st[4] == g_prof->view_fov, "View.FOV offset 0x%X matches the game's store", g_prof->view_fov);
    }
    }
    if (!real) { g_cvar_flags_off = 0x18; g_cvar_value_off = 0x68; }

    // FOV: math and detours
    {
        float sc = fov_scale_for(90.0f, 55.0f);
        CHECK(fabsf(fov_apply(55.0f, sc) - 90.0f) < 0.01f, "55 -> 90 (%.3f)", (double)fov_apply(55.0f, sc));
        CHECK(fov_apply(40.0f, sc) > 60.0f && fov_apply(40.0f, sc) < 90.0f, "zoomed 40 stays narrower (%.2f)", (double)fov_apply(40.0f, sc));
        CHECK(fabsf(fov_apply(70.0f, fov_scale_for(55.0f, 55.0f)) - 70.0f) < 0.01f, "Value = GameFOV changes nothing");
        CHECK(fov_apply(0.0f, sc) == 0.0f && fov_apply(175.0f, sc) == 175.0f, "invalid FOVs untouched");
        // detours against fake views
        struct FakeView { BYTE pad[0x18]; float fov; BYTE rest[0x40]; } v;
        GetCameraViewFn so = o_CamView, sco = o_CineView;
        o_CamView  = [](void*, float, void* view) { ((FakeView*)view)->fov = 55.0f; };
        o_CineView = [](void* c, float dt, void* view) { hk_CamView(c, dt, view); };   // Super::GetCameraView
        fov_set(90.0f); g_fov_live = 1;
        hk_CamView(nullptr, 0.0f, &v);
        CHECK(fabsf(v.fov - 90.0f) < 0.01f, "gameplay camera widened (%.2f)", (double)v.fov);
        hk_CineView(nullptr, 0.0f, &v);
        CHECK(v.fov == 55.0f && g_cine_tid == 0, "cutscene camera kept (%.2f)", (double)v.fov);
        g_fov_live = 0; hk_CamView(nullptr, 0.0f, &v);
        CHECK(v.fov == 55.0f, "toggle off: game FOV");
        fov_set(500.0f);
        CHECK(g_fov_value == FOV_MAX, "value clamped to %.0f", (double)FOV_MAX);
        o_CamView = so; o_CineView = sco; g_fov_live = 0;
        CHECK(parse_key(L"F7", 0) == VK_F7 && parse_key(L"f12", 0) == VK_F12 && parse_key(L"NumPlus", 0) == VK_ADD &&
              parse_key(L"k", 0) == 'K' && parse_key(L"0x76", 0) == 0x76 && parse_key(L"None", 5) == 0 &&
              parse_key(L"", 5) == 5 && parse_key(L"Num4", 0) == VK_NUMPAD4, "hotkey names");
        write_str(L"ff7r_loader.ini", "[FOV]\r\nEnabled=1\r\nValue=100 ; comment\r\nKeyUp=PageUp\r\nStep=2.5\r\n");
        load_config();
        CHECK(g_fov.Enabled && g_fov.Value == 100.0f && g_fov.KeyUp == VK_PRIOR && g_fov.Step == 2.5f && g_fov.KeyDown == VK_F7 &&
              g_fov.KeyRecommended == VK_F10 && g_fov.Recommended == 90.0f, "[FOV] ini values");
        // keys: manual 100, Recommended -> 90, Toggle resets to the game's 55, Up steps from there, Up from 90 = new manual
        fov_set(100.0f); g_fov_manual = 100.0f; g_fov_rec = false; g_fov_live = 1;
        fov_key(FK_REC);
        CHECK(g_fov_live && g_fov_value == 90.0f && g_fov_manual == 100.0f, "recommended key: 90, manual kept");
        bool rs = fov_key(FK_TOGGLE);
        CHECK(rs && g_fov_live && g_fov_value == 55.0f && g_fov_manual == 55.0f && !g_fov_rec, "reset key: game FOV 55, saved");
        fov_key(FK_UP);
        CHECK(g_fov_value == 57.5f && g_fov_manual == 57.5f, "up after reset: steps from 55");
        fov_key(FK_REC); fov_key(FK_REC);
        CHECK(g_fov_value == 57.5f && !g_fov_rec, "recommended key twice: back to 57.5");
        fov_key(FK_REC); bool saves = fov_key(FK_UP);
        CHECK(saves && g_fov_value == 92.5f && g_fov_manual == 92.5f && !g_fov_rec, "up from recommended: 92.5 is the new manual value");
        g_fov_live = 0; fov_key(FK_REC);
        CHECK(g_fov_live && g_fov_value == 90.0f, "recommended key from game FOV: 90");
        CHECK(g_fov_rec, "recommended is showing");                // the window's slider takes over
        win_set_fov(100.0f);
        CHECK(g_fov_value == 100.0f && g_fov_manual == 100.0f && !g_fov_rec, "FOV slider in the window: the new manual value");
        fov_key(FK_REC); fov_key(FK_REC);
        CHECK(g_fov_value == 100.0f, "recommended key twice after the slider: back to the slider's value");
        g_fov_live = 0;
        write_str(L"ff7r_loader.ini", "[FOV]\r\nKeyRecommended=F11\r\nRecommended=95\r\n");
        load_config();
        CHECK(g_fov.KeyRecommended == VK_F11 && g_fov.Recommended == 95.0f, "[FOV] KeyRecommended / Recommended");
        fov_set(95.0f); g_fov_manual = g_fov_value; fov_save();
        wchar_t b[16]; GetPrivateProfileStringW(L"FOV", L"Value", L"", b, 16, g_ini);
        CHECK(wcscmp(b, L"95") == 0, "in-game value saved (%ls)", b);
        del_file(L"ff7r_loader.ini");
        g_fov = FovConfig{ 0, 1, 90.0f, 5.0f, 55.0f, 90.0f, VK_F7, VK_F8, VK_F9, VK_F10 };
    }

    // KeepIniResolution decision logic against a fake FConsoleVariable<FString>
    {
        alignas(16) BYTE fake[0x100]; memset(fake, 0, sizeof(fake));
        static wchar_t cur[32];
        *(wchar_t**)(fake + 0x68) = cur;
        void* fakeptr = fake;
        uintptr_t saved_slot = p_SetResCVar;
        p_SetResCVar = (uintptr_t)&fakeptr;
        CVarSetFn saved_o = o_CVarSet;
        o_CVarSet = stub_set;
        struct Case { uint32_t pri; const wchar_t* curv; uint32_t flags; bool expect_pass; const char* what; } cases[] = {
            { 0x00000000, L"1280x720w",   ECVF_SetByCode,    true,  "constructor value: game may set" },
            { 0x08000000, L"2560x1440wf", ECVF_SetByCode,    true,  "previous game value: menu keeps working" },
            { 0x05000000, L"3440x1440f",  ECVF_SetByCode,    false, "Engine.ini value: game write dropped" },
            { 0x06000000, L"3440x1440f",  ECVF_SetByCode,    false, "ConsoleVariables.ini value: game write dropped" },
            { 0x05000000, L"3440x1440f",  ECVF_SetByConsole, true,  "console write always passes" },
            { 0x01000000, L"1920x1080wf", ECVF_SetByCode,    true,  "scalability value: game may set" },
        };
        for (const Case& c : cases) {
            *(uint32_t*)(fake + 0x18) = c.pri;
            wcscpy(cur, c.curv);
            g_last_set_cvar = nullptr;
            hk_CVarSet(fake, L"1920x1080wf", c.flags);
            CHECK((g_last_set_cvar != nullptr) == c.expect_pass, "KeepIniResolution: %s", c.what);
        }
        int fo = g_cvar_flags_off; g_cvar_flags_off = -1;      // fallback rule
        wcscpy(cur, L"3440x1440f"); g_last_set_cvar = nullptr; hk_CVarSet(fake, L"1920x1080wf", ECVF_SetByCode);
        CHECK(g_last_set_cvar == nullptr, "fallback rule: custom current value blocks");
        wcscpy(cur, L"1280x720w"); g_last_set_cvar = nullptr; hk_CVarSet(fake, L"1920x1080wf", ECVF_SetByCode);
        CHECK(g_last_set_cvar != nullptr, "fallback rule: default current value passes");
        g_cvar_flags_off = fo;
        p_SetResCVar = saved_slot; o_CVarSet = saved_o;
    }

    // command line
    build_cmdline(L"\"G:\\Epic\\FF7\\ff7remake_.exe\" -dx11 -EpicPortal  -epicusername=\"A B\" -DX12 -sm5", L"-dx12");
    CHECK(wcscmp(g_cmdline, L"\"G:\\Epic\\FF7\\ff7remake_.exe\" -EpicPortal  -epicusername=\"A B\" -dx12") == 0, "cmdline strip+append [%ls]", g_cmdline);
    build_cmdline(L"ff7remake_.exe", L"-dx11");
    CHECK(wcscmp(g_cmdline, L"ff7remake_.exe -dx11") == 0, "cmdline bare exe [%ls]", g_cmdline);
    if (real) {
        g_stack = STACK_DX11; strcpy(g_stack_why, "test");
        apply_stack();
        LPWSTR via = ((LPWSTR(WINAPI*)())*(void**)(g_base + 0x4093648))();
        CHECK(via == g_cmdline, "GetCommandLineW IAT slot now returns the rewritten line");
    }

    // payload layering and parsing
    {
        static const char base[] = "\xEF\xBB\xBFr.VSync 0\r\n; comment\r\nt.MaxFPS=120 ; inline\r\nr.SetRes \"3840x2160f\"\r\nonce: r.Foo 1 // c\r\n[x]\r\n";
        static const char user[] = "t.MaxFPS 90\nr.Bar 2\n";
        write_file(L"ff7_cvars_dx11.txt", base, sizeof(base) - 1);
        write_file(L"ff7_cvars_user.txt", user, sizeof(user) - 1);
        g_stack = STACK_DX11;
        resolve_payload();
        const Entry* v = find_entry(L"r.VSync");
        const Entry* f = find_entry(L"t.MaxFPS");
        const Entry* r = find_entry(L"r.SetRes");
        const Entry* o = find_entry(L"r.Foo");
        CHECK(v && wcscmp(v->val, L"0") == 0, "BOM skipped, first line parsed");
        CHECK(f && wcscmp(f->val, L"90") == 0 && f->src == 'u', "user layer overrides stack layer");
        CHECK(r && wcscmp(r->val, L"3840x2160f") == 0 && !r->numeric, "quoted text value");
        CHECK(o && o->once && wcscmp(o->val, L"1") == 0, "once: prefix and // comment");
        CHECK(find_entry(L"r.Bar") && g_count == 5, "entry count %d (sources: %s)", g_count, g_sources);
        // UTF-16 LE file with BOM
        static const wchar_t u16[] = L"\xFEFFr.Tonemapper.Sharpen 0.5\r\nr.VSync 1\r\n";
        write_file(L"ff7_cvars_dx11.txt", u16, sizeof(u16) - sizeof(wchar_t));
        del_file(L"ff7_cvars_user.txt");
        resolve_payload();
        const Entry* s = find_entry(L"r.Tonemapper.Sharpen");
        CHECK(s && wcscmp(s->val, L"0.5") == 0 && s->numeric && g_count == 2, "UTF-16 file parsed (%d)", g_count);
        // test file wins alone
        static const char test[] = "t.MaxFPS 60\n";
        write_file(L"ff7_cvars_test.txt", test, sizeof(test) - 1);
        resolve_payload();
        CHECK(g_count == 1 && find_entry(L"t.MaxFPS"), "anti-placebo file used alone");
        del_file(L"ff7_cvars_test.txt"); del_file(L"ff7_cvars_dx11.txt");
        // nothing on disk: built-in, stack aware
        g_stack = STACK_DX12; resolve_payload();
        const Entry* d = find_entry(L"r.DynamicRes.OperationMode");
        CHECK(d && wcscmp(d->val, L"0") == 0 && !find_entry(L"r.D3D11.UseAllowTearing"), "built-in DX12 defaults (%s)", g_sources);
        g_stack = STACK_DX11; resolve_payload();
        d = find_entry(L"r.DynamicRes.OperationMode");
        CHECK(d && wcscmp(d->val, L"2") == 0, "built-in DX11 defaults (%s)", g_sources);
    }
    // a payload without CVars (every setting at Game default): the render guard still starts, the Materia window needs it
    {
        write_file(L"ff7_cvars_dx11.txt", "; empty\r\n", 9);
        static float live = 67.0f;                                                       // every CVar reads as this
        struct Fake { static void* find(void*, const wchar_t*, int) { static void* cv = (void*)vtbl(); return &cv; }
                      static void set(void*, const wchar_t*, int) { live = -1.0f; }
                      static int geti(void*) { return (int)live; }
                      static float getf(void*) { return live; }
                      static void** vtbl() { static void* v[32]; v[VTBL_FIND / 8] = (void*)find; v[VTBL_SET / 8] = (void*)set;
                                             v[VTBL_GETINT / 8] = (void*)geti; v[VTBL_GETFLOAT / 8] = (void*)getf; return v; } };
        void* obj = (void*)Fake::vtbl(); void* mgr = &obj;
        auto slot = g_mgr_slot; uintptr_t tl = g_text_lo, th = g_text_hi, rl = g_rdata_lo, rh = g_rdata_hi;
        g_text_lo = g_rdata_lo = 0; g_text_hi = g_rdata_hi = ~(uintptr_t)0;
        g_mgr_slot = (decltype(g_mgr_slot))&mgr;
        int rs = g_cfg.ReassertSeconds; g_cfg.ReassertSeconds = 0;
        HANDLE t = CreateThread(nullptr, 0, cvar_worker, nullptr, 0, nullptr);
        for (int i = 0; i < 100 && !g_render_pct; ++i) Sleep(50);
        CHECK(g_count == 0 && g_guard_on && g_render_pct == lroundf(67.0f * 67.0f / 100.0f) && live == 67.0f,
              "no CVars to apply: the render scale is still read for the window, nothing is set (%ld%%)", (long)g_render_pct);
        Sleep(200);                                                                      // past its log line: it sleeps a second
        if (t) { TerminateThread(t, 0); CloseHandle(t); }
        g_mgr_slot = slot; g_text_lo = tl; g_text_hi = th; g_rdata_lo = rl; g_rdata_hi = rh; g_cfg.ReassertSeconds = rs;
        InterlockedExchange(&g_guard_on, 0); InterlockedExchange(&g_render_pct, 0);
        del_file(L"ff7_cvars_dx11.txt");
    }

    // stack auto-detection
    {
        static const char x[] = "x";
        write_str(L"ff7r_loader.ini", "[Stack]\r\nMode=Auto\r\n");
        write_file(L"Luma-Final Fantasy VII Remake.addon", x, 1);
        scan_mods(); load_config();
        CHECK(g_stack == STACK_DX11 && g_mods.luma, "Auto picks DX11 for Luma (%s)", g_stack_why);
        write_file(L"d3d12.dll", x, 1);
        scan_mods(); load_config();
        CHECK(g_stack == STACK_DX12, "Auto picks DX12 when d3d12.dll is present (%s)", g_stack_why);
        write_file(L"scskiller.ini", x, 1);                     // d3d12.dll is now SCSKiller's recorder
        scan_mods(); g_stack = STACK_NONE; load_config();
        CHECK(g_stack == STACK_DX11 && g_mods.scskiller, "SCSKiller's recorder does not override Luma (%s)", g_stack_why);
        del_file(L"Luma-Final Fantasy VII Remake.addon");
        wchar_t ld[MAX_PATH], lb[MAX_PATH]; in_dir(ld, L"Luma"); in_dir(lb, L"Luma\\Bin");
        CreateDirectoryW(ld, nullptr); write_file(L"Luma\\Luma.toml", x, 1); scan_mods();
        CHECK(!ovl_luma_here(), "menu: Luma.toml left behind doesn't count as Luma");
        CreateDirectoryW(lb, nullptr); scan_mods(); g_stack = STACK_NONE; load_config();
        CHECK(ovl_luma_here() && g_stack == STACK_DX11, "Luma 3.x is found by its Luma\\Bin folder: Auto picks DX11, and the menu knows its key (%s)", g_stack_why);
        del_file(L"Luma\\Luma.toml"); RemoveDirectoryW(lb); RemoveDirectoryW(ld);
        scan_mods(); g_stack = STACK_NONE; load_config();
        CHECK(g_stack == STACK_NONE, "SCSKiller's recorder alone does not force DX12 (%s)", g_stack_why);
        del_file(L"d3d12.dll"); del_file(L"scskiller.ini");
        write_file(L"dxgi.dll", x, 1);
        scan_mods(); g_stack = STACK_NONE; load_config();
        CHECK(g_stack == STACK_NONE, "plain ReShade dxgi.dll does not force a stack");
        del_file(L"dxgi.dll");
        write_file(L"renodx-dlss5.addon64", x, 1);              // DLSS 5 add-on is not RenoDX HDR and picks no stack
        scan_mods(); g_stack = STACK_NONE; load_config();
        CHECK(g_mods.dlss5 && !g_mods.renodx && g_stack == STACK_NONE, "DLSS 5 add-on is not taken for RenoDX HDR");
        del_file(L"renodx-dlss5.addon64");
        write_str(L"ff7r_loader.ini", "[Stack]\r\nMode=DX12 ; comment\r\n[Performance]\r\nProcessPriority=High\r\nCacheCCDAffinity=Off\r\n");
        scan_mods(); load_config();
        CHECK(g_stack == STACK_DX12 && g_cfg.PriorityClass == HIGH_PRIORITY_CLASS && g_cfg.CacheCCDAffinity == 0, "ini values with inline comment");
        del_file(L"ff7r_loader.ini");
    }
    // Materia window: option table, stored choices, CVar file rewrite
    {
        bool known = true;
        for (const wchar_t* const* k = LIVE_KEYS; *k; ++k) { int i = opt_index(*k); if (i < 0 || OPTS[i].tgt != T_RUN) { known = false; logln("  unknown live key %ls", *k); } }
        CHECK(known, "every live key is a CVar option of Materia");
        g_stack = STACK_DX11; g_win_mask = M_DX11;
        int up = opt_index(L"Upscale"), rs = opt_index(L"ResScale"), res = opt_index(L"Resolution"), fc = opt_index(L"FrameCap"),
            fov = opt_index(L"FOV"), an = opt_index(L"Aniso"), vg = opt_index(L"Vignette"), dl = opt_index(L"DLSSPreset");
        CHECK(win_shows(up) && !win_shows(rs) && !win_shows(res) && win_shows(fov) && !win_shows(dl), "DX11 window: Luma scale, FOV; no resolution, no DLSS model");
        CHECK(dl >= 0 && nchoices(dl) == 10 && !wcscmp(OPTS[dl].ch[9].label, L"O (newer DLLs)"), "all ten DLSS models can be picked");
        CHECK(win_live(up) && win_live(fc) && !win_live(an) && !win_live(vg), "live vs after restart (Aniso, Vignette with Luma)");
        g_win_mask = M_DX12;
        CHECK(win_shows(rs) && !win_shows(up) && win_live(vg), "DX12 window: plain render scale, live vignette");
        g_win_mask = M_DX11;
        CHECK(win_shows(opt_index(L"Bloom")) && win_shows(vg), "DX11 window: bloom and vignette, also with Luma 3.x (Materia's settings win)");
        CHECK(stored_choice(up, L"Quality (67%)", PR_RECOMMENDED) == 2 && stored_choice(up, L"Quality", PR_RECOMMENDED) == 2 &&
              stored_choice(up, L"5", PR_RECOMMENDED) == 5 && stored_choice(up, L"", PR_VANILLA) == 0 && stored_choice(up, L"", PR_RECOMMENDED) == 2,
              "stored choice: label, stem, index, preset");
        std::string l;
        CHECK(choice_lines(up, 6, 50, l) && l.find("MinScreenPercentage 50\n") != std::string::npos && l.find("OperationMode 2") != std::string::npos, "custom 50%% lines");
        CHECK(choice_lines(up, 6, 100, l) && l.find("OperationMode 0") != std::string::npos, "custom 100%% = DLAA lines");
        CHECK(!choice_lines(res, 1, 0, l), "resolution choices are not written from the window");
        std::string nm[16]; int nn = option_names(up, nm, 16);
        bool sp = false, cpu = false; for (int k = 0; k < nn; ++k) { if (nm[k] == "r.ScreenPercentage") sp = true; if (nm[k] == "r.DynamicRes.CPUBoundScreenPercentage") cpu = true; }
        CHECK(nn == 6 && sp && cpu, "render scale names (%d)", nn);

        write_str(L"ff7_cvars_dx11.txt", "; Generated by Materia\r\n\r\n; DLSS render scale (Luma): Quality (67%)\r\nr.DynamicRes.OperationMode 2\r\n"
                  "r.DynamicRes.PausingDenied 1\r\nr.DynamicRes.MinScreenPercentage 67\r\nr.DynamicRes.MaxScreenPercentage 67\r\n"
                  "r.DynamicRes.CPUBoundScreenPercentage 67\r\n; Frame rate cap: 120 fps (max, for 144 Hz+ VRR)\r\nt.MaxFPS 120\r\nr.VSync 1\r\n");
        write_str(L"ff7r_loader.ini", "[Configurator]\r\nStack=DX11\r\nUpscale=Quality (67%)\r\n");
        win_commit(up, 6, 50);
        char* b = nullptr; long n = 0; std::string f;
        if (read_whole(L"ff7_cvars_dx11.txt", b, n)) { f.assign(b, n); free(b); }
        CHECK(f.find("MinScreenPercentage 67") == std::string::npos && f.find("; DLSS render scale (Luma): Custom (box below)\r\nr.DynamicRes.OperationMode 2\r\n") != std::string::npos &&
              f.find("CPUBoundScreenPercentage 50\r\n") != std::string::npos && f.find("t.MaxFPS 120\r\nr.VSync 1\r\n") != std::string::npos &&
              f.find("; Generated by Materia") == 0, "render scale block rewritten, other lines kept");
        wchar_t v[64];
        ini_str(L"Configurator", L"Upscale", L"", v, 64);
        CHECK(!wcscmp(v, L"Custom (box below)") && ini_int(L"Configurator", L"RenderScale", 0) == 50, "render scale saved for Materia");
        CHECK(strstr(g_win_note, "next start") != nullptr, "no game: note says next start (%s)", g_win_note);
        {                                                                 // a settings file that can't be read: here one past the 4 MB limit
            auto put = [](const std::string& d) { HANDLE h = CreateFileW(L"ff7_cvars_dx11.txt", GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr); DWORD w = 0; WriteFile(h, d.data(), (DWORD)d.size(), &w, nullptr); CloseHandle(h); };
            const std::string big = f + std::string(5 << 20, ';');
            put(big);
            win_commit(fc, 0, 0);
            CHECK(strstr(g_win_note, "Could not save") != nullptr, "settings file that can't be read: says so (%s)", g_win_note);
            WIN32_FILE_ATTRIBUTE_DATA fa = {}; GetFileAttributesExW(L"ff7_cvars_dx11.txt", GetFileExInfoStandard, &fa);
            CHECK(!f.empty() && fa.nFileSizeLow == big.size(), "and every other setting in it is still there");
            put(f);
        }
        win_commit(fc, 0, 0);
        f.clear(); if (read_whole(L"ff7_cvars_dx11.txt", b, n)) { f.assign(b, n); free(b); }
        CHECK(f.find("MaxFPS") == std::string::npos && f.find("Frame rate cap") == std::string::npos && f.find("r.VSync 1") != std::string::npos, "game-default choice removes its block");
        g_win_fov = 95; g_fov_live = 1; win_commit_fov();
        ini_str(L"Configurator", L"FOV", L"", v, 64);
        CHECK(ini_int(L"FOV", L"Enabled", 0) == 1 && ini_int(L"FOV", L"Value", 0) == 95 && !wcscmp(v, L"95"), "FOV saved with Materia's choice");
        win_load();
        CHECK(g_win_mask == M_DX11 && g_win_sel[up] == 6 && g_win_scale == 50 && g_win_sel[fc] == 0, "window reads the saved choices");
        write_str(L"ff7_cvars_test.txt", "t.MaxFPS 30\r\n");
        win_commit(fc, 2, 0);
        CHECK(strstr(g_win_note, "test profile") != nullptr, "test profile on: says so");
        del_file(L"ff7_cvars_test.txt"); del_file(L"ff7_cvars_dx11.txt"); del_file(L"ff7r_loader.ini");
        g_fov_live = 0; g_stack = STACK_NONE;
    }
    // V-Cache CCD selection
    {
        const char* why = "";
        L3Cache x7950[2] = { { 96u << 20, 0, 0x0000FFFF }, { 32u << 20, 0, 0xFFFF0000 } };
        CHECK(pick_vcache_l3(x7950, 2, &why) == 0, "7950X3D layout picks the 96 MB CCD (%s)", why);
        L3Cache x9950b[2] = { { 32u << 20, 0, 0x0000FFFF }, { 96u << 20, 0, 0xFFFF0000 } };
        CHECK(pick_vcache_l3(x9950b, 2, &why) == 1, "V-Cache on the second CCD is found (%s)", why);
        L3Cache x7950n[2] = { { 32u << 20, 0, 0x0000FFFF }, { 32u << 20, 0, 0xFFFF0000 } };
        CHECK(pick_vcache_l3(x7950n, 2, &why) < 0, "plain dual-CCD: no change (%s)", why);
        L3Cache x9800[1] = { { 96u << 20, 0, 0xFFFF } };
        CHECK(pick_vcache_l3(x9800, 1, &why) < 0, "single CCD: no change (%s)", why);
        L3Cache dual[2] = { { 96u << 20, 0, 0x0000FFFF }, { 96u << 20, 0, 0xFFFF0000 } };
        CHECK(pick_vcache_l3(dual, 2, &why) < 0, "two V-Cache CCDs: no change (%s)", why);
    }
    logln("TEST RESULT: %d failure(s)", g_fail);
    printf("%d failure(s)\n", g_fail);
    return g_fail ? 1 : 0;
}
#endif
