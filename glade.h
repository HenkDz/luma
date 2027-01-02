// The Worktrees view: every linked worktree by what may happen to it, and beside the list what the chosen one holds.
// The list can be grouped by project instead. Nothing here changes a file. axe.h asks, and fell.h does what was answered.
typedef struct {
    BYTE head;
    U group;     // The state, or by project the index into grove.repo.
    U tree;      // Index into grove.tree.
    float y, h;  // Without scaling, from the top of the list.
} GladeRow;
enum { PA_FACT, PA_HEAD, PA_FILE, PA_COMMIT, PA_TOUCH, PA_NOTE };
typedef struct {
    BYTE kind;
    U a, b;      // PA_FACT: the fact. PA_FILE: index into change. PA_COMMIT, PA_TOUCH: commit and touch.
    float y, h;
} PaneRow;
static struct {
    GladeRow *row;
    U rows, at, sel;            // sel: index into grove.tree plus one, so that 0 is none.
    BYTE shut[T_GROUPS];
    float scroll, tall, itemScroll, itemTall, lineScroll, lineSide;
    Box body, itemBody, lineBody;
    PaneRow *item;
    U items, itemAt;            // itemAt: ALL when no file is chosen.
    Peek *commits, *file;
    U wantCommits, wantFile;
    U ticks, removes, forces, slims; // Ticked, and how many of them each button takes.
    U anchor, reach;            // For Shift: the tree it counts from plus one, and the row it last went to plus one.
    int anchorOff;              // That one was cleared, so Shift clears too.
    U back;                     // Chosen before its project was looked at again, plus one.
    Q tickSize;
} glade = {.itemAt = ALL};
static const struct {
    const WCHAR *name, *icon, *about;
} treeGroups[T_GROUPS] = {[T_SAFE] = {L"Safe", L"\xe73e", L"nothing would be lost"},
                          [T_LOOK] = {L"Check first", L"\xe7b3", L"something is only here, or a check failed"},
                          [T_BUSY] = {L"In use", L"\xe72e", L"locked, open or used lately"},
                          [T_GONE] = {L"Folder gone", L"\xe7ba", L"only Git's record is left"},
                          [T_AWAY] = {L"Not connected", L"\xe8cd", L"on a drive that is not here"}};
static Ink groupInk(int g) {
    return contrast ? ink.text : g == T_SAFE ? 0xff7fd6a4 : g == T_LOOK ? ink.sun : g == T_BUSY ? 0xff8f9be8 : g == T_GONE ? ink.rose : ink.dim;
}
static Tree *chosenTree(void) { return glade.sel && glade.sel <= grove.n && !grove.tree[glade.sel - 1].dropped ? grove.tree + glade.sel - 1 : NULL; }
static const WCHAR *treeName(const Tree *t) { return PathFindFileNameW(t->path); }
static const WCHAR *branchName(const Tree *t) { return t->detached || !*t->branch ? L"no branch" : t->branch; }
static U groupKey(const Tree *t) { return treesByProject ? (U)(t->repo - grove.repo) : (U)groupOfTree(t); }
static BYTE *groupFold(U g) { return treesByProject ? &grove.repo[g].shut : glade.shut + g; }
static int groupShut(U g) { return *groupFold(g); }
static int fellHolds(void);
static void openFell(int kind, Tree *only);
// Why nothing can be removed right now, or NULL. Git's records are read fresh, so an incomplete scan does not matter.
static const WCHAR *gladeBlocked(void) {
    return grove.phase != GROVE_DONE || groveBusy() ? L"Luma is still looking at the worktrees."
           : grove.stop_ ? L"The check was stopped. Check again to remove anything."
           : db.stale    ? sweepBlocked()
           : rescan      ? L"A new scan is about to start." : NULL;
}
static int treeFits(const Tree *t) { // Every word of the search must occur somewhere in what the row says.
    WCHAR q[1024], *next = NULL;
    static WCHAR all[CAP + 1200];
    GetWindowTextW(edit, q, len(q));
    if (!*q)
        return 1;
    swprintf(all, len(all), L"%.30000ls %ls %ls %ls", t->path, t->repo->name, branchName(t), treeGroups[groupOfTree(t)].name);
    for (WCHAR *w = wcstok(q, L" ", &next); w; w = wcstok(NULL, L" ", &next))
        if (!StrStrIW(all, w))
            return 0;
    return 1;
}
static int byWeight(const void *a, const void *b) {
    const Tree *x = grove.tree + ((const GladeRow *)a)->tree, *y = grove.tree + ((const GladeRow *)b)->tree;
    int g = groupOfTree(x) - groupOfTree(y);
    if (treesByProject && x->repo != y->repo) // The heaviest project first.
        return x->repo->weight != y->repo->weight ? (x->repo->weight < y->repo->weight ? 1 : -1) : x->repo < y->repo ? -1 : 1;
    return g ? g : x->disk != y->disk ? (x->disk < y->disk ? 1 : -1) : _wcsicmp(x->path, y->path);
}
static void tallyTrees(void) {
    glade.ticks = glade.removes = glade.forces = glade.slims = 0;
    glade.tickSize = 0;
    for (U i = 0; i < grove.n; i++) {
        const Tree *t = grove.tree + i;
        if (!t->ready || t->dropped || !t->ticked)
            continue;
        glade.ticks++;
        glade.tickSize += t->disk;
        glade.slims += t->parts != 0;
        if (wayOf(t) == WAY_REMOVE)
            glade.removes++;
        else
            glade.forces++;
    }
}
static void listGlade(void) {
    U chosen = glade.sel, n = 0;
    GladeRow *rows = malloc((2ull * grove.n + 1) * sizeof(GladeRow)), *sorted = malloc((grove.n + 1ull) * sizeof(GladeRow));
    free(glade.row);
    glade.row = NULL;
    glade.rows = 0;
    glade.tall = 0;
    glade.reach = 0;
    if (!rows || !sorted) {
        free(rows);
        free(sorted);
        return;
    }
    for (U i = 0; i < grove.repos && treesByProject; i++)
        grove.repo[i].weight = 0;
    for (U i = 0; i < grove.n; i++)
        if (grove.tree[i].ready && !grove.tree[i].dropped && treeFits(grove.tree + i)) {
            sorted[n++] = (GladeRow){.tree = i, .h = 66};
            if (treesByProject)
                grove.repo[groupKey(grove.tree + i)].weight += grove.tree[i].disk;
        }
    qsort(sorted, n, sizeof *sorted, byWeight);
    int found = 0;
    for (U i = 0, last = ALL; i < n; i++) {
        U g = groupKey(grove.tree + sorted[i].tree);
        if (g != last) {
            rows[glade.rows++] = (GladeRow){1, g, 0, glade.tall, 44};
            glade.tall += 44;
            last = g;
        }
        if (groupShut(g))
            continue;
        if (sorted[i].tree + 1 == chosen)
            glade.at = glade.rows, found = 1;
        rows[glade.rows] = sorted[i];
        rows[glade.rows].group = g;
        rows[glade.rows++].y = glade.tall;
        glade.tall += 66;
    }
    free(sorted);
    glade.row = rows;
    if (!found && glade.at >= glade.rows)
        glade.at = glade.rows ? glade.rows - 1 : 0;
    tallyTrees();
}
// The right side ----------------------------------------------------------------------------------------------
static PaneRow *addPane(int kind, U a, U b, float h) {
    if (!(glade.items & 255)) {
        PaneRow *more_ = realloc(glade.item, (glade.items + 256ull) * sizeof(PaneRow));
        if (!more_)
            return NULL;
        glade.item = more_;
    }
    PaneRow *r = glade.item + glade.items++;
    *r = (PaneRow){(BYTE)kind, a, b, glade.itemTall, h};
    glade.itemTall += h;
    return r;
}
static int paneOpens(U i) { return i < glade.items && (glade.item[i].kind == PA_FILE || glade.item[i].kind == PA_TOUCH); }
static void listPane(void) {
    const Tree *t = chosenTree();
    glade.items = 0;
    glade.itemTall = 0;
    if (!t)
        return;
    WCHAR s[400];
    if (groupOfTree(t) == T_SAFE)
        addPane(PA_FACT, 0, 0, 22);
    for (int i = 0; i < F_ALL; i++) {
        *s = 0;
        if (t->facts >> i & 1)
            factText(t, 1u << i, s, len(s));
        if (*s)
            addPane(PA_FACT, 1u << i, 0, 22);
    }
    for (int kind = C_TRACKED; kind <= C_IGNORED; kind++) {
        U n = 0;
        for (U i = 0; i < t->changes; i++)
            if (t->change[i].kind == kind) {
                if (!n++)
                    addPane(PA_HEAD, kind, 0, kind == C_IGNORED ? 40 : 32);
                addPane(PA_FILE, i, 0, 26);
            }
    }
    if (t->changes >= CHANGES_KEPT)
        addPane(PA_NOTE, 0, 0, 26);
    if (t->ahead) {
        addPane(PA_HEAD, 3, 0, 32);
        if (!glade.commits)
            addPane(PA_NOTE, 1, 0, 26);
        else if (!glade.commits->commits_)
            addPane(PA_NOTE, 2, 0, 26);
        else
            for (U i = 0; i < glade.commits->commits_; i++) {
                const Commit *c = glade.commits->commit + i;
                addPane(PA_COMMIT, i, 0, 30);
                for (U k = 0; k < min(c->files, 200); k++)
                    addPane(PA_TOUCH, i, c->first + k, 24);
                if (c->files > 200)
                    addPane(PA_NOTE, 3, i, 24);
            }
        if (glade.commits && glade.commits->commits_ >= COMMITS_KEPT && t->ahead > COMMITS_KEPT)
            addPane(PA_NOTE, 4, 0, 26);
    }
}
static float itemPage(void) { return tall(glade.itemBody) / F(1); }
static void scrollPane(float y) {
    glade.itemScroll = max(0, min(y, glade.itemTall - itemPage()));
    redraw();
}
static void loadItem(U i) {
    const Tree *t = chosenTree();
    freePeek(glade.file);
    glade.file = NULL;
    glade.wantFile = 0;
    glade.lineScroll = glade.lineSide = 0;
    glade.itemAt = t && paneOpens(i) ? i : ALL;
    if (glade.itemAt == ALL)
        return;
    const PaneRow *r = glade.item + i;
    glade.wantFile = askPeek(r->kind == PA_FILE ? peekFile(t, t->change + r->a) : peekTouch(t, glade.commits, glade.commits->commit + r->a, glade.commits->touch + r->b));
}
static void pickItem(U i) {
    if (!paneOpens(i))
        return;
    loadItem(i);
    const PaneRow *r = glade.item + i;
    if (r->y < glade.itemScroll)
        scrollPane(r->y);
    else if (r->y + r->h > glade.itemScroll + itemPage())
        scrollPane(r->y + r->h - itemPage());
    announce(KEY(K_FILE, i));
    redraw();
}
static void showTree(void) { // Reads what the chosen worktree holds, and opens its first file.
    const Tree *t = chosenTree();
    freePeek(glade.commits);
    glade.commits = NULL;
    glade.wantCommits = 0;
    glade.itemScroll = 0;
    listPane();
    if (t && t->ahead)
        glade.wantCommits = askPeek(peekCommits(t));
    U first = 0;
    while (first < glade.items && !paneOpens(first))
        first++;
    loadItem(first);
    redraw();
}
static void peeked(Peek *p) {
    peeks.runs = NULL;
    sendPeek();
    if (p->serial == glade.wantFile) {
        freePeek(glade.file);
        glade.file = p;
        p = NULL;
    } else if (p->serial == glade.wantCommits && !p->stop_) {
        glade.commits = p;
        p = NULL;
        int had = glade.itemAt != ALL;
        U at_ = glade.itemAt;
        listPane(); // Files come before commits, so an open one keeps its place.
        glade.itemAt = at_;
        if (!had) {
            U first = 0;
            while (first < glade.items && !paneOpens(first))
                first++;
            loadItem(first);
        }
    } else if (p->serial == glade.wantCommits) { // It gave way to a file. Ask once more.
        const Tree *t = chosenTree();
        glade.wantCommits = t ? askPeek(peekCommits(t)) : 0;
    }
    freePeek(p);
    redraw();
}
// Choosing and ticking ------------------------------------------------------------------------------------------
static float gladePage(void) { return tall(glade.body) / F(1); }
static void scrollGlade(float y) {
    glade.scroll = max(0, min(y, glade.tall - gladePage()));
    redraw();
}
static void showGladeRow(void) {
    if (glade.at >= glade.rows || gladePage() < 40)
        return;
    const GladeRow *r = glade.row + glade.at;
    if (r->y < glade.scroll)
        scrollGlade(r->y);
    else if (r->y + r->h > glade.scroll + gladePage())
        scrollGlade(r->y + r->h - gladePage());
}
static void pickGlade(U row) {
    if (row >= glade.rows)
        return;
    glade.at = row;
    showGladeRow();
    announce(KEY(K_TREE, row));
    if (!glade.row[row].head)
        glade.anchor = glade.row[row].tree + 1, glade.anchorOff = glade.reach = 0;
    U was = glade.sel;
    glade.sel = glade.row[row].head ? 0 : glade.row[row].tree + 1;
    if (was != glade.sel)
        showTree();
    redraw();
}
static void shutGroup(U g, int shut) {
    *groupFold(g) = (BYTE)shut;
    if (glade.sel && shut && groupKey(grove.tree + glade.sel - 1) == g)
        glade.sel = 0, showTree();
    listGlade();
    for (U i = 0; i < glade.rows; i++)
        if (glade.row[i].head && glade.row[i].group == g)
            glade.at = i;
    scrollGlade(glade.scroll);
    showGladeRow();
}
static void groupTrees(int byProject) {
    if (view != V_TREES || byProject == treesByProject)
        return;
    treesByProject = byProject;
    if (chosenTree())
        *groupFold(groupKey(chosenTree())) = 0; // The chosen one stays in sight.
    else
        glade.at = 0;
    glade.scroll = 0;
    listGlade();
    showGladeRow();
    say(byProject ? L"Grouped by project" : L"Grouped by state");
    redraw();
}
static void sayTrees(const WCHAR *first) {
    WCHAR s[200], size[40];
    bytes(glade.tickSize, size);
    if (glade.ticks)
        swprintf(s, len(s), L"%ls. %u ticked, %ls", first, glade.ticks, size);
    else
        swprintf(s, len(s), L"%ls. Nothing is ticked", first);
    say(s);
}
enum { TAKE_SAFE, TAKE_LOOK, TAKE_SLIM };
static int slimmable(const Tree *t);
static int takes(int what, const Tree *t, U g) { // Is it one that this choice ticks? g: in this group only, or ALL.
    if (!t->ready || t->dropped || (g != ALL && groupKey(t) != g))
        return 0;
    return what == TAKE_SAFE ? groupOfTree(t) == T_SAFE && wayOf(t) == WAY_REMOVE : wayOf(t) != WAY_NEVER && (what == TAKE_LOOK ? groupOfTree(t) == T_LOOK : slimmable(t));
}
// The tick of a project means its safe ones. That of Check first says what it takes, so it may take them.
static int headTakes(U g) { return !treesByProject && g == T_LOOK ? TAKE_LOOK : TAKE_SAFE; }
static U takable(int what) {
    U n = 0;
    for (U i = 0; i < grove.n; i++)
        n += takes(what, grove.tree + i, ALL) && treeFits(grove.tree + i);
    return n;
}
static void tickMany(int what, int on_, U g) { // Ticks only what the search shows.
    for (U i = 0; i < grove.n; i++) {
        Tree *t = grove.tree + i;
        if (takes(what, t, g) && (!on_ || treeFits(t)))
            t->ticked = (BYTE)on_;
    }
    glade.anchor = glade.reach = 0;
    tallyTrees();
}
static void tickTree(U row) {
    if (row >= glade.rows || fellHolds())
        return;
    const GladeRow *r = glade.row + row;
    Tree *t = r->head ? NULL : grove.tree + r->tree;
    int on_;
    if (r->head) {
        U can = 0;
        int what = headTakes(r->group);
        on_ = 0;
        for (U i = 0; i < grove.n; i++)
            if (takes(what, grove.tree + i, r->group) && treeFits(grove.tree + i))
                can++, on_ |= !grove.tree[i].ticked;
        if (!can) {
            if (treesByProject)
                say(L"This project has no safe worktree. Tick the others one by one.");
            return;
        }
        tickMany(what, on_, r->group);
    } else if (wayOf(t) == WAY_NEVER) {
        say(groupOfTree(t) == T_GONE ? L"Only Git's record is left. Tidy up drops it." : L"Luma cannot remove this one. Its reasons are on the right.");
        return;
    } else {
        on_ = t->ticked ^= 1;
        glade.anchor = r->tree + 1, glade.anchorOff = !on_, glade.reach = 0;
    }
    tallyTrees();
    sayTrees(on_ ? L"Ticked" : L"No longer ticked");
}
// With Shift: all rows from the last one chosen or ticked to this one get what that one got. Folded rows are not touched.
static void tickRange(U row) {
    if (row >= glade.rows || fellHolds())
        return;
    U from = ALL, anchor = glade.anchor, reach = glade.reach;
    for (U i = 0; i < glade.rows && anchor; i++)
        if (!glade.row[i].head && glade.row[i].tree + 1 == anchor)
            from = i;
    if (from == ALL) {
        from = row, reach = 0;
        glade.anchorOff = 0;
        anchor = glade.row[row].head ? 0 : glade.row[row].tree + 1;
    }
    int on_ = !glade.anchorOff;
    U lo = min(from, row), hi = max(from, row);
    for (U i = 0; i < glade.rows; i++) {
        Tree *t = glade.row[i].head ? NULL : grove.tree + glade.row[i].tree;
        if (!t || wayOf(t) == WAY_NEVER)
            continue;
        if (i >= lo && i <= hi)
            t->ticked = (BYTE)on_;
        else if (on_ && reach && i >= min(from, reach - 1) && i <= max(from, reach - 1))
            t->ticked = 0; // The range became shorter.
    }
    pickGlade(row);
    glade.anchor = anchor, glade.reach = row + 1, glade.anchorOff = !on_;
    tallyTrees();
    sayTrees(on_ ? L"Ticked" : L"No longer ticked");
}
static void chooseMenu(void) {
    static const WCHAR *names[] = {L"All safe ones", L"All under Check first", L"All that can be slimmed"};
    static const int cmds[] = {CMD_TREES_SAFE, CMD_TREES_LOOKS, CMD_TREES_LEAN};
    WCHAR s[80];
    if (view != V_TREES || fellHolds())
        return;
    const Zone *z = findZone(KEY(K_CMD, CMD_TREES_CHOOSE));
    openPopup(P_MENU, z ? z->box : (Box){glade.body.l + F(20), glade.body.t, glade.body.l + F(20), glade.body.t});
    addHead(L"Tick, besides what is ticked now:");
    for (int i = 0; i < len(names); i++) {
        U n = takable(i);
        swprintf(s, len(s), L"%ls (%u)", names[i], n);
        addItem(cmds[i], 0, i == TAKE_SLIM ? L"\xe74c" : treeGroups[i == TAKE_SAFE ? T_SAFE : T_LOOK].icon, s, NULL)->off = !n;
    }
    pop.cur = 1;
}
// Keeping up --------------------------------------------------------------------------------------------------
static void loseGlade(void) { // Another location, or a new look.
    dropGrove();
    freePeek(glade.commits);
    freePeek(glade.file);
    free(glade.row);
    free(glade.item);
    BYTE shut[T_GROUPS];
    memcpy(shut, glade.shut, sizeof shut);
    ZeroMemory(&glade, sizeof glade);
    memcpy(glade.shut, shut, sizeof shut);
    glade.itemAt = ALL;
}
static void findTrees(void) {
    if (busy || page || !db.n || fellHolds())
        return;
    loseGlade();
    if (!startGrove())
        say(L"Luma could not start to look for worktrees. Close some programs and try again.");
    redraw();
}
static void needTrees(void) {
    if (view == V_TREES && grove.phase == GROVE_NONE)
        findTrees();
}
static void groveStep(int ended) {
    InterlockedExchange(&grove.posted, 0);
    if (view == V_TREES || ended)
        listGlade();
    if (ended && grove.phase == GROVE_DONE) {
        WCHAR s[160];
        swprintf(s, len(s), grove.stop_ ? L"Stopped after %u of %u worktrees" : grove.n == 1 ? L"Found 1 worktree" : L"Found %u worktrees", grove.stop_ ? (U)grove.done : grove.n, grove.n);
        if (glade.back) {
            wcscpy(s, L"This project was checked again");
            glade.sel = glade.back;
            glade.back = 0;
            if (chosenTree())
                *groupFold(groupKey(chosenTree())) = 0;
            listGlade();
            showGladeRow();
            showTree();
        }
        if (view == V_TREES && !grove.noGit)
            say(s);
        if (!glade.sel && glade.rows > 1 && view == V_TREES && !glade.row[glade.at].head)
            pickGlade(glade.at);
        else if (!glade.sel && glade.rows > 1 && view == V_TREES && !glade.row[1].head)
            glade.at = 1, glade.sel = glade.row[1].tree + 1, showTree();
    }
    redraw();
}
static void copyTreePath(void) {
    const Tree *t = chosenTree();
    size_t n = t ? wcslen(t->path) + 1 : 0;
    HGLOBAL mem = n ? GlobalAlloc(GMEM_MOVEABLE, n * sizeof(WCHAR)) : NULL;
    WCHAR *p = mem ? GlobalLock(mem) : NULL;
    if (!p) {
        if (mem)
            GlobalFree(mem);
        return;
    }
    wmemcpy(p, t->path, n);
    GlobalUnlock(mem);
    if (OpenClipboard(app)) {
        if (EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, mem))
            mem = NULL;
        CloseClipboard();
    }
    if (mem)
        GlobalFree(mem);
    say(mem ? L"The clipboard is busy. Try again." : L"Path copied");
}
static void exploreTree(void) {
    const Tree *t = chosenTree();
    if (!t)
        return;
    PIDLIST_ABSOLUTE id = t->facts & (F_GONE | F_AWAY) ? NULL : ILCreateFromPathW(t->path);
    if (!id || FAILED(SHOpenFolderAndSelectItems(id, 0, NULL, 0)))
        say(L"This folder is not there.");
    if (id)
        ILFree(id);
}
// Folders that can be made again ------------------------------------------------------------------------------
static struct {
    WCHAR *repo;
    char path[1100];
} mark_;
static int setMark(const WCHAR *repo, const char *path) {
    WCHAR *own = _wcsdup(repo);
    if (!own || strlen(path) >= sizeof mark_.path) {
        free(own);
        return 0;
    }
    free(mark_.repo);
    mark_.repo = own;
    strcpy(mark_.path, path);
    return 1;
}
// The ignored line that is open, or the first folder full of unknown files. Then its folders, the inner one first.
static const Edit *markable(const Tree *t) {
    const PaneRow *r = glade.itemAt != ALL && glade.itemAt < glade.items ? glade.item + glade.itemAt : NULL;
    if (r && r->kind == PA_FILE && t->change[r->a].kind == C_IGNORED && (t->change[r->a].files || wcschr(treeText(t, t->change[r->a].path), '\\')))
        return t->change + r->a;
    const Edit *best = NULL;
    for (U i = 0; i < t->changes; i++)
        if (t->change[i].kind == C_IGNORED && t->change[i].state == I_UNKNOWN && t->change[i].files && (!best || t->change[i].files > best->files))
            best = t->change + i;
    return best;
}
static int markLevel(const Tree *t, const Edit *e, U level, WCHAR *out, int cap) { // 0: the inner folder.
    lstrcpynW(out, treeText(t, e->path), cap);
    if (!e->files)
        level++;
    for (; level; level--) {
        WCHAR *cut = wcsrchr(out, '\\');
        if (!cut)
            return 0;
        *cut = 0;
    }
    return *out != 0;
}
static void markMenu(const POINT *p) {
    const Tree *t = chosenTree();
    const Edit *e = t && grove.phase == GROVE_DONE ? markable(t) : NULL;
    WCHAR way[1100], label[260];
    if (!e || !markLevel(t, e, 0, way, len(way)))
        return;
    const Zone *z = findZone(KEY(K_CMD, CMD_SAID_MENU));
    openPopup(P_MENU, p ? (Box){(float)p->x, (float)p->y, (float)p->x, (float)p->y} : z ? z->box : glade.itemBody);
    swprintf(label, len(label), L"In every worktree of %.120ls, this can be made again:", t->repo->name);
    addHead(label);
    for (U i = 0; i < 6 && markLevel(t, e, i, way, len(way)); i++)
        addItem(CMD_SAID_ASK, i, L"\xe8b7", way, NULL);
    pop.cur = 1;
}
static void askMark(U level) {
    const Tree *t = chosenTree();
    const Edit *e = t ? markable(t) : NULL;
    WCHAR way[1100];
    char utf[1100];
    if (!e || !markLevel(t, e, level, way, len(way)))
        return;
    if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, way, -1, utf, sizeof utf, NULL, NULL) || !saidPath(utf) || !setMark(t->repo->folder, utf)) {
        say(L"Luma cannot keep a rule for a folder with this name.");
        return;
    }
    U trees = 0;
    for (U i = 0; i < grove.n; i++) {
        const Tree *o = grove.tree + i;
        int hit = 0;
        for (U k = 0; k < o->changes && !hit && o->repo == t->repo && o->ready && !o->dropped; k++)
            hit = o->change[k].kind == C_IGNORED && inFolder(treeText(o, o->change[k].path), way);
        trees += hit;
    }
    openPopup(P_NOTICE, (Box){0});
    swprintf(pop.title, len(pop.title), L"Can %.90ls be made again?", way);
    swprintf(pop.body, len(pop.body), L"This holds for all worktrees of %.120ls, also later ones. %u of them %ls such files now.\n\n"
             L"Ignored files in this folder then no longer count as something to check. That includes scripts and notes. Remove deletes them with the worktree, and Slim moves the folder to the Recycle Bin.\n\n"
             L"Passwords, keys, databases and documents in it still need a check.", t->repo->name, trees, trees == 1 ? L"has" : L"have");
    wcscpy(pop.note, L"To see and remove such rules, press Rules above the list.");
    addItem(CMD_NO, 0, NULL, L"No", NULL);
    addItem(CMD_SAID_YES, 0, NULL, L"Yes, for this project", NULL);
    pop.cur = 0;
    announce(KEY(K_ITEM, 0));
}
static void changeMark(int add_) {
    if (!mark_.repo || groveBusy() || fellHolds() || busy || (!settingsOpen && grove.phase != GROVE_DONE))
        return;
    if (!changeSaid(mark_.repo, mark_.path, add_)) {
        say(vows.bad ? L"Luma cannot read its list of folders, so it leaves it as it is." : vows.n == SAID_MOST ? L"There are 80 rules already. Remove one first." : L"The rule could not be saved. Nothing was changed.");
        return;
    }
    if (grove.phase != GROVE_DONE) {
        say(L"Rule removed.");
        return;
    }
    glade.back = glade.sel;
    glade.sel = 0;
    showTree(); // Lets go of everything that belongs to the old look.
    if (!relookRepo(mark_.repo))
        findTrees();
    else if (grove.phase == GROVE_DONE)
        groveStep(1);
    else
        listGlade(), say(add_ ? L"Saved. Checking this project again" : L"Rule removed. Checking this project again");
    redraw();
}
static void listMarks(void) {
    WCHAR label[260];
    if (!settingsOpen && view != V_TREES)
        return;
    if (settingsOpen && !groveBusy() && !fellHolds())
        readSaid();
    if (!vows.n) {
        say(vows.bad ? L"Luma cannot read its list of folders." : L"No folder is marked. Choose an ignored folder of a worktree to mark one.");
        return;
    }
    const Zone *z = findZone(KEY(K_CMD, CMD_SAID_LIST));
    openPopup(P_MENU, z ? z->box : (Box){glade.body.l + F(20), glade.body.t, glade.body.l + F(20), glade.body.t});
    addHead(L"Folders that can be made again. Choose one to remove its rule");
    for (U i = 0; i < vows.n; i++)
        addItem(CMD_SAID_DROP, i, L"\xe74d", saidWhere(i, label, len(label)), NULL)->off =
            settingsOpen ? groveBusy() || fellHolds() || busy : grove.phase != GROVE_DONE;
    pop.cur = 1;
}
static void treeMenu(POINT p) {
    const Tree *t = chosenTree();
    if (!t)
        return;
    openPopup(P_MENU, (Box){(float)p.x, (float)p.y, (float)p.x, (float)p.y});
    addHead(treeName(t));
    addItem(CMD_TREES_SHOW, 0, L"\xe838", L"Show in Explorer", L"Ctrl+E")->off = (t->facts & (F_GONE | F_AWAY)) != 0;
    addItem(CMD_TREES_COPY, 0, L"\xe8c8", L"Copy path", L"Ctrl+C");
    addLine();
    addItem(CMD_TREES_PICK, 0, L"\xe73a", t->ticked ? L"Clear its tick" : L"Tick it", L"Space")->off = !wayOf(t);
    addItem(CMD_TREES_SLIM, 0, L"\xe74c", L"Slim: remove what can be made again...", NULL)->off = !t->parts || gladeBlocked() != NULL;
    pop.cur = 1;
}
// Drawing -----------------------------------------------------------------------------------------------------
static void clampZones(int first, Box in) { // Half a row at the edge must not take clicks outside the list.
    for (int k = first; k < zoneCount; k++) {
        zones[k].box.t = max(zones[k].box.t, in.t);
        zones[k].box.b = max(zones[k].box.t, min(zones[k].box.b, in.b));
    }
}
static void scrollLines(float y);
static void slideTrees(double y) { scrollGlade((float)y); }
static void slideItems(double y) { scrollPane((float)y); }
static void slideLines(double y) { scrollLines((float)y); }
static float chip(U key, float x, const WCHAR *label, int active, int menu);
static void drawTreeRow(U i, Box r) {
    const GladeRow *v = glade.row + i;
    U key = KEY(K_TREE, i);
    int here = i == glade.at, on_ = here && (v->head || v->tree + 1 == glade.sel);
    float heat = warmth(key), mid = (r.t + r.b) / 2, left = r.l + F(48), right = r.r - F(20);
    Box plate = {r.l + F(5), r.t + F(1), r.r - F(9), r.b - F(1)}, tick = {r.l + F(18), mid - F(8), r.l + F(34), mid + F(8)};
    if (on_)
        gfxRound(plate, F(6), ink.select);
    else if (heat > 0)
        gfxRound(plate, F(6), contrast ? ink.select : blend(ink.panel, ink.raised, heat));
    int lit = on_ || (contrast && heat > 0);
    if (focused(KEY(K_LIST, 6)) && here)
        ring(plate, F(6));
    WCHAR s[900], a[60], b[60], why[300];
    if (v->head) {
        U n = 0, had = 0, can = 0, state[T_GROUPS] = {0};
        Q sum = 0;
        for (U k = 0; k < grove.n; k++) {
            const Tree *t = grove.tree + k;
            if (!t->ready || t->dropped || groupKey(t) != v->group || !treeFits(t))
                continue;
            n++;
            state[groupOfTree(t)]++;
            sum += t->disk;
            int fits = takes(headTakes(v->group), t, v->group);
            can += fits;
            had += fits && t->ticked;
        }
        bytes(sum, a);
        swprintf(b, 60, L"%u", n);
        const Repo *project = treesByProject ? grove.repo + v->group : NULL;
        const WCHAR *title = project ? project->name : treeGroups[v->group].name, *about = project ? why : treeGroups[v->group].about;
        *why = 0;
        for (int g = 0, k = 0; project && g < T_GROUPS; g++) // "2 safe, 1 in use"
            if (state[g]) {
                k += swprintf(why + k, len(why) - k, L"%ls%u %ls", k ? L", " : L"", state[g], treeGroups[g].name);
                CharLowerW(why);
            }
        swprintf(s, len(s), L"%ls, %ls worktrees, %ls, %ls%ls%.300ls", title, b, a, about, project ? L", " : L"", project && project->main ? project->main : L"");
        zone(key, r, keep(s), AS_ROW)->on = on_;
        if (can) {
            swprintf(s, len(s), project ? L"All safe worktrees of %ls" : L"All worktrees under %ls", title);
            drawTick(KEY(K_PICK, i), tick, keep(s), had && had == can ? 1 : had ? 2 : 0, 0, lit);
        } else
            glyph((tick.l + tick.r) / 2, mid, project ? L"\xe8b7" : treeGroups[v->group].icon, type.icon, on(project ? ink.soft : groupInk(v->group), lit));
        float w = min(gfxWidth(title, -1, type.medium), (right - left) * .5f), end = right - F(16);
        text((Box){left, r.t, left + w + F(2), r.b}, title, type.medium, on(ink.text, lit), TEXT_LEFT);
        text((Box){left + w + F(10), r.t, end, r.b}, b, type.medium, on(ink.soft, lit), TEXT_LEFT);
        w += F(20) + gfxWidth(b, -1, type.medium);
        if (!project && v->group == T_GONE) {
            Box go = {end - F(94), r.t + F(7), end - F(4), r.b - F(7)};
            if (go.t >= glade.body.t && go.b <= glade.body.b)
                button(KEY(K_CMD, CMD_TREES_TIDY), go, NULL, L"Tidy up...", PLAIN, -1, gladeBlocked() != NULL);
        } else if (sum) {
            text((Box){left, r.t, end - F(4), r.b}, a, type.medium, on(ink.ember, lit), TEXT_RIGHT);
            end -= gfxWidth(a, -1, type.medium) + F(16);
        }
        if (project || (v->group != T_GONE && sum))
            if (left + w + gfxWidth(about, -1, type.fine) < end)
                text((Box){left + w, r.t + F(2), end, r.b}, about, type.fine, on(ink.dim, lit), TEXT_LEFT);
        glyph(right - F(4), mid, groupShut(v->group) ? L"\xe76c" : L"\xe70d", type.iconSmall, on(ink.soft, lit));
        return;
    }
    const Tree *t = grove.tree + v->tree;
    int way = wayOf(t), state = groupOfTree(t);
    Ink tone = on(groupInk(state), lit);
    bytes(t->disk, a);
    ageText(t->date, b);
    whyTree(t, why, len(why));
    swprintf(s, len(s), L"%.120ls, %.80ls, branch %.120ls, %ls, %ls. %ls. Last commit %ls%ls", treeName(t), t->repo->name, branchName(t), a, treeGroups[state].name, why, b, t->ticked ? L". Ticked" : L"");
    zone(key, r, keep(s), AS_ROW)->on = on_;
    if (way) {
        swprintf(s, len(s), L"Tick %.120ls", treeName(t));
        drawTick(KEY(K_PICK, i), tick, keep(s), t->ticked, 0, lit);
    } else
        glyph((tick.l + tick.r) / 2, mid, treeGroups[state].icon, type.icon, tone);
    int here_ = !(t->facts & (F_GONE | F_AWAY));
    text((Box){left, r.t + F(5), right - F(84), r.t + F(26)}, treeName(t), type.strong, on(ink.text, lit), TEXT_LEFT);
    if (here_)
        text((Box){right - F(84), r.t + F(5), right, r.t + F(26)}, a, type.strong, on(ink.text, lit), TEXT_RIGHT);
    glyph(left + F(6), r.t + F(34), treeGroups[state].icon, type.iconSmall, tone);
    text((Box){left + F(18), r.t + F(24), right - F(92), r.t + F(44)}, why, type.fineStrong, tone, TEXT_LEFT);
    text((Box){right - F(90), r.t + F(24), right, r.t + F(44)}, b, type.fine, on(ink.soft, lit), TEXT_RIGHT);
    float end = right;
    if (t->deps + t->built) {
        bytes(t->deps + t->built, a);
        swprintf(b, 60, L"%ls made by tools", a);
        text((Box){left, r.t + F(41), right, r.t + F(61)}, b, type.fine, on(ink.dim, lit), TEXT_RIGHT);
        end -= gfxWidth(b, -1, type.fine) + F(10);
    }
    if (treesByProject)
        swprintf(s, len(s), L"%.200ls", branchName(t));
    else
        swprintf(s, len(s), L"%.80ls  /  %.200ls", t->repo->name, branchName(t));
    text((Box){left, r.t + F(41), end, r.t + F(61)}, s, type.fine, on(ink.soft, lit), TEXT_LEFT);
}
static void drawGladeTray(Box b) {
    gfxFill((Box){b.l + F(12), b.t, b.r - F(12), b.t + 1}, ink.line);
    const WCHAR *stop_ = gladeBlocked();
    WCHAR s[200], size[40], line[200];
    float right = b.r - F(14), y = b.t + F(52), h = F(34);
    button(KEY(K_CMD, CMD_TREES_REMOVE), (Box){right - F(92), y, right, y + h}, NULL, L"Remove...", glade.removes && !stop_ ? PRIMARY : SOLID, -1, !glade.removes || stop_);
    right -= F(100);
    button(KEY(K_CMD, CMD_TREES_FORCE), (Box){right - F(108), y, right, y + h}, NULL, L"Force delete...", PLAIN, -1, !glade.forces || stop_);
    right -= F(116);
    button(KEY(K_CMD, CMD_TREES_SLIMS), (Box){right - F(68), y, right, y + h}, NULL, L"Slim...", PLAIN, -1, !glade.slims || stop_);
    right -= F(76);
    int fits = right - b.l > F(96), off = grove.phase == GROVE_FINDS || fellHolds(); // Else it stands above, beside Clear.
    if (fits)
        button(KEY(K_CMD, CMD_TREES_CHOOSE), (Box){b.l + F(14), y, b.l + F(92), y + h}, NULL, L"Select...", GHOST, -1, off);
    right = b.r - F(14);
    if (!fits) {
        button(KEY(K_CMD, CMD_TREES_CHOOSE), (Box){right - F(78), b.t + F(9), right, b.t + F(43)}, NULL, L"Select...", GHOST, -1, off);
        right -= F(82);
    }
    if (glade.ticks) {
        button(KEY(K_CMD, CMD_TREES_CLEAR), (Box){right - F(64), b.t + F(9), right, b.t + F(43)}, NULL, L"Clear", GHOST, -1, 0);
        right -= F(72);
    }
    bytes(glade.tickSize, size);
    if (glade.ticks)
        swprintf(s, len(s), L"%u ticked, %ls", glade.ticks, size);
    else
        wcscpy(s, L"Nothing is ticked");
    if (stop_)
        lstrcpynW(line, stop_, len(line));
    else if (glade.forces)
        swprintf(line, len(line), glade.removes ? L"%u can be removed, %u only by force." : L"%.0u%u can go only by force.", glade.removes, glade.forces);
    else
        wcscpy(line, glade.ticks ? L"Branches stay. You review it first." : L"Tick worktrees. You review them first.");
    text((Box){b.l + F(20), b.t + F(7), right, b.t + F(29)}, s, type.strong, glade.ticks ? ink.ember : ink.text, TEXT_LEFT);
    text((Box){b.l + F(20), b.t + F(27), right, b.t + F(47)}, line, type.fine, stop_ ? ink.sun : ink.soft, TEXT_LEFT);
    WCHAR both[420];
    swprintf(both, len(both), L"%ls. %ls", s, line);
    zone(KEY(K_FACT, 11), (Box){b.l, b.t, right, b.t + F(50)}, keep(both), AS_TEXT);
}
static void drawGlade(Box b) {
    card(b, F(12));
    glade.body = (Box){0};
    WCHAR s[400], a[40], z[40];
    if (grove.phase == GROVE_NONE || grove.phase == GROVE_FINDS) {
        text(b, L"Looking for worktrees...", type.body, ink.soft, TEXT_CENTER);
        zone(KEY(K_FACT, 7), b, L"Looking for worktrees", AS_TEXT);
        return;
    }
    if (grove.noGit) {
        drawTrendNote(b, L"\xe7ba", L"Git was not found", L"Luma asks Git about worktrees. Install Git for Windows, or add git.exe to PATH, and check again.", CMD_TREES_AGAIN, L"Check again");
        return;
    }
    U n = 0, bad = 0;
    Q sum = 0, made = 0;
    const Repo *first = NULL;
    for (U i = 0; i < grove.n; i++)
        if (!grove.tree[i].dropped && (n++, grove.tree[i].ready))
            sum += grove.tree[i].disk, made += grove.tree[i].deps + grove.tree[i].built;
    for (U i = 0; i < grove.repos; i++)
        if (grove.repo[i].failed)
            bad++, first = first ? first : grove.repo + i;
    if (!n && grove.phase == GROVE_DONE) {
        swprintf(s, len(s), bad ? L"%u repositories could not be read. The first one: %.160ls" : L"No repository on this location has a linked worktree. The main checkout of a repository is never listed.", bad, first ? first->why : L"");
        drawTrendNote(b, bad ? L"\xe7ba" : L"\xe73e", grove.stop_ ? L"Stopped" : L"No worktrees here", s, CMD_TREES_AGAIN, L"Check again");
        return;
    }
    bytes(sum, a);
    swprintf(s, len(s), n == 1 ? L"%u worktree, %ls" : L"%u worktrees, %ls", n, a);
    text((Box){b.l + F(20), b.t + F(8), b.r - F(16), b.t + F(42)}, s, gfxWidth(s, -1, type.figure) < wide(b) - F(40) ? type.figure : type.medium, ink.text, TEXT_LEFT);
    zone(KEY(K_FACT, 10), (Box){b.l, b.t, b.r, b.t + F(68)}, keep(s), AS_TEXT);
    int looks = grove.phase == GROVE_LOOKS;
    if (looks)
        swprintf(s, len(s), L"Looking at %u of %u", (U)grove.done, grove.n);
    else {
        bytes(made, z);
        int k = swprintf(s, len(s), L"%ls of it is dependencies and build output", z);
        if (bad)
            k += swprintf(s + k, len(s) - k, L". %u repositories could not be read", bad);
        if (grove.orphans)
            swprintf(s + k, len(s) - k, L". %u folders point to a repository that is gone", grove.orphans);
    }
    text((Box){b.l + F(20), b.t + F(40), b.r - F(16), b.t + F(62)}, s, type.fine, ink.soft, TEXT_LEFT);
    if (looks)
        meter((Box){b.l + F(12), b.t + F(64), b.r - F(12), b.t + F(67)}, grove.n ? (float)grove.done / grove.n : 0, ink.sun);
    else
        gfxFill((Box){b.l + F(12), b.t + F(67), b.r - F(12), b.t + F(67) + 1}, ink.line);
    Box tray = {b.l, b.b - F(96), b.r, b.b};
    glade.body = (Box){b.l, b.t + F(70), b.r, tray.t - F(2)};
    if (!glade.rows && !looks)
        drawTrendNote(glade.body, L"\xe721", L"No worktree matches this search", L"Press Esc to clear the search and see every worktree.", 0, NULL);
    glade.scroll = max(0, min(glade.scroll, glade.tall - gladePage()));
    if (glade.rows)
        zone(KEY(K_LIST, 6), glade.body, treesByProject ? L"Worktrees by project" : L"Worktrees by what may happen to them", AS_LIST)->tab = 1;
    gfxPushClip(glade.body);
    for (U i = 0; i < glade.rows; i++) {
        float y = glade.body.t + F(glade.row[i].y - glade.scroll), h = F(glade.row[i].h);
        if (y + h <= glade.body.t || y >= glade.body.b)
            continue;
        int from = zoneCount;
        drawTreeRow(i, (Box){b.l, y, b.r, y + h});
        clampZones(from, glade.body);
    }
    gfxPopClip();
    slider(SL_TREES, glade.body, glade.scroll, gladePage(), glade.tall, slideTrees);
    drawGladeTray(tray);
}
static const WCHAR *stateWord(const Edit *e, Ink *tone) {
    *tone = contrast ? ink.text : ink.sun;
    if (e->kind == C_UNTRACKED) {
        *tone = contrast ? ink.text : 0xff7fd6a4;
        return L"untracked";
    }
    if (e->kind == C_IGNORED)
        return e->state == I_PRIVATE ? L"private" : e->state == I_DATA ? L"database" : e->state == I_PAPER ? L"document" : L"ignored";
    int staged = (e->state & 16) != 0;
    switch (e->state & 15) {
    case 2: *tone = contrast ? ink.text : 0xff7fd6a4; return staged ? L"added, staged" : L"added";
    case 3: *tone = ink.rose; return staged ? L"deleted, staged" : L"deleted";
    case 4: return staged ? L"renamed, staged" : L"renamed";
    case 5: return staged ? L"copied, staged" : L"copied";
    case 6: *tone = ink.rose; return L"conflicted";
    case 7: return staged ? L"type changed, staged" : L"type changed";
    }
    return staged ? L"modified, staged" : L"modified";
}
static void drawPaneRow(const Tree *t, U i, Box r) {
    const PaneRow *v = glade.item + i;
    WCHAR s[900], a[60], b[60];
    float left = r.l + F(18), right = r.r - F(18), mid = (r.t + r.b) / 2;
    const Peek *p = glade.commits;
    if (v->kind == PA_FACT) {
        int calm = !v->a;
        if (calm)
            wcscpy(s, L"Nothing here would be lost. Every commit is on a remote and nothing is uncommitted");
        else
            factText(t, v->a, s, len(s));
        glyph(left + F(6), mid, calm ? L"\xe73e" : treeGroups[groupOfTree(t)].icon, type.iconSmall, groupInk(groupOfTree(t)));
        text((Box){left + F(20), r.t, right, r.b}, s, type.body, ink.text, TEXT_LEFT);
        zone(KEY(K_FACT, 100 + i), r, keep(s), AS_TEXT);
        return;
    }
    if (v->kind == PA_HEAD) {
        U n = v->a == C_TRACKED ? t->changed + t->conflicts : v->a == C_UNTRACKED ? t->untracked : v->a == C_IGNORED ? t->ignored : t->ahead;
        static const WCHAR *names[] = {L"Uncommitted", L"Not added to Git", L"Ignored, and maybe only here", L"Commits that no remote has"};
        swprintf(s, len(s), L"%ls  (%ls)", names[v->a], countText(n, a));
        text((Box){left, r.t + F(8), right, r.b}, s, type.fineStrong, ink.dim, TEXT_LEFT);
        zone(KEY(K_FACT, 100 + i), r, keep(s), AS_TEXT);
        Box go = {right - F(168), r.t + F(7), right, r.b - F(3)};
        if (v->a == C_IGNORED && markable(t) && go.t >= glade.itemBody.t && go.b <= glade.itemBody.b)
            button(KEY(K_CMD, CMD_SAID_MENU), go, NULL, L"Can be made again...", PLAIN, -1, gladeBlocked() != NULL);
        return;
    }
    if (v->kind == PA_NOTE) {
        if (v->a == 0)
            swprintf(s, len(s), L"Only the first %u are listed.", CHANGES_KEPT);
        else if (v->a == 1)
            wcscpy(s, L"Reading the commits...");
        else if (v->a == 2)
            swprintf(s, len(s), L"They could not be read. %ls", p ? p->blank : L"");
        else if (v->a == 3)
            swprintf(s, len(s), L"%u files in all", p->commit[v->b].files);
        else
            swprintf(s, len(s), L"%u more commits", t->ahead - COMMITS_KEPT);
        text((Box){left + F(20), r.t, right, r.b}, s, type.fine, ink.soft, TEXT_LEFT);
        zone(KEY(K_FACT, 100 + i), r, keep(s), AS_TEXT);
        return;
    }
    if (v->kind == PA_COMMIT) {
        const Commit *c = p->commit + v->a;
        ageText(c->date, a);
        swprintf(b, 60, L"%.8ls", c->id);
        float w = gfxWidth(b, -1, type.code) + F(12), z = gfxWidth(a, -1, type.fine) + F(10);
        text((Box){left, r.t + F(4), left + w, r.b}, b, type.code, c->lost ? ink.rose : ink.violet, TEXT_LEFT);
        text((Box){left + w, r.t + F(4), right - z, r.b}, c->subject, type.strong, ink.text, TEXT_LEFT);
        text((Box){right - z, r.t + F(4), right, r.b}, a, type.fine, ink.soft, TEXT_RIGHT);
        swprintf(s, len(s), L"Commit %ls, %.300ls, %ls, %u files%ls", b, c->subject, a, c->files, c->lost ? L". It exists nowhere else" : L"");
        zone(KEY(K_FACT, 100 + i), r, keep(s), AS_TEXT);
        return;
    }
    // A file that can be opened below.
    U key = KEY(K_FILE, i);
    int on_ = i == glade.itemAt, lit = on_ || (contrast && warmth(key) > 0);
    Box plate = {r.l + F(8), r.t, r.r - F(10), r.b};
    if (on_)
        gfxRound(plate, F(5), ink.select);
    else if (warmth(key) > 0)
        gfxRound(plate, F(5), contrast ? ink.select : blend(ink.panel, ink.raised, warmth(key)));
    if (on_ && focused(KEY(K_LIST, 7)))
        ring(plate, F(5));
    Ink tone = ink.soft;
    const WCHAR *word, *name;
    float indent = v->kind == PA_TOUCH ? F(20) : F(2);
    *a = 0;
    if (v->kind == PA_FILE) {
        const Edit *e = t->change + v->a;
        word = stateWord(e, &tone);
        name = treeText(t, e->path);
        if (e->files)
            swprintf(a, 60, e->files == 1 ? L"%u file" : L"%u files", e->files);
        else if (!e->gone)
            bytes(e->size, a);
        if (e->from)
            swprintf(s, len(s), L"%.260ls  from  %.260ls", name, treeText(t, e->from)), name = s;
    } else {
        const Touch *f = p->touch + v->b;
        word = f->state == 'A' ? L"added" : f->state == 'D' ? L"deleted" : f->state == 'R' ? L"renamed" : f->state == 'C' ? L"copied" : f->state == 'T' ? L"type changed" : L"modified";
        tone = contrast ? ink.text : f->state == 'A' ? 0xff7fd6a4 : f->state == 'D' ? ink.rose : ink.sun;
        name = p->text + f->path;
    }
    float w = F(112), size = *a ? gfxWidth(a, -1, type.fine) + F(10) : 0;
    text((Box){left + indent, r.t, left + indent + w, r.b}, word, type.fineStrong, on(tone, lit), TEXT_LEFT);
    text((Box){left + indent + w, r.t, right - size, r.b}, name, type.body, on(ink.text, lit), TEXT_LEFT);
    if (*a)
        text((Box){right - size, r.t, right, r.b}, a, type.fine, on(ink.soft, lit), TEXT_RIGHT);
    WCHAR all[900];
    swprintf(all, len(all), L"%ls, %.600ls%ls%ls", word, name, *a ? L", " : L"", a);
    zone(key, r, keep(all), AS_ROW)->on = on_;
}
static float linePage(void) { return max(1, tall(glade.lineBody) / F(18)); }
static void scrollLines(float to) {
    glade.lineScroll = max(0, min(to, (glade.file ? glade.file->lines : 0) - floorf(linePage())));
    redraw();
}
static void drawLines(const Tree *t, Box b) { // The differences in the chosen file.
    gfxFill((Box){b.l + F(12), b.t, b.r - F(12), b.t + 1}, ink.line);
    glade.lineBody = (Box){0};
    if (glade.itemAt == ALL || glade.itemAt >= glade.items) {
        const WCHAR *s = t->facts & (F_GONE | F_AWAY) ? L"There is no folder to look into." : t->facts & (F_BROKE | F_LINKED) && !(t->made & MADE_STATUS) ? L"Luma could not compare this worktree." : t->ahead && !glade.commits ? L"Reading the commits..." : L"There is no change to show.";
        text(b, s, type.body, ink.soft, TEXT_CENTER);
        zone(KEY(K_FACT, 12), b, s, AS_TEXT);
        return;
    }
    const PaneRow *v = glade.item + glade.itemAt;
    const WCHAR *name = v->kind == PA_FILE ? treeText(t, t->change[v->a].path) : glade.commits->text + glade.commits->touch[v->b].path;
    const Peek *p = glade.file;
    WCHAR s[700], a[40] = L"", d[40] = L"";
    float left = b.l + F(18), right = b.r - F(18);
    if (p && (p->added || p->dropped)) {
        swprintf(a, 40, L"+%u", p->added);
        if (p->dropped)
            swprintf(d, 40, L"\x2212%u", p->dropped);
    }
    float w = gfxWidth(d, -1, type.strong), z = gfxWidth(a, -1, type.strong) + (*d ? F(8) : 0);
    text((Box){right - w, b.t + F(6), right, b.t + F(28)}, d, type.strong, ink.rose, TEXT_RIGHT);
    text((Box){right - w - z, b.t + F(6), right - w, b.t + F(28)}, a, type.strong, contrast ? ink.text : 0xff7fd6a4, TEXT_LEFT);
    text((Box){left, b.t + F(6), right - w - z - F(8), b.t + F(28)}, name, type.strong, ink.text, TEXT_LEFT);
    float top = b.t + F(30);
    if (p && *p->note && p->lines) {
        text((Box){left, top - F(3), right, top + F(16)}, p->note, type.fine, ink.sun, TEXT_LEFT);
        top += F(17);
    }
    Box in = {b.l + F(12), top + F(2), b.r - F(12), b.b - F(12)};
    if (tall(in) < F(20))
        return;
    gfxRound(in, F(6), ink.field);
    if (!p || !p->lines) {
        const WCHAR *say_ = p ? *p->blank ? p->blank : L"There is nothing to show." : L"Reading...";
        float h = gfxWrap(say_, -1, (Box){0, 0, wide(in) - F(40), 0}, type.body, 0, 0), y = max(in.t + F(6), (in.t + in.b - h) / 2);
        gfxPushClip(in);
        gfxWrap(say_, -1, (Box){in.l + F(20), y, in.r - F(20), 0}, type.body, ink.soft, 1);
        gfxPopClip();
        swprintf(s, len(s), L"%.300ls. %ls", name, say_);
        zone(KEY(K_FACT, 12), in, keep(s), AS_TEXT);
        return;
    }
    in.t += F(4), in.b -= F(4);
    glade.lineBody = in;
    glade.lineScroll = max(0, min(glade.lineScroll, p->lines - floorf(linePage())));
    swprintf(s, len(s), L"Differences in %.300ls. %ls lines added, %ls removed. %ls", name, *a ? a : L"0", *d ? d : L"0", p->note);
    zone(KEY(K_LIST, 8), in, keep(s), AS_LIST)->tab = 1;
    if (focused(KEY(K_LIST, 8)))
        ring(grow4(in, F(1), F(3)), F(6));
    float digit = gfxWidth(L"0", -1, type.code);
    U most = 1;
    for (U n = max(p->line[p->lines - 1].old_, p->line[p->lines - 1].new_); n > 9; n /= 10)
        most++;
    float gutter = digit * (2 * most + 3) + F(8), y = in.t;
    gfxPushClip(in);
    for (U i = (U)glade.lineScroll; i < p->lines && y < in.b; i++, y += F(18)) {
        const DiffLine *l = p->line + i;
        Box r = {in.l, y, in.r, y + F(18)};
        if (!contrast && (l->kind == '+' || l->kind == '-' || l->kind == '@'))
            gfxFill(r, l->kind == '@' ? fade(ink.violet, .10f) : fade(l->kind == '+' ? 0xff7fd6a4 : ink.rose, .13f));
        WCHAR num[30];
        if (l->old_) {
            swprintf(num, 30, L"%u", l->old_);
            text((Box){r.l, r.t, r.l + F(4) + digit * (most + .5f), r.b}, num, type.code, ink.dim, TEXT_RIGHT);
        }
        if (l->new_) {
            swprintf(num, 30, L"%u", l->new_);
            text((Box){r.l, r.t, r.l + F(4) + digit * (2 * most + 1.5f), r.b}, num, type.code, ink.dim, TEXT_RIGHT);
        }
        WCHAR sign[2] = {l->kind == '+' || l->kind == '-' ? l->kind : 0, 0};
        Ink c = l->kind == '@' ? ink.violet : l->kind == '!' ? ink.sun : contrast ? ink.text : l->kind == '+' ? 0xffc9f2da : l->kind == '-' ? 0xffffc2cd : ink.soft;
        if (*sign)
            text((Box){r.l + gutter, r.t, r.r, r.b}, sign, type.code, c, TEXT_LEFT);
        Box in_ = {r.l + gutter + digit * 1.5f, r.t, r.r, r.b};
        gfxPushClip(in_);
        text((Box){in_.l - F(glade.lineSide), r.t, r.r - F(6), r.b}, p->text + l->text, type.code, c, TEXT_LEFT);
        gfxPopClip();
        zone(KEY(K_FACT, 1000000 + i), (Box){r.l, r.t, r.r, min(r.b, in.b)}, p->text + l->text, AS_TEXT);
    }
    gfxPopClip();
    slider(SL_LINES, (Box){in.l, in.t, in.r + F(3), in.b}, glade.lineScroll, floorf(linePage()), p->lines, slideLines);
}
static void drawPane(Box b) { // Beside the list: what the chosen worktree holds.
    card(b, F(12));
    glade.itemBody = glade.lineBody = (Box){0};
    const Tree *t = chosenTree();
    if (!t) {
        if (grove.phase == GROVE_DONE && glade.rows)
            drawTrendNote(b, L"\xe8b7", L"Choose a worktree", L"Its uncommitted files, its commits that no remote has and the differences in each file appear here.", 0, NULL);
        return;
    }
    WCHAR s[900], a[40], z[40], c[40], when[40];
    float left = b.l + F(18), right = b.r - F(14), y = b.t + F(10);
    int gone_ = (t->facts & (F_GONE | F_AWAY)) != 0;
    button(KEY(K_CMD, CMD_TREES_COPY), (Box){right - F(36), y, right, y + F(32)}, L"\xe8c8", L"Copy path", PLAIN, -1, 0);
    right -= F(42);
    if (!gone_) {
        button(KEY(K_CMD, CMD_TREES_SHOW), (Box){right - F(36), y, right, y + F(32)}, L"\xe838", L"Show in Explorer", PLAIN, -1, 0);
        right -= F(42);
    }
    if (t->parts) {
        button(KEY(K_CMD, CMD_TREES_SLIM), (Box){right - F(70), y, right, y + F(32)}, NULL, L"Slim...", PLAIN, -1, gladeBlocked() != NULL);
        right -= F(76);
    }
    text((Box){left, y, right, y + F(32)}, treeName(t), type.figure, ink.text, TEXT_LEFT);
    WCHAR brief[300];
    right = b.r - F(18);
    if (!PathCompactPathExW(brief, t->path, (UINT)max(16, min(280, (right - left) / F(6.4f))), 0))
        *brief = 0;
    text((Box){left, y + F(33), right, y + F(52)}, brief, type.fine, ink.soft, TEXT_LEFT);
    ageText(t->date, a);
    dateText(t->date, when, len(when));
    int n = swprintf(s, len(s), L"%.80ls,  %ls%.160ls.  ", t->repo->name, t->detached || !*t->branch ? L"" : L"branch ", branchName(t));
    if (t->date)
        n += swprintf(s + n, len(s) - n, L"Last commit %ls, %ls: %.7ls %ls", when, a, t->head, t->subject);
    text((Box){left, y + F(51), right, y + F(70)}, s, type.fine, ink.soft, TEXT_LEFT);
    *s = 0;
    if (!gone_) {
        bytes(t->disk, a);
        bytes(t->deps, z);
        bytes(t->built, c);
        swprintf(s, len(s), L"%ls on disk,  %ls dependencies,  %ls build output", a, z, c);
    }
    text((Box){left, y + F(69), right, y + F(88)}, s, type.fine, ink.ember, TEXT_LEFT);
    WCHAR all[1400];
    swprintf(all, len(all), L"%.120ls. %.300ls. Branch %.160ls. %ls", treeName(t), t->path, branchName(t), s);
    zone(KEY(K_FACT, 13), (Box){b.l, y + F(33), b.r, y + F(88)}, keep(all), AS_TEXT);
    float top = y + F(94), room_ = b.b - top;
    // As much list as there is, but never more than half, so that the differences have room.
    float list = min(F(glade.itemTall) + F(6), glade.itemAt == ALL ? room_ - F(60) : room_ * .45f);
    glade.itemBody = (Box){b.l, top, b.r, top + max(F(24), list)};
    glade.itemScroll = max(0, min(glade.itemScroll, glade.itemTall - itemPage()));
    if (glade.itemAt != ALL)
        zone(KEY(K_LIST, 7), glade.itemBody, L"Files and commits of this worktree", AS_LIST)->tab = 1;
    gfxPushClip(glade.itemBody);
    for (U i = 0; i < glade.items; i++) {
        float at_ = glade.itemBody.t + F(glade.item[i].y - glade.itemScroll), h = F(glade.item[i].h);
        if (at_ + h <= glade.itemBody.t || at_ >= glade.itemBody.b)
            continue;
        int from = zoneCount;
        drawPaneRow(t, i, (Box){b.l, at_, b.r, at_ + h});
        clampZones(from, glade.itemBody);
    }
    gfxPopClip();
    slider(SL_ITEMS, glade.itemBody, glade.itemScroll, itemPage(), glade.itemTall, slideItems);
    drawLines(t, (Box){b.l, glade.itemBody.b + F(4), b.r, b.b});
}
static void drawGladeBar(Box b) { // In place of the filters, which only fit the index.
    int looks = grove.phase == GROVE_FINDS || grove.phase == GROVE_LOOKS;
    float right = b.r;
    Box go = {right - F(130), b.t + F(2), right, b.b - F(2)};
    if (looks)
        button(KEY(K_CMD, CMD_TREES_STOP), go, L"\xe71a", L"Stop", SOLID, -1, grove.stop_ != 0);
    else
        button(KEY(K_CMD, CMD_TREES_AGAIN), go, L"\xe72c", L"Check again", SOLID, -1, fellHolds() || busy);
    U repos = 0, gone_ = 0;
    for (U i = 0; i < grove.n && treesByProject && !looks; i++)
        gone_ += grove.tree[i].ready && !grove.tree[i].dropped && groupOfTree(grove.tree + i) == T_GONE;
    if (gone_) { // By state its own group has this button.
        go = (Box){go.l - F(100), go.t, go.l - F(8), go.b};
        button(KEY(K_CMD, CMD_TREES_TIDY), go, NULL, L"Tidy up...", PLAIN, -1, gladeBlocked() != NULL);
    }
    if (vows.n || vows.bad) {
        WCHAR s[40];
        swprintf(s, 40, L"Rules (%u)", vows.n);
        go = (Box){go.l - F(98), go.t, go.l - F(8), go.b};
        button(KEY(K_CMD, CMD_SAID_LIST), go, NULL, keep(s), PLAIN, -1, looks);
    }
    if (grove.phase >= GROVE_LOOKS && grove.n) {
        b.l = chip(KEY(K_CMD, CMD_TREES_GROUP) + (1 << 16), b.l, L"By state", !treesByProject, 0);
        b.l = chip(KEY(K_CMD, CMD_TREES_GROUP) + (2 << 16), b.l, L"By project", treesByProject, 0) + F(4);
    }
    WCHAR s[200];
    for (U i = 0; i < grove.repos && grove.phase >= GROVE_LOOKS; i++)
        repos += grove.repo[i].trees != 0;
    if (repos)
        swprintf(s, len(s), repos == 1 ? L"Linked worktrees of %u repository. Its main checkout is never touched." : L"Linked worktrees of %u repositories. Their main checkouts are never touched.", repos);
    else
        wcscpy(s, L"Linked worktrees of the repositories on this location.");
    text((Box){b.l + F(4), b.t, go.l - F(12), b.b}, s, type.body, ink.soft, TEXT_LEFT);
    zone(KEY(K_FACT, 14), (Box){b.l, b.t, go.l - F(12), b.b}, keep(s), AS_TEXT);
}
static int gladeKey(int vk, int shift) { // Returns 1 when the key was used.
    int up_ = vk == VK_UP || vk == VK_PRIOR || vk == VK_HOME, moves = up_ || vk == VK_DOWN || vk == VK_NEXT || vk == VK_END;
    if (focusKey == KEY(K_LIST, 6) && glade.rows) {
        const GladeRow *r = glade.row + min(glade.at, glade.rows - 1);
        int step = max(1, (int)(gladePage() / 66) - 1), to = (int)glade.at;
        if (vk == VK_SPACE)
            shift ? tickRange(glade.at) : tickTree(glade.at);
        else if (vk == VK_RETURN && !r->head)
            pickGlade(glade.at), focusKey = glade.itemAt != ALL ? KEY(K_LIST, 7) : focusKey;
        else if ((vk == VK_RETURN && r->head) || (r->head && (vk == VK_LEFT || vk == VK_RIGHT)))
            shutGroup(r->group, vk == VK_RETURN ? !groupShut(r->group) : vk == VK_LEFT);
        else if (moves) {
            to += vk == VK_UP ? -1 : vk == VK_DOWN ? 1 : vk == VK_PRIOR ? -step : vk == VK_NEXT ? step : 0;
            U next = vk == VK_HOME ? 0 : vk == VK_END ? glade.rows - 1 : (U)max(0, min(to, (int)glade.rows - 1));
            shift ? tickRange(next) : pickGlade(next);
        } else
            return 0;
        return 1;
    }
    if (focusKey == KEY(K_LIST, 7) && glade.itemAt != ALL) {
        if (vk == VK_RETURN && glade.file && glade.file->lines)
            focusKey = KEY(K_LIST, 8), redraw();
        else if (moves) {
            int many = vk == VK_PRIOR || vk == VK_NEXT ? 8 : vk == VK_HOME || vk == VK_END ? (int)glade.items : 1;
            U last = glade.itemAt;
            for (int i = (int)glade.itemAt; many && (i += up_ ? -1 : 1) >= 0 && i < (int)glade.items;)
                if (paneOpens(i))
                    last = i, many--;
            if (last != glade.itemAt)
                pickItem(last);
        } else
            return 0;
        return 1;
    }
    if (focusKey == KEY(K_LIST, 8) && glade.file) {
        float step = floorf(linePage()) - 1;
        if (moves)
            scrollLines(vk == VK_HOME ? 0 : vk == VK_END ? 1e9f : glade.lineScroll + (vk == VK_UP ? -1 : vk == VK_DOWN ? 1 : vk == VK_PRIOR ? -step : step));
        else if (vk == VK_LEFT || vk == VK_RIGHT)
            glade.lineSide = max(0, min(glade.lineSide + (vk == VK_LEFT ? -60 : 60), PEEK_WIDE * 8)), redraw();
        else
            return 0;
        return 1;
    }
    return 0;
}
static int wheelGlade(POINT p, int delta) {
    float by = -delta / 120.f;
    if (within(glade.lineBody, p)) {
        if (GetKeyState(VK_SHIFT) < 0)
            glade.lineSide = max(0, min(glade.lineSide + by * 60, PEEK_WIDE * 8)), redraw();
        else
            scrollLines(glade.lineScroll + by * 3);
    } else if (within(glade.itemBody, p))
        scrollPane(glade.itemScroll + by * 78);
    else if (within(glade.body, p))
        scrollGlade(glade.scroll + by * 132);
    return 1;
}
