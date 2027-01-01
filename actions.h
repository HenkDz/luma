// File actions only operate on a snapshot of the completed results.
enum { REVEAL_ITEMS = 301, RECYCLE_ITEMS, ERASE_ITEMS, ACTION_DONE = WM_APP + 12 };
static int acting;
static U testGroups, testItems;
typedef struct { // One item as it was when the user was asked.
    size_t path; // Where its path starts in Selection.text.
    Q size;
    U when;
    int folder;
} Target;
typedef struct {
    U *ids, count, skipped;
    Target *target; // Deleting reads only these copies, never the index.
    WCHAR *text;    // The scanned location, then every path.
    Q key;
    int stale;
    int command;
    HRESULT result;
    Q frees, stays; // Space that goes with these items, and space that other names keep.
} Selection;
static Selection batch;
static int rootPicked(void);
static void stopSaver(void);
static void afterRemoval(void);
static void renewSoon(void);
static void tryAdopt(void);
#include "tools.h"
static int byParent(const void *a, const void *b) {
    U x = *(const U *)a, y = *(const U *)b;
    if (!x || !y)
        return (int)x - (int)y;
    return (int)parentId(x) - (int)parentId(y);
}
static U reduceSelection(U *ids, U n) {
    BYTE *chosen = calloc((db.n + 7) / 8, 1);
    if (!chosen)
        return 0;
    for (U j = 0; j < n; j++)
        mark(chosen, ids[j]);
    U used = 0;
    for (U j = 0; j < n; j++) {
        U p = parentId(ids[j]);
        while (p && !bit(chosen, p))
            p = parentId(p);
        if (!p)
            ids[used++] = ids[j];
    }
    free(chosen);
    return used;
}
static HRESULT revealItems(U *ids, U n) {
    qsort(ids, n, sizeof(U), byParent);
    WCHAR path[CAP];
    HRESULT result = S_OK;
    for (U i = 0; i < n;) {
        U end = i + 1;
        if (!ids[i]) {
            PIDLIST_ABSOLUTE root = ILCreateFromPathW(db.root);
            if (!root || FAILED(SHOpenFolderAndSelectItems(root, 0, NULL, 0)))
                result = E_FAIL;
            ILFree(root);
            i++;
            continue;
        }
        U parent = parentId(ids[i]);
        while (end < n && parentId(ids[end]) == parent)
            end++;
        PIDLIST_ABSOLUTE folder = full(parent, path) ? ILCreateFromPathW(path) : NULL;
        PIDLIST_ABSOLUTE *paths = calloc(end - i, sizeof(*paths));
        PCUITEMID_CHILD *children = calloc(end - i, sizeof(*children));
        U count = 0;
        if (folder && paths && children) {
            for (U j = i; j < end; j++) {
                if (full(ids[j], path) && (paths[count] = ILCreateFromPathW(path))) {
                    children[count] = ILFindLastID(paths[count]);
                    count++;
                }
            }
            if (testing && count) {
                testGroups++;
                testItems += count;
            } else if (count && FAILED(SHOpenFolderAndSelectItems(folder, count, children, 0)))
                result = E_FAIL;
            for (U j = 0; j < count; j++)
                ILFree(paths[j]);
        }
        if (count != end - i)
            result = E_FAIL;
        free(paths);
        free(children);
        ILFree(folder);
        i = end;
    }
    return result;
}
// A saved scan may be out of date. A file must still have the size and date that the user is looking at.
static int sameAsSaved(const Target *t, const WCHAR *path) {
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (t->folder)
        return 1; // The dialog says that a folder goes with everything in it now.
    return GetFileAttributesExW(path, GetFileExInfoStandard, &d) &&
           ((Q)d.nFileSizeHigh << 32 | d.nFileSizeLow) == t->size &&
           minutesOf((Q)d.ftLastWriteTime.dwHighDateTime << 32 | d.ftLastWriteTime.dwLowDateTime) == t->when;
}
// The drive letter may lead to another disk by now.
static int samePlace(const WCHAR *root, Q key) { return !key || identify(root) == key; }
// A file with more names than this scan knows. Removing the known ones frees nothing.
static int linkedOutside(U id, const WCHAR *path) {
    BY_HANDLE_FILE_INFORMATION info;
    if (db.par[id] & DIR)
        return 0;
    HANDLE h = CreateFileW(path, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                           FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    int more = h != INVALID_HANDLE_VALUE && GetFileInformationByHandle(h, &info) && info.nNumberOfLinks > namesOf(&db, id);
    if (h != INVALID_HANDLE_VALUE)
        CloseHandle(h);
    return more;
}
// Avoid shell path normalization, root deletion, and traversal through replaced junctions.
static int validPath(WCHAR *path, const Target *t, int stale, int recycle) {
    if (!iswalpha(path[0]) || path[1] != ':' || path[2] != '\\' || !path[3])
        return 0;
    WCHAR drive[] = {path[0], ':', '\\', 0};
    if (recycle && GetDriveTypeW(drive) != DRIVE_FIXED)
        return 0;
    for (WCHAR *p = path + 3;; p++) {
        if (*p && *p != '\\')
            continue;
        if (p[-1] == '.' || p[-1] == ' ' || p[-1] == '\\')
            return 0;
        WCHAR save = *p;
        *p = 0;
        DWORD attr = GetFileAttributesW(path);
        *p = save;
        if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_REPARSE_POINT))
            return 0;
        if (!save) {
            if (!!(attr & FILE_ATTRIBUTE_DIRECTORY) != t->folder)
                return 0;
            return !stale || sameAsSaved(t, path);
        }
    }
}
static Target targetOf(U id) { return (Target){0, db.size[id], db.when[id], (db.par[id] & DIR) != 0}; }
static int validTarget(U id, WCHAR *path, int recycle) {
    if (!id || id >= db.n || !full(id, path))
        return 0;
    Target t = targetOf(id);
    return validPath(path, &t, db.stale, recycle);
}
static void thaw(Selection *s) {
    free(s->target);
    free(s->text);
    s->target = NULL;
    s->text = NULL;
}
// Copies what the user is asked about. From here on nothing depends on the index or its entry numbers.
static int freeze(Selection *s) {
    WCHAR *path = malloc(CAP * sizeof(WCHAR));
    size_t used = wcslen(db.root) + 1, room_ = used + 65536;
    thaw(s);
    s->target = malloc((s->count + 1ull) * sizeof(Target));
    s->text = malloc(room_ * sizeof(WCHAR));
    int ok = path && s->target && s->text;
    if (ok)
        wcscpy(s->text, db.root);
    for (U i = 0; ok && i < s->count; i++) {
        U id = s->ids[i];
        if (!(ok = id && id < db.n && full(id, path)))
            break;
        size_t n = wcslen(path) + 1;
        if (used + n > room_) {
            room_ = (used + n) * 2;
            WCHAR *more = realloc(s->text, room_ * sizeof(WCHAR));
            if (!(ok = more != NULL))
                break;
            s->text = more;
        }
        wmemcpy(s->text + used, path, n);
        s->target[i] = targetOf(id);
        s->target[i].path = used;
        used += n;
    }
    s->key = db.key;
    s->stale = db.stale;
    free(path);
    if (!ok)
        thaw(s);
    return ok;
}
static HRESULT deleteBatch(Selection *s) {
    IFileOperation *op = NULL;
    if (!s->target) {
        s->skipped = s->count;
        return E_INVALIDARG;
    }
    HRESULT hr = CoCreateInstance(&CLSID_FileOperation, NULL, CLSCTX_INPROC_SERVER,
                                  &IID_IFileOperation, (void **)&op);
    if (FAILED(hr))
        return hr;
    int recycle = s->command == RECYCLE_ITEMS;
    if (!samePlace(s->text, s->key)) {
        op->lpVtbl->Release(op);
        s->skipped = s->count;
        return E_INVALIDARG;
    }
    DWORD flags =
        FOF_NOERRORUI | FOF_NOCONFIRMATION | FOF_NO_CONNECTED_ELEMENTS | FOFX_EARLYFAILURE;
    if (recycle)
        flags |= FOFX_RECYCLEONDELETE | FOF_WANTNUKEWARNING;
    hr = op->lpVtbl->SetOperationFlags(op, flags);
    if (SUCCEEDED(hr) && app)
        hr = op->lpVtbl->SetOwnerWindow(op, app);
    WCHAR path[CAP];
    for (U i = 0; i < s->count && SUCCEEDED(hr); i++) {
        IShellItem *item = NULL;
        wcscpy(path, s->text + s->target[i].path);
        if (!validPath(path, s->target + i, s->stale, recycle)) {
            hr = E_INVALIDARG;
            break;
        }
        hr = SHCreateItemFromParsingName(path, NULL, &IID_IShellItem, (void **)&item);
        if (SUCCEEDED(hr)) {
            hr = op->lpVtbl->DeleteItem(op, item, NULL);
            item->lpVtbl->Release(item);
        }
    }
    if (SUCCEEDED(hr)) {
        hr = op->lpVtbl->PerformOperations(op);
        BOOL aborted = TRUE;
        if (SUCCEEDED(hr) && (FAILED(op->lpVtbl->GetAnyOperationsAborted(op, &aborted)) || aborted))
            hr = HRESULT_FROM_WIN32(ERROR_CANCELLED);
    }
    op->lpVtbl->Release(op);
    for (U i = 0; i < s->count; i++) {
        if (GetFileAttributesW(s->text + s->target[i].path) == INVALID_FILE_ATTRIBUTES) {
            DWORD e = GetLastError();
            if (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND)
                continue;
        }
        s->skipped++;
    }
    return hr;
}
static DWORD WINAPI runBatch(void *ptr) {
    Selection *s = ptr;
    s->result = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    if (SUCCEEDED(s->result)) {
        s->result = deleteBatch(s);
        CoUninitialize();
    }
    PostMessageW(app, ACTION_DONE, 0, 0);
    return 0;
}
// Whether a name of this file, known to the scan, is not selected itself.
static int nameLeft(const Selection *s, U id) {
    for (U j = db.files[id]; j && j != id; j = db.files[j]) {
        U k = 0;
        while (k < s->count && s->ids[k] != j)
            k++;
        if (k == s->count)
            return 1;
    }
    return 0;
}
static int testPrompts, batchContent;
static void endAction(void);
static void startBatch(void);
// Ask once for the whole batch. Item 0 is "No"; it has the focus, and Esc and Enter both choose it.
static int confirmBatch(Selection *s) {
    static WCHAR path[CAP];
    WCHAR title[160], body[3600], size[40], n[40];
    int permanent = s->command == ERASE_ITEMS, off = 0;
    U shown = 0;
    Q outside = 0;
    s->frees = reclaim(s->ids, s->count, &s->stays);
    if (!samePlace(db.root, db.key)) {
        notice(L"This location has changed", L"The path now leads to another disk or folder than the one Luma scanned. Nothing was changed. "
               L"Scan it again, then try again.");
        return 0;
    }
    for (U i = 0; i < s->count; i++) {
        if (!validTarget(s->ids[i], path, !permanent)) {
            notice(L"Check the selection",
                   db.stale ? L"At least one item is no longer what this saved scan shows, or its path contains a link or is not "
                              L"supported. Nothing was changed. Wait for the refresh to finish, or press F5, then try again."
                            : L"At least one path has changed, contains a link or is not supported. The Recycle Bin "
                              L"needs a local fixed drive. Nothing was changed. Press F5 to refresh, then try again.");
            return 0;
        }
        if (i < 500 && linkedOutside(s->ids[i], path) && !nameLeft(s, s->ids[i]))
            outside += db.disk[s->ids[i]];
        if (shown < 6 && off < 3000) {
            if (PathCompactPathExW(body + off, path, 68, 0))
                off += (int)wcslen(body + off);
            body[off++] = '\n';
            shown++;
        }
    }
    if (!freeze(s)) {
        notice(L"Not enough memory", L"This selection is too large to delete at once. Nothing was changed. Select less and try again.");
        return 0;
    }
    body[off] = 0;
    s->frees -= min(s->frees, outside);
    s->stays += outside;
    bytes(s->frees, size);
    if (shown < s->count)
        swprintf(body + off, len(body) - off, L"and %ls more", countText(s->count - shown, n));
    else if (off)
        body[off - 1] = 0;
    countText(s->count, n);
    if (batchContent)
        swprintf(title, len(title), L"Recycle all %ls items inside this folder?", n);
    else
        swprintf(title, len(title), permanent ? L"Permanently delete %ls item%ls?" : L"Move %ls item%ls to the Recycle Bin?",
                 n, s->count == 1 ? L"" : L"s");
    openPopup(P_CONFIRM, (Box){0});
    lstrcpynW(pop.title, title, len(pop.title));
    lstrcpynW(pop.body, body, len(pop.body));
    WCHAR kept[260], left[40];
    if (s->stays) {
        bytes(s->stays, left);
        swprintf(kept, len(kept), s->frees ? L"%ls on disk. Another %ls stays in use, because the same files have other names (hard links)."
                                           : L"This frees no space.%.0ls %ls stays in use, because the same files have other names (hard links).",
                 size, left);
    } else
        swprintf(kept, len(kept), L"%ls on disk.", size);
    swprintf(pop.note, len(pop.note), L"%ls%ls %lsFolders include everything in them now, even items that are hidden, "
             L"filtered or new since the scan.%ls", kept,
             db.stale ? L" This list comes from a saved scan and may be out of date." : L"",
             batchContent ? L"The folder itself stays. Items hidden by a filter are included. " : L"",
             permanent ? L" This skips the Recycle Bin and cannot be undone." : L"");
    pop.danger = permanent;
    addItem(CMD_NO, 0, NULL, L"No, keep", NULL);
    swprintf(body, 60, permanent ? L"Delete permanently" : L"Yes, recycle");
    addItem(CMD_YES, 0, NULL, body, NULL)->danger = permanent;
    pop.cur = 0;
    announce(KEY(K_ITEM, 0));
    if (testing) {
        testPrompts++;
        return 0;
    }
    return 1;
}
static void endAction(void) {
    thaw(&batch);
    free(batch.ids);
    batch = (Selection){0};
    acting = 0;
}
static void performSelection(int command) {
    if (acting || busy || page || modal())
        return;
    U n = pickedCount;
    if (!n || view == V_TREES) // There, what is picked in the index is not on screen.
        return;
    if ((command == RECYCLE_ITEMS || command == ERASE_ITEMS || command == RECYCLE_CONTENTS) && rootPicked()) {
        say(L"The scan root is protected. Select items below it.");
        return;
    }
    if (rescan && (command == RECYCLE_ITEMS || command == ERASE_ITEMS || command == RECYCLE_CONTENTS)) {
        say(L"A new scan is about to start. Try again when it is done.");
        return;
    }
    if (view == V_CLEAN && (command == RECYCLE_ITEMS || command == ERASE_ITEMS || command == RECYCLE_CONTENTS || command == NATIVE_MENU)) {
        say(L"In Cleanup, tick items and choose Review.");
        return;
    }
    batch.ids = malloc(n * sizeof(U));
    if (!batch.ids) {
        say(L"Not enough memory for this selection.");
        return;
    }
    batch.command = command;
    batchContent = command == RECYCLE_CONTENTS;
    batch.count = pickedIds(batch.ids, n);
    if (batch.count != n) {
        endAction();
        return;
    }
    if (command == COPY_PATHS) {
        int ok = copyPaths(batch.ids, n);
        say(!ok ? L"The clipboard is busy. Try again." : n == 1 ? L"Path copied" : L"Paths copied");
        endAction();
        return;
    }
    if (command >= 400 && command != RECYCLE_CONTENTS) {
        U id = batch.ids[0];
        endAction();
        if (n == 1)
            oneAction(command, id);
        return;
    }
    if (command == RECYCLE_CONTENTS && (n != 1 || !(db.par[batch.ids[0]] & DIR) || !contentsOf(batch.ids[0]))) {
        say(L"This folder has no indexed contents.");
        endAction();
        return;
    }
    if (command == REVEAL_ITEMS) {
        if (FAILED(revealItems(batch.ids, n)))
            say(L"Explorer could not show every item. Press F5 to rescan.");
        endAction();
        return;
    }
    batch.count = reduceSelection(batch.ids, batch.count);
    if (batch.count && confirmBatch(&batch))
        return; // startBatch or endAction follows the answer.
    endAction();
}
static void startBatch(void) {
    if (!batch.count || acting)
        return;
    if (busy || rescan) {
        endAction();
        say(L"Luma is still working on the list. Nothing was changed. Try again.");
        return;
    }
    acting = 1;
    EnableWindow(app, FALSE);
    say(batch.command == ERASE_ITEMS ? L"Deleting..." : L"Moving to the Recycle Bin...");
    HANDLE thread = CreateThread(NULL, 0, runBatch, &batch, 0, NULL);
    if (thread)
        CloseHandle(thread);
    else {
        EnableWindow(app, TRUE);
        endAction();
        say(L"Could not start. Nothing was changed.");
    }
}
static void actionDone(void) {
    EnableWindow(app, TRUE);
    SetForegroundWindow(app);
    int failed = FAILED(batch.result) || batch.skipped;
    if (!batch.ids) { // A search result is independent of the browsing tree.
        endAction();
        if (failed)
            notice(L"Could not recycle this item", L"Windows did not move the search result to the Recycle Bin.");
        else
            say(L"Moved to the Recycle Bin");
        if (db.n)
            renewSoon();
        return;
    }
    WCHAR text_[400], size[40];
    bytes(batch.frees, size);
    if (failed)
        swprintf(text_, len(text_),
                 L"%u of %u selected paths are still there or could not be checked. Windows reported 0x%08X. "
                 L"Luma is refreshing to show what is left.",
                 batch.skipped, batch.count, (unsigned)batch.result);
    else if (!batch.frees && batch.stays)
        wcscpy(text_, batch.command == ERASE_ITEMS ? L"Deleted. No space is freed, the same files have other names."
                                                   : L"Moved to the Recycle Bin. No space is freed, the same files have other names.");
    else
        swprintf(text_, len(text_), batch.command == ERASE_ITEMS ? L"Deleted %ls permanently" : L"Moved %ls to the Recycle Bin", size);
    stopSaver(); // It reads the arrays that change now.
    if (rescan) { // A new scan has been waiting for this and shows what is left.
        endAction();
        if (failed)
            notice(L"Not everything was moved", text_);
        else
            say(text_);
        tryAdopt();
        return;
    }
    int refresh = failed || !pruneItems(batch.ids, batch.count);
    endAction();
    if (!refresh) {
        clearPicks();
        mapDirty = typesDirty = 1;
        while (bit(removed, mapRoot))
            mapRoot = parentId(mapRoot);
        say(text_);
        resetTrend();
        planChange();
        loseClean();
        request(0);
        afterRemoval();
        return;
    }
    renewSoon();
    if (failed)
        notice(L"Not everything was moved", text_);
}
// The right-click menu. pt is in client pixels, or -1,-1 for the keyboard.
static void selectionMenu(POINT pt) {
    if (busy || page || acting || !pickedCount || view == V_TREES)
        return;
    if (pt.x == -1 && pt.y == -1) {
        Zone *z = findZone(KEY(K_ROW, cursor));
        if (!z)
            return;
        pt = (POINT){(LONG)z->box.l + D(60), (LONG)z->box.b - D(4)};
    }
    U n = pickedCount, id = 0;
    pickedIds(&id, 1);
    int folder = (db.par[id] & DIR) != 0, off = rootPicked();
    WCHAR head[300], size[40];
    openPopup(P_MENU, (Box){(float)pt.x, (float)pt.y - F(4), (float)pt.x, (float)pt.y - F(4)});
    bytes(pickedBytes, size);
    if (n == 1) {
        WCHAR name[200];
        displayName(id, name, len(name));
        if (ownerOf(&db, id) != id)
            wcscpy(size, L"shares its space");
        swprintf(head, len(head), L"%ls,  %ls", name, size);
    } else
        swprintf(head, len(head), L"%u selected,  %ls", n, size);
    addHead(head);
    if (n == 1) {
        if (folder && tree && hasKids(id))
            addItem(TOGGLE_NODE, 0, expanded(id) ? L"\xe70e" : L"\xe70d", expanded(id) ? L"Collapse" : L"Expand", L"Enter");
        if (!tree)
            addItem(EXPLORE_TREE, 0, L"\xe8b7", L"Show in folder tree", NULL);
        addItem(OPEN_FOLDER, 0, L"\xe838", folder ? L"Open folder" : L"Open containing folder", NULL);
    }
    addItem(REVEAL_ITEMS, 0, L"\xe8a7", L"Select in Explorer", L"Ctrl+E");
    addItem(COPY_PATHS, 0, L"\xe8c8", n > 1 ? L"Copy paths" : L"Copy path", L"Ctrl+C");
    if (n == 1) {
        if (!folder && db.files[id])
            addItem(NEXT_NAME, 0, L"\xe71b", L"Go to its next name", L"Hard link");
        addItem(PROPS, 0, L"\xe946", L"Properties", L"Alt+Enter");
        addLine();
        addItem(PS_HERE, 0, L"\xe756", L"PowerShell here", NULL);
        addItem(COMMAND_HERE, 0, L"\xe756", L"Command Prompt here", NULL);
        if (folder)
            addItem(SCAN_HERE, 0, L"\xe721", L"Scan only this folder", NULL);
        if (view != V_CLEAN)
            addItem(NATIVE_MENU, 0, L"\xe712", L"Windows Explorer menu...", NULL);
    }
    if (cleanNow() && !off) {
        U can = 0, had = 0;
        for (U i = 0; i < clean.n; i++)
            if (isPicked(clean.find[i].id) && removable(clean.find + i))
                can++, had += clean.find[i].ticked;
        addLine();
        if (can)
            addItem(had == can ? CMD_UNTICK_THESE : CMD_TICK_THESE, 0, L"\xe74c", had == can ? L"Remove from cleanup" : L"Add to cleanup", view == V_CLEAN ? L"Space" : NULL);
        else if (aroundPick() >= 0) {
            const Find *f = clean.find + aroundPick();
            WCHAR name[60], line[90];
            displayName(f->id, name, len(name));
            swprintf(line, len(line), f->ticked ? L"Remove %ls from cleanup" : L"Add %ls to cleanup", name);
            addItem(f->ticked ? CMD_UNTICK_THESE : CMD_TICK_THESE, 0, L"\xe74c", line, NULL);
        } else if (n == 1)
            addItem(CMD_WHY_NOT, 0, L"\xe946", L"Why is this not in Cleanup?", NULL);
    }
    if (view == V_CLEAN) // Only the review removes anything here.
        return;
    addLine();
    if (folder && n == 1 && hasKids(id))
        addItem(RECYCLE_CONTENTS, 0, L"\xe74d", L"Recycle what is inside...", NULL)->off = off;
    addItem(RECYCLE_ITEMS, 0, L"\xe74d", L"Move to Recycle Bin...", L"Del")->off = off;
    addLine();
    Item *last = addItem(ERASE_ITEMS, 0, L"\xe711", L"Delete permanently...", L"Shift+Del");
    last->off = off;
    last->danger = 1;
}
