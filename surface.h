// Native scan views. Keep the data snapshot short and release the gate before GDI.
#define LINE RGB(55, 54, 77)
#define PALE RGB(60, 48, 93)
#define MINT RGB(27, 64, 64)
#define DIM RGB(160, 159, 185)
#define ID_SIZE 22
#define ID_HOME 23
static int page = 1, driveCount, selected = -1, topDrive, driveRows, scrollAt, visibleRows,
           hover = -1, moreRows;
static HWND units, home;
static HFONT heading, number, smallFont, icons, device, medium;
static WCHAR note[180];
static struct Drive {
    WCHAR root[8], name[128];
    Q total, free;
    UINT kind;
} drives[26];
static RECT driveRect[26], rowRect[100], pane;
static U rowID[100];
static void layout(void);
static void start(void);
static void choose(void);
static void request(int);
static HFONT face(int, int);
static void roundBox(HDC dc, RECT r, int radius, COLORREF bgc, COLORREF edge) {
    HGDIOBJ a = SelectObject(dc, GetStockObject(DC_PEN)),
            b = SelectObject(dc, GetStockObject(DC_BRUSH));
    SetDCPenColor(dc, edge);
    SetDCBrushColor(dc, bgc);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, D(radius * 2), D(radius * 2));
    SelectObject(dc, a);
    SelectObject(dc, b);
}
static void textAt(HDC dc, int x, int y, int w, int h, LPCWSTR s, HFONT f, COLORREF c, int align) {
    label(dc, (RECT){x, y, x + w, y + h}, s, f, c, align);
}
static void glyph(HDC dc, int x, int y, int n, LPCWSTR s, HFONT f, COLORREF c) {
    textAt(dc, x, y, D(n), D(n), s, f, c, DT_CENTER);
}
static void bar(HDC dc, int x, int y, int w, int height, double fraction, COLORREF color) {
    int h = D(height);
    roundBox(dc, (RECT){x, y, x + w, y + h}, height / 2, RGB(52, 51, 74), RGB(52, 51, 74));
    if (fraction > 0)
        roundBox(dc, (RECT){x, y, x + max(h, (int)(w * min(1., fraction))), y + h}, height / 2,
                 color, color);
}
static void folderIcon(HDC dc, int x, int y) {
    roundBox(dc, (RECT){x, y, x + D(9), y + D(7)}, 2, RGB(121, 91, 198), RGB(121, 91, 198));
    roundBox(dc, (RECT){x, y + D(3), x + D(19), y + D(16)}, 3, RGB(183, 158, 255),
             RGB(183, 158, 255));
}
#include "dusk.h"
static void drivesList(void) {
    driveCount = topDrive = 0;
    selected = -1;
    note[0] = 0;
    DWORD bits = GetLogicalDrives();
    DWORD oldMode = 0;
    SetThreadErrorMode(SEM_FAILCRITICALERRORS, &oldMode);
    for (int i = 0; i < 26; i++)
        if (bits & (1u << i)) {
            struct Drive *d = &drives[driveCount];
            ZeroMemory(d, sizeof *d);
            swprintf(d->root, 8, L"%c:\\", L'A' + i);
            d->kind = GetDriveTypeW(d->root);
            if (d->kind != DRIVE_FIXED && d->kind != DRIVE_REMOVABLE && d->kind != DRIVE_RAMDISK)
                continue;
            if (d->kind == DRIVE_FIXED) {
                GetVolumeInformationW(d->root, d->name, 128, NULL, NULL, NULL, NULL, 0);
                GetDiskFreeSpaceExW(d->root, NULL, (ULARGE_INTEGER *)&d->total,
                                    (ULARGE_INTEGER *)&d->free);
            }
            if (!*d->name)
                wcscpy(d->name, d->kind == DRIVE_REMOVABLE ? L"Removable drive" : L"Local disk");
            if (selected < 0 || d->root[0] == L'C')
                selected = driveCount;
            driveCount++;
        }
    SetThreadErrorMode(oldMode, NULL);
}
static int margin(int w) { return max(D(36), (w - D(800)) / 2); }
static int pickerTop(int h) { return D(81) + min(D(150), max(0, h - D(665))); }
static void picker(HDC dc, RECT win) {
    int l = margin(win.right), r = win.right - l, w = r - l, y = pickerTop(win.bottom);
    textAt(dc, l, y, w, D(46), L"Where should we look?", displayFace, NAV, 0);
    textAt(dc, l, y + D(49), w, D(25),
           L"Choose a drive to index, or browse to a folder for a smaller scan.", font, GRAY, 0);
    y += D(94);
    textAt(dc, l, y, w, D(20), L"Available drives", bold, DIM, 0);
    y += D(32);
    driveRows = max(1, (win.bottom - y - D(149)) / D(86));
    topDrive = max(0, min(topDrive, driveCount - driveRows));
    ZeroMemory(driveRect, sizeof driveRect);
    for (int i = topDrive; i < min(driveCount, topDrive + driveRows); i++) {
        struct Drive *d = drives + i;
        int on = i == selected;
        RECT rect = {l, y, r, y + D(76)};
        driveRect[i] = rect;
        roundBox(dc, rect, 13, on ? PALE : WHITE, on ? BLUE : LINE);
        roundBox(dc, (RECT){l + D(16), y + D(16), l + D(60), y + D(60)}, 11, on ? WHITE : BG,
                 on ? WHITE : BG);
        glyph(dc, l + D(16), y + D(16), 44, L"\xeda2", device, on ? BLUE : GRAY);
        WCHAR name[170], free[40], total[40], detail[120];
        swprintf(name, len(name), L"%ls  (%c:)", d->name, d->root[0]);
        textAt(dc, l + D(78), y + D(12), w / 2 - D(75), D(25), name, medium, NAV, 0);
        textAt(dc, l + D(78), y + D(38), w / 2 - D(75), D(23),
               d->kind == DRIVE_REMOVABLE ? L"Removable storage" : L"Local storage", font, GRAY, 0);
        int x = l + w / 2 + 10, span = r - x - D(70);
        if (d->total) {
            bytes(d->free, free);
            bytes(d->total, total);
            swprintf(detail, len(detail), L"%ls free of %ls", free, total);
            textAt(dc, x, y + D(12), span, D(25), detail, font, GRAY, 0);
            bar(dc, x, y + D(45), span, 7, (double)(d->total - d->free) / d->total,
                d->free * 10 < d->total ? RGB(255, 145, 122)
                : on                    ? BLUE
                                        : RGB(122, 144, 191));
        }
        glyph(dc, r - D(53), y + D(20), 36, on ? L"\xe73e" : L"\xea3a", icons, on ? BLUE : DIM);
        y += D(86);
    }
    if (!driveCount) {
        textAt(dc, l, y, w, D(40), L"No local drives found. Choose a folder instead.", font, GRAY,
               0);
        y += D(55);
    }
    if (driveCount > driveRows)
        textAt(dc, l, y, w, D(24), L"Scroll or use the arrow keys to see more drives", font, DIM,
               0);
    textAt(dc, l, win.bottom - D(57), w, D(24),
           *note ? note : L"Local scan    /    Index kept in memory until you close Luma", font,
           *note ? RGB(255, 155, 123) : GRAY, 0);
}
typedef struct {
    U id, depth, files;
    Q weight;
    int state, child, open;
    WCHAR name[300];
} LiveRow;
static struct {
    LiveRow rows[100];
    U count, total, done, workers, files, closed, issues, skipped;
    Q weight;
    WCHAR path[CAP];
    int more;
} snap;
static int liveAscending;
static RECT sizeHeader;
// All links are protected by gate. Discovery and worker assignment use the
// append-only branch array, so reordering siblings never moves a worker's target.
static int beforeOrEqual(U a, U b) {
    Q x = branches[a].bytes, y = branches[b].bytes;
    return liveAscending ? x <= y : x >= y;
}
static U detachRun(U head) {
    U tail = head;
    while (branches[tail].next && beforeOrEqual(tail, branches[tail].next))
        tail = branches[tail].next;
    U rest = branches[tail].next;
    branches[tail].next = 0;
    return rest;
}
// Natural merge sort: preserve the order of ties and reuse already sorted runs.
// Only dirty expanded sibling chains visited by the viewport need work.
static void orderChildren(Branch *p) {
    if (!p->dirty && p->ascending == liveAscending)
        return;
    p->dirty = 0;
    p->ascending = liveAscending;
    if (p->first == p->last)
        return;
    for (;;) {
        U rest = p->first, tail = 0, runs = 0;
        while (rest) {
            U a = rest, b = detachRun(a);
            rest = b ? detachRun(b) : 0;
            runs++;
            while (a || b) {
                U *source = (!b || (a && beforeOrEqual(a, b))) ? &a : &b;
                U k = *source;
                *source = branches[k].next;
                if (tail)
                    branches[tail].next = k;
                else
                    p->first = k;
                tail = k;
            }
        }
        branches[tail].next = 0;
        p->last = tail;
        if (runs == 1)
            return;
    }
}
static U advance(U id, U *depth) {
    Branch *p = branches + id;
    if (p->open && p->first) {
        orderChildren(p);
        (*depth)++;
        return p->first;
    }
    while (id && !branches[id].next) {
        id = branches[id].parent;
        (*depth)--;
    }
    return branches[id].next;
}
static void snapshot(int rows) {
    if (!TryAcquireSRWLockExclusive(&gate))
        return;
    snap.count = 0;
    snap.more = 0;
    if (discovered) {
        snap.total = discovered;
        snap.done = finished;
        snap.workers = running;
        snap.closed = complete;
        snap.weight = branches[0].bytes;
        snap.files = branches[0].files;
        snap.issues = liveErrors;
        snap.skipped = liveLinks;
        snap.path[0] = 0;
        for (int j = 0; j < WORKERS; j++)
            if (activity[j]) {
                full(branches[activity[j] - 1].id, snap.path);
                break;
            }
        U depth = 0, k = 0;
        for (int i = 0; i < scrollAt; i++) {
            U next = advance(k, &depth);
            if (!next) {
                scrollAt = i;
                break;
            }
            k = next;
        }
        while (snap.count < (U)rows) {
            Branch *p = &branches[k];
            LiveRow *v = &snap.rows[snap.count++];
            v->id = k;
            v->depth = depth;
            v->files = p->files;
            v->weight = p->bytes;
            v->child = p->first != 0;
            v->open = p->open;
            v->state = p->activeBelow ? 1 : !p->read || p->pending ? 0 : p->failed ? 3 : 2;
            if (k)
                itemName(p->id, v->name, len(v->name));
            else
                lstrcpynW(v->name, db.root, len(v->name));
            k = advance(k, &depth);
            if (!k)
                break;
        }
        snap.more = k != 0;
    }
    ReleaseSRWLockExclusive(&gate);
}
static void countText(Q n, WCHAR *out) {
    WCHAR s[40];
    swprintf(s, 40, L"%llu", n);
    int m = (int)wcslen(s);
    for (int i = 0; i < m; i++) {
        if (i && (m - i) % 3 == 0)
            *out++ = L',';
        *out++ = s[i];
    }
    *out = 0;
}
static void live(HDC dc, RECT win) {
    int l = D(28), r = win.right - l, w = r - l, y = D(86);
    int height = D(39), first = D(315);
    snapshot(min(100, max(1, (win.bottom - first - D(49)) / height)));
    visibleRows = snap.count;
    moreRows = snap.more;
    WCHAR num[128], sz[40], info[512], clock[80];
    int sec = (int)((now() - startedAt) / 1000);
    swprintf(clock, len(clock), L"%02d:%02d elapsed", sec / 60, sec % 60);
    textAt(dc, l, y, w - D(200), D(40), stop ? L"Stopping scan..." : L"Scanning folders", heading,
           NAV, 0);
    textAt(dc, r - D(195), y, D(195), D(40), clock, font, GRAY, DT_RIGHT);
    const WCHAR *active = *snap.path ? snap.path : nextPath;
    int n = (int)wcslen(active), limit = max(40, w / D(9));
    swprintf(info, len(info), L"%ls%.450ls", n > limit ? L"..." : L"", active + max(0, n - limit));
    textAt(dc, l, y + D(41), w, D(22), info, font, DIM, 0);
    int gap = D(14), col = (w - 2 * gap) / 3;
    for (int j = 0; j < 3; j++) {
        int x = l + (col + gap) * j;
        roundBox(dc, (RECT){x, D(166), x + col, D(245)}, 12, WHITE, LINE);
        textAt(dc, x + D(17), D(174), col - D(25), D(22),
               j == 0   ? L"Files indexed"
               : j == 1 ? L"Space on disk"
                        : L"Folders read / found",
               font, DIM, 0);
        if (j == 0)
            countText(snap.files, num);
        if (j == 1)
            bytes(snap.weight, num);
        if (j == 2) {
            countText(snap.done, sz);
            WCHAR total[40];
            countText(snap.total, total);
            swprintf(num, len(num), L"%ls / %ls", sz, total);
        }
        textAt(dc, x + D(17), D(198), col - D(26), D(36), num, number, j == 1 ? TEAL : NAV, 0);
    }
    bar(dc, l, D(257), w, 6, snap.total ? (double)snap.done / snap.total : 0, BLUE);
    roundBox(dc, (RECT){l, D(278), r, win.bottom - D(43)}, 12, WHITE, LINE);
    int sx = r - D(153), bx = r - D(295), fx = r - D(420);
    textAt(dc, l + D(17), D(280), w / 3, D(33), L"FOLDER TREE", smallFont, DIM, 0);
    textAt(dc, fx, D(280), D(97), D(33), L"FILES", smallFont, DIM, DT_RIGHT);
    sizeHeader = (RECT){bx, D(280), bx + D(107), D(313)};
    label(dc, sizeHeader, liveAscending ? L"ON DISK  \x2191" : L"ON DISK  \x2193", smallFont, BLUE,
          DT_RIGHT);
    textAt(dc, sx + D(16), D(280), D(106), D(33), L"STATUS", smallFont, DIM, 0);
    pane = (RECT){l, first, r, win.bottom - D(43)};
    for (int j = 0; j < visibleRows; j++) {
        LiveRow *v = &snap.rows[j];
        y = first + j * height;
        int x = l + D(13) + D(17) * min(7, v->depth);
        RECT row = {l + 1, y, r - 1, y + height};
        rowID[j] = v->id;
        rowRect[j] = row;
        if (j == hover || !v->id)
            fill(dc, row, !v->id ? RGB(49, 44, 75) : BG);
        fill(dc, (RECT){l + 1, y, r - 1, y + 1}, RGB(42, 43, 62));
        if (v->child)
            glyph(dc, x, y + D(8), 23, v->open ? L"\xe70d" : L"\xe76c", icons, GRAY);
        folderIcon(dc, x + D(27), y + D(11));
        textAt(dc, x + D(57), y, fx - x - D(58), height, v->name, v->id ? font : bold, NAV, 0);
        countText(v->files, num);
        bytes(v->weight, sz);
        textAt(dc, fx, y, D(97), height, num, font, GRAY, DT_RIGHT);
        textAt(dc, bx, y, D(107), height, sz, bold, NAV, DT_RIGHT);
        int state = v->state;
        COLORREF ink = state == 2   ? TEAL
                       : state == 1 ? BLUE
                       : state == 3 ? RGB(255, 187, 117)
                                    : DIM;
        COLORREF tint = state == 2   ? MINT
                        : state == 1 ? RGB(57, 47, 88)
                        : state == 3 ? RGB(70, 46, 42)
                                     : RGB(47, 48, 66);
        roundBox(dc, (RECT){sx, y + D(7), sx + D(116), y + D(32)}, 13, tint, tint);
        glyph(dc, sx + D(7), y + D(8), 22,
              state == 2   ? L"\xe73e"
              : state == 1 ? L"\xe895"
              : state == 3 ? L"\xe7ba"
                           : L"\xe823",
              icons, ink);
        textAt(dc, sx + D(35), y, D(80), height,
               state == 2   ? L"Done"
               : state == 1 ? L"Scanning"
               : state == 3 ? L"Partial"
                            : L"Queued",
               bold, ink, 0);
    }
    if (!visibleRows)
        textAt(dc, l, first, w, D(50), L"Opening location...", font, DIM, DT_CENTER);
    swprintf(info, len(info),
             L"%u folders complete    /    %u active    /    %u queued    /    %u errors    /    "
             L"%u links skipped",
             snap.closed, snap.workers, snap.total - snap.done - snap.workers, snap.issues,
             snap.skipped);
    textAt(dc, l, win.bottom - D(39), w - D(200), D(34), info, font, GRAY, 0);
    textAt(dc, r - D(200), win.bottom - D(39), D(200), D(34),
           moreRows ? L"Scroll for more folders" : L"Stop keeps partial results", font, DIM,
           DT_RIGHT);
}
static void surface(HDC dc, RECT win) {
    fill(dc, win, BG);
    topbar(dc, win.right);
    if (page == 1)
        picker(dc, win);
    else
        live(dc, win);
}
static void showPage(int to) {
    page = to;
    hover = -1;
    scrollAt = 0;
    HWND main[] = {tabs[0], tabs[1], pathBox, edit, scope,  copy,
                   show,    clear,   list,    up,   status, units};
    for (int i = 0; i < len(main); i++)
        ShowWindow(main[i], page ? SW_HIDE : SW_SHOWNA);
    ShowWindow(pick, page == 2 ? SW_HIDE : SW_SHOWNA);
    ShowWindow(home, (!page || (page == 1 && db.n && !busy)) ? SW_SHOWNA : SW_HIDE);
    SetWindowTextW(home, page ? L"Back to results" : L"Drives");
    SetWindowTextW(refresh, page == 1 ? L"Scan drive" : page == 2 ? L"Stop scan" : L"Rescan");
    SetWindowTextW(pick, page == 1 ? L"Browse folder..." : L"Folder...");
    if (page == 1)
        drivesList();
    if (page == 2) {
        liveAscending = liveTouched = 0;
        SetRectEmpty(&sizeHeader);
        startedAt = now();
        ZeroMemory(&snap, sizeof snap);
        visibleRows = 0;
    }
    layout();
    if (!testing)
        SetFocus(page ? app : edit);
}
static void selectDrive(void) {
    if (selected >= 0 && selected < driveCount) {
        SetWindowTextW(pathBox, drives[selected].root);
        start();
    } else
        choose();
}
static void pageClick(POINT p) {
    if (page == 1) {
        for (int i = 0; i < driveCount; i++)
            if (PtInRect(driveRect + i, p)) {
                selected = i;
                note[0] = 0;
                InvalidateRect(app, NULL, FALSE);
                return;
            }
    } else if (page == 2) {
        if (PtInRect(&sizeHeader, p)) {
            liveAscending = !liveAscending;
            scrollAt = 0;
            InvalidateRect(app, NULL, FALSE);
            return;
        }
        for (int i = 0; i < visibleRows; i++)
            if (PtInRect(rowRect + i, p)) {
                AcquireSRWLockExclusive(&gate);
                if (rowID[i] < discovered) {
                    liveTouched = 1;
                    branches[rowID[i]].open ^= 1;
                }
                ReleaseSRWLockExclusive(&gate);
                InvalidateRect(app, NULL, FALSE);
                return;
            }
    }
}
