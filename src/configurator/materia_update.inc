// materia_update.inc -- About, manual update check and install (included by ff7r_configurator.cpp)
//
// A check runs when the user clicks About > Check for updates, and at most once a day a few seconds after the window
// opens (About > Check at startup, on by default). That one is silent: a newer version shows as a line and a dot on
// About, being offline shows nothing, and it never downloads anything.
// Channel: the `builds` branch of APP_REPO holds latest.json {"version","notes","zip","sha256"} and the newest
// Materia-<version>-portable.zip. Both are read through the GitHub contents API (raw media type, no sign-in: the
// repo is public); redirects to GitHub's CDN are followed, never from https to http. The API allows 60 requests an hour
// per internet address; once it says that limit is reached, the same file comes from raw.githubusercontent.com, which
// can be about 5 minutes behind.
//
// Install: download into Data\update\, verify SHA-256, unpack into Data\update\new\, back up settings to
// Data\settings.pre-update.*, rename Materia.exe to Materia.old.exe (and keep each other replaced file in
// Data\update\old\), move the new files in and start the new Materia.exe with /updated <pid>. It signals that it
// started; on any failure before that the old files are put back. The new copy deletes Materia.old.exe and
// Data\update\ once the old process has exited, and says "Updated to x.y.z".
//
// WinHTTP is loaded from System32 at first use (no import: Materia's folder holds a version.dll proxy).

#include <winhttp.h>
#include <wincrypt.h>

#define WM_APP_UPDATE (WM_APP + 30)

static wstr g_update_base;          // --update-base <url> (tests): <url><file> stands in for the API, <url>plain/<file> for the plain address
static bool g_upd_busy = false;     // a check or download is running

static wstr data_dir()   { return g_self_dir + L"Data\\"; }
static wstr update_ini() { return data_dir() + L"update.ini"; }
static wstr update_dir() { return data_dir() + L"update\\"; }

// ---------------------------------------------------------------- versions
static std::vector<int> version_parts(const wstr& v) {
    std::vector<int> p; int cur = -1;
    for (wchar_t c : v) {
        if (c >= L'0' && c <= L'9') cur = (cur < 0 ? 0 : cur) * 10 + (c - L'0');
        else if (c == L'.') { p.push_back(cur < 0 ? 0 : cur); cur = -1; }
        else break;                                              // "4.8.0-beta": the numbers before the suffix
    }
    if (cur >= 0) p.push_back(cur);
    return p;
}
static int version_cmp(const wstr& a, const wstr& b) {          // <0 a older, 0 same, >0 a newer
    std::vector<int> x = version_parts(a), y = version_parts(b);
    for (size_t i = 0; i < x.size() || i < y.size(); ++i) {
        int p = i < x.size() ? x[i] : 0, q = i < y.size() ? y[i] : 0;
        if (p != q) return p < q ? -1 : 1;
    }
    return 0;
}

// ---------------------------------------------------------------- latest.json (flat object of strings)
static wstr json_string(const str& j, const char* key) {
    str k = str("\"") + key + "\"";
    size_t p = 0;
    while ((p = j.find(k, p)) != str::npos) {
        size_t q = p + k.size();
        while (q < j.size() && isspace((unsigned char)j[q])) ++q;
        if (q >= j.size() || j[q] != ':') { p = q; continue; }
        ++q; while (q < j.size() && isspace((unsigned char)j[q])) ++q;
        if (q >= j.size() || j[q] != '"') return wstr();
        str out;
        for (++q; q < j.size() && j[q] != '"'; ++q) {
            char c = j[q];
            if (c != '\\' || q + 1 >= j.size()) { out += c; continue; }
            c = j[++q];
            switch (c) {
            case 'n': out += '\n'; break;  case 't': out += '\t'; break;  case 'r': break;
            case 'b': case 'f': break;
            case 'u': {
                if (q + 4 >= j.size()) return wstr();
                unsigned cp = (unsigned)strtoul(j.substr(q + 1, 4).c_str(), nullptr, 16); q += 4;
                if (cp >= 0xD800 && cp < 0xDC00 && q + 6 < j.size() && j[q + 1] == '\\' && j[q + 2] == 'u') {
                    unsigned lo = (unsigned)strtoul(j.substr(q + 3, 4).c_str(), nullptr, 16);
                    if (lo >= 0xDC00 && lo < 0xE000) { cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00); q += 6; }
                }
                if (cp < 0x80) out += (char)cp;
                else if (cp < 0x800) { out += (char)(0xC0 | (cp >> 6)); out += (char)(0x80 | (cp & 63)); }
                else if (cp < 0x10000) { out += (char)(0xE0 | (cp >> 12)); out += (char)(0x80 | ((cp >> 6) & 63)); out += (char)(0x80 | (cp & 63)); }
                else { out += (char)(0xF0 | (cp >> 18)); out += (char)(0x80 | ((cp >> 12) & 63)); out += (char)(0x80 | ((cp >> 6) & 63)); out += (char)(0x80 | (cp & 63)); }
                break;
            }
            default: out += c;                                    // \" \\ \/
            }
        }
        wstr w = widen(out), r;
        for (wchar_t c : w) { if (c == L'\n') r += L"\r\n"; else r += c; }
        return r;
    }
    return wstr();
}

static str hex_of(const BYTE* p, size_t n) {
    static const char* d = "0123456789abcdef"; str s;
    for (size_t i = 0; i < n; ++i) { s += d[p[i] >> 4]; s += d[p[i] & 15]; }
    return s;
}
// Builds before the public release kept an encrypted access token in Data\update.ini. Public builds need none: that file
// is deleted on start. An update.ini without one belongs to another program in the same folder.
static void remove_old_token() {
    if (!ini_read(update_ini(), L"Update", L"TokenEnc").empty()) { DeleteFileW(update_ini().c_str()); RemoveDirectoryW(data_dir().c_str()); }
}
// A file with a name Materia uses beside Materia.exe that another program put there: not replaced, not deleted.
static bool others_file(const wstr& name) {
    const wstr p = g_self_dir + name; str d;
    if (!is_file(p) || !read_file(p, d) || d.empty()) return false;
    if (ieq(name, L"version.dll")) return !is_our_loader(p);
    return ieq(name, L"LICENSE.txt") && d.find("GNU GENERAL PUBLIC LICENSE") == str::npos;
}
// Data\update\materia.txt: the version that started the update. An update folder without it, or without the zip that 4.17.0
// and older kept there, is another program's.
static wstr update_mark() { return update_dir() + L"materia.txt"; }
// What an update leaves in Data\update goes. If this is still the version that started it (the power went, say), the files it
// had moved out go back first, over the new ones. False: one of them couldn't go back, so it is kept for the next try.
static bool clean_update_dir() {
    const wstr u = update_dir();
    const std::vector<wstr> zips = list_dir(u, L"Materia*.zip", false);
    str from;
    if (!read_file(update_mark(), from) && zips.empty()) { RemoveDirectoryW(u.c_str()); return true; }
    const bool unfinished = widen(from) == APP_VERSION;
    std::vector<wstr> out; bool ok = true;
    if (is_dir(u + L"old") && !is_link(u + L"old")) walk(u + L"old\\", L"", out, 0);
    for (const wstr& r : out) {
        const wstr dst = g_self_dir + r;
        if (exists(dst) && !unfinished) continue;
        SetFileAttributesW(dst.c_str(), FILE_ATTRIBUTE_NORMAL);
        ok = mkdirs(parent_of(dst)) && MoveFileExW((u + L"old\\" + r).c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING) && ok;
    }
    if (exists(u + L"new")) delete_tree(u + L"new");
    for (const wstr& z : zips) DeleteFileW((u + z).c_str());
    if (!ok) return false;
    if (exists(u + L"old")) delete_tree(u + L"old");
    DeleteFileW(update_mark().c_str());
    RemoveDirectoryW(u.c_str());
    return true;
}

// ---------------------------------------------------------------- HTTP (WinHTTP from System32)
struct WinHttp {
    HMODULE dll = nullptr;
    decltype(&WinHttpOpen) Open; decltype(&WinHttpConnect) Connect; decltype(&WinHttpOpenRequest) OpenRequest;
    decltype(&WinHttpSetTimeouts) SetTimeouts; decltype(&WinHttpSetOption) SetOption; decltype(&WinHttpSendRequest) SendRequest;
    decltype(&WinHttpReceiveResponse) ReceiveResponse; decltype(&WinHttpQueryHeaders) QueryHeaders;
    decltype(&WinHttpReadData) ReadData; decltype(&WinHttpCloseHandle) CloseHandle; decltype(&WinHttpCrackUrl) CrackUrl;
};
static WinHttp load_winhttp() {
    WinHttp w;
    HMODULE d = LoadLibraryExW(L"winhttp.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!d) return w;
#define WH(n) w.n = (decltype(w.n))(void*)GetProcAddress(d, "WinHttp" #n); if (!w.n) return w;
    WH(Open) WH(Connect) WH(OpenRequest) WH(SetTimeouts) WH(SetOption) WH(SendRequest) WH(ReceiveResponse)
    WH(QueryHeaders) WH(ReadData) WH(CloseHandle) WH(CrackUrl)
#undef WH
    w.dll = d;
    return w;
}
static WinHttp* winhttp() {                                                 // loaded once, also when two checks start together
    static WinHttp w = load_winhttp();
    return w.dll ? &w : nullptr;
}
enum { NET_OK, NET_NOCONN, NET_HTTP };
struct HttpResult { int net = NET_NOCONN; DWORD status = 0; str body; };
// One GET with 15 s connect and 60 s read timeouts (quick: 5 and 8, for the check nobody waits for). Redirects are followed by hand.
static HttpResult http_get(wstr url, size_t limit, bool quick = false) {
    HttpResult r;
    WinHttp* w = winhttp();
    if (!w) return r;
    HINTERNET s = w->Open((L"Materia/" + wstr(APP_VERSION)).c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) s = w->Open((L"Materia/" + wstr(APP_VERSION)).c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) return r;
    if (quick) w->SetTimeouts(s, 5000, 5000, 8000, 8000); else w->SetTimeouts(s, 15000, 15000, 60000, 60000);
    for (int hop = 0; hop < 6; ++hop) {
        URL_COMPONENTSW u = { sizeof(u) };
        wchar_t host[256] = L"", path[4096] = L"";
        u.lpszHostName = host; u.dwHostNameLength = 256; u.lpszUrlPath = path; u.dwUrlPathLength = 4096;
        wchar_t extra[4096] = L""; u.lpszExtraInfo = extra; u.dwExtraInfoLength = 4096;
        if (!w->CrackUrl(url.c_str(), 0, 0, &u)) break;
        bool https = u.nScheme == INTERNET_SCHEME_HTTPS;
        HINTERNET c = w->Connect(s, host, u.nPort, 0);
        if (!c) break;
        wstr obj = wstr(path) + extra;
        HINTERNET q = w->OpenRequest(c, L"GET", obj.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, https ? WINHTTP_FLAG_SECURE : 0);
        if (!q) { w->CloseHandle(c); break; }
        DWORD pol = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        w->SetOption(q, WINHTTP_OPTION_REDIRECT_POLICY, &pol, sizeof(pol));
        wstr hdr = L"Accept: application/vnd.github.raw+json\r\nX-GitHub-Api-Version: 2022-11-28\r\n";
        BOOL sent = w->SendRequest(q, hdr.c_str(), (DWORD)-1L, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && w->ReceiveResponse(q, nullptr);
        if (!sent) { w->CloseHandle(q); w->CloseHandle(c); break; }
        DWORD st = 0, n = sizeof(st);
        w->QueryHeaders(q, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &st, &n, WINHTTP_NO_HEADER_INDEX);
        if (st == 301 || st == 302 || st == 303 || st == 307 || st == 308) {
            wchar_t loc[4096] = L""; DWORD ln = sizeof(loc);
            bool have = w->QueryHeaders(q, WINHTTP_QUERY_LOCATION, WINHTTP_HEADER_NAME_BY_INDEX, loc, &ln, WINHTTP_NO_HEADER_INDEX);
            w->CloseHandle(q); w->CloseHandle(c);
            if (!have) { r.net = NET_HTTP; r.status = st; break; }
            wstr next = loc;
            if (https && _wcsnicmp(next.c_str(), L"http:", 5) == 0) { r.net = NET_OK; r.status = st; break; }   // never from https down to http: reported as that answer
            if (next.compare(0, 2, L"//") == 0) next = (https ? L"https:" : L"http:") + next;               // another host, same scheme
            else if (next.compare(0, 1, L"/") == 0) next = (https ? L"https://" : L"http://") + wstr(host) + (u.nPort != (https ? 443 : 80) ? fmt(L":%u", u.nPort) : wstr()) + next;
            url = next;
            continue;
        }
        r.status = st; r.body.clear();
        char buf[16384]; DWORD got = 0; bool ok = true;
        while ((ok = w->ReadData(q, buf, sizeof(buf), &got)) && got) {
            r.body.append(buf, got);
            if (r.body.size() > limit) { ok = false; break; }
        }
        w->CloseHandle(q); w->CloseHandle(c);
        r.net = ok ? NET_OK : NET_NOCONN;
        break;
    }
    w->CloseHandle(s);
    return r;
}
static wstr channel_url(const wstr& file) {
    if (!g_update_base.empty()) return g_update_base + file;
    return L"https://api.github.com/repos/" APP_REPO L"/contents/" + file + L"?ref=builds";
}
static wstr plain_url(const wstr& file) {
    if (!g_update_base.empty()) return g_update_base + L"plain/" + file;
    return L"https://raw.githubusercontent.com/" APP_REPO L"/builds/" + file;
}
static bool github_limited(DWORD status) { return status == 403 || status == 429; }
static const wchar_t* const LIMITED_TEXT = L"GitHub is limiting requests. Try again in an hour.";
// A file on the builds branch. The API comes first because it always has the newest file; the plain address is asked only
// at the API's limit. When that gives no answer either, the limit is the reason to show. A check and a download each read
// one file, so neither asks the API again after it said no.
static HttpResult get_builds_file(const wstr& file, size_t limit, bool quick = false) {
    HttpResult api = http_get(channel_url(file), limit, quick);
    if (api.net != NET_OK || !github_limited(api.status)) return api;
    HttpResult plain = http_get(plain_url(file), limit, quick);
    return plain.net == NET_OK ? plain : api;
}

// ---------------------------------------------------------------- check
enum { UPD_ERROR, UPD_CURRENT, UPD_NEWER };
struct UpdInfo { int result = UPD_ERROR; bool answered = false; wstr version, notes, zip, err; str sha; };
static UpdInfo update_check(bool quick = false) {
    UpdInfo u;
    HttpResult h = get_builds_file(L"latest.json", 1 << 20, quick);
    if (h.net != NET_OK) { u.err = L"No connection to GitHub. Check your internet connection."; return u; }
    u.answered = true;
    if (h.status == 404) { u.err = L"No update is published yet."; return u; }
    if (github_limited(h.status)) { u.err = LIMITED_TEXT; return u; }
    if (h.status != 200) { u.err = fmt(L"GitHub answered %lu. Try again later.", h.status); return u; }
    u.version = json_string(h.body, "version"); u.notes = json_string(h.body, "notes"); u.zip = json_string(h.body, "zip");
    u.sha = narrow(json_string(h.body, "sha256"));
    for (char& c : u.sha) c = (char)tolower((unsigned char)c);
    if (version_parts(u.version).empty()) { u.err = L"The update information is unreadable."; return u; }
    if (version_cmp(u.version, APP_VERSION) <= 0) { u.result = UPD_CURRENT; return u; }
    if (u.zip.empty() || u.zip.find_first_of(L"\\/:") != wstr::npos || u.zip.find(L"..") != wstr::npos || !wild(L"*.zip", u.zip.c_str())) {
        u.err = L"This release has no portable zip."; return u;
    }
    if (u.sha.size() != 64 || u.sha.find_first_not_of("0123456789abcdef") != str::npos) {   // no checksum, no install
        u.err = u.sha.empty() ? L"This release has no checksum, so Materia won't install it." : L"The update's checksum is unreadable."; return u;
    }
    u.result = UPD_NEWER;
    return u;
}

// ---------------------------------------------------------------- zip (stored and deflate)
static unsigned crc32_of(const unsigned char* p, size_t n) {
    static unsigned t[256]; static bool init = false;
    if (!init) { for (unsigned i = 0; i < 256; ++i) { unsigned c = i; for (int k = 0; k < 8; ++k) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1; t[i] = c; } init = true; }
    unsigned c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; ++i) c = t[(c ^ p[i]) & 255] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}
// RFC 1951 inflate (canonical Huffman decoding, one bit at a time).
struct Inflater {
    const unsigned char* in; size_t len, pos = 0; unsigned long long buf = 0; int cnt = 0; bool bad = false;
    std::vector<unsigned char>& out;
    Inflater(const unsigned char* p, size_t n, std::vector<unsigned char>& o) : in(p), len(n), out(o) {}
    int bits(int need) {
        while (cnt < need) { if (pos >= len) { bad = true; return 0; } buf |= (unsigned long long)in[pos++] << cnt; cnt += 8; }
        int v = (int)(buf & ((1ull << need) - 1)); buf >>= need; cnt -= need; return v;
    }
    struct Huff { short count[16]; short symbol[288]; };
    static int build(Huff& h, const short* length, int n) {
        short offs[16];
        for (int l = 0; l < 16; ++l) h.count[l] = 0;
        for (int s = 0; s < n; ++s) h.count[length[s]]++;
        if (h.count[0] == n) return 0;
        int left = 1;
        for (int l = 1; l < 16; ++l) { left <<= 1; left -= h.count[l]; if (left < 0) return left; }
        offs[1] = 0;
        for (int l = 1; l < 15; ++l) offs[l + 1] = offs[l] + h.count[l];
        for (int s = 0; s < n; ++s) if (length[s]) h.symbol[offs[length[s]]++] = (short)s;
        return left;
    }
    int decode(const Huff& h) {
        int code = 0, first = 0, index = 0;
        for (int l = 1; l < 16; ++l) {
            code |= bits(1);
            if (bad) return -1;
            int count = h.count[l];
            if (code - count < first) return h.symbol[index + (code - first)];
            index += count; first += count; first <<= 1; code <<= 1;
        }
        return -1;
    }
    bool codes(const Huff& lc, const Huff& dc) {
        static const short lbase[29] = { 3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258 };
        static const short lext[29]  = { 0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0 };
        static const short dbase[30] = { 1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577 };
        static const short dext[30]  = { 0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13 };
        for (;;) {
            int s = decode(lc);
            if (s < 0) return false;
            if (s < 256) { out.push_back((unsigned char)s); continue; }
            if (s == 256) return true;
            s -= 257;
            if (s >= 29) return false;
            int n = lbase[s] + bits(lext[s]);
            int d = decode(dc);
            if (d < 0 || d >= 30) return false;
            size_t dist = (size_t)(dbase[d] + bits(dext[d]));
            if (bad || dist > out.size()) return false;
            if (out.size() + n > (256u << 20)) return false;
            for (int k = 0; k < n; ++k) out.push_back(out[out.size() - dist]);
        }
    }
    bool stored() {
        buf = 0; cnt = 0;
        if (pos + 4 > len) return false;
        unsigned n = in[pos] | (in[pos + 1] << 8), nn = in[pos + 2] | (in[pos + 3] << 8); pos += 4;
        if (n != (~nn & 0xFFFF) || pos + n > len) return false;
        out.insert(out.end(), in + pos, in + pos + n); pos += n;
        return true;
    }
    bool fixed() {
        static Huff lc, dc; static bool init = false;
        if (!init) {
            short l[288]; int s = 0;
            for (; s < 144; ++s) l[s] = 8;
            for (; s < 256; ++s) l[s] = 9;
            for (; s < 280; ++s) l[s] = 7;
            for (; s < 288; ++s) l[s] = 8;
            build(lc, l, 288);
            for (s = 0; s < 30; ++s) l[s] = 5;
            build(dc, l, 30);
            init = true;
        }
        return codes(lc, dc);
    }
    bool dynamic() {
        static const short order[19] = { 16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15 };
        short l[320]; Huff lc, dc;
        int nlen = bits(5) + 257, ndist = bits(5) + 1, ncode = bits(4) + 4;
        if (bad || nlen > 286 || ndist > 30) return false;
        int i = 0;
        for (; i < ncode; ++i) l[order[i]] = (short)bits(3);
        for (; i < 19; ++i) l[order[i]] = 0;
        if (bad || build(lc, l, 19) != 0) return false;
        i = 0;
        while (i < nlen + ndist) {
            int s = decode(lc);
            if (s < 0) return false;
            if (s < 16) { l[i++] = (short)s; continue; }
            short v = 0; int rep;
            if (s == 16) { if (i == 0) return false; v = l[i - 1]; rep = 3 + bits(2); }
            else if (s == 17) rep = 3 + bits(3);
            else rep = 11 + bits(7);
            if (bad || i + rep > nlen + ndist) return false;
            while (rep--) l[i++] = v;
        }
        if (l[256] == 0) return false;
        int e = build(lc, l, nlen);
        if (e < 0 || (e > 0 && nlen - lc.count[0] != 1)) return false;
        e = build(dc, l + nlen, ndist);
        if (e < 0 || (e > 0 && ndist - dc.count[0] != 1)) return false;
        return codes(lc, dc);
    }
    bool run() {
        int last;
        do {
            last = bits(1); int type = bits(2);
            if (bad) return false;
            bool ok = type == 0 ? stored() : type == 1 ? fixed() : type == 2 ? dynamic() : false;
            if (!ok || bad) return false;
        } while (!last);
        return true;
    }
};
static unsigned rd16(const unsigned char* p) { return p[0] | (p[1] << 8); }
static unsigned rd32(const unsigned char* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((unsigned)p[3] << 24); }
// Unpacks every file of the zip into 'dest' (which ends with '\'). Refuses names that leave the folder.
static bool unzip_to(const str& z, const wstr& dest, std::vector<wstr>& files, wstr& err) {
    const unsigned char* p = (const unsigned char*)z.data(); size_t n = z.size();
    if (n < 22) { err = L"The download is not a zip."; return false; }
    size_t e = n - 22, stop = n > 22 + 65535 ? n - 22 - 65535 : 0;
    while (rd32(p + e) != 0x06054b50) { if (e == stop) { err = L"The download is not a zip."; return false; } --e; }
    unsigned count = rd16(p + e + 10); size_t cd = rd32(p + e + 16);
    for (unsigned i = 0; i < count; ++i) {
        if (cd + 46 > n || rd32(p + cd) != 0x02014b50) { err = L"The zip is damaged."; return false; }
        unsigned flags = rd16(p + cd + 8), method = rd16(p + cd + 10), crc = rd32(p + cd + 16);
        size_t csize = rd32(p + cd + 20), usize = rd32(p + cd + 24), nl = rd16(p + cd + 28), xl = rd16(p + cd + 30), cl = rd16(p + cd + 32);
        size_t lho = rd32(p + cd + 42);
        if (cd + 46 + nl > n) { err = L"The zip is damaged."; return false; }
        str name((const char*)p + cd + 46, nl);
        cd += 46 + nl + xl + cl;
        if (flags & 1) { err = L"The zip is encrypted."; return false; }
        wstr wn = widen(name);                                    // ASCII names (UTF-8 when flag 0x800)
        for (wchar_t& c : wn) if (c == L'/') c = L'\\';
        if (wn.empty() || wn[0] == L'\\' || wn.find(L':') != wstr::npos || (L"\\" + wn + L"\\").find(L"\\..\\") != wstr::npos) {
            err = L"The zip has an unsafe file name."; return false;
        }
        if (wn.back() == L'\\') { mkdirs(dest + wn); continue; }
        if (lho + 30 > n || rd32(p + lho) != 0x04034b50) { err = L"The zip is damaged."; return false; }
        size_t data = lho + 30 + rd16(p + lho + 26) + rd16(p + lho + 28);
        if (data + csize > n || usize > (256u << 20)) { err = L"The zip is damaged."; return false; }
        std::vector<unsigned char> out;
        if (method == 0) out.assign(p + data, p + data + csize);
        else if (method == 8) { out.reserve(usize); Inflater f(p + data, csize, out); if (!f.run()) { err = L"The zip is damaged."; return false; } }
        else { err = L"The zip uses an unsupported compression."; return false; }
        if (out.size() != usize || crc32_of(out.data(), out.size()) != crc) { err = L"The zip is damaged."; return false; }
        wstr path = dest + wn;
        mkdirs(path.substr(0, path.find_last_of(L'\\') + 1));
        if (!write_file(path, str(out.begin(), out.end()))) { err = L"Could not write " + path + L"."; return false; }
        files.push_back(wn);
    }
    return true;
}
static str sha256_hex(const str& data) {
    BCRYPT_ALG_HANDLE a = nullptr; BCRYPT_HASH_HANDLE h = nullptr; unsigned char out[32]; bool ok = false;
    if (BCryptOpenAlgorithmProvider(&a, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0) {
        if (BCryptCreateHash(a, &h, nullptr, 0, nullptr, 0, 0) == 0) {
            ok = BCryptHashData(h, (PUCHAR)data.data(), (ULONG)data.size(), 0) == 0 && BCryptFinishHash(h, out, 32, 0) == 0;
            BCryptDestroyHash(h);
        }
        BCryptCloseAlgorithmProvider(a, 0);
    }
    return ok ? hex_of(out, 32) : str();
}

// ---------------------------------------------------------------- install
// Files Materia never takes from an update zip: the user's settings and folders.
static bool keep_user_path(const wstr& rel) {
    wstr top = rel.substr(0, rel.find(L'\\'));
    return ieq(top, L"Data") || ieq(top, L"Mods") || (rel.find(L'\\') == wstr::npos && (ieq(rel, L"Materia.ini") || ieq(rel, L"materia_cli.log") || ieq(rel, L"Materia.old.exe")));
}
struct Staged { wstr new_dir; std::vector<wstr> files; wstr version; };
// Worker part: download, verify, unpack, back up settings. Nothing in Materia's folder changes yet.
static bool update_download(const UpdInfo& u, Staged& st, wstr& err) {
    HttpResult h = get_builds_file(u.zip, 200u << 20);
    if (h.net != NET_OK) { err = L"The download failed. Check your internet connection."; return false; }
    // Each publish replaces the zip, so a missing one means the offer was already out of date.
    if (h.status == 404) { err = L"A newer version has just replaced this one. Check for updates again in 5 minutes."; return false; }
    if (github_limited(h.status)) { err = LIMITED_TEXT; return false; }
    if (h.status != 200) { err = fmt(L"The download failed (GitHub answered %lu).", h.status); return false; }
    if (sha256_hex(h.body) != u.sha) { err = L"The download doesn't match its checksum. Nothing was changed."; return false; }
    if (!clean_update_dir()) { err = L"Could not put back the files of an update that was cut short (is one of them open?). Nothing else was changed. Try again."; return false; }
    if (!mkdirs(update_dir()) || !write_file(update_mark(), narrow(APP_VERSION))) { err = L"Materia's folder is read-only, so it can't update itself here. Move Materia to a folder you can write to."; return false; }
    wstr nd = update_dir() + L"new\\";
    mkdirs(nd);
    std::vector<wstr> files;
    if (!unzip_to(h.body, nd, files, err)) return false;
    wstr prefix;                                                     // a zip with one top folder: use what is inside
    if (!is_file(nd + L"Materia.exe")) {
        std::vector<wstr> top = list_dir(nd, L"*", true);
        if (top.size() == 1 && is_file(nd + top[0] + L"\\Materia.exe")) prefix = top[0] + L"\\";
        else { err = L"The update has no Materia.exe."; return false; }
    }
    st.new_dir = nd + prefix; st.files.clear(); st.version = u.version;
    for (const wstr& f : files) {
        if (!prefix.empty() && ieq(f.substr(0, prefix.size()), prefix)) { wstr r = f.substr(prefix.size()); if (!keep_user_path(r)) st.files.push_back(r); }
        else if (prefix.empty() && !keep_user_path(f)) st.files.push_back(f);
    }
    // settings backup (kept: the next update replaces it)
    mkdirs(data_dir());
    bool ok = !is_file(app_ini()) || CopyFileW(app_ini().c_str(), (data_dir() + L"settings.pre-update.Materia.ini").c_str(), FALSE);
    if (is_file(g_game + L"ff7r_loader.ini")) ok = CopyFileW((g_game + L"ff7r_loader.ini").c_str(), (data_dir() + L"settings.pre-update.ff7r_loader.ini").c_str(), FALSE) && ok;
    if (!ok) { err = L"Could not back up your settings, so nothing was changed."; return false; }
    return true;
}
// Main-thread part: swap the files and start the new copy. On failure every file is put back.
// extra_args: what the new copy gets after "/updated <pid>". Returns true when the new copy has started.
static bool update_swap_and_start(const Staged& st, const wstr& extra_args, wstr& err) {
    wstr self = g_self_dir + L"Materia.exe", old_exe = g_self_dir + L"Materia.old.exe", keep = update_dir() + L"old\\";
    struct Moved { wstr from, to; };
    std::vector<Moved> undo;                                         // replayed backwards on failure
    std::vector<wstr> placed;
    auto rollback = [&]() {
        for (size_t i = placed.size(); i-- > 0;) { SetFileAttributesW(placed[i].c_str(), FILE_ATTRIBUTE_NORMAL); DeleteFileW(placed[i].c_str()); }
        for (size_t i = undo.size(); i-- > 0;) MoveFileExW(undo[i].to.c_str(), undo[i].from.c_str(), MOVEFILE_REPLACE_EXISTING);
    };
    // The exe goes last: a run that stops in here (the power goes) leaves a Materia.exe that starts and puts the rest right.
    std::vector<wstr> order;
    for (const wstr& f : st.files) if (!ieq(f, L"Materia.exe") && !others_file(f)) order.push_back(f);
    order.push_back(L"Materia.exe");
    for (const wstr& f : order) {
        const bool exe = ieq(f, L"Materia.exe");
        wstr dst = g_self_dir + f, bk = exe ? old_exe : keep + f;
        if (exe && test_stop(L"before-exe")) ExitProcess(99);
        if (is_file(dst)) {
            mkdirs(bk.substr(0, bk.find_last_of(L'\\') + 1));
            SetFileAttributesW(dst.c_str(), FILE_ATTRIBUTE_NORMAL); SetFileAttributesW(bk.c_str(), FILE_ATTRIBUTE_NORMAL);
            if (!MoveFileExW(dst.c_str(), bk.c_str(), MOVEFILE_REPLACE_EXISTING)) { rollback(); err = L"Could not replace " + f + L" (is it open?). Nothing was changed."; return false; }
            undo.push_back({ dst, bk });
        }
        if (test_stop(L"after-first-move")) ExitProcess(99);
        mkdirs(dst.substr(0, dst.find_last_of(L'\\') + 1));
        if (!MoveFileExW((st.new_dir + f).c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED)) {
            rollback(); err = L"Could not copy " + f + L". Nothing was changed."; return false;
        }
        placed.push_back(dst);
    }
    DWORD pid = GetCurrentProcessId();
    HANDLE ev = CreateEventW(nullptr, TRUE, FALSE, fmt(L"Local\\Materia.Updated.%lu", pid).c_str());
    wstr cmd = L"\"" + self + L"\" /updated " + std::to_wstring(pid) + L" " + st.version + (extra_args.empty() ? L"" : L" " + extra_args);
    STARTUPINFOW si = { sizeof(si) }; PROCESS_INFORMATION pi = {};
    if (!ev || !CreateProcessW(self.c_str(), &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, g_self_dir.c_str(), &si, &pi)) {
        if (ev) CloseHandle(ev);
        rollback(); err = L"The new version didn't start. Materia " APP_VERSION L" was put back."; return false;
    }
    HANDLE wait[2] = { ev, pi.hProcess };
    DWORD r = WaitForMultipleObjects(2, wait, FALSE, 30000);
    if (r != WAIT_OBJECT_0) {
        if (r == WAIT_TIMEOUT) { TerminateProcess(pi.hProcess, 1); WaitForSingleObject(pi.hProcess, 5000); }
        CloseHandle(pi.hThread); CloseHandle(pi.hProcess); CloseHandle(ev);
        rollback(); err = L"The new version didn't start. Materia " APP_VERSION L" was put back."; return false;
    }
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess); CloseHandle(ev);
    return true;
}
// The new copy, started with /updated <old pid> <version>: tells the old one it runs, waits for it to exit, then
// removes Materia.old.exe and the update folder. Returns the note shown at startup.
static wstr finish_update(DWORD old_pid, const wstr& version) {
    HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, fmt(L"Local\\Materia.Updated.%lu", old_pid).c_str());
    HANDLE old = OpenProcess(SYNCHRONIZE, FALSE, old_pid);
    if (ev) { SetEvent(ev); CloseHandle(ev); }
    if (old) { WaitForSingleObject(old, 15000); CloseHandle(old); }
    wstr old_exe = g_self_dir + L"Materia.old.exe";
    for (int i = 0; i < 20 && is_file(old_exe); ++i) { SetFileAttributesW(old_exe.c_str(), FILE_ATTRIBUTE_NORMAL); if (!DeleteFileW(old_exe.c_str())) Sleep(250); }
    clean_update_dir();
    if (version_cmp(version, APP_VERSION) != 0) return L"Update finished, but this is Materia " APP_VERSION L".";
    return L"Updated to " APP_VERSION L".";
}
// Leftovers of an update that stopped half way (power cut): an old exe next to a working one, a staging folder.
static void clean_update_leftovers() {
    if (is_file(g_self_dir + L"Materia.old.exe")) { SetFileAttributesW((g_self_dir + L"Materia.old.exe").c_str(), FILE_ATTRIBUTE_NORMAL); DeleteFileW((g_self_dir + L"Materia.old.exe").c_str()); }
    clean_update_dir();
}

// ---------------------------------------------------------------- UI: About, check, install
struct UpdMsg { int kind; UpdInfo info; Staged st; bool ok; wstr err; };       // kind 0 check done, 1 download done, 2 check at startup done
// ---- check at startup. Materia.ini [Update]: AutoCheck=0 when off, LastCheck = Unix time of the last answer (an error from
// GitHub is one too), Newest = the newer version it named.
static const UINT_PTR TIMER_AUTO_CHECK = 1, TIMER_HELD = 2;
static std::vector<UpdMsg*> g_upd_held;                                    // results that came while files were moving
static bool auto_check_on() { return shared_get(L"Update", L"AutoCheck") != L"0"; }
static void set_auto_check(bool on) { shared_put(L"Update", L"AutoCheck", on ? nullptr : L"0"); }
static unsigned long long unix_now() {
    FILETIME f; GetSystemTimeAsFileTime(&f);
    return ((((unsigned long long)f.dwHighDateTime << 32) | f.dwLowDateTime) - 116444736000000000ULL) / 10000000ULL;
}
static bool auto_check_due() {                                              // an unreadable or future time counts as never
    wstr v = shared_get(L"Update", L"LastCheck");
    unsigned long long last = v.size() <= 12 && v.find_first_not_of(L"0123456789") == wstr::npos ? _wcstoui64(v.c_str(), nullptr, 10) : 0, now = unix_now();
    return auto_check_on() && (!last || last > now || now - last >= 24 * 3600);
}
static void answered(const UpdInfo& u) {
    if (u.answered) shared_put(L"Update", L"LastCheck", std::to_wstring(unix_now()).c_str());
    if (u.result != UPD_ERROR) shared_put(L"Update", L"Newest", u.result == UPD_NEWER ? u.version.c_str() : nullptr);
}
static void show_newer(const wstr& version) {                               // the line on About
    set_tone(g_version_line, TONE_INFO);
    SetWindowTextW(g_version_line, (L"Materia " + version + L" is available. You have " APP_VERSION L".").c_str());
    InvalidateRect(g_version_line, nullptr, TRUE);
}
static void announce_newer(const wstr& version) {                           // the line, and a dot on the About tab
    show_newer(version);
    g_about_dot = g_shown != P_ABOUT;
    InvalidateRect(g_nav, nullptr, FALSE);
}
static DWORD WINAPI auto_check_thread(LPVOID) {
    SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN);
    UpdMsg* m = new UpdMsg(); m->kind = 2; m->info = update_check(true);
    if (!PostMessageW(g_main, WM_APP_UPDATE, 0, (LPARAM)m)) delete m;
    return 0;
}
static void schedule_auto_check() {
    wstr known = shared_get(L"Update", L"Newest");                           // found on an earlier start, not installed yet
    if (auto_check_on() && !version_parts(known).empty() && version_cmp(known, APP_VERSION) > 0) announce_newer(known);
    if (!test_env(L"MATERIA_TEST_NO_AUTO_CHECK").empty()) return;
    wstr ms = test_env(L"MATERIA_TEST_AUTO_CHECK_DELAY_MS");
    if (auto_check_due()) SetTimer(g_main, TIMER_AUTO_CHECK, ms.empty() ? 10000 : (UINT)_wtoi(ms.c_str()), nullptr);
}
static void auto_check() {
    if (g_uninstalled || g_upd_busy || !auto_check_due()) return;            // or the user is checking already, or just switched it off
    HANDLE t = CreateThread(nullptr, 0, auto_check_thread, nullptr, 0, nullptr);
    if (t) CloseHandle(t);
}
static wstr auto_check_once() {                                             // --auto-check (tests)
    if (!auto_check_due()) return auto_check_on() ? L"not due" : L"off";
    UpdInfo u = update_check(true); answered(u);
    return u.result == UPD_NEWER ? L"available " + u.version : u.result == UPD_CURRENT ? L"up to date" : u.answered ? L"error" : L"no answer";
}
static DWORD WINAPI update_check_thread(LPVOID) {
    UpdMsg* m = new UpdMsg(); m->kind = 0; m->info = update_check();
    if (!PostMessageW(g_main, WM_APP_UPDATE, 0, (LPARAM)m)) delete m;
    return 0;
}
static DWORD WINAPI update_download_thread(LPVOID p) {
    UpdMsg* m = (UpdMsg*)p; m->kind = 1;
    m->ok = update_download(m->info, m->st, m->err);
    if (!PostMessageW(g_main, WM_APP_UPDATE, 0, (LPARAM)m)) delete m;
    return 0;
}
static void start_update_check() {
    if (g_upd_busy) return;
    g_upd_busy = true;
    set_status(L"Checking for updates...");
    HANDLE t = CreateThread(nullptr, 0, update_check_thread, nullptr, 0, nullptr);
    if (t) CloseHandle(t); else { g_upd_busy = false; set_status(L"Could not start the update check."); }
}
static int task_dialog(HWND h, const wchar_t* main, const wstr& content, const TASKDIALOG_BUTTON* b, int nb, TASKDIALOG_COMMON_BUTTON_FLAGS common,
                       PCWSTR icon, int def) {
    TASKDIALOGCONFIG tc = { sizeof(tc) };
    tc.hwndParent = h; tc.hInstance = g_inst;
    tc.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW;
    tc.pszWindowTitle = APP_TITLE; tc.pszMainInstruction = main; tc.pszContent = content.c_str();
    tc.pButtons = b; tc.cButtons = nb; tc.dwCommonButtons = common; tc.pszMainIcon = icon; tc.nDefaultButton = def;
    int btn = 0;
    td_task_dialog(&tc, &btn, nullptr, nullptr);
    return btn;
}
// Results of the worker threads, on the UI thread.
static void on_update_msg(HWND h, UpdMsg* m) {
    if (m->kind == 2) {
        answered(m->info);
        if (m->info.result == UPD_NEWER && !g_upd_busy) announce_newer(m->info.version);
    } else if (m->kind == 0) {
        g_upd_busy = false;
        const UpdInfo& u = m->info;
        answered(u);
        if (u.result == UPD_NEWER) show_newer(u.version);
        if (u.result == UPD_CURRENT) {
            set_status(L"Materia " APP_VERSION L" is up to date.");
            task_dialog(h, L"Materia is up to date.", L"Version " APP_VERSION L".", nullptr, 0, TDCBF_OK_BUTTON, TD_INFORMATION_ICON);
        } else if (u.result == UPD_ERROR) {
            set_status(L"Update check: " + u.err);
            task_dialog(h, L"Couldn't check for updates.", u.err, nullptr, 0, TDCBF_OK_BUTTON, TD_WARNING_ICON);
        } else {
            set_status(L"Materia " + u.version + L" is available.");
            wstr body = L"You have " APP_VERSION L"." + (u.notes.empty() ? wstr() : L"\r\n\r\n" + u.notes);
            TASKDIALOG_BUTTON b[] = { { 310, L"Install update" }, { 311, L"Not now" } };
            wstr title = L"Materia " + u.version + L" is available.";
            if (task_dialog(h, title.c_str(), body, b, 2, 0, TD_INFORMATION_ICON, 310) == 310) {
                if (g_dirty) {
                    int r = td_message_box(h, L"Save your changes before updating?", APP_TITLE, MB_YESNOCANCEL | MB_ICONQUESTION);
                    if (r == IDCANCEL || (r == IDYES && !do_apply(false))) { delete m; return; }
                }
                UpdMsg* d = new UpdMsg(); d->info = u;
                g_upd_busy = true;
                set_status(L"Downloading Materia " + u.version + L"...");
                HANDLE t = CreateThread(nullptr, 0, update_download_thread, d, 0, nullptr);
                if (t) CloseHandle(t); else { delete d; g_upd_busy = false; set_status(L"Could not start the download."); }
            } else set_status(L"Update not installed.");
        }
    } else {
        g_upd_busy = false;
        wstr err = m->err;
        if (m->ok) {
            set_status(L"Installing Materia " + m->st.version + L"...");
            wstr args = L"--dir \"" + g_game + L".\" --tab " + std::to_wstring(g_shown);
            if (update_swap_and_start(m->st, args, err)) { g_dirty = false; DestroyWindow(h); delete m; return; }
        }
        clean_update_dir();
        set_status(L"Update failed: " + err);
        task_dialog(h, L"The update didn't install.", err, nullptr, 0, TDCBF_OK_BUTTON, TD_WARNING_ICON);
    }
    delete m;
}
// Command line (tests): --check-update / --install-update, with --update-base. Writes results to the CLI log.
static int cli_update(bool install, bool& started) {
    started = false;
    UpdInfo u = update_check();
    if (u.result == UPD_CURRENT) { cli_log(L"update: up to date " APP_VERSION); return 0; }
    if (u.result != UPD_NEWER) { cli_log(L"update: error: " + u.err); return 1; }
    cli_log(L"update: available " + u.version + L" (" + u.zip + L")");
    if (!install) return 0;
    Staged st; wstr err;
    if (!update_download(u, st, err) || !update_swap_and_start(st, L"--dir \"" + g_game + L".\" --status", err)) {
        clean_update_dir();
        cli_log(L"install-update: FAILED: " + err); return 1;
    }
    cli_log(L"install-update: OK, started " + st.version);
    started = true;
    return 0;
}
