// One span per contiguous batch of siblings, without copying names or per-file metadata.
typedef struct {
    U first, end;
} Span;
static Span *spans;
static U nspans, focusId, tiles[TILES], tileCount, oldTop;
static int previousLogical, liveTouched;
static char previous[4096];
static U removedCount;
static BYTE *removed, *opened, *matched, *folded;
static U parentId(U i) { return db.par[i] & ~DIR; }
static int bit(BYTE *a, U i) { return a && (a[i >> 3] & (1u << (i & 7))); }
static void mark(BYTE *a, U i) { a[i >> 3] |= 1u << (i & 7); }
static int expanded(U i) { return matched ? !bit(folded, i) : bit(opened, i); }
static void reveal(U i) {
    for (;;) {
        mark(opened, i);
        if (!i)
            break;
        i = parentId(i);
    }
}
static int compareSpan(const void *a, const void *b) {
    U x = ((const Span *)a)->first, y = ((const Span *)b)->first;
    int c = (int)parentId(x) - (int)parentId(y);
    return c ? c : (int)x - (int)y;
}
static U firstSpan(U i) {
    U lo = 0, hi = nspans;
    while (lo < hi) {
        U mid = (lo + hi) / 2;
        if (parentId(spans[mid].first) < i)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}
#define CHILDREN(p, k, j)                                                                          \
    for (U k = firstSpan(p); k < nspans && parentId(spans[k].first) == (p); k++)                   \
        for (U j = spans[k].first; j < spans[k].end; j++)
static int hasKids(U i) {
    if (!(db.par[i] & DIR))
        return 0;
    CHILDREN(i, k, j) if (!bit(removed, j) && (!matched || bit(matched, j))) return 1;
    return 0;
}
static void clearIndex(void) {
    free(removed);
    removed = NULL;
    removedCount = 0;
    free(spans);
    spans = NULL;
    nspans = 0;
    free(opened);
    opened = NULL;
    free(matched);
    matched = NULL;
    free(folded);
    folded = NULL;
    focusId = oldTop = tileCount = 0;
}
static void indexTree(void) {
    if (!db.n)
        return;
    U count = 0;
    for (U i = 1; i < db.n; i++)
        if (i == 1 || parentId(i) != parentId(i - 1))
            count++;
    spans = malloc(sizeof(Span) * (count + 1));
    opened = calloc((db.n + 7) / 8, 1);
    if (!spans || !opened) {
        db.limited = 1;
        return;
    }
    for (U i = 1; i < db.n;) {
        U start = i++;
        while (i < db.n && parentId(i) == parentId(start))
            i++;
        spans[nspans++] = (Span){start, i};
    }
    qsort(spans, nspans, sizeof(Span), compareSpan);
    AcquireSRWLockShared(&gate);
    int automatic = !liveTouched;
    if (automatic)
        mark(opened, 0);
    if (branches)
        for (U i = 0; i < discovered; i++)
            if (branches[i].open)
                mark(opened, branches[i].id);
    ReleaseSRWLockShared(&gate);
    // Open at most two dominant levels. Never override manual disclosure choices.
    if (automatic)
        for (int depth = 0; depth < 2; depth++) {
            U next = 0;
            CHILDREN(focusId, k, j)
            if ((db.par[j] & DIR) && metric()[j] > metric()[focusId] * 0.60 && hasKids(j)) {
                next = j;
                break;
            }
            if (!next)
                break;
            mark(opened, next);
            focusId = next;
        }
}
static int bySize(const void *a, const void *b) {
    Q x = metric()[*(U *)a], y = metric()[*(U *)b];
    return x < y ? 1 : x > y ? -1 : byName(a, b);
}
// Each ID follows its parent. Invalidate descendants in one pass, without re-reading the drive.
static int pruneItems(U *ids, U count) {
    if (!removed)
        removed = calloc((db.n + 7) / 8, 1);
    if (!removed)
        return 0;
    for (U k = 0; k < count; k++) {
        U id = ids[k];
        mark(removed, id);
        for (U p = parentId(id);; p = parentId(p)) {
            db.size[p] -= db.size[id];
            db.disk[p] -= db.disk[id];
            db.files[p] -= db.files[id];
            if (!p)
                break;
        }
    }
    removedCount = 0;
    for (U i = 1; i < db.n; i++) {
        if (bit(removed, parentId(i)))
            mark(removed, i);
        if (bit(removed, i))
            removedCount++;
    }
    while (bit(removed, focusId))
        focusId = parentId(focusId);
    free(matched);
    free(folded);
    matched = folded = NULL;
    return 1;
}
static U remaining(U n) {
    if (!removed)
        return n;
    U keep = 0;
    for (U i = 0; i < n; i++)
        if (!bit(removed, db.ids[i]))
            db.ids[keep++] = db.ids[i];
    return keep;
}
static void outline(void) {
    if (!opened || !spans)
        return;
    if (previousLogical == logical && matched && !strcmp(previous, job.query) && folded) {
        if (!bit(matched, 0))
            return;
    } else {
        free(matched);
        free(folded);
        matched = folded = NULL;
        previousLogical = logical;
        strcpy(previous, job.query);
        if (job.query[0]) {
            U bytes = (db.n + 7) / 8;
            matched = calloc(bytes, 1);
            folded = calloc(bytes, 1);
            if (!matched || !folded) {
                db.limited = 1;
                return;
            }
            U n = lens_query(db.par, db.n, db.off, db.n + 1, db.pool, db.used, metric(), db.n,
                             job.query, strlen(job.query), ALL, db.ids, db.n);
            n = remaining(n);
            if (!n)
                return;
            for (U i = 0; i < n; i++)
                mark(matched, db.ids[i]);
            for (U i = db.n - 1; i; i--)
                if (bit(matched, i))
                    mark(matched, parentId(i));
        }
    }
    // Output grows from the front, pending siblings from the back. Each ID occurs once.
    U sp = db.n;
    db.ids[--sp] = 0;
    while (sp < db.n) {
        U i = db.ids[sp++];
        db.ids[db.hits++] = i;
        if (!(db.par[i] & DIR) || !expanded(i))
            continue;
        U end = sp;
        CHILDREN(i, k, j) if (!bit(removed, j) && (!matched || bit(matched, j))) db.ids[--sp] = j;
        U n = end - sp, *v = db.ids + sp;
        if (n < 2)
            continue;
        U *tmp = job.order == 1 && n >= 128 ? malloc(n * sizeof(U)) : NULL;
        if (tmp) {
            lens_sort(metric(), db.n, v, n, tmp, n);
            free(tmp);
        } else
            qsort(v, n, sizeof(U), job.order == 2 ? byName : bySize);
        if (job.reverse)
            for (U j = 0; j < n / 2; j++) {
                U a = v[j];
                v[j] = v[n - j - 1];
                v[n - j - 1] = a;
            }
    }
}
static void mapChildren(U p) {
    tileCount = 0;
    CHILDREN(p, k, j) {
        Q size = metric()[j];
        if (bit(removed, j) || !size || (matched && !bit(matched, j)))
            continue;
        if (tileCount == TILES && size <= metric()[tiles[TILES - 1]])
            continue;
        U pos = min(tileCount, TILES - 1);
        while (pos && metric()[tiles[pos - 1]] < size) {
            tiles[pos] = tiles[pos - 1];
            pos--;
        }
        tiles[pos] = j;
        if (tileCount < TILES)
            tileCount++;
    }
}
