// What changed since an earlier scan. The worker pairs a summary with the scan on screen and works out
// the shortest honest explanation: rows do not overlap, and together they add up to the difference.
extern U lens_match(U *, size_t, Q *, size_t, BYTE *, size_t, Q *, size_t, Q *, size_t, U *, size_t, U *, size_t,
                    U *, size_t, Q);
enum { SAME, GREW, SHRANK, ADDED, GONE, UNREAD, HIDDEN };
typedef struct {
    U id, old;   // ALL when it is gone now, or was not there.
    U up, first, next;
    Q was, is;
    long long delta;
    BYTE state, folder;
} Step;
typedef struct {
    U step;
    long long amount;
    int rest; // What is left of a folder after its larger changes have their own rows.
} Line;
typedef struct {
    int ready, failed;
    Past past;
    Step *step;
    U *byId, n, ids;
    Line *line;
    int lines;
    Q most, sum[HIDDEN]; // Largest row, and the total by state.
    long long net;
    U unread, head;
} Change;
static Change change, nextChange; // The worker fills nextChange. The window swaps it in when idle.
static struct {
    Q born, disk;
    U files;
    WCHAR name[70];
} pasts[PASTS_KEPT + 1];
static int pastCount;
static Q since;     // The chosen earlier scan by its time. 0 lets Luma choose.
static int marks;   // Show changes in the tree and on the map.

static void dropChange(Change *c) {
    dropPast(&c->past);
    release(c->step);
    free(c->byId);
    free(c->line);
    ZeroMemory(c, sizeof *c);
}
static Q size64(long long v) { return v < 0 ? (Q)-v : (Q)v; }
static const Change *sortingChange; // The worker is the only one who sorts.
static int byStepId(const void *a, const void *b) {
    U x = sortingChange->step[*(U *)a].id, y = sortingChange->step[*(U *)b].id;
    return x < y ? -1 : x > y;
}
static int byAmount(const void *a, const void *b) {
    Q x = size64(((Line *)a)->amount), y = size64(((Line *)b)->amount);
    return x > y ? -1 : x < y ? 1 : (int)((Line *)a)->step - (int)((Line *)b)->step;
}
static int hasGap(const Q *list, U n, Q key) {
    for (U i = 0; i < n; i++)
        if (list[i] == key)
            return 1;
    return 0;
}
// A folder that only one of the two scans could read says nothing about change. Leave it out of its parents.
static void leaveOut(Change *c, U k) {
    for (U a = c->step[k].up; a != ALL; a = c->step[a].up)
        if (c->step[a].state == UNREAD)
            return;
    long long d = c->step[k].delta;
    c->step[k].state = UNREAD;
    c->unread++;
    for (U a = k; a != ALL; a = c->step[a].up)
        c->step[a].delta -= d;
}
static void explain(Change *c) {
    U *stack = malloc((c->n + 1) * 4ull), sp = 0;
    int room_ = 256;
    c->line = malloc(room_ * sizeof(Line));
    if (!stack || !c->line) {
        free(stack);
        c->failed = 1;
        return;
    }
    Q all = 0;
    for (U k = c->step[0].first; k != ALL; k = c->step[k].next)
        all += size64(c->step[k].delta);
    Q tiny = max(1, max(all, size64(c->step[0].delta)) / 200);
    stack[sp++] = 0;
    while (sp) {
        U f = stack[--sp];
        Step *s = c->step + f;
        long long rest = s->delta, big = 0, amount = s->delta;
        Q sum = 0, bigSum = 0, files = 0;
        U bigFiles = 0, count = 0;
        for (U k = s->first; k != ALL; k = c->step[k].next) {
            Q d = size64(c->step[k].delta);
            rest -= c->step[k].delta;
            sum += d;
            files += c->step[k].folder ? 0 : d;
            if (d >= tiny) {
                big += c->step[k].delta;
                bigSum += d;
                bigFiles += !c->step[k].folder;
                count++;
            }
        }
        sum += size64(rest);
        int split_ = s->folder && s->state != ADDED && s->state != GONE && count;
        // Many files of one folder read better as one row, unless they cancel each other out.
        if (split_ && size64(s->delta) >= sum / 2 && (bigSum < sum * .6 || (bigFiles > 3 && files >= sum / 2)))
            split_ = 0;
        if (split_) {
            for (U k = s->first; k != ALL; k = c->step[k].next)
                if (size64(c->step[k].delta) >= tiny)
                    stack[sp++] = k;
            amount = s->delta - big;
            if (size64(amount) < tiny)
                continue;
        }
        if (!amount)
            continue;
        if (c->lines == room_) {
            Line *more = realloc(c->line, (room_ *= 2) * sizeof(Line));
            if (!more)
                break;
            c->line = more;
        }
        c->line[c->lines++] = (Line){f, amount, split_};
        c->sum[split_ ? amount > 0 ? GREW : SHRANK : s->state] += size64(amount);
    }
    free(stack);
    qsort(c->line, c->lines, sizeof(Line), byAmount);
    c->most = c->lines ? size64(c->line[0].amount) : 0;
    // The headline names the deepest folder that explains most of the difference.
    for (U at = 0, go = 1; go;) {
        go = 0;
        c->head = at;
        for (U k = c->step[at].first; k != ALL && !go; k = c->step[k].next)
            if (c->step[k].folder && c->step[k].id != ALL && (c->step[k].delta > 0) == (c->net > 0) &&
                size64(c->step[k].delta) >= size64(c->net) * .6)
                at = k, go = 1;
    }
}
// Fills c from its summary and the index on screen.
static void compareWith(Change *c) {
    enum { EXTRA = 200000 };
    Past *a = &c->past;
    U n = a->h.n, size = 1024;
    while (size < 2 * n)
        size *= 2;
    Q *keys = room(db.n * 8ull), *old = room(n * 8ull);
    U *slots = room(size * 4ull), *hit = room(n * 4ull), *extra = room(EXTRA * 4ull);
    c->failed = 1;
    if (!keys || !old || !slots || !hit || !extra)
        goto done;
    lens_paths(db.par, db.n, db.off, db.n + 1, db.pool, db.used, keys, db.n);
    lens_paths(a->par, n, a->off, n + 1, a->pool, a->h.used, old, n);
    Q least = max(a->h.least, db.disk[0] / EXTRA);
    U more = lens_match(db.par, db.n, db.disk, db.n, removed, removed ? (db.n + 7) / 8 : 0, keys, db.n, old, n, slots, size,
                        hit, n, extra, EXTRA, max(1, least));
    c->n = n + more;
    if (!(c->step = room(c->n * sizeof(Step))) || !(c->byId = malloc(c->n * 4ull)))
        goto done;
    for (U i = 0; i < n; i++) {
        U id = hit[i];
        c->step[i] = (Step){id, i, i ? a->par[i] & ~DIR : ALL, ALL, ALL, a->disk[i], id == ALL ? 0 : db.disk[id], 0,
                            id == ALL ? GONE : SAME, (a->par[i] & DIR) != 0};
        if (id != ALL && !!(db.par[id] & DIR) != c->step[i].folder)
            c->step[i].folder = 0; // A file took a folder's place, or the reverse. Show it as one item.
    }
    // Entries that the summary lists, by their number now, to find the folder of a new one.
    for (U i = 0; i < n; i++)
        if (hit[i] != ALL)
            c->byId[c->ids++] = i;
    sortingChange = c;
    qsort(c->byId, c->ids, sizeof(U), byStepId);
    for (U j = 0; j < more; j++) {
        U p = parentId(extra[j]), lo = 0, hi = c->ids;
        while (lo < hi) {
            U mid = (lo + hi) / 2;
            if (c->step[c->byId[mid]].id < p)
                lo = mid + 1;
            else
                hi = mid;
        }
        if (lo == c->ids || c->step[c->byId[lo]].id != p)
            goto done;
        c->step[n + j] = (Step){extra[j], ALL, c->byId[lo], ALL, ALL, 0, db.disk[extra[j]], 0, ADDED, (db.par[extra[j]] & DIR) != 0};
    }
    for (U i = 0; i < c->n; i++)
        c->step[i].delta = (long long)c->step[i].is - (long long)c->step[i].was;
    // Gaps: folders that one scan read and the other could not.
    Q *gaps = malloc((db.bads + 1ull) * 8);
    if (!gaps)
        goto done;
    U gapCount = 0;
    for (U i = 0; i < db.bads; i++)
        if (!bit(removed, db.bad[i]))
            gaps[gapCount++] = pathKey(&db, db.bad[i]);
    for (U i = 0; i < n; i++) {
        int then = hasGap(a->bad, a->h.bads, old[i]), today = hasGap(gaps, gapCount, old[i]);
        if (then != today && c->step[i].state != GONE)
            leaveOut(c, i);
    }
    for (U j = n; a->h.bads && j < c->n; j++)
        if (c->step[j].folder && hasGap(a->bad, a->h.bads, pathKey(&db, c->step[j].id)))
            leaveOut(c, j);
    free(gaps);
    c->ids = 0;
    for (U i = 0; i < c->n; i++) {
        Step *s = c->step + i, *up = s->up == ALL ? NULL : c->step + s->up;
        if (up && (up->state == GONE || up->state == HIDDEN || up->state == UNREAD || !up->folder)) {
            s->state = HIDDEN; // Its folder already says it.
            continue;
        }
        if (s->state == SAME && s->delta)
            s->state = s->delta > 0 ? GREW : SHRANK;
        if (s->id != ALL && s->state != SAME)
            c->byId[c->ids++] = i;
        if (up && s->delta) {
            s->next = up->first;
            up->first = i;
        }
    }
    sortingChange = c;
    qsort(c->byId, c->ids, sizeof(U), byStepId);
    c->net = c->step[0].delta;
    c->failed = 0;
    explain(c);
done:
    release(keys);
    release(old);
    release(slots);
    release(hit);
    release(extra);
    c->ready = !c->failed;
}
// How one entry on screen changed. Entries that are not listed did not change by enough to be known.
static int changeOf(U id, long long *amount) {
    *amount = 0;
    if (!change.ready)
        return SAME;
    for (U at = id;; at = parentId(at)) {
        U lo = 0, hi = change.ids;
        while (lo < hi) {
            U mid = (lo + hi) / 2;
            if (change.step[change.byId[mid]].id < at)
                lo = mid + 1;
            else
                hi = mid;
        }
        const Step *s = lo < change.ids ? change.step + change.byId[lo] : NULL;
        if (s && s->id == at) {
            if (at == id) {
                *amount = s->delta;
                return s->state;
            }
            if (s->state == UNREAD)
                return UNREAD;
            if (s->state == ADDED) { // Inside something new.
                *amount = (long long)db.disk[id];
                return ADDED;
            }
            return SAME;
        }
        if (!at)
            return SAME;
    }
}
// Path below the scanned location, for items that may no longer exist.
static void pathThen(U step, WCHAR *out, int cap) {
    const Step *s = change.step + step;
    static WCHAR path[CAP];
    *out = 0;
    if (s->id != ALL) {
        if (full(s->id, path)) {
            const WCHAR *p = path + min(wcslen(path), wcslen(db.root));
            lstrcpynW(out, *p == '\\' ? p + 1 : p, cap);
        }
        return;
    }
    U chain[256];
    int n = 0, used = 0;
    for (U i = s->old; i && n < len(chain); i = change.past.par[i] & ~DIR)
        chain[n++] = i;
    while (n--) {
        U i = chain[n];
        int m = MultiByteToWideChar(CP_UTF8, 0, change.past.pool + change.past.off[i], change.past.off[i + 1] - change.past.off[i],
                                    out + used, cap - used - 2);
        if (!m)
            break;
        used += m;
        if (n)
            out[used++] = '\\';
        out[used] = 0;
    }
}
// Earlier complete scans of the location on screen, newest first.
static void listPasts(void) {
    WCHAR pattern[60];
    pastCount = 0;
    if (!db.key)
        return;
    Saved *s = malloc(sizeof(Saved) * (PASTS_KEPT + 4));
    swprintf(pattern, len(pattern), L"%016llx-*.past", db.key);
    int n = s ? listSaved(pattern, "LUMAPAST", db.key, s, PASTS_KEPT + 4, 0) : 0;
    for (int i = 0; i < n && pastCount < len(pasts); i++)
        if (s[i].h.born < db.born && s[i].h.whole) {
            pasts[pastCount].born = s[i].h.born;
            pasts[pastCount].disk = s[i].h.disk;
            pasts[pastCount].files = s[i].h.files;
            wcscpy(pasts[pastCount++].name, s[i].name);
        }
    free(s);
}
// Without a choice: the newest scan that is at least an hour older than this one, else the newest.
static int basePast(void) {
    for (int i = 0; since && i < pastCount; i++)
        if (pasts[i].born == since)
            return i;
    for (int i = 0; i < pastCount; i++)
        if (db.born - pasts[i].born >= 36000000000ull)
            return i;
    return pastCount ? 0 : -1;
}
