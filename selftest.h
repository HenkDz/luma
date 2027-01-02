// The hidden window tests. They drive the real worker, layout, input and selection code.
// A failure ends the process with the code given to check().
static int phase;
static void check(int ok, int code) {
    if (!ok) {
        printf("check %d failed in phase %d\n", code, phase);
        fflush(stdout);
        ExitProcess(code);
    }
}
// Something that has to be on screen. Without this, a missing control would end the test in a crash that names nothing.
static const Zone *shown(U key) {
    const Zone *z = findZone(key);
    if (!z)
        printf("not on screen: %u/%u\n", KIND(key), ARG(key));
    check(z != NULL, 99);
    return z;
}
static void drawNow(void) {
    RECT r;
    GetClientRect(app, &r);
    HDC dc = GetDC(app), mem = CreateCompatibleDC(dc);
    HBITMAP bmp = CreateCompatibleBitmap(dc, r.right, r.bottom);
    HGDIOBJ old = SelectObject(mem, bmp);
    paint(mem, &r);
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(app, dc);
}
static int overlaps(Box a, Box b) { return a.l < b.r - .5f && b.l < a.r - .5f && a.t < b.b - .5f && b.t < a.b - .5f; }
// Every control must sit inside the window and must not cover another one.
static void checkZones(void) {
    RECT c;
    GetClientRect(app, &c);
    int from = popupZone;
    for (int i = from; i < zoneCount; i++) {
        Zone *a = zones + i;
        int kind = KIND(a->key);
        if (kind != K_CMD && kind != K_TYPE && kind != K_HEAD && kind != K_CRUMB && kind != K_DRIVE && kind != K_ITEM)
            continue;
        if (a->box.l < -.5f || a->box.t < -.5f || a->box.r > c.right + .5f || a->box.b > c.bottom + .5f || wide(a->box) < 8) {
            printf("outside: %u/%u at %.0f,%.0f,%.0f,%.0f in %ldx%ld\n", kind, ARG(a->key), a->box.l, a->box.t, a->box.r,
                   a->box.b, c.right, c.bottom);
            check(0, 87);
        }
        for (int j = from; j < i; j++) {
            int other = KIND(zones[j].key);
            if ((other == K_CMD || other == K_TYPE || other == K_HEAD || other == K_CRUMB || other == K_DRIVE || other == K_ITEM) &&
                overlaps(a->box, zones[j].box)) {
                printf("overlap: %u/%u and %u/%u at %ldx%ld\n", kind, ARG(a->key), other, ARG(zones[j].key), c.right, c.bottom);
                check(0, 88);
            }
        }
        WCHAR name[4600];
        speak(a, name, len(name));
        if (!*name)
            printf("no name: %u/%u\n", kind, ARG(a->key));
        check(*name != 0, 89);
    }
}
// The widest piece of the title row that moves the window, without scaling.
static float grip(void) {
    RECT c;
    GetClientRect(app, &c);
    float run_ = 0, most = 0, step = F(4);
    for (float x = F(12); x < c.right; x += step) {
        POINT p = {(int)x, (int)F(24)};
        ClientToScreen(app, &p);
        run_ = SendMessageW(app, WM_NCHITTEST, 0, MAKELPARAM(p.x, p.y)) == HTCAPTION ? run_ + 4 : 0;
        most = max(most, run_);
    }
    return most;
}
static void resizeSmoke(void) {
    RECT initial;
    GetWindowRect(app, &initial);
    int widths[] = {1440, 1240, 1081, 1079, 981, 979, 900, 820, 1900}, was = view, saved = dpi, n = 0;
    int scales[] = {96, 144, 192};
    up.state = UP_OFFER; // The widest button of the title row.
    up.offer.is = (Version){{10, 10, 10}};
    for (int s = 0; s < len(scales); s++) {
        dpi = scales[s];
        applyScale();
        for (int v = 0; v < VIEWS; v++) {
            view = v;
            if (view == V_CLEAN)
                cleanNow(), listTidy();
            for (int k = 0; k < len(widths); k++) {
                SetWindowPos(app, NULL, 0, 0, D(widths[k]), D(k & 1 ? 540 : 860), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
                layout();
                drawNow();
                checkZones();
                check(grip() >= 80, 98);
                n++;
            }
        }
        // However long the path and narrow the window, the age of the results stays on screen.
        WCHAR root[CAP];
        wcscpy(root, db.root);
        wcscpy(db.root, L"C:\\");
        for (int k = 0; k < 20; k++)
            wcscat(db.root, L"A long folder\\");
        for (int k = 0; k < len(widths); k++)
            for (int fresh_ = 0; fresh_ < 2; fresh_++) {
                SetWindowPos(app, NULL, 0, 0, D(widths[k]), D(860), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
                up.state = fresh_ ? UP_OFFER : UP_IDLE;
                drawNow();
                checkZones();
                const Zone *age = shown(KEY(K_FACT, 5));
                if (k == 7)
                    printf("age: %.0f wide with offer %d at scale %d\n", wide(age->box) * 96 / dpi, fresh_, dpi);
                check(grip() >= 80, 98);
            }
        wcscpy(db.root, root);
        up.state = UP_OFFER;
        for (int k = 0; k < len(widths); k++) // The start screen, with and without something new.
            for (int fresh_ = 0; fresh_ < 2; fresh_++) {
                SetWindowPos(app, NULL, 0, 0, D(widths[k]), D(k & 1 ? 540 : 860), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
                up.state = fresh_ ? UP_OFFER : UP_IDLE;
                page = 1;
                drawNow();
                checkZones();
                check(grip() >= 120, 98);
                page = 0;
            }
    }
    up.state = UP_IDLE;
    dpi = saved;
    view = was;
    applyScale();
    SetWindowPos(app, NULL, 0, 0, initial.right - initial.left, initial.bottom - initial.top,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    layout();
    mapDirty = 1;
    drawNow();
    printf("Layout OK: %d sizes across six views and three scales, all controls named\n", n);
}
static void dialogSmoke(void) {
    WCHAR name[4600];
    Item *no = pop.item, *yes = pop.item + 1;
    check(pop.kind == P_CONFIRM && pop.count == 2 && pop.cur == 0 && no->cmd == CMD_NO && yes->cmd == CMD_YES, 90);
    check(yes->danger == (batch.command == ERASE_ITEMS || pop.danger), 91);
    drawNow();
    checkZones();
    speak(shown(KEY(K_POPUP, 0)), name, len(name));
    check(wcsstr(name, L"item") != NULL, 92);
    cancelPopup();
    check(!pop.kind && !batch.ids, 93);
}
static void settingsSmoke(void) {
    RECT box;
    GetWindowRect(app, &box);
    int oldDpi = dpi, scales[] = {96, 120, 144, 192};
    for (int i = 0; i < len(scales); i++) {
        dpi = scales[i];
        applyScale();
        SetWindowPos(app, NULL, 0, 0, D(820), D(535), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        check(pressKey(VK_OEM_COMMA, CTRL, 0) && settingsOpen, 101);
        for (int j = 0; j < SET_SECTIONS; j++) {
            run(CMD_SETTINGS_SECTION, j);
            drawNow();
            checkZones();
            check(findZone(KEY(K_CMD, CMD_SETTINGS_BACK)) && !IsWindowVisible(edit), 102);
        }
        check(pressKey(VK_ESCAPE, 0, 0) && !settingsOpen, 103);
        run(CMD_UPDATES, 0);
        check(settingsSection == SET_UPDATES, 104);
        run(CMD_SETTINGS_BACK, 0);
    }
    dpi = oldDpi;
    applyScale();
    SetWindowPos(app, NULL, box.left, box.top, box.right - box.left, box.bottom - box.top, SWP_NOZORDER | SWP_NOACTIVATE);
    layout();
    drawNow();
    puts("Settings layout and keyboard OK at 100, 125, 150 and 200 percent");
}
static void selectRow(U row, int how) { setCursor(row, how, 0); }
static U rowOf(U id) {
    for (U i = 0; i < db.hits; i++)
        if (db.ids[i] == id)
            return i;
    return ALL;
}
static void popupSmoke(void) {
    U kinds_[] = {CMD_PALETTE, CMD_FILTER_KIND, CMD_FILTER_SIZE, CMD_FILTER_AGE, CMD_PLACE, CMD_HEALTH};
    for (int i = 0; i < len(kinds_); i++) {
        run(kinds_[i], 0);
        check(modal(), 94);
        drawNow();
        checkZones();
        // Every dialog lets the window be moved.
        check(pop.kind == P_MENU || grip() >= 80, 98);
        cancelPopup();
        check(!pop.kind, 95);
    }
    for (int s = UP_CHECKS; s < UP_LEAVES; s++) // Every state of the update dialog, with long and with no notes.
        for (int k = s == UP_FAILED ? F_OFFLINE : 0; k <= (s == UP_FAILED ? F_SETTINGS : 1); k++) {
            up.state = s;
            up.fail = k;
            up.offer.size = 1200000;
            for (int i = 0; i < NOTES_MOST - 1; i++)
                up.offer.notes[i] = i % 90 == 89 ? '\n' : i % 7 ? 'x' : ' ';
            up.offer.notes[k ? NOTES_MOST - 1 : 0] = 0;
            showUpdate();
            drawNow();
            checkZones();
            check(findZone(KEY(K_POPUP, 0)) && (pop.count || s == UP_STARTS), 97);
            closePopup();
        }
    up.state = UP_IDLE;
    check(fuzzy(L"Largest files", L"lf") > 0 && !fuzzy(L"Largest files", L"zq"), 96);
}
static void millionSmoke(void) {
    PROCESS_MEMORY_COUNTERS_EX info = {0};
    static double slowest;
    switch (phase++) {
    case 0:
        check(db.files[0] == 1000000, 40);
        printf("million entries window mode=%s total=%u files=%u\n", tree ? "tree" : "list", db.n, db.files[0]);
        SendMessageW(app, SWITCH_MODE, !tree, 0);
        return;
    case 1:
        if (tree) {
            setView(V_LIST);
            return;
        }
        phase++; // Already in the list.
    case 2: {
        check(db.hits == 1010000, 42);
        double t = now();
        int frames = 40;
        for (int i = 0; i < frames; i++) {
            scrollPos = scrollLimit() * i / (frames - 1);
            double f = now();
            drawNow();
            slowest = max(slowest, now() - f);
        }
        printf("list frame %.2f ms average, %.2f ms slowest, sorted query %.2f ms\n", (now() - t) / frames, slowest, queryMs);
        t = now();
        pickAll();
        check(pickedCount == 1010000 && pickedBytes == metric()[0], 41);
        printf("select all with nested total %.2f ms\n", now() - t);
        clearPicks();
        view = V_MAP;
        tree = 1;
        layout();
        mapDirty = 1;
        t = now();
        drawNow();
        printf("map of %d tiles built and drawn in %.2f ms\n", tileCount, now() - t);
        check(tileCount > 90, 45);
        view = V_LIST;
        tree = 0;
        layout();
        phase = 3;
        SetWindowTextW(edit, L"invoice");
        request(0);
        return;
    }
    default:
        check(db.hits == 10000, 43);
        GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&info, sizeof info);
        printf("window private=%.2f MiB peak working=%.2f MiB, search %.2f ms\n", info.PrivateUsage / 1048576.,
               info.PeakWorkingSetSize / 1048576., queryMs);
        double t = now();
        view = V_CLEAN;
        tree = 1;
        check(cleanNow(), 47);
        double looked = now() - t;
        layout();
        t = now();
        drawNow();
        GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&info, sizeof info);
        printf("cleanup: found in %.2f ms, drawn with the map in %.2f ms, private=%.2f MiB peak working=%.2f MiB\n", looked, now() - t,
               info.PrivateUsage / 1048576., info.PeakWorkingSetSize / 1048576.);
        PostQuitMessage(0);
    }
}
static void smoke(void) {
    static U folder, other;
    if (testing == 2) {
        millionSmoke();
        return;
    }
    if (getenv("LUMA_TRACE")) // Shows where a stuck run stopped.
        printf("phase %d\n", phase), fflush(stdout);
    switch (phase++) {
    case 0:
        check(!db.limited && db.size[0] == 505000, 44);
        check(!db.errors && db.hits && db.files[0] == 10000, 31);
        check(db.when[0] > 0 && db.when[0] <= clockNow() + 1, 30);
        resizeSmoke();
        settingsSmoke();
        popupSmoke();
        printf("mode=%s window initial: %u entries, %.2f ms\n", tree ? "tree" : "list", db.n, scanMs);
        check(db.hits == (tree ? 101 : 10100), 39);
        view = V_LIST;
        tree = 0;
        setQuery(L"ext:txt invoice");
        break;
    case 1:
        check(db.hits == 100 && needleCount == 1, 32);
        toggleToken(L"kind:image"); // Replaces ext:txt and keeps the word.
        break;
    case 2: {
        WCHAR q[80];
        GetWindowTextW(edit, q, 80);
        check(!wcscmp(q, L"invoice kind:image") && !db.hits, 56);
        drawNow(); // The empty state.
        WCHAR quotes[1023];
        for (int i = 0; i < 1022; i++)
            quotes[i] = '"';
        quotes[1022] = 0;
        setQuery(quotes);
        toggleToken(L"kind:video"); // Each empty pair grows by a space. This must stay inside the buffer.
        check(GetWindowTextLengthW(edit) >= 1022, 61);
        setQuery(L"");
        break;
    }
    case 3:
        check(db.hits == 10100, 57);
        setView(V_TREE);
        break;
    case 4:
        check(db.hits == 101, 33);
        drawNow();
        check(tileCount >= 100, 34);
        selectRow(1, REPLACE);
        toggleFolder(db.ids[1]);
        break;
    case 5:
        check(db.hits == 201 && mapRoot == db.ids[1], 35);
        drawNow();
        goUp();
        break;
    case 6:
        check(db.hits == 201 && !focusId && !cursor, 47);
        setCursor(102, REPLACE, 0);
        drawNow();
        {   // Click the arrow of a real row.
            Zone *z = findZone(KEY(K_ROW, 102));
            check(z != NULL, 58);
            LPARAM at_ = MAKELPARAM((int)(columns[columnCount - 1].l + F(18) + F(9)), (int)((z->box.t + z->box.b) / 2));
            SendMessageW(app, WM_LBUTTONDOWN, MK_LBUTTON, at_);
            SendMessageW(app, WM_LBUTTONUP, 0, at_);
        }
        break;
    case 7:
        check(db.hits == 301 && parentId(db.ids[2]) == db.ids[1] && parentId(db.ids[103]) == db.ids[102], 48);
        setQuery(L"invoice");
        break;
    case 8:
        check(db.hits == 201 && matchCount == 100, 49);
        setQuery(L"");
        break;
    case 9:
        check(db.hits == 301, 50);
        toggleFolder(db.ids[1]);
        break;
    case 10:
        check(db.hits == 201, 51);
        mapZoom(0);
        drawNow();
        check(tileCount > 0, 53);
        {   // Click a folder's frame in the map.
            Tile *t = tiles;
            Box o = onScreen(t->box);
            folder = t->id;
            LPARAM at_ = MAKELPARAM((int)o.l + 4, (int)o.t + 6);
            SendMessageW(app, WM_LBUTTONDOWN, MK_LBUTTON, at_);
            SendMessageW(app, WM_LBUTTONUP, 0, at_);
        }
        break;
    case 11: {
        check(focusId == folder && isPicked(folder) && pickedCount == 1, 36);
        U open = ALL;
        for (U i = 1; i + 1 < db.hits; i++)
            if (parentId(db.ids[i + 1]) == db.ids[i])
                open = i;
        check(open != ALL, 75);
        folder = db.ids[open];
        other = open > 1 && !parentId(db.ids[open - 1]) ? db.ids[open - 1] : db.ids[db.hits - 1];
        check(!parentId(other), 76);
        selectRow(open, REPLACE);
        selectRow(open + 1, TOGGLE);
        selectRow(rowOf(other), TOGGLE);
        check(pickedCount == 3 && pickedBytes == metric()[folder] + metric()[other], 70);
        performSelection(REVEAL_ITEMS);
        check(testItems == 3 && testGroups == 2, 77);
        showRow(open, 0);
        drawNow();
        Zone *z = findZone(KEY(K_ROW, open));
        check(z != NULL, 78);
        LPARAM at_ = MAKELPARAM((int)z->box.l + D(80), (int)((z->box.t + z->box.b) / 2));
        SendMessageW(app, WM_RBUTTONUP, 0, at_);
        check(pickedCount == 3 && pop.kind == P_MENU && pop.item[pop.count - 1].cmd == ERASE_ITEMS &&
                  pop.item[pop.count - 2].line, 79);
        drawNow();
        checkZones();
        runItem(pop.count - 1);
        check(testPrompts == 1 && !acting && db.files[0] == 10000, 71);
        dialogSmoke();
        U ids[] = {folder, db.ids[open + 1], other};
        U n = reduceSelection(ids, 3);
        check(n == 2 && pruneItems(ids, n) && db.files[0] == 9800 && removedCount == 202, 72);
        clearPicks();
        typesDirty = mapDirty = 1;
        setQuery(L"invoice");
        break;
    }
    case 12:
        check(db.hits == 197 && matchCount == 98, 73);
        setView(V_LIST);
        break;
    case 13:
        check(db.hits == 98, 80);
        selectRow(0, REPLACE);
        selectRow(1, RANGE);
        check(pickedCount == 2 && !rootPicked(), 83);
        performSelection(RECYCLE_ITEMS);
        check(testPrompts == 2 && !acting && kindCount == 2, 84);
        dialogSmoke();
        printf("Search multi-select, range, extension index and cancellation OK.\n");
        folder = db.ids[0];
        oneAction(EXPLORE_TREE, folder);
        break;
    case 14:
        check(tree && focusId == folder && !(db.par[focusId] & DIR) && expanded(parentId(focusId)), 74);
        // A refresh must drop picks that it no longer shows.
        selectRow(cursor, REPLACE);
        toggleFolder(parentId(folder));
        break;
    case 15:
        check(!isPicked(folder), 81);
        folder = parentId(folder);
        check(contentsOf(folder) && batch.count == 100, 85);
        endAction();
        clearPicks();
        pick(0, 1);
        tallyPicks();
        performSelection(ERASE_ITEMS);
        check(testPrompts == 2 && !pop.kind, 82); // The root never reaches the dialog.
        printf("Jump from search to expanded tree, picks and indexed folder contents OK.\n");
        openQuick(2);
        break;
    case 16:
        check(view == V_LIST && db.hits == 9800, 59);
        for (U i = 1; i < db.hits; i++)
            check(db.when[db.ids[i - 1]] <= db.when[db.ids[i]], 60);
        printf("Three selected, one confirmation cancelled; synthetic removal verified in both views.\n");
        PROCESS_MEMORY_COUNTERS_EX info = {0};
        GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&info, sizeof info);
        printf("UI smoke OK; private=%.2f MiB peak_rss=%.2f MiB\n", info.PrivateUsage / 1048576.,
               info.PeakWorkingSetSize / 1048576.);
        PostQuitMessage(0);
    }
}
