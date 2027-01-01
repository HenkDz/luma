// A generation contains only names and search metadata. The SQLite change list
// supplies additions, removals and edits made after that generation was built.
#include <bcrypt.h>
#include <io.h>
#include <fcntl.h>

#define PACK_MAGIC 0x314b434150414d55ull
#define PACK_LIMIT 64000000u
#define PACK_WORDS 8u
#define PACK_DELTA_LIMIT 65536u

typedef struct {
    Q magic, bytes, names, generation, epoch;
    U count, lastId, volume, reserved;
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
enum { PACK_DIR = 1, PACK_ORIGINAL = 2, PACK_FAMILY_SHIFT = 2 };
typedef struct {
    const PackHeader *header;
    const Q *ids;
    const U *ranks;
    const PackRow *rows;
    const char *names;
    BY_HANDLE_FILE_INFORMATION key;
} PackView;
static PackView packViews[26];
static volatile LONG packBad[26];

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
static void packPath(int drive, WCHAR *out, int cap, const WCHAR *suffix) {
    swprintf(out, cap, L"%ls\\%c%ls", findHome, 'A' + drive, suffix);
}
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
    if (view->header)
        UnmapViewOfFile(view->header);
    *view = (PackView){0};
}
static int packSameFile(const BY_HANDLE_FILE_INFORMATION *a, const BY_HANDLE_FILE_INFORMATION *b) {
    return a->dwVolumeSerialNumber == b->dwVolumeSerialNumber &&
           a->nFileIndexLow == b->nFileIndexLow && a->nFileIndexHigh == b->nFileIndexHigh &&
           findTicks(a->ftLastWriteTime) == findTicks(b->ftLastWriteTime) &&
           a->nFileSizeLow == b->nFileSizeLow && a->nFileSizeHigh == b->nFileSizeHigh;
}
static int packValidate(PackView *view, const PackHeader *header, Q bytes) {
    if (bytes < sizeof(*header) || header->magic != PACK_MAGIC || header->bytes != bytes ||
        bytes > UINT32_MAX || !header->count || !header->lastId || header->lastId > PACK_LIMIT ||
        header->count > header->lastId || header->reserved ||
        header->names != packRowsAt(header->lastId) ||
        header->names + (Q)header->count * sizeof(PackRow) + 33 > bytes)
        return 0;
    BYTE seal[32];
    if (!packSeal(header, (const BYTE *)(header + 1), seal) || memcmp(seal, header->seal, sizeof(seal)))
        return 0;
    U blocks = packBlocks(header->lastId);
    const Q *ids = (const Q *)(header + 1);
    const U *ranks = (const U *)(ids + blocks * PACK_WORDS);
    const PackRow *rows = (const PackRow *)((const BYTE *)header + bytes - (Q)header->count * sizeof(PackRow));
    const char *names = (const char *)header + header->names;
    U rank = 0;
    for (U block = 0; block < blocks; block++) {
        if (ranks[block] != rank)
            return 0;
        for (U word = block * PACK_WORDS; word < (block + 1) * PACK_WORDS; word++)
            rank += packOnes(ids[word]);
    }
    if (rank != header->count || (ids[0] & 1) || !(rows[0].flags & PACK_DIR) || rows[0].parent != UINT32_MAX)
        return 0;
    Q namesBytes = (const char *)rows - names - 32;
    for (U i = 0; i < header->count; i++) {
        const PackRow *r = rows + i;
        Q end = i + 1 < header->count ? rows[i + 1].offset : namesBytes;
        if (end > namesBytes || r->offset >= end || (i && (r->parent >= header->count ||
            r->parent == i || !(rows[r->parent].flags & PACK_DIR))) ||
            (r->flags >> PACK_FAMILY_SHIFT) >= FAMILIES || names[end - 1])
            return 0;
        const char *first = memchr(names + r->offset, 0, (size_t)(end - r->offset));
        if (!first || first == names + r->offset ||
            (!!(r->flags & PACK_ORIGINAL) != (first + 1 < names + end)))
            return 0;
    }
    view->header = header;
    view->ids = ids;
    view->ranks = ranks;
    view->rows = rows;
    view->names = names;
    return 1;
}
static int packOpen(int drive, PackView *view) {
    WCHAR file[660];
    packPath(drive, file, len(file), L".packed");
    HANDLE h = CreateFileW(file, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                          FILE_FLAG_OPEN_REPARSE_POINT, NULL);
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
    HANDLE map = CreateFileMappingW(h, NULL, PAGE_READONLY, 0, 0, NULL);
    const PackHeader *header = map ? MapViewOfFile(map, FILE_MAP_READ, 0, 0, 0) : NULL;
    CloseHandle(h);
    if (map)
        CloseHandle(map);
    Q bytes = ((Q)key.nFileSizeHigh << 32) | key.nFileSizeLow;
    if (!header || !packValidate(view, header, bytes)) {
        if (header)
            UnmapViewOfFile(header);
        InterlockedExchange(packBad + drive, 1);
        return 0;
    }
    view->key = key;
    return 1;
}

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
static int packPut(FILE *file, const void *data, size_t bytes) {
    return fwrite(data, 1, bytes, file) == bytes;
}
static int packPublish(int drive, sqlite3 *s) {
    PackHeader h = {.magic = PACK_MAGIC};
    Q floor = 0;
    int ok = findSQL(s, "BEGIN;") && packClock(s, &h.generation, &floor, &h.volume, &h.epoch);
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
    WCHAR stage[660], records[660], target[660];
    swprintf(stage, len(stage), L"%ls\\%c-%lu-%llu.pending", findHome, 'A' + drive,
             GetCurrentProcessId(), GetTickCount64());
    swprintf(records, len(records), L"%ls\\%c-%lu.rows", findHome, 'A' + drive, GetCurrentProcessId());
    packPath(drive, target, len(target), L".packed");
    FILE *output = NULL, *rows = NULL;
    // _wfopen would follow links. Create exclusively in the existing private cache directory.
    HANDLE a = ok ? CreateFileW(stage, GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_NEW,
                              FILE_ATTRIBUTE_NORMAL, NULL) : INVALID_HANDLE_VALUE;
    HANDLE b = a != INVALID_HANDLE_VALUE ? CreateFileW(records, GENERIC_READ | GENERIC_WRITE, 0, NULL,
                             CREATE_NEW, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, NULL) : INVALID_HANDLE_VALUE;
    int ownsStage = a != INVALID_HANDLE_VALUE;
    if (a != INVALID_HANDLE_VALUE) {
        int fd = _open_osfhandle((intptr_t)a, _O_BINARY);
        if (fd >= 0) {
            output = _fdopen(fd, "w+b");
            if (!output) _close(fd);
        } else CloseHandle(a);
    }
    if (b != INVALID_HANDLE_VALUE) {
        int fd = _open_osfhandle((intptr_t)b, _O_BINARY);
        if (fd >= 0) {
            rows = _fdopen(fd, "w+b");
            if (!rows) _close(fd);
        } else CloseHandle(b);
    }
    if (output) setvbuf(output, NULL, _IOFBF, 256 * 1024);
    if (rows) setvbuf(rows, NULL, _IOFBF, 256 * 1024);
    h.names = packRowsAt(h.lastId);
    ok = output && rows && packPut(output, &h, sizeof(h)) &&
         packPut(output, ids, (size_t)blocks * PACK_WORDS * sizeof(*ids)) &&
         packPut(output, ranks, (size_t)blocks * sizeof(*ranks));
    q = findPrepare(s, "SELECT parent,name,label,size,changed,dir FROM entry ORDER BY id;");
    U offset = 0, count = 0;
    ok = ok && q;
    while (ok && (step = sqlite3_step(q)) == SQLITE_ROW && !findClosing) {
        U parent = (U)sqlite3_column_int64(q, 0);
        const char *name = (const char *)sqlite3_column_text(q, 1), *folded = (const char *)sqlite3_column_text(q, 2);
        size_t n = name ? strlen(name) + 1 : 0, f = folded ? strlen(folded) + 1 : 0;
        int dir = sqlite3_column_int(q, 5), differs = n && f && strcmp(name, folded);
        if (n < 2 || f < 2 || (Q)offset + n + f + h.names + (Q)h.count * sizeof(PackRow) + 32 > UINT32_MAX ||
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
        PackRow row = {offset, p, sqlite3_column_int64(q, 3), (U)sqlite3_column_int64(q, 4),
                       (BYTE)((dir ? PACK_DIR : 0) | (differs ? PACK_ORIGINAL : 0) |
                              (familyOf(dot && dot != folded ? dot + 1 : "") << PACK_FAMILY_SHIFT))};
        ok = packPut(rows, &row, sizeof(row)) && packPut(output, folded, f) && (!differs || packPut(output, name, n));
        offset += (U)(f + (differs ? n : 0));
        count++;
    }
    ok = ok && step == SQLITE_DONE && count == h.count && !findClosing;
    sqlite3_finalize(q);
    findSQL(s, "ROLLBACK;");
    free(ids);
    free(ranks);
    if (ok) {
        BYTE pad[32] = {0}, buffer[65536];
        ok = !fflush(rows) && !_fseeki64(rows, 0, SEEK_SET) && !_fseeki64(output, 0, SEEK_END);
        // Names were staged before records. Store that order without a second copy.
        ok = ok && packPut(output, pad, sizeof(pad));
        size_t n;
        while (ok && (n = fread(buffer, 1, sizeof(buffer), rows)) != 0)
            ok = packPut(output, buffer, n);
        h.bytes = h.names + offset + sizeof(pad) + (Q)h.count * sizeof(PackRow);
        ok = ok && !ferror(rows) && !fflush(output);
        HANDLE f = (HANDLE)_get_osfhandle(_fileno(output));
        HANDLE map = ok ? CreateFileMappingW(f, NULL, PAGE_READWRITE, 0, 0, NULL) : NULL;
        BYTE *view = map ? MapViewOfFile(map, FILE_MAP_WRITE, 0, 0, 0) : NULL;
        // The reader infers the record offset from the fixed row count at EOF.
        ok = view && packSeal(&h, view + sizeof(h), h.seal);
        if (ok) {
            memcpy(view, &h, sizeof(h));
            ok = FlushViewOfFile(view, 0) && FlushFileBuffers(f);
        }
        if (view) UnmapViewOfFile(view);
        if (map) CloseHandle(map);
    }
    if (rows) fclose(rows);
    if (output && fclose(output)) ok = 0;
    ok = ok && !findClosing && MoveFileExW(stage, target, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    if (ownsStage && !ok)
        DeleteFileW(stage);
    return ok;
}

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
    int complex, paths, order, reverse, direction;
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
            if (dir || !(t->families & (1u << (row->flags >> PACK_FAMILY_SHIFT))))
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
static const char *packName(const PackView *view, U id) {
    const PackRow *row = view->rows + id;
    const char *fold = view->names + row->offset;
    return row->flags & PACK_ORIGINAL ? fold + strlen(fold) + 1 : fold;
}
static WCHAR *packFolder(const PackView *view, U id, int drive, WCHAR buffer[CAP]) {
    WCHAR *at = buffer + CAP - 1;
    *at = 0;
    // Every non-root component is checked again before it can become a Windows path.
    for (int depth = 0; id && depth < 512; depth++) {
        WCHAR part[300];
        int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, packName(view, id), -1, part, len(part));
        if (n < 2 || at - buffer < n || wcspbrk(part, L"\\/:") || !wcscmp(part, L".") || !wcscmp(part, L".."))
            return NULL;
        at -= n - 1;
        wmemcpy(at, part, n - 1);
        *--at = '\\';
        id = view->rows[id].parent;
    }
    if (id)
        return NULL;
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
        for (U depth = 0; at < count && depth < 512; depth++) {
            if ((area[at / 8] & (1u << (at % 8))) ||
                !strncmp(view->names + view->rows[at].offset, seed, n)) {
                area[i / 8] |= (BYTE)(1u << (i % 8));
                break;
            }
            U parent = view->rows[at].parent;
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
    U lastParent = UINT32_MAX;
    WCHAR *folder = NULL;
    for (U i = lane->from; i < lane->to; i++) {
        if (!(i % 1024) && findAbort((void *)lane->serial))
            break;
        if ((lane->skip && (lane->skip[i / 8] & (1u << (i % 8)))) ||
            (lane->area && !(lane->area[i / 8] & (1u << (i % 8)))))
            continue;
        const PackRow *r = view->rows + i;
        const char *fold = view->names + r->offset;
        size_t n = i + 1 < view->header->count && !(r->flags & PACK_ORIGINAL) ?
                   view->rows[i + 1].offset - r->offset - 1 : strlen(fold);
        if (!packMatch(q, r, fold, n))
            continue;
        int rank = packRank(fold, q->rank), decoded = 0;
        if (!q->complex) {
            lane->total++;
            // Without a page boundary a rejected rank still contributes to the total.
            if (!q->direction && packNoChance(lane, r, fold, rank)) {
                lane->more = 1;
                continue;
            }
        }
        if (lastParent != r->parent) {
            folder = packFolder(view, r->parent, lane->drive, folderBuffer);
            lastParent = r->parent;
        }
        if (folder)
            decoded = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, packName(view, i), -1, name, len(name));
        if (!decoded) {
            lane->error = 1;
            break;
        }
        if (q->complex) {
            if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, fold, -1, folded, len(folded))) {
                lane->error = 1;
                break;
            }
            if (!findMatchFields(&filter, folded, folder, r->size, r->changed, r->flags & PACK_DIR, name, r->parent))
                continue;
            lane->total++;
        }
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
    PackView *view = packViews + drive;
    if (!packOpen(drive, view))
        return 0;
    sqlite3 *s = findOpen(drive, 0);
    Q seq = 0, floor = 0, epoch = 0, generation = view->header->generation;
    U volume = 0, count = view->header->count;
    int ok = s && findSQL(s, "BEGIN;") && packClock(s, &seq, &floor, &volume, &epoch) &&
             seq >= generation && floor <= generation && volume == view->header->volume &&
             epoch == view->header->epoch;
    if (!ok) {
        InterlockedExchange(packBad + drive, 1);
        sqlite3_close(s);
        return 0;
    }
    sqlite3_progress_handler(s, 512, findAbort, &p->serial);
    BYTE *skip = calloc((count + 7u) / 8u, 1);
    sqlite3_stmt *events = findPrepare(s, "SELECT id FROM pack_events WHERE seq>? LIMIT ?;");
    sqlite3_bind_int64(events, 1, generation);
    sqlite3_bind_int(events, 2, PACK_DELTA_LIMIT + 1);
    U seen = 0;
    int step = SQLITE_DONE;
    ok = events && skip;
    while (ok && (step = sqlite3_step(events)) == SQLITE_ROW) {
        sqlite3_int64 id = sqlite3_column_int64(events, 0);
        if (++seen > PACK_DELTA_LIMIT)
            break;
        if (id > 0 && id <= view->header->lastId) {
            U row = packRowId(view->ids, view->ranks, (U)id);
            if (row < count)
                skip[row / 8] |= (BYTE)(1u << (row % 8));
        }
    }
    ok = ok && step == SQLITE_DONE && !findAbort(&p->serial);
    sqlite3_finalize(events);
    PackQuery *plan = calloc(1, sizeof(*plan));
    enum { lanes = 4 };
    PackLane *work = calloc(lanes + 1, sizeof(*work));
    ok = ok && plan && work;
    if (ok)
        packPlan(plan, f, order, reverse, anchor);
    BYTE *area = ok ? packArea(view, plan->seed) : NULL;
    int countLanes = count < 200000 ? 1 : lanes;
    int started = 0;
    HANDLE threads[lanes];
    for (int i = 0; ok && i < countLanes; i++) {
        PackLane *lane = work + i;
        lane->view = view;
        lane->query = plan;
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
    sqlite3_close(s);
    return ok;
}
