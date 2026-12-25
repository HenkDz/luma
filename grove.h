// Finds the linked worktrees of every repository on the scanned location and looks at each one. Git's own records say
// which there are, so it does not matter which tool made them. All of this only reads: worktrees.blood decides from the
// facts collected here, and fell.h asks for them once more before it removes anything.
#include <aclapi.h>
extern U lens_judge(U facts, U made);
extern U lens_tidy(U facts, U made);
extern U lens_recent(U clock, U touched);
extern U lens_state(BYTE x, BYTE y);
extern U lens_private(char *, size_t);
extern U lens_ignored(char *, size_t);
extern U lens_output(char *, size_t, U beside);
enum { // The same bits as in worktrees.blood.
    F_MAIN = 1, F_GONE = 2, F_AWAY = 4, F_LINKED = 8, F_HOLDS = 16, F_BROKE = 32, F_LOCKED = 64, F_RUNS = 128, F_OPEN = 256, F_RECENT = 512,
    F_CONFLICT = 1024, F_CHANGED = 2048, F_UNTRACKED = 4096, F_LOST = 8192, F_STEP = 16384, F_IGNORED = 32768, F_HIDDEN = 65536,
    F_MODULES = 131072, F_NESTED = 262144, F_REFS = 524288, F_AHEAD = 1048576, F_OWNER = 2097152, F_ALL = 22
};
enum { MADE_PLACE = 1, MADE_STATUS = 2, MADE_FILES = 4, MADE_COMMITS = 8, MADE_WALK = 16, MADE_USES = 32, MADE_NOTES = 64 };
enum { T_NONE, T_SAFE, T_LOOK, T_BUSY, T_GONE, T_AWAY, T_GROUPS };
enum { WAY_NEVER, WAY_REMOVE, WAY_FORCE, WAY_OWN };
enum { C_TRACKED, C_UNTRACKED, C_IGNORED };
enum { I_UNKNOWN, I_AGAIN, I_PRIVATE, I_DATA, I_PAPER };
typedef struct {
    size_t path, from; // Offsets in Tree.text. from: the old name, or 0.
    Q size;
    U when, files;     // files: for a folder that stands for what is in it.
    BYTE kind, state, secret, gone;
} Edit;
typedef struct {
    size_t path;
    Q disk;
    U files;
    BYTE rule;
} Part;
typedef struct {
    WCHAR *folder, *main, name[120]; // folder: the shared Git folder. main: the main checkout, never offered.
    WCHAR *config;                   // Turns the filters off that this repository names.
    WCHAR why[160];
    int failed, remote;              // remote: it has branches of a remote.
    U trees, orphans;
    Q weight;                        // For the list by project. Only the window uses these two.
    BYTE shut;
} Repo;
typedef struct {
    const Repo *repo;
    WCHAR *path, *admin; // admin: the part of the Git folder that belongs to this worktree.
    WCHAR head[72], branch[260], subject[160], lockWhy[160], note[160], by[80], step[24];
    int detached, locked;
    volatile LONG ready;
    U facts, made, verdict;
    // ignored: files that may exist only here. shut: every ignored file. again: items that a tool can make again.
    U conflicts, changed, untracked, ignored, again, shut, hidden, ahead, lost, date, touched, files, listed;
    Q size, disk, deps, built, mark;
    WCHAR *text;
    size_t used, room;
    Edit *change;
    U changes;
    Part *part;
    U parts;
    BYTE ticked, dropped; // Only for the window. dropped: removed since the search.
} Tree;
static U groveAge; // Minutes that a test lets pass.
#define CHANGES_KEPT 5000 // Of one worktree in the list. All of them are counted.
static int groupOfTree(const Tree *t) { return t->verdict & 15; }
static int wayOf(const Tree *t) { return t->verdict >> 4 & 15; }
static const WCHAR *treeText(const Tree *t, size_t at_) { return t->text + at_; }
static void emptyTree(Tree *t) { // Back to what the list of worktrees said.
    free(t->text);
    free(t->change);
    free(t->part);
    t->text = NULL;
    t->change = NULL;
    t->part = NULL;
    t->used = t->room = 0;
    t->facts = t->made = t->verdict = t->changes = t->parts = t->conflicts = t->changed = t->untracked = t->ignored = t->again = t->shut = t->hidden = 0;
    t->ahead = t->lost = t->touched = t->files = 0;
    t->size = t->disk = t->deps = t->built = t->mark = 0;
    *t->note = *t->by = *t->step = 0;
}
static void freeTree(Tree *t) {
    emptyTree(t);
    free(t->path);
    free(t->admin);
    ZeroMemory(t, sizeof *t);
}
static size_t putText(Tree *t, const WCHAR *s, size_t n) {
    if (t->used + n + 2 > t->room) {
        size_t more_ = max(t->room * 2, t->used + n + 4096);
        WCHAR *p = realloc(t->text, more_ * sizeof(WCHAR));
        if (!p)
            return 0;
        t->text = p;
        t->room = more_;
    }
    if (!t->used)
        t->text[t->used++] = 0; // Offset 0 is the empty text.
    size_t at_ = t->used;
    wmemcpy(t->text + at_, s, n);
    t->text[at_ + n] = 0;
    t->used += n + 1;
    return at_;
}
static size_t putBytes(Tree *t, const char *s, size_t n) {
    WCHAR *w = widen(s, n);
    size_t at_ = w ? putText(t, w, wcslen(w)) : 0;
    free(w);
    for (WCHAR *p = at_ ? t->text + at_ : NULL; p && *p; p++)
        if (*p == '/')
            *p = '\\';
    return at_;
}
static void broke(Tree *t, const WCHAR *why) {
    t->facts |= F_BROKE;
    if (!*t->note)
        lstrcpynW(t->note, why, len(t->note));
}
// Small files of Git -------------------------------------------------------------------------------
static int readSmall(const WCHAR *path, char *out, int cap) { // The first line, without its end. -1 when it cannot be read.
    WCHAR *native = malloc((CAP + 16) * sizeof(WCHAR));
    DWORD n = 0;
    int ok = 0;
    *out = 0;
    if (native && wcslen(path) < CAP - 8 && nativePath(path, native, CAP + 16)) {
        HANDLE h = CreateFileW(native, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
        ok = h != INVALID_HANDLE_VALUE && ReadFile(h, out, cap - 1, &n, NULL);
        if (h != INVALID_HANDLE_VALUE)
            CloseHandle(h);
    }
    free(native);
    out[ok ? n : 0] = 0;
    out[strcspn(out, "\r\n")] = 0;
    return ok ? (int)strlen(out) : -1;
}
static DWORD attributes(const WCHAR *path) { // At any length. Links are not followed.
    WCHAR *native = malloc((CAP + 16) * sizeof(WCHAR));
    DWORD a = INVALID_FILE_ATTRIBUTES;
    if (native && wcslen(path) < CAP - 8 && nativePath(path, native, CAP + 16))
        a = GetFileAttributesW(native);
    DWORD e = GetLastError();
    free(native);
    SetLastError(e);
    return a;
}
static WCHAR *joined(const WCHAR *a, const WCHAR *b) {
    size_t n = wcslen(a) + wcslen(b) + 2;
    WCHAR *s = malloc(n * sizeof(WCHAR));
    if (s)
        swprintf(s, n, a[0] && a[wcslen(a) - 1] == '\\' ? L"%ls%ls" : L"%ls\\%ls", a, b);
    return s;
}
// A path as Git writes it. When it is relative, it starts at base. NULL unless it lies on a drive with a letter.
static WCHAR *gitPlace(const char *s, const WCHAR *base) {
    WCHAR *w = widen(s, strlen(s)), *all = NULL, *out = NULL;
    for (WCHAR *p = w; p && *p; p++)
        if (*p == '/')
            *p = '\\';
    if (w && iswalpha(w[0]) && w[1] == ':' && w[2] == '\\')
        all = _wcsdup(w);
    else if (w && *w && *w != '\\' && base)
        all = joined(base, w);
    DWORD n = all ? GetFullPathNameW(all, 0, NULL, NULL) : 0;
    if (n && n < CAP && (out = malloc((n + 1ull) * sizeof(WCHAR)))) {
        GetFullPathNameW(all, n + 1, out, NULL);
        trimSlash(out);
        if (!iswalpha(out[0]) || out[1] != ':')
            free(out), out = NULL;
    }
    free(w);
    free(all);
    return out;
}
static WCHAR *noted(const WCHAR *folder, const WCHAR *name, const char *before) { // The path in a small file such as commondir.
    char s[4096];
    WCHAR *file = joined(folder, name), *out = NULL;
    size_t n = strlen(before);
    if (file && readSmall(file, s, sizeof s) > 0 && !strncmp(s, before, n))
        out = gitPlace(s + n + strspn(s + n, " "), folder);
    free(file);
    return out;
}
static int existsIn(const WCHAR *folder, const WCHAR *name) {
    WCHAR *s = joined(folder, name);
    int hit = s && attributes(s) != INVALID_FILE_ATTRIBUTES;
    free(s);
    return hit;
}
static Q stampOf(const WCHAR *folder, const WCHAR *name) {
    WIN32_FILE_ATTRIBUTE_DATA d;
    WCHAR *s = joined(folder, name);
    int ok = s && GetFileAttributesExW(s, GetFileExInfoStandard, &d);
    free(s);
    return ok ? (Q)d.ftLastWriteTime.dwHighDateTime << 32 | d.ftLastWriteTime.dwLowDateTime : 0;
}
static int holdsFiles(const WCHAR *folder, int deep) { // Any file at or below it?
    WCHAR *all = joined(folder, L"*");
    WIN32_FIND_DATAW f;
    int hit = 0;
    HANDLE h = all ? FindFirstFileW(all, &f) : INVALID_HANDLE_VALUE;
    free(all);
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    do {
        if (!wcscmp(f.cFileName, L".") || !wcscmp(f.cFileName, L".."))
            continue;
        if (!(f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
            hit = 1;
        else if (deep && !(f.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
            WCHAR *below = joined(folder, f.cFileName);
            hit = below && holdsFiles(below, deep - 1);
            free(below);
        }
    } while (!hit && FindNextFileW(h, &f));
    FindClose(h);
    return hit;
}

// Which programs use what -----------------------------------------------------------------------------
typedef struct {
    WCHAR *path; // In lower case.
    DWORD pid;
    BYTE runs;
} Use;
typedef struct {
    Use *list;
    U n, room;
    int ok;
} Uses;
typedef struct {
    PVOID object;
    ULONG_PTR pid, handle;
    ULONG access;
    USHORT trace, type;
    ULONG attributes, reserved;
} OpenHandle;
typedef struct {
    ULONG_PTR n, reserved;
    OpenHandle all[1];
} OpenHandles;
typedef struct { // Everything the thread touches. It may outlive the search when a driver never answers.
    Uses uses;
    OpenHandles *open;
    volatile LONG at, done;
    USHORT kind;
    WCHAR path[CAP + 16];
} Watch;
static void noteUse(Uses *u, WCHAR *path, DWORD pid, int runs) {
    if (!wcsncmp(path, L"\\\\?\\", 4))
        path += 4;
    if (path[1] != ':' || !path[2] || !path[3])
        return;
    if (u->n == u->room) {
        Use *more_ = realloc(u->list, (u->room = u->room ? u->room * 2 : 4096) * sizeof(Use));
        if (!more_) {
            u->ok = 0;
            u->room = u->n;
            return;
        }
        u->list = more_;
    }
    WCHAR *s = _wcsdup(path);
    if (!s) {
        u->ok = 0;
        return;
    }
    CharLowerW(s);
    u->list[u->n++] = (Use){s, pid, (BYTE)runs};
}
static void freeUses(Uses *u) {
    for (U i = 0; i < u->n; i++)
        free(u->list[i].path);
    free(u->list);
    ZeroMemory(u, sizeof *u);
}
static DWORD WINAPI watchFiles(void *p) {
    Watch *w = p;
    HANDLE from = NULL;
    ULONG_PTR pid = 0;
    for (;;) {
        LONG i = w->at;
        if (i >= (LONG)w->open->n)
            break;
        const OpenHandle *o = w->open->all + i;
        if (o->type == w->kind && o->pid != GetCurrentProcessId()) {
            if (o->pid != pid) {
                if (from)
                    CloseHandle(from);
                from = OpenProcess(PROCESS_DUP_HANDLE, FALSE, (DWORD)(pid = o->pid));
            }
            HANDLE h;
            if (from && DuplicateHandle(from, (HANDLE)o->handle, GetCurrentProcess(), &h, 0, FALSE, 0)) {
                if (GetFileType(h) == FILE_TYPE_DISK) {
                    DWORD n = GetFinalPathNameByHandleW(h, w->path, CAP, 0);
                    if (n && n < CAP)
                        noteUse(&w->uses, w->path, (DWORD)pid, 0);
                }
                CloseHandle(h);
            }
        }
        InterlockedIncrement(&w->at);
    }
    if (from)
        CloseHandle(from);
    InterlockedExchange(&w->done, 1);
    return 0;
}
// Reads which files and folders are open, and which programs run. Programs of other accounts do not show theirs.
static Uses readUses(volatile LONG *cancel) {
    typedef LONG(NTAPI * Query)(ULONG, void *, ULONG, ULONG *);
    Query query_ = (Query)(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQuerySystemInformation");
    Uses out = {0};
    Watch *w = calloc(1, sizeof *w);
    HANDLE mine = CreateFileW(L"NUL", 0, 7, NULL, OPEN_EXISTING, 0, NULL), thread = NULL;
    for (ULONG size = 1 << 25, got; w && query_ && size && size <= 1u << 30; size *= 2) {
        w->open = room(size);
        LONG status = w->open ? query_(64, w->open, size, &got) : -1;
        if (!status)
            break;
        release(w->open);
        w->open = NULL;
        if (status != (LONG)0xC0000004) // Only a buffer that was too small is worth another try.
            break;
    }
    if (w && w->open) {
        for (ULONG_PTR i = 0; i < w->open->n; i++)
            if (w->open->all[i].pid == GetCurrentProcessId() && (HANDLE)w->open->all[i].handle == mine)
                w->kind = w->open->all[i].type;
        w->uses.ok = w->kind != 0;
        thread = w->uses.ok ? CreateThread(NULL, 0, watchFiles, w, 0, NULL) : NULL;
    }
    CloseHandle(mine);
    if (!thread) {
        if (w)
            release(w->open);
        free(w);
        return out;
    }
    LONG seen = -1;
    for (int still_ = 0; WaitForSingleObject(thread, 100) == WAIT_TIMEOUT && still_ < 50;) {
        still_ = w->at == seen ? still_ + 1 : 0;
        seen = w->at;
        if (cancel && *cancel)
            break;
    }
    if (!w->done) { // Something hangs, or nobody waits any more. The thread keeps its memory.
        CloseHandle(thread);
        return out;
    }
    CloseHandle(thread);
    out = w->uses;
    release(w->open);
    free(w);
    DWORD *pids = malloc(65536 * sizeof(DWORD)), got = 0;
    WCHAR *path = malloc(CAP * sizeof(WCHAR));
    if (pids && path && EnumProcesses(pids, 65536 * sizeof(DWORD), &got))
        for (DWORD i = 0; i < got / sizeof(DWORD); i++) {
            HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pids[i]);
            DWORD n = CAP;
            if (h && QueryFullProcessImageNameW(h, 0, path, &n))
                noteUse(&out, path, pids[i], 1);
            if (h)
                CloseHandle(h);
        }
    else
        out.ok = 0;
    free(pids);
    free(path);
    return out;
}
static void programName(DWORD pid, WCHAR *out, int cap) {
    WCHAR path[1000];
    DWORD n = len(path);
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    lstrcpynW(out, L"A program", cap);
    if (h && QueryFullProcessImageNameW(h, 0, path, &n)) {
        PathRemoveExtensionW(path);
        lstrcpynW(out, PathFindFileNameW(path), cap);
    }
    if (h)
        CloseHandle(h);
}
static WCHAR *realPath(const WCHAR *path) { // Without links and short names, the way Git writes it.
    WCHAR *native = malloc((CAP + 16) * sizeof(WCHAR)), *out = NULL;
    if (native && nativePath(path, native, CAP + 16)) {
        HANDLE h = CreateFileW(native, FILE_READ_ATTRIBUTES, 7, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
        DWORD n = h == INVALID_HANDLE_VALUE ? 0 : GetFinalPathNameByHandleW(h, native, CAP + 16, 0);
        if (n && n < CAP)
            out = _wcsdup(!wcsncmp(native, L"\\\\?\\", 4) ? native + 4 : native);
        if (h != INVALID_HANDLE_VALUE)
            CloseHandle(h);
    }
    free(native);
    return out;
}
static WCHAR *finalPath(const WCHAR *path) { // The same in lower case, to compare.
    WCHAR *out = realPath(path);
    if (out)
        CharLowerW(out);
    return out;
}
static void lookAtUses(Tree *t, const Uses *u) {
    WCHAR *here = finalPath(t->path);
    if (!here || !u->ok)
        broke(t, L"Luma could not tell which programs use it");
    else {
        size_t n = wcslen(here);
        const Use *found = NULL;
        for (U i = 0; i < u->n; i++)
            if (!wcsncmp(u->list[i].path, here, n) && (!u->list[i].path[n] || u->list[i].path[n] == '\\')) {
                t->facts |= u->list[i].runs ? F_RUNS : F_OPEN;
                if (!found || u->list[i].runs > found->runs)
                    found = u->list + i;
            }
        if (found)
            programName(found->pid, t->by, len(t->by));
        t->made |= MADE_USES;
    }
    free(here);
}

// The files of one worktree ------------------------------------------------------------------------------
typedef struct {
    Index x;
    Q *stamp;         // FILETIME of each entry.
    U *kid, *kids;    // Children of a folder lie side by side.
    BYTE *link;       // 1: junction. 2: symbolic link. 3: something else that is not a plain file.
    BYTE *state, *deep, *rest; // rest: a folder that a tool can make again, and that Git ignores.
    U *near_;
    U room, odd;
    int failed;
} Walk;
static void freeWalk(Walk *w) {
    reset(&w->x);
    free(w->stamp);
    free(w->kid);
    free(w->kids);
    free(w->link);
    free(w->state);
    free(w->deep);
    free(w->rest);
    free(w->near_);
    ZeroMemory(w, sizeof *w);
}
static int widerWalk(Walk *w) {
    if (w->x.n < w->room)
        return 1;
    U room_ = w->room ? w->room * 2 : 8192;
    void *a = realloc(w->stamp, room_ * 8ull), *b = realloc(w->kid, room_ * 4ull), *c = realloc(w->kids, room_ * 4ull), *d = realloc(w->link, room_);
    w->stamp = a ? a : w->stamp;
    w->kid = b ? b : w->kid;
    w->kids = c ? c : w->kids;
    w->link = d ? d : w->link;
    if (!a || !b || !c || !d)
        return 0;
    w->room = room_;
    return 1;
}
// Reads names, sizes and dates below path. Links are noted and never entered.
static int walkTree(Walk *w, const WCHAR *path, volatile LONG *cancel) {
    ZeroMemory(w, sizeof *w);
    BYTE *part = malloc(1 << 16);
    WCHAR *here = malloc((CAP + 16) * sizeof(WCHAR)), *native = malloc((CAP + 32) * sizeof(WCHAR));
    int ok = part && here && native && wcslen(path) < CAP - 16 && widerWalk(w) && add(&w->x, "", 0, DIR, 0);
    if (ok) {
        wcscpy(w->x.root, path);
        w->stamp[0] = w->kid[0] = w->kids[0] = w->link[0] = 0;
        w->x.when[0] = w->x.files[0] = 0;
    }
    for (U i = 0; ok && i < w->x.n; i++) {
        if (!(w->x.par[i] & DIR) || w->link[i])
            continue;
        if (cancel && *cancel) {
            ok = 0;
            break;
        }
        if (!fullIn(&w->x, i, here) || !nativePath(here, native, CAP + 16)) {
            w->x.errors++;
            continue;
        }
        HANDLE h = CreateFileW(native, FILE_LIST_DIRECTORY, 7, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
        if (h == INVALID_HANDLE_VALUE) {
            w->x.errors++;
            continue;
        }
        w->kid[i] = w->x.n;
        while (ok && GetFileInformationByHandleEx(h, FileFullDirectoryInfo, part, 1 << 16)) {
            FILE_FULL_DIR_INFO *f = (FILE_FULL_DIR_INFO *)part;
            for (;;) {
                WCHAR name[260 * 2];
                int n = (int)min(f->FileNameLength / 2, len(name) - 1);
                wmemcpy(name, f->FileName, n);
                name[n] = 0;
                if (wcscmp(name, L".") && wcscmp(name, L"..")) {
                    int linked = (f->FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0, dir = (f->FileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
                    U at_ = w->x.n;
                    if (!(ok = widerWalk(w) && wideAdd(&w->x, name, i | (dir ? DIR : 0), dir ? 0 : (Q)f->EndOfFile.QuadPart)))
                        break;
                    if (w->x.n > at_) {
                        w->x.disk[at_] = dir ? 0 : (Q)f->AllocationSize.QuadPart;
                        w->stamp[at_] = (Q)f->LastWriteTime.QuadPart;
                        w->x.when[at_] = dir ? 0 : minutesOf((Q)f->LastWriteTime.QuadPart);
                        w->x.files[at_] = 0;
                        w->kid[at_] = w->kids[at_] = 0;
                        // For a link this field holds what kind it is.
                        w->link[at_] = !linked ? 0 : f->EaSize == IO_REPARSE_TAG_MOUNT_POINT ? 1 : f->EaSize == IO_REPARSE_TAG_SYMLINK ? 2 : 3;
                        w->odd += w->link[at_] == 3;
                    }
                }
                if (!f->NextEntryOffset)
                    break;
                f = (FILE_FULL_DIR_INFO *)((BYTE *)f + f->NextEntryOffset);
            }
        }
        if (GetLastError() != ERROR_NO_MORE_FILES)
            w->x.errors++;
        CloseHandle(h);
        w->kids[i] = w->x.n - w->kid[i];
    }
    free(part);
    free(here);
    free(native);
    U n = w->x.n;
    if (ok && (w->state = calloc(n, 1)) && (w->deep = calloc(n, 1)) && (w->rest = calloc(n, 1)) && (w->near_ = calloc(n, 4))) {
        lens_clues(w->x.par, n, w->x.off, n + 1ull, w->x.pool, w->x.used, w->near_, n, w->deep, n);
        lens_clean(w->x.par, n, w->x.off, n + 1ull, w->x.pool, w->x.used, w->near_, n, w->deep, n, (BYTE *)"", 0, w->state, n);
        lens_total(w->x.par, n, w->x.size, n, w->x.files, n);
        lens_allocated(w->x.par, n, w->x.disk, n);
        lens_latest(w->x.par, n, w->x.when, n);
        return 1;
    }
    w->failed = 1;
    return 0;
}
// Finds an entry by its path, with slashes of either kind. When a link lies on the way, *behind is that link.
static U walkTo(const Walk *w, const char *path, size_t n, U *behind) {
    U id = 0;
    *behind = 0;
    while (n && (path[n - 1] == '/' || path[n - 1] == '\\'))
        n--;
    for (size_t from = 0; from < n;) {
        size_t to = from;
        while (to < n && path[to] != '/' && path[to] != '\\')
            to++;
        U hit = 0;
        for (int loose = 0; loose < 2 && !hit; loose++)
            for (U k = w->kid[id], end = k + w->kids[id]; k < end && !hit; k++)
                if (w->x.off[k + 1] - w->x.off[k] == to - from && !(loose ? _strnicmp : strncmp)(w->x.pool + w->x.off[k], path + from, to - from))
                    hit = k;
        if (!hit)
            return ALL;
        id = hit;
        if (w->link[id]) {
            *behind = id;
            return id;
        }
        from = to + 1;
    }
    return id ? id : ALL;
}
static int partGroup(const Walk *w, U id) { // G_DEPS, G_BUILD or -1.
    BYTE s = w->state[id];
    return s && s < R_PROJECTS && (rules[s].group == G_DEPS || rules[s].group == G_BUILD) ? rules[s].group : -1;
}
static int partSafe(const Walk *w, U id) {
    Find f = {.id = id, .known = -1, .rule = w->state[id]};
    judge(&w->x, &f, w->near_, w->deep);
    return f.safe;
}
static size_t pathIn(const Walk *w, U id, char *out, size_t cap) { // Below the worktree, with backslashes.
    U up = w->x.par[id] & ~DIR;
    size_t used = up ? pathIn(w, up, out, cap) : 0, n = w->x.off[id + 1] - w->x.off[id];
    if (used + n + 2 > cap)
        return used;
    if (used)
        out[used++] = '\\';
    memcpy(out + used, w->x.pool + w->x.off[id], n);
    out[used + n] = 0;
    return used + n;
}
static Edit *addChange(Tree *t, int kind, int state, const char *path, size_t n) {
    static __declspec(thread) Edit spare;
    if (t->changes >= CHANGES_KEPT)
        return &spare;
    if (!(t->changes & 255)) {
        Edit *more_ = realloc(t->change, (t->changes + 256ull) * sizeof(Edit));
        if (!more_)
            return &spare;
        t->change = more_;
    }
    size_t at_ = putBytes(t, path, n);
    if (!at_)
        return &spare;
    Edit *c = t->change + t->changes++;
    *c = (Edit){.path = at_, .kind = (BYTE)kind, .state = (BYTE)state, .secret = (BYTE)lens_private((char *)path, n)};
    return c;
}
static int inFolder(const WCHAR *path, const WCHAR *folder) {
    size_t n = wcslen(folder);
    return !_wcsnicmp(path, folder, n) && (!path[n] || path[n] == '\\');
}
static void addPart(Tree *t, const Walk *w, U id, int rule) {
    char path[4 * MAX_PATH * 4];
    size_t n = pathIn(w, id, path, sizeof path);
    if (n + 300 > sizeof path)
        return;
    Part *more_ = realloc(t->part, (t->parts + 1ull) * sizeof(Part));
    if (!more_)
        return;
    t->part = more_;
    size_t at_ = putBytes(t, path, n);
    if (at_)
        t->part[t->parts++] = (Part){at_, w->x.disk[id], w->x.files[id], (BYTE)rule};
}
static __declspec(thread) char way_[CAP]; // Written right before each use.
// Goes through what Git ignores at or below id. pass 0 counts what nobody can name, pass 1 lists what matters.
static void lookIgnored(Tree *t, Walk *w, U id, int pass, U *unknown, int quiet) {
    if (w->link[id]) // Only the way to something else goes. What it leads to stays.
        return;
    size_t n = pathIn(w, id, way_, sizeof way_);
    int class_, dir = (w->x.par[id] & DIR) != 0;
    if (dir && partGroup(w, id) >= 0) {
        if (partSafe(w, id)) {
            w->rest[id] = 1;
            t->again += pass;
            return;
        }
        class_ = w->deep[id] & HOLDS_DATABASE ? I_DATA : w->deep[id] & HOLDS_DOCUMENT ? I_PAPER : I_UNKNOWN;
        if (!w->x.files[id])
            return;
    } else if (dir) {
        for (U k = w->kid[id], end = k + w->kids[id]; k < end; k++)
            lookIgnored(t, w, k, pass, unknown, quiet);
        return;
    } else
        class_ = lens_ignored(way_, n);
    if (!dir && class_ == I_UNKNOWN && saidAgain(t->repo->folder, way_, n))
        class_ = lens_said(way_, n);
    if (class_ == I_AGAIN) {
        t->again += pass;
        return;
    }
    if (class_ == I_UNKNOWN)
        ++*unknown;
    if (!pass || (class_ == I_UNKNOWN && quiet))
        return;
    U files = dir ? w->x.files[id] : 1;
    t->ignored += files;
    Edit *c = addChange(t, C_IGNORED, class_, way_, n);
    c->size = w->x.size[id];
    c->when = w->x.when[id];
    c->files = dir ? files : 0;
}
static int onlyAgain(const Walk *w, U id) { // For dist and the like: nothing below it but what a tool writes.
    if (w->link[id])
        return 0;
    if (!(w->x.par[id] & DIR))
        return lens_ignored(way_, pathIn(w, id, way_, sizeof way_)) == I_AGAIN;
    for (U k = w->kid[id], end = k + w->kids[id]; k < end; k++)
        if (!onlyAgain(w, k))
            return 0;
    return 1;
}
// Only what can be made again, all the way down? Then Slim may take the folder that the user marked.
static int saidClear(const Walk *w, U id) {
    if (w->link[id]) // It goes as a link. What it leads to stays.
        return 1;
    if (!(w->x.par[id] & DIR))
        return lens_said(way_, pathIn(w, id, way_, sizeof way_)) == I_AGAIN;
    if (partGroup(w, id) >= 0)
        return partSafe(w, id) || !w->x.files[id];
    for (U k = w->kid[id], end = k + w->kids[id]; k < end; k++)
        if (!saidClear(w, k))
            return 0;
    return 1;
}
static void addSaid(Tree *t, const Walk *w, U id) {
    if (w->link[id] || !(w->x.par[id] & DIR) || !w->x.files[id] || partGroup(w, id) >= 0 || (w->deep[id] & (HOLDS_GIT | HOLDS_GAP)) || !saidClear(w, id))
        return;
    U had = t->parts;
    addPart(t, w, id, R_SAID);
    if (t->parts == had)
        return;
    Part all = t->part[had];
    Q inside = 0;
    U kept = 0;
    for (U i = 0; i < had; i++) // What lies inside goes with it, and must not count twice.
        if (inFolder(treeText(t, t->part[i].path), treeText(t, all.path)))
            inside += t->part[i].disk;
        else
            t->part[kept++] = t->part[i];
    t->part[kept++] = all;
    t->parts = kept;
    t->built += all.disk - min(inside, all.disk);
}
static void findSaid(Tree *t, const Walk *w, U id) { // id: a folder that Git ignores as a whole.
    char path[4 * MAX_PATH * 4];
    size_t n = pathIn(w, id, path, sizeof path);
    if (saidAgain(t->repo->folder, path, n)) {
        addSaid(t, w, id);
        return;
    }
    for (U i = 0; i < vows.n; i++) { // A marked folder inside it, unless a wider rule takes that along.
        const Said *s = vows.list + i;
        if (_wcsicmp(s->repo, t->repo->folder) || _strnicmp(s->path, path, n) || s->path[n] != '\\')
            continue;
        int wider = 0;
        for (U k = 0; k < vows.n; k++) {
            size_t m = strlen(vows.list[k].path);
            wider |= k != i && !_wcsicmp(vows.list[k].repo, s->repo) && !_strnicmp(s->path, vows.list[k].path, m) && s->path[m] == '\\';
        }
        U behind = 0, at_ = wider ? ALL : walkTo(w, s->path, strlen(s->path), &behind);
        if (at_ != ALL && !behind)
            addSaid(t, w, at_);
    }
}
// Lists what matters. A folder full of unknown files is one line, but first Luma looks which of its folders are to blame.
static void listIgnored(Tree *t, Walk *w, U id, int deep) {
    U unknown = 0, had = 0, loose = 0, full_ = 0;
    int dir = (w->x.par[id] & DIR) != 0;
    lookIgnored(t, w, id, 0, &unknown, 0);
    if (!dir || unknown <= 12) {
        lookIgnored(t, w, id, 1, &had, 0);
        return;
    }
    U from = w->kid[id], end = from + w->kids[id];
    for (U k = from; k < end; k++) {
        U n = 0;
        lookIgnored(t, w, k, 0, &n, 0);
        if (w->x.par[k] & DIR)
            full_ += n != 0;
        else
            loose += n;
    }
    int split_ = deep < 2 && partGroup(w, id) < 0 && full_ && full_ <= 12;
    if (!split_) {
        lookIgnored(t, w, id, 1, &had, 1);
        loose = unknown;
    } else
        for (U k = from; k < end; k++)
            if (w->x.par[k] & DIR)
                listIgnored(t, w, k, deep + 1);
            else
                lookIgnored(t, w, k, 1, &had, loose > 12);
    if (split_ && loose <= 12)
        return;
    Edit *c = addChange(t, C_IGNORED, I_UNKNOWN, way_, pathIn(w, id, way_, sizeof way_));
    c->files = loose;
    c->size = w->x.size[id];
    c->when = w->x.when[id];
    for (U k = from; split_ && k < end; k++)
        if (w->x.par[k] & DIR)
            c->size -= min(c->size, w->x.size[k]);
    t->ignored += loose;
}
static void digestWalk(const Walk *w, U folder, Q up, Digest *d) {
    for (U k = w->kid[folder], end = k + w->kids[folder]; k < end; k++) {
        if (w->rest[k])
            continue;
        int dir = (w->x.par[k] & DIR) != 0;
        Q key = mixIn(up, w->x.pool + w->x.off[k], w->x.off[k + 1] - w->x.off[k]), all[] = {key, dir ? 1 : 2, w->link[k], dir ? 0 : w->x.size[k], dir ? 0 : w->stamp[k]};
        d->sum += scatter(mixIn(0xcbf29ce484222325ull, all, sizeof all));
        d->count++;
        if (dir && !w->link[k])
            digestWalk(w, k, key, d);
    }
}
static size_t field_(const char *s, const char *end, int skip) { // Bytes before the field after `skip` spaces.
    const char *p = s;
    while (p < end && skip)
        skip -= *p++ == ' ';
    return p - s;
}
static void readStatus(Tree *t, Walk *w, const Reply *r) {
    U lastLink = 0;
    for (const char *s = r->out, *all = s + r->n; s < all;) {
        const char *end = s + strlen(s), *next = end + 1;
        size_t n = end - s;
        U behind = 0, id;
        if (n > 13 && !strncmp(s, "# branch.oid ", 13)) {
            WCHAR *head = widen(s + 13, n - 13);
            lstrcpynW(t->head, head && *head != '(' ? head : L"", len(t->head));
            free(head);
        } else if (n > 14 && !strncmp(s, "# branch.head ", 14)) {
            WCHAR *name = widen(s + 14, n - 14);
            t->detached = !strcmp(s + 14, "(detached)");
            lstrcpynW(t->branch, name && !t->detached ? name : L"", len(t->branch));
            free(name);
        } else if (n > 4 && (*s == '1' || *s == '2' || *s == 'u')) {
            size_t skip = field_(s, end, *s == '1' ? 8 : *s == '2' ? 9 : 10);
            int state = lens_state((BYTE)s[2], (BYTE)s[3]);
            Edit *c = addChange(t, C_TRACKED, state, s + skip, n - skip);
            if (!state || !c->path)
                broke(t, L"Git reported a state that Luma does not know");
            if ((state & 15) == 6)
                t->conflicts++;
            else
                t->changed++;
            if (s[5] == 'S')
                t->facts |= F_MODULES;
            if (*s == '2' && next < all) {
                size_t m = strlen(next);
                c->from = putBytes(t, next, m);
                c->secret |= (BYTE)lens_private((char *)next, m);
                next += m + 1;
            }
            id = walkTo(w, s + skip, n - skip, &behind);
            if (id != ALL && !behind)
                c->size = w->x.size[id], c->when = w->x.when[id];
            c->gone = id == ALL;
        } else if (n > 2 && (*s == '?' || *s == '!')) {
            id = walkTo(w, s + 2, n - 2, &behind);
            if (*s == '?') {
                if (behind && behind == lastLink) { // What lies behind a junction stays. The junction itself is one item.
                    s = next;
                    continue;
                }
                static __declspec(thread) char path[CAP];
                lastLink = behind;
                Edit *c = behind ? addChange(t, C_UNTRACKED, 0, path, pathIn(w, behind, path, sizeof path)) : addChange(t, C_UNTRACKED, 0, s + 2, n - 2 - (s[n - 1] == '/'));
                t->untracked++;
                if (id != ALL && !behind)
                    c->size = w->x.size[id], c->when = w->x.when[id], c->files = w->x.par[id] & DIR ? w->x.files[id] : 0;
                else if (id == ALL)
                    c->gone = 1;
            } else if (id == ALL)
                broke(t, L"It changed while Luma looked at it");
            else if (!behind) {
                t->shut += w->x.par[id] & DIR ? w->x.files[id] : 1;
                U dir = w->x.par[id] & DIR;
                char name[1024];
                U m = min(w->x.off[id + 1] - w->x.off[id], sizeof name);
                memcpy(name, w->x.pool + w->x.off[id], m);
                if (dir && partGroup(w, id) < 0 && lens_output(name, m, w->near_[w->x.par[id] & ~DIR]) && onlyAgain(w, id)) {
                    w->rest[id] = 1;
                    t->again++;
                    t->built += w->x.disk[id];
                    if (w->x.files[id])
                        addPart(t, w, id, R_WEB);
                } else {
                    if (dir)
                        findSaid(t, w, id);
                    listIgnored(t, w, id, 0);
                }
            }
        }
        s = next;
    }
}
static void readFiles(Tree *t, const Walk *w, const Reply *r) { // Files that Git was told not to look at, and submodules.
    for (const char *s = r->out, *all = s + r->n; s < all; s += strlen(s) + 1) {
        const char *path = strchr(s, '\t');
        U behind;
        if (!path)
            continue;
        path++;
        if (!strncmp(s + 2, "160000 ", 7)) {
            static __declspec(thread) char inner[CAP];
            if (_snprintf(inner, sizeof inner, "%s/.git", path) > 0 && walkTo(w, inner, strlen(inner), &behind) != ALL)
                t->facts |= F_MODULES;
        } else if ((*s >= 'a' && *s <= 'z') || *s == 'S') {
            U id = walkTo(w, path, strlen(path), &behind);
            if (id != ALL && !behind)
                t->hidden++;
        }
    }
}

// One worktree -------------------------------------------------------------------------------------------
static int ownedByUser(const WCHAR *path) { // Git's own test for a folder it may trust.
    PSID owner = NULL;
    PSECURITY_DESCRIPTOR all = NULL;
    HANDLE token = NULL;
    BYTE user[200];
    DWORD n = sizeof user;
    BOOL member = FALSE;
    int ok = 0;
    if (GetNamedSecurityInfoW(path, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION, &owner, NULL, NULL, NULL, &all) == ERROR_SUCCESS && owner) {
        if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token) && GetTokenInformation(token, TokenUser, user, n, &n))
            ok = EqualSid(owner, ((TOKEN_USER *)user)->User.Sid);
        if (!ok && IsWellKnownSid(owner, WinBuiltinAdministratorsSid))
            ok = CheckTokenMembership(NULL, owner, &member) && member;
    }
    if (token)
        CloseHandle(token);
    LocalFree(all);
    return ok;
}
// Is the folder there, gone, or on something that is not connected? Only a drive that is here can say that it is gone.
static void lookAtPlace(Tree *t) {
    WCHAR drive[] = {t->path[0], ':', '\\', 0};
    if (t->path[1] != ':' || t->path[2] != '\\' || !t->path[3]) {
        t->facts |= F_AWAY;
        lstrcpynW(t->note, L"Its path belongs to another system, such as WSL", len(t->note));
        return;
    }
    DWORD a = attributes(t->path), e = GetLastError();
    UINT kind = GetDriveTypeW(drive);
    if (a != INVALID_FILE_ATTRIBUTES) {
        if (!(a & FILE_ATTRIBUTE_DIRECTORY) || (a & FILE_ATTRIBUTE_REPARSE_POINT))
            t->facts |= F_LINKED;
        for (WCHAR *p = t->path + 3; (p = wcschr(p, '\\')); p++) {
            *p = 0;
            DWORD up_ = attributes(t->path);
            *p = '\\';
            if (up_ == INVALID_FILE_ATTRIBUTES)
                broke(t, L"A folder above it cannot be read");
            else if (up_ & FILE_ATTRIBUTE_REPARSE_POINT)
                t->facts |= F_LINKED;
        }
        if (protectedPath(t->path) || kind == DRIVE_REMOTE)
            t->facts |= F_LINKED;
        return;
    }
    if (kind == DRIVE_NO_ROOT_DIR || kind == DRIVE_UNKNOWN || kind == DRIVE_REMOTE || kind == DRIVE_CDROM) {
        t->facts |= F_AWAY;
        swprintf(t->note, len(t->note), L"Drive %lc: is not connected", towupper(t->path[0]));
        return;
    }
    if (e != ERROR_FILE_NOT_FOUND && e != ERROR_PATH_NOT_FOUND) {
        broke(t, L"Its folder cannot be read");
        return;
    }
    // The nearest folder above it that is there. If that is a link, or if nothing but the drive is left while the
    // repository lies on another one, this may be a different disk with the same letter.
    WCHAR *up_ = _wcsdup(t->path);
    int parts = 0;
    if (up_) {
        do
            PathRemoveFileSpecW(up_);
        while (wcslen(up_) > 3 && (a = attributes(up_)) == INVALID_FILE_ATTRIBUTES);
        parts = wcslen(up_) > 3 && !(a & FILE_ATTRIBUTE_REPARSE_POINT);
    }
    free(up_);
    if (kind != DRIVE_FIXED || (!parts && towupper(t->repo->folder[0]) != towupper(t->path[0]))) {
        t->facts |= F_AWAY;
        swprintf(t->note, len(t->note), L"It is not on drive %lc: now, which may be another disk", towupper(t->path[0]));
    } else if (!parts && wcschr(t->path + 3, '\\')) {
        t->facts |= F_AWAY;
        lstrcpynW(t->note, L"The folders above it are missing too, or one is a link", len(t->note));
    } else
        t->facts |= F_GONE;
}
static int linkedBothWays(Tree *t) { // The folder and Git's record must name each other.
    FILE_ID_INFO a, b;
    WCHAR *there = noted(t->path, L".git", "gitdir:"), *own = joined(t->path, L".git"), *back = t->admin ? noted(t->admin, L"gitdir", "") : NULL;
    DWORD kind = own ? attributes(own) : INVALID_FILE_ATTRIBUTES;
    int ok = there && back && t->admin && kind != INVALID_FILE_ATTRIBUTES && !(kind & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) &&
             fileId(there, &a) && fileId(t->admin, &b) && !memcmp(&a, &b, sizeof a) && fileId(back, &a) && fileId(own, &b) && !memcmp(&a, &b, sizeof a);
    if (ok) { // And the record must lie in the worktrees folder of this repository.
        WCHAR *up_ = _wcsdup(t->admin), *home = joined(t->repo->folder, L"worktrees");
        if (up_)
            PathRemoveFileSpecW(up_);
        ok = up_ && home && fileId(up_, &a) && fileId(home, &b) && !memcmp(&a, &b, sizeof a);
        free(up_);
        free(home);
    }
    free(there);
    free(own);
    free(back);
    return ok;
}
static void lookAtNotes(Tree *t) {
    static const struct {
        const WCHAR *name, *step;
    } steps[] = {{L"MERGE_HEAD", L"merge"}, {L"rebase-merge", L"rebase"}, {L"rebase-apply", L"rebase"}, {L"CHERRY_PICK_HEAD", L"cherry-pick"},
                 {L"REVERT_HEAD", L"revert"}, {L"BISECT_LOG", L"bisect"}, {L"sequencer", L"cherry-pick"}, {L"index.lock", L"Git command"}, {L"HEAD.lock", L"Git command"}};
    for (int i = 0; i < len(steps); i++)
        if (existsIn(t->admin, steps[i].name)) {
            t->facts |= F_STEP;
            wcscpy(t->step, steps[i].step);
            break;
        }
    WCHAR *own = joined(t->admin, L"refs"), *mods = joined(t->admin, L"modules"), *lock = joined(t->admin, L"locked");
    char why[600];
    if (!own || !mods || !lock)
        broke(t, L"There was not enough memory to check it");
    else {
        if (holdsFiles(own, 8))
            t->facts |= F_REFS;
        if (holdsFiles(mods, 3))
            t->facts |= F_MODULES;
        t->locked = attributes(lock) != INVALID_FILE_ATTRIBUTES;
        *t->lockWhy = 0;
        if (t->locked && readSmall(lock, why, sizeof why) > 0) {
            WCHAR *w = widen(why, strlen(why));
            lstrcpynW(t->lockWhy, w ? w : L"", len(t->lockWhy));
            free(w);
        }
    }
    free(own);
    free(mods);
    free(lock);
    if (t->locked)
        t->facts |= F_LOCKED;
    if (!ownedByUser(t->path) || !ownedByUser(t->repo->folder))
        t->facts |= F_OWNER;
    t->made |= MADE_NOTES;
}
static int countOf(const Ask *a, Tree *t, U *out, const WCHAR *const *arg, int args) {
    Reply r;
    int ok = git(a, &r, arg, args) && r.n && isdigit((BYTE)*r.out);
    if (ok)
        *out = (U)strtoul(r.out, NULL, 10);
    else
        gitSaid(&r, t->note, *t->note ? 0 : len(t->note));
    freeReply(&r);
    return ok;
}
static void lookAtCommits(Tree *t, volatile LONG *cancel) { // Works without the folder too.
    Ask a = {.folder = t->repo->folder, .config = t->repo->config, .cancel = cancel, .wait = 60000};
    static const WCHAR zeros[] = L"0000000000000000000000000000000000000000";
    if (!*t->head || !wcsncmp(t->head, zeros, len(zeros) - 1)) { // Nothing was ever committed here.
        t->made |= MADE_COMMITS;
        return;
    }
    const WCHAR *ahead[] = {L"rev-list", L"--count", t->head, L"--not", L"--remotes"};
    const WCHAR *lost[] = {L"rev-list", L"--count", t->head, L"--not", L"--branches", L"--tags", L"--remotes"};
    if (!countOf(&a, t, &t->ahead, ahead, len(ahead)) || (t->detached && t->ahead && !countOf(&a, t, &t->lost, lost, len(lost)))) {
        broke(t, L"Its commits could not be compared");
        return;
    }
    if (t->ahead)
        t->facts |= F_AHEAD;
    if (t->lost)
        t->facts |= F_LOST;
    t->made |= MADE_COMMITS;
}
static WCHAR *quietFilters(const WCHAR *folder, volatile LONG *cancel, int *failed);
static void lookTree(Tree *t, const Uses *uses, volatile LONG *cancel) {
    Walk w = {0};
    Reply r = {0};
    WCHAR *own = NULL;
    emptyTree(t);
    lookAtPlace(t);
    if (t->facts & (F_GONE | F_AWAY)) {
        if (t->facts & F_GONE) {
            if (t->admin && existsIn(t->admin, L"locked"))
                t->facts |= F_LOCKED;
            lookAtCommits(t, cancel);
        }
        t->verdict = lens_judge(t->facts, t->made);
        return;
    }
    if (!(t->facts & F_LINKED) && !linkedBothWays(t))
        broke(t, existsIn(t->path, L".git") ? L"The folder and Git's record of it do not match" : L"The folder has no .git file, so it is no worktree now");
    if (t->facts & (F_BROKE | F_LINKED)) {
        t->verdict = lens_judge(t->facts, t->made);
        return;
    }
    t->made |= MADE_PLACE;
    Ask a = {.folder = t->admin, .work = t->path, .cancel = cancel, .wait = 120000, .most = 256 << 20};
    int bad = 0;
    a.config = own = quietFilters(t->admin, cancel, &bad);
    if (bad)
        broke(t, cancel && *cancel ? L"Stopped" : L"Its Git settings could not be read, or name a program that Luma cannot switch off");
    lookAtNotes(t);
    if (!walkTree(&w, t->path, cancel))
        broke(t, cancel && *cancel ? L"Stopped" : L"There was not enough memory to check it");
    else {
        if (w.x.errors)
            broke(t, L"Part of it could not be read");
        else if (w.odd)
            broke(t, L"It holds links or placeholders of a kind that Luma does not know");
        else
            t->made |= MADE_WALK;
        t->size = w.x.size[0];
        t->disk = w.x.disk[0];
        t->files = w.x.files[0];
        for (U i = 1; i < w.x.n; i++) {
            U n = w.x.off[i + 1] - w.x.off[i];
            if (partGroup(&w, i) >= 0) {
                *(partGroup(&w, i) == G_DEPS ? &t->deps : &t->built) += w.x.disk[i];
                if (w.x.files[i] && !w.link[i] && partSafe(&w, i))
                    addPart(t, &w, i, w.state[i]);
            }
            if (n == 4 && !_strnicmp(w.x.pool + w.x.off[i], ".git", 4) && (w.x.par[i] & ~DIR)) {
                WCHAR *here = malloc(CAP * sizeof(WCHAR)), *to = NULL;
                if (!here || !fullIn(&w.x, i, here))
                    broke(t, L"A repository inside it could not be read");
                else if (w.x.par[i] & DIR) {
                    WCHAR *more_ = joined(here, L"worktrees");
                    t->facts |= more_ && holdsFiles(more_, 2) ? F_HOLDS : F_NESTED;
                    free(more_);
                } else {
                    PathRemoveFileSpecW(here);
                    to = noted(here, L".git", "gitdir:");
                    // Submodules have such a file too. Theirs leads into a folder called modules.
                    t->facts |= to && StrStrIW(to, L"\\worktrees\\") && !StrStrIW(to, L"\\modules\\") ? F_HOLDS : to && StrStrIW(to, L"\\modules\\") ? F_MODULES : F_NESTED;
                }
                free(here);
                free(to);
            }
        }
        if (bad)
            ; // Then Git does not get to look into it.
        else if (GIT(&a, &r, L"status", L"--porcelain=v2", L"-z", L"--branch", L"--untracked-files=all", L"--ignored=matching", L"--find-renames", L"--ignore-submodules=dirty")) {
            t->mark = mixIn(0xcbf29ce484222325ull, r.out, r.n);
            readStatus(t, &w, &r);
            t->made |= MADE_STATUS;
        } else
            gitSaid(&r, t->note, *t->note ? 0 : len(t->note)), broke(t, L"Git could not compare it");
        freeReply(&r);
        if (bad)
            ;
        else if (GIT(&a, &r, L"ls-files", L"-v", L"-s", L"-z")) {
            readFiles(t, &w, &r);
            t->made |= MADE_FILES;
        } else
            broke(t, L"Git could not list its files");
        freeReply(&r);
        Digest d = {0};
        digestWalk(&w, 0, 0, &d);
        t->mark = mixIn(t->mark, &d, sizeof d);
        t->touched = w.x.when[0];
    }
    freeWalk(&w);
    free(own);
    lookAtCommits(t, cancel);
    Q newest = max(max(stampOf(t->admin, L"index"), stampOf(t->admin, L"HEAD")), stampOf(t->admin, L"logs\\HEAD"));
    t->touched = max(t->touched, minutesOf(newest));
    if (lens_recent(clockNow() + groveAge, t->touched))
        t->facts |= F_RECENT;
    t->facts |= (t->conflicts ? F_CONFLICT : 0) | (t->changed ? F_CHANGED : 0) | (t->untracked ? F_UNTRACKED : 0) | (t->ignored ? F_IGNORED : 0) | (t->hidden ? F_HIDDEN : 0);
    lookAtUses(t, uses);
    U more_[] = {t->facts & ~(F_RECENT | F_OPEN | F_RUNS), t->ahead, t->lost, (U)t->detached};
    t->mark = mixIn(mixIn(mixIn(t->mark, more_, sizeof more_), t->head, sizeof(WCHAR) * wcslen(t->head)), t->branch, sizeof(WCHAR) * wcslen(t->branch));
    if (cancel && *cancel)
        broke(t, L"Stopped");
    t->verdict = lens_judge(t->facts, t->made);
}

// The repositories ---------------------------------------------------------------------------------------
enum { GROVE_STEP = WM_APP + 15 };
enum { GROVE_NONE, GROVE_FINDS, GROVE_LOOKS, GROVE_DONE };
static struct {
    WCHAR **seed; // Paths of what is called .git, or worktrees in a repository without a checkout.
    U seeds;
    Repo *repo;
    U repos, orphans;
    Tree *tree;
    U n;
    volatile LONG phase, stop_, next, done, posted;
    HANDLE thread;
    Uses uses;
    int noGit;
    double from, ms;
} grove;
// Switches off every filter program that the settings name, as seen from this very Git folder: a condition such as includeIf
// can add settings for one worktree only. When *failed is set, no command may look into the checkout.
static WCHAR *quietFilters(const WCHAR *folder, volatile LONG *cancel, int *failed) {
    static const char *last_[] = {".clean", ".smudge", ".process", ".required"};
    Ask a = {.folder = folder, .cancel = cancel, .wait = 20000, .most = 4 << 20};
    Reply r = {0};
    WCHAR *out = NULL;
    size_t used = 0, room_ = 0;
    *failed = !folder || !GIT(&a, &r, L"config", L"--list", L"--name-only", L"-z");
    for (const char *s = r.out; !*failed && s < r.out + r.n; s += strlen(s) + 1) {
        size_t n = strlen(s);
        int kind = -1;
        for (int i = 0; i < len(last_); i++)
            if (n > strlen(last_[i]) && !_strnicmp(s, "filter.", 7) && !_stricmp(s + n - strlen(last_[i]), last_[i]))
                kind = i;
        if (kind < 0)
            continue;
        // Git must get back exactly the bytes it gave. A name that Windows cannot spell could not be switched off.
        int wide_ = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, NULL, 0);
        if (wide_ <= 1) {
            *failed = 1;
            break;
        }
        if (used + wide_ + 10 > room_) {
            WCHAR *more_ = realloc(out, (room_ = 2 * room_ + wide_ + 200) * sizeof(WCHAR));
            if (!more_) {
                *failed = 1;
                break;
            }
            out = more_;
        }
        used += MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, out + used, wide_);
        wcscpy(out + used, kind == 3 ? L"false" : L"-");
        used += wcslen(out + used) + 1;
        out[used] = 0;
    }
    freeReply(&r);
    if (*failed)
        free(out), out = NULL;
    return out;
}
// From a .git folder, a .git file or a worktrees folder to the shared Git folder. NULL when it has no worktrees.
static WCHAR *sharedFolder(const WCHAR *seed, U *orphans) {
    DWORD a = attributes(seed);
    if (a == INVALID_FILE_ATTRIBUTES || (a & FILE_ATTRIBUTE_REPARSE_POINT))
        return NULL;
    WCHAR *out = NULL;
    if (a & FILE_ATTRIBUTE_DIRECTORY) {
        out = _wcsdup(seed);
        if (out && !_wcsicmp(PathFindFileNameW(out), L"worktrees"))
            PathRemoveFileSpecW(out);
    } else {
        WCHAR *up_ = _wcsdup(seed), *admin;
        if (up_)
            PathRemoveFileSpecW(up_);
        admin = up_ ? noted(up_, L".git", "gitdir:") : NULL;
        if (admin && StrStrIW(admin, L"\\worktrees\\")) {
            out = noted(admin, L"commondir", "");
            if (!out) { // The repository no longer knows it, or is not there.
                ++*orphans;
                WCHAR *p = admin, *last = NULL;
                while ((p = StrStrIW(p, L"\\worktrees\\")))
                    last = p++;
                *last = 0;
                out = _wcsdup(admin);
            }
        }
        free(admin);
        free(up_);
    }
    if (out && (!existsIn(out, L"HEAD") || !existsIn(out, L"worktrees")))
        free(out), out = NULL;
    return out;
}
static WCHAR *adminOf(const Repo *r, const WCHAR *path, int *found) { // Which record in the Git folder is this worktree's?
    WCHAR *home = joined(r->folder, L"worktrees"), *all = home ? joined(home, L"*") : NULL, *out = NULL;
    WIN32_FIND_DATAW f;
    HANDLE h = all ? FindFirstFileW(all, &f) : INVALID_HANDLE_VALUE;
    *found = 0;
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!(f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || !wcscmp(f.cFileName, L".") || !wcscmp(f.cFileName, L".."))
                continue;
            WCHAR *admin = joined(home, f.cFileName), *back = admin ? noted(admin, L"gitdir", "") : NULL;
            if (back) {
                PathRemoveFileSpecW(back);
                if (!_wcsicmp(back, path)) {
                    ++*found;
                    free(out);
                    out = admin;
                    admin = NULL;
                }
            }
            free(back);
            free(admin);
        } while (FindNextFileW(h, &f));
        FindClose(h);
    }
    free(home);
    free(all);
    return out;
}
typedef struct {
    Tree *list;
    U n;
} Listed;
// What Git says about one repository. The first entry is always the main checkout.
static void listTrees(Repo *r, Listed *out, volatile LONG *cancel) {
    Reply a;
    int bad = 0;
    r->config = quietFilters(r->folder, cancel, &bad);
    Ask ask = {.folder = r->folder, .config = r->config, .cancel = cancel, .wait = 60000};
    if (bad || !GIT(&ask, &a, L"worktree", L"list", L"--porcelain")) {
        r->failed = 1;
        if (bad)
            wcscpy(r->why, L"Its Git settings could not be read");
        else
            gitSaid(&a, r->why, len(r->why)), freeReply(&a);
        return;
    }
    Tree *t = NULL;
    int first = 1;
    for (char *s = a.out, *end; *s; s = end) {
        end = s + strcspn(s, "\n");
        if (*end)
            *end++ = 0;
        s[strcspn(s, "\r")] = 0;
        if (!strncmp(s, "worktree ", 9)) {
            WCHAR *path = gitPlace(s + 9, NULL);
            t = NULL;
            if (first) {
                first = 0;
                r->main = path ? path : widen(s + 9, strlen(s + 9));
                const WCHAR *name = r->main ? PathFindFileNameW(r->main) : L"";
                WCHAR up_[1000];
                if (!_wcsicmp(name, L".git") || !_wcsicmp(name, L".bare")) { // A shared Git folder without a checkout.
                    lstrcpynW(up_, r->main, len(up_));
                    PathRemoveFileSpecW(up_);
                    name = PathFindFileNameW(up_);
                }
                lstrcpynW(r->name, name, len(r->name));
                continue;
            }
            Tree *more_ = realloc(out->list, (out->n + 1ull) * sizeof(Tree));
            if (!more_) {
                free(path);
                r->failed = 1;
                break;
            }
            out->list = more_;
            t = out->list + out->n++;
            *t = (Tree){.repo = r, .path = path ? path : widen(s + 9, strlen(s + 9))};
            if (path && r->main && !_wcsicmp(path, r->main))
                t->facts = F_MAIN;
        } else if (t && !strncmp(s, "HEAD ", 5)) {
            WCHAR *w = widen(s + 5, strlen(s + 5));
            lstrcpynW(t->head, w ? w : L"", len(t->head));
            free(w);
        } else if (t && !strncmp(s, "branch ", 7)) {
            WCHAR *w = widen(s + 7, strlen(s + 7));
            lstrcpynW(t->branch, !w ? L"" : !wcsncmp(w, L"refs/heads/", 11) ? w + 11 : w, len(t->branch));
            free(w);
        } else if (t && !strcmp(s, "detached"))
            t->detached = 1;
    }
    freeReply(&a);
    U used = 0;
    for (U i = 0; i < out->n; i++) { // Drop the main checkout should Git ever repeat it.
        if (out->list[i].facts & F_MAIN || !out->list[i].path)
            freeTree(out->list + i);
        else
            out->list[used++] = out->list[i];
    }
    out->n = used;
    for (U i = 0; i < out->n; i++) {
        int found;
        out->list[i].admin = adminOf(r, out->list[i].path, &found);
        if (found > 1) // Two records for one folder. Neither can be trusted.
            free(out->list[i].admin), out->list[i].admin = NULL;
    }
    r->remote = GIT(&ask, &a, L"for-each-ref", L"--count=1", L"--format=x", L"refs/remotes") && a.n;
    freeReply(&a);
    for (U from = 0; from < out->n; from += 300) { // Date and subject of every head at once.
        const WCHAR *arg[308] = {L"log", L"--no-walk=unsorted", L"--ignore-missing", L"--no-show-signature", L"--format=%H %ct %s"};
        int n = 5;
        for (U i = from; i < min(out->n, from + 300); i++)
            if (*out->list[i].head && wcsspn(out->list[i].head, L"0") != wcslen(out->list[i].head))
                arg[n++] = out->list[i].head;
        if (n > 5 && git(&ask, &a, arg, n))
            for (char *s = a.out, *end; *s; s = end) {
                end = s + strcspn(s, "\n");
                if (*end)
                    *end++ = 0;
                char *date = strchr(s, ' '), *subject = date ? strchr(date + 1, ' ') : NULL;
                if (!subject)
                    continue;
                *date++ = 0;
                WCHAR *w = widen(subject + 1, strlen(subject + 1)), *id = widen(s, strlen(s));
                for (U i = from; w && id && i < min(out->n, from + 300); i++)
                    if (!wcscmp(out->list[i].head, id)) {
                        out->list[i].date = minutesOf((_strtoui64(date, NULL, 10) + 11644473600ull) * 10000000ull);
                        lstrcpynW(out->list[i].subject, w, len(out->list[i].subject));
                    }
                free(w);
                free(id);
            }
        if (n > 5)
            freeReply(&a);
    }
    r->trees = out->n;
}

// The search ------------------------------------------------------------------------------------------------
#define HANDS 4 // Few enough that the PC stays quick.
static Listed *groveLists;
static DWORD WINAPI listHand(void *unused) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    for (LONG i; !grove.stop_ && (i = InterlockedIncrement(&grove.next) - 1) < (LONG)grove.repos;)
        listTrees(grove.repo + i, groveLists + i, &grove.stop_);
    return 0;
}
static DWORD WINAPI lookHand(void *unused) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    for (LONG i; !grove.stop_ && (i = InterlockedIncrement(&grove.next) - 1) < (LONG)grove.n;) {
        if (grove.tree[i].ready) { // A second look at one project leaves the others as they are.
            InterlockedIncrement(&grove.done);
            continue;
        }
        lookTree(grove.tree + i, &grove.uses, &grove.stop_);
        if (grove.stop_)
            break; // Half a look counts as none.
        InterlockedExchange(&grove.tree[i].ready, 1);
        InterlockedIncrement(&grove.done);
        if (app && !InterlockedExchange(&grove.posted, 1))
            PostMessageW(app, GROVE_STEP, 0, 0);
    }
    return 0;
}
static void manyHands(LPTHREAD_START_ROUTINE hand) {
    HANDLE all[HANDS];
    DWORD n = 0;
    grove.next = 0;
    for (int i = 0; i < HANDS; i++)
        if ((all[n] = CreateThread(NULL, 0, hand, NULL, 0, NULL)))
            n++;
    if (!n)
        hand(NULL);
    WaitForMultipleObjects(n, all, TRUE, INFINITE);
    while (n--)
        CloseHandle(all[n]);
}
static int byRepo(const void *a, const void *b) { return _wcsicmp(((const Repo *)a)->folder, ((const Repo *)b)->folder); }
static DWORD WINAPI search_(void *unused) {
    grove.noGit = !findGit();
    if (!grove.noGit && (grove.repo = calloc(grove.seeds + 1ull, sizeof(Repo)))) {
        for (U i = 0; i < grove.seeds && !grove.stop_; i++) {
            WCHAR *folder = sharedFolder(grove.seed[i], &grove.orphans);
            // A scan through a short name or a link finds the same repository under two spellings. It must count once.
            WCHAR *real = folder ? realPath(folder) : NULL;
            if (real && real[1] == ':') {
                free(folder);
                folder = real;
            } else
                free(real);
            if (folder)
                grove.repo[grove.repos++].folder = folder;
        }
        qsort(grove.repo, grove.repos, sizeof(Repo), byRepo);
        U used = 0;
        for (U i = 0; i < grove.repos; i++) {
            if (used && !_wcsicmp(grove.repo[used - 1].folder, grove.repo[i].folder))
                free(grove.repo[i].folder);
            else
                grove.repo[used++] = grove.repo[i];
        }
        grove.repos = used;
        if ((groveLists = calloc(grove.repos + 1ull, sizeof(Listed)))) {
            manyHands(listHand);
            U n = 0;
            for (U i = 0; i < grove.repos; i++)
                n += groveLists[i].n;
            Tree *all = calloc(n + 1ull, sizeof(Tree));
            U at_ = 0;
            for (U i = 0; i < grove.repos; i++) {
                for (U k = 0; k < groveLists[i].n; k++)
                    if (all)
                        all[at_++] = groveLists[i].list[k];
                free(groveLists[i].list);
            }
            free(groveLists);
            groveLists = NULL;
            grove.tree = all;
            grove.n = at_;
            InterlockedExchange(&grove.phase, GROVE_LOOKS);
            if (app)
                PostMessageW(app, GROVE_STEP, 0, 0);
            if (!grove.stop_)
                grove.uses = readUses(&grove.stop_);
            manyHands(lookHand);
            freeUses(&grove.uses);
        }
    }
    grove.ms = now() - grove.from;
    InterlockedExchange(&grove.phase, GROVE_DONE);
    if (app)
        PostMessageW(app, GROVE_STEP, 1, 0);
    return 0;
}
static int groveBusy(void) { return grove.thread && WaitForSingleObject(grove.thread, 0) == WAIT_TIMEOUT; }
static void dropGrove(void) { // Waits for the search. It stops within a moment.
    if (grove.thread) {
        InterlockedExchange(&grove.stop_, 1);
        WaitForSingleObject(grove.thread, INFINITE);
        CloseHandle(grove.thread);
    }
    for (U i = 0; i < grove.n; i++)
        freeTree(grove.tree + i);
    for (U i = 0; i < grove.repos; i++) {
        free(grove.repo[i].folder);
        free(grove.repo[i].main);
        free(grove.repo[i].config);
    }
    for (U i = 0; i < grove.seeds; i++)
        free(grove.seed[i]);
    free(grove.tree);
    free(grove.repo);
    free(grove.seed);
    ZeroMemory(&grove, sizeof grove);
}
static void addSeed(const WCHAR *path) {
    if (!(grove.seeds & 255)) {
        WCHAR **more_ = realloc(grove.seed, (grove.seeds + 256ull) * sizeof(WCHAR *));
        if (!more_)
            return;
        grove.seed = more_;
    }
    if ((grove.seed[grove.seeds] = _wcsdup(path)))
        grove.seeds++;
}
// Takes the names from the index, which is quick. The threads do everything that touches the disk.
static void findSeeds(void) {
    WCHAR *path = malloc(CAP * sizeof(WCHAR));
    for (U i = 0; path && i < db.n; i++) {
        U n = db.off[i + 1] - db.off[i];
        const char *s = db.pool + db.off[i];
        if (i && ((n == 4 && !_strnicmp(s, ".git", 4)) || (n == 9 && !_strnicmp(s, "worktrees", 9) && (db.par[i] & DIR))) && !bit(removed, i) && full(i, path) &&
            !StrStrIW(path, L"\\$Recycle.Bin\\"))
            addSeed(path);
    }
    if (path && wcslen(db.root) < CAP - 20) { // The scan may start inside a checkout or a worktree.
        WCHAR *up_ = _wcsdup(db.root);
        for (int more_ = 1; up_ && more_;) {
            WCHAR *own = joined(up_, L".git");
            if (own && attributes(own) != INVALID_FILE_ATTRIBUTES)
                addSeed(own), more_ = 0;
            free(own);
            more_ = more_ && PathRemoveFileSpecW(up_) && wcslen(up_) > 3;
        }
        free(up_);
    }
    free(path);
}
static int startGrove(void) {
    dropGrove();
    if (!db.n)
        return 0;
    readSaid();
    grove.from = now();
    findSeeds();
    grove.phase = GROVE_FINDS;
    grove.thread = CreateThread(NULL, 0, search_, NULL, 0, NULL);
    if (!grove.thread)
        grove.phase = GROVE_NONE;
    return grove.thread != NULL;
}
static DWORD WINAPI relook_(void *unused) {
    grove.uses = readUses(&grove.stop_);
    manyHands(lookHand);
    freeUses(&grove.uses);
    grove.ms = now() - grove.from;
    InterlockedExchange(&grove.phase, GROVE_DONE);
    if (app)
        PostMessageW(app, GROVE_STEP, 1, 0);
    return 0;
}
// A rule has changed, so every worktree of this repository is looked at again. Its ticks were given for another state.
static int relookRepo(const WCHAR *folder) {
    if (grove.phase != GROVE_DONE || grove.stop_ || !grove.thread)
        return 0;
    WaitForSingleObject(grove.thread, INFINITE);
    U n = 0;
    for (U i = 0; i < grove.n; i++) {
        Tree *t = grove.tree + i;
        if (t->dropped || _wcsicmp(t->repo->folder, folder))
            continue;
        t->ready = t->ticked = 0;
        n++;
    }
    if (!n)
        return 1;
    CloseHandle(grove.thread);
    grove.from = now();
    grove.done = 0;
    grove.phase = GROVE_LOOKS;
    grove.thread = CreateThread(NULL, 0, relook_, NULL, 0, NULL);
    if (!grove.thread) { // They count as not looked at, and nothing can be removed until a new check.
        grove.stop_ = 1;
        grove.phase = GROVE_DONE;
    }
    return grove.thread != NULL;
}

// Words ----------------------------------------------------------------------------------------------------
static int manyOf(WCHAR *out, int cap, U n, const WCHAR *one, const WCHAR *more_) {
    WCHAR c[40];
    return swprintf(out, cap, L"%ls %ls", countText(n, c), n == 1 ? one : more_);
}
static void nameSome(const Tree *t, int kind, WCHAR *out, int cap) { // The names of the ignored files that matter, the private ones first.
    int used = 0;
    U shown = 0;
    *out = 0;
    for (int pass = 0; pass < 2; pass++)
        for (U i = 0; i < t->changes && shown < 3; i++) {
            const Edit *c = t->change + i;
            if (c->kind != kind || (pass == 0) != (c->state != I_UNKNOWN))
                continue;
            const WCHAR *s = PathFindFileNameW(treeText(t, c->path));
            if (used + (int)wcslen(s) + 8 > cap)
                break;
            used += swprintf(out + used, cap - used, shown++ ? L", %ls" : L"%ls", s);
        }
}
// Why this fact matters, as one sentence without its period.
static void factText(const Tree *t, U fact, WCHAR *out, int cap) {
    WCHAR s[200], a[40];
    U hours = (clockNow() - min(clockNow(), t->touched)) / 60;
    *out = 0;
    switch (fact) {
    case F_GONE: lstrcpynW(out, L"Its folder no longer exists", cap); break;
    case F_AWAY: lstrcpynW(out, *t->note ? t->note : L"It is not connected", cap); break;
    case F_LINKED: lstrcpynW(out, L"It is a link, lies behind one, or is in a protected folder", cap); break;
    case F_HOLDS: lstrcpynW(out, L"Another worktree or its repository lies inside it", cap); break;
    case F_BROKE: swprintf(out, cap, L"A check failed: %ls", *t->note ? t->note : L"not every check could be made"); break;
    case F_LOCKED: swprintf(out, cap, *t->lockWhy ? L"Locked: %.140ls" : L"Locked in Git", t->lockWhy); break;
    case F_RUNS: swprintf(out, cap, L"%ls runs from it", t->by); break;
    case F_OPEN: swprintf(out, cap, L"%ls has it open", *t->by ? t->by : L"A program"); break;
    case F_RECENT:
        if (!t->touched)
            lstrcpynW(out, L"Luma could not tell when it was last used", cap);
        else if (!hours)
            lstrcpynW(out, L"Used within the last hour", cap);
        else
            swprintf(out, cap, hours == 1 ? L"Used %u hour ago" : L"Used %u hours ago", hours);
        break;
    case F_CONFLICT: manyOf(out, cap, t->conflicts, L"file with conflicts", L"files with conflicts"); break;
    case F_CHANGED: manyOf(out, cap, t->changed, L"file with uncommitted changes", L"files with uncommitted changes"); break;
    case F_UNTRACKED: manyOf(out, cap, t->untracked, L"file that was never added to Git", L"files that were never added to Git"); break;
    case F_LOST: manyOf(out, cap, t->lost, L"commit that exists nowhere else", L"commits that exist nowhere else"); break;
    case F_STEP: swprintf(out, cap, L"A %ls is not finished", t->step); break;
    case F_IGNORED:
        nameSome(t, C_IGNORED, s, len(s));
        swprintf(out, cap, t->ignored == 1 ? L"%ls ignored file that may exist only here: %ls" : L"%ls ignored files that may exist only here: %ls", countText(t->ignored, a), s);
        break;
    case F_HIDDEN: manyOf(out, cap, t->hidden, L"file that Git was told not to check", L"files that Git was told not to check"); break;
    case F_MODULES: lstrcpynW(out, L"It holds submodules, which Luma does not check", cap); break;
    case F_NESTED: lstrcpynW(out, L"Another Git repository lies inside it", cap); break;
    case F_REFS: lstrcpynW(out, L"It has references that only this worktree knows", cap); break;
    case F_AHEAD:
        if (t->lost == t->ahead) // Said already, and worse.
            break;
        if (!t->repo->remote)
            swprintf(out, cap, L"This repository has no remote, so its commits are only on this PC");
        else if (t->detached)
            swprintf(out, cap, t->ahead == 1 ? L"%ls commit is on no remote. A local branch or tag has it" : L"%ls commits are on no remote", countText(t->ahead, a));
        else
            swprintf(out, cap, t->ahead == 1 ? L"%ls commit is on no remote. Branch %.120ls keeps it" : L"%ls commits are on no remote. Branch %.120ls keeps them", countText(t->ahead, a), t->branch);
        break;
    case F_OWNER: lstrcpynW(out, L"It belongs to another Windows account", cap); break;
    }
}
static void whyTree(const Tree *t, WCHAR *out, int cap) { // The leading reason, for the list.
    U first = t->verdict >> 8 & 255;
    if (groupOfTree(t) == T_SAFE)
        lstrcpynW(out, L"Nothing here would be lost", cap);
    else if (first)
        factText(t, 1u << (first - 1), out, cap);
    else
        lstrcpynW(out, L"Not every check could be made", cap);
}
