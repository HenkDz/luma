// Hidden tests for shared space, saved scans and comparisons: LumaBench --check <empty folder>.
// They use real files, real hard links and the real save folder code, inside the folder given.
// Long buffers come from the heap, because static ones would count in the memory of every Luma window.
#define LONG_TEXT(name) static WCHAR *name; if (!name) name = malloc(CAP * sizeof(WCHAR))
#define SPARE_INDEX(name) static Index *name; if (!name) name = calloc(1, sizeof(Index))
static WCHAR bed[500];
static int step_;
#define MUST(x) must(x, #x, __LINE__)
static void must(int ok, const char *what, int line) {
    if (!ok) {
        printf("FAILED line %d: %s\n", line, what);
        fflush(stdout);
        ExitProcess(70);
    }
}
static const WCHAR *inBed(const WCHAR *tail) {
    static WCHAR s[4][900];
    WCHAR *p = s[step_++ & 3];
    swprintf(p, 900, L"%ls\\tree%ls%ls", bed, *tail ? L"\\" : L"", tail);
    return p;
}
static void putFile(const WCHAR *tail, U size) {
    DWORD done;
    BYTE *b = malloc(size + 1);
    for (U i = 0; i < size; i++)
        b[i] = (BYTE)(i * 31 + i / 251);
    HANDLE h = CreateFileW(inBed(tail), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    MUST(h != INVALID_HANDLE_VALUE);
    MUST(WriteFile(h, b, size, &done, NULL) && done == size);
    CloseHandle(h);
    free(b);
}
static void putFolder(const WCHAR *tail) { MUST(CreateDirectoryW(inBed(tail), NULL)); }
static void putLink(const WCHAR *tail, const WCHAR *to) { MUST(CreateHardLinkW(inBed(tail), inBed(to), NULL)); }
static void scanBed(void) {
    clearIndex();
    reset(&db);
    InterlockedExchange(&stop, 0);
    wcscpy(db.root, inBed(L""));
    scan(&db);
    db.key = identify(db.root);
    forgetTree();
    MUST(db.key && !db.stopped && !db.limited && !db.errors && indexSpans(&db));
}
static U entry(const WCHAR *tail) {
    LONG_TEXT(path);
    const WCHAR *want = inBed(tail);
    for (U i = 0; i < db.n; i++)
        if (full(i, path) && !_wcsicmp(path, want))
            return i;
    return ALL;
}
static U asked(const char *q) {
    release(db.ids);
    db.ids = room(db.n * 4ull);
    strcpy(job.query, q);
    job.scope = ALL;
    return remaining(query());
}
static Q sumOfFiles(void) {
    Q sum = 0;
    for (U i = 0; i < db.n; i++)
        if (!(db.par[i] & DIR) && !bit(removed, i))
            sum += db.disk[i];
    return sum;
}

// 1. Hard links count once, stay visible, and free nothing until the last one goes.
static void checkLinks(void) {
    scanBed();
    U a = entry(L"links\\a.bin"), b = entry(L"links\\b.bin"), c = entry(L"other\\c.bin"), one = entry(L"other\\one.bin");
    MUST(a != ALL && b != ALL && c != ALL && one != ALL);
    MUST(db.shared == 2 && namesOf(&db, a) == 3 && namesOf(&db, c) == 3 && namesOf(&db, one) == 1);
    Q space = db.disk[a], all = db.disk[0];
    MUST(space >= 200000 && !db.disk[b] && !db.disk[c] && ownerOf(&db, c) == a);
    MUST(db.size[b] == 200000 && all == sumOfFiles());
    MUST(asked("type:shared") == 3 && asked("b.bin type:shared") == 1 && asked("type:shared one") == 0 && asked("c.bin") == 1);
    // Every folder adds up to its own contents.
    for (U f = 0; f < db.n; f++)
        if (db.par[f] & DIR) {
            Q sum = 0;
            CHILDREN(f, k, j) sum += db.disk[j];
            MUST(sum == db.disk[f]);
        }
    Q stays, frees = reclaim(&a, 1, &stays);
    MUST(!frees && stays == space);
    frees = reclaim(&c, 1, &stays); // A name whose space counts elsewhere explains itself too.
    MUST(!frees && stays == space);
    U links = entry(L"links"), both[] = {links, c};
    frees = reclaim(&links, 1, &stays);
    MUST(stays == space && frees == db.disk[links] - space);
    MUST(reclaim(both, 2, &stays) >= space && !stays);
    // The name that carried the space goes: the space moves, and the total stays.
    MUST(pruneItems(&a, 1) && db.disk[0] == all && db.shared == 1 && db.disk[b] == space && db.disk[0] == sumOfFiles());
    MUST(namesOf(&db, b) == 2);
    Q rest = db.disk[links] - space;
    MUST(pruneItems(&links, 1) && db.disk[c] == space && db.disk[0] == all - rest && db.disk[0] == sumOfFiles() && !db.shared);
    MUST(namesOf(&db, c) == 1);
    MUST(pruneItems(&c, 1) && db.disk[0] == all - rest - space && db.disk[0] == sumOfFiles());
    puts("OK shared space: counted once, moved to the next name, freed with the last");
}

// 2. Saved scans.
static int filesIn(void) {
    int n;
    Q sum;
    storedNow(&n, &sum);
    return n;
}
static void savedName(WCHAR *path) {
    WCHAR name[80];
    swprintf(name, len(name), L"%016llx.luma", db.key);
    MUST(scansPath(path, 700, name));
}
static BYTE *readAll(const WCHAR *path, DWORD *n) {
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    MUST(h != INVALID_HANDLE_VALUE);
    DWORD size = GetFileSize(h, NULL);
    BYTE *b = malloc(size + 1);
    MUST(ReadFile(h, b, size, n, NULL) && *n == size);
    CloseHandle(h);
    return b;
}
static void writeAll(const WCHAR *path, const BYTE *b, DWORD n) {
    DWORD done;
    HANDLE h = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    MUST(h != INVALID_HANDLE_VALUE && WriteFile(h, b, n, &done, NULL) && done == n);
    CloseHandle(h);
}
// Gives a changed file correct checksums, as someone who knows the format would.
static void sign(BYTE *b, DWORD n) {
    Header *h = (Header *)b;
    size_t start = sizeof *h + 2ull * (h->rootChars + h->relChars);
    if (start > n || h->rootChars > n || h->relChars > n)
        return;
    h->length = n - start;
    Q hash = 0;
    for (size_t at = start; at + 4 <= n;) {
        size_t part = min(4 + (size_t) * (U *)(b + at), n - at);
        hash = lens_hash(b + at, part, hash);
        at += part;
    }
    h->body = hash;
    h->head = headerHash(h, (WCHAR *)(b + sizeof *h), (WCHAR *)(b + sizeof *h) + h->rootChars);
}
static int same(const Index *a, const Index *b) {
    size_t n = a->n;
    return a->n == b->n && a->used == b->used && a->shared == b->shared && a->folders == b->folders && a->born == b->born &&
           !memcmp(a->par, b->par, n * 4) && !memcmp(a->off, b->off, n * 4 + 4) && !memcmp(a->pool, b->pool, a->used) &&
           !memcmp(a->size, b->size, n * 8) && !memcmp(a->disk, b->disk, n * 8) && !memcmp(a->when, b->when, n * 4) &&
           !memcmp(a->files, b->files, n * 4);
}
static int opens(const WCHAR *path, const Place *p) {
    SPARE_INDEX(x);
    wcscpy(x->root, db.root);
    int ok = readScan(path, p, x);
    if (ok) { // Whatever is accepted must be safe to use.
        LONG_TEXT(out);
        MUST(indexSpans(x) && x->off[x->n] == x->used);
        for (U i = 0; i < x->n; i++) {
            U steps = 0;
            for (U j = x->files[i]; !(x->par[i] & DIR) && j && j != i; j = x->files[j])
                MUST(j < x->n && ++steps < x->n);
            MUST(!i || (x->par[i] & ~DIR) < i);
            fullIn(x, i, out);
            MUST(!wcsstr(out + wcslen(x->root), L"\\..") && !wcschr(out + 3, ':'));
        }
    } else
        MUST(!x->n && !x->par && !x->pool);
    reset(x);
    return ok;
}
static U dice(void) {
    static Q s = 88172645463325252ull;
    s ^= s << 13, s ^= s >> 7, s ^= s << 17;
    return (U)(s >> 16);
}
static void checkSaving(void) {
    static volatile LONG no;
    SPARE_INDEX(back);
    WCHAR path[700];
    DWORD n;
    scanBed();
    MUST(keeping() == NOT_ASKED && !saveIndex(&db, NULL, &no) && !PathIsDirectoryW(dataHome));
    MUST(setKeeping(0) && keeping() == KEEP_OFF && !saveIndex(&db, NULL, &no) && !filesIn());
    MUST(homeOf(path, 700, L"\\Scans") && !PathIsDirectoryW(path));
    MUST(setKeeping(1) && keeping() == KEEP_ON && saveIndex(&db, NULL, &no) && filesIn() == 2);
    // Private to this user: the folder inherits nothing and lists only the user, Windows and administrators.
    PSECURITY_DESCRIPTOR sd = malloc(4096);
    PACL acl;
    BOOL has, def;
    SECURITY_DESCRIPTOR_CONTROL how;
    DWORD rev;
    MUST(GetFileSecurityW(dataHome, DACL_SECURITY_INFORMATION, sd, 4096, &n) && GetSecurityDescriptorDacl(sd, &has, &acl, &def));
    MUST(has && acl && acl->AceCount == 3 && GetSecurityDescriptorControl(sd, &how, &rev) && (how & SE_DACL_PROTECTED));
    free(sd);

    Place *p = malloc(sizeof *p);
    MUST(locate(db.root, p));
    savedName(path);
    wcscpy(back->root, db.root);
    MUST(readScan(path, p, back) && same(&db, back));
    reset(back);
    // Partial scans are never saved.
    db.stopped = 1;
    MUST(!saveIndex(&db, NULL, &no));
    db.stopped = 0;
    // A save that is called off leaves nothing behind.
    static volatile LONG yes = 1;
    db.born++;
    MUST(!saveIndex(&db, NULL, &yes) && filesIn() == 2);
    db.born--;
    // After removing items in this window, the file holds what is left.
    U gone = entry(L"links");
    Q was = db.disk[0], stays, frees = reclaim(&gone, 1, &stays);
    MUST(pruneItems(&gone, 1) && saveIndex(&db, removed, &no));
    wcscpy(back->root, db.root);
    MUST(readScan(path, p, back) && back->n == db.n - removedCount && back->disk[0] == was - frees && back->files[0] == db.files[0]);
    reset(back);
    puts("OK saving: off writes nothing, private folder, exact copy, partial scans refused");

    // Damage. Cut the file at many places and flip bits everywhere.
    scanBed();
    MUST(saveIndex(&db, NULL, &no));
    BYTE *good = readAll(path, &n), *bad = malloc(n + 64);
    WCHAR hurt[700];
    MUST(scansPath(hurt, 700, L"hurt.luma"));
    writeAll(hurt, good, n);
    MUST(opens(hurt, p));
    int tried = 0;
    for (DWORD cut = 0; cut < n; cut += cut < 400 ? 1 : max(1, n / 300), tried++) {
        writeAll(hurt, good, cut);
        MUST(!opens(hurt, p));
    }
    for (DWORD at = 0; at < n; at += at < 400 ? 1 : max(1, n / 600), tried++) {
        memcpy(bad, good, n);
        bad[at] ^= 1u << (dice() & 7);
        writeAll(hurt, bad, n);
        MUST(!opens(hurt, p));
    }
    memcpy(bad, good, n);
    memset(bad + n, 0, 64);
    writeAll(hurt, bad, n + 64);
    MUST(!opens(hurt, p));
    printf("OK damage: %d cut or changed files refused\n", tried);

    // Hostile: every change below carries correct checksums.
    int taken = 0, rounds = 3000;
    for (int k = 0; k < rounds; k++) {
        DWORD size = n;
        memcpy(bad, good, n);
        for (int j = dice() % 4 + 1; j--;) {
            DWORD at = dice() % (k & 1 ? n : 400);
            bad[at] = (BYTE)(dice() & 1 ? dice() : bad[at] ^ 1u << (dice() & 7));
        }
        if (k % 7 == 0)
            size = dice() % n;
        if (size > sizeof(Header))
            sign(bad, size);
        writeAll(hurt, bad, size);
        taken += opens(hurt, p);
    }
    printf("OK hostile: %d signed changes, %d harmless ones opened, the rest refused\n", rounds, taken);
    struct {
        const char *what;
        size_t at;
        U value;
    } lies[] = {{"older version", offsetof(Header, version), 0}, {"newer version", offsetof(Header, version), JOURNAL_VERSION + 1},
                {"huge count", offsetof(Header, n), 60000000}, {"huge names", offsetof(Header, used), 0xfff00000u},
                {"many gaps", offsetof(Header, bads), 0xffffffffu}, {"long root", offsetof(Header, rootChars), 0x7fffffff},
                {"no entries", offsetof(Header, n), 0}, {"other location", offsetof(Header, key), 1}, {"other drive", offsetof(Header, serial), 1},
                {"header size", offsetof(Header, bytes), 100}, {"part of a scan", offsetof(Header, whole), 0}};
    for (int i = 0; i < len(lies); i++) {
        memcpy(bad, good, n);
        *(U *)(bad + lies[i].at) = lies[i].value;
        sign(bad, n);
        writeAll(hurt, bad, n);
        if (opens(hurt, p))
            printf("%s\n", lies[i].what), MUST(0);
    }
    // Entries that would lead outside the location or in circles.
    for (int i = 0; i < 6; i++) {
        WCHAR temp[700];
        U at = entry(L"other\\one.bin"), up = db.par[at], end = db.off[at];
        char c = db.pool[end], d = db.pool[end + 1];
        Q size = db.size[at];
        if (i == 0) db.par[at] = at;
        if (i == 1) db.par[at] = db.n + 5;
        if (i == 2) db.pool[end] = '\\';
        if (i == 3) db.pool[end] = ':';
        if (i == 4) db.pool[end] = 0;
        if (i == 5) db.size[at] = ~0ull;
        MUST(writeScan(&db, NULL, p, temp, &no));
        MUST(!opens(temp, p) && DeleteFileW(temp));
        db.par[at] = up;
        db.pool[end] = c, db.pool[end + 1] = d;
        db.size[at] = size;
    }
    puts("OK crafted headers, paths and circles refused");
    // The next save cleans up what cannot be read.
    memcpy(bad, good, n);
    bad[n / 2] ^= 1;
    ((Header *)bad)->version = 9;
    writeAll(hurt, bad, n);
    db.born++;
    MUST(saveIndex(&db, NULL, &no) && !PathFileExistsW(hurt));
    free(good);
    free(bad);
    free(p);
}
static void checkCheckpoint(void) {
    static volatile LONG no;
    SPARE_INDEX(back);
    WCHAR path[700], stream[760], *root = malloc(CAP * 4);
    Place *p = malloc(sizeof *p);
    MUST(root && p && locate(db.root, p));
    DWORD flags;
    if (!GetVolumeInformationW(p->volume, NULL, 0, NULL, NULL, &flags, NULL, 0) || !(flags & FILE_NAMED_STREAMS)) {
        free(root);
        free(p);
        puts("Skipped checkpoint round-trip on a volume without named streams");
        return;
    }

    forgetCheckpoint(&db);
    db.refs = room(db.n * 8ull);
    db.issues = malloc(sizeof(*db.issues));
    MUST(db.refs && db.issues);
    for (U i = 0; i < db.n; i++)
        db.refs[i] = (db.par[i] & DIR ? i : ownerOf(&db, i)) + 100u;
    db.journal = 0x2468;
    db.journalNext = 0x13579;
    db.issues[0] = (FolderIssue){0, 2, 3};
    db.issueCount = db.issueCapacity = 1;
    db.links = 2;
    db.errors = db.bads + 3;
    db.born++;
    MUST(saveIndex(&db, NULL, &no));
    savedName(path);
    Header h;
    HANDLE f = openSaved(path, "LUMASCAN", &h, root, root + CAP);
    MUST(f && h.version == KEEP_VERSION);
    CloseHandle(f);
    wcscpy(back->root, db.root);
    MUST(readScan(path, p, back) && same(&db, back) && back->journal == db.journal && back->journalNext == db.journalNext &&
         back->issueCount == 1 && !memcmp(back->issues, db.issues, sizeof(*db.issues)) &&
         !memcmp(back->refs, db.refs, db.n * 8ull));
    QuickRefs refs = {0};
    MUST(prepareQuickRefs(back, &refs) && quickSlot(&refs, db.refs[0])->folder == 1);
    free(refs.entries);
    reset(back);

    MUST(swprintf(stream, len(stream), L"%ls" CHECKPOINT_STREAM, path) > 0);
    DWORD n;
    BYTE *bytes = readAll(stream, &n);
    int files;
    Q withCheckpoint, without;
    MUST(n > sizeof(Checkpoint) && storedNow(&files, &withCheckpoint) == 1 && files >= 2);
    // A stream from a different saved generation must not enable quick refresh.
    ((Checkpoint *)bytes)->scan ^= 1;
    writeAll(stream, bytes, n);
    wcscpy(back->root, db.root);
    MUST(readScan(path, p, back) && same(&db, back) && !back->journal && !back->refs && !back->issueCount);
    reset(back);
    ((Checkpoint *)bytes)->scan ^= 1;
    bytes[n - 1] ^= 1;
    writeAll(stream, bytes, n);
    wcscpy(back->root, db.root);
    MUST(readScan(path, p, back) && same(&db, back) && !back->journal && !back->refs);
    reset(back);
    MUST(DeleteFileW(stream) && storedNow(&files, &without) == 1 && withCheckpoint - without == n);
    wcscpy(back->root, db.root);
    MUST(readScan(path, p, back) && same(&db, back) && !back->journal && !back->refs);
    reset(back);
    // Replacing a checkpoint-bearing save with a plain scan must remove the old checkpoint.
    db.born++;
    MUST(saveIndex(&db, NULL, &no) && checkpointBytes(path));
    scanBed();
    forgetCheckpoint(&db);
    MUST(saveIndex(&db, NULL, &no) && !checkpointBytes(path));
    puts("OK checkpoint: v1 scan, exact refs and cursor, wrong/damaged/missing streams fall back, replacement drops the stream");
    free(bytes);
    free(root);
    free(p);
}

// Two windows save the same place while a third reads it.
static volatile LONG racing;
static DWORD WINAPI racer(void *index) {
    static volatile LONG no;
    for (int i = 0; i < 25; i++)
        saveIndex(index, NULL, &no);
    InterlockedDecrement(&racing);
    return 0;
}
static void checkTwo(void) {
    SPARE_INDEX(later);
    WCHAR path[700];
    int reads = 0;
    memcpy(later, &db, sizeof *later);
    later->born += 100;
    racing = 2;
    CloseHandle(CreateThread(NULL, 0, racer, &db, 0, NULL));
    CloseHandle(CreateThread(NULL, 0, racer, later, 0, NULL));
    savedName(path);
    Place *p = malloc(sizeof *p);
    MUST(locate(db.root, p));
    while (racing) {
        HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
        if (h == INVALID_HANDLE_VALUE) // Between the two halves of a swap.
            continue;
        CloseHandle(h);
        reads += opens(path, p);
    }
    Saved s[1];
    MUST(reads > 0 && opens(path, p));
    MUST(listSaved(L"*.luma", "LUMASCAN", db.key, s, 1, 0) == 1 && s->h.born == later->born);
    WCHAR temp[700];
    WIN32_FIND_DATAW d;
    MUST(scansPath(temp, 700, L"*.tmp") && FindFirstFileW(temp, &d) == INVALID_HANDLE_VALUE);
    free(p);
    printf("OK two writers: 50 saves, %d whole reads meanwhile, the newer scan stays\n", reads);
}
static void checkHistory(void) {
    static volatile LONG no;
    MUST(deleteSaved() && !filesIn() && keeping() == KEEP_ON);
    Q day = 864000000000ull, end = db.born, first = end - 60 * day;
    for (int i = 0; i <= 60; i++) {
        db.born = first + i * day;
        MUST(saveIndex(&db, NULL, &no));
    }
    Saved *s = malloc(sizeof *s * 40);
    int n = listSaved(L"*.past", "LUMAPAST", db.key, s, 40, 0);
    MUST(n == PASTS_KEPT && s[0].h.born == end && s[n - 1].h.born == first && s[0].h.born - s[1].h.born == day);
    printf("OK history: 61 daily scans thinned to %d, ages in days:", n);
    for (int i = 0; i < n; i++)
        printf(" %llu", (end - s[i].h.born) / day);
    puts("");
    // Only so many locations, oldest out first.
    WCHAR name[80], from[700], to[700];
    savedName(from);
    DWORD size;
    BYTE *b = readAll(from, &size);
    for (int i = 0; i < SCANS_KEPT + 3; i++) {
        Header *h = (Header *)b;
        h->key = 1000 + i;
        h->born = first + i;
        sign(b, size);
        swprintf(name, len(name), L"%016llx.luma", h->key);
        MUST(scansPath(to, 700, name));
        writeAll(to, b, size);
    }
    MUST(saveIndex(&db, NULL, &no) && listSaved(L"*.luma", "LUMASCAN", 0, s, 40, 0) == SCANS_KEPT && s[0].h.key == db.key);
    free(b);
    free(s);
    MUST(deleteSaved() && !filesIn());
    puts("OK limits and deletion");
}

// 3. What changed.
static int howIs(const WCHAR *tail, long long *amount) {
    U id = entry(tail);
    return id == ALL ? GONE : changeOf(id, amount);
}
static const Line *lineOf(const WCHAR *tail) {
    WCHAR path[1024];
    for (int i = 0; i < change.lines; i++) {
        pathThen(change.line[i].step, path, len(path));
        if (!_wcsicmp(path, tail))
            return change.line + i;
    }
    return NULL;
}
static void compareNow(void) {
    WCHAR path[700];
    dropChange(&change);
    MUST(pastCount && scansPath(path, 700, pasts[pastCount - 1].name) && readPast(path, db.key, &change.past));
    compareWith(&change);
    MUST(change.ready);
    long long sum = 0;
    for (int i = 0; i < change.lines; i++) {
        sum += change.line[i].amount;
        MUST(!i || size64(change.line[i - 1].amount) >= size64(change.line[i].amount));
    }
    MUST(size64(change.net - sum) <= max(1, size64(change.net) / 5));
}
static void checkChanges(void) {
    static volatile LONG no;
    long long d;
    scanBed();
    listPasts();
    MUST(!pastCount && basePast() < 0);
    MUST(saveIndex(&db, NULL, &no));
    listPasts();
    MUST(!pastCount); // This very scan is not an earlier one.
    Sleep(20);
    scanBed();
    listPasts();
    MUST(pastCount == 1);
    compareNow();
    MUST(!change.net && !change.lines && !change.unread);
    // One of several names goes: nothing is freed, and nothing is reported as freed.
    Q before = db.disk[0];
    MUST(DeleteFileW(inBed(L"links\\a.bin")));
    scanBed();
    compareNow();
    MUST(db.disk[0] == before && !change.net);
    // Grow, shrink, add and remove.
    putFile(L"grow\\log.txt", 900000);
    putFile(L"shrink\\big.bin", 40000);
    putFolder(L"brand new");
    putFile(L"brand new\\x.bin", 500000);
    MUST(DeleteFileW(inBed(L"old\\y.bin")) && RemoveDirectoryW(inBed(L"old")));
    scanBed();
    compareNow();
    MUST(howIs(L"grow\\log.txt", &d) == GREW && d > 700000);
    MUST(howIs(L"shrink\\big.bin", &d) == SHRANK && d < -200000);
    MUST(howIs(L"brand new", &d) == ADDED && howIs(L"brand new\\x.bin", &d) == ADDED && d >= 500000);
    MUST(howIs(L"other\\one.bin", &d) == SAME);
    MUST(lineOf(L"old") && change.step[lineOf(L"old")->step].state == GONE && lineOf(L"brand new"));
    // The path of something gone is cut to any buffer and never written past its end.
    U inner = ALL;
    for (U i = 0; i < change.n; i++)
        if (change.step[i].state == GONE && !change.step[i].folder)
            inner = i;
    MUST(inner != ALL);
    WCHAR all[64];
    pathThen(inner, all, len(all));
    MUST(wcschr(all, L'\\') && wcslen(all) < 20);
    for (int cap = 1; cap < 24; cap++) {
        WCHAR small_[64];
        wmemset(small_, L'#', len(small_));
        pathThen(inner, small_, cap);
        MUST((int)wcsnlen(small_, len(small_)) < cap);
        for (int i = cap; i < len(small_); i++)
            MUST(small_[i] == L'#');
        MUST(!wcsncmp(small_, all, wcslen(small_)) && (cap < (int)wcslen(all) + 2 || !wcscmp(small_, all)));
    }
    MUST(change.net == (long long)db.disk[0] - (long long)change.past.h.disk);
    MUST(change.line[0].amount > 700000);
    // A folder that could not be read this time is left out, not reported as deleted.
    long long net = change.net;
    U lost = entry(L"shrink"), file = entry(L"shrink\\big.bin");
    MUST(db.bad || (db.bad = malloc(4)));
    db.bad = realloc(db.bad, (db.bads + 1) * 4);
    db.bad[db.bads++] = lost;
    MUST(pruneItems(&file, 1));
    compareNow();
    MUST(change.unread == 1 && howIs(L"shrink", &d) == UNREAD && !lineOf(L"shrink") && !lineOf(L"shrink\\big.bin"));
    MUST(change.net > net);
    // A damaged summary is refused.
    WCHAR path[700];
    DWORD n;
    MUST(scansPath(path, 700, pasts[0].name));
    BYTE *b = readAll(path, &n);
    int taken = 0;
    Past a;
    for (int k = 0; k < 2000; k++) {
        BYTE *c = malloc(n);
        memcpy(c, b, n);
        for (int j = 0; j < 3; j++)
            c[dice() % n] ^= 1u << (dice() & 7);
        if (k & 1)
            sign(c, n);
        writeAll(path, c, n);
        int ok = readPast(path, db.key, &a);
        MUST(!ok || (k & 1));
        if (ok) { // Whatever is accepted must be safe to compare.
            taken++;
            Change x = {.past = a};
            compareWith(&x);
            dropChange(&x);
        }
        free(c);
    }
    free(b);
    printf("OK changes: grew, shrank, new, gone, shared, unreadable; 2000 damaged summaries, %d harmless\n", taken);
    dropChange(&change);
}
static int keepTest(const WCHAR *folder) {
    DWORD n = GetFullPathNameW(folder, len(bed), bed, NULL);
    if (!n || n > 300 || !PathIsDirectoryW(bed) || !PathIsDirectoryEmptyW(bed)) {
        puts("Give an existing, empty folder.");
        return 71;
    }
    swprintf(dataHome, len(dataHome), L"%ls\\data", bed);
    putFolder(L"");
    putFolder(L"links");
    putFolder(L"other");
    putFolder(L"grow");
    putFolder(L"shrink");
    putFolder(L"old");
    putFile(L"links\\a.bin", 200000);
    putLink(L"links\\b.bin", L"links\\a.bin");
    putLink(L"other\\c.bin", L"links\\a.bin");
    putFile(L"links\\plain.bin", 30000);
    putFile(L"other\\one.bin", 50000);
    putFile(L"grow\\log.txt", 100000);
    putFile(L"shrink\\big.bin", 300000);
    putFile(L"old\\y.bin", 150000);
    for (int i = 0; i < 60; i++) {
        WCHAR s[60];
        swprintf(s, len(s), L"other\\Größe-%d-文件.dat", i);
        putFile(s, 100 + 97 * i);
    }
    checkLinks();
    checkSaving();
    checkCheckpoint();
    checkTwo();
    checkHistory();
    checkChanges();
    puts("OK all saved scan checks");
    return 0;
}

static U idAt(const WCHAR *tail) {
    U id = entry(tail);
    MUST(id != ALL);
    return id;
}
static void isAt(U id, const WCHAR *tail) {
    LONG_TEXT(path);
    if (!full(id, path) || _wcsicmp(path, inBed(tail)))
        printf("expected %ls, found %ls\n", tail, path);
    MUST(!_wcsicmp(path, inBed(tail)));
}
// Turning saving off must hold in this window even when the choice cannot be written.
static void checkRefusedChoice(void) {
    WCHAR path[700];
    static volatile LONG no;
    MUST(homeOf(path, 700, L"\\settings.txt") && setKeeping(1) && keeping() == KEEP_ON);
    MUST(SetFileAttributesW(path, FILE_ATTRIBUTE_READONLY));
    chooseKeeping(0);
    MUST(keeping() == KEEP_OFF && !saveIndex(&db, NULL, &no) && !filesIn());
    MUST(pop.kind == P_NOTICE && wcsstr(pop.body, L"after a restart") != NULL);
    MUST(SetFileAttributesW(path, FILE_ATTRIBUTE_NORMAL));
    MUST(keeping() == KEEP_OFF); // The file still says on.
    cancelPopup();
    chooseKeeping(1);
    MUST(keeping() == KEEP_ON && !modal());
    stopSaver();
    // Without the lock, another window could still be putting a scan in place. An event of the same name takes the lock away.
    HANDLE other = CreateEventW(NULL, FALSE, FALSE, L"Local\\Luma-saved-scans");
    if (other && GetLastError() != ERROR_ALREADY_EXISTS)
        MUST(!lockHome(NULL) && !setKeeping(0));
    else
        puts("Another Luma window holds the lock, so its loss is not tested");
    if (other)
        CloseHandle(other);
    MUST(setKeeping(0) && deleteSaved());
    cancelPopup();
    puts("OK saving stays off in this window when the choice cannot be written");
}
// A new scan may wait behind a refresh. It must not replace the index under a deletion or its dialog.
static void checkHeldIndex(void) {
    U id = idAt(L"dir-02"), n = db.n;
    int asked_ = testPrompts;
    MUST(!busy && !refreshing && !page);
    wcscpy(nextPath, db.root);
    rescan = SCAN_NOW; // As request() leaves it while a refresh runs.
    batch.ids = malloc(sizeof(U));
    batch.ids[0] = id;
    batch.count = 1;
    acting = 1;
    renewed(RENEW_STOPPED);
    MUST(!busy && !page && db.n == n && rescan == SCAN_NOW);
    isAt(id, L"dir-02");
    tryAdopt();
    request(SCAN_NOW);
    MUST(!busy && db.n == n && rescan == SCAN_NOW);
    acting = 0; // The dialog alone holds it too.
    tryAdopt();
    MUST(!busy && db.n == n);
    endAction();
    notice(L"Test", L"Test");
    tryAdopt();
    MUST(!busy && db.n == n);
    cancelPopup();
    pickOnly(id);
    performSelection(RECYCLE_ITEMS); // Nothing new may start while a scan waits.
    MUST(!modal() && !batch.ids && testPrompts == asked_);
    tryAdopt();
    MUST(busy && !rescan);
}

// The same in a real window: LumaBench --renew <empty folder>. A saved scan opens, the drive has changed,
// and the refresh must not lose the user's place. Runs one phase per finished job.
static void renewTestStart(const WCHAR *folder) {
    DWORD n = GetFullPathNameW(folder, len(bed), bed, NULL);
    MUST(n && n < 300 && PathIsDirectoryW(bed) && PathIsDirectoryEmptyW(bed));
    swprintf(dataHome, len(dataHome), L"%ls\\data", bed);
    putFolder(L"");
    for (int i = 0; i < 80; i++) {
        WCHAR s[80];
        swprintf(s, len(s), L"dir-%02d", i);
        putFolder(s);
        for (int k = 0; k < 6; k++) {
            swprintf(s, len(s), L"dir-%02d\\file-%d.%ls", i, k, k % 2 ? L"txt" : L"jpg");
            putFile(s, 1000 + i * 700 + k * 100);
        }
    }
    MUST(setKeeping(1));
}
static void renewWaits(void) {
    MUST(phase == 3 && modal() && db.stale);
    cancelPopup();
}
static void renewSmoke(void) {
    static double top;
    LONG_TEXT(topPath);
    static U count;
    long long d;
    MUST(!carry.on);
    switch (phase++) {
    case 0: // A full scan, saved.
        MUST(db.n == 1 + 80 * 7 && db.key && !db.stale);
        startSaver();
        WaitForSingleObject(saver, INFINITE);
        MUST(filesIn() == 2);
        // Meanwhile the drive changes: entries move to other numbers, and some go.
        putFolder(L"aaa new");
        putFile(L"aaa new\\big.jpg", 700000);
        putFile(L"dir-40\\another.jpg", 90000);
        MUST(DeleteFileW(inBed(L"dir-10\\file-2.jpg")));
        startWith(inBed(L""), OPEN_SAVED);
        MUST(page == 3);
        return;
    case 1: // The saved scan is on screen, and says so.
        MUST(!page && db.stale && db.n == 1 + 80 * 7 && entry(L"aaa new") == ALL && !refreshing);
        drawNow();
        speak(findZone(KEY(K_FACT, 5)), topPath, CAP);
        MUST(wcsstr(topPath, L"Saved scan") != NULL);
        setView(V_TREE);
        mark(opened, idAt(L"dir-40"));
        mark(opened, idAt(L"dir-60"));
        focusId = idAt(L"dir-40\\file-3.txt");
        request(0);
        return;
    case 2:
        setCursor(rowOf(idAt(L"dir-40\\file-3.txt")), REPLACE, 0);
        setCursor(rowOf(idAt(L"dir-60\\file-1.txt")), TOGGLE, 0);
        MUST(pickedCount == 2);
        mapZoom(idAt(L"dir-60"));
        zoom.start = 0;
        scrollPos = 12 * rowHeight() + 7;
        drift = (Glide){0};
        full(db.ids[12], topPath);
        top = scrollPos;
        count = db.hits;
        drawNow();
        startRefresh();
        MUST(refreshing);
        // Nothing may be taken over under an open dialog.
        notice(L"Test", L"Test");
        return;
    case 3: { // After the refresh.
        MUST(!db.stale && !refreshing && !waiting && entry(L"aaa new") != ALL && entry(L"dir-10\\file-2.jpg") == ALL);
        MUST(db.hits == count + 2 && pickedCount == 2);
        isAt(focusId, L"dir-60\\file-1.txt");
        isAt(mapRoot, L"dir-60");
        MUST(isPicked(idAt(L"dir-40\\file-3.txt")) && isPicked(idAt(L"dir-60\\file-1.txt")));
        MUST(expanded(idAt(L"dir-40")) && expanded(idAt(L"dir-60")) && !expanded(idAt(L"dir-41")));
        LONG_TEXT(path);
        full(db.ids[(U)(scrollPos / rowHeight())], path);
        MUST(!wcscmp(path, topPath) && fabs(fmod(scrollPos, rowHeight()) - fmod(top, rowHeight())) < 1);
        drawNow();
        MUST(seenCount > 5 && tileCount > 0);
        puts("OK refresh keeps focus, selection, open folders, zoom and scroll position");
        setView(V_DIFF);
        return;
    }
    case 4: // The comparison with the saved scan.
        MUST(change.ready && change.lines >= 2 && trendCount == (U)change.lines && lineOf(L"aaa new"));
        MUST(howIs(L"aaa new", &d) == ADDED && howIs(L"dir-40\\another.jpg", &d) == ADDED);
        drawNow();
        checkZones();
        MUST(findZone(KEY(K_CHANGE, 0)) != NULL && !wcscmp(trendId(0) == ALL ? L"" : L"aaa new", L"aaa new"));
        pickTrend(0);
        return;
    case 5:
        isAt(focusId, L"aaa new");
        MUST(pickedCount == 1);
        setQuery(L"another");
        return;
    case 6:
        MUST(trendCount == 1 && matchCount == 1);
        drawNow();
        setQuery(L"");
        return;
    case 7:
        run(CMD_MARKS, 0);
        setView(V_TREE);
        drawNow();
        MUST(marks && change.ready);
        {
            int shown = 0;
            for (int i = 0; i < columnCount; i++)
                shown |= columns[i].id == C_CHANGE;
            MUST(shown);
        }
        setQuery(L"jpg");
        return;
    case 8: { // A search with a folded folder survives a refresh too.
        U id = idAt(L"dir-41");
        MUST(matched && expanded(id));
        focusId = id;
        toggleFolder(id);
        return;
    }
    case 9:
        MUST(!expanded(idAt(L"dir-41")));
        count = db.hits;
        putFile(L"dir-05\\late.jpg", 5000);
        refreshNow();
        MUST(refreshing && !page);
        return;
    case 10:
        if (busy || waiting || refreshing || entry(L"dir-05\\late.jpg") == ALL) {
            phase--;
            return;
        }
        MUST(matched && !expanded(idAt(L"dir-41")) && expanded(idAt(L"dir-42")) && db.hits == count + 1);
        isAt(focusId, L"dir-41");
        puts("OK refresh keeps the search and its folded folders");
        run(CMD_KEEP_OFF, 0);
        MUST(pop.kind == P_NOTICE); // Offers to delete what is there.
        drawNow();
        checkZones();
        cancelPopup();
        MUST(keeping() == KEEP_OFF);
        run(CMD_DELETE_ALL, 0);
        MUST(!filesIn());
        setQuery(L"");
        return;
    default:
        if (busy || again || refreshing)
            return;
        if (phase++ < 20 && !waiting) {
            static int once;
            if (!once++) {
                refreshNow();
                return;
            }
        }
        startSaver();
        MUST(!filesIn()); // Off: neither the refresh nor the saver wrote anything.
        puts("OK window: open, refresh, compare, marks, off and delete");
        if (!getenv("LUMA_ONLY_CHOICE"))
            checkHeldIndex();
        phase = 100;
        if (busy)
            return;
    case 100:
        MUST(!rescan && !db.stale && db.n > 1);
        puts("OK a waiting scan leaves the index alone until deletion and dialogs are over");
        checkRefusedChoice();
        PostQuitMessage(0);
    }
}
