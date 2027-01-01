// The results pane: the folder tree or the flat list. Rows are drawn on demand from db.ids.
enum { V_TREE, V_MAP, V_LIST, V_DIFF, V_CLEAN, V_TREES, VIEWS };
static int view, tree, busy;
static int sortBy = BY_SIZE, reverse;
static U cursor, anchor;     // Row indexes into db.ids.
static double scrollPos;     // Target offset in pixels. Doubles stay exact for millions of rows.
static Glide drift;          // What is left of a smooth scroll, added to scrollPos.
static BYTE *picked;         // One bit per entry. Only rows that are in db.ids are ever set.
static U pickedCount;
static Q pickedBytes;
static struct { // Rows slide apart when a folder opens and close up when it shuts.
    U id, after, hits;
    int delta;
    double start;
} fold;
typedef struct {
    U id, row;
    int depth, kids, open;
} RowView;
// What is on screen. Taken while the worker is idle, so drawing during a query stays safe.
static RowView seen[256];
static int seenCount;
static double seenScroll;
static U seenHits;
static Box listBody;
typedef struct {
    int id;
    float l, r;
} Column;
enum { C_NAME, C_SIZE, C_SHARE, C_FILES, C_DATE, C_KIND, C_PLACE, C_CHANGE, C_CLEAN };
static Column columns[9];
static int columnCount;
static void request(int);
static void redrawMap(void);
static void mapFollow(U id);
static void mapZoom(U folder);
static int mapInside(U folder);
static void announce(U key);
static void say(const WCHAR *);
static Ink changeInk(int state);
static const WCHAR *changeIcon(int state);
static void signedBytes(long long v, WCHAR *out);
static int showsClean(void);
static Ink cleanInk(const Find *f);
static const WCHAR *briefLabel(const Find *f);
static const WCHAR *spokenLabel(const Find *f);
static void loseClean(void);
static BYTE *cleanWays; // Folders that hold a suggestion somewhere below them.

static float rowHeight(void) { return (float)D(30); }
static double scrollLimit(void) {
    double all = (double)db.hits * rowHeight() + F(6), page = tall(listBody);
    return all > page ? all - page : 0;
}
static void scrollTo(double y, int smooth) {
    double limit = scrollLimit(), was = scrollPos;
    y = y < 0 ? 0 : y > limit ? limit : y;
    if (y == was)
        return;
    frameTime = now();
    float left = smooth && fabs(was - y) < 4 * tall(listBody) ? glideAt(&drift) + (float)(was - y) : 0;
    scrollPos = y;
    drift = (Glide){.from = left, .to = 0, .start = left ? frameTime : 0, .ms = 160};
    redraw();
}
static void showRow(U row, int smooth) {
    double top = (double)row * rowHeight(), page = tall(listBody);
    if (page < rowHeight())
        return;
    if (top < scrollPos)
        scrollTo(top - (page > 4 * rowHeight() ? rowHeight() : 0), smooth);
    else if (top + rowHeight() > scrollPos + page)
        scrollTo(top + rowHeight() - page + (page > 4 * rowHeight() ? rowHeight() : 0), smooth);
}
static int depthOf(U id) {
    int n = 0;
    while (id) {
        id = parentId(id);
        n++;
    }
    return n;
}
static void gather(void) {
    if (busy)
        return;
    double at = scrollPos + glideAt(&drift);
    if (at < 0)
        at = 0;
    seenScroll = at;
    seenHits = db.hits;
    seenCount = 0;
    U row = (U)(at / rowHeight());
    // Rows that a fold animation still pushes into view also need their data.
    for (; row < db.hits && seenCount < len(seen) && (row * (double)rowHeight() - at) < tall(listBody);
         row++) {
        U id = db.ids[row];
        seen[seenCount++] = (RowView){id, row, tree ? depthOf(id) : 0, tree && hasKids(id),
                                      tree && expanded(id)};
    }
}

// Selection --------------------------------------------------------------------------------
static int isPicked(U id) { return bit(picked, id); }
static void clearPicks(void) {
    if (picked)
        memset(picked, 0, (db.n + 7) / 8);
    pickedCount = 0;
    pickedBytes = 0;
}
// Bytes and count of the selection. Items inside a selected folder are not counted twice.
static void tallyPicks(void) {
    pickedCount = 0;
    pickedBytes = 0;
    if (!picked)
        return;
    for (U i = 0; i < (db.n + 7) / 8; i++)
        for (int b = 0; picked[i] >> b; b++)
            if (picked[i] >> b & 1) {
                U id = i * 8 + b, p = id;
                pickedCount++;
                while (p && !isPicked(p = parentId(p)) && p)
                    ;
                if (!id || !isPicked(p))
                    pickedBytes += metric()[id];
            }
}
static void pick(U id, int on) {
    if (!picked && !(picked = calloc((db.n + 7) / 8, 1)))
        return;
    if (on)
        mark(picked, id);
    else
        picked[id >> 3] &= ~(1u << (id & 7));
}
static void pickOnly(U id) {
    clearPicks();
    pick(id, 1);
    tallyPicks();
}
// After a refresh, drop picks that the new results do not show.
static void keepShownPicks(void) {
    if (!pickedCount)
        return;
    BYTE *next = calloc((db.n + 7) / 8, 1);
    for (U i = 0; next && i < db.hits; i++)
        if (isPicked(db.ids[i]))
            mark(next, db.ids[i]);
    free(picked);
    picked = next;
    tallyPicks();
}
enum { REPLACE, TOGGLE, RANGE, MOVE_ONLY };
static void setCursor(U row, int how, int smooth) {
    if (busy || row >= db.hits)
        return;
    U id = db.ids[row];
    cursor = row;
    focusId = id;
    if (how == REPLACE)
        pickOnly(id), anchor = row;
    else if (how == TOGGLE)
        pick(id, !isPicked(id)), tallyPicks(), anchor = row;
    else if (how == RANGE) {
        clearPicks();
        U a = min(anchor, row), z = max(anchor, row);
        for (U i = a; i <= z && i < db.hits; i++)
            pick(db.ids[i], 1);
        tallyPicks();
    }
    showRow(row, smooth);
    mapFollow(id);
    announce(KEY(K_ROW, row));
    redraw();
}
static void pickAll(void) {
    if (busy || !db.hits)
        return;
    clearPicks();
    for (U i = tree && db.hits > 1; i < db.hits; i++)
        pick(db.ids[i], 1);
    tallyPicks();
    redraw();
}
static U pickedIds(U *out, U cap) {
    U n = 0;
    for (U i = 0; i < db.hits && n < cap; i++)
        if (isPicked(db.ids[i]))
            out[n++] = db.ids[i];
    if (!n && pickedCount == 1 && cap && view == V_CLEAN && isPicked(focusId)) // The tree has not caught up with this one.
        out[n++] = focusId;
    return n;
}
static void toggleFolder(U id) {
    if (busy || !tree || !hasKids(id))
        return;
    int opening = !expanded(id);
    BYTE *flags = matched ? folded : opened;
    flags[id >> 3] ^= 1u << (id & 7);
    focusId = id;
    fold.id = id;
    fold.after = cursor;
    fold.hits = db.hits;
    for (U i = 0; i < db.hits; i++)
        if (db.ids[i] == id) {
            fold.after = i;
            break;
        }
    if (opening)
        mapZoom(id);
    else if (mapInside(id))
        mapZoom(parentId(id));
    request(0);
}

// Search highlights ------------------------------------------------------------------------
static WCHAR needles[8][64];
static int needleCount;
static void findNeedles(const WCHAR *q) {
    needleCount = 0;
    while (*q && needleCount < 8) {
        while (*q == ' ')
            q++;
        WCHAR stop = *q == '"' ? '"' : ' ';
        if (stop == '"')
            q++;
        const WCHAR *s = q;
        while (*q && *q != stop)
            q++;
        int n = (int)(q - s);
        if (*q)
            q++;
        int plain = n > 0 && n < 60 && !(*s == '-' && n > 1) && *s != '<' && *s != '>';
        for (int i = 0; i < n; i++)
            if (s[i] == '*' || s[i] == '?' || (s[i] == ':' && stop != '"'))
                plain = 0;
        if (plain) {
            wmemcpy(needles[needleCount], s, n);
            needles[needleCount++][n] = 0;
        }
    }
}
static void glowMatches(Box b, const WCHAR *name, int font) {
    for (int k = 0; k < needleCount; k++) {
        const WCHAR *hit = StrStrIW(name, needles[k]);
        if (!hit)
            continue;
        float x = b.l + gfxWidth(name, (int)(hit - name), font);
        float w = gfxWidth(hit, (int)wcslen(needles[k]), font), y = (b.t + b.b) / 2;
        if (x < b.r)
            gfxRound((Box){x - F(1), y - F(9), min(b.r, x + w + F(1)), y + F(10)}, F(3),
                     contrast ? ink.select : fade(ink.ember, .42f));
    }
}

// Drawing ----------------------------------------------------------------------------------
static const WCHAR *familyIcon(int f) {
    static const WCHAR *g[FAMILIES] = {L"\xe714", L"\xe91b", L"\xe8d6", L"\xe8a5", L"\xe7b8",
                                       L"\xe943", L"\xe737", L"\xe964", L"\xe7c3"};
    return g[f];
}
enum { FILE_MARK_UNKNOWN, FILE_MARK_FOLDER, FILE_MARK_PROGRAM, FILE_MARK_PICTURE, FILE_MARK_VIDEO,
       FILE_MARK_AUDIO, FILE_MARK_DOC, FILE_MARK_PDF, FILE_MARK_WORD, FILE_MARK_SHEET, FILE_MARK_SLIDES,
       FILE_MARK_TEXT, FILE_MARK_ARCHIVE, FILE_MARK_CODE, FILE_MARK_FONT, FILE_MARK_DISK, FILE_MARK_LINK,
       FILE_MARK_DATA };
static const struct { const WCHAR *glyph; Ink color; } fileMarks[] = {
    {L"\xe7c3", 0xffb8b4cd}, {L"\xe8d5", 0xfff3bc61}, {L"\xe737", 0xffafb3ff},
    {L"\xe91b", 0xff7ed8a7}, {L"\xe714", 0xffe58cab}, {L"\xe8d6", 0xffc3a2ff},
    {L"\xe8a5", 0xff9ac8ff}, {L"\xea90", 0xfffc858d}, {L"W", 0xff4797ea},
    {L"X", 0xff2a9769}, {L"P", 0xffc95e40}, {L"\xe8fd", 0xffd1cde0},
    {L"\xf012", 0xffddab87}, {L"\xe943", 0xff79d9cf}, {L"\xe8d2", 0xffe8a1da},
    {L"\xeda2", 0xffaab9d1}, {L"\xe8a7", 0xff81c7ff}, {L"\xe964", 0xff91ce98}
};
static const int fileFamilyMark[FAMILIES] = {
    FILE_MARK_VIDEO, FILE_MARK_PICTURE, FILE_MARK_AUDIO, FILE_MARK_DOC, FILE_MARK_ARCHIVE,
    FILE_MARK_CODE, FILE_MARK_PROGRAM, FILE_MARK_DATA, FILE_MARK_UNKNOWN
};
static int fileExtMark(const char *extension, int family) {
    static const struct { const char *exts; int mark; } special[] = {
        {" pdf ", FILE_MARK_PDF}, {" doc docx docm dot dotx dotm odt ", FILE_MARK_WORD},
        {" xls xlsx xlsm xlsb xlt xltx csv ods ", FILE_MARK_SHEET},
        {" ppt pptx pptm pps ppsx odp ", FILE_MARK_SLIDES}, {" txt rtf log ", FILE_MARK_TEXT},
        {" ttf otf woff woff2 fon ttc ", FILE_MARK_FONT},
        {" iso img vhd vhdx vmdk vdi qcow2 dmg wim esd ", FILE_MARK_DISK},
        {" lnk url ", FILE_MARK_LINK}
    };
    if (*extension) {
        char word[20];
        snprintf(word, len(word), " %s ", extension);
        for (int i = 0; i < len(special); i++)
            if (strstr(special[i].exts, word))
                return special[i].mark;
    }
    return fileFamilyMark[family];
}
static int fileNameMark(const WCHAR *name, int folder) {
    if (folder)
        return FILE_MARK_FOLDER;
    char ext[17] = "";
    const WCHAR *dot = wcsrchr(name, '.');
    if (dot && dot != name)
        WideCharToMultiByte(CP_UTF8, 0, dot + 1, -1, ext, len(ext), NULL, NULL);
    ext[len(ext) - 1] = 0;
    _strlwr(ext);
    return fileExtMark(ext, familyOf(ext));
}
static void drawFileMark(int mark, float x, float y, int lit) {
    Ink color = on(contrast ? ink.text : fileMarks[mark].color, lit);
    if (mark >= FILE_MARK_WORD && mark <= FILE_MARK_SLIDES && !contrast) {
        Box tile = {x - F(8), y - F(8), x + F(8), y + F(8)};
        gfxRound(tile, F(3), color);
        text(tile, fileMarks[mark].glyph, type.fineStrong, 0xffffffff, TEXT_CENTER);
    } else
        glyph(x, y, fileMarks[mark].glyph, mark >= FILE_MARK_WORD && mark <= FILE_MARK_SLIDES ?
              type.fineStrong : type.icon, color);
}
static Ink fileGlyphColor(const WCHAR *glyph_) {
    for (int i = 0; i < len(fileMarks); i++)
        if (fileMarks[i].glyph == glyph_)
            return fileMarks[i].color;
    return ink.violet;
}
static void displayName(U id, WCHAR *out, int cap) {
    if (id)
        itemName(id, out, cap);
    else {
        const WCHAR *base = PathFindFileNameW(db.root);
        lstrcpynW(out, *base ? base : db.root, cap);
    }
}
static void column(int id, float w, float *right) {
    columns[columnCount++] = (Column){id, *right - w, *right};
    *right -= w;
}
static void planColumns(Box b) {
    float w = wide(b), right = b.r - F(16);
    columnCount = 0;
    if (tree) {
        if (w > F(690))
            column(C_DATE, F(106), &right);
        if (w > F(560))
            column(C_FILES, F(76), &right);
        if (w > F(420))
            column(C_SHARE, F(122), &right);
        if (showsClean() && w > F(330))
            column(C_CLEAN, F(100), &right);
        if (marks && change.ready && w > F(330))
            column(C_CHANGE, F(100), &right);
        column(C_SIZE, F(86), &right);
    } else {
        if (w > F(640))
            column(C_PLACE, w * .30f, &right);
        if (w > F(520))
            column(C_DATE, F(110), &right);
        if (w > F(420))
            column(C_KIND, F(78), &right);
        column(C_SIZE, F(92), &right);
    }
    columns[columnCount++] = (Column){C_NAME, b.l + F(12), right};
}
static void drawHeads(Box b) {
    static const WCHAR *names[] = {L"Name", L"On disk", L"Share", L"Files", L"Modified", L"Kind", L"Folder", L"Change", L"Cleanup"};
    for (int i = 0; i < columnCount; i++) {
        Column c = columns[i];
        int sort = c.id == C_NAME ? BY_NAME : c.id == C_SIZE ? BY_SIZE : c.id == C_DATE ? BY_DATE : 0;
        const WCHAR *label = c.id == C_SIZE && logical ? L"Size" : names[c.id];
        Box r = {c.l, b.t, c.r, b.b};
        int right = c.id == C_SIZE || c.id == C_FILES || c.id == C_DATE || c.id == C_CHANGE || c.id == C_CLEAN;
        WCHAR s[48];
        // The arrow points the way values run down the list.
        int down = c.id == C_NAME ? reverse : !reverse;
        swprintf(s, 48, L"%ls%ls", label, sort && sort == sortBy ? (down ? L"  \x2193" : L"  \x2191") : L"");
        float inset = c.id == C_PLACE || c.id == C_KIND ? F(14) : 0;
        if (sort) {
            U key = KEY(K_HEAD, sort);
            Zone *z = zone(key, r, keep(s), AS_HEAD);
            z->on = sort == sortBy;
            z->tab = 1;
            float heat = warmth(key);
            text((Box){r.l + inset, r.t, r.r, r.b}, s, type.fineStrong,
                 blend(sort == sortBy ? ink.violet : ink.dim, ink.text, heat), right ? TEXT_RIGHT : TEXT_LEFT);
            if (focused(key))
                ring((Box){r.l - F(4), r.t + F(4), r.r + F(4), r.b - F(4)}, F(4));
        } else
            text((Box){r.l + inset + (c.id == C_SHARE ? F(16) : 0), r.t, r.r, r.b}, s, type.fineStrong,
                 ink.dim, right ? TEXT_RIGHT : TEXT_LEFT);
    }
}
static void drawRow(RowView *v, Box r, int even) {
    U id = v->id, key = KEY(K_ROW, v->row);
    int on_ = isPicked(id), here = id == focusId, folder = (db.par[id] & DIR) != 0;
    Box plate = {r.l + F(5), r.t + F(1), r.r - F(9), r.b - F(1)};
    float heat = warmth(key);
    if (on_)
        gfxRound(plate, F(6), blend(ink.select, ink.lifted, heat * .5f));
    else if (heat > 0)
        gfxRound(plate, F(6), contrast ? ink.select : blend(ink.panel, ink.raised, heat));
    int lit = on_ || (contrast && heat > 0);
    if (here && on_)
        gfxRound((Box){plate.l, plate.t + F(6), plate.l + F(3), plate.b - F(6)}, F(1.5f), on(ink.sun, lit));
    if (focused(K_LIST << 26) && v->row == cursor)
        ring(plate, F(6));
    Zone *z = zone(key, r, NULL, tree ? AS_TREE_ROW : AS_ROW);
    z->on = on_;
    WCHAR s[1024];
    int kin = db.kin ? db.kin[id] : OTHER;
    for (int i = 0; i < columnCount; i++) {
        Column c = columns[i];
        Box cell = {c.l, r.t, c.r, r.b};
        float y = (r.t + r.b) / 2;
        switch (c.id) {
        case C_NAME: {
            float x = c.l;
            if (tree) {
                int depth = min(v->depth, (int)((c.r - c.l - F(150)) / F(18)));
                depth = max(depth, 0);
                for (int g = 0; g < depth; g++)
                    gfxFill((Box){x + F(9) + g * F(18), r.t, x + F(9) + g * F(18) + 1, r.b},
                            blend(ink.panel, ink.line, .8f));
                x += depth * F(18);
                if (v->kids)
                    glyph(x + F(9), y, v->open ? L"\xe70d" : L"\xe76c", type.iconSmall,
                          on(ink.soft, lit));
                x += F(20);
            }
            char ext[17] = "";
            if (!folder)
                extKey(id, ext);
            drawFileMark(folder ? FILE_MARK_FOLDER : fileExtMark(ext, kin), x + F(9), y, lit);
            displayName(id, s, len(s));
            Box label = {x + F(26), r.t, c.r - F(8), r.b};
            if (!folder && db.files[id]) { // More than one name leads to this file.
                float after = x + F(26) + gfxWidth(s, -1, type.body) + F(14);
                glyph(min(after, c.r - F(12)), y, L"\xe71b", type.iconSmall, on(ink.soft, lit));
                label.r -= F(14);
            }
            int font = folder ? type.strong : type.body;
            if (needleCount)
                glowMatches(label, s, font);
            text(label, s, font, on(ink.text, lit), TEXT_LEFT);
            break;
        }
        case C_SIZE:
            // The space of a hard-linked file counts at one of its names. The others say so.
            if (!logical && !folder && db.files[id] && ownerOf(&db, id) != id) {
                text(cell, L"shared", type.fine, on(ink.soft, lit), TEXT_RIGHT);
                break;
            }
            bytes(metric()[id], s);
            text(cell, s, type.strong, on(ink.text, lit), TEXT_RIGHT);
            break;
        case C_CHANGE: {
            long long amount;
            int state = changeOf(id, &amount);
            if (state == SAME)
                break;
            if (state == UNREAD)
                wcscpy(s, L"not readable");
            else
                signedBytes(amount, s);
            text(cell, s, type.fineStrong, on(changeInk(state), lit), TEXT_RIGHT);
            break;
        }
        case C_CLEAN: {
            int k = findOf(id);
            if (k >= 0)
                text(cell, briefLabel(clean.find + k), clean.find[k].id == id ? type.fineStrong : type.fine,
                     on(clean.find[k].id == id ? cleanInk(clean.find + k) : ink.soft, lit), TEXT_RIGHT);
            break;
        }
        case C_SHARE: {
            float part = !id ? 1 : metric()[parentId(id)] ? (float)((double)metric()[id] / metric()[parentId(id)]) : 0;
            meter((Box){c.l + F(16), y - F(3), c.l + F(72), y + F(3)}, metric()[id] ? part : 0,
                  on(ink.ember, lit));
            swprintf(s, 40, part < .0995f ? L"%.1f%%" : L"%.0f%%", part * 100);
            text(cell, s, type.fine, on(ink.soft, lit), TEXT_RIGHT);
            break;
        }
        case C_FILES:
            if (folder)
                text(cell, countText(db.files[id], s), type.fine, on(ink.soft, lit), TEXT_RIGHT);
            break;
        case C_DATE:
            dateText(db.when[id], s, len(s));
            text(cell, s, type.fine, on(ink.soft, lit), TEXT_RIGHT);
            break;
        case C_KIND: {
            char ext[17];
            if (folder)
                wcscpy(s, L"Folder");
            else if (extKey(id, ext))
                swprintf(s, 40, L".%hs", ext);
            else
                wcscpy(s, L"File");
            text((Box){c.l + F(14), r.t, c.r, r.b}, s, type.fineStrong,
                 on(folder ? ink.violet : familyInk[kin], lit), TEXT_LEFT);
            break;
        }
        case C_PLACE: {
            static WCHAR path[CAP];
            const WCHAR *p = L"";
            if (id && full(parentId(id), path)) {
                p = path + wcslen(db.root);
                while (*p == '\\')
                    p++;
                if (!*p)
                    p = L"Top level";
            }
            text((Box){c.l + F(14), r.t, c.r, r.b}, p, type.fine, on(ink.soft, lit), TEXT_LEFT);
            break;
        }
        }
    }
}
static void slideRows(double y) {
    drift = (Glide){0};
    scrollPos = y;
}
static void drawScrollbar(Box b) { slider(SL_ROWS, b, scrollPos + glideAt(&drift), tall(b), scrollLimit() + tall(b), slideRows); }
static void drawList(Box b) {
    card(b, F(12));
    Box inner = {b.l, b.t, b.r, b.t + F(36)};
    planColumns(b);
    drawHeads(inner);
    gfxFill((Box){b.l + F(12), inner.b, b.r - F(12), inner.b + 1}, ink.line);
    listBody = (Box){b.l, inner.b + 1, b.r, b.b - F(6)};
    Zone *z = zone(KEY(K_LIST, 0), listBody, tree ? L"Folder tree" : L"Files and folders",
                   tree ? AS_TREE : AS_LIST);
    z->tab = seenHits > 0;
    if (scrollPos > scrollLimit() && !busy)
        scrollPos = scrollLimit();
    gather();
    if (!seenHits) {
        float y = (listBody.t + listBody.b) / 2;
        glyph((b.l + b.r) / 2, y - F(34), L"\xe721", type.iconBig, ink.dim);
        text((Box){b.l, y - F(12), b.r, y + F(14)}, L"Nothing matches this search", type.medium, ink.text,
             TEXT_CENTER);
        text((Box){b.l + F(10), y + F(14), b.r - F(10), y + F(36)},
             L"Remove a filter or press Esc to clear the search.", type.body, ink.soft, TEXT_CENTER);
        return;
    }
    gfxPushClip(listBody);
    float h = rowHeight(), shift = 0, t = 1;
    if (fold.start) {
        t = motion ? (float)((frameTime - fold.start) / 200) : 1;
        if (t >= 1)
            fold.start = 0;
        else {
            moving = 1;
            int most = (int)(tall(listBody) / h) + 1;
            shift = h * max(-most, min(most, fold.delta)) * (1 - ease(t));
        }
    }
    int firstZone = zoneCount;
    for (int i = seenCount; i--;) {
        RowView *v = seen + i;
        float y = listBody.t + F(3) + (float)(v->row * (double)h - seenScroll);
        if (shift && v->row > fold.after) {
            int fresh = fold.delta > 0 && v->row <= fold.after + fold.delta;
            y -= shift;
            // New rows come out from under the folder that was opened.
            float edge = listBody.t + F(3) + (float)((fold.after + 1) * (double)h - seenScroll);
            if (fresh && y < edge - h)
                continue;
            gfxPushClip((Box){listBody.l, edge, listBody.r, listBody.b});
            drawRow(v, (Box){b.l, y, b.r, y + h}, v->row & 1);
            gfxPopClip();
        } else
            drawRow(v, (Box){b.l, y, b.r, y + h}, v->row & 1);
    }
    // Rows are painted from the bottom so opened ones slide out from below. Read them from the top.
    for (int i = firstZone, j = zoneCount - 1; i < j; i++, j--) {
        Zone z = zones[i];
        zones[i] = zones[j];
        zones[j] = z;
    }
    gfxPopClip();
    drawScrollbar(listBody);
}
