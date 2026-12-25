// What a worktree holds that would be missed: the commits that no remote has, and the differences in one file. Read in
// the background, one request at a time. What a key or .env file holds is never read here, only its size and date.
enum { PEEK_STEP = WM_APP + 17 };
#define PEEK_BYTES (2 << 20)  // Of one file or one diff.
#define PEEK_LINES 20000
#define PEEK_WIDE 1000        // Characters of one line.
#define COMMITS_KEPT 200
typedef struct {
    size_t text;   // In Peek.text.
    U old_, new_;  // Line numbers, or 0.
    BYTE kind;     // ' ', '+', '-', '@' for a place in the file, '!' for a remark.
} DiffLine;
typedef struct {
    size_t path, from;
    char state;    // As Git writes it: M, A, D, R...
    BYTE secret;
} Touch;
typedef struct {
    WCHAR id[72], subject[200];
    U date, first, files; // Touch entries.
    BYTE lost;            // On no branch, tag or remote.
} Commit;
typedef struct {
    // What was asked. Copies, so that the list of worktrees may go away meanwhile.
    WCHAR *folder, *admin, *path, *config, *file, *from, head[72];
    char id[80];          // The commit, for a file as that commit changed it. Empty for the folder as it is now.
    U serial, when;
    Q size;
    int commits, kind, secret, gone, detached;
    // What came of it.
    WCHAR *text;
    size_t used, room;
    DiffLine *line;
    U lines, added, dropped;
    Commit *commit;
    U commits_;
    Touch *touch;
    U touches;
    WCHAR note[300];      // One line above the text.
    WCHAR blank[300];     // Why there is no text.
    volatile LONG stop_;
} Peek;
static size_t peekText(Peek *p, const WCHAR *s, size_t n) { // ALL-like (size_t)-1 when there is no memory.
    if (p->used + n + 1 > p->room) {
        size_t more_ = max(p->room * 2, p->used + n + 4096);
        WCHAR *t = realloc(p->text, more_ * sizeof(WCHAR));
        if (!t)
            return (size_t)-1;
        p->text = t;
        p->room = more_;
    }
    size_t at_ = p->used;
    wmemcpy(p->text + at_, s, n);
    p->text[at_ + n] = 0;
    p->used += n + 1;
    return at_;
}
static void freePeek(Peek *p) {
    if (!p)
        return;
    free(p->folder);
    free(p->admin);
    free(p->path);
    free(p->config);
    free(p->file);
    free(p->from);
    free(p->text);
    free(p->line);
    free(p->commit);
    free(p->touch);
    free(p);
}
// Characters that would hide or reorder what stands beside them are written out.
static int oddChar(WCHAR c) {
    return c < 32 || (c >= 127 && c < 160) || (c >= 0x200b && c <= 0x200f) || (c >= 0x2028 && c <= 0x202e) || (c >= 0x2060 && c <= 0x206f) || c == 0xfeff;
}
static void addWide(Peek *p, BYTE kind, U a, U b, const WCHAR *s, size_t n) {
    static __declspec(thread) WCHAR out[PEEK_WIDE + 80];
    size_t k = 0, i = 0;
    if (p->lines >= PEEK_LINES)
        return;
    for (; i < n && k < PEEK_WIDE; i++)
        if (s[i] == '\t') {
            do
                out[k++] = ' ';
            while (k % 4);
        } else if (oddChar(s[i]))
            k += swprintf(out + k, 12, L"[U+%04X]", s[i]);
        else
            out[k++] = s[i];
    if (i < n)
        k += swprintf(out + k, 60, L" ... %llu more characters", (Q)(n - i));
    if (!(p->lines & 1023)) {
        DiffLine *more_ = realloc(p->line, (p->lines + 1024ull) * sizeof(DiffLine));
        if (!more_)
            return;
        p->line = more_;
    }
    size_t at_ = peekText(p, out, k);
    if (at_ != (size_t)-1)
        p->line[p->lines++] = (DiffLine){at_, a, b, kind};
}
// UTF-8 when it is valid. Everything else is shown as Western text, which is better than nothing.
static WCHAR *decoded(const char *s, size_t n, size_t *wide_, int *odd) {
    int m = n ? MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, (int)n, NULL, 0) : 0;
    UINT page_ = CP_UTF8;
    if (n && !m) {
        *odd = 1;
        page_ = 1252;
        m = MultiByteToWideChar(page_, 0, s, (int)n, NULL, 0);
    }
    WCHAR *out = malloc((m + 1ull) * sizeof(WCHAR));
    if (out) {
        MultiByteToWideChar(page_, 0, s, (int)n, out, m);
        out[m] = 0;
    }
    *wide_ = out ? m : 0;
    return out;
}
static void addBytes(Peek *p, BYTE kind, U a, U b, const char *s, size_t n, int *odd) {
    size_t m;
    WCHAR *w = decoded(s, n, &m, odd);
    if (w)
        addWide(p, kind, a, b, w, m);
    free(w);
}
static void addNote(Peek *p, const WCHAR *s) {
    size_t n = wcslen(p->note);
    swprintf(p->note + n, len(p->note) - n, n ? L"  %ls" : L"%ls", s);
}
static const WCHAR *endsName(U crlf, U lf) { return crlf && lf ? L"mixed" : crlf ? L"CRLF" : L"LF"; }
static void readDiff(Peek *p, const Reply *r) {
    const char *s = r->out, *all = s + r->n;
    U a = 0, b = 0, had[2][2] = {{0}}; // By side, then by line end.
    int in = 0, odd = 0, binary = 0;
    WCHAR one[200];
    while (s < all) {
        const char *end = memchr(s, '\n', all - s), *next = end ? end + 1 : all;
        size_t n = (end ? end : all) - s;
        if (n > 3 && !strncmp(s, "@@ ", 3)) {
            in = 1;
            a = b = 0;
            sscanf(s, "@@ -%u", &a);
            const char *plus = memchr(s, '+', n);
            if (plus)
                sscanf(plus, "+%u", &b);
            addBytes(p, '@', 0, 0, s, n, &odd);
        } else if (n > 11 && !strncmp(s, "diff --git ", 11))
            in = 0;
        else if (in && n && (*s == '+' || *s == '-' || *s == ' ')) {
            int crlf = s[n - 1] == '\r' && n > 1;
            if (*s != '+')
                had[0][crlf]++;
            if (*s != '-')
                had[1][crlf]++;
            p->added += *s == '+';
            p->dropped += *s == '-';
            addBytes(p, *s, *s == '+' ? 0 : a, *s == '-' ? 0 : b, s + 1, n - 1 - crlf, &odd);
            a += *s != '+';
            b += *s != '-';
        } else if (in && n && *s == '\\')
            addWide(p, '!', 0, 0, L"No line end at the end of the file", 34);
        else if (!in) {
            binary |= n > 13 && !strncmp(s, "Binary files ", 13);
            unsigned x, y;
            if (n < 40 && sscanf(s, "old mode %o", &x) == 1 && next < all && sscanf(next, "new mode %o", &y) == 1) {
                swprintf(one, len(one), L"Its mode changes from %o to %o.", x, y);
                addNote(p, one);
            }
        }
        s = next;
    }
    if (binary) {
        WCHAR size[40];
        bytes(p->size, size);
        swprintf(p->blank, len(p->blank), p->gone ? L"This is not a text file. It is deleted here." : L"This is not a text file, so there are no lines to compare. It has %ls now.", size);
        return;
    }
    const WCHAR *before = endsName(had[0][1], had[0][0]), *after = endsName(had[1][1], had[1][0]);
    int sides = had[0][0] + had[0][1] && had[1][0] + had[1][1];
    if (sides && wcscmp(before, after)) {
        swprintf(one, len(one), L"Line ends change from %ls to %ls.", before, after);
        addNote(p, one);
    } else if (had[1][1] || had[0][1]) {
        swprintf(one, len(one), L"Line ends: %ls.", had[1][0] + had[1][1] ? after : before);
        addNote(p, one);
    }
    if (odd)
        addNote(p, L"Not UTF-8, shown as Western text.");
    if (r->cut || p->lines >= PEEK_LINES)
        addNote(p, L"Only the beginning is shown.");
    if (!p->lines && !*p->blank)
        wcscpy(p->blank, *p->note ? p->note : L"Git sees no difference in its text. Only its date, or something that Git's own settings change on the way in, may differ.");
}
// A file that Git does not know yet. Nothing behind a link is ever opened.
static void readWhole(Peek *p) {
    WCHAR *here = finalPath(p->path), *all = joined(p->path, p->file), *native = malloc((CAP + 16) * sizeof(WCHAR)), size[40];
    BYTE *part = malloc(PEEK_BYTES + 4);
    HANDLE h = INVALID_HANDLE_VALUE;
    BY_HANDLE_FILE_INFORMATION is = {0};
    wcscpy(p->blank, L"This file cannot be read now.");
    if (!here || !all || !native || !part || !nativePath(all, native, CAP + 16))
        goto done;
    h = CreateFileW(native, GENERIC_READ, 7, NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (h == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(h, &is))
        goto done;
    if (is.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) {
        wcscpy(p->blank, L"This is a link. Luma does not follow it.");
        goto done;
    }
    if (is.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
        wcscpy(p->blank, L"This is a folder.");
        goto done;
    }
    DWORD n = GetFinalPathNameByHandleW(h, native, CAP + 16, 0), got = 0;
    size_t top = wcslen(here);
    if (!n || n >= CAP + 16 || _wcsnicmp(native, L"\\\\?\\", 4) || _wcsnicmp(native + 4, here, top) || native[4 + top] != '\\') {
        wcscpy(p->blank, L"This file lies behind a link. Luma does not follow it.");
        goto done;
    }
    Q most = (Q)is.nFileSizeHigh << 32 | is.nFileSizeLow;
    p->size = most;
    for (DWORD more_; got < PEEK_BYTES && ReadFile(h, part + got, min(PEEK_BYTES - got, 1 << 16), &more_, NULL) && more_ && !p->stop_;)
        got += more_;
    bytes(most, size);
    if (!got) {
        wcscpy(p->blank, most ? L"This file cannot be read now." : L"This new file is empty.");
        goto done;
    }
    int odd = 0, utf16 = got > 1 && ((part[0] == 0xff && part[1] == 0xfe) || (part[0] == 0xfe && part[1] == 0xff)), bom = got > 2 && part[0] == 0xef && part[1] == 0xbb && part[2] == 0xbf;
    if (!utf16 && memchr(part, 0, min(got, 8000))) {
        swprintf(p->blank, len(p->blank), L"This is not a text file. It has %ls.", size);
        goto done;
    }
    WCHAR *w;
    size_t m;
    if (utf16) {
        if (part[0] == 0xfe)
            for (DWORD i = 0; i + 1 < got; i += 2) {
                BYTE c = part[i];
                part[i] = part[i + 1];
                part[i + 1] = c;
            }
        m = got / 2 - 1;
        if ((w = malloc((m + 1) * sizeof(WCHAR))))
            wmemcpy(w, (WCHAR *)part + 1, m), w[m] = 0;
        addNote(p, L"UTF-16 text.");
    } else {
        if (most > got) // Do not split a character at the cut.
            for (int i = 0; i < 4 && got && (part[got - 1] & 0xc0) == 0x80; i++)
                got--;
        if (most > got && got && part[got - 1] >= 0xc0)
            got--;
        w = decoded((char *)part + 3 * bom, got - 3 * bom, &m, &odd);
    }
    *p->blank = 0;
    U crlf = 0, lf = 0, row = 0;
    for (size_t from = 0; w && from < m;) {
        size_t to = from;
        while (to < m && w[to] != '\n')
            to++;
        int cr = to > from && to < m && w[to - 1] == '\r';
        if (to < m)
            cr ? crlf++ : lf++;
        addWide(p, '+', 0, ++row, w + from, to - from - cr);
        from = to + 1;
    }
    p->added = row;
    free(w);
    WCHAR one[100];
    if (crlf) {
        swprintf(one, len(one), L"Line ends: %ls.", endsName(crlf, lf));
        addNote(p, one);
    }
    if (odd)
        addNote(p, L"Not UTF-8, shown as Western text.");
    if (most > PEEK_BYTES || row > PEEK_LINES) {
        swprintf(one, len(one), L"Only the beginning is shown. The file has %ls.", size);
        addNote(p, one);
    }
done:
    if (h != INVALID_HANDLE_VALUE)
        CloseHandle(h);
    free(here);
    free(all);
    free(native);
    free(part);
}
static void readFile_(Peek *p) {
    WCHAR size[40], when[60];
    if (*p->blank) // A folder.
        return;
    if (p->secret) { // Decided from the name alone, before anything is opened.
        bytes(p->size, size);
        dateText(p->when, when, len(when));
        if (*p->id)
            wcscpy(p->blank, L"This file may hold passwords or keys, so Luma does not show what is in it.");
        else if (p->gone)
            wcscpy(p->blank, L"This file may hold passwords or keys, so Luma does not show what was in it. It is deleted here.");
        else
            swprintf(p->blank, len(p->blank), L"This file may hold passwords or keys, so Luma does not show what is in it. It has %ls and was changed %ls.", size, *when ? when : L"at an unknown time");
        return;
    }
    if (!*p->id && p->kind != C_TRACKED) {
        readWhole(p);
        return;
    }
    if (!*p->id) { // Seen from the worktree the settings may name further filters.
        int bad = 0;
        free(p->config);
        p->config = quietFilters(p->admin, &p->stop_, &bad);
        if (bad) {
            wcscpy(p->blank, L"Its Git settings could not be read, or name a program that Luma cannot switch off. So Luma does not compare it.");
            return;
        }
    }
    Reply r;
    Ask a = {.folder = *p->id ? p->folder : p->admin, .work = *p->id ? NULL : p->path, .config = p->config, .cancel = &p->stop_, .wait = 30000, .most = PEEK_BYTES};
    WCHAR *file = forGit(p->file), *from = p->from && *p->from ? forGit(p->from) : NULL, id[80];
    if (!file)
        return;
    swprintf(id, len(id), L"%hs", p->id);
    for (int pass = 0; pass < 2; pass++) {
        const WCHAR *arg[24];
        int n = 0;
        if (*p->id) {
            arg[n++] = L"show";
            arg[n++] = L"--format=";
            arg[n++] = L"--diff-merges=first-parent";
            arg[n++] = L"--no-show-signature";
        } else
            arg[n++] = L"diff";
        static const WCHAR *calm[] = {L"--no-ext-diff", L"--no-textconv", L"--no-color", L"--find-renames", L"--unified=3", L"--src-prefix=a/", L"--dst-prefix=b/", L"--submodule=short", L"--ignore-submodules=dirty"};
        for (int i = 0; i < len(calm); i++)
            arg[n++] = calm[i];
        arg[n++] = *p->id ? id : pass ? L"--cached" : L"HEAD";
        arg[n++] = L"--";
        arg[n++] = file;
        if (from)
            arg[n++] = from;
        int ok = git(&a, &r, arg, n);
        if (ok || r.cut) {
            readDiff(p, &r);
            pass = 2;
        } else if (pass || *p->id || r.late) {
            gitSaid(&r, p->blank, len(p->blank));
            pass = 2;
        } // Before the first commit there is no HEAD. Then only what is staged can be shown.
        freeReply(&r);
    }
    free(file);
    free(from);
}
static void readCommits(Peek *p) {
    Reply r;
    Ask a = {.folder = p->folder, .config = p->config, .cancel = &p->stop_, .wait = 60000, .most = 16 << 20};
    WCHAR most[30];
    swprintf(most, len(most), L"--max-count=%d", COMMITS_KEPT);
    if (!GIT(&a, &r, L"log", L"-z", L"--no-show-signature", L"--no-ext-diff", L"--no-textconv", L"--name-status", L"--find-renames", L"--diff-merges=first-parent", most, L"--format=%x01%H%x01%ct%x01%s", p->head, L"--not", L"--remotes")) {
        gitSaid(&r, p->blank, len(p->blank));
        freeReply(&r);
        return;
    }
    char state = 0;
    size_t from = 0;
    for (const char *s = r.out, *all = s + r.n; s < all; s += strlen(s) + 1) {
        const char *t = s + strspn(s, "\n");
        if (*t == 1) {
            const char *date = strchr(t + 1, 1), *subject = date ? strchr(date + 1, 1) : NULL;
            Commit *more_ = subject ? realloc(p->commit, (p->commits_ + 1ull) * sizeof(Commit)) : NULL;
            if (!more_)
                break;
            p->commit = more_;
            Commit *c = more_ + p->commits_++;
            WCHAR *id = widen(t + 1, date - t - 1), *w = widen(subject + 1, strlen(subject + 1));
            *c = (Commit){.first = p->touches, .date = minutesOf((_strtoui64(date + 1, NULL, 10) + 11644473600ull) * 10000000ull)};
            lstrcpynW(c->id, id ? id : L"", len(c->id));
            lstrcpynW(c->subject, w ? w : L"", len(c->subject));
            free(id);
            free(w);
            state = 0;
        } else if (!*t)
            continue;
        else if (!state)
            state = *t, from = 0;
        else {
            WCHAR *w = widen(s, strlen(s));
            for (WCHAR *q = w; q && *q; q++)
                if (*q == '/')
                    *q = '\\';
            size_t at_ = w ? peekText(p, w, wcslen(w)) : (size_t)-1;
            free(w);
            if (at_ == (size_t)-1)
                break;
            int private_ = (int)lens_private((char *)s, strlen(s));
            if ((state == 'R' || state == 'C') && !from) {
                from = at_ + 1; // One more than its place, because 0 stands for none.
                continue;
            }
            if (!(p->touches & 255)) {
                Touch *more_ = realloc(p->touch, (p->touches + 256ull) * sizeof(Touch));
                if (!more_)
                    break;
                p->touch = more_;
            }
            if (p->commits_) {
                if (from) {
                    char old_[2000];
                    WideCharToMultiByte(CP_UTF8, 0, p->text + from - 1, -1, old_, sizeof old_, NULL, NULL);
                    private_ |= (int)lens_private(old_, strlen(old_));
                }
                p->touch[p->touches++] = (Touch){at_, from, state, (BYTE)private_};
                p->commit[p->commits_ - 1].files++;
            }
            state = 0;
        }
    }
    freeReply(&r);
    if (p->detached && GIT(&a, &r, L"rev-list", p->head, L"--not", L"--branches", L"--tags", L"--remotes")) {
        for (U i = 0; i < p->commits_; i++) {
            char id[80];
            WideCharToMultiByte(CP_UTF8, 0, p->commit[i].id, -1, id, sizeof id, NULL, NULL);
            p->commit[i].lost = *id && strstr(r.out, id) != NULL;
        }
        freeReply(&r);
    } else if (p->detached)
        freeReply(&r);
}
static struct {
    Peek *runs, *next[2]; // These wait until runs has ended: one file, and one list of commits.
    U serial;
} peeks;
static DWORD WINAPI runPeek(void *of) {
    Peek *p = of;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    if (p->commits)
        readCommits(p);
    else
        readFile_(p);
    if (app)
        PostMessageW(app, PEEK_STEP, 0, (LPARAM)p);
    return 0;
}
static void sendPeek(void) {
    for (int i = 0; i < 2 && !peeks.runs; i++) {
        if (!(peeks.runs = peeks.next[i]))
            continue;
        peeks.next[i] = NULL;
        HANDLE h = CreateThread(NULL, 0, runPeek, peeks.runs, 0, NULL);
        if (h)
            CloseHandle(h);
        else {
            freePeek(peeks.runs);
            peeks.runs = NULL;
        }
    }
}
static WCHAR *copySettings(const WCHAR *s) {
    size_t n = 0;
    while (s && s[n])
        n += wcslen(s + n) + 1;
    WCHAR *out = s ? malloc((n + 1) * sizeof(WCHAR)) : NULL;
    if (out)
        wmemcpy(out, s, n + 1);
    return out;
}
static Peek *newPeek(const Tree *t) {
    Peek *p = calloc(1, sizeof *p);
    if (!p)
        return NULL;
    p->folder = _wcsdup(t->repo->folder);
    p->admin = t->admin ? _wcsdup(t->admin) : NULL;
    p->path = _wcsdup(t->path);
    p->config = copySettings(t->repo->config);
    p->detached = t->detached;
    wcscpy(p->head, t->head);
    if (!p->folder || !p->path || (t->repo->config && !p->config)) {
        freePeek(p);
        return NULL;
    }
    return p;
}
static Peek *peekCommits(const Tree *t) {
    Peek *p = newPeek(t);
    if (p)
        p->commits = 1;
    return p;
}
static Peek *peekFile(const Tree *t, const Edit *e) {
    Peek *p = newPeek(t);
    if (!p)
        return NULL;
    p->file = _wcsdup(treeText(t, e->path));
    p->from = e->from ? _wcsdup(treeText(t, e->from)) : NULL;
    p->kind = e->kind;
    p->size = e->size;
    p->when = e->when;
    p->gone = e->gone;
    p->secret = e->secret || (e->kind == C_IGNORED && e->state == I_PRIVATE);
    if (e->files)
        swprintf(p->blank, len(p->blank), L"This folder is one item here. Files in it: %u.%ls", e->files, e->kind == C_IGNORED ? L" Luma could not tell that a tool would make the same ones again. For packages that needs a lock file beside them." : L"");
    return p;
}
static Peek *peekTouch(const Tree *t, const Peek *of, const Commit *c, const Touch *f) {
    Peek *p = newPeek(t);
    if (!p)
        return NULL;
    WideCharToMultiByte(CP_UTF8, 0, c->id, -1, p->id, sizeof p->id, NULL, NULL);
    p->file = _wcsdup(of->text + f->path);
    p->from = f->from ? _wcsdup(of->text + f->from - 1) : NULL;
    p->secret = f->secret;
    p->gone = f->state == 'D';
    return p;
}
// Replaces what waits. The answer comes back with PEEK_STEP and the number returned here.
static U askPeek(Peek *p) {
    if (!p)
        return 0;
    p->serial = ++peeks.serial;
    freePeek(peeks.next[p->commits]);
    peeks.next[p->commits] = p;
    if (peeks.runs)
        InterlockedExchange(&peeks.runs->stop_, 1); // Nobody waits for it any more, or it is asked for again.
    sendPeek();
    return p->serial;
}
