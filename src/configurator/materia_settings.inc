// materia_settings.inc -- portable settings, the opt-in settings copy, first run and the full uninstall
// (included by ff7r_configurator.cpp)
//
// Materia keeps its own settings in Data\Materia.ini; the game's settings are in its ff7r_loader.ini and
// ff7_cvars_user.txt. Nothing is written outside these folders unless the user asks for a settings copy:
// [Materia] Copy=<folder> (default %APPDATA%\Materia Settings). The copy mirrors Materia.ini, ff7r_loader.ini and
// ff7_cvars_user.txt on every save (never logs or caches) and is what a new copy restores from.
// Materia 4.3-4.7 could share settings in %LOCALAPPDATA%\Materia: those are offered once to move into this folder.

static wstr g_restore_game_from;    // a restore picked before the game folder was known: game files come from here

static wstr default_copy_dir() {
    wchar_t e[MAX_PATH] = L"";
    if (GetEnvironmentVariableW(L"MATERIA_SETTINGS_COPY", e, MAX_PATH)) return with_slash(e);   // tests
    return with_slash(known_folder(FOLDERID_RoamingAppData)) + L"Materia Settings\\";
}
static wstr copy_dir() { wstr c = ini_read(app_ini(), L"Materia", L"Copy"); return c.empty() ? c : with_slash(c); }
static bool under_dir(const wstr& p, const wstr& dir) {
    wstr a = with_slash(full_path(p)), b = with_slash(full_path(dir));
    return a.size() >= b.size() && ieq(a.substr(0, b.size()), b);
}
// Materia.ini and the game's settings files into 'dir'. False when any of them could not be written.
static bool copy_settings_to(const wstr& dir) {
    if (!mkdirs(dir)) return false;
    bool ok = !is_file(app_ini()) || CopyFileW(app_ini().c_str(), (dir + L"Materia.ini").c_str(), FALSE);
    if (!g_game.empty()) for (const wchar_t* f : BACKUP_GAME_FILES)
        if (is_file(g_game + f)) ok = CopyFileW((g_game + f).c_str(), (dir + f).c_str(), FALSE) && ok;
    return ok;
}
static void mirror_settings() {
    wstr d = copy_dir();
    if (!d.empty() && is_file(app_ini())) copy_settings_to(d);
}
static void remove_settings_copy(const wstr& dir, wstr& removed) {
    if (dir.empty() || !is_file(dir + L"Materia.ini")) return;
    DeleteFileW((dir + L"Materia.ini").c_str());
    for (const wchar_t* f : BACKUP_GAME_FILES) DeleteFileW((dir + f).c_str());
    RemoveDirectoryW(dir.c_str());                               // only when nothing else is in it
    removed += L"\n" + dir;
}
// Settings already in 'dir' that this Materia doesn't keep its copy in are another copy's: they move into a folder of
// their own there before anything is written, and Restore can still pick them.
static bool keep_older_copy(const wstr& dir) {
    if (ieq(dir, copy_dir()) || !is_file(dir + L"Materia.ini")) return true;
    wstr older = unique_path(dir + L"Older settings " + stamp()) + L"\\";
    if (!mkdirs(older)) return false;
    const wchar_t* const files[] = { BACKUP_GAME_FILES[0], BACKUP_GAME_FILES[1], L"Materia.ini" };   // Materia.ini last: it marks a copy
    for (const wchar_t* f : files) {
        if (!is_file(dir + f) || MoveFileExW((dir + f).c_str(), (older + f).c_str(), 0)) continue;
        for (const wchar_t* b : files) MoveFileExW((older + b).c_str(), (dir + b).c_str(), 0);            // all of them or none
        RemoveDirectoryW(older.c_str());
        return false;
    }
    return true;
}
static bool set_settings_copy(const wstr& dir) {
    wstr d = dir.empty() ? wstr() : with_slash(full_path(dir));
    if (!d.empty() && under_dir(d, g_self_dir)) return false;    // inside Materia's folder: no use
    if (!d.empty() && !keep_older_copy(d)) return false;
    mkdirs(data_dir());
    wstr was = ini_read(app_ini(), L"Materia", L"Copy");
    ini_write(app_ini(), L"Materia", L"Copy", d.empty() ? nullptr : d.c_str());
    if (!d.empty() && !copy_settings_to(d)) { ini_write(app_ini(), L"Materia", L"Copy", was.empty() ? nullptr : was.c_str()); return false; }
    return true;
}
// Restores Materia.ini (and the game's files, now or once the game is found) from a backup or settings copy.
static bool restore_settings_from(const wstr& from) {
    wstr f = with_slash(from);
    bool ok = true;
    if (is_file(f + L"Materia.ini")) { mkdirs(data_dir()); ok = CopyFileW((f + L"Materia.ini").c_str(), app_ini().c_str(), FALSE) != 0; }
    if (g_game.empty()) g_restore_game_from = f;
    else for (const wchar_t* n : BACKUP_GAME_FILES) if (is_file(f + n)) ok = CopyFileW((f + n).c_str(), (g_game + n).c_str(), FALSE) && ok;
    return ok;
}
static void restore_pending_game_files() {
    if (g_restore_game_from.empty() || g_game.empty()) return;
    for (const wchar_t* n : BACKUP_GAME_FILES)
        if (is_file(g_restore_game_from + n)) CopyFileW((g_restore_game_from + n).c_str(), (g_game + n).c_str(), FALSE);
    g_restore_game_from.clear();
}

// ---------------------------------------------------------------- moving from 4.3-4.7
// Settings in Materia's folder (Materia.ini next to the exe) move into Data\.
static void move_legacy_ini() {
    wstr old = g_self_dir + L"Materia.ini";
    if (!is_file(old) || is_file(app_ini())) return;
    mkdirs(data_dir());
    MoveFileExW(old.c_str(), app_ini().c_str(), MOVEFILE_COPY_ALLOWED);
}
// Every key of 'from' that 'to' doesn't have yet.
static void merge_ini(const wstr& from, const wstr& to) {
    std::vector<wchar_t> names(1 << 16);
    DWORD n = GetPrivateProfileSectionNamesW(names.data(), (DWORD)names.size(), from.c_str());
    for (const wchar_t* s = names.data(); s < names.data() + n && *s; s += wcslen(s) + 1) {
        std::vector<wchar_t> sec(1 << 18);
        DWORD m = GetPrivateProfileSectionW(s, sec.data(), (DWORD)sec.size(), from.c_str());
        for (const wchar_t* kv = sec.data(); kv < sec.data() + m && *kv; kv += wcslen(kv) + 1) {
            const wchar_t* eq = wcschr(kv, L'=');
            if (!eq || eq == kv) continue;
            wstr key(kv, eq - kv);
            if (ini_read(to, s, key.c_str()).empty()) ini_write(to, s, key.c_str(), eq + 1);
        }
    }
}
// %LOCALAPPDATA%\Materia\Materia.ini from 4.3-4.7. ask=false (command line): move without asking.
static bool migrate_shared(HWND h, bool ask) {
    wstr old = shared_ini_path();
    if (!is_file(old) || (ask && !ini_read(app_ini(), L"Materia", L"SharedAsked").empty())) return false;
    wstr dir = old.substr(0, old.find_last_of(L'\\'));
    if (ask && td_message_box(h, (L"Settings from an older Materia are in:\n" + dir + L"\n\nMove them into this folder? "
                               L"Materia now keeps everything in its own folder.").c_str(), APP_TITLE, MB_YESNO | MB_ICONQUESTION) != IDYES) {
        mkdirs(data_dir()); WritePrivateProfileStringW(L"Materia", L"SharedAsked", L"1", app_ini().c_str());
        return false;
    }
    mkdirs(data_dir());
    merge_ini(old, app_ini());
    WritePrivateProfileStringW(L"Materia", L"SharedAsked", nullptr, app_ini().c_str());
    DeleteFileW(old.c_str());
    RemoveDirectoryW(dir.c_str());
    return true;
}

// ---------------------------------------------------------------- dialogs
static void restore_settings(HWND h);
// A path for dialogs: under the user's folder it starts there ("AppData\Roaming\Materia Settings").
static wstr short_path(wstr p) {
    if (!p.empty() && p.back() == L'\\') p.pop_back();
    wstr home = with_slash(known_folder(FOLDERID_Profile));
    return home.size() > 1 && p.size() > home.size() && !_wcsnicmp(p.c_str(), home.c_str(), home.size()) ? p.substr(home.size()) : p;
}
// Options > Settings copy: AppData, a folder, no copy or restore.
static void ask_settings_copy(HWND h) {
    wstr def = default_copy_dir(), cur = copy_dir();
    wstr appdata = L"Keep a copy in " + short_path(def);
    TdButton b[] = { { 500, appdata.c_str(), L"It survives deleting Materia's folder; a new copy offers to restore it.", TD_NORMAL | TD_TAG },
                     { 501, L"Keep a copy in a folder I choose", L"Any folder outside Materia's folder.", TD_NORMAL },
                     { 502, L"No copy", L"Everything stays in Materia's folder.", TD_NORMAL },
                     { 503, L"Restore from a folder...", L"A settings copy or backup.", TD_NORMAL },
                     { IDCANCEL, L"Cancel", nullptr, TD_NORMAL } };
    wstr content = L"Now: " + (cur.empty() ? wstr(L"no copy") : short_path(cur));
    int btn = td_show(h, APP_TITLE, L"Keep a copy of your settings outside Materia's folder?", content.c_str(), b, 5, 500, IDCANCEL, nullptr, nullptr);
    wstr to;
    if (btn == 500) to = def;
    else if (btn == 501) { to = pick_folder(h, L"Settings copy folder", cur.empty() ? known_folder(FOLDERID_Documents) : cur); if (to.empty()) return; }
    else if (btn == 502) { set_settings_copy(wstr()); set_status(L"No settings copy."); return; }
    else if (btn == 503) { restore_settings(h); return; }
    else return;
    if (!set_settings_copy(to)) { td_message_box(h, L"Pick a folder outside Materia's folder that you can write to.", APP_TITLE, MB_ICONWARNING); return; }
    set_status(L"Settings copy: " + copy_dir());
}
// First-run folder picks (settings copy, Mods, DLSS): the full path is kept here, the dialog row shows it shortened.
static wstr g_first_pick[3];
static int first_run_pick(HWND h, int id, wchar_t* out, int cap) {
    int k = id == 501 ? 0 : id == 200 ? 1 : 2;
    wstr p = pick_folder(h, k == 0 ? L"Settings copy folder" : k == 1 ? L"Mods folder: where you unzip mod downloads" : L"DLSS folder",
                         k == 0 ? known_folder(FOLDERID_Documents) : wstr());
    if (p.empty()) return 0;
    g_first_pick[k] = p;
    lstrcpynW(out, short_path(p).c_str(), cap);
    return 1;
}
// First start of this copy: restore a settings copy if there is one, else one "Set up Materia" screen: settings copy, Mods and DLSS folders.
static void first_run() {
    wstr s = ini_read(app_ini(), L"Materia", L"Settings");
    if (ieq(s, L"Portable")) return;
    mkdirs(data_dir());
    if (!s.empty()) { WritePrivateProfileStringW(L"Materia", L"Settings", L"Portable", app_ini().c_str()); return; }   // "Shared" (4.3-4.7)
    wstr def = default_copy_dir();
    if (is_file(def + L"Materia.ini") &&
        td_message_box(nullptr, (L"Restore your settings from " + short_path(def) + L"?").c_str(), APP_TITLE, MB_YESNO | MB_ICONQUESTION) == IDYES) {
        restore_settings_from(def);
        WritePrivateProfileStringW(L"Materia", L"Settings", L"Portable", app_ini().c_str());
        load_mods_folder();
        return;
    }
    bool had_mods = !ini_read(app_ini(), L"Materia", L"Mods").empty(), had_dlss = !ini_read(app_ini(), L"Materia", L"DLSS").empty();
    wstr appdata = L"In " + short_path(def) + L"\tSurvives deleting Materia";
    TdButton b[] = { { 500, appdata.c_str(), L"Settings copy", TD_OPTION },
                     { 501, L"In a folder I choose", L"Settings copy", TD_OPTION | TD_PICK },
                     { 502, L"No copy", L"Settings copy", TD_OPTION | TD_SEL },
                     { 201, L"Materia's own Mods folder", L"Mod downloads", TD_OPTION | TD_SEL },
                     { 200, L"A folder I choose", L"Mod downloads", TD_OPTION | TD_PICK },
                     { 301, L"In my Mods folder, or none", L"DLSS files", TD_OPTION | TD_SEL },
                     { 300, L"A folder I choose\te.g. DLSSX output", L"DLSS files", TD_OPTION | TD_PICK },
                     { IDOK, L"Continue", nullptr, TD_PRIMARY } };
    TdButton shown[8]; int n = 0;
    for (const TdButton& x : b)
        if (!((x.id == 200 || x.id == 201) && had_mods) && !((x.id == 300 || x.id == 301) && had_dlss)) shown[n++] = x;
    td_set_picker(first_run_pick);
    td_show(nullptr, APP_TITLE, L"Set up Materia", L"Change any of this later on the Mods and Options tabs.", shown, n, IDOK, IDOK, nullptr, nullptr);
    td_set_picker(nullptr);
    auto chosen = [](int id) { for (int g = 0; g < 3; g++) if (td_option_chosen(g) == id) return true; return false; };
    wstr copy_to = chosen(500) ? def : chosen(501) ? g_first_pick[0] : wstr();
    if (!set_settings_copy(copy_to))
        td_message_box(nullptr, L"No settings copy: pick a folder outside Materia's folder that you can write to. Options > Settings copy.", APP_TITLE, MB_ICONWARNING);
    WritePrivateProfileStringW(L"Materia", L"Settings", L"Portable", app_ini().c_str());
    load_mods_folder();
    if (chosen(300)) set_dlss_folder(g_first_pick[2]);                       // first: a DLSS folder inside the Mods folder stays put
    if (chosen(200)) use_mods_folder(nullptr, g_first_pick[1]);
}

// ---------------------------------------------------------------- full uninstall
static bool dlss_indicator_global();
static bool switch_dlss_indicator(HWND h, bool on);
struct UninstallPlan { bool keep = true; wstr keep_to; bool delete_mods = false, dlss_off = false, cache_back = false; };
static bool mods_has_files(const wstr& dir) {
    for (const wstr& n : list_dir(dir, L"*", true)) { wstr p = with_slash(dir) + n; if (is_file(p) || (is_dir(p) && mods_has_files(p))) return true; }
    return false;
}
// The mod folders with files in a picked Mods folder ("Luma, NVIDIA"), for the question.
static wstr full_mod_folders(const wstr& mods) {
    wstr s;
    for (const wstr& n : mod_folders(mods, false)) if (mods_has_files(mods + n)) s += (s.empty() ? L"" : L", ") + n;
    return s;
}
// Uninstall in a Mods folder the user picked: it can hold the user's own files, so only the folders named after a mod
// go. Empty ones (Materia made them) always, ones with files only when asked, to the Recycle Bin.
static void clean_picked_mods(const wstr& mods, bool with_files) {
    std::vector<wstr> names = mod_folders(mods, false);
    if (is_dir(mods + L"_adding")) names.push_back(L"_adding");              // left by an interrupted Install
    for (const wstr& n : names) {
        if (!mods_has_files(mods + n)) delete_tree(mods + n);
        else if (with_files && is_link(mods + n)) delete_tree(mods + n);     // the link, not what it points to
        else if (with_files) recycle(nullptr, mods + n, true);
    }
    RemoveDirectoryW(mods.c_str());                                          // only when nothing else is in it
}
// Deletes Materia.exe once Materia has exited, then the folder if it is empty (never recursively).
static void delete_self_later() {
    const wstr dir = g_self_dir.substr(0, g_self_dir.size() - 1);
    if (!is_file(g_self_dir + L"Materia.exe") || ieq(full_path(g_self_dir), full_path(g_game)) || dir.size() < 4) return;
    const wstr sys = parent_of(system_file(L"cmd.exe"));
    // The folder goes in as a variable: cmd reads a % in the command itself as the start of one, but not in a value.
    SetEnvironmentVariableW(L"MATERIA_FOLDER", dir.c_str());
    wstr cmd = L"\"" + system_file(L"cmd.exe") + L"\" /d /c ping -n 4 127.0.0.1 >nul & del /f /q \"%MATERIA_FOLDER%\\Materia.exe\" & rmdir \"%MATERIA_FOLDER%\"";
    // CREATE_NO_WINDOW alone: with DETACHED_PROCESS too, Windows ignores it and ping opens a console.
    STARTUPINFOW si = { sizeof(si) }; PROCESS_INFORMATION pi = {};
    si.dwFlags = STARTF_USESHOWWINDOW; si.wShowWindow = SW_HIDE;
    if (CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, sys.c_str(), &si, &pi)) {
        CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    }
}
// Everything Materia did, in the game and outside it, then its own files. The exe goes after Materia exits.
// Main windows of other running copies of this same Materia.exe (same path).
static std::vector<HWND> other_instances() {
    struct Ctx { std::vector<HWND> v; wstr self; } c;
    wchar_t me[MAX_PATH]; GetModuleFileNameW(nullptr, me, MAX_PATH); c.self = me;
    EnumWindows([](HWND h, LPARAM l) -> BOOL {
        Ctx* c = (Ctx*)l; wchar_t cls[32] = L""; GetClassNameW(h, cls, 32);
        DWORD pid = 0; GetWindowThreadProcessId(h, &pid);
        if (wcscmp(cls, L"Materia") || pid == GetCurrentProcessId()) return TRUE;
        HANDLE ph = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        wchar_t path[MAX_PATH] = L""; DWORD n = MAX_PATH;
        if (ph) { QueryFullProcessImageNameW(ph, 0, path, &n); CloseHandle(ph); }
        if (!_wcsicmp(path, c->self.c_str())) c->v.push_back(h);
        return TRUE;
    }, (LPARAM)&c);
    return c.v;
}
// Asks the other copies to close (they may ask to save first) and waits up to 30 s.
static bool close_other_instances() {
    for (HWND h : other_instances()) PostMessageW(h, WM_CLOSE, 0, 0);
    for (int i = 0; i < 300 && !other_instances().empty(); ++i) Sleep(100);
    return other_instances().empty();
}
// Another portable program can sit in the same folder, with a Data folder, a version.dll or a LICENSE.txt of its own:
// only what Materia made there goes.
static void remove_own_data() {
    const wstr d = data_dir();
    clean_update_dir();
    remove_old_token();
    for (const wchar_t* f : { L"Materia.ini", L"Materia.ini.tmp", L"checked.txt", L"settings.pre-update.Materia.ini", L"settings.pre-update.ff7r_loader.ini" }) {
        SetFileAttributesW((d + f).c_str(), FILE_ATTRIBUTE_NORMAL); DeleteFileW((d + f).c_str());
    }
    RemoveDirectoryW(d.c_str());                                             // only when nothing else is in it
}
static bool full_uninstall(const UninstallPlan& p, wstr& summary) {
    if (game_running()) { summary = L"Close the game first. Nothing was removed."; return false; }
    if (!close_other_instances()) { summary = L"Close the other Materia window first. Nothing was removed."; return false; }
    wstr kept;
    if (p.keep) {
        kept = !p.keep_to.empty() ? with_slash(full_path(p.keep_to)) : !copy_dir().empty() ? copy_dir() : default_copy_dir();
        if (under_dir(kept, g_self_dir) || !keep_older_copy(kept) || !copy_settings_to(kept)) { summary = L"Could not save your settings to " + kept + L". Nothing was removed."; return false; }
        ini_write(kept + L"Materia.ini", L"Materia", L"Copy", kept.c_str());
    }
    if (p.cache_back) { wstr m; if (!move_shader_cache(wstr(), m)) { summary = L"Shader cache: " + m + L" Nothing was removed."; return false; } }
    wstr msg;
    if (!uninstall_all(msg)) { summary = msg; return false; }
    wstr removed;
    wstr old = shared_ini_path();
    if (is_file(old)) { DeleteFileW(old.c_str()); RemoveDirectoryW(old.substr(0, old.find_last_of(L'\\')).c_str()); removed += L"\n" + old; }
    if (!p.keep) { wstr c = copy_dir(); remove_settings_copy(c, removed); if (!ieq(c, default_copy_dir())) remove_settings_copy(default_copy_dir(), removed); }
    if (p.dlss_off) switch_dlss_indicator(nullptr, false);
    wstr mods = mods_dir();
    bool mods_inside = under_dir(mods, g_self_dir);
    if (!g_mods_cfg.empty()) clean_picked_mods(mods, p.delete_mods);
    else if (p.delete_mods && !mods_has_files(mods)) delete_tree(mods.substr(0, mods.size() - 1));
    else if (p.delete_mods) recycle(nullptr, mods, true);
    g_uninstalled = true;                                                    // from here on nothing writes Data\\Materia.ini again
    remove_own_data();
    for (const wchar_t* f : { L"Materia.ini", L"materia_cli.log", L"Materia README.txt", L"version.dll", L"Materia.old.exe", L"LICENSE.txt" }) {
        wstr q = g_self_dir + f;
        if (others_file(f)) continue;
        SetFileAttributesW(q.c_str(), FILE_ATTRIBUTE_NORMAL); DeleteFileW(q.c_str());
    }
    summary = L"Materia is uninstalled: its game changes, files and settings are removed.";
    if (!removed.empty()) summary += L"\nAlso removed:" + removed;
    if (p.dlss_off) summary += L"\nDLSS indicator: " + wstr(dlss_indicator_global() ? L"still on." : L"off.");
    if (p.keep) summary += L"\n\nYour settings are kept in " + kept.substr(0, kept.size() - 1) + L". A new Materia offers to restore them.";
    if (is_dir(mods) && mods_has_files(mods)) summary += L"\n\nYour Mods folder stays: " + mods.substr(0, mods.size() - 1) + (mods_inside ? L" (so Materia's folder stays too)." : L".");
    if (is_dir(state_dir())) summary += L"\nFiles you set aside are still in " + state_dir();
    return true;
}
// The Uninstall button and Materia.exe --uninstall. h may be null (no main window).
static bool uninstall_ui(HWND h) {
    wstr dest = copy_dir().empty() ? default_copy_dir() : copy_dir();
    wstr keep = L"Uninstall and keep my settings\nSaved to " + dest.substr(0, dest.size() - 1) + L".";
    TASKDIALOG_BUTTON b[] = { { 600, keep.c_str() }, { 601, L"Keep my settings in another folder..." },
                              { 602, L"Uninstall and delete everything\nAlso deletes the settings copy." } };
    TASKDIALOGCONFIG tc = { sizeof(tc) };
    tc.hwndParent = h; tc.dwFlags = TDF_USE_COMMAND_LINKS | TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW;
    tc.pszWindowTitle = APP_TITLE; tc.pszMainInstruction = L"Uninstall Materia?"; tc.pszMainIcon = TD_WARNING_ICON;
    tc.pszContent = L"Undoes every change to the game: mods, loader, settings files and shortcuts. Files it replaced go back. Saves stay.\n"
                    L"Close the game and any tool using its files first.";
    tc.pButtons = b; tc.cButtons = 3; tc.dwCommonButtons = TDCBF_CANCEL_BUTTON; tc.nDefaultButton = IDCANCEL;
    int btn = 0;
    if (FAILED(td_task_dialog(&tc, &btn, nullptr, nullptr)) || (btn != 600 && btn != 601 && btn != 602)) return false;
    UninstallPlan p;
    p.keep = btn != 602;
    if (btn == 601) { p.keep_to = pick_folder(h, L"Keep my settings in", known_folder(FOLDERID_Documents)); if (p.keep_to.empty()) return false; }
    wstr mods = mods_dir();
    if (!g_mods_cfg.empty()) {
        wstr full = p.keep ? wstr() : full_mod_folders(mods);
        if (!full.empty())
            p.delete_mods = td_message_box(h, (L"Also delete your mod downloads?\n\n" + mods + L"\n" + full + L"\n\nThese folders go to the Recycle Bin. Everything else in there stays.").c_str(),
                                        APP_TITLE, MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES;
    }
    else if (!mods_has_files(mods)) p.delete_mods = true;              // only the empty folders Materia made
    else if (!p.keep)
        p.delete_mods = td_message_box(h, (L"Also delete your Mods folder?\n\n" + mods.substr(0, mods.size() - 1) + L"\n\nYour mod downloads go to the Recycle Bin.").c_str(),
                                    APP_TITLE, MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES;
    if (dlss_indicator_global())
        p.dlss_off = td_message_box(h, L"Turn NVIDIA's DLSS indicator back off? It now shows in every game. Windows asks for admin rights.", APP_TITLE, MB_YESNO | MB_ICONQUESTION) == IDYES;
    for (const ShaderCache& c : shader_caches()) if (c.moved) p.cache_back = true;
    if (p.cache_back)
        p.cache_back = td_message_box(h, L"Move the GPU shader cache back to its default place? This can take a few minutes.", APP_TITLE, MB_YESNO | MB_ICONQUESTION) == IDYES;
    if (h) set_status(L"Uninstalling...");
    wstr summary;
    bool ok = false;
    off_ui(L"Uninstalling\x2026", [&] { ok = full_uninstall(p, summary); });
    if (!ok) { if (h) set_status(L"Not finished: " + summary); td_message_box(h, (L"Not finished: " + summary).c_str(), APP_TITLE, MB_ICONWARNING); return false; }
    td_message_box(h, summary.c_str(), APP_TITLE, MB_ICONINFORMATION);
    delete_self_later();
    return true;
}
