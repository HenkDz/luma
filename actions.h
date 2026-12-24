// File actions only operate on a snapshot of the completed results.
enum { REVEAL_ITEMS = 301, RECYCLE_ITEMS, ERASE_ITEMS, ACTION_DONE = WM_APP + 12 };
static int acting;
static U testGroups, testItems;
typedef struct {
    U *ids, count, skipped;
    int command;
    HRESULT result;
} Selection;
static Selection batch;
static int rootPicked(void);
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
// Avoid shell path normalization, root deletion, and traversal through replaced junctions.
static int validTarget(U id, WCHAR *path, int recycle) {
    if (!id || id >= db.n || !full(id, path) || !iswalpha(path[0]) || path[1] != ':' ||
        path[2] != '\\')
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
        if (!save)
            return !!(attr & FILE_ATTRIBUTE_DIRECTORY) == !!(db.par[id] & DIR);
    }
}
static HRESULT deleteBatch(Selection *s) {
    IFileOperation *op = NULL;
    HRESULT hr = CoCreateInstance(&CLSID_FileOperation, NULL, CLSCTX_INPROC_SERVER,
                                  &IID_IFileOperation, (void **)&op);
    if (FAILED(hr))
        return hr;
    int recycle = s->command == RECYCLE_ITEMS;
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
        if (!validTarget(s->ids[i], path, recycle)) {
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
        if (full(s->ids[i], path) && GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) {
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
static int testPrompts, batchContent;
static void endAction(void);
static void startBatch(void);
// Ask once for the whole batch. Item 0 is "No"; it has the focus, and Esc and Enter both choose it.
static int confirmBatch(Selection *s) {
    static WCHAR path[CAP];
    WCHAR title[160], body[3600], size[40], n[40];
    int permanent = s->command == ERASE_ITEMS, off = 0;
    U shown = 0;
    Q total = 0;
    for (U i = 0; i < s->count; i++) {
        if (!validTarget(s->ids[i], path, !permanent)) {
            notice(L"Check the selection",
                   L"At least one path has changed, contains a link or is not supported. The Recycle Bin "
                   L"needs a local fixed drive. Nothing was changed. Press F5 to rescan, then try again.");
            return 0;
        }
        total += metric()[s->ids[i]];
        if (shown < 6 && off < 3000) {
            if (PathCompactPathExW(body + off, path, 68, 0))
                off += (int)wcslen(body + off);
            body[off++] = '\n';
            shown++;
        }
    }
    body[off] = 0;
    bytes(total, size);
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
    swprintf(pop.note, len(pop.note), L"%ls. %lsFolders include everything in them now, even items that are hidden, "
             L"filtered or new since the scan.%ls", size,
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
    free(batch.ids);
    batch = (Selection){0};
    acting = 0;
}
static void performSelection(int command) {
    if (acting || busy || page || modal())
        return;
    U n = pickedCount;
    if (!n)
        return;
    if ((command == RECYCLE_ITEMS || command == ERASE_ITEMS || command == RECYCLE_CONTENTS) && rootPicked()) {
        say(L"The scan root is protected. Select items below it.");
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
    WCHAR text_[400], size[40];
    Q total = 0;
    for (U i = 0; i < batch.count; i++)
        total += metric()[batch.ids[i]];
    bytes(total, size);
    if (failed)
        swprintf(text_, len(text_),
                 L"%u of %u selected paths are still there or could not be checked. Windows reported 0x%08X. "
                 L"Luma is scanning again to show what is left.",
                 batch.skipped, batch.count, (unsigned)batch.result);
    else
        swprintf(text_, len(text_), batch.command == ERASE_ITEMS ? L"Deleted %ls permanently" : L"Moved %ls to the Recycle Bin", size);
    int refresh = failed || !pruneItems(batch.ids, batch.count);
    endAction();
    if (!refresh) {
        clearPicks();
        mapDirty = typesDirty = 1;
        while (bit(removed, mapRoot))
            mapRoot = parentId(mapRoot);
        say(text_);
        request(0);
        return;
    }
    wcscpy(nextPath, db.root);
    request(1);
    if (failed)
        notice(L"Not everything was moved", text_);
}
// The right-click menu. pt is in client pixels, or -1,-1 for the keyboard.
static void selectionMenu(POINT pt) {
    if (busy || page || acting || !pickedCount)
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
        addItem(PROPS, 0, L"\xe946", L"Properties", L"Alt+Enter");
        addLine();
        addItem(PS_HERE, 0, L"\xe756", L"PowerShell here", NULL);
        addItem(COMMAND_HERE, 0, L"\xe756", L"Command Prompt here", NULL);
        if (folder)
            addItem(SCAN_HERE, 0, L"\xe721", L"Scan only this folder", NULL);
        addItem(NATIVE_MENU, 0, L"\xe712", L"Windows Explorer menu...", NULL);
    }
    addLine();
    if (folder && n == 1 && hasKids(id))
        addItem(RECYCLE_CONTENTS, 0, L"\xe74d", L"Recycle what is inside...", NULL)->off = off;
    addItem(RECYCLE_ITEMS, 0, L"\xe74d", L"Move to Recycle Bin...", L"Del")->off = off;
    addLine();
    Item *last = addItem(ERASE_ITEMS, 0, L"\xe711", L"Delete permanently...", L"Shift+Del");
    last->off = off;
    last->danger = 1;
}
