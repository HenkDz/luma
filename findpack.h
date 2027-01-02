// A generation contains names, search metadata, and the last durable journal cursor.
#include <bcrypt.h>
#include <io.h>
#include <fcntl.h>

#define PACK_MAGIC 0x334b434150414d55ull
#define PACK_EPOCH_MAGIC 0x344b434150414d55ull
#define PACK_LIMIT 64000000u
#define PACK_WORDS 8u
#define PACK_DELTA_LIMIT 65536u
#define PACK_PARENT_BITS 26
#define PACK_PARENT_MASK ((1u << PACK_PARENT_BITS) - 1)

typedef struct {
    Q magic, bytes, names, generation, epoch;
    Q journal, cursor;
    U count, lastId, volume, coverage;
    BYTE seal[32];
} PackHeader;
#pragma pack(push, 1)
typedef struct {
    U offset, parent;
    Q size;
    U changed;
    BYTE flags;
} PackRow;
#pragma pack(pop)
enum { PACK_DIR = 1, PACK_ORIGINAL = 2, PACK_FAMILY_SHIFT = 2, PACK_CASE = 64 };
static U packFamily(const PackRow *row) { return (row->flags >> PACK_FAMILY_SHIFT) & 15; }
static const void *packNameTail(const char *folded, const char *name, BYTE bits[150], size_t *bytes, BYTE *flags) {
    *bytes = 0;
    if (!strcmp(folded, name)) return NULL;
    *flags |= PACK_ORIGINAL;
    *bytes = strlen(name) + 1;
    if (*bytes > 1200 || strlen(folded) + 1 != *bytes) return name;
    memset(bits, 0, 150);
    for (size_t i = 0; i + 1 < *bytes; i++) {
        if (name[i] == folded[i]) continue;
        if (name[i] < 'A' || name[i] > 'Z' || folded[i] != name[i] + ('a' - 'A')) return name;
        bits[i / 8] |= 1u << (i % 8);
    }
    *flags |= PACK_CASE;
    *bytes = (*bytes + 6) / 8;
    return bits;
}
static U packParent(const PackRow *row) { return row->parent & PACK_PARENT_MASK; }
static U packExtCode(const char *ext, size_t bytes) {
    U hash = 2166136261u;
    for (size_t i = 0; i < bytes; i++)
        hash = (hash ^ (BYTE)ext[i]) * 16777619u;
    return (hash >> PACK_PARENT_BITS) & 63u;
}
typedef struct { U hash, position; } PackDirectoryKey;
typedef struct { U parent, first; } PackDirectorySpan;
typedef struct PackMapping PackMapping;
typedef struct {
    const PackHeader *header;
    const Q *ids;
    const U *ranks;
    const PackRow *rows;
    const char *names;
    BY_HANDLE_FILE_INFORMATION key;
    PackDirectoryKey *keys;
    U keyCount;
    PackDirectorySpan *spans;
    U spanCount;
    PackMapping *mapping;
} PackView;
struct PackMapping { PackView view; int drive, users; };
static PackMapping *packMappings[26];
static SRWLOCK packMapGate[26];
static PackView packViews[26];
static volatile LONG packBad[26];
static SRWLOCK packLiveGate[26];
static volatile LONG packObserving;

static U packBlocks(U lastId) { return lastId / (64 * PACK_WORDS) + 1; }
static Q packRowsAt(U lastId) {
    return sizeof(PackHeader) + (Q)packBlocks(lastId) * (sizeof(U) + PACK_WORDS * sizeof(Q));
}
static U packOnes(Q n) {
    n -= (n >> 1) & 0x5555555555555555ull;
    n = (n & 0x3333333333333333ull) + ((n >> 2) & 0x3333333333333333ull);
    return (U)((((n + (n >> 4)) & 0x0f0f0f0f0f0f0f0full) * 0x0101010101010101ull) >> 56);
}
static U packRowId(const Q *ids, const U *ranks, U id) {
    U word = id / 64, bit = id % 64;
    Q mask = 1ull << bit;
    if (!(ids[word] & mask))
        return UINT32_MAX;
    U block = word / PACK_WORDS, rank = ranks[block];
    for (U i = block * PACK_WORDS; i < word; i++)
        rank += packOnes(ids[i]);
    return rank + packOnes(ids[word] & (mask - 1));
}
static U packIndexForId(const PackView *view, U id) {
    if (id >= view->header->lastId) return UINT32_MAX;
    return view->header->count == view->header->lastId ? id : packRowId(view->ids, view->ranks, id + 1);
}
static U packIdForIndex(const PackView *view, U index) {
    if (view->header->count == view->header->lastId) return index;
    U lo = 0, hi = packBlocks(view->header->lastId);
    while (lo + 1 < hi) {
        U mid = lo + (hi - lo) / 2;
        if (view->ranks[mid] <= index) lo = mid;
        else hi = mid;
    }
    U remaining = index - view->ranks[lo];
    for (U word = lo * PACK_WORDS; word < (lo + 1) * PACK_WORDS; word++) {
        Q bits = view->ids[word];
        U count = packOnes(bits);
        if (remaining >= count) {
            remaining -= count;
            continue;
        }
        while (remaining--) bits &= bits - 1;
        return word * 64 + (U)__builtin_ctzll(bits) - 1;
    }
    return UINT32_MAX;
}
static void packPath(int drive, WCHAR *out, int cap, const WCHAR *suffix) {
    swprintf(out, cap, L"%ls\\%c%ls", findHome, 'A' + drive, suffix);
}
static int packSingleFile(HANDLE file) {
    BY_HANDLE_FILE_INFORMATION info;
    return GetFileInformationByHandle(file, &info) && info.nNumberOfLinks == 1 &&
           !(info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY));
}
#include "findlog.h"
static int packSeal(const PackHeader *header, const BYTE *body, BYTE *out) {
    BCRYPT_ALG_HANDLE algorithm = NULL;
    BCRYPT_HASH_HANDLE hash = NULL;
    Q bytes = header->bytes - sizeof(*header);
    int ok = bytes <= UINT32_MAX &&
             BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, NULL, 0) >= 0 &&
             BCryptCreateHash(algorithm, &hash, NULL, 0, NULL, 0, 0) >= 0 &&
             BCryptHashData(hash, (BYTE *)header, offsetof(PackHeader, seal), 0) >= 0 &&
             BCryptHashData(hash, (BYTE *)body, (ULONG)bytes, 0) >= 0 &&
             BCryptFinishHash(hash, out, sizeof(header->seal), 0) >= 0;
    if (hash)
        BCryptDestroyHash(hash);
    if (algorithm)
        BCryptCloseAlgorithmProvider(algorithm, 0);
    return ok;
}
static void packClose(PackView *view) {
    PackMapping *mapping = view->mapping;
    if (mapping) {
        int drive = mapping->drive;
        AcquireSRWLockExclusive(packMapGate + drive);
        int last = !--mapping->users;
        if (last && packMappings[drive] == mapping) packMappings[drive] = NULL;
        ReleaseSRWLockExclusive(packMapGate + drive);
        if (last) {
            UnmapViewOfFile(mapping->view.header);
            free(mapping);
        }
    }
    free(view->keys);
    free(view->spans);
    *view = (PackView){0};
}
static int packSameFile(const BY_HANDLE_FILE_INFORMATION *a, const BY_HANDLE_FILE_INFORMATION *b) {
    return a->dwVolumeSerialNumber == b->dwVolumeSerialNumber &&
           a->nFileIndexLow == b->nFileIndexLow && a->nFileIndexHigh == b->nFileIndexHigh &&
           findTicks(a->ftLastWriteTime) == findTicks(b->ftLastWriteTime) &&
           a->nFileSizeLow == b->nFileSizeLow && a->nFileSizeHigh == b->nFileSizeHigh;
}
static int packValidate(PackView *view, const PackHeader *header, Q bytes, int checked) {
    if (bytes < sizeof(*header) || (header->magic != PACK_MAGIC && header->magic != PACK_EPOCH_MAGIC) ||
        (header->magic == PACK_EPOCH_MAGIC && !header->epoch) || header->bytes != bytes ||
        bytes > UINT32_MAX || !header->count || !header->lastId || header->lastId > PACK_LIMIT ||
        header->count > header->lastId || (!header->journal && header->cursor) ||
        header->names != packRowsAt(header->lastId) + (Q)header->count * sizeof(PackRow) ||
        header->names + 33 > bytes)
        return 0;
    BYTE seal[32];
    if (!checked && (!packSeal(header, (const BYTE *)(header + 1), seal) || memcmp(seal, header->seal, sizeof(seal))))
        return 0;
    U blocks = packBlocks(header->lastId);
    const Q *ids = (const Q *)(header + 1);
    const U *ranks = (const U *)(ids + blocks * PACK_WORDS);
    const PackRow *rows = (const PackRow *)((const BYTE *)header + packRowsAt(header->lastId));
    const char *names = (const char *)header + header->names;
    U rank = 0;
    if (checked) goto attach;
    for (U block = 0; block < blocks; block++) {
        if (ranks[block] != rank)
            return 0;
        for (U word = block * PACK_WORDS; word < (block + 1) * PACK_WORDS; word++)
            rank += packOnes(ids[word]);
    }
    if (rank != header->count || (ids[0] & 1) || !(rows[0].flags & PACK_DIR) || rows[0].parent != UINT32_MAX)
        return 0;
    Q namesBytes = bytes - header->names - 32;
    for (U i = 0; i < header->count; i++) {
        const PackRow *r = rows + i;
        Q end = i + 1 < header->count ? rows[i + 1].offset : namesBytes;
        U parent = packParent(r);
        if (end > namesBytes || r->offset >= end || (i && (parent >= header->count ||
            parent == i || !(rows[parent].flags & PACK_DIR))) ||
            packFamily(r) >= FAMILIES || (!(r->flags & PACK_CASE) && names[end - 1]))
            return 0;
        const char *first = memchr(names + r->offset, 0, (size_t)(end - r->offset));
        if (!first || first == names + r->offset ||
            (!!(r->flags & PACK_ORIGINAL) != (first + 1 < names + end)))
            return 0;
        if (r->flags & PACK_CASE) {
            size_t chars = first - (names + r->offset);
            if (chars >= 1200 || (Q)(names + end - first - 1) != (chars + 7) / 8) return 0;
        }
    }
attach:
    view->header = header;
    view->ids = ids;
    view->ranks = ranks;
    view->rows = rows;
    view->names = names;
    return 1;
}
static HANDLE packSource(int drive) {
    WCHAR file[660];
    packPath(drive, file, len(file), L".packed");
    return CreateFileW(file, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                       FILE_FLAG_OPEN_REPARSE_POINT, NULL);
}
static PackMapping *packMap(HANDLE h, int drive, const BY_HANDLE_FILE_INFORMATION *key, int checked) {
    HANDLE map = CreateFileMappingW(h, NULL, PAGE_READONLY, 0, 0, NULL);
    const PackHeader *header = map ? MapViewOfFile(map, FILE_MAP_READ, 0, 0, 0) : NULL;
    if (map)
        CloseHandle(map);
    Q bytes = ((Q)key->nFileSizeHigh << 32) | key->nFileSizeLow;
    PackMapping *shared = header ? calloc(1, sizeof(*shared)) : NULL;
    if (!shared || !packValidate(&shared->view, header, bytes, checked)) {
        if (header)
            UnmapViewOfFile(header);
        free(shared);
        return NULL;
    }
    shared->drive = drive;
    shared->users = 1;
    shared->view.key = *key;
    shared->view.mapping = shared;
    return shared;
}
// Maps the snapshot this process just wrote and checked, before it is published, so that nobody waits for a second check.
static int packOpenStage(int drive, const WCHAR *stage, PackView *view) {
    HANDLE h = CreateFileW(stage, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                           FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    BY_HANDLE_FILE_INFORMATION key;
    PackMapping *own = h != INVALID_HANDLE_VALUE && GetFileInformationByHandle(h, &key) ? packMap(h, drive, &key, 1) : NULL;
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    if (own) *view = own->view;
    return own != NULL;
}
static int packOpen(int drive, PackView *view) {
    HANDLE h = packSource(drive);
    if (h == INVALID_HANDLE_VALUE) {
        packClose(view);
        return 0;
    }
    BY_HANDLE_FILE_INFORMATION key;
    if (!GetFileInformationByHandle(h, &key) ||
        key.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) {
        CloseHandle(h);
        packClose(view);
        return 0;
    }
    if (view->header && packSameFile(&view->key, &key)) {
        CloseHandle(h);
        return 1;
    }
    packClose(view);
    AcquireSRWLockExclusive(packMapGate + drive);
    PackMapping *shared = packMappings[drive];
    if (shared && packSameFile(&shared->view.key, &key)) {
        *view = shared->view;
        shared->users++;
        ReleaseSRWLockExclusive(packMapGate + drive);
        CloseHandle(h);
        return 1;
    }
    shared = packMap(h, drive, &key, 0);
    CloseHandle(h);
    if (!shared) {
        ReleaseSRWLockExclusive(packMapGate + drive);
        InterlockedExchange(packBad + drive, 1);
        return 0;
    }
    *view = shared->view;
    packMappings[drive] = shared;
    ReleaseSRWLockExclusive(packMapGate + drive);
    return 1;
}

// Another process can replace the pack between our mapping it and opening its remaining edits.
static int packReadChanges(int drive, PackView *view, PackChanges *changes, int observing) {
    for (int attempt = 0; attempt < 3; attempt++) {
        int ok = packLogLoad(drive, view->header, changes);
        if (!observing) return ok;
        BY_HANDLE_FILE_INFORMATION key;
        HANDLE file = packSource(drive);
        int same = file != INVALID_HANDLE_VALUE && GetFileInformationByHandle(file, &key) &&
                   packSameFile(&view->key, &key);
        if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
        if (same) return ok;
        packChangesClose(changes);
        if (!packOpen(drive, view)) return 0;
    }
    return 0;
}

#ifdef LUMA_TEST
static int packTrack(sqlite3 *s) {
    sqlite3_stmt *version = findPrepare(s, "PRAGMA user_version;");
    int current = sqlite3_step(version) == SQLITE_ROW && sqlite3_column_int(version, 0) == 1;
    sqlite3_finalize(version);
    if (current)
        return 1;
    return findSQL(s, "BEGIN IMMEDIATE;"
        "CREATE TABLE IF NOT EXISTS pack_clock(id INTEGER PRIMARY KEY CHECK(id=1),seq INTEGER NOT NULL,"
        " floor INTEGER NOT NULL,epoch INTEGER NOT NULL);"
        "INSERT OR IGNORE INTO pack_clock VALUES(1,0,0,random());"
        "CREATE TABLE IF NOT EXISTS pack_events(id INTEGER PRIMARY KEY,seq INTEGER NOT NULL);"
        "CREATE INDEX IF NOT EXISTS pack_sequence ON pack_events(seq);"
        "DROP TRIGGER IF EXISTS pack_insert; DROP TRIGGER IF EXISTS pack_delete; DROP TRIGGER IF EXISTS pack_change;"
        "CREATE TRIGGER pack_insert AFTER INSERT ON entry BEGIN"
        " UPDATE pack_clock SET seq=seq+1;"
        " INSERT INTO pack_events SELECT new.id,seq FROM pack_clock WHERE id=1"
        " ON CONFLICT(id) DO UPDATE SET seq=excluded.seq; END;"
        "CREATE TRIGGER pack_delete AFTER DELETE ON entry BEGIN"
        " UPDATE pack_clock SET seq=seq+1;"
        " INSERT INTO pack_events SELECT old.id,seq FROM pack_clock WHERE id=1"
        " ON CONFLICT(id) DO UPDATE SET seq=excluded.seq; END;"
        "CREATE TRIGGER pack_change AFTER UPDATE OF size,changed,dir,path ON entry"
        " WHEN old.size<>new.size OR old.changed<>new.changed OR old.dir<>new.dir OR old.path IS NOT new.path BEGIN"
        " UPDATE pack_clock SET seq=seq+1;"
        " INSERT INTO pack_events SELECT new.id,seq FROM pack_clock WHERE id=1"
        " ON CONFLICT(id) DO UPDATE SET seq=excluded.seq; END;"
        "PRAGMA user_version=1; COMMIT;");
}
static int packClock(sqlite3 *s, Q *seq, Q *floor, U *volume, Q *epoch) {
    sqlite3_stmt *q = findPrepare(s, "SELECT seq,floor,serial,epoch FROM pack_clock CROSS JOIN volume;");
    int ok = q && sqlite3_step(q) == SQLITE_ROW;
    if (ok) {
        *seq = sqlite3_column_int64(q, 0);
        *floor = sqlite3_column_int64(q, 1);
        *volume = (U)sqlite3_column_int64(q, 2);
        *epoch = sqlite3_column_int64(q, 3);
    }
    sqlite3_finalize(q);
    return ok;
}
#endif
#ifdef LUMA_TEST
static size_t packTestWritable = SIZE_MAX;
#endif
static int packPut(FILE *file, const void *data, size_t bytes) {
#ifdef LUMA_TEST
    if (packTestWritable != SIZE_MAX) {
        if (bytes > packTestWritable) {
            SetLastError(ERROR_DISK_FULL);
            return 0;
        }
        packTestWritable -= bytes;
    }
#endif
    return fwrite(data, 1, bytes, file) == bytes;
}
typedef struct {
    WCHAR stage[660], target[660];
    FILE *names, *rows;
    int owns, sumFolders;
} PackOutput;
static FILE *packStream(HANDLE file, int writingOnly) {
    if (file == INVALID_HANDLE_VALUE) return NULL;
    int fd = _open_osfhandle((intptr_t)file, _O_BINARY | (writingOnly ? _O_WRONLY : _O_RDWR));
    if (fd < 0) {
        CloseHandle(file);
        return NULL;
    }
    FILE *out = _fdopen(fd, writingOnly ? "wb" : "w+b");
    if (out) setvbuf(out, NULL, _IOFBF, 256 * 1024);
    else _close(fd);
    return out;
}
static void packStage(int drive, WCHAR *out, int cap) {
    swprintf(out, cap, L"%ls\\%c-%lu-%llu.pending", findHome, 'A' + drive,
             GetCurrentProcessId(), GetTickCount64());
}
static int packOutputOpen(PackOutput *out, int drive, PackHeader *h, const Q *ids, const U *ranks) {
    packPath(drive, out->target, len(out->target), L".packed");
    packStage(drive, out->stage, len(out->stage));
    DWORD share = FILE_SHARE_READ | FILE_SHARE_WRITE;
    HANDLE a = CreateFileW(out->stage, GENERIC_READ | GENERIC_WRITE, share, NULL, CREATE_NEW,
                           FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (a == INVALID_HANDLE_VALUE) return 0;
    if (!packSingleFile(a)) {
        CloseHandle(a);
        return 0;
    }
    out->owns = 1;
    HANDLE b = ReOpenFile(a, GENERIC_WRITE, share, 0);
    out->names = packStream(a, 0);
    out->rows = packStream(b, 1);
    h->names = packRowsAt(h->lastId) + (Q)h->count * sizeof(PackRow);
    U blocks = packBlocks(h->lastId);
    return out->names && out->rows && !_fseeki64(out->names, h->names, SEEK_SET) &&
           packPut(out->rows, h, sizeof(*h)) && packPut(out->rows, ids, (size_t)blocks * PACK_WORDS * sizeof(*ids)) &&
           packPut(out->rows, ranks, (size_t)blocks * sizeof(*ranks));
}
static int packSumFolders(PackRow *rows, U count) {
    int ordered = 1;
    for (U i = 0; i < count; i++) {
        if (rows[i].flags & PACK_DIR) rows[i].size = 0;
        if (i) {
            U parent = packParent(rows + i);
            if (parent >= count || !(rows[parent].flags & PACK_DIR)) return 0;
            ordered &= parent < i;
        }
    }
    if (ordered) {
        for (U i = count - 1; i; i--) rows[packParent(rows + i)].size += rows[i].size;
        return 1;
    }
    // Imported rows can refer to a parent with a later ID.
    U *children = calloc(count, sizeof(*children));
    if (!children) return 0;
    for (U i = 1; i < count; i++) children[packParent(rows + i)]++;
    U summed = 0;
    for (U i = 1; i < count; i++) {
        for (U at = i; at && !children[at];) {
            U parent = packParent(rows + at);
            rows[parent].size += rows[at].size;
            children[at] = UINT32_MAX;
            children[parent]--;
            summed++;
            at = parent;
        }
    }
    free(children);
    return summed == count - 1;
}

static int packOutputFinish(PackOutput *out, PackHeader *h, U offset, int ok) {
    if (ok) {
        BYTE pad[32] = {0};
        h->bytes = h->names + offset + sizeof(pad);
        ok = !fflush(out->rows) && packPut(out->names, pad, sizeof(pad)) && !fflush(out->names);
        HANDLE file = (HANDLE)_get_osfhandle(_fileno(out->names));
        HANDLE map = ok ? CreateFileMappingW(file, NULL, PAGE_READWRITE, 0, 0, NULL) : NULL;
        BYTE *view = map ? MapViewOfFile(map, FILE_MAP_WRITE, 0, 0, 0) : NULL;
        ok = view && (!out->sumFolders || packSumFolders((PackRow *)(view + packRowsAt(h->lastId)), h->count)) &&
             packSeal(h, view + sizeof(*h), h->seal);
        if (ok) {
            PackView checked = {0};
            memcpy(view, h, sizeof(*h));
            ok = packValidate(&checked, (PackHeader *)view, h->bytes, 0) && FlushViewOfFile(view, 0) && FlushFileBuffers(file);
        }
        if (view) UnmapViewOfFile(view);
        if (map) CloseHandle(map);
    }
    if (out->rows && fclose(out->rows)) ok = 0;
    if (out->names && fclose(out->names)) ok = 0;
    return ok;
}
static int packOutputSwap(const PackOutput *out, int ok) {
    ok = ok && !findClosing && MoveFileExW(out->stage, out->target, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    if (out->owns && !ok) DeleteFileW(out->stage);
    return ok;
}
static int packExport(int drive, sqlite3 *s, int legacy) {
    PackHeader h = {.magic = PACK_MAGIC};
    Q floor = 0;
    int ok = findSQL(s, "BEGIN;");
    if (ok && legacy) {
        int partial = 0;
        sqlite3_stmt *serial = findPrepare(s, "SELECT serial FROM volume;");
        ok = findCoverage(s, &partial) && serial && sqlite3_step(serial) == SQLITE_ROW;
        if (ok) {
            h.volume = (U)sqlite3_column_int64(serial, 0);
            h.coverage = partial ? 0x80000000u : 0;
        }
        sqlite3_finalize(serial);
        sqlite3_stmt *journal = findPrepare(s, "SELECT id,next FROM journal;");
        if (journal && sqlite3_step(journal) == SQLITE_ROW) {
            h.journal = (Q)sqlite3_column_int64(journal, 0);
            h.cursor = h.journal ? (Q)sqlite3_column_int64(journal, 1) : 0;
        }
        sqlite3_finalize(journal);
#ifndef LUMA_TEST
        ok = ok && BCryptGenRandom(NULL, (BYTE *)&h.epoch, sizeof(h.epoch), BCRYPT_USE_SYSTEM_PREFERRED_RNG) >= 0 && h.epoch;
#endif
    }
#ifdef LUMA_TEST
    else if (ok)
        ok = packClock(s, &h.generation, &floor, &h.volume, &h.epoch);
#endif
    sqlite3_stmt *q = findPrepare(s, "SELECT count(*),max(id) FROM entry;");
    if (q && sqlite3_step(q) == SQLITE_ROW) {
        h.count = (U)sqlite3_column_int64(q, 0);
        sqlite3_int64 maxId = sqlite3_column_int64(q, 1);
        if (maxId > 0 && maxId <= PACK_LIMIT)
            h.lastId = (U)maxId;
    }
    sqlite3_finalize(q);
    U blocks = packBlocks(h.lastId);
    Q *ids = calloc((size_t)blocks * PACK_WORDS, sizeof(*ids));
    U *ranks = calloc(blocks, sizeof(*ranks));
    q = findPrepare(s, "SELECT id FROM entry ORDER BY id;");
    ok = ok && h.count && h.lastId && ids && ranks && q;
    int step = SQLITE_DONE;
    while (ok && (step = sqlite3_step(q)) == SQLITE_ROW && !findClosing) {
        U id = (U)sqlite3_column_int64(q, 0);
        if (!id || id > h.lastId)
            ok = 0;
        else
            ids[id / 64] |= 1ull << (id % 64);
    }
    ok = ok && step == SQLITE_DONE && !findClosing;
    sqlite3_finalize(q);
    U rank = 0;
    for (U block = 0; ok && block < blocks; block++) {
        ranks[block] = rank;
        for (U word = block * PACK_WORDS; word < (block + 1) * PACK_WORDS; word++)
            rank += packOnes(ids[word]);
    }
    ok = ok && rank == h.count;
    PackOutput out = {0};
    ok = ok && packOutputOpen(&out, drive, &h, ids, ranks);
    q = findPrepare(s, "SELECT parent,name,label,size,changed,dir FROM entry ORDER BY id;");
    U offset = 0, count = 0;
    ok = ok && q;
    while (ok && (step = sqlite3_step(q)) == SQLITE_ROW && !findClosing) {
        U parent = (U)sqlite3_column_int64(q, 0);
        const char *name = (const char *)sqlite3_column_text(q, 1), *folded = (const char *)sqlite3_column_text(q, 2);
        size_t n = name ? strlen(name) + 1 : 0, f = folded ? strlen(folded) + 1 : 0;
        int dir = sqlite3_column_int(q, 5);
        if (n < 2 || f < 2 || (Q)offset + n + f + h.names + 32 > UINT32_MAX ||
            parent > h.lastId) {
            ok = 0;
            break;
        }
        U p = parent ? packRowId(ids, ranks, parent) : UINT32_MAX;
        if (count && p == UINT32_MAX) {
            ok = 0;
            break;
        }
        const char *dot = strrchr(folded, '.');
        if (count && !dir && dot && dot != folded && dot[1])
            p |= packExtCode(dot + 1, strlen(dot + 1)) << PACK_PARENT_BITS;
        PackRow row = {offset, p, sqlite3_column_int64(q, 3), (U)sqlite3_column_int64(q, 4),
                       (BYTE)((dir ? PACK_DIR : 0) | (familyOf(dot && dot != folded ? dot + 1 : "") << PACK_FAMILY_SHIFT))};
        BYTE bits[150];
        size_t tail;
        const void *extra = packNameTail(folded, name, bits, &tail, &row.flags);
        ok = packPut(out.rows, &row, sizeof(row)) && packPut(out.names, folded, f) &&
             (!tail || packPut(out.names, extra, tail));
        offset += (U)(f + tail);
        count++;
    }
    ok = ok && step == SQLITE_DONE && count == h.count && !findClosing;
    sqlite3_finalize(q);
    findSQL(s, "ROLLBACK;");
    free(ids);
    free(ranks);
    ok = packOutputFinish(&out, &h, offset, ok);
#ifdef LUMA_TEST
    if (ok && legacy && GetEnvironmentVariableW(L"LUMA_TEST_IMPORT_PAUSE", NULL, 0) > 1) {
        puts("import ready before swap");
        fflush(stdout);
        Sleep(60000);
    }
#endif
    return packOutputSwap(&out, ok);
}
#ifdef LUMA_TEST
static int packPublish(int drive, sqlite3 *s) { return packExport(drive, s, 0); }

static DWORD WINAPI packMaintain(void *unused) {
    double next[26] = {0};
    for (int drive = 0; !findClosing; drive = (drive + 1) % 26) {
        if ((findState[drive] == FIND_READY || findState[drive] == FIND_PARTIAL) && now() >= next[drive]) {
            next[drive] = now() + 10000;
            sqlite3 *s = findOpen(drive, 1);
            if (s) {
                sqlite3_progress_handler(s, 4096, findAbort, NULL);
                Q seq, floor, epoch;
                U volume;
                int clocks = packClock(s, &seq, &floor, &volume, &epoch);
                if (!clocks)
                    clocks = packTrack(s) && packClock(s, &seq, &floor, &volume, &epoch);
                WCHAR path[660];
                packPath(drive, path, len(path), L".packed");
                int rebuild = GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES || InterlockedExchange(packBad + drive, 0);
                if (clocks && !rebuild) {
                    sqlite3_stmt *count = findPrepare(s, "SELECT count(*) FROM pack_events;");
                    rebuild = sqlite3_step(count) == SQLITE_ROW && sqlite3_column_int(count, 0) >= 8192;
                    sqlite3_finalize(count);
                }
                if (clocks && rebuild) {
                    if (packPublish(drive, s)) {
                        // A reader still holding the prior generation falls back when it sees the new floor.
                        sqlite3_stmt *prune = findPrepare(s, "DELETE FROM pack_events WHERE seq<=?;");
                        sqlite3_stmt *advance = findPrepare(s, "UPDATE pack_clock SET floor=max(floor,?);");
                        sqlite3_bind_int64(prune, 1, seq);
                        sqlite3_bind_int64(advance, 1, seq);
                        if (!findSQL(s, "BEGIN IMMEDIATE;") || !findWrite(prune) || !findWrite(advance) ||
                            !findSQL(s, "COMMIT;"))
                            findSQL(s, "ROLLBACK;");
                        sqlite3_finalize(prune);
                        sqlite3_finalize(advance);
                        PostMessageW(app, FIND_CHANGED, 0, 0);
                    } else
                        InterlockedExchange(packBad + drive, 1);
                }
                sqlite3_close(s);
            }
        }
        Sleep(35);
    }
    return 0;
}
#endif

static int packContainsScalar(const char *name, size_t n, const char *word, size_t length) {
    if (n < length)
        return 0;
    for (const char *end = name + n - length + 1; name < end;) {
        const char *at = memchr(name, *word, end - name);
        if (!at)
            return 0;
        if (!memcmp(at, word, length))
            return 1;
        name = at + 1;
    }
    return 0;
}
#if defined(__x86_64__) || defined(_M_X64)
#include <immintrin.h>
__attribute__((target("avx2")))
static int packContainsVector(const char *name, size_t n, const char *word, size_t length) {
    if (n < length)
        return 0;
    const __m256i first = _mm256_set1_epi8(*word), last = _mm256_set1_epi8(word[length - 1]);
    for (size_t offset = 0, end = n - length + 1; offset < end; offset += 32) {
        const char *p = name + offset;
        __m256i x = _mm256_loadu_si256((const __m256i *)p);
        __m256i z = _mm256_loadu_si256((const __m256i *)(p + length - 1));
        U mask = (U)_mm256_movemask_epi8(_mm256_and_si256(_mm256_cmpeq_epi8(x, first), _mm256_cmpeq_epi8(z, last)));
        if (end - offset < 32)
            mask &= (1u << (end - offset)) - 1;
        while (mask) {
            U bit = __builtin_ctz(mask);
            if (!memcmp(p + bit, word, length))
                return 1;
            mask &= mask - 1;
        }
    }
    return 0;
}
#endif

typedef struct {
    const char *text;
    size_t length;
    int kind;
    Q limit;
    U families;
} PackTerm;
typedef struct {
    FindFilter filter;
    PackTerm terms[512];
    char text[9600], rank[4400], seed[4400];
    Q extensions;
    int complex, paths, order, reverse, direction, hasExtension;
    int (*contains)(const char *, size_t, const char *, size_t);
    FindRow anchor;
} PackQuery;
typedef struct {
    FindRow row;
    const char *folded;
} PackHit;
typedef struct {
    const PackView *view;
    const PackQuery *query;
    const PackChanges *changes;
    const BYTE *skip, *area;
    const LONG *serial;
    U from, to;
    PackHit hit[FIND_PAGE];
    U count;
    Q total;
    int more, error, drive;
} PackLane;

static void packPlan(PackQuery *plan, const FindFilter *f, int order, int reverse, const FindAnchor *anchor) {
    plan->filter = *f;
    plan->contains = packContainsScalar;
#if defined(__x86_64__) || defined(_M_X64)
    if (IsProcessorFeaturePresent(PF_AVX2_INSTRUCTIONS_AVAILABLE))
        plan->contains = packContainsVector;
#endif
    plan->order = order;
    plan->reverse = reverse;
    plan->direction = anchor->pageDirection;
    plan->extensions = UINT64_MAX;
    plan->anchor = (FindRow){(WCHAR *)anchor->name, (WCHAR *)anchor->folder, anchor->size, anchor->changed, 0, anchor->rank};
    WideCharToMultiByte(CP_UTF8, 0, f->rank, -1, plan->rank, len(plan->rank), NULL, NULL);
    WideCharToMultiByte(CP_UTF8, 0, f->pathSeed, -1, plan->seed, len(plan->seed), NULL, NULL);
    char *out = plan->text;
    for (int i = 0; i < f->count; i++) {
        FindTerm t = f->terms[i];
        PackTerm *term = plan->terms + i;
        term->kind = t.kind;
        term->limit = t.limit;
        term->text = out;
        int chars = -1;
        const WCHAR *literal = t.text;
        if (t.kind == FIND_PATTERN) {
            plan->complex = 1;
            chars = 0;
            for (const WCHAR *s = t.text; *s;) {
                if (*s == '*' || *s == '?') {
                    s++;
                    continue;
                }
                int span = (int)wcscspn(s, L"*?");
                if (span > chars) {
                    chars = span;
                    literal = s;
                }
                s += span;
            }
        } else if (t.kind == FIND_PATH || (t.kind == FIND_TYPE && !wcscmp(t.text, L"shared"))) {
            plan->complex = plan->paths = 1;
        } else if (t.kind == FIND_KIND) {
            for (int kind = 0; kind < FAMILIES; kind++) {
                WCHAR name[32];
                swprintf(name, len(name), L"%hs", families[kind].term);
                if (findAmong(t.text, name))
                    term->families |= 1u << kind;
            }
        }
        int room = (int)(plan->text + len(plan->text) - out - 1);
        int n = chars && room > 0 ? WideCharToMultiByte(CP_UTF8, 0, literal, chars, out, room, NULL, NULL) : 0;
        if (n > 0 && chars == -1)
            n--;
        if (room <= 0) {
            term->text = "";
            plan->complex = 1;
        } else {
            out[n] = 0;
            term->length = (size_t)n;
            out += n + 1;
        }
        if (t.kind == FIND_EXT) {
            Q mask = 0;
            for (const char *at = term->text; *at;) {
                size_t span = strcspn(at, ",;");
                if (span)
                    mask |= 1ull << packExtCode(at, span);
                at += span;
                if (*at) at++;
            }
            plan->hasExtension = 1;
            plan->extensions &= mask;
        }
    }
}
static int packAmong(const char *set, const char *name) {
    size_t n = strlen(name);
    for (const char *at = set; n && *at;) {
        size_t span = strcspn(at, ",;");
        if (n == span && !memcmp(at, name, n))
            return 1;
        at += span;
        if (*at) at++;
    }
    return 0;
}
static int packMatch(const PackQuery *q, const PackRow *row, const char *name, size_t bytes) {
    int dir = row->flags & PACK_DIR;
    if (q->filter.directory >= 0 && !!dir != q->filter.directory)
        return 0;
    for (int i = 0; i < q->filter.count; i++) {
        const PackTerm *t = q->terms + i;
        switch (t->kind) {
        case FIND_WORD:
        case FIND_EXCLUDE:
        case FIND_PATTERN:
            if (t->length && q->contains(name, bytes, t->text, t->length) == (t->kind == FIND_EXCLUDE))
                return 0;
            break;
        case FIND_KIND:
            if (dir || !(t->families & (1u << packFamily(row))))
                return 0;
            break;
        case FIND_EXT: {
            const char *dot = strrchr(name, '.');
            if (dir || !dot || dot == name || !packAmong(t->text, dot + 1))
                return 0;
            break;
        }
        case FIND_TYPE:
            if (dir ? strcmp(t->text, "dir") : (strcmp(t->text, "file") && strcmp(t->text, "shared")))
                return 0;
            break;
        case FIND_MIN: if (row->size <= t->limit) return 0; break;
        case FIND_MAX: if (row->size >= t->limit) return 0; break;
        case FIND_OLDER: if (!row->changed || row->changed >= t->limit) return 0; break;
        case FIND_NEWER: if (row->changed < t->limit) return 0; break;
        }
    }
    return 1;
}
static int packRank(const char *name, const char *want) {
    if (!*want)
        return 2;
    while (*want) {
        while (findRankGap((BYTE)*name)) name++;
        if (*name++ != *want++)
            return 2;
    }
    while (findRankGap((BYTE)*name)) name++;
    return *name ? 1 : 0;
}
static const char *packName(const PackView *view, U id, char buffer[1200]) {
    const PackRow *row = view->rows + id;
    const char *fold = view->names + row->offset;
    if (!(row->flags & PACK_ORIGINAL)) return fold;
    size_t chars = strlen(fold);
    const BYTE *tail = (const BYTE *)fold + chars + 1;
    if (!(row->flags & PACK_CASE)) return (const char *)tail;
    memcpy(buffer, fold, chars + 1);
    for (size_t i = 0; i < chars; i++)
        if ((tail[i / 8] & (1u << (i % 8))) && buffer[i] >= 'a' && buffer[i] <= 'z')
            buffer[i] -= 'a' - 'A';
    return buffer;
}
static int packFolderAvailable(const PackView *view, U id, const PackChanges *changes) {
    U limit = min(view->header->count + changes->count, CAP / 2);
    for (U depth = 0; id && depth < limit; depth++) {
        const PackChange *edit = packChangesFind(changes, id);
        if (edit) {
            if (!(edit->flags & PACK_LOG_FOLDER)) return 0;
            id = edit->parent;
        } else {
            U row = packIndexForId(view, id);
            if (row >= view->header->count || !(view->rows[row].flags & PACK_DIR)) return 0;
            id = packIdForIndex(view, packParent(view->rows + row));
        }
    }
    return !id;
}
static WCHAR *packFolder(const PackView *view, U id, int drive, WCHAR buffer[CAP], const PackChanges *changes) {
    WCHAR *at = buffer + CAP - 1;
    *at = 0;
    // Every non-root component is checked again before it can become a Windows path.
    while (id) {
        WCHAR part[300];
        const PackChange *edit = changes ? packChangesFind(changes, id) : NULL;
        U position = changes ? packIndexForId(view, id) : id;
        if (edit ? !(edit->flags & PACK_LOG_FOLDER) :
            (position >= view->header->count || !(view->rows[position].flags & PACK_DIR)))
            return NULL;
        char original[1200];
        const char *leaf = edit ? packChangeName(edit) : packName(view, position, original);
        int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, leaf, -1, part, len(part));
        if (n < 2 || at - buffer < n || wcspbrk(part, L"\\/:") || !wcscmp(part, L".") || !wcscmp(part, L".."))
            return NULL;
        at -= n - 1;
        wmemcpy(at, part, n - 1);
        *--at = '\\';
        if (edit) id = edit->parent;
        else {
            id = packParent(view->rows + position);
            if (changes) id = packIdForIndex(view, id);
        }
    }
    WCHAR normal[4];
    const WCHAR *root = findRoot(drive, normal);
    size_t n = wcslen(root);
    if (*at && root[n - 1] == '\\')
        n--;
    if ((size_t)(at - buffer) < n)
        return NULL;
    at -= n;
    wmemcpy(at, root, n);
    return at;
}
static void packFreeRow(FindRow *row) {
    free(row->name);
    free(row->folder);
}
static void packKeep(PackLane *lane, const FindRow *row, const char *fold) {
    const PackQuery *q = lane->query;
    int sign = q->direction < 0 ? -1 : 1;
    if (q->direction && sign * findCompare(row, &q->anchor, q->order, q->reverse) <= 0)
        return;
    if (lane->count == FIND_PAGE) {
        lane->more = 1;
        if (sign * findCompare(row, &lane->hit[lane->count - 1].row, q->order, q->reverse) >= 0)
            return;
    }
    FindRow own = *row;
    own.name = _wcsdup(row->name);
    own.folder = _wcsdup(row->folder);
    if (!own.name || !own.folder) {
        packFreeRow(&own);
        lane->error = 1;
        return;
    }
    U first = 0, end = lane->count;
    while (first < end) {
        U mid = first + (end - first) / 2;
        if (sign * findCompare(row, &lane->hit[mid].row, q->order, q->reverse) < 0)
            end = mid;
        else
            first = mid + 1;
    }
    U used = lane->count;
    if (used == FIND_PAGE)
        packFreeRow(&lane->hit[--used].row);
    else
        lane->count++;
    memmove(lane->hit + first + 1, lane->hit + first, (used - first) * sizeof(PackHit));
    lane->hit[first] = (PackHit){own, fold};
}
static int packOrdinalAscii(const char *a, const char *b) {
    while (*a || *b) {
        U x = (BYTE)*a++, y = (BYTE)*b++;
        if ((x | y) >= 128)
            return 0;
        if (x >= 'a' && x <= 'z') x -= 'a' - 'A';
        if (y >= 'a' && y <= 'z') y -= 'a' - 'A';
        if (x != y)
            return x < y ? -1 : 1;
    }
    return 0;
}
static int packNoChance(const PackLane *lane, const PackRow *row, const char *name, int rank) {
    const PackQuery *q = lane->query;
    if (lane->count != FIND_PAGE || q->order == 2)
        return 0;
    const PackHit *worst = lane->hit + FIND_PAGE - 1;
    int primary = q->order == 0 ? rank - worst->row.rank :
                  q->order == 3 ? (row->size > worst->row.size) - (row->size < worst->row.size) :
                  q->order == 4 ? (row->changed > worst->row.changed) - (row->changed < worst->row.changed) : 0;
    int reverse = q->reverse ^ (q->direction < 0);
    if (primary)
        return reverse ? primary < 0 : primary > 0;
    int cmp = worst->folded ? packOrdinalAscii(name, worst->folded) : 0;
    return ((q->order == 1 && q->reverse) ^ (q->direction < 0)) ? cmp < 0 : cmp > 0;
}
static BYTE *packArea(const PackView *view, const char *seed) {
    if (!*seed)
        return NULL;
    U count = view->header->count;
    BYTE *area = calloc((count + 7u) / 8u, 1);
    if (!area)
        return NULL;
    size_t n = strlen(seed);
    for (U i = 0; i < count; i++) {
        U at = i;
        for (U depth = 0; at < count && depth < min(count, CAP / 2); depth++) {
            if ((area[at / 8] & (1u << (at % 8))) ||
                !strncmp(view->names + view->rows[at].offset, seed, n)) {
                area[i / 8] |= (BYTE)(1u << (i % 8));
                break;
            }
            U parent = at ? packParent(view->rows + at) : UINT32_MAX;
            // Already-visited ancestors need only their cached bit.
            if (parent < i) {
                if (area[parent / 8] & (1u << (parent % 8)))
                    area[i / 8] |= (BYTE)(1u << (i % 8));
                break;
            }
            at = parent;
        }
    }
    return area;
}
static DWORD WINAPI packScan(void *arg) {
    PackLane *lane = arg;
    const PackView *view = lane->view;
    const PackQuery *q = lane->query;
    FindFilter filter = q->filter;
    filter.lastParent = -1;
    WCHAR folderBuffer[CAP], name[300], folded[300];
    U lastParent = UINT32_MAX, checkedParent = UINT32_MAX;
    int available = 1;
    WCHAR *folder = NULL;
    for (U i = lane->from; i < lane->to; i++) {
        if (!(i % 1024) && findAbort((void *)lane->serial))
            break;
        if ((lane->skip && (lane->skip[i / 8] & (1u << (i % 8)))) ||
            (lane->area && !(lane->area[i / 8] & (1u << (i % 8)))))
            continue;
        const PackRow *r = view->rows + i;
        if (q->hasExtension && ((r->flags & PACK_DIR) || !(q->extensions & (1ull << (r->parent >> PACK_PARENT_BITS)))))
            continue;
        const char *fold = view->names + r->offset;
        size_t n = i + 1 < view->header->count && !(r->flags & PACK_ORIGINAL) ?
                   view->rows[i + 1].offset - r->offset - 1 : strlen(fold);
        if (!packMatch(q, r, fold, n))
            continue;
        U parent = packParent(r);
        if (lane->changes && lane->changes->directories) {
            if (parent != checkedParent) {
                checkedParent = parent;
                available = packFolderAvailable(view, packIdForIndex(view, parent), lane->changes);
            }
            if (!available) continue;
        }
        int rank = packRank(fold, q->rank);
        // A lower-ranked name still matches, but its display path isn't needed on this page.
        if (!q->complex && !q->direction && packNoChance(lane, r, fold, rank)) {
            lane->total++;
            lane->more = 1;
            continue;
        }
        if (lane->changes) parent = packIdForIndex(view, parent);
        if (lastParent != parent) {
            folder = packFolder(view, parent, lane->drive, folderBuffer, lane->changes);
            lastParent = parent;
        }
        if (!folder) continue;
        char original[1200];
        if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, packName(view, i, original), -1, name, len(name))) {
            lane->error = 1;
            break;
        }
        if (q->complex) {
            if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, fold, -1, folded, len(folded))) {
                lane->error = 1;
                break;
            }
            if (!findMatchFields(&filter, folded, folder, r->size, r->changed, r->flags & PACK_DIR, name, parent))
                continue;
        }
        lane->total++;
        FindRow row = {name, folder, r->size, r->changed, r->flags & PACK_DIR, rank};
        packKeep(lane, &row, fold);
    }
    return 0;
}
static void packMerge(FindPage *page, PackLane *lane) {
    if (!lane->query)
        return;
    const PackQuery *q = lane->query;
    page->total += lane->total;
    page->more |= lane->more;
    int sign = q->direction < 0 ? -1 : 1;
    for (U i = 0; i < lane->count; i++) {
        FindRow row = lane->hit[i].row;
        int at = page->count;
        if (at == FIND_PAGE) {
            page->more = 1;
            if (sign * findCompare(&row, page->row + at - 1, q->order, q->reverse) >= 0) {
                packFreeRow(&row);
                continue;
            }
            packFreeRow(page->row + --at);
        } else
            page->count++;
        while (at && sign * findCompare(&row, page->row + at - 1, q->order, q->reverse) < 0) {
            page->row[at] = page->row[at - 1];
            at--;
        }
        row.mark = fileNameMark(row.name, row.dir);
        page->row[at] = row;
    }
}
static int packReadDrive(FindPage *p, FindFilter *f, int drive, int order, int reverse, FindAnchor *anchor) {
#ifdef LUMA_TEST
    PackView *view = packViews + drive;
#else
    PackView mapped = {0};
    PackView *view = &mapped;
#endif
    int standalone = findUsesPacked();
    int observing = packObserving;
    if (standalone) AcquireSRWLockShared(packLiveGate + drive);
    int opened = packOpen(drive, view);
    if (!opened) {
        if (standalone) ReleaseSRWLockShared(packLiveGate + drive);
        return 0;
    }
    int ok = 1, changedPaths = 0;
    PackChanges changes = {0};
    if (standalone)
        ok = !findAbort(&p->serial) && packReadChanges(drive, view, &changes, observing);
    if (!view->header) {
        if (standalone) ReleaseSRWLockShared(packLiveGate + drive);
        return 0;
    }
    U count = view->header->count;
#ifdef LUMA_TEST
    Q generation = view->header->generation;
    sqlite3 *s = standalone ? NULL : findOpen(drive, 0);
    Q seq = 0, floor = 0, epoch = 0;
    U volume = 0;
    if (!standalone && !(s && findSQL(s, "BEGIN;") && packClock(s, &seq, &floor, &volume, &epoch) &&
             seq >= generation && floor <= generation && volume == view->header->volume && epoch == view->header->epoch)) {
        InterlockedExchange(packBad + drive, 1);
        sqlite3_close(s);
        return 0;
    }
    U seen = 0;
    int step = SQLITE_DONE;
#endif
    BYTE *skip = NULL;
    if (standalone) {
        if (ok && changes.count) {
            skip = calloc((count + 7u) / 8u, 1);
            ok = skip != NULL;
        }
        for (U i = 0; ok && i < changes.count; i++) {
            const PackChange *edit = changes.latest[i];
            U position = packIndexForId(view, edit->id);
            if (position < count) {
                skip[position / 8] |= (BYTE)(1u << (position % 8));
                const PackRow *row = view->rows + position;
                if (row->flags & PACK_DIR) {
                    char original[1200];
                    int folder = !!(edit->flags & PACK_LOG_FOLDER);
                    int moved = folder && (edit->parent != packIdForIndex(view, packParent(row)) ||
                        strcmp(packChangeName(edit), packName(view, position, original)));
                    changes.directories |= !folder || moved;
                    changedPaths |= moved;
                }
            }
        }
    }
#ifdef LUMA_TEST
    else {
        sqlite3_progress_handler(s, 512, findAbort, &p->serial);
        sqlite3_stmt *events = findPrepare(s, "SELECT id FROM pack_events WHERE seq>? LIMIT ?;");
        sqlite3_bind_int64(events, 1, generation);
        sqlite3_bind_int(events, 2, PACK_DELTA_LIMIT + 1);
        ok = events != NULL;
        while (ok && (step = sqlite3_step(events)) == SQLITE_ROW) {
            sqlite3_int64 id = sqlite3_column_int64(events, 0);
            if (++seen > PACK_DELTA_LIMIT)
                break;
            if (id > 0 && id <= view->header->lastId) {
                U row = packRowId(view->ids, view->ranks, (U)id);
                if (row < count) {
                    if (!skip) skip = calloc((count + 7u) / 8u, 1);
                    if (!(ok = skip != NULL)) break;
                    skip[row / 8] |= (BYTE)(1u << (row % 8));
                }
            }
        }
        ok = ok && step == SQLITE_DONE && !findAbort(&p->serial);
        sqlite3_finalize(events);
    }
#endif
    if (standalone) ReleaseSRWLockShared(packLiveGate + drive);
    PackQuery *plan = calloc(1, sizeof(*plan));
    enum { lanes = 4 };
    PackLane *work = calloc(lanes + 1, sizeof(*work));
    ok = ok && plan && work;
    if (ok)
        packPlan(plan, f, order, reverse, anchor);
    BYTE *area = ok && !changedPaths ? packArea(view, plan->seed) : NULL;
    int countLanes = count < 200000 ? 1 : lanes;
    int started = 0;
    HANDLE threads[lanes];
    for (int i = 0; ok && i < countLanes; i++) {
        PackLane *lane = work + i;
        lane->view = view;
        lane->query = plan;
        lane->changes = changes.count ? &changes : NULL;
        lane->skip = skip;
        lane->area = area;
        lane->serial = &p->serial;
        lane->drive = drive;
        lane->from = max(1, (U)((Q)count * i / countLanes));
        lane->to = (U)((Q)count * (i + 1) / countLanes);
        HANDLE t = i + 1 < countLanes ? CreateThread(NULL, 0, packScan, lane, 0, NULL) : NULL;
        if (t)
            threads[started++] = t;
        else
            packScan(lane);
    }
    if (started)
        WaitForMultipleObjects(started, threads, TRUE, INFINITE);
    for (int i = 0; i < started; i++)
        CloseHandle(threads[i]);
    for (int i = 0; ok && i < countLanes; i++)
        ok = !work[i].error;
    PackLane *delta = work ? work + lanes : NULL;
    if (ok && changes.count) {
        delta->query = plan;
        FindFilter filter = *f;
        filter.lastParent = -1;
        WCHAR folderBuffer[CAP], name[300], folded[300];
        for (U i = 0; i < changes.count && !findAbort(&p->serial); i++) {
            const PackChange *edit = changes.latest[i];
            if (!(edit->flags & PACK_LOG_PUT)) continue;
            if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, packChangeName(edit), -1, name, len(name))) {
                ok = 0;
                break;
            }
            int dir = !!(edit->flags & PACK_LOG_FOLDER);
            findFold(name, folded, len(folded));
            // Building the path costs more than the other checks, so most rows end before it.
            if (!plan->paths && !findMatchFields(&filter, folded, NULL, edit->size, edit->changed, dir, name, edit->parent)) continue;
            WCHAR *folder = packFolder(view, edit->parent, drive, folderBuffer, &changes);
            if (!folder) continue;
            if (findMatchFields(&filter, folded, folder, edit->size, edit->changed, dir, name, edit->parent)) {
                FindRow row = {name, folder, edit->size, edit->changed, dir, findRankName(f, folded)};
                delta->total++;
                packKeep(delta, &row, NULL);
                if (delta->error) break;
            }
        }
        ok = ok && !delta->error && !findAbort(&p->serial);
    }
#ifdef LUMA_TEST
    if (ok && seen) {
        delta->query = plan;
        FindFilter filter = *f;
        filter.lastParent = -1;
        sqlite3_stmt *q = findPrepare(s, "SELECT e.name,e.label,d.path,e.size,e.changed,e.dir,e.parent"
            " FROM pack_events c JOIN entry e ON e.id=c.id JOIN entry d ON d.id=e.parent WHERE c.seq>?;");
        sqlite3_bind_int64(q, 1, generation);
        ok = q != NULL;
        while (ok && (step = sqlite3_step(q)) == SQLITE_ROW && !findAbort(&p->serial)) {
            const WCHAR *name = sqlite3_column_text16(q, 0), *label = sqlite3_column_text16(q, 1);
            const WCHAR *folder = sqlite3_column_text16(q, 2);
            if (!name || !label || !folder) {
                ok = 0;
                break;
            }
            FindRow row = {(WCHAR *)name, (WCHAR *)folder, sqlite3_column_int64(q, 3),
                           (U)sqlite3_column_int64(q, 4), sqlite3_column_int(q, 5), findRankName(f, label)};
            if (findMatchFields(&filter, label, folder, row.size, row.changed, row.dir, name, sqlite3_column_int64(q, 6))) {
                delta->total++;
                packKeep(delta, &row, NULL);
            }
            ok = !delta->error;
        }
        ok = ok && step == SQLITE_DONE && !findAbort(&p->serial);
        sqlite3_finalize(q);
    }
#endif
    for (int i = 0; work && i <= lanes; i++) {
        if (ok)
            packMerge(p, work + i);
        else
            for (U j = 0; j < work[i].count; j++)
                packFreeRow(&work[i].hit[j].row);
    }
    if (!ok && !findAbort(&p->serial))
        InterlockedExchange(packBad + drive, 1);
    free(area);
    free(skip);
    free(work);
    free(plan);
    packChangesClose(&changes);
#ifdef LUMA_TEST
    sqlite3_close(s);
#else
    packClose(view);
#endif
    return ok;
}
