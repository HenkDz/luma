// Search overlays the current page. Browsing selection, map, and scroll stay with that page.
enum { FIND_ALL, FIND_FILES, FIND_FOLDERS, FIND_AUDIO, FIND_ARCHIVE, FIND_DOCS, FIND_APPS,
       FIND_IMAGES, FIND_VIDEO, FIND_CODE, FIND_DATA, FIND_OTHER, FIND_SHARED };
static const WCHAR *const findTypes[] = {
    L"Everything", L"Files", L"Folders", L"Audio", L"Compressed", L"Documents", L"Programs",
    L"Pictures", L"Videos", L"Code", L"Data", L"Other", L"Hard links"
};
static const WCHAR *const findTypeTokens[] = {
    L"", L"type:file", L"type:dir", L"kind:audio", L"kind:archive", L"kind:document", L"kind:app",
    L"kind:image", L"kind:video", L"kind:code", L"kind:data", L"kind:other", L"type:shared"
};
static const int findTypeMarks[] = {
    FILE_MARK_UNKNOWN, FILE_MARK_UNKNOWN, FILE_MARK_FOLDER, FILE_MARK_AUDIO, FILE_MARK_ARCHIVE, FILE_MARK_DOC,
    FILE_MARK_PROGRAM, FILE_MARK_PICTURE, FILE_MARK_VIDEO, FILE_MARK_CODE, FILE_MARK_DATA, FILE_MARK_UNKNOWN, FILE_MARK_LINK
};
static int findType, findActive, findAt, findTop, findFit, findWorking;
static UINT_PTR findRefreshTimer;
static WCHAR findText[1024], findReveal[CAP];
static FindPage *findResults;
static FindAnchor findAnchor;
static WCHAR said[300];
static double saidAt;
static void say(const WCHAR *s);
static void setView(int to);
static void findRefreshAfter(UINT delay) {
    if (!findRefreshTimer)
        findRefreshTimer = SetTimer(app, 13, delay, NULL);
}
static void findQuickOrder(int order, int ascending) {
    findOrder = order == BY_DATE ? 4 : 3;
    findReverse = !ascending;
}
static void findQueue(int resetPosition) {
    if (resetPosition) {
        findTop = findAt = 0;
        findAnchor.pageDirection = 0;
        freeFindPage(findResults);
        findResults = NULL;
    }
    if (!findActive) {
        InterlockedIncrement(&findSerial);
        findWorking = 0;
        return;
    }
    findStart();
    if (!findWake || !findReader)
        return;
    if (!findWriter
#ifdef LUMA_TEST
        && !findTestFrozen
#endif
    )
        return;
    AcquireSRWLockExclusive(&findGate);
    findJob.serial = InterlockedIncrement(&findSerial);
#ifdef LUMA_TEST
    findJob.submitted = now();
#endif
    findJob.drive = findDrive;
    findJob.order = findOrder;
    findJob.reverse = findReverse;
    findJob.anchor = findAnchor;
    swprintf(findJob.query, len(findJob.query), L"%ls %ls", findText, findTypeTokens[findType]);
    ReleaseSRWLockExclusive(&findGate);
    findWorking = 1;
    SetEvent(findWake);
}
static void findEdit(void) {
    int was = findActive;
    GetWindowTextW(edit, findText, len(findText));
    const WCHAR *s = findText;
    while (*s && iswspace(*s))
        s++;
    findActive = *s || findType != FIND_ALL;
    findNeedles(findText);
    findQueue(1);
    if (was != findActive)
        layout();
    redraw();
}
static void findPage(int direction) {
    if (!findResults || !findResults->count || findWorking)
        return;
    if (direction > 0 ? !findResults->more : !findResults->back)
        return;
    FindRow *row = findResults->row + (direction > 0 ? findResults->count - 1 : 0);
    lstrcpynW(findAnchor.name, row->name, len(findAnchor.name));
    lstrcpynW(findAnchor.folder, row->folder, len(findAnchor.folder));
    findAnchor.size = row->size;
    findAnchor.changed = row->changed;
    findAnchor.rank = row->rank;
    findAnchor.pageDirection = direction;
    findAt = findTop = 0;
    findQueue(0);
    redraw();
}
static void findDone(FindPage *p) {
    if (!findActive || findSerial != p->serial) {
        freeFindPage(p);
        return;
    }
    if (modal()) {
        freeFindPage(p);
        findWorking = 0;
        findRefreshAfter(500);
        return;
    }
#ifdef LUMA_TEST
    if (findTestQueryTimes)
        fprintf(stderr, "query %ld handoff %.2f total %.2f\n", p->serial, now() - p->finished, now() - p->submitted);
#endif
    if (findResults && findAt < findResults->count)
        for (int i = 0; i < p->count; i++) {
            const FindRow *old = findResults->row + findAt;
            if (!wcscmp(old->name, p->row[i].name) && !wcscmp(old->folder, p->row[i].folder)) {
                findAt = i;
                break;
            }
        }
    freeFindPage(findResults);
    findResults = p;
    findWorking = 0;
    findAt = min(findAt, max(0, p->count - 1));
    findTop = min(findTop, max(0, p->count - findFit));
    redraw();
}
static void findQuit(void) {
    if (!findWake)
        return;
    InterlockedExchange(&findClosing, 1);
    SetEvent(findWake);
    HANDLE threads[] = {findReader, findWriter, findPacker};
    for (int i = 0; i < len(threads); i++)
        if (threads[i]) {
            WaitForSingleObject(threads[i], INFINITE);
            CloseHandle(threads[i]);
        }
    CloseHandle(findWake);
    freeFindPage(findResults);
    MSG m;
    while (PeekMessageW(&m, app, FIND_DONE, FIND_DONE, PM_REMOVE))
        freeFindPage((FindPage *)m.lParam);
}
static const WCHAR *findStateText(int state) {
    switch (state) {
    case FIND_QUEUED: return L"Indexing";
    case FIND_BUILDING: return L"Indexing files";
    case FIND_SAVED: return L"Checking changes";
    case FIND_READY: return L"Ready";
    case FIND_PARTIAL: return L"Some items skipped";
    case FIND_OBSERVING: return L"Using shared cache";
    case FIND_RETRYING: return L"Using saved results, retrying";
    default: return L"Could not read";
    }
}
static void findTypeMenu(Box anchor) {
    openPopup(P_FILTER, anchor);
    for (int i = 0; i < len(findTypes); i++)
        addItem(CMD_FIND_TYPE_SET, i, fileMarks[findTypeMarks[i]].glyph, findTypes[i], NULL)->check = findType == i;
}
static void findScopeMenu(Box anchor) {
    openPopup(P_FILTER, anchor);
    addItem(CMD_FIND_SCOPE_SET, 0, NULL, L"All local drives", NULL)->check = findDrive < 0;
    DWORD attached = GetLogicalDrives();
    for (int i = 0; i < 26; i++)
        if (attached & (1u << i)) {
            WCHAR label[48], root[] = {'A' + i, ':', '\\', 0};
            UINT type_ = GetDriveTypeW(root);
            if (type_ != DRIVE_FIXED && type_ != DRIVE_REMOVABLE)
                continue;
            swprintf(label, len(label), L"%c:  %ls", 'A' + i,
                     type_ == DRIVE_REMOVABLE ? L"Removable, excluded" :
                     nativeListing[i] && findSearchable[i] ? L"Relisting files" :
                     findRepair[i] && findState[i] != FIND_ERROR && findState[i] != FIND_RETRYING ?
                         L"Recovering missed changes" : findStateText(findState[i]));
            if (findState[i] == FIND_BUILDING && findEntryCount[i] > 0) {
                WCHAR total[40];
                swprintf(label, len(label), L"%c: %ls entries listed", 'A' + i, countText((U)findEntryCount[i], total));
            } else if (!findRepair[i] && findState[i] == FIND_PARTIAL && findUnread[i] > 0)
                swprintf(label, len(label), L"%c:  %ld folders unreadable", 'A' + i, findUnread[i]);
            else if (findState[i] == FIND_READY && findUncertain[i])
                swprintf(label, len(label), L"%c:  Saved details may be old", 'A' + i);
            Item *it = addItem(CMD_FIND_SCOPE_SET, i + 1, NULL, label, NULL);
            it->off = type_ != DRIVE_FIXED;
            it->check = findDrive == i;
        }
    addLine();
    addItem(CMD_FIND_RECHECK, 0, L"\xe72c", L"Recheck files", L"F5");
    addHead(L"Windows can block some folders");
    addHead(L"Links and placeholders are skipped");
    addHead(L"Recheck if saved results miss changes");
}
static void findRecheckNow(void) {
    findStart();
    InterlockedOr(&findRecheck, findDrive < 0 ? findMask : 1u << findDrive);
    say(L"Recheck requested. You can keep using the saved results.");
}
static void findSetType(int to) {
    findType = to;
    findEdit();
    SetFocus(edit);
}
static void findSelect(int row) {
    if (!findResults || !findResults->count)
        return;
    findAt = max(0, min(row, findResults->count - 1));
    findTop = max(0, max(findAt - max(1, findFit) + 1, min(findAt, findTop)));
    focusKey = KEY(K_LIST, 8);
    SetFocus(app);
    announce(KEY(K_FIND_ROW, findAt));
    redraw();
}
static int findCopy(const WCHAR *path) {
    size_t size = (wcslen(path) + 1) * sizeof(WCHAR);
    HGLOBAL data = GlobalAlloc(GMEM_MOVEABLE, size);
    if (!data)
        return 0;
    void *dst = GlobalLock(data);
    if (dst) {
        memcpy(dst, path, size);
        GlobalUnlock(data);
    }
    int ok = 0;
    if (dst && OpenClipboard(app)) {
        ok = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, data);
        CloseClipboard();
    }
    if (!ok)
        GlobalFree(data);
    return ok;
}
static void findRecycle(const WCHAR *path, const FindRow *row) {
    if (acting || modal())
        return;
    Target t = {4, row->size, row->changed, row->dir};
    WCHAR root[] = {path[0], ':', '\\', 0};
    Q key = identify(root);
    if (!key || !validPath((WCHAR *)path, &t, 1, 1)) {
        notice(L"Check the search result", L"The path changed or contains a link. Refresh the results and try again.");
        return;
    }
    batch.text = malloc((wcslen(path) + 5) * sizeof(WCHAR));
    batch.target = malloc(sizeof t);
    if (!batch.text || !batch.target) {
        endAction();
        return;
    }
    wmemcpy(batch.text, root, 4);
    wcscpy(batch.text + 4, path);
    batch.target[0] = t;
    batch.count = 1;
    batch.command = RECYCLE_ITEMS;
    batch.key = key;
    batch.stale = 1;
    openPopup(P_CONFIRM, (Box){0});
    wcscpy(pop.title, L"Move this item to the Recycle Bin?");
    lstrcpynW(pop.body, path, len(pop.body));
    wcscpy(pop.note, L"Folders include everything in them now, even items that are hidden, filtered or new.");
    addItem(CMD_NO, 0, NULL, L"No, keep", NULL);
    addItem(CMD_YES, 0, NULL, L"Yes, recycle", NULL);
    pop.cur = 0;
    announce(KEY(K_ITEM, 0));
}
static void findAction(int cmd) {
    if (!findResults || findAt >= findResults->count || acting)
        return;
    FindRow *row = findResults->row + findAt;
    WCHAR path[CAP];
    if (!findJoinPath(path, row->folder, row->name))
        return;
    if (cmd == CMD_FIND_COPY) {
        say(findCopy(path) ? L"Path copied" : L"The clipboard is busy. Try again.");
    } else if (cmd == CMD_FIND_RECYCLE)
        findRecycle(path, row);
    else if (cmd == CMD_FIND_TREE) {
        if (busy) {
            say(L"Luma is opening another location. Try again once it is ready.");
            return;
        }
        WCHAR folder[CAP];
        wcscpy(folder, row->folder);
        U id = idBelow(path, db.root);
        findType = FIND_ALL;
        setQuery(L"");
        setView(V_TREE);
        if (id != ALL)
            jumpTo(id);
        else {
            wcscpy(findReveal, path);
            startAt(folder);
        }
    } else if (cmd == CMD_FIND_EXPLORER) {
        PIDLIST_ABSOLUTE item = ILCreateFromPathW(path);
        PIDLIST_ABSOLUTE parent = item ? ILClone(item) : NULL;
        PCUITEMID_CHILD child = item ? ILFindLastID(item) : NULL;
        if (!parent || !ILRemoveLastID(parent) || FAILED(SHOpenFolderAndSelectItems(parent, 1, &child, 0)))
            say(L"Explorer could not find this item.");
        ILFree(parent);
        ILFree(item);
    } else if ((INT_PTR)ShellExecuteW(app, L"open", path, NULL, row->folder, SW_SHOWNORMAL) <= 32)
        say(L"Windows could not open this item.");
}
static void findMenu(POINT p) {
    if (!findResults || findAt >= findResults->count)
        return;
    openPopup(P_MENU, (Box){p.x, p.y, p.x, p.y});
    addItem(CMD_FIND_OPEN, 0, L"\xe8e5", L"Open", L"Enter");
    addItem(CMD_FIND_EXPLORER, 0, L"\xe8b7", L"Show in Explorer", L"Ctrl+Enter");
    addItem(CMD_FIND_COPY, 0, L"\xe8c8", L"Copy path", L"Ctrl+C");
    addItem(CMD_FIND_TREE, 0, L"\xe8b7", L"Show in tree", NULL);
    addLine();
    addItem(CMD_FIND_RECYCLE, 0, L"\xe74d", L"Recycle…", NULL);
}
static int findKey(int vk, int mods) {
    if (vk == VK_F5) {
        findRecheckNow();
        return 1;
    }
    if (vk == VK_ESCAPE) {
        if (!*findText)
            findType = FIND_ALL;
        SetWindowTextW(edit, L"");
        findEdit();
        SetFocus(edit);
        return 1;
    }
    if (!findResults || !findResults->count)
        return 0;
    if (vk == VK_DOWN && GetFocus() != edit && findAt == findResults->count - 1 && findResults->more)
        findPage(1);
    else if (vk == VK_UP && GetFocus() != edit && findAt == 0 && findResults->back)
        findPage(-1);
    else if (vk == VK_DOWN || vk == VK_UP || vk == VK_NEXT || vk == VK_PRIOR)
        findSelect(GetFocus() == edit ? 0 : findAt + (vk == VK_DOWN ? 1 : vk == VK_UP ? -1 :
                                                      vk == VK_NEXT ? findFit : -findFit));
    else if (vk == VK_RETURN && (GetFocus() == edit || focusKey == KEY(K_LIST, 8)))
        findAction(mods & CTRL ? CMD_FIND_EXPLORER : CMD_FIND_OPEN);
    else if (vk == 'C' && (mods & CTRL)) {
        LRESULT selection = SendMessageW(edit, EM_GETSEL, 0, 0);
        if (GetFocus() == edit && LOWORD(selection) != HIWORD(selection))
            return 0;
        findAction(CMD_FIND_COPY);
    }
    else if (vk == VK_APPS || (vk == VK_F10 && (mods & SHIFT))) {
        Zone *z = findZone(KEY(K_FIND_ROW, findAt));
        findMenu(z ? (POINT){(LONG)z->box.l + D(20), (LONG)z->box.b} : (POINT){D(24), D(190)});
    } else
        return 0;
    return 1;
}
static const WCHAR *findVisibleName(const WCHAR *name, float room, WCHAR *out, int cap) {
    const WCHAR *hit = NULL;
    int n = 0;
    for (int i = 0; i < needleCount; i++) {
        const WCHAR *p = StrStrIW(name, needles[i]);
        if (p && (!hit || p < hit))
            hit = p, n = (int)wcslen(needles[i]);
    }
    if (!hit || gfxWidth(name, (int)(hit - name) + n, type.body) + F(16) <= room ||
        gfxWidth(name, -1, type.body) <= room)
        return name;
    const WCHAR *start = hit - min(14, hit - name);
    if (gfxWidth(start, (int)(hit - start) + n, type.body) + F(18) > room)
        start = hit;
    if (*start >= 0xdc00 && *start <= 0xdfff)
        start--;
    swprintf(out, cap, L"…%ls", start);
    return out;
}
static void drawFindRows(Box b) {
    float label = b.l + F(14), y = b.t + F(30), right = b.r - F(14);
    WCHAR status[300] = L"", s[180], count[40];
    int ready = 0, indexing = 0, blocked = 0, checking = 0, uncertain = 0, repairing = 0;
    U entries = 0;
    int relisting = 0;
    for (int i = 0; i < 26; i++)
        if ((findMask & (1u << i)) && (findDrive < 0 || findDrive == i)) {
            int state = findState[i];
            ready |= findUsesPacked() ? !!findSearchable[i] : state >= FIND_BUILDING && state <= FIND_PARTIAL;
            indexing |= state == FIND_QUEUED || state == FIND_BUILDING;
            if (state == FIND_BUILDING) entries += (U)findEntryCount[i];
            checking |= state == FIND_SAVED || state == FIND_RETRYING;
            relisting |= nativeListing[i] && findSearchable[i];
            repairing |= findRepair[i] && state != FIND_ERROR;
            blocked |= state == FIND_PARTIAL || state == FIND_ERROR;
            uncertain |= findUncertain[i];
        }
    if (relisting)
        wcscpy(status, L"Recovering missed changes. Relisting a drive while saved results stay available.");
    else if (repairing)
        wcscpy(status, L"Recovering missed changes. Some results may be out of date.");
    else if (indexing && entries)
        swprintf(status, len(status), L"Indexing drives. %ls entries listed on drives still building.", countText(entries, count));
    else if (indexing || checking)
        wcscpy(status, indexing ? L"Indexing drives. More results will appear." : L"Checking for changes. Saved results are available.");
    if (blocked && uncertain && !*status)
        wcscpy(status, L"Some items were skipped. Saved results may miss changes. F5 rechecks files.");
    else if (blocked)
        wcscat(status, *status ? L"  Some items were skipped. See the drive menu."
                               : L"Some items were skipped. Open the drive menu for details or press F5 to recheck.");
    else if (uncertain && !*status)
        wcscpy(status, L"Saved results may miss changes. Press F5 to recheck files.");
    if (!findMask)
        wcscpy(status, L"Search could not open a local drive index.");
    if (*status) {
        Box line = {label, b.t, right, y};
        zone(KEY(K_FACT, 13), line, keep(status), AS_TEXT);
        text(line, status, type.fine, ink.soft, TEXT_LEFT);
    } else
        y = b.t;
    int n = findResults ? findResults->count : 0;
    if (!ready && indexing)
        wcscpy(s, L"Waiting for the first drive index");
    else if (findWorking)
        wcscpy(s, L"Searching…");
    else if (findResults && findResults->error)
        swprintf(s, len(s), L"%d shown · Some results could not be read", n);
    else if (findResults && findResults->totalKnown && (findResults->more || findResults->back)) {
        WCHAR all[40];
        swprintf(s, len(s), L"%ls matches · %ls shown", countText((U)findResults->total, all), countText(n, count));
    }
    else
        swprintf(s, len(s), findResults && (findResults->more || findResults->back) ? L"%ls shown" :
                 n == 1 ? L"%ls match" : L"%ls matches", countText(n, count));
    if (*said && now() - saidAt < 5000)
        lstrcpynW(s, said, len(s));
    zone(KEY(K_FACT, 12), (Box){label, b.b - F(30), right, b.b}, keep(s), AS_TEXT);
    text((Box){label, b.b - F(30), right, b.b}, s, type.fine, ink.soft, TEXT_LEFT);
    if (findResults && findResults->back)
        button(KEY(K_CMD, CMD_FIND_PREV), (Box){right - F(180), b.b - F(30), right - F(92), b.b},
               L"\xe76b", L"Previous", GHOST, -1, findWorking);
    if (findResults && findResults->more)
        button(KEY(K_CMD, CMD_FIND_NEXT), (Box){right - F(84), b.b - F(30), right, b.b},
               L"\xe76c", L"Next", GHOST, -1, findWorking);
    Box list = {b.l, y, b.r, b.b - F(31)};
    card(list, F(12));
    float changed = right - F(106), size = changed - F(88), folder = label + (size - label) * .55f;
    const float columns[] = {label, folder, size, changed, right};
    const WCHAR *headers[] = {L"Name", L"Folder", L"Size", L"Date changed"};
    for (int i = 0; i < len(headers); i++) {
        Box head = {columns[i], y + F(2), columns[i + 1] - F(5), y + F(33)};
        swprintf(s, len(s), L"%ls%ls", headers[i], findOrder == i + 1 ? findReverse ? L" ↓" : L" ↑" : L"");
        U key = KEY(K_CMD, CMD_FIND_SORT + ((i + 2) << 16));
        zone(key, head, keep(s), AS_HEAD)->tab = 1;
        text(head, s, type.fineStrong, focused(key) || warmth(key) > 0 ? ink.violet : ink.soft, TEXT_LEFT);
    }
    y += F(34);
    gfxFill((Box){label, y, right, y + 1}, ink.line);
    const float height = F(38);
    findFit = max(1, (int)((list.b - y) / height));
    zone(KEY(K_LIST, 8), list, L"File search results", AS_LIST);
    for (int i = findTop; i < min(n, findTop + findFit); i++) {
        FindRow *r = findResults->row + i;
        float top = y + (i - findTop) * height;
        Box row = {b.l + F(4), top, b.r - F(4), top + height};
        U key = KEY(K_FIND_ROW, i);
        WCHAR spoken[1100], date[50], amount[50];
        bytes(r->size, amount);
        dateText(r->changed, date, len(date));
        swprintf(spoken, len(spoken), L"%.290ls, %.650ls, %ls, %ls", r->name, r->folder, amount, date);
        zone(key, row, keep(spoken), AS_ROW)->on = i == findAt;
        if (i == findAt || warmth(key) > 0)
            gfxRound(row, F(6), i == findAt ? ink.select : ink.raised);
        int lit = i == findAt;
        drawFileMark(r->mark, label + F(8), top + height / 2, lit);
        Box name = {label + F(26), top, folder - F(10), row.b};
        WCHAR brief[304];
        const WCHAR *visible = findVisibleName(r->name, wide(name), brief, len(brief));
        glowMatches(name, visible, type.body);
        text(name, visible, type.body, on(ink.text, lit), TEXT_LEFT);
        text((Box){folder, top, size - F(10), row.b}, r->folder, type.fine, on(ink.soft, lit), TEXT_LEFT);
        text((Box){size, top, changed - F(10), row.b}, amount, type.fine, on(ink.text, lit), TEXT_LEFT);
        text((Box){changed, top, right, row.b}, date, type.fine, on(ink.soft, lit), TEXT_LEFT);
    }
    if (!n)
        text((Box){label, y + F(14), right, y + F(100)},
             !ready ? indexing ? L"Indexing local drives…" : L"No drive index is available" :
             findWorking ? L"Looking for files and folders…" :
             indexing ? L"No matches in the parts indexed so far" : L"No matching files or folders",
             type.body, ink.soft, TEXT_CENTER);
}
