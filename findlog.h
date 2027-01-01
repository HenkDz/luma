// One writer appends these frames. The snapshot's generation is its replay watermark.
#define PACK_LOG_LIMIT (8u * 1024 * 1024)
#define PACK_LOG_MAGIC 0x314c504cu
enum { PACK_LOG_PUT = 1, PACK_LOG_DELETE = 2, PACK_LOG_FOLDER = 4, PACK_LOG_CURSOR = 8 };
#pragma pack(push, 1)
typedef struct {
    U magic, bytes, seal, flags;
    Q epoch, sequence, size;
    U id, parent, changed;
} PackChange;
#pragma pack(pop)

typedef struct {
    BYTE *body;
    const PackChange **latest;
    U count, valid;
    Q lastSequence;
    Q journal, cursor;
    int torn, directories;
} PackChanges;

static U packChangeSeal(const PackChange *frame) {
    U crc = UINT32_MAX;
    const BYTE *raw = (const BYTE *)frame;
    for (U i = 0; i < frame->bytes; i++) {
        BYTE byte = i >= offsetof(PackChange, seal) && i < offsetof(PackChange, flags) ? 0 : raw[i];
        crc ^= byte;
        for (int bit = 0; bit < 8; bit++)
            crc = (crc >> 1) ^ ((0u - (crc & 1)) & 0xedb88320u);
    }
    return ~crc;
}

static const char *packChangeName(const PackChange *frame) { return (const char *)(frame + 1); }

static int packChangeValid(const PackChange *frame) {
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
    free(changes->latest);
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
    if (!out->body || !out->latest || !ReadFile(file, out->body, bytes, &got, NULL) || got != bytes)
        goto bad;
    while (out->valid < bytes) {
        U left = bytes - out->valid;
        if (left < sizeof(PackChange)) break;
        PackChange *frame = (void *)(out->body + out->valid);
        if (frame->magic != PACK_LOG_MAGIC || frame->bytes < sizeof(*frame) || frame->bytes > sizeof(*frame) + 1200)
            goto bad;
        if (frame->bytes > left) break;
        if (frame->seal != packChangeSeal(frame)) {
            if (frame->bytes != left) goto bad;
            break;
        }
        if (!packChangeValid(frame)) goto bad;
        // A replacement snapshot owns a fresh epoch. Until the first append, the old log may still be on disk.
        if (!out->valid && frame->epoch != epoch) break;
        if (frame->epoch != epoch || frame->sequence <= out->lastSequence)
            goto bad;
        out->lastSequence = frame->sequence;
        if (frame->sequence > generation) {
            if (frame->flags == PACK_LOG_CURSOR) {
                out->journal = frame->size;
                out->cursor = (Q)frame->parent << 32 | frame->id;
            } else
                out->latest[out->count++] = frame;
        }
        out->valid += frame->bytes;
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

static HANDLE packLogFile(int drive, int writing) {
    WCHAR path[660];
    packPath(drive, path, len(path), L".changes");
    HANDLE file = CreateFileW(path, GENERIC_READ | (writing ? GENERIC_WRITE : 0),
                              writing ? FILE_SHARE_READ : FILE_SHARE_READ | FILE_SHARE_WRITE,
                              NULL, writing ? OPEN_ALWAYS : OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (file != INVALID_HANDLE_VALUE) {
        FILE_ATTRIBUTE_TAG_INFO tag;
        if (!GetFileInformationByHandleEx(file, FileAttributeTagInfo, &tag, sizeof(tag)) ||
            (tag.FileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY))) {
            CloseHandle(file);
            SetLastError(ERROR_INVALID_DATA);
            return INVALID_HANDLE_VALUE;
        }
    }
    return file;
}

static int packLogLoad(int drive, Q epoch, Q generation, PackChanges *changes) {
    HANDLE file = packLogFile(drive, 0);
    if (file == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_NOT_FOUND;
    int ok = packChangesRead(file, epoch, generation, changes);
    CloseHandle(file);
    return ok;
}

typedef struct {
    HANDLE file;
    PackChanges old;
    Q epoch, sequence;
    U bytes;
} PackLogWriter;

static int packLogBegin(PackLogWriter *writer, int drive, Q epoch, Q generation) {
    writer->file = packLogFile(drive, 1);
    writer->epoch = epoch;
    if (writer->file == INVALID_HANDLE_VALUE) return 0;
    if (!packChangesRead(writer->file, epoch, generation, &writer->old)) return 0;
    writer->sequence = max(generation, writer->old.lastSequence);
    writer->bytes = writer->old.valid;
    LARGE_INTEGER at = {.QuadPart = writer->bytes};
    return SetFilePointerEx(writer->file, at, NULL, FILE_BEGIN) && (!writer->old.torn || SetEndOfFile(writer->file));
}

static int packLogPut(PackLogWriter *writer, U flags, U id, U parent, Q size, U changed, const WCHAR *name) {
    BYTE raw[sizeof(PackChange) + 1200] = {0};
    PackChange *frame = (void *)raw;
    int empty = flags == PACK_LOG_DELETE || flags == PACK_LOG_CURSOR;
    int bytes = empty ? 0 : WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
        name, -1, (char *)(frame + 1), 1200, NULL, NULL);
    if (!empty && !bytes) return 0;
    *frame = (PackChange){PACK_LOG_MAGIC, sizeof(*frame) + bytes, 0, flags, writer->epoch,
                          writer->sequence + 1, size, id, parent, changed};
    frame->seal = packChangeSeal(frame);
    DWORD written = 0;
    if (!packChangeValid(frame)) { SetLastError(ERROR_INVALID_DATA); return 0; }
    if (frame->bytes > PACK_LOG_LIMIT - writer->bytes) { SetLastError(ERROR_BUFFER_OVERFLOW); return 0; }
    if (!WriteFile(writer->file, frame, frame->bytes, &written, NULL) || written != frame->bytes) return 0;
    writer->sequence = frame->sequence;
    writer->bytes += written;
    return 1;
}

static int packLogEnd(PackLogWriter *writer, int written) {
    int changed = writer->bytes != writer->old.valid || writer->old.torn;
    int ok = written && (!changed || FlushFileBuffers(writer->file));
    DWORD error = GetLastError();
    packChangesClose(&writer->old);
    if (writer->file != INVALID_HANDLE_VALUE) CloseHandle(writer->file);
    if (!ok) SetLastError(error);
    return ok;
}

static int packLogAppend(int drive, Q epoch, Q generation, U flags, U id, U parent, Q size, U changed, const WCHAR *name) {
    PackLogWriter writer = {0};
    int ok = packLogBegin(&writer, drive, epoch, generation) && packLogPut(&writer, flags, id, parent, size, changed, name);
    return packLogEnd(&writer, ok);
}

static void packLogDiscard(int drive, Q epoch, Q generation) {
    HANDLE source = packLogFile(drive, 1);
    if (source == INVALID_HANDLE_VALUE) return;
    PackChanges current = {0};
    int ok = packChangesRead(source, epoch, generation, &current);
    U start = 0;
    while (ok && start < current.valid) {
        const PackChange *frame = (const void *)(current.body + start);
        if (frame->sequence > generation) break;
        start += frame->bytes;
    }
    if (ok && start == current.valid) {
        LARGE_INTEGER zero = {0};
        if (SetFilePointerEx(source, zero, NULL, FILE_BEGIN) && SetEndOfFile(source)) FlushFileBuffers(source);
    }
    CloseHandle(source);
    if (ok && start && start < current.valid) {
        WCHAR stage[660], target[660];
        packPath(drive, stage, len(stage), L".changes-pending");
        packPath(drive, target, len(target), L".changes");
        HANDLE file = CreateFileW(stage, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_ALWAYS,
                                  FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
        if (file != INVALID_HANDLE_VALUE) {
            BY_HANDLE_FILE_INFORMATION info;
            DWORD written = 0, bytes = current.valid - start;
            int owned = GetFileInformationByHandle(file, &info) && info.nNumberOfLinks == 1 &&
                        !(info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY));
            ok = owned && SetEndOfFile(file) && WriteFile(file, current.body + start, bytes, &written, NULL) &&
                 written == bytes && FlushFileBuffers(file);
            CloseHandle(file);
            if (ok) ok = MoveFileExW(stage, target, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
            if (owned && !ok) DeleteFileW(stage);
        }
    }
    packChangesClose(&current);
}
