// The history in a real window: LumaBench --history <empty folder>. It makes a small tree, writes twelve
// summaries as if it had been scanned since October, and then uses the chart like a person would.
#define PLAYS 12
static const struct {
    const WCHAR *folder, *file;
    double mib[PLAYS + 1]; // In every summary, oldest first, and now. 0: not there. -1: could not be read.
} plays[] = {
    {L"Downloads", L"packs.bin", {12.1, 12.8, 13, 18.3, 18, 18.6, 16, 19, 19.7, 20.9, 35, 35, 39.2}},
    {L"Videos", L"films.bin", {58, 58, 58, 59, 59, 59, 60, 60, 60, 60, 60, 60, 60}},
    {L"Garden project", L"clips.bin", {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 5, 8}},
    {L"Backups", L"weekly.bin", {18, 18, 18, 19, 19, 20, 20.4, 22, -1, 24, 26.4, 26.4, 26.4}},
    {L"Old Windows", L"disk.vhdx", {19.4, 19.4, 19.4, 19.4, 19.4, 19.4, 19.4, 19.4, 19.4, 19.4, 19.4, 19.4, 0}},
    {L"Projects", L"build.obj", {6, 7, 7, 8, 8, 8, 9, 9, 9, 9, 9, 8.5, 1.5}},
    {L"Games", L"world.pak", {46, 46, 46, 46, 46, 46, 46, 46, 46, 46, 46, 46, 46}},
};
static const int playDays[PLAYS] = {82, 66, 52, 40, 31, 23, 16, 12, 7, 4, 2, 1};
#define MIB(x) ((Q)((x) * 256 + .5) * 4096)
static const WCHAR *playPath(int i, int file) {
    static WCHAR s[4][120];
    static int k;
    WCHAR *p = s[k++ & 3];
    swprintf(p, 120, file ? L"%ls\\%ls" : L"%ls", plays[i].folder, plays[i].file);
    return p;
}
// Takes the space without writing the bytes.
static void putSpace(const WCHAR *tail, Q size) {
    LARGE_INTEGER n = {.QuadPart = (long long)size};
    HANDLE h = CreateFileW(inBed(tail), GENERIC_WRITE, 0, NULL, OPEN_ALWAYS, 0, NULL);
    MUST(h != INVALID_HANDLE_VALUE && SetFilePointerEx(h, n, NULL, FILE_BEGIN) && SetEndOfFile(h));
    CloseHandle(h);
}
static void historyTestStart(const WCHAR *folder) {
    DWORD n = GetFullPathNameW(folder, len(bed), bed, NULL);
    MUST(n && n < 300 && PathIsDirectoryW(bed) && PathIsDirectoryEmptyW(bed));
    swprintf(dataHome, len(dataHome), L"%ls\\data", bed);
    putFolder(L"");
    for (int i = 0; i < len(plays); i++) {
        putFolder(playPath(i, 0));
        putSpace(playPath(i, 1), MIB(plays[i].mib[PLAYS] ? plays[i].mib[PLAYS] : 1));
    }
    putLink(L"Downloads\\second name.bin", playPath(0, 1));
    MUST(setKeeping(1));
}
// The index as it would have been at one of the earlier scans, saved as that scan.
static void savePlays(void) {
    static volatile LONG no;
    Q *disk = malloc(db.n * 8ull), born = db.born, day = 864000000000ull;
    U bads = db.bads;
    memcpy(disk, db.disk, db.n * 8ull);
    db.bad = realloc(db.bad, (bads + 1ull) * 4);
    for (int t = 0; t < PLAYS; t++) {
        BYTE *gone = calloc((db.n + 7) / 8, 1);
        for (int i = 0; i < len(plays); i++) {
            U file = entry(playPath(i, 1)), up = parentId(file);
            double v = plays[i].mib[t];
            Q size = v > 0 ? MIB(v) : 0;
            if (v <= 0)
                mark(gone, file);
            if (!v)
                mark(gone, up);
            if (v < 0)
                db.bad[db.bads++] = up;
            db.disk[0] += size - db.disk[file];
            db.disk[file] = db.disk[up] = size;
        }
        db.born = born - playDays[t] * day;
        MUST(saveIndex(&db, gone, &no));
        memcpy(db.disk, disk, db.n * 8ull);
        db.bads = bads;
        free(gone);
    }
    db.born = born;
    free(disk);
}
static const Trace *traceOf(const WCHAR *tail) {
    lost.depth = 0;
    pickOnly(focusId = *tail ? idAt(tail) : 0);
    return historyNow();
}
static Story *told(const WCHAR *words_) {
    static Story s;
    const Trace *h = historyNow();
    tellHistory(h, historyBase, &s);
    if (!wcsstr(s.head, words_) && !wcsstr(s.more, words_))
        printf("said: %ls | %ls | %ls\n", s.head, s.more, s.caveat);
    MUST(wcsstr(s.head, words_) != NULL || wcsstr(s.more, words_) != NULL);
    return &s;
}
static void clickOn(U key) {
    drawNow();
    Zone *z = findZone(key);
    MUST(z && zoneAt((POINT){(int)((z->box.l + z->box.r) / 2), (int)((z->box.t + z->box.b) / 2)}) == key);
    LPARAM at_ = MAKELPARAM((int)((z->box.l + z->box.r) / 2), (int)((z->box.t + z->box.b) / 2));
    SendMessageW(app, WM_LBUTTONDOWN, MK_LBUTTON, at_);
    SendMessageW(app, WM_LBUTTONUP, 0, at_);
}
// The sentences, with traces made by hand. how: s seen, - below the floor, ? unread, ! damaged summary.
static Story *telling(const char *how, const double *mib, double least, int base) {
    static Story s;
    static Trace h;
    ZeroMemory(&h, sizeof h);
    for (h.n = 0; how[h.n]; h.n++) {
        int c = h.n;
        h.born[c] = db.born - (strlen(how) - 1 - c) * 864000000000ull;
        h.least[c] = how[c] == '-' ? MIB(least) + 1 : 1;
        h.how[c] = how[c] == 's' ? SEEN : how[c] == '-' ? SMALL : how[c] == '?' ? UNKNOWN : DAMAGED;
        h.size[c] = how[c] == 's' ? MIB(mib[c]) : 0;
    }
    tellHistory(&h, base, &s);
    return &s;
}
#define SAYS(where, words_) MUST(wcsstr(where, words_) != NULL)
static void historyWords(void) {
    U id = past_.id;
    wcscpy(past_.name, L"Thing");
    past_.id = idAt(L"Videos");
    // Under the floor then and now: it may never have changed.
    Story *s = telling("-ss", (double[]){0, 1, 1}, 8, 0);
    SAYS(s->head, L"Thing takes 1.00 MiB");
    SAYS(s->more, L"is unknown: under 8.00 MiB or not there");
    MUST(!wcsstr(s->head, L"new") && !s->step);
    s = telling("-s", (double[]){0, 9}, 8, 0);
    SAYS(s->head, L"is new or grew");
    s = telling("-ss", (double[]){0, 40, 44}, 8, 0);
    SAYS(s->head, L"up about 44.0 MiB");
    SAYS(s->more, L"Most of it arrived");
    MUST(s->rough);
    // One summary with a higher floor between two that list the item. That is no drop.
    s = telling("ss-ss", (double[]){5, 5, 0, 5, 7}, 8, 0);
    SAYS(s->head, L"up 2.00 MiB");
    SAYS(s->more, L"All of it arrived");
    MUST(s->step == (long long)MIB(2) && !s->rough);
    s = telling("s-s", (double[]){5, 0, 5}, 8, 0);
    SAYS(s->head, L"has not grown or shrunk");
    MUST(!s->step);
    s = telling("s-s", (double[]){90, 0, 91}, 8, 0); // This one did fall, by at least 82 MiB.
    SAYS(s->more, L"The largest step");
    MUST(s->rough && size64(s->step) <= MIB(83.5));
    // A scan that could not look, and a summary that is damaged, are not the same thing. Neither is a size.
    s = telling("?s", (double[]){0, 9}, 0, 0);
    SAYS(s->more, L"The scan of");
    s = telling("!s", (double[]){0, 9}, 0, 0);
    SAYS(s->head, L"takes 9.00 MiB now");
    SAYS(s->more, L"The saved summary of");
    s = telling("s!s", (double[]){9, 0, 9}, 0, 0);
    SAYS(s->more, L"cannot be read");
    past_.id = id;
    past_.trace.n = 0;
}
// Forged summaries with the right checksums must be safe to load, to draw from and to talk about.
static int historyForged(void) {
    WCHAR path[700];
    DWORD n;
    int taken = 0;
    static Trail t;
    MUST(scansPath(path, 700, pasts[2].name));
    BYTE *b = readAll(path, &n), *c = malloc(n);
    for (int k = 0; k < 600; k++) {
        memcpy(c, b, n);
        for (int j = 0; j < 3; j++)
            c[dice() % n] ^= 1u << (dice() & 7);
        if (k == 1)
            ((Header *)c)->least = ~0ull;
        if (k == 2)
            ((Header *)c)->least = 0;
        if (k == 3)
            ((Header *)c)->born += 10; // Not the scan on the list.
        if (k)
            sign(c, n);
        writeAll(path, c, n);
        planTrail(&t);
        for (int i = 0; i < t.n; i++)
            if (i == 2)
                readStop(t.stop + i, db.key);
            else
                t.stop[i].failed = 1;
        findGaps(&t);
        MUST(k > 3 || t.stop[2].failed);
        taken += !t.stop[2].failed;
        Q root_[DEEPEST];
        Trace h;
        Story s;
        traceItem(&t, root_, pathKeys(db.par, db.off, db.pool, 0, root_), 0, &h);
        for (int base = -1; base < h.n - 1; base++)
            tellHistory(&h, base, &s);
    }
    writeAll(path, b, n);
    dropTrail(&t);
    free(b);
    free(c);
    return taken;
}
// Every size, scale and kind of chart: all bars inside the panel, named, and none on another control.
static void historySizes(void) {
    static const WCHAR *items[] = {L"", L"Downloads", L"Backups", L"Garden project"};
    int widths[] = {1440, 1081, 979, 820, 1900}, heights[] = {535, 620, 700, 860}, scales[] = {96, 144, 192}, saved = dpi, n = 0, thin = 0;
    RECT initial;
    GetWindowRect(app, &initial);
    for (int s = 0; s < len(scales); s++) {
        dpi = scales[s];
        applyScale();
        for (int w = 0; w < len(widths); w++)
            for (int k = 0; k < len(heights); k++)
                for (int i = 0; i < len(items); i++, n++) {
                    traceOf(items[i]);
                    split = i & 1 ? .24f : .44f;
                    SetWindowPos(app, NULL, 0, 0, D(widths[w]), D(heights[k]), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
                    layout();
                    drawNow();
                    checkZones();
                    MUST(trendFit >= 3 && trendBody.b <= at.list.b);
                    Zone *list = findZone(KEY(K_LIST, 5));
                    thin += tall(list->box) < F(50);
                    for (int c = 0; c < PLAYS; c++) {
                        Zone *z = findZone(KEY(K_BAR, c));
                        MUST(z && z->name && *z->name && wide(z->box) >= 8 && z->box.l >= at.list.l && z->box.r <= at.list.r &&
                             z->box.b <= trendBody.t && z->on == (c == historyBase));
                        for (int j = 0; j < zoneCount; j++) {
                            U other = KIND(zones[j].key);
                            MUST((other != K_CMD && other != K_CHANGE && (other != K_BAR || zones + j == z)) || !overlaps(z->box, zones[j].box));
                        }
                    }
                }
    }
    dpi = saved;
    split = .44f;
    applyScale();
    SetWindowPos(app, NULL, 0, 0, initial.right - initial.left, initial.bottom - initial.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    layout();
    MUST(thin && thin < n);
    printf("OK chart layout: %d combinations, %d of them as a strip\n", n, thin);
}
static void historySmoke(void) {
    LONG_TEXT(s);
    const Trace *h;
    int n_;
    switch (phase++) {
    case 0:
        savePlays();
        MUST(DeleteFileW(inBed(playPath(4, 1))) && RemoveDirectoryW(inBed(playPath(4, 0))));
        if (getenv("LUMA_HISTORY_ONLY")) { // Leaves the folder for a look with Luma.exe --data.
            PostQuitMessage(0);
            return;
        }
        startWith(inBed(L""), SCAN_NOW);
        return;
    case 1:
        MUST(pastCount == PLAYS && !trail.ready); // Nothing is read before the view needs it.
        if (view == V_DIFF)
            phase++;
        else {
            setView(V_DIFF);
            return;
        }
    case 2: {
        spanText(db.born - 600000000, db.born, s, 90);
        MUST(!isToday(db.born - 600000000) || (wcsstr(s, L" today") && wcsncmp(s, L"today", 5)));
        MUST(trail.ready && trailFits() && change.ready && historyBase < 0);
        h = traceOf(L"Downloads");
        MUST(h->n == PLAYS + 1 && historyBase == PLAYS - 1);
        for (int i = 0; i < len(plays); i++) {
            if (!plays[i].mib[PLAYS])
                continue;
            h = traceOf(plays[i].folder);
            for (int c = 0; c <= PLAYS; c++) {
                double v = plays[i].mib[c];
                MUST(h->how[c] == (v < 0 ? UNKNOWN : v ? SEEN : SMALL) && h->size[c] == (v > 0 ? MIB(v) : 0));
            }
        }
        h = traceOf(L""); // Backups could not be read at one scan, so the whole is not comparable there.
        for (int c = 0; c < PLAYS; c++)
            MUST(h->how[c] == (plays[3].mib[c] < 0 ? PARTLY : SEEN) && h->size[c] == pasts[PLAYS - 1 - c].disk);
        traceOf(L"Downloads");
        told(L"Downloads is up 4.20 MiB");
        told(L"Choose an earlier bar");
        clickOn(KEY(K_BAR, 9));
        return;
    }
    case 3:
        MUST(historyNow() && historyBase == 9 && change.past.h.born == trail.stop[PLAYS - 1 - 9].born);
        MUST(told(L"Most of it arrived between")->step == (long long)(MIB(35) - MIB(20.9)));
        MUST(focusId == idAt(L"Downloads") && focusKey == KEY(K_LIST, 5) && focusNow() == KEY(K_BAR, 9));
        MUST(pressKey(VK_LEFT, 0, 0));
        return;
    case 4: // The scan that could not read Backups.
        MUST(historyNow() && historyBase == 8);
        traceOf(L"Backups");
        told(L"could not read it");
        told(L"takes 26.4 MiB now");
        traceOf(L"");
        MUST(wcsstr(told(L"tree")->more, L"Striped") || wcsstr(told(L"tree")->caveat, L"Striped"));
        MUST(size64(change.net) < MIB(60));
        MUST(pressKey(VK_HOME, 0, 0));
        return;
    case 5:
        MUST(historyNow() && historyBase == 0);
        traceOf(L"Garden project");
        SAYS(told(L"Garden project is new or was empty, 8.00 MiB more")->caveat, L"renamed");
        traceOf(L"Downloads\\second name.bin"); // It shows 0 bytes, but nothing went away.
        told(L"shares its space with another name");
        told(L"packs.bin");
        traceOf(L"Downloads\\packs.bin");
        SAYS(told(L"up")->caveat, L"several names");
        historyWords();
        trail.stop[PLAYS - 1].least = MIB(1); // As if the summary were a short one.
        trailLoads++;
        traceOf(L"Garden project");
        MUST(*told(L"up about 8.00 MiB")->caveat);
        trail.stop[PLAYS - 1].least = MIB(4);
        trailLoads++;
        traceOf(L"Garden project");
        told(L"is new or grew");
        trail.stop[PLAYS - 1].least = 1;
        trailLoads++;
        traceOf(L"Games");
        told(L"has not grown or shrunk");
        traceOf(L"Backups");
        MUST(wcsstr(told(L"in several steps")->caveat, L"could not read it") != NULL);
        historySizes();
        for (U r = 0; r < trendCount; r++)
            if (trendId(r) == ALL) {
                pickTrend(r);
                break;
            }
        MUST(lost.depth && trendGone && !pickedCount);
        SAYS(told(L"Old Windows is gone, 19.4 MiB less")->caveat, L"moved or renamed");
        clickOn(KEY(K_BAR, 5));
        return;
    case 6: // Another scan, and the item that is gone stays on the chart.
        MUST(historyNow() && historyBase == 5 && lost.depth && trendGone && !pickedCount && trendId(trendAt) == ALL);
        told(L"Old Windows is gone, 19.4 MiB less");
        drawNow();
        speak(findZone(KEY(K_BAR, 5)), s, CAP);
        MUST(wcsstr(s, L"19.4 MiB, compared with now") != NULL);
        MUST(stateOf(findZone(KEY(K_BAR, 5))) & STATE_SYSTEM_SELECTED);
        MUST(wcsstr(told(L"All of it went away between")->more, L" and today") != NULL);
        clickOn(KEY(K_CMD, CMD_WHOLE));
        return;
    case 7:
        MUST(!lost.depth && !historyId() && !focusId && focusKey == KEY(K_LIST, 3));
        drawNow();
        MUST(!findZone(KEY(K_CMD, CMD_WHOLE)));
        // A folder that only today's scan cannot read.
        db.bad = realloc(db.bad, (db.bads + 1ull) * 4);
        db.bad[db.bads++] = idAt(L"Games");
        resetTrend();
        planChange();
        request(0);
        return;
    case 8:
        h = traceOf(L"");
        for (int c = 0; c < PLAYS; c++)
            MUST(h->how[c] == PARTLY);
        traceOf(L"Games");
        told(L"cannot be read now");
        db.bads--;
        n_ = historyForged();
        printf("OK history: 600 forged summaries, %d harmless\n", n_);
        // A summary that cannot be read takes only its own bar away.
        MUST(scansPath(s, 700, pasts[3].name) && DeleteFileW(s));
        resetTrend();
        planChange();
        request(0);
        return;
    case 9:
        h = traceOf(L"Downloads");
        MUST(h->how[PLAYS - 1 - 3] == DAMAGED && h->how[PLAYS - 1 - 4] == SEEN && h->size[0] == MIB(12.1));
        drawNow();
        listPasts();
        MUST(needsTrail()); // The list is shorter now.
        wantChange();
        return;
    case 10:
        h = historyNow();
        MUST(h->n == PLAYS && trailFits());
        MUST(deleteSaved());
        listPasts();
        resetTrend();
        wantChange();
        traceOf(L"");
        told(L"History starts today");
        drawNow();
        checkZones();
        puts("OK history: sizes, steps, gaps, new and gone items, mouse, keys and names");
        PostQuitMessage(0);
    }
}
