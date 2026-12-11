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
//
// What it does at startup (DllMain of the game process, before WinMain):
//   * Signatures: one pass over .text finds every function/global it needs.
//     A signature that is missing or ambiguous disables only its own feature.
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
#include <dxgi.h>
#include "minhook/MinHook.h"
#include "materia_options.h"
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

#define LOADER_VERSION "3.8"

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
static uintptr_t g_img_hi = 0;
static DWORD     g_tds = 0;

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

static bool parse_module(uintptr_t base) {
    if (*(WORD*)base != 0x5A4D) return false;
    uintptr_t nt = base + (uintptr_t)*(LONG*)(base + 0x3C);
    if (*(DWORD*)nt != 0x00004550) return false;
    g_tds = *(DWORD*)(nt + 8);
    WORD nsec    = *(WORD*)(nt + 6);
    WORD optsize = *(WORD*)(nt + 0x14);
    g_img_hi = base + *(DWORD*)(nt + 0x18 + 0x38);    // SizeOfImage
    uintptr_t sec = nt + 0x18 + optsize;
    for (WORD i = 0; i < nsec; ++i) {
        uintptr_t sh = sec + (uintptr_t)i * 0x28;
        char nm[9]; memcpy(nm, (void*)sh, 8); nm[8] = 0;
        DWORD vsize = *(DWORD*)(sh + 8);
        DWORD va    = *(DWORD*)(sh + 0xC);
        if      (memcmp(nm, ".text", 6)  == 0) { g_text_lo  = base + va; g_text_hi  = g_text_lo  + vsize; }
        else if (memcmp(nm, ".rdata", 7) == 0) { g_rdata_lo = base + va; g_rdata_hi = g_rdata_lo + vsize; }
    }
    return g_text_lo && g_rdata_lo;
}

// --- game profiles ---
//   Everything game-specific lives here. A new game (FFVII Rebirth, ...) is a
//   new profile: its EXE name, file names, one signature per slot (nullptr when
//   the feature does not apply) and the struct offsets used by the detours.
enum SigKind { SIG_FUNC, SIG_RIP, SIG_PATCH, SIG_MULTI };
enum Slot { S_SCO, S_VIEWPORT, S_PAKEXISTS, S_LOOSE, S_INPUTA, S_INPUTB, S_CVARSET, S_CONSTATE,
            S_MAXFPS, S_SETRES, S_WINMODE, S_GENGINE, S_FINDSITE, S_CAMVIEW, S_CINEVIEW, SLOT_COUNT };
static const char* const SLOT_NAMES[SLOT_COUNT] = {
    "StaticConstructObject", "ViewportInit", "PakFileExists", "AllowLooseFile", "InputA", "InputB",
    "CVarSet", "ConsoleState", "MaxFPSPriority", "SetResCVar", "WindowModeStr", "GEngine", "FindCVarCallSite",
    "CameraGetView", "CineCameraGetView" };

struct SigDef { const char* pat; SigKind kind; int disp_off; int next_off; };
struct KnownBuild { DWORD tds; const char* name; };

struct GameProfile {
    const wchar_t* exe;                 // process name (with the underscore)
    const char*    title;
    const wchar_t* docs_folder;         // Documents\My Games\<docs_folder>\Saved\Config\WindowsNoEditor
    const wchar_t* ini_name;            // loader settings
    const wchar_t* log_name;
    const wchar_t* cvar_base;           // <cvar_base>.txt, _dx11.txt, _dx12.txt, _user.txt, _test.txt
    const wchar_t* appdata_dir;         // %LOCALAPPDATA%\<appdata_dir> takes the log when the game folder is read-only
    SigDef         sigs[SLOT_COUNT];
    unsigned       engine_console_class;     // UEngine::ConsoleClass
    unsigned       viewport_console;         // UGameViewportClient::ViewportConsole
    unsigned       view_fov;                 // FMinimalViewInfo::FOV (horizontal degrees)
    float          game_fov;                 // FOV of the game's standard gameplay camera
    const wchar_t* probe_cvars[2];           // names that validate FindConsoleVariable call sites
    const wchar_t* registry_gate[3];         // CVars that must exist before the payload is applied
    const wchar_t* setres_defaults[2];       // fallback rule for KeepIniResolution
    KnownBuild     builds[4];
    const char*    builtin_common;           // payload used when no file exists
    const char*    builtin_dx11;
    const char*    builtin_dx12;
};

static const GameProfile PROFILES[] = {
  {
    L"ff7remake_.exe", "FINAL FANTASY VII REMAKE INTERGRADE",
    L"FINAL FANTASY VII REMAKE", L"ff7r_loader.ini", L"ff7r_loader.log", L"ff7_cvars", L"FF7R Loader",
    {
      /* S_SCO       */ { "48 89 5C 24 18 55 56 57 41 54 41 55 41 56 41 57 48 81 EC A0 01 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 84 24 98 01 00 00", SIG_FUNC, 0, 0 },
      /* S_VIEWPORT  */ { "48 89 5C 24 10 57 48 83 EC 30 48 8B D9 C6 41 78 00 48 8B 0D ?? ?? ?? ?? 48 8D 05 ?? ?? ?? ?? 48 89 44 24 20 4C 8D 4C 24 20 C7 44 24 28 00 00 00 00", SIG_FUNC, 0, 0 },
      /* S_PAKEXISTS */ { "4C 89 44 24 18 55 53 56 57 41 54 41 55 41 56 41 57 48 8D 6C 24 E1 48 81 EC 88 00 00 00 45 33 E4 4C 8B F1", SIG_FUNC, 0, 0 },
      /* S_LOOSE     */ { "48 89 5C 24 10 48 89 6C 24 20 56 57 41 56 48 83 EC 30 4C 8B F1 45 33 C0 48 8D 4C 24 20 48 8B F2", SIG_FUNC, 0, 0 },
      /* S_INPUTA    */ { "48 89 5C 24 20 55 56 57 41 54 41 55 41 56 41 57 48 8D AC 24 F0 FE FF FF 48 81 EC 10 02 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 85 F0 00 00 00 48 8B 99 38 52 00 00 45 33 ED", SIG_FUNC, 0, 0 },
      /* S_INPUTB    */ { "48 89 5C 24 10 55 56 57 41 54 41 55 41 56 41 57 48 8D AC 24 00 FF FF FF 48 81 EC 00 02 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 85 F0 00 00 00 48 8B 99 38 52 00 00 45 33 ED 45 0F B6 70 3C", SIG_FUNC, 0, 0 },
      /* S_CVARSET   */ { "40 55 56 41 57 48 83 EC 20 48 8B F2 45 8B F8 41 8B D0 48 8B E9 E8 ?? ?? ?? ?? 84 C0 0F 84 ?? ?? ?? ?? 48 89 5C 24 40", SIG_FUNC, 0, 0 },
      /* S_CONSTATE  */ { "48 89 5C 24 18 48 89 7C 24 20 48 89 54 24 10 55 48 8B EC 48 83 EC 40 48 8B 05 ?? ?? ?? ?? 48 8B DA 48 8B F9", SIG_FUNC, 0, 0 },
      /* S_MAXFPS    */ { "0F 44 C1 48 8B CB 44 8B C0 0F 28 74 24 20 48 83 C4 30 5B E9 ?? ?? ?? ??", SIG_PATCH, 0, 0 },
      /* S_SETRES    */ { "4C 39 25 ?? ?? ?? ?? 74 66 48 8D 0D ?? ?? ?? ?? 83 FB 02 48 8D 05 ?? ?? ?? ?? 45 8B CE 48 0F 44 C1 48 8D 15 ?? ?? ?? ?? 48 8D 4C 24 30 48 89 44 24 20", SIG_RIP, 3, 7 },
      /* S_WINMODE   */ { "48 8D 05 ?? ?? ?? ?? 45 8B CE 48 0F 44 C1 48 8D 15 ?? ?? ?? ?? 48 8D 4C 24 30 48 89 44 24 20 45 8B C7 E8 ?? ?? ?? ?? 48 8B 0D ?? ?? ?? ??", SIG_RIP, 3, 7 },
      /* S_GENGINE   */ { "48 8B 05 ?? ?? ?? ?? C6 43 68 00 48 8B 5C 24 30 C6 80 F9 0A 00 00 01 48 83 C4 20 5F C3", SIG_RIP, 3, 7 },
      // FindConsoleVariable call site: mov rcx,[rip+mgr]; mov rax,[rcx]; lea rdx,[rip+name]; call [rax+0x90]
      /* S_FINDSITE  */ { "48 8B 0D ?? ?? ?? ?? 48 8B 01 48 8D 15 ?? ?? ?? ?? FF 90 90 00 00 00", SIG_MULTI, 3, 7 },
      // UCameraComponent::GetCameraView(this, DeltaTime, FMinimalViewInfo& View): every camera's FOV passes here
      /* S_CAMVIEW   */ { "4C 8B DC 55 56 57 49 8D AB B8 FE FF FF 48 81 EC 30 02 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 85 80 00 00 00 F6 81 C4 02 00 00 04", SIG_FUNC, 0, 0 },
      // UCineCameraComponent::GetCameraView: UpdateCameraLens(); Super::GetCameraView(); (cutscene cameras)
      /* S_CINEVIEW  */ { "48 89 5C 24 08 57 48 83 EC 30 0F 29 74 24 20 49 8B D8 0F 28 F1 48 8B F9 E8 ?? ?? ?? ?? 4C 8B C3 0F 28 CE 48 8B CF E8 ?? ?? ?? ?? 48 8B 07 4C 8B C3 0F 28 CE 48 8B CF", SIG_FUNC, 0, 0 },
    },
    0xF8, 0x38, 0x18, 55.0f,
    { L"t.MaxFPS", L"r.VSync" },
    { L"r.VSync", L"r.TemporalAASamples", L"r.MotionBlur.Max" },
    { L"1920x1080wf", L"1280x720w" },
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

// --- signature scanner ---
//   One pass over .text. Each signature is anchored on its first run of >= 4
//   fixed bytes; a full masked compare follows only on an anchor hit.
struct Sig {
    const char* name;
    const char* pat;
    SigKind     kind;
    int         disp_off;   // SIG_RIP / SIG_MULTI: offset of disp32 in the match
    int         next_off;   // SIG_RIP / SIG_MULTI: offset of the next instruction
    BYTE  bytes[128];
    BYTE  mask[128];
    int   len;
    int   anchor;
    DWORD anchor_val;
    int   hits;
    uintptr_t match;
    uintptr_t multi[64];
};
static Sig g_sigs[SLOT_COUNT];

static int hexv(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}
static bool compile_sig(Sig& s) {
    s.len = 0; s.anchor = -1; s.hits = 0; s.match = 0;
    if (!s.pat) return false;
    for (const char* p = s.pat; *p && s.len < 128; ) {
        if (*p == ' ') { ++p; continue; }
        if (p[0] == '?' && p[1] == '?') { s.bytes[s.len] = 0; s.mask[s.len] = 0; ++s.len; p += 2; continue; }
        int h = hexv(p[0]), l = hexv(p[1]);
        if (h < 0 || l < 0) return false;
        s.bytes[s.len] = (BYTE)(h * 16 + l); s.mask[s.len] = 1; ++s.len; p += 2;
    }
    for (int i = 0; i + 4 <= s.len; ++i)
        if (s.mask[i] && s.mask[i+1] && s.mask[i+2] && s.mask[i+3]) { s.anchor = i; break; }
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
// SIG_MULTI filter: keep only FindConsoleVariable call sites that look up one
// of the profile's probe CVars (lea rdx,[rip+name] sits at +10 in the pattern).
static bool multi_accept(uintptr_t site) {
    uintptr_t name = rip_target(site + 10, 3, 7);
    return wide_eq_image(name, g_prof->probe_cvars[0]) || wide_eq_image(name, g_prof->probe_cvars[1]);
}
static void scan_text() {
    const BYTE* lo = (const BYTE*)g_text_lo;
    const BYTE* hi = (const BYTE*)g_text_hi;
    size_t n = (size_t)(hi - lo);
    // bucket signatures by the first byte of their anchor
    static signed char bucket[256][SLOT_COUNT + 1];
    for (int b = 0; b < 256; ++b) bucket[b][0] = -1;
    for (int k = 0; k < SLOT_COUNT; ++k) {
        if (g_sigs[k].anchor < 0) continue;
        signed char* row = bucket[g_sigs[k].bytes[g_sigs[k].anchor]];
        int j = 0; while (row[j] >= 0) ++j;
        row[j] = (signed char)k; row[j + 1] = -1;
    }
    for (size_t i = 0; i + 4 <= n; ++i) {
        const signed char* row = bucket[lo[i]];
        if (row[0] < 0) continue;
        DWORD v; memcpy(&v, lo + i, 4);
        for (int r = 0; row[r] >= 0; ++r) {
            Sig& s = g_sigs[row[r]];
            if (v != s.anchor_val) continue;
            if (i < (size_t)s.anchor) continue;
            size_t st = i - (size_t)s.anchor;
            if (st + (size_t)s.len > n) continue;
            const BYTE* q = lo + st;
            bool ok = true;
            for (int j = 0; j < s.len; ++j) if (s.mask[j] && q[j] != s.bytes[j]) { ok = false; break; }
            if (!ok) continue;
            if (s.kind == SIG_MULTI) { if (!multi_accept((uintptr_t)q)) continue; if (s.hits < 64) s.multi[s.hits] = (uintptr_t)q; }
            else if (s.hits == 0) s.match = (uintptr_t)q;
            ++s.hits;
        }
    }
}
// Resolved address for a unique signature, or 0.
static uintptr_t resolved(int k) {
    Sig& s = g_sigs[k];
    if (s.hits != 1) return 0;
    if (s.kind == SIG_RIP) {
        uintptr_t t = rip_target(s.match, s.disp_off, s.next_off);
        return in_image(t) ? t : 0;
    }
    return s.match;
}

// --- config ---
struct Config {
    int DevConsole, ConsoleBlocksInput, LooseFiles, KeepIniResolution, MaxFPSIniPriority,
        ExclusiveFullscreen, CVarPayload, ExitGuard;
    int ExitGuardSeconds, ReassertSeconds;
    DWORD PriorityClass;          // 0 = leave alone
    int CacheCCDAffinity;         // 0 off, 1 auto
    int InGameWindow;             // Materia window in the ReShade overlay
};
static Config g_cfg = { 1, 1, 1, 1, 1, 0, 1, 1,  3, 20,  0, 1,  1 };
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
        { L"Insert", VK_INSERT }, { L"Delete", VK_DELETE }, { L"Home", VK_HOME }, { L"End", VK_END } };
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
    bool d3d12, scskiller, scs_chain, dxgi, luma, renodx, dlss5, dlssnr, streamline, optiscaler, reshade_ini, ffviihook, ue4ss, asi_dsound, asi_winmm;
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
    g_cfg.ExitGuardSeconds    = ini_int(L"Advanced", L"ExitGuardSeconds", g_cfg.ExitGuardSeconds);
    g_cfg.ReassertSeconds     = ini_int(L"Advanced", L"ReassertSeconds",  g_cfg.ReassertSeconds);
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

static volatile LONG g_console_made = 0;

static void hk_ViewportInit(void* vc, void* a2) {
    void* engine = p_GEngine ? *(void**)p_GEngine : nullptr;
    if (engine && vc) {
        void* cls = *(void**)((uintptr_t)engine + g_prof->engine_console_class);
        if (cls) {
            void* con = p_StaticConstructObject(cls, vc, 0, 0, 0, nullptr, 0, nullptr, 0);
            *(void**)((uintptr_t)vc + g_prof->viewport_console) = con;
            if (InterlockedExchange(&g_console_made, 1) == 0)
                logln("dev console: created UConsole 0x%llX for viewport 0x%llX", (unsigned long long)con, (unsigned long long)vc);
        }
    }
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
    if (p_SetResCVar && (flags & ECVF_SetByMask) == ECVF_SetByCode && cvar == *(void**)p_SetResCVar) {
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
    if (MH_CreateHook((void*)t, detour, orig) != MH_OK) { logln("  hook %s: MH_CreateHook failed", g_sigs[k].name); return false; }
    if (MH_QueueEnableHook((void*)t) != MH_OK)          { logln("  hook %s: MH_QueueEnableHook failed", g_sigs[k].name); return false; }
    logln("  hook %-22s at RVA 0x%llX", g_sigs[k].name, (unsigned long long)(t - g_base));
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

static void hk_CamView(void* comp, float dt, void* view) {
    o_CamView(comp, dt, view);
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

static void resolve_console_manager() {
    Sig& s = g_sigs[S_FINDSITE];
    int cnt = s.hits < 64 ? s.hits : 64;
    int agree = 0, conflict = 0;
    for (int i = 0; i < cnt; ++i) {
        uintptr_t slot = rip_target(s.multi[i], 3, 7);
        if (!in_image(slot)) continue;
        if (!g_mgr_slot) { g_mgr_slot = slot; ++agree; }
        else if (slot == g_mgr_slot) ++agree;
        else ++conflict;
    }
    if (conflict) { logln("console manager: %d conflicting call sites; CVar payload disabled", conflict); g_mgr_slot = 0; }
    else if (g_mgr_slot) logln("console manager: global at RVA 0x%llX (%d call site(s) agree)", (unsigned long long)(g_mgr_slot - g_base), agree);
    else logln("console manager: not found; CVar payload disabled");
}

// --- startup patching (runs in DllMain, before the game's WinMain) ---
static void install_features() {
    for (int k = 0; k < SLOT_COUNT; ++k) {
        Sig& s = g_sigs[k];
        memset(&s, 0, sizeof(s));
        s.name = SLOT_NAMES[k]; s.pat = g_prof->sigs[k].pat; s.kind = g_prof->sigs[k].kind;
        s.disp_off = g_prof->sigs[k].disp_off; s.next_off = g_prof->sigs[k].next_off;
        if (!compile_sig(s)) { s.anchor = -1; if (s.pat) logln("internal: bad signature %s", s.name); }
    }
    DWORD t0 = GetTickCount();
    scan_text();
    logln("signature scan: %lu ms over %llu MB of code", GetTickCount() - t0,
          (unsigned long long)((g_text_hi - g_text_lo) >> 20));
    int missing = 0;
    for (int k = 0; k < SLOT_COUNT; ++k) {
        Sig& s = g_sigs[k];
        if (!s.pat) continue;
        if (s.kind == SIG_MULTI) logln("  sig %-22s %d matching site(s)", s.name, s.hits);
        else if (s.hits == 1)    logln("  sig %-22s found  RVA 0x%llX", s.name, (unsigned long long)(s.match - g_base));
        else { ++missing;        logln("  sig %-22s %s", s.name, s.hits ? "AMBIGUOUS (skipped)" : "NOT FOUND (skipped)"); }
    }
    if (missing && g_mods.ffviihook)
        logln("  note: FFVIIHook (xinput1_3.dll) patches the same functions; remove it and the missing signatures should return");

    if (MH_Initialize() != MH_OK) { logln("FATAL: MinHook init failed; no game features"); return; }

    logln("features:");
    const char* st_console = "off", *st_input = "off", *st_loose = "off", *st_res = "off", *st_fps = "off", *st_fs = "off";
    if (g_cfg.DevConsole) {
        p_StaticConstructObject = (StaticConstructObjectFn)resolved(S_SCO);
        p_GEngine = resolved(S_GENGINE);
        bool ok = p_StaticConstructObject && p_GEngine &&
                  hook(S_VIEWPORT, (void*)hk_ViewportInit, (void**)&o_ViewportInit);
        st_console = ok ? "ON" : "unavailable";
        if (ok && g_cfg.ConsoleBlocksInput) {
            bool b = hook(S_CONSTATE, (void*)hk_ConsoleState, &o_ConsoleState);
            int n = 0;
            if (b) { n += hook(S_INPUTA, (void*)hk_InputA, &o_InputA); n += hook(S_INPUTB, (void*)hk_InputB, &o_InputB); }
            st_input = (b && n == 2) ? "ON" : (b && n) ? "PARTIAL" : "unavailable";
        } else if (g_cfg.ConsoleBlocksInput) st_input = "needs DevConsole";
    }
    if (g_cfg.LooseFiles) {
        bool a = hook(S_PAKEXISTS, (void*)hk_PakFileExists, (void**)&o_PakFileExists);
        bool b = hook(S_LOOSE, (void*)hk_AllowLooseFile, &o_AllowLooseFile);
        st_loose = (a && b) ? "ON" : (a || b) ? "PARTIAL" : "unavailable";
    }
    if (g_cfg.KeepIniResolution) {
        p_SetResCVar = resolved(S_SETRES);
        uintptr_t setfn = resolved(S_CVARSET);
        if (setfn) find_cvar_offsets(setfn);
        bool rule = g_cvar_flags_off >= 0 || g_cvar_value_off >= 0;
        bool ok = p_SetResCVar && rule && hook(S_CVARSET, (void*)hk_CVarSet, (void**)&o_CVarSet);
        st_res = ok ? (g_cvar_flags_off >= 0 ? "ON" : "ON (fallback rule)") : "unavailable";
        if (setfn) logln("  cvar layout: flags +0x%X, value +0x%X", g_cvar_flags_off, g_cvar_value_off);
    }
    if (g_cfg.MaxFPSIniPriority) {
        uintptr_t at = resolved(S_MAXFPS);
        static const BYTE orig[3] = { 0x0F, 0x44, 0xC1 };   // cmove eax,ecx
        static const BYTE repl[3] = { 0x90, 0x89, 0xC8 };   // nop; mov eax,ecx  (always ECVF_SetByScalability)
        bool ok = at && memcmp((void*)at, orig, 3) == 0 && patch_bytes(at, repl, 3);
        st_fps = ok ? "ON" : "unavailable";
    }
    if (g_cfg.ExclusiveFullscreen) {
        uintptr_t at = resolved(S_WINMODE);
        bool ok = at && in_rdata(at) && wide_eq_image(at, L"wf");
        if (ok) { static const wchar_t f[2] = { L'f', 0 }; ok = patch_bytes(at, f, 4); }
        st_fs = ok ? "ON" : "unavailable";
    }
    const char* st_fov = "off";
    if (g_fov.Enabled || g_fov.Hotkeys) {
        fov_set(g_fov.Value);
        g_fov_manual = g_fov_value;
        g_fov_live = g_fov.Enabled;
        bool a = hook(S_CAMVIEW, (void*)hk_CamView, (void**)&o_CamView);
        bool b = a && hook(S_CINEVIEW, (void*)hk_CineView, (void**)&o_CineView);
        static char fovst[96];
        if (a && b) _snprintf(fovst, sizeof(fovst), "%s %.0f (game %.0f)%s", g_fov.Enabled ? "ON" : "game FOV,", (double)g_fov.Value,
                              (double)g_fov.GameFOV, g_fov.Hotkeys ? ", hotkeys" : "");
        else if (a) { MH_QueueDisableHook((void*)resolved(S_CAMVIEW)); strcpy(fovst, "unavailable (cutscene camera not found)"); }
        else strcpy(fovst, "unavailable");
        fovst[sizeof(fovst)-1] = 0;
        st_fov = fovst;
        g_fov_hooked = a && b;
    }
    MH_STATUS ap = MH_ApplyQueued();
    if (ap != MH_OK) logln("  WARNING: MH_ApplyQueued returned %d; hooked features may be inactive", (int)ap);

    logln("  DevConsole ............. %s", st_console);
    logln("  ConsoleBlocksInput ..... %s", st_input);
    logln("  LooseFiles (Engine.ini)  %s", st_loose);
    logln("  KeepIniResolution ...... %s", st_res);
    logln("  MaxFPSIniPriority ...... %s", st_fps);
    logln("  ExclusiveFullscreen .... %s", st_fs);
    logln("  FOV .................... %s", st_fov);
    if (g_cfg.CVarPayload) resolve_console_manager();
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
static bool valid_obj(void* obj, unsigned methoff) {
    if (!obj || !readable(obj, sizeof(void*))) return false;
    uintptr_t vtbl = *(uintptr_t*)obj;
    if (!in_rdata(vtbl)) return false;
    if (!readable((void*)(vtbl + methoff), sizeof(void*))) return false;
    return in_text(*(uintptr_t*)(vtbl + methoff));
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
    if (g_count == 0) { logln("cvars: nothing to apply"); return 0; }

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
          g_mods.luma ? "Luma " : "", g_mods.dlss5 ? "DLSS5 " : "",
          !g_mods.d3d12 ? "" : g_mods.scskiller ? "d3d12.dll(SCSKiller recorder) " : "d3d12.dll(AsyncShaderCompile) ",
          g_mods.renodx ? "RenoDX " : "", (g_mods.dxgi && !g_mods.luma) ? "dxgi.dll(ReShade) " : "",
          g_mods.asi_dsound ? "dsound.dll(ASI loader, e.g. FF7RemakeFix) " : "", g_mods.asi_winmm ? "winmm.dll(ASI loader) " : "",
          g_mods.ffviihook ? "xinput1_3.dll(FFVIIHook!) " : "", g_mods.ue4ss ? "UE4SS " : "");
    if (g_mods.luma && !g_mods.dxgi) logln("WARNING: Luma add-on found but no dxgi.dll (ReShade); Luma will not load");
    if (g_mods.luma && g_mods.renodx) logln("WARNING: Luma and RenoDX are both present. Both replace the HDR output; keep one.");
    if (g_mods.dlss5 && !g_mods.luma)   logln("WARNING: DLSS 5 add-on found but no Luma; it works on top of Luma's DLSS (DX11)");
    if (g_mods.dlss5 && !g_mods.dlssnr) logln("WARNING: DLSS 5 add-on found but no nvngx_dlssnr.dll; put it in Materia's Mods\\DLSS-NR folder and press Install");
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
    if (g_stack == STACK_DX11 && g_mods.renodx && !g_mods.luma)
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
    return "unlisted build (signatures decide)";
}
static void log_system() {
    typedef LONG (WINAPI *RtlGetVersionFn)(OSVERSIONINFOW*);
    OSVERSIONINFOW vi; memset(&vi, 0, sizeof(vi)); vi.dwOSVersionInfoSize = sizeof(vi);
    RtlGetVersionFn rgv = (RtlGetVersionFn)(void*)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
    if (rgv) rgv(&vi);
    SYSTEM_INFO si; GetSystemInfo(&si);
    logln("system: Windows %lu.%lu build %lu, %lu logical processors", vi.dwMajorVersion, vi.dwMinorVersion, vi.dwBuildNumber, si.dwNumberOfProcessors);
}

BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID) {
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
    logln("FF7R Loader v" LOADER_VERSION " (%ls) | %s | TimeDateStamp 0x%08X (%s) | base 0x%llX",
          g_proxy_name, g_prof->title, (unsigned)g_tds, build_name(), (unsigned long long)g_base);
    log_system();
    report_mods();
    apply_stack();
    apply_cpu_options();
    install_features();

    if (g_cfg.CVarPayload && g_mgr_slot) {
        HANDLE h = CreateThread(nullptr, 0, cvar_worker, nullptr, 0, nullptr);
        if (h) CloseHandle(h);
    } else if (!g_cfg.CVarPayload) logln("cvars: CVarPayload=0, payload disabled");
    if (g_fov_hooked && g_fov.Hotkeys) {
        HANDLE k = CreateThread(nullptr, 0, fov_keys, nullptr, 0, nullptr);
        if (k) CloseHandle(k);
    }
    if (g_cfg.InGameWindow) {
        HANDLE w = CreateThread(nullptr, 0, win_thread, nullptr, 0, nullptr);
        if (w) CloseHandle(w);
    } else logln("window: InGameWindow=0, no Materia window");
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

int wmain(int argc, wchar_t** argv) {
    if (argc < 2) return 2;
    InitializeCriticalSection(&g_logcs);
    g_self = GetModuleHandleW(nullptr);
    dll_dir(g_dir, MAX_PATH);
    _snwprintf(g_logpath, MAX_PATH, L"%lsff7r_loader_test.log", g_dir);
    DeleteFileW(g_logpath);
    HMODULE m = LoadLibraryExW(argv[1], nullptr, DONT_RESOLVE_DLL_REFERENCES);
    if (!m) { printf("map failed %lu\n", GetLastError()); return 1; }
    g_base = (uintptr_t)m;
    if (!parse_module(g_base)) return 1;
    g_prof = &PROFILES[0];
    scan_mods();
    load_config();                       // no ini next to the test exe: defaults
    g_cfg.ExclusiveFullscreen = 1;
    logln("TEST image TimeDateStamp 0x%08X (%s) base 0x%llX", (unsigned)g_tds, build_name(), (unsigned long long)g_base);
    log_system();
    install_features();

    // signatures and patches
    for (int k = 0; k < SLOT_COUNT; ++k) CHECK(g_sigs[k].kind == SIG_MULTI ? g_sigs[k].hits > 0 : g_sigs[k].hits == 1, "signature %s", g_sigs[k].name);
    CHECK(g_mgr_slot && g_mgr_slot - g_base == 0x57F9CA0, "console manager global 0x57F9CA0");
    BYTE* fps = (BYTE*)resolved(S_MAXFPS);
    CHECK(fps && fps[0] == 0x90 && fps[1] == 0x89 && fps[2] == 0xC8, "MaxFPS priority patch bytes");
    CHECK(wcscmp((wchar_t*)resolved(S_WINMODE), L"f") == 0, "window mode string patched to f");
    CHECK(*(BYTE*)resolved(S_VIEWPORT) == 0xE9 && *(BYTE*)resolved(S_CVARSET) == 0xE9 && *(BYTE*)resolved(S_PAKEXISTS) == 0xE9, "hooks enabled (E9 at prologues)");
    CHECK(g_cvar_flags_off == 0x18 && g_cvar_value_off == 0x68, "cvar layout read from code (flags 0x%X value 0x%X)", g_cvar_flags_off, g_cvar_value_off);
    CHECK(p_SetResCVar && p_SetResCVar - g_base == 0x59CD3D8, "r.SetRes cached global 0x59CD3D8");

    // FOV: hooks, layout and math
    {
        CHECK(resolved(S_CAMVIEW) - g_base == 0x2DC9770 && resolved(S_CINEVIEW) - g_base == 0x29A11A0, "camera GetCameraView functions");
        CHECK(*(BYTE*)resolved(S_CAMVIEW) == 0xE9 && *(BYTE*)resolved(S_CINEVIEW) == 0xE9 && g_fov_hooked, "FOV hooks enabled");
        // FF7RemakeFix's mid-hook site stores View.FOV: movss [rsi+disp8],xmm0 must use the profile offset
        static const BYTE store[4] = { 0xF3, 0x0F, 0x11, 0x46 };
        const BYTE* st = (const BYTE*)(g_base + 0x2DCA74C);
        CHECK(memcmp(st, store, 4) == 0 && st[4] == g_prof->view_fov, "View.FOV offset 0x%X matches the game's store", g_prof->view_fov);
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
    g_stack = STACK_DX11; strcpy(g_stack_why, "test");
    apply_stack();
    LPWSTR via = ((LPWSTR(WINAPI*)())*(void**)(g_base + 0x4093648))();
    CHECK(via == g_cmdline, "GetCommandLineW IAT slot now returns the rewritten line");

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
        CHECK(win_live(up) && win_live(fc) && !win_live(an) && !win_live(vg), "live vs after restart (Aniso, Vignette with Luma)");
        g_win_mask = M_DX12;
        CHECK(win_shows(rs) && !win_shows(up) && win_live(vg), "DX12 window: plain render scale, live vignette");
        g_win_mask = M_DX11;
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
