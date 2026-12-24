// The Cleanup view: suggestions by category, largest first, with a tray for what is ticked. The map and the tree
// carry the same marks. Nothing here changes a file. sweep.h reviews and removes.
enum { AT_HEAD, AT_ITEM, AT_MORE };
typedef struct {
    BYTE kind, group;
    U find;     // AT_ITEM: index into clean.find.
    float y, h; // Without scaling, from the top of the list.
} TidyRow;
static TidyRow *tidy;
static U tidyCount, tidyAt;
static float tidyScroll, tidyTall; // Unscaled.
static Box tidyBody;
static BYTE tidyOpen[GROUPS]; // 0: the first five. 1: all. 2: closed.
static int cleanMarks;        // Also mark suggestions in the tree and on the map.
static int treeLate;          // The tree has not followed the choice made here yet.
static int cleanTried;        // The worker could not finish. Do not ask again for this index.
static struct {
    U count;
    Q frees, stays;
} ticks;
static int tidyOwn;   // The user has ticked or cleared something, so Luma no longer selects by itself.
static Q *heldTicks; // Paths of ticked items while the index is replaced.
static U heldTickCount;
static Q cleanedSpace; // Moved to the bin since this scan.
static U cleanedItems;

static void pointTo(U id);
static int showsClean(void) { return clean.ready && (view == V_CLEAN || (cleanMarks && view != V_DIFF)); }
static int needsClean(void) { return (view == V_CLEAN || cleanMarks) && !clean.ready && !cleanTried; }
static int removable(const Find *f) { return f->rule < R_MANAGED; }
static Ink cleanInk(const Find *f) {
    return contrast ? ink.text : !removable(f) ? 0xff8f9be8 : f->safe ? 0xff7fd6a4 : ink.sun;
}
static const WCHAR *cleanIcon(const Find *f) { return !removable(f) ? L"\xe770" : f->safe ? L"\xe72c" : L"\xe7b3"; }
static const WCHAR *briefLabel(const Find *f) { return !removable(f) ? L"Windows" : f->safe ? L"Recreatable" : L"Look closer"; }
static const WCHAR *spokenLabel(const Find *f) { return !removable(f) ? L"managed by Windows" : f->safe ? L"can be recreated" : L"needs a closer look"; }
// Why nothing can be removed right now, or NULL.
static const WCHAR *sweepBlocked(void) {
    return db.stopped || db.limited ? L"This scan is not complete. Scan again to remove anything."
           : db.stale ? refreshing || waiting ? L"This is a saved scan. Removing unlocks when the refresh has confirmed it."
                                              : L"This is a saved scan. Press F5 to refresh it before removing anything."
           : rescan ? L"A new scan is about to start." : NULL;
}
static U tickedIds(U *out) {
    U n = 0;
    for (U i = 0; i < clean.n; i++)
        if (clean.find[i].ticked)
            out[n++] = clean.find[i].id;
    return n;
}
static void tallyTicks(void) {
    U *ids = malloc((clean.n + 1ull) * 4);
    ZeroMemory(&ticks, sizeof ticks);
    if (ids && (ticks.count = tickedIds(ids)) != 0)
        ticks.frees = reclaim(ids, ticks.count, &ticks.stays);
    free(ids);
    if (showsClean())
        mapStale = 1;
    redraw();
}
static U safeLeft(void) { // What can be recreated and is not ticked.
    U n = 0;
    for (U i = 0; i < clean.n; i++)
        n += clean.find[i].safe && removable(clean.find + i) && !clean.find[i].ticked;
    return n;
}
// Selects what can be recreated, and never anything that needs a closer look. Nothing is removed before the review.
static void tickSafe(void) {
    for (U i = 0; i < clean.n; i++)
        if (clean.find[i].safe && removable(clean.find + i))
            clean.find[i].ticked = 1;
    tallyTicks();
}
static void offerSafe(void) { // When Cleanup opens, and again after a refresh, until the user chooses.
    if (view == V_CLEAN && clean.ready && !tidyOwn)
        tickSafe();
}
static int tidyFits(const Find *f) { return !matched || bit(matched, f->id); }
static void listTidy(void) {
    free(tidy);
    tidy = NULL;
    tidyCount = 0;
    tidyTall = 0;
    if (!clean.ready || !(tidy = malloc((clean.n + 2 * GROUPS + 1) * sizeof(TidyRow))))
        return;
    U was = focusId;
    int found = 0;
    for (U i = 0; i < clean.n;) {
        int g = clean.find[i].group, shown = 0, fit = 0;
        U end = i;
        while (end < clean.n && clean.find[end].group == g)
            fit += tidyFits(clean.find + end++);
        if (fit) {
            tidy[tidyCount++] = (TidyRow){AT_HEAD, g, i, tidyTall, 44};
            tidyTall += 44;
        }
        for (U k = i; k < end && tidyOpen[g] != 2; k++) {
            if (!tidyFits(clean.find + k))
                continue;
            if (!tidyOpen[g] && shown == 5 && fit > 6 && !matched) {
                tidy[tidyCount++] = (TidyRow){AT_MORE, g, k, tidyTall, 32};
                tidyTall += 32;
                break;
            }
            if (clean.find[k].id == was && !found)
                tidyAt = tidyCount, found = 1;
            tidy[tidyCount++] = (TidyRow){AT_ITEM, g, k, tidyTall, 66};
            tidyTall += 66;
            shown++;
        }
        i = end;
    }
    if (tidyAt >= tidyCount)
        tidyAt = tidyCount ? tidyCount - 1 : 0;
}
static float tidyPage(void) { return tall(tidyBody) / F(1); }
static void scrollTidy(float y) {
    tidyScroll = max(0, min(y, tidyTall - tidyPage()));
    redraw();
}
static void showTidyRow(void) {
    if (tidyAt >= tidyCount || tidyPage() < 40)
        return;
    TidyRow *r = tidy + tidyAt;
    if (r->y < tidyScroll)
        scrollTidy(r->y);
    else if (r->y + r->h > tidyScroll + tidyPage())
        scrollTidy(r->y + r->h - tidyPage());
}
static void pickTidy(U row) {
    if (busy || row >= tidyCount)
        return;
    tidyAt = row;
    showTidyRow();
    announce(KEY(K_CLEAN, row));
    if (tidy[row].kind == AT_ITEM)
        pointTo(clean.find[tidy[row].find].id);
    else
        clearPicks();
    redraw();
}
static void openTidy(int g, int how) {
    tidyOpen[g] = (BYTE)how;
    clearPicks();
    listTidy();
    for (U i = 0; i < tidyCount; i++)
        if (tidy[i].kind == AT_HEAD && tidy[i].group == g)
            tidyAt = i;
    scrollTidy(tidyScroll);
    showTidyRow();
}
// How many items of a category that are on show can be ticked, and are.
static void groupTicks(int g, U *can, U *on_) {
    *can = *on_ = 0;
    for (U i = 0; i < clean.n; i++) {
        const Find *f = clean.find + i;
        if (f->group == g && removable(f) && tidyFits(f))
            ++*can, *on_ += f->ticked;
    }
}
static void sayTicks(const WCHAR *first) {
    WCHAR s[200], size[40];
    bytes(ticks.frees, size);
    if (ticks.count)
        swprintf(s, len(s), L"%ls. %u ticked, %ls would be freed", first, ticks.count, size);
    else
        swprintf(s, len(s), L"%ls. Nothing is ticked", first);
    say(s);
}
static void tickRow(U row) {
    if (busy || row >= tidyCount)
        return;
    TidyRow *r = tidy + row;
    if (r->kind == AT_MORE)
        return;
    int on_ = 0;
    if (r->kind == AT_HEAD || removable(clean.find + r->find))
        tidyOwn = 1;
    if (r->kind == AT_HEAD) {
        U can, had;
        groupTicks(r->group, &can, &had);
        on_ = had < can;
        for (U i = 0; i < clean.n; i++)
            if (clean.find[i].group == r->group && removable(clean.find + i) && tidyFits(clean.find + i))
                clean.find[i].ticked = (BYTE)on_;
    } else if (removable(clean.find + r->find))
        on_ = clean.find[r->find].ticked ^= 1;
    else
        return;
    tallyTicks();
    sayTicks(on_ ? L"Added to cleanup" : L"Removed from cleanup");
}
static void openSettings(U i) {
    if (i >= clean.n || removable(clean.find + i))
        return;
    if ((INT_PTR)ShellExecuteW(app, L"open", knowns[clean.find[i].known].settings, NULL, NULL, SW_SHOWNORMAL) <= 32)
        say(L"Windows could not open its storage settings.");
}
// Keeping up with the index --------------------------------------------------------------------
// Remembers the ticks by path and drops the list, because entries move to other numbers or go away.
static void loseClean(void) {
    U n = 0;
    if (clean.ready && tidyOwn) {
        free(heldTicks);
        heldTicks = malloc((clean.n + 1ull) * 8);
        for (U i = 0; heldTicks && i < clean.n; i++)
            if (clean.find[i].ticked && !bit(removed, clean.find[i].id))
                heldTicks[n++] = pathKey(&db, clean.find[i].id);
        heldTickCount = n;
    }
    dropClean(&clean);
    free(cleanWays);
    cleanWays = NULL;
    free(tidy);
    tidy = NULL;
    tidyCount = 0;
    cleanTried = 0;
}
static void resetClean(void) {
    loseClean();
    free(heldTicks);
    heldTicks = NULL;
    heldTickCount = cleanedItems = tidyAt = 0;
    tidyOwn = 0;
    cleanedSpace = 0;
    tidyScroll = 0;
    ZeroMemory(tidyOpen, sizeof tidyOpen);
    ZeroMemory(&ticks, sizeof ticks);
}
static void takeClean(Clean *c) {
    dropClean(&clean);
    clean = *c;
    ZeroMemory(c, sizeof *c);
    cleanTried = !clean.ready;
    free(cleanWays);
    cleanWays = clean.ready ? calloc((db.n + 7) / 8, 1) : NULL;
    for (U i = 0; cleanWays && i < clean.n; i++)
        for (U up = clean.find[i].id; up;) {
            up = parentId(up);
            if (bit(cleanWays, up))
                break;
            mark(cleanWays, up);
        }
    for (U i = 0; i < clean.n && heldTickCount; i++) {
        Q key = pathKey(&db, clean.find[i].id);
        for (U k = 0; k < heldTickCount && removable(clean.find + i); k++)
            if (heldTicks[k] == key)
                clean.find[i].ticked = 1;
    }
    free(heldTicks);
    heldTicks = NULL;
    heldTickCount = 0;
    mapDirty = 1;
    listTidy();
    tallyTicks();
    offerSafe();
}
// For the right-click menu, which needs the answer at once. Takes about 20 ms per million entries.
static int cleanNow(void) {
    if (!clean.ready && !busy && !cleanTried) {
        Clean c;
        findClean(&c);
        takeClean(&c);
    }
    return clean.ready;
}
// The suggestion around one picked item, or -1. Somebody who clicks a file in the map often means its folder.
static int aroundPick(void) {
    U id = 0;
    int k = pickedCount == 1 && pickedIds(&id, 1) ? findOf(id) : -1;
    return k >= 0 && clean.find[k].id != id && removable(clean.find + k) ? k : -1;
}
static void tickPicked(int on_) {
    U n = 0;
    int around = aroundPick();
    if (around >= 0)
        clean.find[around].ticked = (BYTE)on_, n++;
    for (U i = 0; i < clean.n; i++)
        if (isPicked(clean.find[i].id) && removable(clean.find + i))
            clean.find[i].ticked = (BYTE)on_, n++;
    if (!n)
        return;
    tidyOwn = 1;
    tallyTicks();
    sayTicks(on_ ? L"Added to cleanup" : L"Removed from cleanup");
}

// Drawing ----------------------------------------------------------------------------------------
static void drawTick(U key, Box b, const WCHAR *name, int state, int off, int lit) { // state: 0 off, 1 on, 2 some.
    Zone *z = zone(key, grow4(b, F(8), F(8)), name, AS_TOGGLE);
    z->tab = 0;
    z->on = state == 1;
    z->off = off;
    Ink edge = off ? ink.dim : on(state ? ink.ember : blend(ink.soft, ink.text, warmth(key)), lit);
    if (state && !contrast)
        gfxRound(b, F(4), ink.ember);
    gfxOutline(b, F(4), F(1.5f), edge);
    if (state)
        glyph((b.l + b.r) / 2, (b.t + b.b) / 2, state == 1 ? L"\xe73e" : L"\xe738", type.iconSmall, contrast ? edge : ink.onEmber);
}
static void placeText(U id, WCHAR *out, int cap, float room_) {
    static WCHAR path[CAP];
    *out = 0;
    if (!full(id, path))
        return;
    const WCHAR *p = path + min(wcslen(path), wcslen(db.root));
    while (*p == '\\')
        p++;
    // Keep the end: a hundred folders are called node_modules, but the project before it is unique.
    const WCHAR *last = PathFindFileNameW(p);
    int long_ = (int)wcslen(p) > cap - 4;
    if (long_)
        p += wcslen(p) - (cap - 4);
    for (const WCHAR *cut = p; cut && cut < last; cut = wcschr(cut + 1, '\\')) {
        swprintf(out, cap, cut == p && !long_ ? L"%ls" : L"\x2026%ls", cut);
        if (gfxWidth(out, -1, type.strong) <= room_)
            return;
    }
    // Part of the folder above still says more than the name alone.
    int n = (int)wcslen(p), most = min(n, (int)max(12, room_ / F(7.6f)));
    swprintf(out, cap, most < n ? L"\x2026%ls" : L"%ls", p + n - most);
}
static void drawTidyRow(U i, Box r) {
    TidyRow *v = tidy + i;
    U key = KEY(K_CLEAN, i);
    int here = i == tidyAt, on_ = here && (v->kind != AT_ITEM || (clean.find[v->find].id == focusId && pickedCount == 1));
    float heat = warmth(key), mid = (r.t + r.b) / 2;
    Box plate = {r.l + F(5), r.t + F(1), r.r - F(9), r.b - F(1)};
    if (on_)
        gfxRound(plate, F(6), ink.select);
    else if (heat > 0)
        gfxRound(plate, F(6), contrast ? ink.select : blend(ink.panel, ink.raised, heat));
    int lit = on_ || (contrast && heat > 0);
    if (focused(KEY(K_LIST, 4)) && here)
        ring(plate, F(6));
    WCHAR s[900], a[60], b[60], name[420], label[200], why[300];
    float left = r.l + F(48), right = r.r - F(20);
    Box tick = {r.l + F(18), mid - F(8), r.l + F(34), mid + F(8)};
    if (v->kind == AT_HEAD) {
        int g = v->group;
        U can, had;
        groupTicks(g, &can, &had);
        bytes(clean.sum[g], a);
        swprintf(b, 60, clean.count[g] == 1 ? L"1 item" : L"%u items", clean.count[g]);
        swprintf(s, len(s), L"%ls, %ls, %ls, category", groups[g].name, b, a);
        Zone *z = zone(key, r, keep(s), AS_ROW);
        z->on = on_;
        if (can) {
            swprintf(s, len(s), L"All in %ls", groups[g].name);
            drawTick(KEY(K_TICK, i), tick, keep(s), had == can ? 1 : had ? 2 : 0, 0, lit);
        } else
            glyph((tick.l + tick.r) / 2, mid, groups[g].icon, type.icon, on(ink.violet, lit));
        text((Box){left, r.t, right - F(180), r.b}, groups[g].name, type.medium, on(ink.text, lit), TEXT_LEFT);
        float w = gfxWidth(a, -1, type.medium);
        text((Box){right - F(120), r.t, right - F(22), r.b}, a, type.medium, on(ink.ember, lit), TEXT_RIGHT);
        text((Box){right - F(250), r.t, right - F(36) - w, r.b}, b, type.fine, on(ink.soft, lit), TEXT_RIGHT);
        glyph(right - F(6), mid, tidyOpen[g] == 2 ? L"\xe76c" : L"\xe70d", type.iconSmall, on(ink.soft, lit));
        return;
    }
    if (v->kind == AT_MORE) {
        U rest = 0;
        for (U k = v->find; k < clean.n && clean.find[k].group == v->group; k++)
            rest++;
        swprintf(s, len(s), L"Show %u more", rest);
        zone(key, r, keep(s), AS_ROW)->on = on_;
        text((Box){left, r.t, right, r.b}, s, type.strong, on(ink.violet, lit), TEXT_LEFT);
        return;
    }
    const Find *f = clean.find + v->find;
    bytes(f->disk, a);
    ageText(db.when[f->id], b);
    labelOf(f, label, len(label));
    whyIs(f, why, len(why));
    placeText(f->id, name, len(name), right - F(90) - left);
    swprintf(s, len(s), L"%ls, %ls, %ls, %ls. %ls. Changed %ls%ls", name, whatIs(f), a, label, why, b, f->ticked ? L". Ticked" : L"");
    Zone *z = zone(key, r, keep(s), AS_ROW);
    z->on = on_;
    Ink tone = on(cleanInk(f), lit);
    if (removable(f)) {
        swprintf(s, len(s), L"Tick %ls", name);
        drawTick(KEY(K_TICK, i), tick, keep(s), f->ticked, 0, lit);
    } else {
        glyph((tick.l + tick.r) / 2, mid, cleanIcon(f), type.icon, tone);
        Box go = {right - F(150), r.t + F(30), right, r.t + F(58)};
        button(KEY(K_PAGE, v->find), go, NULL, L"Windows settings", PLAIN, -1, 0);
        findZone(KEY(K_PAGE, v->find))->tab = 0; // Enter on the row does the same.
    }
    text((Box){left, r.t + F(5), right - F(84), r.t + F(26)}, name, type.strong, on(ink.text, lit), TEXT_LEFT);
    text((Box){right - F(84), r.t + F(5), right, r.t + F(26)}, a, type.strong, on(ink.text, lit), TEXT_RIGHT);
    float end = removable(f) ? right - F(104) : right - F(160);
    glyph(left + F(6), r.t + F(34), cleanIcon(f), type.iconSmall, tone);
    text((Box){left + F(18), r.t + F(24), end, r.t + F(44)}, label, type.fineStrong, tone, TEXT_LEFT);
    if (removable(f))
        text((Box){right - F(130), r.t + F(24), right, r.t + F(44)}, b, type.fine, on(ink.soft, lit), TEXT_RIGHT);
    swprintf(s, len(s), L"%ls. %ls", whatIs(f), why);
    text((Box){left, r.t + F(41), removable(f) ? right : end, r.t + F(61)}, s, type.fine, on(ink.soft, lit), TEXT_LEFT);
}
static void drawTray(Box b) {
    gfxFill((Box){b.l + F(12), b.t, b.r - F(12), b.t + 1}, ink.line);
    const WCHAR *stop_ = sweepBlocked();
    WCHAR s[200], size[40];
    float right = b.r - F(14), y = b.t + F(11), h = F(36);
    button(KEY(K_CMD, CMD_REVIEW), (Box){right - F(104), y, right, y + h}, NULL, L"Clean up...", PRIMARY, -1, !ticks.count || stop_ || busy);
    right -= F(112);
    if (ticks.count) {
        button(KEY(K_CMD, CMD_UNTICK), (Box){right - F(72), y, right, y + h}, NULL, L"Clear", GHOST, -1, 0);
        right -= F(80);
    }
    if (safeLeft() && right - b.l > F(ticks.count ? 330 : 230)) {
        button(KEY(K_CMD, CMD_TICK_SAFE), (Box){right - F(100), y, right, y + h}, NULL, L"Select safe", GHOST, -1, busy);
        right -= F(108);
    }
    bytes(ticks.frees, size);
    if (ticks.count)
        swprintf(s, len(s), L"%u ticked, frees %ls", ticks.count, size);
    else
        wcscpy(s, L"Nothing is ticked");
    int slim = gfxWidth(s, -1, type.strong) > right - b.l - F(20);
    if (slim && ticks.count)
        swprintf(s, len(s), L"%ls ticked", size);
    const WCHAR *line = stop_ ? stop_ : !ticks.count ? L"Tick items or a category. You review them first."
                        : ticks.stays && !ticks.frees ? L"Their space is shared with files that stay." : slim ? L"To the Recycle Bin" : !tidyOwn ? L"What can be recreated is selected. You review it first." : L"Everything goes to the Recycle Bin.";
    if (gfxWidth(line, -1, type.fine) > right - b.l - F(20) && !stop_ && ticks.count)
        line = L"You review it first.";
    text((Box){b.l + F(20), b.t + F(9), right, b.t + F(31)}, s, type.strong, ticks.count ? ink.ember : ink.text, TEXT_LEFT);
    text((Box){b.l + F(20), b.t + F(29), right, b.t + F(49)}, line, type.fine, stop_ ? ink.sun : ink.soft, TEXT_LEFT);
    WCHAR both[420];
    swprintf(both, len(both), L"%ls. %ls", s, line);
    zone(KEY(K_FACT, 11), (Box){b.l, b.t, right, b.b}, keep(both), AS_TEXT);
}
static void drawTidy(Box b) {
    card(b, F(12));
    tidyBody = (Box){0};
    WCHAR s[300], a[60], c[60];
    if (!clean.ready) {
        if (cleanTried)
            drawTrendNote(b, L"\xe7ba", L"Not enough memory", L"Luma could not look for suggestions. Close some programs and scan again.", CMD_RESCAN, L"Scan again");
        else
            text(b, L"Looking for suggestions...", type.body, ink.soft, TEXT_CENTER);
        return;
    }
    Q safe = 0, look = 0;
    U gone = 0;
    for (U i = 0; i < clean.n; i++)
        if (removable(clean.find + i))
            *(clean.find[i].safe ? &safe : &look) += clean.find[i].disk, gone++;
    if (!clean.n || (!gone && cleanedItems)) {
        bytes(cleanedSpace, a);
        if (cleanedItems) {
            swprintf(s, len(s), L"%u item%ls went to the Recycle Bin. Empty it to get %ls back.", cleanedItems, cleanedItems == 1 ? L"" : L"s", a);
            drawTrendNote(b, L"\xe73e", L"All clean", s, 0, NULL);
        } else if (db.stopped || db.limited)
            drawTrendNote(b, L"\xe7ba", L"Nothing found so far", L"This scan was stopped early. Scan the whole location to see everything.", CMD_RESCAN, L"Scan again");
        else
            drawTrendNote(b, L"\xe73e", L"Nothing to clean up here", L"No caches, build output, old temporary files or installers of 1 MiB or more were found in this location.", 0, NULL);
        return;
    }
    bytes(safe + look, a);
    if (gone)
        swprintf(s, len(s), L"%ls may be worth removing", a);
    else
        wcscpy(s, L"Only Windows can clean up here");
    int font = gfxWidth(s, -1, type.figure) < wide(b) - F(40) ? type.figure : type.medium;
    text((Box){b.l + F(20), b.t + F(8), b.r - F(16), b.t + F(42)}, s, font, ink.text, TEXT_LEFT);
    zone(KEY(K_FACT, 10), (Box){b.l, b.t, b.r, b.t + F(68)}, keep(s), AS_TEXT);
    bytes(safe, a);
    bytes(look, c);
    U little = 0;
    for (int g = 0; g < GROUPS; g++)
        little += clean.tinies[g];
    int n = gone ? swprintf(s, len(s), L"%ls can be recreated, %ls needs a closer look", a, c)
                 : swprintf(s, len(s), L"Open its storage settings to remove these");
    if (little)
        swprintf(s + n, len(s) - n, L". %u under 1 MiB not listed", little);
    text((Box){b.l + F(20), b.t + F(40), b.r - F(16), b.t + F(62)}, s, type.fine, ink.soft, TEXT_LEFT);
    gfxFill((Box){b.l + F(12), b.t + F(67), b.r - F(12), b.t + F(67) + 1}, ink.line);
    Box tray = {b.l, b.b - F(58), b.r, b.b};
    tidyBody = (Box){b.l, b.t + F(70), b.r, tray.t - F(2)};
    if (!tidyCount) {
        drawTrendNote(tidyBody, L"\xe721", L"No suggestion matches this search", L"Press Esc to clear the search and see every suggestion.", 0, NULL);
        drawTray(tray);
        return;
    }
    tidyScroll = max(0, min(tidyScroll, tidyTall - tidyPage()));
    Zone *z = zone(KEY(K_LIST, 4), tidyBody, L"Suggestions by category", AS_LIST);
    z->tab = 1;
    gfxPushClip(tidyBody);
    for (U i = 0; i < tidyCount; i++) {
        float y = tidyBody.t + F(tidy[i].y - tidyScroll), h = F(tidy[i].h);
        if (y + h <= tidyBody.t || y >= tidyBody.b)
            continue;
        int first = zoneCount;
        drawTidyRow(i, (Box){b.l, y, b.r, y + h});
        for (int k = first; k < zoneCount; k++) { // Half a row at the edge must not take clicks outside the list.
            zones[k].box.t = max(zones[k].box.t, tidyBody.t);
            zones[k].box.b = min(zones[k].box.b, tidyBody.b);
        }
    }
    gfxPopClip();
    if (tidyTall > tidyPage()) {
        float h = tall(tidyBody), y = tidyBody.t + h * tidyScroll / tidyTall;
        gfxRound((Box){b.r - F(7), y, b.r - F(4), y + max(F(24), h * tidyPage() / tidyTall)}, F(1.5f), contrast ? ink.text : 0xff5a5088);
    }
    drawTray(tray);
}
// Under the map: what the colors mean.
static void drawTidyLegend(Box b) {
    card(b, F(12));
    if (!clean.ready)
        return;
    static const Find kinds_[] = {{.safe = 1}, {.safe = 0}, {.rule = R_MANAGED}};
    static const WCHAR *names[] = {L"Can be recreated", L"Needs a closer look", L"Managed by Windows"};
    Q sum[3] = {0};
    for (U i = 0; i < clean.n; i++)
        sum[!removable(clean.find + i) ? 2 : clean.find[i].safe ? 0 : 1] += clean.find[i].disk;
    Box in = {b.l + F(16), b.t + F(10), b.r - F(16), b.b - F(8)};
    WCHAR s[160], a[40];
    text((Box){in.l, in.t, in.r, in.t + F(20)}, L"Suggestions on the map", type.strong, ink.text, TEXT_LEFT);
    float cell = wide(in) / 3, top = in.t + F(32);
    for (int i = 0; i < 3; i++) {
        Box c = {in.l + i * cell, top, in.l + (i + 1) * cell - F(6), top + F(42)};
        glyph(c.l + F(8), c.t + F(11), cleanIcon(kinds_ + i), type.iconSmall, cleanInk(kinds_ + i));
        text((Box){c.l + F(20), c.t, c.r, c.t + F(22)}, names[i], type.fine, ink.soft, TEXT_LEFT);
        bytes(sum[i], a);
        text((Box){c.l + F(20), c.t + F(18), c.r, c.t + F(42)}, a, type.medium, ink.text, TEXT_LEFT);
        swprintf(s, len(s), L"%ls, %ls", names[i], a);
        zone(KEY(K_FACT, 30 + i), c, keep(s), AS_TEXT);
    }
    if (top + F(66) < b.b)
        text((Box){in.l, top + F(48), in.r, top + F(68)}, L"Everything else stays gray. A suggestion is not a verdict, you decide.", type.fine, ink.dim, TEXT_LEFT);
}
