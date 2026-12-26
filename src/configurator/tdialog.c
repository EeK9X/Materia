/* Themed message and question dialogs (see tdialog.h). */
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include "tdialog.h"

#include <string.h>
#include <wchar.h>
#define WRAP (DT_WORDBREAK | DT_EDITCONTROL)        /* a path longer than the line breaks too, instead of being cut */

#define TD_MAX 12

typedef struct TdPalette {
    COLORREF page, surface, hover, text, muted, border, accent, accent_fill, on_accent, bad;
} TdPalette;

/* Materia's palette (the main window's, the same as Phosphor and Flatline). */
static const TdPalette kDark = {RGB(30, 33, 39), RGB(40, 44, 52), RGB(52, 57, 67), RGB(238, 241, 245),
                                RGB(166, 174, 187), RGB(118, 127, 141), RGB(74, 166, 255), RGB(36, 113, 204),
                                RGB(255, 255, 255), RGB(245, 120, 120)};
static const TdPalette kLight = {RGB(243, 244, 247), RGB(255, 255, 255), RGB(232, 235, 240), RGB(24, 28, 34),
                                 RGB(84, 91, 103), RGB(128, 136, 150), RGB(0, 103, 201), RGB(0, 103, 201),
                                 RGB(255, 255, 255), RGB(190, 36, 36)};

static int g_dark = 1;
static TdPicker g_picker = NULL;
static int g_chosen[8];
void td_set_picker(TdPicker fn) { g_picker = fn; }
int td_option_chosen(int group) { return group >= 0 && group < 8 ? g_chosen[group] : 0; }

static float g_text_scale = 1.0f;

void td_set_style(int dark, float text_scale)
{
    g_dark = dark ? 1 : 0;
    g_text_scale = text_scale < 0.5f ? 1.0f : text_scale;
}

typedef struct TdItem {
    RECT rc;
    int id, style, choice, tag; /* choice: 1 choice row, 2 link, 3 note, 4 option, 0 footer button */
    int group, sel, pick, first; /* options: group number, selected, picks a folder, first of its group */
    wchar_t text[MAX_PATH];       /* options: the shown text (a picked path replaces the label) */
    const wchar_t *hint;
    const wchar_t *label, *detail;
    RECT r_title, r_detail;
} TdItem;

typedef struct TdDlg {
    HWND hwnd, owner;
    const wchar_t *title, *heading, *text, *check_text;
    int checked, has_check;
    TdItem it[TD_MAX];
    int n;
    int focus, hot, down; /* item index, n = check box, -1 = none */
    int result, done, cancel_id;
    UINT dpi;
    float g;
    HFONT f_text, f_head, f_bold, f_link;
    HWND tip;
    RECT r_head, r_text, r_check;
    int w, h, footer;
    TdPalette p;
} TdDlg;

typedef UINT(WINAPI *DpiForWindowFn)(HWND);
typedef BOOL(WINAPI *AdjustForDpiFn)(LPRECT, DWORD, BOOL, DWORD, UINT);

static UINT dpi_of(HWND h)
{
    static DpiForWindowFn fn = (DpiForWindowFn)-1;
    if (fn == (DpiForWindowFn)-1) fn = (DpiForWindowFn)(void *)GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow");
    if (h && fn) return fn(h);
    HDC dc = GetDC(NULL);
    UINT d = (UINT)GetDeviceCaps(dc, LOGPIXELSX);
    ReleaseDC(NULL, dc);
    return d ? d : 96;
}

static void adjust(RECT *r, DWORD style, DWORD ex, UINT dpi)
{
    static AdjustForDpiFn fn = (AdjustForDpiFn)-1;
    if (fn == (AdjustForDpiFn)-1) fn = (AdjustForDpiFn)(void *)GetProcAddress(GetModuleHandleW(L"user32.dll"), "AdjustWindowRectExForDpi");
    if (fn) fn(r, style, FALSE, ex, dpi);
    else AdjustWindowRectEx(r, style, FALSE, ex);
}

static int px(const TdDlg *d, float dip) { return (int)(dip * d->g + 0.5f); }

static int CALLBACK font_found(const LOGFONTW *lf, const TEXTMETRICW *tm, DWORD type, LPARAM found)
{
    (void)lf; (void)tm; (void)type;
    *(int *)found = 1;
    return 0;
}
/* Windows 11's UI font, Segoe UI Variable, when it is installed. */
int td_has_variable_font(void)
{
    static int known = -1;
    if (known < 0) {
        LOGFONTW lf = { 0 };
        HDC dc = GetDC(NULL);
        known = 0;
        lf.lfCharSet = DEFAULT_CHARSET;
        wcscpy_s(lf.lfFaceName, LF_FACESIZE, L"Segoe UI Variable Text");
        EnumFontFamiliesExW(dc, &lf, font_found, (LPARAM)&known, 0);
        ReleaseDC(NULL, dc);
    }
    return known;
}

static HFONT make_font(const TdDlg *d, float pt, int weight)
{
    int h = -(int)(pt * (float)d->dpi * g_text_scale / 72.0f + 0.5f);
    int floor_px = (int)(10.0f * (float)d->dpi / 96.0f + 0.5f);   /* no text under 10 px at the Windows scale */
    if (-h < floor_px) h = -floor_px;
    return CreateFontW(h, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       CLEARTYPE_QUALITY, DEFAULT_PITCH, td_has_variable_font() ? L"Segoe UI Variable Text" : L"Segoe UI");
}

static void free_fonts(TdDlg *d)
{
    if (d->f_text) DeleteObject(d->f_text);
    if (d->f_head) DeleteObject(d->f_head);
    if (d->f_bold) DeleteObject(d->f_bold);
    if (d->f_link) DeleteObject(d->f_link);
    d->f_text = d->f_head = d->f_bold = d->f_link = NULL;
}

static int text_h(HDC dc, HFONT f, const wchar_t *s, int width)
{
    RECT r = {0, 0, width, 0};
    HGDIOBJ old = SelectObject(dc, f);
    DrawTextW(dc, s, -1, &r, DT_CALCRECT | WRAP | DT_NOPREFIX | DT_EXPANDTABS);
    SelectObject(dc, old);
    return r.bottom;
}

static int text_w(HDC dc, HFONT f, const wchar_t *s)
{
    RECT r = {0, 0, 0, 0};
    HGDIOBJ old = SelectObject(dc, f);
    DrawTextW(dc, s, -1, &r, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, old);
    return r.right;
}

/* Lays everything out at d->dpi for a client width in DIPs. Returns the client height. */
static int layout_at(TdDlg *d, HDC dc, float width_dip)
{
    int i, y, x0 = px(d, 24), cw;
    d->w = px(d, width_dip);
    cw = d->w - 2 * x0;
    y = px(d, 24);
    SetRectEmpty(&d->r_head);
    SetRectEmpty(&d->r_text);
    if (d->heading && *d->heading) {
        int h = text_h(dc, d->f_head, d->heading, cw);
        SetRect(&d->r_head, x0, y, x0 + cw, y + h);
        y += h + px(d, 8);
    }
    if (d->text && *d->text) {
        int h = text_h(dc, d->f_text, d->text, cw);
        SetRect(&d->r_text, x0, y, x0 + cw, y + h);
        y += h + px(d, 8);
    }
    for (i = 0; i < d->n; i++) { /* links, then notes, in order */
        TdItem *t = &d->it[i];
        int h;
        if (t->choice != 2 && t->choice != 3) continue;
        if (t->choice == 2) {
            int w = text_w(dc, d->f_link, t->label);
            h = text_h(dc, d->f_text, t->label, cw);
            SetRect(&t->rc, x0, y, x0 + (w < cw ? w : cw), y + h);
        } else {
            h = text_h(dc, d->f_text, t->label, cw);
            SetRect(&t->rc, x0, y, x0 + cw, y + h);
        }
        y += h + px(d, 8);
    }
    { /* option groups: the group's label in a column, its options stacked beside it */
        int lw = 0, col;
        for (i = 0; i < d->n; i++)
            if (d->it[i].choice == 4 && d->it[i].first) {
                int w = text_w(dc, d->f_bold, d->it[i].detail);
                if (w > lw) lw = w;
            }
        col = x0 + lw + px(d, 12);
        for (i = 0; i < d->n; i++) {
            TdItem *t = &d->it[i];
            int h = text_h(dc, d->f_text, L"Ag", cw) + px(d, 14);
            if (t->choice != 4) continue;
            if (h < px(d, 32)) h = px(d, 32);
            if (t->first) {
                y += px(d, 12);
                SetRect(&t->r_detail, x0, y - px(d, 12), x0 + cw, y - px(d, 12) + 1);  /* divider above the group */
                SetRect(&t->r_title, x0, y, col - px(d, 12), y + h);
            }
            SetRect(&t->rc, col, y, x0 + cw, y + h);
            y += h + px(d, 6);
        }
    }
    y += px(d, 12);
    for (i = 0; i < d->n; i++) {
        TdItem *t = &d->it[i];
        int th, dh, inner = cw - px(d, 48), tagw = t->tag ? text_w(dc, d->f_text, L"Recommended") + px(d, 28) : 0;
        if (t->choice != 1) continue;
        th = text_h(dc, d->f_bold, t->label, inner - tagw);
        dh = text_h(dc, d->f_text, t->detail, inner);
        SetRect(&t->rc, x0, y, x0 + cw, y + px(d, 12) + th + px(d, 2) + dh + px(d, 12));
        SetRect(&t->r_title, x0 + px(d, 16), y + px(d, 12), x0 + px(d, 16) + inner - tagw, y + px(d, 12) + th);
        SetRect(&t->r_detail, x0 + px(d, 16), t->r_title.bottom + px(d, 2), x0 + px(d, 16) + inner, t->r_title.bottom + px(d, 2) + dh);
        y = t->rc.bottom + px(d, 8);
    }
    SetRectEmpty(&d->r_check);
    if (d->has_check) {
        int h = text_h(dc, d->f_text, d->check_text, cw - px(d, 28));
        if (h < px(d, 20)) h = px(d, 20);
        SetRect(&d->r_check, x0, y, x0 + cw, y + h);
        y += h + px(d, 12);
    }
    {
        int buttons = 0;
        for (i = 0; i < d->n; i++) buttons += d->it[i].choice == 0;
        if (!buttons) { d->footer = y + px(d, 12); return d->footer; } /* choice rows only: no empty footer band */
    }
    d->footer = y + px(d, 4);
    {
        int bx = d->w - x0, by = d->footer + px(d, 16), bh = px(d, 32);
        for (i = d->n - 1; i >= 0; i--) {
            TdItem *t = &d->it[i];
            int bw;
            if (t->choice) continue;
            bw = text_w(dc, d->f_text, t->label) + px(d, 32);
            if (bw < px(d, 96)) bw = px(d, 96);
            SetRect(&t->rc, bx - bw, by, bx, by + bh);
            bx -= bw + px(d, 8);
        }
    }
    return d->footer + px(d, 64);
}

static void layout(TdDlg *d)
{
    HDC dc = GetDC(NULL);
    MONITORINFO mi;
    HMONITOR mon;
    POINT pt;
    float width = 440.0f;
    {
        int i;
        for (i = 0; i < d->n; i++)
            if (d->it[i].choice == 4) width = 560.0f;
    }
    int h, room;
    free_fonts(d);
    d->g = (float)d->dpi / 96.0f * g_text_scale;
    d->f_text = make_font(d, 10.5f, FW_NORMAL);   /* 14 px at 100%: Windows 11 body text, as in the main window */
    d->f_head = make_font(d, 13.5f, FW_SEMIBOLD);
    d->f_bold = make_font(d, 10.5f, FW_SEMIBOLD);
    {
        LOGFONTW lf;
        GetObjectW(d->f_text, sizeof(lf), &lf);
        lf.lfUnderline = TRUE;
        d->f_link = CreateFontIndirectW(&lf);
    }
    if (d->hwnd) mon = MonitorFromWindow(d->hwnd, MONITOR_DEFAULTTONEAREST);
    else if (d->owner) mon = MonitorFromWindow(d->owner, MONITOR_DEFAULTTONEAREST);
    else { GetCursorPos(&pt); mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST); }
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(mon, &mi);
    room = (mi.rcWork.bottom - mi.rcWork.top) * 85 / 100;
    /* Long text gets a wider dialog so it stays on the screen. */
    for (;;) {
        h = layout_at(d, dc, width);
        if (h <= room || width >= 900.0f || d->w * 100 / 85 >= mi.rcWork.right - mi.rcWork.left) break;
        width += 160.0f;
    }
    d->h = h;
    ReleaseDC(NULL, dc);
}

static void fill_round(HDC dc, const RECT *r, int radius, COLORREF fill, COLORREF line, int line_w)
{
    HBRUSH b = CreateSolidBrush(fill);
    HPEN p = CreatePen(PS_SOLID, line_w, line);
    HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, p);
    RoundRect(dc, r->left, r->top, r->right, r->bottom, radius, radius);
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(b);
    DeleteObject(p);
}

static void draw_text(HDC dc, HFONT f, COLORREF c, const wchar_t *s, RECT r, UINT flags)
{
    HGDIOBJ old = SelectObject(dc, f);
    SetTextColor(dc, c);
    DrawTextW(dc, s, -1, &r, flags | DT_NOPREFIX);
    SelectObject(dc, old);
}

static void paint(TdDlg *d, HDC out)
{
    RECT cr = {0, 0, d->w, d->h}, fr;
    HDC dc = CreateCompatibleDC(out);
    HBITMAP bm = CreateCompatibleBitmap(out, d->w, d->h);
    HGDIOBJ obm = SelectObject(dc, bm);
    HBRUSH bg = CreateSolidBrush(d->p.surface), foot = CreateSolidBrush(d->p.page);
    const TdPalette *p = &d->p;
    int i;
    FillRect(dc, &cr, bg);
    SetRect(&fr, 0, d->footer, d->w, d->h);
    FillRect(dc, &fr, foot);
    DeleteObject(bg);
    DeleteObject(foot);
    SetBkMode(dc, TRANSPARENT);
    if (!IsRectEmpty(&d->r_head)) draw_text(dc, d->f_head, p->text, d->heading, d->r_head, WRAP);
    if (!IsRectEmpty(&d->r_text)) draw_text(dc, d->f_text, p->text, d->text, d->r_text, WRAP | DT_EXPANDTABS);
    for (i = 0; i < d->n; i++) {
        TdItem *t = &d->it[i];
        int hot = d->hot == i, down = d->down == i && hot, focus = d->focus == i;
        COLORREF fill, line, ink;
        if (t->choice == 4) {
            RECT tr = t->rc, dot;
            int r = px(d, 6), cy = (t->rc.top + t->rc.bottom) / 2, cx = t->rc.left + px(d, 18);
            COLORREF selfill = g_dark ? RGB(30, 53, 80) : RGB(214, 232, 248);
            if (t->first) {
                HBRUSH lb = CreateSolidBrush(p->border);
                FillRect(dc, &t->r_detail, lb);
                DeleteObject(lb);
                draw_text(dc, d->f_bold, p->text, t->detail, t->r_title, DT_SINGLELINE | DT_VCENTER);
            }
            fill_round(dc, &t->rc, px(d, 8), t->sel ? selfill : hot ? p->hover : p->surface, t->sel ? p->accent : hot ? p->text : p->border,
                       px(d, 1) < 1 ? 1 : px(d, 1));
            SetRect(&dot, cx - r, cy - r, cx + r, cy + r);
            {
                HPEN pen = CreatePen(PS_SOLID, t->sel ? px(d, 4) : px(d, 2), t->sel ? p->accent : p->muted);
                HGDIOBJ op = SelectObject(dc, pen), ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
                if (t->sel) InflateRect(&dot, -px(d, 1), -px(d, 1));
                Ellipse(dc, dot.left, dot.top, dot.right, dot.bottom);
                SelectObject(dc, op); SelectObject(dc, ob); DeleteObject(pen);
            }
            tr.left = t->rc.left + px(d, 34);
            tr.right -= px(d, 12);
            if (t->hint) {
                RECT hr = tr;
                int hw = text_w(dc, d->f_text, t->hint);
                draw_text(dc, d->f_text, p->muted, t->hint, hr, DT_SINGLELINE | DT_VCENTER | DT_RIGHT);
                tr.right -= hw + px(d, 12);
            }
            draw_text(dc, d->f_text, p->text, t->text, tr, DT_SINGLELINE | DT_VCENTER | DT_PATH_ELLIPSIS);
        } else if (t->choice == 2) {
            draw_text(dc, d->f_link, p->accent, t->label, t->rc, WRAP);
        } else if (t->choice == 3) {
            draw_text(dc, d->f_text, p->muted, t->label, t->rc, WRAP);
        } else if (t->choice) {
            fill = down ? p->page : hot ? p->hover : p->surface;
            line = t->style == TD_DANGER ? p->bad : hot ? p->text : p->border;
            fill_round(dc, &t->rc, px(d, 8), fill, line, px(d, 1) < 1 ? 1 : px(d, 1));
            draw_text(dc, d->f_bold, t->style == TD_DANGER ? p->bad : p->text, t->label, t->r_title, WRAP);
            draw_text(dc, d->f_text, p->muted, t->detail, t->r_detail, WRAP);
            if (t->tag) { /* "Recommended" pill at the top right */
                RECT g;
                int tw = 0;
                HDC mdc = dc;
                HGDIOBJ old = SelectObject(mdc, d->f_text);
                SIZE sz;
                GetTextExtentPoint32W(mdc, L"Recommended", 11, &sz);
                SelectObject(mdc, old);
                tw = sz.cx + px(d, 16);
                SetRect(&g, t->rc.right - px(d, 12) - tw, t->r_title.top, t->rc.right - px(d, 12), t->r_title.top + sz.cy + px(d, 4));
                fill_round(dc, &g, px(d, 10), p->accent_fill, p->accent_fill, 1);
                draw_text(dc, d->f_text, p->on_accent, L"Recommended", g, DT_SINGLELINE | DT_CENTER | DT_VCENTER);
            }
        } else {
            int primary = t->style == TD_PRIMARY;
            fill = primary ? p->accent_fill : hot ? p->hover : p->surface;
            if (primary && hot) fill = down ? RGB(30, 96, 176) : RGB(48, 128, 222);
            line = t->style == TD_DANGER ? p->bad : primary ? p->accent_fill : p->border;
            ink = primary ? p->on_accent : t->style == TD_DANGER ? p->bad : p->text;
            fill_round(dc, &t->rc, px(d, 6), fill, line, px(d, 1) < 1 ? 1 : px(d, 1));
            draw_text(dc, d->f_text, ink, t->label, t->rc, DT_SINGLELINE | DT_CENTER | DT_VCENTER);
        }
        if (focus) {
            RECT f = t->rc;
            HGDIOBJ ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
            HPEN pen = CreatePen(PS_SOLID, px(d, 2) < 2 ? 2 : px(d, 2), p->accent);
            HGDIOBJ op = SelectObject(dc, pen);
            InflateRect(&f, px(d, 3), px(d, 3));
            RoundRect(dc, f.left, f.top, f.right, f.bottom, px(d, 10), px(d, 10));
            SelectObject(dc, op);
            SelectObject(dc, ob);
            DeleteObject(pen);
        }
    }
    if (d->has_check) {
        int bs = px(d, 18), top = d->r_check.top + px(d, 1);
        RECT box = {d->r_check.left, top, d->r_check.left + bs, top + bs};
        RECT tr = d->r_check;
        tr.left += bs + px(d, 10);
        fill_round(dc, &box, px(d, 4), d->checked ? p->accent_fill : p->surface,
                   d->checked ? p->accent_fill : (d->hot == d->n ? p->text : p->muted), px(d, 1) < 1 ? 1 : px(d, 1));
        if (d->checked) {
            HPEN pen = CreatePen(PS_SOLID, px(d, 2) < 2 ? 2 : px(d, 2), p->on_accent);
            HGDIOBJ op = SelectObject(dc, pen);
            MoveToEx(dc, box.left + bs * 4 / 18, box.top + bs * 9 / 18, NULL);
            LineTo(dc, box.left + bs * 8 / 18, box.top + bs * 13 / 18);
            LineTo(dc, box.left + bs * 14 / 18, box.top + bs * 5 / 18);
            SelectObject(dc, op);
            DeleteObject(pen);
        }
        draw_text(dc, d->f_text, p->text, d->check_text, tr, WRAP);
        if (d->focus == d->n) {
            RECT f = box;
            HGDIOBJ ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
            HPEN pen = CreatePen(PS_SOLID, px(d, 2) < 2 ? 2 : px(d, 2), p->accent);
            HGDIOBJ op = SelectObject(dc, pen);
            InflateRect(&f, px(d, 3), px(d, 3));
            RoundRect(dc, f.left, f.top, f.right, f.bottom, px(d, 8), px(d, 8));
            SelectObject(dc, op);
            SelectObject(dc, ob);
            DeleteObject(pen);
        }
    }
    BitBlt(out, 0, 0, d->w, d->h, dc, 0, 0, SRCCOPY);
    SelectObject(dc, obm);
    DeleteObject(bm);
    DeleteDC(dc);
}

static int hit(const TdDlg *d, POINT pt)
{
    int i;
    for (i = 0; i < d->n; i++)
        if (d->it[i].choice != 3 && PtInRect(&d->it[i].rc, pt)) return i;
    if (d->has_check && PtInRect(&d->r_check, pt)) return d->n;
    return -1;
}

static void finish(TdDlg *d, int id)
{
    d->result = id;
    d->done = 1;
}

static void activate(TdDlg *d, int i)
{
    if (i == d->n && d->has_check) {
        d->checked = !d->checked;
        InvalidateRect(d->hwnd, NULL, FALSE);
    } else if (i >= 0 && i < d->n && d->it[i].choice == 4) {
        TdItem *t = &d->it[i];
        int k;
        if (t->pick) {
            wchar_t path[MAX_PATH] = L"";
            if (!g_picker || !g_picker(d->hwnd, t->id, path, MAX_PATH) || !path[0]) return;
            lstrcpynW(t->text, path, MAX_PATH);
        }
        for (k = 0; k < d->n; k++)
            if (d->it[k].choice == 4 && d->it[k].group == t->group) d->it[k].sel = k == i;
        InvalidateRect(d->hwnd, NULL, FALSE);
    } else if (i >= 0 && i < d->n && d->it[i].choice == 2) {
        if (d->it[i].detail) ShellExecuteW(d->hwnd, L"open", d->it[i].detail, NULL, NULL, SW_SHOWNORMAL);
    } else if (i >= 0 && i < d->n) {
        finish(d, d->it[i].id);
    }
}

static void copy_text(TdDlg *d)
{
    size_t cap = 64, len;
    int i;
    wchar_t *buf;
    HGLOBAL mem;
    if (d->title) cap += wcslen(d->title);
    if (d->heading) cap += wcslen(d->heading);
    if (d->text) cap += wcslen(d->text);
    for (i = 0; i < d->n; i++) cap += wcslen(d->it[i].label) + (d->it[i].detail ? wcslen(d->it[i].detail) : 0) + wcslen(d->it[i].text) + 16;
    mem = GlobalAlloc(GMEM_MOVEABLE, cap * sizeof(wchar_t));
    if (!mem) return;
    buf = (wchar_t *)GlobalLock(mem);
    buf[0] = 0;
    if (d->title) { wcscat(buf, d->title); wcscat(buf, L"\r\n\r\n"); }
    if (d->heading && *d->heading) { wcscat(buf, d->heading); wcscat(buf, L"\r\n\r\n"); }
    if (d->text && *d->text) { wcscat(buf, d->text); wcscat(buf, L"\r\n\r\n"); }
    for (i = 0; i < d->n; i++)
        if (d->it[i].choice == 2 || d->it[i].choice == 3) { wcscat(buf, d->it[i].label); wcscat(buf, L"\r\n"); }
    for (i = 0; i < d->n; i++)
        if (d->it[i].choice == 4) {
            if (d->it[i].first) { wcscat(buf, d->it[i].detail); wcscat(buf, L":\r\n"); }
            wcscat(buf, d->it[i].sel ? L"  (x) " : L"  ( ) ");
            wcscat(buf, d->it[i].text);
            wcscat(buf, L"\r\n");
        }
    for (i = 0; i < d->n; i++) {
        if (d->it[i].choice >= 2) continue;
        wcscat(buf, L"[");
        wcscat(buf, d->it[i].label);
        wcscat(buf, L"] ");
        if (d->it[i].detail && *d->it[i].detail) { wcscat(buf, d->it[i].detail); wcscat(buf, L"\r\n"); }     /* a row's second line */
    }
    len = wcslen(buf);
    while (len && buf[len - 1] == L' ') buf[--len] = 0;
    GlobalUnlock(mem);
    if (OpenClipboard(d->hwnd)) {
        EmptyClipboard();
        if (!SetClipboardData(CF_UNICODETEXT, mem)) GlobalFree(mem);
        CloseClipboard();
    } else {
        GlobalFree(mem);
    }
}

static void move_focus(TdDlg *d, int step)
{
    int count = d->n + (d->has_check ? 1 : 0), k;
    if (count <= 0) return;
    for (k = 0; k < count; k++) { /* notes take no focus */
        d->focus = ((d->focus < 0 ? 0 : d->focus) + step + count) % count;
        if (d->focus >= d->n || d->it[d->focus].choice != 3) break;
    }
    InvalidateRect(d->hwnd, NULL, FALSE);
}

/* uxtheme.dll is not linked, so that Windows can't load one lying beside the exe before the app runs. */
static void set_window_theme(HWND h, LPCWSTR app, LPCWSTR ids)
{
    typedef HRESULT(WINAPI * SetThemeFn)(HWND, LPCWSTR, LPCWSTR);
    static SetThemeFn fn = (SetThemeFn)-1;
    if (fn == (SetThemeFn)-1) {
        HMODULE m = LoadLibraryExW(L"uxtheme.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
        fn = m ? (SetThemeFn)(void *)GetProcAddress(m, "SetWindowTheme") : NULL;
    }
    if (fn) fn(h, app, ids);
}

static void set_dark_frame(HWND h, int dark)
{
    typedef HRESULT(WINAPI * DwmSetFn)(HWND, DWORD, LPCVOID, DWORD);
    static DwmSetFn fn = (DwmSetFn)-1;
    BOOL v = dark ? TRUE : FALSE;
    if (fn == (DwmSetFn)-1) {
        HMODULE m = LoadLibraryW(L"dwmapi.dll");
        fn = m ? (DwmSetFn)(void *)GetProcAddress(m, "DwmSetWindowAttribute") : NULL;
    }
    if (fn && FAILED(fn(h, 20, &v, sizeof(v)))) fn(h, 19, &v, sizeof(v)); /* DWMWA_USE_IMMERSIVE_DARK_MODE */
}

/* "Opens ko-fi.com/eek9x in your browser" tooltips on links, in the dialog's palette. */
static void add_link_tips(TdDlg *d)
{
    static wchar_t texts[TD_MAX][300];
    int i;
    for (i = 0; i < d->n; i++) {
        TOOLINFOW ti;
        const wchar_t *u;
        if (d->it[i].choice != 2 || !d->it[i].detail) continue;
        if (!d->tip) {
            RECT mg;
            d->tip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, NULL, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, 0, 0, 0, 0,
                                     d->hwnd, NULL, GetModuleHandleW(NULL), NULL);
            if (!d->tip) return;
            set_window_theme(d->tip, L"", L"");
            SendMessageW(d->tip, TTM_SETTIPBKCOLOR, d->p.surface, 0);
            SendMessageW(d->tip, TTM_SETTIPTEXTCOLOR, d->p.text, 0);
            SetRect(&mg, px(d, 8), px(d, 5), px(d, 8), px(d, 5));
            SendMessageW(d->tip, TTM_SETMARGIN, 0, (LPARAM)&mg);
            SendMessageW(d->tip, WM_SETFONT, (WPARAM)d->f_text, FALSE);
            SendMessageW(d->tip, TTM_SETDELAYTIME, TTDT_INITIAL, 500);
        }
        u = d->it[i].detail;
        if (!wcsncmp(u, L"https://", 8)) u += 8;
        lstrcpynW(texts[i], L"Opens ", 300);
        wcsncat(texts[i], u, 250);
        wcsncat(texts[i], L" in your browser", 20);
        memset(&ti, 0, sizeof(ti));
        ti.cbSize = sizeof(ti);
        ti.uFlags = TTF_SUBCLASS;
        ti.hwnd = d->hwnd;
        ti.uId = (UINT_PTR)(i + 1);
        ti.rect = d->it[i].rc;
        ti.lpszText = texts[i];
        SendMessageW(d->tip, TTM_ADDTOOLW, 0, (LPARAM)&ti);
    }
}

#define TD_STYLE (WS_POPUP | WS_CAPTION | WS_SYSMENU)
#define TD_EXSTYLE (WS_EX_DLGMODALFRAME | WS_EX_TOPMOST)

static LRESULT CALLBACK td_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    TdDlg *d = (TdDlg *)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (m == WM_NCCREATE) {
        d = (TdDlg *)((CREATESTRUCTW *)l)->lpCreateParams;
        d->hwnd = h;
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)d);
    }
    if (!d) return DefWindowProcW(h, m, w, l);
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        paint(d, dc);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_MOUSEMOVE: {
        POINT pt = {(short)LOWORD(l), (short)HIWORD(l)};
        int ht = hit(d, pt);
        TRACKMOUSEEVENT tme = {sizeof(tme), TME_LEAVE, h, 0};
        TrackMouseEvent(&tme);
        if (ht != d->hot) { d->hot = ht; InvalidateRect(h, NULL, FALSE); }
        SetCursor(LoadCursorW(NULL, MAKEINTRESOURCEW(ht >= 0 ? 32649 : 32512)));
        return 0;
    }
    case WM_MOUSELEAVE:
        d->hot = -1;
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(l) == HTCLIENT) return TRUE;
        break;
    case WM_LBUTTONDOWN: {
        POINT pt = {(short)LOWORD(l), (short)HIWORD(l)};
        d->down = hit(d, pt);
        if (d->down >= 0) { d->focus = d->down; SetCapture(h); }
        InvalidateRect(h, NULL, FALSE);
        return 0;
    }
    case WM_LBUTTONUP: {
        POINT pt = {(short)LOWORD(l), (short)HIWORD(l)};
        int was = d->down;
        d->down = -1;
        if (GetCapture() == h) ReleaseCapture();
        InvalidateRect(h, NULL, FALSE);
        if (was >= 0 && hit(d, pt) == was) activate(d, was);
        return 0;
    }
    case WM_KEYDOWN:
        if (w == VK_TAB) move_focus(d, GetKeyState(VK_SHIFT) < 0 ? -1 : 1);
        else if (w == VK_LEFT || w == VK_UP) move_focus(d, -1);
        else if (w == VK_RIGHT || w == VK_DOWN) move_focus(d, 1);
        else if (w == VK_RETURN || w == VK_SPACE) activate(d, d->focus);
        else if (w == VK_ESCAPE) finish(d, d->cancel_id);
        else if (w == 'C' && GetKeyState(VK_CONTROL) < 0) copy_text(d);
        return 0;
    case WM_COPY:
        copy_text(d);
        return 0;
    case WM_COMMAND: {
        int id = LOWORD(w), i;
        for (i = 0; i < d->n; i++)
            if (d->it[i].id == id && d->it[i].choice == 4) { activate(d, i); return 0; }
        for (i = 0; i < d->n; i++)
            if (d->it[i].id == id && d->it[i].choice < 2) { finish(d, id); return 0; }
        if (id == d->cancel_id || id == IDCANCEL) finish(d, d->cancel_id);
        return 0;
    }
    case WM_CLOSE:
        finish(d, d->cancel_id);
        return 0;
    case WM_DPICHANGED: {
        RECT *s = (RECT *)l, r;
        d->dpi = HIWORD(w);
        layout(d);
        SetRect(&r, 0, 0, d->w, d->h);
        adjust(&r, TD_STYLE, TD_EXSTYLE, d->dpi);
        SetWindowPos(h, NULL, s->left, s->top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
        InvalidateRect(h, NULL, FALSE);
        return 0;
    }
    }
    return DefWindowProcW(h, m, w, l);
}

int td_show(HWND owner, const wchar_t *title, const wchar_t *heading, const wchar_t *text, const TdButton *buttons,
            int n, int default_id, int cancel_id, const wchar_t *check_text, int *check)
{
    static ATOM cls = 0;
    TdDlg d;
    RECT r, ref;
    MSG msg;
    int i, x, y, quit = 0;
    WPARAM quit_code = 0;
    HWND root = owner ? GetAncestor(owner, GA_ROOT) : NULL;
    memset(&d, 0, sizeof(d));
    if (!cls) {
        WNDCLASSEXW wc;
        memset(&wc, 0, sizeof(wc));
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = td_proc;
        wc.hInstance = GetModuleHandleW(NULL);
        wc.hCursor = LoadCursorW(NULL, MAKEINTRESOURCEW(32512));
        wc.lpszClassName = L"TDialog";
        cls = RegisterClassExW(&wc);
    }
    if (n > TD_MAX) n = TD_MAX;
    d.owner = root;
    d.title = title;
    d.heading = heading;
    d.text = text;
    d.check_text = check_text;
    d.has_check = check_text != NULL;
    d.checked = check ? *check : 0;
    d.cancel_id = cancel_id;
    d.p = g_dark ? kDark : kLight;
    d.hot = d.down = -1;
    d.focus = 0;
    /* Links and notes, then choice rows, then the footer buttons, so Tab follows the reading order. */
    for (i = 0; i < n; i++)
        if (buttons[i].style == TD_LINK || buttons[i].style == TD_NOTE) {
            d.it[d.n].id = buttons[i].id; d.it[d.n].label = buttons[i].label; d.it[d.n].detail = buttons[i].detail;
            d.it[d.n].style = buttons[i].style; d.it[d.n].choice = buttons[i].style == TD_LINK ? 2 : 3; d.n++;
        }
    { /* option groups, in order */
        int g = -1;
        const wchar_t *last = NULL;
        for (i = 0; i < n && d.n < TD_MAX; i++) {
            TdItem *t;
            const wchar_t *tab;
            if ((buttons[i].style & 0x0F) != TD_OPTION) continue;
            t = &d.it[d.n++];
            t->id = buttons[i].id; t->label = buttons[i].label; t->detail = buttons[i].detail ? buttons[i].detail : L"";
            t->style = TD_OPTION; t->choice = 4; t->sel = (buttons[i].style & TD_SEL) != 0; t->pick = (buttons[i].style & TD_PICK) != 0;
            t->first = !last || wcscmp(last, t->detail) != 0;
            if (t->first) g++;
            last = t->detail;
            t->group = g;
            lstrcpynW(t->text, t->label, MAX_PATH);
            tab = wcschr(t->text, L'\t');
            if (tab) { t->text[tab - t->text] = 0; t->hint = wcschr(t->label, L'\t') + 1; }
        }
    }
    for (i = 0; i < n; i++)
        if (buttons[i].detail && buttons[i].style != TD_LINK && buttons[i].style != TD_NOTE && (buttons[i].style & 0x0F) != TD_OPTION) {
            d.it[d.n].id = buttons[i].id; d.it[d.n].label = buttons[i].label; d.it[d.n].detail = buttons[i].detail;
            d.it[d.n].style = buttons[i].style & 0x0F; d.it[d.n].tag = (buttons[i].style & TD_TAG) != 0; d.it[d.n].choice = 1; d.n++;
        }
    for (i = 0; i < n; i++)
        if (!buttons[i].detail && buttons[i].style != TD_LINK && buttons[i].style != TD_NOTE && (buttons[i].style & 0x0F) != TD_OPTION) {
            d.it[d.n].id = buttons[i].id; d.it[d.n].label = buttons[i].label; d.it[d.n].detail = NULL;
            d.it[d.n].style = buttons[i].style & 0x0F; d.it[d.n].choice = 0; d.n++;
        }
    for (i = 0; i < d.n && d.it[i].choice == 3; i++) d.focus = i + 1;
    for (i = 0; i < d.n; i++)
        if (d.it[i].id == default_id) d.focus = i;
    d.dpi = dpi_of(root);
    layout(&d);
    SetRect(&r, 0, 0, d.w, d.h);
    adjust(&r, TD_STYLE, TD_EXSTYLE, d.dpi);
    if (root && IsWindowVisible(root) && !IsIconic(root)) {
        GetWindowRect(root, &ref);
    } else {
        MONITORINFO mi;
        POINT pt;
        GetCursorPos(&pt);
        mi.cbSize = sizeof(mi);
        GetMonitorInfoW(MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST), &mi);
        ref = mi.rcWork;
    }
    x = (ref.left + ref.right - (r.right - r.left)) / 2;
    y = (ref.top + ref.bottom - (r.bottom - r.top)) / 2;
    {
        MONITORINFO mi;
        mi.cbSize = sizeof(mi);
        GetMonitorInfoW(MonitorFromRect(&ref, MONITOR_DEFAULTTONEAREST), &mi);
        if (x + (r.right - r.left) > mi.rcWork.right) x = mi.rcWork.right - (r.right - r.left);
        if (y + (r.bottom - r.top) > mi.rcWork.bottom) y = mi.rcWork.bottom - (r.bottom - r.top);
        if (x < mi.rcWork.left) x = mi.rcWork.left;
        if (y < mi.rcWork.top) y = mi.rcWork.top;
    }
    if (!CreateWindowExW(TD_EXSTYLE, L"TDialog", title ? title : L"", TD_STYLE, x, y, r.right - r.left, r.bottom - r.top,
                         root, NULL, GetModuleHandleW(NULL), &d)) {
        free_fonts(&d);
        return cancel_id;
    }
    set_dark_frame(d.hwnd, g_dark);
    add_link_tips(&d);
    if (root) EnableWindow(root, FALSE);
    ShowWindow(d.hwnd, SW_SHOW);
    SetForegroundWindow(d.hwnd);
    SetFocus(d.hwnd);
    while (!d.done) {
        int got = GetMessageW(&msg, NULL, 0, 0);
        if (got <= 0) {
            quit = got == 0;
            quit_code = msg.wParam;
            if (!d.done) finish(&d, cancel_id);
            break;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    memset(g_chosen, 0, sizeof(g_chosen));
    for (i = 0; i < d.n; i++)
        if (d.it[i].choice == 4 && d.it[i].sel && d.it[i].group < 8) g_chosen[d.it[i].group] = d.it[i].id;
    if (root) EnableWindow(root, TRUE);
    DestroyWindow(d.hwnd);
    if (root) SetActiveWindow(root);
    free_fonts(&d);
    if (quit) PostQuitMessage((int)quit_code);
    if (check) *check = d.checked;
    return d.result;
}

int td_buttons_for_type(UINT type, int ids[3], int *default_id, int *cancel_id)
{
    int n, def;
    switch (type & MB_TYPEMASK) {
    case MB_OKCANCEL: ids[0] = IDOK; ids[1] = IDCANCEL; n = 2; *cancel_id = IDCANCEL; break;
    case MB_YESNO: ids[0] = IDYES; ids[1] = IDNO; n = 2; *cancel_id = IDNO; break;
    case MB_YESNOCANCEL: ids[0] = IDYES; ids[1] = IDNO; ids[2] = IDCANCEL; n = 3; *cancel_id = IDCANCEL; break;
    case MB_RETRYCANCEL: ids[0] = IDRETRY; ids[1] = IDCANCEL; n = 2; *cancel_id = IDCANCEL; break;
    case MB_ABORTRETRYIGNORE: ids[0] = IDABORT; ids[1] = IDRETRY; ids[2] = IDIGNORE; n = 3; *cancel_id = IDABORT; break;
    default: ids[0] = IDOK; n = 1; *cancel_id = IDOK; break;
    }
    def = (type & MB_DEFMASK) == MB_DEFBUTTON2 ? 1 : (type & MB_DEFMASK) == MB_DEFBUTTON3 ? 2 : 0;
    *default_id = ids[def < n ? def : 0];
    return n;
}

static const wchar_t *label_for(int id)
{
    switch (id) {
    case IDOK: return L"OK";
    case IDCANCEL: return L"Cancel";
    case IDYES: return L"Yes";
    case IDNO: return L"No";
    case IDRETRY: return L"Try again";
    case IDABORT: return L"Stop";
    case IDIGNORE: return L"Ignore";
    }
    return L"OK";
}

int td_message_box(HWND owner, const wchar_t *text, const wchar_t *title, UINT type)
{
    int ids[3], def, cancel, n, i;
    TdButton b[3];
    n = td_buttons_for_type(type, ids, &def, &cancel);
    for (i = 0; i < n; i++) {
        b[i].id = ids[i];
        b[i].label = label_for(ids[i]);
        b[i].detail = NULL;
        b[i].style = ids[i] == def ? TD_PRIMARY : TD_NORMAL;
    }
    return td_show(owner, title, NULL, text, b, n, def, cancel, NULL, NULL);
}

HRESULT td_task_dialog(const TASKDIALOGCONFIG *c, int *pressed, int *radio, BOOL *verified)
{
    static const struct { DWORD flag; int id; const wchar_t *label; } common[] = {
        {TDCBF_OK_BUTTON, IDOK, L"OK"},         {TDCBF_YES_BUTTON, IDYES, L"Yes"},
        {TDCBF_NO_BUTTON, IDNO, L"No"},         {TDCBF_RETRY_BUTTON, IDRETRY, L"Try again"},
        {TDCBF_CANCEL_BUTTON, IDCANCEL, L"Cancel"}, {TDCBF_CLOSE_BUTTON, IDCLOSE, L"Close"}};
    static wchar_t labels[TD_MAX][512];
    TdButton b[TD_MAX];
    int n = 0, i, def, cancel = 0, r, check;
    const int links = (c->dwFlags & TDF_USE_COMMAND_LINKS) != 0;
    const wchar_t *title = IS_INTRESOURCE(c->pszWindowTitle) ? NULL : c->pszWindowTitle;
    const wchar_t *head = IS_INTRESOURCE(c->pszMainInstruction) ? NULL : c->pszMainInstruction;
    const wchar_t *text = IS_INTRESOURCE(c->pszContent) ? NULL : c->pszContent;
    const wchar_t *vtext = IS_INTRESOURCE(c->pszVerificationText) ? NULL : c->pszVerificationText;
    for (i = 0; i < (int)c->cButtons && n < TD_MAX; i++) {
        const wchar_t *s = c->pButtons[i].pszButtonText, *nl = links ? wcschr(s, L'\n') : NULL;
        lstrcpynW(labels[n], s, 512);
        if (nl && nl - s < 512) labels[n][nl - s] = 0;
        b[n].id = c->pButtons[i].nButtonID;
        b[n].label = labels[n];
        b[n].detail = links ? (nl ? nl + 1 : L"") : NULL;
        b[n].style = TD_NORMAL;
        n++;
    }
    for (i = 0; i < (int)(sizeof(common) / sizeof(common[0])) && n < TD_MAX; i++)
        if (c->dwCommonButtons & common[i].flag) {
            b[n].id = common[i].id; b[n].label = common[i].label; b[n].detail = NULL; b[n].style = TD_NORMAL;
            if (common[i].id == IDCANCEL || (common[i].id == IDCLOSE && !cancel)) cancel = common[i].id;
            n++;
        }
    if (n == 0) { b[0].id = IDOK; b[0].label = L"OK"; b[0].detail = NULL; b[0].style = TD_NORMAL; n = 1; }
    if (!cancel) {
        cancel = (c->dwFlags & TDF_ALLOW_DIALOG_CANCELLATION) ? IDCANCEL : b[n - 1].id;
        if (n == 1) cancel = b[0].id;
    }
    def = c->nDefaultButton ? c->nDefaultButton : b[0].id;
    for (i = 0; i < n; i++)
        if (b[i].id == def && !b[i].detail) b[i].style = TD_PRIMARY;
    check = (c->dwFlags & TDF_VERIFICATION_FLAG_CHECKED) ? 1 : 0;
    r = td_show(c->hwndParent, title, head, text, b, n, def, cancel, vtext, vtext ? &check : NULL);
    if (pressed) *pressed = r;
    if (radio) *radio = 0;
    if (verified) *verified = check ? TRUE : FALSE;
    return S_OK;
}
