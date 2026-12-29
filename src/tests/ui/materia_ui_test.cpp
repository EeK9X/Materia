// materia_ui_test.cpp -- UI tests for Materia.exe, driven from this separate process (never from inside the app).
//
//   materia_ui_test.exe <Materia.exe> <game Win64 folder> <docs folder> <version> [shots]
//
// Starts the real exe from a fresh portable folder, answers the first-run questions, then checks: the answers on
// disk, the title, the default window size at every Text size, every tab's and Settings sub-page's controls inside the
// window (and reachable by scrolling), that hovering the tab strip doesn't repaint it (the old flicker), width scaling,
// that a dragged size is not kept, Light/Dark, the tooltip palette, the About tab (version, links, Ko-fi, credits, all
// fitting at 300%) and that Uninstall's Cancel leaves everything. With "shots" it prints "SHOT <name>" and waits for
// the file shot.ok next to Materia.exe, so the script can take a screenshot (Xvfb) at that moment.
// Exit code: the number of failed checks. Test data is made up; every file stays in the test's own folders.
#include <windows.h>
#include <commctrl.h>
#include <cstdio>
#include <cwchar>
#include <string>
#include <vector>
#include <algorithm>

typedef std::wstring wstr;
static int g_fail = 0, g_pass = 0;
static wstr g_exe, g_dir, g_game, g_docs, g_version;
static bool g_shots = false;
static DWORD g_pid = 0;
static HANDLE g_proc = nullptr;

static void check(bool ok, const char* name, const wstr& detail = wstr()) {
    if (ok) { ++g_pass; printf("PASS %s\n", name); }
    else { ++g_fail; printf("FAIL %s %ls\n", name, detail.c_str()); }
    fflush(stdout);
}
static wstr fmt(const wchar_t* f, ...) { wchar_t b[1024]; va_list a; va_start(a, f); vswprintf(b, 1024, f, a); va_end(a); return b; }
static void pump(int ms) { Sleep(ms); }
static wstr get_text(HWND h) {
    wchar_t b[1024] = L""; DWORD_PTR r = 0;
    SendMessageTimeoutW(h, WM_GETTEXT, 1024, (LPARAM)b, SMTO_ABORTIFHUNG, 5000, &r);
    return b;
}
static wstr class_of(HWND h) { wchar_t b[64] = L""; GetClassNameW(h, b, 64); return b; }
static wstr read_file(const wstr& p) {
    HANDLE f = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return wstr();
    std::string d; char b[4096]; DWORD n;
    while (ReadFile(f, b, sizeof(b), &n, nullptr) && n) d.append(b, n);
    CloseHandle(f);
    if (d.size() >= 2 && (unsigned char)d[0] == 0xFF && (unsigned char)d[1] == 0xFE) return wstr((const wchar_t*)(d.data() + 2), (d.size() - 2) / 2);
    return wstr(d.begin(), d.end());
}
static bool exists(const wstr& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }
static void put_file(const wstr& p, const char* text) {
    HANDLE h = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD n; WriteFile(h, text, (DWORD)strlen(text), &n, nullptr); CloseHandle(h);
}

// Console windows (the self-delete helper must never show one): visible top-level windows of a console class.
#include <set>
static BOOL CALLBACK console_cb(HWND h, LPARAM l) {
    wstr c = class_of(h);
    if ((c == L"ConsoleWindowClass" || c == L"WineConsoleClass") && IsWindowVisible(h)) ((std::set<HWND>*)l)->insert(h);
    return TRUE;
}
static std::set<HWND> console_windows() { std::set<HWND> s; EnumWindows(console_cb, (LPARAM)&s); return s; }

struct Find { DWORD pid; const wchar_t* cls; HWND out; };
static BOOL CALLBACK find_top_cb(HWND h, LPARAM l) {
    Find* f = (Find*)l; DWORD pid = 0; GetWindowThreadProcessId(h, &pid);
    if (pid == f->pid && IsWindowVisible(h) && class_of(h) == f->cls) { f->out = h; return FALSE; }
    return TRUE;
}
static HWND find_top(const wchar_t* cls, int timeout_ms = 15000) {
    for (int t = 0; t < timeout_ms; t += 100) {
        Find f = { g_pid, cls, nullptr }; EnumWindows(find_top_cb, (LPARAM)&f);
        if (f.out) return f.out;
        if (WaitForSingleObject(g_proc, 0) == WAIT_OBJECT_0) return nullptr;
        Sleep(100);
    }
    return nullptr;
}
static std::vector<HWND> children(HWND parent, bool visible_only) {
    std::vector<HWND> v;
    for (HWND c = GetWindow(parent, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT)) if (!visible_only || IsWindowVisible(c)) v.push_back(c);
    return v;
}
static HWND child_by_class(HWND parent, const wchar_t* cls) { for (HWND c : children(parent, false)) if (class_of(c) == cls) return c; return nullptr; }
static HWND child_by_text(HWND parent, const wchar_t* text) { for (HWND c : children(parent, false)) if (get_text(c) == text) return c; return nullptr; }
// The Apply button ("Apply", or "Apply \x2022" with unsaved changes).
static HWND apply_button(HWND main) { for (HWND c : children(main, false)) { wstr t = get_text(c); if (t == L"Apply" || t == L"Apply \x2022") return c; } return nullptr; }
static wstr dialog_text(HWND td) {
    if (!OpenClipboard(nullptr)) return wstr();
    EmptyClipboard(); CloseClipboard();
    DWORD_PTR r; SendMessageTimeoutW(td, WM_COPY, 0, 0, SMTO_ABORTIFHUNG, 5000, &r);
    wstr t;
    for (int i = 0; i < 20 && t.empty(); ++i) {
        if (OpenClipboard(nullptr)) {
            HANDLE h = GetClipboardData(CF_UNICODETEXT);
            if (h) { const wchar_t* p = (const wchar_t*)GlobalLock(h); if (p) t = p; GlobalUnlock(h); }
            CloseClipboard();
        }
        if (t.empty()) Sleep(100);
    }
    return t;
}
static void shot(const char* name) {
    if (!g_shots) return;
    wstr ok = g_dir + L"shot.ok";
    DeleteFileW(ok.c_str());
    pump(400);
    printf("SHOT %s\n", name); fflush(stdout);
    for (int i = 0; i < 300 && !exists(ok); ++i) Sleep(100);
    DeleteFileW(ok.c_str());
}
static HANDLE start_other(const wstr& extra) {     // another copy of the same exe; returns its process
    wstr cmd = L"\"" + g_exe + L"\" --dir \"" + g_game + L".\" --docs \"" + g_docs + L".\" " + extra;
    STARTUPINFOW si = { sizeof(si) }; PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(g_exe.c_str(), &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, g_dir.c_str(), &si, &pi)) return nullptr;
    CloseHandle(pi.hThread);
    return pi.hProcess;
}
static bool start(const wstr& extra = L"") {
    wstr cmd = L"\"" + g_exe + L"\" --dir \"" + g_game + L".\" --docs \"" + g_docs + L".\" " + extra;
    STARTUPINFOW si = { sizeof(si) }; PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(g_exe.c_str(), &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, g_dir.c_str(), &si, &pi)) return false;
    CloseHandle(pi.hThread);
    if (g_proc) CloseHandle(g_proc);
    g_proc = pi.hProcess; g_pid = pi.dwProcessId;
    return true;
}
// Closes the app; answers "save your changes?" with No.
static bool close_app(HWND main) {
    PostMessageW(main, WM_CLOSE, 0, 0);
    for (int t = 0; t < 15000; t += 200) {
        if (WaitForSingleObject(g_proc, 200) == WAIT_OBJECT_0) return true;
        Find f = { g_pid, L"TDialog", nullptr }; EnumWindows(find_top_cb, (LPARAM)&f);
        if (f.out) PostMessageW(f.out, WM_COMMAND, IDNO, 0);
    }
    TerminateProcess(g_proc, 1);
    return false;
}

// Runs a command-line copy to its end (true = exit code 0).
static bool run_cli(const wstr& args) {
    HANDLE p = start_other(args);
    if (!p) return false;
    DWORD rc = 1;
    if (WaitForSingleObject(p, 60000) == WAIT_OBJECT_0) GetExitCodeProcess(p, &rc); else TerminateProcess(p, 1);
    CloseHandle(p);
    return rc == 0;
}
// The app's dialog whose text holds 'needle' (empty = any dialog), or null after the timeout.
static HWND wait_dialog(const wchar_t* needle, int timeout_ms, wstr* text = nullptr) {
    for (int t = 0; t < timeout_ms; t += 250) {
        Find f = { g_pid, L"TDialog", nullptr }; EnumWindows(find_top_cb, (LPARAM)&f);
        if (f.out) {
            wstr d = dialog_text(f.out);
            if (!*needle || d.find(needle) != wstr::npos) { if (text) *text = d; return f.out; }
        }
        Sleep(250);
    }
    return nullptr;
}

// ---- size oracle: Text size 100% = the design (960 x 620 DU) at the Windows scale; never past the work area
static int sys_dpi() { HDC dc = GetDC(nullptr); int d = GetDeviceCaps(dc, LOGPIXELSY); ReleaseDC(nullptr, dc); return d; }
static SIZE expected_client(HWND main, int pct) {
    RECT wr, cr; GetWindowRect(main, &wr); GetClientRect(main, &cr);
    int fw = (wr.right - wr.left) - cr.right, fh = (wr.bottom - wr.top) - cr.bottom;
    MONITORINFO mi = { sizeof(mi) }; GetMonitorInfoW(MonitorFromWindow(main, MONITOR_DEFAULTTONEAREST), &mi);
    int aw = mi.rcWork.right - mi.rcWork.left, ah = mi.rcWork.bottom - mi.rcWork.top;
    int d = sys_dpi() * pct / 100, cw = MulDiv(960, d, 96);
    if (cw + fw > aw) { cw = aw - fw; d = MulDiv(cw, 96, 960); }
    int ch = MulDiv(620, d, 96);
    if (ch + fh > ah) ch = ah - fh;
    return { cw, ch };
}
static void check_default_size(HWND main, int pct, const char* name) {
    pump(500);
    RECT c; GetClientRect(main, &c);
    SIZE e = expected_client(main, pct);
    check(abs(c.right - e.cx) <= 2 && abs(c.bottom - e.cy) <= 2, name, fmt(L"client %dx%d, expected %dx%d", c.right, c.bottom, e.cx, e.cy));
    RECT w; GetWindowRect(main, &w);
    MONITORINFO mi = { sizeof(mi) }; GetMonitorInfoW(MonitorFromWindow(main, MONITOR_DEFAULTTONEAREST), &mi);
    check(w.left >= mi.rcWork.left && w.top >= mi.rcWork.top && w.right <= mi.rcWork.right && w.bottom <= mi.rcWork.bottom,
          (std::string(name) + ": inside the work area").c_str());
}

// The footer on the Setup tab: Check for updates (or "Update to X"), the status line, Apply and Apply and play.
static HWND update_button(HWND main) {
    for (HWND c : children(main, false)) { wstr t = get_text(c); if (class_of(c) == L"Button" && (t == L"Check for updates" || t.rfind(L"Update to ", 0) == 0)) return c; }
    return nullptr;
}
static std::vector<RECT> footer(HWND main) {                                  // where each child of the window sits
    std::vector<RECT> v;
    for (HWND c : children(main, true)) if (GetParent(c) == main) { RECT r; GetWindowRect(c, &r); MapWindowPoints(nullptr, main, (POINT*)&r, 2); v.push_back(r); }
    return v;
}
static void check_update_button(HWND main, const wchar_t* text, const std::string& when) {   // shown whole, on top of nothing
    HWND b = update_button(main);
    wstr is = b ? get_text(b) : wstr(L"none");
    check(b && IsWindowVisible(b) && is == text, ("the update button reads right, " + when).c_str(), is);
    if (!b) return;
    RECT r, m, x; GetWindowRect(b, &r); MapWindowPoints(nullptr, main, (POINT*)&r, 2); GetClientRect(main, &m);
    HDC dc = GetDC(b); HGDIOBJ of = SelectObject(dc, (HFONT)SendMessageW(b, WM_GETFONT, 0, 0)); SIZE sz;
    GetTextExtentPoint32W(dc, is.c_str(), (int)is.size(), &sz); SelectObject(dc, of); ReleaseDC(b, dc);
    bool clear = r.left >= 0 && r.right <= m.right && r.bottom <= m.bottom;
    for (HWND c : children(main, true)) if (c != b && GetParent(c) == main) {
        RECT o; GetWindowRect(c, &o); MapWindowPoints(nullptr, main, (POINT*)&o, 2);
        if (IntersectRect(&x, &r, &o)) clear = false;
    }
    check(clear && sz.cx + 8 <= r.right - r.left && sz.cy <= r.bottom - r.top, ("the update button fits and covers nothing, " + when).c_str(),
          fmt(L"text %d x %d, button %d,%d-%d,%d", sz.cx, sz.cy, r.left, r.top, r.right, r.bottom));
}
static HWND shown_page(HWND main) {
    for (HWND c : children(main, true)) if (class_of(c) == L"MateriaPage") return c;
    return nullptr;
}
enum { TAB_SETUP, TAB_MODS, TAB_SETTINGS, TAB_TOOLS, TAB_OPTIONS, TAB_ABOUT };
static void select_tab(HWND main, int i) {
    HWND tab = child_by_class(main, L"MateriaNav");
    DWORD_PTR r; SendMessageTimeoutW(tab, TCM_SETCURFOCUS, i, 0, SMTO_ABORTIFHUNG, 5000, &r);
    pump(300);
}
static const UINT SEG_PICK = WM_APP + 41;
// The Settings tab's sub-page k (Display, Image, Quality, Performance, Fixes), through the shown page's switch.
static void select_sub(HWND main, int k) {
    select_tab(main, TAB_SETTINGS);
    HWND pg = shown_page(main), seg = pg ? child_by_class(pg, L"MateriaSeg") : nullptr;
    DWORD_PTR r; if (seg) SendMessageTimeoutW(seg, SEG_PICK, k, 0, SMTO_ABORTIFHUNG, 5000, &r);
    pump(300);
}
static void wheel(HWND main, int notches) {
    for (int i = 0; i < (notches < 0 ? -notches : notches); ++i) {
        DWORD_PTR r; SendMessageTimeoutW(main, WM_MOUSEWHEEL, MAKEWPARAM(0, notches < 0 ? -WHEEL_DELTA : WHEEL_DELTA), 0, SMTO_ABORTIFHUNG, 5000, &r);
    }
    pump(200);
}
// Every visible control on the shown page: inside the page horizontally, not overlapping another, and reachable by
// scrolling (after scrolling to the end nothing is below the page).
static void check_page(HWND main, const std::string& nm) {
    HWND pg = shown_page(main);
    if (!pg) { check(false, (nm + " shows a page").c_str()); return; }
    RECT pr; GetClientRect(pg, &pr);
    wstr out, over;
    std::vector<RECT> rs; std::vector<HWND> hs;
    for (HWND c : children(pg, true)) {
        RECT r; GetWindowRect(c, &r); MapWindowPoints(nullptr, pg, (POINT*)&r, 2);
        if (r.left < -1 || r.right > pr.right + 1) out += get_text(c) + fmt(L"[%d..%d of %d] ", r.left, r.right, pr.right);
        for (size_t k = 0; k < rs.size(); ++k) {
            RECT x; if (IntersectRect(&x, &r, &rs[k]) && x.right - x.left > 2 && x.bottom - x.top > 2)
                over += L"'" + get_text(c) + L"' x '" + get_text(hs[k]) + L"' ";
        }
        rs.push_back(r); hs.push_back(c);
    }
    check(out.empty(), (nm + ": controls inside the window").c_str(), out);
    check(over.empty(), (nm + ": no overlapping controls").c_str(), over);
    wheel(main, -40);
    int bottom = 0; wstr low;
    for (HWND c : children(pg, true)) {
        RECT r; GetWindowRect(c, &r); MapWindowPoints(nullptr, pg, (POINT*)&r, 2);
        if (r.bottom > bottom) { bottom = r.bottom; low = get_text(c); }
    }
    check(bottom <= pr.bottom + 1, (nm + ": nothing cut off at the bottom").c_str(), fmt(L"'%ls' ends at %d, page %d", low.c_str(), bottom, pr.bottom));
    wheel(main, 40);
}
// No text under 10 px at the Windows scale (the app's own font floor) on any control of the main window.
static void check_fonts(HWND main, const char* name) {
    int floor_px = MulDiv(10, sys_dpi(), 96); wstr bad;
    for (HWND c : children(main, true)) {
        HFONT f = (HFONT)SendMessageW(c, WM_GETFONT, 0, 0); LOGFONTW lf;
        if (!f || !GetObjectW(f, sizeof(lf), &lf)) continue;
        int px = lf.lfHeight < 0 ? -lf.lfHeight : lf.lfHeight;
        if (px < floor_px - 1) bad += fmt(L"%ls (%d px) ", get_text(c).substr(0, 20).c_str(), px);
    }
    check(bad.empty(), name, bad);
}
static void check_tabs(HWND main, const char* tag) {
    HWND tab = child_by_class(main, L"MateriaNav");
    int n = (int)SendMessageW(tab, TCM_GETITEMCOUNT, 0, 0);
    check(n == 6, (std::string(tag) + ": 6 tabs").c_str(), fmt(L"%d", n));
    for (int i = 0; i < n; ++i) {
        if (i == TAB_SETTINGS) {
            for (int k = 0; k < 5; ++k) { select_sub(main, k); check_page(main, std::string(tag) + ": Settings page " + std::to_string(k)); }
            select_sub(main, 0);
            continue;
        }
        select_tab(main, i);
        check_page(main, std::string(tag) + ": tab " + std::to_string(i));
    }
    select_tab(main, 0);
}
static int lum(COLORREF c) { return (GetRValue(c) * 3 + GetGValue(c) * 6 + GetBValue(c)) / 10; }
static COLORREF page_pixel(HWND main) {
    HWND pg = shown_page(main); POINT p = { 3, 3 }; ClientToScreen(pg, &p);
    HDC dc = GetDC(nullptr); COLORREF c = GetPixel(dc, p.x, p.y); ReleaseDC(nullptr, dc);
    return c;
}
// Where text starts along a band of the screen: x of each run of text pixels after a gap wider than 'gap' (a column).
static std::vector<int> text_starts(HDC dc, int x0, int x1, int y0, int y1, int gap) {
    COLORREF bg = GetPixel(dc, x0 + 1, (y0 + y1) / 2);              // text starts further in
    std::vector<int> starts; int last = -100000;
    for (int x = x0; x < x1; ++x) {
        bool ink = false;
        for (int y = y0; y < y1 && !ink; ++y) { COLORREF c = GetPixel(dc, x, y); ink = abs(lum(c) - lum(bg)) > 40; }
        if (!ink) continue;
        if (x - last > gap) starts.push_back(x);
        last = x;
    }
    return starts;
}
struct Tips { DWORD pid; std::vector<HWND> v; };
static BOOL CALLBACK tips_cb(HWND h, LPARAM l) {
    Tips* t = (Tips*)l; DWORD pid = 0; GetWindowThreadProcessId(h, &pid);
    if (pid == t->pid && class_of(h) == TOOLTIPS_CLASSW) t->v.push_back(h);
    return TRUE;
}

int wmain(int argc, wchar_t** argv) {
    if (argc < 5) { printf("usage: materia_ui_test.exe <Materia.exe> <game folder> <docs folder> <version> [shots]\n"); return 2; }
    SetProcessDPIAware();
    g_exe = argv[1]; g_game = argv[2]; g_docs = argv[3]; g_version = argv[4]; g_shots = argc > 5 && !wcscmp(argv[5], L"shots");
    if (g_game.back() != L'\\') g_game += L'\\';
    if (g_docs.back() != L'\\') g_docs += L'\\';
    g_dir = g_exe.substr(0, g_exe.find_last_of(L'\\') + 1);
    printf("screen dpi %d\n", sys_dpi());
    wstr links = g_dir + L"links.txt";                                // web links go here instead of the browser
    SetEnvironmentVariableW(L"MATERIA_TEST_LINKS", links.c_str());
    SetEnvironmentVariableW(L"MATERIA_TEST_NO_AUTO_CHECK", L"1");      // one part below turns the check at startup on
    SetEnvironmentVariableW(L"MATERIA_TEST_ADD", L"1");                // downloads sent to the window count as dropped

    // ---- first run: one "Set up Materia" screen, answered like a new user who keeps everything in the folder
    check(start(), "starts");
    HWND td = find_top(L"TDialog");
    wstr t = td ? dialog_text(td) : wstr();
    check(t.find(L"Set up Materia") != wstr::npos && t.find(L"Settings copy:") != wstr::npos && t.find(L"Mod downloads:") != wstr::npos &&
          t.find(L"DLSS files:") != wstr::npos, "first run asks settings copy, Mods and DLSS folders on one screen", t);
    check(t.find(L"(x) No copy") != wstr::npos && t.find(L"(x) Materia's own Mods folder") != wstr::npos &&
          t.find(L"(x) In my Mods folder, or none") != wstr::npos, "first run defaults keep everything in the folder", t);
    check(t.find(L"C:\\") == wstr::npos && t.find(L"AppData\\Roaming\\Materia Settings") != wstr::npos, "settings copy path is short", t);
    shot("first-run");
    if (td) PostMessageW(td, WM_COMMAND, 500, 0);                     // pick AppData: selects it, dialog stays open
    pump(500);
    t = td ? dialog_text(td) : wstr();
    check(IsWindow(td) && t.find(L"(x) In AppData") != wstr::npos && t.find(L"(x) No copy") == wstr::npos, "an option selects within its group", t);
    if (td) PostMessageW(td, WM_COMMAND, 502, 0);                     // back to No copy
    pump(500);
    check(td && dialog_text(td).find(L"(x) No copy") != wstr::npos, "selection can change back");
    if (td) PostMessageW(td, WM_COMMAND, IDOK, 0);                    // Continue
    HWND main = find_top(L"Materia", 30000);
    check(main != nullptr, "main window opens");
    if (!main) return g_fail + 1;
    pump(1000);
    wstr ini = read_file(g_dir + L"Data\\Materia.ini");
    check(ini.find(L"Settings=Portable") != wstr::npos, "first-run answer saved in Data\\Materia.ini", ini);
    check(ini.find(L"Copy=") == wstr::npos && ini.find(L"DLSS=") == wstr::npos, "first-run defaults: no copy, no DLSS folder", ini);
    check(!exists(g_dir + L"Materia.ini"), "nothing written beside the exe");
    check(get_text(main) == L"Materia " + g_version, "title shows the version", get_text(main));
    check_default_size(main, 100, "opens at the default size (100%)");
    check_update_button(main, L"Check for updates", "without an update");
    const std::vector<RECT> footer_before = footer(main);
    {   // a second copy only brings this one to the front
        HANDLE p2 = start_other(L"");
        bool gone = p2 && WaitForSingleObject(p2, 20000) == WAIT_OBJECT_0;
        if (p2 && !gone) TerminateProcess(p2, 1);
        if (p2) CloseHandle(p2);
        check(gone && IsWindow(main), "a second copy doesn't open a second window");
    }
    {   // dark by default: the tooltips use the app's dark palette
        Tips tp = { g_pid, {} }; EnumWindows(tips_cb, (LPARAM)&tp);
        bool dark = false; for (HWND h : tp.v) if (SendMessageW(h, TTM_GETTIPBKCOLOR, 0, 0) == RGB(40, 44, 52)) dark = true;
        check(dark, "tooltips are dark", fmt(L"%d tooltips", (int)tp.v.size()));
        check(lum(page_pixel(main)) < 80, "page is dark by default", fmt(L"%06x", page_pixel(main)));
    }
    shot("setup-100");
    {   // the Mods tab has a Refresh button, and pressing it leaves the window responsive
        select_tab(main, TAB_MODS);
        HWND pg = shown_page(main), rb = pg ? child_by_text(pg, L"Refresh") : nullptr;
        check(rb != nullptr, "Mods tab has a Refresh button");
        if (rb) { SendMessageW(pg, WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(rb), BN_CLICKED), (LPARAM)rb); pump(300); }
        DWORD_PTR q = 0;
        check(SendMessageTimeoutW(main, WM_NULL, 0, 0, SMTO_ABORTIFHUNG, 5000, &q) != 0, "Refresh leaves the window responsive");
        HWND lv = nullptr; for (HWND c : children(pg, false)) if (class_of(c) == L"SysListView32") lv = c;
        HWND hd = lv ? (HWND)SendMessageW(lv, LVM_GETHEADER, 0, 0) : nullptr;
        check(hd != nullptr, "Mods tab has the mods list");
        {   // the buttons in the order a user needs them: get it, install it, enable it; then Open folder and Quick setup
            const wchar_t* names[] = { L"Download", L"Install", L"Enable", L"Open folder", L"Quick setup" };
            int last = -100000; bool order = true; wstr got;
            for (const wchar_t* n : names) {
                HWND b = child_by_text(pg, n);
                if (!b && !wcscmp(n, L"Enable")) b = child_by_text(pg, L"Disable");
                RECT r = {}; if (b) GetWindowRect(b, &r);
                if (!b || r.left <= last) order = false; else last = r.left;
                got += wstr(n) + (b ? L" found; " : L" missing; ");
            }
            check(order, "Mods tab buttons: Download, Install, Enable, Open folder, Quick setup, left to right", got);
        }
        if (hd) {   // each column's name starts where its cells' text starts (the names sat further right)
            RECT hr; GetWindowRect(hd, &hr);
            RECT lc; GetClientRect(lv, &lc); POINT br = { lc.right, 0 }; ClientToScreen(lv, &br);
            if (br.x < hr.right) hr.right = br.x;                    // not over the scrollbar
            HDC dc = GetDC(nullptr);
            hr.right -= 6 * GetDeviceCaps(dc, LOGPIXELSX) / 96;        // nor its edge
            int dpi = GetDeviceCaps(dc, LOGPIXELSX), h = hr.bottom - hr.top, gap = 12 * dpi / 96, tol = 2 * dpi / 96;
            std::vector<int> names;                                    // per column, inside its dividers
            for (int c = 0, x0 = hr.left; c < 5; ++c) {
                int w = (int)SendMessageW(lv, LVM_GETCOLUMNWIDTH, c, 0), x1 = std::min((int)hr.right, x0 + w - 3);
                std::vector<int> t = x0 + 2 < x1 ? text_starts(dc, x0 + 2, x1, hr.top + 2, hr.bottom - 2, gap) : std::vector<int>();
                if (!t.empty()) names.push_back(t[0]);
                x0 += w;
            }
            std::vector<int> cells = text_starts(dc, hr.left, hr.right, hr.bottom + 2, hr.bottom + 3 * h, gap);   // a group heading and its first mods
            ReleaseDC(nullptr, dc);
            int off = 0; wstr d;
            for (int x : names) {
                int best = 100000; for (int c : cells) if (abs(c - x) < abs(best)) best = c - x;
                if (abs(best) > tol) ++off;
                d += fmt(L"%d ", best);
            }
            check(names.size() >= 5 && off == 0, "column names line up with their cells", fmt(L"%d names, offsets ", (int)names.size()) + d);
        }
        if (hd) {   // column dividers show (they were invisible until hovered); a double-click on one fits its column
            RECT hr; GetWindowRect(hd, &hr);
            HDC dc = GetDC(nullptr); int dpi = GetDeviceCaps(dc, LOGPIXELSX);
            int w0 = (int)SendMessageW(lv, LVM_GETCOLUMNWIDTH, 0, 0), y = (hr.top + hr.bottom) / 2;
            COLORREF line = GetPixel(dc, hr.left + w0 - 1, y), field = GetPixel(dc, hr.left + w0 - 1 - 4 * dpi / 96, y);
            ReleaseDC(nullptr, dc);
            check(line != field, "column dividers are drawn", fmt(L"line %06X, field %06X", (unsigned)line, (unsigned)field));
            auto width = [&](int c) { return (int)SendMessageW(lv, LVM_GETCOLUMNWIDTH, c, 0); };
            auto fit = [&](int c) {                                       // double-click on the divider after column c
                int x = -1; for (int k = 0; k <= c; ++k) x += width(k);
                PostMessageW(hd, WM_LBUTTONDBLCLK, MK_LBUTTON, MAKELPARAM(x, (hr.bottom - hr.top) / 2)); pump(400);
                return width(c);
            };
            int w2 = width(2), cut = 0; wstr d;
            for (int c : { 0, 2, 4 }) {                                   // these opened too narrow for their texts
                int was = width(c), need = fit(c); if (need > was + 1) ++cut;
                d += fmt(L"%d: %d of %d; ", c, was, need);
            }
            check(cut == 0, "Mod, Needed and Status open wide enough for their texts", d);
            { int was = width(1), need = fit(1); check(need <= was + 1, "What it does fits its column", fmt(L"%d of %d", was, need)); }
            check(hr.bottom - hr.top >= 30 * dpi / 96, "the row of column names isn't squeezed", fmt(L"%d px", (int)(hr.bottom - hr.top)));
            SendMessageW(lv, LVM_SETCOLUMNWIDTH, 2, 50 * dpi / 96); pump(300);   // dragged small, then double-clicked
            int small = width(2), fitted = fit(2);
            RECT wr; GetWindowRect(main, &wr);
            SetWindowPos(main, nullptr, 0, 0, wr.right - wr.left + 40 * dpi / 96, wr.bottom - wr.top, SWP_NOMOVE | SWP_NOZORDER); pump(500);
            SetWindowPos(main, nullptr, 0, 0, wr.right - wr.left, wr.bottom - wr.top, SWP_NOMOVE | SWP_NOZORDER); pump(500);
            int kept = width(2);                                          // wider and back: still fitted, not automatic
            check(small < fitted && fitted <= w2 && kept == fitted, "double-click on a divider fits the column, and a resize keeps it",
                  fmt(L"opened %d, dragged %d, fitted %d, after resize %d", w2, small, fitted, kept));
        }
        select_tab(main, TAB_SETUP);
    }
    {   // a setting not used in this graphics mode is dimmed, but its label stays enabled (a disabled static is blurry)
        int off = 0, off_enabled = 0;
        for (HWND pg : children(main, false)) for (HWND c : children(pg, false))
            if (class_of(c) == L"Static" && GetPropW(c, L"MateriaOff")) { ++off; if (IsWindowEnabled(c)) ++off_enabled; }
        check(off > 0 && off == off_enabled, "dimmed setting labels stay enabled", fmt(L"%d dimmed, %d enabled", off, off_enabled));
    }
    {   // hovering the tab strip repaints it only when the hovered tab changes (it repainted on every move: flicker)
        HWND nav = child_by_class(main, L"MateriaNav");
        RECT r; GetClientRect(nav, &r);
        auto move = [&](int x) { DWORD_PTR q; SendMessageTimeoutW(nav, WM_MOUSEMOVE, 0, MAKELPARAM(x, r.bottom / 2), SMTO_ABORTIFHUNG, 5000, &q); };
        auto paints = [&] { DWORD_PTR q = 0; SendMessageTimeoutW(nav, WM_APP + 42, 0, 0, SMTO_ABORTIFHUNG, 5000, &q); return (long)q; };
        int x0 = r.bottom * 3 / 4;                                       // inside the first tab (Setup)
        move(x0); pump(400);
        long a = paints();
        for (int k = 1; k <= 5; ++k) { move(x0 + k); pump(60); }
        pump(400);
        long b = paints();
        check(a > 0 && b == a, "hovering within a tab doesn't repaint the tab strip", fmt(L"%ld -> %ld paints", a, b));
        move(r.right - 4); pump(400);                                    // past the last tab: the hover goes away, one repaint
        check(paints() > b, "a hover change repaints the tab strip");
    }
    {   // the graphics-mode rows are one radio group: a click selects that row and clears the old one
        select_tab(main, TAB_SETUP);
        HWND pg = shown_page(main), was = nullptr, other = nullptr;
        for (const wchar_t* t : { L"DX11 + Luma", L"DX12 + Luma (experimental)", L"DX12 + Async Shader Compile", L"DX12, no mods", L"Game default" }) {
            HWND r = child_by_text(pg, t);
            if (r && GetPropW(r, L"MateriaSel")) was = r; else if (r && !other) other = r;
        }
        DWORD_PTR q;
        if (other) SendMessageTimeoutW(other, BM_CLICK, 0, 0, SMTO_ABORTIFHUNG, 5000, &q);
        pump(300);
        check(other && GetPropW(other, L"MateriaSel") && (!was || !GetPropW(was, L"MateriaSel")), "clicking a graphics mode selects only that row");
        int stops = 0;
        for (HWND c : children(pg, true)) if ((GetWindowLongW(c, GWL_STYLE) & WS_TABSTOP) && GetPropW(c, L"MateriaKind") &&
                                             (int)(INT_PTR)GetPropW(c, L"MateriaKind") == (int)(INT_PTR)GetPropW(other, L"MateriaKind")) ++stops;
        check(stops == 1, "the graphics modes are one Tab stop", fmt(L"%d", stops));
        check(child_by_text(pg, L"DX12 + Luma (experimental)") != nullptr, "Luma on DX12 is a graphics mode of its own");
        if (was) SendMessageTimeoutW(was, BM_CLICK, 0, 0, SMTO_ABORTIFHUNG, 5000, &q);
        pump(300);
    }
    {   // every Settings sub-page's switch shows the page that is open (each page has its own switch)
        select_sub(main, 1); select_sub(main, 0);                       // Display -> Image -> Display
        HWND seg = child_by_class(shown_page(main), L"MateriaSeg");
        check(seg && get_text(seg) == L"Display", "the sub-page switch shows the open page", seg ? get_text(seg) : wstr(L"no switch"));
    }
    check_tabs(main, "100%");

    // ---- Text size: a slider with 5 stops (100% in the middle); each opens at its default size (and fits at the smallest window), saved in the
    // game's ff7r_loader.ini
    select_tab(main, TAB_OPTIONS);
    HWND pg = shown_page(main), seg = nullptr, theme = nullptr;
    for (HWND c : children(pg, false)) if (class_of(c) == L"MateriaSeg") theme = c; else if (class_of(c) == L"MateriaSlider") seg = c;
    check(seg != nullptr, "Options has a Text size slider");
    check(seg && get_text(seg) == L"100%", "the Text size slider starts at 100%", seg ? get_text(seg) : wstr());
    const int sizes[5] = { 70, 85, 100, 125, 150 };
    for (int i = 0; i < 5 && seg; ++i) {
        select_tab(main, TAB_OPTIONS);
        DWORD_PTR r; SendMessageTimeoutW(seg, WM_APP + 41, i, 0, SMTO_ABORTIFHUNG, 10000, &r);
        pump(600);
        std::string nm = std::to_string(sizes[i]) + "%";
        check(get_text(seg) == fmt(L"%d%%", sizes[i]), ("Text size shows " + nm).c_str(), get_text(seg));
        check(read_file(g_game + L"ff7r_loader.ini").find(fmt(L"TextSize=%d", sizes[i])) != wstr::npos, ("Text size " + nm + " saved").c_str());
        check_default_size(main, sizes[i], ("resized to the default size at " + nm).c_str());
        check_fonts(main, (nm + ": no text under 10 px").c_str());
        check_tabs(main, nm.c_str());
        if (sizes[i] == 70 || sizes[i] == 150) {
            // the smallest window the app allows still fits, with no text under 10 px
            RECT w; GetWindowRect(main, &w);
            SetWindowPos(main, nullptr, w.left, w.top, 200, 200, SWP_NOZORDER | SWP_NOACTIVATE); pump(800);
            RECT c; GetClientRect(main, &c);
            check(c.right > 100 && c.right <= expected_client(main, sizes[i]).cx, (nm + ": the window has a smallest size").c_str(), fmt(L"client %dx%d", c.right, c.bottom));
            check_fonts(main, (nm + " smallest window: no text under 10 px").c_str());
            check_tabs(main, (nm + " smallest window").c_str());
            if (g_shots) { select_tab(main, TAB_SETUP); shot(("setup-min-" + std::to_string(sizes[i])).c_str()); select_sub(main, 0); shot(("display-min-" + std::to_string(sizes[i])).c_str()); }
            SIZE e = expected_client(main, sizes[i]); RECT cr; GetClientRect(main, &cr); RECT wr; GetWindowRect(main, &wr);
            SetWindowPos(main, nullptr, wr.left, wr.top, (wr.right - wr.left) + e.cx - cr.right, (wr.bottom - wr.top) + e.cy - cr.bottom, SWP_NOZORDER | SWP_NOACTIVATE); pump(800);
        }
        if (sizes[i] == 70 || sizes[i] == 150) {
            select_tab(main, TAB_SETUP); shot(("setup-" + std::to_string(sizes[i])).c_str()); select_sub(main, 0); shot(("display-" + std::to_string(sizes[i])).c_str());
            select_tab(main, TAB_MODS); shot(("mods-" + std::to_string(sizes[i])).c_str());
            select_tab(main, TAB_OPTIONS); shot(("options-" + std::to_string(sizes[i])).c_str());
        }
    }
    if (seg) {   // the track is a plain line: nothing but the thumb stands out above it
        DWORD_PTR r; SendMessageTimeoutW(seg, WM_APP + 41, 2, 0, SMTO_ABORTIFHUNG, 10000, &r); pump(800);
        select_tab(main, TAB_OPTIONS); pump(400);
        RECT sr; GetWindowRect(seg, &sr); HDC dc = GetDC(nullptr); int dpi = GetDeviceCaps(dc, LOGPIXELSX), y = (sr.top + sr.bottom) / 2 - 3 * dpi / 96;
        std::vector<int> runs = text_starts(dc, sr.left, sr.right, y, y + 1, 12 * dpi / 96);
        ReleaseDC(nullptr, dc);
        check(!runs.empty() && runs.size() <= 2, "the Text size track has no marks", fmt(L"%d marks (thumb and value: 2)", (int)runs.size()));
    }
    if (seg) {   // keyboard and mouse: Left/Right/Home/End step the stops; a click or a drag picks the nearest stop
        select_tab(main, TAB_OPTIONS);
        auto key = [&](WPARAM k) { DWORD_PTR r; SendMessageTimeoutW(seg, WM_KEYDOWN, k, 0, SMTO_ABORTIFHUNG, 10000, &r); pump(500); };
        key(VK_HOME); check(get_text(seg) == L"70%", "Home picks the first stop", get_text(seg));
        key(VK_LEFT); check(get_text(seg) == L"70%", "Left stops at the first stop", get_text(seg));
        key(VK_RIGHT); check(get_text(seg) == L"85%", "Right picks the next stop", get_text(seg));
        key(VK_END); check(get_text(seg) == L"150%", "End picks the last stop", get_text(seg));
        key(VK_RIGHT); check(get_text(seg) == L"150%", "Right stops at the last stop", get_text(seg));
        // Positions are in permille of the slider's width: picking a size resizes the window, and the slider with it.
        auto mouse = [&](int from, bool drag_to_other, int to) {
            RECT sc; GetClientRect(seg, &sc);
            int x = sc.right * from / 1000, x2 = sc.right * to / 1000, y = sc.bottom / 2;
            DWORD_PTR r; SendMessageTimeoutW(seg, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(x, y), SMTO_ABORTIFHUNG, 10000, &r);
            if (drag_to_other) SendMessageTimeoutW(seg, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(x2, y), SMTO_ABORTIFHUNG, 10000, &r);
            SendMessageTimeoutW(seg, WM_LBUTTONUP, 0, MAKELPARAM(drag_to_other ? x2 : x, y), SMTO_ABORTIFHUNG, 10000, &r);
            pump(600);
        };
        mouse(0, false, 0); check(get_text(seg) == L"70%", "clicking the left end picks the first stop", get_text(seg));
        mouse(995, false, 0); check(get_text(seg) == L"150%", "clicking past the right end picks the last stop", get_text(seg));
        mouse(995, true, 0); check(get_text(seg) == L"70%", "dragging the thumb picks the stop it is released on", get_text(seg));
        // clicking further right never picks a smaller stop, and the right-hand stops are reachable
        int prev = 0;
        for (int f = 0; f <= 1000; f += 50) {
            mouse(f, false, 0); int v = _wtoi(get_text(seg).c_str());
            int idx = 0; for (int i = 0; i < 5; ++i) if (sizes[i] == v) idx = i;
            if (idx < prev) { check(false, "clicking further right never picks a smaller stop", fmt(L"at %d permille picked %d%%", f, v)); break; }
            prev = idx;
        }
        check(prev == 4, "clicks along the track reach the last stop", fmt(L"last stop index %d", prev));
        DWORD_PTR r; SendMessageTimeoutW(seg, WM_APP + 41, 2, 0, SMTO_ABORTIFHUNG, 10000, &r); pump(600);
    }
    check_default_size(main, 100, "back to the default size at 100%");

    // ---- width scaling: a wider window makes the controls larger, in proportion
    HWND apply = apply_button(main);
    pump(1000);
    RECT a0, c0; GetWindowRect(apply, &a0); GetClientRect(main, &c0);
    RECT w0; GetWindowRect(main, &w0);
    MONITORINFO mi = { sizeof(mi) }; GetMonitorInfoW(MonitorFromWindow(main, MONITOR_DEFAULTTONEAREST), &mi);
    int grow = (mi.rcWork.right - w0.right) + (w0.left - mi.rcWork.left) > c0.right / 4 ? c0.right / 4 : -c0.right / 5;
    SetWindowPos(main, nullptr, mi.rcWork.left, w0.top, (w0.right - w0.left) + grow, w0.bottom - w0.top, SWP_NOZORDER);
    pump(1500);
    RECT a1, c1; GetWindowRect(apply, &a1); GetClientRect(main, &c1);
    double want = (double)c1.right / c0.right, got = (double)(a1.right - a1.left) / (a0.right - a0.left);
    check(got > want * 0.95 && got < want * 1.05, "controls scale with the window width",
          fmt(L"width x%.2f, Apply x%.2f (client %d -> %d, window %d..%d, grow %d)", want, got, c0.right, c1.right, w0.left, w0.right, grow));
    shot("setup-wider");

    // ---- Light, then Dark again
    select_tab(main, TAB_OPTIONS); pg = shown_page(main);
    check(theme != nullptr && get_text(theme) == L"Dark", "Options has the Theme choice, Dark by default", theme ? get_text(theme) : wstr());
    if (theme) {
        DWORD_PTR r;
        SendMessageTimeoutW(theme, SEG_PICK, 1, 0, SMTO_ABORTIFHUNG, 10000, &r); pump(600);
        check(lum(page_pixel(main)) > 200, "Light makes the page light", fmt(L"%06x", page_pixel(main)));
        check(read_file(g_game + L"ff7r_loader.ini").find(L"Theme=Light") != wstr::npos, "Light is saved");
        if (g_shots) {
            select_tab(main, TAB_SETUP); shot("setup-light"); select_tab(main, TAB_MODS); shot("mods-light");
            select_sub(main, 0); shot("display-light"); select_tab(main, TAB_TOOLS); shot("tools-light");
            select_tab(main, TAB_OPTIONS); shot("options-light"); select_tab(main, TAB_ABOUT); shot("about-light");
            select_tab(main, TAB_OPTIONS);
        }
        SendMessageTimeoutW(theme, SEG_PICK, 0, 0, SMTO_ABORTIFHUNG, 10000, &r); pump(600);
        check(lum(page_pixel(main)) < 80, "Dark makes the page dark", fmt(L"%06x", page_pixel(main)));
        if (g_shots) {
            select_tab(main, TAB_MODS); shot("mods-dark"); select_sub(main, 0); shot("display-dark");
            select_sub(main, 2); shot("quality-dark"); select_tab(main, TAB_TOOLS); shot("tools-dark");
            select_tab(main, TAB_OPTIONS); shot("options-dark");
        }
    }

    // ---- About tab: version, developer, links (repo, license, Ko-fi), credits; all inside the page
    select_tab(main, TAB_ABOUT); pg = shown_page(main);
    {
        wstr all; bool fits = true; HWND kofi = nullptr;
        RECT pr; GetClientRect(pg, &pr);
        for (HWND c : children(pg, true)) {
            wstr ct = get_text(c); all += ct + L"\n";
            RECT r; GetWindowRect(c, &r); MapWindowPoints(nullptr, pg, (POINT*)&r, 2);
            if (r.right > pr.right || r.bottom > pr.bottom) fits = false;
            if (ct == L"Support me on Ko-fi: ko-fi.com/eek9x") kofi = c;
        }
        check(all.find(L"Version " + g_version) != wstr::npos, "About shows the version", all);
        check(all.find(L"Developed by EeK9X") != wstr::npos, "About shows the developer", all);
        check(kofi != nullptr && class_of(kofi) == L"Button", "About shows the Ko-fi link", all);
        check(all.find(L"github.com/EeK9X/Materia") != wstr::npos, "About links the source code", all);
        HWND cr = child_by_text(pg, L"Credits"), lic = child_by_text(pg, L"License texts");
        check(cr && lic && !IsWindowVisible(lic), "the credits are closed at first", all);
        if (cr) { DWORD_PTR r; SendMessageTimeoutW(cr, BM_CLICK, 0, 0, SMTO_ABORTIFHUNG, 5000, &r); pump(300); }
        wstr names; for (HWND c : children(pg, true)) if (get_text(c).find(L"MinHook") != wstr::npos && IsWindowVisible(c)) names = get_text(c);
        check(lic && IsWindowVisible(lic) && names.find(L"ReShade") != wstr::npos && names.find(L"ProggyClean") != wstr::npos, "Credits opens: the names and the License texts link", names);
        if (lic) { DWORD_PTR r; SendMessageTimeoutW(lic, BM_CLICK, 0, 0, SMTO_ABORTIFHUNG, 5000, &r); pump(300); }
        wstr opened = read_file(links);
        check(opened.find(L"THIRD-PARTY-NOTICES.txt") != wstr::npos, "License texts opens THIRD-PARTY-NOTICES.txt", opened);
        HWND guide = child_by_text(main, L"Guide");
        for (int t : { TAB_SETUP, TAB_MODS, TAB_SETTINGS, TAB_TOOLS, TAB_OPTIONS, TAB_ABOUT }) {
            select_tab(main, t); DeleteFileW(links.c_str());
            if (guide) { DWORD_PTR r; SendMessageTimeoutW(guide, BM_CLICK, 0, 0, SMTO_ABORTIFHUNG, 5000, &r); pump(200); }
            opened = read_file(links);
            check(guide && IsWindowVisible(guide) && opened.find(L"github.com/EeK9X/Materia/blob/main/docs/GUIDE.md") != wstr::npos, ("Guide opens the guide from tab " + std::to_string(t)).c_str(), opened);
        }
        if (guide) {
            RECT g, m; GetWindowRect(guide, &g); GetClientRect(main, &m); MapWindowPoints(nullptr, main, (POINT*)&g, 2);
            HDC dc = GetDC(guide); HFONT f = (HFONT)SendMessageW(guide, WM_GETFONT, 0, 0); HGDIOBJ of = SelectObject(dc, f); SIZE sz;
            GetTextExtentPoint32W(dc, L"Guide", 5, &sz); SelectObject(dc, of); ReleaseDC(guide, dc);
            check(g.right <= m.right && sz.cx <= g.right - g.left, "the Guide link fits at the top right", fmt(L"text %d px, link %d px", sz.cx, g.right - g.left));
        }
        DeleteFileW(links.c_str()); select_tab(main, TAB_ABOUT);
        check(all.find(L"Check for updates") == wstr::npos, "About has no update button: it is on Setup", all);
        check(all.find(L"GNU GPL v3") != wstr::npos && all.find(L"rights reserved") == wstr::npos, "About shows the GPL license only", all);
        check(fits, "About fits in the window");
        if (kofi) {                                                     // the whole Ko-fi line shows (not cut off)
            HDC dc = GetDC(kofi); HFONT f = (HFONT)SendMessageW(kofi, WM_GETFONT, 0, 0); HGDIOBJ of = SelectObject(dc, f);
            SIZE sz; wstr kt = get_text(kofi); GetTextExtentPoint32W(dc, kt.c_str(), (int)kt.size(), &sz);
            SelectObject(dc, of); ReleaseDC(kofi, dc);
            RECT r; GetClientRect(kofi, &r);
            check(sz.cx <= r.right, "the Ko-fi line fits", fmt(L"text %d px, link %d px", sz.cx, r.right));
        }
        HWND fb = child_by_text(pg, L"Send feedback"), autoseg = child_by_class(pg, L"MateriaSeg");
        check(fb != nullptr, "About has Send feedback", all);
        HWND adm = child_by_text(pg, L"When Windows asks, and why");
        if (adm) PostMessageW(pg, WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(adm), BN_CLICKED), (LPARAM)adm);
        wstr why; HWND ad = adm ? wait_dialog(L"administrator rights", 10000, &why) : nullptr;
        check(ad && why.find(L"protected folder") != wstr::npos && why.find(L"DLSS indicator") != wstr::npos, "About says when Windows asks for administrator rights", why);
        shot("admin");
        if (ad) PostMessageW(ad, WM_COMMAND, IDOK, 0);
        pump(500);
        if (fb) { DWORD_PTR r; SendMessageTimeoutW(fb, BM_CLICK, 0, 0, SMTO_ABORTIFHUNG, 5000, &r); pump(500); }
        wstr url = read_file(links);
        while (!url.empty() && url.back() == L'\n') url.pop_back();
        std::string want = "https://github.com/EeK9X/Materia/issues/new?body=";
        size_t tail = url.rfind(L"Materia%20" + g_version + L"%0AWindows%20build%20");
        check(url.compare(0, want.size(), wstr(want.begin(), want.end())) == 0 && tail != wstr::npos && url.size() - tail < 60 && url.find(L'\n') == wstr::npos,
              "Send feedback opens a GitHub issue with only the two versions filled in", url);
        check(autoseg && get_text(autoseg) == L"On", "Check at startup is on by default", autoseg ? get_text(autoseg) : wstr(L"no switch"));
        shot("about");
    }
    // ---- Tools: DLSS indicator, in this game only (nothing in Windows changes) or in every game, and back to the earlier value
    {
        const wchar_t* const NGX = L"SOFTWARE\\NVIDIA Corporation\\Global\\NGXCore"; HKEY k = nullptr;
        RegCreateKeyExW(HKEY_LOCAL_MACHINE, NGX, 0, nullptr, 0, KEY_ALL_ACCESS | KEY_WOW64_64KEY, nullptr, &k, nullptr);
        auto global = [&] { DWORD v = 0, n = sizeof(v); return RegQueryValueExW(k, L"ShowDlssIndicator", nullptr, nullptr, (BYTE*)&v, &n) == ERROR_SUCCESS ? (int)v : -1; };
        auto here = [&] { return read_file(g_game + L"ff7r_loader.ini").find(L"DLSSIndicator=1") != wstr::npos; };
        RegDeleteValueW(k, L"ShowDlssIndicator");
        select_tab(main, TAB_TOOLS); pg = shown_page(main);
        HWND ind = nullptr; for (HWND c : children(pg, false)) if (get_text(c).find(L"DLSS indicator: ") == 0) ind = c;
        auto pick = [&](int id, wstr* text = nullptr) {
            if (ind) PostMessageW(pg, WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(ind), BN_CLICKED), (LPARAM)ind);
            HWND d = wait_dialog(L"Where should the DLSS indicator show?", 10000, text);
            if (d && text) shot("indicator");
            if (d) PostMessageW(d, WM_COMMAND, id, 0);
            pump(700);
            return ind ? get_text(ind) : wstr(L"no button");
        };
        wstr ask, l = pick(IDCANCEL, &ask);
        check(l == L"DLSS indicator: Off" && global() == -1 && !here(), "DLSS indicator: off at first, Cancel changes nothing", l);
        check(ask.find(L"all games") != wstr::npos && ask.find(L"admin rights") != wstr::npos && ask.find(L"Stays on after the game and Materia close") != wstr::npos,
              "DLSS indicator: 'In every game' says what it changes and that it stays on", ask);
        l = pick(100);
        check(l == L"DLSS indicator: This game" && here() && global() == -1, "DLSS indicator only in this game: nothing in Windows changes", l);
        l = pick(101);
        check(l == L"DLSS indicator: Every game" && global() == 0x400, "DLSS indicator in every game", l + fmt(L" %d", global()));
        l = pick(102);
        check(l == L"DLSS indicator: Off" && global() == -1 && !here(), "DLSS indicator off: the Windows setting is gone again, as before", l + fmt(L" %d", global()));
        DWORD one = 1; RegSetValueExW(k, L"ShowDlssIndicator", 0, REG_DWORD, (BYTE*)&one, sizeof(one));
        pick(101); l = pick(100);
        check(global() == 1 && here(), "DLSS indicator from every game to this game: the earlier Windows value is back", l + fmt(L" %d", global()));
        pick(102);
        RegDeleteValueW(k, L"ShowDlssIndicator"); RegCloseKey(k);
        for (const wchar_t* p : { L"SOFTWARE\\NVIDIA Corporation\\Global\\NGXCore", L"SOFTWARE\\NVIDIA Corporation\\Global", L"SOFTWARE\\NVIDIA Corporation" }) RegDeleteKeyExW(HKEY_LOCAL_MACHINE, p, KEY_WOW64_64KEY, 0);
    }
    // ---- Uninstall, Cancel: nothing changes
    select_tab(main, TAB_OPTIONS); pg = shown_page(main);
    HWND un = child_by_text(pg, L"Uninstall");
    check(un != nullptr, "Options has Uninstall");
    if (un) {
        PostMessageW(main, WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(un), BN_CLICKED), (LPARAM)un);
        td = find_top(L"TDialog");
        check(td != nullptr, "Uninstall asks first");
        shot("uninstall");
        if (td) PostMessageW(td, WM_CLOSE, 0, 0);
        pump(1000);
        check(exists(g_exe) && exists(g_dir + L"Data\\Materia.ini") && IsWindow(main), "Uninstall Cancel leaves everything");
    }

    // ---- a dropdown's open list: each text starts inside the row, not at its very edge
    {
        select_tab(main, TAB_SETTINGS);
        HWND cb = nullptr; for (HWND c : children(shown_page(main), true)) if (!cb && class_of(c) == L"ComboBox" && IsWindowEnabled(c)) cb = c;
        if (cb) { SendMessageW(cb, CB_SHOWDROPDOWN, TRUE, 0); pump(600); }
        HWND list = nullptr;
        for (HWND h = nullptr; (h = FindWindowExW(nullptr, h, L"ComboLBox", nullptr)) != nullptr;) { DWORD pid = 0; GetWindowThreadProcessId(h, &pid); if (pid == g_pid && IsWindowVisible(h)) list = h; }
        RECT r = {}; if (list) GetWindowRect(list, &r);
        HDC dc = GetDC(nullptr); int dpi = GetDeviceCaps(dc, LOGPIXELSX), row = cb ? (int)SendMessageW(cb, CB_GETITEMHEIGHT, 0, 0) : 1, in = 100000; wstr d;
        for (int i = 0, n = cb ? (int)SendMessageW(cb, CB_GETCOUNT, 0, 0) : 0; i < n && r.top + (i + 1) * row < r.bottom; ++i) {
            if (i == (int)SendMessageW(cb, CB_GETCURSEL, 0, 0)) continue;     // the current choice has a bar there
            std::vector<int> x = text_starts(dc, r.left + 2, r.right - 24 * dpi / 96, r.top + i * row + 6 * dpi / 96, r.top + (i + 1) * row - 4 * dpi / 96, 8 * dpi / 96);
            if (!x.empty()) { in = std::min(in, x[0] - (int)r.left); d += fmt(L"%d ", x[0] - (int)r.left); }
        }
        ReleaseDC(nullptr, dc);
        int cur = cb ? (int)SendMessageW(cb, CB_GETCURSEL, 0, 0) : -1, other = cur == 0 ? 1 : 0;
        auto at = [&](int i, int x) { HDC sc = GetDC(nullptr); COLORREF c = GetPixel(sc, r.left + 1 + x * dpi / 96, r.top + i * row + row / 2); ReleaseDC(nullptr, sc); return c; };
        bool bar = false;
        for (int x = 1; x < 10; ++x) bar = bar || at(cur, x) != at(cur, 10);
        check(list && bar && at(cur, 10) != at(other, 10), "the open dropdown marks the current choice", fmt(L"row %06X, other row %06X", (unsigned)at(cur, 10), (unsigned)at(other, 10)));
        shot("dropdown");
        check(list && in >= 10 * dpi / 96 && in < 24 * dpi / 96, "the open dropdown's texts are inset", d + fmt(L"(at %d dpi)", dpi));
        if (cb) { SendMessageW(cb, CB_SHOWDROPDOWN, FALSE, 0); pump(300); }
    }

    // ---- Install over an earlier download: asks first; Keep mine keeps it, Replace keeps only the new one (old files to the
    // Recycle Bin); the same files again are called that; a big download leaves the window responsive
    {
        wstr mods = g_dir + L"Mods\\", old = mods + L"RenoDX\\renodx-old.addon64", fresh = mods + L"RenoDX\\renodx-ff7remake.addon64";
        wstr dl = g_dir + L"dl\\renodx-ff7remake.addon64";
        CreateDirectoryW(mods.c_str(), nullptr); CreateDirectoryW((mods + L"RenoDX").c_str(), nullptr); CreateDirectoryW((g_dir + L"dl").c_str(), nullptr);
        put_file(old, "old"); put_file(dl, "reno");
        wstr list = dl; list.push_back(L'\0');
        COPYDATASTRUCT cd = { 0x4D414444, (DWORD)((list.size() + 1) * sizeof(wchar_t)), (void*)list.c_str() };   // as if dropped on the window
        auto add = [&]() { DWORD_PTR r = 0; return SendMessageTimeoutW(main, WM_COPYDATA, 0, (LPARAM)&cd, SMTO_ABORTIFHUNG, 5000, &r) && r; };
        auto tidy = [&]() { for (int t = 0; t < 10000 && exists(mods + L"_adding"); t += 100) pump(100); };
        wstr q; HWND d = add() ? wait_dialog(L"Replace RenoDX", 15000, &q) : nullptr;
        check(d && q.find(L"renodx-ff7remake.addon64") != wstr::npos && q.find(L"Recycle Bin") != wstr::npos, "Install over an earlier download asks first", q);
        shot("install-replace");
        if (d) PostMessageW(d, WM_COMMAND, IDCANCEL, 0);
        pump(500); tidy();                                                // the dialog closes, then Materia tidies up
        check(exists(old) && !exists(fresh) && !exists(mods + L"_adding"), "Keep mine keeps the earlier download as it was",
              fmt(L"old %d, new %d, _adding %d", exists(old), exists(fresh), exists(mods + L"_adding")));
        d = add() ? wait_dialog(L"Replace RenoDX", 15000) : nullptr;
        if (d) PostMessageW(d, WM_COMMAND, IDOK, 0);
        HWND next = wait_dialog(L"RenoDX is ready", 15000);               // then: put it in the game?
        shot("install-ready");
        if (next) PostMessageW(next, WM_COMMAND, IDCANCEL, 0);
        pump(1000);
        check(d && next && !exists(old) && exists(fresh) && !exists(mods + L"_adding") && !exists(mods + L"_replaced"),
              "Replace: only the new download stays, no old copy left in Mods");
        d = add() ? wait_dialog(L"You already have", 15000, &q) : nullptr;
        check(d && q.find(L"same files") != wstr::npos, "Install says when it's the version you already have", q);
        shot("install-same");
        if (d) PostMessageW(d, WM_COMMAND, IDCANCEL, 0);
        pump(300); tidy();
        HANDLE f = CreateFileW(dl.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);   // 400 MB, as big as an NVIDIA SDK gets
        if (f != INVALID_HANDLE_VALUE) { SetFilePointer(f, 400 << 20, nullptr, FILE_BEGIN); SetEndOfFile(f); CloseHandle(f); }
        ULONGLONG slowest = 0; bool busy = false, bar = false; wstr said;
        bool sent = add();
        for (int t = 0; sent && t < 60000; t += 20) {
            ULONGLONG a = GetTickCount64(); DWORD_PTR r = 0; SendMessageTimeoutW(main, WM_NULL, 0, 0, SMTO_NORMAL, 20000, &r);
            slowest = std::max(slowest, GetTickCount64() - a);
            Find top = { g_pid, L"TDialog", nullptr }; EnumWindows(find_top_cb, (LPARAM)&top); if (top.out) break;
            if (!busy) for (HWND c : children(main, false)) if (get_text(c).find(L"Opening") == 0) { busy = true; said = get_text(c); pump(120);
                RECT s; GetWindowRect(c, &s); HDC dc = GetDC(nullptr); int dpi = GetDeviceCaps(dc, LOGPIXELSX);
                for (int k = 0; k < 20 && !bar; ++k, pump(20))                // it moves: between two passes it is out of sight
                    for (int x = s.left; x < s.right && !bar; x += 4) { COLORREF p = GetPixel(dc, x, s.bottom - 1 - dpi / 96); bar = GetBValue(p) > 180 && GetRValue(p) < 120; }
                ReleaseDC(nullptr, dc); shot("install-busy"); break;
            }
            Sleep(20);
        }
        d = wait_dialog(L"Replace RenoDX", 20000);
        check(bar, "a moving bar shows while it works");
        check(busy && slowest < 400, "Install of a big download: the window stays responsive and says what it does",
              fmt(L"slowest answer %d ms, busy %d, \"%ls\"", (int)slowest, busy, said.c_str()));
        if (d) PostMessageW(d, WM_COMMAND, IDCANCEL, 0);
        pump(300); tidy();
        DeleteFileW(fresh.c_str()); DeleteFileW(dl.c_str()); RemoveDirectoryW((g_dir + L"dl").c_str());
    }

    // ---- Restart as administrator: choices not applied yet are still there, and still unsaved, in the new window
    {
        const wstr block = g_game + L"materia\\installed.txt.tmp";       // Windows says access denied at Apply's first write,
        CreateDirectoryW((g_game + L"materia").c_str(), nullptr);        // before any choice is saved
        CreateDirectoryW(block.c_str(), nullptr);
        select_sub(main, 0);
        HWND pg = shown_page(main), combo = nullptr, edit = nullptr;
        for (HWND c : children(pg, false)) {
            if (!combo && class_of(c) == L"ComboBox" && IsWindowVisible(c) && IsWindowEnabled(c) && SendMessageW(c, CB_GETCOUNT, 0, 0) > 2) combo = c;
            if (!edit && class_of(c) == L"Edit" && get_text(c).find(L'x') != wstr::npos) edit = c;
        }
        const int combo_id = combo ? GetDlgCtrlID(combo) : 0, edit_id = edit ? GetDlgCtrlID(edit) : 0;
        int want = -1;
        if (combo) {
            want = SendMessageW(combo, CB_GETCURSEL, 0, 0) == 1 ? 2 : 1;
            SendMessageW(combo, CB_SETCURSEL, want, 0);
            SendMessageW(pg, WM_COMMAND, MAKEWPARAM(combo_id, CBN_SELCHANGE), (LPARAM)combo);
        }
        if (edit) SendMessageW(edit, WM_SETTEXT, 0, (LPARAM)L"2560x1080");
        HWND apply = apply_button(main);
        if (apply) PostMessageW(main, WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(apply), BN_CLICKED), (LPARAM)apply);
        HWND ask = wait_dialog(L"Restart Materia as administrator?", 30000);
        check(combo && edit && ask != nullptr, "Apply refused by Windows offers to restart as administrator");
        const DWORD old_pid = g_pid;
        if (ask) PostMessageW(ask, WM_COMMAND, IDYES, 0);
        WaitForSingleObject(g_proc, 20000);
        HWND next = nullptr;
        for (int t = 0; t < 30000 && !next; t += 250) {
            struct Other { DWORD old; HWND out; } o = { old_pid, nullptr };
            EnumWindows([](HWND h, LPARAM l) -> BOOL {
                Other* o = (Other*)l; DWORD pid = 0; GetWindowThreadProcessId(h, &pid);
                if (pid != o->old && IsWindowVisible(h) && class_of(h) == L"Materia") { o->out = h; return FALSE; }
                return TRUE; }, (LPARAM)&o);
            next = o.out; Sleep(250);
        }
        check(next != nullptr, "the new window opens");
        if (next) {
            GetWindowThreadProcessId(next, &g_pid);
            CloseHandle(g_proc); g_proc = OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE, FALSE, g_pid);
            main = next; pump(1000);
            select_sub(main, 0); pg = shown_page(main);
            combo = GetDlgItem(pg, combo_id); edit = GetDlgItem(pg, edit_id);
            check(combo && SendMessageW(combo, CB_GETCURSEL, 0, 0) == want && edit && get_text(edit) == L"2560x1080",
                  "the new window shows the choices that weren't applied", edit ? get_text(edit) : wstr(L"no field"));
            apply = apply_button(main);
            check(apply && get_text(apply) == L"Apply \x2022", "and they still count as unsaved");
        }
        RemoveDirectoryW(block.c_str());
        close_app(main);
        check(start() && (main = find_top(L"Materia", 30000)) != nullptr, "opens with the saved settings again");
        if (!main) return g_fail + 1;
        pump(500);
    }

    // ---- Luma installed and DX11 + Luma saved from the command line, for the changed-download check after the restart
    for (const wchar_t* d : { L"Mods", L"Mods\\Luma", L"Mods\\Luma\\Luma", L"Mods\\Luma\\Luma\\Bin", L"Mods\\Luma\\Luma\\Bin\\DXC" })   // Luma 3.x layout
        CreateDirectoryW((g_dir + d).c_str(), nullptr);
    put_file(g_dir + L"Mods\\Luma\\Luma\\Bin\\DXC\\dxcompiler.dll", "DXC"); put_file(g_dir + L"Mods\\Luma\\dxgi.dll", "LUMADXGI");
    bool luma_ok = run_cli(L"--mod-install Luma --allow-unverified --stack DX11") && run_cli(L"--apply --stack DX11");
    CreateDirectoryW((g_dir + L"dlssx").c_str(), nullptr);
    run_cli(L"--dlss-dir \"" + g_dir + L"dlssx\"");                 // a DLSS folder, for its link on the Mods tab

    // ---- a dragged size is not kept
    check(close_app(main), "closes");
    {   // a Text size saved by an older version (200%) loads as 150%
        wstr ini = g_game + L"ff7r_loader.ini", body = read_file(ini); size_t p = body.find(L"TextSize=100");
        if (p != wstr::npos) { body.replace(p, 12, L"TextSize=200"); std::string nb(body.begin(), body.end()); put_file(ini, nb.c_str()); }
        check(p != wstr::npos, "an old 200% Text size is set up for the reopen");
    }
    SetEnvironmentVariableW(L"MATERIA_TEST_NO_AUTO_CHECK", nullptr);
    SetEnvironmentVariableW(L"MATERIA_TEST_AUTO_CHECK_DELAY_MS", L"300");
    wchar_t base[128] = L""; GetEnvironmentVariableW(L"MATERIA_UI_UPDATE_BASE", base, 128);
    check(start(wstr(L"--update-base ") + base), "starts again");
    main = find_top(L"Materia", 30000);
    check(main != nullptr, "opens again without questions");
    if (main) {   // ---- the check at startup: a newer Materia changes the button on Setup, nothing else
        auto newer = [&] { HWND b = update_button(main); return b && get_text(b) == L"Update to 9.9.9"; };
        for (int t = 0; t < 15000 && !newer(); t += 200) Sleep(200);
        check(newer(), "a newer version turns the button into Update to");
        shot("setup-newer");
        Find dlg = { g_pid, L"TDialog", nullptr }; EnumWindows(find_top_cb, (LPARAM)&dlg);
        check(!dlg.out && !exists(g_dir + L"Data\\update"), "the check at startup shows no dialog and downloads nothing");
        check(read_file(g_dir + L"Data\\Materia.ini").find(L"LastCheck=") != wstr::npos, "the day of the check is saved");
        // a new start the same day: no new check, but the version found is still announced
        SetEnvironmentVariableW(L"MATERIA_TEST_NO_AUTO_CHECK", L"1");
        check(close_app(main) && start() && (main = find_top(L"Materia", 30000)) != nullptr, "starts once more");
        SetEnvironmentVariableW(L"MATERIA_TEST_NO_AUTO_CHECK", nullptr);
        for (int t = 0; t < 5000 && !newer(); t += 200) Sleep(200);
        check(newer(), "the button says so again at the next start, until the update is in");
        for (int t : { TAB_MODS, TAB_SETTINGS, TAB_TOOLS, TAB_OPTIONS, TAB_ABOUT }) {
            select_tab(main, t); HWND b = update_button(main);
            check(b && !IsWindowVisible(b), ("the update button is on Setup only, not on tab " + std::to_string(t)).c_str());
        }
        HWND ap = shown_page(main), sw = child_by_class(ap, L"MateriaSeg"); wstr all;
        for (HWND c : children(ap, true)) all += get_text(c) + L"\n";
        check(all.find(L"9.9.9") == wstr::npos, "About doesn't mention the update", all);
        for (int i = 0; i < 5; ++i) {                                          // every Text size
            select_tab(main, TAB_OPTIONS); HWND ts = child_by_class(shown_page(main), L"MateriaSlider"); DWORD_PTR q;
            if (ts) { SendMessageTimeoutW(ts, WM_APP + 41, i, 0, SMTO_ABORTIFHUNG, 10000, &q); pump(800); }
            const wstr size = ts ? get_text(ts) : L"no slider"; const std::string nm = "Text size " + std::string(size.begin(), size.end());
            select_tab(main, TAB_SETUP); check_update_button(main, L"Update to 9.9.9", nm);
            shot(("setup-newer-" + std::to_string(i)).c_str());
        }
        select_tab(main, TAB_ABOUT);
        DWORD_PTR r2; if (sw) SendMessageTimeoutW(sw, SEG_PICK, 1, 0, SMTO_ABORTIFHUNG, 5000, &r2);
        check(read_file(g_dir + L"Data\\Materia.ini").find(L"AutoCheck=0") != wstr::npos, "Check at startup Off is saved");
    }
    if (main) {
        check_default_size(main, 150, "reopens at the default size, not the dragged one; an old 200% loads as 150%");
        select_tab(main, TAB_OPTIONS);
        HWND pg2 = shown_page(main), s2 = nullptr;
        for (HWND c : children(pg2, false)) if (class_of(c) == L"MateriaSlider") s2 = c;
        check(s2 && get_text(s2) == L"150%", "an old 200% Text size shows as 150%", s2 ? get_text(s2) : wstr());
        if (s2) { DWORD_PTR r2; SendMessageTimeoutW(s2, WM_APP + 41, 2, 0, SMTO_ABORTIFHUNG, 10000, &r2); pump(800); }
        check_default_size(main, 100, "back to 100% for the rest of the run");
        select_tab(main, TAB_SETUP);
        {   // the same places as before there was an update
            std::vector<RECT> now = footer(main); bool same = now.size() == footer_before.size();
            for (size_t i = 0; same && i < now.size(); ++i) same = EqualRect(&now[i], &footer_before[i]);
            check(same, "nothing moves when an update appears");
        }
        {   // ---- the DLSS folder link: change the folder or stop using it
            select_tab(main, TAB_MODS);
            HWND mp = shown_page(main), link = child_by_text(mp, L"DLSS folder");
            check(link && read_file(g_dir + L"Data\\Materia.ini").find(L"dlssx") != wstr::npos, "a DLSS folder is set for its link");
            if (link) PostMessageW(mp, WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(link), STN_CLICKED), (LPARAM)link);
            wstr q; HWND d = wait_dialog(L"DLSS folder", 10000, &q);
            check(d && q.find(L"Stop using it") != wstr::npos && q.find(L"dlssx") != wstr::npos, "the DLSS folder link offers to stop using the folder", q);
            shot("dlss-folder");
            if (d) PostMessageW(d, WM_COMMAND, 321, 0);
            auto gone = [&] { return read_file(g_dir + L"Data\\Materia.ini").find(L"dlssx") == wstr::npos; };
            for (int t = 0; t < 10000 && !gone(); t += 250) pump(250);
            check(gone(), "Stop using it forgets the DLSS folder", read_file(g_dir + L"Data\\Materia.ini"));
        }
        // ---- Apply asks before it installs a download that changed since Install; No keeps the installed file
        HWND apply = apply_button(main);
        check(luma_ok && apply != nullptr, "Luma installed for the changed-download check");
        if (luma_ok && apply) {
            wstr src = g_dir + L"Mods\\Luma\\dxgi.dll", dst = g_game + L"dxgi.dll";
            Sleep(1100); put_file(src, "CHANGEDDXGI");
            auto click_apply = [&] { PostMessageW(main, WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(apply), BN_CLICKED), (LPARAM)apply); };
            auto close_summary = [&](int ms) { wstr t; HWND d = wait_dialog(L"Saved for", ms, &t); if (d) { PostMessageW(d, WM_COMMAND, IDOK, 0); pump(600); } return t; };
            click_apply();
            wstr q;
            HWND ask = wait_dialog(L"audited list", 15000, &q);
            check(ask != nullptr && q.find(L"Luma") != wstr::npos && q.find(L"dxgi.dll") != wstr::npos, "Apply asks about a changed download", q);
            shot("apply-unverified");
            if (ask) PostMessageW(ask, WM_COMMAND, IDCANCEL, 0);
            wstr sum = close_summary(30000);
            check(read_file(dst) == L"LUMADXGI" && sum.find(L"Not updated yet (unverified files): Luma") != wstr::npos, "Not now keeps the installed file and says so", sum);
            click_apply();
            ask = wait_dialog(L"audited list", 15000);
            if (ask) PostMessageW(ask, WM_COMMAND, IDOK, 0);
            for (int t = 0; t < 30000 && read_file(dst) != L"CHANGEDDXGI"; t += 250) Sleep(250);
            check(ask != nullptr && read_file(dst) == L"CHANGEDDXGI", "Trust and use installs the new file");
            sum = close_summary(30000);                                       // (this folder always has a note to show)
            check(!sum.empty() && sum.find(L"unverified") == wstr::npos, "Nothing skipped after Yes", sum);
            click_apply();
            wstr next;
            HWND d = wait_dialog(L"", 30000, &next);                          // the first dialog to show is the summary, not the question
            check(d != nullptr && next.find(L"Saved for") != wstr::npos && next.find(L"audited list") == wstr::npos, "Not asked again once trusted", next);
            if (d) { PostMessageW(d, WM_COMMAND, IDOK, 0); pump(600); }
        }
        wstr dir2 = g_dir + L"..\\Materia2\\", exe2 = dir2 + L"Materia.exe";       // a second copy, for the last test
        CreateDirectoryW(dir2.c_str(), nullptr); CreateDirectoryW((dir2 + L"Data").c_str(), nullptr);
        const wstr copy3 = g_dir + L"..\\exe.copy";                              // and a third
        CopyFileW(g_exe.c_str(), copy3.c_str(), FALSE);
        CopyFileW(g_exe.c_str(), exe2.c_str(), FALSE); CopyFileW((g_dir + L"version.dll").c_str(), (dir2 + L"version.dll").c_str(), FALSE);
        put_file(dir2 + L"Data\\Materia.ini", "[Materia]\r\nSettings=Portable\r\n[Update]\r\nAutoCheck=0\r\n");
        put_file(dir2 + L"LICENSE.txt", "   GNU GENERAL PUBLIC LICENSE\r\n   Version 3\r\n");
        const wstr picked = g_dir + L"..\\Picked mods\\";                          // its Mods folder, which also holds the user's own files
        for (const wchar_t* d : { L"", L"Luma", L"Holiday", L"Async" }) CreateDirectoryW((picked + d).c_str(), nullptr);
        put_file(picked + L"Luma\\dxgi.dll", "LUMA"); put_file(picked + L"Holiday\\a.jpg", "photo"); put_file(picked + L"tax.pdf", "tax");
        WritePrivateProfileStringW(L"Materia", L"Mods", picked.c_str(), (dir2 + L"Data\\Materia.ini").c_str());
        // ---- Uninstall and delete everything while the window is open: it closes the window first
        std::set<HWND> before = console_windows(), seen;   // console windows that appear from the uninstall until the exe is gone + 2 s
        HANDLE un2 = start_other(L"--uninstall delete");
        bool done = false;
        for (int t = 0; t < 60000 && un2; t += 50) {
            if (!done && WaitForSingleObject(un2, 0) == WAIT_OBJECT_0) done = true;
            for (HWND h : console_windows()) if (!before.count(h)) seen.insert(h);
            if (done && !exists(g_exe)) break;
            Sleep(50);
        }
        for (int t = 0; t < 2000; t += 50) { for (HWND h : console_windows()) if (!before.count(h)) seen.insert(h); Sleep(50); }
        if (un2 && !done) TerminateProcess(un2, 1);
        if (un2) CloseHandle(un2);
        check(done && !exists(g_exe), "Uninstall removes Materia.exe after it exits");
        check(seen.empty(), "Uninstall shows no console window", fmt(L"%d seen", (int)seen.size()));
        pump(500);
        check(done && !IsWindow(main), "Uninstall closes the open window first");
        check(!exists(g_dir + L"Data\\Materia.ini") && !exists(g_game + L"ff7r_loader.ini") && !exists(g_game + L"xinput1_3.dll"),
              "Uninstall (delete everything) removes Materia's files");
        if (IsWindow(main)) close_app(main);

        // ---- Uninstall from the window: a check at startup that comes due while the summary shows writes nothing back
        g_exe = exe2; g_dir = dir2;
        check(start(wstr(L"--update-base ") + base) && (main = find_top(L"Materia", 30000)) != nullptr, "the second copy opens");
        if (main) {
            select_tab(main, TAB_OPTIONS);
            HWND b = child_by_text(shown_page(main), L"Uninstall");
            if (b) PostMessageW(main, WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(b), BN_CLICKED), (LPARAM)b);
            HWND d = wait_dialog(L"Uninstall Materia?", 10000);
            if (d) PostMessageW(d, WM_COMMAND, 602, 0);
            wstr ask;
            d = wait_dialog(L"Also delete your mod downloads?", 10000, &ask);
            check(d && ask.find(L"Luma") != wstr::npos && ask.find(L"Async") == wstr::npos && ask.find(L"Everything else in there stays") != wstr::npos,
                  "Uninstall names the mod folders it would delete", ask);
            if (d) PostMessageW(d, WM_COMMAND, IDYES, 0);
            d = wait_dialog(L"Materia is uninstalled", 30000);
            check(!exists(picked + L"Luma") && !exists(picked + L"Async") && read_file(picked + L"Holiday\\a.jpg") == L"photo" && read_file(picked + L"tax.pdf") == L"tax",
                  "Uninstall in a picked Mods folder: only the mod folders go");
            check(d && !exists(dir2 + L"Data"), "Uninstall from the window removes the Data folder");
            PostMessageW(main, WM_TIMER, 1, 0); pump(3000);
            check(!exists(dir2 + L"Data"), "the check at startup doesn't bring it back");
            if (d) PostMessageW(d, WM_COMMAND, IDOK, 0);
            for (int t = 0; t < 20000 && exists(exe2); t += 250) Sleep(250);
            check(!exists(dir2), "nothing of Materia is left, its folder included");
        }
        // ---- Uninstall and delete everything with downloads in Materia's own Mods folder: ui_tests.sh looks for the marker in the Recycle Bin
        wchar_t mark[64] = L""; GetEnvironmentVariableW(L"MATERIA_UI_MARK", mark, 64);
        const wstr dir3 = g_dir + L"..\\Materia3\\";
        for (const wchar_t* d : { L"", L"Data", L"Mods", L"Mods\\Luma" }) CreateDirectoryW((dir3 + d).c_str(), nullptr);
        CopyFileW(copy3.c_str(), (dir3 + L"Materia.exe").c_str(), FALSE);
        put_file(dir3 + L"Data\\Materia.ini", "[Materia]\r\nSettings=Portable\r\n[Update]\r\nAutoCheck=0\r\n"); put_file(dir3 + L"Mods\\Luma\\" + mark, "mine");
        g_dir = dir3; g_exe = dir3 + L"Materia.exe";
        check(start() && (main = find_top(L"Materia", 30000)) != nullptr, "the third copy opens");
        if (main) {
            select_tab(main, TAB_OPTIONS);
            HWND b = child_by_text(shown_page(main), L"Uninstall");
            if (b) PostMessageW(main, WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(b), BN_CLICKED), (LPARAM)b);
            HWND d = wait_dialog(L"Uninstall Materia?", 10000);
            if (d) PostMessageW(d, WM_COMMAND, 602, 0);
            wstr ask;
            d = wait_dialog(L"Also delete your Mods folder?", 10000, &ask);
            check(d && ask.find(L"Recycle Bin") != wstr::npos, "Uninstall says that the Mods folder goes to the Recycle Bin", ask);
            if (d) PostMessageW(d, WM_COMMAND, IDYES, 0);
            d = wait_dialog(L"Materia is uninstalled", 30000);
            if (d) PostMessageW(d, WM_COMMAND, IDOK, 0);
            for (int t = 0; t < 20000 && exists(g_exe); t += 250) Sleep(250);
            check(!exists(dir3), "and nothing of Materia is left");
        }
    }
    printf("UI TESTS: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail;
}
