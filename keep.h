// Saved scans. Each location has one full scan, <key>.luma, and up to twelve small summaries of earlier
// scans, <key>-<time>.past. They hold names, sizes and dates, never file contents. A file is written
// next to its place and swapped in, so it is always whole. Reading trusts nothing: a damaged, older or
// crafted file is refused by the checksums or by saved.blood, and Luma scans the location instead.
#include <compressapi.h>
#include <sddl.h>
extern Q lens_hash(const BYTE *, size_t, Q);
extern U lens_offsets(unsigned short *, size_t, U *, size_t, Q);
extern U lens_check(U *, size_t, U *, size_t, char *, size_t, Q *, size_t, Q *, size_t, U, unsigned short *, size_t);
extern U lens_rings(U *, size_t, U *, size_t, U *, size_t);
extern U lens_paths(U *, size_t, U *, size_t, char *, size_t, Q *, size_t);
extern Q lens_floor(Q *, size_t, Q);
#define KEEP_VERSION 1
#define JOURNAL_VERSION 2         // The inline checkpoint written by earlier 0.13 builds.
#define CHECKPOINT_STREAM L":Luma-checkpoint"
#define BLOCK (1u << 20)
#define SCANS_KEPT 8              // Locations with a full saved scan.
#define SCANS_BYTES (1ull << 30)  // And their size together.
#define PASTS_KEPT 12             // Summaries per location.
#define PAST_ITEMS 20000          // Largest items per summary.
#define PASTS_BYTES (64ull << 20) // All summaries together.
#define PAST_GAPS 4096            // Unreadable folders remembered per summary.
#define FILE_MOST (2047ull << 20)

typedef struct {
    char magic[8]; // LUMASCAN or LUMAPAST.
    U version, bytes; // Size of this header.
    Q head, body;     // Checksums: this header with head = 0 and both paths, then the rest of the file.
    Q length;         // Bytes after the paths.
    Q key, serial, born, disk, size;
    Q least; // LUMAPAST: smaller items may be left out.
    U n, used, files, folders, errors, links, bads, whole;
    U rootChars, relChars;
    WCHAR volume[52]; // \\?\Volume{...}\ or empty.
} Header;
_Static_assert(sizeof(Header) == 232, "the file layout is fixed");

// Where a location really is: the volume's own serial number and the path on it. This survives a new
// drive letter, and it sees through SUBST drives and links.
typedef struct {
    Q serial, key;
    WCHAR volume[52], rel[CAP];
} Place;

static WCHAR dataHome[600]; // Luma's folder in the local app data. --data replaces it for tests.
static int homeOf(WCHAR *out, int cap, const WCHAR *tail) {
    if (!*dataHome) {
        PWSTR p = NULL;
        if (SUCCEEDED(SHGetKnownFolderPath(&FOLDERID_LocalAppData, 0, NULL, &p)) && wcslen(p) < 500)
            swprintf(dataHome, len(dataHome), L"%ls\\Luma", p);
        CoTaskMemFree(p);
    }
    return *dataHome && swprintf(out, cap, L"%ls%ls", dataHome, tail) > 0;
}
// Only this user, Windows itself and administrators can open the folder.
static int makeFolder(const WCHAR *path) {
    HANDLE token;
    BYTE user[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE];
    DWORD n;
    WCHAR rule[300], *sid = NULL;
    SECURITY_ATTRIBUTES sa = {sizeof sa};
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        if (GetTokenInformation(token, TokenUser, user, sizeof user, &n) &&
            ConvertSidToStringSidW(((TOKEN_USER *)user)->User.Sid, &sid)) {
            swprintf(rule, len(rule), L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;FA;;;%ls)", sid);
            ConvertStringSecurityDescriptorToSecurityDescriptorW(rule, SDDL_REVISION_1, &sa.lpSecurityDescriptor, NULL);
            LocalFree(sid);
        }
        CloseHandle(token);
    }
    int ok = sa.lpSecurityDescriptor && CreateDirectoryW(path, &sa);
    if (sa.lpSecurityDescriptor)
        LocalFree(sa.lpSecurityDescriptor);
    DWORD a = GetFileAttributesW(path);
    // A link here could send the names somewhere else.
    return ok || (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) && !(a & FILE_ATTRIBUTE_REPARSE_POINT));
}
static HANDLE lockHome(volatile LONG *cancel) {
    HANDLE m = CreateMutexW(NULL, FALSE, L"Local\\Luma-saved-scans");
    if (m) {
        DWORD r = WAIT_TIMEOUT;
        for (int i = 0; i < 100 && r == WAIT_TIMEOUT && !(cancel && *cancel); i++)
            r = WaitForSingleObject(m, 100);
        if (r != WAIT_OBJECT_0 && r != WAIT_ABANDONED) {
            CloseHandle(m);
            return NULL;
        }
    }
    return m;
}
static void unlockHome(HANDLE m) {
    ReleaseMutex(m);
    CloseHandle(m);
}

// The choice ------------------------------------------------------------------------------
// The answer is the only thing kept when saving is off. It holds no names.
enum { NOT_ASKED = -1, KEEP_OFF, KEEP_ON };
static int neverKeep; // Self-tests stay away from the real folder.
static volatile LONG keptOff; // Turned off in this window, whatever the file says.
static int keeping(void) {
    WCHAR path[700];
    char s[16] = {0};
    DWORD n;
    if (neverKeep || keptOff || !homeOf(path, len(path), L"\\settings.txt"))
        return KEEP_OFF;
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return NOT_ASKED;
    int ok = ReadFile(h, s, sizeof s - 1, &n, NULL);
    CloseHandle(h);
    return !ok ? KEEP_OFF : !strncmp(s, "save=1", 6) ? KEEP_ON : !strncmp(s, "save=0", 6) ? KEEP_OFF : NOT_ASKED;
}
static int setKeeping(int on) {
    WCHAR path[700];
    DWORD n = 0;
    if (!homeOf(path, len(path), L"") || !makeFolder(path) || !homeOf(path, len(path), L"\\settings.txt"))
        return 0;
    // With the lock, no window can still be putting a scan in place when this returns.
    HANDLE lock = lockHome(NULL);
    if (!lock)
        return 0;
    HANDLE h = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, 0, NULL);
    int ok = h != INVALID_HANDLE_VALUE && WriteFile(h, on ? "save=1\r\n" : "save=0\r\n", 8, &n, NULL) && n == 8;
    if (h != INVALID_HANDLE_VALUE)
        CloseHandle(h);
    unlockHome(lock);
    return ok;
}
static int writeHomeFile(const WCHAR *tail, const char *text, DWORD bytes) {
    static volatile LONG serial;
    WCHAR path[700], temp[700];
    DWORD n = 0;
    if (!homeOf(path, len(path), L"") || !makeFolder(path) || !homeOf(path, len(path), tail) ||
        swprintf(temp, len(temp), L"%ls.%lu-%ld.tmp", path, GetCurrentProcessId(), InterlockedIncrement(&serial)) <= 0)
        return 0;
    HANDLE h = CreateFileW(temp, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    int ok = WriteFile(h, text, bytes, &n, NULL) && n == bytes && FlushFileBuffers(h);
    CloseHandle(h);
    ok = ok && MoveFileExW(temp, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    if (!ok)
        DeleteFileW(temp);
    return ok;
}
static int readSizeMeasure(void) {
    WCHAR path[700];
    const char logicalOn[] = "logical=1\r\n";
    char text[sizeof logicalOn];
    DWORD n;
    if (!homeOf(path, len(path), L"\\display.txt"))
        return 0;
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return 0;
    int ok = ReadFile(f, text, sizeof text, &n, NULL) && n == sizeof logicalOn - 1 && !memcmp(text, logicalOn, n);
    CloseHandle(f);
    return ok;
}

// Identity --------------------------------------------------------------------------------
static int locate(const WCHAR *path, Place *p) {
    enum { ROOM = CAP + 16 };
    ZeroMemory(p, sizeof *p);
    WCHAR *native = malloc(ROOM * sizeof(WCHAR));
    if (!native || !nativePath(path, native, ROOM)) {
        free(native);
        return 0;
    }
    DWORD old = 0;
    SetThreadErrorMode(SEM_FAILCRITICALERRORS, &old);
    HANDLE h = CreateFileW(native, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                           FILE_FLAG_BACKUP_SEMANTICS, NULL);
    SetThreadErrorMode(old, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        free(native);
        return 0;
    }
    FILE_ID_INFO id;
    BY_HANDLE_FILE_INFORMATION info;
    if (GetFileInformationByHandleEx(h, FileIdInfo, &id, sizeof id))
        p->serial = id.VolumeSerialNumber;
    else if (GetFileInformationByHandle(h, &info))
        p->serial = info.dwVolumeSerialNumber;
    // \\?\Volume{8-4-4-4-12}\ is 49 characters. Network paths have no volume name.
    DWORD n = GetFinalPathNameByHandleW(h, native, ROOM, VOLUME_NAME_GUID);
    if (n > 48 && n < CAP && native[48] == '\\') {
        wmemcpy(p->volume, native, 49);
        wcscpy(p->rel, native + 48);
    } else {
        n = GetFinalPathNameByHandleW(h, native, ROOM, VOLUME_NAME_DOS);
        if (n && n < CAP)
            wcscpy(p->rel, native);
    }
    CloseHandle(h);
    n = (DWORD)wcslen(p->rel);
    while (n > 1 && p->rel[n - 1] == '\\')
        p->rel[--n] = 0;
    if (p->serial && n) {
        wcscpy(native, p->rel);
        CharLowerBuffW(native, n);
        p->key = lens_hash((BYTE *)native, n * 2, p->serial);
    }
    free(native);
    return p->key != 0;
}
static Q identify(const WCHAR *root) {
    Place *p = malloc(sizeof *p);
    Q key = p && locate(root, p) ? p->key : 0;
    free(p);
    return key;
}

// Files -----------------------------------------------------------------------------------
typedef struct {
    HANDLE file;
    COMPRESSOR_HANDLE press;
    Q hash, bytes;
    BYTE *stage, *packed;
    U staged;
    int ok;
    volatile LONG *cancel;
} Writer;
static void flushBlock(Writer *w) {
    if (!w->staged || !w->ok)
        return;
    SIZE_T n = 0;
    DWORD done;
    if (*w->cancel || !Compress(w->press, w->stage, w->staged, w->packed + 4, BLOCK, &n) || n >= w->staged) {
        memcpy(w->packed + 4, w->stage, w->staged); // Does not shrink, so it stays as it is.
        n = w->staged;
    }
    *(U *)w->packed = (U)n;
    w->hash = lens_hash(w->packed, n + 4, w->hash);
    w->ok = !*w->cancel && WriteFile(w->file, w->packed, (DWORD)n + 4, &done, NULL) && done == n + 4;
    w->bytes += n + 4;
    w->staged = 0;
}
static inline void put(Writer *w, const void *p, U n) {
    while (n && w->ok) {
        U part = min(n, BLOCK - w->staged);
        memcpy(w->stage + w->staged, p, part);
        w->staged += part;
        p = (const BYTE *)p + part;
        n -= part;
        if (w->staged == BLOCK)
            flushBlock(w);
    }
}
static Q headerHash(const Header *h, const WCHAR *root, const WCHAR *rel) {
    Header copy = *h;
    copy.head = 0;
    Q a = lens_hash((BYTE *)&copy, sizeof copy, KEEP_VERSION);
    a = lens_hash((BYTE *)root, h->rootChars * 2ull, a);
    return lens_hash((BYTE *)rel, h->relChars * 2ull, a);
}
static int scansPath(WCHAR *out, int cap, const WCHAR *name) {
    WCHAR tail[MAX_PATH + 8];
    return swprintf(tail, len(tail), L"\\Scans\\%ls", name) > 0 && homeOf(out, cap, tail);
}
static int beginWriter(Writer *w, const WCHAR *path, Q offset, volatile LONG *cancel) {
    ZeroMemory(w, sizeof *w);
    w->cancel = cancel;
    w->file = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (w->file == INVALID_HANDLE_VALUE)
        return 0;
    LARGE_INTEGER start = {.QuadPart = offset};
    w->stage = malloc(BLOCK);
    w->packed = malloc(BLOCK + 64);
    w->ok = w->stage && w->packed && SetFilePointerEx(w->file, start, NULL, FILE_BEGIN) &&
            CreateCompressor(COMPRESS_ALGORITHM_XPRESS_HUFF, NULL, &w->press);
    return 1;
}
static void endWriter(Writer *w) {
    CloseHandle(w->file);
    if (w->press)
        CloseCompressor(w->press);
    free(w->stage);
    free(w->packed);
}
// Starts a temporary file and leaves room for the header.
static int openWriter(Writer *w, WCHAR *temp, const Header *h, const Place *p, const WCHAR *root, volatile LONG *cancel) {
    static volatile LONG serial;
    WCHAR name[80];
    if (!homeOf(temp, 700, L"") || !makeFolder(temp) || !homeOf(temp, 700, L"\\Scans") || !makeFolder(temp))
        return 0;
    swprintf(name, len(name), L"%016llx-%lu-%ld.tmp", p->key, GetCurrentProcessId(), InterlockedIncrement(&serial));
    return scansPath(temp, 700, name) && beginWriter(w, temp, sizeof *h + 2ull * (h->rootChars + h->relChars), cancel);
}
// Finishes the file. On any failure or cancellation the temporary file goes away.
static int closeWriter(Writer *w, const WCHAR *temp, Header *h, const Place *p, const WCHAR *root) {
    DWORD n;
    LARGE_INTEGER zero = {0};
    flushBlock(w);
    h->body = w->hash;
    h->length = w->bytes;
    h->head = headerHash(h, root, p->rel);
    int ok = w->ok && !*w->cancel && SetFilePointerEx(w->file, zero, NULL, FILE_BEGIN) &&
             WriteFile(w->file, h, sizeof *h, &n, NULL) && n == sizeof *h &&
             WriteFile(w->file, root, h->rootChars * 2, &n, NULL) && n == h->rootChars * 2 &&
             WriteFile(w->file, p->rel, h->relChars * 2, &n, NULL) && n == h->relChars * 2 && FlushFileBuffers(w->file);
    endWriter(w);
    if (!ok)
        DeleteFileW(temp);
    return ok;
}
// Reads a header and its two paths. root and rel hold CAP characters.
static HANDLE openSaved(const WCHAR *path, const char *magic, Header *h, WCHAR *root, WCHAR *rel) {
    DWORD n;
    LARGE_INTEGER all;
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return NULL;
    if (GetFileSizeEx(f, &all) && all.QuadPart > sizeof *h && all.QuadPart < FILE_MOST && ReadFile(f, h, sizeof *h, &n, NULL) &&
        n == sizeof *h && !memcmp(h->magic, magic, 8) &&
        (h->version == KEEP_VERSION || (h->version == JOURNAL_VERSION && !memcmp(magic, "LUMASCAN", 8))) &&
        h->bytes == sizeof *h && h->rootChars < CAP &&
        h->relChars < CAP && h->length == all.QuadPart - sizeof *h - 2ull * (h->rootChars + h->relChars) &&
        ReadFile(f, root, h->rootChars * 2, &n, NULL) && n == h->rootChars * 2 && ReadFile(f, rel, h->relChars * 2, &n, NULL) &&
        n == h->relChars * 2 && h->head == headerHash(h, root, rel) && !h->volume[len(h->volume) - 1]) {
        root[h->rootChars] = rel[h->relChars] = 0;
        return f;
    }
    CloseHandle(f);
    return NULL;
}
typedef struct {
    BYTE *data;
    size_t bytes, at;
    DECOMPRESSOR_HANDLE press;
} Reader;
static int openReader(Reader *r, HANDLE f, Q bytes, Q body) {
    DWORD n = 0;
    ZeroMemory(r, sizeof *r);
    r->bytes = bytes;
    r->data = VirtualAlloc(NULL, r->bytes + 1, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!r->data || !ReadFile(f, r->data, (DWORD)r->bytes, &n, NULL) || n != r->bytes)
        return 0;
    // The checksum runs from block to block, as it was written.
    Q hash = 0;
    for (size_t at = 0; at < r->bytes;) {
        if (r->bytes - at < 4)
            return 0;
        size_t part = 4 + (size_t) * (U *)(r->data + at);
        if (part > BLOCK + 4 || part > r->bytes - at)
            return 0;
        hash = lens_hash(r->data + at, part, hash);
        at += part;
    }
    return hash == body && CreateDecompressor(COMPRESS_ALGORITHM_XPRESS_HUFF, NULL, &r->press);
}
static void closeReader(Reader *r) {
    release(r->data);
    if (r->press)
        CloseDecompressor(r->press);
}
// One column. Every column starts a new block, so its size is known before anything is unpacked.
static int take(Reader *r, void *out, size_t bytes) {
    for (size_t done = 0; done < bytes;) {
        size_t raw = min(bytes - done, BLOCK), n;
        if (r->bytes - r->at < 4)
            return 0;
        U part = *(U *)(r->data + r->at);
        r->at += 4;
        if (part > raw || part > r->bytes - r->at)
            return 0;
        if (part == raw)
            memcpy((BYTE *)out + done, r->data + r->at, raw);
        else if (!Decompress(r->press, r->data + r->at, part, (BYTE *)out + done, raw, &n) || n != raw)
            return 0;
        r->at += part;
        done += raw;
    }
    return 1;
}
static void *room(size_t n) { return VirtualAlloc(NULL, n ? n : 1, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE); }

// Full scans ------------------------------------------------------------------------------
// The path numbers of an item and of every folder above it, from the root down. Returns how many, or 0 for
// a path that is too long. It works on an index and on a summary.
#define DEEPEST 512
static U pathKeys(const U *parents, const U *offs, const char *names, U id, Q *keys) {
    U chain[DEEPEST], par[DEEPEST], off[DEEPEST + 1], n = 0;
    char pool[8192];
    for (;; id = parents[id] & ~DIR) {
        if (n == len(chain))
            return 0;
        chain[n++] = id;
        if (!id)
            break;
    }
    off[0] = 0;
    for (U i = 0; i < n; i++) {
        U j = chain[n - 1 - i], bytes = offs[j + 1] - offs[j];
        if (off[i] + bytes > sizeof pool)
            return 0;
        memcpy(pool + off[i], names + offs[j], bytes);
        off[i + 1] = off[i] + bytes;
        par[i] = DIR | (i ? i - 1 : 0);
    }
    lens_paths(par, n, off, n + 1, pool, off[n], keys, n);
    return n;
}
static Q pathKey(const Index *x, U id) {
    Q keys[DEEPEST];
    U n = pathKeys(x->par, x->off, x->pool, id, keys);
    return n ? keys[n - 1] : 0;
}
static U live(const Index *x, const BYTE *gone) {
    U n = x->n;
    for (U i = 0; gone && i < x->n; i++)
        n -= (gone[i >> 3] >> (i & 7)) & 1;
    return n;
}
typedef struct {
    char magic[8];
    Q scan, bytes, body;
} Checkpoint;
_Static_assert(sizeof(Checkpoint) == 32, "the checkpoint layout is fixed");

static HANDLE openCheckpoint(const WCHAR *path) {
    WCHAR stream[760];
    return swprintf(stream, len(stream), L"%ls" CHECKPOINT_STREAM, path) > 0
        ? CreateFileW(stream, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL)
        : INVALID_HANDLE_VALUE;
}
static Q checkpointBytes(const WCHAR *path) {
    HANDLE f = openCheckpoint(path);
    if (f == INVALID_HANDLE_VALUE)
        return 0;
    LARGE_INTEGER size = {0};
    GetFileSizeEx(f, &size);
    CloseHandle(f);
    return size.QuadPart;
}
// The stream moves and is deleted with the v1 scan, even when an older Luma manages it.
static void writeCheckpoint(const WCHAR *path, const Header *h, const Index *x, volatile LONG *cancel) {
    WCHAR stream[760];
    Writer w;
    if (swprintf(stream, len(stream), L"%ls" CHECKPOINT_STREAM, path) <= 0 ||
        !beginWriter(&w, stream, sizeof(Checkpoint), cancel))
        return; // A save on a filesystem without named streams still opens as a normal v1 scan.
    Q cursor[] = {x->journal, (Q)x->journalNext, x->issueCount};
    put(&w, cursor, sizeof cursor);
    flushBlock(&w);
    put(&w, x->refs, x->n * 8ull);
    flushBlock(&w);
    if (x->issueCount)
        put(&w, x->issues, x->issueCount * sizeof(*x->issues));
    flushBlock(&w);
    Checkpoint c = {.magic = "LUMAUSN1", .scan = h->head, .bytes = w.bytes, .body = w.hash};
    LARGE_INTEGER zero = {0};
    DWORD n;
    int ok = w.ok && !*cancel && SetFilePointerEx(w.file, zero, NULL, FILE_BEGIN) &&
             WriteFile(w.file, &c, sizeof c, &n, NULL) && n == sizeof c && FlushFileBuffers(w.file);
    endWriter(&w);
    if (!ok)
        DeleteFileW(stream);
}
#define SKIP(i) (gone && (gone[(i) >> 3] >> ((i) & 7)) & 1)
static int writeScan(const Index *x, const BYTE *gone, const Place *p, WCHAR *temp, volatile LONG *cancel) {
    Writer w;
    Header h = {.magic = {'L', 'U', 'M', 'A', 'S', 'C', 'A', 'N'}, .version = KEEP_VERSION, .bytes = sizeof h, .key = p->key,
                .serial = p->serial, .born = x->born, .disk = x->disk[0], .size = x->size[0], .files = x->files[0],
                .folders = x->folders, .errors = x->errors, .links = x->links, .whole = 1,
                .rootChars = (U)wcslen(x->root), .relChars = (U)wcslen(p->rel)};
    wcscpy(h.volume, p->volume);
    h.n = live(x, gone);
    U *map = NULL; // New numbers, needed only after a deletion in this window.
    if (h.n != x->n) {
        if (!(map = room(x->n * 4ull)))
            return 0;
        for (U i = 0, k = 0; i < x->n; i++)
            map[i] = SKIP(i) ? ALL : k++;
    }
#define NEW(i) (map ? map[i] : (i))
    for (U i = 0; i < x->n; i++)
        if (!SKIP(i))
            h.used += x->off[i + 1] - x->off[i];
    for (U k = 0; k < x->bads; k++)
        h.bads += !SKIP(x->bad[k]);
    if (!openWriter(&w, temp, &h, p, x->root, cancel)) {
        release(map);
        return 0;
    }
#define EACH for (U i = 0; i < x->n && w.ok; i++) if (!SKIP(i))
    EACH {
        U v = (x->par[i] & DIR) | NEW(x->par[i] & ~DIR);
        put(&w, &v, 4);
    }
    flushBlock(&w);
    EACH {
        unsigned short v = (unsigned short)(x->off[i + 1] - x->off[i]);
        put(&w, &v, 2);
    }
    flushBlock(&w);
    if (!map)
        put(&w, x->pool, x->used);
    else
        EACH put(&w, x->pool + x->off[i], x->off[i + 1] - x->off[i]);
    flushBlock(&w);
    static const Q none = 0;
    EACH put(&w, (x->par[i] & DIR) ? &none : &x->size[i], 8);
    flushBlock(&w);
    EACH put(&w, (x->par[i] & DIR) ? &none : &x->disk[ownerOf(x, i)], 8); // Every name carries its file's space here.
    flushBlock(&w);
    EACH put(&w, (x->par[i] & DIR) ? (const U *)&none : &x->when[i], 4);
    flushBlock(&w);
    EACH {
        U v = 0;
        if (!(x->par[i] & DIR) && x->files[i]) {
            v = i;
            for (U j = x->files[i]; j != i; j = x->files[j])
                v = min(v, j);
            v = NEW(v) + 1;
        }
        put(&w, &v, 4);
    }
    flushBlock(&w);
    for (U k = 0; k < x->bads; k++)
        if (!SKIP(x->bad[k])) {
            U v = NEW(x->bad[k]);
            put(&w, &v, 4);
        }
    release(map);
    int ok = closeWriter(&w, temp, &h, p, x->root);
    if (ok && *h.volume && x->journal && x->refs && h.n == x->n)
        writeCheckpoint(temp, &h, x, cancel);
    return ok;
#undef EACH
#undef NEW
}
// A cloned disk has the same serial number and paths. When both are connected, their volume names tell them apart.
static int cloned(const Header *h, const Place *p) {
    WCHAR mounts[300];
    DWORD n;
    return *h->volume && *p->volume && _wcsicmp(h->volume, p->volume) &&
           GetVolumePathNamesForVolumeNameW(h->volume, mounts, len(mounts), &n) && *mounts;
}
static int readCheckpoint(Reader *r, Index *x, const Header *h) {
    Q checkpoint[3];
    if (!take(r, checkpoint, sizeof checkpoint) || !checkpoint[0] || checkpoint[1] > INT64_MAX ||
        checkpoint[2] > h->n ||
        !(x->refs = room(h->n * 8ull)) || !take(r, x->refs, h->n * 8ull))
        return 0;
    x->journal = checkpoint[0];
    x->journalNext = (USN)checkpoint[1];
    x->issueCount = (U)checkpoint[2];
    if (x->issueCount) {
        size_t bytes = x->issueCount * sizeof(*x->issues);
        if (!(x->issues = malloc(bytes)) || !take(r, x->issues, bytes))
            return 0;
    }
    Q links = 0, errors = h->bads;
    for (U i = 0; i < x->issueCount; i++) {
        FolderIssue issue = x->issues[i];
        if (issue.folder >= h->n || !(x->par[issue.folder] & DIR) ||
            (i && x->issues[i - 1].folder >= issue.folder))
            return 0;
        links += issue.links;
        errors += issue.errors;
    }
    if (links != h->links || errors != h->errors)
        return 0;
    for (U i = 0; i < h->n; i++)
        if (!x->refs[i] || (!(x->par[i] & DIR) && x->files[i] && x->refs[i] != x->refs[x->files[i]]))
            return 0;
    x->issueCapacity = x->issueCount;
    return r->at == r->bytes;
}
static void forgetCheckpoint(Index *x) {
    release(x->refs);
    free(x->issues);
    x->refs = NULL;
    x->issues = NULL;
    x->journal = x->journalNext = 0;
    x->issueCount = x->issueCapacity = 0;
}
static void loadCheckpoint(const WCHAR *path, Index *x, const Header *h) {
    HANDLE f = openCheckpoint(path);
    if (f == INVALID_HANDLE_VALUE)
        return;
    Checkpoint c;
    LARGE_INTEGER all;
    DWORD n;
    Reader r = {0};
    Q raw = h->n * (8ull + sizeof(FolderIssue));
    Q most = raw + 3 * sizeof(Q) + 4 * (3 + raw / BLOCK);
    // The base header hash includes the full scan checksum, volume, location and scan time.
    int ok = GetFileSizeEx(f, &all) && all.QuadPart > sizeof c && all.QuadPart < FILE_MOST &&
             ReadFile(f, &c, sizeof c, &n, NULL) && n == sizeof c && !memcmp(c.magic, "LUMAUSN1", 8) &&
             c.scan == h->head && c.bytes == all.QuadPart - sizeof c && c.bytes <= most &&
             openReader(&r, f, c.bytes, c.body) && readCheckpoint(&r, x, h);
    CloseHandle(f);
    closeReader(&r);
    if (!ok)
        forgetCheckpoint(x);
}
// Fills x from a saved scan of this very place. x must be empty except for its root.
static int readScan(const WCHAR *path, const Place *p, Index *x) {
    WCHAR *root = malloc(CAP * 4), *rel = root + CAP;
    Header h;
    Reader r = {0};
    HANDLE f = root ? openSaved(path, "LUMASCAN", &h, root, rel) : NULL;
    if (!f) {
        free(root);
        return 0;
    }
    int ok = 0;
    unsigned short *lengths = NULL;
    U *group = NULL;
    // Nothing packs better than 1 in 400, so a tiny file cannot claim a huge scan.
    if (h.key != p->key || h.serial != p->serial || _wcsicmp(rel, p->rel) || cloned(&h, p) || !h.whole || !h.n || h.n > MAXN || h.bads > h.n ||
        h.used < h.n || h.used > 0xfffe0000u || (h.n * 34ull + h.used) / 400 > h.length || !openReader(&r, f, h.length, h.body))
        goto done;
    size_t n = h.n;
    x->par = room(n * 4);
    x->off = room(n * 4 + 4);
    x->files = room(n * 4);
    x->size = room(n * 8);
    x->disk = room(n * 8);
    x->when = room(n * 4);
    x->pool = room(h.used);
    x->bad = malloc(h.bads * 4ull + 4);
    lengths = room(n * 2);
    group = room(n * 4);
    if (!x->par || !x->off || !x->files || !x->size || !x->disk || !x->when || !x->pool || !x->bad || !lengths || !group)
        goto done;
    if (!take(&r, x->par, n * 4) || !take(&r, lengths, n * 2) || !lens_offsets(lengths, n, x->off, n + 1, h.used) ||
        !take(&r, x->pool, h.used) || !take(&r, x->size, n * 8) || !take(&r, x->disk, n * 8) || !take(&r, x->when, n * 4) ||
        !take(&r, group, n * 4) || !take(&r, x->bad, h.bads * 4ull) ||
        lens_check(x->par, n, x->off, n + 1, x->pool, h.used, x->size, n, x->disk, n, 1, lengths, n) ||
        !lens_rings(x->par, n, group, n, x->files, n))
        goto done;
    for (U i = 0; i < h.bads; i++)
        if (x->bad[i] >= n || !(x->par[x->bad[i]] & DIR))
            goto done;
    if (h.version == JOURNAL_VERSION ? !readCheckpoint(&r, x, &h) : r.at != r.bytes)
        goto done;
    x->n = x->capacity = h.n;
    x->used = x->committed = h.used;
    x->bads = h.bads;
    x->errors = h.errors;
    x->links = h.links;
    x->folders = h.folders;
    x->born = h.born;
    x->key = h.key;
    addUp(x);
    ok = x->disk[0] == h.disk && x->size[0] == h.size && x->files[0] == h.files;
    if (ok) {
        if (!*h.volume || _wcsicmp(h.volume, p->volume))
            forgetCheckpoint(x);
        else if (h.version == KEEP_VERSION)
            loadCheckpoint(path, x, &h);
    }
done:
    CloseHandle(f);
    closeReader(&r);
    release(lengths);
    release(group);
    if (!ok) {
        wcscpy(root, x->root);
        reset(x);
        wcscpy(x->root, root);
    }
    free(root);
    return ok;
}

// Summaries -------------------------------------------------------------------------------
typedef struct {
    Header h;
    U *par, *off, *files;
    char *pool;
    Q *disk, *bad; // bad: path numbers of folders that could not be read.
} Past;
static U findKept(const U *kept, U n, U id) {
    U lo = 0;
    while (lo < n) {
        U mid = (lo + n) / 2;
        if (kept[mid] < id)
            lo = mid + 1;
        else
            n = mid;
    }
    return lo;
}
static int writePast(const Index *x, const BYTE *gone, const Place *p, WCHAR *temp, volatile LONG *cancel) {
    Writer w;
    Header h = {.magic = {'L', 'U', 'M', 'A', 'P', 'A', 'S', 'T'}, .version = KEEP_VERSION, .bytes = sizeof h, .key = p->key,
                .serial = p->serial, .born = x->born, .disk = x->disk[0], .size = x->size[0], .files = x->files[0],
                .folders = x->folders, .errors = x->errors, .links = x->links, .relChars = (U)wcslen(p->rel)};
    wcscpy(h.volume, p->volume);
    h.least = lens_floor(x->disk, x->n, PAST_ITEMS);
    U *kept = malloc((PAST_ITEMS + 1) * 4), n = 1;
    Q *gaps = malloc(PAST_GAPS * 8);
    if (!kept || !gaps) {
        free(kept);
        free(gaps);
        return 0;
    }
    kept[0] = 0;
    for (U i = 1; i < x->n && n <= PAST_ITEMS; i++)
        if (x->disk[i] >= h.least && !SKIP(i))
            kept[n++] = i;
    for (U k = 0; k < n; k++)
        h.used += x->off[kept[k] + 1] - x->off[kept[k]];
    for (U k = 0; k < x->bads; k++)
        if (!SKIP(x->bad[k]) && h.bads < PAST_GAPS && (gaps[h.bads] = pathKey(x, x->bad[k])))
            h.bads++;
    h.whole = x->bads <= PAST_GAPS;
    h.n = n;
    int ok = openWriter(&w, temp, &h, p, L"", cancel);
    if (ok) {
        for (U k = 0; k < n; k++) {
            U v = (x->par[kept[k]] & DIR) | (k ? findKept(kept, n, x->par[kept[k]] & ~DIR) : 0);
            put(&w, &v, 4);
        }
        flushBlock(&w);
        for (U k = 0; k < n; k++) {
            unsigned short v = (unsigned short)(x->off[kept[k] + 1] - x->off[kept[k]]);
            put(&w, &v, 2);
        }
        flushBlock(&w);
        for (U k = 0; k < n; k++)
            put(&w, x->pool + x->off[kept[k]], x->off[kept[k] + 1] - x->off[kept[k]]);
        flushBlock(&w);
        for (U k = 0; k < n; k++)
            put(&w, &x->disk[kept[k]], 8);
        flushBlock(&w);
        for (U k = 0; k < n; k++) {
            U v = (x->par[kept[k]] & DIR) ? x->files[kept[k]] : 1;
            put(&w, &v, 4);
        }
        flushBlock(&w);
        put(&w, gaps, h.bads * 8);
        ok = closeWriter(&w, temp, &h, p, L"");
    }
    free(kept);
    free(gaps);
    return ok;
}
static void dropPast(Past *a) {
    release(a->par);
    release(a->off);
    release(a->files);
    release(a->pool);
    release(a->disk);
    release(a->bad);
    ZeroMemory(a, sizeof *a);
}
static int readPast(const WCHAR *path, Q key, Past *a) {
    WCHAR *root = malloc(CAP * 4);
    Reader r = {0};
    ZeroMemory(a, sizeof *a);
    HANDLE f = root ? openSaved(path, "LUMAPAST", &a->h, root, root + CAP) : NULL;
    free(root);
    if (!f)
        return 0;
    Header *h = &a->h;
    size_t n = h->n;
    unsigned short *lengths = NULL;
    int ok = 0;
    if (h->key == key && n && n <= PAST_ITEMS + 1 && h->used >= n && h->used <= n * 1024 && h->bads <= PAST_GAPS &&
        openReader(&r, f, h->length, h->body)) {
        a->par = room(n * 4);
        a->off = room(n * 4 + 4);
        a->files = room(n * 4);
        a->pool = room(h->used);
        a->disk = room(n * 8);
        a->bad = room(h->bads * 8ull);
        lengths = room(n * 2);
        ok = a->par && a->off && a->files && a->pool && a->disk && a->bad && lengths && take(&r, a->par, n * 4) && take(&r, lengths, n * 2) &&
             lens_offsets(lengths, n, a->off, n + 1, h->used) && take(&r, a->pool, h->used) && take(&r, a->disk, n * 8) &&
             take(&r, a->files, n * 4) && take(&r, a->bad, h->bads * 8ull) && r.at == r.bytes &&
             !lens_check(a->par, n, a->off, n + 1, a->pool, h->used, a->disk, n, a->disk, n, 0, lengths, n) && a->disk[0] == h->disk && h->least;
        for (size_t i = 1; ok && i < n; i++)
            ok = a->disk[i] >= h->least; // What is said about missing items rests on this.
    }
    CloseHandle(f);
    closeReader(&r);
    release(lengths);
    if (!ok)
        dropPast(a);
    return ok;
}

// The folder ------------------------------------------------------------------------------
typedef struct {
    WCHAR name[70];
    Header h;
    Q bytes;
    WCHAR root[300];
} Saved;
// Lists one kind of file, newest first. key 0 lists every location. Unreadable files are left out,
// or deleted when `clean` is set.
static int listSaved(const WCHAR *pattern, const char *magic, Q key, Saved *out, int cap, int clean) {
    WCHAR path[700], *root = malloc(CAP * 4);
    WIN32_FIND_DATAW d;
    int n = 0;
    HANDLE f = root && scansPath(path, len(path), pattern) ? FindFirstFileW(path, &d) : INVALID_HANDLE_VALUE;
    if (f == INVALID_HANDLE_VALUE) {
        free(root);
        return 0;
    }
    do {
        if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY || wcslen(d.cFileName) >= len(out->name))
            continue;
        Saved s = {0};
        scansPath(path, len(path), d.cFileName);
        HANDLE h = openSaved(path, magic, &s.h, root, root + CAP);
        if (!h) {
            if (clean && GetLastError() != ERROR_SHARING_VIOLATION)
                DeleteFileW(path);
            continue;
        }
        CloseHandle(h);
        if (key && s.h.key != key)
            continue;
        wcscpy(s.name, d.cFileName);
        lstrcpynW(s.root, root, len(s.root));
        s.bytes = (Q)d.nFileSizeHigh << 32 | d.nFileSizeLow;
        if (clean && s.h.version == KEEP_VERSION && !memcmp(magic, "LUMASCAN", 8))
            s.bytes += checkpointBytes(path);
        int at = n < cap ? n++ : cap;
        while (at && out[at - 1].h.born < s.h.born) {
            if (at < cap)
                out[at] = out[at - 1];
            at--;
        }
        if (at < cap)
            out[at] = s;
    } while (FindNextFileW(f, &d));
    FindClose(f);
    free(root);
    return n;
}
static void dropSaved(const WCHAR *name) {
    WCHAR path[700];
    if (scansPath(path, len(path), name))
        DeleteFileW(path);
}
// Which summary to give up: the one whose neighbors are closest together for its age. Recent weeks stay
// dense, older ones thin out, and the first and the newest always stay.
static int spare(const Saved *s, int n) {
    int best = n - 2;
    double low = 1e300;
    for (int i = 1; i + 1 < n; i++) {
        double gap = (double)(s[i - 1].h.born - s[i + 1].h.born), age = (double)(s[0].h.born - s[i].h.born) + 36000000000.;
        if (gap / age < low) {
            low = gap / age;
            best = i;
        }
    }
    return max(0, best);
}
static void tidyHome(Q key) {
    enum { MOST = 400 };
    Saved *s = malloc(sizeof(Saved) * MOST);
    if (!s)
        return;
    int n = listSaved(L"*.luma", "LUMASCAN", 0, s, MOST, 1);
    Q sum = 0;
    for (int i = 0; i < n; i++) {
        sum += s[i].bytes;
        if (i && (i >= SCANS_KEPT || sum > SCANS_BYTES)) {
            sum -= s[i].bytes;
            dropSaved(s[i].name);
        }
    }
    n = listSaved(L"*.past", "LUMAPAST", key, s, MOST, 1);
    while (n > PASTS_KEPT) {
        int k = spare(s, n);
        dropSaved(s[k].name);
        memmove(s + k, s + k + 1, (--n - k) * sizeof *s);
    }
    n = listSaved(L"*.past", "LUMAPAST", 0, s, MOST, 0);
    sum = 0;
    for (int i = 0; i < n; i++)
        if ((sum += s[i].bytes) > PASTS_BYTES)
            dropSaved(s[i].name);
    free(s);
    // Leftovers of a window that ended while it was writing.
    WCHAR path[700];
    WIN32_FIND_DATAW d;
    if (!scansPath(path, len(path), L"*.tmp"))
        return;
    HANDLE f = FindFirstFileW(path, &d);
    if (f == INVALID_HANDLE_VALUE)
        return;
    do
        if (((Q)d.ftLastWriteTime.dwHighDateTime << 32 | d.ftLastWriteTime.dwLowDateTime) + 36000000000ull < fileClock())
            dropSaved(d.cFileName);
    while (FindNextFileW(f, &d));
    FindClose(f);
}
static int swapIn(const WCHAR *temp, const WCHAR *name) {
    WCHAR path[700];
    for (int i = 0; i < 20 && scansPath(path, len(path), name); i++) {
        if (MoveFileExW(temp, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            return 1;
        if (GetLastError() != ERROR_ACCESS_DENIED && GetLastError() != ERROR_SHARING_VIOLATION)
            break;
        Sleep(25);
    }
    DeleteFileW(temp);
    return 0;
}
// Saves a complete scan and its summary. Returns 1 when this scan, or a newer one, is in place.
static int saveIndex(const Index *x, const BYTE *gone, volatile LONG *cancel) {
    WCHAR scan[700], past[700], name[80];
    if (x->stopped || x->limited || x->stale || !x->n || !x->key || keeping() != KEEP_ON)
        return 0;
    Place *p = malloc(sizeof *p);
    int ok = 0;
    if (p && locate(x->root, p) && p->key == x->key && writeScan(x, gone, p, scan, cancel)) {
        if (!writePast(x, gone, p, past, cancel))
            *past = 0;
        HANDLE lock = lockHome(cancel);
        // Another window may have changed the setting or saved something newer in the meantime.
        if (lock && keeping() == KEEP_ON && !*cancel) {
            Saved now_[1];
            swprintf(name, len(name), L"%016llx.luma", x->key);
            ok = (listSaved(name, "LUMASCAN", x->key, now_, 1, 0) && now_->h.born > x->born) || swapIn(scan, name);
            DeleteFileW(scan);
            swprintf(name, len(name), L"%016llx-%016llx.past", x->key, x->born);
            if (*past)
                swapIn(past, name);
            tidyHome(x->key);
        } else {
            DeleteFileW(scan);
            if (*past)
                DeleteFileW(past);
        }
        if (lock)
            unlockHome(lock);
    }
    free(p);
    return ok;
}
// Everything Luma saved, for every location. The setting stays.
static int deleteSaved(void) {
    WCHAR path[700], one[700];
    WIN32_FIND_DATAW d;
    int left = 0;
    HANDLE lock = lockHome(NULL);
    if (scansPath(path, len(path), L"*")) {
        HANDLE f = FindFirstFileW(path, &d);
        if (f != INVALID_HANDLE_VALUE) {
            do {
                const WCHAR *dot = wcsrchr(d.cFileName, '.');
                if (dot && (!wcscmp(dot, L".luma") || !wcscmp(dot, L".past") || !wcscmp(dot, L".tmp"))) {
                    left += !scansPath(one, len(one), d.cFileName) || !DeleteFileW(one);
                }
            } while (FindNextFileW(f, &d));
            FindClose(f);
        }
        if (homeOf(path, len(path), L"\\Scans"))
            RemoveDirectoryW(path);
    }
    if (lock)
        unlockHome(lock);
    return !left;
}
// How much is stored: returns the number of locations.
static int storedNow(int *files, Q *sum) {
    WCHAR path[700];
    WIN32_FIND_DATAW d;
    int places = 0;
    *files = 0;
    *sum = 0;
    HANDLE f = scansPath(path, len(path), L"*") ? FindFirstFileW(path, &d) : INVALID_HANDLE_VALUE;
    if (f == INVALID_HANDLE_VALUE)
        return 0;
    do {
        if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            continue;
        const WCHAR *dot = wcsrchr(d.cFileName, '.');
        if (dot && !wcscmp(dot, L".luma")) {
            places++;
            if (scansPath(path, len(path), d.cFileName))
                *sum += checkpointBytes(path);
        }
        ++*files;
        *sum += (Q)d.nFileSizeHigh << 32 | d.nFileSizeLow;
    } while (FindNextFileW(f, &d));
    FindClose(f);
    return places;
}
// The full path of a saved location today, or 0 when its drive is not connected.
static int findPlace(const Saved *s, WCHAR *root, Place *p) {
    WCHAR *rel = malloc(CAP * 2), *was = malloc(CAP * 2), path[700], mounts[600];
    Header h;
    int ok = 0;
    if (rel && was && scansPath(path, len(path), s->name)) {
        HANDLE f = openSaved(path, "LUMASCAN", &h, was, rel);
        if (f) {
            CloseHandle(f);
            DWORD n = 0;
#define TRY(...) (!ok && swprintf(root, CAP - 16, __VA_ARGS__) > 0 && locate(root, p) && p->key == h.key && (ok = 1))
            TRY(L"%ls", was);
            // A new drive letter: ask Windows where this volume is now, then look at every drive.
            if (!ok && *h.volume && GetVolumePathNamesForVolumeNameW(h.volume, mounts, len(mounts), &n) && *mounts)
                TRY(L"%ls%ls", mounts, rel + 1);
            DWORD bits = *h.volume ? GetLogicalDrives() : 0;
            for (int i = 0; i < 26 && !ok; i++) {
                WCHAR drive[] = {'A' + i, ':', '\\', 0};
                UINT kind = bits >> i & 1 ? GetDriveTypeW(drive) : 0;
                if (kind == DRIVE_FIXED || kind == DRIVE_REMOVABLE)
                    TRY(L"%ls%ls", drive, rel + 1);
            }
#undef TRY
        }
    }
    free(rel);
    free(was);
    return ok;
}
