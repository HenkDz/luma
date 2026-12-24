// Luma - Windows adapter for the Blood engine. No service or persistent database.
#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <psapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>

typedef uint32_t U;
typedef uint64_t Q;
#define DIR 0x80000000u
#define ALL 0xffffffffu
#define MAXN 64000000u
#define CAP 32768
#define TILES 96
#define DONE (WM_APP + 2)
#define len(a) (sizeof(a) / sizeof(*a))
extern Q lens_total(U *, size_t, Q *, size_t, U *, size_t);
extern U lens_query(U *, size_t, U *, size_t, char *, size_t, Q *, size_t, char *, size_t, U, U *,
                    size_t);
extern U lens_sort(Q *, size_t, U *, size_t, U *, size_t);
extern U lens_map(U *, size_t, Q *, size_t, U *, size_t, U, U);
static struct {
    U *par, *off, *files, *ids, *tmp;
    Q *size, *disk;
    char *pool;
    U n, used, capacity, committed, hits, errors, links;
    int limited;
    WCHAR root[CAP];
} db;
static volatile LONG stop;
static LARGE_INTEGER hz;
static double scanMs, queryMs;
static HWND app, list, pathBox, edit, status, tabs[2], up, refresh, pick, scope;
static HFONT font, bold;
static RECT map, box[TILES];
static U nt, dir;
// Live rows distinguish pending descendants from active workers.
static int tree, sortBy, reverse, busy, queued, rescan;
static WCHAR nextPath[CAP];
static struct {
    int hierarchy, scan, order, reverse;
    U scope;
    char query[4096];
} job;
static double now(void) {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return 1000.0 * t.QuadPart / hz.QuadPart;
}
static void release(void *p) {
    if (p)
        VirtualFree(p, 0, MEM_RELEASE);
}
static void reset(void) {
    release(db.par);
    release(db.off);
    release(db.files);
    release(db.ids);
    release(db.tmp);
    release(db.size);
    release(db.disk);
    release(db.pool);
    ZeroMemory(&db, sizeof db);
}
static void *reserve(size_t n) { return VirtualAlloc(NULL, n, MEM_RESERVE, PAGE_READWRITE); }
static int commit(void *p, size_t start, size_t end) {
    return p && (start >= end ||
                 VirtualAlloc((char *)p + start, end - start, MEM_COMMIT, PAGE_READWRITE) != NULL);
}
static int grow(U bytes) {
    if (db.n >= MAXN || bytes > 0xfffe0000u - db.used)
        return 0;
    if (db.n == db.capacity) {
        size_t a = db.capacity, b = a + 16384;
        if (!a) {
            db.par = reserve(MAXN * 4ull);
            db.files = reserve(MAXN * 4ull);
            db.size = reserve(MAXN * 8ull);
            db.disk = reserve(MAXN * 8ull);
            db.off = reserve(MAXN * 4ull + 65536);
            db.pool = reserve(1ull << 32);
        }
        if (!commit(db.par, a * 4, b * 4) || !commit(db.files, a * 4, b * 4) ||
            !commit(db.disk, a * 8, b * 8) || !commit(db.size, a * 8, b * 8) ||
            !commit(db.off, a * 4, b * 4 + 4))
            return 0;
        db.capacity = (U)b;
    }
    if (db.used + bytes > db.committed) {
        U b = (db.used + bytes + 65535u) & ~65535u;
        if (!commit(db.pool, db.committed, b))
            return 0;
        db.committed = b;
    }
    return 1;
}
static int add(const char *s, U bytes, U par, Q size) {
    if (!grow(bytes)) {
        db.limited = 1;
        return 0;
    }
    U i = db.n++;
    db.par[i] = par;
    db.disk[i] = db.size[i] = size;
    memcpy(db.pool + db.used, s, bytes);
    db.used += bytes;
    db.off[i + 1] = db.used;
    return 1;
}
static int wideAdd(const WCHAR *name, U flags, Q size) {
    char u[4096];
    int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, name, -1, u, sizeof u, NULL, NULL);
    if (!n) {
        db.errors++;
        return 1;
    }
    return add(u, n - 1, flags, size);
}
static int itemName(U i, WCHAR *dst, int cap) {
    if (cap <= 0)
        return 0;
    int w = MultiByteToWideChar(CP_UTF8, 0, db.pool + db.off[i], db.off[i + 1] - db.off[i], dst,
                                cap - 1);
    dst[w] = 0;
    return w;
}
// Rebuild a path on demand, never keep absolute paths for each file.
static int full(U id, WCHAR *out) {
    WCHAR name[1024];
    U stack[CAP / 2];
    int n = 0;
    while (id) {
        if (n >= CAP / 2)
            return 0;
        stack[n++] = id;
        id = db.par[id] & ~DIR;
    }
    size_t used = wcslen(db.root);
    wcscpy(out, db.root);
    while (n) {
        int m = itemName(stack[--n], name, len(name));
        if (!m || used + m + 2 >= CAP)
            return 0;
        if (out[used - 1] != L'\\')
            out[used++] = L'\\';
        memcpy(out + used, name, (m + 1) * sizeof(WCHAR));
        used += m;
    }
    return 1;
}
extern Q lens_allocated(U *, size_t, Q *, size_t);
#include "scan.h"
static int byName(const void *a, const void *b) {
    U x = *(U *)a, y = *(U *)b;
    U n = db.off[x + 1] - db.off[x], m = db.off[y + 1] - db.off[y];
    int c = _strnicmp(db.pool + db.off[x], db.pool + db.off[y], min(n, m));
    return c ? c : (int)n - (int)m;
}
#include "tree.h"
#include "types.h"
static void search(void) {
    double t = now();
    db.hits = 0;
    if (!db.n)
        return;
    if (!db.ids)
        db.ids = VirtualAlloc(NULL, (size_t)db.n * 4, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!db.ids) {
        db.limited = 1;
        return;
    }
    if (job.hierarchy) {
        outline();
        queryMs = now() - t;
        return;
    }
    db.hits = lens_query(db.par, db.n, db.off, db.n + 1, db.pool, db.used, metric(), db.n,
                         job.query, strlen(job.query), job.scope, db.ids, db.n);
    db.hits = remaining(db.hits);
    if (job.order == 1 && db.hits > 1) {
        size_t bytes = (size_t)db.hits * 4;
        db.tmp = VirtualAlloc(NULL, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (db.tmp) {
            lens_sort(metric(), db.n, db.ids, db.hits, db.tmp, db.hits);
            release(db.tmp);
            db.tmp = NULL;
        } else
            db.limited = 1;
    } else if (job.order == 2)
        qsort(db.ids, db.hits, 4, byName);
    if (job.reverse)
        for (U i = 0; i < db.hits / 2; i++) {
            U j = db.hits - i - 1, x = db.ids[i];
            db.ids[i] = db.ids[j];
            db.ids[j] = x;
        }
    queryMs = now() - t;
}

static int bench(const WCHAR *arg);
static DWORD WINAPI work(void *unused) {
    if (job.scan) {
        if (testing == 2)
            bench(L"1000000");
        else
            scan();
        indexTree();
    }
    if (job.scan || typesDirty)
        typeIndex();
    else if (kindCount)
        qsort(kinds, kindCount, sizeof(Kind), rankKind);
    search();
    PostMessageW(app, DONE, 0, 0);
    return 0;
}
static void bytes(Q n, WCHAR *out) {
    static const WCHAR *u[] = {L"B", L"KiB", L"MiB", L"GiB", L"TiB", L"PiB"};
    int i = 0;
    double v = (double)n;
    while (v >= 1024 && i < 5) {
        i++;
        v /= 1024;
    }
    if (!i)
        swprintf(out, 40, L"%llu B", n);
    else
        swprintf(out, 40, L"%.2f %ls", v, u[i]);
}
static int bench(const WCHAR *arg) {
    double t = now();
    U num = (U)_wtoi(arg);
    Q expected = 0;
    if (num) {
        if (num > 10000000)
            return 2;
        add("root", 4, DIR, 0);
        U dirs = (num + 99) / 100;
        for (U i = 0; i < dirs; i++) {
            char n[48];
            int k = sprintf(n, "project-%06u", i);
            if (!add(n, k, DIR, 0))
                return 3;
        }
        for (U i = 0; i < num; i++) {
            char n[64];
            int k = sprintf(n, "%s-%08u.%s", i % 100 == 0 ? "Invoice" : "document", i,
                            i % 5 ? "txt" : "pdf");
            Q v = ((Q)i * 8191) % 50000000;
            expected += v;
            if (!add(n, k, 1 + i / 100, v))
                return 3;
        }
        lens_total(db.par, db.n, db.size, db.n, db.files, db.n);
        lens_allocated(db.par, db.n, db.disk, db.n);
        if (expected != db.size[0] || db.files[0] != num)
            return 4;
        scanMs = now() - t;
    } else {
        DWORD k = GetFullPathNameW(arg, CAP, db.root, NULL);
        if (!k || k >= CAP - 16 || !PathIsDirectoryW(db.root))
            return 5;
        scan();
    }
    if (testing == 2)
        return 0;
    printf("allocated=%llu folders=%u complete=%u limited=%d\n", db.n ? db.disk[0] : 0, discovered,
           complete, db.limited);
    printf("entries=%u files=%u bytes=%llu build_ms=%.2f errors=%u skipped=%u\n", db.n,
           db.n ? db.files[0] : 0, db.n ? db.size[0] : 0, scanMs, db.errors, db.links);
    job.scope = ALL;
    char *qs[] = {"invoice", "ext:pdf >1mb", "missingxyz", "document", "type:file"};
    for (int j = 0; j < 5; j++) {
        strcpy(job.query, qs[j]);
        search();
        double ms[11];
        for (int k = 0; k < 11; k++) {
            search();
            int z = k;
            while (z && ms[z - 1] > queryMs) {
                ms[z] = ms[z - 1];
                z--;
            }
            ms[z] = queryMs;
        }
        printf("%s hits=%u median_ms=%.3f\n", qs[j], db.hits, ms[5]);
        if (num && ((j == 0 && db.hits != (num + 99) / 100) || (j == 4 && db.hits != num)))
            return 6;
    }
    job.query[0] = 0;
    job.order = 1;
    job.scope = 0;
    search();
    printf("root_items=%u rank_ms=%.3f\n", db.hits, queryMs);
    for (U j = 1; j < db.hits; j++)
        if (metric()[db.ids[j]] > metric()[db.ids[j - 1]])
            return 7;
    PROCESS_MEMORY_COUNTERS_EX m = {0};
    GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&m, sizeof m);
    printf("private_MiB=%.2f working_MiB=%.2f peak_working_MiB=%.2f\n", m.PrivateUsage / 1048576.,
           m.WorkingSetSize / 1048576., m.PeakWorkingSetSize / 1048576.);
    return db.limited ? 8 : 0;
}

#define BG RGB(15, 15, 26)
#define INK RGB(20, 18, 39)
#define AQUA RGB(216, 201, 255)
#define NAV RGB(248, 244, 254)
#define BLUE RGB(182, 158, 255)
#define TEAL RGB(255, 170, 120)
#define GRAY RGB(191, 189, 213)
#define WHITE RGB(26, 26, 43)
#define ID_PATH 11
#define ID_QUERY 12
#define ID_START 13
#define ID_UP 14
#define ID_PICK 15
#define ID_FILE 16
#define ID_TREE 17
#define ID_SHOW 18
#define ID_COPY 19
#define ID_CLEAR 20
#define ID_LIST 21
static int dpi = 96, phase;
static HWND show, copy, clear;
static HFONT title;
static HBRUSH bg, white;
static WCHAR msg[1024];
static int D(int n) { return MulDiv(n, dpi, 96); }
static void fill(HDC dc, RECT r, COLORREF c) {
    SetDCBrushColor(dc, c);
    FillRect(dc, &r, GetStockObject(DC_BRUSH));
}
static void label(HDC dc, RECT r, const WCHAR *txt, HFONT f, COLORREF c, UINT flags) {
    SelectObject(dc, f);
    SetTextColor(dc, c);
    SetBkMode(dc, TRANSPARENT);
    DrawTextW(dc, txt, -1, &r, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS | flags);
}
#include "surface.h"
#include "insights.h"
static void field(HDC dc, HWND e) {
    RECT r;
    GetWindowRect(e, &r);
    MapWindowPoints(NULL, app, (POINT *)&r, 2);
    r.left -= D(38);
    r.right += D(10);
    r.top -= D(7);
    r.bottom += D(6);
    roundBox(dc, r, 8, WHITE, GetFocus() == e ? TEAL : LINE);
    glyph(dc, r.left + D(8), r.top + D(6), 24, e == edit ? L"\xe721" : L"\xe838", icons,
          GetFocus() == e ? BLUE : GRAY);
}
static void drawButton(DRAWITEMSTRUCT *s) {
    int id = s->CtlID, on = (id == ID_TREE && tree) || (id == ID_FILE && !tree);
    int tab = id == ID_TREE || id == ID_FILE;
    int top = tab || id == ID_HOME || id == ID_SIZE || id == ID_COPY || page == 2;
    RECT r = s->rcItem;
    WCHAR txt[64];
    GetWindowTextW(s->hwndItem, txt, len(txt));
    int primary = id == ID_START && page != 2;
    COLORREF base = top ? INK : BG;
    COLORREF bgc = on          ? AQUA
                   : primary   ? RGB(255, 179, 131)
                   : page == 2 ? RGB(255, 225, 219)
                   : tab       ? INK
                   : top       ? RGB(39, 37, 61)
                               : WHITE;
    COLORREF fg = on          ? INK
                  : page == 2 ? RGB(150, 49, 38)
                  : primary   ? WHITE
                  : top       ? RGB(227, 236, 246)
                              : NAV;
    if (s->itemState & ODS_DISABLED)
        fg = DIM;
    else if (s->itemState & ODS_SELECTED)
        bgc = top && !on ? RGB(67, 61, 95) : primary ? TEAL : RGB(130, 109, 193);
    else if (s->itemState & ODS_HOTLIGHT)
        bgc = on ? AQUA : top ? RGB(70, 61, 97) : primary ? TEAL : PALE;
    fill(s->hDC, r, base);
    if (top) {
        RECT xy;
        GetWindowRect(s->hwndItem, &xy);
        MapWindowPoints(NULL, app, (POINT *)&xy, 2);
        skySlice(s->hDC, xy.left, xy.top, r.right, r.bottom);
    }
    roundBox(s->hDC, r, 8, bgc, primary || top ? bgc : LINE);
    LPCWSTR icon = id == ID_TREE                 ? L"\xe8b7"
                   : id == ID_FILE               ? L"\xe721"
                   : id == ID_COPY               ? L"\xe8c8"
                   : id == ID_HOME               ? L"\xe7f1"
                   : id == ID_START && page != 2 ? L"\xe72c"
                   : id == ID_UP                 ? L"\xe74a"
                                                 : NULL;
    if (icon) {
        glyph(s->hDC, D(7), (r.bottom - D(22)) / 2, 22, icon, icons, fg);
        r.left += D(22);
    }
    label(s->hDC, r, txt, bold, fg, DT_CENTER);
    if (s->itemState & ODS_FOCUS) {
        InflateRect(&r, -3, -3);
        DrawFocusRect(s->hDC, &r);
    }
}
// Move sibling windows together. Copying pixels from the old positions can smear
// neighboring owner-drawn buttons when the toolbar moves over the previous frame.
typedef struct {
    HWND window;
    int x, y, w, h;
} Placement;
typedef struct {
    Placement controls[16];
    int count;
} Positions;
static void place(Positions *p, HWND window, int x, int y, int w, int h) {
    p->controls[p->count++] = (Placement){window, x, y, max(w, 1), max(h, 1)};
}
static void applyPositions(const Positions *p) {
    UINT flags = SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOREDRAW | SWP_NOCOPYBITS;
    HDWP batch = BeginDeferWindowPos(p->count);
    for (int i = 0; batch && i < p->count; i++) {
        Placement a = p->controls[i];
        batch = DeferWindowPos(batch, a.window, NULL, a.x, a.y, a.w, a.h, flags);
    }
    if (batch && EndDeferWindowPos(batch))
        return;
    for (int i = 0; i < p->count; i++) {
        Placement a = p->controls[i];
        SetWindowPos(a.window, NULL, a.x, a.y, a.w, a.h, flags);
    }
}
static void repaintLayout(void) {
    RedrawWindow(app, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
}
static void layout(void) {
    Positions positions = {0};
    RECT r;
    GetClientRect(app, &r);
    int w = r.right, h = r.bottom;
    if (page) {
        if (page == 1) {
            int r = w - margin(w);
            place(&positions, pick, r - D(300), h - D(113), D(150), D(43));
            place(&positions, refresh, r - D(138), h - D(113), D(138), D(43));
            place(&positions, home, w - D(178), D(13), D(150), D(38));
        } else
            place(&positions, refresh, w - D(158), D(13), D(130), D(38));
        applyPositions(&positions);
        repaintLayout();
        return;
    }
    place(&positions, tabs[0], D(164), D(23), D(121), D(37));
    place(&positions, tabs[1], D(290), D(23), D(128), D(37));
    place(&positions, home, w - D(350), D(23), D(94), D(37));
    place(&positions, units, w - D(249), D(23), D(105), D(37));
    place(&positions, copy, w - D(137), D(23), D(117), D(37));
    ShowWindow(show, SW_HIDE);
    sidebar = w >= D(1090) && h > D(550) ? min(D(310), w / 4) : 0;
    int content = w - sidebar;
    place(&positions, pathBox, D(58), D(109), content - D(389), D(23));
    place(&positions, pick, content - D(309), D(103), D(96), D(35));
    place(&positions, refresh, content - D(205), D(103), D(92), D(35));
    place(&positions, up, content - D(105), D(103), D(81), D(35));
    place(&positions, edit, D(58), D(156), content - D(481), D(23));
    place(&positions, clear, content - D(104), D(149), D(84), D(36));
    place(&positions, scope, D(24), D(189), content - D(48), D(28));

    int height = tree ? min(D(134), (h - D(295)) * 22 / 100) : 0;
    map = (RECT){D(20), h - D(43) - height, w - D(20) - sidebar, h - D(43)};
    place(&positions, list, D(20), D(253), w - D(40) - sidebar,
          map.top - D(253) - (tree ? D(10) : 0));
    place(&positions, status, D(20), h - D(38), w - D(40), D(29));
    applyPositions(&positions);
    int a = w - D(63) - sidebar;
    int n = tree ? a - D(490) : a * 34 / 100;
    ListView_SetColumnWidth(list, 0, n);
    ListView_SetColumnWidth(list, 1, D(130));
    ListView_SetColumnWidth(list, 2, D(90));
    ListView_SetColumnWidth(list, 3, tree ? D(130) : a - n - D(220));
    ListView_SetColumnWidth(list, 4, tree ? D(140) : 0);
    repaintLayout();
}
static void paintMap(HDC dc) {
    static COLORREF colors[] = {RGB(158, 122, 235), RGB(224, 113, 121), RGB(80, 141, 221),
                                RGB(179, 103, 194), RGB(55, 164, 168),  RGB(209, 127, 73),
                                RGB(99, 105, 192)};
    nt = 0;
    if (!tree)
        return;
    fill(dc, map, BG);
    if (busy || !db.hits || !tileCount) {
        label(dc, map, busy ? L"Building disk map..." : L"No non-empty items in this view", font,
              GRAY, DT_CENTER);
        return;
    }
    nt = tileCount;
    lens_map(tiles, nt, metric(), db.n, (U *)box, nt * 4, map.right - map.left,
             map.bottom - map.top);
    for (U i = 0; i < nt; i++) {
        OffsetRect(&box[i], map.left, map.top);
        RECT r = box[i];
        if (r.right - r.left < 3 || r.bottom - r.top < 3)
            continue;
        r.right -= D(3);
        r.bottom -= D(3);
        int tw = r.right - r.left, th = r.bottom - r.top;
        if (tw < 1 || th < 1)
            continue;
        COLORREF tile = colors[i % len(colors)];
        int over = hot == 300 + (int)i;
        if (tw < D(25) || th < D(22))
            fill(dc, r, blend(INK, tile, over ? .96 : .7));
        else {
            int save = SaveDC(dc);
            HRGN clip = CreateRoundRectRgn(r.left, r.top, r.right + 1, r.bottom + 1, D(13), D(13));
            ExtSelectClipRgn(dc, clip, RGN_AND);
            DeleteObject(clip);
            for (int y = 0; y < th; y++) {
                double v = y / (double)th;
                COLORREF c = blend(INK, tile, (over ? .59 : .38) + .50 * v);
                fill(dc, (RECT){r.left, r.top + y, r.right, r.top + y + 1}, c);
            }
            if (th > D(50)) {
                for (int k = 0; k < 3; k++) {
                    COLORREF c = blend(INK, tile, (over ? .76 : .60) - .18 * k);
                    for (int x = 0; x < tw; x++) {
                        int y =
                            r.top + (int)(th * (.68 + .11 * k +
                                                .105 * ridge(x / (double)th + 5.25 * i, 60 + k)));
                        fill(dc, (RECT){r.left + x, y, r.left + x + 1, r.bottom}, c);
                    }
                }
            }
            fill(dc, (RECT){r.left, r.top, r.right, r.top + D(2)}, over ? NAV : tile);
            RestoreDC(dc, save);
        }
        U id = tiles[i];
        WCHAR name[1024], sz[40];
        itemName(id, name, len(name));
        bytes(metric()[id], sz);
        if (r.right - r.left > D(52) && r.bottom - r.top > D(25)) {
            r.left += D(8);
            r.right -= D(6);
            r.top += D(4);
            RECT t = r;
            t.bottom = t.top + D(21);
            label(dc, t, name, tw > D(144) && th > D(76) ? medium : bold, NAV, 0);
            if (r.bottom - r.top > D(44)) {
                OffsetRect(&t, 0, D(23));
                label(dc, t, sz, font, RGB(247, 238, 255), 0);
            }
        }
    }
}
static int colX[6];
static void drawTitles(HDC dc, int w) {
    int x = D(20);
    roundBox(dc, (RECT){x, D(220), w - x, D(262)}, 9, RGB(37, 36, 57), RGB(37, 36, 57));
    for (int i = 0; i < 5; i++) {
        int span = ListView_GetColumnWidth(list, i);
        colX[i] = x;
        if (span) {
            LPCWSTR caption = i == 0   ? (tree ? L"Folder tree" : L"Name")
                              : i == 1 ? (logical ? L"Logical size" : L"On disk")
                              : i == 2 ? (tree ? L"Files" : L"Type")
                              : i == 3
                                  ? (tree ? (logical ? L"On disk" : L"Logical size") : L"Location")
                                  : L"Parent share";
            WCHAR txt[64];
            swprintf(txt, 64, L"%ls%ls", caption,
                     (i == 0 && sortBy == 2) || (i == 1 && sortBy == 1)
                         ? ((reverse ^ (i == 0)) ? L"  \x2191" : L"  \x2193")
                         : L"");
            textAt(dc, x + D(12), D(220), span - D(24), D(33), txt, bold, GRAY,
                   (i == 1 || i == 2 || (tree && i == 3)) ? DT_RIGHT : 0);
        }
        x += span;
    }
    colX[5] = x;
}
static int indent(U id) {
    int depth = 0;
    while (id) {
        id = parentId(id);
        depth++;
    }
    return min(depth * D(19), max(0, ListView_GetColumnWidth(list, 0) - D(158)));
}
static void drawRow(NMLVCUSTOMDRAW *c) {
    HDC dc = c->nmcd.hdc;
    U row = (U)c->nmcd.dwItemSpec, id = db.ids[row];
    RECT r;
    if (!ListView_GetItemRect(list, row, &r, LVIR_BOUNDS))
        return;
    int on = ListView_GetItemState(list, row, LVIS_SELECTED) != 0;
    fill(dc, r, on ? PALE : WHITE);
    fill(dc, (RECT){r.left, r.bottom - 1, r.right, r.bottom}, RGB(37, 37, 56));
    if (on)
        fill(dc, (RECT){r.left, r.top, r.left + D(3), r.bottom}, BLUE);
    int x = r.left;
    int h = r.bottom - r.top;
    WCHAR text[CAP];
    int isDir = (db.par[id] & DIR) != 0;
    for (int i = 0; i < (tree ? 5 : 4); i++) {
        int w = ListView_GetColumnWidth(list, i);
        int left = x + D(12), width = w - D(24), align = DT_RIGHT;
        if (i == 0) {
            if (tree) {
                int pad = indent(id);
                for (int g = 0; g < pad; g += D(19)) {
                    int gx = x + D(19) + g;
                    fill(dc, (RECT){gx, r.top, gx + 1, r.bottom}, RGB(66, 62, 89));
                }
                if (pad)
                    fill(dc, (RECT){x + pad, r.top + h / 2, x + pad + D(8), r.top + h / 2 + 1},
                         RGB(66, 62, 89));
                if (hasKids(id))
                    glyph(dc, x + D(7) + pad, r.top + (h - D(23)) / 2, 23,
                          expanded(id) ? L"\xe70d" : L"\xe76c", icons, BLUE);
                left += pad + D(22);
                width -= pad + D(22);
            }
            if (isDir)
                folderIcon(dc, left, r.top + (h - D(16)) / 2);
            else
                glyph(dc, left - D(3), r.top + (h - D(22)) / 2, 22, L"\xe8a5", icons, DIM);
            if (!id) {
                const WCHAR *base = PathFindFileNameW(db.root);
                wcscpy(text, *base ? base : db.root);
            } else
                itemName(id, text, CAP);
            left += D(26);
            width -= D(26);
            align = 0;
        } else if (i == 1)
            bytes(metric()[id], text);
        else if (i == 2) {
            if (!tree) {
                char ext[17];
                COLORREF c = GRAY;
                if (isDir) {
                    wcscpy(text, L"Folder");
                    c = RGB(227, 192, 255);
                } else if (extKey(id, ext)) {
                    swprintf(text, CAP, L".%hs", ext);
                    for (U k = 0; k < min(kindCount, 64); k++)
                        if (!strcmp(kinds[k].ext, ext)) {
                            c = swatches[k % len(swatches)];
                            break;
                        }
                } else
                    wcscpy(text, L"File");
                int end = x + w - D(12), start = end - D(64), y = r.top + (h - D(21)) / 2;
                COLORREF tint = blend(WHITE, c, .16), ink = c;
                roundBox(dc, (RECT){start, y, end, y + D(21)}, 5, tint, tint);
                textAt(dc, start + D(2), r.top, D(60), h, text, smallFont, ink, DT_CENTER);
                x += w;
                continue;
            }
            if (isDir)
                countText(db.files[id], text);
            else
                *text = 0;
        } else if (i == 3) {
            if (tree)
                bytes(logical ? db.disk[id] : db.size[id], text);
            else {
                if (!full(parentId(id), text))
                    text[0] = 0;
                else if (parentId(id)) {
                    WCHAR *relative = text + wcslen(db.root);
                    if (*relative == L'\\')
                        relative++;
                    memmove(text, relative, (wcslen(relative) + 1) * sizeof(WCHAR));
                } else
                    wcscpy(text, L"Scan root");
                align = DT_PATH_ELLIPSIS;
            }
        } else {
            double ratio =
                metric()[parentId(id)] ? (double)metric()[id] / metric()[parentId(id)] : 0.;
            bar(dc, left, r.top + h / 2 - D(3), D(55), 6, ratio, TEAL);
            swprintf(text, CAP, L"%.1f%%", ratio * 100);
        }
        textAt(dc, left, r.top, width, h, text, i == 0 && isDir ? bold : font, i < 2 ? NAV : GRAY,
               align);
        x += w;
    }
}
static void paint(HDC dc) {
    RECT r;
    GetClientRect(app, &r);
    if (page) {
        surface(dc, r);
        return;
    }
    fill(dc, r, BG);
    topbar(dc, r.right);
    field(dc, pathBox);
    field(dc, edit);
    drawTitles(dc, r.right - sidebar);
    insights(dc, r.right, r.bottom);
    paintMap(dc);
}
static void headings(void) {
    LVCOLUMNW col = {.mask = LVCF_TEXT};
    col.pszText = sortBy == 2 ? (reverse ? L"Name  \x2193" : L"Name  \x2191") : L"Name";
    ListView_SetColumn(list, 0, &col);
    col.pszText =
        logical ? (sortBy == 1 ? (reverse ? L"Logical  \x2191" : L"Logical  \x2193") : L"Logical")
                : (sortBy == 1 ? (reverse ? L"On disk  \x2191" : L"On disk  \x2193") : L"On disk");
    ListView_SetColumn(list, 1, &col);
    col.pszText = tree ? L"Files" : L"Type";
    ListView_SetColumn(list, 2, &col);
    col.pszText = tree ? (logical ? L"On disk" : L"Logical size") : L"Location";
    ListView_SetColumn(list, 3, &col);
}
static void request(int fresh) {
    KillTimer(app, 2);
    if (fresh)
        rescan = 1;
    if (busy) {
        queued = 1;
        if (fresh)
            InterlockedExchange(&stop, 1);
        return;
    }
    if (!fresh && !db.n && !rescan)
        return;
    if (!rescan && tree && job.hierarchy && ListView_GetItemCount(list))
        oldTop = ListView_GetTopIndex(list);
    else
        oldTop = 0;
    hot = -1;
    job.scan = rescan;
    queued = rescan = 0;
    if (job.scan) {
        typeOffset = 0;
        busy = 1;
        nt = 0;
        forgetTree();
        clearIndex();
        reset();
        wcscpy(db.root, nextPath);
        dir = 0;
        InterlockedExchange(&stop, 0);

        showPage(2);
        SetWindowTextW(scope, L"Indexing names and sizes without reading file contents...");
    }
    busy = 1;
    nt = 0;
    ListView_SetItemCountEx(list, 0, 0);
    InvalidateRect(app, &map, FALSE);
    WCHAR q[1024];
    GetWindowTextW(edit, q, len(q));
    job.query[0] = 0;
    WideCharToMultiByte(CP_UTF8, 0, q, -1, job.query, sizeof job.query, NULL, NULL);
    job.hierarchy = tree;
    job.scope = ALL;
    job.order = sortBy;
    job.reverse = reverse;
    headings();
    SetWindowTextW(status, job.scan ? L"Scanning..." : L"Filtering...");
    HANDLE h = CreateThread(NULL, 0, work, NULL, 0, NULL);
    if (h)
        CloseHandle(h);
    else {
        busy = 0;
        showPage(1);
        wcscpy(note, L"Could not start the worker. Please scan again.");
    }
}
static void updateScope(void) {
    WCHAR sz[40], path[CAP];
    WCHAR actual[40];
    bytes(db.disk[dir], actual);
    bytes(db.size[dir], sz);
    if (!full(dir, path))
        path[0] = 0;
    WCHAR context[CAP + 160];
    swprintf(context, len(context), L"%ls on disk    /    %ls logical    /    %u files       %ls",
             actual, sz, db.files[dir], path);
    SetWindowTextW(scope, context);
}
static void selectNode(U id) {
    hot = -1;
    focusId = id;
    dir = (db.par[id] & DIR) ? id : parentId(id);
    nt = 0;
    mapChildren(dir);
    updateScope();
    InvalidateRect(app, &map, FALSE);
}
static void updateView(void) {
    busy = 0;
    if (job.scan) {
        if (testing == 1) {
            snapshot(10);
            if (page != 2 || snap.closed != 101 || snap.total != 101 || snap.files != 10000 ||
                snap.weight != db.disk[0] || snap.count < 2 || snap.rows[0].state != 2)
                ExitProcess(46);
            printf("picker idle; live snapshot verified, %u folders complete\n", snap.closed);
        }
        if (tree && sortBy == 1 && reverse != liveAscending) {
            reverse = liveAscending;
            queued = 1;
        }
        forgetTree();
        showPage(0);
    }
    if (queued) {
        request(0);
        return;
    }
    if (!db.n) {
        SetWindowTextW(status, L"Unable to allocate memory for this scan.");
        return;
    }
    U row = 0;
    if (tree && db.hits) {
        for (U i = 0; i < db.hits; i++)
            if (db.ids[i] == focusId) {
                row = i;
                break;
            }
        selectNode(db.ids[row]);
    } else {
        dir = 0;
        tileCount = 0;
        updateScope();
    }
    PROCESS_MEMORY_COUNTERS_EX m = {0};
    GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&m, sizeof m);
    swprintf(msg, len(msg),
             L"%ls%u shown   /   %u indexed     \x2022    %.1f ms query    \x2022    %.2f s scan   "
             L" \x2022    %.1f MiB private    \x2022    %u errors, %u links skipped%ls",
             db.limited || stop || db.errors ? L"PARTIAL   " : L"", db.hits,
             db.n - 1 - removedCount, queryMs, scanMs / 1000, m.PrivateUsage / 1048576., db.errors,
             db.links, tree && tileCount == TILES ? L"   /   Top 96 mapped" : L"");
    SetWindowTextW(status, msg);
    ListView_SetBkColor(list, WHITE);
    ListView_SetItemCountEx(list, db.hits, 0);
    if (db.hits) {
        if (tree && oldTop) {
            RECT bounds;
            if (ListView_GetItemRect(list, 0, &bounds, LVIR_BOUNDS))
                ListView_Scroll(list, 0,
                                ((int)min(oldTop, db.hits - 1) - ListView_GetTopIndex(list)) *
                                    (bounds.bottom - bounds.top));
        }
        ListView_SetItemState(list, row, LVIS_SELECTED | LVIS_FOCUSED,
                              LVIS_SELECTED | LVIS_FOCUSED);
        ListView_EnsureVisible(list, row, FALSE);
    }
    InvalidateRect(app, NULL, FALSE);
}
static void searchHint(void) {
    SendMessageW(edit, EM_SETCUEBANNER, TRUE,
                 (LPARAM)(tree ? L"Filter the tree by name, size or extension"
                               : L"Search files and folders     e.g. invoice ext:pdf >1mb"));
}
static void mode(int value) {
    tree = value;

    searchHint();
    dir = 0;
    WCHAR activeFilter[80];
    GetWindowTextW(edit, activeFilter, len(activeFilter));
    sortBy = tree || !wcscmp(activeFilter, L"type:file");
    reverse = 0;
    SetWindowTextW(app, tree ? L"LumaTree  |  Disk usage" : L"LumaFile  |  File search");
    InvalidateRect(tabs[0], NULL, TRUE);
    InvalidateRect(tabs[1], NULL, TRUE);
    SetWindowTextW(up, tree ? L"Up" : L"Tree");
    layout();
    if (page != 1)
        request(0);
}
static void start(void) {
    WCHAR path[CAP], raw[CAP];
    GetWindowTextW(pathBox, raw, CAP);
    DWORD n = GetFullPathNameW(raw, CAP, path, NULL);
    if (!*raw || !n || n >= CAP - 16 || !PathIsDirectoryW(path)) {
        wcscpy(note, L"That location is unavailable. Choose another drive or folder.");
        InvalidateRect(app, NULL, FALSE);
        SetWindowTextW(status, L"Choose an accessible folder or drive, for example C:\\");
        return;
    }
    if (wcscmp(nextPath, path))
        SetWindowTextW(edit, L"");
    wcscpy(nextPath, path);
    SetWindowTextW(pathBox, path);
    request(1);
}
static void choose(void) {
    IFileOpenDialog *d = NULL;
    if (SUCCEEDED(CoCreateInstance(&CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER,
                                   &IID_IFileOpenDialog, (void **)&d))) {
        d->lpVtbl->SetOptions(d, FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST |
                                     FOS_DONTADDTORECENT);
        if (SUCCEEDED(d->lpVtbl->Show(d, app))) {
            IShellItem *s;
            if (SUCCEEDED(d->lpVtbl->GetResult(d, &s))) {
                PWSTR p = NULL;
                if (SUCCEEDED(s->lpVtbl->GetDisplayName(s, SIGDN_FILESYSPATH, &p))) {
                    SetWindowTextW(pathBox, p);
                    CoTaskMemFree(p);
                    start();
                }
                s->lpVtbl->Release(s);
            }
        }
        d->lpVtbl->Release(d);
    }
}
static void item(U row, int action) {
    if (busy || row >= db.hits)
        return;
    U i = db.ids[row];
    WCHAR path[CAP];
    if (!full(i, path))
        return;
    if (action == 0 && (db.par[i] & DIR)) {
        if (!opened)
            return;
        focusId = i;
        if (tree) {
            if (!hasKids(i))
                return;
            BYTE *flags = matched ? folded : opened;
            flags[i >> 3] ^= 1u << (i & 7);
            request(0);
            return;
        }
        reveal(i);
        tree = 1;
        searchHint();
        dir = i;
        sortBy = 1;
        reverse = 0;
        SetWindowTextW(up, L"Up");
        SetWindowTextW(app, L"LumaTree  |  Disk usage");
        SetWindowTextW(edit, L"");
        layout();
        request(0);
        InvalidateRect(tabs[0], NULL, TRUE);
        InvalidateRect(tabs[1], NULL, TRUE);
        return;
    }
    if (action == 2) {
        size_t n = (wcslen(path) + 1) * sizeof(WCHAR);
        HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, n);
        if (!g)
            return;
        void *p = GlobalLock(g);
        if (!p) {
            GlobalFree(g);
            return;
        }
        memcpy(p, path, n);
        GlobalUnlock(g);
        if (OpenClipboard(app)) {
            EmptyClipboard();
            if (SetClipboardData(CF_UNICODETEXT, g)) {
                g = NULL;
                SetWindowTextW(status, L"Path copied.");
            }
            CloseClipboard();
        }
        if (g)
            GlobalFree(g);
        return;
    }
    PIDLIST_ABSOLUTE pid = ILCreateFromPathW(path);
    if (pid) {
        SHOpenFolderAndSelectItems(pid, 0, NULL, 0);
        ILFree(pid);
    } else
        SetWindowTextW(status, L"Item unavailable. Refresh the scan.");
}
static void goUp(void) {
    if (!busy && tree && focusId) {
        focusId = parentId(focusId);
        request(0);
    }
}
static void jumpTile(U id) {
    if (!opened)
        return;
    focusId = id;
    U p = (db.par[id] & DIR) ? id : parentId(id);
    if (matched) {
        for (;;) {
            folded[p >> 3] &= ~(1u << (p & 7));
            if (!p)
                break;
            p = parentId(p);
        }
    } else
        reveal(p);
    request(0);
    SetFocus(list);
}
static void display(NMLVDISPINFOW *d) {
    if (busy || !(d->item.mask & LVIF_TEXT) || (U)d->item.iItem >= db.hits)
        return;
    U i = db.ids[d->item.iItem];
    static WCHAR data[CAP], name[1024];
    switch (d->item.iSubItem) {
    case 0:
        if (!i)
            wcscpy(data, db.root);
        else {
            itemName(i, name, len(name));
            swprintf(data, CAP, L"%ls%ls",
                     tree && hasKids(i) ? (expanded(i) ? L"\x25be  " : L"\x25b8  ") : L"", name);
        }
        break;
    case 1:
        bytes(metric()[i], data);
        break;
    case 2:
        if (!tree) {
            char ext[17];
            if (db.par[i] & DIR)
                wcscpy(data, L"Folder");
            else if (extKey(i, ext))
                swprintf(data, CAP, L".%hs", ext);
            else
                wcscpy(data, L"File");
        } else if (db.par[i] & DIR)
            swprintf(data, CAP, L"%u", db.files[i]);
        else
            *data = 0;
        break;
    case 3:
        if (tree)
            bytes(logical ? db.disk[i] : db.size[i], data);
        else if (!full(db.par[i] & ~DIR, data))
            data[0] = 0;
        break;
    case 4:
        swprintf(data, CAP, L"%.1f%%",
                 metric()[parentId(i)] ? 100.0 * metric()[i] / metric()[parentId(i)] : 0.0);
        break;
    default:
        if (!full(db.par[i] & ~DIR, data))
            *data = 0;
    }
    lstrcpynW(d->item.pszText, data, d->item.cchTextMax);
}
static HWND control(int id, LPCWSTR cls, LPCWSTR caption, DWORD style) {
    HWND h = CreateWindowExW(0, cls, caption, WS_VISIBLE | WS_CHILD | WS_CLIPSIBLINGS | style, 0, 0,
                             1, 1, app, (HMENU)(INT_PTR)id, GetModuleHandle(NULL), NULL);
    SendMessageW(h, WM_SETFONT, (WPARAM)font, TRUE);
    return h;
}
static HWND btn(int id, LPCWSTR title) {
    return control(id, L"BUTTON", title, BS_OWNERDRAW | WS_TABSTOP);
}
static HFONT face(int sz, int weight) {
    return CreateFontW(-D(sz), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0,
                       CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI Variable Text");
}
#include "actions.h"
static void init(void) {
    dpi = GetDpiForWindow(app);
    displayFace = editorial(33);
    figureFace = editorial(24);
    font = face(14, 400);
    bold = face(14, 600);
    title = face(23, 700);
    bg = CreateSolidBrush(BG);
    white = CreateSolidBrush(WHITE);
    heading = editorial(31);
    number = figureFace;
    smallFont = face(12, 650);
    medium = face(17, 600);
    icons = CreateFontW(-D(16), 0, 0, 0, 400, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY,
                        DEFAULT_PITCH, L"Segoe MDL2 Assets");
    device = CreateFontW(-D(23), 0, 0, 0, 400, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY,
                         DEFAULT_PITCH, L"Segoe MDL2 Assets");
    units = btn(ID_SIZE, L"On disk");
    home = btn(ID_HOME, L"Drives");
    tabs[0] = btn(ID_FILE, L"File search");
    tabs[1] = btn(ID_TREE, L"Folder tree");
    copy = btn(ID_COPY, L"Copy path");
    show = btn(ID_SHOW, L"Show folder");
    pathBox = control(ID_PATH, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP);
    SendMessage(pathBox, EM_SETLIMITTEXT, CAP - 18, 0);
    pick = btn(ID_PICK, L"Browse...");
    refresh = btn(ID_START, L"Scan");
    up = btn(ID_UP, L"Up");
    edit = control(ID_QUERY, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP);
    SendMessage(edit, EM_SETLIMITTEXT, 1023, 0);
    clear = btn(ID_CLEAR, L"Clear");
    scope = control(0, L"STATIC", L"Choose a drive or folder above to start.",
                    SS_PATHELLIPSIS | SS_CENTERIMAGE);
    status = control(0, L"STATIC",
                     L"Ctrl+F   Search     /     F5   Rescan     /     Enter   Explore     /     "
                     L"Ctrl+C   Copy path",
                     SS_ENDELLIPSIS | SS_CENTERIMAGE);
    list =
        control(ID_LIST, WC_LISTVIEWW, L"",
                LVS_REPORT | LVS_NOCOLUMNHEADER | LVS_OWNERDATA | LVS_SHOWSELALWAYS | WS_TABSTOP);
    SetWindowSubclass(list, listProc, 1, 0);
    HIMAGELIST spacer = ImageList_Create(1, D(28), ILC_COLOR32, 1, 1);
    ListView_SetImageList(list, spacer, LVSIL_SMALL);
    ListView_SetExtendedListViewStyle(list,
                                      LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
    ListView_SetTextColor(list, NAV);
    ListView_SetBkColor(list, WHITE);
    WCHAR *names[] = {L"Name", L"Size", L"Files", L"Location", L"Share"};
    for (int i = 0; i < 5; i++) {
        LVCOLUMNW col = {.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT,
                         .pszText = names[i],
                         .cx = 150,
                         .fmt = (i == 1 || i == 2) ? LVCFMT_RIGHT : LVCFMT_LEFT};
        ListView_InsertColumn(list, i, &col);
    }
}
static void resizeSmoke(void) {
    RECT initial;
    GetWindowRect(app, &initial);
    int widths[] = {1240, 1110, 1091, 1089, 900, 1092, 1380, 845, 1150};
    HWND controls[] = {tabs[0], tabs[1], home, units, copy,  pathBox, pick,
                       refresh, up,      edit, clear, scope, list,    status};
    for (U k = 0; k < len(widths); k++) {
        RECT border = {0, 0, D(widths[k]), D(k == 6 ? 540 : 740)};
        AdjustWindowRectEx(&border, GetWindowLongW(app, GWL_STYLE), FALSE,
                           GetWindowLongW(app, GWL_EXSTYLE));
        SetWindowPos(app, NULL, 0, 0, border.right - border.left, border.bottom - border.top,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        RECT client;
        GetClientRect(app, &client);
        if (!!sidebar != (client.right >= D(1090) && client.bottom > D(550)))
            ExitProcess(86);
        RECT rects[len(controls)], overlap;
        for (U i = 0; i < len(controls); i++) {
            GetWindowRect(controls[i], rects + i);
            MapWindowPoints(NULL, app, (POINT *)(rects + i), 2);
            if (rects[i].left < 0 || rects[i].right > client.right ||
                rects[i].bottom > client.bottom)
                ExitProcess(87);
            for (U j = 0; j < i; j++)
                if (IntersectRect(&overlap, rects + i, rects + j))
                    ExitProcess(88);
        }
    }
    SetWindowPos(app, NULL, 0, 0, initial.right - initial.left, initial.bottom - initial.top,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    SendMessageW(app, WM_EXITSIZEMOVE, 0, 0);
    printf("Resize geometry OK: %s, 9 sizes plus restore\n", tree ? "tree" : "search");
}
static void smoke(void) {
    // Exercise the real worker, virtual list and navigation on a fixture.
    if (testing == 2) {
        if (!phase) {
            if (db.files[0] != 1000000)
                ExitProcess(40);
            printf("million entries window mode=%s total=%u files=%u\n", tree ? "tree" : "file",
                   db.n, db.files[0]);
            phase++;
            SendMessageW(app, WM_APP + 5, !tree, 0);
            return;
        }
        if (phase == 1) {
            phase++;
            mode(0);
            return;
        }
        if (phase == 2) {
            if (db.hits != 1010000)
                ExitProcess(42);
            phase++;
            SetWindowTextW(edit, L"invoice");
            request(0);
            return;
        }
        if (db.hits != 10000)
            ExitProcess(43);
        PROCESS_MEMORY_COUNTERS_EX info = {0};
        GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&info, sizeof info);
        printf("window private=%.2f MiB peak working=%.2f MiB, search %.2f ms\n",
               info.PrivateUsage / 1048576., info.PeakWorkingSetSize / 1048576., queryMs);
        PostQuitMessage(0);
        return;
    }
    if (phase == 0) {
        if (db.limited || db.size[0] != 505000)
            ExitProcess(44);
        if (db.errors || !db.n || !db.hits || db.files[0] != 10000)
            ExitProcess(31);
        resizeSmoke();
        printf("mode=%s ", tree ? "tree" : "file");
        printf("window initial: %u entries, %.2f ms\n", db.n, scanMs);
        phase++;
        if (tree && db.hits != 101)
            ExitProcess(39);
        if (!tree && db.hits != 10100)
            ExitProcess(38);
        SetWindowTextW(edit, L"ext:txt invoice");
        mode(0);
    } else if (phase == 1) {
        if (db.hits != 100)
            ExitProcess(32);
        phase++;
        SetWindowTextW(edit, L"");
        mode(1);
    } else if (phase == 2) {
        if (db.hits != 101)
            ExitProcess(33);
        HDC dc = GetDC(app);
        paintMap(dc);
        ReleaseDC(app, dc);
        if (!nt)
            ExitProcess(34);

        phase++;
        item(1, 0);
    } else if (phase == 3) {
        if (db.hits != 201 || !dir)
            ExitProcess(35);
        phase++;
        goUp();
    } else if (phase == 4) {
        if (db.hits != 201 || dir)
            ExitProcess(47);
        phase++;
        NMITEMACTIVATE click = {0};
        click.hdr.hwndFrom = list;
        click.hdr.code = NM_CLICK;
        click.iItem = 102;
        click.ptAction.x = indent(db.ids[102]) + D(17);
        SendMessageW(app, WM_NOTIFY, 0, (LPARAM)&click);
    } else if (phase == 5) {
        if (db.hits != 301 || parentId(db.ids[2]) != db.ids[1] ||
            parentId(db.ids[103]) != db.ids[102])
            ExitProcess(48);
        phase++;
        SetWindowTextW(edit, L"invoice");
        request(0);
    } else if (phase == 6) {
        if (db.hits != 201)
            ExitProcess(49);
        phase++;
        SetWindowTextW(edit, L"");
        request(0);
    } else if (phase == 7) {
        if (db.hits != 301)
            ExitProcess(50);
        phase++;
        item(1, 0);
    } else if (phase == 8) {
        if (db.hits != 201 || parentId(db.ids[3]) != db.ids[2])
            ExitProcess(51);
        phase++;
        goUp();
    } else if (phase == 9) {
        if (db.hits != 201 || dir)
            ExitProcess(52);
        HDC dc = GetDC(app);
        paintMap(dc);
        ReleaseDC(app, dc);
        if (!nt)
            ExitProcess(53);
        phase++;
        SendMessageW(app, WM_LBUTTONDOWN, 0, MAKELPARAM(box[0].left + 1, box[0].top + 1));
    } else if (phase == 10) {
        U selectedRow = ListView_GetNextItem(list, -1, LVNI_SELECTED);
        if (!dir || !expanded(dir) || selectedRow >= db.hits || db.ids[selectedRow] != dir)
            ExitProcess(36);
        ListView_SetItemState(list, -1, 0, LVIS_SELECTED);
        U parent = 0, other = 0;
        for (U row = 1; row < db.hits; row++) {
            if (parentId(db.ids[row]))
                continue;
            if (!parent && row + 1 < db.hits && parentId(db.ids[row + 1]) == db.ids[row])
                parent = row;
            else if (!other)
                other = row;
        }
        if (!parent || !other)
            ExitProcess(75);
        U rows[] = {parent, parent + 1, other};
        for (U i = 0; i < len(rows); i++)
            ListView_SetItemState(list, rows[i], LVIS_SELECTED, LVIS_SELECTED);
        if (ListView_GetSelectedCount(list) != 3)
            ExitProcess(70);
        performSelection(REVEAL_ITEMS);
        if (testItems != 3 || testGroups != 2)
            ExitProcess(76);
        ListView_EnsureVisible(list, parent, FALSE);
        RECT where;
        if (!ListView_GetItemRect(list, parent, &where, LVIR_BOUNDS))
            ExitProcess(77);
        LPARAM point = MAKELPARAM(D(80), (where.top + where.bottom) / 2);
        SendMessageW(list, WM_RBUTTONDOWN, MK_RBUTTON, point);
        SendMessageW(list, WM_RBUTTONUP, 0, point);
        if (ListView_GetSelectedCount(list) != 3)
            ExitProcess(78);
        if (testPrompts != 1 || acting || db.files[0] != 10000)
            ExitProcess(71);
        U ids[] = {db.ids[parent], db.ids[parent + 1], db.ids[other]};
        U n = reduceSelection(ids, 3);
        if (n != 2 || !pruneItems(ids, n) || db.files[0] != 9800 || removedCount != 202)
            ExitProcess(72);
        phase++;
        SetWindowTextW(edit, L"invoice");
        request(0);
        return;
    } else if (phase == 11) {
        if (db.hits != 197)
            ExitProcess(73);
        phase++;
        mode(0);
        return;
    } else {
        if (phase == 12 && db.hits == 98) {
            ListView_SetItemState(list, 1, LVIS_SELECTED, LVIS_SELECTED);
            if (ListView_GetSelectedCount(list) != 2 || rootSelected())
                ExitProcess(83);
            performSelection(RECYCLE_ITEMS);
            if (testPrompts != 2 || acting || kindCount != 2)
                ExitProcess(84);
            printf("Search multi-select, first row, extension index and cancellation OK.\n");
            phase++;
            oneAction(EXPLORE_TREE, db.ids[0]);
            return;
        }
        if (phase != 13 || !tree || !focusId || (db.par[focusId] & DIR) ||
            !expanded(parentId(focusId)))
            ExitProcess(74);
        U folder = parentId(focusId);
        if (!contentsOf(folder) || batch.count != 100)
            ExitProcess(85);
        endAction();
        printf("Jump from search to expanded tree and indexed folder contents OK.\n");
        printf("Three selected, one confirmation cancelled; synthetic removal verified in both "
               "views.\n");
        PROCESS_MEMORY_COUNTERS_EX info = {0};
        GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&info, sizeof info);
        printf("UI smoke OK; private=%.2f MiB peak_rss=%.2f MiB\n", info.PrivateUsage / 1048576.,
               info.PeakWorkingSetSize / 1048576.);
        PostQuitMessage(0);
    }
}
static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if ((menu2 || menu3) && (m == WM_MENUCHAR || m == WM_INITMENUPOPUP ||
                             ((m == WM_DRAWITEM || m == WM_MEASUREITEM) && !w))) {
        LRESULT result = 0;
        if (menu3 && menu3->lpVtbl->HandleMenuMsg2(menu3, m, w, l, &result) == S_OK)
            return result;
        if (menu2 && menu2->lpVtbl->HandleMenuMsg(menu2, m, w, l) == S_OK)
            return TRUE;
        return DefWindowProcW(h, m, w, l);
    }
    if (acting && (m == WM_CLOSE || m == WM_APP + 5 || m == WM_COMMAND || m == WM_LBUTTONDOWN ||
                   m == WM_TIMER))
        return 0;
    switch (m) {
    case ACTION_DONE:
        actionDone();
        return 0;
    case WM_CREATE:
        app = h;
        init();
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PRINTCLIENT:
        paint((HDC)w);
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(app, &ps);
        {
            RECT r;
            GetClientRect(h, &r);
            HDC mem = CreateCompatibleDC(dc);
            HBITMAP bmp = CreateCompatibleBitmap(dc, r.right, r.bottom);
            HGDIOBJ old = SelectObject(mem, bmp);
            paint(mem);
            BitBlt(dc, 0, 0, r.right, r.bottom, mem, 0, 0, SRCCOPY);
            SelectObject(mem, old);
            DeleteObject(bmp);
            DeleteDC(mem);
        }
        EndPaint(app, &ps);
        return 0;
    }
    case WM_DRAWITEM:
        drawButton((DRAWITEMSTRUCT *)l);
        return TRUE;
    case WM_CTLCOLORSTATIC:
        SetTextColor((HDC)w, GRAY);
        SetBkColor((HDC)w, BG);
        return (LRESULT)bg;
    case WM_CTLCOLOREDIT:
        SetTextColor((HDC)w, NAV);
        SetBkColor((HDC)w, WHITE);
        return (LRESULT)white;
    case WM_EXITSIZEMOVE:
        RedrawWindow(app, NULL, NULL,
                     RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN | RDW_UPDATENOW);
        return 0;
    case WM_SIZE:
        if (list && w != SIZE_MINIMIZED)
            layout();
        return 0;
    case WM_GETMINMAXINFO:
        ((MINMAXINFO *)l)->ptMinTrackSize = (POINT){D(820), D(535)};
        return 0;
    case WM_COMMAND: {
        int id = LOWORD(w);
        if (id == ID_QUERY && HIWORD(w) == EN_CHANGE) {
            SetTimer(h, 2, 35, NULL);
            return 0;
        }
        if (id == ID_QUERY || id == ID_PATH) {
            InvalidateRect(h, NULL, FALSE);
            return 0;
        }
        if (HIWORD(w) != BN_CLICKED)
            break;
        switch (id) {
        case ID_SIZE:
            if (!busy) {
                logical = !logical;
                SetWindowTextW(units, logical ? L"Logical" : L"On disk");
                request(0);
            }
            break;
        case ID_HOME:
            if (!busy) {
                KillTimer(app, 2);
                showPage(page == 1 ? 0 : 1);
            }
            break;
        case ID_FILE:
            mode(0);
            break;
        case ID_TREE:
            mode(1);
            break;
        case ID_START:
            if (page == 1) {
                selectDrive();
                break;
            }
            if (busy && job.scan) {
                InterlockedExchange(&stop, 1);
                rescan = 0;
            } else
                start();
            break;
        case ID_PICK:
            choose();
            break;
        case ID_UP:
            if (tree)
                goUp();
            else
                performSelection(EXPLORE_TREE);
            break;
        case ID_CLEAR:
            SetWindowTextW(edit, L"");
            SetFocus(edit);
            break;
        case ID_COPY:
        case ID_SHOW:
            performSelection(id == ID_COPY ? COPY_PATHS : REVEAL_ITEMS);
            break;
        }
        return 0;
    }
    case WM_NOTIFY: {
        NMHDR *nm = (NMHDR *)l;
        if (nm->hwndFrom != list)
            break;
        if (nm->code == LVN_GETDISPINFOW)
            display((NMLVDISPINFOW *)l);
        if (nm->code == LVN_COLUMNCLICK) {
            int j = ((NMLISTVIEW *)l)->iSubItem;
            if (j < 2) {
                int order = j == 0 ? 2 : 1;
                reverse = sortBy == order ? !reverse : 0;
                sortBy = order;
                request(0);
            }
        }
        if (!busy && (nm->code == LVN_ITEMCHANGED || nm->code == LVN_ODSTATECHANGED)) {
            U n = ListView_GetSelectedCount(list);
            if (n > 1) {
                WCHAR text[180];
                swprintf(text, len(text),
                         L"%u selected      /      Right-click for actions      /      Del   "
                         L"Recycle      /      Shift+Del   Delete permanently",
                         n);
                SetWindowTextW(status, text);
            } else
                SetWindowTextW(status, msg);
        }
        if (!busy && tree && nm->code == LVN_ITEMCHANGED) {
            NMLISTVIEW *v = (NMLISTVIEW *)l;
            if ((v->uNewState & LVIS_SELECTED) && (U)v->iItem < db.hits &&
                focusId != db.ids[v->iItem])
                selectNode(db.ids[v->iItem]);
        }
        if (!busy && (nm->code == NM_CLICK || nm->code == NM_DBLCLK)) {
            NMITEMACTIVATE *v = (NMITEMACTIVATE *)l;
            U row = v->iItem;
            if (row < db.hits) {
                int x = v->ptAction.x - indent(db.ids[row]);
                int arrow = tree && x >= D(5) && x < D(33) && hasKids(db.ids[row]);
                if (!(v->uKeyFlags & (LVKF_CONTROL | LVKF_SHIFT)) &&
                    ((nm->code == NM_CLICK && arrow) || (nm->code == NM_DBLCLK && !arrow)))
                    item(row, 0);
            }
        }
        if (nm->code == NM_CUSTOMDRAW && !busy && !db.hits) {
            NMLVCUSTOMDRAW *c = (NMLVCUSTOMDRAW *)l;
            if (c->nmcd.dwDrawStage == CDDS_PREPAINT) {
                RECT rc;
                GetClientRect(list, &rc);
                fill(c->nmcd.hdc, rc, WHITE);
                label(c->nmcd.hdc, rc, L"No matches. Clear the filter or try another name.", medium,
                      GRAY, DT_CENTER);
                return CDRF_SKIPDEFAULT;
            }
        }
        if (nm->code == NM_CUSTOMDRAW) {
            NMLVCUSTOMDRAW *c = (NMLVCUSTOMDRAW *)l;
            if (c->nmcd.dwDrawStage == CDDS_PREPAINT)
                return CDRF_NOTIFYITEMDRAW;
            if (c->nmcd.dwDrawStage == CDDS_ITEMPREPAINT && !busy && c->nmcd.dwItemSpec < db.hits) {
                drawRow(c);
                return CDRF_SKIPDEFAULT;
            }
        }
        return 0;
    }
    case WM_MOUSEWHEEL:
        if (!page && !busy && sidebar) {
            POINT pt = {(short)LOWORD(l), (short)HIWORD(l)};
            ScreenToClient(h, &pt);
            if (PtInRect(&rail, pt)) {
                typeOffset = max(0, typeOffset + (GET_WHEEL_DELTA_WPARAM(w) > 0 ? -3 : 3));
                InvalidateRect(app, &rail, FALSE);
                return 0;
            }
        }
        if (page) {
            int step = GET_WHEEL_DELTA_WPARAM(w) > 0 ? -1 : 1;
            if (page == 1)
                topDrive = max(0, min(driveCount - driveRows, topDrive + step));
            else if (step < 0 || moreRows)
                scrollAt = max(0, scrollAt + 3 * step);
            InvalidateRect(h, NULL, FALSE);
            return 0;
        }
        break;
    case WM_MOUSELEAVE:
        if (!busy && hot >= 300)
            SetWindowTextW(status, msg);
        hot = -1;
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_MOUSEMOVE:
        if (!page) {
            int i = hitInsight((POINT){(short)LOWORD(l), (short)HIWORD(l)});
            if (hot != i) {
                if (!busy && i >= 300 && (U)(i - 300) < nt) {
                    WCHAR path[CAP];
                    if (full(tiles[i - 300], path))
                        SetWindowTextW(status, path);
                } else if (!busy && hot >= 300)
                    SetWindowTextW(status, msg);
                hot = i;
                TRACKMOUSEEVENT track = {sizeof(track), TME_LEAVE, h, 0};
                TrackMouseEvent(&track);
                InvalidateRect(h, NULL, FALSE);
            }
        }
        if (page == 2) {
            POINT pt = {(short)LOWORD(l), (short)HIWORD(l)};
            int index = PtInRect(&pane, pt) ? (pt.y - pane.top) / D(39) : -1;
            if (index != hover) {
                hover = index;
                InvalidateRect(h, NULL, FALSE);
            }
        }
        break;
    case WM_SETCURSOR:
        if (!page && LOWORD(l) == HTCLIENT && (HWND)w == h) {
            POINT point;
            GetCursorPos(&point);
            ScreenToClient(h, &point);
            if (hitInsight(point) >= 0) {
                SetCursor(LoadCursor(NULL, IDC_HAND));
                return TRUE;
            }
        }
        if (page == 2 && LOWORD(l) == HTCLIENT) {
            POINT pt;
            GetCursorPos(&pt);
            ScreenToClient(h, &pt);
            if (PtInRect(&sizeHeader, pt)) {
                SetCursor(LoadCursor(NULL, IDC_HAND));
                return TRUE;
            }
        }
        break;
    case WM_LBUTTONDOWN:
        if (!page && !busy) {
            int i = hitInsight((POINT){(short)LOWORD(l), (short)HIWORD(l)});
            if (i >= 0 && i < 300) {
                chooseInsight(i);
                return 0;
            }
        }
        if (page) {
            pageClick((POINT){(short)LOWORD(l), (short)HIWORD(l)});
            return 0;
        }
        if (!busy && (short)HIWORD(l) >= D(220) && (short)HIWORD(l) < D(253)) {
            int x = (short)LOWORD(l);
            if (x >= colX[0] && x < colX[2]) {
                int order = x < colX[1] ? 2 : 1;
                reverse = sortBy == order ? !reverse : 0;
                sortBy = order;
                InvalidateRect(app, NULL, FALSE);
                request(0);
            } else if (tree && x >= colX[3] && x < colX[4])
                SendMessageW(units, BM_CLICK, 0, 0);
            return 0;
        }
        if (tree && !busy) {
            POINT p = {(short)LOWORD(l), (short)HIWORD(l)};
            for (U i = 0; i < nt; i++)
                if (PtInRect(box + i, p)) {
                    jumpTile(tiles[i]);
                    break;
                }
        }
        return 0;
    case WM_TIMER:
        if (w == 2)
            request(0);
        else if (w == 1 && page == 2 && !IsIconic(h))
            InvalidateRect(h, NULL, FALSE);
        else if (w == 3 && testing)
            ExitProcess(37);
        return 0;
    case DONE:
        updateView();
        if (testing && !busy)
            smoke();
        return 0;
    case WM_APP + 5:
        if (tree != (w != 0))
            mode(w != 0);
        if (!testing) {
            if (IsIconic(h))
                ShowWindow(h, SW_RESTORE);
            SetForegroundWindow(h);
            SetFocus(page ? h : edit);
        }
        return 0;
    case WM_DESTROY:
        InterlockedExchange(&stop, 1);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}
unsigned lens_run(void) {
    QueryPerformanceFrequency(&hz);
    int argc = 0;
    WCHAR **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argc == 3 && !wcscmp(argv[1], L"--bench"))
        return bench(argv[2]);
    testing = argc == 3 && !wcscmp(argv[1], L"--smoke");
    if (argc == 2 && !wcscmp(argv[1], L"--million-ui"))
        testing = 2;
    tree = FindResourceW(NULL, MAKEINTRESOURCEW(27), RT_RCDATA) != NULL;
    if (argc > 1 && !wcscmp(argv[1], L"--tree"))
        tree = 1;
    const WCHAR *cls = testing ? L"LumaSmokeV1" : L"LumaIndexV51";
    HWND existing = FindWindowW(cls, NULL);
    if (!testing && existing && argc == 1) {
        DWORD pid = 0;
        GetWindowThreadProcessId(existing, &pid);
        AllowSetForegroundWindow(pid);
        PostMessageW(existing, WM_APP + 5, tree, 0);
        return 0;
    }
    SetProcessDPIAware();
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX ic = {sizeof ic, ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&ic);
    WNDCLASSW c = {.lpfnWndProc = proc,
                   .hInstance = GetModuleHandleW(NULL),
                   .hCursor = LoadCursor(NULL, IDC_ARROW),
                   .lpszClassName = cls,
                   .hIcon = LoadIcon(GetModuleHandleW(NULL), MAKEINTRESOURCEW(1))};
    RegisterClassW(&c);
    RECT workArea;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
    dpi = GetDpiForSystem();
    int width = min(D(1440), workArea.right - workArea.left),
        height = min(D(900), workArea.bottom - workArea.top);
    HWND h = CreateWindowExW(0, cls, L"Luma", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                             (workArea.left + workArea.right - width) / 2,
                             (workArea.top + workArea.bottom - height) / 2, width, height, NULL,
                             NULL, c.hInstance, NULL);
    if (!h)
        return 10;
    HMODULE dwm = LoadLibraryExW(L"dwmapi.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (dwm) {
        HRESULT(WINAPI * setAttr)(HWND, DWORD, LPCVOID, DWORD) =
            (void *)GetProcAddress(dwm, "DwmSetWindowAttribute");
        DWORD dark = 1, color = INK;
        if (setAttr) {
            setAttr(h, 20, &dark, sizeof dark);
            setAttr(h, 35, &color, sizeof color);
        }
        FreeLibrary(dwm);
    }
    mode(tree);
    if (testing == 1) {
        showPage(1);
        if (page != 1 || db.n || busy || !IsWindowEnabled(refresh))
            return 45;
    }
    SetTimer(app, 1, 140, NULL);
    int immediate = testing || (argc > 1 && argv[1][0] != L'-');
    if (immediate) {
        SetWindowTextW(pathBox, testing == 2 ? L"." : testing ? argv[2] : argv[1]);
        start();
    } else
        showPage(1);
    if (!testing) {
        ShowWindow(h, SW_SHOW);
        UpdateWindow(h);
        SetFocus(app);
    } else
        SetTimer(app, 3, 30000, NULL);
    MSG m;
    while (GetMessageW(&m, NULL, 0, 0) > 0) {
        if (!acting && !page && m.message == WM_SYSKEYDOWN && m.wParam == VK_RETURN &&
            GetFocus() == list) {
            performSelection(PROPS);
            continue;
        }
        if (m.message == WM_KEYDOWN) {
            HWND f = GetFocus();
            int ctrl = GetKeyState(VK_CONTROL) < 0;
            if (page) {
                if (m.wParam == VK_ESCAPE) {
                    if (page == 2)
                        InterlockedExchange(&stop, 1);
                    else if (db.n)
                        showPage(0);
                    continue;
                }
                if (page == 1 && (m.wParam == VK_UP || m.wParam == VK_DOWN)) {
                    selected = max(0, min(driveCount - 1, selected + (m.wParam == VK_UP ? -1 : 1)));
                    if (selected < topDrive)
                        topDrive = selected;
                    if (selected >= topDrive + driveRows)
                        topDrive = selected - driveRows + 1;
                    InvalidateRect(h, NULL, FALSE);
                    continue;
                }
                if (m.wParam == VK_RETURN) {
                    if (f == pick || f == home || f == refresh)
                        SendMessageW(f, BM_CLICK, 0, 0);
                    else if (page == 1)
                        selectDrive();
                    continue;
                }
                if (m.wParam == VK_TAB) {
                    SetFocus(GetNextDlgTabItem(h, f, GetKeyState(VK_SHIFT) < 0));
                    continue;
                }
                TranslateMessage(&m);
                DispatchMessageW(&m);
                continue;
            }
            if (acting)
                continue;
            if (f == list && !busy && ctrl && m.wParam == 'E') {
                performSelection(REVEAL_ITEMS);
                continue;
            }
            if (f == list && !busy && m.wParam == VK_DELETE) {
                if (!(m.lParam & (1L << 30)))
                    performSelection(GetKeyState(VK_SHIFT) < 0 ? ERASE_ITEMS : RECYCLE_ITEMS);
                continue;
            }
            if (ctrl && m.wParam == 'F') {
                SetFocus(edit);
                SendMessage(edit, EM_SETSEL, 0, -1);
                continue;
            }
            if (ctrl && m.wParam == 'L') {
                SetFocus(pathBox);
                SendMessage(pathBox, EM_SETSEL, 0, -1);
                continue;
            }
            if (ctrl && m.wParam == 'C' && f == list) {
                performSelection(COPY_PATHS);
                continue;
            }
            if (m.wParam == VK_F5) {
                start();
                continue;
            }
            if (m.wParam == VK_ESCAPE) {
                if (busy && job.scan)
                    InterlockedExchange(&stop, 1);
                else
                    SetWindowTextW(edit, L"");
                continue;
            }
            if (m.wParam == VK_RETURN && f == pathBox) {
                start();
                continue;
            }
            if (m.wParam == VK_RETURN && (f == list || f == edit)) {
                item(ListView_GetNextItem(list, -1, LVNI_SELECTED), 0);
                continue;
            }
            if (m.wParam == VK_DOWN && f == edit) {
                SetFocus(list);
                continue;
            }
            if (tree && !busy && f == list && (m.wParam == VK_LEFT || m.wParam == VK_RIGHT)) {
                U row = ListView_GetNextItem(list, -1, LVNI_SELECTED);
                if (row < db.hits) {
                    U id = db.ids[row];
                    int right = m.wParam == VK_RIGHT;
                    if (hasKids(id) && !!expanded(id) != right)
                        item(row, 0);
                    else if (!right)
                        goUp();
                    else if (row + 1 < db.hits && parentId(db.ids[row + 1]) == id) {
                        ListView_SetItemState(list, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
                        ListView_SetItemState(list, row + 1, LVIS_SELECTED | LVIS_FOCUSED,
                                              LVIS_SELECTED | LVIS_FOCUSED);
                        ListView_EnsureVisible(list, row + 1, FALSE);
                    }
                }
                continue;
            }
            if (m.wParam == VK_BACK && f == list) {
                goUp();
                continue;
            }
            if (m.wParam == VK_TAB) {
                SetFocus(GetNextDlgTabItem(h, f, GetKeyState(VK_SHIFT) < 0));
                continue;
            }
        }
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    return 0;
}
// Luma 0.5.0

