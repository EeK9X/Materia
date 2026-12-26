// windows_install_test.cpp -- Install... on real Windows (CI's Windows machine), where Windows' own tar.exe, file dialog
// and Recycle Bin do the work the Wine tests only stand in for.
//
//   windows_install_test.exe <Materia.exe> <game Win64 folder> <docs folder> <luma zip> <reshade exe> <7z or bad zip>
//
// Presses the real Install... button, picks the file in the real file dialog and waits for Materia's question. Each step
// must be answered within a minute, with the window responsive all along. Exit code: the number of failed checks.
#include <windows.h>
#include <commctrl.h>
#include <cstdio>
#include <string>
#include <vector>
#include <algorithm>
typedef std::wstring wstr;
static int g_fail = 0;
static DWORD g_pid = 0;
static HANDLE g_proc = nullptr;
static void check(bool ok, const char* name, const wstr& d = wstr()) { if (!ok) ++g_fail; printf("%s %s %ls\n", ok ? "PASS" : "FAIL", name, ok ? L"" : d.c_str()); fflush(stdout); }
static wstr text_of(HWND h) { wchar_t b[1024] = L""; DWORD_PTR r = 0; SendMessageTimeoutW(h, WM_GETTEXT, 1024, (LPARAM)b, SMTO_ABORTIFHUNG, 3000, &r); return b; }
static wstr class_of(HWND h) { wchar_t b[64] = L""; GetClassNameW(h, b, 64); return b; }
static bool exists(const wstr& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }
struct Find { const wchar_t* cls; HWND out; };
static BOOL CALLBACK find_cb(HWND h, LPARAM l) {
    Find* f = (Find*)l; DWORD pid = 0; GetWindowThreadProcessId(h, &pid);
    if (pid == g_pid && IsWindowVisible(h) && class_of(h) == f->cls) { f->out = h; return FALSE; }
    return TRUE;
}
static HWND top(const wchar_t* cls, int ms = 0) {
    for (int t = 0;; t += 50) { Find f = { cls, nullptr }; EnumWindows(find_cb, (LPARAM)&f); if (f.out || t >= ms) return f.out; Sleep(50); }
}
struct Btn { const wchar_t* text; HWND out; };
static BOOL CALLBACK btn_cb(HWND h, LPARAM l) { Btn* b = (Btn*)l; if (class_of(h) == L"Button" && text_of(h) == b->text) { b->out = h; return FALSE; } return TRUE; }
static HWND button(HWND in, const wchar_t* text) { Btn b = { text, nullptr }; EnumChildWindows(in, btn_cb, (LPARAM)&b); return b.out; }
static wstr dialog_text(HWND td) {
    if (OpenClipboard(nullptr)) { EmptyClipboard(); CloseClipboard(); }
    DWORD_PTR r; SendMessageTimeoutW(td, WM_COPY, 0, 0, SMTO_ABORTIFHUNG, 5000, &r);
    wstr t;
    if (OpenClipboard(nullptr)) { if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) { if (const wchar_t* p = (const wchar_t*)GlobalLock(h)) t = p; GlobalUnlock(h); } CloseClipboard(); }
    std::replace(t.begin(), t.end(), L'\r', L' '); std::replace(t.begin(), t.end(), L'\n', L' ');
    return t;
}
// Install... with this file: the question that comes up, or null. 'slow': the longest the window took to answer.
static HWND install(HWND main, const wstr& file, DWORD& took, DWORD& slow) {
    took = slow = 0;
    HWND b = button(main, L"Install\x2026"); if (!b) { printf("  no Install button\n"); return nullptr; }
    PostMessageW(GetParent(b), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(b), BN_CLICKED), (LPARAM)b);
    HWND fd = top(L"#32770", 30000), e = nullptr;
    for (int t = 0; fd && !e && t < 10000; t += 100) { Sleep(100); if (HWND c = GetDlgItem(fd, 0x47C)) { e = FindWindowExW(FindWindowExW(c, nullptr, L"ComboBox", nullptr), nullptr, L"Edit", nullptr); if (!e) e = c; } }
    if (!e) { printf("  no file dialog\n"); return nullptr; }
    Sleep(1000);
    SendMessageW(e, WM_SETTEXT, 0, (LPARAM)file.c_str());
    PostMessageW(fd, WM_COMMAND, IDOK, 0);
    const ULONGLONG t0 = GetTickCount64(); HWND q = nullptr;
    while (!q && GetTickCount64() - t0 < 60000) {
        ULONGLONG a = GetTickCount64(); DWORD_PTR r = 0; SendMessageTimeoutW(main, WM_NULL, 0, 0, SMTO_NORMAL, 10000, &r);
        slow = std::max(slow, (DWORD)(GetTickCount64() - a));
        q = top(L"TDialog"); Sleep(20);
    }
    took = (DWORD)(GetTickCount64() - t0);
    return q;
}
// Percent of one processor core Materia uses over a second.
static int cpu() {
    FILETIME c, e, k0, u0, k1, u1; auto n = [](FILETIME f) { return ((ULONGLONG)f.dwHighDateTime << 32) | f.dwLowDateTime; };
    GetProcessTimes(g_proc, &c, &e, &k0, &u0); Sleep(1000); GetProcessTimes(g_proc, &c, &e, &k1, &u1);
    return (int)((n(k1) + n(u1) - n(k0) - n(u0)) / 100000);
}
// Answers the questions that come up with their first button until the file 'want' is there (gone: until it isn't).
static bool until(HWND main, const wstr& want, bool there, DWORD& slow) {
    slow = 0;
    for (ULONGLONG t0 = GetTickCount64(); GetTickCount64() - t0 < 60000; Sleep(50)) {
        ULONGLONG a = GetTickCount64(); DWORD_PTR r = 0; SendMessageTimeoutW(main, WM_NULL, 0, 0, SMTO_NORMAL, 10000, &r);
        slow = std::max(slow, (DWORD)(GetTickCount64() - a));
        if (HWND q = top(L"TDialog")) { printf("  asked: %ls\n", dialog_text(q).c_str()); PostMessageW(q, WM_COMMAND, IDOK, 0); for (int i = 0; i < 50 && IsWindow(q); ++i) Sleep(100); }
        else if (exists(want) == there && IsWindowEnabled(main)) return true;
    }
    return false;
}
// The lowest text pixel of a graphics mode's description, from its row's top (a row is 54 high at 100%).
static double description_bottom(HWND main, const wchar_t* mode) {
    HWND b = button(main, mode); RECT r = {}; if (!b || !GetWindowRect(b, &r) || r.bottom - r.top < 40) return -1;
    const double u = (r.bottom - r.top) / 54.0; const int x0 = r.left + (int)(42 * u), x1 = x0 + (int)(300 * u);
    auto lum = [](COLORREF c) { return (GetRValue(c) * 3 + GetGValue(c) * 6 + GetBValue(c)) / 10; };
    HDC dc = GetDC(nullptr); const int bg = lum(GetPixel(dc, x0 - 2, r.bottom - (int)(4 * u))); int low = -1;
    for (int y = r.bottom - 1; y > r.top + (r.bottom - r.top) / 2 && low < 0; --y)
        for (int x = x0; x < x1 && low < 0; ++x) if (abs(lum(GetPixel(dc, x, y)) - bg) > 40) low = y;
    ReleaseDC(nullptr, dc);
    return low < 0 ? -1 : (low - r.top) / u;
}
static void tab(HWND main, int i) { SendMessageW(FindWindowExW(main, nullptr, L"MateriaNav", nullptr), TCM_SETCURFOCUS, i, 0); Sleep(500); }
int wmain(int argc, wchar_t** argv) {
    if (argc < 6) return 99;
    const wstr exe = argv[1], dir = exe.substr(0, exe.find_last_of(L'\\') + 1);
    SetEnvironmentVariableW(L"MATERIA_TEST_NO_AUTO_CHECK", L"1");
    {   // DX11 + Luma picked, as on Setup
        wstr c = L"\"" + exe + L"\" --dir \"" + argv[2] + L"\\.\" --docs \"" + argv[3] + L"\\.\" --apply --stack DX11";
        STARTUPINFOW s = { sizeof(s) }; PROCESS_INFORMATION p = {}; DWORD code = 1;
        if (CreateProcessW(exe.c_str(), &c[0], nullptr, nullptr, FALSE, 0, nullptr, dir.c_str(), &s, &p)) { WaitForSingleObject(p.hProcess, 60000); GetExitCodeProcess(p.hProcess, &code); CloseHandle(p.hThread); CloseHandle(p.hProcess); }
        check(code == 0, "Apply from the command line");
    }
    wstr cmd = L"\"" + exe + L"\" --dir \"" + argv[2] + L"\\.\" --docs \"" + argv[3] + L"\\.\" --tab 7";
    const wstr cmd0 = cmd; STARTUPINFOW si = { sizeof(si) }; PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(exe.c_str(), &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, dir.c_str(), &si, &pi)) { printf("FAIL starts %lu\n", GetLastError()); return 1; }
    g_proc = pi.hProcess; g_pid = pi.dwProcessId;
    if (HWND first = top(L"TDialog", 20000)) PostMessageW(first, WM_COMMAND, IDOK, 0);
    HWND main = top(L"Materia", 30000);
    check(main != nullptr, "opens");
    if (!main) { TerminateProcess(g_proc, 1); return g_fail; }
    Sleep(2000);
    // Windows' own font needs a taller line than Wine's: "settings." has a letter that reaches below the line, "better tested." has none.
    tab(main, 0);
    const double tail = description_bottom(main, L"DX12, no mods"), flat = description_bottom(main, L"DX12 + Luma (experimental)");
    check(flat > 0 && tail - flat > 2, "Setup: mode descriptions show whole letters", L"tail " + std::to_wstring(tail) + L", line " + std::to_wstring(flat));
    tab(main, 1);
    struct Step { int file; const wchar_t* expect; int answer; const char* name; } steps[] = {
        { 4, L"Luma", IDCANCEL, "Luma zip, first time" }, { 4, L"You already have", IDCANCEL, "the same Luma zip again: keep mine" },
        { 4, L"You already have", IDOK, "the same Luma zip again: replace anyway" }, { 5, L"ReShade", IDCANCEL, "ReShade's setup" },
    };
    for (const Step& s : steps) {
        DWORD took, slow; HWND q = install(main, argv[s.file], took, slow);
        wstr t = q ? dialog_text(q) : L"";
        printf("  %s: %lu ms, slowest answer %lu ms: %ls\n", s.name, took, slow, t.c_str());
        check(q && t.find(s.expect) != wstr::npos, s.name, t);
        check(slow < 500, "the window stays responsive");
        if (!q) { printf("HUNG %lu\n", g_pid); fflush(stdout); return g_fail; }              // left running: CI looks at its threads
        PostMessageW(q, WM_COMMAND, s.answer, 0);
        for (int i = 0; i < 100 && IsWindow(q); ++i) Sleep(100);
        if (s.answer == IDOK) if (HWND n = top(L"TDialog", 15000)) { printf("  then: %ls\n", dialog_text(n).c_str()); PostMessageW(n, WM_COMMAND, IDCANCEL, 0); }
        for (int i = 0; i < 150 && (exists(dir + L"Mods\\_adding") || !IsWindowEnabled(main)); ++i) Sleep(100);
        check(!exists(dir + L"Mods\\_adding"), "nothing left in Mods\\_adding");
        Sleep(1000); int idle = cpu();
        check(idle < 10, "idle again afterwards", std::to_wstring(idle) + L"% of a core");
    }
    // Into the game, Apply, and out again: the same work off the window's thread.
    const wstr game = argv[2], in = game + L"\\Luma\\Bin\\DXC\\dxcompiler.dll"; DWORD slow, took;
    HWND q = install(main, argv[4], took, slow);
    if (q) { PostMessageW(q, WM_COMMAND, IDOK, 0); for (int i = 0; i < 50 && IsWindow(q); ++i) Sleep(100); }
    check(q && until(main, in, true, slow), "Replace anyway, then Enable: Luma is in the game");
    check(slow < 500, "the window stays responsive", std::to_wstring(slow));
    HWND ap = button(main, L"Apply"); if (!ap) ap = button(main, L"Apply \x2022");
    DeleteFileW((game + L"\\ff7r_loader.log").c_str());
    if (ap) PostMessageW(GetParent(ap), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(ap), BN_CLICKED), (LPARAM)ap);
    Sleep(500);
    check(ap && until(main, game + L"\\xinput1_3.dll", true, slow) && slow < 500, "Apply ends", std::to_wstring(slow));
    HWND off = button(main, L"Disable");
    if (off) PostMessageW(GetParent(off), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(off), BN_CLICKED), (LPARAM)off);
    check(off && until(main, in, false, slow) && slow < 500, "Disable: Luma is out of the game", std::to_wstring(slow));
    Sleep(1000); int after = cpu();
    check(after < 10, "idle again afterwards", std::to_wstring(after) + L"% of a core");
    PostMessageW(main, WM_CLOSE, 0, 0);
    if (HWND q = top(L"TDialog", 2000)) PostMessageW(q, WM_COMMAND, IDNO, 0);
    const bool closed = WaitForSingleObject(g_proc, 10000) == WAIT_OBJECT_0;
    check(closed, "closes");
    if (!closed) TerminateProcess(g_proc, 1);
    // Moving the shader cache back, slowed down: X asks, Uninstall waits, and the cache ends in its default place. (Wine has
    // no junctions, so a moved cache only exists here.)
    wchar_t lad[MAX_PATH] = L""; GetEnvironmentVariableW(L"MATERIA_LOCALAPPDATA", lad, MAX_PATH);
    const wstr cache = wstr(lad) + L"\\NVIDIA\\DXCache";
    SetEnvironmentVariableW(L"MATERIA_TEST_SLOW_CACHE_MS", L"8000"); cmd = cmd0;
    if (*lad && CreateProcessW(exe.c_str(), &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, dir.c_str(), &si, &pi)) {
        g_proc = pi.hProcess; g_pid = pi.dwProcessId;
        main = top(L"Materia", 20000);
        Sleep(3000);
        for (int i = 0; i < 200 && main && !IsWindowEnabled(main); ++i) Sleep(100);
        auto press = [&](const wchar_t* text) { HWND b = main ? button(main, text) : nullptr; if (b) PostMessageW(GetParent(b), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(b), BN_CLICKED), (LPARAM)b); };
        auto answer = [&](int id, int ms) { HWND q = top(L"TDialog", ms); wstr t = q ? dialog_text(q) : L""; if (q) PostMessageW(q, WM_COMMAND, id, 0);
                                            for (int i = 0; i < 50 && q && IsWindow(q); ++i) Sleep(50);
                                            return t; };
        press(L"Shader cache\x2026");
        wstr t = answer(101, 10000);                                       // Move back to the default place
        check(t.find(L"moved)") != wstr::npos, "Shader cache: the moved cache is found", t);
        Sleep(500);
        PostMessageW(main, WM_CLOSE, 0, 0); t = answer(IDCANCEL, 3000);
        check(t.find(L"The shader cache is still moving") != wstr::npos && IsWindow(main), "X asks while the shader cache moves; Keep waiting keeps the window", t);
        press(L"Uninstall\x2026"); t = answer(IDOK, 3000);
        check(t.find(L"Try again when it's done") != wstr::npos, "Uninstall waits for the shader cache", t);
        t = answer(IDOK, 20000);
        DWORD a = GetFileAttributesW(cache.c_str());
        check(t.find(L"moved back") != wstr::npos && exists(cache + L"\\sub\\b.nvph") && a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_REPARSE_POINT),
              "the shader cache is back in its default place", t);
        PostMessageW(main, WM_CLOSE, 0, 0);
        const bool gone = WaitForSingleObject(g_proc, 10000) == WAIT_OBJECT_0;
        check(gone, "and X closes again without a question");
        if (!gone) TerminateProcess(g_proc, 1);
    } else check(false, "shader cache: MATERIA_LOCALAPPDATA is set and Materia starts");
    // Uninstall without a yes to deleting downloads, in a picked Mods folder: a linked mod folder with files stays.
    const wstr picked = wstr(lad) + L"\\..\\picked", copy = dir + L"..\\Materia2\\";
    CreateDirectoryW(copy.c_str(), nullptr); CopyFileW(exe.c_str(), (copy + L"Materia.exe").c_str(), FALSE); CopyFileW((dir + L"version.dll").c_str(), (copy + L"version.dll").c_str(), FALSE);
    for (const wchar_t* a : { L"--status", L"--uninstall delete" }) {
        wstr c = L"\"" + copy + L"Materia.exe\" --dir \"" + argv[2] + L"\\.\" --docs \"" + argv[3] + L"\\.\" --mods-dir \"" + picked + L"\\.\" " + a;
        STARTUPINFOW s = { sizeof(s) }; PROCESS_INFORMATION p = {}; DWORD code = 1;
        if (CreateProcessW((copy + L"Materia.exe").c_str(), &c[0], nullptr, nullptr, FALSE, 0, nullptr, copy.c_str(), &s, &p)) { WaitForSingleObject(p.hProcess, 60000); GetExitCodeProcess(p.hProcess, &code); CloseHandle(p.hThread); CloseHandle(p.hProcess); }
        check(code == 0 && exists(picked + L"\\Luma\\dxgi.dll"), "a linked mod folder is in use and stays", wstr(a) + L" " + std::to_wstring(code));
    }
    check(!exists(picked + L"\\Async"), "the empty mod folders are gone");
    // DLLs beside Materia.exe with the names of Windows' own: not even looked at. These are no DLLs at all, so a start that
    // used one would fail. The folder has a % in its name: Uninstall still removes the exe once Materia has exited.
    const wstr odd = dir + L"..\\Materia 100%OS%\\";
    CreateDirectoryW(odd.c_str(), nullptr); CopyFileW(exe.c_str(), (odd + L"Materia.exe").c_str(), FALSE);
    auto run_odd = [&](const wchar_t* exe_name, const wchar_t* a) {
        wstr c = L"\"" + odd + exe_name + L"\" --dir \"" + argv[2] + L"\\.\" --docs \"" + argv[3] + L"\\.\" " + a;
        STARTUPINFOW s = { sizeof(s) }; PROCESS_INFORMATION p = {}; DWORD code = 1;
        if (CreateProcessW((odd + exe_name).c_str(), &c[0], nullptr, nullptr, FALSE, 0, nullptr, odd.c_str(), &s, &p)) { WaitForSingleObject(p.hProcess, 60000); GetExitCodeProcess(p.hProcess, &code); CloseHandle(p.hThread); CloseHandle(p.hProcess); }
        return code;
    };
    // The same exe without the setting (load configuration directory emptied): shows that the test would notice.
    CopyFileW((odd + L"Materia.exe").c_str(), (odd + L"plain.exe").c_str(), FALSE);
    {
        HANDLE f = CreateFileW((odd + L"plain.exe").c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr); DWORD w = 0, pe = 0; const BYTE none[8] = {};
        SetFilePointer(f, 0x3C, nullptr, FILE_BEGIN); ReadFile(f, &pe, 4, &w, nullptr);
        SetFilePointer(f, (LONG)pe + 24 + 112 + 10 * 8, nullptr, FILE_BEGIN); WriteFile(f, none, 8, &w, nullptr); CloseHandle(f);
    }
    SetErrorMode(SEM_FAILCRITICALERRORS);
    int noticed = 0;
    for (const wchar_t* n : { L"bcrypt.dll", L"uxtheme.dll", L"wintrust.dll", L"crypt32.dll", L"gdiplus.dll", L"comctl32.dll", L"shlwapi.dll", L"comdlg32.dll" }) {
        HANDLE f = CreateFileW((odd + n).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr); DWORD w = 0;
        WriteFile(f, "no DLL", 6, &w, nullptr); CloseHandle(f);
        DWORD code = run_odd(L"Materia.exe", L"--status"), plain = run_odd(L"plain.exe", L"--status");
        check(code == 0, "a DLL lying beside Materia.exe is never loaded", n);
        printf("  %ls: 0x%08lX, without the setting 0x%08lX\n", n, code, plain);
        noticed += plain != 0;
        DeleteFileW((odd + n).c_str());
    }
    check(noticed > 0, "without the setting it would be");
    DeleteFileW((odd + L"plain.exe").c_str());
    check(run_odd(L"Materia.exe", L"--uninstall delete") == 0, "Uninstall from the command line");
    for (int t = 0; t < 20000 && exists(odd + L"Materia.exe"); t += 250) Sleep(250);   // the folder keeps the log of command-line runs
    check(!exists(odd + L"Materia.exe"), "Uninstall removes Materia.exe from a folder with a % in its name");
    // Work that never seems to end: the window shows and answers, and X offers a way out.
    SetEnvironmentVariableW(L"MATERIA_TEST_SLOW_MS", L"60000"); cmd = cmd0;
    if (CreateProcessW(exe.c_str(), &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, dir.c_str(), &si, &pi)) {
        g_proc = pi.hProcess; g_pid = pi.dwProcessId;
        main = top(L"Materia", 20000);
        check(main != nullptr, "the window opens while the mods are still being checked");
        Sleep(1000); int busy = cpu();
        check(busy < 40, "the moving bar costs little", std::to_wstring(busy) + L"% of a core");
        Sleep(10000);
        if (main) PostMessageW(main, WM_CLOSE, 0, 0);
        HWND q = top(L"TDialog", 5000); wstr t = q ? dialog_text(q) : L"";
        check(t.find(L"Close Materia now?") != wstr::npos, "X asks when work takes long", t);
        if (q) PostMessageW(q, WM_COMMAND, IDOK, 0);
        check(WaitForSingleObject(g_proc, 5000) == WAIT_OBJECT_0, "and closes");
        TerminateProcess(g_proc, 1);
    }
    printf("WINDOWS INSTALL TESTS: %d failed\n", g_fail);
    return g_fail;
}
