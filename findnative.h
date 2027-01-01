// Read-only directory enumeration for the direct packed writer.
typedef struct NativeFolder {
    struct NativeFolder *next;
    U id;
    WCHAR path[];
} NativeFolder;

typedef struct {
    SRWLOCK gate;
    CONDITION_VARIABLE waiting;
    NativeFolder *pending;
    FILE *rows, *names;
    U count, offset, unread, skipped;
    Q journal, cursor, epoch;
    int active, failed, drive, replace;
    double start, nextReport;
} NativePack;

static NativeFolder *nativeFolder(const WCHAR *path, U id, NativeFolder *next) {
    size_t chars = wcslen(path) + 1;
    NativeFolder *folder = malloc(sizeof(*folder) + chars * sizeof(WCHAR));
    if (folder) {
        folder->next = next;
        folder->id = id;
        wmemcpy(folder->path, path, chars);
    }
    return folder;
}

static FILE *nativeSpool(int drive, const WCHAR *suffix) {
    WCHAR path[660];
    packPath(drive, path, len(path), suffix);
    DeleteFileW(path); // A power cut can leave the last one behind.
    HANDLE file = CreateFileW(path, GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_NEW,
                              FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, NULL);
    if (file == INVALID_HANDLE_VALUE)
        return NULL;
    int fd = _open_osfhandle((intptr_t)file, _O_BINARY);
    if (fd < 0) {
        CloseHandle(file);
        return NULL;
    }
    FILE *out = _fdopen(fd, "w+b");
    if (!out)
        _close(fd);
    else
        setvbuf(out, NULL, _IOFBF, 256 * 1024);
    return out;
}

static int nativePackRow(NativePack *p, U parent, const WCHAR *name, int dir, Q size, Q changed) {
    WCHAR folded[300];
    char text[1200], original[1200];
    findFold(name, folded, len(folded));
    int foldBytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, folded, -1, text, len(text), NULL, NULL);
    int differs = wcscmp(name, folded) != 0;
    int nameBytes = differs ? WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, name, -1, original, len(original), NULL, NULL) : 0;
    if (foldBytes < 2 || (differs && nameBytes < 2) || p->count >= PACK_LIMIT ||
        (Q)p->offset + foldBytes + nameBytes > UINT32_MAX)
        return 0;
    const char *dot = strrchr(text, '.');
    const char *ext = dot && dot != text ? dot + 1 : "";
    if (!dir && *ext)
        parent |= packExtCode(ext, strlen(ext)) << PACK_PARENT_BITS;
    PackRow row = {p->offset, parent, size, minutesOf(changed),
                   (BYTE)((dir ? PACK_DIR : 0) | (familyOf(ext) << PACK_FAMILY_SHIFT))};
    BYTE bits[150];
    size_t tail;
    const void *extra = packNameTail(text, differs ? original : text, bits, &tail, &row.flags);
    if (!packPut(p->rows, &row, sizeof(row)) || !packPut(p->names, text, foldBytes) ||
        (tail && !packPut(p->names, extra, tail)))
        return 0;
    p->offset += foldBytes + (U)tail;
    p->count++;
    return 1;
}

static void nativePackDirectory(NativePack *p, NativeFolder *folder) {
    WCHAR native[CAP + 16], child[CAP];
    int prefix = (int)wcslen(folder->path);
    HANDLE file = nativePath(folder->path, native, len(native)) ?
        CreateFileW(native, FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                    NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL) : INVALID_HANDLE_VALUE;
    FILE_ATTRIBUTE_TAG_INFO tag;
    int unread = file == INVALID_HANDLE_VALUE || !GetFileInformationByHandleEx(file, FileAttributeTagInfo, &tag, sizeof(tag)) ||
                 (tag.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT);
    BYTE buffer[65536] __attribute__((aligned(8)));
    while (!unread && !findClosing) {
        if (!GetFileInformationByHandleEx(file, FileFullDirectoryInfo, buffer, sizeof(buffer))) {
            DWORD error = GetLastError();
            unread = error != ERROR_NO_MORE_FILES && error != ERROR_FILE_NOT_FOUND;
            break;
        }
        AcquireSRWLockExclusive(&p->gate);
        FILE_FULL_DIR_INFO *item = (void *)buffer;
        while (!p->failed) {
            int n = item->FileNameLength / sizeof(WCHAR);
            const WCHAR *name = item->FileName;
            if (!(n <= 2 && name[0] == '.' && (n == 1 || name[1] == '.'))) {
                if (!n || n >= 300 || prefix + n + 2 >= CAP || !findGoodName(name, n) ||
                    (item->FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
                    p->skipped++;
                } else {
                    wcscpy(child, folder->path);
                    int at = prefix;
                    if (child[at - 1] != '\\') child[at++] = '\\';
                    wmemcpy(child + at, name, n);
                    child[at + n] = 0;
                    if (!findStoragePath(child)) {
                        int dir = !!(item->FileAttributes & FILE_ATTRIBUTE_DIRECTORY);
                        U id = p->count;
                        p->failed = !nativePackRow(p, folder->id, child + at, dir, dir ? 0 : item->EndOfFile.QuadPart,
                                                   item->LastWriteTime.QuadPart);
                        if (dir && !p->failed) {
                            NativeFolder *next = nativeFolder(child, id, p->pending);
                            if (next) p->pending = next;
                            else p->failed = 1;
                        }
                    }
                }
            }
            if (!item->NextEntryOffset) break;
            item = (void *)((BYTE *)item + item->NextEntryOffset);
        }
        double at = now();
        if (at >= p->nextReport) {
#ifdef LUMA_TEST
            fprintf(stdout, "entries,%c,%u,%.0f\n", 'A' + p->drive, p->count, at - p->start);
            fflush(stdout);
#endif
            InterlockedExchange(findEntryCount + p->drive, p->count);
            PostMessageW(app, FIND_CHANGED, 0, 0);
            p->nextReport = at + 2000;
        }
        int failed = p->failed;
        WakeAllConditionVariable(&p->waiting);
        ReleaseSRWLockExclusive(&p->gate);
        if (failed) break;
    }
    if (file != INVALID_HANDLE_VALUE)
        CloseHandle(file);
    AcquireSRWLockExclusive(&p->gate);
    p->unread += unread;
    p->active--;
    WakeAllConditionVariable(&p->waiting);
    ReleaseSRWLockExclusive(&p->gate);
}

static DWORD WINAPI nativeReadWorker(void *arg) {
    NativePack *p = arg;
    for (;;) {
        AcquireSRWLockExclusive(&p->gate);
        while (!p->pending && p->active && !p->failed && !findClosing)
            SleepConditionVariableSRW(&p->waiting, &p->gate, 100, 0);
        NativeFolder *folder = p->failed || findClosing ? NULL : p->pending;
        if (folder) {
            p->pending = folder->next;
            p->active++;
        }
        ReleaseSRWLockExclusive(&p->gate);
        if (!folder) return 0;
        nativePackDirectory(p, folder);
        free(folder);
    }
}

static int nativeCopyPart(FILE *part, FILE *output, Q expected) {
    BYTE buffer[65536];
    if (fflush(part) || _fseeki64(part, 0, SEEK_SET)) return 0;
    for (Q done = 0; done < expected;) {
        if (findClosing) return 0;
        size_t bytes = (size_t)min(expected - done, sizeof(buffer));
        if (fread(buffer, 1, bytes, part) != bytes || !packPut(output, buffer, bytes)) return 0;
        done += bytes;
    }
    return 1;
}

static SRWLOCK nativeWrites[26], nativeOutputGate;
static volatile LONG nativeMergeMask, nativeSwapped[26];
static volatile LONG nativeListing[26];
static PackView nativeMerged[26]; // Keeps a merged snapshot mapped until the drive's updates use it. Guarded by nativeWrites.
#ifdef LUMA_TEST
static void (*nativeTestAfterRows)(void);
#endif

static HANDLE nativeWriterLease(void) {
    WCHAR path[660];
    swprintf(path, len(path), L"%ls\\writer.lock", findHome);
    HANDLE file = CreateFileW(path, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (file != INVALID_HANDLE_VALUE && !packSingleFile(file)) {
        CloseHandle(file);
        return INVALID_HANDLE_VALUE;
    }
    return file;
}

static void nativeDiscardStages(void) {
    WCHAR path[660];
    swprintf(path, len(path), L"%ls\\?-*-*.pending", findHome);
    WIN32_FIND_DATAW found;
    HANDLE list = FindFirstFileW(path, &found);
    if (list == INVALID_HANDLE_VALUE) return;
    do {
        const WCHAR *name = found.cFileName;
        if (name[0] < 'A' || name[0] > 'Z' || name[1] != '-') continue;
        size_t pid = wcsspn(name + 2, L"0123456789");
        if (!pid || name[2 + pid] != '-') continue;
        const WCHAR *tick = name + 3 + pid;
        size_t digits = wcsspn(tick, L"0123456789");
        if (!digits || wcscmp(tick + digits, L".pending")) continue;
        swprintf(path, len(path), L"%ls\\%ls", findHome, name);
        DeleteFileW(path);
    } while (FindNextFileW(list, &found));
    FindClose(list);
}

static int nativeSealPack(NativePack *p, DWORD volume) {
    PackHeader h = {.magic = p->replace ? PACK_EPOCH_MAGIC : PACK_MAGIC,
                    .count = p->count, .lastId = p->count, .volume = volume,
                    .epoch = p->epoch, .journal = p->journal, .cursor = p->cursor,
                    .coverage = min(p->unread, 0x7fffffffu) | (p->skipped ? 0x80000000u : 0)};
    h.names = packRowsAt(h.lastId) + (Q)h.count * sizeof(PackRow);
    h.bytes = h.names + p->offset + 32;
    WCHAR stage[660], target[660];
    packStage(p->drive, stage, len(stage));
    packPath(p->drive, target, len(target), L".packed");
    if (h.bytes > UINT32_MAX || (!p->replace && GetFileAttributesW(target) != INVALID_FILE_ATTRIBUTES))
        return 0;
    ULARGE_INTEGER freeBytes;
    if (GetDiskFreeSpaceExW(findHome, &freeBytes, NULL, NULL) && freeBytes.QuadPart < h.bytes) {
        SetLastError(ERROR_DISK_FULL);
        return 0;
    }
    HANDLE file = CreateFileW(stage, GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_NEW,
                              FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (file == INVALID_HANDLE_VALUE) return 0;
    if (!packSingleFile(file)) {
        CloseHandle(file);
        return 0;
    }
    int fd = _open_osfhandle((intptr_t)file, _O_BINARY);
    FILE *output = fd >= 0 ? _fdopen(fd, "w+b") : NULL;
    if (!output) {
        if (fd >= 0) _close(fd); else CloseHandle(file);
        DeleteFileW(stage);
        return 0;
    }
    BYTE pad[32] = {0};
    U blocks = packBlocks(h.lastId);
    int ok = packPut(output, &h, sizeof(h));
    for (U word = 0; ok && word < blocks * PACK_WORDS; word++) {
        Q bits = 0;
        U first = word * 64;
        if (first <= h.lastId) {
            U n = min(64u, h.lastId - first + 1);
            bits = n == 64 ? UINT64_MAX : (1ull << n) - 1;
            if (!word) bits &= ~1ull;
        }
        ok = packPut(output, &bits, sizeof(bits));
    }
    for (U block = 0; ok && block < blocks; block++) {
        U rank = block ? block * PACK_WORDS * 64 - 1 : 0;
        ok = packPut(output, &rank, sizeof(rank));
    }
    ok = ok && nativeCopyPart(p->rows, output, (Q)h.count * sizeof(PackRow));
#ifdef LUMA_TEST
    if (ok && nativeTestAfterRows) nativeTestAfterRows();
#endif
    ok = ok && !findClosing &&
         nativeCopyPart(p->names, output, p->offset) && packPut(output, pad, sizeof(pad)) && !fflush(output);
    HANDLE map = ok ? CreateFileMappingW(file, NULL, PAGE_READWRITE, 0, 0, NULL) : NULL;
    BYTE *view = map ? MapViewOfFile(map, FILE_MAP_WRITE, 0, 0, 0) : NULL;
    if (view) {
        PackRow *rows = (void *)(view + packRowsAt(h.lastId));
        for (U i = h.count - 1; i; i--)
            rows[packParent(rows + i)].size += rows[i].size;
    }
    ok = view && packSeal(&h, view + sizeof(h), h.seal);
    if (ok) {
        PackView checked = {0};
        memcpy(view, &h, sizeof(h));
        ok = packValidate(&checked, (PackHeader *)view, h.bytes, 0) && FlushViewOfFile(view, 0) && FlushFileBuffers(file);
    }
    if (view) UnmapViewOfFile(view);
    if (map) CloseHandle(map);
    if (fclose(output)) ok = 0;
    AcquireSRWLockExclusive(nativeWrites + p->drive);
    AcquireSRWLockExclusive(packLiveGate + p->drive);
    ok = ok && !findClosing && MoveFileExW(stage, target, MOVEFILE_WRITE_THROUGH | (p->replace ? MOVEFILE_REPLACE_EXISTING : 0));
    if (ok) packLogRetire(p->drive, &h);
    packClose(nativeMerged + p->drive);
    ReleaseSRWLockExclusive(packLiveGate + p->drive);
    ReleaseSRWLockExclusive(nativeWrites + p->drive);
    if (!ok) DeleteFileW(stage);
    if (ok) {
#ifdef LUMA_TEST
        printf("packed,%c,%u,%u,%u,%llu,%.1f\n", 'A' + p->drive, p->count, p->unread, p->skipped, h.bytes, now() - p->start);
        fflush(stdout);
#endif
        InterlockedExchange(findEntryCount + p->drive, p->count);
        InterlockedExchange(findListedCount + p->drive, p->count - 1);
    }
    return ok;
}

static int nativeBuildDrive(int drive, const USN_JOURNAL_DATA_V0 *head, int replace) {
    WCHAR root[4], mount[CAP];
    const WCHAR *path = findRoot(drive, root);
    DWORD serial = 0;
    if (!GetVolumePathNameW(path, mount, len(mount)) ||
        !GetVolumeInformationW(mount, NULL, 0, &serial, NULL, NULL, NULL, 0)) return 1;
    NativePack p = {.drive = drive, .start = now(), .replace = replace};
    if (head) {
        p.journal = head->UsnJournalID;
        p.cursor = head->NextUsn;
    }
    if (replace && (BCryptGenRandom(NULL, (BYTE *)&p.epoch, sizeof(p.epoch), BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0 || !p.epoch))
        return 1;
    p.rows = nativeSpool(drive, L".native-rows");
    p.names = nativeSpool(drive, L".native-names");
    p.pending = nativeFolder(path, 0, NULL);
    int ok = p.rows && p.names && p.pending && nativePackRow(&p, UINT32_MAX, path, 1, 0, 0);
    HANDLE lanes[4];
    int count = 0;
    for (int i = 0; ok && i < len(lanes); i++) {
        HANDLE worker = CreateThread(NULL, 0, nativeReadWorker, &p, 0, NULL);
        if (worker) lanes[count++] = worker;
    }
    if (count) WaitForMultipleObjects(count, lanes, TRUE, INFINITE);
    for (int i = 0; i < count; i++) CloseHandle(lanes[i]);
    if (ok && count && !p.failed && !p.pending) {
        AcquireSRWLockExclusive(&nativeOutputGate);
        ok = !findClosing && nativeSealPack(&p, serial);
        ReleaseSRWLockExclusive(&nativeOutputGate);
    } else ok = 0;
    while (p.pending) {
        NativeFolder *next = p.pending->next;
        free(p.pending);
        p.pending = next;
    }
    if (p.rows) fclose(p.rows);
    if (p.names) fclose(p.names);
    return !ok;
}
static DWORD WINAPI nativeIndexDrive(void *arg) { return nativeBuildDrive((int)(intptr_t)arg, NULL, 0); }

static unsigned findNativeInventory(const WCHAR *path) {
    DWORD chars = GetFullPathNameW(path, len(findHome), findHome, NULL);
    if (!chars || chars >= len(findHome) || !makeFolder(findHome)) return 1;
    HANDLE lanes[26];
    int count = 0, ok = 1;
    DWORD connected = GetLogicalDrives();
    double started = now();
    for (int drive = 0; drive < 26; drive++) {
        WCHAR root[] = {'A' + drive, ':', '\\', 0};
        if (!(connected & (1u << drive)) || GetDriveTypeW(root) != DRIVE_FIXED) continue;
        HANDLE worker = CreateThread(NULL, 0, nativeIndexDrive, (void *)(intptr_t)drive, 0, NULL);
        if (worker) lanes[count++] = worker;
        else ok = 0;
    }
    if (count) WaitForMultipleObjects(count, lanes, TRUE, INFINITE);
    for (int i = 0; i < count; i++) {
        DWORD code = 1;
        ok = GetExitCodeThread(lanes[i], &code) && !code && ok;
        CloseHandle(lanes[i]);
    }
    printf("total,%d,%.1f\n", count, now() - started);
    return !(count && ok);
}

static U nativeMergedParent(const PackView *view, const PackChanges *changes, U id) {
    const PackChange *edit = packChangesFind(changes, id);
    if (edit) return edit->flags & PACK_LOG_PUT ? edit->parent : UINT32_MAX;
    U pos = packIndexForId(view, id);
    if (pos >= view->header->count) return UINT32_MAX;
    return id ? packIdForIndex(view, packParent(view->rows + pos)) : 0;
}

static int nativeMergedRow(const PackView *view, const PackChanges *changes, U id, U parent, U *offset, PackOutput *out) {
    const PackChange *edit = packChangesFind(changes, id);
    const char *folded, *name;
    char foldedText[1200];
    WCHAR wide[300], foldedWide[300];
    PackRow row;
    BYTE bits[150];
    const void *extra = NULL;
    size_t foldBytes, tail = 0;
    if (edit) {
        name = packChangeName(edit);
        if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name, -1, wide, len(wide))) return 0;
        findFold(wide, foldedWide, len(foldedWide));
        if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, foldedWide, -1, foldedText, len(foldedText), NULL, NULL))
            return 0;
        folded = foldedText;
        const char *dot = strrchr(folded, '.');
        const char *ext = dot && dot != folded ? dot + 1 : "";
        int dir = !!(edit->flags & PACK_LOG_FOLDER);
        row = (PackRow){.size = edit->size, .changed = edit->changed,
            .flags = (BYTE)((dir ? PACK_DIR : 0) | (familyOf(ext) << PACK_FAMILY_SHIFT))};
        foldBytes = strlen(folded) + 1;
        extra = packNameTail(folded, name, bits, &tail, &row.flags);
        if (!dir && *ext) parent |= packExtCode(ext, strlen(ext)) << PACK_PARENT_BITS;
    } else {
        U pos = packIndexForId(view, id);
        row = view->rows[pos];
        folded = view->names + row.offset;
        Q end = pos + 1 < view->header->count ? view->rows[pos + 1].offset : view->header->bytes - view->header->names - 32;
        foldBytes = (size_t)(end - row.offset);
        parent |= row.parent & ~PACK_PARENT_MASK;
    }
    row.parent = id ? parent : UINT32_MAX;
    row.offset = *offset;
    if ((Q)*offset + foldBytes + tail > UINT32_MAX ||
        !packPut(out->rows, &row, sizeof(row)) || !packPut(out->names, folded, foldBytes) ||
        (tail && !packPut(out->names, extra, tail))) return 0;
    *offset += (U)(foldBytes + tail);
    return 1;
}

static int nativeCompact(int drive, int pause) {
    PackView view = {0};
    PackChanges changes = {0};
    if (!packOpen(drive, &view) ||
        !packLogLoad(drive, view.header, &changes)) {
        packClose(&view);
        return 0;
    }
    if (!changes.valid) {
        packChangesClose(&changes);
        packClose(&view);
        return 0;
    }
    PackHeader h = *view.header;
    Q sourceGeneration = h.generation;
    h.generation = max(h.generation, changes.lastSequence);
    if (changes.journal) {
        h.journal = changes.journal;
        h.cursor = changes.cursor;
    }
    h.count = 0;
    for (U i = 0; i < changes.count; i++) {
        const PackChange *edit = changes.latest[i];
        h.lastId = max(h.lastId, edit->id + 1);
        U pos = packIndexForId(&view, edit->id);
        changes.directories |= (edit->flags & PACK_LOG_DELETE) ||
            (pos < view.header->count && (view.rows[pos].flags & PACK_DIR) &&
             (!(edit->flags & PACK_LOG_FOLDER) ||
              edit->parent != packIdForIndex(&view, packParent(view.rows + pos))));
    }
    U blocks = packBlocks(h.lastId);
    Q *ids = calloc((size_t)blocks * PACK_WORDS, sizeof(*ids));
    U *ranks = calloc(blocks, sizeof(*ranks));
    int ok = ids && ranks;
    U lastParent = UINT32_MAX;
    int available = 1;
    for (U id = 0; ok && id < h.lastId && !findClosing; id++) {
        U parent = nativeMergedParent(&view, &changes, id);
        if (parent == UINT32_MAX) continue;
        if (changes.directories && parent != lastParent) {
            available = packFolderAvailable(&view, parent, &changes);
            lastParent = parent;
        }
        if (available) {
            U bit = id + 1;
            ids[bit / 64] |= 1ull << (bit % 64);
            h.count++;
        }
    }
    U rank = 0;
    for (U block = 0; ok && block < blocks; block++) {
        ranks[block] = rank;
        for (U word = block * PACK_WORDS; word < (block + 1) * PACK_WORDS; word++)
            rank += packOnes(ids[word]);
    }
    PackOutput output = {.sumFolders = 1};
    ok = ok && h.count && rank == h.count && packOutputOpen(&output, drive, &h, ids, ranks);
    U offset = 0;
    for (U id = 0; ok && id < h.lastId && !findClosing; id++) {
        U bit = id + 1;
        if (!(ids[bit / 64] & (1ull << (bit % 64)))) continue;
        U parent = id ? packRowId(ids, ranks, nativeMergedParent(&view, &changes, id) + 1) : UINT32_MAX;
        ok = (!id || parent < h.count) && nativeMergedRow(&view, &changes, id, parent, &offset, &output);
    }
    ok = ok && !findClosing && (Q)offset + h.names + 32 <= UINT32_MAX;
    ok = packOutputFinish(&output, &h, offset, ok);
    packClose(&view);
    free(ids);
    free(ranks);
    if (ok && pause == 1) {
        puts("merge ready before swap");
        fflush(stdout);
        WCHAR gate[CAP];
        DWORD chars = GetEnvironmentVariableW(L"LUMA_TEST_MERGE_CONTINUE", gate, len(gate));
        if (chars && chars < len(gate)) {
            double limit = now() + 60000;
            while (GetFileAttributesW(gate) == INVALID_FILE_ATTRIBUTES && now() < limit)
                Sleep(10);
        } else
            Sleep(60000);
    }
    PackView ready = {0};
    if (ok) packOpenStage(drive, output.stage, &ready);
    AcquireSRWLockExclusive(nativeWrites + drive);
    AcquireSRWLockExclusive(packLiveGate + drive);
    PackView current = {0};
    ok = ok && packOpen(drive, &current) && current.header->epoch == h.epoch &&
         current.header->generation == sourceGeneration;
    packClose(&current);
    ok = packOutputSwap(&output, ok);
    if (ok && pause == 2) {
        puts("merge swapped before log trim");
        fflush(stdout);
        Sleep(60000);
    }
    if (ok) {
        InterlockedExchange(findListedCount + drive, h.count - 1);
        packLogDiscard(drive, &h);
        packClose(nativeMerged + drive);
        if (ready.mapping) {
            AcquireSRWLockExclusive(packMapGate + drive);
            packMappings[drive] = ready.mapping;
            ReleaseSRWLockExclusive(packMapGate + drive);
            nativeMerged[drive] = ready;
        }
    } else packClose(&ready);
    ReleaseSRWLockExclusive(packLiveGate + drive);
    ReleaseSRWLockExclusive(nativeWrites + drive);
    packChangesClose(&changes);
    return ok;
}

typedef struct {
    const char *name;
    Q size;
    U id, changed;
    int dir, seen, ownsName;
} NativeChild;

// New folders still to be read. A large new branch is read a slice at a time, so other changes never wait for all of it.
typedef struct {
    WCHAR *path;
    int mode;
} NativeBranch;
typedef struct {
    NativeBranch *items;
    U count, capacity;
    double retryAt;
    LONG retryGeneration;
} NativeBranches;
static NativeBranches nativeBranches[26]; // Used only by the drive's own thread.
static double nativeSlice = 100;

static void nativeBranchesKeep(NativeBranches *list, U count) {
    while (list->count > count) free(list->items[--list->count].path);
}
static void nativeBranchesClear(NativeBranches *list) {
    nativeBranchesKeep(list, 0);
    free(list->items);
    *list = (NativeBranches){0};
}
static int nativeBranchPush(NativeBranches *list, WCHAR *path, int mode) {
    if (list->count == list->capacity) {
        U capacity = max(256u, list->capacity * 2);
        NativeBranch *items = realloc(list->items, capacity * sizeof(*items));
        if (!items) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return 0; }
        list->items = items;
        list->capacity = capacity;
    }
    list->items[list->count++] = (NativeBranch){path, mode};
    return 1;
}

typedef struct {
    PackView *view;
    PackLogWriter log;
    U nextId;
    int drive, unread;
    const WCHAR *wanted; // The folder that was asked for, when the list does not hold it yet.
    double deadline; // 0 reads everything below the folder at once.
} NativeUpdate;

static int nativeSpanOrder(const void *a, const void *b) {
    U x = ((const PackDirectorySpan *)a)->parent, y = ((const PackDirectorySpan *)b)->parent;
    return (x > y) - (x < y);
}

static void nativeChildSpans(PackView *view) {
    if (view->spans) return;
    U count = 0;
    for (U i = 1; i < view->header->count; i++)
        if (i == 1 || packParent(view->rows + i) != packParent(view->rows + i - 1)) count++;
    if (!count) return;
    view->spans = malloc((size_t)count * sizeof(*view->spans));
    if (!view->spans) return;
    for (U first = 1, end; first < view->header->count; first = end) {
        U parent = packParent(view->rows + first);
        for (end = first + 1; end < view->header->count && packParent(view->rows + end) == parent; end++) {}
        view->spans[view->spanCount++] = (PackDirectorySpan){parent, first};
    }
    qsort(view->spans, view->spanCount, sizeof(*view->spans), nativeSpanOrder);
}

static int nativeChildOrder(const void *a, const void *b) {
    const NativeChild *x = a, *y = b;
    return strcmp(x->name, y->name);
}

static int nativeChildAdd(NativeChild **children, U *count, U *cap, NativeChild row) {
    if (*count == *cap) {
        U size = *cap ? *cap * 2 : 128;
        if (size > PACK_LIMIT) return 0;
        NativeChild *next = realloc(*children, (size_t)size * sizeof(*next));
        if (!next) return 0;
        *children = next;
        *cap = size;
    }
    (*children)[(*count)++] = row;
    return 1;
}

static int nativeCurrentChildren(NativeUpdate *update, U parent, NativeChild **children, U *count) {
    PackView *view = update->view;
    PackChanges *changes = &update->log.old;
    U dense = packIndexForId(view, parent), cap = 0;
    U lo = 0, hi = view->spanCount;
    while (lo < hi) {
        U mid = lo + (hi - lo) / 2;
        if (view->spans[mid].parent < dense) lo = mid + 1;
        else hi = mid;
    }
    PackDirectorySpan whole = {dense, 1};
    U spans = view->spanCount ? view->spanCount : 1;
    for (U span = lo; dense < view->header->count && span < spans; span++) {
        const PackDirectorySpan *range = view->spanCount ? view->spans + span : &whole;
        if (range->parent != dense) break;
        for (U at = range->first; at < view->header->count; at++) {
            const PackRow *row = view->rows + at;
            if (packParent(row) != dense) {
                if (view->spanCount) break;
                continue;
            }
            U id = packIdForIndex(view, at);
            if (packChangesFind(changes, id)) continue;
            char original[1200];
            const char *name = packName(view, at, original);
            int owns = name == original;
            NativeChild entry = {owns ? _strdup(name) : name, row->size, id, row->changed, !!(row->flags & PACK_DIR), 0, owns};
            if (!entry.name || !nativeChildAdd(children, count, &cap, entry)) {
                if (owns) free((char *)entry.name);
                return 0;
            }
        }
    }
    for (U i = 0; i < changes->count; i++) {
        const PackChange *edit = changes->latest[i];
        if (!(edit->flags & PACK_LOG_PUT) || edit->parent != parent) continue;
        NativeChild entry = {packChangeName(edit), edit->size, edit->id, edit->changed, !!(edit->flags & PACK_LOG_FOLDER), 0};
        if (!nativeChildAdd(children, count, &cap, entry)) return 0;
    }
    if (*count) qsort(*children, *count, sizeof(**children), nativeChildOrder);
    return 1;
}

typedef struct NativeRelist {
    struct NativeRelist *next, *parent;
    WCHAR *path;
    Q size, before;
    U id, changed, oldChanged;
    int fresh, missing, kept;
    WCHAR name[];
} NativeRelist;

static int nativeQueueRelist(NativeRelist **pending, NativeRelist *parent, const WCHAR *path, const WCHAR *name,
                             U id, U changed, const NativeChild *old) {
    size_t chars = wcslen(name) + 1;
    NativeRelist *folder = malloc(sizeof(*folder) + chars * sizeof(WCHAR));
    if (folder) {
        *folder = (NativeRelist){.next = *pending, .parent = parent, .path = _wcsdup(path),
            .before = old ? old->size : 0, .id = id, .changed = changed, .oldChanged = old ? old->changed : 0,
            .fresh = parent && !old};
        if (folder->path) {
            wmemcpy(folder->name, name, chars);
            *pending = folder;
            return 1;
        }
        free(folder);
    }
    SetLastError(ERROR_NOT_ENOUGH_MEMORY);
    return 0;
}

enum { NATIVE_RELIST_DEEP = 1, NATIVE_RELIST_EXACT_FILES = 2 };

enum { NATIVE_UPDATED = 1, NATIVE_UPDATED_UNREADABLE };

// Reads why Windows refused one file or folder. A deleted one, even while other programs still hold it open, is
// covered by its own change. Any other refusal is noted as unread. Listing the drive again would meet it again.
static int nativeRefusal(DWORD error) {
    static LONG (NTAPI *status)(void);
    if (error == ERROR_ACCESS_DENIED) {
        if (!status) status = (LONG (NTAPI *)(void))(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetLastNtStatus");
        if (status && status() == (LONG)0xC0000056) return NATIVE_UPDATED; // STATUS_DELETE_PENDING
    }
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND || error == ERROR_INVALID_PARAMETER ?
        NATIVE_UPDATED : NATIVE_UPDATED_UNREADABLE;
}

static int nativeFileMetadata(const WCHAR *path, Q *size, U *changed) {
    WCHAR native[CAP + 16];
    WIN32_FILE_ATTRIBUTE_DATA info;
    if (!nativePath(path, native, len(native))) { SetLastError(ERROR_FILENAME_EXCED_RANGE); return 0; }
    if (!GetFileAttributesExW(native, GetFileExInfoStandard, &info)) return 0;
    if (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) {
        SetLastError(ERROR_FILE_NOT_FOUND);
        return 0;
    }
    *size = ((Q)info.nFileSizeHigh << 32) | info.nFileSizeLow;
    *changed = minutesOf(((Q)info.ftLastWriteTime.dwHighDateTime << 32) | info.ftLastWriteTime.dwLowDateTime);
    return 1;
}

// A full read of a folder holds every change below it that was noted before the read began. A case-sensitive folder
// can have siblings that differ only in case, so the match is exact.
static int nativeCovers(const WCHAR *folder, const WCHAR *path) {
    size_t n = wcslen(folder);
    return n && !wcsncmp(path, folder, n) && (!path[n] || path[n] == '\\' || folder[n - 1] == '\\');
}

static int nativeReadDirectory(NativeUpdate *update, NativeRelist *folder, NativeRelist **pending, NativeRelist **first,
                               int mode, BYTE *buffer) {
    WCHAR native[CAP + 16], child[CAP];
    const WCHAR *path = folder->path;
    size_t prefix = wcslen(path);
    if (findClosing) { SetLastError(ERROR_OPERATION_ABORTED); return 0; }
    HANDLE file = nativePath(path, native, len(native)) ?
        CreateFileW(native, FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                    NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL) : INVALID_HANDLE_VALUE;
    int denied = 0;
    BY_HANDLE_FILE_INFORMATION info;
    if (file == INVALID_HANDLE_VALUE) {
        DWORD error = GetLastError();
        folder->missing = error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND || error == ERROR_DIRECTORY;
        denied = error == ERROR_ACCESS_DENIED;
        folder->kept = !folder->missing && !denied;
    } else if (GetFileInformationByHandle(file, &info))
        folder->missing =
            (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != FILE_ATTRIBUTE_DIRECTORY ||
            info.dwVolumeSerialNumber != update->view->header->volume;
    else folder->kept = 1;
    NativeChild *children = NULL;
    U count = 0;
    int ok = 1;
    if (folder->missing && !folder->id) { folder->missing = 0; folder->kept = 1; }
    update->unread |= denied || folder->kept;
    if (folder->kept) {
        if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
        folder->size = folder->before;
        return 1;
    }
    if (!folder->missing && !folder->fresh && !nativeCurrentChildren(update, folder->id, &children, &count)) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        ok = 0;
    }
    while (ok && !denied && !folder->missing) {
        if (!GetFileInformationByHandleEx(file, FileFullDirectoryInfo, buffer, 65536)) {
            DWORD error = GetLastError();
            folder->kept = error != ERROR_NO_MORE_FILES && error != ERROR_FILE_NOT_FOUND;
            break;
        }
        FILE_FULL_DIR_INFO *item = (void *)buffer;
        while (ok) {
            int n = item->FileNameLength / sizeof(WCHAR);
            const WCHAR *name = item->FileName;
            if (n && n < 300 && prefix + n + 2 < CAP && findGoodName(name, n) &&
                !(item->FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
                !(n <= 2 && name[0] == '.' && (n == 1 || name[1] == '.'))) {
                wcscpy(child, path);
                int at = (int)prefix;
                if (child[at - 1] != '\\') child[at++] = '\\';
                wmemcpy(child + at, name, n);
                child[at + n] = 0;
                if (!findStoragePath(child)) {
                    char utf8[1200];
                    int bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, child + at, -1, utf8, len(utf8), NULL, NULL);
                    NativeChild key = {.name = utf8};
                    NativeChild *old = bytes && count ? bsearch(&key, children, count, sizeof(*children), nativeChildOrder) : NULL;
                    int dir = !!(item->FileAttributes & FILE_ATTRIBUTE_DIRECTORY);
                    if (old && old->dir != dir) old = NULL;
                    if (old) old->seen = 1;
                    U changed = minutesOf(item->LastWriteTime.QuadPart), row = old ? old->id : update->nextId++;
                    Q size = dir ? 0 : item->EndOfFile.QuadPart;
                    // NTFS directory entries can retain a different hard-link name's old size and time.
                    int gone = !dir && ((mode & NATIVE_RELIST_EXACT_FILES) || !old || old->size != size || old->changed != changed) &&
                        !nativeFileMetadata(child, &size, &changed) && nativeRefusal(GetLastError()) == NATIVE_UPDATED;
                    if (gone) {
                        if (old) old->seen = 0;
                    } else if (dir && ((mode & NATIVE_RELIST_DEEP) || !old)) {
                        ok = bytes && nativeQueueRelist(update->wanted && nativeCovers(child, update->wanted) ? first : pending,
                                                        folder, child, child + at, row, changed, old);
                    } else {
                        if (dir) size = old->size;
                        folder->size += size;
                        if (!old || old->size != size || old->changed != changed)
                            ok = bytes && packLogPut(&update->log, PACK_LOG_PUT | (dir ? PACK_LOG_FOLDER : 0),
                                                     row, folder->id, size, changed, child + at);
                    }
                }
            }
            if (!item->NextEntryOffset) break;
            item = (void *)((BYTE *)item + item->NextEntryOffset);
        }
    }
    DWORD error = ok ? ERROR_SUCCESS : GetLastError();
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    // A listing that stopped early keeps the rows it did not reach.
    if (folder->kept) { folder->size = folder->before; update->unread = 1; }
    for (U i = 0; ok && !folder->kept && i < count; i++)
        if (!children[i].seen)
            ok = packLogPut(&update->log, PACK_LOG_DELETE, children[i].id, 0, 0, 0, NULL);
    for (U i = 0; i < count; i++)
        if (children[i].ownsName) free((char *)children[i].name);
    free(children);
    if (!ok && error) SetLastError(error);
    return ok;
}

static int nativeResizeParents(NativeUpdate *update, U id, Q size, int missing) {
    const PackView *view = update->view;
    const PackChanges *changes = &update->log.old;
    Q delta = 0;
    int first = 1;
    for (U depth = 0; id && depth < CAP / 2; depth++) {
        const PackChange *edit = packChangesFind(changes, id);
        U pos = packIndexForId(view, id), parent = nativeMergedParent(view, changes, id);
        if (parent == UINT32_MAX ||
            (edit ? !(edit->flags & PACK_LOG_FOLDER) : pos >= view->header->count || !(view->rows[pos].flags & PACK_DIR)))
            break;
        Q before = edit ? edit->size : view->rows[pos].size;
        if (first) delta = size - before;
        if (first && missing) {
            if (!packLogPut(&update->log, PACK_LOG_DELETE, id, 0, 0, 0, NULL)) return 0;
        } else if (delta) {
            char original[1200];
            WCHAR name[300];
            const char *leaf = edit ? packChangeName(edit) : packName(view, pos, original);
            U changed = edit ? edit->changed : view->rows[pos].changed;
            if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, leaf, -1, name, len(name)) ||
                !packLogPut(&update->log, PACK_LOG_PUT | PACK_LOG_FOLDER, id, parent, before + delta, changed, name))
                return 0;
        }
        if (!delta) return 1;
        first = 0;
        id = parent;
    }
    if (!id) return 1;
    SetLastError(ERROR_INVALID_DATA);
    return 0;
}

static int nativeReadChanges(NativeUpdate *update, U id, const WCHAR *path, int mode) {
    BYTE *buffer = malloc(65536);
    if (!buffer) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return 0; }
    NativeRelist *pending = NULL, *first = NULL, *listed = NULL;
    int ok = nativeQueueRelist(&first, NULL, path, L"", id, 0, NULL);
    while (ok && (first || pending)) {
        // The way to the wanted folder is read before anything else and is never put off.
        NativeRelist **from = first ? &first : &pending, *folder = *from;
        *from = folder->next;
        if (from == &pending && update->deadline && now() >= update->deadline) {
            folder->size = folder->before;
            ok = nativeBranchPush(nativeBranches + update->drive, folder->path, mode);
            if (!ok) free(folder->path);
        } else {
            ok = nativeReadDirectory(update, folder, &pending, &first, mode, buffer);
            free(folder->path);
        }
        folder->next = listed;
        listed = folder;
    }
    DWORD error = ok ? ERROR_SUCCESS : GetLastError();
    while (first || pending) {
        NativeRelist **from = first ? &first : &pending, *folder = *from;
        *from = folder->next;
        free(folder->path);
        free(folder);
    }
    // Children are listed after their parents, so accumulate their final sizes in reverse order.
    while (listed) {
        NativeRelist *folder = listed;
        listed = folder->next;
        if (ok && !folder->parent)
            ok = folder->kept || nativeResizeParents(update, folder->id, folder->size, folder->missing);
        else if (ok && folder->missing && !folder->fresh)
            ok = packLogPut(&update->log, PACK_LOG_DELETE, folder->id, 0, 0, 0, NULL);
        else if (ok && !folder->missing) {
            folder->parent->size += folder->size;
            if (folder->fresh || folder->size != folder->before || folder->changed != folder->oldChanged)
                ok = packLogPut(&update->log, PACK_LOG_PUT | PACK_LOG_FOLDER, folder->id, folder->parent->id,
                                folder->size, folder->changed, folder->name);
        }
        if (!ok && !error) error = GetLastError();
        free(folder);
    }
    free(buffer);
    if (!ok) SetLastError(error);
    return ok;
}

static int nativeKeyOrder(const void *a, const void *b) {
    U x = ((const PackDirectoryKey *)a)->hash, y = ((const PackDirectoryKey *)b)->hash;
    return (x > y) - (x < y);
}
static int nativeKeys(PackView *view) {
    U count = 0;
    for (U i = 1; i < view->header->count; i++) count += !!(view->rows[i].flags & PACK_DIR);
    view->keys = malloc((count ? (size_t)count : 1) * sizeof(*view->keys));
    if (!view->keys) return 0;
    for (U i = 1; i < view->header->count; i++)
        if (view->rows[i].flags & PACK_DIR)
            view->keys[view->keyCount++] = (PackDirectoryKey){
                packChildHash(packParent(view->rows + i), view->names + view->rows[i].offset), i};
    qsort(view->keys, view->keyCount, sizeof(*view->keys), nativeKeyOrder);
    return 1;
}
static U nativeChildFolder(PackView *view, PackChanges *changes, U parent, const WCHAR *name) {
    WCHAR folded[300];
    char exact[1200], utf8[1200], original[1200];
    if (wcslen(name) >= len(folded) ||
        !WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, name, -1, exact, len(exact), NULL, NULL)) return UINT32_MAX;
    const PackChange *edit = packFolderNamed(changes, parent, exact);
    if (edit) return edit->id;
    U dense = packIndexForId(view, parent);
    findFold(name, folded, len(folded));
    if (dense >= view->header->count ||
        !WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, folded, -1, utf8, len(utf8), NULL, NULL)) return UINT32_MAX;
    int hashed = view->keys || nativeKeys(view);
    U hash = packChildHash(dense, utf8), lo = 0, hi = view->keyCount;
    while (lo < hi) {
        U mid = lo + (hi - lo) / 2;
        if (view->keys[mid].hash < hash) lo = mid + 1;
        else hi = mid;
    }
    for (U at = hashed ? lo : 1, count = hashed ? view->keyCount : view->header->count; at < count; at++) {
        if (hashed && view->keys[at].hash != hash) break;
        U i = hashed ? view->keys[at].position : at;
        if (!(view->rows[i].flags & PACK_DIR) || packParent(view->rows + i) != dense ||
            strcmp(packName(view, i, original), exact)) continue;
        U id = packIdForIndex(view, i);
        if (!packChangesFind(changes, id)) return id;
    }
    return UINT32_MAX;
}

// Goes down from the root one name at a time and ends at the nearest folder the list holds, which then lists every
// missing branch before exposing it. Shortens the path to that folder.
static U nativeResolveFolder(int drive, WCHAR *path, PackView *view, PackChanges *changes) {
    WCHAR rootBuffer[4];
    const WCHAR *root = findRoot(drive, rootBuffer);
    size_t rootChars = wcslen(root);
    if (_wcsnicmp(path, root, rootChars) ||
        (root[rootChars - 1] != '\\' && path[rootChars] && path[rootChars] != '\\')) {
        SetLastError(ERROR_DIRECTORY);
        return UINT32_MAX;
    }
    if (rootChars == 3 && root[1] == L':') path[0] = root[0];
    U id = 0;
    WCHAR *name = path + rootChars;
    if (*name == '\\') name++;
    while (*name) {
        WCHAR *end = name + wcscspn(name, L"\\"), separator = *end;
        *end = 0;
        U child = nativeChildFolder(view, changes, id, name);
        if (child == UINT32_MAX) {
            if (name > path + rootChars) name--;
            *name = 0;
            break;
        }
        *end = separator;
        id = child;
        name = end + !!separator;
    }
    return id;
}

// Loading the log costs milliseconds and flushing it waits for the disk, so one open update takes many folders.
static int nativeUpdateOpen(NativeUpdate *update, int drive, PackView *view) {
    *update = (NativeUpdate){.view = view, .drive = drive};
    AcquireSRWLockExclusive(nativeWrites + drive);
    int ok = packOpen(drive, view);
    packClose(nativeMerged + drive);
    if (!ok) SetLastError(ERROR_INVALID_DATA);
    else {
        nativeChildSpans(view);
        ok = packLogBegin(&update->log, drive, view->header);
        update->nextId = view->header->lastId;
        for (U i = 0; ok && i < update->log.old.count; i++)
            update->nextId = max(update->nextId, update->log.old.latest[i]->id + 1);
    }
    if (ok) return 1;
    DWORD error = GetLastError();
    if (update->log.file) packLogEnd(&update->log, 0);
    ReleaseSRWLockExclusive(nativeWrites + drive);
    SetLastError(error);
    return 0;
}

static int nativeUpdateClose(NativeUpdate *update) {
    int ok = packLogEnd(&update->log, 1);
    DWORD error = GetLastError();
    ReleaseSRWLockExclusive(nativeWrites + update->drive);
    SetLastError(error);
    return ok;
}

// Each folder is one transaction. Returns 0 only when the search list itself could not take it.
static int nativeRelist(NativeUpdate *update, const WCHAR *path, int mode) {
    WCHAR *target = _wcsdup(path);
    if (!target) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return 0; }
    size_t requested = wcslen(target);
    U branches = nativeBranches[update->drive].count;
    update->unread = 0;
    U id = nativeResolveFolder(update->drive, target, update->view, &update->log.old);
    // A deep target under an unresolved path is covered by walking that new branch only.
    update->wanted = requested != wcslen(target) ? path : NULL;
    if (update->wanted) mode &= ~NATIVE_RELIST_DEEP;
    int ok = 1;
    if (id == UINT32_MAX) update->unread = 1;
    else ok = nativeReadChanges(update, id, target, mode) && packLogCommit(&update->log);
    if (!ok) {
        DWORD error = GetLastError();
        packLogDrop(&update->log);
        nativeBranchesKeep(nativeBranches + update->drive, branches);
        SetLastError(error);
    }
    free(target);
    return !ok ? 0 : update->unread ? NATIVE_UPDATED_UNREADABLE : NATIVE_UPDATED;
}

static int nativeUpdateFolder(int drive, const WCHAR *path, int mode, PackView *view) {
    NativeUpdate update;
    if (!nativeUpdateOpen(&update, drive, view)) return 0;
    int result = nativeRelist(&update, path, mode);
    DWORD error = GetLastError();
    if (!nativeUpdateClose(&update) && result) return 0;
    SetLastError(error);
    return result;
}

typedef struct {
    WCHAR *path;
    U hash;
    int mode;
} NativeNotice;

typedef struct {
    NativeNotice *targets;
    size_t pathBytes;
    double retryAt;
    LONG retryGeneration;
    int count, capacity, capped, preferOld;
} NativeNotices;

static void nativeClearNotices(NativeNotices *list) {
    while (list->count) free(list->targets[--list->count].path);
    free(list->targets);
    *list = (NativeNotices){0};
}

static int nativeNotifyPush(NativeNotices *list, const WCHAR *path, int mode) {
    enum { NOTICE_LIMIT = 4096, NOTICE_PATH_BYTES = 2 * 1024 * 1024 };
    U hash = 2166136261u;
    for (const WCHAR *c = path; *c; c++) hash = (hash ^ *c) * 16777619u;
    int at = list->count;
    while (at && (list->targets[at - 1].hash != hash || wcscmp(list->targets[at - 1].path, path))) at--;
    NativeNotice target;
    if (at) {
        target = list->targets[--at];
        target.mode |= mode;
    } else {
        if (list->count == list->capacity && list->capacity < NOTICE_LIMIT) {
            int capacity = max(256, list->capacity * 2);
            NativeNotice *targets = realloc(list->targets, capacity * sizeof(*targets));
            if (!targets) return 0;
            list->targets = targets;
            list->capacity = capacity;
        }
        target = (NativeNotice){_wcsdup(path), hash, mode};
        if (!target.path) return 0;
        size_t bytes = (wcslen(path) + 1) * sizeof(WCHAR);
        while (list->count == list->capacity || list->pathBytes + bytes > NOTICE_PATH_BYTES) {
            list->capped = 1;
            list->pathBytes -= (wcslen(list->targets[0].path) + 1) * sizeof(WCHAR);
            free(list->targets[0].path);
            memmove(list->targets, list->targets + 1, --list->count * sizeof(*list->targets));
        }
        list->pathBytes += bytes;
        at = list->count++;
    }
    memmove(list->targets + at, list->targets + at + 1, (list->count - at - 1) * sizeof(*list->targets));
    list->targets[list->count - 1] = target;
    return 1;
}

static void nativeDropCovered(NativeNotices *list, const WCHAR *folder, int mode) {
    int kept = 0;
    for (int i = 0; i < list->count; i++) {
        NativeNotice target = list->targets[i];
        if (!(target.mode & ~mode) && nativeCovers(folder, target.path)) {
            list->pathBytes -= (wcslen(target.path) + 1) * sizeof(WCHAR);
            free(target.path);
        } else list->targets[kept++] = target;
    }
    list->count = kept;
}

#include "findjournal.h"

#ifdef NATIVE_NOTIFY_ALIASES
static int nativeNotifyAliasParent(void *context, const WCHAR *path) {
    return nativeNotifyPush(context, path, NATIVE_RELIST_EXACT_FILES);
}
#endif

static int nativeQueueNotifications(int drive, const BYTE *packet, DWORD bytes, NativeNotices *list, int *unread) {
    WCHAR rootBuffer[4], path[CAP], native[CAP + 16];
    const WCHAR *root = findRoot(drive, rootBuffer);
    int rootChars = (int)wcslen(root);
    int prefix = rootChars + (root[rootChars - 1] != '\\');
    int complete = 1;
    list->capped = 0;
    wcscpy(path, root);
    path[prefix - 1] = '\\';
    for (DWORD offset = 0; offset < bytes;) {
        const DWORD header = offsetof(FILE_NOTIFY_INFORMATION, FileName);
        if (bytes - offset < header) { complete = 0; break; }
        const FILE_NOTIFY_INFORMATION *event = (const void *)(packet + offset);
        DWORD n = event->FileNameLength / sizeof(WCHAR), next = event->NextEntryOffset;
        if (!n || event->FileNameLength % sizeof(WCHAR) ||
            event->FileNameLength > bytes - offset - header ||
            (next && (next % sizeof(DWORD) || next < header + event->FileNameLength || next > bytes - offset))) {
            complete = 0;
            break;
        }
        if (n + prefix >= CAP) {
            if (unread) *unread = 1;
            if (!next) break;
            offset += next;
            continue;
        }
        path[prefix - 1] = '\\';
        wmemcpy(path + prefix, event->FileName, n);
        path[prefix + n] = 0;
        size_t scopeChars = wcslen(findTestNativeScope);
        if (scopeChars && ((size_t)(prefix + n) < scopeChars || _wcsnicmp(path, findTestNativeScope, scopeChars) ||
            (path[scopeChars] && path[scopeChars] != '\\'))) {
            if (!next) break;
            offset += next;
            continue;
        }
        if (findStoragePath(path)) {
            if (!next) break;
            offset += next;
            continue;
        }
        WCHAR *leaf = wcsrchr(path + prefix, '\\');
        if (!leaf) leaf = path + rootChars;
        WCHAR separator = *leaf;
        *leaf = 0;
        int added = nativeNotifyPush(list, path, 0);
        *leaf = separator;
        int deep = event->Action == FILE_ACTION_ADDED || event->Action == FILE_ACTION_RENAMED_NEW_NAME;
        if (added && (deep || event->Action == FILE_ACTION_MODIFIED) &&
            nativePath(path, native, len(native))) {
            DWORD attrs = GetFileAttributesW(native);
            if (attrs != INVALID_FILE_ATTRIBUTES &&
                (attrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) == FILE_ATTRIBUTE_DIRECTORY)
                added = nativeNotifyPush(list, path, deep ? NATIVE_RELIST_DEEP : 0);
#ifdef NATIVE_NOTIFY_ALIASES
            if (event->Action == FILE_ACTION_MODIFIED && attrs != INVALID_FILE_ATTRIBUTES &&
                !(attrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) {
                int result = nativeNotifyAliases(path, nativeNotifyAliasParent, list);
                if (!result) complete = 0;
                if (result == NATIVE_UPDATED_UNREADABLE && unread) *unread = 1;
            }
#endif
        }
        if (!added) { complete = 0; break; }
        if (!next) break;
        offset += next;
    }
    if (list->capped && driven) fprintf(stderr, "search %c notification batch exceeded the directory limit; applying the newest directories first\n", 'A' + drive);
    return complete && !list->capped;
}

static int nativeRelistSlice(NativeUpdate *update, const WCHAR *path, int mode) {
    WCHAR native[CAP + 16];
    DWORD attrs = nativePath(path, native, len(native)) ? GetFileAttributesW(native) : INVALID_FILE_ATTRIBUTES;
    if (attrs == INVALID_FILE_ATTRIBUTES || !(attrs & FILE_ATTRIBUTE_DIRECTORY)) return NATIVE_UPDATED;
    update->deadline = now() + nativeSlice;
    return nativeRelist(update, path, mode);
}

// Reads some of the new folders that are still waiting. They leave half of the log free for changes made meanwhile.
static int nativeApplyBranches(int drive, PackView *view, int *changed, int *unread) {
    NativeBranches *list = nativeBranches + drive;
    LONG generation = InterlockedCompareExchange(nativeSwapped + drive, 0, 0);
    if (!list->count || (list->retryAt && list->retryGeneration == generation && now() < list->retryAt)) return 1;
    list->retryAt = 0;
    NativeUpdate update;
    if (!nativeUpdateOpen(&update, drive, view)) {
        nativeBranchesClear(list);
        return 0;
    }
    int complete = 1, full = 0;
    double deadline = now() + 100;
    do {
        full = update.log.bytes > PACK_LOG_LIMIT / 2;
        if (full) break;
        NativeBranch branch = list->items[--list->count];
        int result = nativeRelistSlice(&update, branch.path, branch.mode);
        DWORD error = GetLastError();
        full = !result && error == ERROR_BUFFER_OVERFLOW;
        if (full) {
            list->items[list->count++] = branch; // Its place is still there.
            break;
        }
        if (changed) *changed = 1;
        if (result == NATIVE_UPDATED_UNREADABLE && unread) *unread = 1;
        if (!result) {
            if (error == ERROR_FILE_TOO_LARGE) InterlockedOr(&findRecheck, 1u << drive);
            complete = 0;
        }
        free(branch.path);
    } while (list->count && !findClosing && now() < deadline);
    if (full) {
        list->retryAt = now() + 1000;
        list->retryGeneration = generation;
        InterlockedOr(&nativeMergeMask, 1u << drive);
    } else if (!list->count) nativeBranchesClear(list);
    return nativeUpdateClose(&update) && complete;
}

static int nativeApplyNotifications(int drive, NativeNotices *list, PackView *view, int *changed, int *unread) {
    int complete = 1;
    double start = now();
    LONG generation = InterlockedCompareExchange(nativeSwapped + drive, 0, 0);
    if (!list->count || (list->retryAt && list->retryGeneration == generation && start < list->retryAt)) return 1;
    list->retryAt = 0;
    NativeUpdate update;
    int open = nativeUpdateOpen(&update, drive, view);
    if (!open) {
        if (driven) fprintf(stderr, "search %c could not open its list for changes (%lu)\n", 'A' + drive, GetLastError());
        nativeClearNotices(list);
        return 0;
    }
    double deadline = start + 100;
    for (int first = 1; list->count && !findClosing && (first || now() < deadline); first = 0) {
        // The newest folder goes first. Every other one is the oldest, so none waits for ever.
        int remaining = --list->count;
        int at = list->preferOld ? 0 : remaining;
        list->preferOld = !list->preferOld;
        NativeNotice target = list->targets[at];
        memmove(list->targets + at, list->targets + at + 1, (remaining - at) * sizeof(*list->targets));
        size_t pathBytes = (wcslen(target.path) + 1) * sizeof(WCHAR);
        list->pathBytes -= pathBytes;
        if (changed) *changed = 1;
        int result = nativeRelistSlice(&update, target.path, target.mode);
        if (result == NATIVE_UPDATED_UNREADABLE && unread) *unread = 1;
        if (result == NATIVE_UPDATED && (target.mode & NATIVE_RELIST_DEEP)) nativeDropCovered(list, target.path, target.mode);
        if (!result) {
            DWORD error = GetLastError();
            if (error == ERROR_BUFFER_OVERFLOW) {
                // Keep the folder first in line while a merge makes room for its transaction.
                list->targets[list->count++] = target;
                list->pathBytes += pathBytes;
                list->retryAt = now() + 1000;
                list->retryGeneration = generation;
                list->preferOld = 0;
                InterlockedOr(&nativeMergeMask, 1u << drive);
                break;
            }
            if (error == ERROR_FILE_TOO_LARGE) InterlockedOr(&findRecheck, 1u << drive);
            complete = 0;
            if (driven) fprintf(stderr, "search %c notification relist failed (%lu)\n", 'A' + drive, error);
        }
        free(target.path);
    }
    return nativeUpdateClose(&update) && complete;
}

#ifdef LUMA_TEST
static int nativeNotifyFolders(int drive, const BYTE *packet, DWORD bytes, PackView *view, int *changed, int *unread) {
    NativeNotices notices = {0};
    int complete = nativeQueueNotifications(drive, packet, bytes, &notices, unread);
    while (notices.count && !findClosing && !notices.retryAt)
        if (!nativeApplyNotifications(drive, &notices, view, changed, unread)) complete = 0;
    while (nativeBranches[drive].count && !findClosing)
        if (!nativeApplyBranches(drive, view, changed, unread)) complete = 0;
    nativeClearNotices(&notices);
    return complete && !findClosing;
}
#endif

static int nativeRestoreCursor(int drive, PackView *view, NativeReplay *replay) {
    PackChanges changes = {0};
    int ok = packOpen(drive, view) &&
             packLogLoad(drive, view->header, &changes);
    nativeReplayClear(replay);
    if (ok) {
        replay->journal = changes.journal ? changes.journal : view->header->journal;
        replay->cursor = changes.journal ? changes.cursor : view->header->cursor;
    }
    packChangesClose(&changes);
    return ok;
}

// Returns 1 while changes remain, 0 when the list is current and -1 when only a new listing can help.
static int nativeReplayApply(int drive, FindVolume *volume, PackView *view, NativeReplay *replay, Q end) {
    if (replay->at == replay->count) {
        // The place in the journal is saved only after every new folder of this batch was read.
        if (nativeBranches[drive].count) {
            if (nativeBranches[drive].retryAt > now()) Sleep(40);
            int unread = 0, ok = nativeApplyBranches(drive, view, NULL, &unread);
            replay->unread |= unread;
            return ok ? 1 : -1;
        }
        if (!replay->changed) {
            replay->cursor = replay->next;
            return replay->cursor < end;
        }
    }
    NativeUpdate update;
    int open = nativeUpdateOpen(&update, drive, view), ok = open;
    double deadline = now() + 100;
    for (int first = 1; ok && replay->at < replay->count && !findClosing && (first || now() < deadline); first = 0, replay->at++) {
        if (update.log.bytes > PACK_LOG_LIMIT / 2) { // Recovery leaves room for what changes meanwhile.
            SetLastError(ERROR_BUFFER_OVERFLOW);
            ok = 0;
            break;
        }
        NativeJournalTarget target = replay->targets[replay->at];
        if (target.flags & JOURNAL_ALIAS) {
            ok = nativeJournalAliases(volume, drive, target, replay);
            if (!ok) break;
            continue;
        }
        WCHAR path[CAP];
        int found = nativeJournalPath(volume, drive, target.ref, path);
        if (found < 0) replay->unread = 1;
        if (found <= 0 || findStoragePath(path)) continue;
        if (*findTestNativeScope && !findWithin(path, findTestNativeScope)) continue;
        if (!(target.flags & ~NATIVE_RELIST_DEEP) && nativeCovers(replay->covered, path)) continue;
        update.deadline = now() + nativeSlice;
        int result = nativeRelist(&update, path, target.flags);
        ok = result != 0;
        if (!ok) break;
        if (result == NATIVE_UPDATED && (target.flags & NATIVE_RELIST_DEEP)) wcscpy(replay->covered, path);
        replay->changed = 1;
        if (result == NATIVE_UPDATED_UNREADABLE) replay->unread = 1;
    }
    int finished = ok && !findClosing && replay->at == replay->count && !nativeBranches[drive].count;
    if (finished && replay->changed)
        ok = packLogPut(&update.log, PACK_LOG_CURSOR, (U)replay->next, (U)(replay->next >> 32), replay->journal, 0, NULL);
    DWORD error = ok ? ERROR_SUCCESS : GetLastError();
    if (open && !nativeUpdateClose(&update) && ok) {
        ok = 0;
        error = GetLastError();
    }
    if (findClosing) return 0;
    if (!ok && error == ERROR_BUFFER_OVERFLOW) {
        InterlockedOr(&nativeMergeMask, 1u << drive);
        Sleep(40);
        return 1;
    }
    if (!ok) {
        if (driven) fprintf(stderr, "search %c journal replay failed (%lu)\n", 'A' + drive, error);
        return -1;
    }
    if (!finished) return 1;
    replay->changed = 0;
    replay->cursor = replay->next;
    return replay->cursor < end;
}

static int nativeReplaySlice(int drive, FindVolume *volume, PackView *view, NativeReplay *replay) {
    USN_JOURNAL_DATA_V0 head;
    if (!findJournalHead(volume, &head) || replay->journal != head.UsnJournalID) {
        if (driven) fprintf(stderr, "search %c journal replaced or unavailable (%lu)\n", 'A' + drive, GetLastError());
        return -1;
    }
    int read = replay->next > replay->cursor; // A batch stays open until its new folders are read and its place is saved.
    if (!read && replay->cursor == (Q)head.NextUsn) return 0;
    if (!read && !nativeJournalBatch(volume, replay, &head)) {
        if (driven) fprintf(stderr, "search %c journal batch failed (%lu) at %llu, head %llu, first %llu\n",
                            'A' + drive, GetLastError(), replay->cursor, (Q)head.NextUsn, (Q)head.FirstUsn);
        return -1;
    }
    return nativeReplayApply(drive, volume, view, replay, head.NextUsn);
}

static int nativeReadyState(int drive, const PackView *view, const NativeReplay *replay) {
    U unread = view->header ? view->header->coverage & 0x7fffffffu : 0;
    InterlockedExchange(findUnread + drive, unread + (replay->unread && !unread));
    return unread || replay->unread || (view->header && (view->header->coverage & 0x80000000u)) ? FIND_PARTIAL : FIND_READY;
}

typedef struct {
    int drive;
    USN_JOURNAL_DATA_V0 boundary;
    int journal;
} NativeListing;

static DWORD WINAPI nativeList(void *arg) {
    NativeListing *listing = arg;
    DWORD result = nativeBuildDrive(listing->drive, listing->journal ? &listing->boundary : NULL, 1);
    InterlockedExchange(nativeListing + listing->drive, 0);
    return result;
}

static HANDLE nativeStartListing(int drive, FindVolume *volume, NativeListing *listing, int saved) {
    *listing = (NativeListing){.drive = drive};
    listing->journal = findJournalHead(volume, &listing->boundary);
    InterlockedExchange(nativeListing + drive, 1);
    findStatus(drive, saved ? FIND_SAVED : FIND_BUILDING);
    HANDLE worker = CreateThread(NULL, 0, nativeList, listing, 0, NULL);
    if (!worker) InterlockedExchange(nativeListing + drive, 0);
    return worker;
}

static int nativeRebuild(int drive, FindVolume *volume, PackView *view, NativeReplay *replay, int saved) {
    USN_JOURNAL_DATA_V0 boundary;
    int journal = findJournalHead(volume, &boundary);
    if (driven) fprintf(stderr, "search %c rebuild: saved %d, journal %d\n", 'A' + drive, saved, journal);
    packClose(view);
    findStatus(drive, saved ? FIND_SAVED : FIND_BUILDING);
    if (nativeBuildDrive(drive, journal ? &boundary : NULL, 1) || !nativeRestoreCursor(drive, view, replay))
        return 0;
    InterlockedExchange(findSearchable + drive, 1);
    InterlockedExchange(findUncertain + drive, !replay->journal);
    return 1;
}

static unsigned nativeRetryDelay(unsigned delay) {
    return min(60000u, max(2000u, delay * 2));
}

static DWORD WINAPI findNativePacker(void *unused) {
    while (!findClosing) {
        DWORD work = InterlockedExchange(&nativeMergeMask, 0);
        for (int drive = 0; work && drive < 26 && !findClosing; drive++) {
            if (!(work & (1u << drive))) continue;
            AcquireSRWLockExclusive(&nativeOutputGate);
            int merged = !findClosing && nativeCompact(drive, 0);
            ReleaseSRWLockExclusive(&nativeOutputGate);
            if (merged) {
                InterlockedIncrement(nativeSwapped + drive);
                PostMessageW(app, FIND_CHANGED, 0, 0);
            }
        }
        Sleep(100);
    }
    return 0;
}
typedef struct NativePacket NativePacket;
struct NativePacket {
    NativePacket *next;
    DWORD bytes;
    BYTE body[];
};

static DWORD WINAPI nativeLiveDrive(void *arg) {
    int drive = (int)(intptr_t)arg;
    InterlockedExchange(findSearchable + drive, 0);
    InterlockedExchange(findEntryCount + drive, 0);
    InterlockedExchange(findListedCount + drive, 0);
    FindVolume volume = {0};
    if (!findInitVolume(&volume, drive)) {
        findCloseVolume(&volume);
        findStatus(drive, FIND_ERROR);
        return 1;
    }
    PackView view = {0};
    NativeReplay replay = {0};
    int saved = nativeRestoreCursor(drive, &view, &replay) && view.header->volume == volume.volume;
    if (view.header) packLogRetire(drive, view.header);
    InterlockedExchange(packBad + drive, 0);
    if (!saved && !view.header && legacyImport(drive, volume.volume))
        saved = nativeRestoreCursor(drive, &view, &replay) && view.header->volume == volume.volume;
    if (saved) {
        InterlockedExchange(findSearchable + drive, 1);
        InterlockedExchange(findEntryCount + drive, view.header->count);
        InterlockedExchange(findListedCount + drive, view.header->count - 1);
    }
    int scoped = !!*findTestNativeScope;
    int ok = saved || nativeRebuild(drive, &volume, &view, &replay, 0);
    int recovering = ok && !scoped && (saved || replay.journal);
    findStatus(drive, ok ? recovering ? FIND_SAVED : nativeReadyState(drive, &view, &replay) : FIND_ERROR);
    NativeListing listing;
    HANDLE build = NULL;
    NativePacket *pending = NULL, **pendingEnd = &pending;
    NativeNotices notices = {0};
    size_t pendingBytes = 0;
    int pendingLost = 0;
    if (recovering && !replay.journal) {
        build = nativeStartListing(drive, &volume, &listing, 1);
        ok = build != NULL;
        recovering = 0;
    }
    double nextJournal = now() + 30000;
    double deviceCheck = 0, nextNotice = 0, retryListing = 0;
    unsigned retryDelay = 0;
    int dirty = 0;
    LONG generation = nativeSwapped[drive];
    while (ok && !findClosing && (GetLogicalDrives() & (1u << drive))) {
        if (build && WaitForSingleObject(build, 0) == WAIT_OBJECT_0) {
            DWORD result;
            int built = GetExitCodeThread(build, &result) && !result;
            CloseHandle(build);
            build = NULL;
            packClose(&view);
            ok = !findClosing && nativeRestoreCursor(drive, &view, &replay);
            if (!ok) break;
            if (built) {
                retryListing = 0;
                retryDelay = 0;
            } else {
                retryDelay = nativeRetryDelay(retryDelay);
                retryListing = now() + retryDelay;
                findStatus(drive, FIND_RETRYING);
            }
            recovering = built && replay.journal;
            while (pending) {
                NativePacket *packet = pending;
                pending = packet->next;
                if (built && !nativeQueueNotifications(drive, packet->body, packet->bytes, &notices, &replay.unread))
                    pendingLost = 1;
                free(packet);
            }
            pendingEnd = &pending;
            pendingBytes = 0;
            int again = built && !recovering && pendingLost;
            pendingLost = 0;
            if (again) {
                build = nativeStartListing(drive, &volume, &listing, 1);
                if (!build) { ok = 0; break; }
            } else if (built && !recovering) {
                InterlockedExchange(findRepair + drive, 0);
                InterlockedExchange(findUncertain + drive, 1);
                findStatus(drive, nativeReadyState(drive, &view, &replay));
            }
        }
        if (!build && retryListing && now() >= retryListing) {
            pendingLost = 0;
            build = nativeStartListing(drive, &volume, &listing, 1);
            if (!build) { ok = 0; break; }
        }
        LONG swapped = nativeSwapped[drive];
        if (generation != swapped) {
            generation = swapped;
            packClose(&view);
        }
        if (now() >= deviceCheck) {
            WCHAR root[4], mount[CAP];
            DWORD serial = 0;
            if (!GetVolumePathNameW(findRoot(drive, root), mount, len(mount)) ||
                !GetVolumeInformationW(mount, NULL, 0, &serial, NULL, NULL, NULL, 0) || serial != volume.volume)
                break;
            deviceCheck = now() + 2000;
        }
        int changed = 0, lost = 0;
        if (WaitForSingleObject(volume.watch.hEvent, recovering || (notices.count && !notices.retryAt) ||
                                (nativeBranches[drive].count && !nativeBranches[drive].retryAt) ? 0 : 100) == WAIT_OBJECT_0) {
            DWORD bytes = 0;
            BOOL completed = GetOverlappedResult(volume.handle, &volume.watch, &bytes, FALSE);
            BYTE *copy = completed && bytes && bytes <= FIND_WATCH_BYTES ? malloc(bytes) : NULL;
            if (copy) memcpy(copy, volume.buffer, bytes);
            ok = findArm(&volume);
            lost = !copy || (ok && !nativeQueueNotifications(drive, copy, bytes, &notices, &replay.unread));
            if (build) {
                // The new listing may have passed these folders already. Keep the newest changes to apply to it at once,
                // instead of after everything the journal holds since it began.
                NativePacket *packet = copy ? malloc(sizeof(*packet) + bytes) : NULL;
                if (packet) {
                    packet->next = NULL;
                    packet->bytes = bytes;
                    memcpy(packet->body, copy, bytes);
                    *pendingEnd = packet;
                    pendingEnd = &packet->next;
                    pendingBytes += sizeof(*packet) + bytes;
                } else pendingLost = 1;
                while (pendingBytes > FIND_WATCH_BYTES + sizeof(*packet)) {
                    packet = pending;
                    pending = packet->next;
                    if (!pending) pendingEnd = &pending;
                    pendingBytes -= sizeof(*packet) + packet->bytes;
                    free(packet);
                    pendingLost = 1;
                }
            }
            free(copy);
        }
        if (!ok) break;
        if (notices.count) {
            double started = now();
            if (!nativeApplyNotifications(drive, &notices, &view, &changed, &replay.unread)) lost = 1;
            if (driven && now() - started > 250)
                fprintf(stderr, "search %c notification slice took %.0f ms\n", 'A' + drive, now() - started);
        }
        if (!nativeApplyBranches(drive, &view, &changed, &replay.unread)) lost = 1;
        LONG recheck = InterlockedAnd(&findRecheck, ~(1u << drive));
        if (InterlockedExchange(packBad + drive, 0)) recheck |= 1u << drive;
        if (lost || (recheck & (1u << drive))) {
            if (driven) fprintf(stderr, "search %c notification recovery: lost %d, recheck %d\n", 'A' + drive, lost, !!(recheck & (1u << drive)));
            if (!InterlockedExchange(findRepair + drive, 1))
                PostMessageW(app, FIND_CHANGED, 1, 0);
            if (scoped) {
                WCHAR scope[CAP];
                if (towupper(findTestNativeScope[0]) == 'A' + drive) {
                    wcscpy(scope, findTestNativeScope);
                    ok = nativeUpdateFolder(drive, scope, 1, &view);
                }
                if (ok) InterlockedExchange(findRepair + drive, 0);
                changed = 1;
            } else if (!build && !retryListing) {
                if (replay.journal && !(recheck & (1u << drive))) recovering = 1;
                else {
                    build = nativeStartListing(drive, &volume, &listing, 1);
                    ok = build != NULL;
                    recovering = 0;
                }
            }
        }
        if (ok && !build && !retryListing && !scoped && replay.journal && (recovering || now() >= nextJournal)) {
            double started = now();
            int more = nativeReplaySlice(drive, &volume, &view, &replay);
            if (driven && now() - started > 250)
                fprintf(stderr, "search %c journal slice took %.0f ms\n", 'A' + drive, now() - started);
            if (more < 0) {
                InterlockedExchange(findRepair + drive, 1);
                build = nativeStartListing(drive, &volume, &listing, 1);
                ok = build != NULL;
                more = 0;
            }
            recovering = more > 0;
            if (ok && !build && !recovering) {
                nextJournal = now() + 30000;
                InterlockedExchange(findRepair + drive, 0);
                findStatus(drive, nativeReadyState(drive, &view, &replay));
            }
            changed = 1;
        }
        dirty |= changed;
        if (ok && dirty && now() >= nextNotice) {
            dirty = 0;
            nextNotice = now() + 100;
            if (!build && !recovering && replay.unread && findState[drive] == FIND_READY)
                findStatus(drive, nativeReadyState(drive, &view, &replay));
            else PostMessageW(app, FIND_CHANGED, 0, 0);
            WCHAR path[660];
            WIN32_FILE_ATTRIBUTE_DATA log;
            if (view.header) {
                packLogPath(drive, path, len(path), view.header);
                if (GetFileAttributesExW(path, GetFileExInfoStandard, &log) && log.nFileSizeLow >= PACK_LOG_MERGE)
                    InterlockedOr(&nativeMergeMask, 1u << drive);
            }
        }
    }
    InterlockedExchange(findSearchable + drive, 0);
    if (build) {
        WaitForSingleObject(build, INFINITE);
        CloseHandle(build);
    }
    while (pending) {
        NativePacket *next = pending->next;
        free(pending);
        pending = next;
    }
    nativeClearNotices(&notices);
    nativeBranchesClear(nativeBranches + drive);
    nativeReplayClear(&replay);
    if (!ok) findStatus(drive, FIND_ERROR);
    packClose(&view);
    findCloseVolume(&volume);
    return !ok;
}

static int nativeMaintainOwned(void) {
    nativeDiscardStages();
    HANDLE compactor = CreateThread(NULL, 0, findNativePacker, NULL, 0, NULL);
    if (compactor) SetThreadPriority(compactor, THREAD_PRIORITY_BELOW_NORMAL);
    HANDLE lanes[26] = {0};
    double retry[26] = {0};
    unsigned delay[26] = {0};
    double migration = 0;
    while (!findClosing) {
        DWORD connected = GetLogicalDrives();
        for (int drive = 0; drive < 26 && !findClosing; drive++) {
            WCHAR root[] = {'A' + drive, ':', '\\', 0};
            LONG bit = 1u << drive;
            int fixed = (connected & bit) && GetDriveTypeW(root) == DRIVE_FIXED;
            if (lanes[drive] && WaitForSingleObject(lanes[drive], 0) == WAIT_OBJECT_0) {
                DWORD result;
                int failed = !GetExitCodeThread(lanes[drive], &result) || result;
                CloseHandle(lanes[drive]);
                lanes[drive] = NULL;
                delay[drive] = failed ? nativeRetryDelay(delay[drive]) : 2000;
                retry[drive] = now() + delay[drive];
                if (fixed) findStatus(drive, FIND_ERROR);
            }
            if (!fixed) {
                InterlockedExchange(findSearchable + drive, 0);
                if (InterlockedAnd(&findMask, ~bit) & bit) findStatus(drive, FIND_NONE);
                continue;
            }
            if (!lanes[drive] && now() >= retry[drive]) {
                InterlockedOr(&findMask, bit);
                findStatus(drive, FIND_QUEUED);
                lanes[drive] = CreateThread(NULL, 0, nativeLiveDrive, (void *)(intptr_t)drive, 0, NULL);
                if (!lanes[drive]) {
                    findStatus(drive, FIND_ERROR);
                    retry[drive] = now() + 2000;
                }
            }
        }
        if (now() >= migration) {
            legacyRetire();
            migration = now() + 5000;
        }
        Sleep(200);
    }
    HANDLE running[27];
    int count = 0;
    for (int i = 0; i < len(lanes); i++)
        if (lanes[i]) {
            CancelSynchronousIo(lanes[i]);
            running[count++] = lanes[i];
        }
    if (compactor) {
        CancelSynchronousIo(compactor);
        running[count++] = compactor;
    }
    int stopped = !count || WaitForMultipleObjects(count, running, TRUE, 2000) == WAIT_OBJECT_0;
    for (int i = 0; i < count; i++) CloseHandle(running[i]);
    return stopped;
}

static void nativeObserve(int drive, PackView *view, WIN32_FILE_ATTRIBUTE_DATA *previousLog, int attached) {
    BY_HANDLE_FILE_INFORMATION previous = view->key;
    int had = view->header != NULL;
    if (!attached) packClose(view);
    int saved = attached && packOpen(drive, view);
    int replaced = saved != had || (saved && !packSameFile(&previous, &view->key));
    WIN32_FILE_ATTRIBUTE_DATA log = {0};
    if (saved) {
        WCHAR path[660];
        packLogPath(drive, path, len(path), view->header);
        GetFileAttributesExW(path, GetFileExInfoStandard, &log);
    }
    InterlockedExchange(findSearchable + drive, saved);
    if (replaced) {
        InterlockedExchange(findEntryCount + drive, saved ? view->header->count : 0);
        InterlockedExchange(findListedCount + drive, saved ? view->header->count - 1 : 0);
        InterlockedExchange(findUnread + drive, saved ? view->header->coverage & 0x7fffffffu : 0);
    }
    int state = attached ? FIND_OBSERVING : FIND_NONE;
    if (findState[drive] != state) findStatus(drive, state);
    else if (replaced || memcmp(&log, previousLog, sizeof(log))) PostMessageW(app, FIND_CHANGED, 0, 0);
    *previousLog = log;
}

static DWORD WINAPI findNativeMaintain(void *unused) {
    PackView observed[26] = {0};
    WIN32_FILE_ATTRIBUTE_DATA logs[26] = {0};
    HANDLE lease = INVALID_HANDLE_VALUE;
    while (!findClosing && (lease = nativeWriterLease()) == INVALID_HANDLE_VALUE) {
        InterlockedExchange(&packObserving, 1);
        DWORD connected = GetLogicalDrives();
        for (int drive = 0; drive < 26 && !findClosing; drive++) {
            WCHAR root[] = {'A' + drive, ':', '\\', 0};
            LONG bit = 1u << drive;
            int fixed = (connected & bit) && GetDriveTypeW(root) == DRIVE_FIXED;
            if (fixed) InterlockedOr(&findMask, bit);
            else InterlockedAnd(&findMask, ~bit);
            nativeObserve(drive, observed + drive, logs + drive, fixed);
        }
        for (int i = 0; i < 10 && !findClosing; i++) Sleep(50);
    }
    for (int drive = 0; drive < 26; drive++) packClose(observed + drive);
    InterlockedExchange(&packObserving, 0);
    // A blocked device may outlive the shutdown wait. Keep its lease until Windows exits.
    if (lease != INVALID_HANDLE_VALUE && nativeMaintainOwned()) CloseHandle(lease);
    return 0;
}
