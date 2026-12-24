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
static int confirmBatch(Selection *s) {
    WCHAR preview[4096], path[CAP];
    int permanent = s->command == ERASE_ITEMS;
    int off = swprintf(preview, len(preview), L"%ls %u selected item%ls%ls?\n\n",
                       permanent ? L"Permanently delete" : L"Move", s->count,
                       s->count == 1 ? L"" : L"s", permanent ? L"" : L" to the Recycle Bin");
    if (s->command == RECYCLE_ITEMS && s->count && batchContent)
        off = swprintf(preview, len(preview),
                       L"Recycle all %u indexed children, including filtered items? The selected "
                       L"folder itself will stay.\n\n",
                       s->count);
    U shown = 0;
    for (U i = 0; i < s->count; i++) {
        if (!validTarget(s->ids[i], path, !permanent)) {
            MessageBoxW(app,
                        L"One or more paths changed, contain a link or are unsupported. Recycle "
                        L"Bin requires a local fixed drive. No items were submitted.",
                        L"Check selection", MB_OK | MB_ICONWARNING);
            return 0;
        }
        if (shown < 8 && off < 3000) {
            PathCompactPathExW(preview + off, path, 95, 0);
            off += wcslen(preview + off);
            preview[off++] = '\n';
            shown++;
        }
    }
    if (shown < s->count)
        off += swprintf(preview + off, len(preview) - off, L"... and %u more\n", s->count - shown);
    swprintf(preview + off, len(preview) - off,
             L"\nFolders include ALL contents, even hidden or filtered items. Nested selections "
             L"are counted once.%ls",
             permanent ? L"\n\nThis bypasses the Recycle Bin and cannot be undone." : L"");
    if (testing) {
        testPrompts++;
        return 0;
    }
    return MessageBoxW(app, preview, permanent ? L"Delete permanently?" : L"Move to Recycle Bin?",
                       MB_YESNO | MB_DEFBUTTON2 | MB_ICONWARNING) == IDYES;
}
static void endAction(void) {
    free(batch.ids);
    batch = (Selection){0};
    acting = 0;
}
static void performSelection(int command) {
    if (acting || busy || page)
        return;
    U n = ListView_GetSelectedCount(list);
    if (!n)
        return;
    if ((command == RECYCLE_ITEMS || command == ERASE_ITEMS || command == RECYCLE_CONTENTS) &&
        rootSelected()) {
        SetWindowTextW(status, L"The scan root is protected. Select items below it.");
        return;
    }
    batch.ids = malloc(n * sizeof(U));
    if (!batch.ids) {
        SetWindowTextW(status, L"Unable to allocate selection.");
        return;
    }
    acting = 1;
    batch.command = command;
    batchContent = command == RECYCLE_CONTENTS;
    for (int i = -1; (i = ListView_GetNextItem(list, i, LVNI_SELECTED)) >= 0 && batch.count < n;)
        if ((U)i < db.hits)
            batch.ids[batch.count++] = db.ids[i];
    if (batch.count != n) {
        endAction();
        return;
    }
    if (command == COPY_PATHS) {
        SetWindowTextW(status, copyPaths(batch.ids, n) ? L"Selected paths copied."
                                                       : L"Unable to copy paths.");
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
    if (command == RECYCLE_CONTENTS &&
        (n != 1 || !(db.par[batch.ids[0]] & DIR) || !contentsOf(batch.ids[0]))) {
        SetWindowTextW(status, L"No indexed contents available.");
        endAction();
        return;
    }
    if (command == REVEAL_ITEMS) {
        if (FAILED(revealItems(batch.ids, n)))
            SetWindowTextW(status, L"Explorer could not show every item.");
        endAction();
        return;
    }
    batch.count = reduceSelection(batch.ids, batch.count);
    if (!batch.count || !confirmBatch(&batch) || testing) {
        endAction();
        return;
    }
    EnableWindow(app, FALSE);
    SetWindowTextW(status, L"Processing selection in Windows...");
    HANDLE thread = CreateThread(NULL, 0, runBatch, &batch, 0, NULL);
    if (thread)
        CloseHandle(thread);
    else {
        EnableWindow(app, TRUE);
        endAction();
        SetWindowTextW(status, L"Could not start deletion.");
    }
}
static void actionDone(void) {
    EnableWindow(app, TRUE);
    if (FAILED(batch.result) || batch.skipped) {
        WCHAR text[350];
        swprintf(text, len(text),
                 L"%u of %u selected paths remain or could not be verified.\nWindows reported "
                 L"0x%08X. The scan will refresh.",
                 batch.skipped, batch.count, (unsigned)batch.result);
        MessageBoxW(app, text, L"Operation incomplete", MB_OK | MB_ICONWARNING);
    }
    int refresh = FAILED(batch.result) || batch.skipped || !pruneItems(batch.ids, batch.count);
    endAction();
    if (!refresh) {
        typesDirty = 1;
        request(0);
        return;
    }
    wcscpy(nextPath, db.root);
    SetWindowTextW(pathBox, nextPath);
    request(1);
}
static void selectionMenu(POINT pt) {
    if (busy || page || acting)
        return;
    if (pt.x == -1 && pt.y == -1) {
        int row = ListView_GetNextItem(list, -1, LVNI_FOCUSED);
        RECT r;
        if (row < 0 || !ListView_GetItemRect(list, row, &r, LVIR_BOUNDS))
            return;
        pt = (POINT){r.left + D(65), r.bottom};
        ClientToScreen(list, &pt);
    } else {
        LVHITTESTINFO hit = {.pt = pt};
        ScreenToClient(list, &hit.pt);
        int row = ListView_SubItemHitTest(list, &hit);
        if (row < 0 || (U)row >= db.hits)
            return;
        if (!ListView_GetItemState(list, row, LVIS_SELECTED)) {
            ListView_SetItemState(list, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
            ListView_SetItemState(list, row, LVIS_SELECTED | LVIS_FOCUSED,
                                  LVIS_SELECTED | LVIS_FOCUSED);
        }
    }
    U n = ListView_GetSelectedCount(list);
    if (!n)
        return;
    HMENU menu = CreatePopupMenu();
    WCHAR title[80];
    swprintf(title, len(title), L"%u selected", n);
    AppendMenuW(menu, MF_GRAYED, 0, title);
    U row = ListView_GetNextItem(list, -1, LVNI_SELECTED);
    if (row >= db.hits) {
        DestroyMenu(menu);
        return;
    }
    U id = db.ids[row];
    int folder = (db.par[id] & DIR) != 0;
    if (n == 1) {
        if (tree && folder && hasKids(id))
            AppendMenuW(menu, MF_STRING, TOGGLE_NODE,
                        expanded(id) ? L"Collapse\tEnter" : L"Expand\tEnter");
        if (!tree)
            AppendMenuW(menu, MF_STRING, EXPLORE_TREE, L"Show in folder tree");
        AppendMenuW(menu, MF_STRING, OPEN_FOLDER,
                    folder ? L"Open folder" : L"Open containing folder");
    }
    AppendMenuW(menu, MF_STRING, REVEAL_ITEMS, L"Select in Explorer\tCtrl+E");
    AppendMenuW(menu, MF_STRING, COPY_PATHS, n > 1 ? L"Copy paths\tCtrl+C" : L"Copy path\tCtrl+C");
    if (n == 1) {
        AppendMenuW(menu, MF_STRING, PROPS, L"Properties\tAlt+Enter");
        AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
        AppendMenuW(menu, MF_STRING, PS_HERE, L"PowerShell here");
        AppendMenuW(menu, MF_STRING, COMMAND_HERE, L"Command Prompt here");
        if (folder)
            AppendMenuW(menu, MF_STRING, SCAN_HERE, L"Scan this folder as root");
        AppendMenuW(menu, MF_STRING, NATIVE_MENU, L"Windows Explorer menu...");
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    UINT style = rootSelected() ? MF_GRAYED : MF_STRING;
    if (folder && n == 1 && hasKids(id))
        AppendMenuW(menu, style, RECYCLE_CONTENTS, L"Recycle indexed contents...");
    AppendMenuW(menu, style, RECYCLE_ITEMS, L"Move to Recycle Bin\tDel");
    AppendMenuW(menu, style, ERASE_ITEMS, L"Delete permanently...\tShift+Del");
    acting = 1;
    int command =
        testing ? GetMenuItemID(menu, GetMenuItemCount(menu) - 1)
                : TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, app, NULL);
    acting = 0;
    DestroyMenu(menu);
    if (command)
        performSelection(command);
}
static LRESULT CALLBACK listProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR key, DWORD_PTR data) {
    if (!page && !busy) {
        if (m == WM_RBUTTONDOWN) {
            SetFocus(h);
            return 0;
        }
        if (m == WM_RBUTTONUP) {
            POINT pt = {(short)LOWORD(l), (short)HIWORD(l)};
            ClientToScreen(h, &pt);
            selectionMenu(pt);
            return 0;
        }
        if (m == WM_CONTEXTMENU) {
            selectionMenu((POINT){(short)LOWORD(l), (short)HIWORD(l)});
            return 0;
        }
    }
    return DefSubclassProc(h, m, w, l);
}
