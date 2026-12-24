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
        db.limited = 1;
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
    while (taken == discovered && running && !stop && !db.limited)
        SleepConditionVariableSRW(&more, &gate, 100, 0);
    if (!stop && !db.limited && taken < discovered) {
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
        db.errors++;
        p->failed = 1;
    }
    liveErrors = db.errors;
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
    U folder, n;
    char name[1024];
} Found;
static int publish(U row, Found *batch, int count, U skipped, U errors) {
    AcquireSRWLockExclusive(&gate);
    U first = discovered, files = 0;
    Q bytes = 0;
    db.links += skipped;
    liveLinks = db.links;
    db.errors += errors;
    if (errors)
        branches[row].failed = 1;
    for (int j = 0; j < count && !db.limited; j++) {
        Found *v = &batch[j];
        U id = db.n;
        if (!add(v->name, v->n, branches[row].id | v->folder, v->size))
            break;
        db.disk[id] = v->disk;
        if (v->folder)
            branch(id, row);
        else {
            files++;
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
    int ok = !db.limited && !stop;
    ReleaseSRWLockExclusive(&gate);
    return ok;
}
U lens_read(U row) {
    WCHAR path[CAP], native[CAP + 16];
    unsigned char buffer[65536] __attribute__((aligned(8)));
    Found batch[64];
    int n = 0, err = 0, skipped = 0, bad = 0;
    HANDLE h = INVALID_HANDLE_VALUE;
    if (!full(branches[row].id, path)) {
        bad = 1;
        goto done;
    }
    if (path[0] == L'\\' && path[1] == L'\\')
        swprintf(native, len(native), L"\\\\?\\UNC\\%ls", path + 2);
    else
        swprintf(native, len(native), L"\\\\?\\%ls", path);
    h = CreateFileW(native, FILE_LIST_DIRECTORY,
                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                    FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        bad = 1;
        goto done;
    }
    int first = 1;
    while (!stop) {
        if (!GetFileInformationByHandleEx(
                h, first ? FileFullDirectoryRestartInfo : FileFullDirectoryInfo, buffer,
                sizeof buffer)) {
            DWORD error = GetLastError();
            if (error != ERROR_NO_MORE_FILES && error != ERROR_FILE_NOT_FOUND)
                bad = 1;
            break;
        }
        first = 0;
        FILE_FULL_DIR_INFO *f = (FILE_FULL_DIR_INFO *)buffer;
        for (;;) {
            int chars = f->FileNameLength / 2;
            if (chars <= 2 && f->FileName[0] == L'.' && (chars == 1 || f->FileName[1] == L'.')) {
            } else if (f->FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)
                skipped++;
            else {
                Found *v = &batch[n];
                v->folder = (f->FileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? DIR : 0;
                v->size = v->folder ? 0 : f->EndOfFile.QuadPart;
                v->disk = v->folder ? 0 : f->AllocationSize.QuadPart;
                if (!v->folder && (f->FileAttributes &
                                   (FILE_ATTRIBUTE_SPARSE_FILE | FILE_ATTRIBUTE_COMPRESSED))) {
                    WCHAR name[CAP + 300];
                    size_t p = wcslen(native);
                    if (chars <= 255 && p + chars + 2 < len(name)) {
                        wcscpy(name, native);
                        if (name[p - 1] != L'\\')
                            name[p++] = L'\\';
                        memcpy(name + p, f->FileName, chars * 2);
                        name[p + chars] = 0;
                        DWORD hi = 0;
                        SetLastError(0);
                        DWORD lo = GetCompressedFileSizeW(name, &hi);
                        if (lo != INVALID_FILE_SIZE || GetLastError() == NO_ERROR)
                            v->disk = ((Q)hi << 32) | lo;
                        else
                            err++;
                    }
                }
                v->n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, f->FileName, chars,
                                           v->name, sizeof v->name, NULL, NULL);
                if (!v->n)
                    err++;
                else
                    n++;
                if (n == 64) {
                    int ok = publish(row, batch, n, skipped, err);
                    n = skipped = err = 0;
                    if (!ok)
                        goto done;
                }
            }
            if (!f->NextEntryOffset)
                break;
            f = (FILE_FULL_DIR_INFO *)((BYTE *)f + f->NextEntryOffset);
        }
    }
done:
    if (h != INVALID_HANDLE_VALUE)
        CloseHandle(h);
    if (n || skipped || err)
        publish(row, batch, n, skipped, err);
    AcquireSRWLockExclusive(&gate);
    settle(row, bad);
    int ok = !stop && !db.limited;
    ReleaseSRWLockExclusive(&gate);
    return ok;
}
static DWORD WINAPI walk(void *unused) {
    lens_scan();
    return 0;
}
static void scan(void) {
    double t = now();
    forgetTree();
    const WCHAR *base = PathFindFileNameW(db.root);
    if (!wideAdd(*base ? base : L"Root", DIR, 0))
        return;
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
    lens_total(db.par, db.n, db.size, db.n, db.files, db.n);
    lens_allocated(db.par, db.n, db.disk, db.n);
    if (!stop && !db.limited &&
        (complete != discovered || branches[0].bytes != db.disk[0] ||
         branches[0].files != db.files[0]))
        db.limited = 1;
    scanMs = now() - t;
}

