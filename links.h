// Space shared by several names of one file (hard links). The scanner notes which entries are the same
// file, links.blood decides which name carries the space. Folders use db.files as a count; for a file
// the same slot holds the next name of that file, so links cost no memory.
extern U lens_first(U *, size_t, U *, size_t, char *, size_t, U, U);
extern U lens_charge(U *, size_t, U *, size_t, char *, size_t, U *, size_t, Q *, size_t);
extern Q lens_allocated(U *, size_t, Q *, size_t);
enum { NO_LINKS, NARROW, WIDE, NTFS_REFS };
static struct { // Lives during one scan, under the scanner's gate.
    int mode, failed;
    U *slots, mask, used; // Hash table of entry + 1.
    Q *wide;              // Full file IDs where 32 bits are not enough.
    U ready;              // Entries of wide that have memory.
    U *pairs, count, room;
} names;
static void forgetNames(void) {
    release(names.slots);
    release(names.wide);
    free(names.pairs);
    ZeroMemory(&names, sizeof names);
}
// NTFS never holds more than 2^32 files, and the low half of a file ID is the file's record there.
// Other file systems use the whole ID, folded to 64 bits.
static void watchNames(HANDLE root, const WCHAR *path) {
    WCHAR kind[32] = L"";
    DWORD flags = 0;
    forgetNames();
    if (!GetVolumeInformationByHandleW(root, NULL, 0, NULL, NULL, &flags, kind, len(kind)) ||
        !(flags & FILE_SUPPORTS_HARD_LINKS))
        return;
    WCHAR drive[] = {path[0], ':', '\\', 0};
    int local = path[1] == ':' && GetDriveTypeW(drive) != DRIVE_REMOTE;
    names.mode = local && !wcscmp(kind, L"NTFS") ? NARROW : WIDE;
}
static Q foldId(const FILE_ID_128 *id) {
    Q part[2];
    memcpy(part, id, sizeof part);
    if ((!part[0] && !part[1]) || (part[0] == ~0ull && (!part[1] || part[1] == ~0ull)))
        return 0; // This drive has no file IDs.
    if (names.mode == NARROW)
        return (U)part[0];
    Q h = part[1] * 0x9e3779b97f4a7c15ull;
    h = part[0] ^ h ^ (h >> 31);
    return h ? h : 1;
}
static Q nameKey(const Index *x, U id) {
    return names.mode == NTFS_REFS ? x->refs[id] : names.wide ? names.wide[id] : x->files[id];
}
static U slotOf(Q key) { return (U)((key * 0x9e3779b97f4a7c15ull) >> 32) & names.mask; }
static int growNames(const Index *x) {
    U n = names.slots ? (names.mask + 1) * 2 : 1u << 16;
    U *old = names.slots, was = old ? names.mask + 1 : 0;
    U *next = VirtualAlloc(NULL, (size_t)n * 4, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!next)
        return 0;
    names.slots = next;
    names.mask = n - 1;
    for (U i = 0; i < was; i++)
        if (old[i]) {
            U at = slotOf(nameKey(x, old[i] - 1));
            while (next[at])
                at = (at + 1) & names.mask;
            next[at] = old[i];
        }
    release(old);
    return 1;
}
// Notes one file. Returns 1 when the scan has already met it under another name.
static int noteName(Index *x, U id, Q key) {
    if (!key)
        return 0;
    if (names.mode == WIDE) {
        if (!names.wide && !(names.wide = reserve(MAXN * 8ull))) {
            names.failed = 1;
            return 0;
        }
        while (names.ready <= id) {
            if (!commit(names.wide, (size_t)names.ready * 8, ((size_t)names.ready + 65536) * 8)) {
                names.failed = 1;
                return 0;
            }
            names.ready += 65536;
        }
        names.wide[id] = key;
    } else if (names.mode == NARROW)
        x->files[id] = (U)key;
    if ((!names.slots || names.used + names.used / 3 >= names.mask) && !growNames(x)) {
        names.failed = 1;
        return 0;
    }
    U at = slotOf(key);
    for (; names.slots[at]; at = (at + 1) & names.mask)
        if (nameKey(x, names.slots[at] - 1) == key) {
            if (names.count == names.room) {
                U room = names.room ? names.room * 2 : 1024;
                U *more = realloc(names.pairs, (size_t)room * 8);
                if (!more) {
                    names.failed = 1;
                    return 0;
                }
                names.pairs = more;
                names.room = room;
            }
            names.pairs[2 * names.count] = names.slots[at] - 1;
            names.pairs[2 * names.count++ + 1] = id;
            return 1;
        }
    names.slots[at] = id + 1;
    names.used++;
    return 0;
}
static U namesOf(const Index *x, U id) {
    U n = 1;
    if (!(x->par[id] & DIR))
        for (U j = x->files[id]; j && j != id; j = x->files[j])
            n++;
    return n;
}
// The name that carries the space of this file.
static U ownerOf(const Index *x, U id) {
    if (!(x->par[id] & DIR))
        for (U j = x->files[id]; j && j != id; j = x->files[j])
            if (x->disk[j] > x->disk[id])
                return j;
    return id;
}
// Space that a folder's files use but that counts at names outside it. Each file once.
static Q sharedElsewhere(const Index *x, U folder) {
    BYTE *in = x->shared ? calloc((x->n + 7) / 8, 1) : NULL;
    Q sum = 0;
    if (!in)
        return 0;
    in[folder >> 3] |= 1u << (folder & 7);
    for (U i = folder + 1; i < x->n; i++) {
        U p = x->par[i] & ~DIR;
        if (!(in[p >> 3] >> (p & 7) & 1))
            continue;
        in[i >> 3] |= 1u << (i & 7);
        if ((x->par[i] & DIR) || !x->files[i] || x->disk[i])
            continue;
        U owner = ownerOf(x, i), first = i;
        for (U j = x->files[i]; j && j != i; j = x->files[j]) // The lowest name inside speaks for the file.
            if (j < first && (in[j >> 3] >> (j & 7) & 1))
                first = j;
        // IDs follow their parents, so an owner with a lower ID is already marked if it is inside.
        U up = owner;
        while (up > folder)
            up = x->par[up] & ~DIR;
        if (first == i && up != folder)
            sum += x->disk[owner];
    }
    free(in);
    return sum;
}
// Windows updates a listing only for the name that a program used. When names disagree, ask the file.
static U settleNames(Index *x) {
    static WCHAR path[CAP], native[CAP + 16];
    U asked = 0;
    for (U k = 0; k < names.count; k++) {
        U a = names.pairs[2 * k], b = names.pairs[2 * k + 1];
        if (x->size[a] == x->size[b] && x->disk[a] == x->disk[b])
            continue;
        FILE_STANDARD_INFO info;
        HANDLE h = INVALID_HANDLE_VALUE;
        if (fullIn(x, b, path) && nativePath(path, native, len(native)))
            h = CreateFileW(native, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                            OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
        if (h == INVALID_HANDLE_VALUE)
            continue; // The larger value stands.
        if (GetFileInformationByHandleEx(h, FileStandardInfo, &info, sizeof info)) {
            asked++;
            for (U j = x->files[a], at = a;; at = j, j = x->files[j]) {
                x->size[at] = info.EndOfFile.QuadPart;
                x->disk[at] = info.AllocationSize.QuadPart;
                if (j == a || !j)
                    break;
            }
        }
        CloseHandle(h);
    }
    return asked;
}
// After a scan: link the names, then let one of them carry the space.
static void joinNames(Index *x) {
    if (!names.mode)
        return;
    for (U i = 0; i < x->n; i++)
        if (!(x->par[i] & DIR))
            x->files[i] = 0;
    for (U k = 0; k < names.count; k++) {
        U a = names.pairs[2 * k], b = names.pairs[2 * k + 1];
        x->files[b] = x->files[a] ? x->files[a] : a;
        x->files[a] = b;
    }
    settleNames(x);
    forgetNames();
}
// Work out everything that follows from the entries themselves. Scans and saved scans both end here.
static void addUp(Index *x) {
    x->shared = lens_charge(x->par, x->n, x->off, x->n + 1, x->pool, x->used, x->files, x->n, x->disk, x->n);
    lens_total(x->par, x->n, x->size, x->n, x->files, x->n);
    lens_allocated(x->par, x->n, x->disk, x->n);
    lens_latest(x->par, x->n, x->when, x->n);
}
