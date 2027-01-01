// Opening a saved scan, refreshing it in the background, and saving. A refresh fills its own index.
// When it is complete, the window takes it over in one step and finds its place again by path:
// open folders, selection, focus, map zoom, scroll position and folded search results.
#define RENEWED (WM_APP + 7)
#define SAVED (WM_APP + 8)
enum { NO_SCAN, SCAN_NOW, OPEN_SAVED, OPEN_LAST };
enum { RENEW_OK, RENEW_STOPPED, RENEW_GONE, RENEW_FULL };
static int again;                      // Refresh once more when this one ends.
static int forceNext, forceRefresh;
static const WCHAR *refreshReason(int method) {
    switch (method) {
    case QUICK_FORCED: return L"Scan everything again requested.";
    case QUICK_NOT_NTFS: return L"This drive does not use NTFS.";
    case QUICK_NO_JOURNAL: return L"The NTFS change journal is unavailable.";
    case QUICK_NO_CHECKPOINT: return L"The earlier scan has no usable change journal position.";
    case QUICK_NEW_JOURNAL: return L"Windows replaced the NTFS change journal.";
    case QUICK_WRAPPED: return L"The journal no longer holds all changes since the earlier scan.";
    case QUICK_MANY: return L"Too many changes to check a few folders.";
    case QUICK_CHANGED: return L"Folders moved or disappeared while Luma read them.";
    case QUICK_READ_FAILED: return L"Luma could not verify the journal changes.";
    default: return L"";
    }
}
static Q *newKeys;                     // Path numbers for matching the state of the window.
static HANDLE saver;
static volatile LONG saveStop;
static struct {
    int on;
    U top, offset; // The row at the top of the list and how far it is scrolled.
} carry;          // The index has changed and the list is not rebuilt yet. Nothing is painted meanwhile.
static HANDLE renewer;
static int savingAsked; // The question about saved scans was open in this window.
static int rootUnread(const Index *x);

static void stopSaver(void) {
    if (!saver)
        return;
    InterlockedExchange(&saveStop, 1);
    WaitForSingleObject(saver, INFINITE);
    CloseHandle(saver);
    saver = NULL;
}
static DWORD WINAPI saveNow(void *unused) {
    int ok = saveIndex(&db, removed, &saveStop);
    PostMessageW(app, SAVED, ok, saveStop);
    return 0;
}
// Only what the window shows is saved here, so nothing may change the index until stopSaver().
static void startSaver(void) {
    stopSaver();
    if (!db.n || db.stopped || db.limited || db.stale || !db.key || rootUnread(&db) || keeping() != KEEP_ON)
        return;
    InterlockedExchange(&saveStop, 0);
    saver = CreateThread(NULL, 0, saveNow, NULL, 0, NULL);
}
static int rootUnread(const Index *x) {
    for (U i = 0; i < x->bads; i++)
        if (!x->bad[i])
            return 1;
    return 0;
}
static DWORD WINAPI renew(void *unused) {
    Q before = identify(fresh.root);
    U listed;
    int method = forceRefresh ? QUICK_FORCED : quickScan(&fresh, &db, &listed);
    InterlockedExchange(&refreshMethod, method);
    if (!quickAccepted(method) && !stop) {
        reset(&fresh);
        wcscpy(fresh.root, db.root);
        scan(&fresh);
    }
    fresh.key = identify(fresh.root);
    int result = stop || fresh.stopped ? RENEW_STOPPED : fresh.limited ? RENEW_FULL
                 : !fresh.key || fresh.key != before || (db.key && fresh.key != db.key) || rootUnread(&fresh) ? RENEW_GONE : RENEW_OK;
    forgetTree();
    if (result == RENEW_OK) {
        newKeys = room(fresh.n * 8ull);
        if (!newKeys || !indexSpans(&fresh))
            result = RENEW_FULL;
        else {
            lens_paths(fresh.par, fresh.n, fresh.off, fresh.n + 1, fresh.pool, fresh.used, newKeys, fresh.n);
            findKinds(&fresh);
            saveIndex(&fresh, NULL, &stop);
        }
    }
    PostMessageW(app, RENEWED, result, 0);
    return 0;
}
static void dropFresh(void) {
    reset(&fresh);
    release(newKeys);
    newKeys = NULL;
    waiting = 0;
}
static void startRefresh(void) {
    again = 0;
    if (refreshing || busy || !db.n || page == 2)
        return;
    dropFresh();
    wcscpy(fresh.root, db.root);
    InterlockedExchange(&stop, 0);
    forceRefresh = forceNext;
    forceNext = 0;
    InterlockedExchange(&refreshMethod, -1);
    startedAt = now();
    refreshing = 1;
    HANDLE h = CreateThread(NULL, 0, renew, NULL, 0, NULL);
    if (h) {
        if (renewer)
            CloseHandle(renewer);
        renewer = h;
        SetTimer(app, 9, 250, NULL);
    } else
        refreshing = 0;
    redraw();
}
static void stopRefresh(void) {
    if (refreshing)
        InterlockedExchange(&stop, 1);
}
// Share of the work done, measured against the files of the last scan.
static float renewedPart(void) {
    static float last;
    if (TryAcquireSRWLockShared(&gate)) {
        U files = branches ? branches[0].files : 0;
        last = db.files[0] ? min(.99f, (float)files / db.files[0]) : 0;
        ReleaseSRWLockShared(&gate);
    }
    return last;
}
static void copyBits(const BYTE *from, BYTE *to, const U *ids, const U *hit, U n) {
    for (U i = 0; i < n; i++)
        if (hit[i] != ALL && bit((BYTE *)from, ids[i]) && !((db.par[ids[i]] ^ fresh.par[hit[i]]) & DIR))
            mark(to, hit[i]);
}
// The same item in the new index, or the closest folder above it that still exists.
static U moved(U id, const U *ids, const U *hit, U n) {
    for (;; id = parentId(id)) {
        U k = findKept(ids, n, id);
        if (k < n && ids[k] == id && hit[k] != ALL && !((db.par[id] ^ fresh.par[hit[k]]) & DIR))
            return hit[k];
        if (!id)
            return 0;
    }
}
static int adopt(void) {
    U bytes_ = (db.n + 7) / 8, count = 0, top = 0, row = (U)(scrollPos / rowHeight());
    BYTE *want = calloc(bytes_, 1), *foldsOld = matched ? folded : NULL;
    if (!want)
        return 0;
    if (row < db.hits)
        top = db.ids[row];
    for (U i = 0; i < bytes_; i++)
        want[i] = (opened ? opened[i] : 0) | (foldsOld ? foldsOld[i] : 0) | (picked ? picked[i] : 0);
    U keepers[] = {focusId, mapRoot, top};
    for (int k = 0; k < len(keepers); k++)
        for (U id = keepers[k];; id = parentId(id)) {
            mark(want, id);
            if (!id)
                break;
        }
    for (U i = 0; i < db.n; i++)
        count += bit(want, i) != 0;
    U size = 1024;
    while (size < 2 * count)
        size *= 2;
    U next = (fresh.n + 7) / 8, none = 0;
    U *ids = room(count * 4ull), *hit = room(count * 4ull), *slots = room(size * 4ull);
    Q *keys = room(count * 8ull);
    BYTE *opens = calloc(next, 1), *folds = calloc(next, 1), *picks = calloc(next, 1);
    int ok = ids && hit && slots && keys && opens && folds && picks;
    Q *allKeys = NULL;
    if (ok) {
        for (U i = 0, k = 0; i < db.n; i++)
            if (bit(want, i)) {
                ids[k] = i;
                // Most windows retain a few paths. Use the full column only for very large selections or deep paths.
                Q key = allKeys || count > 512 ? 0 : pathKey(&db, i);
                if (!key && !allKeys) {
                    allKeys = room(db.n * 8ull);
                    if (!allKeys) {
                        ok = 0;
                        break;
                    }
                    lens_paths(db.par, db.n, db.off, db.n + 1, db.pool, db.used, allKeys, db.n);
                }
                keys[k++] = allKeys ? allKeys[i] : key;
            }
    }
    release(allKeys);
    if (ok) {
        lens_match(fresh.par, fresh.n, fresh.disk, fresh.n, NULL, 0, newKeys, fresh.n, keys, count, slots, size, hit, count, &none, 1, ~0ull);
        copyBits(opened, opens, ids, hit, count);
        copyBits(foldsOld, folds, ids, hit, count);
        copyBits(picked, picks, ids, hit, count);
        focusId = moved(focusId, ids, hit, count);
        mapRoot = moved(mapRoot, ids, hit, count);
        carry.top = moved(top, ids, hit, count);
        carry.offset = (U)max(0, scrollPos - row * (double)rowHeight());
        U focus = focusId;
        loseClean();
        clearIndex();
        focusId = focus;
        opened = opens;
        free(heldFolds);
        heldFolds = folds;
        free(picked);
        picked = picks;
        reset(&db);
        memcpy(&db, &fresh, sizeof db);
        ZeroMemory(&fresh, sizeof fresh);
    } else {
        free(opens);
        free(folds);
        free(picks);
    }
    free(want);
    release(ids);
    release(hit);
    release(slots);
    release(keys);
    return ok;
}
// Entry numbers mean nothing in another index. A deletion and its question hold on to theirs.
static int indexHeld(void) { return acting || batch.ids || sweepHolds() || fellHolds(); }
static int unsettled(void) { return busy || indexHeld() || modal() || pressed || menuWaits; }
// Take over a finished refresh or start a waiting scan, but never under an open dialog, a drag or a running action.
static void tryAdopt(void) {
    if (rescan && !refreshing) {
        if (unsettled())
            SetTimer(app, 8, 100, NULL);
        else {
            KillTimer(app, 8);
            dropFresh();
            request(0);
        }
        return;
    }
    if (!waiting) {
        if (again && !refreshing && !busy && !page)
            startRefresh();
        if (!again)
            KillTimer(app, 8);
        return;
    }
    if (unsettled()) {
        SetTimer(app, 8, 100, NULL);
        return;
    }
    KillTimer(app, 8);
    stopSaver();
    U files = db.files[0];
    Q disk = db.disk[0];
    if (!adopt()) {
        dropFresh();
        say(L"There is not enough memory to refresh. This is still the earlier scan.");
        return;
    }
    dropFresh();
    carry.on = 1;
    seenCount = tileCount = 0;
    hot = 0;
    zoom.start = 0;
    fold.id = 0;
    fold.start = 0;
    typesDirty = mapDirty = 1;
    listPasts();
    resetTrend();
    planChange();
    WCHAR s[160], a[40];
    bytes(size64((long long)(db.disk[0] - disk)), a);
    if (refreshMethod == QUICK_PENDING)
        wcscpy(s, L"Checked changed folders. Newer changes will be checked next time.");
    else if (refreshMethod > QUICK_OK)
        swprintf(s, len(s), L"Full scan complete. %ls", refreshReason(refreshMethod));
    else if (db.disk[0] == disk)
        wcscpy(s, db.files[0] == files ? L"Checked changed folders. The total is unchanged." : L"Checked changed folders.");
    else
        swprintf(s, len(s), L"Checked changed folders. %ls %ls than before.", a, db.disk[0] > disk ? L"more" : L"less");
    say(s);
    request(0);
}
static void renewed(int result) {
    refreshing = 0;
    KillTimer(app, 9);
    if (rescan) { // A new scan was asked for in the meantime.
        dropFresh();
        tryAdopt();
        return;
    }
    if (again) { // Something was deleted while this ran, so it may list what is gone.
        dropFresh();
        if (busy)
            SetTimer(app, 8, 100, NULL);
        else
            startRefresh();
        return;
    }
    if (result == RENEW_OK) {
        waiting = 1;
        tryAdopt();
        return;
    }
    dropFresh();
    say(result == RENEW_STOPPED ? L"Refresh stopped. This is still the earlier scan."
        : result == RENEW_GONE  ? L"This location cannot be read now. This is still the earlier scan."
                                : L"There is not enough memory to refresh. This is still the earlier scan.");
}
// After a deletion the index is right, but a refresh that ran meanwhile, and the saved file, are not.
static void afterRemoval(void) {
    if (refreshing || waiting || db.stale) {
        if (waiting)
            dropFresh();
        stopRefresh();
        again = 1;
        SetTimer(app, 8, 100, NULL); // The list is being rebuilt first.
    } else
        startSaver();
}
// A deletion stopped halfway, so look at the drive again.
static void renewSoon(void) {
    if (!db.key) { // Nothing to tell this place by, so scan it from the start.
        wcscpy(nextPath, db.root);
        request(SCAN_NOW);
    } else if (refreshing || waiting || busy) {
        if (waiting)
            dropFresh();
        stopRefresh();
        again = 1;
        SetTimer(app, 8, 100, NULL);
    } else
        startRefresh();
}
// The worker's part of opening. Leaves db empty when there is nothing to open.
static void openIndex(int last) {
    WCHAR path[700], name[80];
    Place *p = malloc(sizeof *p);
    int found = p != NULL;
    if (found && last) {
        Saved *s = malloc(sizeof *s);
        found = s && listSaved(L"*.luma", "LUMASCAN", 0, s, 1, 0) && findPlace(s, db.root, p);
        if (s && !found)
            lstrcpynW(lostPlace, s->root, len(lostPlace));
        free(s);
    } else if (found)
        found = locate(db.root, p);
    if (found) {
        swprintf(name, len(name), L"%016llx.luma", p->key);
        if (scansPath(path, len(path), name) && readScan(path, p, &db))
            db.stale = 1;
    }
    free(p);
}
// The window is gone. Give a save that has begun the time to finish, then stop everything.
static void finishUpdate(void);
static void finishThreads(void) {
    finishUpdate();
    InterlockedExchange(&stop, 1);
    if (saver && WaitForSingleObject(saver, 10000) == WAIT_TIMEOUT)
        InterlockedExchange(&saveStop, 1);
    if (refreshing && renewer)
        WaitForSingleObject(renewer, 3000);
    InterlockedExchange(&grove.stop_, 1); // Its Git commands end with it.
    if (grove.thread)
        WaitForSingleObject(grove.thread, 3000);
}
// The first complete scan asks once. Nothing is written before the answer; Esc asks again next time.
static void askToSave(void) {
    if (!db.key || db.stopped || db.limited || rootUnread(&db) || modal() || keeping() != NOT_ASKED)
        return;
    WCHAR home[700];
    savingAsked = 1;
    homeOf(home, len(home), L"");
    openPopup(P_NOTICE, (Box){0});
    wcscpy(pop.title, L"Keep scans on this PC?");
    swprintf(pop.body, len(pop.body), L"Luma can save this scan, open it at once next time and show what changed since then.\n\n"
             L"A saved scan holds the names, sizes and dates of your files, never their contents. "
             L"It is stored only on this PC, in a folder that your Windows account can read:\n%ls\n\nNone of it is sent anywhere.", home);
    wcscpy(pop.note, L"Nothing has been saved yet. You can turn this off or delete saved scans at any time under \x201cSaved scans\x201d.");
    addItem(CMD_KEEP_ON, 0, NULL, L"Keep scans", NULL);
    addItem(CMD_KEEP_OFF, 0, NULL, L"Don't save", NULL);
    // No choice has the focus: this opens by itself, so a key meant for something else must not answer it.
    pop.cur = -1;
    announce(KEY(K_POPUP, 0));
}
// The setting, what is stored now, and the way to remove it.
static void openSavedInfo(void) {
    WCHAR home[700], size[40], n[40];
    Q sum;
    int files, on_ = keeping() == KEEP_ON, some = storedNow(&files, &sum);
    homeOf(home, len(home), L"");
    openPopup(P_NOTICE, (Box){0});
    wcscpy(pop.title, on_ ? L"Saved scans are on" : L"Saved scans are off");
    int k = swprintf(pop.body, len(pop.body), on_ ? L"Luma saves each complete scan, opens it at once next time and compares it with earlier ones."
                                                  : L"Luma writes nothing about your files to this PC. Every start begins without results.");
    bytes(sum, size);
    if (some)
        k += swprintf(pop.body + k, 1000, L"\n\n%ls location%ls saved, %ls in total, in\n%ls", countText(some, n), some == 1 ? L"" : L"s", size, home);
    else
        k += swprintf(pop.body + k, 1000, files ? L"\n\nOnly summaries of earlier scans are stored now, in\n%ls" : L"\n\nNo scans are stored now.", home);
    swprintf(pop.note, len(pop.note), L"Saved scans hold names, sizes and dates, never contents, and none of it is sent anywhere. Luma keeps up to %d locations "
             L"and %d summaries of earlier scans for each.", SCANS_KEPT, PASTS_KEPT);
    addItem(CMD_NO, 0, NULL, L"Close", NULL);
    addItem(on_ ? CMD_KEEP_OFF : CMD_KEEP_ON, 0, NULL, on_ ? L"Turn off" : L"Turn on", NULL);
    if (files)
        addItem(CMD_DELETE_SAVED, 0, NULL, L"Delete saved scans...", NULL);
    pop.cur = 0;
    announce(KEY(K_ITEM, 0));
}
static void askToDeleteSaved(void) {
    openPopup(P_NOTICE, (Box){0});
    wcscpy(pop.title, L"Delete all saved scans?");
    wcscpy(pop.body, L"This removes the saved scans and the history of every location. Your own files are not touched.");
    wcscpy(pop.note, keeping() == KEEP_ON ? L"Saving stays on, so Luma starts a new history with the next scan. Turn it off to keep nothing." : L"");
    addItem(CMD_NO, 0, NULL, L"No, keep", NULL);
    addItem(CMD_DELETE_ALL, 0, NULL, L"Delete saved scans", NULL)->danger = 1;
    pop.cur = 0;
    announce(KEY(K_ITEM, 0));
}
static void chooseKeeping(int on_) {
    if (!on_) { // First of all in memory, so it holds even if the file cannot be written.
        InterlockedExchange(&keptOff, 1);
        stopSaver();
    }
    int stored = setKeeping(on_);
    if (stored) // From here on the file says it, for every Luma window.
        InterlockedExchange(&keptOff, 0);
    if (on_ && stored)
        startSaver();
    findSaves();
    int files;
    Q sum;
    storedNow(&files, &sum);
    if (!stored)
        notice(L"This choice could not be stored", on_ ? L"The settings file cannot be written, so saving stays as it was."
               : L"This window saves no more scans. But the settings file cannot be written, so Luma may save scans again after a restart, "
                 L"and other Luma windows may still save now. Try again later.");
    else if (!on_ && files && !settingsOpen)
        openSavedInfo(); // Turning it off keeps what is there. Say so and offer to delete it.
    else
        say(on_ ? L"Scans are saved on this PC from now on." :
            files ? L"Saving is off. Existing scans are still on this PC." : L"Luma will not save scans.");
    resetTrend();
    listPasts();
    wantChange();
}
static void deleteAllSaved(void) {
    stopSaver();
    int ok = deleteSaved();
    findSaves();
    listPasts();
    resetTrend();
    wantChange();
    say(ok ? L"Saved scans deleted" : L"Some saved scans are in use and could not be deleted. Close other Luma windows and try again.");
}
