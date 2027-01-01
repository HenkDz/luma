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
    int active, failed, drive;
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
                   (BYTE)((dir ? PACK_DIR : 0) | (differs ? PACK_ORIGINAL : 0) | (familyOf(ext) << PACK_FAMILY_SHIFT))};
    if (!packPut(p->rows, &row, sizeof(row)) || !packPut(p->names, text, foldBytes) ||
        (differs && !packPut(p->names, original, nameBytes)))
        return 0;
    p->offset += foldBytes + nameBytes;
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
    while (!unread) {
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
                    if (CompareStringOrdinal(child, -1, findHome, -1, TRUE) != CSTR_EQUAL) {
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
            fprintf(stdout, "entries,%c,%u,%.0f\n", 'A' + p->drive, p->count, at - p->start);
            fflush(stdout);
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
        while (!p->pending && p->active && !p->failed)
            SleepConditionVariableSRW(&p->waiting, &p->gate, INFINITE, 0);
        NativeFolder *folder = p->failed ? NULL : p->pending;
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
        size_t bytes = (size_t)min(expected - done, sizeof(buffer));
        if (fread(buffer, 1, bytes, part) != bytes || !packPut(output, buffer, bytes)) return 0;
        done += bytes;
    }
    return 1;
}

static int nativeSealPack(NativePack *p, DWORD volume) {
    PackHeader h = {.magic = PACK_MAGIC, .count = p->count, .lastId = p->count, .volume = volume};
    h.names = packRowsAt(h.lastId) + (Q)h.count * sizeof(PackRow);
    h.bytes = h.names + p->offset + 32;
    WCHAR stage[660], target[660];
    packPath(p->drive, stage, len(stage), L".native-pending");
    packPath(p->drive, target, len(target), L".packed");
    if (h.bytes > UINT32_MAX || GetFileAttributesW(target) != INVALID_FILE_ATTRIBUTES)
        return 0;
    HANDLE file = CreateFileW(stage, GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return 0;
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
    ok = ok && nativeCopyPart(p->rows, output, (Q)h.count * sizeof(PackRow)) &&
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
        ok = packValidate(&checked, (PackHeader *)view, h.bytes) && FlushViewOfFile(view, 0) && FlushFileBuffers(file);
    }
    if (view) UnmapViewOfFile(view);
    if (map) CloseHandle(map);
    if (fclose(output)) ok = 0;
    ok = ok && MoveFileExW(stage, target, MOVEFILE_WRITE_THROUGH);
    if (!ok) DeleteFileW(stage);
    if (ok) {
        printf("packed,%c,%u,%u,%u,%llu,%.1f\n", 'A' + p->drive, p->count, p->unread, p->skipped, h.bytes, now() - p->start);
        fflush(stdout);
    }
    return ok;
}

static DWORD WINAPI nativeIndexDrive(void *arg) {
    int drive = (int)(intptr_t)arg;
    WCHAR root[4], mount[CAP];
    const WCHAR *path = findRoot(drive, root);
    DWORD serial = 0;
    if (!GetVolumePathNameW(path, mount, len(mount)) ||
        !GetVolumeInformationW(mount, NULL, 0, &serial, NULL, NULL, NULL, 0)) return 1;
    NativePack p = {.drive = drive, .start = now()};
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
    ok = ok && count && !p.failed && !p.pending && nativeSealPack(&p, serial);
    while (p.pending) {
        NativeFolder *next = p.pending->next;
        free(p.pending);
        p.pending = next;
    }
    if (p.rows) fclose(p.rows);
    if (p.names) fclose(p.names);
    return !ok;
}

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
            .flags = (BYTE)((dir ? PACK_DIR : 0) | (strcmp(name, folded) ? PACK_ORIGINAL : 0) |
                            (familyOf(ext) << PACK_FAMILY_SHIFT))};
        if (!dir && *ext) parent |= packExtCode(ext, strlen(ext)) << PACK_PARENT_BITS;
    } else {
        U pos = packIndexForId(view, id);
        row = view->rows[pos];
        folded = view->names + row.offset;
        name = packName(view, pos);
        parent |= row.parent & ~PACK_PARENT_MASK;
    }
    size_t foldBytes = strlen(folded) + 1, nameBytes = row.flags & PACK_ORIGINAL ? strlen(name) + 1 : 0;
    row.parent = id ? parent : UINT32_MAX;
    row.offset = *offset;
    if ((Q)*offset + foldBytes + nameBytes > UINT32_MAX ||
        !packPut(out->rows, &row, sizeof(row)) || !packPut(out->names, folded, foldBytes) ||
        (nameBytes && !packPut(out->names, name, nameBytes))) return 0;
    *offset += (U)(foldBytes + nameBytes);
    return 1;
}

static SRWLOCK nativeWrites[26];

static int nativeCompact(int drive, int pause) {
    PackView view = {0};
    PackChanges changes = {0};
    if (!packOpen(drive, &view) || view.header->epoch ||
        !packLogLoad(drive, view.header->epoch, view.header->generation, &changes)) {
        packClose(&view);
        return 0;
    }
    PackHeader h = *view.header;
    h.generation = max(h.generation, changes.lastSequence);
    h.count = 0;
    for (U i = 0; i < changes.count; i++) {
        const PackChange *edit = changes.latest[i];
        h.lastId = max(h.lastId, edit->id + 1);
        U pos = packIndexForId(&view, edit->id);
        changes.directories |= (edit->flags & PACK_LOG_FOLDER) ||
                               (pos < view.header->count && (view.rows[pos].flags & PACK_DIR));
    }
    U blocks = packBlocks(h.lastId);
    Q *ids = calloc((size_t)blocks * PACK_WORDS, sizeof(*ids));
    U *ranks = calloc(blocks, sizeof(*ranks));
    int ok = ids && ranks;
    for (U id = 0; ok && id < h.lastId; id++) {
        U parent = nativeMergedParent(&view, &changes, id);
        if (parent != UINT32_MAX && (!changes.directories || packFolderAvailable(&view, parent, &changes))) {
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
    PackOutput output = {0};
    ok = ok && h.count && rank == h.count && packOutputOpen(&output, drive, &h, ids, ranks, 1);
    U offset = 0;
    for (U id = 0; ok && id < h.lastId; id++) {
        U bit = id + 1;
        if (!(ids[bit / 64] & (1ull << (bit % 64)))) continue;
        U parent = id ? packRowId(ids, ranks, nativeMergedParent(&view, &changes, id) + 1) : UINT32_MAX;
        ok = (!id || parent < h.count) && nativeMergedRow(&view, &changes, id, parent, &offset, &output);
    }
    ok = ok && (Q)offset + h.names + 32 <= UINT32_MAX;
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
    AcquireSRWLockExclusive(nativeWrites + drive);
    AcquireSRWLockExclusive(packLiveGate + drive);
    ok = packOutputSwap(&output, ok);
    if (ok && pause == 2) {
        puts("merge swapped before log trim");
        fflush(stdout);
        Sleep(60000);
    }
    if (ok) packLogDiscard(drive, h.epoch, h.generation);
    ReleaseSRWLockExclusive(packLiveGate + drive);
    ReleaseSRWLockExclusive(nativeWrites + drive);
    packChangesClose(&changes);
    return ok;
}

typedef struct {
    const char *name;
    Q size;
    U id, changed;
    int dir, seen;
} NativeChild;

typedef struct { U parent, first, end; } NativeSpan;

typedef struct {
    PackView view;
    PackLogWriter log;
    U nextId;
    NativeSpan *spans;
    U spanCount;
} NativeUpdate;

static int nativeSpanOrder(const void *a, const void *b) {
    U x = ((const NativeSpan *)a)->parent, y = ((const NativeSpan *)b)->parent;
    return (x > y) - (x < y);
}

static int nativeChildSpans(NativeUpdate *update) {
    const PackView *view = &update->view;
    U count = 0;
    for (U i = 1; i < view->header->count; i++)
        if (i == 1 || packParent(view->rows + i) != packParent(view->rows + i - 1)) count++;
    if (!count) return 1;
    update->spans = malloc((size_t)count * sizeof(*update->spans));
    if (!update->spans) return 0;
    for (U first = 1, end; first < view->header->count; first = end) {
        U parent = packParent(view->rows + first);
        for (end = first + 1; end < view->header->count && packParent(view->rows + end) == parent; end++) {}
        update->spans[update->spanCount++] = (NativeSpan){parent, first, end};
    }
    qsort(update->spans, update->spanCount, sizeof(*update->spans), nativeSpanOrder);
    return 1;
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
    PackView *view = &update->view;
    PackChanges *changes = &update->log.old;
    U dense = packIndexForId(view, parent), cap = 0;
    U lo = 0, hi = update->spanCount;
    while (lo < hi) {
        U mid = lo + (hi - lo) / 2;
        if (update->spans[mid].parent < dense) lo = mid + 1;
        else hi = mid;
    }
    NativeSpan whole = {dense, 1, view->header->count};
    U spans = update->spanCount ? update->spanCount : 1;
    for (U span = lo; dense < view->header->count && span < spans; span++) {
        const NativeSpan *range = update->spanCount ? update->spans + span : &whole;
        if (range->parent != dense) break;
        for (U at = range->first; at < range->end; at++) {
            const PackRow *row = view->rows + at;
            if (packParent(row) != dense) continue;
            U id = packIdForIndex(view, at);
            if (packChangesFind(changes, id)) continue;
            NativeChild entry = {packName(view, at), row->size, id, row->changed, !!(row->flags & PACK_DIR), 0};
            if (!nativeChildAdd(children, count, &cap, entry)) return 0;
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

static int nativeReadChanges(NativeUpdate *update, U id, const WCHAR *path, int fresh, int deep, int depth) {
    WCHAR native[CAP + 16], child[CAP];
    size_t prefix = wcslen(path);
    if (depth >= 512 || !nativePath(path, native, len(native))) return 0;
    HANDLE file = CreateFileW(native, FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                             NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (file == INVALID_HANDLE_VALUE) return 0;
    FILE_ATTRIBUTE_TAG_INFO tag;
    BY_HANDLE_FILE_INFORMATION info;
    NativeChild *children = NULL;
    U count = 0;
    int ok = GetFileInformationByHandleEx(file, FileAttributeTagInfo, &tag, sizeof(tag)) &&
        !(tag.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && GetFileInformationByHandle(file, &info) &&
        info.dwVolumeSerialNumber == update->view.header->volume &&
        (fresh || nativeCurrentChildren(update, id, &children, &count));
    BYTE *buffer = malloc(65536);
    ok = ok && buffer;
    while (ok) {
        if (!GetFileInformationByHandleEx(file, FileFullDirectoryInfo, buffer, 65536)) {
            DWORD error = GetLastError();
            ok = error == ERROR_NO_MORE_FILES || error == ERROR_FILE_NOT_FOUND;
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
                if (CompareStringOrdinal(child, -1, findHome, -1, TRUE) != CSTR_EQUAL) {
                    char utf8[1200];
                    int bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, child + at, -1, utf8, len(utf8), NULL, NULL);
                    NativeChild key = {.name = utf8};
                    NativeChild *old = bytes && count ? bsearch(&key, children, count, sizeof(*children), nativeChildOrder) : NULL;
                    int dir = !!(item->FileAttributes & FILE_ATTRIBUTE_DIRECTORY);
                    U changed = minutesOf(item->LastWriteTime.QuadPart), row = old ? old->id : update->nextId++;
                    Q size = dir ? (old && old->dir ? old->size : 0) : item->EndOfFile.QuadPart;
                    if (old) old->seen = 1;
                    if (!old || old->size != size || old->changed != changed || old->dir != dir)
                        ok = bytes && packLogPut(&update->log, PACK_LOG_PUT | (dir ? PACK_LOG_FOLDER : 0), row, id, size, changed, child + at);
                    if (ok && dir && (deep || !old || !old->dir))
                        ok = nativeReadChanges(update, row, child, !old || !old->dir, deep, depth + 1);
                }
            }
            if (!item->NextEntryOffset) break;
            item = (void *)((BYTE *)item + item->NextEntryOffset);
        }
    }
    CloseHandle(file);
    free(buffer);
    for (U i = 0; ok && i < count; i++)
        if (!children[i].seen)
            ok = packLogPut(&update->log, PACK_LOG_DELETE, children[i].id, 0, 0, 0, NULL);
    free(children);
    return ok;
}

static int nativeUpdateFolder(int drive, U id, const WCHAR *path, int deep, PackView *view) {
    NativeUpdate update = {0};
    AcquireSRWLockExclusive(nativeWrites + drive);
    if (!packOpen(drive, view) || view->header->epoch) {
        ReleaseSRWLockExclusive(nativeWrites + drive);
        return 0;
    }
    update.view = *view;
    int ok = packLogBegin(&update.log, drive, 0, update.view.header->generation);
    update.nextId = update.view.header->lastId;
    for (U i = 0; ok && i < update.log.old.count; i++)
        update.nextId = max(update.nextId, update.log.old.latest[i]->id + 1);
    if (ok && deep) ok = nativeChildSpans(&update);
    ok = ok && nativeReadChanges(&update, id, path, 0, deep, 0);
    ok = packLogEnd(&update.log, ok);
    free(update.spans);
    ReleaseSRWLockExclusive(nativeWrites + drive);
    return ok;
}

static U nativeFolderId(const PackView *view, const PackChanges *changes, int drive, const WCHAR *path) {
    WCHAR rootBuffer[4], part[CAP], found[CAP];
    const WCHAR *root = findRoot(drive, rootBuffer);
    if (!findCompareName(root, path)) return 0;
    const WCHAR *separator = wcsrchr(path, '\\');
    if (!separator || !separator[1]) return UINT32_MAX;
    int folderChars = (int)(separator - path);
    for (U i = 0; i < changes->count; i++) {
        const PackChange *edit = changes->latest[i];
        if (!(edit->flags & PACK_LOG_FOLDER) ||
            !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, packChangeName(edit), -1, part, len(part)) ||
            findCompareName(part, separator + 1)) continue;
        WCHAR *parent = packFolder(view, edit->parent, drive, found, changes);
        if (!parent) continue;
        int chars = (int)wcslen(parent);
        if (chars && parent[chars - 1] == '\\') chars--;
        if (chars == folderChars && CompareStringOrdinal(parent, chars, path, folderChars, TRUE) == CSTR_EQUAL)
            return edit->id;
    }
    for (U i = 1; i < view->header->count; i++) {
        if (!(view->rows[i].flags & PACK_DIR) ||
            !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, packName(view, i), -1, part, len(part)) ||
            findCompareName(part, separator + 1)) continue;
        U id = packIdForIndex(view, i);
        if (packChangesFind(changes, id)) continue;
        WCHAR *parent = packFolder(view, packIdForIndex(view, packParent(view->rows + i)), drive, found, changes);
        if (!parent) continue;
        int chars = (int)wcslen(parent);
        if (chars && parent[chars - 1] == '\\') chars--;
        if (chars == folderChars && CompareStringOrdinal(parent, chars, path, folderChars, TRUE) == CSTR_EQUAL)
            return id;
    }
    return UINT32_MAX;
}

static int nativeEnsureFolder(int drive, WCHAR path[CAP], PackView *view, U *id) {
    PackLogWriter writer = {0};
    AcquireSRWLockExclusive(nativeWrites + drive);
    int ok = packOpen(drive, view) && packLogBegin(&writer, drive, view->header->epoch, view->header->generation);
    int pieces[512], count = 0, length = (int)wcslen(path);
    WCHAR rootBuffer[4];
    const WCHAR *root = findRoot(drive, rootBuffer);
    int rootChars = (int)wcslen(root), clipped = length;
    U next = view->header->lastId;
    for (U i = 0; ok && i < writer.old.count; i++)
        next = max(next, writer.old.latest[i]->id + 1);
    U parent = ok ? nativeFolderId(view, &writer.old, drive, path) : UINT32_MAX;
    while (ok && parent == UINT32_MAX) {
        WCHAR *separator = wcsrchr(path, '\\');
        if (!separator || count == len(pieces)) { ok = 0; break; }
        int at = (int)(separator - path);
        if (at < rootChars) {
            pieces[count++] = rootChars;
            parent = 0;
            break;
        }
        pieces[count++] = at + 1;
        if (clipped < length) path[clipped] = '\\';
        clipped = at;
        path[at] = 0;
        parent = nativeFolderId(view, &writer.old, drive, path);
    }
    if (clipped < length) path[clipped] = '\\';
    for (int i = count - 1; ok && i >= 0; i--) {
        int end = i ? pieces[i - 1] - 1 : length;
        WCHAR native[CAP + 16];
        WIN32_FILE_ATTRIBUTE_DATA attr;
        WCHAR terminator = path[end];
        path[end] = 0;
        ok = nativePath(path, native, len(native)) && GetFileAttributesExW(native, GetFileExInfoStandard, &attr) &&
             (attr.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) == FILE_ATTRIBUTE_DIRECTORY &&
             packLogPut(&writer, PACK_LOG_PUT | PACK_LOG_FOLDER, next, parent, 0,
                        minutesOf(findTicks(attr.ftLastWriteTime)), path + pieces[i]);
        path[end] = terminator;
        if (ok) parent = next++;
    }
    *id = parent;
    if (writer.file) ok = packLogEnd(&writer, ok);
    ReleaseSRWLockExclusive(nativeWrites + drive);
    return ok;
}

static int nativeNotifyFolders(int drive, const BYTE *packet, DWORD bytes, PackView *view, int *changed) {
    WCHAR rootBuffer[4], path[CAP];
    const WCHAR *root = findRoot(drive, rootBuffer);
    int rootChars = (int)wcslen(root);
    int prefix = rootChars + (root[rootChars - 1] != '\\');
    NativeFolder *targets = NULL;
    PackChanges changes = {0};
    AcquireSRWLockShared(packLiveGate + drive);
    int ok = packOpen(drive, view) && packLogLoad(drive, view->header->epoch, view->header->generation, &changes);
    ReleaseSRWLockShared(packLiveGate + drive);
    wcscpy(path, root);
    path[prefix - 1] = '\\';
    U count = 0;
    for (DWORD offset = 0; ok && offset < bytes;) {
        const DWORD header = offsetof(FILE_NOTIFY_INFORMATION, FileName);
        if (bytes - offset < header) { ok = 0; break; }
        const FILE_NOTIFY_INFORMATION *event = (const void *)(packet + offset);
        DWORD n = event->FileNameLength / sizeof(WCHAR), next = event->NextEntryOffset;
        if (!n || event->FileNameLength % sizeof(WCHAR) || n + prefix >= CAP ||
            event->FileNameLength > bytes - offset - header ||
            (next && (next % sizeof(DWORD) || next < header + event->FileNameLength || next > bytes - offset))) {
            ok = 0;
            break;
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
        size_t homeChars = wcslen(findHome);
        if ((size_t)(prefix + n) >= homeChars && !_wcsnicmp(path, findHome, homeChars) &&
            (!path[homeChars] || path[homeChars] == '\\')) {
            if (!next) break;
            offset += next;
            continue;
        }
        WCHAR *leaf = wcsrchr(path + prefix, '\\');
        if (leaf) *leaf = 0;
        else path[rootChars] = 0;
        NativeFolder *previous = targets;
        while (previous && findCompareName(previous->path, path)) previous = previous->next;
        if (!previous) {
            NativeFolder *target = nativeFolder(path, UINT32_MAX, targets);
            if (!target || ++count > 256) {
                free(target);
                ok = 0;
                break;
            }
            targets = target;
        }
        if (!next) break;
        offset += next;
    }
    for (NativeFolder *at = targets; ok && at; at = at->next) {
        U id = nativeFolderId(view, &changes, drive, at->path);
        while (id == UINT32_MAX && !*findTestNativeScope) {
            WCHAR *end = wcsrchr(at->path, '\\');
            if (!end || end < at->path + rootChars) {
                wcscpy(at->path, root);
                id = 0;
            } else {
                *end = 0;
                id = nativeFolderId(view, &changes, drive, at->path);
            }
        }
        at->id = id;
    }
    packChangesClose(&changes);
    if (changed) *changed = targets != NULL;
    while (targets) {
        NativeFolder *target = targets;
        targets = target->next;
        int duplicate = 0;
        for (NativeFolder *at = targets; at; at = at->next)
            if (target->id != UINT32_MAX && at->id == target->id) { duplicate = 1; break; }
        if (ok && !duplicate) {
            if (target->id == UINT32_MAX) ok = nativeEnsureFolder(drive, target->path, view, &target->id);
            if (ok) ok = nativeUpdateFolder(drive, target->id, target->path, 0, view);
        }
        free(target);
    }
    return ok;
}

static volatile LONG nativeMergeMask;
static DWORD WINAPI findNativePacker(void *unused) {
    while (!findClosing) {
        DWORD work = InterlockedExchange(&nativeMergeMask, 0);
        for (int drive = 0; work && drive < 26 && !findClosing; drive++) {
            if (!(work & (1u << drive))) continue;
            if (nativeCompact(drive, 0))
                PostMessageW(app, FIND_CHANGED, 0, 0);
        }
        Sleep(100);
    }
    return 0;
}
static DWORD WINAPI nativeLiveDrive(void *arg) {
    int drive = (int)(intptr_t)arg;
    FindVolume volume = {0};
    if (!findInitVolume(&volume, drive)) {
        findCloseVolume(&volume);
        findStatus(drive, FIND_ERROR);
        return 1;
    }
    PackView view = {0};
    int ok = packOpen(drive, &view) && !view.header->epoch && view.header->volume == volume.volume;
    if (!ok) {
        findStatus(drive, FIND_BUILDING);
        ok = !nativeIndexDrive(arg);
    }
    findStatus(drive, ok ? FIND_READY : FIND_ERROR);
    while (ok && !findClosing) {
        if (WaitForSingleObject(volume.watch.hEvent, 100) != WAIT_OBJECT_0) continue;
        DWORD bytes = 0;
        BOOL completed = GetOverlappedResult(volume.handle, &volume.watch, &bytes, FALSE);
        BYTE *copy = completed && bytes && bytes <= FIND_WATCH_BYTES ? malloc(bytes) : NULL;
        if (copy) memcpy(copy, volume.buffer, bytes);
        ok = findArm(&volume);
        int changed = 0;
        if (ok && (!copy || !nativeNotifyFolders(drive, copy, bytes, &view, &changed))) {
            InterlockedExchange(findRepair + drive, 1);
            PostMessageW(app, FIND_CHANGED, 1, 0);
            WCHAR root[4], scope[CAP];
            U id = 0;
            if (*findTestNativeScope) {
                if (towupper(findTestNativeScope[0]) == 'A' + drive) {
                    wcscpy(scope, findTestNativeScope);
                    ok = nativeEnsureFolder(drive, scope, &view, &id) && nativeUpdateFolder(drive, id, scope, 1, &view);
                }
            } else
                ok = nativeUpdateFolder(drive, 0, findRoot(drive, root), 1, &view);
            if (ok) {
                changed = 1;
                InterlockedExchange(findRepair + drive, 0);
            }
        }
        free(copy);
        if (ok && changed) {
            PostMessageW(app, FIND_CHANGED, 0, 0);
            WCHAR path[660];
            WIN32_FILE_ATTRIBUTE_DATA log;
            packPath(drive, path, len(path), L".changes");
            if (GetFileAttributesExW(path, GetFileExInfoStandard, &log) && log.nFileSizeLow >= 1024 * 1024)
                InterlockedOr(&nativeMergeMask, 1u << drive);
        }
    }
    if (!ok) findStatus(drive, FIND_ERROR);
    packClose(&view);
    findCloseVolume(&volume);
    return !ok;
}

static DWORD WINAPI findNativeMaintain(void *unused) {
    HANDLE lanes[26];
    int count = 0;
    for (int drive = 0; drive < 26 && !findClosing; drive++)
        if (findMask & (1u << drive)) {
            HANDLE worker = CreateThread(NULL, 0, nativeLiveDrive, (void *)(intptr_t)drive, 0, NULL);
            if (worker) lanes[count++] = worker;
            else findStatus(drive, FIND_ERROR);
        }
    while (!findClosing) Sleep(100);
    for (int i = 0; i < count; i++) CancelSynchronousIo(lanes[i]);
    if (count) WaitForMultipleObjects(count, lanes, TRUE, 1500);
    for (int i = 0; i < count; i++) CloseHandle(lanes[i]);
    return 0;
}
