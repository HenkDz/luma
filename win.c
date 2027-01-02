// Luma - native Windows front end for the Blood engine. No service. The network is used only for updates.
//
// store.h  index arrays        scan.h   live scanner       tree.h  hierarchy and sorting
// types.h  families, histogram theme.h  colors and motion  ui.h    zones and basic controls
// dusk.h   landscape           home.h   first screen       live.h  scan screen
// rows.h   tree and list       atlas.h  nested map         spectrum.h  type chart
// seek.h   search and filters  popup.h  menus, palette     actions.h, tools.h  file actions
// command.h  command list      links.h  shared space       keep.h  saved scans on disk
// change.h   what changed      trend.h  Changes view       renew.h open, refresh and save
// trail.h    sizes over time   history.h  chart of saved scans
// wire.h     GitHub by HTTPS     release.h  checks what came     update.h  installs a new version
// offer.h    updates on screen
// clean.h    what may go       tidy.h   Cleanup view       sweep.h checks and recycles
// git.h      runs Git safely   grove.h  finds worktrees    fell.h  removes, slims, tidies
// said.h     folders the user said can be made again
// peek.h     changes and diffs glade.h  Worktrees view     axe.h   asks and reports
// shell.h  layout and painting access.h screen readers     control.h  input and commands
#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#define CINTERFACE
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <windowsx.h>
#include <winioctl.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <math.h>
#include <psapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>
#include <winsqlite/winsqlite3.h>
#include "gfx.h"
#if __has_include("testbuild.h") // build.ps1 makes this file for LumaBench.exe only.
#include "testbuild.h"
#endif

#include "store.h"
#include "journal.h"
static double scanMs, queryMs, openMs;
#include "links.h"
#include "scan.h"
static int byName(const void *a, const void *b) {
    U x = *(U *)a, y = *(U *)b;
    U n = db.off[x + 1] - db.off[x], m = db.off[y + 1] - db.off[y];
    int c = _strnicmp(db.pool + db.off[x], db.pool + db.off[y], min(n, m));
    return c ? c : (int)n - (int)m;
}
static struct { // One request for the worker.
    int hierarchy, scan, order, reverse, clean;
    U scope;
    int compare;    // Compare with this earlier scan as well.
    int trail;      // Read all summaries for the history, see trail.h.
    WCHAR past[70];
    char query[4096];
} job;
#include "keep.h"
#include "tree.h"
#include "types.h"
#include "change.h"
#include "trail.h"
static void displayName(U id, WCHAR *out, int cap);
#include "clean.h"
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
    if (job.hierarchy)
        outline();
    else {
        db.hits = remaining(query());
        arrange(db.ids, db.hits);
    }
    queryMs = now() - t;
}
#include "bench.h"

#define DONE (WM_APP + 2)
#define SWITCH_MODE (WM_APP + 5)
#define ACTIVATE (WM_APP + 6)
#define DRIVE_KEY (WM_APP + 40) // Test hook for keys with modifiers, only with --driven.
static int queued, driven;
static int rescan; // A new scan was asked for and has not begun. It waits while indexHeld().
static int refreshing, waiting; // A refresh runs, or has ended and is not shown yet. See renew.h.
static WCHAR nextPath[CAP];
static POINT menuAt;
static int menuWaits;
static double wheelAt;
static void layout(void);
static void applyScale(void);
static int indexHeld(void);
static int sweepHolds(void);
static int fellHolds(void);
static void leaveFell(void);
static void loseGlade(void);
static int needsClean(void);
static void resetClean(void);
static void takeClean(Clean *c);
#include "theme.h"
#include "ui.h"
#include "command.h"
#include "dusk.h"
#include "rows.h"
#include "atlas.h"
#include "seek.h"
#include "spectrum.h"
#include "home.h"
#include "history.h"
#include "trend.h"
#include "tidy.h"
#include "live.h"
#include "actions.h"
#include "popup.h"
static void cancelPopup(void);
static void runItem(int i);
#include "sweep.h"
#include "wire.h"
#include "release.h"
#include "update.h"
#include "git.h"
#include "said.h"
#include "grove.h"
#include "fell.h"
#include "peek.h"
#include "glade.h"
#include "axe.h"
#include "access.h"
#include "fileindex.h"
#include "fileresults.h"
#include "shell.h"
#include "quick.h"
#include "renew.h"
#include "offer.h"
#include "settings.h"
#include "control.h"

static DWORD WINAPI work(void *unused) {
    if (job.scan == SCAN_NOW) {
        openMs = 0;
        if (testing == 2)
            bench(L"1000000");
        else {
            Q before = identify(db.root);
            scan(&db);
            db.key = before == identify(db.root) ? before : 0;
        }
    } else if (job.scan) {
        double t = now();
        openIndex(job.scan == OPEN_LAST);
        openMs = now() - t;
        scanMs = 0;
    }
    if (job.scan)
        indexTree();
    if (job.scan || typesDirty)
        typeIndex();
    search();
    if (job.clean && db.n)
        findClean(&nextClean);
    if (job.compare) {
        WCHAR path[700];
        dropChange(&nextChange);
        if (scansPath(path, len(path), job.past) && readPast(path, db.key, &nextChange.past))
            compareWith(&nextChange);
        else
            nextChange.failed = 1;
    }
    if (job.trail)
        loadTrail(&nextTrail);
    PostMessageW(app, DONE, 0, 0);
    return 0;
}
// Ask the worker for new results. Requests made while it runs collapse into one more run.
// `fresh` replaces the index: SCAN_NOW, OPEN_SAVED or OPEN_LAST.
static void request(int fresh) {
    KillTimer(app, 2);
    if (fresh)
        rescan = fresh;
    if (rescan)
        forceNext = 0;
    if (rescan && refreshing) { // One scan at a time. renewed() comes back here.
        again = 0;
        stopRefresh();
        if (fresh)
            return;
    }
    if (busy) {
        queued = 1;
        if (fresh)
            InterlockedExchange(&stop, 1);
        return;
    }
    int held = rescan && !refreshing && indexHeld();
    if (held) { // tryAdopt() comes back here.
        SetTimer(app, 8, 100, NULL);
        if (fresh)
            return;
    }
    int kind = refreshing || held ? NO_SCAN : rescan;
    if (!kind && !db.n)
        return;
    job.scan = kind;
    job.compare = job.trail = 0;
    queued = 0;
    if (kind)
        rescan = 0;
    WCHAR q[1024];
    q[0] = 0;
    if (testing) {
        GetWindowTextW(edit, q, len(q));
        findNeedles(q);
    }
    if (job.scan) {
        busy = 1;
        stopSaver();
        dropFresh();
        KillTimer(app, 8);
        carry.on = 0;
        resetTrend();
        resetClean();
        loseGlade();
        pastCount = 0;
        liveTouched = 0;
        litFamily = litKind = -1;
        typeOffset = tileCount = 0;
        kindCount = 0;
        mapRoot = cursor = 0;
        scrollPos = 0;
        mapDirty = 1;
        forgetTree();
        clearIndex();
        free(picked);
        picked = NULL;
        pickedCount = 0;
        reset(&db);
        if (kind != OPEN_LAST)
            wcscpy(db.root, nextPath);
        InterlockedExchange(&stop, 0);
        showPage(kind == SCAN_NOW ? 2 : 3);
        setTitle();
    } else if (trendDue) {
        for (int i = 0; i < pastCount; i++)
            if (pasts[i].born == trendFrom) {
                wcscpy(job.past, pasts[i].name);
                job.compare = 1;
            }
        trendDue = 0;
    }
    if (!job.scan && needsTrail()) {
        planTrail(&nextTrail);
        job.trail = 1;
    }
    job.clean = needsClean();
    treeLate = 0;
    busy = 1;
    char before[sizeof job.query];
    strcpy(before, job.query);
    job.query[0] = 0;
    WideCharToMultiByte(CP_UTF8, 0, q, -1, job.query, sizeof job.query, NULL, NULL);
    if (strcmp(before, job.query)) {
        mapStale = 1;
        scrollPos = 0;
        drift = (Glide){0};
    }
    job.hierarchy = tree;
    job.scope = ALL;
    job.order = sortBy;
    job.reverse = reverse;
    HANDLE h = CreateThread(NULL, 0, work, NULL, 0, NULL);
    if (h)
        CloseHandle(h);
    else {
        busy = 0;
        wcscpy(note, L"Luma could not start its worker. Close some programs and scan again.");
        showPage(1);
    }
}
static void updateView(void) {
    static int landed; // What to do once the first results of a new index are on screen.
    int scanned = job.scan, settled = carry.on;
    busy = 0;
    if (scanned > SCAN_NOW && !db.n) { // No saved scan to open.
        if (scanned == OPEN_SAVED && !rescan)
            rescan = SCAN_NOW;
        if (taking.old)
            takeOver();
        if (rescan) {
            request(0);
            return;
        }
        if (*lostPlace)
            swprintf(note, len(note), L"The last scan was of %.120ls, which is not connected now.", lostPlace);
        showPage(1);
        setTitle();
        return;
    }
    if (job.compare) {
        dropChange(&change);
        change = nextChange;
        ZeroMemory(&nextChange, sizeof nextChange);
        listTrend(); // The old rows point into the old comparison, and another request may follow at once.
        mapDirty = 1;
    }
    if (job.trail) {
        dropTrail(&trail);
        trail = nextTrail;
        ZeroMemory(&nextTrail, sizeof nextTrail);
        trailLoads++;
        if (!pastCount) // Deleted while they were being read.
            dropTrail(&trail);
    }
    if (job.clean)
        takeClean(&nextClean);
    showTypes();
    if (scanned) {
        if (testing == 1) {
            snapshot(10);
            if (page != 2 || snap.closed != 101 || snap.total != 101 || snap.files != 10000 ||
                snap.weight != db.disk[0] || snap.count < 2 || snap.rows[0].state != 2)
                ExitProcess(46);
            printf("picker idle; live snapshot verified, %u folders complete\n", snap.closed);
        }
        if (tree && sortBy == BY_SIZE && reverse != liveAscending) {
            reverse = liveAscending;
            queued = 1;
        }
        forgetTree();
        landed = scanned;
        listPasts();
        showPage(0);
        setTitle();
        if (*findReveal) {
            U id = idBelow(findReveal, db.root);
            *findReveal = 0;
            if (id != ALL) {
                openTo(id);
                queued = 1;
            }
        }
    }
    if (queued) {
        request(0);
        return;
    }
    if (!db.n) {
        wcscpy(note, L"There is not enough memory for this scan. Close some programs or scan a smaller folder.");
        showPage(1);
        return;
    }
    int had = pickedCount > 0 && !scanned;
    keepShownPicks();
    U row = db.hits;
    for (U i = 0; i < db.hits; i++)
        if (db.ids[i] == focusId) {
            row = i;
            break;
        }
    if (row == db.hits)
        row = 0;
    cursor = anchor = row;
    if (db.hits) {
        focusId = db.ids[row];
        if (!pickedCount && !lost.depth && (tree || had || scanned))
            pickOnly(focusId);
        if (scanned && tree) {
            // Start on the folder that matters and show it whole.
            mapRoot = 0;
            mapDirty = 1;
        }
    }
    if (settled) {
        U top = 0;
        while (top < db.hits && db.ids[top] != carry.top)
            top++;
        scrollPos = top < db.hits ? min(scrollLimit(), top * (double)rowHeight() + carry.offset) : 0;
        drift = (Glide){0};
        carry.on = 0;
        if (top == db.hits && db.hits)
            showRow(row, 0);
    } else if (fold.id && fold.id == focusId && fold.hits != db.hits) {
        fold.delta = (int)db.hits - (int)fold.hits;
        fold.after = row;
        fold.start = now();
    } else if (db.hits)
        showRow(row, 0);
    fold.id = 0;
    if (tree && !settled)
        mapFollow(focusId);
    listTrend();
    if (view == V_CLEAN)
        listTidy();
    if (view == V_TREES)
        listGlade(), needTrees();
    if (*job.query)
        SetTimer(app, 7, 1600, NULL);
    if (menuWaits) {
        menuWaits = 0;
        selectionMenu(menuAt);
    }
    redraw();
    if (landed && taking.old)
        takeOver();
    if (landed && !testing) { // The tests start these themselves.
        if (landed == SCAN_NOW)
            startSaver();
        else
            startRefresh();
        if (landed == SCAN_NOW)
            askToSave();
    }
    landed = 0;
    wantChange();
}
#include "selftest.h"
#include "keeptest.h"
#include "cleantest.h"
#include "trailtest.h"
#include "updatetest.h"
#include "grovetest.h"
#include "findtest.h"
#ifdef LUMA_TEST
#include "quicktest.h"
#include "findwalktest.h"
#endif

// The system draws hint text too dark for this background, so draw it here.
static LRESULT CALLBACK hintProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR unused) {
    LRESULT r = DefSubclassProc(h, m, w, l);
    if (m == WM_PAINT && !GetWindowTextLengthW(h)) {
        const WCHAR *hint = h == edit ? L"Search names, kinds, sizes and dates"
                            : pop.kind == P_PLACE ? L"Type or paste a folder path" : L"Type a command, a view or a name to search for";
        HDC dc = GetDC(h);
        HFONT old = SelectObject(dc, (HFONT)SendMessageW(h, WM_GETFONT, 0, 0));
        RECT box;
        GetClientRect(h, &box);
        box.left += LOWORD(SendMessageW(h, EM_GETMARGINS, 0, 0)) + 2; // Clear of the caret.
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, gdi(ink.dim));
        DrawTextW(dc, hint, -1, &box, DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        SelectObject(dc, old);
        ReleaseDC(h, dc);
    }
    return r;
}
static HWND control(int id) {
    HWND h = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_CLIPSIBLINGS | ES_AUTOHSCROLL, 0, 0, 1, 1, app,
                             (HMENU)(INT_PTR)id, GetModuleHandle(NULL), NULL);
    SetWindowSubclass(h, hintProc, 1, 0);
    return h;
}
static HFONT editFont;
static HBRUSH editBack;
static void applyScale(void) {
    LOGFONTW f = {.lfHeight = -D(14), .lfWeight = 400, .lfCharSet = DEFAULT_CHARSET, .lfQuality = CLEARTYPE_QUALITY};
    wcscpy(f.lfFaceName, L"Segoe UI Variable Text");
    HFONT old = editFont;
    editFont = CreateFontIndirectW(&f);
    SendMessageW(edit, WM_SETFONT, (WPARAM)editFont, TRUE);
    SendMessageW(field, WM_SETFONT, (WPARAM)editFont, TRUE);
    if (old)
        DeleteObject(old);
    gfxStop();
    gfxStart();
    loadFonts();
    dropScene(&homeScene);
    dropScene(&liveScene);
    dropScene(&bandScene);
    mapDirty = 1;
}
static void applyTheme(void) {
    readSettings();
    if (editBack)
        DeleteObject(editBack);
    editBack = CreateSolidBrush(gdi(ink.field));
    mapStale = 1;
    BOOL dark = !contrast;
    DwmSetWindowAttribute(app, 20, &dark, sizeof dark);
    COLORREF edge = contrast ? 0xffffffff : RGB(64, 54, 112);
    DwmSetWindowAttribute(app, 34, &edge, sizeof edge);
}
// The landscape reaches the top of the window, so Luma answers for its own title bar.
static int frameThickness(void) {
    return GetSystemMetricsForDpi(SM_CYSIZEFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
}
static LRESULT hitFrame(HWND h, WPARAM w, LPARAM l) {
    LRESULT base = DefWindowProcW(h, WM_NCHITTEST, w, l);
    if (base != HTCLIENT)
        return base;
    POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
    ScreenToClient(h, &p);
    RECT r;
    GetClientRect(h, &r);
    if (p.y < D(34) && p.x >= r.right - 3 * D(46)) {
        int i = (int)(r.right - p.x - 1) / D(46);
        return i == 0 ? HTCLOSE : i == 1 ? HTMAXBUTTON : HTMINBUTTON;
    }
    if (p.y < frameThickness() && !IsZoomed(h))
        return HTTOP;
    // Also around an open dialog. Somebody may want to look at what is behind the window before answering.
    float band = page ? F(120) : at.head;
    if (p.y < band && dragsAt(p) && (modal() || page || !within(at.search, p)))
        return HTCAPTION;
    return HTCLIENT;
}
static U frameKey(WPARAM code) {
    return code == HTCLOSE ? KEY(K_CMD, CMD_CLOSE) : code == HTMAXBUTTON ? KEY(K_CMD, CMD_MAX)
           : code == HTMINBUTTON ? KEY(K_CMD, CMD_MIN) : 0;
}
static int modifiers(void) {
    return (GetKeyState(VK_CONTROL) < 0 ? CTRL : 0) | (GetKeyState(VK_SHIFT) < 0 ? SHIFT : 0) |
           (GetKeyState(VK_MENU) < 0 ? ALT : 0);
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
    if (acting && (m == WM_CLOSE || m == SWITCH_MODE || m == WM_COMMAND || m == WM_LBUTTONDOWN ||
                   m == WM_LBUTTONDBLCLK || m == WM_RBUTTONUP || m == ACTIVATE || (m == WM_TIMER && w != 4 && w != 11)))
        return 0;
    POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
    switch (m) {
    case ACTION_DONE:
        actionDone();
        return 0;
    case SWEEP_STEP:
        if (w && busy) { // A search still reads the index. Its result is already on the way.
            Sleep(1);
            PostMessageW(h, m, w, l);
            return 0;
        }
        if (w)
            sweepDone();
        redraw();
        return 0;
    case GROVE_STEP:
        groveStep((int)w);
        return 0;
    case PEEK_STEP:
        peeked((Peek *)l);
        return 0;
    case FELL_STEP:
        if (w && busy) { // As above.
            Sleep(1);
            PostMessageW(h, m, w, l);
            return 0;
        }
        if (w && fell.phase == S_RUNS)
            fellDone();
        redraw();
        return 0;
    case WM_CLOSE:
        if (fell.phase == S_RUNS) { // Git may be in the middle of a folder. Let it finish that one.
            fell.closing = 1;
            run(CMD_FELL_STOP, 0);
            return 0;
        }
        if (sweep.phase == S_RUNS) { // Finish the item that is being moved, then close.
            sweep.closing = 1;
            run(CMD_SWEEP_STOP, 0);
            return 0;
        }
        break;
    case WM_CREATE:
        app = h;
        dpi = forcedScale ? MulDiv(96, forcedScale, 100) : GetDpiForWindow(h);
        edit = control(12);
        field = control(11);
        SendMessageW(edit, EM_SETLIMITTEXT, 1023, 0);
        SendMessageW(field, EM_SETLIMITTEXT, CAP - 18, 0);
        nameEdit(edit, L"Search");
        nameEdit(field, L"Command or folder path");
        applyTheme();
        applyScale();
        return 0;
    case WM_GETOBJECT:
        if ((DWORD)l == (DWORD)OBJID_CLIENT)
            return LresultFromObject(&IID_IAccessible, w, (IUnknown *)&accessible);
        break;
    case WM_NCCALCSIZE:
        if (w) {
            NCCALCSIZE_PARAMS *c = (NCCALCSIZE_PARAMS *)l;
            LONG top = c->rgrc[0].top;
            LRESULT r = DefWindowProcW(h, m, w, l);
            if (r)
                return r;
            c->rgrc[0].top = top + (IsZoomed(h) ? frameThickness() : 0);
            return 0;
        }
        break;
    case WM_NCHITTEST:
        return hitFrame(h, w, l);
    case WM_NCMOUSEMOVE: {
        setHot(frameKey(w));
        TRACKMOUSEEVENT track = {sizeof track, TME_LEAVE | TME_NONCLIENT, h, 0};
        TrackMouseEvent(&track);
        break;
    }
    case WM_NCMOUSELEAVE:
        setHot(0);
        break;
    case WM_NCLBUTTONDOWN:
    case WM_NCLBUTTONDBLCLK:
        if (frameKey(w)) {
            pressed = frameKey(w);
            redraw();
            return 0;
        }
        if (pop.kind && !modal()) // A menu closes. A dialog waits for its answer.
            cancelPopup();
        break;
    case WM_NCLBUTTONUP:
        if (pressed && pressed == frameKey(w)) {
            U key = pressed;
            pressed = 0;
            run(ARG(key), 0);
            return 0;
        }
        pressed = 0;
        break;
    case WM_ERASEBKGND:
        return 1;
    case WM_PRINTCLIENT: {
        RECT all;
        GetClientRect(h, &all);
        paint((HDC)w, &all);
        return 0;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        if (!IsRectEmpty(&ps.rcPaint) && (!carry.on || findActive))
            paint(dc, &ps.rcPaint);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_CTLCOLOREDIT:
        SetTextColor((HDC)w, gdi(ink.text));
        SetBkColor((HDC)w, gdi(ink.field));
        return (LRESULT)editBack;
    case WM_SETTINGCHANGE:
    case WM_SYSCOLORCHANGE:
        applyTheme();
        dropScene(&homeScene);
        dropScene(&bandScene);
        dropScene(&liveScene);
        redraw();
        break;
    case WM_DPICHANGED: {
        RECT *r = (RECT *)l;
        if (!forcedScale)
            dpi = HIWORD(w);
        applyScale();
        SetWindowPos(h, NULL, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        layout();
        redraw();
        return 0;
    }
    case WM_SIZE:
        if (w != SIZE_MINIMIZED && edit) {
            if (pop.kind == P_FILTER || pop.kind == P_MENU || pop.kind == P_HEALTH || pop.kind == P_SUGGEST)
                closePopup();
            layout();
            redraw();
        }
        return 0;
    case WM_GETMINMAXINFO:
        ((MINMAXINFO *)l)->ptMinTrackSize = (POINT){D(820), D(535)};
        return 0;
    case WM_COMMAND:
        if ((HWND)l == edit && HIWORD(w) == EN_CHANGE) {
            if (testing) {
                SetTimer(h, 2, 35, NULL);
                if (GetFocus() == edit)
                    suggest();
            } else
                findEdit();
            redraw();
        } else if ((HWND)l == field && HIWORD(w) == EN_CHANGE) {
            if (pop.kind == P_PALETTE)
                fillPalette();
            else if (pop.kind == P_PLACE)
                pop.cur = -1;
            redraw();
        } else if (HIWORD(w) == EN_SETFOCUS || HIWORD(w) == EN_KILLFOCUS) {
            if ((HWND)l == edit && HIWORD(w) == EN_KILLFOCUS && pop.kind == P_SUGGEST)
                closePopup();
            redraw();
        }
        return 0;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
        redraw();
        return 0;
    case WM_MOUSEWHEEL:
        ScreenToClient(h, &p);
        wheel(p, GET_WHEEL_DELTA_WPARAM(w));
        return 0;
    case WM_MOUSEMOVE:
        mouseMove(p, (int)w);
        return 0;
    case WM_MOUSELEAVE:
        setHot(0);
        return 0;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
        mouseDown(p, (w & MK_CONTROL ? CTRL : 0) | (w & MK_SHIFT ? SHIFT : 0), m == WM_LBUTTONDBLCLK);
        return 0;
    case WM_LBUTTONUP:
        mouseUp(p);
        return 0;
    case WM_CAPTURECHANGED:
        if ((HWND)l != h && KIND(pressed) != K_NONE)
            pressed = 0;
        return 0;
    case WM_RBUTTONUP:
        rightClick(p);
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(l) == HTCLIENT && (HWND)w == h) {
            U k = KIND(hot);
            int hand = k == K_CMD || k == K_CRUMB || k == K_HEAD || k == K_FAMILY || k == K_TYPE || k == K_ITEM ||
                       k == K_TILE || k == K_DRIVE || k == K_BRANCH || k == K_CHANGE || k == K_BAR || k == K_CLEAN || k == K_TICK || k == K_PAGE || k == K_TREE || k == K_PICK || k == K_FILE;
            SetCursor(LoadCursor(NULL, k == K_SPLIT ? IDC_SIZEWE : hand ? IDC_HAND : IDC_ARROW));
            return TRUE;
        }
        break;
    case WM_TIMER:
        if (w == 2)
            request(0);
        else if (w == 3 && testing)
            ExitProcess(37);
        else if (w == 4 || w == 5 || w == 6) {
            if (w != 4)
                KillTimer(h, w);
            if (!IsIconic(h))
                redraw();
        } else if (w == 7) {
            KillTimer(h, 7);
            remember();
        } else if (w == 8) {
            tryAdopt();
            if (testing == 3 && waiting)
                renewWaits();
        }
        else if (w == 9 && !IsIconic(h))
            redraw();
        else if (w == 10)
            housekeeping();
        else if (w == 11)
            updateTick();
        else if (w == 13) {
            KillTimer(h, 13);
            findRefreshTimer = 0;
            if (findActive) {
                if (modal() || findWorking)
                    findRefreshAfter(500);
                else
                    findQueue(0);
            }
        }
#ifdef LUMA_TEST
        else if (w == 12)
            autopilot();
#endif
        return 0;
    case FIND_DONE:
        findDone((FindPage *)l);
        return 0;
    case FIND_CHANGED:
        // A continuous stream of changes must not keep pushing the refresh back.
        if (findActive)
            findRefreshAfter(findWorking ? 700 : w ? 45 : 300);
        redraw();
        return 0;
    case DONE:
        updateView();
        if (testing && !busy && testing == 3)
            renewSmoke();
        else if (testing && !busy && testing == 4)
            sweepSmoke();
        else if (testing && !busy && testing == 5)
            historySmoke();
        else if (testing && !busy && testing == 6)
            pageSmoke();
        else if (testing && !busy)
            smoke();
        return 0;
    case RENEWED:
        renewed((int)w);
        return 0;
    case SAVED:
        if (!w && !l && keeping() == KEEP_ON)
            say(L"This scan could not be saved. Luma keeps working without it.");
        listPasts();
        wantChange();
        return 0;
    case UPDATED:
        updated((int)w, (int)l);
        return 0;
    case ACTIVATE:
        activate((U)w);
        return 0;
    case DRIVE_KEY:
        if (driven)
            pressKey((int)w, (int)l, 0);
        return 0;
    case SWITCH_MODE:
        if (!modal())
            setView(w == 2 ? view : w ? V_TREE : V_LIST);
        if (!testing) {
            if (IsIconic(h))
                ShowWindow(h, SW_RESTORE);
            SetForegroundWindow(h);
            if (!modal())
                SetFocus(page ? h : edit);
        }
        return 0;
    case WM_DESTROY:
        findQuit();
        finishThreads();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}
unsigned lens_run(void) {
    QueryPerformanceFrequency(&hz);
    int argc = 0, i = 1;
    WCHAR **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    int inList = argc > 1 && !wcscmp(argv[argc - 1], L"--list");
    if (inList)
        argc--;
    if (argc >= 4 && !wcscmp(argv[argc - 2], L"--data") &&
        (!wcscmp(argv[1], L"--smoke") || !wcscmp(argv[1], L"--million-ui"))) {
        if (!GetFullPathNameW(argv[argc - 1], 500, dataHome, NULL))
            return 12;
        argc -= 2;
    }
    if (argc == 3 && !wcscmp(argv[1], L"--bench"))
        return bench(argv[2]);
    if (argc == 3 && !wcscmp(argv[1], L"--check"))
        return keepTest(argv[2]);
    if (argc == 3 && !wcscmp(argv[1], L"--clean"))
        return cleanTest(argv[2]);
    if (argc == 3 && !wcscmp(argv[1], L"--suggest"))
        return suggest_(argv[2]);
    if (argc == 3 && !wcscmp(argv[1], L"--worktrees"))
        return showTrees(argv[2]);
    if (argc >= 3 && !wcscmp(argv[1], L"--trees"))
        return treesTest(argv[2], argc > 3 ? argv[3] : L"");
    testing = argc == 3 && !wcscmp(argv[1], L"--smoke");
    if (argc == 2 && !wcscmp(argv[1], L"--million-ui"))
        testing = 2;
    if (argc == 3 && !wcscmp(argv[1], L"--renew")) {
        testing = 3;
        renewTestStart(argv[2]);
    }
    if (argc == 3 && !wcscmp(argv[1], L"--sweep")) {
        testing = 4;
        sweepTestStart(argv[2]);
    }
    if (argc == 3 && !wcscmp(argv[1], L"--grove")) {
        testing = 6;
        pageTestStart(argv[2]);
    }
    if (argc == 3 && !wcscmp(argv[1], L"--history")) {
        testing = 5;
        historyTestStart(argv[2]);
    }
    neverKeep = testing && testing != 3 && testing != 5;
    if (testing && !*dataHome) {
        WCHAR temp[500];
        DWORD length = GetTempPathW(len(temp), temp);
        if (!length || length >= len(temp) ||
            swprintf(dataHome, len(dataHome), L"%lsLuma-test-data-%lu", temp, GetCurrentProcessId()) < 0)
            return 12;
    }
#ifdef LUMA_TEST
    WCHAR watchTrace[128];
    DWORD traceLength = GetEnvironmentVariableW(L"LUMA_TEST_WATCH_TRACE", watchTrace, len(watchTrace));
    if (traceLength && traceLength < len(watchTrace))
        findTestTrace = watchTrace;
    findTestQueryTimes = GetEnvironmentVariableW(L"LUMA_TEST_QUERY_TIMES", NULL, 0) > 1;
    if (argc == 3 && !wcscmp(argv[1], L"--answers"))
        return answerTest(argv[2]);
    if (argc == 5 && !wcscmp(argv[1], L"--refresh-check"))
        return quickTest(argv[2], argv[3], argv[4]);
    if (argc == 3 && !wcscmp(argv[1], L"--find-check"))
        return findCheck(argv[2]);
    if (argc == 3 && !wcscmp(argv[1], L"--find-pack-seed"))
        return findPackSeed(argv[2]);
    if (argc == 3 && !wcscmp(argv[1], L"--find-native"))
        return findNativeInventory(argv[2]);
    if (argc == 4 && !wcscmp(argv[1], L"--find-import"))
        return findPackImport(argv[2], argv[3]);
    if (argc == 3 && !wcscmp(argv[1], L"--find-log-check"))
        return findLogCheck(argv[2]);
    if (argc == 3 && !wcscmp(argv[1], L"--find-alias-replay"))
        return findWalkAlias(argv[2], 0);
    if (argc == 3 && !wcscmp(argv[1], L"--find-alias-live"))
        return findWalkAlias(argv[2], 1);
    if (argc == 4 && !wcscmp(argv[1], L"--find-walk"))
        return findWalkRandom(argv[2], wcstoul(argv[3], NULL, 10));
    if (argc == 3 && !wcscmp(argv[1], L"--find-log-probe"))
        return findLogProbe(argv[2]);
    if (argc == 4 && !wcscmp(argv[1], L"--find-log-compact") && _wtoi(argv[3]) >= 0 && _wtoi(argv[3]) <= 2)
        return findLogCompact(argv[2], _wtoi(argv[3]));
    if (argc == 3 && !wcscmp(argv[1], L"--find-log-watch"))
        return findLogWatch(argv[2]);
    if (argc == 4 && !wcscmp(argv[1], L"--find-reliability"))
        return findReliability(argv[2], argv[3]);
    if (argc == 5 && !wcscmp(argv[1], L"--find-log-query"))
        return findLogQuery(argv[2], argv[3], _wtoi(argv[4]));
    if (argc == 3 && !wcscmp(argv[1], L"--find-probe-drive"))
        return findProbeDrive(argv[2]);
    if (argc == 3 && !wcscmp(argv[1], L"--find-watch-check"))
        return findWatchCheck(argv[2]);
#endif
    forwarded = calloc(CAP, 2 * sizeof(WCHAR));
    for (; !testing && i < argc && argv[i][0] == '-'; i++) {
        int from = i;
        if (!wcscmp(argv[i], L"--list"))
            inList = 1;
        if (!wcscmp(argv[i], L"--driven"))
            driven = 1;
        if (!wcscmp(argv[i], L"--contrast"))
            forcedContrast = 1;
        if (!wcscmp(argv[i], L"--still"))
            still = 1;
        if (!wcscmp(argv[i], L"--data") && i + 1 < argc && !GetFullPathNameW(argv[++i], 500, dataHome, NULL))
            return 12;
        if (!wcscmp(argv[i], L"--home") && i + 1 < argc)
            cleanBed = _wcsdup(argv[++i]);
        if (!wcscmp(argv[i], L"--scale") && i + 1 < argc) {
            int percent = _wtoi(argv[++i]);
            forcedScale = max(100, min(400, percent));
        }
#ifdef LUMA_TEST
        if (!wcscmp(argv[i], L"--find-frozen"))
            findTestFrozen = 1;
        if (!wcscmp(argv[i], L"--find-native-live"))
            findTestNativeLive = 1;
        if (!wcscmp(argv[i], L"--rig") && i + 1 < argc)
            readRig(argv[++i]);
#endif
        if (!wcscmp(argv[i], L"--after-update") && i + 1 < argc) { // Only a Luma that is being replaced says this.
            if (!beginTaking(argv[++i]))
                return 13;
            continue;
        }
        if (!wcscmp(argv[i], L"--at") && i + 1 < argc) {
            int *p = taking.place, used = 0;
            if (swscanf(argv[++i], L"%d,%d,%d,%d,%d,%d%n", p, p + 1, p + 2, p + 3, p + 4, p + 5, &used) != 6 || argv[i][used])
                ZeroMemory(taking.place, sizeof taking.place);
            continue;
        }
#ifdef LUMA_TEST
        if (rig.plain && !wcscmp(argv[from], L"--rig")) // The new version is a published one, which does not know this.
            continue;
#endif
        if (wcscmp(argv[from], L"--list"))
            for (int k = from; forwarded && k <= i; k++)
                quoteTo(forwarded, k > from && !wcscmp(argv[from], L"--data") ? dataHome : argv[k]);
    }
#ifdef LUMA_TEST
    if ((findTestFrozen || findTestNativeLive) && !*dataHome)
        return 12;
    if (findTestNativeLive && GetEnvironmentVariableW(L"LUMA_TEST_NATIVE_SCOPE", findTestNativeScope,
                                                      len(findTestNativeScope)) >= len(findTestNativeScope))
        return 12;
#endif
    int inTree = testing < 3 && !inList; // Those two tests begin in the list.
    const WCHAR *cls = testing ? L"LumaSmokeV1" : windowClass;
    up.own = ownVersion();
    HWND existing = FindWindowW(cls, NULL);
    if (!testing && existing && argc == 1) {
        DWORD pid = 0;
        GetWindowThreadProcessId(existing, &pid);
        AllowSetForegroundWindow(pid);
        PostMessageW(existing, SWITCH_MODE, inList ? 0 : 2, 0); // Without --list the open window keeps its view.
        return 0;
    }
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    logical = readSizeMeasure();
    INITCOMMONCONTROLSEX ic = {sizeof ic, ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&ic);
    if (!gfxStart())
        return 11;
    view = inTree ? V_TREE : V_LIST;
    tree = inTree;
    if (taking.old && taking.place[0] >= V_TREE && taking.place[0] <= V_TREES) {
        view = taking.place[0];
        tree = view != V_LIST;
        cleanMarks = view == V_CLEAN;
    }
    WNDCLASSW c = {.style = CS_DBLCLKS,
                   .lpfnWndProc = proc,
                   .hInstance = GetModuleHandleW(NULL),
                   .hCursor = LoadCursor(NULL, IDC_ARROW),
                   .lpszClassName = cls,
                   .hIcon = LoadIcon(GetModuleHandleW(NULL), MAKEINTRESOURCEW(1))};
    RegisterClassW(&c);
    RECT desk;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &desk, 0);
    dpi = forcedScale ? MulDiv(96, forcedScale, 100) : GetDpiForSystem();
    int width = min(D(1440), desk.right - desk.left), height = min(D(900), desk.bottom - desk.top);
    HWND h = CreateWindowExW(0, cls, L"Luma", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, (desk.left + desk.right - width) / 2,
                             (desk.top + desk.bottom - height) / 2, width, height, NULL, NULL, c.hInstance, NULL);
    if (!h)
        return 10;
    SetWindowPos(h, NULL, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    showPage(1);
    setTitle();
    if (testing == 1 && (page != 1 || db.n || busy))
        return 45;
    if (testing)
        startWith(testing == 2 ? L"." : testing >= 3 ? inBed(L"") : argv[2], SCAN_NOW);
    else if (taking.old) { // The saved scan opens before this version takes over. Without one there is nothing to prove but the window.
        int saved_ = i < argc && keeping() == KEEP_ON;
        if (!saved_)
            takeOver();
        if (i < argc)
            startWith(argv[i], saved_ ? OPEN_SAVED : SCAN_NOW);
        if (taking.old && !busy)
            takeOver();
        i = -1;
    } else if (i < argc)
        startWith(argv[i], SCAN_NOW);
    else if (keeping() == KEEP_ON && saveCount)
        request(OPEN_LAST);
    if (!testing) {
#ifdef LUMA_TEST
        if (!rig.hidden)
#endif
            if (i >= 0)
                ShowWindow(h, SW_SHOW), UpdateWindow(h);
        SetFocus(app);
        SetTimer(app, 10, 1500, NULL);
#ifdef LUMA_TEST
        if (rig.quick)
            SetTimer(app, 10, 150, NULL);
        if (rig.act)
            SetTimer(app, 12, 50, NULL);
#endif
    } else
        SetTimer(app, 3, 30000, NULL);
    MSG m;
    while (GetMessageW(&m, NULL, 0, 0) > 0) {
        if ((m.message == WM_KEYDOWN || m.message == WM_SYSKEYDOWN) && (m.hwnd == app || IsChild(app, m.hwnd))) {
            int mods = modifiers();
            // Leave Alt+F4, Alt+Space and the like to Windows.
            int ours = m.message == WM_KEYDOWN || m.wParam == VK_RETURN || m.wParam == VK_F10 || m.wParam == VK_DOWN;
            if (ours && pressKey((int)m.wParam, mods, (m.lParam & (1L << 30)) != 0))
                continue;
        }
        TranslateMessage(&m);
        DispatchMessageW(&m);
        if (m.message == WM_LBUTTONUP && m.hwnd == edit && !GetWindowTextLengthW(edit) && !pop.kind)
            suggest(); // An empty search box shows recent searches and examples.
    }
    return 0;
}
