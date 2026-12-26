// materia_window.inc -- the Materia window in the ReShade overlay (part of ff7r_loader.cpp)
//
//   The loader registers itself as a ReShade add-on once ReShade is in the process (it may load before or after
//   the loader, also as ReShade64.dll beside Luma) and adds a "Materia" window to the overlay (Home key).
//   Nothing happens without ReShade, or with a ReShade that lacks add-on support or this ImGui version.
//
//   A change in the window:
//     * live options: the option's CVars are set at console priority, like the payload. Names the new choice
//       drops get the value they had before the loader first changed them ("Game default").
//     * every option: saved the way Materia saves it, [Configurator] <key>=<label> in ff7r_loader.ini and the
//       option's block in this mode's ff7_cvars file, so Materia shows the choice and the next start uses it.
//     * ReShade.ini is never written while the game runs; the DLSS model stays in Materia (Luma owns it).
//   Options the engine reads only at startup or level load are marked "after restart".

// Options the engine picks up while running. The other T_RUN options apply at the next start.
static const wchar_t* const LIVE_KEYS[] = {
    L"Upscale", L"ResScale", L"FrameCap", L"VSync", L"ThreadLag", L"GTSync",
    L"Sharpen", L"MotionBlur", L"ChromAb", L"Vignette", L"Grain", L"DoF", L"LensFlare", L"Bloom", L"TAASamples",
    L"Shadows", L"ShadowDist", L"ShadowDetail", L"ShadowFar", L"ViewDist", L"CharLOD", L"SSS", L"VolFog", L"TexBoost",
    L"TempMem", L"Streaming", L"Precache", L"Background", nullptr };
// After restart: MeshLOD (LOD distances are cached per mesh), FoliageLOD (foliage cull distances), Aniso (sampler
// states are created once), Pool (the streaming pool is sized at startup). Not in the window: Resolution (the
// game's own menu does it), every Engine.ini / loader / mod option (Materia).
static const wchar_t* const SKIP_KEYS[] = { L"Resolution", nullptr };

static bool key_in(const wchar_t* const* list, const wchar_t* k) {
    for (; *list; ++list) if (!wcscmp(*list, k)) return true;
    return false;
}

static int  g_win_mask = M_OFF;          // Materia's mode mask (M_DX11 ...)
static int  g_win_sel[64];               // choice per option, as saved
static int  g_win_scale = 67;            // custom render scale
static int  g_win_fov = 90;              // FOV slider
static char g_win_note[200] = "";        // last problem, shown in the window
static char g_win_u8[64][10][96];        // choice labels, UTF-8
static char g_win_lab[64][96];           // option labels, UTF-8

static void u8(const wchar_t* w, char* out, int cap) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, out, cap, nullptr, nullptr);
    if (n <= 0) out[0] = 0;
    out[cap - 1] = 0;
}

static int win_mode_mask() {
    wchar_t v[32]; ini_str(L"Configurator", L"Stack", L"", v, 32);
    for (int s = 0; s < ST_COUNT; ++s) if (_wcsicmp(v, STACKS[s].id) == 0) return STACK_MASK[s];
    if (g_stack == STACK_DX11) return M_DX11;
    if (g_stack == STACK_DX12) return g_mods.d3d12 ? M_DX12 : M_DX12N;
    return M_OFF;
}
static bool win_shows(int i) {
    const Opt& o = OPTS[i];
    if (!(o.modes & g_win_mask)) return false;
    if (!wcscmp(o.key, L"FOV")) return true;
    return o.tgt == T_RUN && !key_in(SKIP_KEYS, o.key);
}
static bool win_live(int i) {
    if (!wcscmp(OPTS[i].key, L"Vignette")) return !(g_win_mask & M_LUMA);     // Luma 3.x reads its own from Luma.toml at start
    if (!wcscmp(OPTS[i].key, L"FOV")) return g_fov_hooked;
    return key_in(LIVE_KEYS, OPTS[i].key);
}
static bool is_scale_opt(int i) { return !wcscmp(OPTS[i].key, L"Upscale") || !wcscmp(OPTS[i].key, L"ResScale"); }
static int  scale_max(int i) { return !wcscmp(OPTS[i].key, L"Upscale") ? 67 : 100; }   // Luma's DLSS: 33-67%, or 100

// The stored choice like Materia reads it: the label, a 4.1 label stem, or an index; else the preset's choice.
static std::wstring label_stem_w(const std::wstring& l) {
    std::wstring t = l.compare(0, 5, L"DLSS ") == 0 ? l.substr(5) : l;
    size_t p = t.find(L" ("); return p == std::wstring::npos ? t : t.substr(0, p);
}
static int stored_choice(int i, const wchar_t* v, int preset) {
    int n = nchoices(i);
    if (v[0]) {
        for (int c = 0; c < n; ++c) if (!_wcsicmp(v, OPTS[i].ch[c].label)) return c;
        for (int c = 0; c < n; ++c) if (!_wcsicmp(label_stem_w(v).c_str(), label_stem_w(OPTS[i].ch[c].label).c_str())) return c;
        if (wcsspn(v, L"0123456789") == wcslen(v)) { int k = _wtoi(v); if (k >= 0 && k < n) return k; }
    }
    return OPTS[i].pre[preset];
}

static unsigned vram_mb() {
    typedef HRESULT (WINAPI *CreateFactoryFn)(REFIID, void**);
    HMODULE d = GetModuleHandleW(L"dxgi.dll");
    if (!d) return 0;
    CreateFactoryFn cf = (CreateFactoryFn)(void*)GetProcAddress(d, "CreateDXGIFactory1");
    IDXGIFactory1* f = nullptr;
    if (!cf || FAILED(cf(__uuidof(IDXGIFactory1), (void**)&f)) || !f) return 0;
    unsigned best = 0;
    IDXGIAdapter1* a = nullptr;
    for (UINT k = 0; f->EnumAdapters1(k, &a) != DXGI_ERROR_NOT_FOUND; ++k) {
        DXGI_ADAPTER_DESC1 dd;
        if (SUCCEEDED(a->GetDesc1(&dd)) && !(dd.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
            unsigned mb = (unsigned)(dd.DedicatedVideoMemory >> 20);
            if (mb > best) best = mb;
        }
        a->Release();
    }
    f->Release();
    return best;
}
// Same rule as Materia's Auto texture pool.
static unsigned auto_pool_for(unsigned long long v) {
    if (!v) return 0;
    unsigned long long a = v * 5 / 10, b = v > 3584 ? v - 3584 : 1024, p = a < b ? a : b;
    if (p > 12288) p = 12288;
    if (p < 1536) p = 1536;
    return (unsigned)(p / 256 * 256);
}

// The lines a choice writes ("name value\n"...), with Materia's placeholders filled; false when not possible here.
static bool choice_lines(int i, int c, int scale, std::string& out) {
    out = OPTS[i].ch[c].lines;
    if (out.find("{MODE}") != std::string::npos || out.find("{CUSTOM}") != std::string::npos) return false;
    size_t p = out.find("{SCALE}");
    if (p != std::string::npos) {
        if (scale < 33 || scale > 100) return false;
        char b[320];
        if (scale == 100)
            _snprintf(b, sizeof(b), "r.DynamicRes.OperationMode 0\nr.DynamicRes.MinScreenPercentage 100\n"
                                    "r.DynamicRes.MaxScreenPercentage 100\nr.ScreenPercentage 100\n");
        else
            _snprintf(b, sizeof(b), "r.DynamicRes.OperationMode 2\nr.DynamicRes.PausingDenied 1\nr.DynamicRes.MinScreenPercentage %d\n"
                                    "r.DynamicRes.MaxScreenPercentage %d\nr.DynamicRes.CPUBoundScreenPercentage %d\nr.ScreenPercentage 100\n", scale, scale, scale);
        b[sizeof(b) - 1] = 0;
        out.replace(p, 7, b);
    }
    p = out.find("{AUTOPOOL}");
    if (p != std::string::npos) {
        unsigned mb = auto_pool_for(vram_mb());
        if (!mb) return false;
        out.replace(p, 10, std::to_string(mb));
    }
    return true;
}

struct NV { std::string name, val; };
static void parse_lines(const std::string& s, NV* out, int& n, int cap) {
    n = 0;
    for (size_t p = 0; p < s.size();) {
        size_t e = s.find('\n', p); if (e == std::string::npos) e = s.size();
        std::string l = s.substr(p, e - p); p = e + 1;
        if (!l.empty() && l.back() == '\r') l.pop_back();
        if (l.compare(0, 5, "once:") == 0) l = l.substr(5);
        size_t a = l.find_first_not_of(" \t");
        if (a == std::string::npos) continue;
        size_t b = l.find_first_of(" \t=", a);
        if (b == std::string::npos) continue;
        size_t v = l.find_first_not_of(" \t=", b);
        if (v == std::string::npos || n >= cap) continue;
        out[n].name = l.substr(a, b - a); out[n].val = l.substr(v); ++n;
    }
}
// Every CVar name any choice of option i can write.
static int option_names(int i, std::string* names, int cap) {
    int n = 0;
    for (int c = 0; c < nchoices(i); ++c) {
        std::string l = OPTS[i].ch[c].lines;
        if (l.find("{SCALE}") != std::string::npos) { std::string a, b; choice_lines(i, c, 50, a); choice_lines(i, c, 100, b); l = a + b; }
        size_t q = l.find("{AUTOPOOL}"); if (q != std::string::npos) l.replace(q, 10, "0");
        NV nv[16]; int k = 0;
        parse_lines(l, nv, k, 16);
        for (int j = 0; j < k; ++j) {
            bool have = false;
            for (int m = 0; m < n; ++m) if (!_stricmp(names[m].c_str(), nv[j].name.c_str())) have = true;
            if (!have && n < cap) names[n++] = nv[j].name;
        }
    }
    return n;
}

// Rewrites option i's block in a CVar file: drops Materia's comment line for it and every line of its CVars, then
// appends the new block (nothing for a "Game default" choice). Other lines stay as they are.
static bool payload_update(const wchar_t* path, int i, int c, const std::string& lines) {
    std::string names[16];
    int nn = option_names(i, names, 16);
    char* buf = nullptr; long n = 0;
    std::string in;
    if (read_whole(path, buf, n)) { in.assign(buf, (size_t)n); free(buf); }
    else {                                                            // there, but not readable now: never replaced by this one option
        WIN32_FILE_ATTRIBUTE_DATA fa;
        if (GetFileAttributesExW(path, GetFileExInfoStandard, &fa) && (fa.nFileSizeLow || fa.nFileSizeHigh)) return false;
    }
    char lab[96], chl[96]; u8(OPTS[i].label, lab, 96); u8(OPTS[i].ch[c].label, chl, 96);
    std::string tag = std::string("; ") + lab + ":";
    std::string out;
    for (size_t p = 0; p < in.size();) {
        size_t e = in.find('\n', p); size_t next = e == std::string::npos ? in.size() : e + 1;
        std::string l = in.substr(p, next - p); p = next;
        std::string t = l; while (!t.empty() && (t.back() == '\n' || t.back() == '\r')) t.pop_back();
        if (t.compare(0, tag.size(), tag) == 0) continue;
        NV nv[1]; int k = 0;
        if (t.find_first_not_of(" \t") != std::string::npos && t[t.find_first_not_of(" \t")] != ';') parse_lines(t, nv, k, 1);
        bool drop = false;
        for (int m = 0; m < nn && k; ++m) if (!_stricmp(names[m].c_str(), nv[0].name.c_str())) drop = true;
        if (!drop) out += l;
    }
    if (!out.empty() && out.back() != '\n') out += "\r\n";
    if (!lines.empty()) {
        out += tag + " " + chl + "\r\n";
        for (size_t p = 0; p < lines.size();) {
            size_t e = lines.find('\n', p); if (e == std::string::npos) e = lines.size();
            if (e > p) out += lines.substr(p, e - p) + "\r\n";
            p = e + 1;
        }
    }
    wchar_t tmp[MAX_PATH]; _snwprintf(tmp, MAX_PATH, L"%ls.materia-tmp", path); tmp[MAX_PATH-1] = 0;
    HANDLE h = CreateFileW(tmp, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD w = 0;
    bool ok = WriteFile(h, out.data(), (DWORD)out.size(), &w, nullptr) && w == out.size();
    CloseHandle(h);
    if (!ok || !MoveFileExW(tmp, path, MOVEFILE_REPLACE_EXISTING)) { DeleteFileW(tmp); return false; }
    return true;
}
// The CVar file of the running mode (what Materia rewrites on Apply).
static void payload_path(wchar_t* out) {
    const wchar_t* B = g_prof->cvar_base;
    if (g_stack == STACK_NONE) _snwprintf(out, MAX_PATH, L"%ls%ls.txt", g_dir, B);
    else _snwprintf(out, MAX_PATH, L"%ls%ls_%ls.txt", g_dir, B, g_stack == STACK_DX12 ? L"dx12" : L"dx11");
    out[MAX_PATH-1] = 0;
}

// Sets the option's CVars now. Caller holds no lock.
static void live_apply(int i, const std::string& lines) {
    void* m = manager();
    if (!manager_ok(m)) { strcpy(g_win_note, "Game not ready: saved, applies at the next start."); return; }
    std::string names[16];
    int nn = option_names(i, names, 16);
    NV nv[16]; int k = 0;
    parse_lines(lines, nv, k, 16);
    AcquireSRWLockExclusive(&g_cvlock);
    for (int a = 0; a < nn; ++a) {                                   // names the new choice drops: back to the original
        bool kept = false;
        for (int b = 0; b < k; ++b) if (!_stricmp(names[a].c_str(), nv[b].name.c_str())) kept = true;
        if (kept) continue;
        for (int e = 0; e < g_count; ++e) {
            Entry& en = g_entries[e];
            char nm[128]; u8(en.name, nm, 128);
            if (_stricmp(nm, names[a].c_str())) continue;
            if (en.has_orig) {
                char v[32]; _snprintf(v, 32, "%g", (double)en.orig); v[31] = 0;
                const wchar_t* wv = pool_dup(v, (int)strlen(v));
                if (wv) { en.val = wv; set_on(find_cvar(m, en.name), wv); logln("window: %ls = %ls (original)", en.name, wv); }
            } else logln("window: %ls keeps %ls (original value unknown)", en.name, en.val);
        }
    }
    for (int b = 0; b < k; ++b) {
        const wchar_t* wn = pool_dup(nv[b].name.c_str(), (int)nv[b].name.size());
        const wchar_t* wv = pool_dup(nv[b].val.c_str(), (int)nv[b].val.size());
        if (!wn || !wv) continue;
        void* cv = find_cvar(m, wn);
        int found = -1;
        for (int e = 0; e < g_count; ++e) if (!_wcsicmp(g_entries[e].name, wn)) found = e;
        int oi; float of;
        bool ro = cv && is_numeric(wv) && readback(cv, oi, of);
        add_entry(wn, wv, false, 'w');                               // held by the re-assert loop like the payload
        if (found < 0 && ro) for (int e = 0; e < g_count; ++e)
            if (!_wcsicmp(g_entries[e].name, wn)) { g_entries[e].has_orig = true; g_entries[e].orig = of; }
        bool ok = set_on(cv, wv);
        for (int e = 0; e < g_count; ++e) if (!_wcsicmp(g_entries[e].name, wn)) g_entries[e].applied = ok;
        logln("window: %ls = %ls%s", wn, wv, ok ? "" : "  (no such CVar)");
    }
    ReleaseSRWLockExclusive(&g_cvlock);
}

static bool win_save_ini(const wchar_t* sec, const wchar_t* key, const wchar_t* val) {
    return WritePrivateProfileStringW(sec, key, val, g_ini) != 0;
}
// Saves option i at choice c (and the custom scale) for Materia and the next start; sets it now when live.
static void win_commit(int i, int c, int scale) {
    g_win_note[0] = 0;
    std::string lines;
    bool can = choice_lines(i, c, scale, lines);
    if (!can) { _snprintf(g_win_note, sizeof(g_win_note), "%s: set this one in Materia.", g_win_lab[i]); return; }
    if (win_live(i)) {
        live_apply(i, lines);
        if (g_guard_on && is_scale_opt(i) && strstr(lines.c_str(), "r.DynamicRes.OperationMode 2")) {   // restart dynamic res
            void* m = manager();
            if (manager_ok(m)) {
                AcquireSRWLockExclusive(&g_cvlock);
                set_on(find_cvar(m, L"r.DynamicRes.OperationMode"), L"0");
                ReleaseSRWLockExclusive(&g_cvlock);
                InterlockedExchange(&g_render_kick, 1);
            }
        }
    }
    bool ok = win_save_ini(L"Configurator", OPTS[i].key, OPTS[i].ch[c].label);
    if (OPTS[i].ch[c].lines && strstr(OPTS[i].ch[c].lines, "{SCALE}")) {
        wchar_t b[8]; _snwprintf(b, 8, L"%d", scale); b[7] = 0;
        ok = win_save_ini(L"Configurator", L"RenderScale", b) && ok;
    }
    wchar_t p[MAX_PATH], t[MAX_PATH];
    payload_path(p);
    _snwprintf(t, MAX_PATH, L"%ls%ls_test.txt", g_dir, g_prof->cvar_base); t[MAX_PATH-1] = 0;
    if (file_exists(t)) _snprintf(g_win_note, sizeof(g_win_note), "Saved. The test profile is on, so the next start ignores it.");
    else if (!payload_update(p, i, c, lines)) ok = false;
    if (!ok) _snprintf(g_win_note, sizeof(g_win_note), "Could not save to the game folder.");
    logln("window: %ls = %ls%s%s", OPTS[i].key, OPTS[i].ch[c].label, win_live(i) ? "" : " (after restart)", ok ? "" : " | SAVE FAILED");
}
static void win_commit_fov() {
    wchar_t b[16];
    _snwprintf(b, 16, L"%d", g_win_fov); b[15] = 0;
    bool ok = win_save_ini(L"FOV", L"Enabled", g_fov_live ? L"1" : L"0");
    ok = win_save_ini(L"FOV", L"Value", b) && ok;
    int f = opt_index(L"FOV");
    if (f >= 0) {                                                    // Materia's FOV choice, when one matches
        int c = 0;
        char want[32]; _snprintf(want, 32, "FOV.Value=%d\n", g_win_fov); want[31] = 0;
        if (g_fov_live) for (int k = 1; k < nchoices(f); ++k) if (strstr(OPTS[f].ch[k].lines, want)) c = k;
        if (!g_fov_live || c) ok = win_save_ini(L"Configurator", L"FOV", OPTS[f].ch[c].label) && ok;
    }
    if (!ok) _snprintf(g_win_note, sizeof(g_win_note), "Could not save to the game folder.");
    logln("window: FOV %s %d", g_fov_live ? "on" : "off (game FOV)", g_win_fov);
}

// Requests from the overlay (render thread) are done on this thread: CVar sets and file writes stay off the frame.
struct WinReq { int opt, choice, scale; };          // opt -1: FOV
static WinReq g_wq[32];
static volatile LONG g_wq_head = 0, g_wq_tail = 0;
static SRWLOCK g_wq_lock = SRWLOCK_INIT;
static HANDLE g_wq_event = nullptr;
static void win_post(int opt, int choice, int scale) {
    AcquireSRWLockExclusive(&g_wq_lock);
    if (g_wq_tail - g_wq_head < 32) { g_wq[g_wq_tail % 32] = { opt, choice, scale }; ++g_wq_tail; }
    ReleaseSRWLockExclusive(&g_wq_lock);
    if (g_wq_event) SetEvent(g_wq_event);
}
static DWORD WINAPI win_worker(LPVOID) {
    for (;;) {
        WaitForSingleObject(g_wq_event, INFINITE);
        for (;;) {
            WinReq r; bool have = false;
            AcquireSRWLockExclusive(&g_wq_lock);
            if (g_wq_head < g_wq_tail) { r = g_wq[g_wq_head % 32]; ++g_wq_head; have = true; }
            ReleaseSRWLockExclusive(&g_wq_lock);
            if (!have) break;
            if (r.opt < 0) win_commit_fov(); else win_commit(r.opt, r.choice, r.scale);
        }
    }
    return 0;
}

static void win_load() {
    g_win_mask = win_mode_mask();
    wchar_t v[128];
    ini_str(L"Configurator", L"Preset", L"", v, 128);
    int preset = _wcsicmp(v, L"Vanilla") == 0 ? PR_VANILLA : PR_RECOMMENDED;
    for (int i = 0; i < OPT_COUNT && i < 64; ++i) {
        ini_str(L"Configurator", OPTS[i].key, L"", v, 128);
        g_win_sel[i] = stored_choice(i, v, preset);
        u8(OPTS[i].label, g_win_lab[i], 96);
        if (char* q = strstr(g_win_lab[i], " (")) *q = 0;          // "(Luma)", "(advanced)": the window shows its mode only
        for (int c = 0; c < nchoices(i) && c < 10; ++c) {
            u8(OPTS[i].ch[c].label, g_win_u8[i][c], 96);
            if (char* q = strstr(g_win_u8[i][c], " (box below)")) *q = 0;   // Materia's box is the slider here
        }
    }
    g_win_scale = ini_int(L"Configurator", L"RenderScale", 67);
    if (g_win_scale < 33 || g_win_scale > 100) g_win_scale = 67;
    g_win_fov = (int)lroundf(g_fov_value);
}

// --- drawing (ReShade calls this on its render thread while the overlay is open) ---
static const float LABEL_EM = 15.0f;     // label column width, in font sizes
static void win_help(int i) {
    if (!ImGui::IsItemHovered(0)) return;
    char h[400]; u8(OPTS[i].help, h, 400);
    ImGui::SetTooltip("%s", h);
}
static void win_row_label(int i) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(g_win_lab[i]);
    win_help(i);
    ImGui::SameLine(ImGui::GetFontSize() * LABEL_EM);
    ImGui::SetNextItemWidth(-1.0f);
}
static void win_draw_option(int i) {
    ImGui::PushID(i);
    win_row_label(i);
    int n = nchoices(i), sel = g_win_sel[i];
    if (ImGui::BeginCombo("##c", g_win_u8[i][sel], 0)) {
        for (int c = 0; c < n; ++c) {
            if (ImGui::Selectable(g_win_u8[i][c], c == sel, 0, ImVec2(0, 0)) && c != sel) {
                g_win_sel[i] = c;
                if (is_scale_opt(i) && strstr(OPTS[i].ch[c].lines, "{SCALE}") && g_win_scale > scale_max(i)) g_win_scale = scale_max(i);
                win_post(i, c, g_win_scale);
            }
            if (c == sel) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    if (is_scale_opt(i) && strstr(OPTS[i].ch[g_win_sel[i]].lines, "{SCALE}")) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("  Custom scale");
        ImGui::SameLine(ImGui::GetFontSize() * LABEL_EM);
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::SliderInt("##s", &g_win_scale, 33, scale_max(i), "%d%%", ImGuiSliderFlags_AlwaysClamp);
        if (ImGui::IsItemDeactivatedAfterEdit()) win_post(i, g_win_sel[i], g_win_scale);
    }
    ImGui::PopID();
}
// The window's FOV is the user's own value from here on, as with Down / Up: the recommended key goes back to it.
static void win_set_fov(float v) { fov_set(v); g_fov_manual = g_fov_value; g_fov_rec = false; }
static void win_draw_fov(int i) {
    ImGui::PushID(i);
    win_row_label(i);
    bool on = g_fov_live != 0;
    if (ImGui::Checkbox("##on", &on)) { if (on) win_set_fov(g_fov_value); g_fov_live = on ? 1 : 0; win_post(-1, 0, 0); }
    if (ImGui::IsItemHovered(0)) ImGui::SetTooltip("Off: the game's FOV");
    ImGui::SameLine(0.0f, -1.0f);
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::BeginDisabled(!on);
    int before = g_win_fov;
    if (ImGui::SliderInt("##v", &g_win_fov, (int)FOV_MIN, (int)FOV_MAX, "%d", ImGuiSliderFlags_AlwaysClamp) && g_win_fov != before)
        win_set_fov((float)g_win_fov);                                // live while dragging: it is only a float
    if (ImGui::IsItemDeactivatedAfterEdit()) win_post(-1, 0, 0);
    ImGui::EndDisabled();
    ImGui::PopID();
}
// The window's three parts, shared by the ReShade overlay (one window, collapsing headers) and Materia's own menu (tabs).
static void win_draw_header() {
    int fv = (int)lroundf(g_fov_value);                              // F7 / F8 may have moved it
    if (!ImGui::IsAnyItemActive() && fv != g_win_fov) g_win_fov = fv;
    ImGui::TextDisabled("Changes apply now and are saved for Materia.");
    LONG rp = g_render_pct;
    if (rp > 0) ImGui::Text("Rendering: %ld%%", (long)rp);
    else if (rp < 0) ImGui::Text("Rendering: dynamic (game default)");
}
static const int WIN_PAGES[] = { P_DISPLAY, P_IMAGE, P_QUALITY, P_PERF };
static const int WIN_PAGE_COUNT = (int)(sizeof(WIN_PAGES) / sizeof(WIN_PAGES[0]));
static void win_draw_page(int pg) {
    for (int pass = 0; pass < 2; ++pass) {                        // live options, then the ones for the next start
        bool head = false;
        for (int i = 0; i < OPT_COUNT && i < 64; ++i) {
            if (OPTS[i].page != pg || !win_shows(i) || win_live(i) != (pass == 0)) continue;
            if (pass == 1 && !head) { ImGui::TextDisabled("After restart:"); head = true; }
            if (!wcscmp(OPTS[i].key, L"FOV")) win_draw_fov(i); else win_draw_option(i);
        }
    }
}
static void win_draw_footer() {
    if (g_win_note[0]) ImGui::TextWrapped("%s", g_win_note);
    ImGui::TextDisabled("DLSS model, mods and startup options: in Materia.");
}
static void win_draw(reshade::api::effect_runtime*) {
    win_draw_header();
    for (int pg : WIN_PAGES) {
        char name[32]; u8(PAGE_NAMES[pg], name, 32);
        if (!ImGui::CollapsingHeader(name, pg == P_DISPLAY ? ImGuiTreeNodeFlags_DefaultOpen : 0)) continue;
        win_draw_page(pg);
    }
    ImGui::Spacing();
    win_draw_footer();
}

// --- registration with ReShade ---
static HMODULE find_reshade() {
    HMODULE mods[1024]; DWORD need = 0;
    if (!K32EnumProcessModules(GetCurrentProcess(), mods, sizeof(mods), &need)) return nullptr;
    DWORD n = need / sizeof(HMODULE); if (n > 1024) n = 1024;
    for (DWORD k = 0; k < n; ++k)
        if (mods[k] != g_self && GetProcAddress(mods[k], "ReShadeRegisterAddon") && GetProcAddress(mods[k], "ReShadeRegisterOverlay"))
            return mods[k];
    return nullptr;
}
// The window's state and its worker, once for the ReShade window and Materia's own menu.
static volatile LONG g_win_started = 0;
static bool win_start() {
    if (InterlockedCompareExchange(&g_win_started, 1, 0) != 0) { while (g_win_started == 1) Sleep(5); return g_wq_event != nullptr; }
    win_load();
    g_wq_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    HANDLE h = g_wq_event ? CreateThread(nullptr, 0, win_worker, nullptr, 0, nullptr) : nullptr;
    if (h) CloseHandle(h); else g_wq_event = nullptr;
    InterlockedExchange(&g_win_started, 2);
    return g_wq_event != nullptr;
}
// ReShade's window is open (Materia's own menu steps aside, see materia_overlay.inc). Not the reshade_overlay event: once
// an add-on listens to that one, ReShade sends it on every frame, open or not.
static volatile LONG g_rs_open = 0;
static bool on_rs_open(reshade::api::effect_runtime*, bool open, reshade::api::input_source) { g_rs_open = open; return false; }
static void on_rs_gone(reshade::api::effect_runtime*) { g_rs_open = 0; }   // its window can go without a close event (a new swap chain)

static DWORD WINAPI win_thread(LPVOID) {
    HMODULE rs = nullptr;
    for (int t = 0; t < 12000 && !rs; ++t) { rs = find_reshade(); if (!rs) Sleep(50); }     // up to 10 min
    if (!rs) { logln("window: ReShade not loaded; no Materia window"); return 0; }
    Sleep(250);                                                       // let a ReShade that is still loading finish DllMain
    wchar_t path[MAX_PATH] = L""; GetModuleFileNameW(rs, path, MAX_PATH);
    const wchar_t* b = wcsrchr(path, L'\\');
    if (!reshade::register_addon(g_self, rs)) {
        reshade::unregister_addon(g_self, rs);
        logln("window: %ls refused the add-on (disabled in its Add-ons tab, or a ReShade older than 6.6); no Materia window", b ? b + 1 : path);
        return 0;
    }
    if (g_cfg.OwnMenu) {
        reshade::register_event<reshade::addon_event::reshade_open_overlay>(on_rs_open);
        reshade::register_event<reshade::addon_event::destroy_effect_runtime>(on_rs_gone);
    }
    if (!g_cfg.InGameWindow) { logln("window: InGameWindow=0, no Materia window in %ls", b ? b + 1 : path); return 0; }
    if (!win_start()) { reshade::unregister_addon(g_self, rs); logln("window: no worker thread; no Materia window"); return 0; }
    reshade::register_overlay("Materia", win_draw);
    logln("window: Materia window added to %ls (Home opens the overlay)", b ? b + 1 : path);
    return 0;
}

// ReShade shows these for the add-on.
extern "C" {
const char* NAME = "Materia";
const char* DESCRIPTION = "Materia's settings in game: render scale, frame cap, FOV and more.";
}
