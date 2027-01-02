// One writer appends these frames. The snapshot's generation is its replay watermark.
// A merge rewrites the whole snapshot, and every search reads the log, so neither may be too frequent or too long.
// The log has room for a large folder and for the edits that arrive while a merge runs.
#define PACK_LOG_MERGE (2u * 1024 * 1024)
#define PACK_LOG_LIMIT (32u * 1024 * 1024)
#ifdef LUMA_TEST
static U packTestLogLimit = PACK_LOG_LIMIT;
#endif
#define PACK_LOG_MAGIC 0x314c504cu
enum { PACK_LOG_PUT = 1, PACK_LOG_DELETE = 2, PACK_LOG_FOLDER = 4, PACK_LOG_CURSOR = 8,
       PACK_LOG_BEGIN = 16, PACK_LOG_COMMIT = 32 };
#pragma pack(push, 1)
typedef struct {
    U magic, bytes, seal, flags;
    Q epoch, sequence, size;
    U id, parent, changed;
} PackChange;
#pragma pack(pop)

typedef struct PackChunk {
    struct PackChunk *next;
    BYTE frames[];
} PackChunk;

typedef struct {
    BYTE *body;
    PackChunk *added;
    const PackChange **latest, **folders; // Folders are also found by their parent and name.
    U count, valid, slots, held;
    Q lastSequence;
    Q journal, cursor;
    int torn, directories;
} PackChanges;

static U packChangeSeal(const PackChange *frame) {
    static const U nibble[16] = {
        0x00000000, 0x1db71064, 0x3b6e20c8, 0x26d930ac,
        0x76dc4190, 0x6b6b51f4, 0x4db26158, 0x5005713c,
        0xedb88320, 0xf00f9344, 0xd6d6a3e8, 0xcb61b38c,
        0x9b64c2b0, 0x86d3d2d4, 0xa00ae278, 0xbdbdf21c
    };
    U crc = UINT32_MAX;
    const BYTE *raw = (const BYTE *)frame;
    for (U i = 0; i < frame->bytes; i++) {
        BYTE byte = i >= offsetof(PackChange, seal) && i < offsetof(PackChange, flags) ? 0 : raw[i];
        crc ^= byte;
        crc = (crc >> 4) ^ nibble[crc & 15];
        crc = (crc >> 4) ^ nibble[crc & 15];
    }
    return ~crc;
}

static const char *packChangeName(const PackChange *frame) { return (const char *)(frame + 1); }

static int packChangeValid(const PackChange *frame) {
    if (frame->flags == PACK_LOG_BEGIN || frame->flags == PACK_LOG_COMMIT)
        return frame->bytes == sizeof(*frame) && frame->sequence &&
               !frame->size && !frame->id && !frame->parent && !frame->changed;
    if (frame->flags == PACK_LOG_CURSOR)
        return frame->bytes == sizeof(*frame) && frame->sequence && frame->size && !frame->changed;
    if (!frame->id || frame->id >= PACK_LIMIT || !frame->sequence)
        return 0;
    if (frame->flags == PACK_LOG_DELETE)
        return frame->bytes == sizeof(*frame) && !frame->parent && !frame->size && !frame->changed;
    if ((frame->flags != PACK_LOG_PUT && frame->flags != (PACK_LOG_PUT | PACK_LOG_FOLDER)) ||
        frame->parent >= PACK_LIMIT || frame->parent == frame->id)
        return 0;
    size_t bytes = frame->bytes - sizeof(*frame);
    const char *name = packChangeName(frame);
    if (bytes < 2 || bytes > 1200 || name[bytes - 1] || memchr(name, 0, bytes - 1))
        return 0;
    WCHAR wide[300];
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name, -1, wide, len(wide)) > 1 &&
           !wcspbrk(wide, L"\\/:") && wcscmp(wide, L".") && wcscmp(wide, L"..");
}

static int packChangeOrder(const void *a, const void *b) {
    const PackChange *x = *(const PackChange *const *)a, *y = *(const PackChange *const *)b;
    if (x->id != y->id) return x->id < y->id ? -1 : 1;
    return x->sequence > y->sequence ? -1 : x->sequence != y->sequence;
}

static void packChangesClose(PackChanges *changes) {
    while (changes->added) {
        PackChunk *chunk = changes->added;
        changes->added = chunk->next;
        free(chunk);
    }
    free(changes->latest);
    free(changes->folders);
    free(changes->body);
    *changes = (PackChanges){0};
}

static int packChangesRead(HANDLE file, Q epoch, Q generation, PackChanges *out) {
    LARGE_INTEGER length;
    if (!GetFileSizeEx(file, &length) || length.QuadPart < 0 || length.QuadPart > PACK_LOG_LIMIT)
        return 0;
    U bytes = (U)length.QuadPart;
    if (!bytes) return 1;
    out->body = malloc(bytes);
    out->latest = malloc((bytes / sizeof(PackChange) + 1) * sizeof(*out->latest));
    DWORD got = 0;
    if (!out->body || !out->latest || !ReadFile(file, out->body, bytes, &got, NULL))
        goto bad;
    U at = 0, savedCount = 0;
    Q sequence = 0, savedJournal = 0, savedCursor = 0;
    int batch = 0;
    while (at < got) {
        U left = got - at;
        if (left < sizeof(PackChange)) break;
        PackChange *frame = (void *)(out->body + at);
        if (frame->magic != PACK_LOG_MAGIC || frame->bytes < sizeof(*frame) || frame->bytes > sizeof(*frame) + 1200)
            goto bad;
        if (frame->bytes > left) break;
        if (frame->seal != packChangeSeal(frame)) {
            if (frame->bytes != left) goto bad;
            break;
        }
        if (!packChangeValid(frame)) goto bad;
        // A replacement snapshot owns a fresh epoch. Until the first append, the old log may still be on disk.
        if (!at && frame->epoch != epoch) break;
        if (frame->epoch != epoch || frame->sequence <= sequence)
            goto bad;
        sequence = frame->sequence;
        if (frame->flags == PACK_LOG_BEGIN) {
            if (batch) goto bad;
            batch = 1;
            savedCount = out->count;
            savedJournal = out->journal;
            savedCursor = out->cursor;
        } else if (frame->flags == PACK_LOG_COMMIT) {
            if (!batch) goto bad;
            batch = 0;
        } else if (frame->sequence > generation) {
            if (frame->flags == PACK_LOG_CURSOR) {
                out->journal = frame->size;
                out->cursor = (Q)frame->parent << 32 | frame->id;
            } else
                out->latest[out->count++] = frame;
        }
        at += frame->bytes;
        if (!batch) {
            out->lastSequence = sequence;
            out->valid = at;
        }
    }
    if (batch) {
        out->count = savedCount;
        out->journal = savedJournal;
        out->cursor = savedCursor;
    }
    out->torn = out->valid != bytes;
    qsort(out->latest, out->count, sizeof(*out->latest), packChangeOrder);
    U used = 0;
    for (U i = 0; i < out->count; i++)
        if (!used || out->latest[i]->id != out->latest[used - 1]->id)
            out->latest[used++] = out->latest[i];
    out->count = used;
    return 1;
bad:
    packChangesClose(out);
    return 0;
}

static const PackChange *packChangesFind(const PackChanges *changes, U id) {
    U lo = 0, hi = changes->count;
    while (lo < hi) {
        U mid = lo + (hi - lo) / 2, at = changes->latest[mid]->id;
        if (at == id) return changes->latest[mid];
        if (at < id) lo = mid + 1;
        else hi = mid;
    }
    return NULL;
}

static U packChildHash(U parent, const char *name) {
    U hash = 2166136261u ^ parent * 2654435761u;
    while (*name) hash = (hash ^ (BYTE)*name++) * 16777619u;
    return hash;
}
static void packFolderHold(PackChanges *changes, const PackChange *edit) {
    U at = packChildHash(edit->parent, packChangeName(edit)) & (changes->slots - 1);
    while (changes->folders[at]) at = (at + 1) & (changes->slots - 1);
    changes->folders[at] = edit;
    changes->held++;
}
static int packFolderIndex(PackChanges *changes) {
    if (changes->folders) return 1;
    U folders = 0;
    for (U i = 0; i < changes->count; i++) folders += !!(changes->latest[i]->flags & PACK_LOG_FOLDER);
    changes->held = 0;
    for (changes->slots = 1024; changes->slots < folders * 4; changes->slots *= 2) {}
    changes->folders = calloc(changes->slots, sizeof(*changes->folders));
    if (!changes->folders) return 0;
    for (U i = 0; i < changes->count; i++)
        if (changes->latest[i]->flags & PACK_LOG_FOLDER) packFolderHold(changes, changes->latest[i]);
    return 1;
}
// An entry that a later change replaced stays in the index, so each match must still be the latest one.
static const PackChange *packFolderNamed(PackChanges *changes, U parent, const char *name) {
    if (!packFolderIndex(changes)) {
        for (U i = 0; i < changes->count; i++) {
            const PackChange *edit = changes->latest[i];
            if (edit->parent == parent && (edit->flags & PACK_LOG_FOLDER) && !strcmp(packChangeName(edit), name)) return edit;
        }
        return NULL;
    }
    for (U at = packChildHash(parent, name) & (changes->slots - 1); changes->folders[at]; at = (at + 1) & (changes->slots - 1)) {
        const PackChange *edit = changes->folders[at];
        if (edit->parent == parent && !strcmp(packChangeName(edit), name) && packChangesFind(changes, edit->id) == edit)
            return edit;
    }
    return NULL;
}

static void packLogPath(int drive, WCHAR *path, int cap, const PackHeader *h) {
    WCHAR suffix[32] = L".changes";
    if (h->magic == PACK_EPOCH_MAGIC)
        swprintf(suffix, len(suffix), L".%016llx.changes", h->epoch);
    packPath(drive, path, cap, suffix);
}

// The published header chooses the only active log. This also finishes cleanup after a crash.
static void packLogRetire(int drive, const PackHeader *h) {
    if (h->magic != PACK_EPOCH_MAGIC) return;
    WCHAR path[660];
    packPath(drive, path, len(path), L".*.changes");
    WIN32_FIND_DATAW found;
    HANDLE list = FindFirstFileW(path, &found);
    if (list != INVALID_HANDLE_VALUE) {
        do {
            const WCHAR *name = found.cFileName + 1;
            if (name[0] != '.' || wcsspn(name + 1, L"0123456789abcdef") != 16 ||
                wcscmp(name + 17, L".changes") || _wcstoui64(name + 1, NULL, 16) == h->epoch)
                continue;
            packPath(drive, path, len(path), name);
            DeleteFileW(path);
        } while (FindNextFileW(list, &found));
        FindClose(list);
    }
    packPath(drive, path, len(path), L".changes");
    DeleteFileW(path);
}

static HANDLE packLogFile(int drive, const PackHeader *h, int writing) {
    WCHAR path[660];
    packLogPath(drive, path, len(path), h);
    HANDLE file = CreateFileW(path, GENERIC_READ | (writing ? GENERIC_WRITE : 0),
                              writing ? FILE_SHARE_READ : FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              NULL, writing ? OPEN_ALWAYS : OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (file != INVALID_HANDLE_VALUE && !packSingleFile(file)) {
        CloseHandle(file);
        SetLastError(ERROR_INVALID_DATA);
        return INVALID_HANDLE_VALUE;
    }
    return file;
}

static int packLogLoad(int drive, const PackHeader *h, PackChanges *changes) {
    HANDLE file = packLogFile(drive, h, 0);
    if (file == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_NOT_FOUND;
    int ok = packChangesRead(file, h->epoch, h->generation, changes);
    CloseHandle(file);
    return ok;
}

// A batch of transactions shares one load of the log and one flush. A transaction stays in memory until it is
// complete, so an unfinished one leaves nothing in the file, and later ones in the batch see its rows.
typedef struct {
    HANDLE file;
    PackChanges old;
    PackChunk *pending;
    Q epoch, sequence;
    U start, bytes, pendingBytes, pendingCap, pendingCount;
    int batch;
} PackLogWriter;

static int packLogBegin(PackLogWriter *writer, int drive, const PackHeader *h) {
    writer->file = packLogFile(drive, h, 1);
    writer->epoch = h->epoch;
    if (writer->file == INVALID_HANDLE_VALUE) return 0;
    if (!packChangesRead(writer->file, h->epoch, h->generation, &writer->old)) {
        SetLastError(ERROR_INVALID_DATA);
        return 0;
    }
    writer->sequence = writer->old.lastSequence = max(h->generation, writer->old.lastSequence);
    writer->start = writer->bytes = writer->old.valid;
    LARGE_INTEGER at = {.QuadPart = writer->bytes};
    return SetFilePointerEx(writer->file, at, NULL, FILE_BEGIN) && (!writer->old.torn || SetEndOfFile(writer->file));
}

static void packLogDrop(PackLogWriter *writer) {
    free(writer->pending);
    writer->pending = NULL;
    writer->pendingBytes = writer->pendingCap = writer->pendingCount = 0;
    writer->sequence = writer->old.lastSequence;
    writer->batch = 0;
}

static int packLogFrame(PackLogWriter *writer, U flags, U id, U parent, Q size, U changed, const WCHAR *name) {
    BYTE raw[sizeof(PackChange) + 1200] = {0};
    PackChange *frame = (void *)raw;
    int empty = !(flags & PACK_LOG_PUT);
    int bytes = empty ? 0 : WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
        name, -1, (char *)(frame + 1), 1200, NULL, NULL);
    if (!empty && !bytes) return 0;
    *frame = (PackChange){PACK_LOG_MAGIC, sizeof(*frame) + bytes, 0, flags, writer->epoch,
                          writer->sequence + 1, size, id, parent, changed};
    frame->seal = packChangeSeal(frame);
    if (!packChangeValid(frame)) { SetLastError(ERROR_INVALID_DATA); return 0; }
    U limit = PACK_LOG_LIMIT;
#ifdef LUMA_TEST
    limit = packTestLogLimit;
#endif
    U total = writer->pendingBytes + frame->bytes;
    if (total > limit || writer->bytes > limit - total) {
        SetLastError(total > limit ? ERROR_FILE_TOO_LARGE : ERROR_BUFFER_OVERFLOW);
        return 0;
    }
    if (total > writer->pendingCap) {
        U cap = max(4096u, max(total, writer->pendingCap * 2));
        PackChunk *grown = realloc(writer->pending, sizeof(*grown) + cap);
        if (!grown) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return 0; }
        writer->pending = grown;
        writer->pendingCap = cap;
    }
    memcpy(writer->pending->frames + writer->pendingBytes, raw, frame->bytes);
    writer->pendingBytes = total;
    writer->pendingCount++;
    writer->sequence++;
    return 1;
}

static int packLogPut(PackLogWriter *writer, U flags, U id, U parent, Q size, U changed, const WCHAR *name) {
    if (!writer->batch) {
        if (!packLogFrame(writer, PACK_LOG_BEGIN, 0, 0, 0, 0, NULL)) return 0;
        writer->batch = 1;
    }
    return packLogFrame(writer, flags, id, parent, size, changed, name);
}

// Merges one written transaction into the sorted list. Both arrays were sized before the write.
static void packLogAbsorb(PackLogWriter *writer, const PackChange **fresh) {
    PackChanges *old = &writer->old;
    PackChunk *fit = realloc(writer->pending, sizeof(*fit) + writer->pendingBytes);
    if (fit) writer->pending = fit;
    U count = 0;
    for (U at = 0; at < writer->pendingBytes;) {
        const PackChange *frame = (const void *)(writer->pending->frames + at);
        at += frame->bytes;
        if (frame->flags == PACK_LOG_CURSOR) {
            old->journal = frame->size;
            old->cursor = (Q)frame->parent << 32 | frame->id;
        } else if (frame->flags != PACK_LOG_BEGIN && frame->flags != PACK_LOG_COMMIT)
            fresh[count++] = frame;
    }
    qsort(fresh, count, sizeof(*fresh), packChangeOrder);
    U used = 0, added = 0;
    for (U i = 0; i < count; i++)
        if (!used || fresh[i]->id != fresh[used - 1]->id) {
            added += !packChangesFind(old, fresh[i]->id);
            fresh[used++] = fresh[i];
        }
    for (U i = 0; i < used && old->folders; i++) {
        if (!(fresh[i]->flags & PACK_LOG_FOLDER)) continue;
        if ((old->held + 1) * 2 > old->slots) { // The next search builds a larger one.
            free(old->folders);
            old->folders = NULL;
        } else packFolderHold(old, fresh[i]);
    }
    U end = old->count, out = end + added;
    old->count = out;
    while (used) {
        const PackChange *edit = fresh[--used];
        U lo = 0, hi = end;
        while (lo < hi) {
            U mid = lo + (hi - lo) / 2;
            if (old->latest[mid]->id < edit->id) lo = mid + 1;
            else hi = mid;
        }
        U tail = lo + (lo < end && old->latest[lo]->id == edit->id);
        out -= end - tail;
        memmove(old->latest + out, old->latest + tail, (end - tail) * sizeof(*old->latest));
        old->latest[--out] = edit;
        end = lo;
    }
    writer->pending->next = old->added;
    old->added = writer->pending;
    writer->pending = NULL;
}

static int packLogCommit(PackLogWriter *writer) {
    if (writer->batch && !packLogFrame(writer, PACK_LOG_COMMIT, 0, 0, 0, 0, NULL)) {
        DWORD error = GetLastError();
        packLogDrop(writer);
        SetLastError(error);
        return 0;
    }
    if (!writer->pendingBytes) return 1;
    const PackChange **fresh = malloc(writer->pendingCount * sizeof(*fresh));
    const PackChange **latest = realloc(writer->old.latest, ((size_t)writer->old.count + writer->pendingCount) * sizeof(*latest));
    if (latest) writer->old.latest = latest;
    DWORD written = 0, error = ERROR_NOT_ENOUGH_MEMORY;
    int ok = fresh && latest;
    if (ok && (!WriteFile(writer->file, writer->pending->frames, writer->pendingBytes, &written, NULL) ||
               written != writer->pendingBytes)) {
        error = GetLastError();
        if (!error) error = ERROR_WRITE_FAULT;
        ok = 0;
        LARGE_INTEGER back = {.QuadPart = writer->bytes};
        if (SetFilePointerEx(writer->file, back, NULL, FILE_BEGIN)) SetEndOfFile(writer->file);
    }
    if (ok) {
        writer->bytes += written;
        writer->old.lastSequence = writer->sequence;
        packLogAbsorb(writer, fresh);
    }
    free(fresh);
    packLogDrop(writer);
    if (!ok) SetLastError(error);
    return ok;
}

static int packLogEnd(PackLogWriter *writer, int ok) {
    ok = ok && packLogCommit(writer);
    DWORD error = ok ? ERROR_SUCCESS : GetLastError();
    packLogDrop(writer);
    if (writer->file != INVALID_HANDLE_VALUE) {
        if ((writer->bytes != writer->start || writer->old.torn) && !FlushFileBuffers(writer->file)) {
            if (ok) error = GetLastError();
            ok = 0;
            LARGE_INTEGER back = {.QuadPart = writer->start};
            if (SetFilePointerEx(writer->file, back, NULL, FILE_BEGIN)) SetEndOfFile(writer->file);
        }
        CloseHandle(writer->file);
    }
    packChangesClose(&writer->old);
    if (!ok) SetLastError(error);
    return ok;
}

#ifdef LUMA_TEST
static int packLogAppend(int drive, const PackHeader *h, U flags, U id, U parent, Q size, U changed, const WCHAR *name) {
    PackLogWriter writer = {0};
    int ok = packLogBegin(&writer, drive, h) && packLogFrame(&writer, flags, id, parent, size, changed, name);
    return packLogEnd(&writer, ok);
}
#endif

static void packLogDiscard(int drive, const PackHeader *h) {
    HANDLE source = packLogFile(drive, h, 1);
    if (source == INVALID_HANDLE_VALUE) return;
    PackChanges current = {0};
    int ok = packChangesRead(source, h->epoch, h->generation, &current);
    U start = 0;
    while (ok && start < current.valid) {
        const PackChange *frame = (const void *)(current.body + start);
        if (frame->sequence > h->generation) break;
        start += frame->bytes;
    }
    CloseHandle(source);
    if (ok && (start || current.torn)) {
        WCHAR stage[660], target[660];
        packPath(drive, stage, len(stage), L".changes-pending");
        packLogPath(drive, target, len(target), h);
        HANDLE file = CreateFileW(stage, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_ALWAYS,
                                  FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
        if (file != INVALID_HANDLE_VALUE) {
            DWORD written = 0, bytes = current.valid - start;
            int owned = packSingleFile(file);
            ok = owned && SetEndOfFile(file) &&
                 (!bytes || WriteFile(file, current.body + start, bytes, &written, NULL)) &&
                 written == bytes && FlushFileBuffers(file);
            CloseHandle(file);
            if (ok) ok = MoveFileExW(stage, target, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
            if (owned && !ok) DeleteFileW(stage);
        }
    }
    packChangesClose(&current);
}
