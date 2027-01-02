// The window around the results: title band, search row, filter bar, panes and footer.
static float split = .44f; // Width of the tree next to the map.
static struct {
    Box win, search, bar, list, crumbs, map, types, foot, grip, pane;
    float head;
} at;
static Scene bandScene;
static float renewedPart(void);
static const WCHAR *refreshReason(int method);
static volatile LONG refreshMethod;
static float drawOffer(Box win);
static void drawSettings(Box win);
static double tipAt;
static POINT mouse;

// A short message in the footer, also raised for screen readers.
static void say(const WCHAR *s) {
    lstrcpynW(said, s, len(said));
    saidAt = now();
    SetTimer(app, 6, 5000, NULL);
    announce(KEY(K_FACT, 2));
    redraw();
}
static void layout(void) {
    RECT r;
    GetClientRect(app, &r);
    float w = (float)r.right, h = (float)r.bottom, m = F(16);
    at.win = (Box){0, 0, w, h};
    at.head = F(108);
    at.foot = (Box){0, h - F(50), w, h};
    float units = F(150), views = F(w < F(1060) ? 270 : 584);
    at.search = (Box){m, F(54), w - m - units - views - F(20), F(96)};
    if (!testing && (findActive || page == 1))
        at.search.r = w - m - F(332);
    at.bar = (Box){m, at.head + F(6), w - m, at.head + F(44)};
    float top = at.bar.b + F(6), bottom = at.foot.t - F(2);
    at.list = at.map = at.types = at.crumbs = at.grip = at.pane = (Box){0};
    if (view == V_LIST) {
        int side = w > F(980);
        float right = side ? w - m - F(304) : w - m;
        at.list = (Box){m, top, right, bottom};
        if (side)
            at.types = (Box){right + F(12), top, w - m, bottom};
    } else if (view == V_TREES) {
        float left = floorf(m + (w - 2 * m) * split);
        at.list = (Box){m, top, left - F(6), bottom};
        at.grip = (Box){left - F(6), top, left + F(6), bottom};
        at.pane = (Box){left + F(6), top, w - m, bottom};
    } else {
        float left = m;
        if (view != V_MAP) {
            left = floorf(m + (w - 2 * m) * split);
            at.list = (Box){m, top, left - F(6), bottom};
            at.grip = (Box){left - F(6), top, left + F(6), bottom};
            left += F(6);
        }
        float types = bottom - top > F(420) ? F(view == V_MAP ? 102 : 154) : 0;
        at.crumbs = (Box){left, top, w - m, top + F(34)};
        at.map = (Box){left, top + F(36), w - m, bottom - (types ? types + F(10) : 0)};
        if (types)
            at.types = (Box){left, bottom - types, w - m, bottom};
    }
    UINT flags = SWP_NOACTIVATE | SWP_NOZORDER;
    int show = !settingsOpen && (!page || (!testing && (findActive || page == 1))) && !modal();
    SetWindowPos(edit, NULL, (int)(at.search.l + F(42)), (int)(at.search.t + F(11)),
                 (int)max(20, wide(at.search) - F(80)), D(21), flags | (show ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));
    if (pop.kind == P_PLACE || pop.kind == P_PALETTE) {
        float pw = min(pop.kind == P_PLACE ? F(460) : F(620), w - F(24));
        float x = pop.kind == P_PLACE ? max(F(8), min(pop.anchor.l, w - pw - F(8))) : (w - pw) / 2;
        float y = pop.kind == P_PLACE ? pop.anchor.b + F(6) : min(F(96), h * .12f);
        SetWindowPos(field, NULL, (int)(x + F(46)), (int)(y + F(pop.kind == P_PLACE ? 20 : 22)), (int)(pw - F(66)), D(21), flags);
    }
}
static void showPage(int to) {
    if (modal())
        closePopup();
    pop.kind = P_NONE;
    page = to;
    hot = pressed = 0;
    KillTimer(app, 2);
    if (page == 1) {
        drivesList();
        dropScene(&liveScene);
    } else
        dropScene(&homeScene);
    if (page == 2)
        startLive();
    else if (!page)
        dropScene(&liveScene);
    layout();
    if (!testing && !settingsOpen) {
        SetFocus(page && !findActive ? app : edit);
        focusKey = page == 1 ? KEY(K_LIST, 1) : page == 2 ? KEY(K_CMD, CMD_STOP) : !page && view == V_DIFF ? KEY(K_LIST, 3) : !page && view == V_CLEAN ? KEY(K_LIST, 4) : !page && view == V_TREES ? KEY(K_LIST, 6) : 0;
    }
    redraw();
}

// Pieces -----------------------------------------------------------------------------------
static void drawCaption(Box win) {
    static const WCHAR *icons[] = {L"\xe921", L"\xe922", L"\xe8bb"}, *names[] = {L"Minimize", L"Maximize", L"Close"};
    for (int i = 0; i < 3; i++) {
        U key = KEY(K_CMD, CMD_MIN + i);
        Box b = {win.r - F(46) * (3 - i), 0, win.r - F(46) * (2 - i), F(34)};
        zone(key, b, i == 1 && IsZoomed(app) ? L"Restore" : names[i], AS_BUTTON)->tab = 0;
        float heat = warmth(key);
        if (heat > 0)
            gfxFill(b, contrast ? ink.select : i == 2 ? fade(0xffc42b3a, heat) : fade(0xffffffff, .14f * heat));
        glyph((b.l + b.r) / 2, (b.t + b.b) / 2, i == 1 && IsZoomed(app) ? L"\xe923" : icons[i], type.iconSmall,
              on(ink.text, heat > 0));
    }
}
// How old the results are, and how far a refresh has come. Saved results always say so here.
static void drawAge(Box b) {
    WCHAR s[160], ago[40];
    if (!db.born || wide(b) < F(90))
        return;
    agoText(db.born, ago);
    int part = refreshing ? (int)(renewedPart() * 100) : waiting ? 100 : 0, old = db.stale && !refreshing && !waiting;
    if (db.stale)
        swprintf(s, len(s), refreshing ? L"Saved scan, %ls. Refreshing" : waiting ? L"Saved scan, %ls. Refresh ready" : L"Saved scan, %ls. Not refreshed", ago);
    else if (refreshing)
        swprintf(s, len(s), refreshMethod > 0 && !quickAccepted(refreshMethod) ? L"Full scan %d%%" : L"Refreshing", part);
    else
        swprintf(s, len(s), L"Scanned %ls", ago);
    zone(KEY(K_FACT, 5), b, keep(s), AS_TEXT);
    // Keep the words readable whatever the sky does behind them.
    float w = min(wide(b), gfxWidth(s, -1, type.fineStrong) + F(24));
    Box plate = {b.l, b.t + F(4), b.l + w, b.b - F(4)};
    gfxRound(plate, F(8), contrast ? ink.night : 0xc81c1739);
    text((Box){plate.l + F(12), plate.t, plate.r - F(4), plate.b}, s, type.fineStrong, contrast ? ink.text : old ? ink.ember : db.stale ? ink.sun : ink.soft, TEXT_LEFT);
    if (refreshing)
        meter((Box){plate.l + F(12), plate.b - F(5), plate.r - F(12), plate.b - F(2)}, part / 100.f, ink.sun);
}
static void drawTop(Box win) {
    if (!page || settingsOpen)
        scene(&bandScene, (Box){0, 0, win.r, at.head}, .60f, 1, .34f);
    emblem(F(28), F(24), F(13));
    text((Box){F(48), F(4), F(130), F(42)}, L"Luma", type.mark, ink.text, TEXT_LEFT);
    WCHAR v[24], shownVersion[28], spokenVersion[80];
    swprintf(shownVersion, len(shownVersion), L"v%ls", versionText(up.own, v));
    swprintf(spokenVersion, len(spokenVersion), L"Luma version %ls, open Updates settings", v);
    U versionKey = KEY(K_CMD, CMD_UPDATES);
    Box versionBox = {F(110), F(8), F(110) + gfxWidth(shownVersion, -1, type.fineStrong) + F(18), F(40)};
    zone(versionKey, versionBox, keep(spokenVersion), AS_BUTTON);
    float heat = warmth(versionKey);
    if (heat > 0 || pressed == versionKey)
        gfxRound(versionBox, F(8), contrast ? ink.select : fade(ink.violet, pressed == versionKey ? .32f : .18f * heat));
    text(versionBox, shownVersion, type.fineStrong, contrast && heat > 0 ? sys(COLOR_HIGHLIGHTTEXT) : ink.soft, TEXT_CENTER);
    if (focused(versionKey))
        ring(grow4(versionBox, F(2), F(2)), F(10));
    button(KEY(K_CMD, CMD_SETTINGS), (Box){win.r - F(186), F(1), win.r - F(152), F(33)},
           L"\xe713", L"Settings (Ctrl+,)", SOLID, -1, 0);
    float free_ = drawOffer(win);
    if (page || settingsOpen)
        return;
    // Where the results come from. Opens drives, earlier folders and a path box.
    float x = versionBox.r + F(10);
    // A long path must leave room for the age of the results next to it, see drawAge.
    float room_ = free_ - x - F(54);
    float w = min(gfxWidth(db.root, -1, type.body) + F(66), max(room_ - F(240), min(F(120), room_ - F(92))));
    Box place = {x, F(8), x + w, F(40)};
    U key = KEY(K_CMD, CMD_PLACE);
    WCHAR shown[300], spoken[340];
    if (!PathCompactPathExW(shown, db.root, (UINT)max(12, min(290, (w - F(60)) / F(7))), 0))
        *shown = 0;
    swprintf(spoken, len(spoken), L"Location: %ls", shown);
    zone(key, place, keep(spoken), AS_BUTTON);
    gfxRound(place, F(8), contrast ? ink.night : blend(0xff1c1739, ink.lifted, warmth(key)));
    if (contrast)
        gfxOutline(place, F(8), 1, ink.line);
    glyph(place.l + F(18), F(24), L"\xeda2", type.icon, ink.violet);
    text((Box){place.l + F(34), place.t, place.r - F(26), place.b}, shown, type.body, ink.text, TEXT_LEFT);
    glyph(place.r - F(16), F(24), L"\xe70d", type.iconSmall, ink.soft);
    if (focused(key))
        ring(grow4(place, F(2), F(2)), F(10));
    Box again_ = {place.r + F(8), F(8), place.r + F(42), F(40)};
    if (refreshing)
        button(KEY(K_CMD, CMD_STOP), again_, L"\xe71a", L"Stop refreshing", SOLID, -1, stop != 0);
    else
        button(KEY(K_CMD, CMD_RESCAN), again_, L"\xe72c", L"Refresh (F5)", SOLID, -1, 0);
    drawAge((Box){again_.r + F(12), F(6), free_, F(42)});
}
static Box searchBox(void) { return at.search; }
static void drawSearch(void) {
    Box b = at.search;
    int active = GetFocus() == edit || pop.kind == P_SUGGEST;
    gfxRound(b, F(10), ink.field);
    gfxOutline(b, F(10), active ? F(2) : 1, active ? ink.violet : contrast ? ink.line : 0xff4b4080);
    glyph(b.l + F(22), (b.t + b.b) / 2, L"\xe721", type.icon, active ? ink.violet : ink.soft);
    WCHAR q[1024];
    int n = GetWindowTextW(edit, q, len(q));
    if (modal())
        text((Box){b.l + F(43), b.t, b.r - F(40), b.b}, n ? q : L"Search names, kinds, sizes and dates", type.body,
             n ? ink.text : ink.dim, TEXT_LEFT);
    if (n)
        button(KEY(K_CMD, CMD_CLEAR), (Box){b.r - F(36), b.t + F(6), b.r - F(6), b.b - F(6)}, L"\xe711", L"Clear search (Esc)", GHOST, -1, 0);
    if (!testing && (findActive || page == 1)) {
        WCHAR scope[40] = L"All local drives";
        if (findDrive >= 0)
            swprintf(scope, len(scope), L"Drive %c:", 'A' + findDrive);
        button(KEY(K_CMD, CMD_FIND_SCOPE), (Box){b.r + F(8), b.t, b.r + F(148), b.b}, L"\xe70d", keep(scope), SOLID, -1, 0);
        button(KEY(K_CMD, CMD_FILTER_KIND), (Box){b.r + F(156), b.t, b.r + F(292), b.b}, L"\xe70d", findTypes[findType], SOLID, -1, 0);
        if (findType != FIND_ALL)
            button(KEY(K_CMD, CMD_FIND_TYPE_SET), (Box){b.r + F(296), b.t, b.r + F(332), b.b}, L"\xe711", L"Everything", GHOST, -1, 0);
        return;
    }
    // Views and units.
    static const WCHAR *names[] = {L"Tree", L"Map", L"List", L"Changes", L"Cleanup", L"Worktrees"}, *icons[] = {L"\xe8b7", L"\xe809", L"\xe8fd", L"\xe81c", L"\xe74c", L"\xe8f1"};
    float cell = F(at.win.r < F(1060) ? 45 : 94), more = at.win.r < F(1060) ? 0 : F(20), x = b.r + F(10);
    Box group = {x, b.t, x + VIEWS * cell + more, b.b};
    gfxRound(group, F(10), contrast ? ink.night : 0xf21c1739);
    if (contrast)
        gfxOutline(group, F(10), 1, ink.line);
    for (int i = 0; i < VIEWS; i++)
        button(KEY(K_CMD, CMD_VIEW_TREE + i), (Box){x + i * cell + F(3), b.t + F(4), x + (i + 1) * cell + (i == V_TREES ? more : 0) - F(3), b.b - F(4)},
               icons[i], names[i], GHOST, view == i, 0);
    x = group.r + F(10);
    button(KEY(K_CMD, CMD_UNITS), (Box){x, b.t, at.win.r - F(16), b.b}, L"\xe8ab", logical ? L"Logical size" : L"Size on disk", SOLID, -1, 0);
}
static float chip(U key, float x, const WCHAR *label, int active, int menu) {
    float w = gfxWidth(label, -1, active ? type.strong : type.body) + F(menu ? 42 : 24);
    Box b = {x, at.bar.t + F(3), x + w, at.bar.b - F(3)};
    Zone *z = zone(key, b, keep(label), AS_TOGGLE);
    z->on = active;
    float heat = warmth(key);
    int lit = contrast && (active || heat > 0);
    gfxRound(b, tall(b) / 2, contrast ? lit ? ink.select : ink.night : active ? 0xff46378c : blend(ink.raised, ink.lifted, heat));
    if (active || contrast)
        gfxOutline(b, tall(b) / 2, 1, contrast ? ink.line : ink.violet);
    text((Box){b.l + F(12), b.t, b.r, b.b}, label, active ? type.strong : type.body, on(ink.text, lit), TEXT_LEFT);
    if (menu)
        glyph(b.r - F(16), (b.t + b.b) / 2, L"\xe70d", type.iconSmall, on(ink.soft, lit));
    if (focused(key))
        ring(grow4(b, F(2), F(2)), tall(b) / 2 + F(2));
    return b.r + F(8);
}
static void drawBar(void) {
    if (view == V_TREES) {
        drawGladeBar(at.bar);
        return;
    }
    WCHAR q[1024], t[80], label[100];
    GetWindowTextW(edit, q, len(q));
    float x = at.bar.l, room = at.bar.r - F(190);
    if (view == V_DIFF || (pastCount && view != V_LIST && view != V_CLEAN && !db.stopped && !db.limited)) {
        WCHAR day[40], ago[40];
        int i = basePast();
        if (i >= 0) {
            dayText(pasts[i].born, day, 40);
            agoText(pasts[i].born, ago);
            swprintf(label, len(label), view == V_DIFF ? L"Since %ls, %ls" : L"Changes since %ls", day, ago);
            // In the tree and the map this chip turns the marks on and off. Here it chooses the scan.
            x = chip(KEY(K_CMD, view == V_DIFF ? CMD_SINCE : CMD_MARKS), x, label, view == V_DIFF || marks, view == V_DIFF);
            gfxFill((Box){x + F(2), at.bar.t + F(10), x + F(3), at.bar.b - F(10)}, ink.line);
            x += F(12);
        }
    }
    if (cleanMarks && view != V_DIFF && view != V_CLEAN && view != V_LIST) {
        x = chip(KEY(K_CMD, CMD_CLEAN_MARKS), x, L"Cleanup marks", 1, 0);
        gfxFill((Box){x + F(2), at.bar.t + F(10), x + F(3), at.bar.b - F(10)}, ink.line);
        x += F(12);
    }
    for (int m = findActive ? 1 : 0; m < 3; m++) {
        static const WCHAR *names[] = {L"Kind", L"Size", L"Date"};
        int active = groupToken(q, T_WHAT + m, t, len(t));
        const WCHAR *plain = t;
        if (!wcsncmp(t, L"kind:", 5) || !wcsncmp(t, L"type:", 5))
            plain = t + 5;
        swprintf(label, len(label), active ? L"%ls: %ls" : L"%ls", names[m], plain);
        if (!testing && m == 0 && !active)
            wcscpy(label, findTypes[findType]);
        x = chip(KEY(K_CMD, CMD_FILTER_KIND + m), x, label, active, 1);
    }
    if (findActive) {
        x = chip(KEY(K_CMD, CMD_FIND_SORT), x, L"Best match", !findOrder, 0);
        return;
    }
    gfxFill((Box){x + F(2), at.bar.t + F(10), x + F(3), at.bar.b - F(10)}, ink.line);
    x += F(12);
    for (int i = 0; i < 4; i++) {
        float w = gfxWidth(quick[i].name, -1, type.strong) + F(24);
        if (x + w > room)
            break;
        x = chip(KEY(K_CMD, CMD_QUICK) + ((i + 1) << 16), x, quick[i].name, quickActive(i), 0);
    }
    WCHAR n[40], s[100];
    if (*q && !busy) {
        U shown = tree ? matchCount : db.hits;
        swprintf(s, len(s), shown == 1 ? L"%ls match" : L"%ls matches", countText(shown, n));
        zone(KEY(K_FACT, 3), (Box){room, at.bar.t, at.bar.r, at.bar.b}, keep(s), AS_TEXT);
        text((Box){max(x, room), at.bar.t, at.bar.r - F(4), at.bar.b}, s, type.strong, ink.ember, TEXT_RIGHT);
    } else if (!*q) {
        text((Box){max(x, room), at.bar.t, at.bar.r - F(4), at.bar.b}, L"Ctrl+K for commands", type.fine, ink.dim, TEXT_RIGHT);
    }
}
static void drawCrumbs(void) {
    Box b = at.crumbs;
    U stack[64];
    int n = 0;
    for (U id = mapRoot; n < 63; id = parentId(id)) {
        stack[n++] = id;
        if (!id)
            break;
    }
    WCHAR name[300], size[40];
    float width[64], sum = 0, right = b.r - F(view == V_MAP ? 112 : 120), room = right - b.l - F(90);
    for (int i = 0; i < n; i++) {
        displayName(stack[i], name, len(name));
        width[i] = min(F(220), gfxWidth(name, -1, type.strong) + F(14));
        sum += width[i] + F(16);
    }
    int from = n - 1;
    while (from > 0 && sum > room)
        sum -= width[from] + F(16), from--;
    float x = b.l;
    if (from < n - 1) {
        button(KEY(K_CRUMB, stack[from + 1]), (Box){x, b.t + F(3), x + F(28), b.b - F(3)}, L"\xe712", L"Up to a parent folder", GHOST, -1, 0);
        x += F(32);
    }
    for (int i = from; i >= 0; i--) {
        displayName(stack[i], name, len(name));
        Box c = {x, b.t + F(3), min(x + width[i], right), b.b - F(3)};
        U key = KEY(K_CRUMB, stack[i]);
        Zone *z = zone(key, c, keep(name), AS_LINK);
        z->on = !i;
        if (warmth(key) > 0 && i)
            gfxRound(c, F(6), contrast ? ink.select : fade(ink.violet, .22f * warmth(key)));
        text((Box){c.l + F(7), c.t, c.r, c.b}, name, i ? type.body : type.strong,
             on(i ? ink.soft : ink.text, warmth(key) > 0 && i), TEXT_LEFT);
        if (focused(key))
            ring(c, F(6));
        x = c.r;
        if (i) {
            glyph(x + F(8), (b.t + b.b) / 2, L"\xe76c", type.iconSmall, ink.dim);
            x += F(16);
        }
    }
    bytes(metric()[mapRoot], size);
    if (x + F(80) < right)
        text((Box){x + F(8), b.t, right, b.b}, size, type.body, ink.ember, TEXT_LEFT);
    button(KEY(K_CMD, CMD_MAP_FULL), (Box){right + F(4), b.t + F(2), b.r, b.b - F(2)}, view == V_MAP ? L"\xe73f" : L"\xe740",
           view == V_MAP ? L"Show tree" : L"Full map", GHOST, -1, 0);
}
static void drawFoot(Box win) {
    Box b = at.foot;
    static WCHAR path_[CAP];
    WCHAR s[CAP + 200], a[40], z[40], n[40];
    float x = b.l + F(18), y = (b.t + b.b) / 2, right = b.r - F(16);
    // Scan health sits at the far right in every view.
    int partial = db.limited || db.stopped || db.errors;
    if (partial)
        wcscpy(s, db.stopped ? L"Stopped early" : L"Partial scan");
    else
        swprintf(s, len(s), L"%ls items", countText(db.n - 1 - removedCount, n));
    float w = gfxWidth(s, -1, type.body) + F(46);
    button(KEY(K_CMD, CMD_HEALTH), (Box){right - w, b.t + F(8), right, b.b - F(8)}, partial ? L"\xe7ba" : L"\xe73e",
           keep(s), partial ? PLAIN : GHOST, -1, 0);
    right -= w + F(8);
    if (refreshing) {
        if (refreshMethod > 0 && !quickAccepted(refreshMethod))
            swprintf(s, len(s), L"Scanning everything. %ls", refreshReason(refreshMethod));
        else
            wcscpy(s, L"Checking the NTFS journal for changed folders.");
        zone(KEY(K_FACT, 2), (Box){x, b.t, right, b.b}, keep(s), AS_TEXT);
        text((Box){x, b.t, right, b.b}, s, type.strong, ink.sun, TEXT_LEFT);
        return;
    }
    if (frameTime - saidAt < 5000 && *said) {
        zone(KEY(K_FACT, 2), (Box){x, b.t, right, b.b}, said, AS_TEXT);
        text((Box){x, b.t, right, b.b}, said, type.strong, ink.sun, TEXT_LEFT);
        return;
    }
    if (view == V_TREES) {
        const Tree *t = chosenTree();
        text((Box){x, b.t, right, b.b}, t ? t->path : L"Luma only reads here until you confirm what to remove.", t ? type.strong : type.body, t ? ink.text : ink.dim, TEXT_LEFT);
        return;
    }
    if (!pickedCount || busy) {
        if (!busy && view == V_DIFF && trendGone && change.ready && trendAt < trendCount) {
            const Step *g = change.step + trendLine(trendAt)->step;
            pathThen(trendLine(trendAt)->step, path_, len(path_));
            bytes(g->was, a);
            swprintf(s, len(s), L"No longer here. It used %ls on disk.", a);
            text((Box){x, b.t + F(7), right, b.t + F(26)}, path_, type.strong, ink.text, TEXT_LEFT);
            text((Box){x, b.t + F(25), right, b.t + F(43)}, s, type.fine, ink.soft, TEXT_LEFT);
            zone(KEY(K_FACT, 4), (Box){x, b.t, right, b.b}, keep(s), AS_TEXT);
        } else if (!busy)
            text((Box){x, b.t, right, b.b}, L"Select an item to see its details and actions.", type.body, ink.dim, TEXT_LEFT);
        return;
    }
    int root = isPicked(0), roomy = win.r > F(1080);
    const struct {
        U cmd;
        const WCHAR *icon, *name;
        float w;
    } acts[] = {{RECYCLE_ITEMS, L"\xe74d", L"Recycle...", 114},
                {COPY_PATHS, L"\xe8c8", pickedCount > 1 ? L"Copy paths" : L"Copy path", 116},
                {REVEAL_ITEMS, L"\xe838", L"Show in Explorer", 160}};
    for (int i = view == V_CLEAN; i < 3; i++) { // Cleanup removes through its own review only.
        float bw = F(roomy ? acts[i].w : 40);
        button(KEY(K_CMD, acts[i].cmd), (Box){right - bw, b.t + F(8), right, b.b - F(8)}, acts[i].icon, acts[i].name, PLAIN, -1, !i && root);
        right -= bw + F(6);
    }
    if (pickedCount > 1)
        button(KEY(K_CMD, CMD_CLEAR_PICKS), (Box){right - F(roomy ? 84 : 40), b.t + F(8), right, b.b - F(8)}, L"\xe711", L"Clear", GHOST, -1, 0),
            right -= F(roomy ? 92 : 48);
    bytes(pickedBytes, a);
    if (pickedCount > 1) {
        swprintf(s, len(s), L"%ls selected", countText(pickedCount, n));
        float sw = gfxWidth(s, -1, type.medium);
        text((Box){x, b.t, right, b.b}, s, type.medium, ink.text, TEXT_LEFT);
        text((Box){x + sw + F(14), b.t, right, b.b}, a, type.figure, ink.ember, TEXT_LEFT);
        swprintf(s, len(s), L"%ls selected, %ls in total", n, a);
        zone(KEY(K_FACT, 4), (Box){x, b.t, right, b.b}, keep(s), AS_TEXT);
        return;
    }
    U id = focusId;
    int kin = db.kin ? db.kin[id] : OTHER, folder = (db.par[id] & DIR) != 0;
    glyph(x + F(9), y, folder ? L"\xe8b7" : familyIcon(kin), type.icon, folder ? ink.violet : familyInk[kin]);
    WCHAR *path = s;
    if (!full(id, path))
        *path = 0;
    text((Box){x + F(28), b.t + F(7), right - F(8), b.t + F(26)}, path, type.strong, ink.text, TEXT_LEFT);
    bytes(db.disk[id], a);
    bytes(db.size[id], z);
    ageText(db.when[id], n);
    WCHAR more[60] = L"", line[700], count[40];
    if (folder)
        swprintf(more, 60, db.files[id] == 1 ? L"%ls file,  " : L"%ls files,  ", countText(db.files[id], count));
    U names_ = namesOf(&db, id), owner = ownerOf(&db, id);
    if (names_ > 1) {
        // One file, several names. Say where its space counts, because only one row carries it.
        bytes(db.disk[owner], a);
        swprintf(line, len(line), L"%ls shared by %u names (hard links),  %ls logical,  changed %ls", a, names_, z, n);
        if (owner != id && full(owner, path_)) {
            WCHAR brief[90];
            if (PathCompactPathExW(brief, path_, 80, 0))
                swprintf(line, len(line), L"%ls shared by %u names (hard links),  counted at %ls", a, names_, brief);
        }
    } else {
        static U askedId = ALL, askedCount;
        static Q askedBorn, elsewhere;
        if (folder && (askedId != id || askedCount != removedCount || askedBorn != db.born)) {
            elsewhere = sharedElsewhere(&db, id);
            askedId = id;
            askedCount = removedCount;
            askedBorn = db.born;
        }
        int k = swprintf(line, len(line), L"%ls on disk,  ", a);
        if (folder && elsewhere) {
            bytes(elsewhere, a);
            k += swprintf(line + k, len(line) - k, L"%ls more counted at other names of the same files,  ", a);
        }
        swprintf(line + k, len(line) - k, L"%ls logical,  %lschanged %ls", z, more, n);
    }
    text((Box){x + F(28), b.t + F(25), right - F(8), b.t + F(43)}, line, type.fine, ink.soft, TEXT_LEFT);
    zone(KEY(K_FACT, 4), (Box){x, b.t, right, b.b}, keep(line), AS_TEXT);
}
// Hover details for a map tile, or the name of an icon-only button.
static void drawTip(Box win) {
    if (pop.kind || pressed || !hot || busy)
        return;
    if (KIND(hot) == K_FIND_ROW && findResults && ARG(hot) < (U)findResults->count && frameTime - tipAt >= 480) {
        Zone *z = findZone(hot);
        if (!z)
            return;
        FindRow *row = findResults->row + ARG(hot);
        float w = min(win.r - F(24), max(F(300), gfxWidth(row->name, -1, type.body) + F(24)));
        float x = max(F(12), min(win.r - w - F(12), mouse.x));
        float lines = gfxWrap(row->name, -1, (Box){0, 0, w - F(24), 0}, type.body, 0, 0);
        float h = lines + F(33);
        float y = z->box.b + h + F(8) < win.b ? z->box.b + F(4) : max(F(4), z->box.t - h - F(4));
        Box b = {x, y, x + w, y + h};
        sheet(b, F(7));
        gfxWrap(row->name, -1, (Box){x + F(12), y + F(6), b.r - F(12), b.b}, type.body, ink.text, 1);
        text((Box){x + F(12), y + lines + F(8), b.r - F(12), b.b - F(3)}, row->folder, type.fine, ink.soft, TEXT_LEFT);
        return;
    }
    if (KIND(hot) == K_CMD || KIND(hot) == K_BAR) {
        Zone *z = findZone(hot);
        if (!z || !z->name || frameTime - tipAt < 480 || (KIND(hot) == K_CMD && wide(z->box) >= F(48)))
            return;
        float w = gfxWidth(z->name, -1, type.fine) + F(20), x = max(F(4), min((z->box.l + z->box.r - w) / 2, win.r - w - F(4)));
        float y = z->box.b + F(38) < win.b ? z->box.b + F(6) : z->box.t - F(34);
        Box b = {x, y, x + w, y + F(28)};
        sheet(b, F(6));
        text(b, z->name, type.fine, ink.text, TEXT_CENTER);
        return;
    }
    if (KIND(hot) != K_TILE || (int)ARG(hot) >= tileCount || zoom.start || frameTime - tipAt < 240)
        return; // Wait for the pointer to rest, so crossing the map stays calm.
    Tile *t = tiles + ARG(hot);
    U id = t->id;
    WCHAR title[1024], where[CAP], a[44], b[40], line[8][120];
    int rest = t->kind == REST, n = 0, folder = (db.par[id] & DIR) != 0;
    if (rest)
        swprintf(title, len(title), L"%ls smaller items", countText(t->count, a));
    else
        displayName(id, title, len(title));
    if (!full(rest ? id : id ? parentId(id) : 0, where))
        *where = 0;
    if (!rest) {
        bytes(db.disk[id], a);
        bytes(db.size[id], b);
        swprintf(line[n++], 120, L"%ls on disk,  %ls logical", a, b);
        Q up = metric()[parentId(id)], all = metric()[0];
        swprintf(line[n++], 120, L"%.1f%% of its folder,  %.1f%% of the scan", up ? 100. * metric()[id] / up : 0., all ? 100. * metric()[id] / all : 0.);
        if (folder)
            swprintf(line[n++], 120, db.files[id] == 1 ? L"%ls file" : L"%ls files", countText(db.files[id], a));
        if (namesOf(&db, id) > 1)
            swprintf(line[n++], 120, L"Space shared by %u names of this file", namesOf(&db, id));
        long long amount;
        int state = showsChange() ? changeOf(id, &amount) : SAME;
        if (state != SAME) {
            signedBytes(amount, a);
            dayText(change.past.h.born, b, 40);
            swprintf(line[n++], 120, state == UNREAD ? L"Only one of the two scans could read it" : L"%ls %ls since %ls", stateName(state), a, b);
        }
        int sug = showsClean() ? findOf(id) : -1;
        if (sug >= 0)
            labelOf(clean.find + sug, line[n++], 120);
        else if (showsClean() && cleanWays && bit(cleanWays, id))
            wcscpy(line[n++], L"Holds cleanup suggestions");
        dateText(db.when[id], a, 40);
        ageText(db.when[id], b);
        swprintf(line[n++], 120, *a ? L"Changed %ls,  %ls" : L"No date known", b, a);
        wcscpy(line[n++], folder ? L"Double-click to zoom in" : L"Click to select, right-click for actions");
    } else
        wcscpy(line[n++], L"Too small to draw one by one. Zoom in to see more.");
    float w = max(F(250), min(F(420), gfxWidth(title, -1, type.strong) + F(36)));
    float h = F(58) + n * F(19), x = mouse.x + F(18), y = mouse.y + F(20);
    if (x + w > win.r - F(8))
        x = max(F(8), mouse.x - w - F(12));
    if (y + h > win.b - F(8))
        y = max(F(8), mouse.y - h - F(12));
    Box box = {x, y, x + w, y + h};
    sheet(box, F(10));
    int kin = db.kin ? db.kin[id] : OTHER;
    gfxRound((Box){x + F(14), y + F(14), x + F(18), y + F(46)}, F(2), rest ? ink.dim : familyInk[kin]);
    text((Box){x + F(28), y + F(9), x + w - F(12), y + F(30)}, title, type.strong, ink.text, TEXT_LEFT);
    WCHAR brief[80];
    if (!PathCompactPathExW(brief, where, (UINT)min(78, (w - F(40)) / F(6.3f)), 0))
        *brief = 0;
    text((Box){x + F(28), y + F(29), x + w - F(12), y + F(48)}, brief, type.fine, ink.dim, TEXT_LEFT);
    for (int i = 0; i < n; i++)
        text((Box){x + F(28), y + F(51) + i * F(19), x + w - F(12), y + F(70) + i * F(19)}, line[i], type.fine,
             i == n - 1 ? ink.violet : ink.soft, TEXT_LEFT);
}
static void drawResults(Box win) {
    gfxFill(win, ink.night);
    drawTop(win);
    drawSearch();
    drawBar();
    if (view != V_TREES)
        lightTypes();
    if (view == V_DIFF)
        drawTrend(at.list);
    else if (view == V_CLEAN)
        drawTidy(at.list);
    else if (view == V_TREES)
        drawGlade(at.list), drawPane(at.pane);
    else if (view != V_MAP)
        drawList(at.list); // Before the map, so a screen reader meets the results first.
    if (view != V_LIST && view != V_TREES) {
        drawCrumbs();
        drawMap(at.map);
    }
    if (wide(at.types) > 0 && view == V_DIFF)
        drawLegend(at.types), ringR = 0;
    else if (wide(at.types) > 0 && view == V_CLEAN)
        drawTidyLegend(at.types), ringR = 0;
    else if (wide(at.types) > 0)
        drawTypes(at.types, view == V_LIST);
    else
        ringR = 0;
    if (view != V_MAP && view != V_LIST) {
        U key = KEY(K_SPLIT, 0);
        zone(key, at.grip, NULL, AS_GRAPHIC);
        float y = (at.grip.t + at.grip.b) / 2, x = (at.grip.l + at.grip.r) / 2, heat = pressed == key ? 1 : warmth(key);
        gfxRound((Box){x - F(1.5f), y - F(22) - F(20) * heat, x + F(1.5f), y + F(22) + F(20) * heat}, F(1.5f),
                 blend(ink.line, ink.violet, heat));
    }
    drawFoot(win);
}
// Shown for the moment it takes to read a saved scan.
static void drawOpening(Box win) {
    gfxFill(win, ink.night);
    text((Box){0, win.b / 2 - F(30), win.r, win.b / 2 + F(10)}, L"Opening the saved scan", type.figure, ink.text, TEXT_CENTER);
    zone(KEY(K_FACT, 8), win, L"Opening the saved scan", AS_TEXT);
}
static void paint(HDC dc, const RECT *dirty) {
    RECT c;
    GetClientRect(app, &c);
    if (!gfxBegin(dc, c.right, c.bottom, dirty))
        return;
    frameTime = now();
    zoneCount = popupZone = wordsUsed = 0;
    moving = 0;
    Box win = {0, 0, (float)c.right, (float)c.bottom};
    if (settingsOpen) {
        gfxFill(win, ink.night);
        drawTop(win);
        drawSettings(win);
    } else if (findActive) {
        gfxFill(win, ink.night);
        drawTop(win);
        drawSearch();
        int oldView = view;
        view = V_LIST;
        drawBar();
        view = oldView;
        drawFindRows((Box){F(16), at.bar.b, win.r - F(16), win.b - F(12)});
    } else if (page == 1) {
        drawHome(win);
        if (!testing)
            drawSearch();
    }
    else if (page == 2)
        drawLive(win);
    else if (page == 3)
        drawOpening(win);
    else
        drawResults(win);
    if (page && !findActive && !settingsOpen)
        drawTop(win);
    drawTip(win);
    drawCaption(win);
    drawPopup(win);
    gfxEnd();
    announceNow();
    if (moving)
        SetTimer(app, 4, page == 2 ? 33 : USER_TIMER_MINIMUM, NULL);
    else
        KillTimer(app, 4);
}
