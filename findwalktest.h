// Run only against a fresh fixture directory supplied to the test executable.
typedef struct {
    WCHAR root[MAX_PATH];
    int drive;
    FindVolume volume;
    PackView view;
    NativeReplay replay;
} WalkTest;

static int walkJoin(WCHAR out[MAX_PATH], const WCHAR *parent, const WCHAR *name) {
    return swprintf(out, MAX_PATH, L"%ls\\%ls", parent, name) >= 0;
}

static int walkStart(WalkTest *test, const WCHAR *folder) {
    WCHAR base[MAX_PATH];
    DWORD chars = GetFullPathNameW(folder, len(base), base, NULL);
    if (!chars || chars >= len(base) - 64 || base[1] != ':' || !CreateDirectoryW(base, NULL) ||
        !walkJoin(test->root, base, L"files") || !walkJoin(findHome, base, L"cache") ||
        !CreateDirectoryW(test->root, NULL) || !CreateDirectoryW(findHome, NULL)) return 0;
    test->drive = towupper(base[0]) - 'A';
    if (test->drive < 0 || test->drive >= 26) return 0;
    test->volume.journal = CreateFileW(test->root, FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS, NULL);
    BY_HANDLE_FILE_INFORMATION info;
    if (test->volume.journal == INVALID_HANDLE_VALUE ||
        !GetFileInformationByHandle(test->volume.journal, &info)) return 0;
    test->volume.volume = info.dwVolumeSerialNumber;
    test->replay.journal = 1;
    findTestRoots[test->drive] = test->root;
    wcscpy(findTestNativeScope, test->root);
    findTestFrozen = 1;
    return 1;
}

static void walkStop(WalkTest *test) {
    packClose(&test->view);
    packClose(packViews + test->drive);
    if (test->volume.journal != INVALID_HANDLE_VALUE) CloseHandle(test->volume.journal);
    findTestRoots[test->drive] = NULL;
    *findTestNativeScope = 0;
    findTestFrozen = 0;
}

static int walkSize(const WCHAR *path, unsigned size, DWORD disposition) {
    HANDLE file = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              NULL, disposition, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return 0;
    LARGE_INTEGER end = {.QuadPart = size};
    int ok = SetFilePointerEx(file, end, NULL, FILE_BEGIN) && SetEndOfFile(file);
    CloseHandle(file);
    return ok;
}

static Q walkFileRef(const WCHAR *path) {
    HANDLE file = CreateFileW(path, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    BY_HANDLE_FILE_INFORMATION info;
    if (file == INVALID_HANDLE_VALUE) return 0;
    int ok = GetFileInformationByHandle(file, &info);
    CloseHandle(file);
    return ok ? ((Q)info.nFileIndexHigh << 32) | info.nFileIndexLow : 0;
}

typedef struct {
    USN end;
    USN_RECORD_V2 records[32];
    U count;
} WalkJournal;

static int walkCollect(WalkTest *test, WalkJournal *journal) {
    journal->end = test->replay.cursor + 1;
    for (U i = 0; i < journal->count; i++) {
        journal->records[i].MajorVersion = 2;
        journal->records[i].RecordLength = sizeof(USN_RECORD_V2);
    }
    DWORD bytes = sizeof(journal->end) + journal->count * sizeof(USN_RECORD_V2);
    return nativeJournalRefs(&test->replay, (const BYTE *)journal, bytes);
}

static int walkApply(WalkTest *test, Q end) {
    for (int i = 0; i < 256; i++) {
        int more = nativeReplayApply(test->drive, &test->volume, &test->view, &test->replay, end);
        if (more <= 0) return more == 0 && test->replay.cursor == end;
    }
    return 0;
}

static int walkReplay(WalkTest *test, WalkJournal *journal) {
    return walkCollect(test, journal) && walkApply(test, journal->end);
}

static int walkAliasNotify(WalkTest *test, const WCHAR *path) {
    HANDLE watch = CreateFileW(test->root, FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, NULL);
    if (watch == INVALID_HANDLE_VALUE) return 0;
    OVERLAPPED pending = {.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL)};
    _Alignas(4) BYTE packet[4096];
    DWORD bytes = 0;
    int armed = pending.hEvent && ReadDirectoryChangesW(watch, packet, sizeof(packet), TRUE,
        FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_LAST_WRITE, NULL, &pending, NULL);
    int ok = armed && walkSize(path, 64, OPEN_EXISTING) && WaitForSingleObject(pending.hEvent, 3000) == WAIT_OBJECT_0 &&
        GetOverlappedResult(watch, &pending, &bytes, FALSE) && bytes &&
        nativeNotifyFolders(test->drive, packet, bytes, &test->view, NULL, NULL);
    if (armed) {
        CancelIoEx(watch, &pending);
        GetOverlappedResult(watch, &pending, &bytes, TRUE);
    }
    if (pending.hEvent) CloseHandle(pending.hEvent);
    CloseHandle(watch);
    return ok;
}

static unsigned findWalkAlias(const WCHAR *folder, int live) {
    WalkTest test = {0};
    WCHAR a[MAX_PATH], b[MAX_PATH], one[MAX_PATH], two[MAX_PATH];
    if (!walkStart(&test, folder) || !walkJoin(a, test.root, L"A") || !walkJoin(b, test.root, L"B") ||
        !CreateDirectoryW(a, NULL) || !CreateDirectoryW(b, NULL) || !walkJoin(one, a, L"one.bin") ||
        !walkJoin(two, b, L"two.bin") || !walkSize(one, 8, CREATE_NEW) || !CreateHardLinkW(two, one, NULL) ||
        nativeBuildDrive(test.drive, NULL, 1) || !findCheckPack(test.drive, L"ext:bin <9B", 2, NULL)) return 120;
    Q file = walkFileRef(one), parent = walkFileRef(a);
    WalkJournal journal = {.records = {{.FileReferenceNumber = file, .ParentFileReferenceNumber = parent,
        .Reason = USN_REASON_DATA_EXTEND | USN_REASON_CLOSE, .FileAttributes = FILE_ATTRIBUTE_NORMAL}}, .count = 1};
    int ok = file && parent && file == walkFileRef(two) &&
        (live ? walkAliasNotify(&test, one) : walkSize(one, 64, OPEN_EXISTING) && walkReplay(&test, &journal)) &&
        findCheckPack(test.drive, L"one.bin >32B", 1, L"one.bin") &&
        findCheckPack(test.drive, L"two.bin >32B", 1, L"two.bin") &&
        findCheckPack(test.drive, L"ext:bin >32B <65B", 2, NULL) &&
        nativeUpdateFolder(test.drive, b, 0, &test.view) &&
        findCheckPack(test.drive, L"two.bin >32B", 1, L"two.bin");
    if (ok && !live) {
        struct { USN end; USN_RECORD_V3 record; } survivor = {.end = test.replay.cursor + 1, .record = {
            .RecordLength = sizeof(USN_RECORD_V3), .MajorVersion = 3, .FileAttributes = FILE_ATTRIBUTE_NORMAL,
            .Reason = USN_REASON_HARD_LINK_CHANGE | USN_REASON_DATA_TRUNCATION | USN_REASON_CLOSE}};
        memcpy(&survivor.record.FileReferenceNumber, &file, sizeof(file));
        memcpy(&survivor.record.ParentFileReferenceNumber, &parent, sizeof(parent));
        ok = walkSize(one, 24, OPEN_EXISTING) && DeleteFileW(one) &&
            nativeJournalRefs(&test.replay, (const BYTE *)&survivor, sizeof(survivor)) &&
            walkApply(&test, survivor.end) && findCheckPack(test.drive, L"one.bin", 0, NULL) &&
            findCheckPack(test.drive, L"two.bin >23B <25B", 1, L"two.bin");
        if (ok) {
            WCHAR retired[MAX_PATH];
            ok = walkJoin(retired, a, L"retired.bin") && walkSize(retired, 9, CREATE_NEW);
            Q retiredRef = ok ? walkFileRef(retired) : 0;
            journal.records[0].FileReferenceNumber = retiredRef;
            Q previous = test.replay.cursor;
            ok = retiredRef && DeleteFileW(retired) && walkReplay(&test, &journal) && test.replay.cursor == previous + 1;
            if (ok) puts("OK a retired ordinary edit target does not block replay");
        }
        if (ok) {
            // NTFS files each added or removed name under its own folder, so a file that is gone or refused costs nothing.
            WCHAR late[MAX_PATH];
            Q boundary = test.replay.cursor;
            journal.records[0].FileReferenceNumber = UINT64_MAX;
            journal.records[0].Reason = USN_REASON_HARD_LINK_CHANGE;
            ok = walkJoin(late, a, L"late.bin") && walkSize(late, 77, CREATE_NEW) && walkReplay(&test, &journal) &&
                test.replay.cursor == boundary + 1 && findCheckPack(test.drive, L"late.bin >76B", 1, L"late.bin") &&
                nativeRestoreCursor(test.drive, &test.view, &test.replay) && test.replay.cursor == boundary + 1;
        }
        if (ok) puts("OK V3 sole survivor and unresolved hard-link target keep replay going");
    }
    walkStop(&test);
    if (ok) printf("OK %s updates both 64-byte hard-link names\n", live ? "scoped notification" : "synthetic journal replay");
    return ok ? 0 : 121;
}

typedef struct {
    WCHAR path[MAX_PATH], name[MAX_PATH];
    Q size;
    int dir;
} WalkRow;

typedef struct {
    WalkRow rows[128];
    U count;
} WalkRows;

static int walkInventory(WalkRows *rows, const WCHAR *folder, Q *total) {
    WCHAR pattern[MAX_PATH];
    if (!walkJoin(pattern, folder, L"*")) return 0;
    WIN32_FIND_DATAW data;
    HANDLE search = FindFirstFileW(pattern, &data);
    if (search == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_NOT_FOUND;
    int ok = 1;
    do {
        if (!wcscmp(data.cFileName, L".") || !wcscmp(data.cFileName, L"..")) continue;
        if (rows->count == len(rows->rows)) { ok = 0; break; }
        WalkRow *row = rows->rows + rows->count++;
        ok = walkJoin(row->path, folder, data.cFileName);
        if (!ok) break;
        wcscpy(row->name, data.cFileName);
        row->dir = !!(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY);
        if (row->dir) ok = walkInventory(rows, row->path, &row->size);
        else {
            HANDLE file = CreateFileW(row->path, FILE_READ_ATTRIBUTES,
                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
            LARGE_INTEGER size = {0};
            ok = file != INVALID_HANDLE_VALUE && GetFileSizeEx(file, &size);
            if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
            row->size = size.QuadPart;
        }
        *total += row->size;
    } while (ok && FindNextFileW(search, &data));
    ok = ok && GetLastError() == ERROR_NO_MORE_FILES;
    FindClose(search);
    return ok;
}

static int walkOrder(const void *a, const void *b) {
    const WalkRow *x = a, *y = b;
    return wcscmp(x->path, y->path);
}

static int walkCheck(WalkTest *test) {
    WalkRows *expected = calloc(1, sizeof(*expected)), *actual = calloc(1, sizeof(*actual));
    FindPage *page = calloc(1, sizeof(*page));
    FindFilter filter = {0};
    FindAnchor anchor = {0};
    Q total = 0;
    int ok = expected && actual && page && walkInventory(expected, test->root, &total);
    if (ok) {
        page->serial = findSerial;
        findParse(&filter, L"*");
        ok = packReadDrive(page, &filter, test->drive, 0, 0, &anchor) && !page->error &&
            page->total == expected->count && page->count == expected->count;
        if (!ok) fprintf(stderr, "walk count %u, packed count %d, total %llu, error %d\n",
                         expected->count, page->count, page->total, page->error);
    }
    for (int i = 0; ok && i < page->count; i++) {
        WalkRow *row = actual->rows + actual->count++;
        const FindRow *found = page->row + i;
        ok = walkJoin(row->path, found->folder, found->name);
        if (ok) wcscpy(row->name, found->name);
        row->size = found->size;
        row->dir = !!found->dir;
    }
    if (ok) {
        qsort(expected->rows, expected->count, sizeof(*expected->rows), walkOrder);
        qsort(actual->rows, actual->count, sizeof(*actual->rows), walkOrder);
        for (U i = 0; ok && i < expected->count; i++) {
            const WalkRow *want = expected->rows + i, *got = actual->rows + i;
            ok = !wcscmp(want->path, got->path) && !wcscmp(want->name, got->name) &&
                want->size == got->size && want->dir == got->dir;
            if (!ok) fprintf(stderr, "walk %ls [%ls] %llu dir=%d, packed %ls [%ls] %llu dir=%d\n",
                             want->path, want->name, want->size, want->dir, got->path, got->name, got->size, got->dir);
        }
    }
    freeFindPage(page);
    free(actual);
    free(expected);
    return ok;
}

typedef struct {
    WalkJournal journal;
    _Alignas(4) BYTE packet[8192];
    DWORD bytes;
    FILE_NOTIFY_INFORMATION *last;
} WalkBatch;

static int walkEvent(WalkTest *test, WalkBatch *batch, const WCHAR *path, DWORD action, DWORD reason) {
    WCHAR parent[MAX_PATH];
    wcscpy(parent, path);
    *wcsrchr(parent, '\\') = 0;
    Q owner = walkFileRef(parent), file = walkFileRef(path);
    DWORD attrs = GetFileAttributesW(path);
    const WCHAR *name = path + wcslen(test->root) + 1;
    DWORD chars = (DWORD)wcslen(name);
    DWORD offset = (batch->bytes + 3) & ~3u;
    DWORD bytes = offsetof(FILE_NOTIFY_INFORMATION, FileName) + chars * sizeof(WCHAR);
    if (!owner || !file || attrs == INVALID_FILE_ATTRIBUTES || batch->journal.count == len(batch->journal.records) ||
        offset + bytes > sizeof(batch->packet)) return 0;
    FILE_NOTIFY_INFORMATION *next = (void *)(batch->packet + offset);
    if (batch->last) batch->last->NextEntryOffset = (BYTE *)next - (BYTE *)batch->last;
    next->Action = action;
    next->FileNameLength = chars * sizeof(WCHAR);
    wmemcpy(next->FileName, name, chars);
    batch->last = next;
    batch->bytes = offset + bytes;
    batch->journal.records[batch->journal.count++] = (USN_RECORD_V2){
        .FileReferenceNumber = file, .ParentFileReferenceNumber = owner, .FileAttributes = attrs,
        .Reason = reason | USN_REASON_CLOSE};
    return 1;
}

static int walkMove(WalkTest *test, WalkBatch *batch, const WCHAR *from, const WCHAR *to) {
    return walkEvent(test, batch, from, FILE_ACTION_RENAMED_OLD_NAME, USN_REASON_RENAME_OLD_NAME) &&
        MoveFileW(from, to) && walkEvent(test, batch, to, FILE_ACTION_RENAMED_NEW_NAME, USN_REASON_RENAME_NEW_NAME);
}

static int walkEdit(WalkTest *test, WalkBatch *batch, const WCHAR *path, unsigned size) {
    return walkSize(path, size, OPEN_EXISTING) &&
        walkEvent(test, batch, path, FILE_ACTION_MODIFIED, USN_REASON_DATA_EXTEND | USN_REASON_DATA_TRUNCATION);
}

static U walkRandom(U *state) {
    U value = *state;
    value ^= value << 13;
    value ^= value >> 17;
    value ^= value << 5;
    return *state = value;
}

static int walkChange(WalkTest *test, WalkBatch *batch, int action, int round, U *seed) {
    WCHAR a[MAX_PATH], b[MAX_PATH], c[MAX_PATH], local[40];
    unsigned size = 1 + walkRandom(seed) % 2048;
    int side = (round & 1) ^ (int)(*seed & 1);
    switch (action) {
    case 0:
        swprintf(local, len(local), L"%lc\\New-%d-%u.txt", side ? 'B' : 'A', round, size);
        return walkJoin(a, test->root, local) && walkSize(a, size, CREATE_NEW) &&
            walkEvent(test, batch, a, FILE_ACTION_ADDED, USN_REASON_FILE_CREATE);
    case 1:
        swprintf(local, len(local), L"B\\Discard-%d.bin", round);
        return walkJoin(a, test->root, local) &&
            walkEvent(test, batch, a, FILE_ACTION_REMOVED, USN_REASON_FILE_DELETE) && DeleteFileW(a);
    case 2:
        return walkJoin(a, test->root, L"A\\Move.bin") && walkJoin(b, test->root, L"B\\Moved.BIN") &&
            ((round & 1) ? walkMove(test, batch, b, a) : walkMove(test, batch, a, b));
    case 3:
        return walkJoin(a, test->root, L"Left") && walkJoin(b, test->root, L"Right") &&
            walkJoin(c, test->root, L"Temp") && walkMove(test, batch, a, c) &&
            walkMove(test, batch, b, a) && walkMove(test, batch, c, b);
    case 4:
        return walkJoin(a, test->root, side ? L"B\\Two.bin" : L"A\\One.bin") && walkEdit(test, batch, a, size);
    case 5:
        if (!walkJoin(a, test->root, L"A\\One.bin") || !walkJoin(b, test->root, L"B\\Extra.bin")) return 0;
        if (!(round & 1)) return CreateHardLinkW(b, a, NULL) &&
            walkEvent(test, batch, b, FILE_ACTION_ADDED, USN_REASON_HARD_LINK_CHANGE);
        return walkEvent(test, batch, b, FILE_ACTION_REMOVED, USN_REASON_HARD_LINK_CHANGE) &&
            DeleteFileW(b) && walkEdit(test, batch, a, size);
    case 6:
        if (!walkJoin(a, test->root, L"A\\Flip") || !walkJoin(b, a, L"Was.txt")) return 0;
        if (!(round & 1)) return walkEvent(test, batch, b, FILE_ACTION_REMOVED, USN_REASON_FILE_DELETE) &&
            DeleteFileW(b) && walkEvent(test, batch, a, FILE_ACTION_REMOVED, USN_REASON_FILE_DELETE) &&
            RemoveDirectoryW(a) && walkSize(a, size, CREATE_NEW) &&
            walkEvent(test, batch, a, FILE_ACTION_ADDED, USN_REASON_FILE_CREATE);
        return walkEvent(test, batch, a, FILE_ACTION_REMOVED, USN_REASON_FILE_DELETE) && DeleteFileW(a) &&
            CreateDirectoryW(a, NULL) && walkEvent(test, batch, a, FILE_ACTION_ADDED, USN_REASON_FILE_CREATE) &&
            walkSize(b, size, CREATE_NEW) && walkEvent(test, batch, b, FILE_ACTION_ADDED, USN_REASON_FILE_CREATE);
    case 7:
        return walkJoin(a, test->root, (round & 1) ? L"B\\Box" : L"A\\Box") &&
            walkJoin(b, test->root, (round & 1) ? L"A\\Box" : L"B\\Box") &&
            walkMove(test, batch, a, b) && walkJoin(c, b, L"Nested\\Inner.txt") && walkEdit(test, batch, c, size);
    }
    return 0;
}

static int walkSeed(WalkTest *test) {
    const WCHAR *dirs[] = {L"A", L"B", L"Left", L"Right", L"A\\Flip", L"A\\Box", L"A\\Box\\Nested"};
    const WCHAR *files[] = {L"A\\One.bin", L"A\\Move.bin", L"Left\\Left.txt", L"Right\\Right.txt",
        L"A\\Flip\\Was.txt", L"A\\Box\\Keep.txt", L"A\\Box\\Nested\\Inner.txt",
        L"B\\Discard-0.bin", L"B\\Discard-1.bin", L"B\\Discard-2.bin", L"B\\Discard-3.bin"};
    WCHAR path[MAX_PATH], alias[MAX_PATH];
    for (U i = 0; i < len(dirs); i++)
        if (!walkJoin(path, test->root, dirs[i]) || !CreateDirectoryW(path, NULL)) return 0;
    for (U i = 0; i < len(files); i++)
        if (!walkJoin(path, test->root, files[i]) || !walkSize(path, i + 4, CREATE_NEW)) return 0;
    return walkJoin(path, test->root, files[0]) && walkJoin(alias, test->root, L"B\\Two.bin") &&
        CreateHardLinkW(alias, path, NULL);
}

static unsigned findWalkRandom(const WCHAR *folder, U seed) {
    printf("walk seed %u\n", seed);
    fflush(stdout);
    if (!seed) return 122;
    // Every second seed reads one folder at a time and is stopped halfway through what the journal holds.
    int stepwise = !(seed & 1);
    if (stepwise) nativeSlice = -1000;
    WalkTest test = {0};
    USN_JOURNAL_DATA_V0 head = {.UsnJournalID = 1, .NextUsn = 1};
    if (!walkStart(&test, folder) || !walkSeed(&test) || nativeBuildDrive(test.drive, &head, 1) ||
        !nativeRestoreCursor(test.drive, &test.view, &test.replay) || !walkCheck(&test)) return 122;
    // Two rounds per delivery mode exercise each direction of the toggled operations.
    int firstOffline = walkRandom(&seed) & 1;
    int ok = 1;
    for (int round = 0; ok && round < 4; round++) {
        int offline = firstOffline ^ (round / 2);
        int actions[] = {0, 1, 2, 3, 4, 5, 6, 7};
        for (int i = len(actions) - 1; i > 0; i--) {
            int other = walkRandom(&seed) % (i + 1);
            int action = actions[i];
            actions[i] = actions[other];
            actions[other] = action;
        }
        for (U i = 0; ok && i < len(actions); i++) {
            WalkBatch batch = {0};
            if (offline) {
                packClose(&test.view);
                packClose(packViews + test.drive);
            }
            ok = walkChange(&test, &batch, actions[i], round, &seed);
            if (ok && offline && stepwise) {
                ok = nativeRestoreCursor(test.drive, &test.view, &test.replay) && walkCollect(&test, &batch.journal) &&
                     nativeReplayApply(test.drive, &test.volume, &test.view, &test.replay, batch.journal.end) >= 0;
                nativeBranchesClear(nativeBranches + test.drive);
            }
            if (ok && offline) ok = nativeRestoreCursor(test.drive, &test.view, &test.replay) && walkReplay(&test, &batch.journal);
            if (ok && !offline) ok = nativeNotifyFolders(test.drive, batch.packet, batch.bytes, &test.view, NULL, NULL);
            if (ok) ok = walkCheck(&test);
            if (!ok) fprintf(stderr, "walk round %d step %u action %d %s (error %lu)\n",
                            round, i, actions[i], offline ? "replay" : "notify", GetLastError());
        }
        if (ok) {
            ok = nativeCompact(test.drive, 0) && walkCheck(&test);
            if (!ok) fprintf(stderr, "walk round %d compaction (error %lu)\n", round, GetLastError());
        }
    }
    walkStop(&test);
    if (ok) puts("OK 32 live/replay mutation batches and four compactions match the directory walk");
    return ok ? 0 : 123;
}
