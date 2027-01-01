// Removing what is ticked in Cleanup. Everything is copied when the review opens: the path, the identity of the file
// or folder, and a digest of every name, size and date in it. Just before each move all of it is checked again on
// disk. Only the Recycle Bin is ever used. An item that does not pass stays where it is and says why.
#include <sherrors.h>
enum { SWEEP_STEP = WM_APP + 13 };
enum { T_WAITS, T_MOVED, T_SKIPPED, T_FAILED };
// shortcut: bound recursive removal checks, use an explicit work list if deeper removal is needed.
#define CLEAN_TREE_DEPTH 512
static const WCHAR cleanTooDeep[] = L"Folder nesting is too deep to check safely";
typedef struct {
    size_t path; // Offset in sweep.text.
    const WCHAR *own; // Or the path itself, for fell.h.
    U id, count;
    Q disk, size, digest;
    FILE_ID_INFO file;
    Target is;
    short known;
    BYTE rule, state;
    float tall; // Of its row in the review, unscaled.
    WCHAR label[150], reason[150];
} Toss;
enum { S_NONE, S_REVIEW, S_RUNS, S_DONE };
static struct {
    Toss *item;
    U n;
    WCHAR *text; // The scanned location, then every path.
    Q key, frees, stays;
    int phase, closing;
    volatile LONG stop_, at;
    float scroll, all, width;
} sweep;
static int sweepHolds(void) { return sweep.phase == S_REVIEW || sweep.phase == S_RUNS; }
static const WCHAR *tossPath(const Toss *t) { return t->own ? t->own : sweep.text + t->path; }

// The digest. Order does not matter, because a listing may come back in another one.
static Q mixIn(Q h, const void *p, size_t n) {
    const BYTE *b = p;
    while (n--)
        h = (h ^ *b++) * 0x100000001b3ull;
    return h ^ h >> 29;
}
static Q scatter(Q h) {
    h = (h ^ h >> 33) * 0xff51afd7ed558ccdull;
    h = (h ^ h >> 33) * 0xc4ceb9fe1a85ec53ull;
    return h ^ h >> 33;
}
typedef struct {
    Q sum;
    U count;
} Digest;
static Q notice_(Digest *d, Q up, const char *name, size_t n, int folder, Q size, U when) {
    Q key = mixIn(up, name, n), all[] = {key, folder ? 1 : 2, folder ? 0 : size, folder ? 0 : when};
    d->sum += scatter(mixIn(0xcbf29ce484222325ull, all, sizeof all));
    d->count++;
    return key;
}
static void digestIndex(U folder, Q up, Digest *d) {
    CHILDREN(folder, k, j) {
        if (bit(removed, j))
            continue;
        int dir = (db.par[j] & DIR) != 0;
        Q key = notice_(d, up, db.pool + db.off[j], db.off[j + 1] - db.off[j], dir, db.size[j], db.when[j]);
        if (dir)
            digestIndex(j, key, d);
    }
}
// Reads the folder again, the way the scan did: links are left out, because they stay links in the bin.
static const WCHAR *digestDiskAt(WCHAR *native, size_t used, Q up, Digest *d, U most, unsigned depth) {
    if (depth == CLEAN_TREE_DEPTH) return cleanTooDeep;
    WIN32_FIND_DATAW f;
    char name[1024];
    if (used + 300 > CAP)
        return L"A path in it is too long to check";
    wcscpy(native + used, L"\\*");
    HANDLE h = FindFirstFileExW(native, FindExInfoBasic, &f, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE)
        return L"Part of it cannot be read now";
    const WCHAR *bad = NULL;
    do {
        if (!wcscmp(f.cFileName, L".") || !wcscmp(f.cFileName, L"..") || (f.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
            continue;
        if (f.dwFileAttributes & (FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS | FILE_ATTRIBUTE_RECALL_ON_OPEN | FILE_ATTRIBUTE_OFFLINE))
            bad = L"It holds files that are only in the cloud";
        int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, f.cFileName, -1, name, sizeof name, NULL, NULL);
        if (!n)
            bad = L"It holds a name that Luma cannot compare";
        if (bad)
            break;
        int dir = (f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        Q key = notice_(d, up, name, n - 1, dir, (Q)f.nFileSizeHigh << 32 | f.nFileSizeLow,
                        minutesOf((Q)f.ftLastWriteTime.dwHighDateTime << 32 | f.ftLastWriteTime.dwLowDateTime));
        if (d->count > most)
            bad = L"Something was added since the scan";
        else if (dir) {
            size_t m = wcslen(f.cFileName);
            native[used] = '\\';
            wcscpy(native + used + 1, f.cFileName);
            bad = digestDiskAt(native, used + 1 + m, key, d, most, depth + 1);
        }
    } while (!bad && FindNextFileW(h, &f));
    if (!bad && GetLastError() != ERROR_NO_MORE_FILES)
        bad = L"Part of it cannot be read now";
    FindClose(h);
    return bad;
}
static const WCHAR *digestDisk(WCHAR *native, size_t used, Q up, Digest *d, U most) {
    return digestDiskAt(native, used, up, d, most, 0);
}
static int fileId(const WCHAR *path, FILE_ID_INFO *id) {
    WCHAR *native = malloc((CAP + 16) * sizeof(WCHAR));
    int ok = 0;
    if (native && nativePath(path, native, CAP + 16)) {
        HANDLE h = CreateFileW(native, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                               FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
        ok = h != INVALID_HANDLE_VALUE && GetFileInformationByHandleEx(h, FileIdInfo, id, sizeof *id);
        if (h != INVALID_HANDLE_VALUE)
            CloseHandle(h);
    }
    free(native);
    return ok;
}
static const WCHAR *unchanged(const Toss *t) {
    if (!t->is.folder)
        return sameAsSaved(&t->is, tossPath(t)) ? NULL : L"It changed since the scan";
    WCHAR *native = malloc((CAP + 16) * sizeof(WCHAR));
    const WCHAR *bad = L"Not enough memory to check it";
    Digest d = {0};
    if (native && nativePath(tossPath(t), native, CAP + 16))
        bad = digestDisk(native, wcslen(native), 0, &d, t->count);
    free(native);
    return bad ? bad : d.sum == t->digest && d.count == t->count ? NULL : L"Something in it changed since the scan";
}
// Looks for the evidence that made this a suggestion.
static int holdsName(const WCHAR *folder, const WCHAR *name) {
    WCHAR *s = malloc((CAP + 60) * sizeof(WCHAR));
    WIN32_FIND_DATAW f;
    int hit = 0;
    if (s && wcslen(folder) < CAP - 60 && nativePath(folder, s, CAP + 16)) {
        if (s[wcslen(s) - 1] != '\\')
            wcscat(s, L"\\");
        wcscat(s, name);
        HANDLE h = FindFirstFileW(s, &f);
        if (h != INVALID_HANDLE_VALUE) {
            do
                hit |= !(f.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
                       (!(f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || !wcscmp(name, L"ProjectSettings"));
            while (!hit && FindNextFileW(h, &f));
            FindClose(h);
        }
    }
    free(s);
    return hit;
}
static int ruleStill(const Toss *t) {
    const WCHAR *path = tossPath(t);
    if (t->known >= 0) {
        U t_ = clockNow(), days = (U)knowns[t->known].days;
        return knownStill(t->known, path) && (!days || (t->is.when && t_ > t->is.when && (t_ - t->is.when) / 1440 >= days));
    }
    const Rule *r = rules + t->rule;
    if (r->inside && !holdsName(path, r->inside))
        return 0;
    if (t->rule == R_TAG && !signedTag(path))
        return 0;
    if (!r->beside)
        return 1;
    WCHAR *up = _wcsdup(path);
    int ok = up != NULL;
    if (ok) {
        *PathFindFileNameW(up) = 0;
        ok = holdsName(up, r->beside);
    }
    free(up);
    return ok;
}
// The Recycle Bin of this drive ---------------------------------------------------------------
static Q testBin = ~0ull; // The self-test pretends that a bin has this much room.
static int regNumber(HKEY root, const WCHAR *key, const WCHAR *name, DWORD *out) {
    DWORD n = sizeof *out;
    return RegGetValueW(root, key, name, RRF_RT_REG_DWORD, NULL, out, &n) == ERROR_SUCCESS;
}
static const WCHAR *binRefuses(const Toss *t) {
    static const WCHAR policy[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer";
    WCHAR drive[] = {*tossPath(t), ':', '\\', 0}, volume[60], key[200];
    DWORD off = 0, room_ = 0;
    ULARGE_INTEGER all;
    Q most = GetDiskFreeSpaceExW(drive, NULL, &all, NULL) ? all.QuadPart / 20 : 0; // Less than Windows sets aside by itself.
    if (GetDriveTypeW(drive) != DRIVE_FIXED)
        return L"This drive has no Recycle Bin";
    if ((regNumber(HKEY_CURRENT_USER, policy, L"NoRecycleFiles", &off) && off) || (regNumber(HKEY_LOCAL_MACHINE, policy, L"NoRecycleFiles", &off) && off))
        return L"The Recycle Bin is turned off on this PC";
    if (!GetVolumeNameForVolumeMountPointW(drive, volume, len(volume)))
        return L"This drive has no Recycle Bin";
    WCHAR *id = wcschr(volume, '{'), *end = wcschr(volume, '}');
    if (id && end) {
        end[1] = 0;
        swprintf(key, len(key), L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\BitBucket\\Volume\\%ls", id);
        if (regNumber(HKEY_CURRENT_USER, key, L"NukeOnDelete", &off) && off)
            return L"The Recycle Bin is turned off for this drive";
        if (regNumber(HKEY_CURRENT_USER, key, L"MaxCapacity", &room_))
            most = (Q)room_ << 20;
    }
    return max(t->size, t->disk) > min(most, testBin) ? L"It is too large for the Recycle Bin" : NULL;
}
// Windows asks this object before it deletes anything. A delete that would not end in the bin gets a no.
typedef struct {
    IFileOperationProgressSink face;
    const Toss *item;
    int noBin, swapped, gone;
    HRESULT result;
} Guard;
#define SINK IFileOperationProgressSink *me
static HRESULT STDMETHODCALLTYPE gQuery(SINK, REFIID id, void **out) {
    *out = IsEqualIID(id, &IID_IUnknown) || IsEqualIID(id, &IID_IFileOperationProgressSink) ? me : NULL;
    return *out ? S_OK : E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE gRef(SINK) { return 2; } // Lives on the stack, longer than the operation.
static HRESULT STDMETHODCALLTYPE gStart(SINK) { return S_OK; }
static HRESULT STDMETHODCALLTYPE gFinish(SINK, HRESULT hr) { return S_OK; }
static HRESULT STDMETHODCALLTYPE gPreRename(SINK, DWORD f, IShellItem *a, LPCWSTR n) { return E_ABORT; }
static HRESULT STDMETHODCALLTYPE gPostRename(SINK, DWORD f, IShellItem *a, LPCWSTR n, HRESULT hr, IShellItem *b) { return S_OK; }
static HRESULT STDMETHODCALLTYPE gPreMove(SINK, DWORD f, IShellItem *a, IShellItem *b, LPCWSTR n) { return S_OK; }
static HRESULT STDMETHODCALLTYPE gPostMove(SINK, DWORD f, IShellItem *a, IShellItem *b, LPCWSTR n, HRESULT hr, IShellItem *c) { return S_OK; }
static HRESULT STDMETHODCALLTYPE gPreDelete(SINK, DWORD flags, IShellItem *a) {
    Guard *g = (Guard *)me;
    FILE_ID_INFO now_;
    if (!(flags & TSF_DELETE_RECYCLE_IF_POSSIBLE)) {
        g->noBin = 1;
        return E_ABORT;
    }
    if (!fileId(tossPath(g->item), &now_) || memcmp(&now_, &g->item->file, sizeof now_)) {
        g->swapped = 1;
        return E_ABORT;
    }
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE gPostDelete(SINK, DWORD f, IShellItem *a, HRESULT hr, IShellItem *made) {
    Guard *g = (Guard *)me;
    if (FAILED(hr))
        g->result = hr;
    else if (!made)
        g->gone = 1; // Deleted, but there is no copy in the bin.
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE gPreNew(SINK, DWORD f, IShellItem *a, LPCWSTR n) { return E_ABORT; }
static HRESULT STDMETHODCALLTYPE gPostNew(SINK, DWORD f, IShellItem *a, LPCWSTR n, LPCWSTR t, DWORD d, HRESULT hr, IShellItem *b) { return S_OK; }
static HRESULT STDMETHODCALLTYPE gProgress(SINK, UINT a, UINT b) { return S_OK; }
static IFileOperationProgressSinkVtbl guardTable = {gQuery, gRef, gRef, gStart, gFinish, gPreRename, gPostRename, gPreMove, gPostMove, gPreMove,
                                                    gPostMove, gPreDelete, gPostDelete, gPreNew, gPostNew, gProgress, gStart, gStart, gStart};
static HRESULT recycleOne(const WCHAR *path, Guard *g) {
    IFileOperation *op = NULL;
    IShellItem *item = NULL;
    BOOL aborted = FALSE;
    HRESULT hr = CoCreateInstance(&CLSID_FileOperation, NULL, CLSCTX_INPROC_SERVER, &IID_IFileOperation, (void **)&op);
    if (FAILED(hr))
        return hr;
    hr = op->lpVtbl->SetOperationFlags(op, FOF_NOERRORUI | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NO_CONNECTED_ELEMENTS | FOFX_EARLYFAILURE | FOFX_RECYCLEONDELETE | FOF_WANTNUKEWARNING);
    if (SUCCEEDED(hr) && app)
        hr = op->lpVtbl->SetOwnerWindow(op, app);
    if (SUCCEEDED(hr))
        hr = SHCreateItemFromParsingName(path, NULL, &IID_IShellItem, (void **)&item);
    if (SUCCEEDED(hr))
        hr = op->lpVtbl->DeleteItem(op, item, &g->face);
    if (SUCCEEDED(hr))
        hr = op->lpVtbl->PerformOperations(op);
    if (SUCCEEDED(hr) && (FAILED(op->lpVtbl->GetAnyOperationsAborted(op, &aborted)) || aborted))
        hr = E_ABORT;
    if (item)
        item->lpVtbl->Release(item);
    op->lpVtbl->Release(op);
    return FAILED(g->result) ? g->result : hr;
}
// Windows often reports "access denied" for a folder with an open file. Finds that file by name.
static int heldFile(WCHAR *native, size_t used, WCHAR *name, int cap, int *left, unsigned depth) {
    WIN32_FIND_DATAW f;
    int hit = 0;
    if (used + 300 > CAP || depth == CLEAN_TREE_DEPTH)
        return 0;
    wcscpy(native + used, L"\\*");
    HANDLE h = FindFirstFileW(native, &f);
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    do {
        if (!wcscmp(f.cFileName, L".") || !wcscmp(f.cFileName, L"..") || (f.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
            continue;
        native[used] = '\\';
        wcscpy(native + used + 1, f.cFileName);
        if (f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            hit = heldFile(native, used + 1 + wcslen(f.cFileName), name, cap, left, depth + 1);
        else {
            HANDLE file = CreateFileW(native, DELETE, 0, NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
            hit = file == INVALID_HANDLE_VALUE && GetLastError() == ERROR_SHARING_VIOLATION;
            if (file != INVALID_HANDLE_VALUE)
                CloseHandle(file);
            if (hit)
                lstrcpynW(name, f.cFileName, cap);
        }
    } while (!hit && --*left > 0 && FindNextFileW(h, &f));
    FindClose(h);
    return hit;
}
static void judged(Toss *t, int state, const WCHAR *why) {
    t->state = (BYTE)state;
    lstrcpynW(t->reason, why, len(t->reason));
}
static void whyFailed(Toss *t, HRESULT hr) {
    WCHAR *native = malloc((CAP + 16) * sizeof(WCHAR)), name[80] = L"", s[150];
    int left = 20000, code = HRESULT_FACILITY(hr) == FACILITY_WIN32 ? HRESULT_CODE(hr) : 0;
    int denied = code == ERROR_ACCESS_DENIED || hr == COPYENGINE_E_ACCESS_DENIED_SRC || hr == COPYENGINE_E_ACCESSDENIED_READONLY;
    int used = code == ERROR_SHARING_VIOLATION || code == ERROR_LOCK_VIOLATION || hr == COPYENGINE_E_SHARING_VIOLATION_SRC;
    if (t->is.folder && native && nativePath(tossPath(t), native, CAP + 16))
        used |= heldFile(native, wcslen(native), name, len(name), &left, 0);
    free(native);
    if (used) {
        swprintf(s, len(s), *name ? L"In use: %.70ls is open in another program" : L"In use by another program", name);
        judged(t, T_SKIPPED, s);
    } else if (denied)
        judged(t, T_FAILED, L"Windows denied access");
    else {
        swprintf(s, len(s), L"Windows could not move it (0x%08X)", (unsigned)hr);
        judged(t, T_FAILED, s);
    }
}
static void tossOne(Toss *t) {
    WCHAR *path = _wcsdup(tossPath(t));
    const WCHAR *why = NULL;
    FILE_ID_INFO now_;
    if (!path) {
        judged(t, T_SKIPPED, L"Not enough memory to check it");
        return;
    }
    if (!samePlace(sweep.text, sweep.key))
        why = L"This location now leads to another disk or folder";
    else if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES && (GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND))
        why = L"It is already gone";
    else if (protectedPath(path))
        why = L"This is a protected folder";
    else if ((why = binRefuses(t)) != NULL)
        ;
    else if (!validPath(path, &t->is, 0, 1))
        why = L"It is a link now, lies behind one, or is no longer the same kind of item";
    else if (!fileId(tossPath(t), &now_) || memcmp(&now_, &t->file, sizeof now_))
        why = L"Another file or folder has taken its place";
    else if (!ruleStill(t))
        why = L"It no longer fits the rule that suggested it";
    else
        why = unchanged(t);
    if (!why && !t->is.folder) { // A program that runs can be renamed away. That would be forcing it.
        HANDLE h = CreateFileW(path, GENERIC_READ | DELETE, 0, NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
        if (h != INVALID_HANDLE_VALUE)
            CloseHandle(h);
        else
            why = GetLastError() == ERROR_SHARING_VIOLATION ? L"In use by another program" : L"Windows denied access";
    }
    if (why) {
        judged(t, T_SKIPPED, why);
        free(path);
        return;
    }
    Guard g = {{&guardTable}, t};
    HRESULT hr = recycleOne(tossPath(t), &g);
    int gone = GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES && (GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND);
    if (gone)
        judged(t, T_MOVED, g.gone ? L"Gone, but Windows did not report a copy in the Recycle Bin" : L"");
    else if (g.noBin)
        judged(t, T_SKIPPED, L"The Recycle Bin cannot take it");
    else if (g.swapped)
        judged(t, T_SKIPPED, L"Another file or folder has taken its place");
    else if (unchanged(t))
        judged(t, T_FAILED, L"Only part of it could be moved");
    else
        whyFailed(t, FAILED(hr) ? hr : E_FAIL);
    free(path);
}
static DWORD WINAPI runSweep(void *unused) {
    HRESULT hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    for (U i = 0; i < sweep.n; i++) {
        InterlockedExchange(&sweep.at, (LONG)i);
        PostMessageW(app, SWEEP_STEP, 0, 0);
        if (sweep.stop_)
            judged(sweep.item + i, T_SKIPPED, L"Stopped before this item");
        else if (FAILED(hr))
            judged(sweep.item + i, T_FAILED, L"Windows could not start");
        else
            tossOne(sweep.item + i);
    }
    if (SUCCEEDED(hr))
        CoUninitialize();
    PostMessageW(app, SWEEP_STEP, 1, 0);
    return 0;
}
// Preparing --------------------------------------------------------------------------------------
static void endSweep(void) {
    free(sweep.item);
    free(sweep.text);
    ZeroMemory(&sweep, sizeof sweep);
}
// However the dialog goes away, the index must not stay held. A move that is running clears up when it ends.
static void leaveReview(void) {
    if (sweep.phase != S_RUNS)
        endSweep();
}
// Copies everything the review shows. Returns why it cannot, or NULL.
static const WCHAR *prepareSweep(void) {
    endSweep();
    U *ids = malloc((clean.n + 1ull) * 4), n = ids ? tickedIds(ids) : 0;
    Selection s = {.ids = ids, .count = n, .command = RECYCLE_ITEMS};
    const WCHAR *bad = !n ? L"Nothing is ticked." : NULL;
    if (!bad && (rescan || (bad = sweepBlocked()) != NULL))
        bad = bad ? bad : L"A new scan is about to start.";
    // Suggestions never lie inside each other. If they ever did, moving one would change the other.
    for (U i = 0; i < clean.n && !bad; i++)
        if (clean.find[i].ticked && findOf(clean.find[i].id) != (int)i)
            bad = L"An item is in the list twice.";
    if (!bad && reduceSelection(ids, n) != n)
        bad = L"Some ticked items lie inside each other.";
    if (!bad && (!freeze(&s) || !(sweep.item = calloc(n, sizeof(Toss)))))
        bad = L"There is not enough memory for this selection.";
    if (!bad) {
        sweep.frees = reclaim(ids, n, &sweep.stays);
        sweep.key = s.key;
        sweep.text = s.text;
        s.text = NULL;
        for (U k = 0, i = 0; i < clean.n; i++) { // In the order of the list, like ids.
            const Find *f = clean.find + i;
            if (!f->ticked)
                continue;
            U at_ = k;
            WCHAR label[200];
            Toss *t = sweep.item + k++;
            Digest d = {0};
            *t = (Toss){.path = s.target[at_].path, .id = f->id, .disk = f->disk, .size = db.size[f->id], .is = s.target[at_], .known = f->known, .rule = f->rule};
            labelOf(f, label, len(label));
            swprintf(t->label, len(t->label), L"%.60ls. %.80ls", whatIs(f), label);
            if (t->is.folder)
                digestIndex(f->id, 0, &d);
            t->digest = d.sum;
            t->count = d.count;
            fileId(tossPath(t), &t->file); // Zero when it is gone. Then it cannot match later.
            sweep.n = k;
        }
        sweep.phase = S_REVIEW;
    }
    thaw(&s);
    free(ids);
    return bad;
}

// The review, the progress and the results share one dialog -----------------------------------------
static void sweepItems(void) {
    pop.count = 0;
    if (sweep.phase == S_REVIEW) {
        addItem(CMD_SWEEP_END, 0, NULL, L"No, keep everything", NULL);
        addItem(CMD_SWEEP_GO, 0, NULL, L"Move to Recycle Bin", NULL);
    } else if (sweep.phase == S_RUNS)
        addItem(CMD_SWEEP_STOP, 0, NULL, L"Stop", NULL)->off = sweep.stop_ != 0;
    else
        addItem(CMD_SWEEP_END, 0, NULL, L"Done", NULL);
    pop.cur = 0;
}
static void openReview(void) {
    if (busy || page || modal() || acting || sweep.phase)
        return;
    const WCHAR *bad = prepareSweep();
    if (bad) {
        endSweep();
        say(bad);
        return;
    }
    openPopup(P_REVIEW, (Box){0});
    sweepItems();
    announce(KEY(K_ITEM, 0));
}
static void startSweep(void) {
    if (sweep.phase != S_REVIEW)
        return;
    const WCHAR *bad = busy ? L"Luma is still working on the list." : sweepBlocked();
    if (bad) {
        endSweep();
        closePopup();
        say(bad);
        return;
    }
    stopSaver();
    sweep.phase = S_RUNS;
    sweep.scroll = 0;
    sweepItems();
    HANDLE h = CreateThread(NULL, 0, runSweep, NULL, 0, NULL);
    if (h)
        CloseHandle(h);
    else {
        endSweep();
        closePopup();
        say(L"Could not start. Nothing was changed.");
    }
    redraw();
}
// Takes what is gone out of the index and out of everything that was made from it. Returns 0 when that failed.
static int forgetItems(U *ids, U n) {
    if (!pruneItems(ids, n))
        return 0;
    clearPicks();
    mapDirty = typesDirty = 1;
    while (bit(removed, mapRoot))
        mapRoot = parentId(mapRoot);
    for (U i = 0; i < clean.n; i++) // What is gone is done. The rest stays ticked for another try.
        if (bit(removed, clean.find[i].id))
            clean.find[i].ticked = 0;
    loseClean();
    resetTrend();
    planChange();
    return 1;
}
static void sweepDone(void) {
    U *ids = malloc((sweep.n + 1ull) * 4), n = 0, partly = 0, count[4] = {0};
    Q space = 0, stays = 0;
    for (U i = 0; i < sweep.n; i++) {
        Toss *t = sweep.item + i;
        count[t->state]++;
        partly |= t->state == T_FAILED || (t->state == T_SKIPPED && wcscmp(t->reason, L"Stopped before this item"));
        if (ids && t->state == T_MOVED)
            ids[n++] = t->id;
    }
    if (n)
        space = reclaim(ids, n, &stays);
    int ok = !n || (ids && forgetItems(ids, n));
    if (n && ok) {
        cleanedSpace += space;
        cleanedItems += n;
    }
    free(ids);
    tidyOwn = 1; // What is left was left for a reason.
    sweep.phase = S_DONE;
    sweep.frees = space;
    sweep.stays = stays;
    sweep.scroll = 0;
    if (pop.kind == P_REVIEW) {
        sweepItems();
        announce(KEY(K_ITEM, 0));
    } else {
        int closes = sweep.closing;
        endSweep();
        sweep.closing = closes;
    }
    if (n && ok) {
        request(0);
        afterRemoval();
    }
    if (partly || !ok) // Something was not as the scan said. Look again.
        renewSoon();
    if (sweep.closing)
        PostMessageW(app, WM_CLOSE, 0, 0);
    redraw();
}
static void sweepTitle(WCHAR *title, WCHAR *body, int cap) {
    WCHAR a[40], b[40];
    U done[4] = {0}, closer = 0;
    for (U i = 0; i < sweep.n; i++) {
        done[sweep.item[i].state]++;
        const Toss *t = sweep.item + i;
        int k = t->id < clean.entries ? findOf(t->id) : -1;
        closer += k >= 0 && !clean.find[k].safe;
    }
    bytes(sweep.frees, a);
    bytes(sweep.stays, b);
    if (sweep.phase == S_REVIEW) {
        swprintf(title, 160, sweep.n == 1 ? L"Move 1 item to the Recycle Bin?" : L"Move %u items to the Recycle Bin?", sweep.n);
        int n = swprintf(body, cap, L"Frees %ls once you empty the Recycle Bin.", a);
        if (sweep.stays)
            n += swprintf(body + n, cap - n, L" %ls more stays, because other names of the same files remain.", b);
        if (closer)
            n += swprintf(body + n, cap - n, closer == 1 ? L" 1 item needs a closer look." : L" %u items need a closer look.", closer);
        swprintf(body + n, cap - n, L" Luma checks each one again and skips what has changed or is in use.");
    } else if (sweep.phase == S_RUNS) {
        swprintf(title, 160, L"Checking and moving %u of %u", (U)sweep.at + 1, sweep.n);
        lstrcpynW(body, sweep.stop_ ? L"Stopping after this item." : L"Each item is checked just before it moves. Stop keeps the rest in place.", cap);
    } else {
        swprintf(title, 160, done[T_MOVED] == sweep.n ? L"Moved %u to the Recycle Bin" : L"Moved %u of %u to the Recycle Bin", done[T_MOVED], sweep.n);
        int n = done[T_MOVED] ? swprintf(body, cap, L"%ls comes back once you empty the Recycle Bin.", a) : swprintf(body, cap, L"Nothing was changed.");
        if (done[T_SKIPPED])
            n += swprintf(body + n, cap - n, L" %u skipped.", done[T_SKIPPED]);
        if (done[T_FAILED])
            swprintf(body + n, cap - n, L" %u failed.", done[T_FAILED]);
    }
}
static void scrollSweep(float by) {
    sweep.scroll = max(0, sweep.scroll + by);
    redraw();
}
static void slideSweep(double y) { sweep.scroll = (float)y; }
static void drawSweep(Box win) {
    float w = min(F(820), wide(win) - F(40)), pad = F(26), x = (win.l + win.r - w) / 2;
    WCHAR title[160], body[600], size[40], all[900];
    sweepTitle(title, body, len(body));
    float words_ = gfxWrap(body, -1, (Box){0, 0, w - 2 * pad, 0}, type.body, 0, 0);
    float column_ = w - 2 * pad - F(44) - F(100);
    if (sweep.width != column_) { // Long paths wrap, so every one is readable in full.
        sweep.width = column_;
        sweep.all = 0;
        for (U i = 0; i < sweep.n; i++) {
            sweep.item[i].tall = gfxWrap(tossPath(sweep.item + i), -1, (Box){0, 0, column_, 0}, type.body, 0, 0) + F(28);
            sweep.all += sweep.item[i].tall;
        }
    }
    float head = F(66) + words_ + F(14), most = tall(win) - F(60) - head - F(76), list = min(max(F(80), sweep.all), max(F(80), most));
    float h = head + list + F(76), y = max(F(16), (win.b - h) * .42f);
    pop.box = (Box){x, y, x + w, y + h};
    sheet(pop.box, F(14));
    swprintf(all, len(all), L"%ls. %ls", title, body);
    zone(KEY(K_POPUP, 0), pop.box, keep(all), AS_DIALOG);
    text((Box){x + pad, y + F(18), x + w - pad, y + F(54)}, title, type.figure, ink.text, TEXT_LEFT);
    gfxWrap(body, -1, (Box){x + pad, y + F(60), x + w - pad, 0}, type.body, ink.soft, 1);
    Box view_ = {x + pad, y + head, x + w - pad, y + head + list};
    gfxRound(view_, F(8), ink.field);
    sweep.scroll = max(0, min(sweep.scroll, sweep.all - list));
    gfxPushClip(view_);
    float top = view_.t - sweep.scroll;
    for (U i = 0; i < sweep.n; i++) {
        Toss *t = sweep.item + i;
        Box r = {view_.l, top, view_.r, top + t->tall};
        top = r.b;
        if (r.b <= view_.t || r.t >= view_.b)
            continue;
        int runs = sweep.phase == S_RUNS && (U)sweep.at == i && t->state == T_WAITS;
        static const WCHAR *icons[] = {L"\xe74d", L"\xe73e", L"\xe72a", L"\xe7ba"};
        Ink tone = contrast ? ink.text : t->state == T_MOVED ? 0xff7fd6a4 : t->state == T_FAILED ? ink.rose : t->state == T_SKIPPED || runs ? ink.sun : ink.dim;
        glyph(r.l + F(20), r.t + F(17), runs ? L"\xe72c" : icons[t->state], type.icon, tone);
        gfxWrap(tossPath(t), -1, (Box){r.l + F(44), r.t + F(7), r.l + F(44) + column_, 0}, type.body, ink.text, 1);
        bytes(t->disk, size);
        text((Box){r.r - F(100), r.t + F(5), r.r - F(16), r.t + F(26)}, size, type.strong, ink.text, TEXT_RIGHT);
        const WCHAR *line = runs ? L"Checking and moving..." : t->state == T_MOVED && !*t->reason ? L"Moved to the Recycle Bin" : t->state ? t->reason : t->label;
        WCHAR both[260];
        if (t->state == T_SKIPPED || t->state == T_FAILED)
            swprintf(both, len(both), t->state == T_SKIPPED ? L"Skipped. %ls" : L"Failed. %ls", line), line = both;
        text((Box){r.l + F(44), r.b - F(23), r.r - F(16), r.b - F(4)}, line, type.fine, t->state || runs ? tone : ink.soft, TEXT_LEFT);
        swprintf(all, len(all), L"%.600ls, %ls, %ls", tossPath(t), size, line);
        zone(KEY(K_FACT, 4000 + min(i, 100000)), (Box){r.l, max(r.t, view_.t), r.r, min(r.b, view_.b)}, keep(all), AS_TEXT);
    }
    gfxPopClip();
    slider(SL_SWEEP, view_, sweep.scroll, list, sweep.all, slideSweep);
    float right = x + w - pad, by = pop.box.b - F(58);
    for (int i = 0; i < pop.count; i++) { // "No" is first and sits on the right, where Enter lands.
        Item *it = pop.item + i;
        float bw = max(F(96), gfxWidth(it->label, -1, type.strong) + F(40));
        Box b = {right - bw, by, right, by + F(38)};
        button(KEY(K_ITEM, i), b, NULL, it->label, i ? PLAIN : SOLID, -1, it->off);
        if (pop.cur == i && !it->off)
            ring(grow4(b, F(3), F(3)), F(10));
        right -= bw + F(12);
    }
}
static int sweepKey(int vk, int mods) {
    float line = F(44);
    if (vk == VK_ESCAPE)
        cancelPopup();
    else if (vk == VK_UP || vk == VK_DOWN)
        scrollSweep(vk == VK_UP ? -line : line);
    else if (vk == VK_PRIOR || vk == VK_NEXT)
        scrollSweep(vk == VK_PRIOR ? -6 * line : 6 * line);
    else if (vk == VK_HOME || vk == VK_END)
        scrollSweep(vk == VK_HOME ? -1e9f : 1e9f);
    else if (vk == VK_TAB || vk == VK_LEFT || vk == VK_RIGHT)
        movePopup(vk == VK_LEFT || (vk == VK_TAB && !(mods & 2)) ? 1 : -1);
    else if ((vk == VK_RETURN || vk == VK_SPACE) && usable(pop.cur))
        runItem(pop.cur);
    return 1;
}
static void enterTidy(U row) {
    if (busy || row >= tidyCount)
        return;
    TidyRow *r = tidy + row;
    if (r->kind == AT_HEAD)
        openTidy(r->group, tidyOpen[r->group] == 2 ? 0 : 2);
    else if (r->kind == AT_MORE)
        openTidy(r->group, 1);
    else if (!removable(clean.find + r->find))
        openSettings(r->find);
    else
        oneAction(EXPLORE_TREE, clean.find[r->find].id);
}

