// Only this scanner mutates the index. The UI takes bounded snapshots under gate.
// Entries remain at stable addresses. File enumeration runs outside the lock.
extern U lens_scan(void);
#define WORKERS 6
typedef struct {
    U id, parent, first, last, next, files, pending;
    BYTE read, open, activeBelow;
    BYTE failed:1, dirty:1, ascending:1;
    Q bytes;
} Branch;
_Static_assert(sizeof(Branch)==40,"keep live records compact");
static Branch *branches;
static U discovered, taken, finished, running, complete, liveErrors, liveLinks;
static U activity[WORKERS];
static SRWLOCK gate = SRWLOCK_INIT;
static CONDITION_VARIABLE more = CONDITION_VARIABLE_INIT;
static double startedAt;
static int logical, testing;
static Index *reading = &db; // Where the current scan writes. One scan runs at a time.
static volatile LONG listing; // The richest listing this drive offers, as an index into listings.
static Q *metric(void) { return logical ? db.size : db.disk; }
static void forgetTree(void) {
    AcquireSRWLockExclusive(&gate);
    release(branches);
    branches = NULL;
    discovered = taken = finished = running = complete = liveErrors = liveLinks = 0;
    memset(activity, 0, sizeof activity);
    ReleaseSRWLockExclusive(&gate);
}
static int branch(U id, U parent) {
    U k = discovered;
    if (k >= MAXN || (!(k % 4096) && !commit(branches, (size_t)k * sizeof(Branch),
                                             (size_t)(k + 4096) * sizeof(Branch)))) {
        reading->limited = 1;
        return 0;
    }
    Branch *p = branches + parent;
    branches[k].id = id;
    branches[k].parent = parent;
    if (k) {
        if (p->last)
            branches[p->last].next = k;
        else
            p->first = k;
        p->last = k;
        p->dirty = 1;
        p->pending++;
    } else
        branches[k].open = 1;
    discovered++;
    return 1;
}
U lens_next(U cursor) {
    U k = ALL;
    AcquireSRWLockExclusive(&gate);
    while (taken == discovered && running && !stop && !reading->limited)
        SleepConditionVariableSRW(&more, &gate, 100, 0);
    if (!stop && !reading->limited && taken < discovered) {
        k = taken++;
        running++;
        for(U a=k;;a=branches[a].parent){
            branches[a].activeBelow++;
            if(!a)break;
        }
        for (int i = 0; i < WORKERS; i++)
            if (!activity[i]) {
                activity[i] = k + 1;
                break;
            }
    }
    ReleaseSRWLockExclusive(&gate);
    return k;
}
static void settle(U row, int failed) {
    Branch *p = &branches[row];
    p->read = 1;
    if (failed) {
        U *more = realloc(reading->bad, ((size_t)reading->bads + 1) * 4);
        if (more) {
            reading->bad = more;
            more[reading->bads++] = p->id;
        }
        reading->errors++;
        p->failed = 1;
    }
    liveErrors = reading->errors;
    for (int i = 0; i < WORKERS; i++)
        if (activity[i] == row + 1)
            activity[i] = 0;
    for(U a=row;;a=branches[a].parent){
        branches[a].activeBelow--;
        if(!a)break;
    }
    running--;
    finished++;
    while (p->read && !p->pending) {
        complete++;
        if (p == branches)
            break;
        Branch *up = branches + p->parent;
        up->pending--;
        up->failed |= p->failed;
        p = up;
    }
    WakeAllConditionVariable(&more);
}
typedef struct {
    Q size, disk;
    U folder, n, when;
    Q key, ref; // Key for grouping names, and the full NTFS reference for refresh.
    char name[1024];
} Found;
static int publish(void *context, Found *batch, int count) {
    U row = *(U *)context;
    AcquireSRWLockExclusive(&gate);
    U first = discovered, files = 0;
    Q bytes = 0;
    for (int j = 0; j < count && !reading->limited; j++) {
        Found *v = &batch[j];
        U id = reading->n;
        if (!add(reading, v->name, v->n, branches[row].id | v->folder, v->size))
            break;
        reading->disk[id] = v->disk;
        reading->when[id] = v->when;
        if (reading->refs) {
            reading->refs[id] = v->ref;
            if (!v->ref)
                reading->journal = 0;
        }
        if (v->folder)
            branch(id, row);
        else {
            files++;
            if (!noteName(reading, id, v->key))
                bytes += v->disk;
        }
    }
    for (U a = row;; a = branches[a].parent) {
        if (bytes && a)
            branches[branches[a].parent].dirty = 1;
        branches[a].bytes += bytes;
        branches[a].files += files;
        if (!a)
            break;
    }
    if (first != discovered)
        WakeAllConditionVariable(&more);
    int ok = !reading->limited && !stop;
    ReleaseSRWLockExclusive(&gate);
    return ok;
}
// All three start with the same fields as FILE_FULL_DIR_INFO. Only the first gives 128-bit file IDs, and it
// costs no more than the last. The second looks up short names and takes six times as long.
static const struct {
    int first, next, id, name;
} listings[] = {
    {FileIdExtdDirectoryRestartInfo, FileIdExtdDirectoryInfo, offsetof(FILE_ID_EXTD_DIR_INFO, FileId),
     offsetof(FILE_ID_EXTD_DIR_INFO, FileName)},
    {FileIdBothDirectoryRestartInfo, FileIdBothDirectoryInfo, offsetof(FILE_ID_BOTH_DIR_INFO, FileId),
     offsetof(FILE_ID_BOTH_DIR_INFO, FileName)},
    {FileFullDirectoryRestartInfo, FileFullDirectoryInfo, 0, offsetof(FILE_FULL_DIR_INFO, FileName)},
};
typedef int (*FolderSink)(void *, Found *, int);
static int readFolder(HANDLE h, const WCHAR *native, FolderSink sink, void *context, U *skipped, U *errors) {
    unsigned char buffer[65536] __attribute__((aligned(8)));
    Found batch[64];
    int n = 0, bad = 0, first = 1, kind = listing;
    while (!stop) {
        if (!GetFileInformationByHandleEx(
                h, first ? listings[kind].first : listings[kind].next, buffer,
                sizeof buffer)) {
            DWORD error = GetLastError();
            if (first && kind + 1 < len(listings) &&
                (error == ERROR_INVALID_PARAMETER || error == ERROR_NOT_SUPPORTED || error == ERROR_INVALID_LEVEL ||
                 error == ERROR_INVALID_FUNCTION)) {
                InterlockedExchange(&listing, ++kind);
                continue;
            }
            if (error != ERROR_NO_MORE_FILES && error != ERROR_FILE_NOT_FOUND)
                bad = 1;
            break;
        }
        first = 0;
        FILE_FULL_DIR_INFO *f = (FILE_FULL_DIR_INFO *)buffer;
        for (;;) {
            const WCHAR *label = (const WCHAR *)((BYTE *)f + listings[kind].name);
            int chars = f->FileNameLength / 2;
            if (chars <= 2 && label[0] == L'.' && (chars == 1 || label[1] == L'.')) {
            } else if (f->FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)
                (*skipped)++;
            else {
                Found *v = &batch[n];
                v->folder = (f->FileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? DIR : 0;
                v->size = v->folder ? 0 : f->EndOfFile.QuadPart;
                v->disk = v->folder ? 0 : f->AllocationSize.QuadPart;
                v->when = v->folder ? 0 : minutesOf(f->LastWriteTime.QuadPart);
                v->key = v->ref = 0;
                if (listings[kind].id && names.mode) {
                    FILE_ID_128 number = {0};
                    memcpy(&number, (BYTE *)f + listings[kind].id, kind ? 8 : 16);
                    memcpy(&v->ref, &number, sizeof v->ref);
                    if (!v->folder)
                        v->key = names.mode == NTFS_REFS ? v->ref : foldId(&number);
                }
                // A listing gives 0 for files that Windows itself keeps compressed (compact /exe).
                if (!v->folder && ((f->FileAttributes & (FILE_ATTRIBUTE_SPARSE_FILE | FILE_ATTRIBUTE_COMPRESSED)) ||
                                   (v->size && !v->disk))) {
                    WCHAR name[CAP + 300];
                    size_t p = wcslen(native);
                    if (chars <= 255 && p + chars + 2 < len(name)) {
                        wcscpy(name, native);
                        if (name[p - 1] != L'\\')
                            name[p++] = L'\\';
                        memcpy(name + p, label, chars * 2);
                        name[p + chars] = 0;
                        DWORD hi = 0;
                        SetLastError(0);
                        DWORD lo = GetCompressedFileSizeW(name, &hi);
                        if (lo != INVALID_FILE_SIZE || GetLastError() == NO_ERROR)
                            v->disk = ((Q)hi << 32) | lo;
                        else
                            (*errors)++;
                    }
                }
                v->n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, label, chars,
                                           v->name, sizeof v->name, NULL, NULL);
                if (!v->n)
                    (*errors)++;
                else
                    n++;
                if (n == 64) {
                    if (!sink(context, batch, n))
                        return 0;
                    n = 0;
                }
            }
            if (!f->NextEntryOffset)
                break;
            f = (FILE_FULL_DIR_INFO *)((BYTE *)f + f->NextEntryOffset);
        }
    }
    if (n)
        sink(context, batch, n);
    return !bad;
}
U lens_read(U row) {
    WCHAR path[CAP], native[CAP + 16];
    U skipped = 0, errors = 0;
    HANDLE h = fullIn(reading, branches[row].id, path) && nativePath(path, native, len(native))
        ? CreateFileW(native, FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                      NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL)
        : INVALID_HANDLE_VALUE;
    int bad = h == INVALID_HANDLE_VALUE || !readFolder(h, native, publish, &row, &skipped, &errors);
    if (h != INVALID_HANDLE_VALUE)
        CloseHandle(h);
    AcquireSRWLockExclusive(&gate);
    recordIssue(reading, branches[row].id, skipped, errors);
    liveLinks = reading->links;
    if (errors)
        branches[row].failed = 1;
    settle(row, bad && !stop && !reading->limited);
    int ok = !stop && !reading->limited;
    ReleaseSRWLockExclusive(&gate);
    return ok;
}
static DWORD WINAPI walk(void *unused) {
    lens_scan();
    return 0;
}
static void scan(Index *x) {
    double t = now();
    forgetTree();
    reading = x;
    x->born = fileClock();
    listing = len(listings) - 1;
    Q ref = 0;
    int ntfs;
    HANDLE journal = journalAt(x->root, &ntfs);
    if (journal != INVALID_HANDLE_VALUE) {
        USN_JOURNAL_DATA_V0 head;
        if ((ref = handleRef(journal)) && queryJournal(journal, &head)) {
            x->journal = head.UsnJournalID;
            x->journalNext = head.NextUsn;
        }
        CloseHandle(journal);
    }
    WCHAR native[CAP + 16];
    HANDLE top = nativePath(x->root, native, len(native))
                     ? CreateFileW(native, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                   NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL)
                     : INVALID_HANDLE_VALUE;
    if (top != INVALID_HANDLE_VALUE) {
        watchNames(top, x->root);
        if (names.mode)
            listing = 0;
        CloseHandle(top);
    }
    if (names.mode != NARROW)
        x->journal = 0;
    const WCHAR *base = PathFindFileNameW(x->root);
    if (!wideAdd(x, *base ? base : L"Root", DIR, 0))
        return;
    if (x->journal) {
        x->refs[0] = ref;
        names.mode = NTFS_REFS;
    }
    AcquireSRWLockExclusive(&gate);
    branches = reserve(((size_t)MAXN + 4096) * sizeof(Branch));
    int ok = branch(0, 0);
    ReleaseSRWLockExclusive(&gate);
    if (!ok)
        return;
    HANDLE pool[WORKERS - 1];
    int n = 0;
    for (int i = 1; i < WORKERS; i++) {
        HANDLE h = CreateThread(NULL, 0, walk, NULL, 0, NULL);
        if (h)
            pool[n++] = h;
    }
    lens_scan();
    for (int i = 0; i < n; i++) {
        WaitForSingleObject(pool[i], INFINITE);
        CloseHandle(pool[i]);
    }
    if (names.failed)
        x->journal = 0;
    joinNames(x);
    addUp(x);
    if (!x->journal) {
        release(x->refs);
        x->refs = NULL;
        free(x->issues);
        x->issues = NULL;
        x->issueCount = x->issueCapacity = 0;
    } else if (x->issueCount)
        qsort(x->issues, x->issueCount, sizeof(*x->issues), byIssue);
    x->stopped = stop != 0;
    x->folders = discovered;
    if (!stop && !x->limited && (complete != discovered || branches[0].files != x->files[0]))
        x->limited = 1;
    scanMs = now() - t;
}
