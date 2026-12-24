// The Changes view: a headline, the changes from largest to smallest, and the map in the same colors.
// With marks on, the tree and the map show changes too.
static U trendAt;       // The current row.
static int trendTop, trendFit, trendGone; // trendGone: the current row no longer exists on disk.
static Box trendBody;
static Q trendFrom;     // The comparison being prepared or shown.
static int trendAsked, trendDue;
static int *trendRow;  // Shown rows, as numbers into change.line.
static U trendCount;

static int comparing(void) { return marks || view == V_DIFF; }
static Ink changeInk(int state) {
    if (contrast)
        return ink.text;
    return state == GREW ? ink.ember : state == ADDED ? ink.sun : state == SHRANK ? 0xff7fb8ff : state == GONE ? 0xff8f9be8 : ink.dim;
}
static const WCHAR *changeIcon(int state) {
    return state == GREW ? L"\xe74a" : state == SHRANK ? L"\xe74b" : state == ADDED ? L"\xe710" : state == GONE ? L"\xe711" : L"\xe7ba";
}
static void signedBytes(long long v, WCHAR *out) {
    WCHAR s[40];
    bytes(size64(v), s);
    swprintf(out, 44, L"%ls%ls", v > 0 ? L"+" : v < 0 ? L"\x2212" : L"", s);
}
// "today 14:05", "yesterday", "17 Dec" or "17 Dec 2024".
static void dayText(Q when, WCHAR *out, int cap) {
    FILETIME utc = {(DWORD)when, (DWORD)(when >> 32)}, local;
    SYSTEMTIME s, t;
    WCHAR hour[20] = L"";
    *out = 0;
    GetLocalTime(&t);
    if (!FileTimeToLocalFileTime(&utc, &local) || !FileTimeToSystemTime(&local, &s))
        return;
    if (s.wYear == t.wYear && s.wMonth == t.wMonth && s.wDay == t.wDay) {
        GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &s, NULL, hour, len(hour));
        swprintf(out, cap, L"today %ls", hour);
    } else
        GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &s, s.wYear == t.wYear ? L"d MMM" : L"d MMM yyyy", out, cap, NULL);
}
// How long ago, for the age of a scan.
static void agoText(Q when, WCHAR *out) {
    Q t = fileClock(), minutes = t > when ? (t - when) / 600000000u : 0;
    if (minutes < 1)
        wcscpy(out, L"just now");
    else if (minutes < 60)
        swprintf(out, 40, minutes == 1 ? L"1 minute ago" : L"%llu minutes ago", minutes);
    else if (minutes < 1440)
        swprintf(out, 40, minutes < 120 ? L"1 hour ago" : L"%llu hours ago", minutes / 60);
    else if (minutes < 60 * 1440)
        swprintf(out, 40, minutes < 2880 ? L"1 day ago" : L"%llu days ago", minutes / 1440);
    else
        swprintf(out, 40, L"%llu months ago", minutes / 43200);
}
// Works out whether a view needs a comparison that is not there. request() then hands it to the worker.
static int planChange(void) {
    if (!comparing() || page || db.stopped || db.limited)
        return 0;
    int i = basePast();
    Q from = i < 0 ? 0 : pasts[i].born;
    if (from == trendFrom && trendAsked)
        return 0;
    trendFrom = from;
    trendAsked = 1;
    trendAt = trendTop = trendGone = 0;
    trendDue = from != 0;
    if (!from)
        dropChange(&change);
    return trendDue;
}
static void wantChange(void) {
    if (!busy && planChange())
        request(0);
}
static void resetTrend(void) {
    dropChange(&change);
    trendCount = 0;
    trendFrom = 0;
    trendAsked = trendDue = trendGone = 0;
    mapDirty = 1;
}
static const Line *trendLine(U row) { return change.line + trendRow[row]; }
static U trendId(U row) { return change.step[trendLine(row)->step].id; }
// The rows to show: all of them, or those that the search box matches.
static void listTrend(void) {
    free(trendRow);
    trendRow = NULL;
    trendCount = 0;
    if (!change.ready || !(trendRow = malloc((change.lines + 1) * sizeof(int))))
        return;
    for (int i = 0; i < change.lines; i++) {
        U step = change.line[i].step, id = change.step[step].id;
        int fits = 1;
        if (matched && id != ALL)
            fits = bit(matched, id) != 0;
        else if (matched) { // Something that is gone can only be found by its name.
            WCHAR path[1024];
            pathThen(step, path, len(path));
            fits = needleCount > 0;
            for (int k = 0; k < needleCount; k++)
                fits &= StrStrIW(path, needles[k]) != NULL;
        }
        if (fits)
            trendRow[trendCount++] = i;
    }
    // Keep the row of the selected item current.
    for (U r = 0; r < trendCount && !trendGone; r++)
        if (trendId(r) == focusId)
            trendAt = r;
    if (trendAt >= trendCount)
        trendAt = trendGone = 0;
}
static void showTrendRow(void) {
    if ((int)trendAt < trendTop)
        trendTop = trendAt;
    if ((int)trendAt >= trendTop + trendFit)
        trendTop = trendAt - trendFit + 1;
}
static void pickTrend(U row) {
    if (busy || !change.ready || row >= trendCount)
        return;
    trendAt = row;
    showTrendRow();
    U id = trendId(row);
    trendGone = id == ALL;
    announce(KEY(K_CHANGE, row));
    if (id != ALL)
        jumpTo(id);
    else { // Nothing on screen stands for it, so no action may reach another item.
        clearPicks();
        redraw();
    }
}
// The largest change in words: "Downloads is up 12 GiB since 17 Dec".
static void trendHeadline(WCHAR *out, int cap) {
    WCHAR path[1024], size[40], day[40];
    dayText(change.past.h.born, day, 40);
    if (!change.lines) {
        swprintf(out, cap, L"Nothing changed since %ls", day);
        return;
    }
    const Line *v = change.line;
    int state = change.step[v->step].state;
    pathThen(v->step, path, len(path));
    if (!*path)
        displayName(0, path, len(path));
    WCHAR *cut = wcsrchr(path, '\\'), *name = cut && cut[1] ? cut + 1 : path;
    bytes(size64(v->amount), size);
    if (!v->rest && (state == GONE || state == ADDED))
        swprintf(out, cap, state == GONE ? L"%.160ls is gone, %ls less since %ls" : L"%.160ls is new, %ls more since %ls", name, size, day);
    else
        swprintf(out, cap, L"%.160ls is %ls %ls since %ls", name, v->amount > 0 ? L"up" : L"down", size, day);
}
static const WCHAR *stateName(int s) {
    static const WCHAR *names[] = {L"same", L"grew", L"shrank", L"new", L"gone", L"not readable", L""};
    return names[s];
}
static void drawTrendRow(int i, Box r) {
    const Line *v = trendLine(i);
    const Step *s = change.step + v->step;
    int state = v->rest ? v->amount > 0 ? GREW : SHRANK : s->state, wideRow = wide(r) > F(430);
    U key = KEY(K_CHANGE, i);
    int here = (U)i == trendAt, on_ = here && (trendGone || (s->id == focusId && pickedCount == 1));
    float heat = warmth(key), y = (r.t + r.b) / 2;
    Box plate = {r.l + F(5), r.t + F(1), r.r - F(9), r.b - F(1)};
    if (on_)
        gfxRound(plate, F(6), ink.select);
    else if (heat > 0)
        gfxRound(plate, F(6), contrast ? ink.select : blend(ink.panel, ink.raised, heat));
    int lit = on_ || (contrast && heat > 0);
    if (focused(KEY(K_LIST, 3)) && here)
        ring(plate, F(6));
    WCHAR path[1024], name[300], line[400], a[44], was[40], is[40], say_[900];
    pathThen(v->step, path, len(path));
    WCHAR *cut = wcsrchr(path, '\\');
    if (*path)
        lstrcpynW(name, cut ? cut + 1 : path, len(name));
    else
        displayName(0, name, len(name));
    if (cut)
        *cut = 0;
    else
        wcscpy(path, *path ? L"Top level" : L"The whole location");
    if (v->rest)
        swprintf(line, len(line), L"Smaller changes inside");
    else
        lstrcpynW(line, path, len(line));
    signedBytes(v->amount, a);
    bytes(s->was, was);
    bytes(s->is, is);
    Ink tone = on(changeInk(state), lit);
    glyph(r.l + F(26), y, changeIcon(state), type.icon, tone);
    float right = r.r - F(20), w = F(wideRow ? 200 : 110);
    text((Box){r.l + F(48), r.t + F(4), right - w, y + F(3)}, name, s->folder ? type.strong : type.body, on(ink.text, lit), TEXT_LEFT);
    text((Box){r.l + F(48), y, right - w, r.b - F(3)}, line, type.fine, on(ink.soft, lit), TEXT_LEFT);
    text((Box){right - F(110), r.t + F(4), right, y + F(3)}, a, type.strong, tone, TEXT_RIGHT);
    WCHAR size[100];
    if (state == ADDED)
        wcscpy(size, change.past.h.least > 1 && s->is < 4 * change.past.h.least ? L"new or grew" : L"new");
    else if (state == GONE)
        wcscpy(size, L"gone");
    else if (v->rest)
        wcscpy(size, stateName(state));
    else
        swprintf(size, len(size), L"%ls \x2192 %ls", was, is);
    text((Box){right - F(170), y, right, r.b - F(3)}, size, type.fine, on(ink.soft, lit), TEXT_RIGHT);
    if (wideRow && change.most) {
        float part = (float)((double)size64(v->amount) / change.most);
        meter((Box){right - w, r.t + F(12), right - F(120), r.t + F(17)}, part, tone);
    }
    swprintf(say_, len(say_), L"%ls, %ls, %ls, %ls", name, stateName(state), a, line);
    Zone *z = zone(key, r, keep(say_), AS_ROW);
    z->on = on_;
}
// Every state in which there is nothing to list has its own words and, where one helps, a button.
static void drawTrendNote(Box b, const WCHAR *icon, const WCHAR *title, const WCHAR *body, U cmd, const WCHAR *label) {
    float y = (b.t + b.b) / 2 - F(40), x = (b.l + b.r) / 2, w = min(wide(b) - F(40), F(420));
    glyph(x, y - F(16), icon, type.iconBig, ink.violet);
    text((Box){b.l + F(10), y + F(8), b.r - F(10), y + F(36)}, title, type.medium, ink.text, TEXT_CENTER);
    float h = gfxWrap(body, -1, (Box){x - w / 2, y + F(42), x + w / 2, 0}, type.body, ink.soft, 1);
    WCHAR both[700];
    swprintf(both, len(both), L"%ls. %ls", title, body);
    zone(KEY(K_FACT, 7), (Box){b.l, y - F(20), b.r, y + F(42) + h}, keep(both), AS_TEXT);
    if (cmd)
        button(KEY(K_CMD, cmd), (Box){x - F(90), y + F(56) + h, x + F(90), y + F(92) + h}, NULL, label, PRIMARY, -1, 0);
}
static void drawTrend(Box b) {
    card(b, F(12));
    trendFit = 0;
    if (db.stopped || db.limited) {
        drawTrendNote(b, L"\xe7ba", L"This scan is not complete", L"It was stopped early, so what is missing would look deleted. Scan the whole location to compare it.",
                      CMD_RESCAN, L"Scan again");
        return;
    }
    if (!pastCount) {
        int k = db.key ? keepingNow : KEEP_ON;
        if (!db.key)
            drawTrendNote(b, L"\xe81c", L"No history for this location", L"Windows gives this place no lasting identity, so Luma does not save its scans.", 0, NULL);
        else if (k != KEEP_ON)
            drawTrendNote(b, L"\xe81c", L"Saving is off", L"Luma compares with small summaries of earlier scans. It keeps none while saving is off.",
                          CMD_SAVED, L"Saved scans...");
        else
            drawTrendNote(b, L"\xe81c", L"No earlier scan yet", L"This scan is the starting point. Luma keeps a small summary of it and shows what changed after the next one.", 0, NULL);
        return;
    }
    if (!change.ready) {
        if (change.failed && !busy)
            drawTrendNote(b, L"\xe7ba", L"This summary cannot be read", L"The file is damaged or from another version. Choose another scan to compare with.", CMD_SINCE, L"Choose a scan");
        else
            text(b, L"Comparing...", type.body, ink.soft, TEXT_CENTER);
        return;
    }
    WCHAR s[420], a[44], c[40], d[40];
    trendHeadline(s, len(s));
    zone(KEY(K_FACT, 6), (Box){b.l, b.t, b.r, b.t + F(80)}, keep(s), AS_TEXT);
    int font = gfxWidth(s, -1, type.figure) < wide(b) - F(40) ? type.figure : type.medium;
    text((Box){b.l + F(20), b.t + F(10), b.r - F(16), b.t + F(46)}, s, font, ink.text, TEXT_LEFT);
    signedBytes(change.net, a);
    bytes(change.step[0].was, c);
    bytes(change.step[0].is, d);
    swprintf(s, len(s), L"Whole location: %ls \x2192 %ls  (%ls)", c, d, change.net ? a : L"no difference");
    if (change.unread)
        swprintf(s + wcslen(s), 80, L".  %u place%ls left out, only one scan could read %ls.", change.unread, change.unread == 1 ? L"" : L"s",
                 change.unread == 1 ? L"it" : L"them");
    text((Box){b.l + F(20), b.t + F(46), b.r - F(16), b.t + F(68)}, s, type.fine, ink.soft, TEXT_LEFT);
    gfxFill((Box){b.l + F(12), b.t + F(78), b.r - F(12), b.t + F(78) + 1}, ink.line);
    trendBody = (Box){b.l, b.t + F(81), b.r, b.b - F(6)};
    if (!change.lines) {
        dayText(change.past.h.born, d, 40);
        swprintf(s, len(s), L"Every file and folder Luma compared takes the same space as %ls.", d);
        drawTrendNote(trendBody, L"\xe73e", L"Nothing changed", s, 0, NULL);
        return;
    }
    if (!trendCount) {
        drawTrendNote(trendBody, L"\xe721", L"No change matches this search", L"Press Esc to clear the search and see every change.", 0, NULL);
        return;
    }
    float row = F(46);
    trendFit = max(1, (int)(tall(trendBody) / row));
    trendTop = max(0, min(trendTop, (int)trendCount - trendFit));
    Zone *z = zone(KEY(K_LIST, 3), trendBody, L"Changes, largest first", AS_LIST);
    z->tab = 1;
    gfxPushClip(trendBody);
    for (int i = trendTop; i < (int)trendCount && i < trendTop + trendFit; i++)
        drawTrendRow(i, (Box){b.l, trendBody.t + (i - trendTop) * row, b.r, trendBody.t + (i - trendTop + 1) * row});
    gfxPopClip();
    if ((int)trendCount > trendFit) {
        float h = tall(trendBody), y = trendBody.t + h * trendTop / (int)trendCount;
        gfxRound((Box){b.r - F(7), y, b.r - F(4), y + max(F(24), h * trendFit / (int)trendCount)}, F(1.5f), contrast ? ink.text : 0xff5a5088);
    }
}
// Under the map: what the colors mean, with the total of each.
static void drawLegend(Box b) {
    card(b, F(12));
    if (!change.ready)
        return;
    static const int order[] = {GREW, ADDED, SHRANK, GONE};
    static const WCHAR *names[] = {L"Grew", L"New", L"Shrank", L"Gone"};
    Box in = {b.l + F(16), b.t + F(10), b.r - F(16), b.b - F(8)};
    WCHAR s[160], a[40];
    Q all = 0;
    for (int i = 0; i < 4; i++)
        all += change.sum[order[i]];
    text((Box){in.l, in.t, in.r, in.t + F(20)}, L"Changes by kind", type.strong, ink.text, TEXT_LEFT);
    text((Box){in.l, in.t, in.r, in.t + F(20)}, L"always measured on disk", type.fine, ink.dim, TEXT_RIGHT);
    Box band = {in.l, in.t + F(26), in.r, in.t + F(38)};
    gfxRound(band, F(4), contrast ? ink.night : 0xff2f2955);
    float x = band.l;
    for (int i = 0; i < 4 && all; i++) {
        float w = (float)((double)change.sum[order[i]] / all) * wide(band);
        if (w >= 1)
            gfxFill((Box){x, band.t, max(x + 1, x + w - F(2)), band.b}, changeInk(order[i]));
        x += w;
    }
    float cell = wide(in) / 4, top = band.b + F(10);
    for (int i = 0; i < 4; i++) {
        Box c = {in.l + i * cell, top, in.l + (i + 1) * cell, top + F(42)};
        glyph(c.l + F(8), c.t + F(11), changeIcon(order[i]), type.iconSmall, changeInk(order[i]));
        text((Box){c.l + F(20), c.t, c.r, c.t + F(22)}, names[i], type.fine, ink.soft, TEXT_LEFT);
        bytes(change.sum[order[i]], a);
        text((Box){c.l + F(20), c.t + F(18), c.r, c.t + F(42)}, a, type.medium, ink.text, TEXT_LEFT);
        swprintf(s, len(s), L"%ls, %ls", names[i], a);
        zone(KEY(K_FACT, 20 + i), c, keep(s), AS_TEXT);
    }
    if (top + F(66) < b.b && change.past.h.least > 1) {
        bytes(change.past.h.least, a);
        swprintf(s, len(s), L"The earlier summary lists items of %ls and more. Smaller changes count in their folder.", a);
        text((Box){in.l, top + F(46), in.r, top + F(66)}, s, type.fine, ink.dim, TEXT_LEFT);
    }
}
