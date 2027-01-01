// What the Worktrees page changes: it removes worktrees, deletes them by force, empties their dependency and build
// folders, and drops entries whose folder is gone. Each worktree is looked at once more right before its turn. When
// anything differs from what was on screen, it stays.
//
// Git empties the target of a junction when it deletes the folder around it (seen with Git 2.51). Tools such as pnpm
// make many of them, so Luma takes every junction off first. Symbolic links are safe with Git.
#include <winioctl.h>
enum { FELL_STEP = WM_APP + 16 };
enum { AX_REMOVE, AX_FORCE, AX_SLIM, AX_TIDY };
enum { X_WAITS, X_DONE, X_SKIPPED, X_FAILED, X_CHANGED };
typedef struct {
    Tree *of;
    U part;               // AX_SLIM: index into of->part, or ALL for a worktree that is left alone as a whole.
    BYTE state, own, chosen, looked; // own: it needs a choice of its own, and chosen is the answer. looked: fresh holds what is there now.
    FILE_ID_INFO file;    // The folder that was shown.
    Tree fresh;
    WCHAR *name;          // The folder that goes.
    WCHAR text[600], reason[220];
    float tall;           // Of its row, in pixels.
} Cut;
typedef struct { // A junction that was taken off, to put back should Git refuse.
    WCHAR *path;
    BYTE *data;
    DWORD n;
} Joint;
typedef struct {
    Joint *list;
    U n;
    int failed;
} Joints;
static void cutDone(Cut *c, int state, const WCHAR *why) {
    c->state = (BYTE)state;
    lstrcpynW(c->reason, why, len(c->reason));
}
static void copyTree(Tree *to, const Tree *from) { // Only what the list of worktrees said. The look fills in the rest.
    ZeroMemory(to, sizeof *to);
    to->repo = from->repo;
    to->path = _wcsdup(from->path);
    to->admin = from->admin ? _wcsdup(from->admin) : NULL;
    wcscpy(to->head, from->head);
    wcscpy(to->branch, from->branch);
    wcscpy(to->subject, from->subject);
    to->detached = from->detached;
    to->date = from->date;
}
static HANDLE openLink(const WCHAR *native, DWORD access) {
    return CreateFileW(native, access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
}
static int takeOff(const WCHAR *native, Joints *all) { // Removes the junction itself. Its target is never opened.
    BYTE data[MAXIMUM_REPARSE_DATA_BUFFER_SIZE];
    DWORD n = 0;
    HANDLE h = openLink(native, FILE_READ_ATTRIBUTES);
    int ok = h != INVALID_HANDLE_VALUE && DeviceIoControl(h, FSCTL_GET_REPARSE_POINT, NULL, 0, data, sizeof data, &n, NULL) && *(DWORD *)data == IO_REPARSE_TAG_MOUNT_POINT;
    if (h != INVALID_HANDLE_VALUE)
        CloseHandle(h);
    Joint *more_ = ok ? realloc(all->list, (all->n + 1ull) * sizeof(Joint)) : NULL;
    if (!more_)
        return 0;
    all->list = more_;
    Joint *j = more_ + all->n;
    *j = (Joint){_wcsdup(native), malloc(n), n};
    if (!j->path || !j->data) {
        free(j->path);
        free(j->data);
        return 0;
    }
    memcpy(j->data, data, n);
    all->n++;
    return RemoveDirectoryW(native);
}
static void takeOffAll(WCHAR *native, size_t used, Joints *all, unsigned depth) {
    WIN32_FIND_DATAW f;
    if (depth == CLEAN_TREE_DEPTH) {
        all->failed = 2;
        return;
    }
    if (used + 300 > CAP) {
        all->failed = 1;
        return;
    }
    wcscpy(native + used, L"\\*");
    HANDLE h = FindFirstFileExW(native, FindExInfoBasic, &f, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) {
        all->failed = 1;
        return;
    }
    do {
        if (!(f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || !wcscmp(f.cFileName, L".") || !wcscmp(f.cFileName, L".."))
            continue;
        native[used] = '\\';
        wcscpy(native + used + 1, f.cFileName);
        if (!(f.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
            takeOffAll(native, used + 1 + wcslen(f.cFileName), all, depth + 1);
        else if (f.dwReserved0 == IO_REPARSE_TAG_MOUNT_POINT)
            all->failed |= !takeOff(native, all);
        else if (f.dwReserved0 != IO_REPARSE_TAG_SYMLINK)
            all->failed = 1;
    } while (!all->failed && FindNextFileW(h, &f));
    all->failed |= !all->failed && GetLastError() != ERROR_NO_MORE_FILES;
    FindClose(h);
}
static void putBack(Joints *all, int restore) {
    for (U i = 0; i < all->n; i++) {
        Joint *j = all->list + i;
        if (restore && (CreateDirectoryW(j->path, NULL) || GetLastError() == ERROR_ALREADY_EXISTS)) {
            HANDLE h = openLink(j->path, GENERIC_WRITE);
            DWORD n;
            if (h != INVALID_HANDLE_VALUE) {
                DeviceIoControl(h, FSCTL_SET_REPARSE_POINT, j->data, j->n, NULL, 0, &n, NULL);
                CloseHandle(h);
            }
        }
        free(j->path);
        free(j->data);
    }
    free(all->list);
    ZeroMemory(all, sizeof *all);
}
// A program file that is loaded cannot be written, although nobody has it open.
static int loadedFile(WCHAR *native, size_t used, WCHAR *name, int cap, unsigned depth) {
    WIN32_FIND_DATAW f;
    int hit = 0;
    if (depth == CLEAN_TREE_DEPTH) return -1;
    if (used + 300 > CAP)
        return 0;
    wcscpy(native + used, L"\\*");
    HANDLE h = FindFirstFileExW(native, FindExInfoBasic, &f, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    do {
        if (!wcscmp(f.cFileName, L".") || !wcscmp(f.cFileName, L"..") || (f.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
            continue;
        const WCHAR *ext = PathFindExtensionW(f.cFileName);
        int dir = (f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        if (!dir && _wcsicmp(ext, L".exe") && _wcsicmp(ext, L".dll") && _wcsicmp(ext, L".node") && _wcsicmp(ext, L".pyd"))
            continue;
        native[used] = '\\';
        wcscpy(native + used + 1, f.cFileName);
        if (dir) {
            hit = loadedFile(native, used + 1 + wcslen(f.cFileName), name, cap, depth + 1);
            continue;
        }
        HANDLE file = CreateFileW(native, FILE_WRITE_DATA, 7, NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
        DWORD e = GetLastError();
        if (file != INVALID_HANDLE_VALUE)
            CloseHandle(file);
        else if (e == ERROR_SHARING_VIOLATION || e == ERROR_USER_MAPPED_FILE || e == ERROR_LOCK_VIOLATION) {
            lstrcpynW(name, f.cFileName, cap);
            hit = 1;
        }
    } while (!hit && FindNextFileW(h, &f));
    FindClose(h);
    return hit;
}
// Windows refuses to rename a folder while anything in it is open, or a program works in it. Changing the case of one
// letter and changing it back asks exactly that question.
static int heldNow(const WCHAR *path, WCHAR *name, int cap) {
    WCHAR *a = malloc((CAP + 16) * sizeof(WCHAR)), *b = malloc((CAP + 16) * sizeof(WCHAR));
    int held = 1, left = 200000;
    *name = 0;
    if (a && b && nativePath(path, a, CAP + 16)) {
        wcscpy(b, a);
        size_t used = wcslen(a);
        WCHAR *p = b + used;
        while (p > b && p[-1] != '\\' && !(p[-1] < 128 && iswalpha(p[-1])))
            p--;
        if (p > b && p[-1] != '\\') {
            p[-1] ^= 32;
            held = !MoveFileExW(a, b, 0);
            if (!held)
                for (int i = 0; i < 50 && !MoveFileExW(b, a, 0); i++) // Nobody should notice.
                    Sleep(20);
        } else
            held = 0;
        if (held || p[-1] == '\\')
            held |= heldFile(a, used, name, cap, &left, 0);
        if (!held)
            held = loadedFile(a, used, name, cap, 0);
    }
    free(a);
    free(b);
    return held;
}
static WCHAR *forGit(const WCHAR *path) {
    WCHAR *s = _wcsdup(path);
    for (WCHAR *p = s; p && *p; p++)
        if (*p == '\\')
            *p = '/';
    return s;
}
static int gone(const WCHAR *path) {
    return attributes(path) == INVALID_FILE_ATTRIBUTES && (GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND);
}
static int branchStays(const Tree *t) {
    WCHAR name[300];
    Reply r;
    Ask a = {.folder = t->repo->folder, .config = t->repo->config, .wait = 20000};
    swprintf(name, len(name), L"refs/heads/%ls", t->branch);
    int ok = GIT(&a, &r, L"rev-parse", L"--verify", L"--quiet", name);
    freeReply(&r);
    return ok;
}
static void (*fellTest)(int step, const Tree *t); // Lets a test act between two steps, as another program could.
// Looks again and compares with what was shown. NULL when the removal may go on.
static const WCHAR *stillAsShown(Cut *c, int kind) {
    static WCHAR why[400];
    const Tree *was = c->of;
    Tree *t = &c->fresh;
    FILE_ID_INFO now_;
    Uses uses = readUses(NULL);
    copyTree(t, was);
    lookTree(t, &uses, NULL);
    freeUses(&uses);
    c->looked = 1;
    if (t->facts & F_GONE)
        return L"Its folder is already gone";
    if (!fileId(was->path, &now_) || memcmp(&now_, &c->file, sizeof now_)) {
        c->state = X_CHANGED;
        return L"Another folder has taken its place";
    }
    if (t->mark != was->mark || wcscmp(t->head, was->head) || wcscmp(t->branch, was->branch) || t->locked != was->locked) {
        c->state = X_CHANGED;
        return L"It changed after it was shown";
    }
    int way = wayOf(t);
    if (way == WAY_REMOVE || (kind == AX_FORCE && (way == WAY_FORCE || (way == WAY_OWN && c->chosen && (wayOf(was) == WAY_OWN)))))
        return NULL;
    whyTree(t, why, len(why));
    return why;
}
static void removeTree(Cut *c, int kind) {
    const Tree *was = c->of;
    WCHAR name[100], s[300];
    Target folder = {.folder = 1};
    c->state = X_WAITS;
    const WCHAR *why = stillAsShown(c, kind);
    if (fellTest)
        fellTest(1, was);
    if (!why && (protectedPath(was->path) || !validPath(was->path, &folder, 0, 1) || (was->repo->main && within_(was->repo->main, was->path)) || !linkedBothWays(&c->fresh)))
        why = L"Its path is protected or leads through a link";
    int inUse = why ? 0 : heldNow(was->path, name, len(name));
    if (inUse < 0)
        why = cleanTooDeep;
    else if (inUse) {
        swprintf(s, len(s), *name ? L"In use: %.70ls is open in a program. Close it and try again" : L"In use: a program works in this folder. Close it and try again", name);
        why = s;
    }
    if (why) {
        cutDone(c, c->state == X_CHANGED ? X_CHANGED : X_SKIPPED, why);
        return;
    }
    Joints joints = {0};
    WCHAR *native = malloc((CAP + 16) * sizeof(WCHAR)), *path = forGit(was->path);
    if (native && path && nativePath(was->path, native, CAP + 16))
        takeOffAll(native, wcslen(native), &joints, 0);
    else
        joints.failed = 1;
    if (joints.failed) {
        int tooDeep = joints.failed == 2;
        putBack(&joints, 1);
        cutDone(c, X_SKIPPED, tooDeep ? cleanTooDeep : L"It holds a link that Luma could not take off safely");
    } else {
        Reply r;
        int bad = 0; // Git looks into the worktree by itself before it removes it, so its filters have to be off here too.
        WCHAR *quiet_ = quietFilters(was->admin, NULL, &bad);
        if (bad) {
            putBack(&joints, 1);
            cutDone(c, X_SKIPPED, L"Its Git settings could not be read, or name a program that Luma cannot switch off");
            goto done;
        }
        Ask a = {.folder = was->repo->folder, .config = quiet_}; // No time limit. Stopping halfway would leave half a folder.
        const WCHAR *arg[8] = {L"worktree", L"remove"};
        int n = 2;
        if (kind == AX_FORCE)
            arg[n++] = L"--force";
        if (kind == AX_FORCE && c->fresh.locked && c->chosen)
            arg[n++] = L"--force"; // Git asks for it twice when a worktree is locked.
        arg[n++] = L"--";
        arg[n++] = path;
        int ok = git(&a, &r, arg, n), left = !gone(was->path), listed = !gone(was->admin);
        if (!left && !listed) {
            if (*was->branch && !was->detached && !branchStays(was))
                cutDone(c, X_FAILED, L"Removed, but Luma could not find its branch afterwards");
            else
                cutDone(c, X_DONE, L"");
        } else if (left && listed) {
            WCHAR said_[200];
            gitSaid(&r, said_, len(said_));
            swprintf(s, len(s), ok ? L"Git reported success, but it is still there" : L"Git refused: %ls", said_);
            cutDone(c, X_FAILED, s);
        } else
            cutDone(c, X_FAILED, left ? L"Only part of it could be deleted. Git no longer lists it, but files are left in the folder" : L"The folder is gone, but Git still lists it");
        putBack(&joints, left && existsIn(was->path, L".git"));
        freeReply(&r);
        free(quiet_);
    }
done:
    free(native);
    free(path);
}
static void dropEntry(Cut *c) { // For a folder that is gone. Only this entry goes, never what else `git worktree prune` would take.
    const Tree *was = c->of;
    Tree *t = &c->fresh;
    Uses none = {0};
    WCHAR why[300];
    copyTree(t, was);
    lookTree(t, &none, NULL);
    c->looked = 1;
    U may = lens_tidy(t->facts, t->made);
    if (!may) {
        if (!(t->facts & (F_GONE | F_AWAY)))
            wcscpy(why, L"Its folder is there again");
        else
            factText(t, t->facts & F_AWAY ? F_AWAY : F_LOCKED, why, len(why));
        cutDone(c, X_SKIPPED, why);
        return;
    }
    if (may > lens_tidy(was->facts, was->made) || t->lost > was->lost) {
        cutDone(c, X_CHANGED, L"It changed after it was shown");
        return;
    }
    Reply r;
    int bad = 0; // The folder could come back at the last moment. Then Git would look into it.
    WCHAR *quiet_ = quietFilters(was->admin, NULL, &bad), *path = forGit(was->path);
    if (bad) {
        cutDone(c, X_SKIPPED, L"Its Git settings could not be read, or name a program that Luma cannot switch off");
        free(quiet_);
        free(path);
        return;
    }
    Ask a = {.folder = was->repo->folder, .config = quiet_};
    if (!path || !GIT(&a, &r, L"worktree", L"remove", L"--", path)) {
        WCHAR said_[200] = L"There is not enough memory";
        if (path)
            gitSaid(&r, said_, len(said_));
        swprintf(why, len(why), L"Git refused: %ls", said_);
        cutDone(c, X_FAILED, why);
    } else if (was->admin && !gone(was->admin))
        cutDone(c, X_FAILED, L"Git still lists it");
    else
        cutDone(c, X_DONE, L"");
    if (path)
        freeReply(&r);
    free(quiet_);
    free(path);
}
static int listsNone(const Tree *t, const WCHAR *path, int others) { // No tracked file in this folder, or none that Git would see as new.
    Reply r;
    Ask a = {.folder = t->admin, .work = t->path, .config = t->repo->config, .wait = 60000, .most = 4096};
    WCHAR *s = forGit(path);
    int ok = s && (others ? GIT(&a, &r, L"ls-files", L"-z", L"--others", L"--exclude-standard", L"--", s) : GIT(&a, &r, L"ls-files", L"-z", L"--cached", L"--", s)) && !r.n;
    if (s)
        freeReply(&r);
    free(s);
    return ok;
}
static void slimPart(Cut *c, const Tree *t) { // t: the worktree as it is now.
    const Tree *was = c->of;
    const WCHAR *part = treeText(was, was->part[c->part].path), *why = NULL;
    WCHAR *path = joined(was->path, part);
    Target folder = {.folder = 1};
    const Part *p = NULL;
    for (U i = 0; i < t->parts; i++)
        if (!_wcsicmp(treeText(t, t->part[i].path), part))
            p = t->part + i;
    Toss *toss = calloc(1, sizeof(Toss));
    if (!path || !toss) {
        cutDone(c, X_SKIPPED, L"There is not enough memory");
        free(path);
        free(toss);
        return;
    }
    *toss = (Toss){.own = path, .is = folder, .known = -1, .rule = was->part[c->part].rule};
    if (t->facts & (F_GONE | F_AWAY | F_LINKED | F_BROKE))
        why = L"Its worktree can no longer be checked";
    else if (!p || p->rule != toss->rule)
        why = L"It is gone, or no longer fits the rule that suggested it";
    else if (protectedPath(path) || !validPath(path, &folder, 0, 1) || !fileId(path, &toss->file))
        why = L"Its path is protected or leads through a link";
    else if (!ruleStill(toss))
        why = L"It no longer fits the rule that suggested it";
    else if (!listsNone(t, part, 0))
        why = L"It holds files that Git tracks";
    else if (!listsNone(t, part, 1))
        why = L"It holds files that Git does not ignore";
    else {
        toss->size = toss->disk = p->disk;
        why = binRefuses(toss);
    }
    WCHAR name[100], held[200];
    int inUse = why ? 0 : heldNow(path, name, len(name));
    if (inUse < 0)
        why = cleanTooDeep;
    else if (inUse) {
        swprintf(held, len(held), *name ? L"In use: %.70ls is open in a program" : L"In use: a program works in this folder", name);
        why = held;
    }
    if (why)
        cutDone(c, X_SKIPPED, why);
    else {
        Guard g = {{&guardTable}, toss};
        HRESULT hr = recycleOne(path, &g);
        if (gone(path))
            cutDone(c, X_DONE, g.gone ? L"Gone, but Windows did not report a copy in the Recycle Bin" : L"");
        else if (g.noBin)
            cutDone(c, X_SKIPPED, L"The Recycle Bin cannot take it");
        else {
            whyFailed(toss, FAILED(hr) ? hr : E_FAIL);
            cutDone(c, toss->state == T_SKIPPED ? X_SKIPPED : X_FAILED, toss->reason);
        }
    }
    free(path);
    free(toss);
}

// The run ---------------------------------------------------------------------------------------------------
typedef struct { // Worktrees that look different once others are gone.
    Tree *of, fresh;
} Redo;
static struct {
    Cut *cut;
    U n;
    Redo *redo;
    U redos;
    int kind, phase, closing, agreed, again; // again: something changed, so the question is asked once more.
    int many;               // AX_SLIM: all that are ticked, not the chosen one.
    U ways;                 // How many ticked ones this dialog leaves out.
    volatile LONG stop_, at;
    float scroll, all, width;
    Q frees, stays;
} fell;
static int fellHolds(void) { return fell.phase == S_REVIEW || fell.phase == S_RUNS; }
static void endFell(void) {
    for (U i = 0; i < fell.n; i++) {
        freeTree(&fell.cut[i].fresh);
        free(fell.cut[i].name);
    }
    for (U i = 0; i < fell.redos; i++)
        freeTree(&fell.redo[i].fresh);
    free(fell.redo);
    free(fell.cut);
    ZeroMemory(&fell, sizeof fell);
}
static void leaveFell(void) {
    if (fell.phase != S_RUNS)
        endFell();
}
static DWORD WINAPI runFell(void *unused) {
    HRESULT hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    const Tree *looked = NULL;
    Tree t = {0};
    int stopped = 0;
    for (U i = 0; i < fell.n; i++) {
        Cut *c = fell.cut + i;
        InterlockedExchange(&fell.at, (LONG)i);
        if (app)
            PostMessageW(app, FELL_STEP, 0, 0);
        if (stopped && fell.kind == AX_FORCE)
            continue; // The rest waits for a new answer.
        if (c->state != X_WAITS) // Left alone from the start. The reason stands beside it.
            continue;
        if (fell.stop_) {
            cutDone(c, X_SKIPPED, L"Stopped before this one");
            continue;
        }
        if (c->own && !c->chosen) {
            cutDone(c, X_SKIPPED, L"It was not chosen, because it is locked or in use");
            continue;
        }
        if (fell.kind == AX_SLIM) {
            if (looked != c->of) {
                Uses uses = readUses(NULL);
                freeTree(&t);
                copyTree(&t, looked = c->of);
                lookTree(&t, &uses, NULL);
                freeUses(&uses);
            }
            if ((t.facts & (F_RUNS | F_OPEN)) || (fell.many && groupOfTree(&t) == T_BUSY)) {
                WCHAR why[400];
                whyTree(&t, why, len(why));
                cutDone(c, X_SKIPPED, why);
            } else
                slimPart(c, &t);
        } else if (fell.kind == AX_TIDY)
            dropEntry(c);
        else
            removeTree(c, fell.kind);
        stopped |= c->state == X_CHANGED;
    }
    freeTree(&t);
    // A slimmed worktree is smaller now, and one that held a removed one may be free. Look at them again.
    if ((fell.redo = calloc(grove.n + 1ull, sizeof(Redo))) && fell.kind != AX_TIDY) {
        for (U i = 0; i < grove.n; i++) {
            Tree *near_ = grove.tree + i;
            int touched = 0;
            for (U k = 0; k < fell.n && near_->ready && !near_->dropped; k++)
                touched |= fell.cut[k].state == X_DONE && (fell.kind == AX_SLIM ? near_ == fell.cut[k].of : near_ != fell.cut[k].of && within_(fell.cut[k].of->path, near_->path));
            if (touched)
                fell.redo[fell.redos++].of = near_;
        }
        Uses uses = {0};
        if (fell.redos)
            uses = readUses(NULL);
        for (U i = 0; i < fell.redos; i++) {
            copyTree(&fell.redo[i].fresh, fell.redo[i].of);
            lookTree(&fell.redo[i].fresh, &uses, NULL);
        }
        freeUses(&uses);
    }
    if (SUCCEEDED(hr))
        CoUninitialize();
    if (app)
        PostMessageW(app, FELL_STEP, 1, 0);
    return 0;
}
static U idBelow(const WCHAR *path, const WCHAR *root) {
    size_t n = wcslen(root);
    WCHAR part[300], name[1024];
    U id = 0;
    while (n && root[n - 1] == '\\')
        n--;
    if (!db.n || _wcsnicmp(path, root, n) || (path[n] && path[n] != '\\'))
        return ALL;
    for (path += n; (path = cutPart(path, part, len(part))), *part;) {
        U hit = 0;
        CHILDREN(id, k, j)
            if (!hit && !bit(removed, j) && itemName(j, name, len(name)) && !_wcsicmp(name, part))
                hit = j;
        if (!hit)
            return ALL;
        id = hit;
    }
    return id ? id : ALL;
}
static U idOfPath(const WCHAR *path) { // In the index. ALL when the scan did not cover it.
    U id = idBelow(path, db.root);
    if (id == ALL && db.n) { // The scan may have gone through a short name or a link.
        WCHAR *real = realPath(db.root);
        if (real && _wcsicmp(real, db.root))
            id = idBelow(path, real);
        free(real);
    }
    return id;
}
// What comes back when these go. Files with a name elsewhere, such as in a pnpm store, keep their space.
static Q spaceOf(const Cut *cut, U n, int slims, Q *stays) {
    U *ids = malloc((n + 1ull) * 4), used = 0;
    Q sum = 0;
    *stays = 0;
    for (U i = 0; ids && i < n; i++) {
        const Tree *t = cut[i].of;
        if (cut[i].state != X_WAITS)
            continue;
        U id = cut[i].name && !busy ? idOfPath(cut[i].name) : ALL;
        if (id != ALL)
            ids[used++] = id;
        else
            sum += slims ? t->part[cut[i].part].disk : t->disk;
    }
    if (used)
        sum += reclaim(ids, used, stays);
    free(ids);
    return sum;
}
static void forceText(const Tree *t, WCHAR *out, int cap) { // Exactly what goes, in a few sentences.
    WCHAR a[40], b[40], c[40], names[200];
    int n = 0;
    *out = 0;
    U changes = t->changed + t->conflicts;
    if (changes || t->untracked || t->shut)
        n += swprintf(out + n, cap - n, L"Will be lost: %ls uncommitted, %ls untracked and %ls ignored files.", countText(changes, a), countText(t->untracked, b), countText(t->shut, c));
    else
        n += swprintf(out + n, cap - n, L"It has no uncommitted, untracked or ignored files.");
    nameSome(t, C_IGNORED, names, len(names));
    if (t->ignored)
        n += swprintf(out + n, cap - n, L" %ls of the ignored ones may exist only here: %ls.", countText(t->ignored, a), names);
    if (t->facts & F_STEP)
        n += swprintf(out + n, cap - n, L" The %ls in progress is given up.", t->step);
    if (t->hidden)
        n += swprintf(out + n, cap - n, L" %ls files that Git was told not to check may have changes.", countText(t->hidden, a));
    if (t->facts & (F_MODULES | F_NESTED))
        n += swprintf(out + n, cap - n, L" It holds %ls whose own work Luma did not check.", t->facts & F_NESTED ? L"another Git repository" : L"submodules");
    if (t->facts & F_REFS)
        n += swprintf(out + n, cap - n, L" References that only this worktree has are lost.");
    if (t->lost)
        n += swprintf(out + n, cap - n, t->lost == 1 ? L" WARNING: %ls commit is on no branch, tag or remote. It will be lost." : L" WARNING: %ls commits are on no branch, tag or remote. They will be lost.", countText(t->lost, a));
    else if (!t->detached && t->ahead)
        n += swprintf(out + n, cap - n, L" No commit is lost: branch %.120ls stays, with %ls that no remote has.", t->branch, countText(t->ahead, a));
    else if (!t->detached)
        n += swprintf(out + n, cap - n, L" No commit is lost: branch %.120ls stays.", t->branch);
    else
        n += swprintf(out + n, cap - n, L" No commit is lost: a branch, tag or remote has them.");
}
static void removeText(const Tree *t, WCHAR *out, int cap) {
    WCHAR a[40];
    if (t->detached)
        swprintf(out, cap, L"No branch is checked out. Its commit %.7ls stays, because a branch, tag or remote has it.", t->head);
    else if (t->ahead)
        swprintf(out, cap, t->ahead == 1 ? L"Branch %.140ls stays, with %ls commit that no remote has." : L"Branch %.140ls stays, with %ls commits that no remote has.", t->branch, countText(t->ahead, a));
    else
        swprintf(out, cap, L"Branch %.140ls stays.", t->branch);
}
static int slimmable(const Tree *t) { // In one go with others. What is in use, or was not checked in full, stays as it is.
    return t->parts && groupOfTree(t) != T_BUSY && !(t->facts & (F_GONE | F_AWAY | F_LINKED | F_BROKE));
}
static U slimCount(int state, int trees) { // Folders in this state, or worktrees that have one.
    U n = 0;
    const Tree *last = NULL;
    for (U i = 0; i < fell.n; i++) {
        const Cut *c = fell.cut + i;
        if (c->state != state || (trees && c->of == last))
            continue;
        n++;
        last = c->of;
    }
    return n;
}
// Fills the list for a dialog from what is ticked. Returns why there is nothing to ask, or NULL.
static const WCHAR *prepareFell(int kind, Tree *only) {
    endFell();
    fell.kind = kind;
    fell.many = kind == AX_SLIM && !only;
    U most = 0;
    for (U i = 0; i < grove.n; i++)
        most += 1 + grove.tree[i].parts;
    if (!(fell.cut = calloc(most + 1ull, sizeof(Cut))))
        return L"There is not enough memory for this.";
    for (U i = 0; i < grove.n; i++) {
        Tree *t = grove.tree + i;
        if (!t->ready || t->dropped || (only && t != only))
            continue;
        int way = wayOf(t);
        if (kind == AX_SLIM) {
            if (fell.many && (!t->ticked || !slimmable(t)))
                continue;
            for (U k = 0; k < t->parts; k++) {
                Cut *c = fell.cut + fell.n++;
                *c = (Cut){.of = t, .part = k};
                swprintf(c->text, len(c->text), L"%ls. Comes back with %ls.", rules[t->part[k].rule].what, rules[t->part[k].rule].how ? rules[t->part[k].rule].how : L"the next build");
            }
            continue;
        }
        if (kind == AX_TIDY) {
            U may = lens_tidy(t->facts, t->made);
            WCHAR a[40];
            if (!may)
                continue;
            Cut *c = fell.cut + fell.n++;
            c->of = t;
            if (may == 1 && !t->detached)
                swprintf(c->text, len(c->text), L"Only the entry goes. Branch %.140ls stays.", t->branch);
            else if (may == 1)
                wcscpy(c->text, L"Only the entry goes. A branch, tag or remote has its commits.");
            else if (t->lost)
                swprintf(c->text, len(c->text), t->lost == 1 ? L"WARNING: %ls commit is on no branch, tag or remote. It will be lost." : L"WARNING: %ls commits are on no branch, tag or remote. They will be lost.", countText(t->lost, a));
            else
                wcscpy(c->text, L"WARNING: Luma could not tell whether a branch has its commits. They may be lost.");
            continue;
        }
        if (!t->ticked && !only)
            continue;
        if (kind == AX_REMOVE ? way != WAY_REMOVE : way != WAY_FORCE && way != WAY_OWN) {
            fell.ways++;
            continue;
        }
        Cut *c = fell.cut + fell.n++;
        c->of = t;
        c->own = way == WAY_OWN;
        fileId(t->path, &c->file); // Zero when it is gone. Then it cannot match later.
        (kind == AX_FORCE ? forceText : removeText)(t, c->text, len(c->text));
        t->ticked |= only != NULL;
    }
    for (U i = 0; i < grove.n && fell.many; i++) { // After those that go: the ticked ones that stay, each with its reason.
        Tree *t = grove.tree + i;
        if (!t->ready || t->dropped || !t->ticked || slimmable(t))
            continue;
        WCHAR why[400] = L"Nothing in it can be made again";
        if (t->parts)
            whyTree(t, why, len(why));
        Cut *c = fell.cut + fell.n++;
        *c = (Cut){.of = t, .part = ALL};
        cutDone(c, X_SKIPPED, why);
    }
    for (U i = 0; i < fell.n; i++) {
        Cut *c = fell.cut + i;
        c->name = kind == AX_SLIM && c->part != ALL ? joined(c->of->path, treeText(c->of, c->of->part[c->part].path)) : _wcsdup(c->of->path);
        if (!c->name)
            return L"There is not enough memory for this.";
    }
    if (!fell.n)
        return fell.many ? L"Nothing is ticked." : kind == AX_SLIM ? L"Nothing here can be made again." : kind == AX_TIDY ? L"No entry can be dropped." : L"Nothing fitting is ticked.";
    if (fell.n > 80 && kind == AX_FORCE)
        return L"Please force delete at most 80 worktrees at once.";
    fell.frees = kind == AX_TIDY ? 0 : spaceOf(fell.cut, fell.n, kind == AX_SLIM, &fell.stays);
    fell.phase = S_REVIEW;
    return NULL;
}
static int needsWord(void) { // Must the user tick that they understand?
    int warns = fell.kind == AX_FORCE;
    for (U i = 0; i < fell.n && fell.kind == AX_TIDY; i++)
        warns |= lens_tidy(fell.cut[i].of->facts, fell.cut[i].of->made) == 2;
    return warns;
}
static int mayGo(void) {
    U can = 0;
    for (U i = 0; i < fell.n; i++)
        can += fell.cut[i].state == X_WAITS && (!fell.cut[i].own || fell.cut[i].chosen);
    return can && (!needsWord() || fell.agreed);
}
