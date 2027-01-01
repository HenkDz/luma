// Menus, the command palette, the location sheet and dialogs. All share one item list.
static int usable(int i) {
    return i >= 0 && i < pop.count && !pop.item[i].head && !pop.item[i].line && !pop.item[i].off;
}
static void movePopup(int step) {
    for (int k = 0, i = pop.cur; k <= pop.count; k++) {
        i = (i + step + pop.count) % max(1, pop.count);
        if (usable(i)) {
            pop.cur = i;
            break;
        }
    }
    announce(KEY(K_ITEM, pop.cur));
    redraw();
}
static void leaveReview(void);
static void closePopup(void) {
    int was = pop.kind;
    if (!was)
        return;
    if (was == P_REVIEW)
        leaveReview();
    if (was == P_FELL)
        leaveFell();
    pop.kind = P_NONE;
    pop.count = 0;
    hot = pressed = 0;
    if (was != P_SUGGEST) {
        ShowWindow(field, SW_HIDE);
        layout();
        if (pop.back == 1)
            SetFocus(edit);
        else {
            SetFocus(app);
            focusKey = pop.back;
        }
    }
    redraw();
}
static void openPopup(int kind, Box anchor) {
    U back = pop.kind && pop.kind != P_SUGGEST ? pop.back : GetFocus() == edit ? 1 : focusKey;
    pop.kind = kind;
    pop.anchor = anchor;
    pop.back = back;
    pop.start = now();
    pop.count = pop.top = 0;
    pop.cur = -1;
    pop.danger = 0;
    pop.answer = 0;
    hot = pressed = 0;
    if (kind != P_SUGGEST) {
        layout();
        SetFocus(app);
        focusKey = 0;
    }
    redraw();
}

// Contents ---------------------------------------------------------------------------------
static void openFilter(int which, Box anchor) {
    WCHAR q[1024], size[40], label[80];
    GetWindowTextW(edit, q, len(q));
    openPopup(P_FILTER, anchor);
    if (which == CMD_FILTER_KIND) {
        for (int f = 0; f < FAMILIES; f++) {
            swprintf(label, len(label), L"kind:%hs", families[f].term);
            bytes(familyBytes[f], size);
            Item *i = addItem(CMD_TOKEN, f, familyIcon(f), families[f].name, size);
            i->check = hasToken(q, label);
        }
        addLine();
        addItem(CMD_TOKEN, 20, L"\xe8b7", L"Folders only", L"type:dir")->check = hasToken(q, L"type:dir");
        addItem(CMD_TOKEN, 21, L"\xe8a5", L"Files only", L"type:file")->check = hasToken(q, L"type:file");
        addItem(CMD_TOKEN, 22, L"\xe71b", L"Hard links only", L"type:shared")->check = hasToken(q, L"type:shared");
        return;
    }
    static const struct {
        int menu, id;
        const WCHAR *name, *term;
    } rows[] = {{CMD_FILTER_SIZE, 30, L"Over 1 MB", L">1mb"},     {CMD_FILTER_SIZE, 31, L"Over 100 MB", L">100mb"},
                {CMD_FILTER_SIZE, 32, L"Over 1 GB", L">1gb"},     {CMD_FILTER_SIZE, 33, L"Over 10 GB", L">10gb"},
                {CMD_FILTER_SIZE, 34, L"Under 1 MB", L"<1mb"},    {CMD_FILTER_AGE, 40, L"Changed today", L"newer:1d"},
                {CMD_FILTER_AGE, 41, L"Changed this week", L"newer:7d"}, {CMD_FILTER_AGE, 42, L"Changed this month", L"newer:30d"},
                {CMD_FILTER_AGE, 43, L"Older than 6 months", L"older:6m"}, {CMD_FILTER_AGE, 44, L"Older than 1 year", L"older:1y"},
                {CMD_FILTER_AGE, 45, L"Older than 3 years", L"older:3y"}};
    for (int i = 0; i < len(rows); i++)
        if (rows[i].menu == which)
            addItem(CMD_TOKEN, rows[i].id, NULL, rows[i].name, rows[i].term)->check = hasToken(q, rows[i].term);
}
static void applyToken(U id, const WCHAR *hint) {
    WCHAR term[40];
    if (id < FAMILIES) {
        swprintf(term, 40, L"kind:%hs", families[id].term);
        toggleToken(term);
    } else
        toggleToken(hint);
}
static void openPlace(Box anchor) {
    openPopup(P_PLACE, anchor);
    SetWindowTextW(field, db.n ? db.root : nextPath);
    if (!driveCount)
        drivesList();
    addHead(L"Drives");
    for (int i = 0; i < driveCount && i < 26; i++) {
        WCHAR label[170], hint[90] = L"", a[40];
        swprintf(label, len(label), L"%ls (%c:)", drives[i].name, drives[i].root[0]);
        if (drives[i].total) {
            bytes(drives[i].free, a);
            swprintf(hint, len(hint), L"%ls free", a);
        }
        addItem(CMD_SCAN_DRIVE, i, L"\xeda2", label, hint);
    }
    findSaves();
    for (int i = 0; i < saveCount; i++) {
        WCHAR ago[40];
        if (!i)
            addHead(L"Saved scans");
        agoText(saves[i].h.born, ago);
        addItem(CMD_OPEN_SAVED, i, L"\xe81c", saves[i].root, ago);
    }
    for (int i = 0, first = 1; i < rootsCount; i++) {
        int listed = 0;
        for (int k = 0; k < saveCount; k++)
            listed |= !_wcsicmp(saves[k].root, rootsSeen[i]);
        if (listed)
            continue;
        if (first)
            addHead(L"Scanned earlier");
        first = 0;
        addItem(CMD_SCAN_PATH, i, L"\xe823", rootsSeen[i], NULL);
    }
    addLine();
    addItem(CMD_SAVED, 0, L"\xe713", L"Saved scans...", keepingNow == KEEP_ON ? L"On" : L"Off");
    addItem(CMD_UPDATE_CHECK, 0, L"\xe896", L"Check for updates", NULL);
    addItem(CMD_BROWSE, 0, L"\xe838", L"Browse for a folder...", NULL);
    addItem(CMD_HOME, 0, L"\xe80f", L"Show all drives", NULL);
    layout();
    ShowWindow(field, SW_SHOWNA);
    SetFocus(field);
    SendMessageW(field, EM_SETSEL, 0, -1);
}
static void fillSuggestions(void) {
    WCHAR q[1024];
    const WCHAR *word;
    GetWindowTextW(edit, q, len(q));
    int n = wordAtEnd(q, &word);
    pop.count = 0;
    if (!*q) {
        if (recentCount)
            addHead(L"Recent searches");
        for (int i = 0; i < min(recentCount, 5); i++)
            addItem(CMD_RECENT, i, L"\xe823", recent[i], NULL);
        addHead(L"Try");
        static const int first[] = {0, 1, 12, 15, 17, 10, 11, 20, 19};
        for (int i = 0; i < len(first); i++)
            addItem(CMD_TERM, first[i], NULL, terms[first[i]].term, terms[first[i]].help);
    } else {
        for (int i = 0; i < len(terms) && pop.count < 7; i++)
            if (suggests(i, word, n))
                addItem(CMD_TERM, i, NULL, terms[i].term, terms[i].help);
        // Extensions that really occur in this scan.
        if (n >= 4 && !_wcsnicmp(word, L"ext:", 4) && !wcschr(word, ','))
            for (U i = 0; i < kindCount && pop.count < 8; i++) {
                WCHAR ext[40], size[40];
                swprintf(ext, 40, L"ext:%hs", kinds[i].ext);
                if (_wcsnicmp(ext, word, n) || (int)wcslen(ext) == n)
                    continue;
                bytes(kindBytes(kinds + i), size);
                addItem(CMD_TERM, 1000 + i, NULL, ext, size);
            }
    }
}
static void suggest(void) {
    if (page || modal())
        return;
    int was = pop.kind;
    pop.kind = P_SUGGEST;
    pop.anchor = searchBox();
    fillSuggestions();
    pop.cur = -1;
    pop.top = 0;
    if (!was)
        pop.start = now();
    if (!pop.count)
        pop.kind = P_NONE;
    redraw();
}
// Every letter of the filter must occur in order. Word starts and runs rank higher.
static int fuzzy(const WCHAR *label, const WCHAR *q) {
    int score = 1, run = 0;
    const WCHAR *p = label;
    for (; *q; q++) {
        if (*q == ' ')
            continue;
        run++;
        while (*p && towlower(*p) != towlower(*q))
            p++, run = 0;
        if (!*p)
            return 0;
        score += 1 + 3 * run + (p == label || p[-1] == ' ' ? 6 : 0);
        p++;
    }
    return score;
}
static void offer(int *scores, const WCHAR *q, U cmd, U arg, const WCHAR *icon, const WCHAR *label, const WCHAR *hint) {
    int score = fuzzy(label, q);
    if (!score || pop.count >= 60)
        return;
    addItem(cmd, arg, icon, label, hint);
    int k = pop.count - 1;
    Item it = pop.item[k];
    while (*q && k && scores[k - 1] < score) {
        pop.item[k] = pop.item[k - 1];
        scores[k] = scores[k - 1];
        k--;
    }
    pop.item[k] = it;
    scores[k] = score;
}
static void fillPalette(void) {
    WCHAR q[200], label[260];
    int scores[96];
    GetWindowTextW(field, q, len(q));
    pop.count = pop.top = 0;
#define OFFER(cmd, arg, icon, label, hint) offer(scores, q, cmd, arg, icon, label, hint)
    int results = db.n && !page, one = pickedCount == 1 && view != V_TREES, some = pickedCount > 0 && view != V_TREES;
    if (results || page == 1)
        OFFER(CMD_VIEW_CLEAN, 0, L"\xe74c", L"Clean up: caches, build output and leftovers", L"Ctrl+5");
    if (results) {
        OFFER(CMD_RESCAN_ALL, 0, L"\xe72c", L"Scan everything again", NULL);
        OFFER(CMD_VIEW_TREE, 0, L"\xe8b7", L"Go to Tree", L"Ctrl+1");
        OFFER(CMD_VIEW_MAP, 0, L"\xe740", L"Go to full Map", L"Ctrl+2");
        OFFER(CMD_VIEW_LIST, 0, L"\xe8fd", L"Go to List", L"Ctrl+3");
        OFFER(CMD_VIEW_DIFF, 0, L"\xe81c", L"What changed", L"Ctrl+4");
        OFFER(CMD_VIEW_TREES, 0, L"\xe8f1", L"Git worktrees: see and remove them", L"Ctrl+6");
        if (view == V_TREES) {
            OFFER(CMD_TREES_SAFE, 0, L"\xe73a", L"Select safe worktrees", NULL);
            OFFER(CMD_TREES_LOOKS, 0, L"\xe73a", L"Select all worktrees under Check first", NULL);
            OFFER(CMD_TREES_LEAN, 0, L"\xe73a", L"Select all worktrees that can be slimmed", NULL);
            OFFER(CMD_TREES_GROUP, !treesByProject, L"\xe8b7", treesByProject ? L"Group worktrees by state" : L"Group worktrees by project", NULL);
            OFFER(CMD_TREES_SLIMS, 0, L"\xe74c", L"Slim the ticked worktrees...", NULL);
            OFFER(CMD_SAID_LIST, 0, L"\xe8b7", L"Folders marked as made again: see and remove", NULL);
            OFFER(CMD_TREES_AGAIN, 0, L"\xe72c", L"Check the worktrees again", NULL);
            OFFER(CMD_TREES_TIDY, 0, L"\xe74c", L"Tidy up worktrees whose folder is gone...", NULL);
        }
        OFFER(CMD_CLEAN_MARKS, 0, L"\xe74c", cleanMarks ? L"Hide cleanup marks in tree and map" : L"Show cleanup marks in tree and map", NULL);
        OFFER(CMD_TICK_SAFE, 0, L"\xe74c", L"Select everything safe to clean up", NULL);
        if (ticks.count)
            OFFER(CMD_REVIEW, 0, L"\xe74d", L"Review what is ticked for cleanup...", NULL);
        if (pastCount) {
            OFFER(CMD_MARKS, 0, L"\xe81c", marks ? L"Hide changes in tree and map" : L"Show changes in tree and map", NULL);
            OFFER(CMD_SINCE, 0, L"\xe823", L"Compare with an earlier scan...", NULL);
        }
        for (int i = 0; i < len(quick); i++)
            OFFER(CMD_QUICK, i, L"\xe734", quick[i].name, quick[i].help);
        OFFER(CMD_UNITS, 0, L"\xe8ab", logical ? L"Measure size on disk" : L"Measure logical file size", L"Changes sizes, order and map");
        OFFER(CMD_SORT, BY_SIZE, L"\xe8cb", L"Sort by size", NULL);
        OFFER(CMD_SORT, BY_NAME, L"\xe8cb", L"Sort by name", NULL);
        OFFER(CMD_SORT, BY_DATE, L"\xe8cb", L"Sort by date modified", NULL);
        if (some && !rootPicked() && view != V_CLEAN) {
            swprintf(label, len(label), L"Move %u selected to Recycle Bin...", pickedCount);
            OFFER(RECYCLE_ITEMS, 0, L"\xe74d", label, L"Del");
        }
        if (some) {
            OFFER(REVEAL_ITEMS, 0, L"\xe838", L"Show selection in Explorer", L"Ctrl+E");
            OFFER(COPY_PATHS, 0, L"\xe8c8", pickedCount > 1 ? L"Copy selected paths" : L"Copy path", L"Ctrl+C");
        }
        if (one) {
            OFFER(PROPS, 0, L"\xe946", L"Properties", L"Alt+Enter");
            OFFER(PS_HERE, 0, L"\xe756", L"PowerShell here", NULL);
            OFFER(COMMAND_HERE, 0, L"\xe756", L"Command Prompt here", NULL);
            if (!tree)
                OFFER(EXPLORE_TREE, 0, L"\xe8b7", L"Show in folder tree", NULL);
        }
        OFFER(CMD_SELECT_ALL, 0, L"\xe8b3", L"Select everything shown", L"Ctrl+A");
        OFFER(CMD_FOLD_ALL, 0, L"\xe70e", L"Collapse all folders", NULL);
        OFFER(CMD_FOCUS_SEARCH, 0, L"\xe721", L"Search names", L"Ctrl+F");
        OFFER(CMD_HEALTH, 0, L"\xe946", L"Scan details", NULL);
        for (int i = 0; i < recentCount; i++) {
            swprintf(label, len(label), L"Search again: %ls", recent[i]);
            OFFER(CMD_RECENT, i, L"\xe823", label, NULL);
        }
    }
    if (!busy || !job.scan) {
        if (db.n && !refreshing)
            OFFER(CMD_RESCAN, 0, L"\xe72c", L"Refresh this scan", L"F5");
        if (refreshing)
            OFFER(CMD_STOP, 0, L"\xe71a", L"Stop refreshing", NULL);
        OFFER(CMD_SAVED, 0, L"\xe713", L"Saved scans: turn on or off", NULL);
        OFFER(CMD_DELETE_SAVED, 0, L"\xe74d", L"Delete saved scans...", NULL);
        OFFER(CMD_HOME, 0, L"\xe80f", L"Choose another drive", NULL);
        OFFER(CMD_BROWSE, 0, L"\xe838", L"Scan a folder...", NULL);
        for (int i = 0; i < driveCount; i++) {
            swprintf(label, len(label), L"Scan %ls (%c:)", drives[i].name, drives[i].root[0]);
            OFFER(CMD_SCAN_DRIVE, i, L"\xeda2", label, NULL);
        }
    } else
        OFFER(CMD_STOP, 0, L"\xe71a", L"Stop scan and keep partial results", L"Esc");
    OFFER(CMD_UPDATE_CHECK, 0, L"\xe896", L"Check for updates", NULL);
    OFFER(CMD_SETTINGS, 0, L"\xe713", L"Settings", L"Ctrl+,");
    OFFER(CMD_UPDATES, 0, L"\xe713", L"Updates: turn the daily check on or off", NULL);
#undef OFFER
    if (*q && results) {
        swprintf(label, len(label), L"Search for \x201c%ls\x201d", q);
        addItem(CMD_SEARCH_FOR, 0, L"\xe721", label, NULL);
    }
    pop.cur = pop.count ? 0 : -1;
}
static void openPalette(void) {
    if (acting)
        return;
    openPopup(P_PALETTE, (Box){0});
    if (!driveCount)
        drivesList();
    SetWindowTextW(field, L"");
    fillPalette();
    layout();
    ShowWindow(field, SW_SHOWNA);
    SetFocus(field);
}
// The earlier scans to compare with, newest first.
static void openSince(Box anchor) {
    WCHAR label[120], day[40], ago[40], size[40];
    listPasts();
    openPopup(P_FILTER, anchor);
    int now_ = basePast();
    addHead(pastCount ? L"Compare with the scan from" : L"No earlier scan yet");
    for (int i = 0; i < pastCount; i++) {
        dayText(pasts[i].born, day, 40);
        agoText(pasts[i].born, ago);
        bytes(pasts[i].disk, size);
        swprintf(label, len(label), L"%ls  (%ls)", day, ago);
        addItem(CMD_SINCE_PICK, i, NULL, label, size)->check = i == now_;
    }
}
static void notice(const WCHAR *title, const WCHAR *body) {
    openPopup(P_NOTICE, (Box){0});
    lstrcpynW(pop.title, title, len(pop.title));
    lstrcpynW(pop.body, body, len(pop.body));
    *pop.note = 0;
    addItem(CMD_NO, 0, NULL, L"OK", NULL);
    pop.cur = 0;
    announce(KEY(K_ITEM, 0));
}

static void drawSweep(Box win);
static void drawUpdate(Box win);
static void drawFell(Box win);
// Drawing ----------------------------------------------------------------------------------
static float itemHeight(const Item *i) {
    return i->line ? F(9) : i->head ? F(28) : pop.kind == P_PALETTE ? F(38) : F(33);
}
static void drawItem(int i, Box b) {
    Item *it = pop.item + i;
    U key = KEY(K_ITEM, i);
    if (it->line) {
        gfxFill((Box){b.l + F(8), b.t + F(4), b.r - F(8), b.t + F(4) + 1}, contrast ? ink.line : 0xff40376f);
        return;
    }
    if (it->head) {
        text((Box){b.l + F(12), b.t + F(4), b.r, b.b}, it->label, type.fineStrong, ink.dim, TEXT_LEFT);
        return;
    }
    Zone *z = zone(key, b, it->label, AS_MENU);
    z->off = it->off;
    z->on = it->check;
    int here = pop.cur == i && !it->off, lit = contrast && here;
    if (here)
        gfxRound((Box){b.l + F(5), b.t + 1, b.r - F(5), b.b - 1}, F(6),
                 it->danger && !contrast ? fade(ink.rose, .20f) : ink.select);
    Ink c = it->off ? ink.dim : it->danger ? on(ink.rose, lit) : on(ink.text, lit);
    float x = b.l + F(14), y = (b.t + b.b) / 2;
    int slot = pop.kind != P_SUGGEST && !(pop.kind == P_FILTER && !it->icon);
    if (it->icon)
        glyph(x + F(8), y, it->icon, type.icon,
              it->danger ? c : it->off ? ink.dim
              : it->cmd == CMD_FIND_TYPE_SET ? on(contrast ? ink.text : fileGlyphColor(it->icon), lit)
              : pop.kind == P_FILTER && it->cmd == CMD_TOKEN && it->arg < FAMILIES ? on(familyInk[it->arg], lit)
              : on(contrast ? ink.text : ink.violet, lit));
    if (slot || it->icon)
        x += F(28);
    float w = *it->hint ? gfxWidth(it->hint, -1, type.fine) : 0;
    if (it->check) {
        glyph(b.r - F(20), y, L"\xe73e", type.icon, on(ink.sun, lit));
        b.r -= F(22);
    }
    text((Box){x, b.t, b.r - w - F(26), b.b}, it->label, pop.kind == P_SUGGEST && it->cmd == CMD_TERM ? type.strong : type.body, c, TEXT_LEFT);
    text((Box){x, b.t, b.r - F(14), b.b}, it->hint, type.fine, on(ink.dim, lit), TEXT_RIGHT);
}
static void drawDialog(Box win) {
    float w = min(F(560), wide(win) - F(40)), pad = F(26);
    float body = gfxWrap(pop.body, -1, (Box){0, 0, w - 2 * pad, 0}, type.body, 0, 0);
    float note = *pop.note ? gfxWrap(pop.note, -1, (Box){0, 0, w - 2 * pad, 0}, type.fine, 0, 0) + F(12) : 0;
    float h = F(66) + body + note + F(82), x = (win.l + win.r - w) / 2, y = max(F(20), (win.b - h) * .40f);
    pop.box = (Box){x, y, x + w, y + h};
    sheet(pop.box, F(14));
    WCHAR all[4300];
    swprintf(all, len(all), L"%ls. %ls %ls", pop.title, pop.body, pop.note);
    zone(KEY(K_POPUP, 0), pop.box, keep(all), AS_DIALOG);
    text((Box){x + pad, y + F(18), x + w - pad, y + F(54)}, pop.title, type.figure, pop.danger ? ink.rose : ink.text, TEXT_LEFT);
    y += F(64);
    gfxWrap(pop.body, -1, (Box){x + pad, y, x + w - pad, 0}, type.body, ink.text, 1);
    y += body + F(12);
    if (note)
        gfxWrap(pop.note, -1, (Box){x + pad, y, x + w - pad, 0}, type.fine, ink.soft, 1);
    float right = x + w - pad, top = pop.box.b - F(60);
    for (int i = pop.count; i--;) { // "No" is item 0 and sits on the right, where Enter lands.
        int at = pop.count - 1 - i;
        Item *it = pop.item + at;
        float bw = max(F(96), gfxWidth(it->label, -1, type.strong) + F(40));
        Box b = {right - bw, top, right, top + F(38)};
        U key = KEY(K_ITEM, at);
        if (it->danger) {
            zone(key, b, it->label, AS_BUTTON);
            gfxRound(b, F(8), fade(ink.rose, .10f + .25f * warmth(key)));
            gfxOutline(b, F(8), 1, ink.rose);
            text(b, it->label, type.body, contrast ? ink.text : 0xffffc2cd, TEXT_CENTER);
        } else
            button(key, b, NULL, it->label, at ? PLAIN : SOLID, -1, 0);
        if (pop.cur == at)
            ring(grow4(b, F(3), F(3)), F(10));
        right -= bw + F(12);
    }
}
static void drawPopup(Box win) {
    popupZone = modal() ? zoneCount : 0;
    if (!pop.kind)
        return;
    int centered = pop.kind == P_PALETTE || pop.kind == P_CONFIRM || pop.kind == P_NOTICE || pop.kind == P_REVIEW || pop.kind == P_UPDATE || pop.kind == P_FELL;
    if (centered)
        gfxFill(win, contrast ? ink.night : 0x99070512);
    if (pop.kind == P_CONFIRM || pop.kind == P_NOTICE) {
        drawDialog(win);
        return;
    }
    if (pop.kind == P_REVIEW) {
        drawSweep(win);
        return;
    }
    if (pop.kind == P_FELL) {
        drawFell(win);
        return;
    }
    if (pop.kind == P_UPDATE) {
        drawUpdate(win);
        return;
    }
    float head = pop.kind == P_PALETTE ? F(58) : pop.kind == P_PLACE ? F(54) : 0, all = F(12) + head;
    for (int i = 0; i < pop.count; i++)
        all += itemHeight(pop.item + i);
    float w = pop.kind == P_PALETTE ? F(620) : pop.kind == P_SUGGEST ? wide(pop.anchor) : pop.kind == P_PLACE ? F(460)
              : pop.kind == P_MENU ? F(320) : pop.kind == P_HEALTH ? F(360) : pop.count && pop.item[pop.count - 1].cmd == CMD_SINCE_PICK ? F(340) : F(250);
    w = min(w, wide(win) - F(24));
    if (pop.kind == P_HEALTH)
        all = F(20) + gfxWrap(pop.body, -1, (Box){0, 0, w - F(36), 0}, type.body, 0, 0) + F(14);
    if (!pop.count && pop.kind == P_PALETTE)
        all += F(44);
    float x = pop.anchor.l, y = pop.anchor.b + F(6), limit = win.b - F(12);
    if (pop.kind == P_PALETTE)
        x = (win.l + win.r - w) / 2, y = min(F(96), tall(win) * .12f), all = min(all, F(500));
    x = max(F(8), min(x, win.r - w - F(8)));
    if (y + all > limit && !centered) {
        if (pop.kind == P_MENU || pop.kind == P_HEALTH) // Flip above the pointer, then slide.
            y = pop.anchor.t - all - F(6) > F(8) ? pop.anchor.t - all - F(6) : max(F(8), limit - all);
    }
    float h = min(all, limit - y);
    pop.box = (Box){x, y, x + w, y + h};
    if (motion && pop.kind != P_PLACE && !centered) { // Unroll from the control that opened it.
        float t = (float)((frameTime - pop.start) / 130);
        if (t < 1) {
            moving = 1;
            h *= .55f + .45f * ease(t);
        }
    }
    Box b = {x, y, x + w, y + h};
    sheet(b, F(10));
    Zone *z = zone(KEY(K_POPUP, 0), pop.box, pop.kind == P_PALETTE ? L"Commands" : pop.kind == P_PLACE ? L"Location" : L"Menu", AS_DIALOG);
    z->tab = 0;
    if (pop.kind == P_HEALTH) {
        gfxWrap(pop.body, -1, (Box){x + F(18), y + F(16), x + w - F(18), 0}, type.body, ink.text, 1);
        z->name = pop.body;
        return;
    }
    if (head) {
        Box f = {b.l + F(10), b.t + F(10), b.r - F(10), b.t + head - F(4)};
        gfxRound(f, F(8), ink.field);
        gfxOutline(f, F(8), 1, contrast ? ink.line : 0xff5a4c98);
        glyph(f.l + F(18), (f.t + f.b) / 2, pop.kind == P_PALETTE ? L"\xe721" : L"\xe8b7", type.icon, ink.violet);
    }
    float at = y + head + F(6);
    if (pop.cur >= 0 && pop.cur < pop.top)
        pop.top = pop.cur;
    for (;;) { // Scroll until the current item fits.
        float sum = at;
        for (int i = pop.top; i <= pop.cur; i++)
            sum += itemHeight(pop.item + i);
        if (pop.cur < 0 || sum <= pop.box.b - F(4) || pop.top >= pop.cur)
            break;
        pop.top++;
    }
    gfxPushClip((Box){b.l, at - F(2), b.r, b.b - F(4)});
    pop.shown = 0;
    for (int i = pop.top; i < pop.count && at < b.b - F(6); i++) {
        float ih = itemHeight(pop.item + i);
        drawItem(i, (Box){b.l, at, b.r, at + ih});
        at += ih;
        if (at <= pop.box.b)
            pop.shown++;
    }
    gfxPopClip();
    if (!pop.count)
        text((Box){b.l, at, b.r, b.b}, L"No command matches", type.body, ink.soft, TEXT_CENTER);
}
