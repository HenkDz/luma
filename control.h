// What controls do, however they were reached: mouse, keyboard, palette or screen reader.
static void openTo(U id) {
    lost.depth = 0;
    focusId = id;
    U p = id ? parentId(id) : 0;
    if (matched) {
        for (;;) {
            folded[p >> 3] &= ~(1u << (p & 7));
            if (!p)
                break;
            p = parentId(p);
        }
    } else
        reveal(p);
}
static void jumpTo(U id) {
    if (busy || !opened)
        return;
    openTo(id);
    clearPicks();
    request(0);
}
// Cleanup hides the tree, so the tree catches up when it is shown again.
static void pointTo(U id) {
    if (!opened)
        return;
    openTo(id);
    pickOnly(id);
    mapFollow(id);
    treeLate = 1;
}
static U resultsKey(void) { return view == V_MAP ? KEY(K_MAP, 0) : view == V_DIFF ? KEY(K_LIST, 3) : view == V_CLEAN ? KEY(K_LIST, 4) : view == V_TREES ? KEY(K_LIST, 6) : KEY(K_LIST, 0); }
static void focusResults(void) {
    SetFocus(app);
    focusKey = resultsKey();
    announce(view == V_MAP ? focusKey : view == V_DIFF ? KEY(K_CHANGE, trendAt) : view == V_CLEAN ? KEY(K_CLEAN, tidyAt) : view == V_TREES ? KEY(K_TREE, glade.at) : KEY(K_ROW, cursor));
    redraw();
}
static void setTitle(void) {
    SetWindowTextW(app, settingsOpen ? L"Luma - Settings"
                        : page == 2 ? L"Luma - Scanning"
                        : page == 3 ? L"Luma - Opening"
                        : page == 1 ? L"Luma - Choose a drive"
                        : view == V_TREE ? L"Luma - Folder tree"
                        : view == V_DIFF ? L"Luma - Changes"
                        : view == V_CLEAN ? L"Luma - Cleanup"
                        : view == V_TREES ? L"Luma - Worktrees"
                        : view == V_MAP  ? L"Luma - Disk map" : L"Luma - File list");
}
static void setView(int to) {
    if (view == to)
        return;
    int was = tree;
    view = to;
    tree = view != V_LIST;
    mapDirty = 1;
    if (tree && sortBy == BY_DATE && was != tree)
        sortBy = BY_SIZE, reverse = 0;
    setTitle();
    layout();
    // Focus stays on something that still exists.
    if (KIND(focusKey) == K_LIST || KIND(focusKey) == K_MAP)
        focusKey = resultsKey();
    trendGone = lost.depth = 0;
    if (view == V_DIFF)
        listPasts();
    if (view == V_LIST || view == V_TREES) { // No map here, so give its pictures back.
        pictureFree(mapPicture);
        pictureFree(oldPicture);
        mapPicture = oldPicture = NULL;
        zoom.start = 0;
    }
    if (view == V_CLEAN)
        cleanMarks = 1; // The tree and the map keep the marks until they are turned off.
    int due = planChange() | needsTrail() | needsClean() | (treeLate && view != V_CLEAN);
    if (was != tree)
        scrollPos = 0;
    if (view == V_TREES)
        listGlade(), needTrees();
    if (was != tree || due)
        request(0);
    else if (view == V_DIFF)
        listTrend();
    else if (view == V_CLEAN)
        listTidy(), showTidyRow(), offerSafe();
    redraw();
}
static void goUp(void) {
    if (busy || !tree || !focusId)
        return;
    jumpTo(parentId(focusId));
}
static void startWith(const WCHAR *raw, int how) {
    static WCHAR path[CAP], trimmed[CAP];
    lstrcpynW(trimmed, raw, CAP);
    PathUnquoteSpacesW(trimmed);
    DWORD n = GetFullPathNameW(trimmed, CAP, path, NULL);
    if (!*trimmed || !n || n >= CAP - 16 || !PathIsDirectoryW(path)) {
        WCHAR brief[120];
        PathCompactPathExW(brief, trimmed, 70, 0);
        swprintf(note, len(note), L"\x201c%ls\x201d is not a folder Luma can open. Check the path or pick a drive.", brief);
        if (page != 1)
            showPage(1);
        announce(KEY(K_FACT, 9));
        redraw();
        return;
    }
    *note = 0;
    if (wcscmp(nextPath, path))
        SetWindowTextW(edit, L"");
    wcscpy(nextPath, path);
    if (n < len(rootsSeen[0])) {
        int i = 0;
        while (i < rootsCount && _wcsicmp(rootsSeen[i], path))
            i++;
        if (i == rootsCount)
            i = rootsCount < len(rootsSeen) ? rootsCount++ : rootsCount - 1;
        memmove(rootsSeen + 1, rootsSeen, i * sizeof *rootsSeen);
        wcscpy(rootsSeen[0], path);
    }
    request(how);
}
// From the window: a saved scan of this place opens first and is refreshed behind it.
static void startAt(const WCHAR *path) { startWith(path, keeping() == KEEP_ON ? OPEN_SAVED : SCAN_NOW); }
static void refreshNow(void) {
    if (busy || refreshing || !db.n)
        return;
    if (!db.key || db.stopped || db.limited || page) {
        static WCHAR path[CAP];
        wcscpy(path, db.root);
        startWith(path, SCAN_NOW);
    } else {
        dropFresh();
        startRefresh();
    }
}
static void openSavedAt(U i) {
    if (i >= (U)saveCount)
        return;
    WCHAR *path = malloc(CAP * 2);
    Place *p = malloc(sizeof *p);
    if (path && p && findPlace(saves + i, path, p))
        startAt(path);
    else
        say(L"The drive of this saved scan is not connected.");
    free(path);
    free(p);
}
static void choose(void) {
    IFileOpenDialog *d = NULL;
    if (FAILED(CoCreateInstance(&CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, &IID_IFileOpenDialog, (void **)&d)))
        return;
    d->lpVtbl->SetOptions(d, FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_DONTADDTORECENT);
    if (SUCCEEDED(d->lpVtbl->Show(d, app))) {
        IShellItem *s;
        if (SUCCEEDED(d->lpVtbl->GetResult(d, &s))) {
            PWSTR p = NULL;
            if (SUCCEEDED(s->lpVtbl->GetDisplayName(s, SIGDN_FILESYSPATH, &p))) {
                startAt(p);
                CoTaskMemFree(p);
            }
            s->lpVtbl->Release(s);
        }
    }
    d->lpVtbl->Release(d);
}
static void openHealth(Box anchor) {
    PROCESS_MEMORY_COUNTERS_EX m = {0};
    WCHAR a[40], b[40], c[40], took[40], s[1800];
    GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&m, sizeof m);
    swprintf(took, len(took), scanMs < 1000 ? L"%.0f ms" : L"%.1f s", scanMs < 1000 ? scanMs : scanMs / 1000);
    if (openMs)
        swprintf(took, len(took), L"%.0f ms", openMs);
    int n = swprintf(s, len(s), L"%ls files in %ls folders\n%ls to %ls,  %.1f ms for the last search\n%.0f MiB of memory in use",
                     countText(db.files[0], a), countText(db.folders, b), took, openMs ? L"open the saved scan" : L"scan", queryMs,
                     m.PrivateUsage / 1048576.);
    if (db.stale)
        n += swprintf(s + n, len(s) - n, L"\n\nThis is a saved scan. Items may have changed since then. Luma checks each one again before it removes anything.");
    if (db.shared)
        n += swprintf(s + n, len(s) - n, L"\n\nHard links: %ls more names lead to files that are already counted. Each file's space counts once.", countText(db.shared, c));
    if (db.links)
        n += swprintf(s + n, len(s) - n, L"\n\nLinks and cloud placeholders skipped: %ls. Their size is not counted here.", countText(db.links, c));
    if (db.errors)
        n += swprintf(s + n, len(s) - n, L"\n\nLocations that could not be read: %ls. Windows usually blocks these without admin rights. Their size is missing from the totals.", countText(db.errors, c));
    if (db.stopped)
        n += swprintf(s + n, len(s) - n, L"\n\nYou stopped this scan early. Press F5 to scan everything.");
    if (db.limited)
        swprintf(s + n, len(s) - n, L"\n\nLuma ran out of room for the index. Scan a smaller folder.");
    openPopup(P_HEALTH, anchor);
    lstrcpynW(pop.body, s, len(pop.body));
}
static Box boxOf(U key) {
    Zone *z = findZone(key);
    return z ? z->box : (Box){F(100), F(100), F(100), F(100)};
}
static void run(U cmd, U arg) {
    int idle = !busy && !page && db.n;
    if (cmd > CMD_SELECTION) {
        performSelection((int)cmd);
        return;
    }
    switch (cmd) {
    case CMD_SETTINGS:
    case CMD_UPDATES:
        if (pop.kind == P_UPDATE)
            run(CMD_UPDATE_LATER, 0);
        openPreferences(cmd == CMD_UPDATES || !settingsOpen ? SET_UPDATES : settingsSection);
        break;
    case CMD_SETTINGS_SECTION:
        if (arg < SET_SECTIONS) {
            settingsDrives = 0;
            openPreferences(arg);
        }
        break;
    case CMD_SETTINGS_DRIVES:
        settingsDrives = max(0, settingsDrives + (arg ? settingsDrivePage : -settingsDrivePage));
        redraw();
        break;
    case CMD_SETTINGS_BACK:
        settingsOpen = 0;
        layout();
        setTitle();
        SetFocus(settingsBack == 1 && IsWindowVisible(edit) ? edit : app);
        focusKey = settingsBack == 1 ? 0 : settingsBack;
        announce(focusKey);
        redraw();
        break;
    case CMD_PROJECT_PAGE:
    case CMD_RELEASE_NOTES:
        ShellExecuteW(app, L"open", cmd == CMD_PROJECT_PAGE ? L"https://github.com/HenkDz/luma" :
                     L"https://github.com/HenkDz/luma/releases", NULL, NULL, SW_SHOWNORMAL);
        break;
    case CMD_VIEW_TREE:
    case CMD_VIEW_MAP:
    case CMD_VIEW_LIST:
    case CMD_VIEW_DIFF:
        if (!page)
            setView((int)cmd - CMD_VIEW_TREE);
        break;
    case CMD_VIEW_CLEAN:
        if (page == 1 && !busy) { // Nothing to judge yet. The next scan opens here.
            view = V_CLEAN;
            tree = cleanMarks = 1;
            wcscpy(note, L"Cleanup needs a scan. Choose a drive or a folder and it opens when the scan is done.");
            announce(KEY(K_FACT, 9));
            redraw();
        } else if (!page)
            setView(V_CLEAN);
        break;
    case CMD_VIEW_TREES:
        if (page == 1 && !busy) {
            view = V_TREES;
            tree = 1;
            wcscpy(note, L"Worktrees need a scan. Choose a drive or a folder and the page opens when the scan is done.");
            announce(KEY(K_FACT, 9));
            redraw();
        } else if (!page)
            setView(V_TREES);
        break;
    case CMD_CLEAN_MARKS:
        if (idle) {
            cleanMarks = !cleanMarks;
            mapDirty = 1;
            if (cleanMarks)
                cleanNow();
            say(cleanMarks ? L"Showing cleanup marks in the tree and the map" : L"Cleanup marks are hidden");
        }
        break;
    case CMD_REVIEW:
        openReview();
        break;
    case CMD_TICK_SAFE:
        if (idle && view != V_CLEAN) {
            tidyOwn = 0;
            setView(V_CLEAN); // Opening it selects them.
        } else if (idle && clean.ready) {
            tickSafe();
            sayTicks(L"Selected what can be recreated");
        }
        break;
    case CMD_UNTICK:
        tidyOwn |= idle;
        for (U i = 0; idle && i < clean.n; i++)
            clean.find[i].ticked = 0;
        tallyTicks();
        break;
    case CMD_TICK_THESE:
    case CMD_UNTICK_THESE:
        if (idle)
            tickPicked(cmd == CMD_TICK_THESE);
        break;
    case CMD_WHY_NOT:
        if (idle && cleanNow()) {
            WCHAR name[140], why[500];
            U id = 0;
            pickedIds(&id, 1);
            displayName(id, name, len(name));
            whyNot(id, why, len(why));
            notice(name, why);
        }
        break;
    case CMD_SWEEP_GO:
        startSweep();
        break;
    case CMD_SWEEP_STOP:
        InterlockedExchange(&sweep.stop_, 1);
        sweepItems();
        break;
    case CMD_SWEEP_END:
        cancelPopup();
        break;
    case CMD_MAP_FULL:
        if (!page)
            setView(view == V_MAP ? V_TREE : V_MAP);
        break;
    case CMD_PLACE:
        if (idle)
            openPlace(boxOf(KEY(K_CMD, CMD_PLACE)));
        break;
    case CMD_HOME:
        if (!busy)
            showPage(1), setTitle();
        break;
    case CMD_BACK:
        if (!busy && db.n)
            showPage(0), setTitle();
        break;
    case CMD_BROWSE:
        if (!busy)
            choose();
        break;
    case CMD_RESCAN:
        refreshNow();
        break;
    case CMD_RESCAN_ALL:
        if (refreshing) {
            forceNext = again = 1;
            stopRefresh();
        } else if (!busy && db.n) {
            forceNext = !!(db.key && !db.stopped && !db.limited && !page);
            refreshNow();
        }
        break;
    case CMD_MARKS:
        if (idle && pastCount) {
            marks = !marks;
            mapDirty = 1;
            say(marks ? L"Showing changes in the tree and the map" : L"Changes are hidden in the tree and the map");
            wantChange();
        }
        break;
    case CMD_SINCE:
        if (idle)
            openSince(boxOf(KEY(K_CMD, CMD_SINCE)));
        break;
    case CMD_SINCE_PICK:
        if (idle && arg < (U)pastCount) {
            since = pasts[arg].born;
            if (comparing())
                wantChange();
            else
                setView(V_DIFF);
        }
        break;
    case CMD_WHOLE:
        if (idle) {
            trendGone = 0;
            focusKey = resultsKey(); // The button goes away.
            jumpTo(0);
        }
        break;
    case CMD_SAVED:
        openSavedInfo();
        break;
    case CMD_KEEP_ON:
    case CMD_KEEP_OFF:
        chooseKeeping(cmd == CMD_KEEP_ON);
        if (settingsOpen)
            *(modal() ? &pop.back : &focusKey) = KEY(K_CMD, keepingNow == KEEP_ON ? CMD_KEEP_OFF : CMD_KEEP_ON);
        break;
    case CMD_DELETE_SAVED:
        askToDeleteSaved();
        break;
    case CMD_DELETE_ALL:
        deleteAllSaved();
        break;
    case CMD_UPDATES_ON:
    case CMD_UPDATES_OFF:
        chooseUpdates(cmd == CMD_UPDATES_ON);
        if (settingsOpen) {
            Choice c;
            readChoice(&c);
            *(modal() ? &pop.back : &focusKey) = KEY(K_CMD, c.check == KEEP_ON ? CMD_UPDATES_OFF : CMD_UPDATES_ON);
        }
        break;
    case CMD_UPDATE_CHECK:
        checkForUpdates(0);
        break;
    case CMD_UPDATE_SHOW:
        if (offering())
            showUpdate();
        break;
    case CMD_UPDATE_GET:
        getUpdate();
        break;
    case CMD_UPDATE_SKIP:
        skipUpdate();
        break;
    case CMD_UPDATE_LATER:
        cancelPopup();
        break;
    case CMD_UPDATE_CANCEL:
        stopUpdate();
        break;
    case CMD_UPDATE_PAGE: // A fixed address. Nothing from GitHub's answer is ever opened.
        cancelPopup();
        ShellExecuteW(app, L"open", PAGE_URL, NULL, NULL, SW_SHOWNORMAL);
        break;
    case CMD_OPEN_SAVED:
        if (!busy)
            openSavedAt(arg);
        break;
    case CMD_STOP:
        if (busy && job.scan) {
            InterlockedExchange(&stop, 1);
            rescan = 0;
        } else
            stopRefresh();
        break;
    case CMD_UNITS:
        if (idle || settingsOpen) {
            int next = settingsOpen ? arg != 0 : !logical;
            if (logical == next)
                break;
            logical = next;
            mapDirty = typesDirty = 1;
            if (writeHomeFile(L"\\display.txt", logical ? "logical=1\r\n" : "logical=0\r\n", sizeof "logical=1\r\n" - 1))
                say(logical ? L"Showing logical file sizes" : L"Showing space used on disk");
            else
                notice(L"Size choice could not be stored", L"Luma will use this choice until you close this window. The settings file could not be written.");
            if (!busy && db.n)
                request(0);
        }
        break;
    case CMD_CLEAR:
        setQuery(L"");
        SetFocus(edit);
        break;
    case CMD_FILTER_KIND:
        if (!testing) {
            findTypeMenu(boxOf(KEY(K_CMD, cmd)));
            break;
        }
        // Test windows keep exercising the original browse filters.
        __attribute__((fallthrough));
    case CMD_FILTER_SIZE:
    case CMD_FILTER_AGE:
        if (!page || findActive)
            openFilter((int)cmd, boxOf(KEY(K_CMD, cmd)));
        break;
    case CMD_FIND_SCOPE:
        findStart();
        findScopeMenu(boxOf(KEY(K_CMD, cmd)));
        break;
    case CMD_FIND_SCOPE_SET:
        findDrive = (int)arg - 1;
        findQueue(1);
        SetFocus(edit);
        break;
    case CMD_FIND_TYPE_SET:
        findSetType((int)arg);
        break;
    case CMD_FIND_SORT:
        findReverse = arg && findOrder == (int)arg ? !findReverse : 0;
        findOrder = (int)arg;
        findQueue(1);
        break;
    case CMD_FIND_PREV:
    case CMD_FIND_NEXT:
        findPage(cmd == CMD_FIND_NEXT ? 1 : -1);
        break;
    case CMD_FIND_RECHECK:
        findRecheckNow();
        break;
    case CMD_FIND_OPEN:
    case CMD_FIND_EXPLORER:
    case CMD_FIND_COPY:
    case CMD_FIND_TREE:
    case CMD_FIND_RECYCLE:
        findAction((int)cmd);
        break;
    case CMD_QUICK:
        if (idle && arg < len(quick))
            openQuick((int)arg);
        break;
    case CMD_TERM:
        if (arg >= 1000 && arg - 1000 < kindCount) {
            WCHAR ext[40];
            swprintf(ext, 40, L"ext:%hs", kinds[arg - 1000].ext);
            acceptTerm(ext);
        } else if (arg < len(terms))
            acceptTerm(terms[arg].term);
        SetFocus(edit);
        break;
    case CMD_RECENT:
        if (!page && arg < (U)recentCount) {
            WCHAR q[256];
            wcscpy(q, recent[arg]);
            setQuery(q);
        }
        break;
    case CMD_SEARCH_FOR: {
        WCHAR q[200];
        GetWindowTextW(field, q, len(q));
        setView(V_LIST);
        setQuery(q);
        break;
    }
    case CMD_PALETTE:
        openPalette();
        break;
    case CMD_HEALTH:
        if (idle)
            openHealth(boxOf(KEY(K_CMD, CMD_HEALTH)));
        break;
    case CMD_SCAN_PATH:
        if (!busy && arg < (U)rootsCount) {
            WCHAR p[len(rootsSeen[0])];
            wcscpy(p, rootsSeen[arg]);
            startAt(p);
        }
        break;
    case CMD_SCAN_DRIVE:
        if (!busy && (int)arg < driveCount)
            startAt(drives[arg].root);
        break;
    case CMD_SELECT_ALL:
        pickAll();
        break;
    case CMD_CLEAR_PICKS:
        if (idle && db.hits)
            setCursor(cursor, REPLACE, 1);
        break;
    case CMD_FOLD_ALL:
        if (idle && tree && !matched) {
            memset(opened, 0, (db.n + 7) / 8);
            mark(opened, 0);
            focusId = scrollPos = 0;
            request(0);
        }
        break;
    case CMD_SORT:
        if (idle) {
            reverse = sortBy == (int)arg ? !reverse : 0;
            sortBy = (int)arg;
            request(0);
        }
        break;
    case CMD_FOCUS_SEARCH:
        SetFocus(edit);
        SendMessageW(edit, EM_SETSEL, 0, -1);
        break;
    case CMD_YES:
        startBatch();
        break;
    case CMD_NO:
        endAction();
        break;
    case CMD_MIN:
        ShowWindow(app, SW_MINIMIZE);
        break;
    case CMD_MAX:
        ShowWindow(app, IsZoomed(app) ? SW_RESTORE : SW_MAXIMIZE);
        break;
    case CMD_CLOSE:
        PostMessageW(app, WM_CLOSE, 0, 0);
        break;
    default:
        if (cmd >= CMD_TREES_AGAIN && cmd <= CMD_FELL_AGAIN)
            runGlade(cmd, arg);
        break;
    }
}
// Close first, then act, so that a command can open the next popup.
static void runItem(int i) {
    if (!usable(i))
        return;
    Item it = pop.item[i];
    int kind = pop.kind;
    WCHAR hint[90];
    wcscpy(hint, it.hint);
    if (kind == P_REVIEW || kind == P_UPDATE || kind == P_FELL) { // These dialogs stay open from the question to the results.
        run(it.cmd, it.arg);
        redraw();
        return;
    }
    if (it.cmd == CMD_TOKEN) {
        closePopup();
        applyToken(it.arg, hint);
        return;
    }
    if (it.cmd == CMD_SEARCH_FOR) { // Reads the palette text before it goes away.
        run(it.cmd, it.arg);
        closePopup();
        return;
    }
    closePopup();
    if (kind == P_MENU || kind == P_PALETTE)
        SetFocus(app);
    run(it.cmd, it.arg);
}
static void cancelPopup(void) {
    int was = pop.kind;
    if (was == P_REVIEW && sweep.phase == S_RUNS) { // It ends by itself after this item.
        run(CMD_SWEEP_STOP, 0);
        return;
    }
    if (was == P_FELL && fell.phase == S_RUNS) {
        run(CMD_FELL_STOP, 0);
        return;
    }
    if (was == P_UPDATE && (up.state == UP_CHECKS || updateBusy())) {
        stopUpdate(); // It ends by itself.
        return;
    }
    U unsaid = was == P_NOTICE ? pop.answer : 0;
    closePopup();
    if (was == P_CONFIRM)
        endAction();
    if (was == P_UPDATE)
        endUpdate();
    if (unsaid)
        run(unsaid, 0);
}
static void activate(U key) {
    U arg = ARG(key);
    switch (KIND(key)) {
    case K_CMD:
        if (page == 1 && arg == CMD_SCAN_DRIVE)
            run(CMD_SCAN_DRIVE, selected);
        else
            run(arg & 0xffff, arg >> 16 ? (arg >> 16) - 1 : 0);
        break;
    case K_ITEM:
        runItem((int)arg);
        break;
    case K_FIND_ROW:
        findSelect((int)arg);
        findAction(CMD_FIND_OPEN);
        break;
    case K_ROW:
        if (busy || arg >= db.hits)
            break;
        if (tree)
            toggleFolder(db.ids[arg]);
        else if (db.par[db.ids[arg]] & DIR)
            oneAction(EXPLORE_TREE, db.ids[arg]);
        else { // Never run a file. Show it in Explorer.
            U id = db.ids[arg];
            if (FAILED(revealItems(&id, 1)))
                say(L"This file is no longer there. Press F5 to refresh.");
        }
        break;
    case K_CHANGE:
        if (arg != trendAt || busy)
            pickTrend(arg);
        else if (!trendGone && arg < trendCount && trendId(arg) != ALL)
            oneAction(EXPLORE_TREE, trendId(arg));
        break;
    case K_BAR:
        pickBar((int)arg);
        break;
    case K_CLEAN:
        if (arg != tidyAt || (arg < tidyCount && tidy[arg].kind != AT_ITEM))
            pickTidy(arg);
        if (arg < tidyCount && (tidy[arg].kind != AT_ITEM || clean.find[tidy[arg].find].id == focusId))
            enterTidy(arg);
        break;
    case K_TICK:
        tickRow(arg);
        break;
    case K_PAGE:
        openSettings(arg);
        break;
    case K_TREE:
        if (arg < glade.rows && glade.row[arg].head)
            shutGroup(glade.row[arg].group, !groupShut(glade.row[arg].group));
        else
            pickGlade(arg);
        break;
    case K_PICK:
        tickTree(arg);
        break;
    case K_FILE:
        pickItem(arg);
        break;
    case K_TILE:
        trendGone = 0;
        if (!busy && (int)arg < tileCount)
            jumpTo(tiles[arg].id);
        break;
    case K_CRUMB:
        if (!busy && arg < db.n) {
            U id = arg;
            mapZoom(id);
            jumpTo(id);
        }
        break;
    case K_HEAD:
        if (page == 2) {
            liveAscending = !liveAscending;
            liveScroll = 0;
        } else
            run(CMD_SORT, arg);
        break;
    case K_FAMILY:
        if (!busy && arg < FAMILIES) {
            WCHAR t[40];
            swprintf(t, 40, L"kind:%hs", families[arg].term);
            toggleToken(t);
        }
        break;
    case K_TYPE:
        if (!busy && arg < kindCount) {
            WCHAR t[40];
            swprintf(t, 40, L"ext:%hs", kinds[arg].ext);
            toggleToken(t);
        }
        break;
    case K_DRIVE:
        if ((int)arg < driveCount) {
            selected = (int)arg;
            *note = 0;
        }
        break;
    case K_BRANCH:
        AcquireSRWLockExclusive(&gate);
        if (arg < discovered) {
            liveTouched = 1;
            branches[arg].open ^= 1;
        }
        ReleaseSRWLockExclusive(&gate);
        break;
    }
    redraw();
}

// Keyboard ---------------------------------------------------------------------------------
static void tabTo(int back) {
    if (!zoneCount)
        return;
    int inEdit = GetFocus() == edit, n = zoneCount, i = -1;
    if (!inEdit)
        for (int k = popupZone; k < n; k++)
            if (zones[k].key == focusKey)
                i = k;
    // The search box is a stop between the title row and the view switch.
    int gate_ = -1;
    for (int k = 0; !settingsOpen && !page && k < n; k++)
        if (zones[k].key == KEY(K_CMD, CMD_RESCAN))
            gate_ = k;
    if (inEdit)
        i = back ? gate_ + 1 : gate_;
    for (int step = 0; step < n; step++) {
        if (!inEdit && !settingsOpen && !page && !modal() && ((!back && i == gate_) || (back && i == gate_ + 1))) {
            SetFocus(edit);
            SendMessageW(edit, EM_SETSEL, 0, -1);
            return;
        }
        i += back ? -1 : 1;
        i = (i + n) % n;
        inEdit = 0;
        if (zones[i].tab && !zones[i].off && i >= popupZone) {
            SetFocus(app);
            focusKey = zones[i].key;
            announce(focusKey == KEY(K_LIST, 0) ? KEY(K_ROW, cursor) : focusKey == KEY(K_LIST, 3) ? KEY(K_CHANGE, trendAt) : focusKey == KEY(K_LIST, 4) ? KEY(K_CLEAN, tidyAt) : focusKey == KEY(K_LIST, 5) ? KEY(K_BAR, max(0, historyBase)) : focusNow());
            redraw();
            return;
        }
    }
}
static void moveRows(int vk, int mods) {
    if (busy || !db.hits)
        return;
    int page_ = max(1, (int)(tall(listBody) / rowHeight()) - 1);
    long long to = cursor;
    to += vk == VK_UP ? -1 : vk == VK_DOWN ? 1 : vk == VK_PRIOR ? -page_ : vk == VK_NEXT ? page_ : 0;
    if (vk == VK_HOME)
        to = 0;
    if (vk == VK_END)
        to = db.hits - 1;
    to = max(0, min(to, (long long)db.hits - 1));
    setCursor((U)to, mods & SHIFT ? RANGE : mods & CTRL ? MOVE_ONLY : REPLACE, 1);
}
static int popupKey(int vk, int mods) {
    int typing = GetFocus() == field || GetFocus() == edit, dialog = pop.kind == P_CONFIRM || pop.kind == P_NOTICE;
    if (pop.kind == P_REVIEW)
        return sweepKey(vk, mods);
    if (pop.kind == P_FELL)
        return fellKey(vk, mods);
    if (pop.kind == P_UPDATE)
        return updateKey(vk, mods);
    if (vk == VK_ESCAPE) {
        cancelPopup();
        return 1;
    }
    if (vk == VK_DOWN || vk == VK_UP || (dialog && (vk == VK_LEFT || vk == VK_RIGHT)) || (vk == VK_TAB && pop.kind != P_SUGGEST)) {
        if (pop.kind == P_SUGGEST && vk == VK_UP && pop.cur <= 1) {
            pop.cur = -1;
            redraw();
        } else if (vk == VK_TAB)
            movePopup(mods & SHIFT ? -1 : 1);
        else
            movePopup(vk == VK_DOWN || vk == VK_LEFT ? 1 : -1);
        return 1;
    }
    if (vk == VK_TAB && pop.kind == P_SUGGEST && pop.count) {
        int i = 0;
        while (i < pop.count && !usable(i))
            i++;
        runItem(pop.cur >= 0 ? pop.cur : i);
        return 1;
    }
    if (vk == VK_RETURN || (vk == VK_SPACE && !typing)) {
        if (pop.kind == P_PLACE && pop.cur < 0) {
            WCHAR path[CAP];
            GetWindowTextW(field, path, CAP);
            closePopup();
            startAt(path);
        } else if (usable(pop.cur))
            runItem(pop.cur);
        else if (pop.kind == P_SUGGEST) {
            closePopup();
            return 0;
        } else if (pop.kind == P_HEALTH)
            closePopup();
        return 1;
    }
    if (typing && pop.kind != P_SUGGEST)
        return 0; // Text editing keys.
    return pop.kind != P_SUGGEST;
}
// Returns 1 when the key was used.
static int pressKey(int vk, int mods, int repeat) {
    HWND f = GetFocus();
    int ctrl = mods & CTRL, results = !page && !busy, old = keyboardUsed;
    if (vk != VK_CONTROL && vk != VK_SHIFT && vk != VK_MENU)
        keyboardUsed = 1;
    if (!old)
        redraw();
    if (acting)
        return 1;
    if (ctrl && vk == 'K') {
        if (pop.kind == P_PALETTE)
            closePopup();
        else if (!modal())
            openPalette();
        return 1;
    }
    if (pop.kind && popupKey(vk, mods))
        return 1;
    if (ctrl && vk == VK_OEM_COMMA) {
        run(settingsOpen ? CMD_SETTINGS_BACK : CMD_SETTINGS, 0);
        return 1;
    }
    if (vk == VK_TAB && !ctrl) {
        tabTo(mods & SHIFT);
        return 1;
    }
    if (settingsOpen) {
        if (vk == VK_ESCAPE)
            run(CMD_SETTINGS_BACK, 0);
        else if ((vk == VK_RETURN || vk == VK_SPACE) && KIND(focusKey) == K_CMD) {
            Zone *z = findZone(focusKey);
            if (z && !z->off)
                activate(focusKey);
        }
        return 1;
    }
    if (ctrl && vk == 'F') {
        run(CMD_FOCUS_SEARCH, 0);
        return 1;
    }
    if (findActive && !modal()) {
        if (findKey(vk, mods))
            return 1;
        if (vk == VK_RETURN && KIND(focusKey) == K_CMD && GetFocus() != edit) {
            activate(focusKey);
            return 1;
        }
        return 0;
    }
    if (page == 1 && f == edit)
        return 0;
    if (ctrl && vk == '5') {
        run(CMD_VIEW_CLEAN, 0);
        return 1;
    }
    if (ctrl && vk == '6') {
        run(CMD_VIEW_TREES, 0);
        return 1;
    }
    if (page) {
        if (vk == VK_ESCAPE) {
            if (page == 2)
                run(CMD_STOP, 0);
            else if (db.n)
                run(CMD_BACK, 0);
            return 1;
        }
        if (page == 1 && focusKey == KEY(K_LIST, 1) && vk >= VK_LEFT && vk <= VK_DOWN) {
            moveDrive(vk);
            return 1;
        }
        if (page == 1 && !mods && vk >= 'A' && vk <= 'Z')
            for (int i = 0; i < driveCount; i++)
                if (drives[i].root[0] == vk) {
                    selected = i;
                    announce(KEY(K_DRIVE, i));
                    redraw();
                    return 1;
                }
        if (page == 1 && vk >= VK_LEFT && vk <= VK_DOWN) {
            focusKey = KEY(K_LIST, 1);
            redraw();
            return 1;
        }
        if (vk == VK_RETURN || vk == VK_SPACE) {
            if (KIND(focusKey) == K_LIST && page == 1)
                run(CMD_SCAN_DRIVE, selected);
            else if (focusKey)
                activate(focusKey);
            return 1;
        }
        return 0;
    }
    if (ctrl && vk >= '1' && vk <= '4') {
        run(CMD_VIEW_TREE + vk - '1', 0);
        return 1;
    }
    if (ctrl && (vk == 'F' || vk == 'L')) {
        run(vk == 'F' ? CMD_FOCUS_SEARCH : CMD_PLACE, 0);
        return 1;
    }
    if (vk == VK_F5) {
        run(CMD_RESCAN, 0);
        return 1;
    }
    if (vk == VK_F11) {
        run(CMD_MAP_FULL, 0);
        return 1;
    }
    if (vk == VK_ESCAPE) {
        WCHAR q[4];
        if (GetWindowTextW(edit, q, 4))
            setQuery(L"");
        else if (pickedCount > 1 && view != V_TREES)
            run(CMD_CLEAR_PICKS, 0);
        else if (view == V_MAP || view == V_DIFF || view == V_CLEAN || view == V_TREES)
            setView(V_TREE);
        return 1;
    }
    if (f == edit) {
        if (vk == VK_DOWN) {
            WCHAR q[4];
            if (!GetWindowTextW(edit, q, 4) && pop.kind != P_SUGGEST && mods & ALT)
                suggest();
            else {
                remember();
                focusResults();
            }
            return 1;
        }
        if (vk == VK_RETURN) {
            remember();
            focusResults();
            return 1;
        }
        return 0;
    }
    if (view == V_TREES) {
        if (!page && ((ctrl && (vk == 'C' || vk == 'E')) || (vk == VK_DELETE && !mods))) {
            if (!repeat)
                run(vk == 'C' ? CMD_TREES_COPY : vk == 'E' ? CMD_TREES_SHOW : CMD_TREES_REMOVE, 0);
            return 1;
        }
        if (vk == VK_APPS || (vk == VK_F10 && mods & SHIFT)) {
            Box b = boxOf(KEY(K_TREE, glade.at));
            treeMenu((POINT){(LONG)b.l + D(60), (LONG)b.b - D(4)});
            return 1;
        }
        if (!ctrl && !(mods & ALT) && gladeKey(vk, mods & SHIFT))
            return 1;
        if ((vk == VK_RETURN || vk == VK_SPACE) && focusKey && KIND(focusKey) != K_LIST)
            activate(focusKey);
        return vk == VK_RETURN || vk == VK_SPACE || vk == VK_DELETE;
    }
    int list = focusKey == KEY(K_LIST, 0), map = focusKey == KEY(K_MAP, 0);
    if (results && (list || map || KIND(focusKey) != K_CMD || (vk == VK_DELETE && pickedCount))) {
        if (vk == VK_DELETE) {
            if (!repeat)
                performSelection(mods & SHIFT ? ERASE_ITEMS : RECYCLE_ITEMS);
            return 1;
        }
        if (ctrl && vk == 'E') {
            performSelection(REVEAL_ITEMS);
            return 1;
        }
        if (ctrl && vk == 'C') {
            performSelection(COPY_PATHS);
            return 1;
        }
        if (ctrl && vk == 'A') {
            if (view != V_CLEAN) // Ticking everything at once is not a review.
                pickAll();
            return 1;
        }
        if (mods & ALT && vk == VK_RETURN) {
            performSelection(PROPS);
            return 1;
        }
        if (vk == VK_APPS || (vk == VK_F10 && mods & SHIFT)) {
            selectionMenu((POINT){-1, -1});
            return 1;
        }
    }
    if (!results)
        return 0;
    if (map) {
        if (vk >= VK_LEFT && vk <= VK_DOWN) {
            mapStep(vk);
            return 1;
        }
        if ((vk == VK_RETURN || vk == VK_OEM_PLUS || vk == VK_ADD) && (db.par[focusId] & DIR)) {
            mapZoom(focusId);
            return 1;
        }
        if (vk == VK_BACK || vk == VK_OEM_MINUS || vk == VK_SUBTRACT) {
            U up = parentId(mapRoot);
            focusId = mapRoot;
            mapZoom(up);
            jumpTo(focusId);
            return 1;
        }
    }
    if (focusKey == KEY(K_LIST, 3) && trendCount) {
        int to = trendAt, step = max(1, trendFit - 1);
        if (vk == VK_RETURN) {
            if (trendId(trendAt) != ALL)
                oneAction(EXPLORE_TREE, trendId(trendAt));
            return 1;
        }
        if (vk == VK_UP || vk == VK_DOWN || vk == VK_PRIOR || vk == VK_NEXT || vk == VK_HOME || vk == VK_END) {
            to += vk == VK_UP ? -1 : vk == VK_DOWN ? 1 : vk == VK_PRIOR ? -step : vk == VK_NEXT ? step : 0;
            to = vk == VK_HOME ? 0 : vk == VK_END ? (int)trendCount - 1 : max(0, min(to, (int)trendCount - 1));
            pickTrend(to);
            return 1;
        }
    }
    if (focusKey == KEY(K_LIST, 5) && view == V_DIFF && past_.trace.n > 1) { // Like a row of radio buttons.
        int to = historyBase, last = past_.trace.n - 2;
        if (vk == VK_LEFT || vk == VK_RIGHT || vk == VK_HOME || vk == VK_END) {
            to = vk == VK_HOME ? 0 : vk == VK_END ? last : max(0, min(to + (vk == VK_LEFT ? -1 : 1), last));
            if (to != historyBase)
                pickBar(to);
            return 1;
        }
        if (vk == VK_DOWN) {
            focusResults();
            return 1;
        }
    }
    if (focusKey == KEY(K_LIST, 4) && tidyCount && !ctrl) {
        TidyRow *r = tidy + tidyAt;
        int to = tidyAt, step = max(1, (int)(tidyPage() / 66) - 1);
        switch (vk) {
        case VK_SPACE:
            tickRow(tidyAt);
            return 1;
        case VK_RETURN:
            if (!(mods & ALT))
                enterTidy(tidyAt);
            return 1;
        case VK_LEFT:
        case VK_RIGHT:
            if (vk == VK_RIGHT && r->kind != AT_ITEM && tidyOpen[r->group] == 2)
                openTidy(r->group, 0);
            else if (vk == VK_LEFT && tidyOpen[r->group] != 2)
                openTidy(r->group, r->kind == AT_HEAD ? 2 : tidyOpen[r->group]);
            return 1;
        case VK_UP: case VK_DOWN: case VK_PRIOR: case VK_NEXT: case VK_HOME: case VK_END:
            to += vk == VK_UP ? -1 : vk == VK_DOWN ? 1 : vk == VK_PRIOR ? -step : vk == VK_NEXT ? step : 0;
            to = vk == VK_HOME ? 0 : vk == VK_END ? (int)tidyCount - 1 : max(0, min(to, (int)tidyCount - 1));
            pickTidy(to);
            return 1;
        }
    }
    if (list && cursor < db.hits) {
        U id = db.ids[cursor];
        switch (vk) {
        case VK_UP: case VK_DOWN: case VK_PRIOR: case VK_NEXT: case VK_HOME: case VK_END:
            if (vk == VK_UP && !cursor && !mods)
                run(CMD_FOCUS_SEARCH, 0);
            else
                moveRows(vk, mods);
            return 1;
        case VK_SPACE:
            setCursor(cursor, TOGGLE, 1);
            return 1;
        case VK_RETURN:
            activate(KEY(K_ROW, cursor));
            return 1;
        case VK_BACK:
            goUp();
            return 1;
        case VK_LEFT:
        case VK_RIGHT:
            if (!tree)
                return 1;
            if (hasKids(id) && !!expanded(id) != (vk == VK_RIGHT))
                toggleFolder(id);
            else if (vk == VK_LEFT)
                goUp();
            else if (cursor + 1 < db.hits && parentId(db.ids[cursor + 1]) == id)
                setCursor(cursor + 1, REPLACE, 1);
            return 1;
        }
    }
    if ((vk == VK_RETURN || vk == VK_SPACE) && focusKey && !list && !map) {
        activate(focusKey);
        return 1;
    }
    if (KIND(focusKey) == K_CRUMB && vk == VK_BACK) {
        goUp();
        return 1;
    }
    return 0;
}

// Mouse ------------------------------------------------------------------------------------
static void setHot(U key) {
    if (key == hot)
        return;
    hot = key;
    hotGlide = (Glide){.from = 0, .to = 1, .start = now(), .ms = 110};
    tipAt = now();
    if (KIND(key) == K_CMD || KIND(key) == K_TILE || KIND(key) == K_BAR || KIND(key) == K_FIND_ROW)
        SetTimer(app, 5, KIND(key) == K_TILE ? 260 : 500, NULL);
    if (KIND(key) == K_ITEM && pop.kind && usable((int)ARG(key)))
        pop.cur = (int)ARG(key);
    redraw();
}
static U under(POINT p) {
    U key = zoneAt(p);
    if (!modal() && !page && !(KIND(key) == K_ITEM || KIND(key) == K_POPUP)) {
        U part = ringAt(p);
        if (part)
            return part;
        if ((key == KEY(K_MAP, 0) || KIND(key) == K_TILE) && !busy && tileAt(p) >= 0)
            return KEY(K_TILE, tileAt(p));
    }
    return key;
}
static void mouseMove(POINT p, int buttons) {
    mouse = p;
    if (buttons & MK_LBUTTON && KIND(pressed) == K_SCROLL) {
        slideTo(ARG(pressed), (float)p.y);
        return;
    }
    if (buttons & MK_LBUTTON && KIND(pressed) == K_SPLIT) {
        float m = F(16);
        split = max(.24f, min(.76f, (p.x - grabbed - m) / (at.win.r - 2 * m)));
        layout();
        redraw();
        return;
    }
    TRACKMOUSEEVENT track = {sizeof track, TME_LEAVE, app, 0};
    if (!driven) // Posted moves have no real pointer to track.
        TrackMouseEvent(&track);
    U was = hot;
    setHot(under(p));
    if (KIND(hot) == K_TILE && hot == was)
        redraw(); // The detail card follows the pointer.
}
static void mouseDown(POINT p, int mods, int twice) {
    keyboardUsed = 0;
    U key = under(p);
    if (pop.kind == P_UPDATE && updateBusy() && KIND(key) != K_ITEM && KIND(key) != K_SCROLL)
        return; // A stray click must not cancel a download.
    if (pop.kind && KIND(key) != K_ITEM && KIND(key) != K_POPUP && KIND(key) != K_FACT && !(modal() && KIND(key) == K_SCROLL)) {
        int was = pop.kind;
        cancelPopup();
        if (was != P_SUGGEST)
            return;
    }
    if (KIND(key) != K_ITEM && KIND(key) != K_POPUP)
        SetFocus(app);
    if (KIND(key) == K_TILE)
        zoom.start = 0; // A click cuts the camera move short.
    pressed = key;
    SetCapture(app);
    Zone *z = findZone(key);
    if (z && z->tab)
        focusKey = key;
    switch (KIND(key)) {
    case K_FIND_ROW:
        findSelect((int)ARG(key));
        if (twice)
            findAction(CMD_FIND_OPEN);
        break;
    case K_SCROLL:
        grabbed = p.y - slides[ARG(key)].thumb.t;
        if (grabbed < 0 || grabbed > tall(slides[ARG(key)].thumb)) // Beside the thumb: its middle comes here.
            grabbed = tall(slides[ARG(key)].thumb) / 2;
        slideTo(ARG(key), (float)p.y);
        break;
    case K_SPLIT:
        grabbed = p.x - (at.grip.l + at.grip.r) / 2;
        break;
    case K_ROW: {
        focusKey = KEY(K_LIST, 0);
        U row = ARG(key);
        if (busy || row >= db.hits)
            break;
        U id = db.ids[row];
        float x = columns[columnCount - 1].l + min(tree ? depthOf(id) : 0, 60) * F(18);
        int chevron = tree && hasKids(id) && p.x < x + F(20) && p.x >= x - F(6);
        if (twice && !chevron && !(mods & (CTRL | SHIFT))) {
            activate(key);
            break;
        }
        setCursor(row, mods & SHIFT ? RANGE : mods & CTRL ? TOGGLE : REPLACE, 1);
        if (chevron && !(mods & (CTRL | SHIFT)))
            toggleFolder(id);
        break;
    }
    case K_CHANGE:
        focusKey = KEY(K_LIST, 3);
        if (busy || ARG(key) >= trendCount)
            break;
        if (twice && trendId(ARG(key)) != ALL)
            oneAction(EXPLORE_TREE, trendId(ARG(key)));
        else
            pickTrend(ARG(key));
        break;
    case K_BAR:
        focusKey = KEY(K_LIST, 5);
        break;
    case K_CLEAN:
        focusKey = KEY(K_LIST, 4);
        if (busy || ARG(key) >= tidyCount)
            break;
        if (tidy[ARG(key)].kind != AT_ITEM || (twice && ARG(key) == tidyAt)) {
            tidyAt = ARG(key);
            enterTidy(ARG(key));
        } else
            pickTidy(ARG(key));
        break;
    case K_TICK:
        focusKey = KEY(K_LIST, 4);
        if (!busy && ARG(key) < tidyCount) {
            tidyAt = ARG(key);
            tickRow(ARG(key));
        }
        break;
    case K_TREE:
    case K_PICK:
        focusKey = KEY(K_LIST, 6);
        if (ARG(key) >= glade.rows)
            break;
        if (mods & SHIFT && !glade.row[ARG(key)].head) {
            tickRange(ARG(key));
            break;
        }
        if (KIND(key) == K_PICK)
            glade.at = ARG(key);
        activate(key);
        break;
    case K_FILE:
        activate(key);
        focusKey = KEY(K_LIST, 7);
        break;
    case K_TILE:
        focusKey = KEY(K_MAP, 0);
        if (busy || (int)ARG(key) >= tileCount)
            break;
        if (twice && (db.par[tiles[ARG(key)].id] & DIR)) {
            U id = tiles[ARG(key)].id;
            mapZoom(id);
            jumpTo(id);
        } else
            activate(key);
        break;
    case K_DRIVE:
        focusKey = KEY(K_LIST, 1);
        activate(key);
        if (twice)
            run(CMD_SCAN_DRIVE, selected);
        break;
    case K_BRANCH:
        activate(key);
        break;
    }
    redraw();
}
static void mouseUp(POINT p) {
    U key = pressed;
    pressed = 0;
    if (GetCapture() == app)
        ReleaseCapture();
    int kind = KIND(key);
    int waits = kind == K_CMD || kind == K_BAR || kind == K_PAGE || kind == K_ITEM || kind == K_CRUMB || kind == K_HEAD || kind == K_FAMILY || kind == K_TYPE;
    if (key && waits && under(p) == key)
        activate(key);
    redraw();
}
static void rightClick(POINT p) {
    if (modal()) {
        if (pop.kind == P_UPDATE)
            return;
        cancelPopup();
        return;
    }
    if (settingsOpen)
        return;
    keyboardUsed = 0;
    if (findActive) {
        U key = under(p);
        if (KIND(key) == K_FIND_ROW) {
            findSelect((int)ARG(key));
            findMenu(p);
        }
        return;
    }
    if (page || busy)
        return;
    U key = under(p);
    if (KIND(key) == K_TREE && ARG(key) < glade.rows && !glade.row[ARG(key)].head) {
        SetFocus(app);
        focusKey = KEY(K_LIST, 6);
        pickGlade(ARG(key));
        treeMenu(p);
    } else if (KIND(key) == K_FILE) {
        SetFocus(app);
        focusKey = KEY(K_LIST, 7);
        pickItem(ARG(key));
        markMenu(&p);
    } else if (KIND(key) == K_ROW && ARG(key) < db.hits) {
        SetFocus(app);
        focusKey = KEY(K_LIST, 0);
        if (!isPicked(db.ids[ARG(key)]))
            setCursor(ARG(key), REPLACE, 1);
        selectionMenu(p);
    } else if (KIND(key) == K_CHANGE && ARG(key) < trendCount) {
        SetFocus(app);
        focusKey = KEY(K_LIST, 3);
        menuAt = p;
        menuWaits = trendId(ARG(key)) != ALL;
        pickTrend(ARG(key));
    } else if (KIND(key) == K_CLEAN && ARG(key) < tidyCount && tidy[ARG(key)].kind == AT_ITEM) {
        SetFocus(app);
        focusKey = KEY(K_LIST, 4);
        pickTidy(ARG(key));
        selectionMenu(p);
    } else if (KIND(key) == K_TILE && (int)ARG(key) < tileCount) {
        // Select first. The menu opens once the tree has caught up.
        U id = tiles[ARG(key)].id;
        SetFocus(app);
        focusKey = KEY(K_MAP, 0);
        menuAt = p;
        menuWaits = 1;
        jumpTo(id);
    }
}
static void wheel(POINT p, int delta) {
    int lines = delta > 0 ? -1 : 1;
    if (pop.kind == P_REVIEW) {
        scrollSweep(-delta / 120.f * F(66));
        return;
    }
    if (pop.kind == P_FELL) {
        scrollFell(-delta / 120.f * F(66));
        return;
    }
    if (pop.kind == P_UPDATE) {
        scrollUpdate(-delta / 120.f * F(60));
        return;
    }
    if (pop.kind && within(pop.box, p)) {
        pop.top = max(0, min(pop.count - pop.shown, pop.top + lines * 2));
        if (pop.cur >= 0)
            pop.cur = max(pop.top, min(pop.cur, pop.top + pop.shown - 1));
        redraw();
        return;
    }
    if (modal() || settingsOpen)
        return;
    if (findActive) {
        if (findResults)
            findTop = max(0, min(findResults->count - findFit, findTop + lines * 3));
        redraw();
        return;
    }
    if (page == 1) {
        driveTop += lines;
        int first = driveTop * driveColumns; // Bring the choice along so it stays visible.
        if (selected < first && first < driveCount)
            selected = first;
        redraw();
        return;
    }
    if (page == 2) {
        if (lines < 0 || liveMore)
            liveScroll = max(0, liveScroll + 3 * lines);
        redraw();
        return;
    }
    if (view == V_TREES) {
        wheelGlade(p, delta);
        return;
    }
    if ((within(typeArea, p) || hot == KEY(K_SCROLL, SL_TYPES)) && wide(at.types) > 0)
        typeOffset = max(0, typeOffset + lines), redraw();
    else if (within(at.map, p) && !busy) {
        int i = tileAt(p);
        if (delta > 0 && i >= 0) {
            U id = tiles[i].id, step = (db.par[id] & DIR) ? id : parentId(id);
            // One folder per notch, toward the pointer.
            while (step != mapRoot && parentId(step) != mapRoot && step)
                step = parentId(step);
            if (step != mapRoot && now() - wheelAt > 160)
                wheelAt = now(), mapZoom(step);
        } else if (delta < 0 && mapRoot && now() - wheelAt > 160)
            wheelAt = now(), mapZoom(parentId(mapRoot));
    } else if (within(at.list, p) && view == V_DIFF)
        trendTop = max(0, min(trendTop + 3 * lines, (int)trendCount - trendFit)), redraw();
    else if (within(at.list, p) && view == V_CLEAN)
        scrollTidy(tidyScroll - delta / 120.f * 132);
    else if (within(at.list, p))
        scrollTo(scrollPos - delta / 120. * 3 * rowHeight(), 1);
}
