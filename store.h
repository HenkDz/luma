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
                    size_t, U *, size_t, BYTE *, size_t, U);
extern U lens_sort_date(U *, size_t, U *, size_t, U *, size_t);
extern U lens_latest(U *, size_t, U *, size_t);
extern U lens_sort(Q *, size_t, U *, size_t, U *, size_t);
extern U lens_map(U *, size_t, Q *, size_t, U *, size_t, U, U);
static struct {
    U *par, *off, *files, *ids, *tmp;
    Q *size, *disk;
    U *when;   // Last write in minutes since 1601. Folders hold the newest file inside.
    BYTE *kin; // File family, see types.h. Built after the scan.
    char *pool;
    U n, used, capacity, committed, hits, errors, links;
    int limited;
    WCHAR root[CAP];
} db;
static volatile LONG stop;
static LARGE_INTEGER hz;
static U minutesOf(Q filetime) { return (U)(filetime / 600000000u); }
static U clockNow(void) {
    FILETIME t;
    GetSystemTimeAsFileTime(&t);
    return minutesOf((Q)t.dwHighDateTime << 32 | t.dwLowDateTime);
}
static double now(void) {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return 1000.0 * t.QuadPart / hz.QuadPart;
}
static void release(void *p) {
    if (p)
        VirtualFree(p, 0, MEM_RELEASE);
}
static void reset(void) {
    release(db.par);
    release(db.off);
    release(db.files);
    release(db.ids);
    release(db.tmp);
    release(db.size);
    release(db.disk);
    release(db.pool);
    release(db.when);
    free(db.kin);
    ZeroMemory(&db, sizeof db);
}
static void *reserve(size_t n) { return VirtualAlloc(NULL, n, MEM_RESERVE, PAGE_READWRITE); }
static int commit(void *p, size_t start, size_t end) {
    return p && (start >= end ||
                 VirtualAlloc((char *)p + start, end - start, MEM_COMMIT, PAGE_READWRITE) != NULL);
}
static int grow(U bytes) {
    if (db.n >= MAXN || bytes > 0xfffe0000u - db.used)
        return 0;
    if (db.n == db.capacity) {
        size_t a = db.capacity, b = a + 16384;
        if (!a) {
            db.par = reserve(MAXN * 4ull);
            db.files = reserve(MAXN * 4ull);
            db.size = reserve(MAXN * 8ull);
            db.disk = reserve(MAXN * 8ull);
            db.when = reserve(MAXN * 4ull);
            db.off = reserve(MAXN * 4ull + 65536);
            db.pool = reserve(1ull << 32);
        }
        if (!commit(db.par, a * 4, b * 4) || !commit(db.files, a * 4, b * 4) ||
            !commit(db.disk, a * 8, b * 8) || !commit(db.size, a * 8, b * 8) ||
            !commit(db.when, a * 4, b * 4) || !commit(db.off, a * 4, b * 4 + 4))
            return 0;
        db.capacity = (U)b;
    }
    if (db.used + bytes > db.committed) {
        U b = (db.used + bytes + 65535u) & ~65535u;
        if (!commit(db.pool, db.committed, b))
            return 0;
        db.committed = b;
    }
    return 1;
}
static int add(const char *s, U bytes, U par, Q size) {
    if (!grow(bytes)) {
        db.limited = 1;
        return 0;
    }
    U i = db.n++;
    db.par[i] = par;
    db.disk[i] = db.size[i] = size;
    memcpy(db.pool + db.used, s, bytes);
    db.used += bytes;
    db.off[i + 1] = db.used;
    return 1;
}
static int wideAdd(const WCHAR *name, U flags, Q size) {
    char u[4096];
    int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, name, -1, u, sizeof u, NULL, NULL);
    if (!n) {
        db.errors++;
        return 1;
    }
    return add(u, n - 1, flags, size);
}
static int itemName(U i, WCHAR *dst, int cap) {
    if (cap <= 0)
        return 0;
    int w = MultiByteToWideChar(CP_UTF8, 0, db.pool + db.off[i], db.off[i + 1] - db.off[i], dst,
                                cap - 1);
    dst[w] = 0;
    return w;
}
// Rebuild a path on demand, never keep absolute paths for each file.
static int full(U id, WCHAR *out) {
    WCHAR name[1024];
    U stack[CAP / 2];
    int n = 0;
    while (id) {
        if (n >= CAP / 2)
            return 0;
        stack[n++] = id;
        id = db.par[id] & ~DIR;
    }
    size_t used = wcslen(db.root);
    wcscpy(out, db.root);
    while (n) {
        int m = itemName(stack[--n], name, len(name));
        if (!m || used + m + 2 >= CAP)
            return 0;
        if (out[used - 1] != L'\\')
            out[used++] = L'\\';
        memcpy(out + used, name, (m + 1) * sizeof(WCHAR));
        used += m;
    }
    return 1;
}
