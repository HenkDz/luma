// Live scan. Take a short snapshot under the scanner's gate, then draw without holding it.
typedef struct {
    U id, depth, files;
    Q weight;
    int state, child, open;
    WCHAR name[300];
} LiveRow;
static struct {
    LiveRow rows[100];
    U count, total, done, workers, files, closed, issues, skipped;
    Q weight;
    WCHAR path[CAP];
    int more;
} snap;
static int liveAscending, liveScroll;
// All links are protected by gate. Discovery and worker assignment use the
// append-only branch array, so reordering siblings never moves a worker's target.
static int beforeOrEqual(U a, U b) {
    Q x = branches[a].bytes, y = branches[b].bytes;
    return liveAscending ? x <= y : x >= y;
}
static U detachRun(U head) {
    U tail = head;
    while (branches[tail].next && beforeOrEqual(tail, branches[tail].next))
        tail = branches[tail].next;
    U rest = branches[tail].next;
    branches[tail].next = 0;
    return rest;
}
// Natural merge sort: preserve the order of ties and reuse already sorted runs.
// Only dirty expanded sibling chains visited by the viewport need work.
static void orderChildren(Branch *p) {
    if (!p->dirty && p->ascending == liveAscending)
        return;
    p->dirty = 0;
    p->ascending = liveAscending;
    if (p->first == p->last)
        return;
    for (;;) {
        U rest = p->first, tail = 0, runs = 0;
        while (rest) {
            U a = rest, b = detachRun(a);
            rest = b ? detachRun(b) : 0;
            runs++;
            while (a || b) {
                U *source = (!b || (a && beforeOrEqual(a, b))) ? &a : &b;
                U k = *source;
                *source = branches[k].next;
                if (tail)
                    branches[tail].next = k;
                else
                    p->first = k;
                tail = k;
            }
        }
        branches[tail].next = 0;
        p->last = tail;
        if (runs == 1)
            return;
    }
}
static U advance(U id, U *depth) {
    Branch *p = branches + id;
    if (p->open && p->first) {
        orderChildren(p);
        (*depth)++;
        return p->first;
    }
    while (id && !branches[id].next) {
        id = branches[id].parent;
        (*depth)--;
    }
    return branches[id].next;
}
static void snapshot(int rows) {
    if (!TryAcquireSRWLockExclusive(&gate))
        return;
    snap.count = 0;
    snap.more = 0;
    if (discovered) {
        snap.total = discovered;
        snap.done = finished;
        snap.workers = running;
        snap.closed = complete;
        snap.weight = branches[0].bytes;
        snap.files = branches[0].files;
        snap.issues = liveErrors;
        snap.skipped = liveLinks;
        snap.path[0] = 0;
        for (int j = 0; j < WORKERS; j++)
            if (activity[j]) {
                full(branches[activity[j] - 1].id, snap.path);
                break;
            }
        U depth = 0, k = 0;
        for (int i = 0; i < liveScroll; i++) {
            U next = advance(k, &depth);
            if (!next) {
                liveScroll = i;
                break;
            }
            k = next;
        }
        while (snap.count < (U)rows) {
            Branch *p = &branches[k];
            LiveRow *v = &snap.rows[snap.count++];
            v->id = k;
            v->depth = depth;
            v->files = p->files;
            v->weight = p->bytes;
            v->child = p->first != 0;
            v->open = p->open;
            v->state = p->activeBelow ? 1 : !p->read || p->pending ? 0 : p->failed ? 3 : 2;
            if (k)
                itemName(p->id, v->name, len(v->name));
            else
                lstrcpynW(v->name, db.root, len(v->name));
            k = advance(k, &depth);
            if (!k)
                break;
        }
        snap.more = k != 0;
    }
    ReleaseSRWLockExclusive(&gate);
}
// Rows glide to their new rank and figures count up between snapshots.
static struct {
    U id;
    float y;
} glides[100];
static int glideCount;
static double liveTime;
static float liveRise;
static double liveBytes, liveFiles;
static int liveMore, liveFit;
static Box livePane;
static Scene liveScene;
static void startLive(void) {
    liveAscending = liveTouched = 0;
    startedAt = now();
    ZeroMemory(&snap, sizeof snap);
    glideCount = liveScroll = 0;
    liveRise = 0;
    liveBytes = liveFiles = 0;
    liveTime = startedAt;
}
static void figure(float x, float y, const WCHAR *value, const WCHAR *name) {
    text((Box){x, y, x + F(220), y + F(26)}, value, type.medium, ink.text, TEXT_LEFT);
    text((Box){x, y + F(23), x + F(220), y + F(42)}, name, type.fine, contrast ? ink.text : 0xffd3c9ea, TEXT_LEFT);
}
static void drawLive(Box win) {
    float w = wide(win), h = tall(win), hero = min(F(290), max(F(196), h * .36f)), side = F(28);
    gfxFill((Box){0, hero, w, h}, ink.night);
    float row = F(34), first = hero + F(50);
    livePane = (Box){F(16), hero + F(12), w - F(16), h - F(16)};
    liveFit = max(1, min(99, (int)((livePane.b - first - F(4)) / row)));
    snapshot(liveFit);
    liveMore = snap.more;
    float follow = motion ? 1 - expf(-(float)(frameTime - liveTime) / 110) : 1;
    liveTime = frameTime;
    float part = snap.total ? (float)snap.done / snap.total : 0;
    liveRise += (part - liveRise) * follow * .5f;
    liveBytes += ((double)snap.weight - liveBytes) * follow;
    liveFiles += ((double)snap.files - liveFiles) * follow;
    scene(&liveScene, (Box){0, 0, w, hero}, .72f, liveRise, .42f);
    if (!contrast) // Keep the figures readable whatever the light does.
        gfxGlow(0, hero * .55f, w * .55f, hero * 1.1f, (Box){0, 0, w * .6f, hero}, 0xd0100d20, 1);
    WCHAR s[560], a[40], b[40];
    int sec = (int)((frameTime - startedAt) / 1000);
    const WCHAR *active = *snap.path ? snap.path : nextPath;
    WCHAR shortPath[MAX_PATH];
    if (!PathCompactPathExW(shortPath, active, (UINT)max(30, w / F(13)), 0))
        *shortPath = 0;
    swprintf(s, len(s), L"%ls %ls", stop ? L"Stopping after" : L"Reading", shortPath);
    text((Box){side, F(50), w - F(170), F(72)}, s, type.fine, contrast ? ink.text : 0xffe4dcf5, TEXT_LEFT);
    bytes((Q)liveBytes, s);
    int font = hero > F(230) ? type.huge : type.head;
    float fh = hero > F(230) ? F(84) : F(46), y = F(70);
    text((Box){side, y, w, y + fh}, s, font, ink.text, TEXT_LEFT);
    y += fh + F(4);
    countText((Q)(liveFiles + .5), a);
    figure(side, y, a, L"files found");
    swprintf(s, len(s), L"%ls of %ls", countText(snap.done, a), countText(snap.total, b));
    figure(side + F(150), y, s, L"folders read");
    swprintf(s, len(s), L"%d:%02d", sec / 60, sec % 60);
    figure(side + F(330), y, s, L"elapsed");
    if (w > F(860)) {
        double rate = snap.files / max(.25, (frameTime - startedAt) / 1000);
        figure(side + F(430), y, countText((Q)rate, a), L"files a second");
    }
    meter((Box){side, hero - F(18), side + min(F(560), w - 2 * side), hero - F(13)}, liveRise, ink.sun);
    swprintf(s, len(s), L"Scanning. %ls files, %u of %u folders read.", countText(snap.files, a), snap.done, snap.total);
    zone(KEY(K_FACT, 1), (Box){side, F(50), w * .6f, hero - F(8)}, keep(s), AS_TEXT);
    button(KEY(K_CMD, CMD_STOP), (Box){w - F(150), hero - F(58), w - side, hero - F(18)}, L"\xe71a", L"Stop scan", SOLID, -1, stop != 0);

    card(livePane, F(12));
    float right = livePane.r - F(18), l = livePane.l;
    int roomy = w > F(760);
    float state = right - F(104), size = state - F(24), files = size - F(100), share = files - (roomy ? F(96) : 0);
    Box head = {l + F(18), livePane.t, livePane.r, livePane.t + F(36)};
    text(head, L"Folder", type.fineStrong, ink.dim, TEXT_LEFT);
    if (roomy)
        text((Box){share, head.t, files, head.b}, L"Files", type.fineStrong, ink.dim, TEXT_RIGHT);
    Box sorter = {files, head.t, size, head.b};
    U key = KEY(K_HEAD, BY_SIZE);
    zone(key, sorter, liveAscending ? L"On disk, smallest first" : L"On disk, largest first", AS_HEAD)->tab = 1;
    text(sorter, liveAscending ? L"On disk  \x2191" : L"On disk  \x2193", type.fineStrong, blend(ink.violet, ink.text, warmth(key)), TEXT_RIGHT);
    if (focused(key))
        ring(grow4(sorter, F(4), -F(4)), F(5));
    text((Box){state, head.t, right, head.b}, L"Status", type.fineStrong, ink.dim, TEXT_LEFT);
    gfxFill((Box){l + F(12), head.b, livePane.r - F(12), head.b + 1}, ink.line);
    gfxPushClip((Box){l, head.b + 1, livePane.r, livePane.b - F(4)});
    typeof(glides) next;
    int count = 0;
    Zone *z = zone(KEY(K_LIST, 2), (Box){l, first, livePane.r, livePane.b}, L"Folders found so far", AS_TREE);
    z->tab = 0;
    for (U j = 0; j < snap.count; j++) {
        LiveRow *v = &snap.rows[j];
        float to = first + j * row, at = to;
        for (int i = 0; i < glideCount; i++)
            if (glides[i].id == v->id)
                at = glides[i].y + (to - glides[i].y) * follow;
        if (fabsf(at - to) < .6f)
            at = to;
        next[count].id = v->id;
        next[count++].y = at;
        Box r = {l + F(5), at, livePane.r - F(5), at + row};
        key = KEY(K_BRANCH, v->id);
        static const WCHAR *states[] = {L"Queued", L"Reading", L"Done", L"Partial"};
        bytes(v->weight, a);
        swprintf(s, len(s), L"%ls, %ls, %u files, %ls", v->name, a, v->files, states[v->state]);
        Zone *q = zone(key, r, keep(s), AS_TREE_ROW);
        q->on = 0;
        float heat = warmth(key);
        if (heat > 0)
            gfxRound((Box){r.l, r.t + 1, r.r, r.b - 1}, F(6), contrast ? ink.select : blend(ink.panel, ink.raised, heat));
        int lit = contrast && heat > 0;
        float x = l + F(14) + F(18) * min(8, v->depth), my = (r.t + r.b) / 2;
        if (v->child)
            glyph(x + F(8), my, v->open ? L"\xe70d" : L"\xe76c", type.iconSmall, on(ink.soft, lit));
        glyph(x + F(28), my, L"\xe8b7", type.icon, on(v->state == 1 ? ink.sun : ink.violet, lit));
        text((Box){x + F(46), r.t, share - F(8), r.b}, v->name, v->id ? type.body : type.strong, on(ink.text, lit), TEXT_LEFT);
        if (roomy)
            text((Box){share, r.t, files, r.b}, countText(v->files, b), type.fine, on(ink.soft, lit), TEXT_RIGHT);
        text((Box){files, r.t, size, r.b}, a, type.strong, on(ink.text, lit), TEXT_RIGHT);
        Ink tone = v->state == 1 ? ink.sun : v->state == 2 ? ink.violet : v->state == 3 ? ink.ember : ink.dim;
        glyph(state + F(7), my, v->state == 1 ? L"\xe895" : v->state == 2 ? L"\xe73e" : v->state == 3 ? L"\xe7ba" : L"\xe823", type.iconSmall, on(tone, lit));
        text((Box){state + F(22), r.t, right, r.b}, states[v->state], type.fine, on(v->state ? ink.text : ink.dim, lit), TEXT_LEFT);
    }
    gfxPopClip();
    if (!snap.count)
        text((Box){l, first, livePane.r, first + F(50)}, L"Opening the location...", type.body, ink.soft, TEXT_CENTER);
    memcpy(glides, next, sizeof glides);
    glideCount = count;
    moving |= motion;
}
