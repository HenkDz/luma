// The folder tree: what is open, what matches, what was removed.
static U focusId;
static int previousLogical, liveTouched;
static char previous[4096];
static U removedCount, matchCount;
static BYTE *removed, *opened, *matched, *folded, *heldFolds; // heldFolds: folded, carried over a refresh.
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
static __declspec(thread) const Index *sorting;
static int compareSpan(const void *a, const void *b) {
    U x = ((const Span *)a)->first, y = ((const Span *)b)->first;
    int c = (int)(sorting->par[x] & ~DIR) - (int)(sorting->par[y] & ~DIR);
    return c ? c : (int)x - (int)y;
}
static U spanAt(const Index *index, U folder) {
    U lo = 0, hi = index->nspans;
    while (lo < hi) {
        U mid = (lo + hi) / 2;
        if ((index->par[index->spans[mid].first] & ~DIR) < folder)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}
static U firstSpan(U i) { return spanAt(&db, i); }
#define CHILDREN(p, k, j)                                                                          \
    for (U k = firstSpan(p); k < db.nspans && parentId(db.spans[k].first) == (p); k++)                   \
        for (U j = db.spans[k].first; j < db.spans[k].end; j++)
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
    free(opened);
    opened = NULL;
    free(matched);
    matched = NULL;
    free(folded);
    folded = NULL;
    focusId = 0;
}
// Groups siblings, so that a folder's children are found without a list per folder.
static int indexSpans(Index *x) {
    U count = 0;
    for (U i = 1; i < x->n; i++)
        if (i == 1 || (x->par[i] ^ x->par[i - 1]) & ~DIR)
            count++;
    free(x->spans);
    x->nspans = 0;
    if (!(x->spans = malloc(sizeof(Span) * (count + 1))))
        return 0;
    for (U i = 1; i < x->n;) {
        U start = i++;
        while (i < x->n && !((x->par[i] ^ x->par[start]) & ~DIR))
            i++;
        x->spans[x->nspans++] = (Span){start, i};
    }
    sorting = x;
    qsort(x->spans, x->nspans, sizeof(Span), compareSpan);
    return 1;
}
static void indexTree(void) {
    if (!db.n)
        return;
    opened = calloc((db.n + 7) / 8, 1);
    if (!indexSpans(&db) || !opened) {
        db.limited = 1;
        return;
    }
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
static int byWhen(const void *a, const void *b) {
    U x = db.when[*(U *)a], y = db.when[*(U *)b];
    return x < y ? 1 : x > y ? -1 : byName(a, b);
}
static int bySize(const void *a, const void *b) {
    Q x = metric()[*(U *)a], y = metric()[*(U *)b];
    return x < y ? 1 : x > y ? -1 : byName(a, b);
}
static U firstName(U a, U b) {
    return lens_first(db.par, db.n, db.off, db.n + 1, db.pool, db.used, a, b);
}
// Follow the names of file i that `out` does not hold. Returns the one that comes first, or 0.
static U otherName(U i, const BYTE *out) {
    U best = 0;
    if (!(db.par[i] & DIR))
        for (U j = db.files[i]; j && j != i; j = db.files[j])
            if (!bit((BYTE *)out, j))
                best = best ? firstName(best, j) : j;
    return best;
}
static void coverBelow(BYTE *set) {
    for (U i = 1; i < db.n; i++)
        if (bit(set, parentId(i)))
            mark(set, i);
}
// The space that comes back when these items go, including everything inside them. `kept` is the space
// that stays because another name of the same file remains in this scan.
static Q reclaim(const U *ids, U count, Q *kept) {
    Q sum = 0;
    *kept = 0;
    BYTE *set = calloc((db.n + 7) / 8, 1);
    if (!set)
        return 0;
    for (U k = 0; k < count; k++)
        mark(set, ids[k]);
    coverBelow(set);
    for (U i = 1; i < db.n; i++) {
        if (!bit(set, i) || (db.par[i] & DIR) || bit(removed, i))
            continue;
        if (db.disk[i]) {
            if (db.files[i] && otherName(i, set))
                *kept += db.disk[i];
            else
                sum += db.disk[i];
        } else if (db.files[i]) { // Its space counts at another name. If that one stays, count it once here.
            U owner = ownerOf(&db, i), first = i;
            for (U j = db.files[i]; j && j != i; j = db.files[j])
                if (j < first && bit(set, j))
                    first = j;
            if (first == i && !bit(set, owner))
                *kept += db.disk[owner];
        }
    }
    free(set);
    return sum;
}
// Take items out of the index without reading the drive again. IDs follow their parents, so one pass
// reaches everything inside. Space that another name still holds moves to that name.
static int pruneItems(U *ids, U count) {
    if (!removed)
        removed = calloc((db.n + 7) / 8, 1);
    BYTE *was = malloc((db.n + 7) / 8);
    if (!removed || !was) {
        free(was);
        return 0;
    }
    memcpy(was, removed, (db.n + 7) / 8);
    for (U k = 0; k < count; k++) {
        U id = ids[k];
        if (bit(removed, id))
            continue;
        mark(removed, id);
        for (U p = parentId(id);; p = parentId(p)) {
            db.size[p] -= db.size[id];
            db.disk[p] -= db.disk[id];
            db.files[p] -= (db.par[id] & DIR) ? db.files[id] : 1;
            if (!p)
                break;
        }
    }
    coverBelow(removed);
    removedCount = 0;
    for (U i = 1; i < db.n; i++)
        removedCount += bit(removed, i) != 0;
    for (U i = 1; i < db.n; i++) {
        if (!bit(removed, i) || bit(was, i) || (db.par[i] & DIR) || !db.files[i])
            continue;
        U heir = otherName(i, removed), before = i;
        if (heir && db.disk[i]) {
            Q space = db.disk[i];
            for (U p = heir;; p = parentId(p)) {
                db.disk[p] += space;
                if (!p)
                    break;
            }
        }
        db.shared -= db.shared > 0;
        while (db.files[before] != i)
            before = db.files[before];
        db.files[before] = db.files[i] == before ? 0 : db.files[i];
        db.files[i] = 0;
    }
    free(was);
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
static U query(void) {
    return lens_query(db.par, db.n, db.off, db.n + 1, db.pool, db.used, metric(), db.n, job.query,
                      strlen(job.query), job.scope, db.ids, db.n, db.when, db.n, db.kin,
                      db.kin ? db.n : 0, db.files, db.n, clockNow());
}
// Largest, newest or alphabetical first. job.reverse flips it.
enum { BY_SIZE = 1, BY_NAME, BY_DATE };
static void arrange(U *v, U n) {
    if (n < 2 || !job.order) // Order 0 keeps the disk order, for the benchmark.
        return;
    U *tmp = job.order != BY_NAME && n >= 128 ? malloc(n * sizeof(U)) : NULL;
    if (tmp && job.order == BY_DATE)
        lens_sort_date(db.when, db.n, v, n, tmp, n);
    else if (tmp)
        lens_sort(metric(), db.n, v, n, tmp, n);
    else
        qsort(v, n, sizeof(U), job.order == BY_NAME ? byName : job.order == BY_DATE ? byWhen : bySize);
    free(tmp);
    if (job.reverse)
        for (U j = 0; j < n / 2; j++) {
            U a = v[j];
            v[j] = v[n - j - 1];
            v[n - j - 1] = a;
        }
}
static void outline(void) {
    if (!opened || !db.spans)
        return;
    if (previousLogical == logical && matched && !strcmp(previous, job.query) && folded) {
        if (!bit(matched, 0))
            return;
    } else {
        free(matched);
        free(folded);
        matched = folded = NULL;
        previousLogical = logical;
        if (!job.query[0]) {
            free(heldFolds);
            heldFolds = NULL;
        }
        strcpy(previous, job.query);
        if (job.query[0]) {
            U bytes = (db.n + 7) / 8;
            matched = calloc(bytes, 1);
            folded = heldFolds ? heldFolds : calloc(bytes, 1);
            heldFolds = NULL;
            if (!matched || !folded) {
                db.limited = 1;
                return;
            }
            U n = query();
            matchCount = n = remaining(n);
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
        arrange(db.ids + sp, end - sp);
    }
}
