// The sizes in every saved summary of this location, ready to look up one path. The worker reads them
// when the Changes view needs them; the window owns them afterwards. See history.h for the chart.
extern U lens_seek(Q *, size_t, Q);
extern U lens_leap(Q *, size_t, BYTE *, size_t, U, U *, size_t);
typedef struct {
    WCHAR name[70];
    Q born, least;
    Q *keys, *disk, *bad; // Path numbers, their sizes, and the folders that could not be read.
    U n, bads;
    U *gap, gaps;         // Folders of today that only one of the two scans could read.
    int failed;           // The summary cannot be used. That says nothing about the disk.
} Stop;
typedef struct {
    int n, ready;
    Stop stop[PASTS_KEPT + 1]; // Newest first, like pasts.
} Trail;
static Trail trail, nextTrail; // The worker fills nextTrail. The window swaps it in when idle.

static void dropTrail(Trail *t) {
    for (int i = 0; i < t->n; i++) {
        free(t->stop[i].keys);
        release(t->stop[i].disk);
        release(t->stop[i].bad);
        free(t->stop[i].gap);
    }
    ZeroMemory(t, sizeof *t);
}
// Does the trail still hold exactly the scans on the list?
static int trailFits(void) {
    if (!trail.ready || trail.n != pastCount)
        return 0;
    for (int i = 0; i < pastCount; i++)
        if (trail.stop[i].born != pasts[i].born)
            return 0;
    return 1;
}
static void planTrail(Trail *t) {
    dropTrail(t);
    for (int i = 0; i < pastCount; i++) {
        t->stop[i].born = pasts[i].born;
        wcscpy(t->stop[i].name, pasts[i].name);
    }
    t->n = pastCount;
}
static int byKey(const void *a, const void *b) {
    Q x = *(Q *)a, y = *(Q *)b;
    return x < y ? -1 : x > y;
}
static void readStop(Stop *s, Q key) {
    WCHAR path[700];
    Past a;
    s->failed = 1;
    if (!scansPath(path, len(path), s->name) || !readPast(path, key, &a))
        return;
    // Another file may have taken this name since the list was made.
    if (a.h.born == s->born && a.h.whole && (s->keys = malloc(a.h.n * 8ull))) {
        lens_paths(a.par, a.h.n, a.off, a.h.n + 1, a.pool, a.h.used, s->keys, a.h.n);
        s->n = a.h.n;
        s->bads = a.h.bads;
        s->least = a.h.least;
        s->disk = a.disk; // These two stay, the rest goes.
        s->bad = a.bad;
        a.disk = a.bad = NULL;
        s->failed = 0;
    }
    dropPast(&a);
}
typedef struct {
    Q key;
    U id;
} Closed;
// A folder that only one of two scans could read makes every folder above it look larger or smaller.
// The summaries name such folders by number, so find out which folders of today they are.
static void findGaps(Trail *t) {
    U here = 0, count = 0, most = 0, size = 1024, none = 0;
    Closed *today = malloc((db.bads + 1ull) * sizeof *today); // Sorted, because a drive can have many of them.
    for (int i = 0; i < t->n; i++)
        most += t->stop[i].bads;
    Q *want = malloc((most + 1ull) * 8);
    U *hit = room(most * 4ull), *slots = NULL;
    Q *keys = NULL;
    int ok = today && want && hit;
    for (U i = 0; ok && i < db.bads; i++)
        if (!bit(removed, db.bad[i]))
            today[here++] = (Closed){pathKey(&db, db.bad[i]), db.bad[i]};
    if (ok) {
        qsort(today, here, sizeof *today, byKey);
        for (int i = 0; i < t->n; i++)
            if (!t->stop[i].failed)
                qsort(t->stop[i].bad, t->stop[i].bads, 8, byKey);
        for (int i = 0; i < t->n; i++)
            for (U k = 0; k < t->stop[i].bads; k++)
                if (!bsearch(t->stop[i].bad + k, today, here, sizeof *today, byKey))
                    want[count++] = t->stop[i].bad[k];
        qsort(want, count, 8, byKey);
        U n = 0;
        for (U i = 0; i < count; i++)
            if (!i || want[i] != want[i - 1])
                want[n++] = want[i];
        count = n;
    }
    if (ok && count) { // Rare: usually the same folders are closed every time.
        while (size < 2 * count)
            size *= 2;
        ok = (keys = room(db.n * 8ull)) && (slots = room(size * 4ull));
        if (ok) {
            lens_paths(db.par, db.n, db.off, db.n + 1, db.pool, db.used, keys, db.n);
            lens_match(db.par, db.n, db.disk, db.n, removed, removed ? (db.n + 7) / 8 : 0, keys, db.n, want, count, slots, size, hit, count, &none, 1, ~0ull);
        }
    }
    for (int i = 0; i < t->n; i++) {
        Stop *s = t->stop + i;
        if (s->failed)
            continue;
        if (!ok || !(s->gap = malloc((s->bads + here + 1ull) * 4))) { // Better no size than a wrong one.
            s->failed = 1;
            continue;
        }
        for (U k = 0; count && k < s->bads; k++) {
            Q *at_ = bsearch(s->bad + k, want, count, 8, byKey);
            U id = at_ ? hit[at_ - want] : ALL;
            if (id != ALL && db.disk[id])
                s->gap[s->gaps++] = id;
        }
        for (U k = 0; here && k < s->n; k++) {
            Closed *at_ = s->disk[k] ? bsearch(s->keys + k, today, here, sizeof *today, byKey) : NULL;
            if (at_ && !bsearch(s->keys + k, s->bad, s->bads, 8, byKey) && s->gaps < s->bads + here)
                s->gap[s->gaps++] = at_->id;
        }
    }
    free(today);
    free(want);
    release(hit);
    release(slots);
    release(keys);
}
static void loadTrail(Trail *t) {
    for (int i = 0; i < t->n; i++)
        readStop(t->stop + i, db.key);
    findGaps(t);
    t->ready = 1;
}

// One item through all scans, oldest first. The last column is the scan on screen.
// Not readable then; listed; below what the summary lists, or not there; not fully comparable; the summary itself is unusable.
enum { UNKNOWN, SEEN, SMALL, PARTLY, DAMAGED };
#define COLUMNS (PASTS_KEPT + 2)
typedef struct {
    int n;
    Q size[COLUMNS], born[COLUMNS], least[COLUMNS];
    BYTE how[COLUMNS];
} Trace;
// chain holds the path numbers from the root to the item. id is ALL when the item is gone now.
static void traceItem(const Trail *t, const Q *chain, U depth, U id, Trace *out) {
    ZeroMemory(out, sizeof *out);
    out->n = t->n + 1;
    for (int c = 0; c < t->n; c++) {
        const Stop *s = t->stop + t->n - 1 - c;
        out->born[c] = s->born;
        out->least[c] = s->least;
        if (s->failed) {
            out->how[c] = DAMAGED;
            continue;
        }
        int closed = 0;
        for (U k = 0; k < depth && !closed; k++)
            closed = hasGap(s->bad, s->bads, chain[k]);
        if (closed)
            continue;
        U at_ = lens_seek(s->keys, s->n, chain[depth - 1]);
        out->how[c] = at_ == ALL ? SMALL : SEEN;
        out->size[c] = at_ == ALL ? 0 : s->disk[at_];
        for (U k = 0, found = 0; id != ALL && k < s->gaps && !found; k++)
            for (U up = s->gap[k]; up && !found;)
                if ((up = parentId(up)) == id) {
                    out->how[c] = at_ == ALL ? UNKNOWN : PARTLY; // Not listed because most of it could not be read.
                    found = 1;
                }
    }
    int now_ = t->n;
    out->born[now_] = db.born;
    out->how[now_] = SEEN;
    out->size[now_] = id == ALL ? 0 : db.disk[id];
    for (U i = 0; id != ALL && i < db.bads; i++)
        if (db.bad[i] == id)
            out->how[now_] = UNKNOWN;
}
// The sizes that a sentence about change may use. "Below the floor" is not zero: when the item was that small in the
// nearest scan that lists it, nothing suggests a change. rough marks sizes that are only a bound.
static void settleTrace(const Trace *h, int base, Q *size, BYTE *known, BYTE *rough) {
    for (int c = 0; c < h->n; c++) {
        size[c] = h->size[c];
        known[c] = h->how[c] == SEEN || h->how[c] == SMALL;
        rough[c] = h->how[c] == SMALL && h->least[c] > 1;
        if (!rough[c] || c <= base)
            continue;
        int a = c - 1, b = c + 1;
        while (a >= base && a >= 0 && h->how[a] != SEEN)
            a--;
        while (b < h->n && h->how[b] != SEEN)
            b++;
        int before = a >= base && a >= 0, after = b < h->n;
        if ((before && h->size[a] < h->least[c]) || (after && h->size[b] < h->least[c] && h->size[b]))
            known[c] = 0;
        else if (before && after && h->size[b])
            size[c] = h->least[c] - 1; // It fell below the floor and came back. Claim no more than that.
    }
}
