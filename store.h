// The index: parallel arrays with stable addresses, one name pool, no stored paths.
typedef uint32_t U;
typedef uint64_t Q;
#define DIR 0x80000000u
#define ALL 0xffffffffu
#define MAXN 64000000u
#define CAP 32768
#define TILES 96
#define DONE (WM_APP + 2)
#define len(a) (sizeof(a) / sizeof(*a))
extern Q lens_total(U *, size_t, Q *, size_t, U *, size_t);
extern U lens_query(U *, size_t, U *, size_t, char *, size_t, Q *, size_t, char *, size_t, U, U *,
                    size_t, U *, size_t, BYTE *, size_t, U *, size_t, U);
extern U lens_sort_date(U *, size_t, U *, size_t, U *, size_t);
extern U lens_latest(U *, size_t, U *, size_t);
extern U lens_sort(Q *, size_t, U *, size_t, U *, size_t);
extern U lens_map(U *, size_t, Q *, size_t, U *, size_t, U, U);
// One span per contiguous batch of siblings, without copying names or per-file metadata.
typedef struct {
    U first, end;
} Span;
typedef struct {
    U folder, links, errors;
} FolderIssue;
typedef struct {
    U *par, *off, *ids;
    U *files;  // Folders: files below. Files: the next name of the same file, or 0. See links.blood.
    Q *size, *disk;
    U *when;   // Last write in minutes since 1601. Folders hold the newest file inside.
    BYTE *kin; // File family, see types.h. Built after the scan.
    char *pool;
    Span *spans;
    U *bad;    // Folders that could not be read.
    Q *refs;   // NTFS references, present only with a journal checkpoint.
    FolderIssue *issues;
    U issueCount, issueCapacity;
    Q journal;
    USN journalNext;
    U n, used, capacity, committed, hits, errors, links, nspans, bads, folders;
    U shared;  // Names whose space is counted at another name of the same file.
    int limited, stopped;
    int stale; // Read from a saved scan and not confirmed yet.
    Q born;    // FILETIME when the scan began.
    Q key;     // The location's identity, see keep.h. 0 when it cannot be saved.
    WCHAR root[CAP];
} Index;
static Index db;    // What the window shows.
static Index fresh; // A refresh in progress. Only its own thread touches it.
static volatile LONG stop;
static LARGE_INTEGER hz;
static U minutesOf(Q filetime) { return (U)(filetime / 600000000u); }
static Q fileClock(void) {
    FILETIME t;
    GetSystemTimeAsFileTime(&t);
    return (Q)t.dwHighDateTime << 32 | t.dwLowDateTime;
}
static U clockNow(void) { return minutesOf(fileClock()); }
static double now(void) {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return 1000.0 * t.QuadPart / hz.QuadPart;
}
static void release(void *p) {
    if (p)
        VirtualFree(p, 0, MEM_RELEASE);
}
static void reset(Index *x) {
    release(x->par);
    release(x->off);
    release(x->files);
    release(x->ids);
    release(x->size);
    release(x->disk);
    release(x->pool);
    release(x->when);
    release(x->refs);
    free(x->kin);
    free(x->spans);
    free(x->bad);
    free(x->issues);
    ZeroMemory(x, sizeof *x);
}
static void *reserve(size_t n) { return VirtualAlloc(NULL, n, MEM_RESERVE, PAGE_READWRITE); }
static int commit(void *p, size_t start, size_t end) {
    return p && (start >= end ||
                 VirtualAlloc((char *)p + start, end - start, MEM_COMMIT, PAGE_READWRITE) != NULL);
}
static int grow(Index *x, U bytes) {
    if (x->n >= MAXN || bytes > 0xfffe0000u - x->used)
        return 0;
    if (x->n == x->capacity) {
        size_t a = x->capacity, b = a + 16384;
        if (!a) {
            x->par = reserve(MAXN * 4ull);
            x->files = reserve(MAXN * 4ull);
            x->size = reserve(MAXN * 8ull);
            x->disk = reserve(MAXN * 8ull);
            x->when = reserve(MAXN * 4ull);
            x->off = reserve(MAXN * 4ull + 65536);
            x->pool = reserve(1ull << 32);
            if (x->journal && !(x->refs = reserve(MAXN * 8ull)))
                x->journal = 0;
        }
        if (!commit(x->par, a * 4, b * 4) || !commit(x->files, a * 4, b * 4) ||
            !commit(x->disk, a * 8, b * 8) || !commit(x->size, a * 8, b * 8) ||
            !commit(x->when, a * 4, b * 4) || !commit(x->off, a * 4, b * 4 + 4) ||
            (x->refs && !commit(x->refs, a * 8, b * 8)))
            return 0;
        x->capacity = (U)b;
    }
    if (x->used + bytes > x->committed) {
        U b = (x->used + bytes + 65535u) & ~65535u;
        if (!commit(x->pool, x->committed, b))
            return 0;
        x->committed = b;
    }
    return 1;
}
static void recordIssue(Index *x, U folder, U links, U errors) {
    x->links += links;
    x->errors += errors;
    if (!x->journal || (!links && !errors))
        return;
    if (x->issueCount == x->issueCapacity) {
        U capacity = x->issueCapacity ? x->issueCapacity * 2 : 64;
        FolderIssue *more = realloc(x->issues, capacity * sizeof(*more));
        if (!more) {
            x->journal = 0;
            return;
        }
        x->issues = more;
        x->issueCapacity = capacity;
    }
    x->issues[x->issueCount++] = (FolderIssue){folder, links, errors};
}
static int byIssue(const void *a, const void *b) {
    return (int)((const FolderIssue *)a)->folder - (int)((const FolderIssue *)b)->folder;
}
static int add(Index *x, const char *s, U bytes, U par, Q size) {
    if (!grow(x, bytes)) {
        x->limited = 1;
        return 0;
    }
    U i = x->n++;
    x->par[i] = par;
    x->disk[i] = x->size[i] = size;
    memcpy(x->pool + x->used, s, bytes);
    x->used += bytes;
    x->off[i + 1] = x->used;
    return 1;
}
static int wideAdd(Index *x, const WCHAR *name, U flags, Q size) {
    char u[4096];
    int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, name, -1, u, sizeof u, NULL, NULL);
    if (!n) {
        x->errors++;
        return 1;
    }
    return add(x, u, n - 1, flags, size);
}
static int nameIn(const Index *x, U i, WCHAR *dst, int cap) {
    if (cap <= 0)
        return 0;
    int w = MultiByteToWideChar(CP_UTF8, 0, x->pool + x->off[i], x->off[i + 1] - x->off[i], dst,
                                cap - 1);
    dst[w] = 0;
    return w;
}
// Rebuild a path on demand, never keep absolute paths for each file.
static int fullIn(const Index *x, U id, WCHAR *out) {
    WCHAR name[1024];
    U stack[CAP / 2];
    int n = 0;
    while (id) {
        if (n >= CAP / 2)
            return 0;
        stack[n++] = id;
        id = x->par[id] & ~DIR;
    }
    size_t used = wcslen(x->root);
    wcscpy(out, x->root);
    while (n) {
        int m = nameIn(x, stack[--n], name, len(name));
        if (!m || used + m + 2 >= CAP)
            return 0;
        if (out[used - 1] != L'\\')
            out[used++] = L'\\';
        memcpy(out + used, name, (m + 1) * sizeof(WCHAR));
        used += m;
    }
    return 1;
}
static int itemName(U i, WCHAR *dst, int cap) { return nameIn(&db, i, dst, cap); }
static int full(U id, WCHAR *out) { return fullIn(&db, id, out); }
// The form that Windows accepts at any length.
static int nativePath(const WCHAR *path, WCHAR *out, int cap) {
    if (path[0] == L'\\' && path[1] == L'\\')
        return swprintf(out, cap, L"\\\\?\\UNC\\%ls", path + 2) > 0;
    return swprintf(out, cap, L"\\\\?\\%ls", path) > 0;
}
