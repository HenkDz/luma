// Use the current selection for both the tree and flat search results.
enum {
    COPY_PATHS = 400,
    EXPLORE_TREE,
    OPEN_FOLDER,
    PROPS,
    COMMAND_HERE,
    PS_HERE,
    NATIVE_MENU,
    RECYCLE_CONTENTS,
    TOGGLE_NODE,
    SCAN_HERE,
    NEXT_NAME
};
static IContextMenu2 *menu2;
static IContextMenu3 *menu3;
static int copyPaths(U *ids, U n) {
    WCHAR path[CAP];
    size_t total = 1;
    for (U i = 0; i < n; i++) {
        if (!full(ids[i], path))
            return 0;
        total += wcslen(path) + 2;
    }
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, total * sizeof(WCHAR));
    if (!mem)
        return 0;
    WCHAR *p = GlobalLock(mem);
    if (!p) {
        GlobalFree(mem);
        return 0;
    }
    for (U i = 0; i < n; i++) {
        if (i) {
            *p++ = '\r';
            *p++ = '\n';
        }
        full(ids[i], path);
        size_t size = wcslen(path);
        memcpy(p, path, size * sizeof(WCHAR));
        p += size;
    }
    *p = 0;
    GlobalUnlock(mem);
    if (OpenClipboard(app)) {
        if (EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, mem))
            mem = NULL;
        CloseClipboard();
    }
    if (mem)
        GlobalFree(mem);
    return !mem;
}
static HRESULT windowsMenu(WCHAR *path) {
    PIDLIST_ABSOLUTE pid = ILCreateFromPathW(path);
    if (!pid)
        return E_FAIL;
    IShellFolder *parent = NULL;
    PCUITEMID_CHILD child = NULL;
    IContextMenu *ctx = NULL;
    HRESULT hr = SHBindToParent(pid, &IID_IShellFolder, (void **)&parent, &child);
    if (SUCCEEDED(hr)) {
        hr = parent->lpVtbl->GetUIObjectOf(parent, app, 1, &child, &IID_IContextMenu, NULL,
                                           (void **)&ctx);
        parent->lpVtbl->Release(parent);
    }
    if (SUCCEEDED(hr)) {
        HMENU menu = CreatePopupMenu();
        hr = ctx->lpVtbl->QueryContextMenu(ctx, menu, 0, 1, 0x6fff, CMF_NORMAL);
        if (SUCCEEDED(hr)) {
            if (FAILED(ctx->lpVtbl->QueryInterface(ctx, &IID_IContextMenu3, (void **)&menu3)))
                ctx->lpVtbl->QueryInterface(ctx, &IID_IContextMenu2, (void **)&menu2);
            POINT pt;
            GetCursorPos(&pt);
            UINT cmd =
                TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, app, NULL);
            if (menu3) {
                menu3->lpVtbl->Release(menu3);
                menu3 = NULL;
            }
            if (menu2) {
                menu2->lpVtbl->Release(menu2);
                menu2 = NULL;
            }
            if (cmd) {
                CMINVOKECOMMANDINFO info = {.cbSize = sizeof(info),
                                            .hwnd = app,
                                            .lpVerb = MAKEINTRESOURCEA(cmd - 1),
                                            .nShow = SW_SHOWNORMAL};
                hr = ctx->lpVtbl->InvokeCommand(ctx, &info);
            }
        }
        DestroyMenu(menu);
        ctx->lpVtbl->Release(ctx);
    }
    ILFree(pid);
    return hr;
}
static void oneAction(int cmd, U id) {
    WCHAR path[CAP];
    if (!full(id, path))
        return;
    if (cmd == NEXT_NAME) { // Another path to the same file.
        if ((db.par[id] & DIR) || !db.files[id])
            return;
        id = db.files[id];
        cmd = EXPLORE_TREE;
    }
    if (cmd == EXPLORE_TREE) {
        if (!opened)
            return;
        focusId = id;
        reveal((db.par[id] & DIR) ? id : parentId(id));
        clearPicks();
        SetWindowTextW(edit, L"");
        setView(V_TREE);
        focusResults();
        return;
    }
    if (cmd == TOGGLE_NODE) {
        toggleFolder(id);
        return;
    }
    if (cmd == SCAN_HERE) {
        startAt(path);
        return;
    }
    acting = 1;
    int ok = 0;
    if (cmd == NATIVE_MENU)
        ok = SUCCEEDED(windowsMenu(path));
    else if (cmd == PROPS) {
        SHELLEXECUTEINFOW info = {.cbSize = sizeof(info),
                                  .fMask = SEE_MASK_INVOKEIDLIST,
                                  .hwnd = app,
                                  .lpVerb = L"properties",
                                  .lpFile = path,
                                  .nShow = SW_SHOWNORMAL};
        ok = ShellExecuteExW(&info);
    } else {
        if (!(db.par[id] & DIR) && !full(parentId(id), path)) {
            acting = 0;
            return;
        }
        if (cmd == OPEN_FOLDER) {
            if (PathIsDirectoryW(path))
                ok = (INT_PTR)ShellExecuteW(app, L"explore", path, NULL, NULL, SW_SHOWNORMAL) > 32;
        } else {
            WCHAR exe[MAX_PATH];
            UINT size = GetSystemDirectoryW(exe, MAX_PATH);
            if (size && size < MAX_PATH - 50) {
                wcscat(exe, cmd == PS_HERE ? L"\\WindowsPowerShell\\v1.0\\powershell.exe"
                                           : L"\\cmd.exe");
                STARTUPINFOW si = {.cb = sizeof(si)};
                PROCESS_INFORMATION pi = {0};
                WCHAR line[400];
                swprintf(line, len(line), L"\"%ls\" %ls", exe,
                         cmd == PS_HERE ? L"-NoProfile -NoExit" : L"/d");
                ok = CreateProcessW(exe, line, NULL, NULL, FALSE, CREATE_NEW_CONSOLE, NULL, path,
                                    &si, &pi);
                if (ok) {
                    CloseHandle(pi.hProcess);
                    CloseHandle(pi.hThread);
                }
            }
        }
    }
    acting = 0;
    if (!ok)
        say(L"Windows could not open this item. Press F5 to refresh.");
    else if (cmd == NATIVE_MENU)
        say(L"Press F5 to refresh after changes made in Windows.");
}
static int contentsOf(U id) {
    U n = 0;
    CHILDREN(id, k, j) if (!bit(removed, j)) n++;
    if (!n)
        return 0;
    U *ids = malloc(n * sizeof(U));
    if (!ids)
        return 0;
    n = 0;
    CHILDREN(id, k, j) if (!bit(removed, j)) ids[n++] = j;
    free(batch.ids);
    batch.ids = ids;
    batch.count = n;
    batch.command = RECYCLE_ITEMS;
    return 1;
}
static int rootPicked(void) { return isPicked(0); }
