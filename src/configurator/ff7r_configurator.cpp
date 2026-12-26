// ff7r_configurator.cpp -- Materia: settings, presets, graphics modes and mod management for FF7R Loader
//
// Materia is portable: it runs from its own folder (Materia.exe, version.dll = FF7R Loader, installed into the game as
// xinput1_3.dll, Mods\<mod>) and finds the game through
// Steam and Epic (the folder is remembered in Materia.ini). The user unzips each mod into its Mods folder; Materia
// identifies and checks the files and installs or removes each mod on its own, fully reversibly (see "mods" below).
// Everything it does is plain file work that the loader and the game read at the next start:
//   ff7r_loader.ini                  loader features, [Stack] Mode, CPU options, and the choices made here
//   ff7_cvars_dx11.txt               CVars for the DX11 + Luma mode      (rewritten on Apply)
//   ff7_cvars_dx12.txt               CVars for the DX12 modes            (rewritten on Apply)
//   ff7_cvars.txt                    CVars for the game-default mode     (rewritten on Apply)
//   ff7_cvars_user.txt               the user's own lines, applied last  (created once, never overwritten)
//   Engine.ini                       startup-only CVars in marked blocks (Documents\My Games\FINAL FANTASY VII REMAKE\...)
//   materia\                         installed.txt, originals it replaced, ReShade settings per mode, materia.log
//
// Command line (also used by the offline tests; no window with these):
//   --dir <Win64 folder>   --docs <folder that holds My Games>   --tab <n>
//   --shader-cache <folder>|default   move the GPU driver's shader cache (junction) or put it back
//   --apply [--preset vanilla|recommended] [--stack dx11|dx12|dx12n|off] [--set Key=<choice #>]... [--custom WxH] [--scale %]
//          [--key KeyDown|KeyUp|KeyToggle|KeyRecommended=<key>]... [--save-preset <name>]   (--preset also takes a saved name)
//   --delete-preset <name> remove a preset saved with Save as preset (Materia.ini)
//   --rename-preset <old> <new> rename a saved preset
//   --mod-install <id>  --mod-remove <id>  [--allow-unverified]   Enable or Disable one mod from Mods\<id> (ids: see MODS[])
//   --add <download>       Install...: a download into its mod's folder   --quick-setup   Quick setup (logs the pages it would open)
//   --status               write each mod's folder check and state to the log
//   --mods-dir <folder>|""  use that Mods folder ("" = Materia's own)   --move-mods <folder>  move the downloads there and use it
//   --migrate              move an FF7R Configurator 3.x layout aside (ff7r_stacks, mods in the game folder)
//   --restore-vanilla      take every Materia file out of the game (Apply puts them back)
//   --uninstall [keep|delete]   undo everything Materia did, then delete it (no choice given: asks, as the Uninstall button)
//   --uninstall-game       undo everything Materia did in the game only (tests)
//   --settings-copy <folder>|appdata|off   --restore-from <folder>   --migrate-shared (move 4.3-4.7 shared settings in)
//   --hdr-restore          (internal) wait for the game to close, then turn Windows HDR off
//   --check-update  --install-update  [--update-base <url>]   update check and install (tests; the window: Tools > About)
//   /updated <old pid> <version> [args]   (internal) first start after an update: finish it, then run with args
//
// Build: see ../build.sh (MinGW-w64, static). Tests: ../tests/configurator_tests.sh.

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winioctl.h>
#include <commctrl.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <commdlg.h>
#include <commctrl.h>
#include "tdialog.h"
#include <uxtheme.h>
#include <vssym32.h>
#include <bcrypt.h>
#include <wintrust.h>
#include <softpub.h>
#include <tlhelp32.h>
#include <dxgi.h>
#include <objidl.h>
#include <gdiplus.h>
#include <cpuid.h>
#include <string>
#include <vector>
#include <map>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <initializer_list>
#include <cstdlib>
#include <functional>

#ifndef APP_VERSION                                // one place for the version (tests build a newer one with -D)
#define APP_VERSION L"4.17.1"
#endif
#define APP_TITLE   L"Materia " APP_VERSION
#define APP_REPO    L"EeK9X/Materia"                   // updates (the builds branch) and About's links
static const wchar_t* const KOFI_TEXT = L"Support me on Ko-fi: ko-fi.com/eek9x";
static const wchar_t* const KOFI_URL = L"https://ko-fi.com/eek9x";
static const wchar_t* const LICENSE_URL = L"https://github.com/" APP_REPO L"/blob/main/LICENSE";

typedef std::wstring wstr;
typedef std::string  str;

#include "../materia_options.h"

// File classes of mods that FF7R Configurator 3.x and other tools put in the game folder. Used to move them aside
// (Restore vanilla, moving from 3.x); Materia itself installs from its Mods folder and keeps a list of every file.
static const wchar_t* const DX11_FILES[]   = { L"Luma*", L"renodx-dlss5*", L"dlss5*", L"amd_fidelityfx*.dll",
                                               L"ffx_*.dll", L"d3d11.dll", nullptr };
static const wchar_t* const NVIDIA_FILES[] = { L"nvngx_*.dll", L"sl.*.dll", nullptr };
static const wchar_t* const DX12_FILES[]   = { L"d3d12.dll", L"d3d12*.ini", L"*AsyncShader*", L"renodx-ff7*", nullptr };
static const wchar_t* const SHARED_FILES[] = { L"dxgi.dll", L"dxgi.ini", L"dxgi.log", L"ReShade*.ini", L"ReShade*.log",
                                               L"ReShade*.json", L"reshade-shaders", L"reshade-presets", nullptr };

// The exe's load configuration (IMAGE_LOAD_CONFIG_DIRECTORY64): Windows loads the DLLs it is linked to from System32 only,
// never one lying beside Materia.exe. Word 0: its size; word 39, DependentLoadFlags: LOAD_LIBRARY_SEARCH_SYSTEM32.
// tests/set_load_config.py finds it by its name and points the exe's header at it.
struct LoadConfig { char name[16]; unsigned short w[56]; };
extern "C" __attribute__((used)) const LoadConfig g_load_config = { "MateriaLoadConf",
    { 112, 0,0,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0,0, LOAD_LIBRARY_SEARCH_SYSTEM32 } };

// ---------------------------------------------------------------- globals
static HINSTANCE g_inst;
static HWND  g_main, g_nav, g_status, g_tip, g_play_btn, g_help_pg[16], g_subnav[16], g_mods_head, g_mod_help, g_copy_state, g_theme_seg, g_auto_seg, g_version_line;
static HWND  g_pages[P_COUNT];
static HWND  g_combo[64], g_label[64];
static HWND  g_radio[ST_COUNT];
static wstr  g_mode_tag[ST_COUNT];      // after a mode's name on Setup: "Ready" or "Needs Luma" (from the Mods folder scan)
static int   g_mode_tag_tone[ST_COUNT];
static COLORREF tone_color(int tone);
static HWND  g_preset, g_sys_text, g_report_edit, g_custom_res, g_test_btn, g_scale_edit, g_scale_bar;
// Preset defaults: g_base is the preset the settings start from; a setting that differs from it is "changed".
static int   g_base = PR_RECOMMENDED;
static HWND  g_reset[64], g_page_state[16], g_page_reset[16], g_reset_all, g_preset_state, g_mod_summary, g_fix_btn;
static int   g_marked_base[64];             // preset whose default each combo marks now (-1: none yet)
static int   g_mod_need[32], g_mod_tone[32], g_mod_ftone[32], g_mod_ntone[32];  // per mod: 2 required / 1 optional / 0 not used; text tone (see TONE_*)
static int   g_summary_tone = 0, g_preset_tone = 0, g_page_tone[16];
enum { TONE_NONE, TONE_GOOD, TONE_WARN, TONE_BAD, TONE_INFO, TONE_DIM };
static const wchar_t* PRESET_IDS[PR_COUNT] = { L"Vanilla", L"Recommended" };
static const wchar_t* PRESET_LABELS[PR_COUNT] = { L"Vanilla + fixes", L"Recommended (high-end)" };
// Presets the user saved (Save as preset): every option, the graphics mode, the custom resolution and render scale.
// Kept in Materia.ini beside Materia.exe; preset number PR_COUNT + k. Built-in presets leave the mode alone.
struct UserPreset { wstr name; int sel[64]; int stack; wstr res; int scale; };
static std::vector<UserPreset> g_user;
static UserPreset g_stash;
static wstr g_desc_note;                   // preset text while settings come from a deleted preset                 // the last Custom settings, back when Custom is picked again
static bool  g_have_stash = false;
static HWND  g_save_link, g_del_link, g_ren_link;
// In-game FOV keys (ff7r_loader.ini [FOV]); not part of presets.
static const wchar_t* const FOV_KEY_IDS[4] = { L"KeyDown", L"KeyUp", L"KeyToggle", L"KeyRecommended" };
static const wchar_t* const FOV_KEY_DEF[4] = { L"F7", L"F8", L"F9", L"F10" };
static HWND  g_key[4];
static wstr  g_key_cli[4];
static HWND  g_mods_list, g_preset_desc, g_textsize, g_apply_btn, g_mod_buttons[4];
static bool  g_dirty = false;          // choices changed since the last Apply or load
static bool  g_scale_sync = false;     // the slider is writing the scale box
static HFONT g_font, g_bold, g_small, g_head, g_title, g_link;
static int   g_dpi = 96;                // pixels per inch the UI is laid out at now: Windows scale x Text size x window width
static int   g_sys_dpi = 96;            // the monitor's (Windows scale)
static int   g_text_pct = 100;          // Text size: one of TEXT_SIZES
static const int TEXT_SIZES[5] = { 70, 85, 100, 125, 150 };   // the slider's stops; 100 is the default, in the middle
static const int TEXT_DEFAULT = 2;
static int text_size_index() { for (int i = 0; i < 5; ++i) if (TEXT_SIZES[i] == g_text_pct) return i; return TEXT_DEFAULT; }
// A saved 175 or 200 (older versions had those stops) loads as 150; anything else that is not a stop loads as 100.
static int parse_text_size(const wstr& v) { int t = _wtoi(v.c_str()); for (int s : TEXT_SIZES) if (s == t) return t; return t == 175 || t == 200 ? 150 : 100; }
static const int MIN_FONT_PX = 10;      // no text is drawn smaller than this at the Windows scale, at any Text size
static void style_tips();
static void paint_scroll_thumb(HWND pg, HDC dc);
static wstr  g_game, g_docs_cfg, g_ini, g_root, g_self_dir;   // folders end with '\'
static int   g_sel[64];
static int   g_stack = ST_DX11;
static bool luma_mode(int stack) { return (STACK_MASK[stack] & M_LUMA) != 0; }   // DX11 or DX12 with Luma
static bool  g_cli = false;
static bool  g_denied = false;          // a write failed with access denied
static wstr  g_cli_log, g_custom_cli, g_scale_cli, g_startup_note;

struct SysInfo { wstr gpu; unsigned long long vram_mb = 0; int nv_driver = 0; bool nvidia = false; wstr cpu; int l3 = 0; bool vcache = false;   // nv_driver: 61088 = 610.88
                 wstr store; DWORD tds = 0; wstr build; wstr loader; } g_sys;

static int S(int v) { return MulDiv(v, g_dpi, 96); }
// A monitor's Windows scale in dpi (GetDpiForMonitor on 8.1 and later, else the system dpi).
static int monitor_dpi(HMONITOR mon) {
    typedef HRESULT (WINAPI *GetDpi_t)(HMONITOR, int, UINT*, UINT*);
    static GetDpi_t f = (GetDpi_t)-1;
    if (f == (GetDpi_t)-1) { HMODULE m = LoadLibraryExW(L"shcore.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32); f = m ? (GetDpi_t)(void*)GetProcAddress(m, "GetDpiForMonitor") : nullptr; }
    UINT x = 0, y = 0;
    if (f && mon && SUCCEEDED(f(mon, 0, &x, &y)) && y >= 48) return (int)y;
    HDC dc = GetDC(nullptr); int d = GetDeviceCaps(dc, LOGPIXELSY); ReleaseDC(nullptr, dc);
    return d >= 48 ? d : 96;
}

// ---------------------------------------------------------------- scaling window
// Every control on the main window and the pages is recorded with its rect in design units (DU: DIPs at Text size
// 100%) and a rule for each axis; so are the cards drawn behind them (Deco). The whole UI scales with the window's
// width: g_dpi follows the client width (within limits around the Text size), so wider = larger. Past the upper limit
// the extra width goes to the layout in proportion (H_PROP). Height is free: a taller window shows more of the
// stretching lists, a shorter one scrolls the page under the fixed tab strip.
enum { H_FIX, H_END, H_STRETCH, H_PROP };   // keep; move with the right edge; grow with it; scale between the margins
enum { V_FIX, V_END, V_STRETCH };
enum { F_TEXT, F_BOLD, F_SMALL, F_HEAD, F_TITLE };
struct Lay { HWND h, parent; RECT r; int ah, av, font; };
static std::vector<Lay> g_lay;
static bool g_laying = false;                // recording while build_ui runs
static int  g_ah = H_FIX, g_av = V_FIX;      // rules for controls made now
static SIZE g_page_base;                     // page client size in DU at the design size
static int  g_mods_col_user[5];              // DU: a width the user set (drag or double-click on a divider), 0 = automatic
static bool g_mods_col_setting = false;      // relayout is setting the widths (not the user)
static int  g_scroll = 0;                    // DU the shown page is scrolled down
static int  g_scroll_max = 0;

enum {
    ID_TAB = 100, ID_STATUS, ID_APPLY, ID_APPLY_LAUNCH,
    ID_RADIO0 = 200, ID_PRESET = 210, ID_REFRESH, ID_OPEN_STACKS, ID_OPEN_GAME,
    ID_T_LAUNCH = 300, ID_T_GAME, ID_T_ENGINEINI, ID_T_LOG, ID_T_COPY, ID_T_USER, ID_T_FIX, ID_T_TEST,
    ID_T_UNINSTALL, ID_T_VANILLA, ID_T_SCS_COMPILE, ID_T_SCS_CACHE, ID_T_SCS_OPEN, ID_T_BACKUP, ID_T_RESTORE, ID_T_DLSSIND,
    ID_T_INGAME, ID_THEME, ID_MODS_LIST, ID_MOD_INSTALL, ID_MOD_FOLDER, ID_MOD_PAGE, ID_T_UPDATE, ID_T_COPYSET, ID_MOD_ADD,
    ID_TEXTSIZE = 260, ID_SUBNAV0 = 240, ID_MANAGE_MODS = 270, ID_LINK_REPO, ID_LINK_LICENSE, ID_LINK_KOFI, ID_LINK_FEEDBACK, ID_LINK_ADMIN, ID_AUTO_CHECK,
    ID_RESET_ALL = 220, ID_QUICK_SETUP, ID_MODS_PICK, ID_MODS_REFRESH, ID_DLSS_PICK, ID_SAVE_PRESET, ID_DEL_PRESET, ID_REN_PRESET, ID_PAGE_RESET0 = 230,
    ID_CUSTOM_RES = 400, ID_SCALE_EDIT, ID_SCALE_BAR, ID_KEY0 = 410, ID_COMBO0 = 1000, ID_RESET0 = 2000,
};

// ---------------------------------------------------------------- small utilities
static wstr widen(const str& s) {
    if (s.empty()) return wstr();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    wstr w(n, 0); MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n); return w;
}
static str narrow(const wstr& w) {
    if (w.empty()) return str();
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    str s(n, 0); WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], n, nullptr, nullptr); return s;
}
static wstr lower(wstr s) { for (wchar_t& c : s) c = towlower(c); return s; }
static bool exists(const wstr& p)  { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }
static bool is_dir(const wstr& p)  { DWORD a = GetFileAttributesW(p.c_str()); return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY); }
static bool is_file(const wstr& p) { DWORD a = GetFileAttributesW(p.c_str()); return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY); }
static wstr full_path(const wstr& p) {
    wchar_t buf[MAX_PATH * 2]; DWORD n = GetFullPathNameW(p.c_str(), MAX_PATH * 2, buf, nullptr);
    return (n && n < MAX_PATH * 2) ? wstr(buf) : p;
}
static wstr with_slash(wstr p) { if (!p.empty() && p.back() != L'\\' && p.back() != L'/') p += L'\\'; return p; }
static void note_error() { if (GetLastError() == ERROR_ACCESS_DENIED) g_denied = true; }
static bool mkdirs(wstr dir) {
    while (dir.size() > 3 && dir.back() == L'\\') dir.pop_back();
    int r = SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
    if (r == ERROR_SUCCESS || r == ERROR_ALREADY_EXISTS || r == ERROR_FILE_EXISTS) return true;
    if (r == ERROR_ACCESS_DENIED) g_denied = true;
    SetLastError((DWORD)r);
    return false;
}
static bool read_file(const wstr& p, str& out) {
    HANDLE h = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz;
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart > (256 << 20)) { CloseHandle(h); return false; }
    out.resize((size_t)sz.QuadPart);
    DWORD got = 0;
    bool ok = sz.QuadPart == 0 || (ReadFile(h, &out[0], (DWORD)sz.QuadPart, &got, nullptr) && got == (DWORD)sz.QuadPart);
    CloseHandle(h);
    return ok;
}
static bool write_file(const wstr& p, const str& data) {
    HANDLE h = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) { note_error(); return false; }
    DWORD wr = 0;
    bool ok = data.empty() || (WriteFile(h, data.data(), (DWORD)data.size(), &wr, nullptr) && wr == data.size());
    CloseHandle(h);
    return ok;
}
static bool write_swapped(const wstr& p, const str& data) {   // written beside it, then swapped in: never half a file
    wstr tmp = p + L".tmp";
    if (write_file(tmp, data) && MoveFileExW(tmp.c_str(), p.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
    note_error();
    DeleteFileW(tmp.c_str());
    return false;
}
// Text to UTF-8, remembering the encoding: 0 plain, 1 UTF-16 LE with BOM, 2 UTF-8 with BOM.
static str to_utf8_text(const str& raw, int* enc) {
    *enc = 0;
    if (raw.size() >= 2 && (unsigned char)raw[0] == 0xFF && (unsigned char)raw[1] == 0xFE) {
        *enc = 1;
        wstr w((raw.size() - 2) / 2, 0);
        if (!w.empty()) memcpy(&w[0], raw.data() + 2, w.size() * 2);
        return narrow(w);
    }
    if (raw.size() >= 3 && (unsigned char)raw[0] == 0xEF && (unsigned char)raw[1] == 0xBB && (unsigned char)raw[2] == 0xBF) {
        *enc = 2;
        return raw.substr(3);
    }
    return raw;
}
static str from_utf8_text(const str& text, int enc) {
    if (enc == 1) { wstr w = widen(text); str out("\xFF\xFE", 2); out.append((const char*)w.data(), w.size() * 2); return out; }
    if (enc == 2) return str("\xEF\xBB\xBF") + text;
    return text;
}
static wstr system_file(const wchar_t* name) {                           // a Windows program by its full path, never by name alone
    wchar_t sys[MAX_PATH]; UINT n = GetSystemDirectoryW(sys, MAX_PATH);
    return wstr(sys, n < MAX_PATH ? n : 0) + L"\\" + name;
}
static wstr fmt(const wchar_t* f, ...) {
    wchar_t buf[2048]; va_list ap; va_start(ap, f); _vsnwprintf(buf, 2047, f, ap); va_end(ap); buf[2047] = 0; return buf;
}
static bool ieq(const wstr& a, const wstr& b) { return _wcsicmp(a.c_str(), b.c_str()) == 0; }
static bool contains_i(const wstr& hay, const wstr& needle) {
    wstr h = hay, n = needle;
    if (!h.empty()) CharLowerBuffW(&h[0], (DWORD)h.size());
    if (!n.empty()) CharLowerBuffW(&n[0], (DWORD)n.size());
    return h.find(n) != wstr::npos;
}
static void replace_all(str& s, const str& a, const str& b) {
    for (size_t p = 0; (p = s.find(a, p)) != str::npos; p += b.size()) s.replace(p, a.size(), b);
}
static wstr trim(wstr s) {
    while (!s.empty() && (s.back() == L'\r' || s.back() == L'\n' || s.back() == L' ' || s.back() == L'\t')) s.pop_back();
    size_t f = s.find_first_not_of(L" \t"); return f == wstr::npos ? wstr() : s.substr(f);
}
static std::vector<wstr> list_dir(const wstr& dir, const wstr& pattern, bool include_dirs) {
    std::vector<wstr> out;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((with_slash(dir) + pattern).c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return out;
    do {
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && !include_dirs) continue;
        out.push_back(fd.cFileName);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return out;
}
static bool matches(const wstr& name, const wchar_t* const* pats) {
    for (int i = 0; pats[i]; ++i) if (PathMatchSpecW(name.c_str(), pats[i])) return true;
    return false;
}
static wstr stamp() {
    SYSTEMTIME t; GetLocalTime(&t);
    return fmt(L"%04d%02d%02d-%02d%02d%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
}
// Notes from Apply and Install: one point per line. A line that starts with NOTE_QUIET only confirms routine work
// ("Engine.ini updated."): the log and the status line keep it, the result dialog leaves it out.
static const wchar_t NOTE_QUIET = L'\x1F';
static void say(wstr& notes, const wstr& t) { notes += L"\n" + t; }
static void say_quiet(wstr& notes, const wstr& t) { notes += wstr(L"\n") + NOTE_QUIET + t; }
static wstr flat(const wstr& s) {                                        // one line: for the status line
    wstr o;
    for (wchar_t c : s) if (c != NOTE_QUIET) o += c == L'\n' ? L' ' : c;
    return o;
}
static wstr note_points(const wstr& notes) {                             // for a dialog: the points worth reading
    std::vector<wstr> pts;
    size_t a = 0;
    while (a <= notes.size()) {
        size_t b = notes.find(L'\n', a); if (b == wstr::npos) b = notes.size();
        wstr l = notes.substr(a, b - a);
        while (!l.empty() && l[0] == L' ') l.erase(0, 1);
        if (!l.empty() && l[0] != NOTE_QUIET) pts.push_back(l);
        a = b + 1;
    }
    if (pts.size() == 1) return pts[0];
    wstr o;
    for (const wstr& p : pts) o += (o.empty() ? L"" : L"\n") + wstr(L"\x2022  ") + p;
    return o;
}
static void cli_log(const wstr& line) { if (g_cli) { wstr l; for (wchar_t c : line) if (c != NOTE_QUIET) l += c; g_cli_log += l + L"\r\n"; } }
static void set_status(const wstr& s) { wstr f = flat(s); if (g_status) SetWindowTextW(g_status, f.c_str()); cli_log(L"status: " + f); }

// Runs 'work' on a thread of its own and returns when it is done, so the window never freezes: past 60 ms the footer
// says what is going on, with a moving bar, and clicks and keys wait. 'work' never touches a window. Command
// line, or no window yet: runs it here.
static bool g_busy = false;
static ULONGLONG g_busy_since = 0;
static void off_ui(const wstr& what, const std::function<void()>& work, bool keep_input = false);

// ---------------------------------------------------------------- environment detection
static wstr known_folder(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr; wstr r;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p)) && p) r = p;
    if (p) CoTaskMemFree(p);
    return r;
}
static DWORD pe_timestamp(const wstr& exe) {
    HANDLE h = CreateFileW(exe.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return 0;
    unsigned char hdr[0x400] = { 0 }; DWORD got = 0;
    ReadFile(h, hdr, sizeof(hdr), &got, nullptr);
    CloseHandle(h);
    if (got < 0x40 || hdr[0] != 'M' || hdr[1] != 'Z') return 0;
    DWORD e = *(const DWORD*)(hdr + 0x3C);
    if (e + 12 > got || memcmp(hdr + e, "PE\0\0", 4) != 0) return 0;
    return *(const DWORD*)(hdr + e + 8);
}
static bool file_has(const wstr& p, const char* needle) { str d; return read_file(p, d) && d.find(needle) != str::npos; }
// "" = no file, "other" = a version.dll that is not FF7R Loader, else the loader version ("3.4").
static wstr loader_version(const wstr& dll) {
    str d;
    if (!read_file(dll, d)) return L"";
    size_t p = d.find("FF7R Loader v");
    if (p == str::npos) return L"other";
    size_t s = p + 13, e = s;
    while (e < d.size() && (isdigit((unsigned char)d[e]) || d[e] == '.')) ++e;
    return e > s ? widen(d.substr(s, e - s)) : L"other";
}
// The loader ships as Materia\version.dll and goes into the game as xinput1_3.dll: a Windows compatibility setting on
// the exe ("Disable fullscreen optimizations" and others) preloads System32\version.dll, so a version.dll proxy never
// runs. 3.x/4.x installs used version.dll; sync removes that copy.
static const wchar_t* const LOADER_FILE = L"xinput1_3.dll";
static bool is_our_loader(const wstr& p) { wstr v = loader_version(p); return !v.empty() && v != L"other"; }
static wstr installed_loader() {
    wstr v = loader_version(g_game + LOADER_FILE);
    if (!v.empty() && v != L"other") return v;
    wstr o = loader_version(g_game + L"version.dll");
    return (!o.empty() && o != L"other") ? o : v;
}
static void detect_gpu() {
    typedef HRESULT (WINAPI *CreateFactoryFn)(REFIID, void**);
    HMODULE m = LoadLibraryExW(L"dxgi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);   // never ReShade's dxgi.dll
    if (!m) return;
    CreateFactoryFn cf = (CreateFactoryFn)(void*)GetProcAddress(m, "CreateDXGIFactory1");
    static const GUID IID_F1 = { 0x770aae78, 0xf26f, 0x4dba, { 0xa8, 0x29, 0x25, 0x3c, 0x83, 0xd1, 0xb3, 0x87 } };
    IDXGIFactory1* f = nullptr;
    if (cf && SUCCEEDED(cf(IID_F1, (void**)&f)) && f) {
        IDXGIAdapter1* a = nullptr;
        for (UINT i = 0; f->EnumAdapters1(i, &a) != DXGI_ERROR_NOT_FOUND; ++i) {
            DXGI_ADAPTER_DESC1 d;
            if (SUCCEEDED(a->GetDesc1(&d))) {
                unsigned long long mb = (unsigned long long)d.DedicatedVideoMemory >> 20;
                if (!(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) && mb > g_sys.vram_mb) {
                    g_sys.vram_mb = mb; g_sys.gpu = d.Description; g_sys.nv_driver = 0; g_sys.nvidia = d.VendorId == 0x10DE;
                    static const GUID IID_Dev = { 0x54ec77fa, 0x1377, 0x44e6, { 0x8c, 0x32, 0x88, 0xfd, 0x5f, 0x44, 0xc8, 0x4c } };   // IDXGIDevice
                    LARGE_INTEGER v;                                       // 32.0.16.1088 -> NVIDIA's 610.88
                    if (d.VendorId == 0x10DE && SUCCEEDED(a->CheckInterfaceSupport(IID_Dev, &v)))
                        g_sys.nv_driver = (HIWORD(v.LowPart) % 10) * 10000 + LOWORD(v.LowPart);
                }
            }
            a->Release();
        }
        f->Release();
    }
    wchar_t t[16];                                                       // tests: an NVIDIA GPU with this driver version; 0 = another GPU
    if (GetEnvironmentVariableW(L"MATERIA_TEST_NVDRIVER", t, 16)) { g_sys.nv_driver = _wtoi(t); g_sys.nvidia = g_sys.nv_driver != 0; }
}
static void detect_cpu() {
    unsigned a = 0, b = 0, c = 0, d = 0;
    if (__get_cpuid(0x80000000, &a, &b, &c, &d) && a >= 0x80000004) {
        char brand[49] = { 0 };
        for (unsigned i = 0; i < 3; ++i) {
            unsigned r[4] = { 0, 0, 0, 0 };
            __get_cpuid(0x80000002 + i, &r[0], &r[1], &r[2], &r[3]);
            memcpy(brand + i * 16, r, 16);
        }
        str s(brand);
        while (!s.empty() && s.back() == ' ') s.pop_back();
        size_t f = s.find_first_not_of(' ');
        g_sys.cpu = widen(f == str::npos ? s : s.substr(f));
    }
    DWORD len = 0;
    GetLogicalProcessorInformationEx(RelationCache, nullptr, &len);
    if (!len) return;
    std::vector<BYTE> buf(len);
    DWORD big = 0, small = 0xFFFFFFFF;
    if (GetLogicalProcessorInformationEx(RelationCache, (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)buf.data(), &len)) {
        for (DWORD off = 0; off < len;) {
            auto e = (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)(buf.data() + off);
            if (!e->Size) break;
            if (e->Relationship == RelationCache && e->Cache.Level == 3) {
                ++g_sys.l3;
                if (e->Cache.CacheSize > big) big = e->Cache.CacheSize;
                if (e->Cache.CacheSize < small) small = e->Cache.CacheSize;
            }
            off += e->Size;
        }
    }
    g_sys.vcache = g_sys.l3 >= 2 && big != small;
}
static void detect_store() {
    g_root = with_slash(full_path(g_game + L"..\\..\\..\\"));
    if (is_dir(g_root + L".egstore")) g_sys.store = L"Epic Games Store";
    else if (contains_i(g_root, L"\\steamapps\\common\\")) g_sys.store = L"Steam";
    else g_sys.store = L"unknown store";
    g_sys.tds = pe_timestamp(g_game + L"ff7remake_.exe");
    if (g_sys.tds == 0x698BA49C)      g_sys.build = L"Steam build of 10 Feb 2026";
    else if (g_sys.tds == 0x698C80FE) g_sys.build = L"Epic build of 11 Feb 2026";
    else if (g_sys.tds)               g_sys.build = fmt(L"build 0x%08X (not a tested build: the loader leaves off what it can't match)", g_sys.tds);
    else                              g_sys.build = L"ff7remake_.exe not found";
    g_sys.loader = installed_loader();
}
static bool game_running() {
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (s == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe; pe.dwSize = sizeof(pe);
    bool found = false;
    for (BOOL ok = Process32FirstW(s, &pe); ok; ok = Process32NextW(s, &pe))
        if (_wcsicmp(pe.szExeFile, L"ff7remake_.exe") == 0) { found = true; break; }
    CloseHandle(s);
    return found;
}
static unsigned auto_pool_mb() {
    if (!g_sys.vram_mb) return 0;
    unsigned long long v = g_sys.vram_mb, a = v * 5 / 10, b = v > 3584 ? v - 3584 : 1024;
    unsigned long long p = a < b ? a : b;
    if (p > 12288) p = 12288;
    if (p < 1536) p = 1536;
    return (unsigned)(p / 256 * 256);
}
static bool ffviihook_present() { return file_has(g_game + L"xinput1_3.dll", "FFVIIHook") && !file_has(g_game + L"xinput1_3.dll", "FF7R Loader v"); }

// JSON / VDF string value after "key" (enough for Epic manifests and Steam library files).
static str quoted_value(const str& s, const char* key, size_t from = 0, size_t* next = nullptr) {
    str k = str("\"") + key + "\"";
    size_t p = s.find(k, from);
    if (p == str::npos) return "";
    p += k.size();
    while (p < s.size() && (s[p] == ' ' || s[p] == '\t' || s[p] == ':' || s[p] == '\r' || s[p] == '\n')) ++p;
    if (p >= s.size() || s[p] != '"') return "";
    str out;
    for (++p; p < s.size() && s[p] != '"'; ++p) { if (s[p] == '\\' && p + 1 < s.size()) ++p; out += s[p]; }
    if (next) *next = p;
    return out;
}
static std::vector<wstr> find_installs(std::vector<wstr>* stores) {
    std::vector<wstr> out;
    auto add = [&](wstr win64, const wchar_t* store) {
        for (auto& ch : win64) if (ch == L'/') ch = L'\\';
        win64 = with_slash(full_path(win64));
        if (!is_file(win64 + L"ff7remake_.exe")) return;
        for (auto& o : out) if (ieq(o, win64)) return;
        out.push_back(win64);
        if (stores) stores->push_back(store);
    };
    wchar_t sp[MAX_PATH] = L""; DWORD sz = sizeof(sp);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath", RRF_RT_REG_SZ, nullptr, sp, &sz) == ERROR_SUCCESS) {
        wstr steam = sp;
        for (auto& ch : steam) if (ch == L'/') ch = L'\\';
        std::vector<wstr> libs = { steam };
        str vdf;
        if (read_file(steam + L"\\steamapps\\libraryfolders.vdf", vdf))
            for (size_t pos = 0;;) {
                size_t nx = 0; str v = quoted_value(vdf, "path", pos, &nx);
                if (v.empty()) break;
                libs.push_back(widen(v)); pos = nx;
            }
        for (const wstr& lib : libs) {
            str acf; wstr dir = L"FINAL FANTASY VII REMAKE";
            if (read_file(lib + L"\\steamapps\\appmanifest_1462040.acf", acf)) { str d = quoted_value(acf, "installdir"); if (!d.empty()) dir = widen(d); }
            add(lib + L"\\steamapps\\common\\" + dir + L"\\End\\Binaries\\Win64\\", L"Steam");
        }
    }
    wstr man = with_slash(known_folder(FOLDERID_ProgramData)) + L"Epic\\EpicGamesLauncher\\Data\\Manifests\\";
    for (const wstr& f : list_dir(man, L"*.item", false)) {
        str d;
        if (!read_file(man + f, d)) continue;
        str loc = quoted_value(d, "InstallLocation");
        if (!loc.empty()) add(widen(loc) + L"\\End\\Binaries\\Win64\\", L"Epic Games Store");
    }
    return out;
}

// ---------------------------------------------------------------- settings persistence
static wstr ini_get(const wchar_t* sec, const wchar_t* key, const wchar_t* def) {
    wchar_t b[512]; GetPrivateProfileStringW(sec, key, def, b, 512, g_ini.c_str()); return b;
}
// Windows writes an ini file in the PC's code page unless the file is already UTF-16, and a letter outside the code page
// becomes "?". So a value that needs it (a folder or preset name in another script) turns the file into UTF-16 first.
static void ini_fit(const wstr& file, const wstr& v) {
    BOOL lost = FALSE;
    bool ascii = true; for (wchar_t c : v) if (c > 0x7E) ascii = false;
    if (ascii || (WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, v.c_str(), (int)v.size(), nullptr, 0, nullptr, &lost) && !lost)) return;
    str raw;
    if (!read_file(file, raw) && exists(file)) return;
    if (raw.compare(0, 2, "\xFF\xFE") == 0) return;
    int n = MultiByteToWideChar(CP_ACP, 0, raw.data(), (int)raw.size(), nullptr, 0);
    wstr w(n, 0); if (n) MultiByteToWideChar(CP_ACP, 0, raw.data(), (int)raw.size(), &w[0], n);
    str out("\xFF\xFE", 2); out.append((const char*)w.data(), w.size() * sizeof(wchar_t));
    write_swapped(file, out);
}
static bool ini_write(const wstr& file, const wchar_t* sec, const wchar_t* key, const wchar_t* v) {   // v null deletes
    if (v) ini_fit(file, v);
    return WritePrivateProfileStringW(sec, key, v, file.c_str()) != 0;
}
static bool ini_set(const wchar_t* sec, const wchar_t* key, const wstr& v) {
    if (ini_write(g_ini, sec, key, v.c_str())) return true;
    note_error(); return false;
}
// "DLSS Quality (67%)" -> "Quality": matches a choice renamed in a later version.
static wstr label_stem(const wstr& l) {
    wstr t = l.compare(0, 5, L"DLSS ") == 0 ? l.substr(5) : l;
    size_t p = t.find(L" ("); return p == wstr::npos ? t : t.substr(0, p);
}
static int  preset_count() { return PR_COUNT + (int)g_user.size(); }
static bool is_user(int p) { return p >= PR_COUNT && p < preset_count(); }
static int  pre_val(int p, int i) { return is_user(p) ? g_user[p - PR_COUNT].sel[i] : OPTS[i].pre[p >= 0 && p < PR_COUNT ? p : PR_RECOMMENDED]; }
static wstr preset_id(int p) { return is_user(p) ? g_user[p - PR_COUNT].name : wstr(PRESET_IDS[p]); }
static wstr preset_label(int p) { return is_user(p) ? g_user[p - PR_COUNT].name : wstr(PRESET_LABELS[p]); }
static void set_res_scale(const wstr& res, int scale);
static void load_preset_opts(int pr) { for (int i = 0; i < OPT_COUNT; ++i) g_sel[i] = pre_val(pr, i); }
// A saved preset also sets the graphics mode and the custom boxes.
static void load_preset(int pr) {
    load_preset_opts(pr);
    if (is_user(pr)) { const UserPreset& u = g_user[pr - PR_COUNT]; g_stack = u.stack; set_res_scale(u.res, u.scale); }
}
// Choice of option i stored as v (its label, a 4.1 name or a number); -1 when unknown.
static int choice_of(int i, const wstr& v) {
    if (v.empty()) return -1;
    int n = nchoices(i), k = -1;
    for (int c = 0; c < n; ++c) if (ieq(v, OPTS[i].ch[c].label)) k = c;
    for (int c = 0; c < n && k < 0; ++c) if (ieq(label_stem(v), label_stem(OPTS[i].ch[c].label))) k = c;
    if (k < 0 && v.find_first_not_of(L"0123456789") == wstr::npos) k = _wtoi(v.c_str());
    return k >= 0 && k < n ? k : -1;
}
// Materia's own settings (game folder, Mods folder, trusted files, saved presets): Data\Materia.ini in its folder.
static wstr app_ini() { return g_self_dir + L"Data\\Materia.ini"; }
// Settings and game files kept by Back up, the settings copy and Uninstall's "keep my settings".
static const wchar_t* const BACKUP_GAME_FILES[] = { L"ff7r_loader.ini", L"ff7_cvars_user.txt" };
static void mirror_settings();
static bool restore_settings_from(const wstr& from);
// Where Materia 4.3-4.7 shared settings between copies: %LOCALAPPDATA%\Materia\Materia.ini (MATERIA_HOME overrides
// the folder, for tests). Only read to move them into Data\, and removed on uninstall.
static wstr shared_ini_path() {
    static wstr p;
    if (p.empty()) {
        wchar_t e[MAX_PATH] = L"";
        wstr d = GetEnvironmentVariableW(L"MATERIA_HOME", e, MAX_PATH) ? wstr(e) : with_slash(known_folder(FOLDERID_LocalAppData)) + L"Materia";
        p = with_slash(d) + L"Materia.ini";
    }
    return p;
}
static wstr shared_ini() { return app_ini(); }
static wstr ini_read(const wstr& file, const wchar_t* sec, const wchar_t* key) {
    wchar_t b[MAX_PATH * 2] = L""; GetPrivateProfileStringW(sec, key, L"", b, MAX_PATH * 2, file.c_str()); return b;
}
static wstr shared_get(const wchar_t* sec, const wchar_t* key) { return ini_read(app_ini(), sec, key); }
static bool g_uninstalled = false;                           // Data is gone and stays gone, while the summary shows
static bool shared_put(const wchar_t* sec, const wchar_t* key, const wchar_t* v) {   // v null deletes
    if (g_uninstalled) return false;
    wstr f = app_ini(); mkdirs(f.substr(0, f.find_last_of(L'\\') + 1));
    bool ok = ini_write(f, sec, key, v);
    mirror_settings();
    return ok;
}
static wstr g_preset_ini;                                    // where load_user_presets read them from
static wstr app_get(const wstr& sec, const wchar_t* key) { return ini_read(g_preset_ini, sec.c_str(), key); }
static void load_user_presets() {
    g_user.clear();
    g_preset_ini = ini_read(app_ini(), L"Presets", L"Count").empty() ? shared_ini() : app_ini();
    int n = (int)GetPrivateProfileIntW(L"Presets", L"Count", 0, g_preset_ini.c_str());
    for (int k = 1; k <= n && k <= 99; ++k) {
        wstr sec = fmt(L"Preset%d", k);
        UserPreset u; u.name = app_get(sec, L"Name");
        if (u.name.empty()) continue;
        for (int i = 0; i < OPT_COUNT; ++i) { int c = choice_of(i, app_get(sec, OPTS[i].key)); u.sel[i] = c >= 0 ? c : OPTS[i].pre[PR_RECOMMENDED]; }
        u.stack = ST_DX11;
        wstr st = app_get(sec, L"Stack");
        for (int s = 0; s < ST_COUNT; ++s) if (ieq(st, STACKS[s].id)) u.stack = s;
        u.res = app_get(sec, L"CustomResolution");
        u.scale = _wtoi(app_get(sec, L"RenderScale").c_str());
        g_user.push_back(u);
    }
}
static bool save_user_presets_to(const wstr& ini);
static bool save_user_presets() {
    wstr f = app_ini(); mkdirs(f.substr(0, f.find_last_of(L'\\') + 1));
    bool ok = save_user_presets_to(f);
    mirror_settings();
    return ok;
}
static bool save_user_presets_to(const wstr& ini) {
    int old = (int)GetPrivateProfileIntW(L"Presets", L"Count", 0, ini.c_str());
    for (int k = 1; k <= old; ++k) WritePrivateProfileStringW(fmt(L"Preset%d", k).c_str(), nullptr, nullptr, ini.c_str());
    bool ok = WritePrivateProfileStringW(L"Presets", L"Count", std::to_wstring(g_user.size()).c_str(), ini.c_str()) != 0;
    for (size_t k = 0; k < g_user.size() && ok; ++k) {
        const UserPreset& u = g_user[k];
        wstr sec = fmt(L"Preset%d", (int)k + 1);
        auto put = [&](const wchar_t* key, const wstr& v) { ok = ok && ini_write(ini, sec.c_str(), key, v.c_str()); };
        put(L"Name", u.name);
        put(L"Stack", STACKS[u.stack].id);
        put(L"CustomResolution", u.res);
        put(L"RenderScale", std::to_wstring(u.scale));
        for (int i = 0; i < OPT_COUNT; ++i) put(OPTS[i].key, OPTS[i].ch[u.sel[i]].label);
    }
    if (!ok) note_error();
    return ok;
}
static int find_user(const wstr& name) { for (size_t k = 0; k < g_user.size(); ++k) if (ieq(g_user[k].name, name)) return (int)k; return -1; }
// Empty when the name can be used.
static wstr preset_name_error(const wstr& n) {
    if (n.empty()) return L"Enter a name.";
    if (n.size() > 32) return L"Use 32 characters or fewer.";
    if (n.find_first_of(L"\"[]=\r\n") != wstr::npos) return L"Don't use quotes, brackets or =.";
    if (ieq(n, L"Custom")) return L"That name is already used.";
    for (int p = 0; p < PR_COUNT; ++p) if (ieq(n, PRESET_IDS[p]) || ieq(n, PRESET_LABELS[p])) return L"That name is already used.";
    return L"";
}
static wstr custom_res();
static int render_scale();
static UserPreset current_as(const wstr& name) {
    UserPreset u; u.name = name;
    for (int i = 0; i < OPT_COUNT; ++i) u.sel[i] = g_sel[i];
    u.stack = g_stack; u.res = custom_res(); u.scale = render_scale();
    return u;
}
// Saves the current settings as preset 'name' (replacing one with that name) and makes it the selected preset.
static bool save_as_preset(const wstr& name) {
    UserPreset u = current_as(name);
    int k = find_user(name);
    if (k >= 0) g_user[k] = u; else { g_user.push_back(u); k = (int)g_user.size() - 1; }
    if (!save_user_presets()) { load_user_presets(); return false; }
    g_base = PR_COUNT + k;
    g_have_stash = false;
    return true;
}
static int matching_preset();
// Deletes saved preset p. The settings stay; the selection becomes the preset they match, else Recommended.
static bool delete_preset(int p) {
    if (!is_user(p)) return false;
    g_user.erase(g_user.begin() + (p - PR_COUNT));
    if (!save_user_presets()) { load_user_presets(); return false; }
    if (g_base == p) { int mp = matching_preset(); g_base = mp >= 0 ? mp : PR_RECOMMENDED; }
    else if (g_base > p) --g_base;
    return true;
}
// Renames saved preset p to 'name' (checked with preset_name_error, not used by another preset).
static bool rename_preset(int p, const wstr& name) {
    if (!is_user(p)) return false;
    int k = find_user(name);
    if (!preset_name_error(name).empty() || (k >= 0 && PR_COUNT + k != p)) return false;
    g_user[p - PR_COUNT].name = name;
    if (!save_user_presets()) { load_user_presets(); return false; }
    return true;
}
static int matching_preset() {
    for (int p = 0; p < PR_COUNT; ++p) {
        bool same = true;
        for (int i = 0; i < OPT_COUNT && same; ++i) same = g_sel[i] == OPTS[i].pre[p];
        if (same) return p;
    }
    return -1;
}

// SCSKiller's recorder is on when its config sits in the game folder (scskiller.cfg; builds before 1.4.7: .ini).
static bool scs_recorder() { return is_file(g_game + L"scskiller.cfg") || is_file(g_game + L"scskiller.ini"); }
// SCSKiller's preloader (version/winmm/dinput8.dll in Streamline games, only where the name is free).
static bool scs_preloader(const wstr& p) {
    str d; if (!read_file(p, d)) return false;
    const char a[] = "SCSKiller recorder preloader";
    str w; for (const char* c = a; *c; ++c) { w += *c; w += '\0'; }          // FileDescription is UTF-16
    return d.find(a) != str::npos || d.find(w) != str::npos;
}
static bool wild(const wchar_t* p, const wchar_t* s);
// Game-folder files SCSKiller owns; Materia never moves or deletes them (recorder on: its d3d12/d3d11.dll too).
static bool scs_file(const wstr& f, bool recorder) {
    if (wild(L"scskiller*", f.c_str()) || wild(L"*.scskiller-next.dll", f.c_str()) || ieq(f, L"amd_ags_x64_scskiller.dll")) return true;
    if (recorder && (ieq(f, L"d3d12.dll") || ieq(f, L"d3d11.dll") || ieq(f, L"d3d12-original.dll"))) return true;
    return (ieq(f, L"version.dll") || ieq(f, L"winmm.dll") || ieq(f, L"dinput8.dll")) && scs_preloader(g_game + f);
}
static wstr scs_folder();

static int mod_index(const wstr& id);
static bool mod_ready(int m);
static void load_settings() {
    load_user_presets();
    g_base = PR_RECOMMENDED;
    load_preset_opts(g_base);
    bool have = !ini_get(L"Configurator", L"Version", L"").empty();
    // First run: DX11 + Luma when its files are in the Mods folder, else DX12 + Async when its are, else game default.
    g_stack = mod_ready(mod_index(L"Luma")) ? ST_DX11 : mod_ready(mod_index(L"Async")) ? ST_DX12 : ST_OFF;
    { wstr st = ini_get(L"Configurator", L"Stack", L""); for (int s = 0; s < ST_COUNT; ++s) if (ieq(st, STACKS[s].id)) g_stack = s; }
    if (!have) return;
    { wstr b = ini_get(L"Configurator", L"Preset", L""); for (int p = 0; p < preset_count(); ++p) if (ieq(b, preset_id(p))) g_base = p; }
    load_preset_opts(g_base);                                    // settings not in the ini follow the saved preset
    for (int i = 0; i < OPT_COUNT; ++i) {
        int k = choice_of(i, ini_get(L"Configurator", OPTS[i].key, L""));
        if (k >= 0) g_sel[i] = k;                                                       // unknown label: keep the preset's
    }
    // FOV changed in game (the loader saves [FOV] Value): show that value when it is one of the choices
    if (int f = opt_index(L"FOV"); f >= 0 && ini_get(L"FOV", L"Enabled", L"0") == L"1") {
        str want = "FOV.Value=" + narrow(ini_get(L"FOV", L"Value", L"")) + "\n";
        for (int c = 0; c < nchoices(f); ++c) if (strstr(OPTS[f].ch[c].lines, want.c_str())) g_sel[f] = c;
    }
    if (ini_get(L"Configurator", L"Preset", L"").empty() && matching_preset() >= 0) g_base = matching_preset();
}

// ---------------------------------------------------------------- output generation
static bool parse_res(const wstr& s, unsigned& w, unsigned& h) {
    wchar_t x = 0;
    w = h = 0;
    return swscanf(s.c_str(), L" %u %lc %u", &w, &x, &h) == 3 && (x == L'x' || x == L'X' || x == L'*');
}
static wstr custom_res() {
    if (g_custom_res) { wchar_t b[64] = L""; GetWindowTextW(g_custom_res, b, 64); return b; }
    if (!g_custom_cli.empty()) return g_custom_cli;
    return ini_get(L"Configurator", L"CustomResolution", L"3440x1440");
}
// Custom render scale in percent (33-100); 0 when the box doesn't hold a whole number.
static int render_scale() {
    wstr v;
    if (g_scale_edit) { wchar_t b[16] = L""; GetWindowTextW(g_scale_edit, b, 16); v = b; }
    else if (!g_scale_cli.empty()) v = g_scale_cli;
    else v = ini_get(L"Configurator", L"RenderScale", L"67");
    while (!v.empty() && (v.back() == L'%' || v.back() == L' ')) v.pop_back();
    if (v.empty() || v.size() > 3 || v.find_first_not_of(L"0123456789") != wstr::npos) return 0;
    return _wtoi(v.c_str());
}
static void set_res_scale(const wstr& res, int scale) {
    if (!res.empty()) { if (g_custom_res) SetWindowTextW(g_custom_res, res.c_str()); else g_custom_cli = res; }
    if (scale < 33 || scale > 100) return;
    if (g_scale_edit) {
        g_scale_sync = true; SetWindowTextW(g_scale_edit, std::to_wstring(scale).c_str()); g_scale_sync = false;
        if (g_scale_bar) SendMessageW(g_scale_bar, TBM_SETPOS, TRUE, scale);
    } else g_scale_cli = std::to_wstring(scale);
}
static bool picks(const wchar_t* key, const char* mark) { int o = opt_index(key); return o >= 0 && strstr(OPTS[o].ch[g_sel[o]].lines, mark); }
// Differences from a saved preset outside the option lists: graphics mode, custom resolution and scale (when used).
static int extra_changes() {
    if (!is_user(g_base)) return 0;
    const UserPreset& u = g_user[g_base - PR_COUNT];
    int n = u.stack != g_stack;
    if (picks(L"Resolution", "{CUSTOM}") && !ieq(trim(custom_res()), trim(u.res))) ++n;
    if ((picks(L"Upscale", "{SCALE}") || picks(L"ResScale", "{SCALE}")) && render_scale() != u.scale) ++n;
    return n;
}
static bool applies(int i, int mode) { return (OPTS[i].modes & mode) != 0; }
static str expand(int i, int c, int mode, wstr* err) {
    str s = OPTS[i].ch[c].lines;
    if (s.find("{MODE}") != str::npos) {
        int fs = opt_index(L"Fullscreen");
        bool excl = fs >= 0 && g_sel[fs] == 1 && applies(fs, mode);
        replace_all(s, "{MODE}", excl ? "f" : "wf");
    }
    if (s.find("{CUSTOM}") != str::npos) {
        unsigned w, h;
        if (!parse_res(custom_res(), w, h) || w < 640 || h < 360 || w > 7680 || h > 4320) {
            if (err) *err = L"Custom resolution must look like 3440x1440 (from 640x360 up to 7680x4320).";
            return "";
        }
        char r[32]; snprintf(r, sizeof(r), "%ux%u", w, h);
        replace_all(s, "{CUSTOM}", r);
    }
    if (s.find("{SCALE}") != str::npos) {
        int sc = render_scale();
        if (sc < 33 || sc > 100) {
            if (err) *err = L"Render scale must be a whole number from 33 to 100.";
            return "";
        }
        if (sc > 67 && sc < 100 && !wcscmp(OPTS[i].key, L"Upscale")) {      // Luma sizes DLSS for at most 67% below 100%
            if (luma_mode(g_stack)) {
                if (err) *err = L"With Luma, the DLSS render scale must be 33 to 67%, or 100 (DLAA).";
                return "";
            }
            sc = 67;                                                         // the box is for the no-Luma scale now
        }
        s = sc == 100 ? str("r.DynamicRes.OperationMode 0\nr.DynamicRes.MinScreenPercentage 100\nr.DynamicRes.MaxScreenPercentage 100\nr.ScreenPercentage 100\n")
                      : "r.DynamicRes.OperationMode 2\nr.DynamicRes.PausingDenied 1\nr.DynamicRes.MinScreenPercentage " +
                        std::to_string(sc) + "\nr.DynamicRes.MaxScreenPercentage " + std::to_string(sc) +
                        "\nr.DynamicRes.CPUBoundScreenPercentage " + std::to_string(sc) + "\nr.ScreenPercentage 100\n";
    }
    if (s.find("{AUTOPOOL}") != str::npos) {
        unsigned p = auto_pool_mb();
        if (!p) return "";                                    // VRAM unknown: keep the game default
        replace_all(s, "{AUTOPOOL}", std::to_string(p));
    }
    return s;
}
// Lines of every option of target 'tgt' that applies to mode mask 'mode'.
static bool collect(int tgt, int mode, str& out, wstr& err, bool comments) {
    for (int i = 0; i < OPT_COUNT; ++i) {
        if (OPTS[i].tgt != tgt || !applies(i, mode)) continue;
        str lines = expand(i, g_sel[i], mode, &err);
        if (!err.empty()) return false;
        if (lines.empty()) continue;
        if (comments) out += "; " + narrow(OPTS[i].label) + ": " + narrow(OPTS[i].ch[g_sel[i]].label) + "\r\n";
        replace_all(lines, "\n", "\r\n");
        out += lines;
    }
    return true;
}
// Fixed render scale in percent of the selected mode (100 = native or the game's dynamic default).
static int scale_of(int stack) {
    int o = opt_index(luma_mode(stack) ? L"Upscale" : L"ResScale");
    if (o < 0) return 100;
    str l = expand(o, g_sel[o], STACK_MASK[stack], nullptr);
    size_t p = l.find("MinScreenPercentage ");
    int v = p == str::npos ? 100 : atoi(l.c_str() + p + 20);
    return v > 0 && v <= 100 ? v : 100;
}
// Render size the game will draw at, for the 4096 px shadow problem (0 when the in-game resolution is used).
static void render_size(int stack, unsigned& w, unsigned& h) {
    w = h = 0;
    int r = opt_index(L"Resolution");
    if (r < 0 || g_sel[r] == 0) return;
    str l = expand(r, g_sel[r], STACK_MASK[stack], nullptr);
    size_t p = l.find("r.SetRes ");
    if (p == str::npos || !parse_res(widen(l.substr(p + 9)), w, h)) { w = h = 0; return; }
    double sc = scale_of(stack) / 100.0;
    w = (unsigned)(w * sc + 0.5); h = (unsigned)(h * sc + 0.5);
}
// DLSS model preset for Luma: NVSDK_NGX_DLSS_Hint_Render_Preset (0 default, 5 E, 6 F, 10 J, 11 K,
// 12 L, 13 M...). Auto follows NVIDIA's advice: K, M for Performance, L for Ultra Performance.
static int dlss_preset() {
    int o = opt_index(L"DLSSPreset");
    if (o < 0) return 0;
    const char* l = OPTS[o].ch[g_sel[o]].lines;
    if (strcmp(l, "preset auto") == 0) { int sc = scale_of(ST_DX11); return sc >= 55 ? 11 : sc >= 40 ? 13 : 12; }
    return strncmp(l, "preset ", 7) == 0 ? atoi(l + 7) : 0;
}
static wstr preset_name(int v) { return v <= 0 ? wstr(L"default") : v >= 1 && v <= 26 ? wstr(1, (wchar_t)(L'A' + v - 1)) : fmt(L"%d", v); }
static wstr unique_path(const wstr& p);
static bool is_generated(const wstr& p) { return file_has(p, "Generated by Materia") || file_has(p, "Generated by FF7R Configurator"); }

static bool write_cvar_file(const wchar_t* name, int mode, const wchar_t* what, wstr& err, wstr& notes) {
    str body;
    if (!collect(T_RUN, mode, body, err, true)) return false;
    wstr path = g_game + name; str now;
    if (is_file(path) && !read_file(path, now)) { err = L"Could not read " + path + L" (is another program using it?). It wasn't changed."; return false; }
    if (is_file(path) && !is_generated(path)) {                        // keep a hand-made or v2.x file
        wstr bak = unique_path(path + L".bak");
        if (!MoveFileExW(path.c_str(), bak.c_str(), 0)) { note_error(); err = L"Could not keep your own " + path + L", so it wasn't changed."; return false; }
        say(notes, fmt(L"Your old %ls is saved as %ls.", name, bak.substr(g_game.size()).c_str()));
    }
    str head = "; Generated by Materia " + narrow(APP_VERSION) + " for " + narrow(what) + ". Apply rewrites this file.\r\n"
               "; Put your own lines in ff7_cvars_user.txt (applied after this file, in every mode).\r\n"
               "; Format: name value   |   once: name value   (applied once, not re-applied)\r\n\r\n";
    if (!write_swapped(path, head + body)) { err = L"Could not write " + path + L"."; return false; }
    return true;
}
static void ensure_user_file() {
    wstr p = g_game + L"ff7_cvars_user.txt";
    if (exists(p)) return;
    write_file(p, "; Your own CVars for FF7R Loader. Applied after Materia's file, in every graphics mode, at console\r\n"
                  "; priority, and re-applied for 20 s after startup. One per line, for example:\r\n"
                  ";   r.Tonemapper.Sharpen 0.4\r\n"
                  ";   once: r.SetRes 2560x1440f\r\n"
                  "; Lines starting with ; are ignored. Names the game does not know show as [miss] in ff7r_loader.log.\r\n");
}

static const char* ENGINE_BEGIN = "; >>> Materia (managed block: Apply replaces everything up to the end marker)";
static const char* ENGINE_END   = "; <<< Materia";
static const char* ENGINE_BEGIN_3X = "; >>> FF7R Configurator (managed block: Apply replaces everything up to the end marker)";
static const char* ENGINE_END_3X   = "; <<< FF7R Configurator";

struct IniSection { str name; str lines; };
// Replaces this tool's blocks in Engine.ini with 'secs' (an empty list removes them).
static bool update_engine_ini(const std::vector<IniSection>& secs, wstr& err) {
    wstr path = g_docs_cfg + L"Engine.ini";
    str raw; int enc = 0;
    bool had = read_file(path, raw);
    if (!had && exists(path)) { err = L"Could not read " + path + L" (is another program using it?). It wasn't changed."; return false; }
    if (!had && secs.empty()) return true;
    str text = to_utf8_text(raw, &enc);
    if (enc != 1 && raw.find('\0') != str::npos) {
        if (secs.empty() && raw.find(ENGINE_BEGIN) == str::npos && raw.find(ENGINE_BEGIN_3X) == str::npos) return true;   // nothing of ours in it
        err = path + L" is saved in an encoding Materia doesn't know. Save it as UTF-8 in Notepad, then try again. It wasn't changed."; return false;
    }
    replace_all(text, ENGINE_BEGIN_3X, ENGINE_BEGIN);                 // blocks written by FF7R Configurator 3.x
    replace_all(text, ENGINE_END_3X, ENGINE_END);
    bool removed = false;
    const size_t blen = strlen(ENGINE_BEGIN);
    for (size_t b; (b = text.find(ENGINE_BEGIN)) != str::npos;) {      // drop the previous blocks
        size_t e = text.find(ENGINE_END, b + blen), next = text.find(ENGINE_BEGIN, b + blen);
        if (e != str::npos && (next == str::npos || e < next)) {
            e = text.find('\n', e);
        } else {                       // end marker deleted by hand: drop lines up to a blank line or a section header
            e = text.find('\n', b);
            while (e != str::npos && e + 1 < text.size()) {
                char c = text[e + 1];
                if (c == '\r' || c == '\n' || c == '[' || text.compare(e + 1, blen, ENGINE_BEGIN) == 0) break;
                e = text.find('\n', e + 1);
            }
        }
        e = (e == str::npos) ? text.size() : e + 1;
        text.erase(b, e - b);
        removed = true;
        // A section header left with nothing under it is the one Apply added: it goes too, with the blank line
        // before it, so removing Materia leaves Engine.ini byte for byte as it was.
        bool empty_after = b == text.size() || text[b] == '[' || text.compare(b, 2, "\r\n") == 0 || text[b] == '\n';
        size_t hs = b >= 2 ? text.rfind('\n', b - 2) : str::npos;
        hs = hs == str::npos ? 0 : hs + 1;
        if (empty_after && b > hs && text[hs] == '[' && text.find(']', hs) < b) {
            size_t from = hs;
            if (from >= 2 && text.compare(from - 2, 2, "\r\n") == 0 && (from == 2 || text[from - 3] == '\n')) from -= 2;
            else if (from >= 1 && text[from - 1] == '\n' && (from == 1 || text[from - 2] == '\n')) from -= 1;
            text.erase(from, b - from);
        }
    }
    if (secs.empty() && !removed) return true;                         // nothing of ours in the file
    for (const auto& sec : secs) {
        str managed = str(ENGINE_BEGIN) + "\r\n" + sec.lines + ENGINE_END + "\r\n";
        str header = "[" + sec.name + "]";
        size_t at = str::npos;
        for (size_t p = 0; p < text.size();) {
            size_t e = text.find('\n', p); if (e == str::npos) e = text.size();
            str l = text.substr(p, e - p);
            while (!l.empty() && (l.back() == '\r' || l.back() == ' ' || l.back() == '\t')) l.pop_back();
            size_t f = l.find_first_not_of(" \t");
            if (f != str::npos && _stricmp(l.c_str() + f, header.c_str()) == 0) { at = e == text.size() ? e : e + 1; break; }
            p = e + 1;
        }
        if (at == str::npos) {
            if (!text.empty() && text.back() != '\n') text += "\r\n";
            if (!text.empty()) text += "\r\n";
            text += header + "\r\n" + managed;
        } else {
            if (at == text.size() && !text.empty() && text.back() != '\n') { text += "\r\n"; at = text.size(); }
            text.insert(at, managed);
        }
    }
    if (!mkdirs(g_docs_cfg)) { err = L"Could not create " + g_docs_cfg + L"."; return false; }
    if (had && !exists(path + L".ff7r-backup") && !CopyFileW(path.c_str(), (path + L".ff7r-backup").c_str(), TRUE)) {
        note_error(); err = L"Could not back up " + path + L", so it wasn't changed."; return false;
    }
    DWORD attr = GetFileAttributesW(path.c_str());
    bool ro = attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_READONLY);
    if (ro) SetFileAttributesW(path.c_str(), attr & ~FILE_ATTRIBUTE_READONLY);
    bool ok = write_swapped(path, from_utf8_text(text, enc));
    if (ro) SetFileAttributesW(path.c_str(), attr);
    if (!ok) { err = L"Could not write " + path + L"."; return false; }
    return true;
}
static bool write_engine_ini(wstr& err, wstr& notes) {
    str lines;
    if (!collect(T_START, STACK_MASK[g_stack], lines, err, false)) return false;
    std::vector<IniSection> secs;
    for (size_t p = 0; p < lines.size();) {
        size_t e = lines.find("\r\n", p); if (e == str::npos) e = lines.size();
        str l = lines.substr(p, e - p); p = e + 2;
        str sec = "SystemSettings";
        if (!l.empty() && l[0] == '[') { size_t q = l.find(']'); if (q == str::npos) continue; sec = l.substr(1, q - 1); l = l.substr(q + 1); }
        size_t sp = l.find(' ');
        if (sp == str::npos) continue;
        str kv = l.substr(0, sp) + "=" + l.substr(sp + 1) + "\r\n";
        bool found = false;
        for (auto& s : secs) if (_stricmp(s.name.c_str(), sec.c_str()) == 0) { s.lines += kv; found = true; }
        if (!found) secs.push_back({ sec, kv });
    }
    if (!update_engine_ini(secs, err)) return false;
    if (!secs.empty()) say_quiet(notes, L"Engine.ini updated.");
    return true;
}

static const char* LOADER_INI_TEMPLATE =     // same text as release\ff7r_loader.ini
    "; FF7R Loader settings (1 on, 0 off). Materia edits this file; hand edits work too.\r\n"
    "; Restart the game after a change. Without this file the loader uses the values shown here.\r\n"
    "[Features]\r\n"
    "; Unreal developer console (~ key)\r\n"
    "DevConsole=1\r\n"
    "; The game ignores controller and keyboard input while the console is open\r\n"
    "ConsoleBlocksInput=1\r\n"
    "; Lets the game read your own Engine.ini (Documents\\My Games\\...) and loose files\r\n"
    "LooseFiles=1\r\n"
    "; An r.SetRes from Engine.ini survives the game's settings code (with none, the in-game menu works)\r\n"
    "KeepIniResolution=1\r\n"
    "; The in-game frame rate menu writes at the lowest priority, so caps from Materia or Engine.ini win\r\n"
    "MaxFPSIniPriority=1\r\n"
    "; Exclusive fullscreen instead of borderless (DX11 only)\r\n"
    "ExclusiveFullscreen=0\r\n"
    "; Applies ff7_cvars_dx11.txt / ff7_cvars_dx12.txt / ff7_cvars.txt (or built-in defaults) and ff7_cvars_user.txt\r\n"
    "CVarPayload=1\r\n"
    "; Ends the game process if it hangs after you quit\r\n"
    "ExitGuard=1\r\n"
    "\r\n"
    "[FOV]\r\n"
    "; Gameplay field of view in degrees (horizontal, 16:9; game 55). Cutscenes keep theirs. 1 on, 0 game FOV\r\n"
    "Enabled=0\r\n"
    "Value=90\r\n"
    "; In-game keys: KeyDown / KeyUp change it by Step and save it here, KeyToggle resets it to the game's FOV,\r\n"
    "; KeyRecommended to Recommended and back. Keys: F1-F24, A-Z, 0-9, Num0-Num9, NumPlus, NumMinus, PageUp, PageDown,\r\n"
    "; Insert, Delete, Home, End, or None\r\n"
    "Hotkeys=1\r\n"
    "KeyDown=F7\r\n"
    "KeyUp=F8\r\n"
    "KeyToggle=F9\r\n"
    "KeyRecommended=F10\r\n"
    "Recommended=90\r\n"
    "Step=5\r\n"
    "\r\n"
    "[Stack]\r\n"
    "; DX11: Luma. DX12: Async Shader Compile or plain DX12. Off: leave the launch options alone.\r\n"
    "; Auto: DX12 if Async Shader Compile's d3d12.dll is present, else DX11 if Luma is, else Off.\r\n"
    "Mode=Auto\r\n"
    "\r\n"
    "[Performance]\r\n"
    "; Normal, AboveNormal or High\r\n"
    "ProcessPriority=Normal\r\n"
    "; Auto: on dual-die Ryzen X3D CPUs (7900X3D, 7950X3D, 9900X3D, 9950X3D) keep the game on the V-Cache die. Off: never\r\n"
    "CacheCCDAffinity=Auto\r\n"
    "\r\n"
    "[Advanced]\r\n"
    "; Seconds the exit fix waits after the game window closed (1-60)\r\n"
    "ExitGuardSeconds=3\r\n"
    "; Seconds after startup during which settings are re-applied if the game overwrites them (0-600)\r\n"
    "ReassertSeconds=20\r\n"
    "; Experimental, for a game version Materia does not know: 1 lets backup patterns stand in for game code that moved\r\n"
    "Fallbacks=0\r\n"
    "; On such a game version: after a start the game did not survive, the next one runs without the loader's game features\r\n"
    "SafeMode=1\r\n";

static wstr fov_key(int k) {
    if (g_key[k]) {
        int c = (int)SendMessageW(g_key[k], CB_GETCURSEL, 0, 0);
        wchar_t b[32] = L"";
        if (c >= 0 && SendMessageW(g_key[k], CB_GETLBTEXTLEN, c, 0) < 32) SendMessageW(g_key[k], CB_GETLBTEXT, c, (LPARAM)b);
        return b[0] ? wstr(b) : wstr(L"None");
    }
    if (!g_key_cli[k].empty()) return g_key_cli[k];
    return trim(ini_get(L"FOV", FOV_KEY_IDS[k], FOV_KEY_DEF[k]));
}
static bool write_loader_ini(wstr& err) {
    wstr keys[4];
    for (int k = 0; k < 4; ++k) keys[k] = fov_key(k);
    for (int a = 0; a < 4; ++a) for (int b = a + 1; b < 4; ++b)
        if (!ieq(keys[a], L"None") && ieq(keys[a], keys[b])) { err = L"FOV keys: " + keys[a] + L" is used twice. Pick a different key for each."; return false; }
    if (int on = opt_index(L"OwnMenu"), k = opt_index(L"OwnMenuKey"); strstr(OPTS[on].ch[g_sel[on]].lines, "OwnMenu=1")) {
        wstr menu = widen(strchr(OPTS[k].ch[g_sel[k]].lines, '=') + 1); menu.pop_back();      // "Features.OwnMenuKey=PageDown\n"
        for (const wstr& f : keys) if (ieq(f, menu)) { err = L"Menu key: " + menu + L" is also an FOV key. Pick a different key for one of them."; return false; }
    }
    if (!is_file(g_ini) && !write_swapped(g_ini, LOADER_INI_TEMPLATE)) { err = L"Could not write " + g_ini + L"."; return false; }
    for (int k = 0; k < 4; ++k) if (!ini_set(L"FOV", FOV_KEY_IDS[k], keys[k])) { err = L"Could not write " + g_ini + L"."; return false; }
    for (int i = 0; i < OPT_COUNT; ++i) {
        if (OPTS[i].tgt != T_LOADER) continue;
        str l = OPTS[i].ch[applies(i, STACK_MASK[g_stack]) ? g_sel[i] : 0].lines;   // not for this mode: default
        for (size_t p = 0; p < l.size();) {
            size_t e = l.find('\n', p); if (e == str::npos) e = l.size();
            str line = l.substr(p, e - p); p = e + 1;
            size_t dot = line.find('.'), eq = line.find('=');
            if (dot == str::npos || eq == str::npos || eq < dot) continue;
            if (!ini_set(widen(line.substr(0, dot)).c_str(), widen(line.substr(dot + 1, eq - dot - 1)).c_str(), widen(line.substr(eq + 1)))) {
                err = L"Could not write " + g_ini + L".";
                return false;
            }
        }
    }
    ini_set(L"Stack", L"Mode", STACKS[g_stack].mode);
    ini_set(L"Configurator", L"Version", APP_VERSION);
    ini_set(L"Configurator", L"Stack", STACKS[g_stack].id);
    ini_set(L"Configurator", L"Preset", preset_id(g_base));
    for (int i = 0; i < OPT_COUNT; ++i) ini_set(L"Configurator", OPTS[i].key, OPTS[i].ch[g_sel[i]].label);
    ini_set(L"Configurator", L"CustomResolution", custom_res());
    if (render_scale()) ini_set(L"Configurator", L"RenderScale", std::to_wstring(render_scale()));
    return true;
}

// ---------------------------------------------------------------- graphics-mode switching
static wstr unique_path(const wstr& p) {
    if (!exists(p)) return p;
    for (int i = 2; i < 1000; ++i) { wstr q = p + L"." + std::to_wstring(i); if (!exists(q)) return q; }
    return p;
}
// MoveFileEx refuses MOVEFILE_REPLACE_EXISTING and MOVEFILE_COPY_ALLOWED for folders (and never needs them here).
static bool move_any(const wstr& src, const wstr& dst) {
    return MoveFileExW(src.c_str(), dst.c_str(), is_dir(src) ? 0 : (MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED)) != 0;
}
// One "key = value" line of [sec] in ini text 't': where it and its value are, or where the key would go (the end
// of the section; npos when the section is missing). Section and key names match without case, at the start of
// a line (Luma.toml, ReShade.ini).
struct IniSpot { size_t at, len, val, vlen; bool found; };   // at/len: the line without its line end
static IniSpot ini_text_find(const str& t, const char* sec, const char* key) {
    str head = str("[") + sec + "]";
    size_t klen = strlen(key);
    bool in = false; IniSpot r = { str::npos, 0, 0, 0, false };
    for (size_t p = 0; p < t.size();) {
        size_t e = t.find('\n', p); if (e == str::npos) e = t.size();
        size_t k = p; while (k < e && (t[k] == ' ' || t[k] == '\t')) ++k;
        if (k < e && t[k] == '[') {
            if (in) return r;                                              // the next section: the key goes before it
            in = e - k >= head.size() && _strnicmp(t.c_str() + k, head.c_str(), head.size()) == 0;
        } else if (in && e - k > klen && _strnicmp(t.c_str() + k, key, klen) == 0) {
            size_t q = k + klen; while (q < e && (t[q] == ' ' || t[q] == '\t')) ++q;
            if (q < e && t[q] == '=') {
                ++q; while (q < e && (t[q] == ' ' || t[q] == '\t')) ++q;
                size_t ve = e; while (ve > q && (t[ve - 1] == '\r' || t[ve - 1] == ' ' || t[ve - 1] == '\t')) --ve;
                return { p, ve - p, q, ve - q, true };
            }
        }
        p = e + 1;
        if (in && k < e && t[k] != '\r') r.at = p < t.size() ? p : t.size();   // after the section's last line that isn't blank
    }
    return r;
}
// Sets (val != nullptr) or removes one key of [sec]; 'sep' goes between a new line's key and value. Returns true
// when the text changed. The other lines, their line ends and a last line without one stay as they are.
static bool ini_text_put(str& t, const char* sec, const char* key, const char* val, const char* sep) {
    const char* nl = t.find("\r\n") != str::npos || t.empty() ? "\r\n" : "\n";
    IniSpot s = ini_text_find(t, sec, key);
    str want = val ? str(key) + sep + val : str();
    if (s.found) {
        if (!val) { size_t e = t.find('\n', s.at); t.erase(s.at, e == str::npos ? str::npos : e + 1 - s.at); return true; }
        if (t.compare(s.at, s.len, want) == 0) return false;
        t.replace(s.at, s.len, want);
        return true;
    }
    if (!val) return false;
    if (!t.empty() && t.back() != '\n') { if (s.at == t.size()) s.at += strlen(nl); t += nl; }
    if (s.at != str::npos) { t.insert(s.at, want + nl); return true; }
    auto ends = [&](const char* x) { size_t n = strlen(x); return t.size() >= n && t.compare(t.size() - n, n, x) == 0; };
    bool gap = !t.empty() && !ends("\n\n") && !ends("\n\r\n");          // a blank line before a new section
    t += str(gap ? nl : "") + "[" + sec + "]" + nl + want + nl;
    return true;
}
static bool ini_text_set(str& d, const char* section, const std::vector<std::pair<str, const char*>>& kv) {   // ReShade.ini: key=value
    bool changed = false;
    for (const auto& p : kv) if (ini_text_put(d, section, p.first.c_str(), p.second, "=")) changed = true;
    return changed;
}

// ---------------------------------------------------------------- theme (light / dark)
// Dark (the default), Light, or Match Windows (follows Windows' app mode while the app is open). The main window is
// painted in the app's own palette, the same as Phosphor and Flatline: the tab strip, cards, buttons, the closed
// dropdowns, the slider and the list colors (see "drawing" below). Windows' dark control themes (DarkMode_Explorer,
// DarkMode_CFD, Windows 10 1809 and later) still draw the scrollbars and the open dropdown lists.
enum { TH_SYSTEM, TH_LIGHT, TH_DARK };
static int  g_theme_pref = TH_DARK;
static bool g_dark = false;
static const wchar_t* THEME_NAMES[] = { L"System", L"Light", L"Dark" };          // as saved (TH_*)
namespace col {
static COLORREF page, surface, hover, pressed, text, muted, disabled, border, divider, selected, accent, accent_fill, accent_hot,
                on_accent, ok, warn, bad, field;
}
static HBRUSH g_br_page, g_br_surface, g_br_field;
// Text 4.5:1 and borders 3:1 against page, surface and field in both themes (checked by the UI tests' contrast oracle).
static bool high_contrast() { HIGHCONTRASTW hc = { sizeof(hc) }; return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0) && (hc.dwFlags & HCF_HIGHCONTRASTON); }
static void set_palette(bool dark) {
    using namespace col;
    if (high_contrast()) {                                               // Windows' high contrast colors, nothing of ours
        page = surface = hover = pressed = selected = field = GetSysColor(COLOR_WINDOW);
        text = muted = border = divider = ok = warn = bad = GetSysColor(COLOR_WINDOWTEXT);
        disabled = GetSysColor(COLOR_GRAYTEXT); accent = GetSysColor(COLOR_HOTLIGHT);
        accent_fill = accent_hot = GetSysColor(COLOR_HIGHLIGHT); on_accent = GetSysColor(COLOR_HIGHLIGHTTEXT);
    } else if (dark) {
        page = RGB(30, 33, 39); surface = RGB(40, 44, 52); hover = RGB(52, 57, 67); pressed = RGB(34, 38, 45);
        text = RGB(238, 241, 245); muted = RGB(166, 174, 187); disabled = RGB(122, 129, 140); border = RGB(118, 127, 141);
        divider = RGB(58, 63, 74); selected = RGB(52, 64, 84); accent = RGB(74, 166, 255); accent_fill = RGB(36, 113, 204);
        accent_hot = RGB(48, 128, 222); on_accent = RGB(255, 255, 255); ok = RGB(71, 201, 120); warn = RGB(245, 194, 66);
        bad = RGB(245, 120, 120); field = RGB(33, 37, 44);
    } else {
        page = RGB(243, 244, 247); surface = RGB(255, 255, 255); hover = RGB(232, 235, 240); pressed = RGB(220, 224, 230);
        text = RGB(24, 28, 34); muted = RGB(84, 91, 103); disabled = RGB(128, 134, 144); border = RGB(128, 136, 150);
        divider = RGB(222, 226, 233); selected = RGB(214, 226, 245); accent = RGB(0, 103, 201); accent_fill = RGB(0, 103, 201);
        accent_hot = RGB(0, 90, 178); on_accent = RGB(255, 255, 255); ok = RGB(22, 128, 62); warn = RGB(150, 98, 0);
        bad = RGB(190, 36, 36); field = RGB(255, 255, 255);
    }
    for (HBRUSH* b : { &g_br_page, &g_br_surface, &g_br_field }) if (*b) DeleteObject(*b);
    g_br_page = CreateSolidBrush(page); g_br_surface = CreateSolidBrush(surface); g_br_field = CreateSolidBrush(field);
}
static void fill_rect(HDC dc, const RECT& r, COLORREF c) { HBRUSH b = CreateSolidBrush(c); FillRect(dc, &r, b); DeleteObject(b); }   // any color
// The kept brush of a background: page, card or field.
static HBRUSH brush_for(COLORREF c) { return c == col::surface ? g_br_surface : c == col::field ? g_br_field : g_br_page; }

static DWORD win_build() {
    typedef LONG (WINAPI *RtlGetVersion_t)(OSVERSIONINFOW*);
    OSVERSIONINFOW v = { sizeof(v) };
    RtlGetVersion_t f = (RtlGetVersion_t)(void*)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
    if (!f || f(&v) != 0 || v.dwMajorVersion < 10) return 0;
    return v.dwBuildNumber;
}
static bool windows_dark() {
    DWORD v = 1, n = sizeof(v);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme",
                     RRF_RT_REG_DWORD, nullptr, &v, &n) != ERROR_SUCCESS) return false;
    return v == 0;
}
static bool want_dark() { return !high_contrast() && (g_theme_pref == TH_DARK || (g_theme_pref == TH_SYSTEM && windows_dark())); }
// uxtheme's unnamed exports (ordinals) that let menus and scrollbars of this process go dark.
static void set_app_dark(bool dark) {
    HMODULE ux = GetModuleHandleW(L"uxtheme.dll");
    if (!ux) ux = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!ux) return;
    DWORD b = win_build();
    typedef int (WINAPI *SetPreferredAppMode_t)(int);
    typedef void (WINAPI *Void_t)();
    SetPreferredAppMode_t mode = b >= 17763 ? (SetPreferredAppMode_t)(void*)GetProcAddress(ux, MAKEINTRESOURCEA(135)) : nullptr;
    if (mode) mode(b >= 18362 ? (dark ? 2 : 3) : (dark ? 1 : 0));      // 1903+: ForceDark / ForceLight; 1809: AllowDarkModeForApp(bool)
    Void_t refresh = (Void_t)(void*)GetProcAddress(ux, MAKEINTRESOURCEA(104));   // RefreshImmersiveColorPolicyState
    if (refresh) refresh();
    Void_t flush = (Void_t)(void*)GetProcAddress(ux, MAKEINTRESOURCEA(136));     // FlushMenuThemes
    if (flush) flush();
}
static void allow_dark_window(HWND h, bool dark) {
    HMODULE ux = GetModuleHandleW(L"uxtheme.dll");
    typedef BOOL (WINAPI *AllowDark_t)(HWND, BOOL);
    AllowDark_t f = ux && win_build() >= 17763 ? (AllowDark_t)(void*)GetProcAddress(ux, MAKEINTRESOURCEA(133)) : nullptr;
    if (f) f(h, dark);
}
static void dwm_set(HWND h, DWORD attr, const void* v, DWORD n) {
    static HMODULE dwm = LoadLibraryExW(L"dwmapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    typedef HRESULT (WINAPI *Set_t)(HWND, DWORD, LPCVOID, DWORD);
    Set_t f = dwm ? (Set_t)(void*)GetProcAddress(dwm, "DwmSetWindowAttribute") : nullptr;
    if (f) f(h, attr, v, n);
}
// Dark title bar (DWMWA_USE_IMMERSIVE_DARK_MODE, 19 before 20H1) and, on Windows 11, a caption in the page color.
static void dark_title_bar(HWND h, bool dark) {
    BOOL v = dark;
    dwm_set(h, 19, &v, sizeof(v)); dwm_set(h, 20, &v, sizeof(v));
    COLORREF cap = col::page; dwm_set(h, 35, &cap, sizeof(cap));
}
// Text inset of the mods list's column names and cells (DU): one value, so names and cells line up.
static const int LIST_PAD = 10;
static int to_du(int px) { return (px * 96 + g_dpi - 1) / g_dpi; }          // rounded up: the same width after a resize
// The width that shows every text of column c whole: the widest cell or the column name, plus the cells' inset.
static int list_fit_width(HWND lv, int c) {
    HDC dc = GetDC(lv);
    auto width = [&](const wchar_t* t, HFONT f) { HGDIOBJ of = SelectObject(dc, f); RECT r = {}; DrawTextW(dc, t, -1, &r, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX); SelectObject(dc, of); return (int)r.right; };
    wchar_t t[256] = L""; HDITEMW hi = {}; hi.mask = HDI_TEXT; hi.pszText = t; hi.cchTextMax = 256;
    Header_GetItem(ListView_GetHeader(lv), c, &hi);
    int w = width(t, g_bold);
    for (int i = 0, n = ListView_GetItemCount(lv); i < n; ++i) {
        t[0] = 0; ListView_GetItemText(lv, i, c, t, 256);
        w = std::max(w, width(t, c == 0 ? g_bold : g_font));
    }
    ReleaseDC(lv, dc);
    return w + 2 * S(LIST_PAD);
}
// The row of column names is as tall as Windows' own lists draw it: 32 px, not squeezed to its text.
static LRESULT CALLBACK list_header_size(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    LRESULT r = DefSubclassProc(h, m, w, l);
    if (m == HDM_LAYOUT && r) { HDLAYOUT* y = (HDLAYOUT*)l; y->pwpos->cy = S(32); y->prc->top = y->pwpos->y + S(32); }
    return r;
}
// The mods list's column names: the list's own palette, muted, with a divider under them.
static LRESULT CALLBACK list_header_proc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    if (m == WM_NOTIFY && ((NMHDR*)l)->hwndFrom == ListView_GetHeader(h) && h == g_mods_list) {
        NMHEADERW* nh = (NMHEADERW*)l;
        if (nh->hdr.code == HDN_DIVIDERDBLCLICKW && nh->iItem >= 0 && nh->iItem < 5) {   // fit the column to its texts
            int du = to_du(list_fit_width(h, nh->iItem));
            g_mods_col_user[nh->iItem] = du;
            g_mods_col_setting = true; ListView_SetColumnWidth(h, nh->iItem, S(du)); g_mods_col_setting = false;
            return TRUE;
        }
        if (nh->hdr.code == HDN_ITEMCHANGEDW && !g_mods_col_setting && nh->pitem && (nh->pitem->mask & HDI_WIDTH) && nh->iItem >= 0 && nh->iItem < 5)
            g_mods_col_user[nh->iItem] = std::max(1, MulDiv(nh->pitem->cxy, 96, g_dpi));   // dragged: kept on resize
    }
    if (m == WM_NOTIFY && ((NMHDR*)l)->hwndFrom == ListView_GetHeader(h) && ((NMHDR*)l)->code == NM_CUSTOMDRAW) {
        NMCUSTOMDRAW* cd = (NMCUSTOMDRAW*)l;
        if (cd->dwDrawStage == CDDS_PREPAINT) {
            RECT r; GetClientRect(cd->hdr.hwndFrom, &r); FillRect(cd->hdc, &r, g_br_field);
            return CDRF_NOTIFYITEMDRAW | CDRF_NOTIFYPOSTPAINT;
        }
        if (cd->dwDrawStage == CDDS_ITEMPREPAINT) {
            RECT r = cd->rc; FillRect(cd->hdc, &r, g_br_field);
            wchar_t t[64] = L""; HDITEMW hi = {}; hi.mask = HDI_TEXT; hi.pszText = t; hi.cchTextMax = 64;
            Header_GetItem(cd->hdr.hwndFrom, (int)cd->dwItemSpec, &hi);
            r.left += S(LIST_PAD); r.right -= S(6);
            HGDIOBJ of = SelectObject(cd->hdc, g_bold);
            SetBkMode(cd->hdc, TRANSPARENT); SetTextColor(cd->hdc, col::muted);
            DrawTextW(cd->hdc, t, -1, &r, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
            SelectObject(cd->hdc, of);
            RECT d = { cd->rc.right - 1, cd->rc.top + (cd->rc.bottom - cd->rc.top) / 4, cd->rc.right, cd->rc.bottom - (cd->rc.bottom - cd->rc.top) / 4 };
            fill_rect(cd->hdc, d, col::border);   // the divider: where to drag
            return CDRF_SKIPDEFAULT;
        }
        if (cd->dwDrawStage == CDDS_POSTPAINT) {
            RECT r; GetClientRect(cd->hdr.hwndFrom, &r); r.top = r.bottom - 1;
            fill_rect(cd->hdc, r, col::divider);
        }
        return CDRF_DODEFAULT;
    }
    return DefSubclassProc(h, m, w, l);
}
// Scrollbars, open dropdown lists and the list's header follow the theme; everything else is drawn by Materia.
static BOOL CALLBACK theme_child(HWND c, LPARAM) {
    wchar_t cls[64] = L""; GetClassNameW(c, cls, 64);
    LONG st = GetWindowLongW(c, GWL_STYLE);
    const wchar_t* th = nullptr;
    if (!_wcsicmp(cls, WC_COMBOBOXW)) th = L"CFD";
    else if (!_wcsicmp(cls, L"Edit")) th = (st & ES_MULTILINE) ? L"Explorer" : L"CFD";
    else if (!_wcsicmp(cls, WC_LISTVIEWW) || !_wcsicmp(cls, L"ScrollBar")) th = L"Explorer";
    else return TRUE;
    allow_dark_window(c, g_dark);
    wstr name = wstr(L"DarkMode_") + th;
    SetWindowTheme(c, g_dark ? name.c_str() : nullptr, nullptr);
    if (!_wcsicmp(cls, WC_LISTVIEWW)) {
        ListView_SetBkColor(c, col::field);
        ListView_SetTextBkColor(c, col::field);
        ListView_SetTextColor(c, col::text);
        HWND hd = ListView_GetHeader(c);
        if (hd) { allow_dark_window(hd, g_dark); SetWindowTheme(hd, g_dark ? L"DarkMode_ItemsView" : nullptr, nullptr); }
        SetWindowSubclass(c, list_header_proc, 7, 0);
    }
    SendMessageW(c, WM_THEMECHANGED, 0, 0);
    return TRUE;
}
static void style_tips();
static void apply_theme(bool force) {
    bool dark = want_dark();
    if (dark == g_dark && !force && g_br_page) return;
    g_dark = dark;
    set_palette(g_dark);
    td_set_style(g_dark, g_text_pct / 100.0f);
    set_app_dark(g_dark);
    if (!g_main) return;
    allow_dark_window(g_main, g_dark);
    dark_title_bar(g_main, g_dark);
    EnumChildWindows(g_main, theme_child, 0);
    style_tips();
    RedrawWindow(g_main, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_FRAME);
}
// ---- tooltips: the app's palette and font, a 1 px border and small round corners (Windows 11), shown under the
// control after 0.5 s and gone after 6 s.
static LRESULT CALLBACK tip_frame(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    if (m == WM_NCPAINT && !high_contrast()) {
        HDC dc = GetWindowDC(h);
        RECT r; GetWindowRect(h, &r); OffsetRect(&r, -r.left, -r.top);
        HBRUSH b = CreateSolidBrush(col::border); FrameRect(dc, &r, b); DeleteObject(b);
        ReleaseDC(h, dc);
        return 0;
    }
    return DefSubclassProc(h, m, w, l);
}
static void style_tip(HWND t) {
    if (!t) return;
    SendMessageW(t, TTM_SETMAXTIPWIDTH, 0, S(320));
    SendMessageW(t, TTM_SETDELAYTIME, TTDT_INITIAL, 500);
    SendMessageW(t, TTM_SETDELAYTIME, TTDT_AUTOPOP, 6000);
    if (g_font) SendMessageW(t, WM_SETFONT, (WPARAM)g_font, FALSE);
    if (high_contrast()) { SetWindowTheme(t, nullptr, nullptr); return; }  // Windows' own tooltip
    SetWindowTheme(t, L"", L"");
    SendMessageW(t, TTM_SETTIPBKCOLOR, col::surface, 0);
    SendMessageW(t, TTM_SETTIPTEXTCOLOR, col::text, 0);
    RECT mg = { S(8), S(6), S(8), S(6) }; SendMessageW(t, TTM_SETMARGIN, 0, (LPARAM)&mg);
    int corner = 3; COLORREF line = col::border;                          // DWMWCP_ROUNDSMALL, DWMWA_BORDER_COLOR
    dwm_set(t, 33, &corner, sizeof(corner)); dwm_set(t, 34, &line, sizeof(line));
    SetWindowSubclass(t, tip_frame, 9, 0);
}
static void style_tips() {
    style_tip(g_tip);
    if (g_mods_list) style_tip(ListView_GetToolTips(g_mods_list));
}
// Puts the tip under its control (above it when there is no room), inside the window.
static void place_tip(HWND ctl) {
    if (!IsWindow(ctl)) return;
    RECT c, t, m; GetWindowRect(ctl, &c); GetWindowRect(g_tip, &t);
    GetClientRect(g_main, &m); MapWindowPoints(g_main, nullptr, (POINT*)&m, 2);
    int tw = t.right - t.left, th = t.bottom - t.top, x = c.left, y = c.bottom + S(4);
    if (y + th > m.bottom) y = c.top - S(4) - th;
    if (x + tw > m.right) x = m.right - tw;
    if (x < m.left) x = m.left;
    if (y < m.top) y = m.top;
    SetWindowPos(g_tip, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

// ---------------------------------------------------------------- drawing
// Shapes are drawn with GDI+ (anti-aliased), text with GDI (ClearType). Every paint goes to a memory bitmap first and
// is copied to the window in one step, so nothing flickers. Controls that Materia draws:
//   MateriaNav   the tab strip (TCM_GETITEMCOUNT, TCM_GETCURSEL, TCM_SETCURFOCUS like a tab control; tests use them)
//   MateriaSeg   segmented choice (Text size, Theme, the Settings sub-pages)
//   buttons      BS_OWNERDRAW: normal, primary (accent fill), danger (red), link, reset icon and the graphics-mode rows
//   dropdowns    the closed field (the open list is Windows' own, in the theme's colors)
//   cards        rounded panels behind the controls of a page, with their titles (Deco below)
static ULONG_PTR g_gdip;
static Gdiplus::Color gp_color(COLORREF c) { return Gdiplus::Color(255, GetRValue(c), GetGValue(c), GetBValue(c)); }
static void round_path(Gdiplus::GraphicsPath& p, float x, float y, float w, float h, float r) {
    float d = r * 2; if (d > w) d = w; if (d > h) d = h;
    if (d < 1) { p.AddRectangle(Gdiplus::RectF(x, y, w, h)); return; }
    p.AddArc(x, y, d, d, 180, 90); p.AddArc(x + w - d, y, d, d, 270, 90);
    p.AddArc(x + w - d, y + h - d, d, d, 0, 90); p.AddArc(x, y + h - d, d, d, 90, 90);
    p.CloseFigure();
}
struct Gfx {
    Gdiplus::Graphics g;
    explicit Gfx(HDC dc) : g(dc) { g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias); g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf); }
    void fill(const RECT& r, float rad, COLORREF c) {
        Gdiplus::GraphicsPath p; round_path(p, (float)r.left, (float)r.top, (float)(r.right - r.left), (float)(r.bottom - r.top), rad);
        Gdiplus::SolidBrush b(gp_color(c)); g.FillPath(&b, &p);
    }
    void frame(const RECT& r, float rad, COLORREF c, float w) {           // a line of width w inside r
        Gdiplus::GraphicsPath p; float in = w / 2;
        round_path(p, r.left + in, r.top + in, r.right - r.left - w, r.bottom - r.top - w, rad - in > 0 ? rad - in : 0);
        Gdiplus::Pen pen(gp_color(c), w); g.DrawPath(&pen, &p);
    }
    void line(float x1, float y1, float x2, float y2, COLORREF c, float w) {
        Gdiplus::Pen pen(gp_color(c), w); pen.SetStartCap(Gdiplus::LineCapRound); pen.SetEndCap(Gdiplus::LineCapRound);
        g.DrawLine(&pen, x1, y1, x2, y2);
    }
    void circle(float cx, float cy, float r, COLORREF c) { Gdiplus::SolidBrush b(gp_color(c)); g.FillEllipse(&b, cx - r, cy - r, 2 * r, 2 * r); }
    void ring(float cx, float cy, float r, COLORREF c, float w) { Gdiplus::Pen pen(gp_color(c), w); g.DrawEllipse(&pen, cx - r + w / 2, cy - r + w / 2, 2 * r - w, 2 * r - w); }
};
static float SF(float v) { return v * g_dpi / 96.0f; }
static void draw_text(HDC dc, const wchar_t* t, RECT r, HFONT f, COLORREF c, UINT flags) {
    HGDIOBJ of = SelectObject(dc, f);
    SetBkMode(dc, TRANSPARENT); SetTextColor(dc, c);
    DrawTextW(dc, t, -1, &r, flags | DT_NOPREFIX);
    SelectObject(dc, of);
}
static int text_width(HFONT f, const wchar_t* t) {
    HDC dc = GetDC(nullptr); HGDIOBJ of = SelectObject(dc, f);
    RECT r = {}; DrawTextW(dc, t, -1, &r, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, of); ReleaseDC(nullptr, dc);
    return r.right;
}
// A memory bitmap the size of a window's client area: draw into dc, then the destructor copies it to the window.
struct Buffered {
    HDC out, dc; HBITMAP bm; HGDIOBJ old; RECT rc;
    Buffered(HDC target, const RECT& r) : out(target), rc(r) {
        dc = CreateCompatibleDC(out); bm = CreateCompatibleBitmap(out, r.right - r.left > 0 ? r.right - r.left : 1, r.bottom - r.top > 0 ? r.bottom - r.top : 1);
        old = SelectObject(dc, bm); SetViewportOrgEx(dc, -r.left, -r.top, nullptr);
    }
    ~Buffered() {
        SetViewportOrgEx(dc, 0, 0, nullptr);
        BitBlt(out, rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top, dc, 0, 0, SRCCOPY);
        SelectObject(dc, old); DeleteObject(bm); DeleteDC(dc);
    }
};
// A line width that scales but never drops below v pixels.
static float hair(float v = 1) { float s = SF(v); return s < v ? v : s; }
static void focus_ring(Gfx& g, RECT r, float rad) { g.frame(r, rad, col::accent, hair(2)); }
static bool keyboard_cues(HWND h) { return !(SendMessageW(h, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS); }

// ---- the tab strip at the top: the open tab in the strong font over an accent bar, hover in a rounded fill
enum { TAB_SETUP, TAB_MODS, TAB_SETTINGS, TAB_TOOLS, TAB_OPTIONS, TAB_ABOUT, TAB_COUNT };
static const wchar_t* const TAB_NAMES[TAB_COUNT] = { L"Setup", L"Mods", L"Settings", L"Tools", L"Options", L"About" };
static int g_nav_sel = 0, g_nav_hot = -1, g_nav_paints = 0;
static const UINT NAV_PAINTS = WM_APP + 42;          // tests: how often the strip has painted (hover must not repaint it)
static const UINT NAV_DOT = WM_APP + 43;             // tests: 1 while the About tab has its dot (a newer Materia is out)
static bool g_about_dot = false;
// Tab i's rectangle. Measured once per font, scale and strip height (hover and paint only look them up).
static RECT nav_item(HWND h, int i) {
    static RECT r[TAB_COUNT]; static HFONT font; static int scale = -1, height = -1;
    RECT c; GetClientRect(h, &c);
    if (font != g_bold || scale != S(1000) || height != c.bottom) {
        font = g_bold; scale = S(1000); height = c.bottom;
        int x = S(12);
        for (int k = 0; k < TAB_COUNT; ++k) { int w = text_width(g_bold, TAB_NAMES[k]) + S(32); r[k] = { x, 0, x + w, c.bottom }; x += w; }
    }
    return i >= 0 && i < TAB_COUNT ? r[i] : RECT{};
}
static int nav_hit(HWND h, int x, int y) {
    for (int i = 0; i < TAB_COUNT; ++i) { RECT r = nav_item(h, i); POINT p = { x, y }; if (PtInRect(&r, p)) return i; }
    return -1;
}
static void nav_select(HWND h, int i, bool notify) {
    if (i < 0 || i >= TAB_COUNT) return;
    g_nav_sel = i;
    InvalidateRect(h, nullptr, FALSE);
    if (notify) { NMHDR n = { h, (UINT_PTR)GetDlgCtrlID(h), (UINT)TCN_SELCHANGE }; SendMessageW(GetParent(h), WM_NOTIFY, n.idFrom, (LPARAM)&n); }
}
static LRESULT CALLBACK nav_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case TCM_GETITEMCOUNT: return TAB_COUNT;
    case NAV_PAINTS: return g_nav_paints;
    case NAV_DOT: return g_about_dot;
    case TCM_GETCURSEL: return g_nav_sel;
    case TCM_SETCURSEL: { int was = g_nav_sel; nav_select(h, (int)w, false); return was; }
    case TCM_SETCURFOCUS: if ((int)w != g_nav_sel) nav_select(h, (int)w, true); return 0;
    case WM_GETDLGCODE: return DLGC_WANTARROWS;
    case WM_SETFOCUS: case WM_KILLFOCUS: InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_LBUTTONDOWN: { SetFocus(h); int i = nav_hit(h, (short)LOWORD(l), (short)HIWORD(l)); if (i >= 0 && i != g_nav_sel) nav_select(h, i, true); return 0; }
    case WM_KEYDOWN:
        if (w == VK_LEFT && g_nav_sel > 0) nav_select(h, g_nav_sel - 1, true);
        if (w == VK_RIGHT && g_nav_sel < TAB_COUNT - 1) nav_select(h, g_nav_sel + 1, true);
        return 0;
    case WM_MOUSEMOVE: {
        int i = nav_hit(h, (short)LOWORD(l), (short)HIWORD(l));
        if (i != g_nav_hot) { g_nav_hot = i; InvalidateRect(h, nullptr, FALSE); }   // repaint only when the hovered tab changes
        TRACKMOUSEEVENT te = { sizeof(te), TME_LEAVE, h, 0 }; TrackMouseEvent(&te);
        return 0;
    }
    case WM_MOUSELEAVE: if (g_nav_hot >= 0) { g_nav_hot = -1; InvalidateRect(h, nullptr, FALSE); } return 0;
    case WM_SETCURSOR: {
        POINT p; GetCursorPos(&p); ScreenToClient(h, &p);
        if (nav_hit(h, p.x, p.y) >= 0) { SetCursor(LoadCursor(nullptr, IDC_HAND)); return TRUE; }
        break;
    }
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC target = BeginPaint(h, &ps);
        RECT c; GetClientRect(h, &c);
        ++g_nav_paints;
        {
            Buffered b(target, c);
            FillRect(b.dc, &c, g_br_page);
            {
                Gfx g(b.dc);
                g.line(0, c.bottom - SF(0.5f), (float)c.right, c.bottom - SF(0.5f), col::divider, hair());
                for (int i = 0; i < TAB_COUNT; ++i) {
                    RECT r = nav_item(h, i);
                    if (i == g_nav_hot && i != g_nav_sel) { RECT in = { r.left + S(4), r.top + S(6), r.right - S(4), r.bottom - S(6) }; g.fill(in, SF(6), col::hover); }
                    if (i == g_nav_sel) { RECT bar = { r.left + S(14), r.bottom - S(3), r.right - S(14), r.bottom }; g.fill(bar, SF(1.5f), col::accent); }
                    if (i == TAB_ABOUT && g_about_dot) { RECT dot = { r.right - S(14), r.top + S(13), r.right - S(7), r.top + S(20) }; g.fill(dot, SF(3.5f), col::accent); }
                    if (i == g_nav_sel && GetFocus() == h && keyboard_cues(h)) { RECT f = { r.left + S(4), r.top + S(5), r.right - S(4), r.bottom - S(5) }; focus_ring(g, f, SF(6)); }
                }
            }
            for (int i = 0; i < TAB_COUNT; ++i)
                draw_text(b.dc, TAB_NAMES[i], nav_item(h, i), i == g_nav_sel ? g_bold : g_font, i == g_nav_sel ? col::text : col::muted,
                          DT_SINGLELINE | DT_CENTER | DT_VCENTER);
        }
        EndPaint(h, &ps);
        return 0;
    }
    }
    return DefWindowProcW(h, m, w, l);
}

// ---- cards and other shapes behind a page's controls, laid out with the same rules as the controls (Lay)
enum { DECO_CARD, DECO_DIVIDER, DECO_FIELD, DECO_ICON };
struct Deco { Lay l; int kind; wstr text; };
static std::vector<Deco> g_deco;
static SIZE g_virt;                              // the shown page's laid-out size in DU (at least its design size)
static RECT lay_rect(const Lay& l, SIZE base, SIZE now);
static RECT to_px(RECT r) { return { S(r.left), S(r.top), S(r.right), S(r.bottom) }; }
static void deco(HWND pg, int kind, int x, int y, int w, int h, const wchar_t* text = nullptr) {
    g_deco.push_back({ { nullptr, pg, { x, y, x + w, y + h }, g_ah, g_av, F_TEXT }, kind, text ? text : L"" });
}
static RECT deco_px(const Deco& d) { RECT r = lay_rect(d.l, g_page_base, g_virt); OffsetRect(&r, 0, -g_scroll); return to_px(r); }
// The color behind a control: a card's, a field's or the page's.
static COLORREF bg_behind(HWND c) {
    HWND pg = GetParent(c);
    RECT r; GetWindowRect(c, &r); MapWindowPoints(nullptr, pg, (POINT*)&r, 2);
    POINT mid = { (r.left + r.right) / 2, (r.top + r.bottom) / 2 };
    COLORREF bg = col::page;
    for (const Deco& d : g_deco) {
        if (d.l.parent != pg || (d.kind != DECO_CARD && d.kind != DECO_FIELD)) continue;
        RECT dr = deco_px(d);
        if (PtInRect(&dr, mid)) bg = d.kind == DECO_FIELD ? col::field : col::surface;   // fields sit on cards: the last one wins
    }
    return bg;
}
static void paint_decos(HWND pg, HDC dc) {
    Gfx g(dc);
    float one = hair();
    for (const Deco& d : g_deco) {
        if (d.l.parent != pg) continue;
        RECT r = deco_px(d);
        if (d.kind == DECO_CARD) { g.fill(r, SF(8), col::surface); g.frame(r, SF(8), col::divider, one); }
        if (d.kind == DECO_FIELD) { g.fill(r, SF(6), col::field); g.frame(r, SF(6), col::border, one); }
        if (d.kind == DECO_DIVIDER) g.line((float)r.left, r.top + one / 2, (float)r.right, r.top + one / 2, col::divider, one);
    }
    g.g.Flush();
    for (const Deco& d : g_deco) {
        if (d.l.parent != pg) continue;
        RECT r = deco_px(d);
        if (d.kind == DECO_CARD && !d.text.empty()) {
            RECT t = { r.left + S(16), r.top + S(12), r.right - S(16), r.top + S(40) };
            draw_text(dc, d.text.c_str(), t, g_head, col::text, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
        }
        if (d.kind == DECO_ICON) {
            HICON ic = (HICON)LoadImageW(g_inst, MAKEINTRESOURCEW(1), IMAGE_ICON, r.right - r.left, r.bottom - r.top, LR_DEFAULTCOLOR);
            if (ic) { DrawIconEx(dc, r.left, r.top, ic, r.right - r.left, r.bottom - r.top, 0, nullptr, DI_NORMAL); DestroyIcon(ic); }
        }
    }
}

// ---- buttons (BS_OWNERDRAW). The kind is a window property; hover is tracked by btn_subclass.
enum { BK_NORMAL, BK_PRIMARY, BK_DANGER, BK_LINK, BK_RESET, BK_ROW };
static int btn_kind(HWND b) { return (int)(INT_PTR)GetPropW(b, L"MateriaKind") - 1; }
static bool btn_hot(HWND b) { return GetPropW(b, L"MateriaHot") != nullptr; }
// The mode Materia recommends: DX11 + Luma, the only real upscaling (DLSS, FSR or XeSS replace TAA, game motion vectors),
// plus frame generation and HDR. DX12 has DLAA (and DLSS 5) through RenoDX.
static const int BEST_STACK = ST_DX11;
// The footer status: wraps to two lines at most, centered vertically beside the Apply buttons.
static void draw_status(const DRAWITEMSTRUCT* di) {
    RECT rc = di->rcItem;
    Buffered buf(di->hDC, rc);
    FillRect(buf.dc, &rc, brush_for(bg_behind(di->hwndItem)));
    wchar_t text[512] = L""; GetWindowTextW(di->hwndItem, text, 512);
    HGDIOBJ of = SelectObject(buf.dc, g_font);
    SetBkMode(buf.dc, TRANSPARENT); SetTextColor(buf.dc, col::muted);
    RECT m = rc; DrawTextW(buf.dc, text, -1, &m, DT_WORDBREAK | DT_NOPREFIX | DT_CALCRECT);
    RECT r = rc; int h = m.bottom - m.top;
    if (h < rc.bottom - rc.top) r.top += (rc.bottom - rc.top - h) / 2;
    DrawTextW(buf.dc, text, -1, &r, DT_WORDBREAK | DT_NOPREFIX | DT_END_ELLIPSIS | DT_EDITCONTROL);
    SelectObject(buf.dc, of);
    if (g_busy) {                                                         // a bar that keeps moving while work runs
        RECT bar = { rc.left, rc.bottom - S(3), rc.left + S(240), rc.bottom };
        int w = bar.right - bar.left, seg = w / 3, x = (int)(GetTickCount64() / 4 % 400) * (w + seg) / 400 - seg;
        RECT on = { std::max(bar.left, bar.left + x), bar.top, std::min(bar.right, bar.left + x + seg), bar.bottom };
        fill_rect(buf.dc, bar, col::divider); fill_rect(buf.dc, on, col::accent);
    }
}
static void draw_button(const DRAWITEMSTRUCT* di) {
    HWND b = di->hwndItem;
    int kind = btn_kind(b);
    if (kind < 0) return;
    RECT rc = di->rcItem;
    bool dis = (di->itemState & ODS_DISABLED) != 0, down = (di->itemState & ODS_SELECTED) != 0, hot = btn_hot(b) && !dis;
    bool focus = (di->itemState & ODS_FOCUS) && !(di->itemState & ODS_NOFOCUSRECT);
    wchar_t text[256] = L""; GetWindowTextW(b, text, 256);
    Buffered buf(di->hDC, rc);
    HDC dc = buf.dc;
    COLORREF bg = bg_behind(b);
    FillRect(dc, &rc, brush_for(bg));
    float one = hair(), rad = SF(6);
    if (kind == BK_LINK) {
        HFONT f = (hot || focus) ? g_link : g_font;
        draw_text(dc, text, rc, f, dis ? col::disabled : col::accent, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
        return;
    }
    if (kind == BK_RESET) {                                             // a small round button: an accent arrow turning back (undo)
        Gfx g(dc);
        if (hot || down) g.fill(rc, (rc.bottom - rc.top) / 2.0f, down ? col::pressed : col::hover);
        float cx = (rc.left + rc.right) / 2.0f, cy = (rc.top + rc.bottom) / 2.0f, r = SF(6.5f), w = SF(1.75f) < 1.3f ? 1.3f : SF(1.75f);
        COLORREF ink = dis ? col::disabled : col::accent;
        const float a0 = 250, sweep = 290;                              // open at the top left; the head ends the arc at the top
        Gdiplus::Pen pen(gp_color(ink), w); pen.SetStartCap(Gdiplus::LineCapFlat); pen.SetEndCap(Gdiplus::LineCapRound);
        g.g.DrawArc(&pen, cx - r, cy - r, 2 * r, 2 * r, a0 + 8, sweep);
        float t = a0 * 3.14159265f / 180, px = cx + r * cosf(t), py = cy + r * sinf(t);
        float dx = sinf(t), dy = -cosf(t), nx = cosf(t), ny = sinf(t);  // dx,dy: along the arc, against the clock (where it points)
        float h = SF(4.6f);
        Gdiplus::PointF tri[3] = { { px + dx * h * 0.75f, py + dy * h * 0.75f },
                                   { px - dx * h * 0.35f + nx * h * 0.8f, py - dy * h * 0.35f + ny * h * 0.8f },
                                   { px - dx * h * 0.35f - nx * h * 0.8f, py - dy * h * 0.35f - ny * h * 0.8f } };
        Gdiplus::SolidBrush br(gp_color(ink)); g.g.FillPolygon(&br, tri, 3);
        if (focus) focus_ring(g, rc, (rc.bottom - rc.top) / 2.0f);
        return;
    }
    if (kind == BK_ROW) {                                               // a graphics mode: radio, title, tag, description
        bool sel = GetPropW(b, L"MateriaSel") != nullptr;
        int s = GetDlgCtrlID(b) - 200;                                  // ID_RADIO0
        {
            Gfx g(dc);
            if (sel || hot) g.fill(rc, SF(6), sel ? col::selected : col::hover);
            if (sel) { RECT bar = { rc.left, rc.top + S(12), rc.left + S(3), rc.bottom - S(12) }; g.fill(bar, SF(1.5f), col::accent); }
            float cx = rc.left + SF(22), cy = rc.top + SF(18);
            if (sel) { g.ring(cx, cy, SF(9), col::accent, SF(2)); g.circle(cx, cy, SF(4.5f), col::accent); }
            else g.ring(cx, cy, SF(9), dis ? col::disabled : col::muted, SF(1.5f));
            if (focus) focus_ring(g, rc, SF(6));
        }
        RECT t = { rc.left + S(42), rc.top + S(7), rc.right - S(12), rc.top + S(29) };
        int tw = text_width(g_bold, text);
        draw_text(dc, text, t, g_bold, dis ? col::disabled : col::text, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
        int tx = t.left + tw + S(10);
        if (s == BEST_STACK) {                                      // "Recommended" pill after the title
            int pw = text_width(g_small, L"Recommended") + S(16);
            RECT p = { tx, t.top + S(1), tx + pw, t.bottom - S(1) };
            if (p.right <= t.right) {
                { Gfx g(dc); g.fill(p, (p.bottom - p.top) / 2.0f, col::accent_fill); }
                draw_text(dc, L"Recommended", p, g_small, col::on_accent, DT_SINGLELINE | DT_CENTER | DT_VCENTER);
                tx = p.right + S(10);
            }
        }
        if (s >= 0 && s < ST_COUNT && !g_mode_tag[s].empty()) {   // whether its mods are installed
            RECT p = { tx, t.top, t.right, t.bottom };
            draw_text(dc, g_mode_tag[s].c_str(), p, g_small, dis ? col::disabled : tone_color(g_mode_tag_tone[s]), DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
        }
        RECT d = { rc.left + S(42), rc.top + S(29), rc.right - S(12), rc.bottom - S(3) };   // 22: a whole line, letter tails too
        draw_text(dc, s >= 0 && s < ST_COUNT ? STACKS[s].desc : L"", d, g_font, col::muted, DT_SINGLELINE | DT_END_ELLIPSIS);
        return;
    }
    COLORREF fill = bg, line = col::border, ink = col::text;
    if (kind == BK_PRIMARY) { fill = dis ? col::hover : down ? col::accent_fill : hot ? col::accent_hot : col::accent_fill; line = fill; ink = dis ? col::disabled : col::on_accent; }
    else {
        fill = down ? col::pressed : hot ? col::hover : bg;
        if (kind == BK_DANGER) { line = dis ? col::divider : col::bad; ink = dis ? col::disabled : col::bad; }
        else { line = dis ? col::divider : hot ? col::muted : col::border; ink = dis ? col::disabled : col::text; }
    }
    {
        Gfx g(dc);
        g.fill(rc, rad, fill);
        if (focus) focus_ring(g, rc, rad); else g.frame(rc, rad, line, one);
    }
    RECT t = rc; InflateRect(&t, -S(8), 0);
    draw_text(dc, text, t, g_font, ink, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_END_ELLIPSIS);
}
static void radio_step(HWND b, int dir);
static void draw_combo_row(const DRAWITEMSTRUCT* di);
static void draw_item(const DRAWITEMSTRUCT* di) { if (di->CtlType == ODT_STATIC) draw_status(di); else if (di->CtlType == ODT_COMBOBOX) draw_combo_row(di); else draw_button(di); }
static LRESULT CALLBACK btn_subclass(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    switch (m) {
    case WM_MOUSEMOVE:
        if (!btn_hot(h)) {
            SetPropW(h, L"MateriaHot", (HANDLE)1); InvalidateRect(h, nullptr, FALSE);
            TRACKMOUSEEVENT te = { sizeof(te), TME_LEAVE, h, 0 }; TrackMouseEvent(&te);
        }
        break;
    case WM_MOUSELEAVE: RemovePropW(h, L"MateriaHot"); InvalidateRect(h, nullptr, FALSE); break;
    case WM_LBUTTONDBLCLK: m = WM_LBUTTONDOWN; break;                    // a quick second click is a click, not lost
    case WM_SETCURSOR: if (btn_kind(h) == BK_LINK) { SetCursor(LoadCursor(nullptr, IDC_HAND)); return TRUE; } break;
    case WM_ERASEBKGND: return 1;
    case WM_GETDLGCODE: if (btn_kind(h) == BK_ROW) return DefSubclassProc(h, m, w, l) | DLGC_WANTARROWS; break;
    case WM_KEYDOWN: if (btn_kind(h) == BK_ROW && (w == VK_UP || w == VK_DOWN)) { radio_step(h, w == VK_UP ? -1 : 1); return 0; } break;
    case WM_NCDESTROY: RemovePropW(h, L"MateriaKind"); RemovePropW(h, L"MateriaHot"); RemovePropW(h, L"MateriaSel"); break;
    }
    return DefSubclassProc(h, m, w, l);
}

// ---- dropdowns: Materia draws the closed field (text, "(preset)" muted, chevron) and the open list's rows; Windows does the rest.
static const DWORD COMBO_STYLE = CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS | WS_TABSTOP | WS_VSCROLL;
static const wchar_t PRESET_MARK[] = L"  (preset)";
// "Text  (preset)" from 'x' on: the mark muted, left out where there's no room for it.
static void draw_choice(HDC dc, const wchar_t* text, RECT r, HFONT f, bool dis) {
    wstr s = text, mark = PRESET_MARK;
    bool pre = s.size() > mark.size() && s.compare(s.size() - mark.size(), mark.size(), mark) == 0;
    if (pre) s.resize(s.size() - mark.size());
    draw_text(dc, s.c_str(), r, f, dis ? col::disabled : col::text, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    if (!pre) return;
    r.left += text_width(f, s.c_str()) + S(6);
    if (r.right - r.left > S(40)) draw_text(dc, L"(preset)", r, f, dis ? col::disabled : col::muted, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
}
// One row of the open list, its text inset like the closed field's (Windows starts it at the very edge).
static void draw_combo_row(const DRAWITEMSTRUCT* di) {
    if (di->itemState & ODS_COMBOBOXEDIT) return;                          // the closed field: combo_subclass paints it
    bool sel = (di->itemState & ODS_SELECTED) != 0;
    fill_rect(di->hDC, di->rcItem, sel ? col::selected : col::field);
    wchar_t t[256] = L"";
    if ((int)di->itemID < 0 || SendMessageW(di->hwndItem, CB_GETLBTEXTLEN, di->itemID, 0) >= 255) return;
    SendMessageW(di->hwndItem, CB_GETLBTEXT, di->itemID, (LPARAM)t);
    if ((int)di->itemID == (int)SendMessageW(di->hwndItem, CB_GETCURSEL, 0, 0)) {   // the current choice: an accent bar
        RECT bar = { di->rcItem.left + S(3), di->rcItem.top + S(7), di->rcItem.left + S(6), di->rcItem.bottom - S(7) };
        fill_rect(di->hDC, bar, col::accent);
    }
    RECT r = di->rcItem; r.left += S(12); r.right -= S(10);
    draw_choice(di->hDC, t, r, (HFONT)SendMessageW(di->hwndItem, WM_GETFONT, 0, 0), false);
}
static LRESULT CALLBACK combo_subclass(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC target = BeginPaint(h, &ps);
        RECT c; GetClientRect(h, &c);
        {
            Buffered b(target, c);
            bool dis = !IsWindowEnabled(h), focus = GetFocus() == h, hot = GetPropW(h, L"MateriaHot") != nullptr && !dis;
            bool open = SendMessageW(h, CB_GETDROPPEDSTATE, 0, 0) != 0;
            FillRect(b.dc, &c, brush_for(bg_behind(h)));
            wchar_t t[256] = L"";
            int i = (int)SendMessageW(h, CB_GETCURSEL, 0, 0);
            if (i >= 0 && SendMessageW(h, CB_GETLBTEXTLEN, i, 0) < 255) SendMessageW(h, CB_GETLBTEXT, i, (LPARAM)t);
            float one = hair();
            {
                Gfx g(b.dc);
                g.fill(c, SF(6), dis ? col::surface : hot || open ? col::hover : col::field);
                if (focus && keyboard_cues(h)) focus_ring(g, c, SF(6)); else g.frame(c, SF(6), dis ? col::divider : open ? col::accent : col::border, one);
                float cx = c.right - SF(18), cy = (c.top + c.bottom) / 2.0f, s = SF(4);
                g.line(cx - s, cy - s / 2, cx, cy + s / 2, dis ? col::disabled : col::muted, SF(1.5f));
                g.line(cx, cy + s / 2, cx + s, cy - s / 2, dis ? col::disabled : col::muted, SF(1.5f));
            }
            RECT tr = { c.left + S(12), c.top, c.right - S(34), c.bottom };
            draw_choice(b.dc, t, tr, (HFONT)SendMessageW(h, WM_GETFONT, 0, 0), dis);
        }
        EndPaint(h, &ps);
        return 0;
    }
    case WM_MOUSEMOVE:
        if (!GetPropW(h, L"MateriaHot")) {
            SetPropW(h, L"MateriaHot", (HANDLE)1); InvalidateRect(h, nullptr, FALSE);
            TRACKMOUSEEVENT te = { sizeof(te), TME_LEAVE, h, 0 }; TrackMouseEvent(&te);
        }
        break;
    case WM_MOUSELEAVE: RemovePropW(h, L"MateriaHot"); InvalidateRect(h, nullptr, FALSE); break;
    case WM_NCDESTROY: RemovePropW(h, L"MateriaHot"); break;
    case WM_SETFOCUS: case WM_KILLFOCUS: case WM_ENABLE: case CB_SETCURSEL: case WM_KEYDOWN: case WM_KEYUP: case WM_CHAR:
    case WM_LBUTTONDOWN: case WM_LBUTTONUP: case CB_SHOWDROPDOWN: case WM_CAPTURECHANGED: {
        LRESULT r = DefSubclassProc(h, m, w, l);                           // Windows may draw the field itself here
        InvalidateRect(h, nullptr, FALSE);
        return r;
    }
    }
    return DefSubclassProc(h, m, w, l);
}
// The render scale slider: a rounded track, accent up to the thumb, a round thumb.
// A slider's round thumb: 20 px, a little larger under the pointer.
static void draw_thumb(Gfx& g, float x, float y, bool hot, bool dis) {
    float r = SF(hot ? 10.5f : 10);
    g.circle(x, y, r, dis ? col::divider : col::border);
    g.circle(x, y, r - hair(1), col::surface);
    g.circle(x, y, SF(hot ? 6.5f : 6), dis ? col::disabled : hot ? col::accent_hot : col::accent);
}
static LRESULT slider_draw(NMCUSTOMDRAW* cd) {
    if (cd->dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
    if (cd->dwDrawStage != CDDS_ITEMPREPAINT) return CDRF_DODEFAULT;
    HWND h = cd->hdr.hwndFrom;
    bool dis = !IsWindowEnabled(h);
    if (cd->dwItemSpec == TBCD_TICS) return CDRF_SKIPDEFAULT;
    RECT th; SendMessageW(h, TBM_GETTHUMBRECT, 0, (LPARAM)&th);
    RECT c; GetClientRect(h, &c);
    float mid = (th.left + th.right) / 2.0f, cy = c.bottom / 2.0f;          // centered in its row (Windows puts its own higher)
    Gfx g(cd->hdc);
    if (cd->dwItemSpec == TBCD_CHANNEL) {
        FillRect(cd->hdc, &c, brush_for(bg_behind(h)));
        RECT ch = cd->rc; float w = SF(4);
        g.line(ch.left + w, cy, ch.right - w, cy, dis ? col::divider : col::border, w);
        if (!dis) g.line(ch.left + w, cy, mid, cy, col::accent, w);
        return CDRF_SKIPDEFAULT;
    }
    if (cd->dwItemSpec == TBCD_THUMB) {
        draw_thumb(g, mid, cy, false, dis);
        if (GetFocus() == h && keyboard_cues(h)) g.ring(mid, cy, SF(13), col::accent, SF(1.5f));
        return CDRF_SKIPDEFAULT;
    }
    return CDRF_DODEFAULT;
}
// Text colors and backgrounds of statics, read-only edits, edits and the open dropdown lists.
static LRESULT ctl_colors(UINT m, HDC dc, HWND ctl, COLORREF ink) {
    bool edit = m == WM_CTLCOLOREDIT || ctl == g_report_edit;          // the report is the only read-only edit
    COLORREF bg = m == WM_CTLCOLORLISTBOX || edit ? col::field : bg_behind(ctl);
    SetTextColor(dc, !IsWindowEnabled(ctl) || GetPropW(ctl, L"MateriaOff") ? col::disabled : ink);
    SetBkColor(dc, bg);
    if (!edit && m != WM_CTLCOLORLISTBOX) SetBkMode(dc, TRANSPARENT);
    return (LRESULT)brush_for(bg);
}
// ---------------------------------------------------------------- in-game options (ff7remakedevice.sav)
// Documents\My Games\FINAL FANTASY VII REMAKE\<Steam|Epic>\<id>\ff7remakedevice.sav: 1056 bytes, "COSD" blocks at
// 0x10 and 0x400, no checksum. Offsets mapped from two samples (docs/ingame-settings-sav.md). The first write keeps
// the original as ff7remakedevice.sav.ff7r-backup. Fields not mapped yet (Dynamic Range, Brightness...) are untouched.
static int set_game_options(wstr& notes) {
    wstr base = full_path(g_docs_cfg + L"..\\..\\..\\");
    DEVMODEW dm = {}; dm.dmSize = sizeof(dm);
    unsigned w = 0, hgt = 0;
    if (EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &dm)) { w = dm.dmPelsWidth; hgt = dm.dmPelsHeight; }
    int done = 0, bad = 0;
    for (const wchar_t* store : { L"Steam\\", L"Epic\\" })
        for (const wstr& id : list_dir(base + store, L"*", true)) {
            wstr f = base + store + id + L"\\ff7remakedevice.sav";
            str d;
            if (!is_file(f) || !read_file(f, d)) continue;
            if (d.size() != 1056 || d.compare(0x10, 4, "COSD") || d.compare(0x400, 4, "COSD")) { ++bad; continue; }
            str o = d;
            d[0x264] = 10;                                   // Characters Displayed 10
            d[0x265] = 1;                                    // Display Mode: Borderless Full Screen
            if (w >= 640 && hgt >= 480 && w <= 0xFFFF && hgt <= 0xFFFF) {
                d[0x266] = (char)(w & 0xFF); d[0x267] = (char)(w >> 8);
                d[0x268] = (char)(hgt & 0xFF); d[0x269] = (char)(hgt >> 8);
            }
            d[0x26B] = 0;                                    // Texture Resolution High
            d[0x26C] = 0;                                    // Shadow Resolution High
            d[0x26D] = 3;                                    // Framerate 120 (0..3 = 30/60/90/120)
            if (d == o) { ++done; continue; }
            wstr bak = f + L".ff7r-backup";
            if (!is_file(bak) && !CopyFileW(f.c_str(), bak.c_str(), TRUE)) { ++bad; continue; }   // never without a way back
            if (write_swapped(f, d)) ++done; else ++bad;
        }
    if (done) say_quiet(notes, L"In-game options set.");
    else if (bad) say(notes, L"The game's options file looks different than expected, so the in-game options weren't changed.");
    else say(notes, L"Start the game once, then Apply again to set the in-game options.");
    return done;
}
// ---------------------------------------------------------------- apply
// The loader's safe-mode note after a game update (ff7r_loader.cpp, patch guard): next to its log.
static std::vector<wstr> loader_state_files() {
    return { g_game + L"ff7r_loader.state", with_slash(known_folder(FOLDERID_LocalAppData)) + L"FF7R Loader\\ff7r_loader.state" };
}
static bool sync_mods(int stack, bool vanilla, bool undo_all, wstr& err, wstr& notes);
static void mode_notes(wstr& notes);
static void luma_settings(wstr& notes);
static void drop_own_luma_toml();
static void renodx_settings(wstr& notes);
static bool apply_all(wstr& summary) {
    wstr err, notes;
    g_denied = false;
    if (game_running()) { summary = L"Close the game first: its files can't be changed while it runs."; return false; }
    if (!is_file(g_game + L"ff7remake_.exe")) { summary = L"ff7remake_.exe not found in " + g_game; return false; }
    // validate before touching anything
    { str tmp; for (int m : { M_DX11, M_DX12, M_OFF }) if (!collect(T_RUN, m, tmp, err, false)) { summary = err; return false; } }
    if (!sync_mods(g_stack, false, false, err, notes)) { summary = err; return false; }
    luma_settings(notes);
    renodx_settings(notes);
    ini_set(L"Configurator", L"Vanilla", L"0");
    mode_notes(notes);
    if (!write_loader_ini(err)) { summary = err; return false; }
    if (!write_cvar_file(L"ff7_cvars_dx11.txt", M_DX11, L"the DX11 + Luma mode", err, notes)) { summary = err; return false; }
    bool ld = g_stack == ST_LUMA12;                                      // the loader has one settings file for DX12
    if (!write_cvar_file(L"ff7_cvars_dx12.txt", ld ? M_LUMA12 : M_DX12, ld ? L"the DX12 + Luma mode" : L"the DX12 modes", err, notes)) { summary = err; return false; }
    if (!write_cvar_file(L"ff7_cvars.txt", M_OFF, L"the game-default mode", err, notes)) { summary = err; return false; }
    ensure_user_file();
    if (!write_engine_ini(err, notes)) { summary = err; return false; }
    { int gm = opt_index(L"GameMenu"); if (gm >= 0 && g_sel[gm] == 1) set_game_options(notes); }
    str startup; wstr e2;
    collect(T_START, STACK_MASK[g_stack], startup, e2, false);
    int lf = opt_index(L"LooseFiles");
    if (lf >= 0 && g_sel[lf] == 1 && !startup.empty()) say(notes, L"Engine.ini support is off, so the Engine.ini settings won't apply.");
    unsigned rw, rh; render_size(g_stack, rw, rh);
    if (rw > 4096 || rh > 4096)
        say(notes, fmt(L"The render size (about %ux%u) is above the 4096 px limit, which breaks shadows. Pick DLSS or a lower render resolution.", rw, rh));
    if (is_file(g_game + L"ff7_cvars_test.txt")) say(notes, L"The anti-placebo test is still on (Tools), so only the test settings apply.");
    g_sys.loader = installed_loader();
    if (g_sys.loader.empty()) say(notes, L"FF7R Loader (xinput1_3.dll) isn't in the game folder, so none of this applies yet.");
    else if (g_sys.loader == L"other") say(notes, L"The xinput1_3.dll in the game folder belongs to another mod, not FF7R Loader.");
    if (ffviihook_present()) say(notes, L"FFVIIHook (xinput1_3.dll) is still in the game folder. Remove it: FF7R Loader replaces it.");
    if (is_file(g_game + L"dwmapi.dll") || is_dir(g_game + L"ue4ss")) say(notes, L"UE4SS (dwmapi.dll, ue4ss folder) isn't needed with FF7R Loader. You can remove it.");
    bool retry = false;                                                  // safe mode after a game update: Apply is "try again"
    for (const wstr& f : loader_state_files()) { str st; if (read_file(f, st) && st.find("phase=ok") == str::npos) retry = DeleteFileW(f.c_str()) || retry; }
    if (retry) say(notes, L"The loader tries its features again at the next game start.");
    summary = fmt(L"Saved for %ls.", STACKS[g_stack].label) + notes;
    return true;
}

// ---------------------------------------------------------------- launch and tools
static wstr epic_launch_url() {
    wstr dir = with_slash(known_folder(FOLDERID_ProgramData)) + L"Epic\\EpicGamesLauncher\\Data\\Manifests\\";
    wstr root = g_root;
    while (!root.empty() && root.back() == L'\\') root.pop_back();
    for (const wstr& f : list_dir(dir, L"*.item", false)) {
        str d;
        if (!read_file(dir + f, d)) continue;
        wstr loc = widen(quoted_value(d, "InstallLocation"));
        for (auto& ch : loc) if (ch == L'/') ch = L'\\';
        while (!loc.empty() && loc.back() == L'\\') loc.pop_back();
        if (!ieq(loc, root)) continue;
        str ns = quoted_value(d, "CatalogNamespace"), id = quoted_value(d, "CatalogItemId"), app = quoted_value(d, "AppName");
        if (ns.empty() || id.empty() || app.empty()) continue;
        auto plain = [](const str& v) { for (unsigned char c : v) if (!isalnum(c) && !strchr("-_.", c)) return false; return true; };
        if (!plain(ns) || !plain(id) || !plain(app)) continue;                // ids are letters and digits: nothing else goes into the address
        return widen("com.epicgames.launcher://apps/" + ns + "%3A" + id + "%3A" + app + "?action=launch&silent=true");
    }
    return L"";
}
// Windows HDR on the primary display, through the documented DisplayConfig API.
// Windows 11 24H2 and later: "advanced color" can be on without HDR (SDR with Auto Color Management), so the old
// GET_ADVANCED_COLOR_INFO flag can't tell HDR apart. There, GET_ADVANCED_COLOR_INFO_2 reports the active color mode
// and SET_HDR_STATE switches HDR itself. Older Windows: GET/SET_ADVANCED_COLOR_STATE (advanced color = HDR there).
// MinGW's headers predate the 24H2 types, so they are declared here (wingdi.h, Windows SDK 10.0.26100).
namespace hdr24 {
enum { GET_INFO_2 = 15, SET_HDR_STATE = 16 };
struct Info2 { DISPLAYCONFIG_DEVICE_INFO_HEADER header; UINT32 flags; UINT32 colorEncoding; UINT32 bitsPerColorChannel; UINT32 activeColorMode; };
// flags: bit0 advancedColorSupported, bit1 advancedColorActive, bit3 limitedByPolicy, bit4 highDynamicRangeSupported,
// bit5 highDynamicRangeUserEnabled. activeColorMode: 0 SDR, 1 WCG, 2 HDR.
struct SetHdr { DISPLAYCONFIG_DEVICE_INFO_HEADER header; UINT32 enableHdr; };
}
// The display whose desktop sits at (0,0), or the only one.
static bool primary_target(DISPLAYCONFIG_PATH_INFO& out) {
    UINT32 np = 0, nm = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &np, &nm) != ERROR_SUCCESS) return false;
    std::vector<DISPLAYCONFIG_PATH_INFO> paths(np); std::vector<DISPLAYCONFIG_MODE_INFO> modes(nm);
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &np, paths.data(), &nm, modes.data(), nullptr) != ERROR_SUCCESS) return false;
    for (UINT32 i = 0; i < np; ++i) {
        UINT32 si = paths[i].sourceInfo.modeInfoIdx;
        bool primary = si < nm && modes[si].infoType == DISPLAYCONFIG_MODE_INFO_TYPE_SOURCE &&
                       modes[si].sourceMode.position.x == 0 && modes[si].sourceMode.position.y == 0;
        if (primary || np == 1) { out = paths[i]; return true; }
    }
    return false;
}
// 1 = HDR on, 0 = off, -1 = the display can't do HDR or Windows didn't answer.
static int windows_hdr_state(const DISPLAYCONFIG_PATH_INFO& p, bool* new_api = nullptr) {
    hdr24::Info2 i2 = {};
    i2.header.type = (DISPLAYCONFIG_DEVICE_INFO_TYPE)hdr24::GET_INFO_2; i2.header.size = sizeof(i2);
    i2.header.adapterId = p.targetInfo.adapterId; i2.header.id = p.targetInfo.id;
    if (DisplayConfigGetDeviceInfo(&i2.header) == ERROR_SUCCESS) {
        if (new_api) *new_api = true;
        if (!(i2.flags & 0x10)) return -1;                                  // no HDR on this display
        return i2.activeColorMode == 2 ? 1 : 0;
    }
    if (new_api) *new_api = false;
    DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO ci = {};
    ci.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_ADVANCED_COLOR_INFO; ci.header.size = sizeof(ci);
    ci.header.adapterId = p.targetInfo.adapterId; ci.header.id = p.targetInfo.id;
    if (DisplayConfigGetDeviceInfo(&ci.header) != ERROR_SUCCESS || !ci.advancedColorSupported) return -1;
    return ci.advancedColorEnabled ? 1 : 0;
}
// Win+Alt+B: Windows' own HDR toggle (needs Xbox Game Bar, on by default). Last resort when the API call is refused.
static void press_win_alt_b() {
    INPUT in[6] = {};
    WORD keys[3] = { VK_LWIN, VK_MENU, 'B' };
    for (int i = 0; i < 3; ++i) { in[i].type = INPUT_KEYBOARD; in[i].ki.wVk = keys[i]; }
    for (int i = 0; i < 3; ++i) { in[3 + i].type = INPUT_KEYBOARD; in[3 + i].ki.wVk = keys[2 - i]; in[3 + i].ki.dwFlags = KEYEVENTF_KEYUP; }
    SendInput(6, in, sizeof(INPUT));
}
// Returns -1 when the display can't do HDR or it could not be switched, 0 when it already was in that state,
// 1 when it was switched now (checked by reading the state back).
static int set_windows_hdr(bool on) {
    DISPLAYCONFIG_PATH_INFO p = {};
    if (!primary_target(p)) return -1;
    bool new_api = false;
    int st = windows_hdr_state(p, &new_api);
    if (st < 0) return -1;
    if (st == (on ? 1 : 0)) return 0;
    if (new_api) {
        hdr24::SetHdr sh = {};
        sh.header.type = (DISPLAYCONFIG_DEVICE_INFO_TYPE)hdr24::SET_HDR_STATE; sh.header.size = sizeof(sh);
        sh.header.adapterId = p.targetInfo.adapterId; sh.header.id = p.targetInfo.id; sh.enableHdr = on ? 1 : 0;
        DisplayConfigSetDeviceInfo(&sh.header);
    } else {
        DISPLAYCONFIG_SET_ADVANCED_COLOR_STATE ac = {};
        ac.header.type = DISPLAYCONFIG_DEVICE_INFO_SET_ADVANCED_COLOR_STATE; ac.header.size = sizeof(ac);
        ac.header.adapterId = p.targetInfo.adapterId; ac.header.id = p.targetInfo.id; ac.enableAdvancedColor = on ? 1 : 0;
        DisplayConfigSetDeviceInfo(&ac.header);
    }
    for (int t = 0; t < 20; ++t) {                                          // the display takes a moment to switch
        Sleep(250);
        if (windows_hdr_state(p) == (on ? 1 : 0)) { Sleep(1000); return 1; }
    }
    press_win_alt_b();
    for (int t = 0; t < 20; ++t) {
        Sleep(250);
        if (windows_hdr_state(p) == (on ? 1 : 0)) { Sleep(1000); return 1; }
    }
    return -1;
}
static DWORD game_pid() {
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (s == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W pe; pe.dwSize = sizeof(pe);
    DWORD pid = 0;
    for (BOOL ok = Process32FirstW(s, &pe); ok; ok = Process32NextW(s, &pe))
        if (_wcsicmp(pe.szExeFile, L"ff7remake_.exe") == 0) { pid = pe.th32ProcessID; break; }
    CloseHandle(s);
    return pid;
}
// --hdr-restore: started (windowless) by launch_game when it turned Windows HDR on. Waits for the game to start
// (up to 5 minutes, for Steam updates and shader compiles), then for it to close, then turns Windows HDR off again.
static int hdr_restore_watch() {
    HANDLE mx = CreateMutexW(nullptr, TRUE, L"FF7RConfigurator.HDRRestore");
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;                       // one watcher is enough
    DWORD pid = 0;
    for (int t = 0; t < 150 && !(pid = game_pid()); ++t) Sleep(2000);
    for (int quiet = 0; pid && quiet < 3;) {                                   // the game sometimes restarts itself
        HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, pid);
        if (h) { WaitForSingleObject(h, INFINITE); CloseHandle(h); }
        else Sleep(2000);
        pid = 0;
        for (quiet = 0; quiet < 3 && !(pid = game_pid()); ++quiet) Sleep(1000);
    }
    set_windows_hdr(false);
    if (mx) { ReleaseMutex(mx); CloseHandle(mx); }
    return 0;
}
static const wchar_t* launch_flag(wstr& why);
static const wchar_t* mode_flag();
static wstr steam_option_conflict();
static void launch_game() {
    wstr hdr_note;
    int h = opt_index(L"HDR");
    if (h >= 0 && g_sel[h] == 1) {
        int r = set_windows_hdr(true);
        hdr_note = r == 1 ? L" Windows HDR is on until the game closes." : r == 0 ? L"" : wstr();
        if (r < 0 && td_message_box(g_main, L"Windows HDR could not be turned on.\n\nTurn it on yourself (Win+Alt+B, or Settings, System, Display, "
                                         L"Use HDR), then press OK to start the game. Without it, HDR mods look washed out.",
                                 APP_TITLE, MB_OKCANCEL | MB_ICONWARNING) != IDOK) { set_status(L"Launch canceled."); return; }
        if (r == 1) {                                                       // turn it off again when the game closes
            wchar_t self[MAX_PATH]; GetModuleFileNameW(nullptr, self, MAX_PATH);
            wstr cmd = L"\"" + wstr(self) + L"\" --hdr-restore";
            STARTUPINFOW si = { sizeof(si) }; PROCESS_INFORMATION pi = {};
            if (CreateProcessW(self, &cmd[0], nullptr, nullptr, FALSE, DETACHED_PROCESS | CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
                CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
            } else hdr_note = L" Windows HDR turned on (turn it off yourself after playing).";
        }
    }
    // The loader sets the renderer flag itself. The URL carries -dx11 only until a launch has proven the loader runs
    // (Steam asks to allow every URL argument). The exe takes the mode's flag for free; Epic URLs can't carry one.
    wstr why; const wchar_t* flag = launch_flag(why);
    wstr url, args;
    if (g_sys.store == L"Steam") url = *flag ? L"steam://run/1462040//" + wstr(flag) + L"/" : L"steam://rungameid/1462040";
    else if (g_sys.store == L"Epic Games Store") url = epic_launch_url();
    if (url.empty()) { url = g_root + L"ff7remake.exe"; args = mode_flag(); }
    else if (*flag && g_sys.store == L"Steam") hdr_note += L" Allow -dx11 in Steam once: later launches skip it.";
    wstr so = steam_option_conflict();
    if (!so.empty()) hdr_note += L" " + so;
    HINSTANCE r = ShellExecuteW(g_main, L"open", url.c_str(), args.empty() ? nullptr : args.c_str(), g_root.c_str(), SW_SHOWNORMAL);
    if ((INT_PTR)r > 32) { FILETIME now; GetSystemTimeAsFileTime(&now);             // checked on the next start: did the loader run?
                           ini_set(L"Configurator", L"LastLaunch", std::to_wstring(((unsigned long long)now.dwHighDateTime << 32) | now.dwLowDateTime)); }
    set_status((INT_PTR)r > 32 ? L"Starting the game through " + g_sys.store + L"..." + hdr_note : L"Could not start the game: " + url);
}
static wstr test_env(const wchar_t* name) {                               // switches only the tests set; unset = normal behavior
    wchar_t b[MAX_PATH] = L""; DWORD n = GetEnvironmentVariableW(name, b, MAX_PATH);
    return n && n < MAX_PATH ? wstr(b) : wstr();
}
static void open_path(const wstr& p) {
    wstr f = test_env(L"MATERIA_TEST_LINKS");                              // the address goes to that file instead of the browser
    if (!f.empty()) { str d; read_file(f, d); write_file(f, d + narrow(p) + "\n"); return; }
    ShellExecuteW(g_main, L"open", p.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}
// About, Send feedback: a new GitHub issue with Materia's and Windows' version filled in, and nothing else.
static wstr feedback_url() {
    str body = "**What happened, or what would you like?**\n\n\n**Steps to see it (for a bug)**\n\n\n---\nMateria " + narrow(APP_VERSION) +
               "\nWindows build " + std::to_string(win_build()) + "\n", enc;
    for (unsigned char c : body) { char b[4]; if (isalnum(c) || c == '-' || c == '.' || c == '_') enc += (char)c; else { snprintf(b, sizeof(b), "%%%02X", c); enc += b; } }
    return L"https://github.com/" APP_REPO L"/issues/new?body=" + widen(enc);
}
static void open_text(const wstr& p) { ShellExecuteW(g_main, L"open", system_file(L"notepad.exe").c_str(), (L"\"" + p + L"\"").c_str(), nullptr, SW_SHOWNORMAL); }

static const char* TEST_FILE =
    "; FF7R anti-placebo test. While this file exists the loader applies ONLY these lines, in every graphics mode.\r\n"
    "; Expected in game: the frame rate locks to 30 and the image turns clearly blurrier.\r\n"
    "; Without Luma you should also see strong color fringing and over-sharpened edges.\r\n"
    "; If you see that, settings reach the game. Turn the test off in Materia (Tools) or delete this file.\r\n"
    "t.MaxFPS 30\r\nr.DynamicRes.OperationMode 0\r\nr.ScreenPercentage 33\r\n"
    "r.SceneColorFringeQuality 1\r\nr.SceneColorFringe.Max -2\r\nr.Tonemapper.Sharpen 5\r\n";
static bool test_on() { return is_file(g_game + L"ff7_cvars_test.txt"); }
static void refresh_test_button() { if (g_test_btn) SetWindowTextW(g_test_btn, test_on() ? L"Stop anti-placebo test" : L"Start anti-placebo test"); }

static wstr log_path() {
    wstr a = g_game + L"ff7r_loader.log", b = with_slash(known_folder(FOLDERID_LocalAppData)) + L"FF7R Loader\\ff7r_loader.log";
    WIN32_FILE_ATTRIBUTE_DATA fa, fb;
    bool ha = GetFileAttributesExW(a.c_str(), GetFileExInfoStandard, &fa) != 0;
    bool hb = GetFileAttributesExW(b.c_str(), GetFileExInfoStandard, &fb) != 0;
    if (ha && hb) return CompareFileTime(&fa.ftLastWriteTime, &fb.ftLastWriteTime) >= 0 ? a : b;
    return hb ? b : a;
}
// True when Materia launched the game and the loader wrote no log afterwards (Windows didn't load version.dll).
static bool loader_missed() {
    unsigned long long t = wcstoull(ini_get(L"Configurator", L"LastLaunch", L"0").c_str(), nullptr, 10);
    wstr lv = installed_loader();
    if (!t || game_running() || lv.empty() || lv == L"other") return false;
    FILETIME now; GetSystemTimeAsFileTime(&now);
    if ((((unsigned long long)now.dwHighDateTime << 32) | now.dwLowDateTime) - t < 600000000ULL) return false;   // under a minute: still starting
    WIN32_FILE_ATTRIBUTE_DATA fa;
    if (!GetFileAttributesExW(log_path().c_str(), GetFileExInfoStandard, &fa)) return true;
    return (((unsigned long long)fa.ftLastWriteTime.dwHighDateTime << 32) | fa.ftLastWriteTime.dwLowDateTime) < t;
}
// What the last game start says about a game version Materia does not know ("" = nothing to tell). Read from the
// loader's "summary:" line; a log from another game build or loader than the ones in the game folder now is out of date.
static wstr loader_note() {
    str raw;
    if (!read_file(log_path(), raw)) return L"";
    size_t sp = raw.rfind("summary: build="), hp = raw.find("FF7R Loader v"), tp = raw.find("TimeDateStamp 0x");
    if (sp == str::npos || hp == str::npos || tp == str::npos) return L"";
    if (strtoul(raw.c_str() + tp + 16, nullptr, 16) != g_sys.tds) return L"";
    size_t ve = hp + 13; while (ve < raw.size() && (isdigit((unsigned char)raw[ve]) || raw[ve] == '.')) ++ve;
    if (widen(raw.substr(hp + 13, ve - hp - 13)) != installed_loader()) return L"";
    str sum = raw.substr(sp, raw.find('\n', sp) - sp);
    auto num = [&](const char* key) { size_t p = sum.find(key); return p == str::npos ? 0 : atoi(sum.c_str() + p + strlen(key)); };
    if (num(" safe=")) {
        bool kept = false; for (const wstr& f : loader_state_files()) kept = kept || is_file(f);
        return kept ? L"The game failed to start with the loader (game update?), so the loader's features are off. Check for updates (About) or Apply to retry."
                    : L"";
    }
    int off = num(" off=");
    if (sum.find("build=unlisted") == str::npos || off <= 0) return L"";
    return fmt(L"Materia doesn't know this game version (game update?): %d loader feature%ls off. Check for updates (About)%ls", off,
               off == 1 ? L" is" : L"s are", num(" held=") ? L", or try After a game update (Fixes)." : L".");
}
// Steam's own launch options for the game ("" = none): userdata\<id>\config\localconfig.vdf, newest account first.
static wstr steam_launch_options() {
    wchar_t sp[MAX_PATH] = L""; DWORD sz = sizeof(sp);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath", RRF_RT_REG_SZ, nullptr, sp, &sz) != ERROR_SUCCESS) return L"";
    wstr ud = wstr(sp); for (auto& ch : ud) if (ch == L'/') ch = L'\\';
    ud = with_slash(ud) + L"userdata\\";
    wstr best; FILETIME bt = {};
    for (const wstr& id : list_dir(ud, L"*", true)) {
        wstr f = ud + id + L"\\config\\localconfig.vdf"; WIN32_FILE_ATTRIBUTE_DATA fa;
        if (GetFileAttributesExW(f.c_str(), GetFileExInfoStandard, &fa) && (best.empty() || CompareFileTime(&fa.ftLastWriteTime, &bt) > 0)) { best = f; bt = fa.ftLastWriteTime; }
    }
    str v;
    if (best.empty() || !read_file(best, v)) return L"";
    for (size_t p = 0; (p = v.find("\"1462040\"", p)) != str::npos; ) {
        size_t b = p + 9;
        while (b < v.size() && (v[b] == ' ' || v[b] == '\t' || v[b] == '\r' || v[b] == '\n')) ++b;
        p += 9;
        if (b >= v.size() || v[b] != '{') continue;
        int depth = 0; size_t e = b;                                     // end of this app's block
        for (; e < v.size(); ++e) { if (v[e] == '"') { for (++e; e < v.size() && v[e] != '"'; ++e) if (v[e] == '\\') ++e; }
                                    else if (v[e] == '{') ++depth; else if (v[e] == '}' && --depth == 0) break; }
        size_t k = v.find("\"LaunchOptions\"", b);
        if (k != str::npos && k < e) return widen(quoted_value(v, "LaunchOptions", b));
    }
    return L"";
}
static bool has_flag(const wstr& opts, std::initializer_list<const wchar_t*> flags) {
    wstr o = L" " + opts + L" "; for (auto& ch : o) ch = towlower(ch);
    for (const wchar_t* f : flags) for (size_t p = 0; (p = o.find(f, p)) != wstr::npos; ++p)
        if (iswspace(o[p - 1]) && iswspace(o[p + wcslen(f)])) return true;
    return false;
}
static const wchar_t* mode_flag() { return g_stack == ST_DX11 ? L"-dx11" : g_stack == ST_OFF ? L"" : L"-dx12"; }
// A renderer flag in Steam's launch options that fights the chosen mode when the loader doesn't run ("" = fine).
static wstr steam_option_conflict() {
    if (g_sys.store != L"Steam" || !*mode_flag()) return L"";
    wstr o = steam_launch_options();
    bool dx11 = has_flag(o, { L"-dx11", L"-d3d11" }), dx12 = has_flag(o, { L"-dx12", L"-d3d12" });
    if (!wcscmp(mode_flag(), L"-dx11") ? !dx12 : !dx11) return L"";
    return wstr(L"Steam's launch options have ") + (dx12 ? L"-dx12" : L"-dx11") + L": clear them (Materia sets the mode).";
}
// True when the last game start ran this Materia's loader and the loader forced the renderer flag: then the
// launch URL needs no -dx11 (the loader replaces any flag before the engine reads it).
static bool loader_proven(wstr& why) {
    wstr lv = installed_loader(), mine = loader_version(g_self_dir + L"version.dll");
    if (lv.empty() || lv == L"other") { why = L"loader not installed"; return false; }
    if (!mine.empty() && mine != L"other" && mine != lv) { why = L"loader not installed yet (press Apply)"; return false; }
    str raw; wstr p = log_path(); WIN32_FILE_ATTRIBUTE_DATA fa;
    if (!read_file(p, raw) || !GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &fa)) { why = L"no loader log yet"; return false; }
    if (raw.find("FF7R Loader v" + narrow(lv) + " ") == str::npos) { why = L"loader updated since the last start"; return false; }
    if (raw.find("launch flag forced") == str::npos) { why = L"loader didn't set the flag at the last start"; return false; }
    unsigned long long t = wcstoull(ini_get(L"Configurator", L"LastLaunch", L"0").c_str(), nullptr, 10);
    unsigned long long w = ((unsigned long long)fa.ftLastWriteTime.dwHighDateTime << 32) | fa.ftLastWriteTime.dwLowDateTime;
    if (t && w < t) { why = L"the last launch didn't load the loader"; return false; }
    why = L"loader confirmed at the last start"; return true;
}
// Flag for the store URL. DX12 modes need none: without the loader the game starts in DX12 anyway.
static const wchar_t* launch_flag(wstr& why) {
    if (g_stack != ST_DX11) { why = L"not needed for this mode"; return L""; }
    if (!steam_option_conflict().empty()) { why = L"Steam's launch options conflict"; return L"-dx11"; }
    if (g_sys.store == L"Steam" && has_flag(steam_launch_options(), { L"-dx11", L"-d3d11" })) { why = L"already in Steam's launch options"; return L""; }
    return loader_proven(why) ? L"" : L"-dx11";
}
static wstr log_report() {
    str raw; wstr p = log_path();
    if (!read_file(p, raw))
        return L"No ff7r_loader.log yet. Start the game once with FF7R Loader installed; this box then shows what the loader did.";
    WIN32_FILE_ATTRIBUTE_DATA fa; SYSTEMTIME st = {}; FILETIME lt;
    if (GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &fa)) { FileTimeToLocalFileTime(&fa.ftLastWriteTime, &lt); FileTimeToSystemTime(&lt, &st); }
    wstr out = fmt(L"Last game start: %04d-%02d-%02d %02d:%02d\r\n", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute);
    static const char* keys[] = { "FF7R Loader v", "stack:", "mods:", "cpu:", "DevConsole ..", "ConsoleBlocksInput ..", "LooseFiles (",
                                  "KeepIniResolution ..", "MaxFPSIniPriority ..", "ExclusiveFullscreen ..", "console manager", "cvars:",
                                  "FOV ....", "WARNING", "note:", "FATAL", "MISMATCH", "[miss]", "exit-guard", "KeepIniResolution: ", "dev console:",
                                  "SAFE MODE", "patch guard", "summary:", "window:", "menu:", nullptr };
    int shown = 0;
    for (size_t pos = 0; pos < raw.size() && shown < 80;) {
        size_t e = raw.find('\n', pos); if (e == str::npos) e = raw.size();
        str l = raw.substr(pos, e - pos); pos = e + 1;
        while (!l.empty() && l.back() == '\r') l.pop_back();
        str body = (l.size() > 11 && l[0] == '[' && l[9] == ']') ? l.substr(11) : l;
        bool show = body.compare(0, 4, "sig ") == 0 && body.find("found  RVA") == str::npos;     // failed signatures only
        for (int k = 0; !show && keys[k]; ++k) show = body.find(keys[k]) != str::npos;
        if (show) { out += widen(body) + L"\r\n"; ++shown; }
    }
    return out;
}

static wstr compact_path(const wstr& p, UINT chars) {
    wchar_t buf[MAX_PATH * 2] = L"";
    return PathCompactPathExW(buf, p.c_str(), chars, 0) ? wstr(buf) : p;
}
static wstr sys_text() {
    wstr game = g_sys.build.empty() || g_sys.build.find(g_sys.store) == wstr::npos ? g_sys.store + L", " + g_sys.build : g_sys.build;
    return L"Game: " + game + L"\r\n" +
           L"Folder: " + compact_path(g_game, 64) + L"\r\n" +
           L"GPU: " + (g_sys.gpu.empty() ? wstr(L"not detected") : g_sys.gpu + fmt(L" (%llu GB)", (g_sys.vram_mb + 512) / 1024) +
                                                            (g_sys.nv_driver ? fmt(L", driver %d.%02d", g_sys.nv_driver / 100, g_sys.nv_driver % 100) : wstr())) + L"\r\n" +
           L"CPU: " + (g_sys.cpu.empty() ? wstr(L"unknown") : g_sys.cpu) + (g_sys.vcache ? L" (two cache dies: the X3D affinity fix applies)" : L"");
}

static wstr fix_ini() {
    for (const wchar_t* sub : { L"", L"scripts\\", L"plugins\\" }) { wstr p = g_game + sub + L"FF7RemakeFix.ini"; if (is_file(p)) return p; }
    return L"";
}
static wstr mods_text();
static wstr full_report() {
    return wstr(APP_TITLE) + L"\r\n" + sys_text() + L"\r\nSelected mode: " + STACKS[g_stack].label + L"\r\n\r\n" + mods_text() +
           L"\r\n" + log_report();
}
static bool copy_text(HWND owner, const wstr& t) {
    if (!OpenClipboard(owner)) return false;
    EmptyClipboard();
    bool ok = false;
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, (t.size() + 1) * sizeof(wchar_t));
    if (g) {
        void* p = GlobalLock(g);
        if (p) { memcpy(p, t.c_str(), (t.size() + 1) * sizeof(wchar_t)); GlobalUnlock(g); ok = SetClipboardData(CF_UNICODETEXT, g) != nullptr; }
        if (!ok) GlobalFree(g);
    }
    CloseClipboard();
    return ok;
}
// ---------------------------------------------------------------- uninstall and restore vanilla
static void delete_tree(const wstr& dir);
static wstr paks_dir();
// Mod files that Restore vanilla sets aside from the game folder, on top of the mode files (DX11_FILES, DX12_FILES,
// SHARED_FILES, NVIDIA_FILES): FFVIIHook, UE4SS, OptiScaler, ASI loaders and FF7RemakeFix, SCSKiller's recorder files,
// the DLSS 5 add-on's preset. The game's own files all start with "ff7remake" or sit in other folders; none match.
static const wchar_t* const MOD_EXTRA[] = {
    L"version.dll", L"xinput1_3.dll", L"FFVIIHook*", L"dwmapi.dll", L"ue4ss", L"UE4SS*", L"OptiScaler*", L"nvngx.dll",
    L"libxess*.dll", L"REMAKE.ini", L"scskiller*", L"*.scskiller-next.dll", L"steam_appid.txt", L"dsound.dll",
    L"winmm.dll", L"dinput8.dll", L"FF7RemakeFix*", L"*.asi", L"usefullscreen.txt", L"ReShade*", nullptr };
// What this app and the loader create in the game folder ("ff7r_*" never matches the game's ff7remake files).
static const wchar_t* const APP_FILES[] = { L"ff7r_*", L"ff7_*", L"FF7R Loader README.txt", nullptr };
// What Uninstall takes out: only the names they create. Another file called ff7_something is somebody's own.
static const wchar_t* const CVAR_FILES[] = { L"ff7_cvars.txt", L"ff7_cvars_dx11.txt", L"ff7_cvars_dx12.txt", L"ff7_cvars_user.txt", L"ff7_cvars_test.txt", nullptr };
static const wchar_t* const LOADER_FILES[] = { L"ff7r_loader.ini", L"ff7r_loader.log", L"ff7r_loader.state", L"ff7r_write_test.tmp", L"ff7r_bundled", L"FF7R Loader README.txt", nullptr };

static bool remove_entry(const wstr& p, int& n, wstr& failed) {
    if (!exists(p)) return true;
    if (is_dir(p)) delete_tree(p);
    else { SetFileAttributesW(p.c_str(), FILE_ATTRIBUTE_NORMAL); if (!DeleteFileW(p.c_str())) note_error(); }
    if (exists(p)) { failed += L"\n" + p; return false; }
    ++n;
    return true;
}

// ---------------------------------------------------------------- UI
static void refresh_enabled() {
    int mask = STACK_MASK[g_stack];
    for (int i = 0; i < OPT_COUNT; ++i) {
        bool on = applies(i, mask);
        if (g_combo[i]) EnableWindow(g_combo[i], on);
        // The label stays enabled: Windows draws a disabled static with a blurred emboss. It is dimmed in ctl_colors.
        if (g_label[i]) { SetPropW(g_label[i], L"MateriaOff", on ? nullptr : (HANDLE)1); InvalidateRect(g_label[i], nullptr, TRUE); }
    }
    int r = opt_index(L"Resolution");
    if (g_custom_res && r >= 0) EnableWindow(g_custom_res, g_sel[r] == nchoices(r) - 1);
    int o = opt_index(luma_mode(g_stack) ? L"Upscale" : L"ResScale");
    bool custom = o >= 0 && applies(o, mask) && g_sel[o] == nchoices(o) - 1;
    if (g_scale_edit) EnableWindow(g_scale_edit, custom);
    if (g_scale_bar) EnableWindow(g_scale_bar, custom);
}
// The help line at the bottom of each Settings page: the pointed-at setting, or the page's own note.
static int g_help_shown = -2;
static const wchar_t* const STACK_SHORT[ST_COUNT] = { L"DX11 + Luma", L"DX12 + Async", L"DX12, no mods", L"Game default", L"DX12 + Luma" };
static const wchar_t* page_note(int p) {
    if (p == P_IMAGE) return L"Bloom and Vignette also set Luma's and RenoDX's, and Materia's choice wins at each Apply. Sharpness and grain stay in their menus.";
    if (p == P_PERF) return L"Stutter: compile shaders with SCSKiller (Tools) before playing. In DX12, Async Shader Compile catches the rest. "
                            L"Don't run SCSKiller's recorder with Async: both use d3d12.dll.";
    return L"Point at a setting to see what it does. Grayed out: not used in this graphics mode.";
}
static void show_help(int i) {
    g_help_shown = i;
    for (int p = P_DISPLAY; p <= P_FIXES; ++p) {
        if (!g_help_pg[p]) continue;
        if (i < 0 || OPTS[i].page != p) { SetWindowTextW(g_help_pg[p], page_note(p)); continue; }
        wstr t = wstr(OPTS[i].label) + L": " + OPTS[i].help;
        if (OPTS[i].modes != M_ALL) {
            t += L" Used in: ";
            bool first = true;
            for (int s = 0; s < ST_COUNT; ++s) if (OPTS[i].modes & STACK_MASK[s]) { t += (first ? L"" : L", ") + wstr(STACK_SHORT[s]); first = false; }
            t += L".";
        }
        SetWindowTextW(g_help_pg[p], t.c_str());
    }
}
static void relayout();
static int g_shown = P_SETUP;                    // the page on screen
static int g_settings_page = P_DISPLAY;          // the Settings tab's sub-page
static int tab_page(int t) {
    static const int P[TAB_COUNT] = { P_SETUP, P_MODS, -1, P_TOOLS, P_OPTIONS, P_ABOUT };
    return t == TAB_SETTINGS ? g_settings_page : t >= 0 && t < TAB_COUNT ? P[t] : P_SETUP;
}
static wstr log_report();
static void seg_pick(HWND h, int i, bool notify);
static void select_page(int p) {
    if (g_tip) SendMessageW(g_tip, TTM_POP, 0, 0);                       // no tip left from the last page
    if (p >= P_DISPLAY && p <= P_FIXES) {
        g_settings_page = p;
        for (int q = P_DISPLAY; q <= P_FIXES; ++q) if (g_subnav[q]) seg_pick(g_subnav[q], p - P_DISPLAY, false);
    }
    g_shown = p;
    if (g_scroll) { g_scroll = 0; relayout(); }
    for (int i = 0; i < P_COUNT; ++i) if (g_pages[i]) ShowWindow(g_pages[i], i == p ? SW_SHOW : SW_HIDE);
    if (p >= P_DISPLAY && p <= P_FIXES) refresh_enabled();              // a mod installed or removed since may change what is Luma's
    if (p == P_TOOLS && g_report_edit) SetWindowTextW(g_report_edit, log_report().c_str());
    bool about = p == P_ABOUT;                                          // About has nothing to apply
    if (about && g_about_dot) { g_about_dot = false; InvalidateRect(g_nav, nullptr, FALSE); }   // seen
    for (HWND b : { g_apply_btn, g_play_btn }) if (b) ShowWindow(b, about ? SW_HIDE : SW_SHOW);
    show_help(-1);
}
static void select_tab(int t) {
    if (g_nav) nav_select(g_nav, t, false);
    select_page(tab_page(t));
}
// Opens a page by its Page number (what --tab passes, the same numbers as Materia 4.13) and selects its tab.
static void open_page(int p) {
    if (p < 0 || p >= P_COUNT) p = P_SETUP;
    int t = p >= P_DISPLAY && p <= P_FIXES ? TAB_SETTINGS : p == P_MODS ? TAB_MODS : p == P_TOOLS ? TAB_TOOLS
          : p == P_OPTIONS ? TAB_OPTIONS : p == P_ABOUT ? TAB_ABOUT : TAB_SETUP;
    if (g_nav) nav_select(g_nav, t, false);
    select_page(p);
}
static bool changed(int i);
static COLORREF tone_color(int tone);
static int option_at_control(HWND c) { for (int i = 0; i < OPT_COUNT; ++i) if (c && (g_label[i] == c || g_combo[i] == c)) return i; return -1; }
static int option_at_label(HWND c) { for (int i = 0; i < OPT_COUNT; ++i) if (c && g_label[i] == c) return i; return -1; }
static void paint_scroll_thumb(HWND pg, HDC dc);
static LRESULT CALLBACK page_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_COMMAND: case WM_NOTIFY: case WM_HSCROLL: return SendMessageW(g_main, m, w, l);
    case WM_DRAWITEM: draw_item((DRAWITEMSTRUCT*)l); return TRUE;
    case WM_CTLCOLORSTATIC: case WM_CTLCOLORBTN: case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: {
        HWND c = (HWND)l; int tone = TONE_NONE;
        if (m == WM_CTLCOLORSTATIC) {                                     // colored status texts
            int t = (int)(INT_PTR)GetPropW(c, L"MateriaTone");
            if (t) tone = t - 1;
            if (c == g_mod_summary || c == g_mods_head) tone = g_summary_tone;
            else if (c == g_preset_state) tone = g_preset_tone;
            else { for (int p = 0; p < P_COUNT; ++p) if (c == g_page_state[p]) tone = g_page_tone[p];
                   int i = option_at_label(c); if (i >= 0 && changed(i) && !GetPropW(c, L"MateriaOff")) tone = TONE_WARN; }
        }
        return ctl_colors(m, (HDC)w, c, tone_color(tone));
    }
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC target = BeginPaint(h, &ps);
        RECT c; GetClientRect(h, &c);
        {
            Buffered b(target, c);
            FillRect(b.dc, &c, g_br_page);
            paint_decos(h, b.dc);
            paint_scroll_thumb(h, b.dc);
        }
        EndPaint(h, &ps);
        return 0;
    }
    case WM_SETCURSOR: {
        int i = option_at_control((HWND)w);
        if (i >= 0 && i != g_help_shown) show_help(i);
        break;
    }
    }
    return DefWindowProcW(h, m, w, l);
}
// The mouse wheel over a list or slider scrolls the page: it never changes a setting by accident.
static LRESULT CALLBACK wheel_to_page(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    if (m == WM_MOUSEWHEEL && !SendMessageW(h, CB_GETDROPPEDSTATE, 0, 0)) return SendMessageW(g_main, m, w, l);
    return DefSubclassProc(h, m, w, l);
}
static int font_kind(HFONT f) { return f == g_bold ? F_BOLD : f == g_small ? F_SMALL : f == g_head ? F_HEAD : f == g_title ? F_TITLE : F_TEXT; }
static HWND mk(HWND parent, const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h, int id, HFONT f = nullptr) {
    HWND c = CreateWindowExW(0, cls, text, style | WS_CHILD | WS_VISIBLE, S(x), S(y), S(w), S(h), parent, (HMENU)(INT_PTR)id, g_inst, nullptr);
    if (c && (!_wcsicmp(cls, WC_COMBOBOXW) || !_wcsicmp(cls, TRACKBAR_CLASSW))) SetWindowSubclass(c, wheel_to_page, 3, 0);
    if (c && !_wcsicmp(cls, WC_COMBOBOXW)) SetWindowSubclass(c, combo_subclass, 4, 0);
    SendMessageW(c, WM_SETFONT, (WPARAM)(f ? f : g_font), TRUE);
    if (g_laying && c) g_lay.push_back({ c, parent, { x, y, x + w, y + h }, g_ah, g_av, font_kind(f ? f : g_font) });
    return c;
}
// A button Materia draws (BK_*): BN_CLICKED like any button.
static HWND mk_btn(HWND parent, const wchar_t* text, int kind, int x, int y, int w, int h, int id) {
    HWND b = mk(parent, L"BUTTON", text, BS_OWNERDRAW | WS_TABSTOP, x, y, w, h, id);
    SetPropW(b, L"MateriaKind", (HANDLE)(INT_PTR)(kind + 1));
    SetWindowSubclass(b, btn_subclass, 5, 0);
    return b;
}
// A text; tone (TONE_*) picks its color.
static void set_tone(HWND text, int tone) { SetPropW(text, L"MateriaTone", (HANDLE)(INT_PTR)(tone + 1)); }
static HWND mk_text(HWND parent, const wchar_t* text, int x, int y, int w, int h, int tone = TONE_NONE, HFONT f = nullptr, DWORD style = SS_LEFT) {
    HWND t = mk(parent, L"STATIC", text, style | SS_NOPREFIX, x, y, w, h, 0, f);
    if (tone != TONE_NONE) set_tone(t, tone);
    return t;
}
static void add_tip(HWND ctl, const wchar_t* text) {
    TOOLINFOW ti = {}; ti.cbSize = sizeof(ti); ti.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
    ti.hwnd = GetParent(ctl); ti.uId = (UINT_PTR)ctl; ti.lpszText = (LPWSTR)text;
    SendMessageW(g_tip, TTM_ADDTOOLW, 0, (LPARAM)&ti);
}
// A one-line edit box inside a drawn field (8 DU padding, text centered vertically).
static HWND mk_field(HWND pg, const wchar_t* text, DWORD style, int x, int y, int w, int id) {
    deco(pg, DECO_FIELD, x, y, w, 32);
    return mk(pg, L"EDIT", text, style | ES_AUTOHSCROLL | WS_TABSTOP, x + 8, y + 7, w - 16, 19, id);
}
static void fill_key_combo(HWND c, const wstr& cur) {
    static const wchar_t* const names[] = { L"None", L"F1", L"F2", L"F3", L"F4", L"F5", L"F6", L"F7", L"F8", L"F9", L"F10", L"F11", L"F12",
        L"NumPlus", L"NumMinus", L"Num0", L"Num1", L"Num2", L"Num3", L"Num4", L"Num5", L"Num6", L"Num7", L"Num8", L"Num9",
        L"PageUp", L"PageDown", L"Insert", L"Delete", L"Home", L"End" };
    int sel = -1, n = 0;
    for (const wchar_t* k : names) { SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)k); if (ieq(cur, k)) sel = n; ++n; }
    if (sel < 0) { SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)cur.c_str()); sel = n; }      // set by hand in the ini
    SendMessageW(c, CB_SETCURSEL, sel, 0);
}
// ---- layout of the pages, in DU (DIPs at Text size 100%). Every page: 24 margins, cards 16 apart.
static const int PG_W = 960, PG_H = 516;         // a page's design size: the window's minus the tab strip and the footer
static HWND seg_create(HWND parent, int x, int y, int w, int h, int id, const wchar_t* const* labels, int n, int sel);
// A Settings page: its sub-page switch, the changed count with Reset page, then a card of settings in two columns
// (label, reset button when changed, dropdown) and the help line.
static void build_option_page(int page) {
    HWND pg = g_pages[page];
    std::vector<int> idx;
    for (int i = 0; i < OPT_COUNT; ++i) if (OPTS[i].page == page) idx.push_back(i);
    g_ah = H_PROP; g_av = V_FIX;
    g_subnav[page] = seg_create(pg, 24, 16, 540, 36, ID_SUBNAV0 + page, &PAGE_NAMES[P_DISPLAY], P_FIXES - P_DISPLAY + 1, page - P_DISPLAY);
    g_page_state[page] = mk_text(pg, L"", 572, 16, 248, 36, TONE_DIM, nullptr, SS_RIGHT | SS_CENTERIMAGE | SS_ENDELLIPSIS);
    g_page_reset[page] = mk_btn(pg, L"Reset page", BK_NORMAL, 830, 18, 106, 32, ID_PAGE_RESET0 + page);
    add_tip(g_page_reset[page], L"Puts every setting on this page back to the preset.");
    ShowWindow(g_page_reset[page], SW_HIDE);
    g_av = V_STRETCH; deco(pg, DECO_CARD, 24, 64, 912, 436); g_av = V_FIX;
    int slots = (int)idx.size() + (page == P_DISPLAY ? 4 : 0);            // custom resolution, scale and 2 FOV key rows
    int rows = (slots + 1) / 2, slot = 0;
    const int RH = 40, Y0 = 76, CW = 424;
    auto place = [&](int& x, int& y) {
        int c = slot / rows, r = slot % rows;
        x = 40 + c * (CW + 32); y = Y0 + r * RH;
        if (r > 0) deco(pg, DECO_DIVIDER, x, y, CW, 1);                  // a divider between rows
        ++slot;
    };
    const int LW = 190, CX = 234, CBW = 190;                              // label width, dropdown left and width
    for (int i : idx) {
        int x, y; place(x, y);
        g_label[i] = mk(pg, L"STATIC", OPTS[i].label, SS_LEFT | SS_CENTERIMAGE | SS_NOTIFY | SS_ENDELLIPSIS | SS_NOPREFIX, x, y + 4, LW, 32, 0);
        g_reset[i] = mk_btn(pg, L"Reset", BK_RESET, x + LW + 6, y + 6, 28, 28, ID_RESET0 + i);
        add_tip(g_reset[i], L"Back to the preset's value.");
        ShowWindow(g_reset[i], SW_HIDE);
        HWND c = mk(pg, WC_COMBOBOXW, L"", COMBO_STYLE, x + CX, y + 4, CBW, 320, ID_COMBO0 + i);
        for (int k2 = 0; k2 < nchoices(i); ++k2) SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)OPTS[i].ch[k2].label);
        g_combo[i] = c;                                                  // pointing at it shows its help line below
        if (page == P_DISPLAY && wcscmp(OPTS[i].key, L"Resolution") == 0) {
            place(x, y);
            mk(pg, L"STATIC", L"Custom resolution", SS_LEFT | SS_CENTERIMAGE | SS_NOPREFIX, x, y + 4, LW, 32, 0);
            g_custom_res = mk_field(pg, custom_res().c_str(), 0, x + CX, y + 4, CBW, ID_CUSTOM_RES);
            add_tip(g_custom_res, L"Width x height, for example 3440x1440. Used when Resolution override is Custom.");
        }
        if (page == P_DISPLAY && wcscmp(OPTS[i].key, L"ResScale") == 0) {
            place(x, y);
            mk(pg, L"STATIC", L"Custom render scale (%)", SS_LEFT | SS_CENTERIMAGE | SS_NOPREFIX, x, y + 4, LW, 32, 0);
            int sc = render_scale(); if (sc < 33 || sc > 100) sc = 67;
            g_scale_bar = mk(pg, TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS | TBS_BOTH | WS_TABSTOP, x + CX - 6, y + 4, CBW - 52, 32, ID_SCALE_BAR);
            SendMessageW(g_scale_bar, TBM_SETRANGE, FALSE, MAKELPARAM(33, 100));
            SendMessageW(g_scale_bar, TBM_SETPAGESIZE, 0, 5);
            SendMessageW(g_scale_bar, TBM_SETPOS, TRUE, sc);
            g_scale_edit = mk_field(pg, std::to_wstring(sc).c_str(), ES_NUMBER | ES_CENTER, x + CX + CBW - 54, y + 4, 54, ID_SCALE_EDIT);
            SendMessageW(g_scale_edit, EM_SETLIMITTEXT, 3, 0);
            add_tip(g_scale_bar, L"Used when a render scale is Custom. DLSS (Luma): 33-67% or 100.");
            add_tip(g_scale_edit, L"Used when a render scale is Custom. DLSS (Luma): 33-67% or 100.");
        }
        if (page == P_DISPLAY && wcscmp(OPTS[i].key, L"FOV") == 0) {
            static const wchar_t* const rows_l[2] = { L"FOV keys: \x2212 / +", L"FOV keys: reset / 90" };
            static const wchar_t* const tips[4] = { L"Narrower FOV in game (saved).", L"Wider FOV in game (saved).",
                L"Back to the game's FOV. \x2212 / + adjust from there.", L"Switches to the recommended 90 and back to yours." };
            for (int r = 0; r < 2; ++r) {
                place(x, y);
                mk(pg, L"STATIC", rows_l[r], SS_LEFT | SS_CENTERIMAGE | SS_NOPREFIX, x, y + 4, LW, 32, 0);
                for (int k2 = r * 2; k2 < r * 2 + 2; ++k2) {
                    HWND kc = mk(pg, WC_COMBOBOXW, L"", COMBO_STYLE, x + CX + (k2 % 2) * 99, y + 4, 91, 320, ID_KEY0 + k2);
                    fill_key_combo(kc, fov_key(k2));
                    add_tip(kc, tips[k2]);
                    g_key[k2] = kc;
                }
            }
        }
    }
    g_av = V_END;                                                        // the help line stays at the card's bottom
    deco(pg, DECO_DIVIDER, 40, 444, 880, 1);
    g_help_pg[page] = mk_text(pg, page_note(page), 40, 452, 880, 40, TONE_DIM);
    g_ah = H_FIX; g_av = V_FIX;
}
static const wchar_t* PRESET_DESC[PR_COUNT] = {
    L"The game's own look, plus the loader's fixes.",
    L"For high-end PCs (RTX 4080 class and up):\n•  DLSS Quality (Luma) or native, 16x filtering\n•  120 fps cap, V-Sync, Windows HDR at launch\n•  4096 shadows, longer view distance, sharper fog",
};
static bool changed(int i) { return g_sel[i] != pre_val(g_base, i); }
static int changes() { int n = extra_changes(); for (int i = 0; i < OPT_COUNT; ++i) n += changed(i); return n; }
// The preset list: built-in presets, saved presets, then Custom while settings differ (or to get the last ones back).
static int g_custom_item = -1;
static void fill_preset_combo(bool custom) {
    if (!g_preset) return;
    static wstr shown;
    bool with_custom = custom || g_have_stash;
    wstr sig = with_custom ? L"C" : L"-";
    for (int p = 0; p < preset_count(); ++p) sig += L"|" + preset_label(p);
    if (sig != shown) {
        SendMessageW(g_preset, CB_RESETCONTENT, 0, 0);
        for (int p = 0; p < preset_count(); ++p) SendMessageW(g_preset, CB_ADDSTRING, 0, (LPARAM)preset_label(p).c_str());
        if (with_custom) SendMessageW(g_preset, CB_ADDSTRING, 0, (LPARAM)L"Custom");
        shown = sig;
    }
    g_custom_item = with_custom ? preset_count() : -1;
    SendMessageW(g_preset, CB_SETCURSEL, custom ? g_custom_item : g_base, 0);
}
static void update_preset_desc();
// Marks each setting's preset value in its list ("(preset)", drawn muted), flags changed settings (label " •" in
// amber, a reset button) and fills the "changed" texts on the Settings pages and under the preset.
static void refresh_defaults() {
    int total = 0, per_page[P_COUNT] = {};
    for (int i = 0; i < OPT_COUNT; ++i) {
        if (!g_combo[i]) continue;
        if (g_marked_base[i] != g_base + 1) {                            // 0 forces a refill (a saved preset changed)
            SendMessageW(g_combo[i], WM_SETREDRAW, FALSE, 0);
            SendMessageW(g_combo[i], CB_RESETCONTENT, 0, 0);
            for (int k = 0; k < nchoices(i); ++k) {
                wstr t = OPTS[i].ch[k].label;
                if (k == pre_val(g_base, i)) t += L"  (preset)";
                SendMessageW(g_combo[i], CB_ADDSTRING, 0, (LPARAM)t.c_str());
            }
            SendMessageW(g_combo[i], CB_SETCURSEL, g_sel[i], 0);
            SendMessageW(g_combo[i], WM_SETREDRAW, TRUE, 0);
            InvalidateRect(g_combo[i], nullptr, TRUE);
            g_marked_base[i] = g_base + 1;
        }
        bool c = changed(i);
        if (c) { ++total; ++per_page[OPTS[i].page]; }
        if (g_label[i]) { SetWindowTextW(g_label[i], (wstr(OPTS[i].label) + (c ? L" \x2022" : L"")).c_str()); InvalidateRect(g_label[i], nullptr, TRUE); }
        if (g_reset[i]) ShowWindow(g_reset[i], c ? SW_SHOW : SW_HIDE);
    }
    for (int p = P_DISPLAY; p <= P_FIXES; ++p) {
        if (!g_page_state[p]) continue;
        g_page_tone[p] = per_page[p] ? TONE_WARN : TONE_DIM;
        SetWindowTextW(g_page_state[p], per_page[p] ? fmt(L"%d changed from %ls", per_page[p], preset_id(g_base).c_str()).c_str()
                                                    : (L"Matches " + preset_id(g_base)).c_str());
        if (g_page_reset[p]) ShowWindow(g_page_reset[p], per_page[p] ? SW_SHOW : SW_HIDE);
    }
    total += extra_changes();
    fill_preset_combo(total > 0);
    if (g_preset_desc) {
        wstr d = total && !g_desc_note.empty() ? g_desc_note
               : total ? preset_label(g_base) + L" with your changes. Save as preset to keep them."
               : is_user(g_base) ? L"Your preset. Graphics mode: " + wstr(STACKS[g_user[g_base - PR_COUNT].stack].label) + L"."
               : wstr(PRESET_DESC[g_base]);
        SetWindowTextW(g_preset_desc, d.c_str());
    }
    if (g_preset_state) {
        g_preset_tone = total ? TONE_WARN : TONE_GOOD;
        SetWindowTextW(g_preset_state, total ? fmt(L"%d setting%ls changed", total, total == 1 ? L"" : L"s").c_str()
                                             : L"Matches this preset");
        if (g_reset_all) ShowWindow(g_reset_all, total ? SW_SHOW : SW_HIDE);
        if (!total) g_desc_note.clear();
        if (g_del_link) ShowWindow(g_del_link, !total && is_user(g_base) ? SW_SHOW : SW_HIDE);
        if (g_ren_link) ShowWindow(g_ren_link, !total && is_user(g_base) ? SW_SHOW : SW_HIDE);
    }
}
static void update_preset_desc() { refresh_defaults(); }
// Setup: the graphics mode and the preset on top, then the mods' state and this PC.
static const int MODE_ORDER[ST_COUNT] = { ST_DX11, ST_LUMA12, ST_DX12, ST_DX12N, ST_OFF };   // graphics modes, best first
static void build_setup_page() {
    HWND pg = g_pages[P_SETUP];
    g_ah = H_PROP; g_av = V_FIX;
    deco(pg, DECO_CARD, 24, 16, 452, 324, L"Graphics mode");
    for (int k = 0; k < ST_COUNT; ++k) {
        int s = MODE_ORDER[k];
        g_radio[s] = mk_btn(pg, STACKS[s].label, BK_ROW, 32, 54 + k * 56, 436, 54, ID_RADIO0 + s);
        if (k == 0) SetWindowLongW(g_radio[s], GWL_STYLE, GetWindowLongW(g_radio[s], GWL_STYLE) | WS_GROUP);
    }
    deco(pg, DECO_CARD, 492, 16, 444, 324, L"Preset");
    g_preset = mk(pg, WC_COMBOBOXW, L"", COMBO_STYLE, 508, 56, 412, 300, ID_PRESET);
    add_tip(g_preset, L"Any change makes it Custom. Save as preset keeps your settings under a name.");
    g_preset_desc = mk_text(pg, L"", 508, 132, 412, 120);
    g_preset_state = mk_text(pg, L"", 508, 98, 412, 24, TONE_GOOD, g_bold, SS_LEFT | SS_CENTERIMAGE | SS_ENDELLIPSIS);
    g_save_link = mk_btn(pg, L"Save as preset\x2026", BK_NORMAL, 508, 292, 148, 32, ID_SAVE_PRESET);
    g_reset_all = mk_btn(pg, L"Reset all", BK_NORMAL, 664, 292, 104, 32, ID_RESET_ALL);   // when changed
    g_ren_link = mk_btn(pg, L"Rename\x2026", BK_NORMAL, 664, 292, 104, 32, ID_REN_PRESET);   // a saved preset, unchanged
    g_del_link = mk_btn(pg, L"Delete\x2026", BK_DANGER, 776, 292, 104, 32, ID_DEL_PRESET);
    ShowWindow(g_del_link, SW_HIDE); ShowWindow(g_ren_link, SW_HIDE);
    add_tip(g_save_link, L"Saves every setting, the graphics mode and the custom boxes under a name.");
    add_tip(g_reset_all, L"Puts every setting back to this preset.");
    add_tip(g_del_link, L"Deletes this saved preset. Your settings stay.");
    deco(pg, DECO_CARD, 24, 356, 452, 144, L"Mods");
    g_mod_summary = mk_text(pg, L"", 40, 396, 420, 24, TONE_GOOD, g_bold, SS_LEFT | SS_CENTERIMAGE | SS_ENDELLIPSIS);
    mk_text(pg, L"Quick setup on the Mods tab sets up what this mode needs.", 40, 422, 420, 24, TONE_DIM);
    mk_btn(pg, L"Manage mods", BK_NORMAL, 40, 456, 148, 32, ID_MANAGE_MODS);
    deco(pg, DECO_CARD, 492, 356, 444, 144, L"This PC");
    g_sys_text = mk_text(pg, L"", 508, 396, 412, 96);
    g_ah = H_FIX; g_av = V_FIX;
}
// ---------------------------------------------------------------- SCSKiller (separate app, GPL; driven through its CLI)
// Installed by its setup (Velopack) under %LOCALAPPDATA%\SCSKiller\current, or portable anywhere: then the user picks
// SCSKiller.exe once and the folder is saved. The CLI is cli\scskiller.exe beside the app, or current\cli\ in the
// portable zip.
static wstr scs_folder() {
    std::vector<wstr> c;
    wstr saved = ini_get(L"Configurator", L"SCSKillerFolder", L"");
    if (!saved.empty()) c.push_back(saved.back() == L'\\' ? saved : saved + L"\\");
    wstr la = known_folder(FOLDERID_LocalAppData);
    if (!la.empty()) { c.push_back(la + L"\\SCSKiller\\current\\"); c.push_back(la + L"\\SCSKiller\\"); c.push_back(la + L"\\Programs\\SCSKiller\\"); }
    for (const wstr& d : c) {
        if (is_file(d + L"current\\cli\\scskiller.exe")) return d + L"current\\";      // portable zip: <folder>\current\cli
        if (is_file(d + L"cli\\scskiller.exe") || is_file(d + L"SCSKiller.exe")) return d;
    }
    return wstr();
}
static wstr scs_find_or_ask(HWND h) {
    wstr d = scs_folder();
    if (!d.empty()) return d;
    if (td_message_box(h, L"SCSKiller isn't installed. It compiles shaders before you play.\n\nYes: open its download page.  No: pick SCSKiller.exe (portable copy).",
                    APP_TITLE, MB_YESNO | MB_ICONQUESTION) == IDYES) {
        open_path(L"https://github.com/BlueHeisenberg/SCSKiller/releases/latest");
        return wstr();
    }
    wchar_t file[MAX_PATH] = L"SCSKiller.exe";
    OPENFILENAMEW of = {}; of.lStructSize = sizeof(of); of.hwndOwner = h;
    of.lpstrFilter = L"SCSKiller.exe\0SCSKiller.exe\0"; of.lpstrFile = file; of.nMaxFile = MAX_PATH;
    of.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST; of.lpstrTitle = L"Find SCSKiller.exe";
    if (!GetOpenFileNameW(&of)) return wstr();
    wstr f(file); d = f.substr(0, f.find_last_of(L'\\') + 1);
    ini_set(L"Configurator", L"SCSKillerFolder", d);
    return scs_folder();
}
// Runs one SCSKiller CLI command in a console window that stays open, so its progress and result stay readable.
static bool scs_run(HWND h, const wstr& args, bool admin) {
    wstr d = scs_find_or_ask(h);
    if (d.empty()) return false;
    wstr cli = d + L"cli\\scskiller.exe";
    if (!is_file(cli)) {
        set_status(L"This SCSKiller copy has no cli\\scskiller.exe; opening the app instead.");
        ShellExecuteW(h, L"open", (d + L"SCSKiller.exe").c_str(), nullptr, d.c_str(), SW_SHOWNORMAL);
        return false;
    }
    wstr cmd = L"/k \"title SCSKiller & \"" + cli + L"\" " + args + L"\"";
    return (INT_PTR)ShellExecuteW(h, admin ? L"runas" : L"open", system_file(L"cmd.exe").c_str(), cmd.c_str(), d.c_str(), SW_SHOWNORMAL) > 32;
}
static void scs_compile(HWND h) {
    if (FindWindowW(L"UnrealWindow", nullptr)) { set_status(L"Close the game first: SCSKiller compiles while the game is closed."); return; }
    // scan first so a fresh install or a game update is known, then compile this game only
    if (scs_run(h, L"scan && \"" + scs_folder() + L"cli\\scskiller.exe\" compile \"FINAL FANTASY VII REMAKE\"", false))
        set_status(L"SCSKiller is compiling the game's shaders in its own window. Start the game when it says done.");
}

static void refresh_info();
static void restart_elevated();
static wstr dlss_indicator_label();
static bool is_link(const wstr& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    if (a == INVALID_FILE_ATTRIBUTES || !(a & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
    // OneDrive and drives without duplicate files mark ordinary files the same way: only a tag that names another place is a link.
    WIN32_FIND_DATAW fd; HANDLE f = FindFirstFileW(p.substr(0, p.find_last_not_of(L'\\') + 1).c_str(), &fd);
    if (f == INVALID_HANDLE_VALUE) return true;
    FindClose(f);
    return !fd.dwReserved0 || IsReparseTagNameSurrogate(fd.dwReserved0);
}
// Deletes a folder and everything in it. A junction or symbolic link inside is removed as a link: what it points to
// (a shared DLSS folder, another drive) is never touched.
static void delete_tree(const wstr& dir) {
    if (!is_link(dir))
        for (const wstr& n : list_dir(dir, L"*", true)) {
            wstr p = with_slash(dir) + n;
            if (is_dir(p)) delete_tree(p); else { SetFileAttributesW(p.c_str(), FILE_ATTRIBUTE_NORMAL); DeleteFileW(p.c_str()); }
        }
    if (!RemoveDirectoryW(dir.c_str()) && is_link(dir)) DeleteFileW(dir.c_str());
}
// ---------------------------------------------------------------- driver shader cache location
static void mlog(const wstr& line);
#define WM_APP_CACHE_MOVED (WM_APP + 21)
#define WM_APP_ADD (WM_APP + 22)
static const ULONG_PTR COPY_ADD_DOWNLOADS = 0x4D414444;   // WM_COPYDATA: download paths, each ending in 0
// SCSKiller compiles into the GPU driver's own shader cache, the same cache the game reads: NVIDIA keeps it in
// %LOCALAPPDATA%\NVIDIA\DXCache (DX11 and DX12), AMD in AMD\DxCache and AMD\DxcCache. SCSKiller's own data (plans,
// recordings) stays in %LOCALAPPDATA%\SCSKiller. The driver has no setting for the cache's place, so Materia moves the
// files and leaves a junction (a folder link) in its place: the driver and SCSKiller both follow it. Moving it back
// removes the junction and puts the files back. Files a running program holds stop the move before anything changes.
static const wchar_t* const SHADER_CACHES[] = { L"NVIDIA\\DXCache", L"AMD\\DxCache", L"AMD\\DxcCache" };
static wstr local_appdata() {
    wchar_t b[MAX_PATH * 2];
    DWORD n = GetEnvironmentVariableW(L"MATERIA_LOCALAPPDATA", b, MAX_PATH * 2);   // tests
    if (!n || n >= MAX_PATH * 2) n = GetEnvironmentVariableW(L"LOCALAPPDATA", b, MAX_PATH * 2);
    return (n && n < MAX_PATH * 2) ? with_slash(b) : wstr();
}
// Where a junction points (empty when it's a plain folder or the target can't be read).
static wstr link_target(const wstr& p) {
    if (!is_link(p)) return wstr();
    HANDLE h = CreateFileW(p.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                           FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (h == INVALID_HANDLE_VALUE) return wstr();
    std::vector<BYTE> buf(MAXIMUM_REPARSE_DATA_BUFFER_SIZE);
    DWORD got = 0;
    BOOL ok = DeviceIoControl(h, FSCTL_GET_REPARSE_POINT, nullptr, 0, buf.data(), (DWORD)buf.size(), &got, nullptr);
    CloseHandle(h);
    if (!ok || got < 16 || *(DWORD*)buf.data() != IO_REPARSE_TAG_MOUNT_POINT) return wstr();
    USHORT off = *(USHORT*)(buf.data() + 8), len = *(USHORT*)(buf.data() + 10);
    if (16u + off + len > got) return wstr();
    wstr t((const wchar_t*)(buf.data() + 16 + off), len / 2);
    if (t.rfind(L"\\??\\", 0) == 0) t = t.substr(4);
    return with_slash(t);
}
// Makes 'link' (which must not exist) a junction to the folder 'target'.
static bool make_junction(const wstr& link, wstr target) {
    while (target.size() > 3 && target.back() == L'\\') target.pop_back();
    if (!CreateDirectoryW(link.c_str(), nullptr)) return false;
    HANDLE h = CreateFileW(link.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                           FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    bool ok = false;
    if (h != INVALID_HANDLE_VALUE) {
        wstr sub = L"\\??\\" + target;
        USHORT sl = (USHORT)(sub.size() * 2), pl = (USHORT)(target.size() * 2);
        std::vector<BYTE> buf(16 + sl + 2 + pl + 2, 0);
        *(DWORD*)buf.data() = IO_REPARSE_TAG_MOUNT_POINT;
        *(USHORT*)(buf.data() + 4) = (USHORT)(buf.size() - 8);
        *(USHORT*)(buf.data() + 8) = 0;        *(USHORT*)(buf.data() + 10) = sl;
        *(USHORT*)(buf.data() + 12) = sl + 2;  *(USHORT*)(buf.data() + 14) = pl;
        memcpy(buf.data() + 16, sub.c_str(), sl);
        memcpy(buf.data() + 16 + sl + 2, target.c_str(), pl);
        DWORD got = 0;
        ok = DeviceIoControl(h, FSCTL_SET_REPARSE_POINT, buf.data(), (DWORD)buf.size(), nullptr, 0, &got, nullptr) != 0;
        CloseHandle(h);
    }
    if (!ok) RemoveDirectoryW(link.c_str());
    return ok;
}
// Moves everything inside 'from' into 'to' (merging, newer copies replace). Returns the first path it couldn't move.
static wstr move_tree(const wstr& from, const wstr& to) {
    if (!mkdirs(to)) return to;
    for (const wstr& n : list_dir(from, L"*", true)) {
        wstr s = with_slash(from) + n, d = with_slash(to) + n;
        if (is_dir(s) && !is_link(s)) {
            if (!is_dir(d) && MoveFileExW(s.c_str(), d.c_str(), 0)) continue;     // same drive: one rename
            wstr bad = move_tree(s, d);
            if (!bad.empty()) return bad;
            RemoveDirectoryW(s.c_str());
        } else if (!MoveFileExW(s.c_str(), d.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED | MOVEFILE_WRITE_THROUGH)) {
            return s;
        }
    }
    return wstr();
}
static unsigned long long tree_size(const wstr& dir) {
    unsigned long long n = 0;
    for (const wstr& f : list_dir(dir, L"*", true)) {
        wstr p = with_slash(dir) + f;
        if (is_dir(p)) { if (!is_link(p)) n += tree_size(p); continue; }
        WIN32_FILE_ATTRIBUTE_DATA a;
        if (GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &a)) n += ((unsigned long long)a.nFileSizeHigh << 32) | a.nFileSizeLow;
    }
    return n;
}
// The driver caches on this PC: their default path and where their files are now.
struct ShaderCache { wstr path, now; bool moved; };
static std::vector<ShaderCache> shader_caches() {
    std::vector<ShaderCache> v;
    wstr la = local_appdata();
    if (la.empty()) return v;
    for (const wchar_t* c : SHADER_CACHES) {
        wstr p = la + c;
        if (!is_dir(p)) continue;
        wstr t = link_target(p);
        v.push_back({ p, t.empty() ? with_slash(p) : t, !t.empty() });
    }
    return v;
}
static wstr shader_cache_text() {
    std::vector<ShaderCache> v = shader_caches();
    if (v.empty()) return L"No GPU shader cache found yet (it appears after the first game runs).";
    wstr s;
    for (const ShaderCache& c : v)
        s += (s.empty() ? L"" : L"\n") + c.now + fmt(L"  (%.1f GB%s)", tree_size(c.now) / 1073741824.0, c.moved ? L", moved" : L"");
    return s;
}
static bool scs_busy() {
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (s == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe; pe.dwSize = sizeof(pe);
    bool found = false;
    for (BOOL ok = Process32FirstW(s, &pe); ok; ok = Process32NextW(s, &pe))
        if (_wcsnicmp(pe.szExeFile, L"scskiller", 9) == 0 || _wcsicmp(pe.szExeFile, L"ff7remake_.exe") == 0) { found = true; break; }
    CloseHandle(s);
    return found;
}
// Moves every driver shader cache into 'dest' (one subfolder each, e.g. "NVIDIA DXCache"), or back to its default
// place when 'dest' is empty. Returns false with 'msg' saying why; nothing is left half-moved on a locked file.
static bool move_shader_cache(const wstr& dest, wstr& msg) {
    if (scs_busy()) { msg = L"Close the game and SCSKiller first."; return false; }
    std::vector<ShaderCache> v = shader_caches();
    if (v.empty()) { msg = L"No GPU shader cache found yet. Run the game once, then try again."; return false; }
    int done = 0;
    for (const ShaderCache& c : v) {
        wstr name = c.path.substr(local_appdata().size());                    // NVIDIA\DXCache
        for (wchar_t& ch : name) if (ch == L'\\') ch = L' ';
        wstr to = dest.empty() ? with_slash(c.path) : with_slash(dest) + name + L"\\";
        if (ieq(full_path(to), full_path(c.now))) continue;
        auto under = [](const wstr& a, const wstr& b) { wstr x = with_slash(full_path(a)), y = with_slash(full_path(b)); return x.size() >= y.size() && ieq(x.substr(0, y.size()), y); };
        if (!dest.empty() && (under(dest, c.path) || under(dest, c.now))) { msg = L"Pick a folder outside the shader cache."; return false; }
        wstr aside = c.path + L".materia-move";
        if (exists(aside)) { if (is_link(aside)) RemoveDirectoryW(aside.c_str()); else move_tree(aside, c.now), RemoveDirectoryW(aside.c_str()); }
        // 1. Take the cache's name out of use. A plain folder won't rename while a program holds a file in it.
        if (!MoveFileExW(c.path.c_str(), aside.c_str(), 0)) {
            msg = L"Windows is using the shader cache. Close programs that use the GPU (browsers, Discord, Steam, overlays), "
                  L"or sign out and back in, then try again.";
            return false;
        }
        wstr from = c.moved ? c.now : with_slash(aside);
        // 2. Files to their new place, then the cache's name to them.
        wstr bad = move_tree(from, to);
        bool linked = bad.empty() && (dest.empty() ? is_dir(c.path) || CreateDirectoryW(c.path.c_str(), nullptr) : make_junction(c.path, to));
        if (!linked) {                                                       // undo: files and name back
            move_tree(to, from);
            if (!dest.empty()) RemoveDirectoryW(to.c_str());
            if (is_dir(c.path) && !is_link(c.path)) RemoveDirectoryW(c.path.c_str());   // only if empty
            if (!exists(c.path)) MoveFileExW(aside.c_str(), c.path.c_str(), 0);
            msg = bad.empty() ? L"Could not link " + c.path + L" to " + to + L"." : L"Could not move " + bad + L". Nothing was changed.";
            return false;
        }
        RemoveDirectoryW(aside.c_str());                                      // the old junction, or the emptied folder
        if (c.moved) RemoveDirectoryW(c.now.c_str());                        // the previous place, if empty
        mlog(L"shader cache " + c.path + L" -> " + to);
        ++done;
    }
    msg = done ? (dest.empty() ? L"Shader cache moved back to its default place." : L"Shader cache moved to " + with_slash(dest) + L".")
               : L"The shader cache is already there.";
    return true;
}
static wstr pick_folder(HWND h, const wchar_t* title) {
    wstr out;
    IFileOpenDialog* d = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d)))) return out;
    DWORD o = 0; d->GetOptions(&o); d->SetOptions(o | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    d->SetTitle(title);
    IShellItem* it = nullptr; PWSTR p = nullptr;
    if (SUCCEEDED(d->Show(h)) && SUCCEEDED(d->GetResult(&it)) && SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &p))) { out = p; CoTaskMemFree(p); }
    if (it) it->Release();
    d->Release();
    return out;
}
static bool g_cache_moving = false;                                          // UI thread: from the start of a move to its result
// Before anything that ends or restarts Materia: true, with a note, while the shader cache is on its way.
static bool cache_moving_note(HWND h) {
    if (g_cache_moving) td_message_box(h, L"The shader cache is still moving. Try again when it's done.", APP_TITLE, MB_ICONINFORMATION);
    return g_cache_moving;
}
static DWORD WINAPI shader_cache_thread(LPVOID p) {
    wstr* dest = (wstr*)p, msg;
    wchar_t e[16]; if (GetEnvironmentVariableW(L"MATERIA_TEST_SLOW_CACHE_MS", e, 16)) Sleep(_wtoi(e));    // tests
    bool ok = move_shader_cache(*dest, msg);
    delete dest;
    PostMessageW(g_main, WM_APP_CACHE_MOVED, ok, (LPARAM)new wstr(msg));
    return 0;
}
static void shader_cache_dialog(HWND h) {
    std::vector<ShaderCache> v = shader_caches();
    bool moved = false; for (const ShaderCache& c : v) moved |= c.moved;
    enum { B_MOVE = 100, B_BACK, B_SIZE };
    TASKDIALOG_BUTTON btn[3]; int nb = 0;
    if (!v.empty()) btn[nb++] = { B_MOVE, L"Move to another folder\nA fast SSD with free space. Takes a while for a big cache." };
    if (moved)      btn[nb++] = { B_BACK, L"Move back to the default place" };
    btn[nb++] = { B_SIZE, L"Raise the size limit to 100 GB\nThrough SCSKiller (admin), so compiled shaders aren't pushed out." };
    wstr body = L"SCSKiller compiles into your GPU driver's shader cache. The game reads it from there:\n\n" + shader_cache_text() +
                L"\n\nAll games share it. SCSKiller's own data stays in %LOCALAPPDATA%\\SCSKiller.";
    TASKDIALOGCONFIG tc = {};
    tc.cbSize = sizeof(tc); tc.hwndParent = h; tc.dwFlags = TDF_USE_COMMAND_LINKS | TDF_ALLOW_DIALOG_CANCELLATION;
    tc.dwCommonButtons = TDCBF_CLOSE_BUTTON; tc.pszWindowTitle = L"Shader cache"; tc.pszMainInstruction = L"Where shaders are saved";
    tc.pszContent = body.c_str(); tc.pButtons = btn; tc.cButtons = nb;
    int r = 0;
    if (FAILED(td_task_dialog(&tc, &r, nullptr, nullptr))) return;
    if (r == B_SIZE) {
        if (scs_run(h, L"cache set 100", true)) set_status(L"SCSKiller is setting the shader cache size in its own window.");
        return;
    }
    wstr dest;
    if (r == B_MOVE) {
        dest = pick_folder(h, L"Folder for the shader cache");
        if (dest.empty()) return;
    } else if (r != B_BACK) return;
    set_status(L"Moving the shader cache. Keep games closed until it's done.");
    EnableWindow(GetDlgItem(g_pages[P_TOOLS], ID_T_SCS_CACHE), FALSE);
    HANDLE t = CreateThread(nullptr, 0, shader_cache_thread, new wstr(dest), 0, nullptr);
    if (t) { CloseHandle(t); g_cache_moving = true; }
    else { EnableWindow(GetDlgItem(g_pages[P_TOOLS], ID_T_SCS_CACHE), TRUE); set_status(L"Could not start moving the shader cache."); }
}
// ---------------------------------------------------------------- mods: Materia\Mods\<mod> folders
// Each mod has its own folder under Mods next to Materia.exe. The user downloads a mod from its page and unzips it
// into that folder. Materia identifies the files, checks them (SHA-256 of audited builds, NVIDIA signatures) and
// installs only the files it recognizes. Every file it puts in the game is listed in <game>\materia\installed.txt
// with the SHA-256 of its source; a game file it replaced is kept in <game>\materia\backup and put back on removal.
// The game folder is always rebuilt from that list, the enabled mods and the selected mode ("sync"), so every step
// can be undone: Remove (one mod), Restore vanilla (everything out, Apply brings it back), Uninstall all.
enum { K_FILES, K_INSTALLER, K_STATUS };
// The Mods list shows the mods in groups, by job, in MODS order.
enum { G_MAIN, G_SHARED, G_EXTRAS, G_COUNT };
static const wchar_t* const GROUP_NAMES[G_COUNT] = { L"Main", L"Shared files", L"Extras" };
struct ModDef {
    const wchar_t* id;        // folder name under Mods, key in ff7r_loader.ini [Mods] (1 = enabled)
    const wchar_t* name;
    const wchar_t* role;      // what it does, short enough for its column at the default size (25 letters or so)
    int modes;                // graphics modes that load it (M_*); 0 = not a game-folder mod
    int kind;
    int group;                // G_*
    const wchar_t* page;      // download page (Download)
    const wchar_t* get;       // what to download there
    const wchar_t* main;      // ";"-separated file name patterns that identify it; "a|b" = either
    const wchar_t* files;     // ";"-separated patterns (relative paths) of the files it installs
};
// Retired (Apply takes out what an older Materia put in): OptiScaler, the DLSS 5 add-on and the ReShade-based Luma
// (Luma 3.x covers DLSS, FSR, XeSS and frame generation; DLSS 5 comes with RenoDX in DX12), FOV Plus (Materia's own
// FOV setting), ReShade Async PSO. DLSS updates, NVIDIA Streamline and DLSS-NR became the one NVIDIA files row.
static const ModDef MODS[] = {
    { L"Loader", L"FF7R Loader", L"Runs Materia in the game", M_ALL, K_STATUS, G_MAIN, nullptr, nullptr, nullptr, nullptr },
    { L"Luma", L"Luma", L"Upscaling, frame gen, HDR", M_LUMA, K_FILES, G_MAIN,
      L"https://www.nexusmods.com/finalfantasy7remake/mods/1974?tab=files", L"the main file (Luma 3.x zip)",
      L"dxgi.dll;dxcompiler.dll", L"dxgi.dll;Luma\\*" },
    { L"RenoDX", L"RenoDX", L"HDR, DLAA, DLSS 5 (DX12)", M_DX12, K_FILES, G_MAIN,
      L"https://github.com/clshortfuse/renodx/wiki/Mods", L"renodx-ff7remake.addon64 (Snapshot: HDR only; DLAA, FG, DLSS 5: RenoDX Discord)",
      L"renodx-ff7*.addon64", L"renodx-ff7*" },
    { L"Async", L"Async Shader Compile", L"Fewer stutters (DX12)", M_DX12, K_FILES, G_MAIN,
      L"https://www.nexusmods.com/finalfantasy7remake/mods/2130?tab=files", L"the main file (zip)",
      L"d3d12.dll", L"d3d12.dll;d3d12*.ini;*AsyncShader*" },
    { L"ReShade", L"ReShade", L"Loads RenoDX", M_LUMA | M_DX12, K_FILES, G_SHARED,
      L"https://reshade.me/#download", L"the setup \"with full add-on support\" (don't run it)",
      L"ReShade64.dll|dxgi.dll", L"ReShade64.dll;dxgi.dll" },
    { L"NVIDIA", L"NVIDIA files", L"DLSS and Streamline", M_LUMA | M_DX12, K_FILES, G_SHARED,
      L"https://github.com/NVIDIA-RTX/Streamline/releases",
      L"the Streamline SDK zip; newer DLSS from NVIDIA's DLSS SDK or DLSSX; DLSS 5 (nvngx_dlssnr.dll) from RHI, the patched one for RTX 20-40",
      L"nvngx_dlss.dll|nvngx_dlssg.dll|nvngx_dlssnr.dll|sl.interposer.dll", L"sl.*.dll;sl.*.json;nvngx_dlss.dll;nvngx_dlssg.dll;nvngx_dlssnr.dll" },
    { L"SCSKiller", L"SCSKiller", L"Compiles shaders ahead", 0, K_INSTALLER, G_EXTRAS,
      L"https://github.com/BlueHeisenberg/SCSKiller/releases/latest", L"SCSKiller-Setup.exe",
      L"SCSKiller*.exe", L"SCSKiller*.exe" },
    { L"FF7RemakeFix", L"FF7RemakeFix", L"Ultrawide, HUD, camera", M_ALL, K_FILES, G_EXTRAS,
      L"https://codeberg.org/Lyall/FF7RemakeFix/releases", L"FF7RemakeFix_*.zip",
      L"FF7RemakeFix*.asi", L"*.asi;FF7RemakeFix*.ini;dsound.dll;winmm.dll;dinput8.dll;scripts\\*;plugins\\*" },
};
static const int MOD_COUNT = (int)(sizeof(MODS) / sizeof(MODS[0]));
static int mod_index(const wstr& id) { for (int m = 0; m < MOD_COUNT; ++m) if (ieq(id, MODS[m].id)) return m; return -1; }

// Known-good builds: each one passed a static audit (no execution) before its hash was added.
struct Known { const wchar_t* mod; const wchar_t* file; const char* sha; const wchar_t* what; };
static const Known KNOWN[] = {
    { L"Async", L"d3d12.dll", "3ef1cb2cf5515e633b1e7a23a889d38f200095201492fb5d96d3baa2316ff905", L"Nexus 2130" },
    { L"RenoDX", L"renodx-ff7remake.addon64", "819e91392bc7b7f1246e56854c6c01d2ae6869cd9897865d0d600aca58e3fc3b", L"2026-10-30 Discord build" },
    { L"RenoDX", L"renodx-ff7remake.addon64", "e3536164367dec23f0a54a402b093e19b3dbf9874f012c78e4b2a4f215b91b44", L"Snapshot 2026-11-12" },
    // Luma 3.1 (Nexus 1974, 2026-12-13): the standalone framework, no ReShade or add-on. Third-party DLLs sit under Luma\\Bin
    // (NVIDIA's are accepted by signature); dxgi.dll is Luma itself.
    { L"Luma", L"dxgi.dll", "4fd8d9f907b5d3deaec29a93220f4eaae111fd28cd2397419e1b5b33a7a09854", L"3.1, Nexus 2026-12-13" },
    { L"Luma", L"Luma\\Bin\\FidelityFXFG\\amd_fidelityfx_framegeneration_dx12.dll", "e6843252f58b0341a0d80f6a20bc0d840643ee95bc48c22cac08745344577bb6", L"AMD" },
    { L"Luma", L"Luma\\Bin\\FidelityFXFG\\amd_fidelityfx_loader_dx12.dll", "e2191d3c0828be45eb8affd4e3ec0378f2293adc345b772a7170edcf3b021ecb", L"AMD" },
    { L"Luma", L"Luma\\Bin\\FidelityFXSR\\amd_fidelityfx_loader_dx12.dll", "e2191d3c0828be45eb8affd4e3ec0378f2293adc345b772a7170edcf3b021ecb", L"AMD" },
    { L"Luma", L"Luma\\Bin\\FidelityFXSR\\amd_fidelityfx_upscaler_dx12.dll", "aad4fccccb29084a655f9a4f9f613bd22c8c03fb4a0f8840148cc6543b4ccace", L"AMD" },
    { L"Luma", L"Luma\\Bin\\XeSS\\libxell.dll", "d2030dcd694fda8f2ec7e044b13e6db8f0b56d4ba9113a5efad334e3f3ded8c7", L"Intel" },
    { L"Luma", L"Luma\\Bin\\XeSS\\libxess.dll", "251659dd84a3e84de67c886a4186e01f3eca49b00641906fe38bb6b807e5d5b7", L"Intel" },
    { L"Luma", L"Luma\\Bin\\XeSS\\libxess_dx11.dll", "c7cfe86f0c9d94e4fb3696d3cd5035e2bbb6a8b1b0572f8b7395a4cdfd0c625e", L"Intel" },
    { L"Luma", L"Luma\\Bin\\XeSS\\libxess_fg.dll", "ec5e0c65e075570c6ede72618bb666d0be0c2e10b2ea9762c0fe8cb8e375ab27", L"Intel" },
    { L"Luma", L"Luma\\Bin\\DXC\\dxcompiler.dll", "5da37a35d53123274e2e4e7e247148350871df8ae9ecc05778bf2ac2057932be", L"Microsoft" },
    { L"Luma", L"Luma\\Bin\\DXC\\dxil.dll", "ba2f78f784b39b6e1af3a90ec99ab794953b09f4f617a5db765f800bec22d360", L"Microsoft" },
    // RHI's patched DLSS 5 runtime for RTX 20-40 (not NVIDIA-signed): 310.9.16
    { L"NVIDIA", L"nvngx_dlssnr.dll", "cdfa6c1ec784867182164c7836f324f087b5c9f374d0c9fe46f54999feabf3ed", L"DLSS-NR 310.9.16 patched" },
};
// The newest audited build of a mod (its Known "what") and where it is, when an older one is still recognized.
struct Newest { const wchar_t* mod; const wchar_t* build; const wchar_t* where; };
static const Newest NEWEST[] = {
    { L"Luma", L"3.1, Nexus 2026-12-13", L"Luma 3.1 on Nexus" },
};
// A KNOWN label that names who made a bundled file (ReShade inside Luma, Microsoft's DXC), not the mod's own build.
static bool is_vendor_build(const wchar_t* what) {
    for (const wchar_t* v : { L"ReShade", L"Microsoft", L"AMD", L"Intel", L"NVIDIA" })
        if (!wcsncmp(what, v, wcslen(v))) return true;
    return false;
}
static const Newest* newer_build(const wchar_t* mod, const wstr& build) {
    if (build.empty()) return nullptr;
    for (const Newest& n : NEWEST) if (ieq(n.mod, mod) && !ieq(n.build, build)) return &n;
    return nullptr;
}
static const wchar_t* const PROGRAM_EXT[] = { L"*.exe", L"*.bat", L"*.cmd", L"*.ps1", L"*.vbs", L"*.js", L"*.msi", L"*.scr", L"*.com",
                                              L"*.reg", L"*.lnk", L"*.hta", L"*.jar", nullptr };
static const wchar_t* const DOC_EXT[] = { L"*.txt", L"*.md", L"*.pdf", L"*.url", L"*.htm*", L"*.jpg", L"*.jpeg", L"*.png", L"*.webp",
                                          L"*.gif", L"LICENSE*", L"README*", L"*.json", nullptr };
static const wchar_t* const ARCHIVE_EXT[] = { L"*.zip", L"*.7z", L"*.rar", nullptr };
static const wchar_t* const BINARY_EXT[] = { L"*.dll", L"*.addon", L"*.addon64", L"*.asi", L"*.exe", nullptr };

// The Mods folder: Materia's own Mods\ or a folder the user picked (Materia.ini [Materia] Mods=), which can live
// anywhere and be reused. Inside it a mod sits in a folder named after its id, or in any folder: then Materia
// recognizes it by its files (detect_library).
static wstr g_mods_cfg;                                      // the picked folder, with '\\'; empty = Materia's own
static wstr materia_ini() { return app_ini(); }
static wstr mods_dir() { return g_mods_cfg.empty() ? g_self_dir + L"Mods\\" : g_mods_cfg; }
static int mod_index(const wstr& id);
static bool dev_path(const wstr& r);
static void walk(const wstr& dir, const wstr& rel, std::vector<wstr>& out, int depth);
static bool wild_any(const wchar_t* list, const wstr& s);
static bool wild(const wchar_t* p, const wchar_t* s);
static std::vector<wstr> split(const wchar_t* list, wchar_t sep);
// Which mod a folder holds, by the files that identify each mod. Most specific first: dxgi.dll alone is ReShade,
// with Luma's files it is Luma; the NVIDIA files of a Luma download belong to Luma.
static bool sha256_file(const wstr& p, str& hex);
static wstr file_part(const wstr& p);
static int detect_folder(const wstr& dir) {
    std::vector<wstr> all; walk(dir, L"", all, 0);
    std::vector<wstr> names;
    for (const wstr& r : all) if (!dev_path(r)) { size_t p = r.find_last_of(L'\\'); names.push_back(p == wstr::npos ? r : r.substr(p + 1)); }
    auto has = [&](const wstr& pat) { for (const wstr& n : names) if (wild(pat.c_str(), n.c_str())) return true; return false; };
    for (const wstr& r : all)                                   // Luma 3.x: Luma\Bin\DXC (it also carries Streamline and DLSS)
        if (wild(L"*Bin\\DXC\\dxcompiler.dll", r.c_str())) return mod_index(L"Luma");
    if (has(L"Luma*.addon*")) return mod_index(L"Luma");        // the retired ReShade-based Luma: its row says so
    static const wchar_t* const ORDER[] = { L"Luma", L"RenoDX", L"Async", L"FF7RemakeFix", L"SCSKiller", L"NVIDIA", L"ReShade" };
    for (const wchar_t* id : ORDER) {
        int m = mod_index(id);
        if (m < 0 || !MODS[m].main) continue;
        bool all_main = true;
        for (const wstr& need : split(MODS[m].main, L';')) {
            bool f = false;
            for (const wstr& alt : split(need.c_str(), L'|')) if (has(alt)) f = true;
            if (!f) all_main = false;
        }
        if (all_main) return m;
    }
    return -1;
}
static bool flat_mod(const ModDef& d) { return ieq(d.id, L"NVIDIA"); }
static std::vector<wstr> g_found;                            // per mod: detected folder in the library, or empty
static std::vector<wstr> g_nvidia_found;                     // every detected folder of NVIDIA files: that row reads them all
static ULONGLONG g_found_at = 0;
static void detect_library(bool force = false) {
    if (!force && g_found.size() == (size_t)MOD_COUNT && GetTickCount64() - g_found_at < 1500) return;
    g_found.assign(MOD_COUNT, wstr()); g_nvidia_found.clear();
    std::vector<ULONGLONG> when(MOD_COUNT, 0);
    for (const wstr& n : list_dir(mods_dir(), L"*", true)) {
        wstr p = mods_dir() + n + L"\\";
        if (!is_dir(p) || mod_index(n) >= 0 || n[0] == L'_') continue;   // folders named after a mod are that mod's;
                                                                           // _adding: Materia's own
        int m = detect_folder(p);
        if (m < 0) continue;
        if (flat_mod(MODS[m])) g_nvidia_found.push_back(p);
        WIN32_FILE_ATTRIBUTE_DATA fa = {};
        GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &fa);
        ULONGLONG t = ((ULONGLONG)fa.ftLastWriteTime.dwHighDateTime << 32) | fa.ftLastWriteTime.dwLowDateTime;
        if (g_found[m].empty() || t > when[m]) { g_found[m] = p; when[m] = t; }   // several: the newest folder
    }
    g_found_at = GetTickCount64();
}
// The subfolders of the Mods folder 'dir' that are mods: named after one and, with 'recognized', any folder whose files
// are a mod's. Everything else in a picked folder is the user's own, and so is the DLSS folder: other games use it too.
static wstr g_dlss_cfg;
static std::vector<wstr> mod_folders(const wstr& dir, bool recognized) {
    std::vector<wstr> v;
    for (const wstr& n : list_dir(dir, L"*", true)) {
        wstr p = with_slash(dir) + n + L"\\";
        int m = mod_index(n);
        if (ieq(g_dlss_cfg.substr(0, full_path(p).size()), full_path(p))) continue;
        if (is_dir(p) && (m >= 0 ? MODS[m].kind != K_STATUS : recognized && n[0] != L'_' && detect_folder(p) >= 0)) v.push_back(n);
    }
    return v;
}
// DLSS folder: one folder for NVIDIA's DLSS files that every game can share (DLSSX output: SR, RR, FG), kept apart
// from the Mods folder (Materia.ini [Materia] DLSS=, g_dlss_cfg). The NVIDIA files row reads it beside Mods\NVIDIA: newest wins.
static wstr mod_dir(int m) {
    wstr own = mods_dir() + MODS[m].id + L"\\";
    if (is_dir(own) && !list_dir(own, L"*", true).empty()) return own;
    detect_library();
    return g_found[m].empty() ? own : g_found[m];
}
static void load_mods_folder() {
    g_mods_cfg.clear(); g_dlss_cfg.clear();
    for (const wstr& f : { materia_ini(), shared_ini() }) {
        wstr b = ini_read(f, L"Materia", L"DLSS");
        if (!b.empty() && is_dir(b)) { g_dlss_cfg = with_slash(full_path(b)); break; }
    }
    for (const wstr& f : { materia_ini(), shared_ini() }) {
        wstr b = ini_read(f, L"Materia", L"Mods");
        if (!b.empty() && is_dir(b)) { g_mods_cfg = with_slash(full_path(b)); break; }
    }
    g_found.clear();
}
static void retire_mod_folders();
static void set_mods_folder(const wstr& p) {
    wstr v = p.empty() || ieq(with_slash(full_path(p)), g_self_dir + L"Mods\\") ? wstr() : with_slash(full_path(p));
    shared_put(L"Materia", L"Mods", v.empty() ? nullptr : v.c_str());
    g_mods_cfg = v; g_found.clear();
    retire_mod_folders();
}
// "Mods\\Luma" or "Mods\\Luma-Final_Fantasy_VII_Remake": the mod's folder as the user sees it.
static void set_dlss_folder(const wstr& p) {
    wstr v = p.empty() ? wstr() : with_slash(full_path(p));
    shared_put(L"Materia", L"DLSS", v.empty() ? nullptr : v.c_str());
    g_dlss_cfg = v;
}
static wstr mod_label(int m) {
    wstr d = mod_dir(m); d.pop_back();
    if (!ieq(d.substr(0, mods_dir().size()), mods_dir())) return d;     // a picked folder elsewhere
    return L"Mods\\" + d.substr(d.find_last_of(L'\\') + 1);
}
// Rows retired in 4.17: DLSS updates, NVIDIA Streamline and DLSS-NR became NVIDIA files (their downloads move into
// Mods\NVIDIA); the empty folders of OptiScaler, the DLSS 5 add-on and FOV Plus go. A folder with files is left alone.
static const wchar_t* const NVIDIA_OLD[] = { L"DLSS", L"Streamline", L"DLSS-NR" };
static const wchar_t* const RETIRED[] = { L"OptiScaler", L"DLSS5", L"FOVPlus", L"AsyncPSO" };
static void retire_mod_folders() {
    for (const wchar_t* id : NVIDIA_OLD) {
        wstr from = mods_dir() + id, to = mods_dir() + L"NVIDIA\\" + id;
        if (!is_dir(from) || (!g_dlss_cfg.empty() && ieq(g_dlss_cfg.substr(0, from.size() + 1), from + L"\\"))) continue;   // the DLSS folder stays put
        if (list_dir(from + L"\\", L"*", true).empty()) RemoveDirectoryW(from.c_str());
        else if (!exists(to) && mkdirs(mods_dir() + L"NVIDIA\\") && move_any(from, to)) g_found.clear();
    }
    for (const wchar_t* id : RETIRED) {
        wstr d = mods_dir() + id;
        if (is_dir(d) && list_dir(d + L"\\", L"*", true).empty()) RemoveDirectoryW(d.c_str());
    }
}
// ff7r_loader.ini [Mods]: an old NVIDIA row that was on turns NVIDIA files on; retired rows' keys go.
static void retire_mod_keys() {
    if (!is_file(g_ini)) return;
    bool nv = false;
    auto drop = [](const wchar_t* id) {
        wstr v = ini_get(L"Mods", id, L"?");
        if (v != L"?") WritePrivateProfileStringW(L"Mods", id, nullptr, g_ini.c_str());
        return v == L"1";
    };
    for (const wchar_t* id : NVIDIA_OLD) if (drop(id)) nv = true;
    for (const wchar_t* id : RETIRED) drop(id);
    if (nv && ini_get(L"Mods", L"NVIDIA", L"").empty()) ini_set(L"Mods", L"NVIDIA", L"1");
}
static wstr state_dir() { return g_game + L"materia\\"; }
static wstr paks_dir() { return full_path(g_game + L"..\\..\\Content\\Paks\\~mods\\"); }
static wstr file_part(const wstr& p) { size_t s = p.find_last_of(L"\\/"); return s == wstr::npos ? p : p.substr(s + 1); }
static wstr parent_of(const wstr& p) { size_t s = p.find_last_of(L'\\'); return s == wstr::npos ? wstr() : p.substr(0, s); }

// Wildcards: '*' matches any run of characters (path separators too), '?' one character. Case-insensitive.
static bool wild(const wchar_t* p, const wchar_t* s) {
    const wchar_t *star = nullptr, *ss = nullptr;
    while (*s) {
        if (*p == L'*') { star = p++; ss = s; continue; }
        if (*p == L'?' || towlower(*p) == towlower(*s)) { ++p; ++s; continue; }
        if (star) { p = star + 1; s = ++ss; continue; }
        return false;
    }
    while (*p == L'*') ++p;
    return !*p;
}
static std::vector<wstr> split(const wchar_t* list, wchar_t sep) {
    std::vector<wstr> r; if (!list) return r;
    wstr cur;
    for (const wchar_t* c = list; ; ++c) {
        if (!*c || *c == sep) { if (!cur.empty()) r.push_back(cur); cur.clear(); if (!*c) break; }
        else cur += *c;
    }
    return r;
}
static bool wild_any(const wchar_t* list, const wstr& s) { for (const wstr& p : split(list, L';')) if (wild(p.c_str(), s.c_str())) return true; return false; }

// SHA-256 of a file, cached by size and write time (the Mods folders are re-checked on every refresh). Big files (DLSS
// runtimes, Luma) are remembered in Data\checked.txt too, so Materia opens without reading them all again.
struct HashEntry { unsigned long long size, time; str hex; int nvidia = -1; };   // nvidia: signed by NVIDIA (1), not (0, asked again next time), not asked yet (-1)
static std::map<wstr, HashEntry> g_hash_cache;
static bool g_hash_new = false;                                    // something to save
static const unsigned long long HASH_KEEP = 1 << 20;
static wstr hash_file() { return g_self_dir + L"Data\\checked.txt"; }
static void load_hashes() {
    str d; if (!read_file(hash_file(), d)) return;
    wstr t = widen(d);
    for (const wstr& line : split(t.c_str(), L'\n')) {               // size, time, SHA-256, NVIDIA, path
        std::vector<wstr> f = split(line.c_str(), L'\t');
        if (f.size() == 5 && f[2].size() == 64 && f[4].size() > 1)
            g_hash_cache[f[4].substr(0, f[4].size() - 1)] = { _wcstoui64(f[0].c_str(), nullptr, 10), _wcstoui64(f[1].c_str(), nullptr, 10), narrow(f[2]), _wtoi(f[3].c_str()) };
    }
}
static void save_hashes() {
    if (!g_hash_new || !is_dir(g_self_dir + L"Data")) return;
    g_hash_new = false;
    str d;
    for (const auto& e : g_hash_cache)
        if (e.second.size >= HASH_KEEP && is_file(e.first))
            d += narrow(fmt(L"%llu\t%llu\t", e.second.size, e.second.time)) + e.second.hex +
                 narrow((e.second.nvidia == 1 ? L"\t1\t" : L"\t-1\t") + e.first) + "\r\n";
    write_file(hash_file(), d);
}
static bool sha256_file(const wstr& p, str& hex) {
    WIN32_FILE_ATTRIBUTE_DATA fa;
    if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &fa)) return false;
    unsigned long long size = ((unsigned long long)fa.nFileSizeHigh << 32) | fa.nFileSizeLow,
                       time = ((unsigned long long)fa.ftLastWriteTime.dwHighDateTime << 32) | fa.ftLastWriteTime.dwLowDateTime;
    static bool loaded = false; if (!loaded) { loaded = true; load_hashes(); }
    wstr key = lower(p);
    auto it = g_hash_cache.find(key);
    if (it != g_hash_cache.end() && it->second.size == size && it->second.time == time) { hex = it->second.hex; return true; }
    // Streamed in 1 MB blocks: DLSS runtimes are over 256 MB.
    HANDLE f = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    BCRYPT_ALG_HANDLE a = nullptr; BCRYPT_HASH_HANDLE h = nullptr; unsigned char out[32]; bool ok = false;
    if (BCryptOpenAlgorithmProvider(&a, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0) {
        if (BCryptCreateHash(a, &h, nullptr, 0, nullptr, 0, 0) == 0) {
            std::vector<unsigned char> buf(1 << 20); DWORD got = 0; ok = true;
            while (ok && ReadFile(f, buf.data(), (DWORD)buf.size(), &got, nullptr) && got) ok = BCryptHashData(h, buf.data(), got, 0) == 0;
            ok = ok && BCryptFinishHash(h, out, 32, 0) == 0;
            BCryptDestroyHash(h);
        }
        BCryptCloseAlgorithmProvider(a, 0);
    }
    CloseHandle(f);
    hex.clear(); if (!ok) return false;
    char b[3]; for (unsigned char c : out) { snprintf(b, sizeof(b), "%02x", c); hex += b; }
    g_hash_cache[key] = { size, time, hex };
    if (size >= HASH_KEEP) g_hash_new = true;
    return true;
}
// After a copy or a move (file or folder): what was checked at 'from' counts at 'to', so big files aren't read again.
// Size and time are compared as always, so a file that changed since is still read.
static void carry_checks(const wstr& from, const wstr& to) {
    wstr a = lower(from), b = lower(to);
    std::vector<std::pair<wstr, HashEntry>> add;
    for (auto it = g_hash_cache.lower_bound(a); it != g_hash_cache.end() && it->first.compare(0, a.size(), a) == 0; ++it)
        if (it->first.size() == a.size() || a.back() == L'\\' || it->first[a.size()] == L'\\') add.push_back({ b + it->first.substr(a.size()), it->second });
    for (const auto& e : add) { g_hash_cache[e.first] = e.second; if (e.second.size >= HASH_KEEP) g_hash_new = true; }
}
// File version from the VERSIONINFO resource (0 = none), as 16-bit parts major.minor.build.revision. The file is
// mapped as data only: no code of it runs (Materia.exe sits next to the loader's version.dll, so no version.lib).
static std::map<wstr, std::pair<unsigned long long, unsigned long long>> g_ver_cache;   // path -> write time, version
static unsigned long long file_version(const wstr& p) {
    WIN32_FILE_ATTRIBUTE_DATA fa;
    if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &fa)) return 0;
    unsigned long long t = ((unsigned long long)fa.ftLastWriteTime.dwHighDateTime << 32) | fa.ftLastWriteTime.dwLowDateTime;
    wstr key = lower(p);
    auto it = g_ver_cache.find(key);
    if (it != g_ver_cache.end() && it->second.first == t) return it->second.second;
    unsigned long long v = 0;
    HMODULE m = LoadLibraryExW(p.c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if (m) {
        HRSRC r = FindResourceW(m, MAKEINTRESOURCEW(1), MAKEINTRESOURCEW(16));       // VS_VERSION_INFO, RT_VERSION
        HGLOBAL g = r ? LoadResource(m, r) : nullptr;
        const unsigned char* b = g ? (const unsigned char*)LockResource(g) : nullptr;
        DWORD n = r ? SizeofResource(m, r) : 0;
        for (DWORD i = 0; b && i + 16 <= n; i += 4)                                    // VS_FIXEDFILEINFO, 32-bit aligned
            if (*(const DWORD*)(b + i) == 0xFEEF04BD) {
                DWORD ms = *(const DWORD*)(b + i + 8), ls = *(const DWORD*)(b + i + 12);
                v = ((unsigned long long)ms << 32) | ls;
                break;
            }
        FreeLibrary(m);
    }
    g_ver_cache[key] = { t, v };
    return v;
}
static wstr version_text(unsigned long long v) {
    if (!v) return L"";
    unsigned a = (unsigned)(v >> 48), b = (unsigned)(v >> 32) & 0xFFFF, c = (unsigned)(v >> 16) & 0xFFFF, d = (unsigned)v & 0xFFFF;
    return d ? fmt(L"%u.%u.%u.%u", a, b, c, d) : fmt(L"%u.%u.%u", a, b, c);
}
// NVIDIA's DLSS runtimes, by file name: Super Resolution, Frame Generation, Ray Reconstruction, DLSS 5 (Neural Rendering).
static const wchar_t* ngx_feature(const wstr& name) {
    if (ieq(name, L"nvngx_dlss.dll")) return L"SR";
    if (ieq(name, L"nvngx_dlssg.dll")) return L"FG";
    if (ieq(name, L"nvngx_dlssd.dll")) return L"RR";
    if (ieq(name, L"nvngx_dlssnr.dll")) return L"NR";
    return nullptr;
}
static bool nvidia_signature_ok(const wstr& file) {   // valid Authenticode signature, by NVIDIA Corporation
    WINTRUST_FILE_INFO fi = {}; fi.cbStruct = sizeof(fi); fi.pcwszFilePath = file.c_str();
    WINTRUST_DATA wd = {}; wd.cbStruct = sizeof(wd); wd.dwUIChoice = WTD_UI_NONE; wd.fdwRevocationChecks = WTD_REVOKE_NONE;
    wd.dwUnionChoice = WTD_CHOICE_FILE; wd.pFile = &fi; wd.dwStateAction = WTD_STATEACTION_VERIFY; wd.dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL;
    GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    LONG r = WinVerifyTrust((HWND)INVALID_HANDLE_VALUE, &action, &wd);
    bool ok = false;
    if (r == 0) {
        CRYPT_PROVIDER_DATA* pd = WTHelperProvDataFromStateData(wd.hWVTStateData);
        CRYPT_PROVIDER_SGNR* sg = pd ? WTHelperGetProvSignerFromChain(pd, 0, FALSE, 0) : nullptr;
        CRYPT_PROVIDER_CERT* pc = sg ? WTHelperGetProvCertFromChain(sg, 0) : nullptr;
        wchar_t name[256] = L"";
        if (pc && pc->pCert && CertGetNameStringW(pc->pCert, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0, nullptr, name, 256) > 1)
            ok = _wcsnicmp(name, L"NVIDIA Corporation", 18) == 0;
    }
    wd.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust((HWND)INVALID_HANDLE_VALUE, &action, &wd);
    return ok;
}
static bool nvidia_signed(const wstr& file) {          // the same, remembered with the file's hash
    str h; if (!sha256_file(file, h)) return false;
    HashEntry& e = g_hash_cache[lower(file)];
    if (e.nvidia < 0) { e.nvidia = nvidia_signature_ok(file); if (e.nvidia && e.size >= HASH_KEEP) g_hash_new = true; }
    return e.nvidia == 1;
}
static void walk(const wstr& dir, const wstr& rel, std::vector<wstr>& out, int depth) {
    if (depth > 8) return;
    for (const wstr& n : list_dir(dir, L"*", true)) {
        wstr p = with_slash(dir) + n, r = rel.empty() ? n : rel + L"\\" + n;
        if (is_dir(p)) walk(p, r, out, depth + 1); else out.push_back(r);
    }
}

// What a mod's folder holds.
enum { SC_EMPTY, SC_ZIP, SC_MISSING, SC_WRONG, SC_OLD, SC_READY };   // SC_OLD: the retired ReShade-based Luma
struct ModItem { wstr src, rel, dest; bool checked = false, verified = false; };   // rel: its path in the mod as packed
                                                                                // dest: "G\<path in game folder>" or "P\<path in ~mods>"
struct ModScan {
    int state = SC_EMPTY;
    wstr root, missing, other, archive, build;
    std::vector<ModItem> items;
    std::vector<wstr> unknown, programs, unverified, loose;   // loose: names of missing files found loose in the Mods folder
    int verified = 0, approved = 0;                           // approved: files the user chose to trust (Install anyway)
};
// Files the user installed although they were not on the audited list: their SHA-256 in Materia.ini [Approved].
static bool approved(const str& sha) {
    return !shared_get(L"Approved", widen(sha).c_str()).empty();
}
static void approve(const wstr& file, const wstr& what) {
    str h; if (sha256_file(file, h)) shared_put(L"Approved", widen(h).c_str(), what.c_str());
}
// NVIDIA files no FF7R route loads: Ray Reconstruction (dlssd) and the SDK's other runtimes.
static bool unused_ngx(const wstr& name) {
    return wild(L"nvngx_*.dll", name.c_str()) && !ieq(name, L"nvngx_dlss.dll") && !ieq(name, L"nvngx_dlssg.dll") && !ieq(name, L"nvngx_dlssnr.dll");
}
// A source-code zip of a Git LFS repository (NVIDIA's DLSS SDK) holds small text stubs instead of the DLLs.
static bool lfs_pointer(const wstr& p) {
    WIN32_FILE_ATTRIBUTE_DATA fa;
    if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &fa) || fa.nFileSizeHigh || fa.nFileSizeLow > 1024) return false;
    str a; return read_file(p, a) && a.compare(0, 24, "version https://git-lfs.") == 0;
}
// The NVIDIA files row takes its files by name from anywhere in its folder (and the DLSS folder) and installs them flat:
// the Streamline SDK keeps them in bin\x64, next to development builds that must not be used.
// A file's path as the user sees it: under the mod's root, or whole when it comes from the DLSS folder.
static wstr rel_to(const wstr& root, const wstr& src) { return ieq(src.substr(0, root.size()), root) ? src.substr(root.size()) : src; }
static wstr from_rel(const wstr& root, const wstr& r) { return r.size() > 2 && (r[1] == L':' || (r[0] == L'\\' && r[1] == L'\\')) ? r : root + r; }
static bool dev_path(const wstr& r) {
    for (const wstr& part : split(r.c_str(), L'\\'))
        if (ieq(part, L"development") || ieq(part, L"dev") || ieq(part, L"debug") || ieq(part, L"symbols") || ieq(part, L"x86") ||
            contains_i(part, L"arm64") || contains_i(part, L"aarch64")) return true;          // ARM builds don't load in an x64 game
    return false;
}
// One Apply scans (and hashes) each mod folder once: while a ScanOnce lives, scan_mod answers from it. It is
// emptied after a question to the user (time passed) and by trust_files (a trusted file reads differently).
static std::map<int, ModScan>* g_scans = nullptr;
struct ScanOnce { std::map<int, ModScan> kept; ScanOnce() { g_scans = &kept; } ~ScanOnce() { g_scans = nullptr; } };
static ModScan scan_dir(int m, const wstr& dir, bool library);
static ModScan scan_mod_now(int m) { return scan_dir(m, mod_dir(m), true); }
static ModScan scan_mod(int m) {
    if (!g_scans) return scan_mod_now(m);
    auto it = g_scans->find(m);
    if (it == g_scans->end()) it = g_scans->emplace(m, scan_mod_now(m)).first;
    return it->second;
}
// Parts of a download the game has no use for: neither installed nor reported.
static const wchar_t* const NOT_NEEDED = L"Luma\\Licenses\\*";
// What 'dir' holds of mod m. library: the other NVIDIA downloads in the Mods folder and the DLSS folder count too.
static ModScan scan_dir(int m, const wstr& dir, bool library) {
    ModScan s;
    const ModDef& d = MODS[m];
    if (d.kind == K_STATUS || !is_dir(dir)) return s;
    // Start where the mod's files start: skip single wrapper folders and a copy of the game's End\Binaries\Win64 layout.
    wstr root = dir;
    for (int depth = 0; depth < 4; ++depth) {
        if (is_dir(root + L"End\\Binaries\\Win64")) { root += L"End\\Binaries\\Win64\\"; break; }
        std::vector<wstr> e = list_dir(root, L"*", true);
        std::vector<wstr> real;
        for (const wstr& n : e) if (!matches(n, DOC_EXT) && !matches(n, ARCHIVE_EXT)) real.push_back(n);
        if (real.size() == 1 && is_dir(root + real[0]) && !wild_any(d.files, real[0] + L"\\x")) { root += real[0] + L"\\"; continue; }
        break;
    }
    s.root = root;
    // Luma 3.x packs dxgi.dll beside a Luma folder. When the Luma folder's insides sit here on their own (Bin, Shaders),
    // they are still Luma's: they go to <game>\Luma.
    bool inner = ieq(d.id, L"Luma") && !is_dir(root + L"Luma") && is_dir(root + L"Bin") && (is_dir(root + L"Shaders") || is_dir(root + L"Bin\\DXC"));
    auto packed = [&](const wstr& r) { return inner && !ieq(r, L"dxgi.dll") ? L"Luma\\" + r : r; };
    auto own = [&](const wstr& r) { return wild_any(d.files, flat_mod(d) ? file_part(r) : packed(r)); };   // one of d's files
    std::vector<wstr> all; walk(root, L"", all, 0);
    std::vector<wstr> outside; walk(dir, L"", outside, 0);
    for (const wstr& r : outside) {                     // programs anywhere in the folder are reported
        wstr name = file_part(r);
        if (matches(name, PROGRAM_EXT) && !wild_any(d.files, name)) s.programs.push_back(r);
        if (matches(name, ARCHIVE_EXT) && s.archive.empty()) s.archive = name;
    }
    std::vector<wstr> srcs;                             // every file, as a full path
    for (const wstr& r : all) srcs.push_back(root + r);
    if (library && flat_mod(d)) {                       // other NVIDIA downloads in the Mods folder and the DLSS folder add theirs
        detect_library();
        std::vector<wstr> dirs = g_nvidia_found; if (!g_dlss_cfg.empty()) dirs.push_back(g_dlss_cfg);
        for (const wstr& x : dirs) {
            if (ieq(x, dir) || ieq(x, root)) continue;
            std::vector<wstr> more; walk(x, L"", more, 0);
            for (const wstr& r : more) srcs.push_back(x + r);
        }
    }
    if (srcs.empty() && outside.empty()) return s;
    // The ReShade-based Luma (GitHub, Nexus 2231): retired. Its row says so and Install... takes Luma 3.x.
    if (ieq(d.id, L"Luma") && !inner) {
        bool addon = false, bin = false;
        for (const wstr& r : all) { if (wild(L"Luma*.addon*", file_part(r).c_str())) addon = true; if (wild(L"Luma\\Bin\\*", r.c_str())) bin = true; }
        if (addon && !bin) { s.state = SC_OLD; return s; }
    }
    for (const wstr& src : srcs) {
        wstr r = rel_to(root, src), name = file_part(r);
        bool flat = flat_mod(d);
        if (wild_any(NOT_NEEDED, packed(r))) continue;
        if (flat && unused_ngx(name)) continue;                                  // Ray Reconstruction etc.: the game has no use for them
        if (matches(name, BINARY_EXT) && lfs_pointer(src)) { s.unknown.push_back(r + L" (Git LFS placeholder, not the file)"); continue; }
        if (flat && (dev_path(r) || !wild_any(d.files, name))) {                  // SDK: headers, docs, debug builds
            if (r.find(L'\\') == wstr::npos && !matches(name, DOC_EXT) && !matches(name, ARCHIVE_EXT) && !matches(name, PROGRAM_EXT))
                s.unknown.push_back(r);
            continue;
        }
        if (own(r) && !matches(name, ARCHIVE_EXT)) {
            ModItem it; it.src = src; it.rel = packed(r);
            wstr dr = flat ? name : it.rel;
            if (ieq(name, L"ReShade64.dll")) dr = L"dxgi.dll";                   // ReShade's own name -> its proxy name
            bool dup = false;
            for (ModItem& o : s.items)
                if (ieq(o.dest, L"G\\" + dr)) {
                    dup = true;                                  // several versions of one NVIDIA file: the newest is used
                    if (flat && file_version(it.src) > file_version(o.src)) o.src = it.src;
                }
            if (dup) continue;
            it.dest = L"G\\" + dr;
            s.items.push_back(it);
        } else if (!matches(name, DOC_EXT) && !matches(name, ARCHIVE_EXT) && !matches(name, PROGRAM_EXT)) s.unknown.push_back(r);
    }
    for (const wstr& need : split(d.main, L';')) {
        bool found = false;
        for (const wstr& alt : split(need.c_str(), L'|'))
            for (const ModItem& it : s.items) if (wild(alt.c_str(), file_part(it.src).c_str())) found = true;
        if (!found) {
            s.missing += (s.missing.empty() ? L"" : L", ") + need;
            for (const wstr& alt : split(need.c_str(), L'|'))           // a file that belongs here, loose in the Mods folder
                if (!s.items.empty() && alt.find(L'*') == wstr::npos && is_file(mods_dir() + alt)) { s.loose.push_back(alt); break; }
        }
    }
    if (!s.missing.empty()) {
        s.state = s.items.empty() && !s.archive.empty() && s.unknown.empty() ? SC_ZIP : SC_MISSING;
        // Files of another mod in this folder? Files this mod packs itself never count (Luma 3.x carries Streamline and DLSS).
        for (int o = 0; o < MOD_COUNT && s.state == SC_MISSING && s.loose.empty(); ++o) {
            if (o == m || MODS[o].kind != K_FILES) continue;
            bool all_main = true;
            for (const wstr& need : split(MODS[o].main, L';')) {
                bool f = false;
                for (const wstr& alt : split(need.c_str(), L'|'))
                    for (const wstr& r : all)
                        if (wild(alt.c_str(), file_part(r).c_str()) && !own(r)) f = true;
                if (!f) all_main = false;
            }
            if (all_main) { s.state = SC_WRONG; s.other = MODS[o].id; }
        }
        if (s.state == SC_MISSING && s.items.empty() && s.unknown.empty() && s.archive.empty()) s.state = SC_EMPTY;
        return s;
    }
    s.state = SC_READY;
    // Verification: audited SHA-256 where Materia has one, NVIDIA's signature for NVIDIA files.
    for (ModItem& it : s.items) {
        wstr rel = it.rel, name = file_part(rel);
        if (!matches(name, BINARY_EXT)) continue;
        it.checked = true;
        str h; sha256_file(it.src, h);
        for (const Known& k : KNOWN)
            if (ieq(k.mod, d.id) && (ieq(k.file, rel) || (flat_mod(d) && ieq(k.file, name))) && h == k.sha) {
                it.verified = true;
                bool is_main = false;                                          // main = "a|b;c": every ';' part, either '|' side
                for (const wstr& need : split(d.main, L';')) for (const wstr& alt : split(need.c_str(), L'|')) if (wild(alt.c_str(), name.c_str())) is_main = true;
                if (s.build.empty() && is_main && !is_vendor_build(k.what) && !flat_mod(d)) s.build = k.what;
            }
        if (!it.verified && (wild(L"nvngx_*.dll", name.c_str()) || wild(L"sl.*.dll", name.c_str())) && nvidia_signed(it.src))
            it.verified = true;
        if (!it.verified && !h.empty() && approved(h)) { it.verified = true; ++s.approved; }
        if (it.verified) ++s.verified; else s.unverified.push_back(rel_to(root, it.src));   // as on disk: trust_files approves these
    }
    if (flat_mod(d) && s.build.empty()) {                           // e.g. "SR 310.6.0, FG 310.5.3, Streamline 2.14.16"
        for (const ModItem& it : s.items) {
            const wchar_t* f = ieq(file_part(it.src), L"sl.interposer.dll") ? L"Streamline" : ngx_feature(file_part(it.src));
            wstr v = f ? version_text(file_version(it.src)) : wstr();
            if (!v.empty()) s.build += (s.build.empty() ? L"" : L", ") + wstr(f) + L" " + v;
        }
    }
    return s;
}
static wstr list_text(const std::vector<wstr>& v, size_t most = 3) {
    wstr t;
    for (size_t i = 0; i < v.size() && i < most; ++i) t += (i ? L", " : L"") + v[i];
    if (v.size() > most) t += fmt(L" and %d more", (int)(v.size() - most));
    return t;
}
static bool mod_on(int m) { wstr v = ini_get(L"Mods", MODS[m].id, L""); return !v.empty() && v != L"0"; }
static void set_mod_on(int m, bool on) { ini_set(L"Mods", MODS[m].id, on ? L"1" : L"0"); }
static bool vanilla_mode() { return ini_get(L"Configurator", L"Vanilla", L"0") == L"1"; }

// ---- installed.txt
struct Owned { wstr mod, dest; str sha; };          // sha: of the source copy (the file may since hold the user's edits)
struct Backed { wstr dest, saved; };                // saved: path under <game>\materia\ of the file Materia replaced
struct State { std::vector<Owned> files; std::vector<Backed> backups; wstr profile; bool unread = false; };   // unread: there, but not readable now
// A relative path that stays in the folder it is added to. The list sits in the game folder, where anything can change
// it, and its paths are moved and deleted: a line that points anywhere else is skipped.
static bool inner_path(const wstr& p) {
    if (p.empty() || p.find_first_of(L":/*?\"<>|") != wstr::npos) return false;
    for (size_t a = 0; a <= p.size();) {
        size_t e = p.find(L'\\', a); if (e == wstr::npos) e = p.size();
        wstr part = p.substr(a, e - a); a = e + 1;
        if (part.empty() || part.back() == L'.' || part.back() == L' ') return false;   // "..", and names Windows would shorten
    }
    return true;
}
static bool inner_name(const wstr& n) { return inner_path(n) && n.find(L'\\') == wstr::npos; }
static bool good_dest(const wstr& d) { return d.size() > 2 && (d[0] == L'G' || d[0] == L'P') && d[1] == L'\\' && inner_path(d.substr(2)); }
static State read_state() {
    State st; str a;
    const wstr file = state_dir() + L"installed.txt";
    if (!read_file(file, a)) { st.unread = exists(file); return st; }
    wstr t = widen(a);
    for (size_t p = 0; p < t.size();) {
        size_t e = t.find(L'\n', p); if (e == wstr::npos) e = t.size();
        wstr line = t.substr(p, e - p); p = e + 1;
        if (!line.empty() && line.back() == L'\r') line.pop_back();
        std::vector<wstr> f; size_t a0 = 0;
        for (size_t k; (k = line.find(L'\t', a0)) != wstr::npos; a0 = k + 1) f.push_back(line.substr(a0, k - a0));
        f.push_back(line.substr(a0));
        if (f[0] == L"F" && f.size() >= 4 && inner_name(f[1]) && good_dest(f[2])) st.files.push_back({ f[1], f[2], narrow(f[3]) });
        else if (f[0] == L"B" && f.size() >= 3 && good_dest(f[1]) && inner_path(f[2]) && ieq(f[2].substr(0, 7), L"backup\\")) st.backups.push_back({ f[1], f[2] });
        else if (f[0] == L"R" && f.size() >= 2 && inner_name(f[1])) st.profile = f[1];
    }
    return st;
}
static bool write_state(const State& st) {
    str o = "# Materia: files it put in the game (F mod dest sha256-of-source), originals it kept (B dest saved), ReShade profile (R)\r\n";
    for (const Owned& f : st.files) o += narrow(L"F\t" + f.mod + L"\t" + f.dest + L"\t") + f.sha + "\r\n";
    for (const Backed& b : st.backups) o += narrow(L"B\t" + b.dest + L"\t" + b.saved) + "\r\n";
    if (!st.profile.empty()) o += narrow(L"R\t" + st.profile) + "\r\n";
    wstr p = state_dir() + L"installed.txt";
    if (st.files.empty() && st.backups.empty() && st.profile.empty()) { DeleteFileW((p + L".tmp").c_str()); DeleteFileW(p.c_str()); return true; }
    return mkdirs(state_dir()) && write_swapped(p, o);
}
static bool mod_installed(int m, const State& st) { for (const Owned& f : st.files) if (ieq(f.mod, MODS[m].id)) return true; return false; }
static void mlog(const wstr& line) {
    wstr p = state_dir() + L"materia.log";
    if (!mkdirs(state_dir())) return;
    WIN32_FILE_ATTRIBUTE_DATA fa;
    if (GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &fa) && fa.nFileSizeLow > 512 * 1024) {   // keeps the newest half
        str d; if (read_file(p, d) && d.size() > 256 * 1024) write_file(p, d.substr(d.size() - 256 * 1024));
    }
    HANDLE h = CreateFileW(p.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    str d = narrow(stamp() + L"  " + line) + "\r\n"; DWORD n = 0;
    WriteFile(h, d.data(), (DWORD)d.size(), &n, nullptr);
    CloseHandle(h);
}
static wstr dest_path(const wstr& d) { return (d[0] == L'P' ? paks_dir() : g_game) + d.substr(2); }
static int find_owned(const State& st, const wstr& dest) { for (size_t i = 0; i < st.files.size(); ++i) if (ieq(st.files[i].dest, dest)) return (int)i; return -1; }
static int find_backed(const State& st, const wstr& dest) { for (size_t i = 0; i < st.backups.size(); ++i) if (ieq(st.backups[i].dest, dest)) return (int)i; return -1; }
static bool copy_file(const wstr& src, const wstr& dst) {
    if (!mkdirs(parent_of(dst))) return false;
    SetFileAttributesW(dst.c_str(), FILE_ATTRIBUTE_NORMAL);
    if (CopyFileW(src.c_str(), dst.c_str(), FALSE)) { carry_checks(src, dst); return true; }
    note_error(); return false;
}
static bool test_stop(const wchar_t* at) {                              // tests: MATERIA_TEST_STOP names a point where the run ends, as a crash would
    wchar_t e[64]; DWORD n = GetEnvironmentVariableW(L"MATERIA_TEST_STOP", e, 64);
    return n && n < 64 && !wcscmp(e, at);
}
static bool move_file(const wstr& src, const wstr& dst) {
    if (!mkdirs(parent_of(dst))) return false;
    if (move_any(src, dst)) { carry_checks(src, dst); return true; }
    note_error(); return false;
}
// Moves the game's file 'dest' (at 'p') into materia\\backup. It goes on record first, so a run that stops half way
// still knows the original (a record whose file never arrived is dropped by the next sync).
static bool keep_original(State& st, const wstr& dest, const wstr& p) {
    wstr saved = unique_path(state_dir() + L"backup\\" + dest).substr(state_dir().size());
    st.backups.push_back({ dest, saved });
    if (write_state(st) && move_file(p, state_dir() + saved)) { mlog(L"kept original " + dest + L" -> materia\\" + saved); return true; }
    st.backups.pop_back();
    return false;
}
static const wchar_t* const CONFIG_EXT[] = { L"*.ini", L"*.cfg", L"*.json", L"*.yml", L"*.toml", nullptr };
static bool is_config(const wstr& p) { return matches(file_part(p), CONFIG_EXT); }

// ---- what the game folder should hold
struct Want {
    wstr dest, src; int mod;
    bool held = false;                                 // comes from a mod folder with files nobody checked
    wstr alt_src = {}; int alt_mod = -1;               // the file it took the place of (Luma's own DLSS): used while this one is held
};
struct Held { int mod; wstr root; std::vector<wstr> files; };   // files: the unchecked ones, as paths under root
static const wchar_t* const RESHADE_PROFILE[] = { L"ReShade.ini", L"ReShade.ini.bak", L"ReShadePreset.ini", L"ReShade.log", L"ReShade64.log", L"dxgi.log", nullptr };
static bool active_in(int m, int stack) { return (MODS[m].modes & STACK_MASK[stack]) && MODS[m].kind == K_FILES; }
// The retired ReShade-based Luma, put in the game by an older Materia: its add-on is on the list.
static bool old_luma_installed(const State& st) {
    for (const Owned& f : st.files) if (ieq(f.mod, L"Luma") && wild(L"G\\Luma*.addon*", f.dest.c_str())) return true;
    return false;
}
// Which enabled mods go into the game in 'stack' (use), and why one stays out: nothing in this mode loads it. why[m]:
// a few words for the Mods list; notes: a sentence for Apply. 'assume' counts as ready (the list asks what would
// happen if that mod were added). A mod whose download is gone but whose files are in the game counts too: sync_mods
// keeps them, so what it loads (NVIDIA files, ReShade) has to stay as well.
static void decide_use(int stack, const ModScan* sc, const State& st, const bool* on, int assume, bool* use, wstr* why, wstr* notes) {
    int luma = mod_index(L"Luma"), reno = mod_index(L"RenoDX"), nv = mod_index(L"NVIDIA");
    for (int m = 0; m < MOD_COUNT; ++m)
        use[m] = on[m] && active_in(m, stack) && (m == assume || sc[m].state == SC_READY || (sc[m].state != SC_OLD && mod_installed(m, st) && !(m == luma && old_luma_installed(st))));
    auto out = [&](int m, const wchar_t* short_why, const wchar_t* note) {
        if (!use[m]) return;
        use[m] = false;
        if (why) why[m] = short_why;
        if (notes) say(*notes, note);
    };
    // NVIDIA files: Luma 3.x loads DLSS from Luma\Bin, RenoDX loads Streamline, DLSS and DLSS 5 (DX12).
    if (luma_mode(stack) && !use[luma]) out(nv, L"Needs Luma", L"NVIDIA files aren't used: in this mode only Luma loads them.");
    if (stack == ST_DX12 && !use[reno]) out(nv, L"Needs RenoDX", L"NVIDIA files aren't used: in this mode only RenoDX loads them.");
    int rs = mod_index(L"ReShade");                                  // ReShade: RenoDX's loader, or a ReShade64.dll beside Luma
    if (luma_mode(stack) && !use[luma]) out(rs, L"Needs Luma", L"ReShade isn't used: in this mode it runs beside Luma.");
    if (stack == ST_DX12 && !use[reno]) out(rs, L"Needs RenoDX", L"ReShade isn't used: in this mode it loads RenoDX.");
}
// A mod's files go into the game only when each one is audited, NVIDIA-signed or trusted by the user (Install asks).
// A download that changed since then is "held": its wants are marked, Apply asks again, and until the user says yes
// sync_mods leaves what is installed as it is. The mod still counts for everything else (ReShade route, add-ons).
static std::vector<Want> wanted(int stack, bool vanilla, wstr& notes, std::vector<ModScan>* scans_out = nullptr, std::vector<Held>* held_out = nullptr) {
    std::vector<Want> w;
    std::vector<ModScan> sc(MOD_COUNT);
    for (int m = 0; m < MOD_COUNT; ++m) sc[m] = scan_mod(m);
    if (scans_out) *scans_out = sc;
    if (vanilla) return w;
    auto put = [&](const wstr& dest, const wstr& src, int m) {
        for (Want& x : w) if (ieq(x.dest, dest)) {                              // later mods win (MODS order)...
            if (ngx_feature(file_part(dest)) && file_version(src) < file_version(x.src)) return;   // ...but never an older DLSS
            x.alt_src = x.src; x.alt_mod = x.mod; x.src = src; x.mod = m; return;
        }
        w.push_back({ dest, src, m });
    };
    wstr loader = g_self_dir + L"version.dll";
    wstr lv = loader_version(loader);
    if (!lv.empty() && lv != L"other" && !ieq(full_path(g_self_dir), full_path(g_game))) put(wstr(L"G\\") + LOADER_FILE, loader, 0);
    int luma = mod_index(L"Luma"), reno = mod_index(L"RenoDX"), rs = mod_index(L"ReShade"), nv = mod_index(L"NVIDIA");
    bool on[MOD_COUNT], use[MOD_COUNT];
    for (int m = 0; m < MOD_COUNT; ++m) on[m] = mod_on(m);
    const State st = read_state();
    decide_use(stack, sc.data(), st, on, -1, use, nullptr, &notes);
    auto owner = [&](const wstr& dest) { int o = find_owned(st, dest); return o < 0 ? -1 : mod_index(st.files[o].mod); };
    int async = mod_index(L"Async");
    for (int m = 0; m < MOD_COUNT; ++m) {
        if (!use[m] || m == rs || sc[m].state != SC_READY) continue;
        for (const ModItem& it : sc[m].items) {
            wstr name = file_part(it.dest);
            if (matches(name, RESHADE_PROFILE)) continue;                     // ReShade's own settings: see sync_profile
            if (m == nv && use[luma]) {                                       // Luma 3.x: DLSS where it loads it; it has its own Streamline
                if (!ieq(name, L"nvngx_dlss.dll") && !ieq(name, L"nvngx_dlssg.dll")) continue;
                wstr dest = wstr(L"G\\Luma\\Bin\\") + (ieq(name, L"nvngx_dlss.dll") ? L"DLSS\\" : L"Streamline\\") + name;
                if (sc[luma].state == SC_READY || owner(dest) != luma) put(dest, it.src, m);   // no download to compare with: Luma's own stays
                continue;
            }
            put(it.dest, it.src, m);
        }
    }
    if (use[luma] && mod_on(rs) && sc[rs].state == SC_READY) {                // Luma 3.x loads a ReShade64.dll beside it
        for (const ModItem& it : sc[rs].items) if (ieq(it.dest, L"G\\dxgi.dll")) { put(L"G\\ReShade64.dll", it.src, rs); break; }
    }
    if (use[reno]) {                                                          // RenoDX is a ReShade add-on
        wstr src;
        if (sc[rs].state == SC_READY) for (const ModItem& it : sc[rs].items) if (ieq(it.dest, L"G\\dxgi.dll")) src = it.src;
        int has = owner(L"G\\dxgi.dll");                                     // one that stays without its download
        if (!src.empty()) put(L"G\\dxgi.dll", src, mod_on(rs) ? rs : reno);
        else if (!(has == rs && mod_on(rs)) && !(has == reno && sc[reno].state != SC_READY)) say(notes, L"RenoDX needs ReShade, and none is in the Mods folder. Get it with Download, then Install\x2026 (ReShade row).");
    }
    if (scs_recorder()) {                                                     // SCSKiller's recorder owns d3d12/d3d11.dll
        for (size_t i = 0; i < w.size(); ++i)
            if (ieq(w[i].dest, L"G\\d3d12.dll") || ieq(w[i].dest, L"G\\d3d11.dll")) { w.erase(w.begin() + i); --i; }
        if (use[async]) {
            if (is_file(g_game + L"d3d12.scskiller-next.dll")) say_quiet(notes, L"SCSKiller's recorder runs in front of Async Shader Compile.");
            else say(notes, L"Async Shader Compile is paused while SCSKiller's recorder uses d3d12.dll. Turn the recorder off and Apply.");
        }
    }
    std::vector<int> from(w.size(), -1);                                      // the mod folder each file comes from
    std::vector<Held> held;
    for (size_t k = 0; k < w.size(); ++k)
        for (int m = 1; m < MOD_COUNT && from[k] < 0; ++m)
            for (const ModItem& it : sc[m].items) if (ieq(it.src, w[k].src)) {
                from[k] = m;
                if (!it.checked || it.verified) break;
                size_t h = 0; while (h < held.size() && held[h].mod != m) ++h;
                if (h == held.size()) held.push_back({ m, sc[m].root, {} });
                held[h].files.push_back(rel_to(sc[m].root, it.src));
                break;
            }
    for (size_t k = 0; k < w.size(); ++k)                                     // one unchecked file holds its whole folder: builds never mix
        for (const Held& h : held) if (from[k] == h.mod) w[k].held = true;
    if (held_out) *held_out = held;
    return w;
}
static void trust_files(const Held& h) {
    for (const wstr& r : h.files) approve(from_rel(h.root, r), wstr(MODS[h.mod].id) + L"\\" + (from_rel(h.root, r) == r ? file_part(r) : r));
    if (g_scans) g_scans->clear();
}
// Removes empty folders from 'dir' up to (not including) the game or ~mods folder.
static void prune_dirs(wstr dir) {
    wstr g = g_game.substr(0, g_game.size() - 1), p = paks_dir(); p.pop_back();
    while (!dir.empty() && !ieq(dir, g) && !ieq(dir, p) && dir.size() > g.size() / 2) {
        if (!list_dir(dir, L"*", true).empty() || !RemoveDirectoryW(dir.c_str())) break;
        dir = parent_of(dir);
    }
}
// ReShade keeps its settings (ReShade.ini...) in the game folder. Each mode keeps its own copy: the copy of a mode not in
// use, or of every mode when no ReShade is installed, waits in <game>\materia\reshade\<mode>.
// Settings of a ReShade the user had before Materia are originals: kept in backup like any replaced file (sync_mods
// puts them back when no ReShade of Materia's is left), and a mode's first profile starts as a copy of them.
// ReShade.ini's [INPUT] and [SCREENSHOT] (keys, screenshot key and folder) belong to the player, not to a mode: they
// follow from the mode's ReShade settings just left to the next one's.
static void carry_reshade_keys(const wstr& from_ini, const wstr& to_ini) {
    str a, b;
    if (!read_file(from_ini, a) || (a.size() >= 2 && (unsigned char)a[0] == 0xFF)) return;
    if (is_file(to_ini) && (!read_file(to_ini, b) || (b.size() >= 2 && (unsigned char)b[0] == 0xFF))) return;
    auto section = [](const str& d, const str& name, size_t& at, size_t& end) {
        str head = "[" + name + "]";
        at = d.compare(0, head.size(), head) == 0 ? 0 : d.find("\n" + head);
        if (at == str::npos) return false;
        if (at) ++at;
        end = d.find("\n[", at + 1); end = end == str::npos ? d.size() : end + 1;
        return true;
    };
    bool changed = false;
    for (const char* name : { "INPUT", "SCREENSHOT" }) {
        size_t a0, a1, b0, b1;
        if (!section(a, name, a0, a1)) continue;
        str sec = a.substr(a0, a1 - a0);
        if (sec.empty() || sec.back() != '\n') sec += "\r\n";
        if (section(b, name, b0, b1)) { if (b.compare(b0, b1 - b0, sec) == 0) continue; b.replace(b0, b1 - b0, sec); }
        else { if (!b.empty() && b.back() != '\n') b += "\r\n"; b += sec; }
        changed = true;
    }
    if (changed && write_swapped(to_ini, b)) mlog(L"ReShade keys carried over to " + to_ini);
}
static void sync_profile(State& st, const wstr& target) {
    wstr carry_from;                                                 // the ReShade.ini of the mode just left
    auto carry = [&] { if (!carry_from.empty()) carry_reshade_keys(carry_from, g_game + L"ReShade.ini"); };
    if (!ieq(st.profile, target)) {
        if (!st.profile.empty())
            for (const wstr& n : list_dir(g_game, L"*", false))
                if (matches(n, RESHADE_PROFILE)) move_file(g_game + n, state_dir() + L"reshade\\" + st.profile + L"\\" + n);
        if (!target.empty()) {
            if (st.profile.empty())
                for (const wchar_t* const* n = RESHADE_PROFILE; *n; ++n)
                    if (is_file(g_game + *n) && find_backed(st, wstr(L"G\\") + *n) < 0) keep_original(st, wstr(L"G\\") + *n, g_game + *n);
            wstr from = state_dir() + L"reshade\\" + target + L"\\";
            bool first = !is_dir(from);
            for (const wstr& n : list_dir(from, L"*", false)) if (!exists(g_game + n)) move_file(from + n, g_game + n);
            RemoveDirectoryW(from.c_str());
            if (first)
                for (const wchar_t* n : { L"ReShade.ini", L"ReShadePreset.ini" }) {
                    int b = find_backed(st, wstr(L"G\\") + n);
                    if (b >= 0 && !exists(g_game + n)) copy_file(state_dir() + st.backups[b].saved, g_game + n);
                }
            if (!st.profile.empty()) carry_from = state_dir() + L"reshade\\" + st.profile + L"\\ReShade.ini";
        }
        if (!st.profile.empty() || !target.empty()) mlog(L"ReShade settings: " + (st.profile.empty() ? wstr(L"-") : st.profile) + L" -> " + (target.empty() ? wstr(L"-") : target));
        st.profile = target;
    }
    carry();
}
// Makes the game folder match the enabled mods for 'stack'. vanilla: everything out (backups stay, Apply puts the mods
// back); undo_all: everything out and every replaced original back (Uninstall).
static bool sync_mods(int stack, bool vanilla, bool undo_all, wstr& err, wstr& notes) {
    if (game_running()) { err = L"Close the game first."; return false; }
    State st = read_state();
    if (st.unread) { err = L"Could not read " + state_dir() + L"installed.txt (is another program using it?). Nothing was changed."; return false; }
    for (size_t b = 0; b < st.backups.size(); ++b)                       // a record without its file (an earlier run stopped half way)
        if (!exists(state_dir() + st.backups[b].saved)) { st.backups.erase(st.backups.begin() + b); --b; }
    std::vector<ModScan> sc;
    std::vector<Held> held;
    std::vector<Want> w = wanted(stack, vanilla || undo_all, notes, &sc, &held);
    auto is_held = [&](int m) { for (const Held& h : held) if (h.mod == m) return true; return false; };
    str srcsha;
    std::vector<str> want_sha(w.size());
    for (size_t i = 0; i < w.size(); ++i) if (!sha256_file(w[i].src, want_sha[i])) { err = L"Could not read " + w[i].src + L"."; return false; }
    // Held files are not copied: where Materia has a file installed it stays as it is, otherwise the file it would have
    // replaced goes there (Luma's own DLSS), or nothing.
    for (size_t k = 0; k < w.size(); ++k) {
        if (!w[k].held) continue;
        int o = find_owned(st, w[k].dest);
        if (o >= 0 && is_file(dest_path(w[k].dest))) want_sha[k] = st.files[o].sha;
        else if (w[k].alt_mod >= 0 && !is_held(w[k].alt_mod) && sha256_file(w[k].alt_src, want_sha[k])) { w[k].src = w[k].alt_src; w[k].mod = w[k].alt_mod; }
        else { w.erase(w.begin() + k); want_sha.erase(want_sha.begin() + k); --k; }
    }
    int removed = 0, added = 0, restored = 0, failed = 0;
    // A mod that is on for this mode but has no usable copy in the Mods folder (Materia.exe run from another folder,
    // Mods folder moved or emptied) keeps what it has installed: only turning it off or changing mode removes it.
    // A mod that nothing in this mode loads (decide_use) is never kept: its files come out. Neither is the retired
    // ReShade-based Luma (its add-on on Materia's list, or its download in Mods\Luma).
    std::vector<bool> kept(MOD_COUNT, false), out(MOD_COUNT, false);
    int lm = mod_index(L"Luma");
    if (old_luma_installed(st) || sc[lm].state == SC_OLD) out[lm] = true;
    bool kept_reshade = false;
    {
        bool on[MOD_COUNT], use[MOD_COUNT];
        for (int m = 0; m < MOD_COUNT; ++m) on[m] = mod_on(m);
        for (int m = 0; m < MOD_COUNT; ++m) {
            wstr why[MOD_COUNT];
            decide_use(stack, sc.data(), st, on, m, use, why, nullptr);
            if (!why[m].empty()) out[m] = true;
        }
    }
    // 1. Files Materia put there that are no longer wanted, or now come from another copy.
    for (size_t i = 0; i < st.files.size(); ++i) {
        Owned f = st.files[i];
        int wi = -1; for (size_t k = 0; k < w.size(); ++k) if (ieq(w[k].dest, f.dest)) wi = (int)k;
        if (wi >= 0 && want_sha[wi] == f.sha) { st.files[i].mod = MODS[w[wi].mod].id; continue; }   // same file, maybe a new owner
        int om = mod_index(f.mod);
        if (wi < 0 && !vanilla && !undo_all && om > 0 && mod_on(om) && active_in(om, stack) && !out[om] && (sc[om].state != SC_READY || is_held(om))) {
            kept[om] = sc[om].state != SC_READY;
            if ((ieq(f.dest, L"G\\dxgi.dll") && om != lm) || ieq(f.dest, L"G\\ReShade64.dll")) kept_reshade = true;
            continue;
        }
        if (scs_recorder() && (ieq(f.dest, L"G\\d3d12.dll") || ieq(f.dest, L"G\\d3d11.dll"))) continue;   // the recorder's now
        wstr p = dest_path(f.dest);
        if (is_file(p)) {
            str cur; sha256_file(p, cur);
            bool ok, mine = cur == f.sha || (om == 0 && is_our_loader(p));
            if (!mine && wi >= 0 && !is_config(p)) {                     // someone replaced it by hand: theirs isn't Materia's to delete
                wstr aside = unique_path(state_dir() + L"set-aside\\" + f.dest);
                ok = move_file(p, aside);
                if (ok) mlog(L"set aside " + f.dest + L" (changed by hand) -> " + aside.substr(g_game.size()));
            } else if (mine) { SetFileAttributesW(p.c_str(), FILE_ATTRIBUTE_NORMAL); ok = DeleteFileW(p.c_str()) != 0; if (!ok) note_error(); }
            else ok = move_file(p, state_dir() + L"keep\\" + f.mod + L"\\" + f.dest);   // the user's edits wait for a reinstall
            if (!ok) { ++failed; err = L"Could not remove " + p + L". Close any program using it, then try again."; continue; }
        }
        st.files.erase(st.files.begin() + i); --i; ++removed;
        mlog(L"removed " + f.dest + L" (" + f.mod + L")");
        int b = find_backed(st, f.dest);
        if (wi < 0 && b >= 0 && (undo_all || !vanilla) && !exists(p)) {
            if (move_file(state_dir() + st.backups[b].saved, p)) { mlog(L"put back " + f.dest); st.backups.erase(st.backups.begin() + b); ++restored; }
        }
        if (wi < 0) prune_dirs(parent_of(p));
    }
    drop_own_luma_toml();
    write_state(st);                                                     // saved as it goes: a stop half way loses nothing
    // An FF7R Loader version.dll that Materia does not track (FF7R Configurator 3.x) would run twice: remove it.
    for (const Want& x : w)
        if (x.mod == 0 && ieq(x.dest, wstr(L"G\\") + LOADER_FILE) && find_owned(st, L"G\\version.dll") < 0 && is_our_loader(g_game + L"version.dll")) {
            SetFileAttributesW((g_game + L"version.dll").c_str(), FILE_ATTRIBUTE_NORMAL);
            if (DeleteFileW((g_game + L"version.dll").c_str())) mlog(L"removed old G\\version.dll (Loader)");
        }
    // 2. Wanted files.
    for (size_t k = 0; k < w.size(); ++k) {
        const Want& x = w[k];
        wstr p = dest_path(x.dest), mid = MODS[x.mod].id;
        int o = find_owned(st, x.dest);
        if (o >= 0 && is_file(p) && x.mod == 0 && !is_our_loader(p)) {       // another mod (FFVIIHook) took the loader's name
            st.files.erase(st.files.begin() + o); o = -1;
        }
        if (o >= 0 && is_file(p)) continue;                                  // there already (maybe with the user's edits)
        if (o >= 0) st.files.erase(st.files.begin() + o);                    // deleted by hand: copy it again
        if (exists(p)) {
            str cur; sha256_file(p, cur);
            if (cur == want_sha[k]) { st.files.push_back({ mid, x.dest, want_sha[k] }); continue; }   // same file: adopt it
            wstr lv = ieq(x.dest, wstr(L"G\\") + LOADER_FILE) ? loader_version(p) : wstr();
            if (!lv.empty() && lv != L"other") {                             // an older FF7R Loader: just replace it
            } else {
                wstr aside = unique_path(state_dir() + L"set-aside\\" + x.dest);   // (an original of this file is kept already)
                if (find_backed(st, x.dest) < 0 ? !keep_original(st, x.dest, p) : !move_file(p, aside)) { ++failed; err = L"Could not move aside " + p + L"."; continue; }
                if (test_stop(L"after-backup")) { mlog(L"stopped by MATERIA_TEST_STOP"); ExitProcess(99); }
            }
        }
        if (!copy_file(x.src, p)) { ++failed; err = L"Could not copy " + x.src + L" to " + p + L"."; continue; }
        st.files.push_back({ mid, x.dest, want_sha[k] });
        ++added;
        mlog(L"installed " + x.dest + L" (" + mid + L")");
        wstr kept = state_dir() + L"keep\\" + mid + L"\\" + x.dest;          // the user's edited copy from before
        if (is_file(kept)) { SetFileAttributesW(p.c_str(), FILE_ATTRIBUTE_NORMAL); DeleteFileW(p.c_str()); move_file(kept, p); prune_dirs(parent_of(kept)); }
    }
    // 3. ReShade settings follow the mode.
    bool reshade = false;
    for (const Want& x : w)
        if ((ieq(x.dest, L"G\\dxgi.dll") && x.mod != lm) || ieq(x.dest, L"G\\ReShade64.dll")) reshade = true;
    if (kept_reshade) reshade = true;
    sync_profile(st, reshade && STACKS[stack].folder ? wstr(STACKS[stack].folder) : wstr());
    // Originals whose place is free go back: every one on Uninstall, otherwise those no mod needs any more (also after
    // a run that stopped half way). ReShade's own settings wait while a ReShade of Materia's is in the game.
    if (undo_all || !vanilla)
        for (size_t b = 0; b < st.backups.size(); ++b) {
            const wstr& d = st.backups[b].dest;
            bool needed = find_owned(st, d) >= 0 || (!st.profile.empty() && matches(d.substr(2), RESHADE_PROFILE));
            for (const Want& x : w) if (ieq(x.dest, d)) needed = true;
            wstr p = dest_path(d);
            if (needed || exists(p) || !move_file(state_dir() + st.backups[b].saved, p)) continue;
            mlog(L"put back " + d);
            st.backups.erase(st.backups.begin() + b); --b; ++restored;
        }
    if (!write_state(st)) { err = L"Could not write " + state_dir() + L"installed.txt."; return false; }
    wstr kept_names;
    for (int m = 0; m < MOD_COUNT; ++m) if (kept[m]) kept_names += (kept_names.empty() ? L"" : L", ") + wstr(MODS[m].name);
    if (!kept_names.empty())
        say(notes, L"Still in the game, though missing from " + mods_dir() + L": " + kept_names + L". Turn the mod off to remove it.");
    wstr held_names;
    for (const Held& h : held) held_names += (held_names.empty() ? L"" : L", ") + wstr(MODS[h.mod].name);
    if (!held_names.empty()) say(notes, L"Not updated yet (unverified files): " + held_names + L". Apply asks about them.");
    if (added || removed || restored) say_quiet(notes, fmt(L"Mod files: %d added, %d removed, %d originals put back.", added, removed, restored));
    return failed == 0;
}

static wstr luma_dir() { return g_game + L"Luma\\"; }                      // its files, Luma.toml, Luma.log
static bool mod_ready(int m) { return m >= 0 && scan_mod(m).state == SC_READY; }
// Materia's Bloom and Vignette win over Luma's and RenoDX's own sliders (EeK's rule): Off writes 0, Game default takes
// the key out, so the mod's own default applies. A change made in their menus lasts until the next Apply.
static const char* fx_value(const wchar_t* key) { int o = opt_index(key); return o >= 0 && g_sel[o] == 1 ? "0" : nullptr; }
// Luma 3.x: Luma\\Luma.toml ([Game.PostProcessing] FXBloom, FXVignette; [Luma.SuperResolution] DlssPreset = "L"). Before
// Luma's first run there is none: Materia starts it, and Luma adds the rest of its settings.
static bool put_luma_keys(str& t, const char* bloom, const char* vignette, const char* preset) {
    bool ch = ini_text_put(t, "Game.PostProcessing", "FXBloom", bloom, " = ");
    ch = ini_text_put(t, "Game.PostProcessing", "FXVignette", vignette, " = ") || ch;
    return ini_text_put(t, "Luma.SuperResolution", "DlssPreset", preset, " = ") || ch;
}
static void luma_toml(wstr& notes) {
    wstr f = luma_dir() + L"Luma.toml"; str t;
    if (is_file(f) ? !read_file(f, t) : !is_dir(luma_dir() + L"Bin")) return;
    int pr = dlss_preset();
    str letter = pr >= 1 && pr <= 26 ? "\"" + str(1, (char)('A' + pr - 1)) + "\"" : str();
    if (!put_luma_keys(t, fx_value(L"Bloom"), fx_value(L"Vignette"), letter.empty() ? nullptr : letter.c_str())) return;
    if (t.find('=') == str::npos) { DeleteFileW(f.c_str()); return; }     // no settings left in it
    if (!write_swapped(f, t))
        say(notes, L"Couldn't update Luma\\Luma.toml, so Luma keeps its own bloom, vignette and DLSS model.");
}
// Luma is out and its Luma.toml holds nothing but Materia's keys: Luma never ran, so the file goes too. With Luma's own
// settings in it, it waits for Luma's return.
static void drop_own_luma_toml() {
    wstr f = luma_dir() + L"Luma.toml"; str t;
    if (is_dir(luma_dir() + L"Bin") || !is_file(f) || !read_file(f, t)) return;
    put_luma_keys(t, nullptr, nullptr, nullptr);
    if (t.find('=') == str::npos) { DeleteFileW(f.c_str()); RemoveDirectoryW(luma_dir().c_str()); }
}
// RenoDX: its sliders are in the DX12 ReShade.ini, in each [renodx-preset<n>] section.
static void renodx_settings(wstr& notes) {
    if (!mod_on(mod_index(L"RenoDX"))) return;
    State st = read_state();
    wstr ini = ieq(st.profile, STACKS[ST_DX12].id) ? g_game + L"ReShade.ini" : state_dir() + L"reshade\\DX12\\ReShade.ini";
    str d;
    if (!is_file(ini) || !read_file(ini, d)) return;                 // made by ReShade on the first DX12 run
    if (d.size() >= 2 && (unsigned char)d[0] == 0xFF && (unsigned char)d[1] == 0xFE) return;
    std::vector<str> secs;
    for (size_t p = d.find("[renodx-preset"); p != str::npos; p = d.find("[renodx-preset", p + 1)) {
        size_t e = d.find(']', p);
        if ((p == 0 || d[p - 1] == '\n') && e != str::npos) secs.push_back(d.substr(p + 1, e - p - 1));
    }
    if (secs.empty()) secs.push_back("renodx-preset1");
    bool ch = false;
    for (const str& sec : secs)
        ch = ini_text_set(d, sec.c_str(), { { "FXBloom", fx_value(L"Bloom") }, { "FXVignette", fx_value(L"Vignette") } }) || ch;
    if (ch && !write_swapped(ini, d)) say(notes, L"Couldn't update ReShade.ini for RenoDX, so it keeps its own bloom and vignette.");
}
// Luma 3.x's settings (Luma\\Luma.toml), and the DLSS model's needs.
static void luma_settings(wstr& notes) {
    if (!mod_on(mod_index(L"Luma"))) return;
    ini_set(L"Configurator", L"LumaUsed", L"1");                           // so that Uninstall takes its settings and log too
    luma_toml(notes);
    int pr = dlss_preset();
    wstr dll = g_game + L"Luma\\Bin\\DLSS\\nvngx_dlss.dll";
    unsigned long long sr = is_file(dll) ? file_version(dll) : 0;
    if (luma_mode(g_stack) && (pr == 12 || pr == 13) && sr && sr < (310ULL << 48 | 5ULL << 32))
        say(notes, L"DLSS model " + preset_name(pr) + L" needs DLSS 310.5 or newer. Add a newer nvngx_dlss.dll to NVIDIA files (Mods tab).");
}
// What the selected mode still lacks, after a sync.
static void mode_notes(wstr& notes) {
    State st = read_state();
    int luma = mod_index(L"Luma"), async = mod_index(L"Async"), reno = mod_index(L"RenoDX");
    if (luma_mode(g_stack) && !mod_installed(luma, st))
        say(notes, scan_mod(luma).state == SC_OLD ? L"Mods\\Luma holds the old, ReShade-based Luma, which Materia no longer uses. Get Luma 3.x with Download on its row."
                                                  : L"Luma isn't enabled, so this mode has no DLSS or HDR yet. Set it up on the Mods tab.");
    if (g_stack == ST_DX12 && !mod_installed(async, st) && !scs_recorder())
        say(notes, L"Async Shader Compile isn't enabled, so DX12 may stutter. Set it up on the Mods tab.");
    bool dlss5 = false;                                              // RenoDX with a DLSS 5 runtime: its needs
    if (g_stack == ST_DX12 && mod_installed(reno, st) && g_sys.nvidia) {   // NVIDIA only: nothing to add on another GPU
        if (!is_file(g_game + L"sl.interposer.dll"))
            say(notes, L"RenoDX's DLAA, frame generation and DLSS 5 need NVIDIA Streamline (NVIDIA files), which isn't in the game. HDR works without it.");
        else if (!is_file(g_game + L"nvngx_dlssnr.dll"))
            say(notes, L"RenoDX's DLSS 5 needs nvngx_dlssnr.dll in NVIDIA files, which isn't there. RTX 20-40 cards need the patched one.");
        else dlss5 = true;
    }
    if (dlss5 && g_sys.nv_driver && g_sys.nv_driver < 61664)
        say(notes, fmt(L"DLSS 5 needs NVIDIA driver 616.64 or newer, and this PC has %d.%02d. Update it in the NVIDIA app.", g_sys.nv_driver / 100, g_sys.nv_driver % 100));
    unsigned long long slv = is_file(g_game + L"sl.interposer.dll") ? file_version(g_game + L"sl.interposer.dll") : 0;
    if (dlss5 && slv && slv < (2ULL << 48 | 14ULL << 32))
        say(notes, L"DLSS 5 needs NVIDIA Streamline 2.14 or newer, and the one in the game is older. Add a newer one to NVIDIA files (Mods tab).");
}

// ---- 3.x layout (FF7R Configurator): mods lived in the game folder and ff7r_stacks
static bool legacy_layout() { return is_dir(g_game + L"ff7r_stacks") || is_file(g_game + L"FF7R Configurator.exe") || is_dir(g_game + L"ff7r_bundled"); }
static bool migrate_legacy(wstr& msg) {
    if (game_running()) { msg = L"Close the game first."; return false; }
    wstr old = state_dir() + L"old\\", stacks = g_game + L"ff7r_stacks\\";
    int moved = 0;
    // Which mods were in use: their files in the game folder or stored for a mode.
    for (int m = 0; m < MOD_COUNT; ++m) {
        if (MODS[m].kind != K_FILES || !MODS[m].main) continue;
        bool found = false;
        wstr first = split(split(MODS[m].main, L';')[0].c_str(), L'|')[0];
        for (const wstr& d : { g_game, stacks + L"DX11\\", stacks + L"DX12\\", stacks + L"Vanilla\\" })
            if (!list_dir(d, first, false).empty()) found = true;
        if (ieq(MODS[m].id, L"ReShade")) found = false;
        set_mod_on(m, found);
    }
    ini_set(L"Mods", L"Movies60", L"");                                  // the 60 fps movies mod is retired
    // ReShade settings become the profile of the mode they belonged to.
    wstr mode = ini_get(L"Configurator", L"Stack", L"");
    wstr cur = ieq(mode, L"DX11") ? L"DX11" : L"DX12";
    for (const wchar_t* sm : { L"DX11", L"DX12" }) {
        wstr from = ieq(sm, cur) ? g_game : stacks + sm + L"\\";
        for (const wstr& n : list_dir(from, L"*", false))
            if (matches(n, RESHADE_PROFILE) && !ieq(n, L"ReShade.log") && !ieq(n, L"dxgi.log")) {
                if (move_file(from + n, state_dir() + L"reshade\\" + sm + L"\\" + n)) ++moved;
            }
    }
    if (is_dir(stacks) && mkdirs(old) && move_any(g_game + L"ff7r_stacks", unique_path(old + L"ff7r_stacks"))) ++moved;
    bool scs = scs_recorder();
    for (const wstr& f : list_dir(g_game, L"*", true)) {
        if (((ieq(f, L"version.dll") || ieq(f, LOADER_FILE)) && is_our_loader(g_game + f)) || ieq(f, L"materia") || matches(f, APP_FILES)) continue;
        if (scs_file(f, scs)) continue;
        bool mod = matches(f, MOD_EXTRA) || matches(f, DX11_FILES) || matches(f, DX12_FILES) || matches(f, SHARED_FILES) ||
                   matches(f, NVIDIA_FILES) || (ieq(f, L"scripts") && !list_dir(g_game + f, L"*.asi", false).empty());
        if (ieq(f, L"steam_appid.txt")) mod = false;
        if (mod && move_file(g_game + f, unique_path(old + L"game\\" + f))) ++moved;
    }
    for (const wstr& f : list_dir(paks_dir(), L"*", true))
        if (move_file(paks_dir() + f, unique_path(old + L"Paks\\" + f))) ++moved;
    int n = 0; wstr failed;
    for (const wchar_t* f : { L"FF7R Configurator.exe", L"FF7R Loader README.txt", L"ff7r_bundled" }) remove_entry(g_game + f, n, failed);
    for (REFKNOWNFOLDERID k : { FOLDERID_Desktop, FOLDERID_Programs }) remove_entry(with_slash(known_folder(k)) + L"FF7R Configurator.lnk", n, failed);
    wstr lnk = ini_get(L"Configurator", L"ShortcutPath", L"");
    if (!lnk.empty() && ieq(file_part(lnk), L"FF7R Configurator.lnk")) { remove_entry(lnk, n, failed); ini_set(L"Configurator", L"ShortcutPath", L""); }
    mlog(fmt(L"moved from FF7R Configurator: %d entries to materia\\old", moved));
    msg = L"Old files are in " + old + L" Delete that folder once everything works.";
    return true;
}

// ---- Restore vanilla, Uninstall
static bool remove_empty_tree(const wstr& dir) {
    if (is_link(dir)) return false;                                      // a link is somebody's: it stays
    bool empty = true;
    for (const wstr& n : list_dir(dir, L"*", true)) {
        wstr p = with_slash(dir) + n;
        if (!is_dir(p) || !remove_empty_tree(p)) empty = false;
    }
    return empty && RemoveDirectoryW(dir.c_str());
}
// Restore vanilla: every file Materia put in the game comes out, Paks\~mods and other mods' files (FFVIIHook, UE4SS,
// OptiScaler...) are set aside in <game>\materia\set-aside, and the Engine.ini block goes. Settings, the Mods folder and
// the originals Materia kept stay. Apply puts Materia's files back.
static bool restore_vanilla(wstr& msg) {
    g_denied = false;
    wstr err, notes;
    if (!sync_mods(g_stack, true, false, err, notes)) { msg = err; return false; }
    wstr aside = state_dir() + L"set-aside\\" + stamp() + L"\\";
    int n = 0;
    bool scs = scs_recorder();
    for (const wstr& f : list_dir(g_game, L"*", true)) {
        if (matches(f, APP_FILES) || ieq(f, L"materia")) continue;
        if (ieq(f, L"Luma") && !is_dir(luma_dir() + L"Bin")) continue;       // only Luma's settings are left in it: they wait for Apply
        if (scs_file(f, scs)) continue;
        bool mod = matches(f, MOD_EXTRA) || matches(f, DX11_FILES) || matches(f, DX12_FILES) || matches(f, SHARED_FILES) ||
                   matches(f, NVIDIA_FILES) || (ieq(f, L"scripts") && !list_dir(g_game + f, L"*.asi", false).empty());
        if (mod && !move_file(g_game + f, aside + f)) { msg = L"Could not move " + g_game + f + L"."; return false; }
        if (mod) ++n;
    }
    for (const wstr& f : list_dir(paks_dir(), L"*", true)) if (move_file(paks_dir() + f, aside + L"Paks\\" + f)) ++n;
    if (!update_engine_ini({}, err)) { msg = err; return false; }
    ini_set(L"Configurator", L"Vanilla", L"1");
    g_sys.loader = installed_loader();
    mlog(fmt(L"restore vanilla (%d other entries set aside)", n));
    msg = L"The game is vanilla. Apply puts Materia's mods and settings back.";
    if (n) msg += fmt(L" %d other mod file%ls moved to materia\\set-aside.", n, n == 1 ? L"" : L"s");
    return true;
}
// Uninstall: everything Materia did is undone: its files out, the originals it kept back, its settings, logs, Engine.ini
// block and shortcuts gone. Set-aside files from Restore vanilla and the old FF7R Configurator files stay where they are.
static bool uninstall_all(wstr& msg) {
    g_denied = false;
    wstr err, notes;
    int lm = mod_index(L"Luma");
    bool luma = mod_on(lm) || mod_installed(lm, read_state()) || ini_get(L"Configurator", L"LumaUsed", L"0") == L"1";
    if (!sync_mods(g_stack, true, true, err, notes)) { msg = err; return false; }
    int n = 0; wstr failed;
    if (luma) {                                                            // what the Luma it installed wrote
        for (const wchar_t* f : { L"Luma.toml", L"Luma.log", L"Cache", L"Dump" }) remove_entry(luma_dir() + f, n, failed);
        RemoveDirectoryW(luma_dir().c_str());                              // unless something else is in it
    }
    for (const wchar_t* const* f = LOADER_FILES; *f; ++f) remove_entry(g_game + *f, n, failed);
    for (const wchar_t* const* f = CVAR_FILES; *f; ++f) {
        wstr p = g_game + *f;
        for (const wchar_t* t : { L".tmp", L".materia-tmp" }) remove_entry(p + t, n, failed);
        if (remove_entry(p, n, failed) && !ieq(*f, L"ff7_cvars_user.txt") && is_file(p + L".bak")) MoveFileExW((p + L".bak").c_str(), p.c_str(), 0);   // the user's own file from before Materia
    }
    // Mod files changed by hand that waited for their mod: theirs, so they stay, with the other set-aside files.
    bool saved = true;
    for (const wstr& mod : list_dir(state_dir() + L"keep\\", L"*", true)) {
        std::vector<wstr> own; const wstr from = state_dir() + L"keep\\" + mod + L"\\";
        if (is_dir(from) && !is_link(state_dir() + L"keep\\" + mod)) walk(from, L"", own, 0);
        for (const wstr& r : own)
            if (!is_config(r) && !move_file(from + r, unique_path(state_dir() + L"set-aside\\" + r))) { failed += L"\n" + from + r; saved = false; }
    }
    if (saved) remove_entry(state_dir() + L"keep", n, failed);
    for (const wchar_t* sub : { L"installed.txt", L"installed.txt.tmp", L"materia.log", L"reshade", L"gen" }) remove_entry(state_dir() + sub, n, failed);
    remove_empty_tree(state_dir());                                      // set-aside, old and unreturned originals stay
    if (!update_engine_ini({}, err)) failed += L"\n" + err;
    else remove_entry(g_docs_cfg + L"Engine.ini.ff7r-backup", n, failed);  // only once Engine.ini itself is as it was
    const wstr elsewhere = with_slash(known_folder(FOLDERID_LocalAppData)) + L"FF7R Loader";   // where the loader logs when the game folder is protected
    for (const wchar_t* f : { L"\\ff7r_loader.log", L"\\ff7r_loader.state" }) remove_entry(elsewhere + f, n, failed);
    RemoveDirectoryW(elsewhere.c_str());
    for (REFKNOWNFOLDERID k : { FOLDERID_Desktop, FOLDERID_Programs })
        for (const wchar_t* l : { L"Materia.lnk", L"FF7R Configurator.lnk" }) remove_entry(with_slash(known_folder(k)) + l, n, failed);
    g_sys.loader = installed_loader();
    if (!failed.empty()) { msg = L"These could not be removed (close any program using them, then try again):" + failed; return false; }
    msg = L"Materia is removed from the game.";
    if (is_dir(state_dir())) msg += L" Files you set aside are still in " + state_dir();
    return true;
}
// ---------------------------------------------------------------- mods list (Mods tab)
static bool g_allow_unverified = false;   // command line: --allow-unverified
static ModScan g_scan[MOD_COUNT];
static wstr g_super[MOD_COUNT];          // per mod: why it stays out in this mode beside the others ("Luma 3.x includes it")
// After g_scan: for each mod, whether it would stay out if it were on (another mod includes it or can't run beside it).
static void update_super() {
    const State st = read_state();
    bool on[MOD_COUNT], use[MOD_COUNT];
    for (int m = 0; m < MOD_COUNT; ++m) on[m] = mod_on(m);
    for (int m = 0; m < MOD_COUNT; ++m) {
        wstr why[MOD_COUNT];
        bool was = on[m]; on[m] = true;
        decide_use(g_stack, g_scan, st, on, m, use, why, nullptr);
        on[m] = was;
        g_super[m] = why[m];
    }
}
// What the selected graphics mode needs: 2 = required, 1 = optional, 0 = not used.
static int mod_need(int m, int stack) {
    wstr id = MODS[m].id;
    if (id == L"Loader") return 2;
    if (stack == g_stack && !g_super[m].empty()) return 0;
    if (id == L"Luma") return luma_mode(stack) ? 2 : 0;
    if (id == L"Async") return stack == ST_DX12 ? 2 : 0;
    if (id == L"ReShade" && stack == ST_DX12 && mod_on(mod_index(L"RenoDX"))) return 2;   // RenoDX is a ReShade add-on
    if (MODS[m].kind == K_INSTALLER) return 1;
    return (MODS[m].modes & STACK_MASK[stack]) ? 1 : 0;
}
static wstr modes_text(int m) {
    int md = MODS[m].modes;
    if (md == M_ALL) return L"every mode";
    if (md == (M_LUMA | M_DX12)) return L"the modes with mods";
    return md == M_LUMA ? L"a Luma mode" : L"DX12 + Async";
}
static wstr scan_problem(int m, const ModScan& s) {
    wstr f = mod_label(m);
    switch (s.state) {
    case SC_EMPTY:   return f + L" is empty. Get " + MODS[m].get + L" with Download, then use Install\x2026 with it.";
    case SC_ZIP:     return L"Unzip " + s.archive + L" here, or use Install\x2026 with it.";
    case SC_MISSING:
        if (!s.loose.empty()) return f + L" needs " + list_text(s.loose) + L", which is loose in the Mods folder. Enable moves it in.";
        return f + L" has no " + s.missing + L". Check the download: " + MODS[m].get + L".";
    case SC_WRONG:   { int o = mod_index(s.other); return f + L" holds " + MODS[o].name + L" files. Enable moves them to Mods\\" + s.other + L"."; }
    case SC_OLD:     return f + L" holds the old, ReShade-based Luma, which Materia no longer uses. Get Luma 3.x with Download, then Install\x2026.";
    }
    return wstr();
}
static wstr files_text(int m, int& tone) {
    const ModScan& s = g_scan[m];
    if (MODS[m].kind == K_STATUS) { tone = TONE_DIM; return L"Included"; }
    switch (s.state) {
    case SC_EMPTY:   tone = mod_need(m, g_stack) == 2 ? TONE_BAD : TONE_DIM; return mod_need(m, g_stack) == 2 ? L"Empty: Download, then Install" : L"Empty";
    case SC_ZIP:     tone = TONE_WARN; return L"Unzip " + s.archive + L" here";
    case SC_MISSING: tone = TONE_BAD; return s.loose.empty() ? L"Missing " + s.missing : s.loose[0] + L" is loose in Mods";
    case SC_WRONG:   tone = TONE_BAD; return L"Wrong folder: " + wstr(MODS[mod_index(s.other)].name) + L" files";
    case SC_OLD:     tone = TONE_BAD; return L"Old Luma: get Luma 3.x";
    }
    if (!s.unverified.empty()) { tone = TONE_WARN; return L"Unverified: " + list_text(s.unverified, 1) + (s.build.empty() ? wstr() : L" (" + s.build + L")"); }
    tone = TONE_GOOD;
    if (MODS[m].kind == K_INSTALLER) return L"Setup found";
    if (s.approved) { tone = TONE_INFO; return s.build.empty() ? wstr(L"Trusted by you") : L"Trusted by you (" + s.build + L")"; }
    if (const Newest* n = newer_build(MODS[m].id, s.build)) { tone = TONE_INFO; return L"Newer: " + wstr(n->where); }
    return s.build.empty() ? wstr(L"Verified") : L"Verified (" + s.build + L")";
}
// Status column: "Enabled" = in the game. Enable and Disable put a mod in and take it out.
static wstr state_text(int m, const State& st, int& tone) {
    const ModDef& d = MODS[m];
    if (d.kind == K_STATUS) {
        if (vanilla_mode()) { tone = TONE_DIM; return L"Off (vanilla): Apply"; }
        if (g_sys.loader.empty()) { tone = TONE_BAD; return L"Not in the game: Apply"; }
        if (g_sys.loader == L"other") { tone = TONE_BAD; return L"Another mod's xinput1_3.dll: Apply"; }
        tone = TONE_GOOD; return L"In the game, v" + g_sys.loader;
    }
    if (d.kind == K_INSTALLER) { bool in = !scs_folder().empty(); tone = in ? TONE_GOOD : TONE_DIM; return in ? L"Installed" : L"Not installed"; }
    if (mod_installed(m, st)) {
        if (!g_super[m].empty() && mod_on(m) && (d.modes & STACK_MASK[g_stack]) && !vanilla_mode()) { tone = TONE_WARN; return L"Apply removes it"; }
        if (g_scan[m].state == SC_OLD || !mod_on(m)) { tone = TONE_WARN; return L"Apply removes it"; }
        tone = TONE_GOOD; return L"Enabled";
    }
    if (mod_on(m)) {
        if (vanilla_mode()) { tone = TONE_DIM; return L"Off (vanilla): Apply"; }
        if (!g_super[m].empty() && (d.modes & STACK_MASK[g_stack])) { tone = TONE_INFO; return L"Enabled, not used here"; }
        if (!(d.modes & STACK_MASK[g_stack])) { tone = TONE_INFO; return L"Enabled for " + modes_text(m); }
        tone = TONE_WARN; return g_scan[m].state == SC_READY ? L"Enabled: press Apply" : L"Enabled, files missing";
    }
    if (ieq(d.id, L"ReShade") && g_stack == ST_DX12) {                  // RenoDX takes ReShade's download when its row is off
        int o = find_owned(st, L"G\\dxgi.dll");
        if (o >= 0 && ieq(st.files[o].mod, L"RenoDX")) { tone = TONE_GOOD; return L"In the game, for RenoDX"; }
    }
    if (mod_need(m, g_stack) == 2) { tone = TONE_BAD; return L"Needed for this mode"; }
    tone = TONE_DIM; return L"Off";
}
// A graphics mode's tag on Setup: its mods are in the game ("Ready"), or what it still needs.
static void update_mode_tags(const State& st) {
    int luma = mod_index(L"Luma"), async = mod_index(L"Async");
    for (int s = 0; s < ST_COUNT; ++s) {
        wstr need;
        if (luma_mode(s) && !mod_installed(luma, st)) need = L"Luma";
        if (s == ST_DX12 && !mod_installed(async, st) && !scs_recorder()) need = L"Async";
        bool has_mods = s == ST_DX12 || luma_mode(s);
        g_mode_tag[s] = !has_mods || vanilla_mode() ? wstr() : need.empty() ? wstr(L"Ready") : L"Needs " + need;
        g_mode_tag_tone[s] = need.empty() ? TONE_GOOD : TONE_WARN;
        if (g_radio[s]) InvalidateRect(g_radio[s], nullptr, FALSE);
    }
}
// Mods list rows: a mod's index, or a group's heading (-1 - group).
static int selected_mod();
// Mods list columns (DU): Mod, Needed and Status show their texts whole, What it does and Download get the rest. A
// width the user set (g_mods_col_user) stays.
static void fit_mod_columns() {
    if (!g_mods_list) return;
    static int grown[5];                                              // a width once needed stays, so states changing don't move the columns
    RECT lr; GetClientRect(g_mods_list, &lr);                         // (client: inside the scrollbar, so no sideways scrolling)
    int need[5], w[5], left = MulDiv(lr.right, 96, g_dpi) - 4;
    for (int i = 0; i < 5; ++i) {
        need[i] = to_du(list_fit_width(g_mods_list, i));
        if (i == 1 || i == 3) continue;
        if (i == 2) need[i] = std::max(need[i], to_du(text_width(g_font, L"Not in this mode")) + 2 * LIST_PAD);
        if (i == 4) need[i] = std::max(need[i], to_du(text_width(g_font, L"Needed for this mode")) + 2 * LIST_PAD);
        need[i] = grown[i] = std::max(grown[i], std::min(need[i], i == 4 ? 230 : 210));
    }
    for (int i = 0; i < 5; ++i) if (g_mods_col_user[i]) w[i] = g_mods_col_user[i]; else if (i != 1 && i != 3) w[i] = need[i]; else w[i] = 0;
    for (int i = 0; i < 5; ++i) left -= w[i];
    if (!w[1] && !w[3]) {                                             // the two with long texts share what is left
        int half = left / 2;
        w[3] = need[3] <= half ? need[3] : need[1] <= half ? left - need[1] : half;
        w[3] = std::max(140, w[3]); w[1] = std::max(140, left - w[3]);
    } else for (int i : { 1, 3 }) if (!w[i]) w[i] = std::max(140, left);
    g_mods_col_setting = true;
    for (int i = 0; i < 5; ++i) if (ListView_GetColumnWidth(g_mods_list, i) != S(w[i])) ListView_SetColumnWidth(g_mods_list, i, S(w[i]));
    g_mods_col_setting = false;
}
// Into g_scan. The window may paint from it meanwhile, so the new scans go in when all are done.
static void scan_all_mods(bool keep_input = false) {
    std::vector<ModScan> sc(MOD_COUNT);
    off_ui(L"Checking your mods\x2026", [&] { for (int m = 0; m < MOD_COUNT; ++m) sc[m] = scan_mod(m); }, keep_input);
    std::copy(sc.begin(), sc.end(), g_scan);
    update_super();
}
static bool g_scan_later = false;                                       // start: the window is laid out first
static void refresh_mod_list() {
    if (g_busy || g_scan_later) return;                                     // (whoever is busy refreshes when done)
    scan_all_mods(true);
    State st = read_state();
    update_mode_tags(st);
    if (!g_mods_list) return;
    int selm = selected_mod();
    SendMessageW(g_mods_list, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(g_mods_list);
    static const wchar_t* NEED[3] = { L"Not in this mode", L"Optional", L"Required" };
    int row = 0, selrow = -1;
    wstr miss_names;
    for (int g = 0; g < G_COUNT; ++g) {                                    // fixed order, by job; nothing hidden
        LVITEMW hd = {}; hd.mask = LVIF_TEXT | LVIF_PARAM; hd.iItem = row++; hd.lParam = -1 - g; hd.pszText = (LPWSTR)GROUP_NAMES[g];
        ListView_InsertItem(g_mods_list, &hd);
        for (int m = 0; m < MOD_COUNT; ++m) {
            if (MODS[m].group != g) continue;
            int need = mod_need(m, g_stack);
            g_mod_need[m] = need;
            int ft = 0;
            wstr ftxt = files_text(m, ft), stx = state_text(m, st, g_mod_tone[m]);
            g_mod_ftone[m] = ft;
            LVITEMW it = {}; it.mask = LVIF_TEXT | LVIF_PARAM; it.iItem = row; it.lParam = m;
            it.pszText = (LPWSTR)MODS[m].name;
            ListView_InsertItem(g_mods_list, &it);
            ListView_SetItemText(g_mods_list, row, 1, (LPWSTR)MODS[m].role);
            bool kept_out = need == 0 && !g_super[m].empty();               // the reason instead of "Not in this mode"
            wstr ntxt = kept_out ? g_super[m] : NEED[need];
            g_mod_ntone[m] = kept_out ? TONE_INFO : need == 0 ? TONE_DIM : TONE_NONE;
            ListView_SetItemText(g_mods_list, row, 2, (LPWSTR)ntxt.c_str());
            ListView_SetItemText(g_mods_list, row, 3, (LPWSTR)ftxt.c_str());
            ListView_SetItemText(g_mods_list, row, 4, (LPWSTR)stx.c_str());
            if (m == selm) selrow = row;
            if (need == 2 && g_mod_tone[m] == TONE_BAD) miss_names += (miss_names.empty() ? L"" : L", ") + wstr(MODS[m].name);
            ++row;
        }
    }
    if (selrow >= 0) ListView_SetItemState(g_mods_list, selrow, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    fit_mod_columns();
    SendMessageW(g_mods_list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(g_mods_list, nullptr, TRUE);
    g_summary_tone = vanilla_mode() ? TONE_WARN : !miss_names.empty() ? TONE_BAD : TONE_GOOD;
    wstr summary = vanilla_mode() ? L"Vanilla: Apply puts your mods back."
                 : wstr(STACK_SHORT[g_stack]) + (miss_names.empty() ? wstr(L": ready.") : L": needs " + miss_names + L".");
    for (HWND t : { g_mod_summary, g_mods_head }) if (t) { SetWindowTextW(t, summary.c_str()); InvalidateRect(t, nullptr, TRUE); }
}
static COLORREF tone_color(int tone) {
    switch (tone) {
    case TONE_GOOD: return col::ok;
    case TONE_WARN: return col::warn;
    case TONE_BAD:  return col::bad;
    case TONE_INFO: return col::accent;
    case TONE_DIM:  return col::muted;
    }
    return col::text;
}
// The mods list: required mods first, colored states, the selected row in the selection color with an accent bar.
static LRESULT mods_list_draw(NMLVCUSTOMDRAW* cd) {
    switch (cd->nmcd.dwDrawStage) {
    case CDDS_PREPAINT: return CDRF_NOTIFYITEMDRAW;
    case CDDS_ITEMPREPAINT: {
        bool sel = ListView_GetItemState(cd->nmcd.hdr.hwndFrom, (int)cd->nmcd.dwItemSpec, LVIS_SELECTED) != 0;
        cd->nmcd.uItemState &= ~(CDIS_SELECTED | CDIS_FOCUS);            // drawn here, not by Windows
        cd->clrTextBk = sel ? col::selected : col::field;
        return CDRF_NOTIFYSUBITEMDRAW | CDRF_NOTIFYPOSTPAINT;
    }
    case CDDS_ITEMPREPAINT | CDDS_SUBITEM: {                           // each cell drawn here, inset like its column name
        HWND lv = cd->nmcd.hdr.hwndFrom;
        int m = (int)cd->nmcd.lItemlParam, item = (int)cd->nmcd.dwItemSpec, sub = cd->iSubItem;
        bool sel = ListView_GetItemState(lv, item, LVIS_SELECTED) != 0;
        RECT r;
        ListView_GetSubItemRect(lv, item, sub, LVIR_BOUNDS, &r);
        if (sub == 0) r.right = r.left + ListView_GetColumnWidth(lv, 0);   // subitem 0's bounds are the whole row
        if (m < 0) sel = false;                                            // a group heading: never drawn selected
        fill_rect(cd->nmcd.hdc, r, sel ? col::selected : col::field);
        if (m < 0 && m >= -G_COUNT && sub == 0) {                          // its name: bold, muted
            r.left += S(LIST_PAD); r.right -= S(6);
            HGDIOBJ of = SelectObject(cd->nmcd.hdc, g_bold);
            SetBkMode(cd->nmcd.hdc, TRANSPARENT); SetTextColor(cd->nmcd.hdc, col::muted);
            DrawTextW(cd->nmcd.hdc, GROUP_NAMES[-1 - m], -1, &r, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
            SelectObject(cd->nmcd.hdc, of);
        }
        if (m < 0 || m >= MOD_COUNT) return CDRF_SKIPDEFAULT;
        wchar_t t[512] = L""; ListView_GetItemText(lv, item, sub, t, 512);
        COLORREF c = sub == 4 ? tone_color(g_mod_tone[m]) : sub == 3 ? tone_color(g_mod_ftone[m]) : sub == 2 ? tone_color(g_mod_ntone[m])
                   : tone_color(g_mod_need[m] == 0 ? TONE_DIM : TONE_NONE);
        r.left += S(LIST_PAD); r.right -= S(6);
        HGDIOBJ of = SelectObject(cd->nmcd.hdc, sub == 0 && g_mod_need[m] ? g_bold : g_font);
        SetBkMode(cd->nmcd.hdc, TRANSPARENT); SetTextColor(cd->nmcd.hdc, c);
        DrawTextW(cd->nmcd.hdc, t, -1, &r, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
        SelectObject(cd->nmcd.hdc, of);
        return CDRF_SKIPDEFAULT;
    }
    case CDDS_ITEMPOSTPAINT:
        if ((int)cd->nmcd.lItemlParam >= 0 && ListView_GetItemState(cd->nmcd.hdr.hwndFrom, (int)cd->nmcd.dwItemSpec, LVIS_SELECTED)) {
            RECT r; ListView_GetItemRect(cd->nmcd.hdr.hwndFrom, (int)cd->nmcd.dwItemSpec, &r, LVIR_BOUNDS);
            RECT bar = { r.left + S(2), r.top + S(8), r.left + S(5), r.bottom - S(8) };
            Gfx g(cd->nmcd.hdc); g.fill(bar, SF(1.5f), col::accent);
        }
        return CDRF_DODEFAULT;
    }
    return CDRF_DODEFAULT;
}
static void select_mod_row(int m) {
    if (!g_mods_list) return;
    for (int i = 0, n = ListView_GetItemCount(g_mods_list); i < n; ++i) {
        LVITEMW it = {}; it.mask = LVIF_PARAM; it.iItem = i; ListView_GetItem(g_mods_list, &it);
        if ((int)it.lParam != m) continue;
        ListView_SetItemState(g_mods_list, i, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_EnsureVisible(g_mods_list, i, FALSE);
    }
}
static int selected_mod() {
    int i = g_mods_list ? ListView_GetNextItem(g_mods_list, -1, LVNI_SELECTED) : -1;
    if (i < 0) return -1;
    LVITEMW it = {}; it.mask = LVIF_PARAM; it.iItem = i; ListView_GetItem(g_mods_list, &it);
    return it.lParam >= 0 && it.lParam < MOD_COUNT ? (int)it.lParam : -1;          // a group heading is no mod
}
// The help line under the tabs: how to get the selected mod, and anything odd in its folder.
static void show_mod_help(int m) {
    if (m < 0 || !g_mod_help) return;
    const ModDef& d = MODS[m];
    const ModScan& s = g_scan[m];
    wstr t;
    if (d.kind == K_STATUS) t = L"FF7R Loader comes with Materia. Apply installs it; Restore vanilla takes it out.";
    else {
        t = wstr(d.name) + L": get " + d.get + L" with Download, then Install\x2026 it (or drop it on this window).";
        if (!g_super[m].empty()) t = wstr(d.name) + L": not used now (" + g_super[m] + L").";
        if (const Newest* n = newer_build(d.id, s.build)) t += L" You have " + s.build + L"; newer: " + n->where + L" (Download).";
        if (ieq(mod_dir(m), mods_dir() + d.id + L"\\") == false) t += L" Found in " + mod_label(m) + L".";
        if (s.state != SC_READY && s.state != SC_EMPTY) t += L" " + scan_problem(m, s);
        if (!s.unverified.empty()) t += L" Not on the audited list: " + list_text(s.unverified) + L".";
        if (!s.programs.empty()) t += L" Never put in the game: " + list_text(s.programs) + L".";
        if (!s.unknown.empty()) t += L" Not recognized, left out: " + list_text(s.unknown) + L".";
    }
    SetWindowTextW(g_mod_help, t.c_str());
}
// Download (needs a mod with a page), Install... (always), Enable or Disable (the selected mod), Open folder.
static void refresh_mod_buttons() {
    int m = selected_mod();
    bool files = m >= 0 && MODS[m].kind != K_STATUS;
    State st = read_state();
    bool in = files && (MODS[m].kind == K_INSTALLER ? !scs_folder().empty() : (mod_on(m) || mod_installed(m, st)));
    if (g_mod_buttons[0]) EnableWindow(g_mod_buttons[0], files);
    if (HWND t = g_mod_buttons[2]) {
        EnableWindow(t, files);
        const wchar_t* label = in ? L"Disable" : L"Enable";
        wchar_t cur[32] = L""; GetWindowTextW(t, cur, 32);
        if (wcscmp(cur, label)) { SetWindowTextW(t, label); InvalidateRect(t, nullptr, FALSE); }
    }
    if (g_mod_buttons[3]) EnableWindow(g_mod_buttons[3], files);
}

// ---- enable / disable one mod
static bool apply_all(wstr& summary);
static int task_dialog(HWND h, const wchar_t* main, const wstr& content, const TASKDIALOG_BUTTON* b, int nb, TASKDIALOG_COMMON_BUTTON_FLAGS common,
                       PCWSTR icon = nullptr, int def = 0);
// A question with two buttons that say what they do. Esc is 'no'.
static bool ask_task(HWND owner, const wstr& head, const wstr& text, const wchar_t* yes, const wchar_t* no, bool yes_default) {
    TASKDIALOG_BUTTON b[] = { { IDOK, yes }, { IDCANCEL, no } };
    return task_dialog(owner, head.c_str(), text, b, 2, 0, nullptr, yes_default ? IDOK : IDCANCEL) == IDOK;
}
// Files that are not audited: the user decides (owner null = command line: --allow-unverified).
static bool ask_unverified(HWND owner, const Held& h) {
    if (!owner) return g_allow_unverified;
    return ask_task(owner, L"Use this build of " + wstr(MODS[h.mod].name) + L"?", L"These files aren't on Materia's audited list, maybe because they're newer:\n" +
                    list_text(h.files, 6) + L"\n\nIf you got them from the mod's own page, you can trust them.", L"Trust and use", L"Not now", false);
}
// Before Apply: downloads that changed since they were installed (or a ReShade borrowed from a mod never installed).
static void review_held(HWND owner) {
    wstr notes; std::vector<Held> held;
    off_ui(L"Checking your mods\x2026", [&] { wanted(g_stack, false, notes, nullptr, &held); });
    for (const Held& h : held) {
        bool yes = ask_unverified(owner, h);
        if (g_scans) g_scans->clear();                                    // the question was open for a while: scan again
        if (yes) trust_files(h);                                          // exactly the files shown
    }
}
// Moves everything in 'from' into 'to'; false at the first entry that won't move (its name in 'failed').
static bool move_all(const wstr& from, const wstr& to, wstr* failed = nullptr) {
    for (const wstr& n : list_dir(from, L"*", true))
        if (!move_file(from + n, to + n)) { if (failed) *failed = n; return false; }
    return true;
}
// After files moved in the Mods folder: find the mods again.
static void invalidate_scans() { g_found.clear(); if (g_scans) g_scans->clear(); }
static bool mod_install(HWND owner, int m, wstr& msg) {
    const ModDef& d = MODS[m];
    if (d.kind == K_STATUS) { msg = L"FF7R Loader comes with Materia: Apply puts it in the game."; return false; }
    const wstr checking = L"Checking " + wstr(d.name) + L"\x2026";
    ModScan s;
    off_ui(checking, [&] { s = scan_mod(m); });
    if (s.state == SC_MISSING && !s.loose.empty()) {                    // its file is loose in the Mods folder: move it in
        wstr q = L"Move " + list_text(s.loose) + L" from the Mods folder into " + mod_label(m) + L"?";
        if (owner && td_message_box(owner, q.c_str(), APP_TITLE, MB_YESNO | MB_ICONQUESTION) != IDYES) { msg = scan_problem(m, s); return false; }
        for (const wstr& n : s.loose)
            if (!move_file(mods_dir() + n, s.root + n)) { msg = L"Could not move " + n + L" into " + mod_label(m) + L"."; return false; }
        if (g_scans) g_scans->clear();
        off_ui(checking, [&] { s = scan_mod(m); });
    }
    if (s.state == SC_WRONG) {                                          // another mod's download: to its own folder, if free
        int o = mod_index(s.other);
        wstr from = mods_dir() + d.id + L"\\", to = mods_dir() + s.other + L"\\";
        if (ieq(mod_dir(m), from) && list_dir(to, L"*", true).empty()) {
            wstr q = mod_label(m) + L" holds " + MODS[o].name + L" files. Move them to Mods\\" + s.other + L"?";
            if (owner && td_message_box(owner, q.c_str(), APP_TITLE, MB_YESNO | MB_ICONQUESTION) != IDYES) { msg = scan_problem(m, s); return false; }
            wstr bad;
            if (!move_all(from, to, &bad)) { msg = L"Could not move " + bad + L" to Mods\\" + s.other + L"."; return false; }
            invalidate_scans();
            msg = wstr(MODS[o].name) + L" files moved to Mods\\" + s.other + L". Enable " + MODS[o].name + L" from its row; " + d.name + L" still needs its own download.";
            return true;
        }
    }
    if (s.state != SC_READY) { msg = scan_problem(m, s); return false; }
    if (!s.unverified.empty()) {
        Held h = { m, s.root, s.unverified };
        if (!ask_unverified(owner, h)) {
            msg = wstr(d.name) + L" not enabled: unverified files (" + list_text(s.unverified) + L").";
            return false;
        }
        trust_files(h);                                                     // not asked again for these exact files
    }
    if (d.kind == K_INSTALLER) {
        wstr exe; for (const ModItem& it : s.items) if (wild(L"*.exe", it.src.c_str())) exe = it.src;
        if (!g_cli && (INT_PTR)ShellExecuteW(owner, L"open", exe.c_str(), nullptr, parent_of(exe).c_str(), SW_SHOWNORMAL) > 32) {
            msg = L"SCSKiller's setup is running. Then use Tools, Compile shaders."; return true;
        }
        msg = L"Could not start " + exe; return false;
    }
    const bool update = !vanilla_mode() && (mod_on(m) || mod_installed(m, read_state()));   // it is in the game: new files for it
    bool ok;
    set_mod_on(m, true);
    wstr err, notes;
    off_ui(L"Putting " + wstr(d.name) + L" in the game\x2026", [&] {
        if (vanilla_mode()) { ok = apply_all(notes); if (!ok) err = notes; notes.clear(); }
        else ok = sync_mods(g_stack, false, false, err, notes);
    });
    if (!ok) { msg = wstr(d.name) + L": " + err; return false; }
    if (d.modes & STACK_MASK[g_stack]) { msg = wstr(d.name) + (update ? L": the game now has the new files." : L" enabled."); mode_notes(notes); }
    else msg = wstr(d.name) + L" is enabled. It goes in when you use " + modes_text(m) + L".";
    msg += notes;
    return true;
}
static bool mod_remove(int m, wstr& msg) {
    const ModDef& d = MODS[m];
    if (d.kind == K_INSTALLER) { open_path(L"ms-settings:appsfeatures"); msg = L"Uninstall SCSKiller in Windows Settings, Apps."; return true; }
    if (d.kind != K_FILES) return false;
    set_mod_on(m, false);
    wstr err, notes; bool ok;
    off_ui(L"Taking " + wstr(d.name) + L" out of the game\x2026", [&] { ok = sync_mods(g_stack, vanilla_mode(), false, err, notes); });
    if (!ok) { msg = wstr(d.name) + L": " + err; return false; }
    msg = wstr(d.name) + L" disabled." + notes;
    return true;
}
// ---- Install...: a downloaded archive (zip, 7z, rar; ReShade's setup is a zip inside an exe), a single mod file or
// an unzipped folder goes into the Mods folder of the mod it holds, without the files the game has no use for. Archives
// are opened with Windows' own tar.exe: zip on every Windows 10 and 11, 7z and rar on newer Windows 11. Only the newest
// download of a mod is kept: what was in its folder before goes to the Recycle Bin (the app asks first, and says when
// it is the same version). NVIDIA files are several downloads side by side, a folder each in Mods\\NVIDIA: there only
// the copies a new download brings a same or newer version of go.
// Keeps the window painting and moving until the thread is done. Clicks and keys are dropped, or with keep_input wait for
// their turn. The thread is asked before every message: on Windows a waiting message hides from
// MsgWaitForMultipleObjects that the thread has ended, so with a steady stream of them (a repaint is one) it is never seen.
static void pump(HANDLE thread, bool keep_input) {
    MSG msg;
    while (WaitForSingleObject(thread, 0) != WAIT_OBJECT_0 && PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE | (keep_input ? PM_QS_PAINT | PM_QS_POSTMESSAGE | PM_QS_SENDMESSAGE : 0))) {
        if (msg.message == WM_QUIT) { PostQuitMessage((int)msg.wParam); return; }   // for the main loop
        const UINT k = msg.message;                                        // (a button or key that comes up is let through: nothing stays pressed)
        if (((k >= WM_KEYFIRST && k <= WM_KEYLAST) || (k > WM_MOUSEMOVE && k <= WM_MOUSELAST)) && k != WM_KEYUP && k != WM_LBUTTONUP) continue;
        TranslateMessage(&msg); DispatchMessageW(&msg);
    }
}
static DWORD WINAPI off_ui_thread(LPVOID p) {
    bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE));   // the Recycle Bin wants it
    wchar_t e[16]; if (GetEnvironmentVariableW(L"MATERIA_TEST_SLOW_MS", e, 16)) Sleep(_wtoi(e));    // tests
    (*(const std::function<void()>*)p)();
    if (com) CoUninitialize();
    return 0;
}
static void off_ui(const wstr& what, const std::function<void()>& work, bool keep_input) {
    HANDLE t = g_cli || g_busy || !g_main ? nullptr : CreateThread(nullptr, 0, off_ui_thread, (LPVOID)&work, 0, nullptr);
    if (!t) { work(); return; }
    if (WaitForSingleObject(t, 60) != WAIT_OBJECT_0) {
        g_busy = true; g_busy_since = GetTickCount64();
        if (!IsWindowVisible(g_main)) { ShowWindow(g_main, SW_SHOW); UpdateWindow(g_main); }   // a slow start: the window comes first
        wchar_t before[512] = L""; GetWindowTextW(g_status, before, 512);
        SetWindowTextW(g_status, what.c_str());
        const DWORD wake = keep_input ? QS_PAINT | QS_POSTMESSAGE | QS_SENDMESSAGE | QS_TIMER : QS_ALLINPUT;
        for (ULONGLONG drawn = 0; WaitForSingleObject(t, 0) != WAIT_OBJECT_0; MsgWaitForMultipleObjects(1, &t, FALSE, 30, wake)) {
            if (GetTickCount64() - drawn >= 30) { InvalidateRect(g_status, nullptr, FALSE); drawn = GetTickCount64(); }   // the bar's next step
            pump(t, keep_input);
        }
        g_busy = false;
        SetWindowTextW(g_status, before);
        InvalidateRect(g_status, nullptr, FALSE);
    }
    CloseHandle(t);
}
static bool untar(const wstr& archive, const wstr& into) {
    wstr tar = system_file(L"tar.exe"), dir = into;
    while (dir.size() > 3 && dir.back() == L'\\') dir.pop_back();
    if (!is_file(tar) || !mkdirs(dir)) return false;
    wstr cmd = L"\"" + tar + L"\" -xf \"" + archive + L"\" -C \"" + dir + L"\"";   // tar refuses paths leaving 'into'
    STARTUPINFOW si = {}; si.cb = sizeof(si); PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(tar.c_str(), &cmd[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return false;
    CloseHandle(pi.hThread);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1; GetExitCodeProcess(pi.hProcess, &code); CloseHandle(pi.hProcess);
    return code == 0 && !list_dir(dir, L"*", true).empty();
}
static bool copy_tree(const wstr& from, const wstr& to) {
    std::vector<wstr> all; walk(from, L"", all, 0);
    mkdirs(to);
    for (const wstr& r : all) if (!copy_file(with_slash(from) + r, with_slash(to) + r)) return false;
    return true;
}
// Sends a file or folder to the Recycle Bin. With a window or 'warn', Windows asks first if it can only delete it for good.
static bool recycle(HWND h, const wstr& path, bool warn = false) {
    wstr from = path; while (from.size() > 3 && from.back() == L'\\') from.pop_back();
    from.push_back(L'\0');
    SHFILEOPSTRUCTW op = {}; op.hwnd = h; op.wFunc = FO_DELETE; op.pFrom = from.c_str();
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI | (h || warn ? FOF_WANTNUKEWARNING : 0);
    return SHFileOperationW(&op) == 0 && !op.fAnyOperationsAborted && !exists(path);
}
static const unsigned long long MAX_DOWNLOAD = 4ULL << 30;                 // NVIDIA's SDKs, the largest, are about 1 GB
static bool g_adding = false;
// NVIDIA files under 'dir' that 'box' brings in the same or a newer version; a download with nothing else left goes whole.
static std::vector<wstr> superseded(const wstr& dir, const wstr& box) {
    const ModDef& d = MODS[mod_index(L"NVIDIA")];
    auto files = [&](const wstr& at, const wstr& rel) {
        std::vector<wstr> all, r; if (is_dir(at + rel)) walk(at + rel, rel, all, 0); else all.push_back(rel);
        for (const wstr& f : all) { wstr n = file_part(f); if (wild_any(d.files, n) && !unused_ngx(n) && !dev_path(f)) r.push_back(f); }
        return r;
    };
    std::map<wstr, unsigned long long> fresh; std::vector<wstr> out;
    for (const wstr& f : files(box, L"")) { unsigned long long& v = fresh[lower(file_part(f))]; v = std::max(v, file_version(box + f)); }
    for (const wstr& top : list_dir(dir, L"*", true)) {
        std::vector<wstr> have = files(dir, top), gone;
        for (const wstr& f : have) { auto it = fresh.find(lower(file_part(f))); if (it != fresh.end() && it->second >= file_version(dir + f)) gone.push_back(f); }
        if (!gone.empty() && gone.size() == have.size()) gone = { top };
        out.insert(out.end(), gone.begin(), gone.end());
    }
    return out;
}
// What a download is beside the one already there.
enum { DL_NONE, DL_SAME, DL_EQUAL, DL_NEWER, DL_OLDER, DL_UNKNOWN };       // NONE: nothing there; EQUAL: same version, other files
static const wchar_t* const DL_NAMES[] = { L"new", L"same files", L"same version", L"newer", L"older", L"unknown version" };
static wstr main_file(int m, const ModScan& s) {                           // the file that stands for the mod's version
    for (const wstr& alt : split(split(MODS[m].main, L';')[0].c_str(), L'|'))
        for (const ModItem& it : s.items) if (wild(alt.c_str(), file_part(it.src).c_str())) return it.src;
    return L"";
}
// "3.1" (an audited build's name), "6.9.1" (the file's own version; 'full' with its last part), or empty.
static wstr download_version(int m, const ModScan& s, bool full = false) {
    if (!s.build.empty()) return s.build.substr(0, s.build.find(L','));
    unsigned long long v = file_version(main_file(m, s));
    return version_text(full ? v : v & ~0xFFFFULL);
}
static wstr file_date(const wstr& p) {
    WIN32_FILE_ATTRIBUTE_DATA fa; SYSTEMTIME t; wchar_t b[64] = L"";
    if (GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &fa) && FileTimeToSystemTime(&fa.ftLastWriteTime, &t))
        GetDateFormatEx(L"en-US", 0, &t, L"MMM d, yyyy", b, 64, nullptr);
    return b;
}
static int compare_downloads(int m, const ModScan& now, const ModScan& neu) {
    if (now.state != SC_READY || neu.state != SC_READY) return DL_NONE;
    bool same = flat_mod(MODS[m]) || now.items.size() == neu.items.size(), newer = false, older = false;
    for (const ModItem& it : neu.items) {
        const ModItem* o = nullptr; for (const ModItem& x : now.items) if (ieq(x.dest, it.dest)) o = &x;
        unsigned long long a = o ? file_version(o->src) : 0, b = file_version(it.src);
        str ha, hb;
        if (!o || !sha256_file(o->src, ha) || !sha256_file(it.src, hb) || ha != hb) same = false;
        if (!o || b > a) newer = true; else if (b < a) older = true;
    }
    if (same) return DL_SAME;
    if (flat_mod(MODS[m])) return newer ? DL_NEWER : older ? DL_OLDER : DL_EQUAL;
    if (const Newest* n = newer_build(MODS[m].id, now.build)) if (ieq(neu.build, n->build)) return DL_NEWER;
    if (const Newest* n = newer_build(MODS[m].id, neu.build)) if (ieq(now.build, n->build)) return DL_OLDER;
    unsigned long long a = file_version(main_file(m, now)), b = file_version(main_file(m, neu));
    return !a || !b ? DL_UNKNOWN : b > a ? DL_NEWER : b < a ? DL_OLDER : DL_EQUAL;
}
// One download on its way in: open_download (unpack, recognize, compare), the question, then place_download.
static bool mods_has_files(const wstr& dir);
static bool has_link(const wstr& p) {                                      // a junction or symbolic link: 'p' itself, or anything in it
    if (is_link(p)) return true;
    if (is_dir(p)) for (const wstr& n : list_dir(p, L"*", true)) if (has_link(with_slash(p) + n)) return true;
    return false;
}
struct Download {
    wstr path, name, stem, work, box, at, msg;                             // at: where a moved download sits meanwhile
    int m = -1, verdict = DL_NONE;
    bool dir = false, inside = false, moved = false;                       // inside: already in the Mods folder, so moved, not copied
    ModScan now, neu;
    std::vector<wstr> old, dropped;                                        // what it replaces, under dest; what stayed behind
    wstr dest, to;
    bool fail(const wstr& why) {
        msg = why;
        bool back = true;
        if (moved) {                                                       // the user's download goes back where it was, whole
            for (const wstr& r : dropped) back = move_file(work + L"_old\\_extra\\" + r, box + r) && back;
            back = move_file(at, path) && back;
        }
        if (!back || mods_has_files(work + L"_old")) msg += L" Some files are still in Mods\\_adding.";   // theirs: never deleted
        else if (exists(work)) delete_tree(work);
        return false;
    }
};
static bool open_download(Download& a) {
    while (a.path.size() > 3 && (a.path.back() == L'\\' || a.path.back() == L'/')) a.path.pop_back();
    const wstr& path = a.path;
    const wstr name = a.name = file_part(path);
    a.stem = name; a.work = mods_dir() + L"_adding\\";
    if (!exists(path)) { a.msg = L"Not found: " + path; return false; }
    if (ieq(with_slash(path), mods_dir()) || (ieq(with_slash(parent_of(path)), mods_dir()) && mod_index(name) >= 0)) {
        a.msg = name + L" is already a Mods folder. Pick its download instead."; return false;
    }
    a.inside = ieq(with_slash(parent_of(path)), mods_dir());
    a.dir = is_dir(path);
    static const wchar_t* const LINKED = L" has a link to another folder in it, so Materia didn't add it. Extract the download again and add that folder.";
    if (a.inside && has_link(path)) { a.msg = name + LINKED; return false; }   // moved as it is: Materia would tidy up behind the link
    if (!a.dir && name.find_last_of(L'.') != wstr::npos) a.stem = name.substr(0, name.find_last_of(L'.'));
    a.box = a.work + a.stem + L"\\"; a.at = a.dir ? a.work + a.stem : a.box + name;
    if (exists(a.work) && !recycle(g_main, a.work)) {                          // a run that stopped half way left a download there
        a.msg = L"Couldn't clear Mods\\_adding, left from an interrupted Install\x2026. Move or delete that folder, then try again."; return false;
    }
    if (a.dir) {                                                              // looked at before anything is copied
        wstr d = with_slash(path);
        for (const wstr& in : { mods_dir(), g_game, g_self_dir })
            if (ieq(in.substr(0, d.size()), d)) { a.msg = name + L" holds more than one mod's download. Pick the mod's own folder."; return false; }
        if (detect_folder(d) < 0) { a.msg = name + L" isn't a mod Materia knows. Pick the folder you extracted the download to."; return false; }
        if (tree_size(d) > MAX_DOWNLOAD) { a.msg = name + L" is too big for one mod's download. Pick the mod's own folder."; return false; }
    }
    bool ok;
    if (a.dir) ok = a.inside ? (a.moved = move_file(path, a.at)) : copy_tree(path, a.box);
    else {
        ok = (matches(name, ARCHIVE_EXT) || wild(L"*.exe", name.c_str())) && untar(path, a.box);
        if (!ok && !matches(name, ARCHIVE_EXT)) {                            // a mod that is one file (an add-on, a setup)
            if (exists(a.work)) delete_tree(a.work);
            ok = a.inside ? (a.moved = move_file(path, a.at)) : copy_file(path, a.at);
        }
    }
    if (!ok) return matches(name, ARCHIVE_EXT) ? a.fail(L"Windows couldn't open " + name + L". Extract it (7-Zip, or right-click it and Extract All), then add the folder.")
                                              : a.fail(L"Could not copy " + name + L" into the Mods folder.");
    if (has_link(a.box)) return a.fail(name + LINKED);
    const int m = a.m = detect_folder(a.box);
    if (m < 0 || MODS[m].kind == K_STATUS)
        return a.fail(name + L" isn't a mod Materia knows. If it's an archive Windows can't open, extract it first and add the folder.");
    a.neu = scan_dir(m, a.box, false);
    if (a.neu.state == SC_READY) {                                           // only the files the game uses go on
        std::vector<wstr> all; walk(a.box, L"", all, 0);
        for (const wstr& r : all) {
            bool need = false; for (const ModItem& it : a.neu.items) need = need || ieq(it.src, a.box + r);
            if (need) continue;
            SetFileAttributesW((a.box + r).c_str(), FILE_ATTRIBUTE_NORMAL);
            if (a.moved ? move_file(a.box + r, a.work + L"_old\\_extra\\" + r) : DeleteFileW((a.box + r).c_str()) != 0) a.dropped.push_back(r);
        }
        for (const wstr& n : list_dir(a.box, L"*", true)) if (is_dir(a.box + n)) remove_empty_tree(a.box + n);
    }
    a.dest = mods_dir() + MODS[m].id + L"\\"; a.to = a.dest;
    a.now = scan_mod_now(m);
    a.verdict = compare_downloads(m, a.now, a.neu);
    if (flat_mod(MODS[m])) { a.old = superseded(a.dest, a.box); a.to = with_slash(unique_path(a.dest + a.stem)); }
    else {
        a.old = list_dir(a.dest, L"*", true);
        if (!a.old.empty() && a.verdict == DL_NONE) a.verdict = DL_UNKNOWN;   // something is there, whatever it is
    }
    return true;
}
// Replace what is there? Says whether this is the same version, a newer or an older one. No question when nothing is
// there, or when NVIDIA files only add to each other.
static bool ask_replace(HWND h, const Download& a) {
    const int m = a.m; const wstr mod = MODS[m].name;
    if (a.verdict == DL_NONE || (flat_mod(MODS[m]) && a.verdict == DL_NEWER && a.old.empty())) return true;
    const wstr bin = a.old.empty() ? L"" : L" The old files go to the Recycle Bin.";
    if (flat_mod(MODS[m])) switch (a.verdict) {
        case DL_NEWER: return ask_task(h, L"Update NVIDIA files?", L"This download has: " + a.neu.build + L".\nIt replaces: " + list_text(a.old, 4) + L"." + bin, L"Update", L"Not now", true);
        case DL_OLDER: return ask_task(h, L"You already have newer NVIDIA files", L"Nothing in " + a.name + L" is newer than what you have. Add it anyway?", L"Add anyway", L"Keep mine", false);
        default: return ask_task(h, L"You already have these NVIDIA files", L"This download has the same versions: " + a.neu.build + L". Replace them anyway?", L"Replace anyway", L"Keep mine", false);
    }
    wstr was = download_version(m, a.now), is = download_version(m, a.neu);
    if (was == is && a.verdict != DL_SAME && a.verdict != DL_EQUAL) { was = download_version(m, a.now, true); is = download_version(m, a.neu, true); }
    const wstr mine = mod + (was.empty() ? L"" : L" " + was);
    switch (a.verdict) {
    case DL_SAME: return ask_task(h, L"You already have " + (was.empty() ? L"this " + mod + L" download" : mine), L"These are the same files. Replace them anyway?", L"Replace anyway", L"Keep mine", false);
    case DL_EQUAL: return ask_task(h, L"You already have " + mine, L"This download is the same version, but some files are different. Replace yours anyway?" + bin, L"Replace anyway", L"Keep mine", false);
    case DL_NEWER: return ask_task(h, L"Update " + mine + L" to " + is + L"?", L"This download is newer." + bin, L"Update", L"Not now", true);
    case DL_OLDER: return ask_task(h, L"Replace " + mine + L" with the older " + is + L"?", L"Yours is newer." + bin, L"Use the older one", L"Keep mine", false);
    }
    wstr d1 = file_date(main_file(m, a.now)), d2 = file_date(main_file(m, a.neu)), when;
    if (!d1.empty() && !d2.empty() && d1 != d2) when = L"Materia can't read its version. Its files are from " + d2 + L", yours are from " + d1 + L".";
    else when = L"Materia can't tell which one is newer.";
    return ask_task(h, L"Replace " + mine + L" with " + (is.empty() ? a.name : is) + L"?", when + bin, L"Replace", L"Keep mine", true);
}
static bool place_download(Download& a) {
    const ModDef& d = MODS[a.m];
    const wstr kept = a.work + L"_old\\";
    wstr bad; bool out = true;
    for (const wstr& n : a.old) if (out && !move_file(a.dest + n, kept + n)) { bad = n; out = false; }
    bool in = out && move_all(a.box, a.to, &bad);
    auto undo = [&]() {                                                     // the folder goes back as it was
        if (out) move_all(a.to, a.box);
        if (!ieq(a.to, a.dest)) RemoveDirectoryW(a.to.c_str());
        for (const wstr& n : a.old) if (exists(kept + n)) move_file(kept + n, a.dest + n);
    };
    if (!in) { undo(); return a.fail(L"Could not move " + bad + L" in Mods\\" + d.id + L" (is a program using it?). Nothing changed there."); }
    if (exists(kept) && !recycle(g_main, kept)) {
        undo(); return a.fail(L"Couldn't send the old files in Mods\\" + wstr(d.id) + L" to the Recycle Bin, so nothing changed there.");
    }
    delete_tree(a.work);
    invalidate_scans();
    a.msg = wstr(d.name) + L" added to Mods\\" + d.id + L"." + (a.old.empty() ? L"" : L" The old files are in the Recycle Bin.");
    mlog(L"add download: " + a.name + L" -> Mods\\" + d.id + L" (" + DL_NAMES[a.verdict] + L")" +
         (a.dropped.empty() ? L"" : L", not needed: " + list_text(a.dropped, 40)));
    return true;
}
// Returns the mod it went to, -1 (msg says why) or -2: the user kept what was there. With 'ask', a window, it asks
// before replacing a download; the command line replaces it.
static int add_download(const wstr& path, wstr& msg, HWND ask = nullptr) {
    Download a; a.path = full_path(path);
    bool ok = false;
    off_ui(L"Opening " + file_part(a.path) + L"\x2026", [&] { ok = open_download(a); });
    if (ok && ask && !ask_replace(ask, a)) {
        off_ui(L"Tidying up\x2026", [&] { a.fail(L""); });
        msg = wstr(MODS[a.m].name) + L": kept the one you had."; return -2;
    }
    if (ok) off_ui(L"Adding " + a.name + L" to the Mods folder\x2026", [&] { ok = place_download(a); });
    msg = a.msg;
    if (ok) cli_log(L"add compared: " + wstr(DL_NAMES[a.verdict]));
    return ok ? a.m : -1;
}
static void select_mod_row(int m);
static void ui_mod_result(bool ok, const wstr& msg);
// Install..., from the button or files dropped on the window: each goes to its folder. A mod in use is updated in the
// game right away; for another one Materia asks.
static void ui_add_downloads(HWND h, const std::vector<wstr>& paths) {
    if (g_adding || g_busy || paths.empty()) return;
    g_adding = true;
    for (const wstr& p : paths) {
        wstr msg; int m = add_download(p, msg, h);
        refresh_info();
        set_status(msg);
        if (m == -2) continue;
        if (m < 0) { td_message_box(h, msg.c_str(), APP_TITLE, MB_ICONWARNING); continue; }
        select_mod_row(m);
        const bool in = MODS[m].kind == K_FILES && !vanilla_mode() && (mod_on(m) || mod_installed(m, read_state())), setup = MODS[m].kind == K_INSTALLER;
        if (!in && g_scan[m].state == SC_READY) {
            wstr v = download_version(m, g_scan[m]), what = wstr(MODS[m].name) + (v.empty() || flat_mod(MODS[m]) ? L"" : L" " + v);
            if (!ask_task(h, what + (flat_mod(MODS[m]) ? L" are ready" : L" is ready"), setup ? L"Run its setup now?" : L"Put it in the game now? You can also do it later with Enable.",
                          setup ? L"Run setup" : L"Enable", L"Not now", true)) continue;
        }
        ScanOnce once; wstr r; bool ok = mod_install(h, m, r);
        ui_mod_result(ok, r);
    }
    g_adding = false;
}
static void pick_downloads(HWND h) {
    wchar_t file[MAX_PATH * 4] = L"";
    wstr start = known_folder(FOLDERID_Downloads);
    OPENFILENAMEW of = {}; of.lStructSize = sizeof(of); of.hwndOwner = h;
    of.lpstrFilter = L"Mod downloads\0*.zip;*.7z;*.rar;*.exe;*.dll;*.addon;*.addon64;*.asi;*.pak\0All files\0*.*\0";
    of.lpstrFile = file; of.nMaxFile = MAX_PATH * 4; of.lpstrInitialDir = start.c_str();
    of.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER | OFN_ALLOWMULTISELECT;
    of.lpstrTitle = L"Install a mod you downloaded";
    if (!GetOpenFileNameW(&of)) return;
    std::vector<wstr> paths;
    wstr first = file;
    for (const wchar_t* p = file + first.size() + 1; *p; p += wcslen(p) + 1) paths.push_back(with_slash(first) + p);
    if (paths.empty()) paths.push_back(first);
    ui_add_downloads(h, paths);
}
static void ui_mod_result(bool ok, const wstr& msg) {
    set_status(msg);
    refresh_info();
    refresh_mod_buttons();
    if (!ok && g_denied && td_message_box(g_main, (msg + L"\n\nWindows refused access to the game folder. Restart Materia as administrator?").c_str(),
                                       APP_TITLE, MB_YESNO | MB_ICONWARNING) == IDYES) restart_elevated();
    else if (!ok && !msg.empty()) td_message_box(g_main, flat(msg).c_str(), APP_TITLE, MB_ICONWARNING);
}
// For Copy report and --status: one line per mod.
static wstr mods_text() {
    State st = read_state();
    wstr s = L"Mods folder: " + mods_dir() + L"\r\n";
    if (!g_dlss_cfg.empty()) s += L"DLSS folder: " + g_dlss_cfg + L"\r\n";
    if (vanilla_mode()) s += L"VANILLA: Restore vanilla is on; Apply puts the mods back.\r\n";
    scan_all_mods(true);
    for (int m = 0; m < MOD_COUNT; ++m) {
        int t1 = 0, t2 = 0;
        wstr f = files_text(m, t1), st_t = state_text(m, st, t2);
        s += wstr(MODS[m].id) + L": " + f + L" | " + st_t;
        if (!g_super[m].empty()) s += L" | " + g_super[m];
        if (MODS[m].kind != K_STATUS && !ieq(mod_dir(m), mods_dir() + MODS[m].id + L"\\")) s += L" | in " + mod_label(m);
        if (!g_scan[m].unknown.empty()) s += L" | left out: " + list_text(g_scan[m].unknown);
        if (!g_scan[m].programs.empty()) s += L" | programs: " + list_text(g_scan[m].programs);
        s += L"\r\n";
    }
    wstr dl;                                                         // which DLSS files the game loads, and from which mod
    for (const wchar_t* n : { L"nvngx_dlss.dll", L"nvngx_dlssg.dll", L"nvngx_dlssd.dll", L"nvngx_dlssnr.dll",
                              L"Luma\\Bin\\DLSS\\nvngx_dlss.dll", L"Luma\\Bin\\Streamline\\nvngx_dlssg.dll" }) {
        if (!is_file(g_game + n)) continue;
        wstr v = version_text(file_version(g_game + n)), from;
        int o = find_owned(st, wstr(L"G\\") + n); if (o >= 0) from = st.files[o].mod;
        dl += (dl.empty() ? L"" : L", ") + wstr(ngx_feature(file_part(n))) + L" " + (v.empty() ? wstr(L"?") : v) + (from.empty() ? wstr() : L" (" + from + L")");
    }
    if (!dl.empty()) s += L"DLSS in the game: " + dl + L"\r\n";
    if (scs_recorder()) s += L"SCSKiller's recorder is on (d3d12.dll).\r\n";
    for (const ShaderCache& c : shader_caches()) s += L"Shader cache: " + c.now + (c.moved ? L" (moved)" : L"") + L"\r\n";
    if (is_file(g_game + L"OptiScaler.ini")) s += L"OptiScaler: in the game folder (Materia no longer uses it)\r\n";
    if (ffviihook_present()) s += L"FFVIIHook (xinput1_3.dll): PRESENT. Remove it: FF7R Loader replaces it.\r\n";
    if (is_file(g_game + L"dwmapi.dll") || is_dir(g_game + L"ue4ss")) s += L"UE4SS: present. Not needed with FF7R Loader.\r\n";
    if (test_on()) s += L"ANTI-PLACEBO TEST IS ON (Tools).\r\n";
    return s;
}
// Quick setup: enables every mod this mode can use whose download is ready, then lists the needed mods still
// missing and opens their Download pages in order (the user then uses Install...). Materia downloads nothing itself.
static std::vector<int> quick_missing() {
    std::vector<int> v;
    for (int m = 0; m < MOD_COUNT; ++m) {
        if (MODS[m].kind != K_FILES || !MODS[m].page || g_scan[m].state == SC_READY) continue;
        if (mod_need(m, g_stack) == 2 || (mod_on(m) && (MODS[m].modes & STACK_MASK[g_stack]) && g_super[m].empty())) v.push_back(m);
    }
    return v;
}
static bool quick_setup(HWND owner, wstr& msg) {
    scan_all_mods();
    const State st = read_state();
    wstr done, fail; bool ok = true;
    for (int m = 0; m < MOD_COUNT; ++m) {
        // Only what the mode needs (Luma, Async, ReShade for RenoDX): an optional mod left off stays off.
        // One that is on but not in the game (its download came later) goes in too.
        if (MODS[m].kind != K_FILES || (mod_on(m) && mod_installed(m, st)) || g_scan[m].state != SC_READY || mod_need(m, g_stack) != 2) continue;
        wstr one;
        if (mod_install(owner, m, one)) done += (done.empty() ? L"" : L", ") + wstr(MODS[m].name);
        else { ok = false; fail += one + L" "; }
    }
    scan_all_mods();
    std::vector<int> miss = quick_missing();
    wstr names;
    for (int m : miss) names += (names.empty() ? L"" : L", ") + wstr(MODS[m].name);
    msg = (done.empty() ? wstr() : L"Enabled: " + done + L". ") + trim(fail);
    if (miss.empty()) { if (done.empty() && ok) msg = wstr(STACK_SHORT[g_stack]) + L": nothing missing."; return ok; }
    msg += (msg.empty() || msg.back() == L' ' ? L"" : L" ") + wstr(L"Still needed: ") + names + L".";
    if (g_cli) { for (int m : miss) cli_log(L"quick setup: open " + wstr(MODS[m].page)); return ok; }
    wstr q = wstr(STACK_SHORT[g_stack]) + L" still needs:\n\n";
    for (int m : miss) q += L"\x2022  " + wstr(MODS[m].name) + L": " + MODS[m].get + L"\n";
    q += L"\nOpen " + wstr(miss.size() > 1 ? L"their download pages" : L"its download page") + L"? Then use Install\x2026 with each download.";
    if (td_message_box(owner, q.c_str(), L"Quick setup", MB_YESNO | MB_ICONQUESTION) == IDYES)
        for (int m : miss) open_path(MODS[m].page);
    return ok;
}

// ---- segmented control (Text size, Theme, the Settings sub-pages): one row of choices; click, or Left/Right when
// focused. Its window text is the selected label. Tests: SEG_PICK (wParam = index) picks like a click.
static const UINT SEG_PICK = WM_APP + 41;
struct SegData { int sel, n, hot; const wchar_t* const* labels; };
static SegData* seg_data(HWND h) { return (SegData*)GetWindowLongPtrW(h, GWLP_USERDATA); }
static int seg_value(HWND h) { SegData* d = h ? seg_data(h) : nullptr; return d ? d->sel : 0; }
static void seg_pick(HWND h, int i, bool notify) {
    SegData* d = seg_data(h);
    if (!d || i < 0 || i >= d->n) return;
    d->sel = i;
    SetWindowTextW(h, d->labels[i]);
    InvalidateRect(h, nullptr, FALSE);
    if (notify) SendMessageW(GetParent(h), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(h), 0), (LPARAM)h);
}
// Segment edges e[0..n]: each segment gets its label's width plus an equal share of the rest.
static const int SEG_MAX = 8;
static void seg_edges(const SegData* d, int width, int* e) {
    int tw[SEG_MAX] = {}, sum = 0;
    for (int k = 0; k < d->n; ++k) sum += tw[k] = text_width(g_bold, d->labels[k]);
    e[0] = 0;
    for (int k = 0; k < d->n; ++k) e[k + 1] = e[k] + tw[k] + ((width - sum) * (k + 1) / d->n - (width - sum) * k / d->n);
}
static LRESULT CALLBACK seg_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    SegData* d = seg_data(h);
    RECT c; GetClientRect(h, &c);
    int e[SEG_MAX + 1] = {};                                             // measured only for paint and the mouse
    if (d && (m == WM_PAINT || m == WM_LBUTTONDOWN || m == WM_MOUSEMOVE)) seg_edges(d, c.right, e);
    auto at = [&](int x) { int i = 0; if (d) while (i < d->n - 1 && x >= e[i + 1]) ++i; return i; };
    switch (m) {
    case WM_NCDESTROY: delete d; SetWindowLongPtrW(h, GWLP_USERDATA, 0); break;
    case WM_GETDLGCODE: return DLGC_WANTARROWS;
    case WM_SETFOCUS: case WM_KILLFOCUS: InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_LBUTTONDOWN: SetFocus(h); if (d && at((short)LOWORD(l)) != d->sel) seg_pick(h, at((short)LOWORD(l)), true); return 0;
    case WM_KEYDOWN:
        if (!d) return 0;
        if ((w == VK_LEFT || w == VK_UP) && d->sel > 0) seg_pick(h, d->sel - 1, true);
        if ((w == VK_RIGHT || w == VK_DOWN) && d->sel < d->n - 1) seg_pick(h, d->sel + 1, true);
        return 0;
    case WM_MOUSEMOVE: {
        int i = at((short)LOWORD(l));
        if (d && d->hot != i) { d->hot = i; InvalidateRect(h, nullptr, FALSE); }
        TRACKMOUSEEVENT te = { sizeof(te), TME_LEAVE, h, 0 }; TrackMouseEvent(&te);
        return 0;
    }
    case WM_MOUSELEAVE: if (d) d->hot = -1; InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_SETCURSOR: SetCursor(LoadCursor(nullptr, IDC_HAND)); return TRUE;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC target = BeginPaint(h, &ps);
        if (d) {
            Buffered b(target, c);
            FillRect(b.dc, &c, brush_for(bg_behind(h)));
            bool focus = GetFocus() == h && keyboard_cues(h);
            float one = hair();
            {
                Gfx g(b.dc);
                g.fill(c, SF(8), col::field); g.frame(c, SF(8), col::border, one);
                for (int i = 0; i < d->n; ++i) {
                    RECT s = { e[i], c.top, e[i + 1], c.bottom };
                    RECT f = s; InflateRect(&f, -S(4), -S(4));
                    if (i == d->sel) g.fill(f, SF(5), col::accent_fill);
                    else if (i == d->hot) g.fill(f, SF(5), col::hover);
                    if (i == d->sel && focus) { RECT r = f; InflateRect(&r, S(2), S(2)); focus_ring(g, r, SF(6)); }
                }
            }
            for (int i = 0; i < d->n; ++i) {
                RECT s = { e[i], c.top, e[i + 1], c.bottom };
                draw_text(b.dc, d->labels[i], s, i == d->sel ? g_bold : g_font, i == d->sel ? col::on_accent : col::text,
                          DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_END_ELLIPSIS);
            }
        }
        EndPaint(h, &ps);
        return 0;
    }
    }
    if (m == SEG_PICK) { seg_pick(h, (int)w, true); return 0; }
    return DefWindowProcW(h, m, w, l);
}
static HWND seg_create(HWND parent, int x, int y, int w, int h, int id, const wchar_t* const* labels, int n, int sel) {
    if (n > SEG_MAX) n = SEG_MAX;
    HWND s = mk(parent, L"MateriaSeg", labels[sel], WS_TABSTOP, x, y, w, h, id);
    SetWindowLongPtrW(s, GWLP_USERDATA, (LONG_PTR)new SegData{ sel, n, -1, labels });
    return s;
}
// ---- slider (Text size): a track with a dot at each stop, a thumb and the chosen value. Click or drag; Left/Right,
// Home and End when focused. The choice applies when the mouse is released. Its window text is the chosen label.
// Tests: SEG_PICK (wParam = index) picks like a click.
struct SliderData { int sel, n, drag; const wchar_t* const* labels; };   // drag: -1, or the stop under the thumb while dragging
static SliderData* slider_data(HWND h) { return (SliderData*)GetWindowLongPtrW(h, GWLP_USERDATA); }
static int slider_value(HWND h) { SliderData* d = h ? slider_data(h) : nullptr; return d ? d->sel : 0; }
static void slider_pick(HWND h, int i, bool notify) {
    SliderData* d = slider_data(h);
    if (!d || i < 0 || i >= d->n || i == d->sel) return;
    d->sel = i;
    SetWindowTextW(h, d->labels[i]);
    InvalidateRect(h, nullptr, FALSE);
    if (notify) SendMessageW(GetParent(h), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(h), 0), (LPARAM)h);
}
// The track runs x0..x1 (client pixels); the value is drawn to its right.
static void slider_track(HWND h, const RECT& c, int& x0, int& x1) {
    SliderData* d = slider_data(h);
    int lw = 0; for (int i = 0; d && i < d->n; ++i) lw = std::max(lw, text_width(g_bold, d->labels[i]));
    x0 = S(14); x1 = std::max(x0 + S(40), (int)c.right - lw - S(20));
}
static int slider_stop_at(HWND h, const RECT& c, int x) {
    SliderData* d = slider_data(h); int x0, x1; slider_track(h, c, x0, x1);
    int i = (int)(((double)(x - x0) * (d->n - 1)) / (x1 - x0) + 0.5 + 1e6) - 1000000;   // rounds toward the nearest stop, also left of x0
    return i < 0 ? 0 : i > d->n - 1 ? d->n - 1 : i;
}
static LRESULT CALLBACK slider_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    SliderData* d = slider_data(h);
    RECT c; GetClientRect(h, &c);
    switch (m) {
    case WM_NCDESTROY: delete d; SetWindowLongPtrW(h, GWLP_USERDATA, 0); break;
    case WM_GETDLGCODE: return DLGC_WANTARROWS;
    case WM_SETFOCUS: case WM_KILLFOCUS: InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_LBUTTONDOWN:
        SetFocus(h);
        if (d) { SetCapture(h); d->drag = slider_stop_at(h, c, (short)LOWORD(l)); InvalidateRect(h, nullptr, FALSE); }
        return 0;
    case WM_MOUSEMOVE:
        if (d && d->drag >= 0) { int i = slider_stop_at(h, c, (short)LOWORD(l)); if (i != d->drag) { d->drag = i; InvalidateRect(h, nullptr, FALSE); } }
        else if (d) { TRACKMOUSEEVENT te = { sizeof(te), TME_LEAVE, h, 0 }; TrackMouseEvent(&te); InvalidateRect(h, nullptr, FALSE); }
        return 0;
    case WM_MOUSELEAVE: InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_LBUTTONUP:
        if (d && d->drag >= 0) { int i = d->drag; d->drag = -1; ReleaseCapture(); InvalidateRect(h, nullptr, FALSE); slider_pick(h, i, true); }
        return 0;
    case WM_CAPTURECHANGED: if (d && d->drag >= 0) { d->drag = -1; InvalidateRect(h, nullptr, FALSE); } return 0;
    case WM_KEYDOWN:
        if (!d) return 0;
        if (w == VK_LEFT || w == VK_DOWN) slider_pick(h, d->sel - 1, true);
        else if (w == VK_RIGHT || w == VK_UP) slider_pick(h, d->sel + 1, true);
        else if (w == VK_HOME) slider_pick(h, 0, true);
        else if (w == VK_END) slider_pick(h, d->n - 1, true);
        return 0;
    case WM_SETCURSOR: SetCursor(LoadCursor(nullptr, IDC_HAND)); return TRUE;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC target = BeginPaint(h, &ps);
        if (d) {
            Buffered b(target, c);
            FillRect(b.dc, &c, brush_for(bg_behind(h)));
            int x0, x1; slider_track(h, c, x0, x1);
            int shown = d->drag >= 0 ? d->drag : d->sel, cy = c.bottom / 2;
            bool focus = GetFocus() == h && keyboard_cues(h);
            POINT mp; GetCursorPos(&mp); ScreenToClient(h, &mp);
            bool hot = d->drag >= 0 || PtInRect(&c, mp);
            auto stop_x = [&](int i) { return x0 + (x1 - x0) * i / (d->n - 1); };
            {
                Gfx g(b.dc);
                float th = SF(4);                                   // track 4 px, a plain line; thumb 20 px (at 100% scale)
                RECT t = { x0, (LONG)(cy - th / 2), x1, (LONG)(cy + th / 2 + 0.5f) };
                g.fill(t, th / 2, col::border);
                RECT f = { x0, t.top, stop_x(shown), t.bottom }; if (f.right > f.left) g.fill(f, th / 2, col::accent_fill);
                float r = SF(hot ? 10.5f : 10), cx = (float)stop_x(shown);
                draw_thumb(g, cx, (float)cy, hot, false);
                if (focus) g.ring(cx, (float)cy, r + SF(5), col::accent, hair(2));
            }
            RECT lr = { x1 + S(16), c.top, c.right, c.bottom };
            draw_text(b.dc, d->labels[shown], lr, g_bold, col::text, DT_SINGLELINE | DT_LEFT | DT_VCENTER);
        }
        EndPaint(h, &ps);
        return 0;
    }
    }
    if (m == SEG_PICK) { slider_pick(h, (int)w, true); return 0; }
    return DefWindowProcW(h, m, w, l);
}
static HWND slider_create(HWND parent, int x, int y, int w, int h, int id, const wchar_t* const* labels, int n, int sel) {
    HWND s = mk(parent, L"MateriaSlider", labels[sel], WS_TABSTOP, x, y, w, h, id);
    SetWindowLongPtrW(s, GWLP_USERDATA, (LONG_PTR)new SliderData{ sel, n, -1, labels });
    return s;
}
// Mods: the summary and the folders on top, the list, the selected mod's help, then its buttons.
static void build_mods_page() {
    HWND pg = g_pages[P_MODS];
    g_ah = H_PROP; g_av = V_FIX;
    g_mods_head = mk_text(pg, L"", 24, 16, 470, 32, TONE_GOOD, g_head, SS_LEFT | SS_CENTERIMAGE | SS_ENDELLIPSIS);
    add_tip(mk_btn(pg, L"DLSS folder\x2026", BK_NORMAL, 610, 16, 140, 32, ID_DLSS_PICK),
            L"A folder of NVIDIA DLSS files you share between games, like DLSSX's output.");
    add_tip(mk_btn(pg, L"Change Mods folder\x2026", BK_NORMAL, 758, 16, 178, 32, ID_MODS_PICK),
            L"Any folder for your mod downloads. Every Materia copy on this PC uses it.");
    add_tip(mk_btn(pg, L"Refresh", BK_NORMAL, 502, 16, 100, 32, ID_MODS_REFRESH),
            L"Looks at the Mods folder again, after you add or remove files.");
    g_av = V_STRETCH;
    deco(pg, DECO_FIELD, 24, 60, 912, 344);
    g_mods_list = CreateWindowExW(0, WC_LISTVIEWW, L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL |
                                  LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, S(25), S(61), S(910), S(342), pg, (HMENU)(INT_PTR)ID_MODS_LIST, g_inst, nullptr);
    SetWindowSubclass(ListView_GetHeader(g_mods_list), list_header_size, 8, 0);
    SendMessageW(g_mods_list, WM_SETFONT, (WPARAM)g_font, TRUE);
    g_lay.push_back({ g_mods_list, pg, { 25, 61, 935, 403 }, H_PROP, V_STRETCH, F_TEXT });
    ListView_SetExtendedListViewStyle(g_mods_list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_INFOTIP);
    const wchar_t* cols[] = { L"Mod", L"What it does", L"Needed", L"Download", L"Status" };   // fit_mod_columns gives them their widths
    for (int i = 0; i < 5; ++i) {
        LVCOLUMNW c = {}; c.mask = LVCF_TEXT; c.pszText = (LPWSTR)cols[i];
        ListView_InsertColumn(g_mods_list, i, &c);
    }
    g_av = V_END;
    g_mod_help = mk_text(pg, L"Pick a mod to see where to get it.", 24, 412, 912, 44, TONE_DIM);
    // In the order a mod is set up: get it, hand it to Materia, put it in the game. Then the folder and Quick setup.
    struct B { const wchar_t* t; int id; int x, w; int kind; const wchar_t* tip; } bs[] = {
        { L"Download", ID_MOD_PAGE, 24, 136, BK_NORMAL, L"Opens the mod's download page." },
        { L"Install\x2026", ID_MOD_ADD, 168, 112, BK_NORMAL, L"Pick what you downloaded (zip, 7z, file). Materia puts it in the mod's folder. Or drop it on this window." },
        { L"Enable", ID_MOD_INSTALL, 288, 112, BK_NORMAL, L"Enable checks the mod's files and puts them in the game; Disable takes them out. Anything they replace comes back." },
        { L"Open folder", ID_MOD_FOLDER, 646, 130, BK_NORMAL, L"The mod's folder in the Mods folder." },
        { L"Quick setup", ID_QUICK_SETUP, 784, 152, BK_PRIMARY, L"Enables the mods this graphics mode needs, if they're downloaded, then opens the download pages of what's still missing." } };
    for (int i = 0; i < 5; ++i) {
        HWND b = mk_btn(pg, bs[i].t, bs[i].kind, bs[i].x, 468, bs[i].w, 32, bs[i].id);
        add_tip(b, bs[i].tip);
        if (i < 4) g_mod_buttons[i] = b;
    }
    g_ah = H_FIX; g_av = V_FIX;
}
// Tools: shaders and troubleshooting, folders, then what the loader did at the last game start.
static void build_tools_page() {
    HWND pg = g_pages[P_TOOLS];
    struct B { const wchar_t* t; int id; const wchar_t* tip; };
    auto grid = [&](const B* b, int n, int x, int y, int cols, int bw) {
        for (int i = 0; i < n; ++i) {
            HWND h = mk_btn(pg, b[i].t, BK_NORMAL, x + (i % cols) * (bw + 8), y + (i / cols) * 40, bw, 32, b[i].id);
            if (b[i].id == ID_T_TEST) g_test_btn = h;
            if (b[i].id == ID_T_FIX) g_fix_btn = h;
            if (b[i].tip) add_tip(h, b[i].tip);
        }
    };
    g_ah = H_PROP; g_av = V_FIX;
    static const B shaders[] = {
        { L"Compile shaders", ID_T_SCS_COMPILE, L"SCSKiller compiles the game's shaders so they don't stutter. Again after game or driver updates." },
        { L"Shader cache\x2026", ID_T_SCS_CACHE, L"Where compiled shaders are saved. Move them to another drive, or raise the size limit." },
        { L"Frame times", ID_T_SCS_OPEN, L"Opens SCSKiller: frame times of the last session." } };
    static const B help[] = {
        { L"Copy report", ID_T_COPY, L"PC details, mods and the loader report, ready to paste." },
        { L"In-game settings", ID_T_INGAME, L"What to set once in the game's own menu." },
        { L"Start anti-placebo test", ID_T_TEST, L"Next start: 30 fps and a blurry image, to prove settings reach the game." },
        { L"DLSS indicator", ID_T_DLSSIND, L"NVIDIA's on-screen DLSS label: version, preset and real render size." } };
    static const B files[] = {
        { L"Game folder", ID_T_GAME, nullptr },
        { L"Engine.ini folder", ID_T_ENGINEINI, L"Documents\\My Games\\FINAL FANTASY VII REMAKE\\Saved\\Config\\WindowsNoEditor" },
        { L"Mods folder", ID_OPEN_STACKS, L"Unzip mod downloads here, one folder each." },
        { L"My CVars", ID_T_USER, L"ff7_cvars_user.txt: your own lines, applied last." },
        { L"FF7RemakeFix.ini", ID_T_FIX, L"Ultrawide, HUD, movies, vignette. Needs FF7RemakeFix." } };
    deco(pg, DECO_CARD, 24, 16, 452, 140, L"Shaders");
    grid(shaders, 3, 40, 56, 2, 206);
    deco(pg, DECO_CARD, 492, 16, 444, 140, L"Troubleshoot");
    grid(help, 4, 508, 56, 2, 202);
    SetWindowTextW(GetDlgItem(pg, ID_T_DLSSIND), dlss_indicator_label().c_str());
    deco(pg, DECO_CARD, 24, 172, 912, 92, L"Open");
    grid(files, 5, 40, 212, 5, 169);
    g_av = V_STRETCH;
    deco(pg, DECO_CARD, 24, 280, 912, 220, L"Last game start");
    g_av = V_FIX;
    add_tip(mk_btn(pg, L"Open log file", BK_NORMAL, 796, 288, 124, 32, ID_T_LOG), L"ff7r_loader.log in the game folder.");
    g_av = V_STRETCH;
    deco(pg, DECO_FIELD, 40, 328, 880, 156);
    g_report_edit = mk(pg, L"EDIT", L"", ES_MULTILINE | ES_READONLY | WS_VSCROLL, 48, 334, 868, 146, 0, g_font);
    g_ah = H_FIX; g_av = V_FIX;
    refresh_test_button();
    SetWindowTextW(GetDlgItem(g_pages[P_TOOLS], ID_T_DLSSIND), dlss_indicator_label().c_str());
}
// Options: appearance, Materia's settings, and the two ways to undo everything.
static const wchar_t* const THEME_SEG[3] = { L"Dark", L"Light", L"Match Windows" };
static const int THEME_OF_SEG[3] = { TH_DARK, TH_LIGHT, TH_SYSTEM };
static const wchar_t* const SIZE_SEG[5] = { L"70%", L"85%", L"100%", L"125%", L"150%" };
static void build_options_page() {
    HWND pg = g_pages[P_OPTIONS];
    g_ah = H_PROP; g_av = V_FIX;
    deco(pg, DECO_CARD, 24, 16, 452, 148, L"Appearance");
    mk_text(pg, L"Theme", 40, 56, 84, 36, TONE_NONE, nullptr, SS_LEFT | SS_CENTERIMAGE);
    int ts = 0; for (int i = 0; i < 3; ++i) if (THEME_OF_SEG[i] == g_theme_pref) ts = i;
    g_theme_seg = seg_create(pg, 124, 56, 336, 36, ID_THEME, THEME_SEG, 3, ts);
    add_tip(g_theme_seg, L"Match Windows follows Windows' light or dark mode.");
    deco(pg, DECO_DIVIDER, 40, 102, 420, 1);
    mk_text(pg, L"Text size", 40, 112, 84, 36, TONE_NONE, nullptr, SS_LEFT | SS_CENTERIMAGE);
    g_textsize = slider_create(pg, 124, 112, 336, 36, ID_TEXTSIZE, SIZE_SEG, 5, text_size_index());
    add_tip(g_textsize, L"Makes all text and controls larger. Dragging the window wider does too, until you reopen it.");
    deco(pg, DECO_CARD, 492, 16, 444, 148, L"Your settings");
    add_tip(mk_btn(pg, L"Back up settings\x2026", BK_NORMAL, 508, 56, 202, 32, ID_T_BACKUP), L"Saves Materia's and the game's settings to a folder.");
    add_tip(mk_btn(pg, L"Restore settings\x2026", BK_NORMAL, 718, 56, 202, 32, ID_T_RESTORE), L"Restores a backup or settings copy, then restarts Materia.");
    add_tip(mk_btn(pg, L"Settings copy\x2026", BK_NORMAL, 508, 112, 202, 32, ID_T_COPYSET), L"Keep a copy of your settings outside Materia's folder.");
    deco(pg, DECO_DIVIDER, 508, 102, 412, 1);
    g_copy_state = mk_text(pg, L"", 718, 112, 202, 32, TONE_DIM, nullptr, SS_LEFT | SS_CENTERIMAGE | SS_ENDELLIPSIS | SS_PATHELLIPSIS);
    deco(pg, DECO_CARD, 24, 180, 912, 180, L"Undo");
    mk_text(pg, L"Restore vanilla", 40, 228, 600, 22, TONE_NONE, g_bold);
    mk_text(pg, L"Takes every mod and the loader out of the game. Apply puts them back.", 40, 250, 660, 22, TONE_DIM);
    mk_btn(pg, L"Restore vanilla\x2026", BK_NORMAL, 724, 232, 196, 32, ID_T_VANILLA);
    deco(pg, DECO_DIVIDER, 40, 284, 880, 1);
    mk_text(pg, L"Uninstall Materia", 40, 296, 600, 22, TONE_NONE, g_bold);
    mk_text(pg, L"Undoes every change, then deletes Materia. You choose whether to keep your settings.", 40, 318, 660, 22, TONE_DIM);
    mk_btn(pg, L"Uninstall\x2026", BK_DANGER, 724, 300, 196, 32, ID_T_UNINSTALL);
    g_ah = H_FIX; g_av = V_FIX;
}
// About: name, version, developer, update check, links (repo, license, Ko-fi) and credits.
static bool auto_check_on();
static void build_about_page() {
    HWND pg = g_pages[P_ABOUT];
    g_ah = H_PROP; g_av = V_FIX;
    deco(pg, DECO_CARD, 24, 16, 452, 136);
    deco(pg, DECO_ICON, 40, 32, 48, 48);
    mk_text(pg, L"Materia", 104, 22, 356, 36, TONE_NONE, g_title, SS_LEFT | SS_CENTERIMAGE);
    g_version_line = mk_text(pg, L"Version " APP_VERSION, 104, 60, 356, 20, TONE_DIM);
    mk_text(pg, L"Settings and mod manager for FINAL FANTASY VII REMAKE INTERGRADE.", 104, 82, 356, 40, TONE_DIM);
    mk_text(pg, L"Developed by EeK9X", 104, 124, 356, 20, TONE_DIM);
    deco(pg, DECO_CARD, 492, 16, 444, 136, L"Updates");
    static const wchar_t* const ONOFF[] = { L"On", L"Off" };
    mk_text(pg, L"Check at startup", 508, 56, 112, 32, TONE_NONE, nullptr, SS_LEFT | SS_CENTERIMAGE);
    g_auto_seg = seg_create(pg, 628, 56, 112, 32, ID_AUTO_CHECK, ONOFF, 2, auto_check_on() ? 0 : 1);
    add_tip(g_auto_seg, L"GitHub sees your IP address, as with any website. Offline, nothing happens.");
    add_tip(mk_btn(pg, L"Check for updates", BK_PRIMARY, 756, 56, 164, 32, ID_T_UPDATE), L"Looks for a newer Materia now.");
    mk_text(pg, L"Asks GitHub for the newest version number, once a day at most. Nothing is downloaded until you say so.", 508, 98, 412, 40, TONE_DIM);
    deco(pg, DECO_CARD, 24, 168, 452, 200, L"Links");
    struct L { const wchar_t* label; const wchar_t* text; int id; const wchar_t* tip; } links[] = {
        { L"Source code", L"github.com/" APP_REPO, ID_LINK_REPO, L"Opens github.com/" APP_REPO L" in your browser" },
        { L"License", L"GNU GPL v3", ID_LINK_LICENSE, L"Opens the license on GitHub in your browser" },
        { L"Bug or idea", L"Send feedback", ID_LINK_FEEDBACK, L"Opens a new GitHub issue with your Materia and Windows versions filled in. Nothing is sent until you submit it there." },
        { L"Administrator", L"When Windows asks, and why", ID_LINK_ADMIN, L"Materia runs without administrator rights." } };
    for (int i = 0; i < 4; ++i) {
        mk_text(pg, links[i].label, 40, 206 + i * 31, 120, 28, TONE_DIM, nullptr, SS_LEFT | SS_CENTERIMAGE);
        add_tip(mk_btn(pg, links[i].text, BK_LINK, 160, 206 + i * 31, 300, 28, links[i].id), links[i].tip);
    }
    add_tip(mk_btn(pg, KOFI_TEXT, BK_LINK, 40, 330, 420, 28, ID_LINK_KOFI), L"Opens ko-fi.com/eek9x in your browser");
    deco(pg, DECO_CARD, 492, 168, 444, 200, L"Credits");
    static const wchar_t* const credits[] = { L"MinHook: BSD 2-Clause, Tsuda Kageyu", L"ReShade add-on headers: BSD 3-Clause, Patrick Mours",
        L"Dear ImGui: MIT, Omar Cornut", L"Mods belong to their authors. Materia bundles none.", L"\x00A9 2026 EeK9X. Free software under the GPL." };
    for (int i = 0; i < 5; ++i) mk_text(pg, credits[i], 508, 206 + i * 31, 412, 28, TONE_DIM, nullptr, SS_LEFT | SS_CENTERIMAGE | SS_ENDELLIPSIS);
    g_ah = H_FIX; g_av = V_FIX;
}
// The graphics-mode rows act as one radio group: only the selected row draws as selected and is a Tab stop.
static void sync_mode_rows() {
    for (int s = 0; s < ST_COUNT; ++s) if (g_radio[s]) {
        if (s == g_stack) SetPropW(g_radio[s], L"MateriaSel", (HANDLE)1); else RemovePropW(g_radio[s], L"MateriaSel");
        LONG st = GetWindowLongW(g_radio[s], GWL_STYLE);
        SetWindowLongW(g_radio[s], GWL_STYLE, s == g_stack ? st | WS_TABSTOP : st & ~WS_TABSTOP);
        InvalidateRect(g_radio[s], nullptr, FALSE);
    }
}
static void ui_from_state() {
    for (int i = 0; i < OPT_COUNT; ++i) if (g_combo[i]) SendMessageW(g_combo[i], CB_SETCURSEL, g_sel[i], 0);
    sync_mode_rows();
    update_preset_desc();
    refresh_enabled();
    refresh_mod_list();
}
// Up/Down on a graphics-mode row: picks the next mode, like arrow keys in a radio group.
static void radio_step(HWND b, int dir) {
    int k = 0; for (int i = 0; i < ST_COUNT; ++i) if (g_radio[MODE_ORDER[i]] == b) k = i;
    k += dir;
    if (k < 0 || k >= ST_COUNT) return;
    HWND n = g_radio[MODE_ORDER[k]];
    SetFocus(n);
    SendMessageW(GetParent(n), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(n), BN_CLICKED), (LPARAM)n);
}
static void refresh_info() {
    detect_store();
    refresh_mod_list();
    if (g_sys_text) SetWindowTextW(g_sys_text, sys_text().c_str());
    if (g_fix_btn) EnableWindow(g_fix_btn, !fix_ini().empty());
    refresh_test_button();
    SetWindowTextW(GetDlgItem(g_pages[P_TOOLS], ID_T_DLSSIND), dlss_indicator_label().c_str());
}
static void set_status(const wstr& t);
static wstr pick_folder(HWND h, const wchar_t* title, const wstr& start) {
    IFileOpenDialog* d = nullptr; wstr picked;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d)))) {
        DWORD o = 0; d->GetOptions(&o); d->SetOptions(o | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
        d->SetTitle(title);
        IShellItem* cur = nullptr;
        if (!start.empty() && SUCCEEDED(SHCreateItemFromParsingName(start.c_str(), nullptr, IID_PPV_ARGS(&cur)))) { d->SetFolder(cur); cur->Release(); }
        IShellItem* it = nullptr; PWSTR p = nullptr;
        if (SUCCEEDED(d->Show(h)) && SUCCEEDED(d->GetResult(&it))) {
            if (SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &p))) { picked = p; CoTaskMemFree(p); }
            it->Release();
        }
        d->Release();
    }
    return picked;
}
// Moves 'names' (empty mod folders too) from 'from' into 'to'. Shell move: works across drives, shows progress.
static bool move_items(HWND h, const wstr& from, const std::vector<wstr>& names, const wstr& to) {
    if (names.empty()) return true;
    mkdirs(to);
    wstr src;
    for (const wstr& n : names) { src += with_slash(from) + n; src.push_back(L'\0'); }
    wstr dst = with_slash(to); dst.push_back(L'\0');
    SHFILEOPSTRUCTW op = {}; op.hwnd = h; op.wFunc = FO_MOVE; op.pFrom = src.c_str(); op.pTo = dst.c_str();
    op.fFlags = FOF_NOCONFIRMMKDIR | (h ? 0 : FOF_SILENT | FOF_NOCONFIRMATION | FOF_NOERRORUI);
    return SHFileOperationW(&op) == 0 && !op.fAnyOperationsAborted;
}
// Change Mods folder: when the current one holds downloads and the new one is empty, offers to move them there.
// Out of a folder the user picked only the mods go: it can hold the user's own files too.
static bool use_mods_folder(HWND h, const wstr& picked) {
    wstr to = with_slash(full_path(picked)), from = mods_dir();
    if (ieq(to, from)) return true;
    std::vector<wstr> all = list_dir(from, L"*", true), mods = g_mods_cfg.empty() ? all : mod_folders(from, true);
    if (!ieq(to.substr(0, from.size()), from) && !mods.empty() && list_dir(to, L"*", true).empty()) {
        wstr rest = mods.size() < all.size() ? L"\n\nOther files in the old folder stay there." : L"";
        int a = h ? td_message_box(h, (L"Move your mods to the new folder?\n\n" + from + L"\n\u2192 " + to + rest + L"\n\nNo: use the new folder, leave mods where they are.").c_str(),
                                APP_TITLE, MB_YESNOCANCEL | MB_ICONQUESTION) : IDYES;
        if (a == IDCANCEL) return false;
        if (a == IDYES && !move_items(h, from, mods, to)) { if (h) td_message_box(h, L"Not all files could be moved. Nothing was changed.", APP_TITLE, MB_ICONWARNING); return false; }
    }
    set_mods_folder(to);
    return true;
}
static void pick_mods_folder(HWND h) {
    wstr picked = pick_folder(h, L"Mods folder: where you unzip mod downloads", mods_dir());
    if (picked.empty() || !use_mods_folder(h, picked)) return;
    refresh_info();
    set_status(L"Mods folder: " + mods_dir());
}
static void pick_dlss_folder(HWND h) {
    if (!g_dlss_cfg.empty()) {
        TASKDIALOG_BUTTON b[] = { { 320, L"Change\x2026" }, { 321, L"Stop using it" }, { IDCANCEL, L"Cancel" } };
        int a = task_dialog(h, L"DLSS folder", g_dlss_cfg + L"\n\nNVIDIA files also takes DLSS files from this folder.", b, 3, 0, nullptr, 320);
        if (a == 321) { set_dlss_folder(L""); refresh_info(); set_status(L"No DLSS folder: NVIDIA files come from the Mods folder only."); }
        if (a != 320) return;
    }
    wstr picked = pick_folder(h, L"DLSS folder: NVIDIA DLSS files for all games (e.g. DLSSX output)", g_dlss_cfg);
    if (picked.empty()) return;
    set_dlss_folder(picked);
    refresh_info();
    set_status(L"DLSS folder: " + g_dlss_cfg);
}
// Back up / restore: Materia.ini (Mods folder, presets, trusted files) and the game's ff7r_loader.ini (all settings)
// plus your ff7_cvars_user.txt, into "Materia backup <date>" in a folder you pick.
static void backup_settings(HWND h) {
    wstr to = pick_folder(h, L"Back up settings to", known_folder(FOLDERID_Documents));
    if (to.empty()) return;
    SYSTEMTIME t; GetLocalTime(&t);
    wstr dir = with_slash(to) + fmt(L"Materia backup %04d-%02d-%02d %02d%02d\\", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute);
    mkdirs(dir);
    bool ok = !is_file(app_ini()) || CopyFileW(app_ini().c_str(), (dir + L"Materia.ini").c_str(), FALSE);
    for (const wchar_t* f : BACKUP_GAME_FILES) if (is_file(g_game + f)) ok = CopyFileW((g_game + f).c_str(), (dir + f).c_str(), FALSE) && ok;
    td_message_box(h, ok ? (L"Settings saved to:\n" + dir).c_str() : L"Some files could not be copied.", APP_TITLE, ok ? MB_ICONINFORMATION : MB_ICONWARNING);
}
// NVIDIA's DLSS on-screen indicator (the DLSS version, preset and render resolution in a corner). Two ways to show it:
// - this game only: ff7r_loader.ini [Features] DLSSIndicator=1. The loader sets __NGX_SHOW_INDICATOR=1024 in the game's own
//   process, which NVIDIA's DLSS DLLs read over the registry. It ends with the process, also after a crash; no admin.
// - every game: HKLM\SOFTWARE\NVIDIA Corporation\Global\NGXCore ShowDlssIndicator: 0x400 on, 1 debug DLLs only, 0 off. Writing
//   needs admin. Materia.ini [Materia] DlssIndicatorWas keeps the value from before Materia turned it on, or "none".
static const wchar_t* const NGX_KEY = L"SOFTWARE\\NVIDIA Corporation\\Global\\NGXCore";
static wstr dlss_indicator_value() {                             // "" no NVIDIA driver key, "none" not set, else the number
    HKEY k; if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, NGX_KEY, 0, KEY_READ | KEY_WOW64_64KEY, &k) != ERROR_SUCCESS) return L"";
    DWORD v = 0, n = sizeof(v), t = 0;
    LONG r = RegQueryValueExW(k, L"ShowDlssIndicator", nullptr, &t, (BYTE*)&v, &n);
    RegCloseKey(k);
    return r == ERROR_SUCCESS && t == REG_DWORD ? std::to_wstring(v) : L"none";
}
static bool dlss_indicator_global() { return _wtoi(dlss_indicator_value().c_str()) & 0x400; }
static bool set_dlss_indicator(const wstr& v) {                  // Materia.exe --dlss-indicator on|off|none|<number>
    HKEY k; if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, NGX_KEY, 0, KEY_SET_VALUE | KEY_WOW64_64KEY, &k) != ERROR_SUCCESS) return false;
    DWORD n = v == L"on" ? 0x400 : (DWORD)_wtoi(v.c_str());      // "off" is 0
    LONG r = v == L"none" ? RegDeleteValueW(k, L"ShowDlssIndicator") : RegSetValueExW(k, L"ShowDlssIndicator", 0, REG_DWORD, (const BYTE*)&n, sizeof(n));
    RegCloseKey(k);
    return r == ERROR_SUCCESS || r == ERROR_FILE_NOT_FOUND;
}
// The Windows-wide switch: on, or back to what it was before Materia. Not admin: one elevated run that only writes the value.
static bool switch_dlss_indicator(HWND h, bool on) {
    if (dlss_indicator_global() == on) return true;
    wstr v = on ? wstr(L"on") : ini_read(app_ini(), L"Materia", L"DlssIndicatorWas");
    if (v.empty()) v = L"off";
    if (on) ini_write(app_ini(), L"Materia", L"DlssIndicatorWas", dlss_indicator_value().c_str());
    if (!set_dlss_indicator(v)) {
        wchar_t self[MAX_PATH]; GetModuleFileNameW(nullptr, self, MAX_PATH);
        wstr args = L"--dlss-indicator " + v;
        SHELLEXECUTEINFOW ei = { sizeof(ei) }; ei.fMask = SEE_MASK_NOCLOSEPROCESS; ei.hwnd = h; ei.lpVerb = L"runas";
        ei.lpFile = self; ei.lpParameters = args.c_str(); ei.nShow = SW_HIDE;
        if (ShellExecuteExW(&ei) && ei.hProcess) { WaitForSingleObject(ei.hProcess, 15000); CloseHandle(ei.hProcess); }
    }
    bool done = dlss_indicator_global() == on;
    if (done != on) ini_write(app_ini(), L"Materia", L"DlssIndicatorWas", nullptr);     // off again, or never turned on
    return done;
}
static bool dlss_indicator_here() { return ini_get(L"Features", L"DLSSIndicator", L"0") == L"1"; }
static wstr dlss_indicator_label() {
    return wstr(L"DLSS indicator: ") + (dlss_indicator_global() ? L"Every game\x2026" : dlss_indicator_here() ? L"This game\x2026" : L"Off\x2026");
}
static void dlss_indicator_dialog(HWND h) {
    enum { B_HERE = 100, B_ALL, B_OFF };
    if (dlss_indicator_value().empty()) { td_message_box(h, L"NVIDIA driver not found.", APP_TITLE, MB_ICONWARNING); return; }
    const bool all = dlss_indicator_global();
    TdButton b[] = { { B_HERE, L"Only in this game", all ? L"Other games stop showing it. Asks for admin rights this once." : L"No admin rights, no change to Windows.", TD_NORMAL | TD_TAG },
                     { B_ALL, L"In every game", L"Changes a Windows setting for all games, with admin rights. Stays on after the game and Materia close.", TD_NORMAL },
                     { B_OFF, L"Off", all ? L"Off in every game again. Asks for admin rights." : L"No label in any game.", TD_NORMAL },
                     { IDCANCEL, L"Cancel", nullptr, TD_NORMAL } };
    wstr text = wstr(L"A label in a corner of the screen with the DLSS version, preset and real render size.\n\nNow: ") +
                (all ? L"on in every game." : dlss_indicator_here() ? L"on in this game only." : L"off.");
    int r = td_show(h, APP_TITLE, L"Where should the DLSS indicator show?", text.c_str(), b, 4, all ? B_ALL : B_HERE, IDCANCEL, nullptr, nullptr);
    if (r != B_HERE && r != B_ALL && r != B_OFF) return;
    if (r == B_HERE && !is_file(g_ini)) { td_message_box(h, L"Press Apply once first: it puts Materia's loader in the game, which shows the indicator.", APP_TITLE, MB_ICONINFORMATION); return; }
    if (!switch_dlss_indicator(h, r == B_ALL)) set_status(L"Windows didn't allow the change: the DLSS indicator stays as it was.");
    else if (is_file(g_ini) && !ini_set(L"Features", L"DLSSIndicator", r == B_HERE ? L"1" : L"0")) set_status(L"Could not write " + g_ini + L".");
    else {
        str a, c; const bool ready = r != B_HERE || (sha256_file(g_self_dir + L"version.dll", a) && sha256_file(g_game + LOADER_FILE, c) && a == c && !vanilla_mode());
        set_status(r == B_OFF ? L"DLSS indicator: off from the next game start." : r == B_ALL ? L"DLSS indicator: on in every game until you turn it off here."
                   : ready ? L"DLSS indicator: on in this game from its next start." : L"DLSS indicator: on in this game. Press Apply, then start the game.");
    }
    SetWindowTextW(GetDlgItem(g_pages[P_TOOLS], ID_T_DLSSIND), dlss_indicator_label().c_str());
}
static void restart_self(HWND h);
static void restore_settings(HWND h) {
    if (cache_moving_note(h)) return;                                         // it restarts Materia
    wstr from = pick_folder(h, L"Pick a Materia backup or settings copy", known_folder(FOLDERID_Documents));
    if (from.empty()) return;
    from = with_slash(from);
    if (!is_file(from + L"Materia.ini") && !is_file(from + L"ff7r_loader.ini")) { td_message_box(h, L"That folder has no Materia settings.", APP_TITLE, MB_ICONWARNING); return; }
    if (td_message_box(h, L"Replace your current settings with this backup? Materia restarts.", APP_TITLE, MB_OKCANCEL | MB_ICONQUESTION) != IDOK) return;
    bool ok = true;
    ok = restore_settings_from(from);
    if (!ok) td_message_box(h, L"Some files could not be restored.", APP_TITLE, MB_ICONWARNING);
    g_dirty = false;
    restart_self(h);
}
static void restart_self(HWND h) {
    wchar_t self[MAX_PATH]; GetModuleFileNameW(nullptr, self, MAX_PATH);
    wstr args = L"--dir \"" + g_game + L".\" --tab " + std::to_wstring(g_shown) + L" --after " + std::to_wstring(GetCurrentProcessId());
    ShellExecuteW(nullptr, nullptr, self, args.c_str(), nullptr, SW_SHOWNORMAL);
    DestroyWindow(h);
}
static void restart_elevated() {
    if (cache_moving_note(g_main)) return;
    wchar_t self[MAX_PATH]; GetModuleFileNameW(nullptr, self, MAX_PATH);
    wstr args = L"--dir \"" + g_game + L".\" --tab " + std::to_wstring(g_shown) + L" --after " + std::to_wstring(GetCurrentProcessId());
    if ((INT_PTR)ShellExecuteW(g_main, L"runas", self, args.c_str(), nullptr, SW_SHOWNORMAL) > 32) DestroyWindow(g_main);
}
static void set_dirty(bool d) {
    g_dirty = d;
    if (g_apply_btn) SetWindowTextW(g_apply_btn, d ? L"Apply \x2022" : L"Apply");
}
static bool do_apply(bool launch) {
    if (ffviihook_present()) {
        int r = td_message_box(g_main, L"FFVIIHook (xinput1_3.dll) is still in the game folder. FF7R Loader replaces it.\n\nMove it to materia\\set-aside?", APP_TITLE, MB_YESNOCANCEL | MB_ICONWARNING);
        if (r == IDCANCEL) return false;
        if (r == IDYES && !move_file(g_game + L"xinput1_3.dll", unique_path(state_dir() + L"set-aside\\xinput1_3.dll")))
            td_message_box(g_main, L"Could not move xinput1_3.dll.", APP_TITLE, MB_ICONWARNING);
    }
    wstr summary;
    bool ok;
    {
        ScanOnce once;                                                    // ends before the result is shown
        if (!game_running()) review_held(g_main);                         // (running: Apply stops with "Close the game first.")
        off_ui(L"Applying\x2026", [&] { ok = apply_all(summary); });
    }
    if (ok) mirror_settings();
    refresh_info();
    wstr head = fmt(L"Saved for %ls.", STACKS[g_stack].label);
    SYSTEMTIME t; GetLocalTime(&t);
    set_status(ok ? head + fmt(L" Saved at %02d:%02d. Your settings take effect the next time you start the game.", t.wHour, t.wMinute) : L"Not saved: " + summary);
    if (!ok) {
        if (g_denied) {
            if (td_message_box(g_main, (summary + L"\n\nWindows refused access to the game folder. Restart Materia as administrator?").c_str(),
                            APP_TITLE, MB_YESNO | MB_ICONWARNING) == IDYES) restart_elevated();
        } else td_message_box(g_main, summary.c_str(), APP_TITLE, MB_ICONWARNING);
        return false;
    }
    set_dirty(false);
    wstr more = note_points(summary.substr(head.size()));   // what's worth reading after "Saved for ..."
    if (!more.empty()) td_message_box(g_main, (head + L"\n\n" + more).c_str(), APP_TITLE, MB_ICONINFORMATION);
    if (launch) launch_game();
    return true;
}
// ---------------------------------------------------------------- preset name prompt (small modal window)
struct Prompt { HWND edit; wstr* name; bool done, ok, rename; };
static LRESULT CALLBACK prompt_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    Prompt* pr = (Prompt*)GetWindowLongPtrW(h, GWLP_USERDATA);
    switch (m) {
    case WM_COMMAND:
        if (!pr) break;
        if (LOWORD(w) == IDOK) {
            wchar_t b[128] = L""; GetWindowTextW(pr->edit, b, 128);
            wstr n = trim(b), e = preset_name_error(n);
            if (!e.empty()) { td_message_box(h, e.c_str(), APP_TITLE, MB_ICONWARNING); SetFocus(pr->edit); return 0; }
            if (pr->rename && n == *pr->name) { pr->done = true; return 0; }          // unchanged: just close
            if (pr->rename && find_user(n) >= 0 && !ieq(n, *pr->name)) {
                td_message_box(h, L"That name is already used.", APP_TITLE, MB_ICONWARNING); SetFocus(pr->edit); return 0;
            }
            if (!pr->rename && find_user(n) >= 0 && !ieq(n, *pr->name) &&
                td_message_box(h, (L"Replace preset \x201C" + n + L"\x201D?").c_str(), APP_TITLE, MB_YESNO | MB_ICONQUESTION) != IDYES) return 0;
            *pr->name = n; pr->ok = true; pr->done = true; return 0;
        }
        if (LOWORD(w) == IDCANCEL) { pr->done = true; return 0; }
        break;
    case WM_CLOSE: if (pr) pr->done = true; return 0;
    case WM_CTLCOLORSTATIC: case WM_CTLCOLOREDIT: case WM_CTLCOLORBTN: return ctl_colors(m, (HDC)w, (HWND)l, col::text);
    case WM_DRAWITEM: draw_item((DRAWITEMSTRUCT*)l); return TRUE;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {                                                      // the page color and the name field's frame
        PAINTSTRUCT ps; HDC target = BeginPaint(h, &ps);
        RECT c; GetClientRect(h, &c);
        {
            Buffered b(target, c);
            FillRect(b.dc, &c, g_br_page);
            if (pr) {
                RECT f; GetWindowRect(pr->edit, &f); MapWindowPoints(nullptr, h, (POINT*)&f, 2);
                InflateRect(&f, S(8), S(6));
                Gfx g(b.dc); g.fill(f, SF(6), col::field); g.frame(f, SF(6), col::border, hair());
            }
        }
        EndPaint(h, &ps);
        return 0;
    }
    }
    return DefWindowProcW(h, m, w, l);
}
// Asks for a preset name; 'name' is the suggestion in and the answer out. False when canceled (or unchanged on rename).
static bool ask_preset_name(HWND owner, wstr& name, bool rename = false) {
    static bool reg = false;
    if (!reg) {
        WNDCLASSEXW wc = { sizeof(wc) };
        wc.lpfnWndProc = prompt_proc; wc.hInstance = g_inst; wc.hCursor = LoadCursor(nullptr, IDC_ARROW); wc.lpszClassName = L"MateriaPrompt";
        RegisterClassExW(&wc); reg = true;
    }
    RECT o; GetWindowRect(owner, &o);
    RECT r = { 0, 0, S(360), S(144) };
    AdjustWindowRectEx(&r, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE, WS_EX_DLGMODALFRAME);
    int w = r.right - r.left, hh = r.bottom - r.top;
    HWND h = CreateWindowExW(WS_EX_DLGMODALFRAME, L"MateriaPrompt", rename ? L"Rename preset" : L"Save as preset", WS_POPUP | WS_CAPTION | WS_SYSMENU,
                             (o.left + o.right - w) / 2, (o.top + o.bottom - hh) / 2, w, hh, owner, nullptr, g_inst, nullptr);
    if (!h) return false;
    Prompt pr = {};
    pr.name = &name; pr.rename = rename;
    mk(h, L"STATIC", L"Preset name", SS_LEFT | SS_NOPREFIX, 24, 16, 312, 22, 0);
    pr.edit = mk(h, L"EDIT", name.c_str(), ES_AUTOHSCROLL | WS_TABSTOP, 32, 48, 296, 20, 0);
    SendMessageW(pr.edit, EM_SETLIMITTEXT, 32, 0);
    mk_btn(h, rename ? L"Rename" : L"Save", BK_PRIMARY, 136, 96, 96, 32, IDOK);
    mk_btn(h, L"Cancel", BK_NORMAL, 240, 96, 96, 32, IDCANCEL);
    SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)&pr);
    allow_dark_window(h, g_dark); dark_title_bar(h, g_dark); EnumChildWindows(h, theme_child, 0);
    EnableWindow(owner, FALSE);
    ShowWindow(h, SW_SHOW);
    SetFocus(pr.edit);
    SendMessageW(pr.edit, EM_SETSEL, 0, -1);
    MSG msg;
    while (!pr.done && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (IsDialogMessageW(h, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    EnableWindow(owner, TRUE);
    DestroyWindow(h);
    SetForegroundWindow(owner);
    return pr.ok;
}
#include "materia_update.inc"
#include "materia_settings.inc"
static const int WIN_W = 960, WIN_H = 620, MIN_H = 380;      // design size and smallest height, in DU
static const int NAV_H = 44, FOOT_H = 60;                     // the tab strip and the footer (status, Apply)
static_assert(WIN_H - NAV_H - FOOT_H == PG_H && WIN_W == PG_W, "pages fill the window between the tab strip and the footer");
static const DWORD MAIN_STYLE = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
// Text size in ppi before the width zoom: 100% = 1 DU per pixel at the Windows scale (body text 14 px, the Windows 11
// body size).
static int text_dpi() { return g_sys_dpi * g_text_pct / 100; }
// Smallest zoom a dragged-narrow window reaches: 60% of the Text size, but body text never under MIN_FONT_PX (the
// window may open smaller than that, at Text size 70%).
static int zoom_lo() { int lo = std::max(text_dpi() * 3 / 5, g_sys_dpi * 72 / 100); return std::min(lo, text_dpi()); }
static int zoom_hi() { return text_dpi() * 2; }
static int dpi_for_width(int cw) {
    int d = MulDiv(cw, 96, WIN_W);
    return d < zoom_lo() ? zoom_lo() : d > zoom_hi() ? zoom_hi() : d;
}
// One edge of a control after a resize from base B to N DU.
static int lay_edge(int v, int rule, bool right, int base, int now) {
    const int m = 24;
    switch (rule) {
    case H_END: return v + now - base;
    case H_STRETCH: return right ? v + now - base : v;
    case H_PROP: return base > 2 * m ? m + MulDiv(v - m, now - 2 * m, base - 2 * m) : v;
    }
    return v;
}
static RECT lay_rect(const Lay& l, SIZE base, SIZE now) {
    int dh = now.cy - base.cy;
    RECT r = l.r;
    r.left = lay_edge(l.r.left, l.ah, false, base.cx, now.cx);
    r.right = lay_edge(l.r.right, l.ah, true, base.cx, now.cx);
    if (l.ah == H_END || l.ah == H_FIX) r.right = r.left + (l.r.right - l.r.left);
    if (l.av == V_END) OffsetRect(&r, 0, dh);
    if (l.av == V_STRETCH) r.bottom += dh;
    return r;
}
// The size grip: six dots in the bottom-right corner, hidden when maximized.
static RECT grip_rect() { RECT c; GetClientRect(g_main, &c); return { c.right - S(16), c.bottom - S(16), c.right, c.bottom }; }
static void paint_grip(HDC dc) {
    if (IsZoomed(g_main)) return;
    RECT c; GetClientRect(g_main, &c);
    HBRUSH b = CreateSolidBrush(col::muted);
    int d = S(2) < 2 ? 2 : S(2), pitch = S(4);
    for (int row = 0; row < 3; ++row)                          // 3 dots on the bottom row, 2, then 1
        for (int k = 0; k <= row; ++k) {
            int x = c.right - S(2) - d - k * pitch, y = c.bottom - S(2) - d - (2 - row) * pitch;
            RECT r = { x, y, x + d, y + d }; FillRect(dc, &r, b);
        }
    DeleteObject(b);
}
static HFONT font_of(int kind) { return kind == F_BOLD ? g_bold : kind == F_SMALL ? g_small : kind == F_HEAD ? g_head : kind == F_TITLE ? g_title : g_font; }
// Combo heights follow the font: the closed field is 32 DU, list rows 28 DU.
static void size_combos() {
    for (const Lay& l : g_lay) {
        wchar_t cls[16] = L""; GetClassNameW(l.h, cls, 16);
        if (_wcsicmp(cls, WC_COMBOBOXW)) continue;
        SendMessageW(l.h, CB_SETITEMHEIGHT, (WPARAM)-1, S(32) - 6);
        SendMessageW(l.h, CB_SETITEMHEIGHT, 0, S(28));
        int n = (int)SendMessageW(l.h, CB_GETCOUNT, 0, 0), wmax = 0;
        for (int i = 0; i < n; ++i) {
            wchar_t t[256] = L""; if (SendMessageW(l.h, CB_GETLBTEXTLEN, i, 0) < 255) SendMessageW(l.h, CB_GETLBTEXT, i, (LPARAM)t);
            int tw = text_width(g_font, t); if (tw > wmax) wmax = tw;
        }
        SendMessageW(l.h, CB_SETDROPPEDWIDTH, wmax + S(48), 0);
    }
}
// The mods list's rows are 34 DU: a 1-pixel-wide image list sets the row height.
static void size_list_rows() {
    if (!g_mods_list) return;
    HIMAGELIST il = ImageList_Create(1, S(34), ILC_COLOR32, 1, 0);
    HIMAGELIST old = ListView_SetImageList(g_mods_list, il, LVSIL_SMALL);
    if (old) ImageList_Destroy(old);
}
static void create_fonts();
// New fonts for a new g_dpi, given to every control.
static void rescale(int d) {
    if (d == g_dpi && g_font) return;
    HFONT old[] = { g_font, g_bold, g_small, g_head, g_title, g_link };
    g_dpi = d;
    create_fonts();
    for (const Lay& l : g_lay) SendMessageW(l.h, WM_SETFONT, (WPARAM)font_of(l.font), FALSE);
    size_combos();
    size_list_rows();
    style_tips();
    for (HFONT f : old) if (f) DeleteObject(f);
}
static int shown_page() { return g_shown; }
static void relayout() {
    if (!g_main || !g_nav || g_lay.empty() || IsIconic(g_main)) return;
    RECT c; GetClientRect(g_main, &c);
    if (c.right <= 0 || c.bottom <= 0) return;
    rescale(dpi_for_width(c.right));
    SIZE base = { WIN_W, WIN_H }, now = { MulDiv(c.right, 96, g_dpi), MulDiv(c.bottom, 96, g_dpi) };
    if (now.cy < MIN_H) now.cy = MIN_H;
    int n = 0; for (const Lay& l : g_lay) n += l.parent == g_main;
    HDWP dw = BeginDeferWindowPos(n);
    for (const Lay& l : g_lay) {
        if (l.parent != g_main) continue;
        RECT r = to_px(lay_rect(l, base, now));
        if (dw) dw = DeferWindowPos(dw, l.h, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
    }
    if (dw) EndDeferWindowPos(dw);
    int top = S(NAV_H), bottom = c.bottom - S(FOOT_H);               // the pages fill the space between the strip and the footer
    if (bottom < top + S(60)) bottom = top + S(60);
    for (int p = 0; p < P_COUNT; ++p)
        SetWindowPos(g_pages[p], nullptr, 0, top, c.right, bottom - top, SWP_NOZORDER | SWP_NOACTIVATE);
    SIZE pnow = { MulDiv(c.right, 96, g_dpi), MulDiv(bottom - top, 96, g_dpi) };
    g_virt = { pnow.cx, pnow.cy > g_page_base.cy ? pnow.cy : g_page_base.cy };       // shorter: the page scrolls
    g_scroll_max = g_virt.cy - pnow.cy;
    if (g_scroll > g_scroll_max) g_scroll = g_scroll_max;
    if (g_scroll < 0) g_scroll = 0;
    for (int p = 0; p < P_COUNT; ++p) {
        n = 0; for (const Lay& l : g_lay) n += l.parent == g_pages[p];
        dw = BeginDeferWindowPos(n);
        for (const Lay& l : g_lay) {
            if (l.parent != g_pages[p]) continue;
            RECT r = lay_rect(l, g_page_base, g_virt);
            OffsetRect(&r, 0, -g_scroll);
            r = to_px(r);
            if (dw) dw = DeferWindowPos(dw, l.h, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
        }
        if (dw) EndDeferWindowPos(dw);
    }
    fit_mod_columns();
    RedrawWindow(g_main, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}
// Scrolls the shown page (DU); false when it was already at that end.
static bool scroll_page(int by) {
    int was = g_scroll;
    g_scroll += by;
    if (g_scroll > g_scroll_max) g_scroll = g_scroll_max;
    if (g_scroll < 0) g_scroll = 0;
    if (g_scroll == was) return false;
    relayout();
    return true;
}
// Brings the focused control into view when the Tab key moves it below or above the shown part of the page.
static void scroll_to_focus() {
    HWND f = GetFocus(), pg = g_pages[shown_page()];
    if (!f || !g_scroll_max || !IsChild(pg, f)) return;
    while (GetParent(f) != pg) f = GetParent(f);
    RECT r, c; GetWindowRect(f, &r); MapWindowPoints(nullptr, pg, (POINT*)&r, 2); GetClientRect(pg, &c);
    int m = S(8);
    if (r.top < m) scroll_page(MulDiv(r.top - m, 96, g_dpi));
    else if (r.bottom > c.bottom - m) scroll_page(MulDiv(r.bottom - c.bottom + m, 96, g_dpi) + 1);
}
// The thin scroll thumb at the page's right edge.
static void paint_scroll_thumb(HWND pg, HDC dc) {
    if (g_scroll_max <= 0 || pg != g_pages[shown_page()]) return;
    RECT c; GetClientRect(pg, &c);
    int vis = c.bottom, total = vis + S(g_scroll_max);
    int th = MulDiv(vis, vis, total);
    if (th < S(24)) th = S(24);                       // clamp first, so the thumb ends at the bottom when scrolled down
    int top = MulDiv(S(g_scroll), vis - th, S(g_scroll_max));
    RECT r = { c.right - S(7), top + S(2), c.right - S(3), top + th - S(2) };
    Gfx g(dc); g.fill(r, SF(2), col::muted);
}
// The window's default size for the Text size on its monitor: the design size at text_dpi(), never larger than the
// work area (too wide: smaller, as the UI follows the width; too tall: the pages scroll). A dragged size is not kept.
static void size_to_default(bool center) {
    RECT wr, cr; GetWindowRect(g_main, &wr); GetClientRect(g_main, &cr);
    if (IsZoomed(g_main)) { ShowWindow(g_main, SW_RESTORE); GetWindowRect(g_main, &wr); GetClientRect(g_main, &cr); }
    int fw = (wr.right - wr.left) - cr.right, fh = (wr.bottom - wr.top) - cr.bottom;
    MONITORINFO mi = { sizeof(mi) }; GetMonitorInfoW(MonitorFromWindow(g_main, MONITOR_DEFAULTTONEAREST), &mi);
    RECT wa = mi.rcWork;
    int aw = wa.right - wa.left, ah = wa.bottom - wa.top, d = text_dpi();
    int cw = MulDiv(WIN_W, d, 96);
    if (cw + fw > aw) { cw = aw - fw; d = MulDiv(cw, 96, WIN_W); }
    int ch = MulDiv(WIN_H, d, 96);
    if (ch + fh > ah) ch = ah - fh;
    int W = cw + fw, H = ch + fh;
    int x = center ? wa.left + (aw - W) / 2 : wr.left, y = center ? wa.top + (ah - H) / 2 : wr.top;
    if (x + W > wa.right) x = wa.right - W;
    if (y + H > wa.bottom) y = wa.bottom - H;
    if (x < wa.left) x = wa.left;
    if (y < wa.top) y = wa.top;
    SetWindowPos(g_main, nullptr, x, y, W, H, SWP_NOZORDER | SWP_NOACTIVATE);
}
static void set_text_size(int pct) {
    if (pct == g_text_pct) return;
    g_text_pct = pct;
    ini_set(L"Configurator", L"TextSize", std::to_wstring(pct));
    td_set_style(g_dark, g_text_pct / 100.0f);
    g_scroll = 0;
    size_to_default(false);
    relayout();
}
// Options, Your settings: where the settings copy is.
static void refresh_copy_state() {
    if (!g_copy_state) return;
    wstr c = copy_dir();
    SetWindowTextW(g_copy_state, c.empty() ? L"No copy" : (L"Copy in " + short_path(c)).c_str());
}
static LRESULT CALLBACK main_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_TIMER:
        if (w == TIMER_HELD && !g_busy && !g_adding && !g_cache_moving) {
            KillTimer(h, w);
            std::vector<UpdMsg*> held; held.swap(g_upd_held);
            for (UpdMsg* u : held) PostMessageW(h, WM_APP_UPDATE, 0, (LPARAM)u);
            return 0;
        }
        if (w != TIMER_AUTO_CHECK) break;
        if (g_busy) return 0;                                             // it comes round again
        KillTimer(h, w); auto_check();
        return 0;
    case WM_APP_UPDATE:                       // while files are moving it waits: an update restarts Materia
        if (g_busy || g_adding || (g_cache_moving && ((UpdMsg*)l)->kind == 1)) { g_upd_held.push_back((UpdMsg*)l); SetTimer(h, TIMER_HELD, 250, nullptr); }
        else on_update_msg(h, (UpdMsg*)l);
        return 0;
    case WM_COPYDATA: {                       // paths sent by another program (the UI tests): Install…, as if dropped
        const COPYDATASTRUCT* cd = (const COPYDATASTRUCT*)l;
        if (test_env(L"MATERIA_TEST_ADD").empty() || !cd || cd->dwData != COPY_ADD_DOWNLOADS || g_adding || g_busy) return FALSE;
        std::vector<wstr>* paths = new std::vector<wstr>;
        const wchar_t* p = (const wchar_t*)cd->lpData; size_t left = cd->cbData / sizeof(wchar_t);
        while (left && *p) { size_t n = wcsnlen(p, left); paths->push_back(wstr(p, n)); p += n; left -= n; if (left) { ++p; --left; } }
        PostMessageW(h, WM_APP_ADD, 0, (LPARAM)paths);                   // after this returns: the sender isn't kept waiting
        return TRUE;
    }
    case WM_APP_ADD: {
        std::vector<wstr>* paths = (std::vector<wstr>*)l;
        select_tab(TAB_MODS); ui_add_downloads(h, *paths);
        delete paths;
        return 0;
    }
    case WM_DROPFILES: {                                                  // downloads dropped on the window: Install…
        HDROP d = (HDROP)w;
        std::vector<wstr> paths;
        for (UINT i = 0, n = DragQueryFileW(d, 0xFFFFFFFF, nullptr, 0); i < n; ++i) {
            wchar_t f[MAX_PATH * 2]; if (DragQueryFileW(d, i, f, MAX_PATH * 2)) paths.push_back(f);
        }
        DragFinish(d);
        if (!paths.empty()) { select_tab(TAB_MODS); ui_add_downloads(h, paths); }
        return 0;
    }
    case WM_APP_CACHE_MOVED: {
        wstr* msg = (wstr*)l;
        g_cache_moving = false;
        EnableWindow(GetDlgItem(g_pages[P_TOOLS], ID_T_SCS_CACHE), TRUE);
        set_status(*msg);
        td_message_box(h, msg->c_str(), L"Shader cache", MB_OK | (w ? MB_ICONINFORMATION : MB_ICONWARNING));
        delete msg;
        return 0;
    }
    case WM_HSCROLL:
        if ((HWND)l == g_scale_bar && g_scale_bar) {
            int sc = (int)SendMessageW(g_scale_bar, TBM_GETPOS, 0, 0);
            g_scale_sync = true; SetWindowTextW(g_scale_edit, std::to_wstring(sc).c_str()); g_scale_sync = false;
            refresh_defaults();
            set_dirty(true); set_status(fmt(L"Render scale %d%%. Press Apply to save.", sc));
            return 0;
        }
        break;
    case WM_COMMAND: {
        if (g_busy) return 0;
        int id = LOWORD(w), code = HIWORD(w);
        if (id >= ID_COMBO0 && id < ID_COMBO0 + OPT_COUNT) {
            int i = id - ID_COMBO0;
            if (code == CBN_SELCHANGE) {
                g_sel[i] = (int)SendMessageW(g_combo[i], CB_GETCURSEL, 0, 0);
                refresh_defaults();
                refresh_enabled();
                set_dirty(true);
                set_status(L"Changed. Press Apply to save.");
            }
            if (code == CBN_SETFOCUS || code == CBN_DROPDOWN || code == CBN_SELCHANGE) show_help(i);
            return 0;
        }
        if (id >= ID_RESET0 && id < ID_RESET0 + OPT_COUNT && code == STN_CLICKED) {
            int i = id - ID_RESET0; g_sel[i] = pre_val(g_base, i);
            ui_from_state(); set_dirty(true); set_status(wstr(OPTS[i].label) + L" is back to the preset value."); return 0;
        }
        if (id >= ID_SUBNAV0 && id < ID_SUBNAV0 + P_COUNT) { select_page(P_DISPLAY + seg_value((HWND)l)); return 0; }
        if (id >= ID_PAGE_RESET0 && id < ID_PAGE_RESET0 + P_COUNT && code == STN_CLICKED) {
            int p = id - ID_PAGE_RESET0;
            for (int i = 0; i < OPT_COUNT; ++i) if (OPTS[i].page == p) g_sel[i] = pre_val(g_base, i);
            ui_from_state(); set_dirty(true); set_status(wstr(PAGE_NAMES[p]) + L" page is back to the preset."); return 0;
        }
        if (id == ID_MODS_PICK && code == STN_CLICKED) { pick_mods_folder(h); return 0; }
        if (id == ID_MODS_REFRESH && code == STN_CLICKED) { refresh_mod_list(); set_status(L"Mods list refreshed."); return 0; }
        if (id == ID_DLSS_PICK && code == STN_CLICKED) { pick_dlss_folder(h); return 0; }
        if (id == ID_RESET_ALL && code == STN_CLICKED) { load_preset(g_base); ui_from_state(); set_dirty(true); set_status(L"Every setting is back to the preset. Press Apply to save."); return 0; }
        if (id >= ID_RADIO0 && id < ID_RADIO0 + ST_COUNT && code == BN_CLICKED) {
            g_stack = id - ID_RADIO0;
            sync_mode_rows();
            refresh_enabled();
            refresh_mod_list();
            refresh_defaults();
            set_dirty(true);
            set_status(fmt(L"%ls selected. Apply moves the mod files and sets the renderer.", STACKS[g_stack].label));
            return 0;
        }
        if (id >= ID_KEY0 && id < ID_KEY0 + 4 && code == CBN_SELCHANGE) { set_dirty(true); set_status(L"Changed. Press Apply to save."); return 0; }
        switch (id) {
        case ID_PRESET:
            if (code == CBN_SELCHANGE) {
                g_desc_note.clear();
                int p = (int)SendMessageW(g_preset, CB_GETCURSEL, 0, 0);
                bool custom = changes() > 0;
                if (p == g_custom_item) {
                    if (!custom && g_have_stash) {                   // back to the last Custom settings
                        for (int i = 0; i < OPT_COUNT; ++i) g_sel[i] = g_stash.sel[i];
                        g_stack = g_stash.stack; set_res_scale(g_stash.res, g_stash.scale);
                        ui_from_state(); set_dirty(true); set_status(L"Your custom settings are back. Press Apply to save.");
                    } else refresh_defaults();
                } else if (p >= 0 && p < preset_count()) {
                    if (custom) { g_stash = current_as(L""); g_have_stash = true; }   // Custom stays in the list to get them back
                    g_base = p; load_preset(p); ui_from_state(); set_dirty(true);
                    set_status(L"Preset loaded into every page. Press Apply to save.");
                }
            }
            return 0;
        case ID_SAVE_PRESET:
            if (code == STN_CLICKED) {
                wstr name = is_user(g_base) ? preset_id(g_base) : wstr();
                if (!ask_preset_name(h, name)) return 0;
                if (!save_as_preset(name)) { td_message_box(h, (L"Could not write " + app_ini() + L".").c_str(), APP_TITLE, MB_ICONWARNING); return 0; }
                for (int i = 0; i < OPT_COUNT; ++i) g_marked_base[i] = 0;
                ini_set(L"Configurator", L"Preset", preset_id(g_base));
                refresh_defaults();
                set_status(L"Saved as preset \x201C" + name + L"\x201D.");
            }
            return 0;
        case ID_DEL_PRESET:
            if (code == STN_CLICKED && is_user(g_base)) {
                wstr name = preset_id(g_base);
                if (!ask_task(h, L"Delete preset \x201C" + name + L"\x201D?", L"Your current settings stay.", L"Delete", L"Cancel", false)) return 0;
                if (!delete_preset(g_base)) { td_message_box(h, (L"Could not write " + app_ini() + L".").c_str(), APP_TITLE, MB_ICONWARNING); return 0; }
                for (int i = 0; i < OPT_COUNT; ++i) g_marked_base[i] = 0;
                ini_set(L"Configurator", L"Preset", preset_id(g_base));
                g_desc_note = L"Settings from the deleted preset. Save as preset to keep them.";
                refresh_defaults();
                set_status(L"Deleted preset \x201C" + name + L"\x201D.");
            }
            return 0;
        case ID_REN_PRESET:
            if (code == STN_CLICKED && is_user(g_base)) {
                wstr old = preset_id(g_base), name = old;
                if (!ask_preset_name(h, name, true)) return 0;
                if (!rename_preset(g_base, name)) { td_message_box(h, (L"Could not write " + app_ini() + L".").c_str(), APP_TITLE, MB_ICONWARNING); return 0; }
                if (ieq(ini_get(L"Configurator", L"Preset", L""), old)) ini_set(L"Configurator", L"Preset", name);
                refresh_defaults();
                set_status(L"Renamed to \x201C" + name + L"\x201D.");
            }
            return 0;
        case ID_CUSTOM_RES:
            if (code == EN_SETFOCUS) show_help(opt_index(L"Resolution"));
            if (code == EN_CHANGE) { refresh_defaults(); set_dirty(true); }
            return 0;
        case ID_SCALE_EDIT:
            if (code == EN_SETFOCUS) show_help(opt_index(luma_mode(g_stack) ? L"Upscale" : L"ResScale"));
            if (code == EN_CHANGE && !g_scale_sync) {
                int sc = render_scale();
                if (sc >= 33 && sc <= 100) SendMessageW(g_scale_bar, TBM_SETPOS, TRUE, sc);
                refresh_defaults();
                set_dirty(true); set_status(L"Changed. Press Apply to save.");
            }
            return 0;
        case ID_APPLY: do_apply(false); return 0;
        case ID_TEXTSIZE: set_text_size(TEXT_SIZES[slider_value(g_textsize)]); return 0;
        case ID_THEME:
            g_theme_pref = THEME_OF_SEG[seg_value(g_theme_seg) % 3];
            ini_set(L"Configurator", L"Theme", THEME_NAMES[g_theme_pref]);
            apply_theme(false);
            return 0;
        case ID_MANAGE_MODS: select_tab(TAB_MODS); return 0;
        case ID_LINK_REPO: open_path(L"https://github.com/" APP_REPO); return 0;
        case ID_LINK_LICENSE: open_path(LICENSE_URL); return 0;
        case ID_LINK_KOFI: open_path(KOFI_URL); return 0;
        case ID_LINK_FEEDBACK: open_path(feedback_url()); return 0;
        case ID_LINK_ADMIN:
            task_dialog(h, L"Materia runs without administrator rights", L"Windows asks for them only when you:\n"
                L"\x2022 change a game in a protected folder, such as Program Files\n\x2022 show NVIDIA's DLSS indicator in every game\n\x2022 raise SCSKiller's cache limit\n\n"
                L"Materia installs no service or driver and never starts with Windows.", nullptr, 0, TDCBF_OK_BUTTON);
            return 0;
        case ID_AUTO_CHECK: set_auto_check(seg_value(g_auto_seg) == 0); return 0;
        case ID_T_INGAME:
            td_message_box(h, L"Quality page, In-game options, Set recommended writes most of these on Apply. The rest go in the game's Options, Graphics:\n\n"
                           L"\x2022  Display Mode: Borderless Full Screen\n"
                           L"\x2022  Screen Resolution: your screen's (3840x2160 for 4K)\n"
                           L"\x2022  Texture Resolution: High\n"
                           L"\x2022  Shadow Resolution: High\n"
                           L"\x2022  Framerate: 120 fps (Materia's cap overrides it)\n"
                           L"\x2022  Characters Displayed: 10\n"
                           L"\x2022  HDR settings: leave them at their defaults", L"In-game settings", MB_ICONINFORMATION);
            return 0;
        case ID_MOD_INSTALL: {                                          // Enable or Disable, as the button says
            int m = selected_mod();
            if (m < 0) { set_status(L"Pick a mod in the list first."); return 0; }
            bool in = MODS[m].kind == K_INSTALLER ? !scs_folder().empty() : (mod_on(m) || mod_installed(m, read_state()));
            wstr msg;
            bool ok = in ? mod_remove(m, msg) : mod_install(h, m, msg);
            ui_mod_result(ok, msg);
            return 0;
        }
        case ID_MOD_ADD: pick_downloads(h); return 0;
        case ID_MOD_PAGE: case ID_MOD_FOLDER: {
            int m = selected_mod();
            if (m < 0 || !MODS[m].page) set_status(m < 0 ? L"Pick a mod in the list first." : L"FF7R Loader comes with Materia.");
            else if (id == ID_MOD_PAGE) open_path(MODS[m].page);
            else { mkdirs(mod_dir(m)); open_path(mod_dir(m)); }
            return 0;
        }
        case ID_APPLY_LAUNCH: do_apply(true); return 0;
        case ID_REFRESH: refresh_info(); set_status(L"Refreshed."); return 0;
        case ID_OPEN_STACKS: mkdirs(mods_dir()); open_path(mods_dir()); return 0;
        case ID_OPEN_GAME: case ID_T_GAME: open_path(g_game); return 0;
        case ID_T_LAUNCH: launch_game(); return 0;
        case ID_T_ENGINEINI: mkdirs(g_docs_cfg); open_path(g_docs_cfg); return 0;
        case ID_T_LOG: {
            wstr lp = log_path();
            if (is_file(lp)) open_text(lp); else set_status(L"No log yet: start the game once.");
            return 0;
        }
        case ID_T_UPDATE: start_update_check(); return 0;
        case ID_T_COPYSET: ask_settings_copy(h); refresh_copy_state(); return 0;
        case ID_T_USER: ensure_user_file(); open_text(g_game + L"ff7_cvars_user.txt"); return 0;
        case ID_T_TEST:
            if (test_on()) {
                DeleteFileW((g_game + L"ff7_cvars_test.txt").c_str());
                set_status(L"Anti-placebo test is off. Your settings apply again at the next start.");
            } else if (write_file(g_game + L"ff7_cvars_test.txt", TEST_FILE))
                set_status(L"Anti-placebo test is on: start the game and look for a 30 fps lock and a blurry image. Turn it off afterwards.");
            else set_status(L"Could not write ff7_cvars_test.txt.");
            refresh_info();
            return 0;
        case ID_T_SCS_COMPILE: scs_compile(h); return 0;
        case ID_T_SCS_CACHE: shader_cache_dialog(h); return 0;
        case ID_T_SCS_OPEN: {
            wstr d = scs_find_or_ask(h);
            if (!d.empty()) ShellExecuteW(h, L"open", (d + L"SCSKiller.exe").c_str(), nullptr, d.c_str(), SW_SHOWNORMAL);
            return 0;
        }
        case ID_QUICK_SETUP: { wstr msg; bool ok = quick_setup(h, msg); ui_mod_result(ok, msg); return 0; }
        case ID_T_COPY:
            set_status(copy_text(h, full_report()) ? L"Report copied. Paste it into your message." : L"Could not copy the report.");
            return 0;
        case ID_T_FIX: {
            wstr f = fix_ini();
            if (f.empty()) set_status(L"FF7RemakeFix isn't enabled. Set it up on the Mods tab.");
            else open_text(f);
            return 0;
        }
        case ID_T_VANILLA: {
            if (td_message_box(h, L"Restore the game to vanilla?\n\nEvery mod and the loader come out of the game. Materia, your settings and the Mods folder stay. "
                               L"Apply puts everything back.", APP_TITLE, MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) return 0;
            wstr msg;
            bool ok = false;
            off_ui(L"Restoring vanilla\x2026", [&] { ok = restore_vanilla(msg); });
            ui_mod_result(ok, ok ? msg : L"Not finished: " + msg);
            if (g_report_edit) SetWindowTextW(g_report_edit, log_report().c_str());
            return 0;
        }
        case ID_T_BACKUP: backup_settings(h); return 0;
        case ID_T_RESTORE: restore_settings(h); return 0;
        case ID_T_DLSSIND: dlss_indicator_dialog(h); return 0;
        case ID_T_UNINSTALL:
            if (!cache_moving_note(h) && uninstall_ui(h)) { g_dirty = false; DestroyWindow(h); }
            return 0;
        }
        break;
    }
    case WM_NOTIFY: {
        NMHDR* n = (NMHDR*)l;
        if (n->idFrom == ID_TAB && n->code == TCN_SELCHANGE) { select_page(tab_page(g_nav_sel)); return 0; }
        if (n->hwndFrom == g_scale_bar && n->code == NM_CUSTOMDRAW) return slider_draw((NMCUSTOMDRAW*)l);
        if (n->idFrom == ID_MODS_LIST && n->code == NM_CUSTOMDRAW) return mods_list_draw((NMLVCUSTOMDRAW*)l);
        if (n->hwndFrom == g_tip && n->code == TTN_SHOW) { place_tip((HWND)n->idFrom); return TRUE; }
        if (n->idFrom == ID_MODS_LIST && n->code == LVN_ITEMCHANGED && (((NMLISTVIEW*)l)->uNewState & LVIS_SELECTED)) {
            static int last_row = 0;                                     // a group heading passes the selection on, the way it went
            NMLISTVIEW* nl = (NMLISTVIEW*)l;
            if (nl->lParam < 0) {
                int to = nl->iItem + (nl->iItem < last_row && nl->iItem > 0 ? -1 : 1);
                if (to < ListView_GetItemCount(g_mods_list)) {
                    ListView_SetItemState(g_mods_list, to, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
                    ListView_EnsureVisible(g_mods_list, to, FALSE);
                }
                return 0;
            }
            last_row = nl->iItem;
            show_mod_help(selected_mod()); refresh_mod_buttons(); return 0;
        }
        if (n->idFrom == ID_MODS_LIST && n->code == NM_DBLCLK) { int m = selected_mod(); if (m >= 0 && MODS[m].page) { mkdirs(mod_dir(m)); open_path(mod_dir(m)); } return 0; }
        break;
    }
    case WM_CTLCOLORSTATIC: case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: {
        int t = (int)(INT_PTR)GetPropW((HWND)l, L"MateriaTone");
        return ctl_colors(m, (HDC)w, (HWND)l, tone_color(t ? t - 1 : TONE_NONE));
    }
    case WM_DRAWITEM: draw_item((DRAWITEMSTRUCT*)l); return TRUE;
    case WM_ERASEBKGND: return 1;
    case WM_SETTINGCHANGE:
        if (l && !lstrcmpiW((LPCWSTR)l, L"ImmersiveColorSet")) apply_theme(false);
        break;
    case WM_THEMECHANGED: case WM_SYSCOLORCHANGE: apply_theme(true); break;
    case WM_ACTIVATE:
        if (LOWORD(w) != WA_INACTIVE && g_nav && g_mods_list && !g_busy) {
            refresh_info();
            if (shown_page() == P_TOOLS && g_report_edit) SetWindowTextW(g_report_edit, log_report().c_str());
        }
        break;
    case WM_CLOSE:
        if (g_busy && GetTickCount64() - g_busy_since > 10000) {           // stuck on a bad disk or a blocked file: never trapped in it
            g_busy_since = GetTickCount64();                               // (a stopped install or Apply is picked up at the next one)
            if (ask_task(h, L"Close Materia now?", L"It is still working on your files. Closing stops it halfway.", L"Close now", L"Keep waiting", false)) TerminateProcess(GetCurrentProcess(), 1);
            return 0;
        }
        if (g_adding || g_busy) return 0;                                 // moving files: close after it
        if (g_cache_moving && !ask_task(h, L"Close Materia now?", L"The shader cache is still moving. Closing stops it halfway.", L"Close now", L"Keep waiting", false)) return 0;
        if (g_dirty) {
            int r = td_message_box(h, L"Save your changes before closing?", APP_TITLE, MB_YESNOCANCEL | MB_ICONQUESTION);
            if (r == IDCANCEL || (r == IDYES && !do_apply(false))) return 0;
        }
        DestroyWindow(h); return 0;
    case WM_DESTROY: save_hashes(); mirror_settings(); PostQuitMessage(0); return 0;
    case WM_SIZE:
        if (w != SIZE_MINIMIZED) relayout();
        return 0;
    case WM_GETMINMAXINFO: {                                      // smallest: the lowest zoom, MIN_H tall
        if (!g_main) break;
        RECT wr, cr; GetWindowRect(h, &wr); GetClientRect(h, &cr);
        int fw = (wr.right - wr.left) - cr.right, fh = (wr.bottom - wr.top) - cr.bottom;
        MINMAXINFO* mm = (MINMAXINFO*)l;
        mm->ptMinTrackSize = { MulDiv(WIN_W, zoom_lo(), 96) + fw, MulDiv(MIN_H, zoom_lo(), 96) + fh };
        return 0;
    }
    case WM_DPICHANGED: {                                         // moved to a monitor with another Windows scale
        g_sys_dpi = HIWORD(w);
        RECT* r = (RECT*)l;
        SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        relayout();
        return 0;
    }
    case WM_MOUSEWHEEL:                                           // wheel anywhere outside a list: scrolls the page
        scroll_page(-MulDiv(GET_WHEEL_DELTA_WPARAM(w), 76, WHEEL_DELTA));
        return 0;
    case WM_NCHITTEST: {
        LRESULT r = DefWindowProcW(h, m, w, l);
        if (r == HTCLIENT && g_main && !IsZoomed(h)) {
            POINT pt = { (short)LOWORD(l), (short)HIWORD(l) }; ScreenToClient(h, &pt);
            RECT g = grip_rect(); if (PtInRect(&g, pt)) return HTBOTTOMRIGHT;
        }
        return r;
    }
    case WM_PAINT: {                                              // the footer: its divider and the size grip
        PAINTSTRUCT ps; HDC target = BeginPaint(h, &ps);
        RECT c; GetClientRect(h, &c);
        {
            Buffered b(target, c);
            FillRect(b.dc, &c, g_br_page);
            float y = c.bottom - SF(FOOT_H) + SF(0.5f), one = hair();
            { Gfx g(b.dc); g.line(SF(24), y, c.right - SF(24), y, col::divider, one); }
            paint_grip(b.dc);
        }
        EndPaint(h, &ps);
        return 0;
    }
    }
    return DefWindowProcW(h, m, w, l);
}
static void create_fonts() {
    NONCLIENTMETRICSW ncm = {}; ncm.cbSize = sizeof(ncm);
    SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0);
    LOGFONTW lf = ncm.lfMessageFont;                                   // Segoe UI (or Windows' own UI font)
    lf.lfQuality = CLEARTYPE_QUALITY;
    if (td_has_variable_font()) wcscpy_s(lf.lfFaceName, L"Segoe UI Variable Text");   // Windows 11's UI font
    auto make = [&](int px, int weight, bool underline) {
        LOGFONTW f = lf; f.lfHeight = -std::max(S(px), MulDiv(MIN_FONT_PX, g_sys_dpi, 96)); f.lfWeight = weight; f.lfUnderline = underline; return CreateFontIndirectW(&f);
    };
    g_font = make(14, FW_NORMAL, false);                               // body (Windows 11: 14 px)
    g_bold = make(14, FW_SEMIBOLD, false);
    g_small = make(12, FW_NORMAL, false);                              // tags only
    g_head = make(16, FW_SEMIBOLD, false);                             // card titles
    g_title = make(28, FW_SEMIBOLD, false);                            // About: the app's name
    g_link = make(14, FW_NORMAL, true);
}
static void build_ui(int initial_page) {
    const int W = WIN_W, H = WIN_H;
    g_dpi = text_dpi();
    create_fonts();
    RECT wr = { 0, 0, S(W), S(H) };
    DWORD style = MAIN_STYLE;
    AdjustWindowRect(&wr, style, FALSE);
    g_main = CreateWindowExW(WS_EX_CONTROLPARENT, L"Materia", APP_TITLE, style, CW_USEDEFAULT, CW_USEDEFAULT,
                             wr.right - wr.left, wr.bottom - wr.top, nullptr, nullptr, g_inst, nullptr);
    g_laying = true; g_lay.clear(); g_deco.clear();
    DragAcceptFiles(g_main, TRUE);
    for (UINT msg : { (UINT)WM_DROPFILES, (UINT)WM_COPYDATA, 0x0049u })     // run as administrator: still take drops from Explorer
        ChangeWindowMessageFilterEx(g_main, msg, MSGFLT_ALLOW, nullptr);
    g_tip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, 0, 0, 0, 0, g_main, nullptr, g_inst, nullptr);
    style_tips();
    g_ah = H_STRETCH; g_av = V_FIX;
    g_nav = mk(g_main, L"MateriaNav", L"", WS_TABSTOP, 0, 0, W, NAV_H, ID_TAB);
    for (int p = 0; p < P_COUNT; ++p)
        g_pages[p] = CreateWindowExW(WS_EX_CONTROLPARENT, L"MateriaPage", L"", WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, S(NAV_H),
                                     S(W), S(H - NAV_H - FOOT_H), g_main, nullptr, g_inst, nullptr);
    build_setup_page();
    build_mods_page();
    for (int p = P_DISPLAY; p <= P_FIXES; ++p) build_option_page(p);
    build_tools_page();
    build_options_page();
    build_about_page();
    g_ah = H_STRETCH; g_av = V_END;                                  // the footer stays at the bottom
    g_status = mk(g_main, L"STATIC", L"", SS_OWNERDRAW | SS_NOPREFIX, 24, H - 52, W - 24 - 284, 44, ID_STATUS);
    g_ah = H_END;                                                    // 16 DU below the buttons for the size grip
    g_apply_btn = mk_btn(g_main, L"Apply", BK_NORMAL, W - 24 - 148 - 8 - 104, H - 48, 104, 32, ID_APPLY);
    g_play_btn = mk_btn(g_main, L"Apply and play", BK_PRIMARY, W - 24 - 148, H - 48, 148, 32, ID_APPLY_LAUNCH);
    add_tip(g_apply_btn, L"Saves your choices into the game's files.");
    add_tip(g_play_btn, L"Saves, then starts the game.");
    g_ah = H_FIX; g_av = V_FIX;
    g_laying = false;
    g_page_base = { PG_W, PG_H };
    g_virt = g_page_base;
    size_combos();
    size_list_rows();
    g_scan_later = true;
    ui_from_state();
    refresh_copy_state();
    set_dirty(false);
    apply_theme(true);
    open_page(initial_page);
    if (loader_missed() && g_startup_note.empty())
        g_startup_note = L"At the last launch the game didn't load FF7R Loader, so DX11 and the settings didn't apply. Tools: Copy report.";
    if (g_startup_note.empty()) g_startup_note = loader_note();
    if (!g_startup_note.empty()) set_status(g_startup_note);
    else set_status(!ini_get(L"Configurator", L"Version", L"").empty() ? L"Loaded your saved choices."
                                                                       : L"First run: Recommended settings selected. Press Apply.");
    size_to_default(true);
    relayout();
    g_scan_later = false;
    refresh_info();                                                  // shows the window itself if this takes long (off_ui)
    ShowWindow(g_main, SW_SHOW);
    UpdateWindow(g_main);
    schedule_auto_check();
    save_hashes();
}
// ---------------------------------------------------------------- startup
static bool is_elevated() {
    HANDLE t = nullptr; TOKEN_ELEVATION e = {}; DWORD n = 0;
    bool r = OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t) && GetTokenInformation(t, TokenElevation, &e, sizeof(e), &n) && e.TokenIsElevated;
    if (t) CloseHandle(t);
    return r;
}
static bool folder_writable(const wstr& dir) {
    HANDLE h = CreateFileW((dir + L"ff7r_write_test.tmp").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    CloseHandle(h);
    return true;
}
static bool locate_game(const wstr& given) {
    std::vector<wstr> cands;
    if (!given.empty()) cands.push_back(with_slash(full_path(given)));
    if (given.empty()) for (const wstr& f : { app_ini(), shared_ini() }) { wstr b = ini_read(f, L"Materia", L"Game"); if (!b.empty()) cands.push_back(with_slash(b)); }
    cands.push_back(g_self_dir);
    cands.push_back(with_slash(full_path(g_self_dir + L"..\\")));
    for (const wstr& c : cands) if (is_file(c + L"ff7remake_.exe")) { g_game = c; return true; }
    if (g_cli) return false;
    std::vector<wstr> stores, found = find_installs(&stores);
    for (size_t i = 0; i < found.size(); ++i) {
        if (found.size() == 1) { g_game = found[0]; return true; }
        wstr q = fmt(L"Found FINAL FANTASY VII REMAKE (%ls) in:\n\n%ls\n\nUse this copy?", stores[i].c_str(), found[i].c_str());
        if (td_message_box(nullptr, q.c_str(), APP_TITLE, MB_YESNO | MB_ICONQUESTION) == IDYES) { g_game = found[i]; return true; }
    }
    td_message_box(nullptr, L"Pick ff7remake_.exe in the next window. It is in the game folder under End\\Binaries\\Win64.", APP_TITLE, MB_ICONINFORMATION);
    wchar_t file[MAX_PATH] = L"ff7remake_.exe";
    OPENFILENAMEW of = {}; of.lStructSize = sizeof(of);
    of.lpstrFilter = L"ff7remake_.exe\0ff7remake_.exe\0"; of.lpstrFile = file; of.nMaxFile = MAX_PATH;
    of.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST; of.lpstrTitle = L"Find ff7remake_.exe (End\\Binaries\\Win64)";
    if (!GetOpenFileNameW(&of)) return false;
    wstr f(file);
    g_game = f.substr(0, f.find_last_of(L'\\') + 1);
    return is_file(g_game + L"ff7remake_.exe");
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);       // never load the game folder's proxy DLLs
    g_inst = inst;
    wchar_t self[MAX_PATH]; GetModuleFileNameW(nullptr, self, MAX_PATH);
    g_self_dir = wstr(self).substr(0, wstr(self).find_last_of(L'\\') + 1);
    move_legacy_ini();
    int argc = 0; LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argc > 1 && wcscmp(argv[1], L"--hdr-restore") == 0) return hdr_restore_watch();
    if (argc > 2 && wcscmp(argv[1], L"--dlss-indicator") == 0) return set_dlss_indicator(argv[2]) ? 0 : 1;
    int first = 1; wstr upd_note;
    if (argc > 3 && wcscmp(argv[1], L"/updated") == 0) { upd_note = finish_update(wcstoul(argv[2], nullptr, 10), argv[3]); first = 4; }
    bool check_update = false, install_update = false, auto_check_cli = false, migrate_sh = false; wstr copy_arg, restore_from;
    int uninstall_mode = 0;                                   // 1 ask (window), 2 keep settings, 3 delete everything
    std::vector<wstr> adds; wstr dir, docs, preset, stack, mod_add, mod_del, cache_to, save_preset, del_preset, ren_from, ren_to; int tab = 0; bool apply = false, uninstall = false, vanilla = false, migrate = false, status = false, quick = false;
    std::vector<wstr> sets; wstr mods_arg = L"?", move_to, dlss_arg = L"?";
#ifdef MATERIA_SCREENSHOTS
    bool demo = false;
#endif
    for (int i = first; i < argc; ++i) {
        wstr a = argv[i];
        if (a == L"--dir" && i + 1 < argc) dir = argv[++i];
        else if (a == L"--check-update") check_update = true;
        else if (a == L"--install-update") install_update = true;
        else if (a == L"--update-base" && i + 1 < argc) g_update_base = argv[++i];
        else if (a == L"--docs" && i + 1 < argc) docs = argv[++i];
        else if (a == L"--tab" && i + 1 < argc) tab = _wtoi(argv[++i]);
        else if (a == L"--after" && i + 1 < argc) {                     // a restart: wait for the old window's process
            HANDLE old = OpenProcess(SYNCHRONIZE, FALSE, wcstoul(argv[++i], nullptr, 10));
            if (old) { WaitForSingleObject(old, 10000); CloseHandle(old); }
        }
        else if (a == L"--apply") apply = true;
        else if (a == L"--uninstall") {
            uninstall_mode = 1;
            if (i + 1 < argc && !wcscmp(argv[i + 1], L"keep")) { uninstall_mode = 2; ++i; }
            else if (i + 1 < argc && !wcscmp(argv[i + 1], L"delete")) { uninstall_mode = 3; ++i; }
        }
        else if (a == L"--uninstall-game") uninstall = true;
        else if (a == L"--settings-copy" && i + 1 < argc) copy_arg = argv[++i];
        else if (a == L"--restore-from" && i + 1 < argc) restore_from = argv[++i];
        else if (a == L"--migrate-shared") migrate_sh = true;
        else if (a == L"--restore-vanilla") vanilla = true;
        else if (a == L"--migrate") migrate = true;
        else if (a == L"--status") status = true;
        else if (a == L"--auto-check") auto_check_cli = true;   // tests: what the check at startup does, without the window
        else if (a == L"--allow-unverified") g_allow_unverified = true;
        else if (a == L"--preset" && i + 1 < argc) preset = argv[++i];
        else if (a == L"--save-preset" && i + 1 < argc) save_preset = argv[++i];
        else if (a == L"--delete-preset" && i + 1 < argc) del_preset = argv[++i];
        else if (a == L"--rename-preset" && i + 2 < argc) { ren_from = argv[++i]; ren_to = argv[++i]; }
        else if (a == L"--key" && i + 1 < argc) {
            wstr kv = argv[++i]; size_t eq = kv.find(L'=');
            for (int k = 0; k < 4 && eq != wstr::npos; ++k) if (ieq(kv.substr(0, eq), FOV_KEY_IDS[k])) g_key_cli[k] = kv.substr(eq + 1);
        }
        else if (a == L"--stack" && i + 1 < argc) stack = argv[++i];
        else if (a == L"--set" && i + 1 < argc) sets.push_back(argv[++i]);
        else if (a == L"--custom" && i + 1 < argc) g_custom_cli = argv[++i];
        else if (a == L"--scale" && i + 1 < argc) g_scale_cli = argv[++i];
        else if (a == L"--mod-install" && i + 1 < argc) mod_add = argv[++i];
        else if (a == L"--add" && i + 1 < argc) adds.push_back(argv[++i]);   // Install... (a download into its Mods folder)
        else if (a == L"--quick-setup") quick = true;
        else if (a == L"--mod-remove" && i + 1 < argc) mod_del = argv[++i];
        else if (a == L"--mods-dir" && i + 1 < argc) mods_arg = argv[++i];   // "" = Materia's own Mods folder
        else if (a == L"--move-mods" && i + 1 < argc) move_to = argv[++i];  // move the downloads there and use it
        else if (a == L"--dlss-dir" && i + 1 < argc) dlss_arg = argv[++i];  // "" = NVIDIA files from the Mods folder only
        else if (a == L"--shader-cache" && i + 1 < argc) cache_to = argv[++i];
#ifdef MATERIA_SCREENSHOTS
        else if (a == L"--screenshot-demo") demo = true;      // README pictures only: SCREENSHOTS=1 bash src/build.sh
#endif
    }
    g_cli = apply || uninstall || vanilla || migrate || status || quick || !adds.empty() || !mod_add.empty() || !mod_del.empty() || !cache_to.empty() || !del_preset.empty() || !ren_from.empty()
            || check_update || install_update || auto_check_cli || !move_to.empty() || uninstall_mode >= 2
            || !copy_arg.empty() || !restore_from.empty() || migrate_sh;
    remove_old_token();
    if (!restore_from.empty()) restore_settings_from(full_path(restore_from));
    if (migrate_sh) migrate_shared(nullptr, false);
    else if (!g_cli && uninstall_mode == 0) migrate_shared(nullptr, true);
    load_mods_folder();
    if (dlss_arg != L"?") set_dlss_folder(dlss_arg);                      // first: a DLSS folder inside the Mods folder stays put
    if (mods_arg != L"?") set_mods_folder(mods_arg);
    if (!move_to.empty()) { use_mods_folder(nullptr, move_to); status = true; }
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (!g_cli && uninstall_mode == 0 && !folder_writable(g_self_dir)) {
        td_message_box(nullptr, (L"Materia can't save its settings in its folder:\n\n" + g_self_dir +
                              L"\n\nMove the Materia folder somewhere you can write to (not Program Files), for example D:\\Materia.").c_str(), APP_TITLE, MB_ICONWARNING);
        return 0;
    }
    if (!g_cli && uninstall_mode == 0) {                                                  // one window per copy
        std::vector<HWND> o = other_instances();
        if (!o.empty()) { if (IsIconic(o[0])) ShowWindow(o[0], SW_RESTORE); SetForegroundWindow(o[0]); CoUninitialize(); return 0; }
    }
    if (!g_cli && uninstall_mode == 0) first_run();
    if (!locate_game(dir)) return g_cli ? 2 : 0;
    restore_pending_game_files();
    const bool copy_ok = copy_arg.empty() || set_settings_copy(ieq(copy_arg, L"off") ? wstr() : ieq(copy_arg, L"appdata") ? default_copy_dir() : copy_arg);
    if (!ieq(full_path(g_self_dir), full_path(g_game)))
        shared_put(L"Materia", L"Game", g_game.c_str());
    retire_mod_folders();
    for (int m = 0; m < MOD_COUNT; ++m)                                 // a folder per mod, named for it: where its download goes
        if (MODS[m].kind != K_STATUS) mkdirs(mods_dir() + MODS[m].id + L"\\");
    g_ini = g_game + L"ff7r_loader.ini";
    retire_mod_keys();
    wstr d = docs.empty() ? known_folder(FOLDERID_Documents) : full_path(docs);
    g_docs_cfg = with_slash(d) + L"My Games\\FINAL FANTASY VII REMAKE\\Saved\\Config\\WindowsNoEditor\\";
    detect_store(); detect_gpu(); detect_cpu();
#ifdef MATERIA_SCREENSHOTS
    if (demo) { g_sys.gpu = L"NVIDIA GeForce RTX 4080 SUPER"; g_sys.vram_mb = 16376; g_sys.cpu = L"AMD Ryzen 7 7800X3D 8-Core Processor"; g_sys.l3 = 1; g_sys.vcache = false; }   // a sample PC
#endif

    if (g_cli) {
        int rc = 0;
        load_settings();
        for (int s = 0; s < ST_COUNT; ++s) if (ieq(stack, STACKS[s].id)) g_stack = s;
        if (migrate) {
            wstr msg; bool ok = migrate_legacy(msg);
            cli_log(fmt(L"migrate: %ls: %ls", ok ? L"OK" : L"FAILED", msg.c_str()));
            if (!ok) rc = 1;
        }
        if (!cache_to.empty()) {                                       // --shader-cache <folder>|default
            wstr msg; bool ok = move_shader_cache(ieq(cache_to, L"default") ? wstr() : full_path(cache_to), msg);
            cli_log(fmt(L"shader-cache: %ls: %ls", ok ? L"OK" : L"FAILED", msg.c_str()));
            if (!ok) rc = 1;
        }
        for (const wstr& a : adds) {
            wstr msg; int m = add_download(a, msg);
            cli_log(L"add " + file_part(a) + L": " + (m >= 0 ? wstr(L"OK ") + MODS[m].id : L"FAILED") + L": " + msg);
            if (m < 0) rc = 1;
        }
        for (int add = 1; add >= 0; --add) {
            const wstr& id = add ? mod_add : mod_del;
            if (id.empty() || rc) continue;
            int m = mod_index(id);
            wstr msg; bool ok = m >= 0 && (add ? mod_install(nullptr, m, msg) : mod_remove(m, msg));
            cli_log(fmt(L"%ls %ls: %ls: %ls", add ? L"mod-install" : L"mod-remove", id.c_str(), ok ? L"OK" : L"FAILED", m < 0 ? L"unknown mod" : msg.c_str()));
            if (!ok) rc = 1;
        }
        if (quick && rc == 0) {
            wstr msg; bool ok = quick_setup(nullptr, msg);
            cli_log(fmt(L"quick-setup: %ls: %ls", ok ? L"OK" : L"FAILED", msg.c_str()));
            if (!ok) rc = 1;
        }
        if (apply && rc == 0) {
            if (ieq(preset, L"vanilla")) { g_base = PR_VANILLA; load_preset(PR_VANILLA); }
            else if (ieq(preset, L"recommended") || ieq(preset, L"highend")) { g_base = PR_RECOMMENDED; load_preset(PR_RECOMMENDED); }
            else if (!preset.empty()) {
                int k = find_user(preset);
                if (k >= 0) { g_base = PR_COUNT + k; load_preset(g_base); for (int s = 0; s < ST_COUNT; ++s) if (ieq(stack, STACKS[s].id)) g_stack = s; }
                else cli_log(L"unknown preset " + preset);
            }
            for (const wstr& kv : sets) {
                size_t eq = kv.find(L'=');
                int i = eq == wstr::npos ? -1 : opt_index(kv.substr(0, eq).c_str());
                int c = i < 0 ? -1 : _wtoi(kv.c_str() + eq + 1);
                if (i >= 0 && c >= 0 && c < nchoices(i)) g_sel[i] = c; else cli_log(L"bad --set " + kv);
            }
            if (!save_preset.empty()) {
                wstr e = preset_name_error(trim(save_preset));
                bool ok = e.empty() && save_as_preset(trim(save_preset));
                cli_log(L"save-preset: " + (ok ? wstr(L"OK") : L"FAILED: " + e));
                if (!ok) rc = 1;
            }
            ScanOnce once;
            review_held(nullptr);
            wstr summary; bool ok = apply_all(summary);
            cli_log(fmt(L"result: %ls", ok ? L"OK" : L"FAILED"));
            cli_log(L"summary: " + summary);
            cli_log(L"stack: " + wstr(STACKS[g_stack].id) + fmt(L", preset match %d", matching_preset()));
            cli_log(L"gpu: " + g_sys.gpu + fmt(L" %llu MB, auto pool %u MB", g_sys.vram_mb, auto_pool_mb()));
            if (!ok) rc = 1;
        }
        if ((uninstall || vanilla) && rc == 0) {
            wstr msg; bool ok = vanilla ? restore_vanilla(msg) : uninstall_all(msg);
            cli_log(fmt(vanilla ? L"restore-vanilla: %ls: %ls" : L"uninstall: %ls: %ls", ok ? L"OK" : L"FAILED", msg.c_str()));
            if (!ok) rc = 1;
        }
        if (!ren_from.empty()) {
            int k = find_user(ren_from);
            bool ok = k >= 0 && rename_preset(PR_COUNT + k, trim(ren_to));
            if (ok && ieq(ini_get(L"Configurator", L"Preset", L""), ren_from)) ini_set(L"Configurator", L"Preset", trim(ren_to));
            cli_log(L"rename-preset: " + wstr(ok ? L"OK" : L"FAILED"));
            if (!ok) rc = 1;
        }
        if (!del_preset.empty()) {
            int k = find_user(del_preset);
            bool ok = k >= 0 && delete_preset(PR_COUNT + k);
            if (ok) ini_set(L"Configurator", L"Preset", preset_id(g_base));
            cli_log(L"delete-preset: " + wstr(ok ? L"OK" : L"FAILED"));
            if (!ok) rc = 1;
        }
        if (status) { cli_log(mods_text()); wstr why; const wchar_t* f = launch_flag(why);
                      cli_log(L"launch flag: " + wstr(*f ? f : L"none") + L" (" + why + L")");
                      cli_log(L"steam options: " + steam_launch_options());
                      wstr ln = loader_note(); cli_log(L"loader note: " + (ln.empty() ? wstr(L"none") : ln)); }
        if (!upd_note.empty()) cli_log(L"updated: " + upd_note);
        if (!copy_arg.empty()) { if (!copy_ok) { cli_log(L"settings copy: that folder can't be used"); rc = 1; } cli_log(L"settings copy: " + (copy_dir().empty() ? wstr(L"none") : copy_dir())); }
        if (!restore_from.empty()) cli_log(L"restored from: " + restore_from);
        if (uninstall_mode >= 2 && rc == 0) {
            UninstallPlan pl; pl.keep = uninstall_mode == 2; pl.delete_mods = !mods_has_files(mods_dir());
            wstr summary; bool ok = full_uninstall(pl, summary);
            cli_log(L"full-uninstall: " + wstr(ok ? L"OK: " : L"FAILED: ") + summary);
            if (!ok) rc = 1;
            write_file(g_self_dir + L"materia_cli.log", narrow(g_cli_log));
            if (ok) delete_self_later();
            return rc;
        }
        save_hashes();
        if (rc == 0) mirror_settings();
        if (auto_check_cli) cli_log(L"auto-check: " + auto_check_once());
        if (check_update || install_update) { bool started = false; if (cli_update(install_update, started)) rc = 1; }
        write_file(g_self_dir + L"materia_cli.log", narrow(g_cli_log));
        return rc;
    }

    { POINT pt; GetCursorPos(&pt); g_sys_dpi = monitor_dpi(MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY)); g_dpi = text_dpi(); }
    if (!folder_writable(g_game) && !is_elevated()) {
        wstr q = L"Windows protects the game folder, so Materia needs administrator rights to change files there:\n\n" + g_game +
                 L"\n\nRestart Materia as administrator?";
        if (td_message_box(nullptr, q.c_str(), APP_TITLE, MB_YESNO | MB_ICONQUESTION) == IDYES) {
            wstr args = L"--dir \"" + g_game + L".\" --tab " + std::to_wstring(tab);
            if ((INT_PTR)ShellExecuteW(nullptr, L"runas", self, args.c_str(), nullptr, SW_SHOWNORMAL) > 32) { CoUninitialize(); return 0; }
        }
    }
    if (legacy_layout()) {
        wstr q = L"FF7R Configurator files were found in the game folder.\n\nMateria now installs mods from its Mods folder. "
                 L"Move the old files aside? Nothing is deleted: they go to materia\\old in the game folder.";
        wstr msg;
        if (td_message_box(nullptr, q.c_str(), APP_TITLE, MB_YESNO | MB_ICONQUESTION) == IDYES && migrate_legacy(msg))
            g_startup_note = L"Old files moved aside. Unzip your mods into the Mods folder, then Apply.";
    }
    detect_store();
    load_settings();
    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_TAB_CLASSES | ICC_LINK_CLASS | ICC_STANDARD_CLASSES | ICC_BAR_CLASSES | ICC_WIN95_CLASSES | ICC_LISTVIEW_CLASSES };
    InitCommonControlsEx(&icc);
    { wstr t = ini_get(L"Configurator", L"Theme", L"Dark"); for (int i = 0; i < 3; ++i) if (ieq(t, THEME_NAMES[i])) g_theme_pref = i; }
    g_text_pct = parse_text_size(ini_get(L"Configurator", L"TextSize", L"100"));
    g_dpi = text_dpi();
    WritePrivateProfileStringW(L"Configurator", L"Window", nullptr, g_ini.c_str());   // 4.7-4.9 kept the dragged size
    apply_theme(true);                                                  // dialogs before the window use the theme too
    if (uninstall_mode == 1) { uninstall_ui(nullptr); CoUninitialize(); return 0; }
    Gdiplus::GdiplusStartupInput gsi;
    Gdiplus::GdiplusStartup(&g_gdip, &gsi, nullptr);
    WNDCLASSEXW wc = { sizeof(wc) };
    wc.lpfnWndProc = main_proc; wc.hInstance = inst; wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr; wc.lpszClassName = L"Materia";
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1)); wc.hIconSm = wc.hIcon;
    RegisterClassExW(&wc);
    WNDCLASSEXW pc = { sizeof(pc) };
    pc.lpfnWndProc = page_proc; pc.hInstance = inst; pc.hCursor = LoadCursor(nullptr, IDC_ARROW); pc.lpszClassName = L"MateriaPage";
    RegisterClassExW(&pc);
    pc.lpfnWndProc = seg_proc; pc.lpszClassName = L"MateriaSeg";
    RegisterClassExW(&pc);
    pc.lpfnWndProc = slider_proc; pc.lpszClassName = L"MateriaSlider";
    RegisterClassExW(&pc);
    pc.lpfnWndProc = nav_proc; pc.lpszClassName = L"MateriaNav";
    RegisterClassExW(&pc);
    if (!upd_note.empty()) g_startup_note = upd_note; else clean_update_leftovers();
    build_ui(tab);
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_KEYDOWN && (msg.wParam == VK_PRIOR || msg.wParam == VK_NEXT) && IsChild(g_main, msg.hwnd)) {
            wchar_t cls[32] = L""; GetClassNameW(msg.hwnd, cls, 32);           // lists and combos page through their items
            if (_wcsicmp(cls, WC_COMBOBOXW) && _wcsicmp(cls, WC_LISTVIEWW) && _wcsicmp(cls, L"Edit")) {
                RECT c; GetClientRect(g_pages[shown_page()], &c);
                scroll_page((msg.wParam == VK_NEXT ? 1 : -1) * MulDiv(c.bottom, 96, g_dpi) * 9 / 10);
                continue;
            }
        }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_TAB && (GetKeyState(VK_CONTROL) & 0x8000) && (msg.hwnd == g_main || IsChild(g_main, msg.hwnd))) {
            int t = (g_nav_sel + ((GetKeyState(VK_SHIFT) & 0x8000) ? TAB_COUNT - 1 : 1)) % TAB_COUNT;   // Ctrl+Tab: next tab
            nav_select(g_nav, t, true);
            continue;
        }
        HWND before = GetFocus();
        if (!IsDialogMessageW(g_main, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
        if (GetFocus() != before) scroll_to_focus();
    }
    Gdiplus::GdiplusShutdown(g_gdip);
    CoUninitialize();
    return 0;
}
