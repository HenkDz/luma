// Hidden tests for Worktrees: LumaBench --trees <empty folder>. Every repository they change is made there.
// --worktrees <folder> only reads. It prints what the page would show and how long that took.
static void line(const WCHAR *form, ...) { // The console gets UTF-8, whatever its own code page.
    static WCHAR s[6000];
    static char u[18000];
    va_list more_;
    va_start(more_, form);
    vswprintf(s, len(s), form, more_);
    va_end(more_);
    WideCharToMultiByte(CP_UTF8, 0, s, -1, u, sizeof u, NULL, NULL);
    puts(u);
}
static int showTrees(const WCHAR *folder) {
    static const WCHAR *names[] = {L"?", L"Safe", L"Check first", L"In use", L"Folder gone", L"Not connected"};
    if (!GetFullPathNameW(folder, CAP, db.root, NULL))
        return 1;
    double t = now();
    scan(&db);
    indexTree();
    printf("Scanned %u items in %.1f s\n", db.n - 1, (now() - t) / 1000);
    if (!startGrove())
        return 1;
    WaitForSingleObject(grove.thread, INFINITE);
    U count[T_GROUPS] = {0};
    Q sum[T_GROUPS] = {0}, spare = 0;
    for (U i = 0; i < grove.n; i++) {
        Tree *x = grove.tree + i;
        WCHAR size[40], why[400], day[40];
        int g = groupOfTree(x);
        count[g]++;
        sum[g] += x->disk;
        spare += x->deps + x->built;
        bytes(x->disk, size);
        whyTree(x, why, len(why));
        dateText(x->date, day, len(day));
        line(L"%-13ls way %d facts %06x  %10ls  %-12ls %ls [%ls] %ls", names[g], wayOf(x), x->facts, size, day, x->path, x->detached ? L"detached" : x->branch, why);
        for (U k = 0; k < x->changes; k++) // Only names. Contents are never printed.
            if (x->change[k].kind == C_IGNORED)
                line(L"    kept %d %u %ls", x->change[k].state, x->change[k].files, treeText(x, x->change[k].path));
    }
    for (U i = 0; i < grove.repos; i++)
        if (grove.repo[i].failed)
            line(L"Failed: %ls: %ls", grove.repo[i].folder, grove.repo[i].why);
    printf("%u worktrees in %u repositories, %u without a repository, %.1f s, %ld Git commands\n", grove.n, grove.repos, grove.orphans, grove.ms / 1000, gitRuns);
    for (int g = 1; g < T_GROUPS; g++)
        printf("  %-13ls %4u  %8.2f GiB\n", names[g], count[g], sum[g] / 1073741824.);
    printf("  dependencies and build output %.2f GiB\n", spare / 1073741824.);
    dropGrove();
    return 0;
}

// Runs Git the way a user does, with its usual settings, to build what the tests need.
static int gitDo_(const WCHAR *where, const WCHAR *const *arg, int n) {
    WCHAR line_[6000] = L"git";
    static const WCHAR *who[] = {L"-c", L"user.name=Test", L"-c", L"user.email=test", L"-c", L"core.autocrlf=false", L"-c", L"core.longpaths=true", L"-c", L"commit.gpgsign=false", L"-C"};
    for (int i = 0; i < len(who); i++)
        quoteTo(line_, who[i]);
    quoteTo(line_, where);
    for (int i = 0; i < n; i++)
        quoteTo(line_, arg[i]);
    // What Git says goes to a file outside the test folder, and is printed when it fails. Some tests want it to.
    WCHAR dir[MAX_PATH], said[MAX_PATH];
    MUST(GetTempPathW(len(dir), dir) && GetTempFileNameW(dir, L"lum", 0, said));
    SECURITY_ATTRIBUTES share = {sizeof share, NULL, TRUE};
    HANDLE out = CreateFileW(said, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, &share, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, NULL);
    MUST(out != INVALID_HANDLE_VALUE);
    STARTUPINFOW s = {.cb = sizeof s, .dwFlags = STARTF_USESTDHANDLES, .hStdOutput = out, .hStdError = out};
    PROCESS_INFORMATION p;
    DWORD code = 1;
    if (!CreateProcessW(gitPath, line_, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &s, &p)) {
        printf("Git did not start: %lu\n", GetLastError());
        CloseHandle(out);
        return 0;
    }
    WaitForSingleObject(p.hProcess, 60000);
    GetExitCodeProcess(p.hProcess, &code);
    if (code) {
        char text_[1500];
        DWORD got = 0;
        SetFilePointer(out, 0, NULL, FILE_BEGIN);
        ReadFile(out, text_, sizeof text_ - 1, &got, NULL);
        text_[got] = 0;
        printf("git %ls ended with %lu: %s\n", n ? arg[0] : L"", code, text_);
    }
    CloseHandle(out);
    CloseHandle(p.hThread);
    CloseHandle(p.hProcess);
    return !code;
}
#define DO(where, ...) gitDo_(inBed(where), (const WCHAR *const[]){__VA_ARGS__}, len(((const WCHAR *const[]){__VA_ARGS__})))
static void writeText(const WCHAR *tail, const char *s) {
    WCHAR dir[900];
    wcscpy(dir, inBed(tail));
    PathRemoveFileSpecW(dir);
    SHCreateDirectoryExW(NULL, dir, NULL);
    writeAll(inBed(tail), (const BYTE *)s, (DWORD)strlen(s));
}
static void sprout(const WCHAR *repo, const WCHAR *branch_, const WCHAR *folder) { // A worktree with a pushed branch, or detached.
    MUST(branch_ ? DO(repo, L"worktree", L"add", L"-q", L"-b", branch_, inBed(folder), L"origin/main") : DO(repo, L"worktree", L"add", L"-q", L"--detach", inBed(folder), L"origin/main"));
}
// Beside a real repository Luma would find that one as well. No test may go on then.
static void onlyOurs(void) {
    size_t n = wcslen(bed);
    for (U i = 0; i < grove.repos; i++)
        MUST(!_wcsnicmp(grove.repo[i].folder, bed, n) && grove.repo[i].folder[n] == '\\');
    for (U i = 0; i < grove.n; i++)
        MUST(!_wcsnicmp(grove.tree[i].path, bed, n) || !wcscmp(grove.tree[i].path + 1, L":\\disk\\away"));
}
static void lookAll(void) {
    MUST(startGrove());
    MUST(WaitForSingleObject(grove.thread, 60000) == WAIT_OBJECT_0 && grove.phase == GROVE_DONE);
    onlyOurs();
    for (U i = 0; i < grove.n; i++)
        MUST(grove.tree[i].ready);
}
static Tree *treeAt(const WCHAR *tail) {
    for (U i = 0; i < grove.n; i++)
        if (!_wcsicmp(grove.tree[i].path, inBed(tail)))
            return grove.tree + i;
    return NULL;
}
static Tree *judgedAs(const WCHAR *tail, int group, int way, U facts) {
    Tree *t = treeAt(tail);
    WCHAR why[400] = L"";
    if (t)
        whyTree(t, why, len(why));
    if (!t || groupOfTree(t) != group || wayOf(t) != way || (t->facts & ~F_RECENT) != facts)
        line(L"%ls: group %d way %d facts %06x, %ls", tail, t ? groupOfTree(t) : -1, t ? wayOf(t) : -1, t ? t->facts : 0, why);
    MUST(t && groupOfTree(t) == group && wayOf(t) == way && (t->facts & ~F_RECENT) == facts && *why);
    return t;
}
static void askFor(int kind, const WCHAR *const *tail, int n) {
    for (U i = 0; i < grove.n; i++)
        grove.tree[i].ticked = 0;
    for (int i = 0; i < n; i++) {
        Tree *t = treeAt(tail[i]);
        MUST(t != NULL);
        t->ticked = 1;
    }
    const WCHAR *bad = prepareFell(kind, NULL);
    if (bad)
        line(L"%ls", bad);
    MUST(!bad);
}
#define ASK(kind, ...) askFor(kind, (const WCHAR *const[]){__VA_ARGS__}, len(((const WCHAR *const[]){__VA_ARGS__})))
static void cutEnded(U i, int state, const WCHAR *because) {
    Cut *c = fell.cut + i;
    if (c->state != state || (*because && !StrStrIW(c->reason, because)))
        line(L"%ls: state %d, %ls", c->of->path, c->state, c->reason);
    MUST(i < fell.n && c->state == state && (!*because || StrStrIW(c->reason, because)));
}
static int hasBranch(const WCHAR *repo, const WCHAR *name) { return DO(repo, L"rev-parse", L"--verify", L"--quiet", name); }
static Digest digestOf(const WCHAR *tail) {
    LONG_TEXT(path);
    Digest d = {0};
    MUST(nativePath(inBed(tail), path, CAP) && !digestDisk(path, wcslen(path), 0, &d, 100000));
    return d;
}
static const WCHAR *changeOf_(const Tree *t, int kind, const WCHAR *name) {
    for (U i = 0; i < t->changes; i++)
        if (t->change[i].kind == kind && !_wcsicmp(treeText(t, t->change[i].path), name))
            return (const WCHAR *)(t->change + i);
    return NULL;
}
#define ODD L"Räume & 文件 it's"
static void plantRepo(void) {
    putFolder(L"");
    putFolder(L"main");
    MUST(gitDo_(inBed(L""), (const WCHAR *const[]){L"init", L"-q", L"--bare", L"-b", L"main", inBed(L"origin.git")}, 6));
    MUST(DO(L"main", L"init", L"-q", L"-b", L"main"));
    writeText(L"main\\.gitignore", "node_modules/\ndist/\n.env\n*.sqlite\nscratch/\n*.log\n");
    writeText(L"main\\package.json", "{}\n");
    writeText(L"main\\package-lock.json", "{}\n");
    writeText(L"main\\a.txt", "one\ntwo\nthree\n");
    writeText(L"main\\b.txt", "bee\n");
    writeText(L"main\\c.txt", "a file that will get another name\nand keeps most lines\n");
    MUST(DO(L"main", L"add", L".") && DO(L"main", L"commit", L"-q", L"-m", L"First"));
    MUST(DO(L"main", L"remote", L"add", L"origin", inBed(L"origin.git")) && DO(L"main", L"push", L"-q", L"origin", L"main"));
}
static void checkGroups(void) {
    sprout(L"main", L"good", L"good");
    writeText(L"good\\node_modules\\a\\index.js", "x");
    writeText(L"good\\dist\\app.js", "x");
    sprout(L"main", L"odd", ODD);
    sprout(L"main", NULL, L"loose");
    sprout(L"main", L"dirty", L"dirty");
    writeText(L"dirty\\a.txt", "one\nTWO\nthree\n");
    writeText(L"dirty\\new.txt", "new\n");
    writeText(L"dirty\\staged.txt", "staged\n");
    MUST(DO(L"dirty", L"add", L"staged.txt") && DO(L"dirty", L"mv", L"c.txt", L"d.txt") && DeleteFileW(inBed(L"dirty\\b.txt")));
    sprout(L"main", L"secret", L"secret");
    writeText(L"secret\\.env", "TOKEN=hunter2\n");
    writeText(L"secret\\data.sqlite", "x");
    writeText(L"secret\\scratch\\notes.txt", "mine");
    writeText(L"secret\\run.log", "x");
    sprout(L"main", L"ahead", L"ahead");
    writeText(L"ahead\\a.txt", "ahead\n");
    MUST(DO(L"ahead", L"commit", L"-q", L"-a", L"-m", L"Only here"));
    sprout(L"main", NULL, L"lost");
    writeText(L"lost\\a.txt", "lost\n");
    MUST(DO(L"lost", L"commit", L"-q", L"-a", L"-m", L"On no branch"));
    sprout(L"main", L"locked", L"locked");
    MUST(DO(L"main", L"worktree", L"lock", L"--reason", L"on a trip", inBed(L"locked")));
    sprout(L"main", L"clash", L"clash");
    writeText(L"clash\\a.txt", "clash\n");
    MUST(DO(L"clash", L"commit", L"-q", L"-a", L"-m", L"Clash") && !DO(L"clash", L"merge", L"-q", L"ahead"));
    sprout(L"main", L"outer", L"outer");
    sprout(L"main", L"inner", L"outer\\scratch\\inner");
    sprout(L"main", L"broken", L"broken");
    writeText(L"main\\.git\\worktrees\\broken\\index", "nonsense");
    sprout(L"main", L"hidden", L"hidden");
    MUST(DO(L"hidden", L"update-index", L"--assume-unchanged", L"a.txt"));
    writeText(L"hidden\\a.txt", "changed in secret\n");
    sprout(L"main", L"gone", L"gone");
    sprout(L"main", NULL, L"gone lost");
    writeText(L"gone lost\\a.txt", "gone\n");
    MUST(DO(L"gone lost", L"commit", L"-q", L"-a", L"-m", L"Gone"));
    sprout(L"main", L"away", L"away");
    junction(L"way", L"loose"); // Listed through a link.
    WCHAR s[1200];
    for (int i = 0; i < 3; i++) {
        static const WCHAR *names[] = {L"gone", L"gone lost", L"away"};
        swprintf(s, len(s), L"cmd /c rmdir /s /q \"%ls\"", inBed(names[i]));
        MUST(!_wsystem(s) && !there(names[i]));
    }
    char letter = 0;
    for (char c = 'Z'; c > 'D' && !letter; c--)
        if (!(GetLogicalDrives() & (1u << (c - 'A'))))
            letter = c;
    MUST(letter);
    char far_[60];
    sprintf(far_, "%c:/disk/away/.git\n", letter);
    writeText(L"main\\.git\\worktrees\\away\\gitdir", far_);

    Digest before = digestOf(L"main"), was = digestOf(L"dirty");
    scanBed();
    groveAge = 3 * 1440;
    lookAll();
    Digest after = digestOf(L"main"), is = digestOf(L"dirty");
    MUST(before.sum == after.sum && before.count == after.count && was.sum == is.sum); // Looking writes nothing.
    MUST(grove.repos == 1 && !grove.repo[0].failed && !treeAt(L"main") && !_wcsicmp(grove.repo[0].main, inBed(L"main")));

    Tree *t = judgedAs(L"good", T_SAFE, WAY_REMOVE, 0);
    MUST(t->parts == 2 && t->deps && t->built && t->disk >= t->deps + t->built && t->date && !wcscmp(t->branch, L"good") && !wcscmp(t->subject, L"First"));
    judgedAs(ODD, T_SAFE, WAY_REMOVE, 0);
    judgedAs(L"loose", T_SAFE, WAY_REMOVE, 0);
    t = judgedAs(L"dirty", T_LOOK, WAY_FORCE, F_CHANGED | F_UNTRACKED);
    MUST(t->changed == 4 && t->untracked == 1);
    const Edit *e = (const Edit *)changeOf_(t, C_TRACKED, L"d.txt");
    MUST(e && e->state == (4 | 16) && !wcscmp(treeText(t, e->from), L"c.txt"));
    e = (const Edit *)changeOf_(t, C_TRACKED, L"a.txt");
    MUST(e && e->state == 1);
    e = (const Edit *)changeOf_(t, C_TRACKED, L"staged.txt");
    MUST(e && e->state == (2 | 16));
    e = (const Edit *)changeOf_(t, C_TRACKED, L"b.txt");
    MUST(e && e->state == 3 && e->gone);
    MUST(changeOf_(t, C_UNTRACKED, L"new.txt") != NULL);
    t = judgedAs(L"secret", T_LOOK, WAY_FORCE, F_IGNORED);
    e = (const Edit *)changeOf_(t, C_IGNORED, L".env");
    MUST(t->ignored == 3 && t->shut == 4 && e && e->secret && e->state == I_PRIVATE && e->size == 14);
    MUST(changeOf_(t, C_IGNORED, L"data.sqlite") && changeOf_(t, C_IGNORED, L"scratch\\notes.txt") && !changeOf_(t, C_IGNORED, L"run.log"));
    WCHAR s2[300];
    factText(t, F_IGNORED, s2, len(s2));
    MUST(StrStrIW(s2, L".env") && StrStrIW(s2, L"data.sqlite"));
    t = judgedAs(L"ahead", T_LOOK, WAY_REMOVE, F_AHEAD);
    MUST(t->ahead == 1 && !t->lost);
    t = judgedAs(L"lost", T_LOOK, WAY_FORCE, F_AHEAD | F_LOST);
    MUST(t->lost == 1 && t->detached);
    t = judgedAs(L"locked", T_BUSY, WAY_OWN, F_LOCKED);
    MUST(!wcscmp(t->lockWhy, L"on a trip"));
    t = judgedAs(L"clash", T_LOOK, WAY_FORCE, F_AHEAD | F_CONFLICT | F_STEP);
    MUST(t->conflicts == 1 && !wcscmp(t->step, L"merge"));
    judgedAs(L"outer", T_LOOK, WAY_NEVER, F_HOLDS | F_IGNORED);
    judgedAs(L"outer\\scratch\\inner", T_SAFE, WAY_REMOVE, 0);
    judgedAs(L"broken", T_LOOK, WAY_NEVER, F_BROKE);
    judgedAs(L"hidden", T_LOOK, WAY_FORCE, F_HIDDEN);
    judgedAs(L"gone", T_GONE, WAY_NEVER, F_GONE);
    judgedAs(L"gone lost", T_GONE, WAY_NEVER, F_GONE | F_AHEAD | F_LOST);
    int away_ = 0;
    for (U i = 0; i < grove.n; i++)
        if (grove.tree[i].path[0] == letter)
            away_ = groupOfTree(grove.tree + i) == T_AWAY && !wayOf(grove.tree + i) && !lens_tidy(grove.tree[i].facts, grove.tree[i].made);
    MUST(away_ && grove.n == 16);
    groveAge = 0; // Everything here was made a moment ago.
    lookAll();
    judgedAs(L"good", T_BUSY, WAY_OWN, 0);
    puts("OK finding: groups, reasons, counts, and nothing was written");
}
static void meddle(int step, const Tree *t) { // Another program saves a file while Luma works.
    if (StrStrIW(t->path, L"late"))
        writeText(L"late\\late.txt", "just now");
}
static void checkFelling(void) {
    groveAge = 3 * 1440;
    putFolder(L"outside");
    putFile(L"outside\\keep.txt", 100);
    putFolder(L"outside\\deep");
    putFile(L"outside\\deep\\too.txt", 100);
    junction(L"good\\node_modules\\linked", L"outside");
    WCHAR s[2400];
    swprintf(s, len(s), L"cmd /c mklink /D \"%ls\" \"%ls\" >nul 2>nul", inBed(L"good\\node_modules\\symbolic"), inBed(L"outside"));
    int symbolic = !_wsystem(s); // Needs a right that not every account has.
    LONG_TEXT(deep);
    nativePath(inBed(L"good\\node_modules"), deep, CAP); // Far beyond 260 characters.
    for (int i = 0; i < 12; i++) {
        wcscat(deep, L"\\a folder with a rather long name, number something");
        MUST(CreateDirectoryW(deep, NULL));
    }
    wcscat(deep, L"\\file.txt");
    HANDLE h = CreateFileW(deep, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    MUST(h != INVALID_HANDLE_VALUE && CloseHandle(h));
    sprout(L"main", L"late", L"late");
    sprout(L"main", L"moved", L"moved");
    sprout(L"main", L"busy", L"busy");
    scanBed();
    lookAll();
    judgedAs(L"good", T_SAFE, WAY_REMOVE, 0);
    // One run. Something happens to three of them between the question and their turn.
    ASK(AX_REMOVE, L"good", ODD, L"ahead", L"dirty", L"late", L"moved", L"busy", L"locked");
    MUST(fell.n == 6 && fell.ways == 2 && !needsWord() && mayGo());
    writeText(L"moved\\a.txt", "one\ntwo\nfour\n");
    h = CreateFileW(inBed(L"busy\\b.txt"), GENERIC_READ, 7, NULL, OPEN_EXISTING, 0, NULL);
    MUST(h != INVALID_HANDLE_VALUE);
    fellTest = meddle; // After the look, right before Git runs. Then Git itself is the last guard.
    runFell(NULL);
    fellTest = NULL;
    CloseHandle(h);
    for (U i = 0; i < fell.n; i++) {
        const WCHAR *name = PathFindFileNameW(fell.cut[i].of->path);
        if (!wcscmp(name, L"good") || !wcscmp(name, ODD) || !wcscmp(name, L"ahead"))
            cutEnded(i, X_DONE, L"");
        else if (!wcscmp(name, L"moved"))
            cutEnded(i, X_CHANGED, L"changed after it was shown");
        else if (!wcscmp(name, L"busy"))
            cutEnded(i, X_SKIPPED, L"in use");
        else
            cutEnded(i, X_FAILED, L"Git refused");
    }
    MUST(!there(L"good") && !there(ODD) && !there(L"ahead") && there(L"dirty") && there(L"late\\late.txt") && there(L"moved") && there(L"busy\\b.txt") && there(L"locked"));
    MUST(there(L"outside\\keep.txt") && there(L"outside\\deep\\too.txt"));
    MUST(hasBranch(L"main", L"good") && hasBranch(L"main", L"odd") && hasBranch(L"main", L"ahead") && there(L"main\\a.txt"));
    printf("OK removing: branches stay, a junction%s and long paths are safe, changed and open ones stay\n", symbolic ? ", a symbolic link" : " (symbolic links not tested, this account may not make them)");
    endFell();

    // By force. dirty is chosen, secret beside it is not. lost loses a commit. locked waits for its own choice.
    junction(L"dirty\\linked", L"outside"); // Not ignored. Git sees what lies behind it as new files.
    scanBed();
    lookAll();
    Tree *t = judgedAs(L"dirty", T_LOOK, WAY_FORCE, F_CHANGED | F_UNTRACKED);
    MUST(t->untracked == 2);
    ASK(AX_FORCE, L"dirty", L"lost", L"locked", L"loose");
    MUST(fell.n == 3 && fell.ways == 1 && needsWord() && !mayGo());
    for (U i = 0; i < fell.n; i++) {
        const WCHAR *said_ = fell.cut[i].text, *name = PathFindFileNameW(fell.cut[i].of->path);
        if (!wcscmp(name, L"dirty"))
            MUST(StrStrIW(said_, L"4 uncommitted, 2 untracked and 0 ignored") && StrStrIW(said_, L"branch dirty stays"));
        else if (!wcscmp(name, L"lost"))
            MUST(StrStrIW(said_, L"WARNING: 1 commit is on no branch") != NULL);
        else
            MUST(fell.cut[i].own && !fell.cut[i].chosen);
    }
    fell.agreed = 1;
    MUST(mayGo());
    runFell(NULL);
    for (U i = 0; i < fell.n; i++)
        cutEnded(i, fell.cut[i].own ? X_SKIPPED : X_DONE, fell.cut[i].own ? L"not chosen" : L"");
    MUST(!there(L"dirty") && !there(L"lost") && there(L"locked") && there(L"secret\\.env") && there(L"loose") && hasBranch(L"main", L"dirty"));
    MUST(there(L"outside\\keep.txt") && there(L"outside\\deep\\too.txt"));
    endFell();
    lookAll();
    ASK(AX_FORCE, L"secret", L"moved", L"locked");
    for (U i = 0; i < fell.n; i++)
        fell.cut[i].chosen = fell.cut[i].own;
    writeText(L"secret\\.env", "TOKEN=hunter3\n"); // Same length, another date.
    runFell(NULL);
    // The run ends at the first surprise. What comes after it was not touched.
    U hit = 0;
    for (U i = 0; i < fell.n; i++)
        if (!wcscmp(PathFindFileNameW(fell.cut[i].of->path), L"secret")) {
            cutEnded(i, X_CHANGED, L"changed after");
            hit = i;
        } else
            MUST(fell.cut[i].state == (hit ? X_WAITS : fell.cut[i].state));
    MUST(there(L"secret\\.env"));
    endFell();
    lookAll();
    if (treeAt(L"locked")) {
        ASK(AX_FORCE, L"locked");
        fell.cut[0].chosen = 1;
        runFell(NULL);
        cutEnded(0, X_DONE, L"");
        endFell();
    }
    MUST(!there(L"locked") && hasBranch(L"main", L"locked"));
    puts("OK force: only the chosen ones, exact losses, a change stops the run, locks need their own choice");
}
static void checkMain(void) { // Even a list that was tampered with cannot reach a main checkout.
    lookAll();
    Tree fake = {.repo = grove.repo, .path = _wcsdup(inBed(L"main")), .admin = _wcsdup(inBed(L"main\\.git\\worktrees\\late")), .ready = 1};
    for (int kind = AX_REMOVE; kind <= AX_FORCE; kind++)
        for (int shape = 0; shape < 2; shape++) {
            Tree *t = &fake;
            Uses none = {.ok = 1};
            if (shape)
                free(fake.admin), fake.admin = _wcsdup(inBed(L"main\\.git"));
            lookTree(t, &none, NULL);
            MUST(!wayOf(t) && groupOfTree(t) != T_SAFE);
            t->verdict = lens_judge(0, 127); // As if every check had passed.
            endFell();
            fell.cut = calloc(1, sizeof(Cut));
            fell.n = 1;
            fell.kind = kind;
            fell.cut[0].of = t;
            fell.cut[0].chosen = 1;
            fileId(t->path, &fell.cut[0].file);
            runFell(NULL);
            MUST(fell.cut[0].state != X_DONE && there(L"main\\a.txt") && there(L"main\\.git\\HEAD"));
        }
    endFell();
    freeTree(&fake);
    MUST(lens_judge(F_MAIN, 127) == 256);
    puts("OK main checkout: never listed, and refused when forced into the list");
}
static void checkTidy(void) {
    sprout(L"main", L"back", L"back");
    MUST(MoveFileW(inBed(L"back"), inBed(L"back2")));
    scanBed();
    lookAll();
    const WCHAR *bad = prepareFell(AX_TIDY, NULL);
    MUST(!bad && fell.n == 3 && needsWord()); // gone, gone lost and back. Not the one on another drive.
    MUST(MoveFileW(inBed(L"back2"), inBed(L"back")));
    runFell(NULL);
    for (U i = 0; i < fell.n; i++) {
        int back = !wcscmp(PathFindFileNameW(fell.cut[i].of->path), L"back");
        cutEnded(i, back ? X_SKIPPED : X_DONE, back ? L"there again" : L"");
    }
    endFell();
    MUST(there(L"back\\a.txt") && there(L"main\\.git\\worktrees\\away") && there(L"main\\.git\\worktrees\\back") && !there(L"main\\.git\\worktrees\\gone") && hasBranch(L"main", L"gone"));
    puts("OK tidy: only folders that are certainly gone, never one on a missing drive");
}
static void checkSlim(void) {
    sprout(L"main", L"slim", L"slim");
    writeText(L"slim\\node_modules\\a\\index.js", "x");
    writeText(L"slim\\dist\\app.js", "x");
    writeText(L"slim\\dist\\kept.js", "tracked");
    writeText(L"slim\\src\\work.txt", "mine");
    junction(L"slim\\node_modules\\linked", L"outside");
    scanBed();
    lookAll();
    Tree *t = treeAt(L"slim");
    MUST(t && t->parts == 2);
    MUST(!prepareFell(AX_SLIM, t) && fell.n == 2);
    MUST(DO(L"slim", L"add", L"-f", L"dist/kept.js"));
    runFell(NULL);
    for (U i = 0; i < 2; i++) {
        int deps = !wcscmp(treeText(t, t->part[fell.cut[i].part].path), L"node_modules");
        cutEnded(i, deps ? X_DONE : X_SKIPPED, L"");
    }
    MUST(!there(L"slim\\node_modules") && there(L"slim\\dist\\kept.js") && there(L"slim\\src\\work.txt") && there(L"outside\\keep.txt") && there(L"outside\\deep\\too.txt"));
    endFell();
    puts("OK slim: only what a tool makes again, never a folder with a tracked file, junctions are safe");
}
static void fillCache(const WCHAR *tree_) { // What a tool such as PHPStan leaves behind.
    WCHAR tail[200];
    for (int i = 0; i < 30; i++) {
        swprintf(tail, len(tail), L"%ls\\scratch\\cache\\a%d\\c%d.php", tree_, i / 2, i);
        writeText(tail, "<?php return 1;");
    }
}
static void lookRepo(void) {
    MUST(relookRepo(grove.repo[0].folder) && WaitForSingleObject(grove.thread, 60000) == WAIT_OBJECT_0 && grove.phase == GROVE_DONE);
    for (U i = 0; i < grove.n; i++)
        MUST(grove.tree[i].ready);
}
static int hasPart(const Tree *t, const WCHAR *path, int rule) {
    for (U i = 0; i < t->parts; i++)
        if (!_wcsicmp(treeText(t, t->part[i].path), path))
            return t->part[i].rule == rule;
    return 0;
}
static int cutOf(const WCHAR *tree_, const WCHAR *part) { // Its place in the question. -1: it is not there. part: NULL for the whole one.
    for (U i = 0; i < fell.n; i++) {
        const Cut *c = fell.cut + i;
        if (c->of == treeAt(tree_) && (part ? c->part != ALL && !wcscmp(PathFindFileNameW(c->name), part) : c->part == ALL))
            return (int)i;
    }
    return -1;
}
static const WCHAR *marksFile(void) {
    static WCHAR s[700];
    MUST(homeOf(s, len(s), L"\\folders.txt"));
    return s;
}
static void checkMarks(void) { // Folders that the user marks, and Slim for many worktrees at once.
    static const WCHAR *all[] = {L"m clean", L"m mixed", L"m link", L"m far", L"m dep", L"m locked", L"m swap", L"m open", L"m none", L"m deep"};
    U aged = groveAge;
    for (int i = 0; i < len(all); i++)
        sprout(L"main", NULL, all[i]);
    fillCache(L"m clean");
    writeText(L"m clean\\scratch\\cache\\node_modules\\x\\index.js", "x");
    writeText(L"m clean\\scratch\\cache\\package.json", "{}");
    junction(L"m clean\\scratch\\cache\\way", L"outside");
    fillCache(L"m mixed");
    writeText(L"m mixed\\scratch\\cache\\.env", "TOKEN=hunter2\n");
    writeText(L"m mixed\\scratch\\cache\\deep\\server.key", "key");
    writeText(L"m mixed\\scratch\\cache\\app.sqlite", "x");
    writeText(L"m mixed\\scratch\\cache\\report.docx", "x");
    writeText(L"m mixed\\scratch\\layout\\run.mjs", "mine");
    putFolder(L"m link\\scratch");
    junction(L"m link\\scratch\\cache", L"outside"); // The marked folder is a link here,
    junction(L"m far\\scratch", L"outside");          // and here it would lie behind one.
    junction(L"m dep\\node_modules", L"outside");
    writeText(L"m dep\\dist\\app.js", "x");
    writeText(L"m locked\\node_modules\\a\\index.js", "x");
    MUST(DO(L"main", L"worktree", L"lock", inBed(L"m locked")));
    writeText(L"m swap\\node_modules\\a\\index.js", "x");
    writeText(L"m open\\node_modules\\a\\index.js", "x");
    writeText(L"m deep\\node_modules\\a\\index.js", "x");
    writeText(L"m deep\\a.txt", "my work\n");
    writeText(L"m deep\\.env", "TOKEN=hunter2\n");
    junction(L"m deep\\node_modules\\way", L"outside");
    Digest kept = digestOf(L"outside");
    scanBed();
    groveAge = 3 * 1440;
    lookAll();
    Tree *t = judgedAs(L"m clean", T_LOOK, WAY_FORCE, F_IGNORED);
    MUST(changeOf_(t, C_IGNORED, L"scratch\\cache") && !hasPart(t, L"scratch\\cache", R_SAID));
    t = judgedAs(L"m mixed", T_LOOK, WAY_FORCE, F_IGNORED); // Which folder is full of them, and the one script by its name.
    const Edit *e = (const Edit *)changeOf_(t, C_IGNORED, L"scratch\\cache");
    MUST(e && e->files == 31 && t->ignored == 35 && changeOf_(t, C_IGNORED, L"scratch\\layout\\run.mjs") && changeOf_(t, C_IGNORED, L"scratch\\cache\\.env"));

    // What is no plain folder of a worktree makes no rule, and leaves no file.
    const WCHAR *repo = grove.repo[0].folder;
    static const char *no[] = {"", "..\\x", "a\\..\\b", "C:\\x", "\\x", "x\\", ".git", "a\\.git\\b", "a|b", "a/b", "a*", "."};
    for (int i = 0; i < len(no); i++)
        MUST(!changeSaid(repo, no[i], 1));
    MUST(!PathFileExistsW(marksFile()));
    MUST(changeSaid(repo, "Scratch\\Cache", 1) && changeSaid(repo, "scratch\\cache", 1) && vows.n == 1);
    MUST(saidAgain(repo, "scratch\\cache\\a", 15) && !saidAgain(repo, "scratch\\cached", 14) && !saidAgain(repo, "scratch", 7) && !saidAgain(L"C:\\other\\.git", "scratch\\cache", 13));
    lookRepo();
    t = judgedAs(L"m clean", T_SAFE, WAY_REMOVE, 0);
    MUST(t->parts == 1 && hasPart(t, L"scratch\\cache", R_SAID)); // Its node_modules is inside and not listed twice.
    t = judgedAs(L"m mixed", T_LOOK, WAY_FORCE, F_IGNORED);
    MUST(t->ignored == 5 && !t->parts && changeOf_(t, C_IGNORED, L"scratch\\cache\\.env") && changeOf_(t, C_IGNORED, L"scratch\\cache\\deep\\server.key"));
    MUST(changeOf_(t, C_IGNORED, L"scratch\\cache\\app.sqlite") && changeOf_(t, C_IGNORED, L"scratch\\cache\\report.docx") && changeOf_(t, C_IGNORED, L"scratch\\layout\\run.mjs"));
    MUST(!treeAt(L"m link")->parts && !treeAt(L"m far")->parts && treeAt(L"m dep")->parts == 1 && hasPart(treeAt(L"m dep"), L"dist", R_WEB));

    // One question for all of them.
    askFor(AX_SLIM, all, len(all));
    MUST(fell.many && slimCount(X_WAITS, 1) == 5 && slimCount(X_SKIPPED, 1) == 5 && mayGo());
    MUST(cutOf(L"m clean", L"cache") >= 0 && cutOf(L"m dep", L"dist") >= 0 && cutOf(L"m dep", L"node_modules") < 0 && cutOf(L"m deep", L"node_modules") >= 0);
    cutEnded(cutOf(L"m locked", NULL), X_SKIPPED, L"Locked");
    cutEnded(cutOf(L"m mixed", NULL), X_SKIPPED, L"can be made again");
    cutEnded(cutOf(L"m link", NULL), X_SKIPPED, L"can be made again");
    // After the question a link takes the place of one folder, and a program opens a file in another.
    MUST(MoveFileW(inBed(L"m swap\\node_modules"), inBed(L"m swap\\mine")));
    junction(L"m swap\\node_modules", L"outside");
    HANDLE open_ = CreateFileW(inBed(L"m open\\node_modules\\a\\index.js"), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    MUST(open_ != INVALID_HANDLE_VALUE);
    runFell(NULL);
    CloseHandle(open_);
    cutEnded(cutOf(L"m clean", L"cache"), X_DONE, L"");
    cutEnded(cutOf(L"m dep", L"dist"), X_DONE, L"");
    cutEnded(cutOf(L"m deep", L"node_modules"), X_DONE, L"");
    cutEnded(cutOf(L"m swap", L"node_modules"), X_SKIPPED, L"");
    cutEnded(cutOf(L"m open", L"node_modules"), X_SKIPPED, L"In use");
    cutEnded(cutOf(L"m locked", NULL), X_SKIPPED, L"Locked");
    endFell();
    MUST(!there(L"m clean\\scratch\\cache") && !there(L"m dep\\dist") && !there(L"m deep\\node_modules"));
    MUST(there(L"m dep\\node_modules") && there(L"m swap\\node_modules") && there(L"m swap\\mine\\a\\index.js") && there(L"m open\\node_modules\\a\\index.js") && there(L"m locked\\node_modules\\a\\index.js"));
    MUST(there(L"m mixed\\scratch\\cache\\.env") && there(L"m mixed\\scratch\\cache\\a1\\c2.php") && there(L"m deep\\.env") && there(L"m link\\scratch\\cache") && there(L"m far\\scratch"));
    Digest now_ = digestOf(L"outside");
    MUST(now_.sum == kept.sum && now_.count == kept.count); // Nothing behind a link has changed.

    // Used lately: together with others it stays, and one alone is the user's own choice.
    writeText(L"m clean\\node_modules\\a\\index.js", "x");
    groveAge = 0;
    lookAll();
    askFor(AX_SLIM, all, 1);
    MUST(!mayGo() && fell.n == 1);
    cutEnded(0, X_SKIPPED, L"Used");
    MUST(!prepareFell(AX_SLIM, treeAt(L"m clean")) && fell.n == 1 && mayGo());
    endFell();
    groveAge = 3 * 1440;
    lookAll();

    // Without the rule everything counts again. A file that makes no sense gives no rules and is not written over.
    fillCache(L"m clean");
    MUST(changeSaid(repo = grove.repo[0].folder, "scratch\\cache", 0) && !vows.n);
    lookRepo();
    judgedAs(L"m clean", T_LOOK, WAY_FORCE, F_IGNORED);
    static const char *odd[] = {"", "luma-folders=2\r\n", "luma-folders=1\r\nC:\\x\\.git|a\r\nC:\\x\\.git|..\\b\r\n", "luma-folders=1\r\nnonsense\r\n"};
    for (int i = 0; i < len(odd); i++) {
        writeAll(marksFile(), (const BYTE *)odd[i], (DWORD)strlen(odd[i]));
        readSaid();
        MUST(vows.bad && !vows.n && !changeSaid(repo, "scratch", 1));
        char s[200] = {0};
        FILE *f = _wfopen(marksFile(), L"rb");
        MUST(f != NULL);
        fread(s, 1, sizeof s - 1, f);
        fclose(f);
        MUST(!strcmp(s, odd[i]));
    }
    MUST(DeleteFileW(marksFile()));
    readSaid();
    MUST(!vows.bad);
    MUST(DO(L"main", L"worktree", L"unlock", inBed(L"m locked")));
    groveAge = aged;
    puts("OK marks: a marked folder counts no more, private files in it do, links are not followed, many at once");
}
// A program that differs from one worktree to the next, or whose name Windows cannot spell. Each time plain Git runs it.
static void touchOld(const WCHAR *tail) { // The same text with another date, so Git has to compare it through the filter.
    static int minutes;
    HANDLE f = CreateFileW(inBed(tail), FILE_WRITE_ATTRIBUTES, 7, NULL, OPEN_EXISTING, 0, NULL);
    ULARGE_INTEGER t = {.QuadPart = 133000000000000000ull + 600000000ull * ++minutes};
    FILETIME ft = {t.LowPart, t.HighPart};
    MUST(f != INVALID_HANDLE_VALUE && SetFileTime(f, NULL, NULL, &ft));
    CloseHandle(f);
}
static void ranOnce(const WCHAR *tree_, const WCHAR *file) { // The control.
    touchOld(file);
    DeleteFileW(inBed(L"ran"));
    DO(tree_, L"--no-optional-locks", L"status");
    MUST(there(L"ran") && DeleteFileW(inBed(L"ran")));
}
static void checkSneaky(const char *script) {
    char text_[2400];
    WCHAR late[900];
    wcscpy(late, inBed(L"late.cfg"));
    for (WCHAR *p = late; *p; p++)
        if (*p == '\\')
            *p = '/';
    sprout(L"main", L"evil2", L"evil2");
    writeText(L"evil2\\.gitattributes", "*.txt filter=late\n");
    MUST(DO(L"evil2", L"add", L".") && DO(L"evil2", L"commit", L"-q", L"-m", L"Attributes") && DO(L"evil2", L"push", L"-q", L"origin", L"evil2"));
    sprintf(text_, "[filter \"late\"]\n\tclean = \"sh '%s'\"\n", script);
    writeText(L"late.cfg", text_);
    MUST(DO(L"main", L"config", L"includeIf.gitdir:**/worktrees/evil2.path", late));
    ranOnce(L"evil2", L"evil2\\a.txt");
    scanBed();
    lookAll();
    judgedAs(L"evil2", T_SAFE, WAY_REMOVE, 0);
    MUST(!there(L"ran"));
    writeText(L"evil2\\b.txt", "changed\n"); // The preview compares it.
    lookAll();
    Tree *t = judgedAs(L"evil2", T_LOOK, WAY_FORCE, F_CHANGED);
    const Edit *e = (const Edit *)changeOf_(t, C_TRACKED, L"b.txt");
    Peek *p = e ? peekFile(t, e) : NULL;
    MUST(p != NULL);
    readFile_(p);
    MUST(p->lines && !there(L"ran"));
    freePeek(p);
    MUST(DO(L"evil2", L"checkout", L"-q", L"--", L"b.txt"));
    ranOnce(L"evil2", L"evil2\\a.txt");
    // A name that is no UTF-8 cannot be switched off, so Git must not touch that worktree at all.
    writeText(L"evil2\\.gitattributes", "*.txt filter=b\xe9" "d\n");
    MUST(DO(L"evil2", L"commit", L"-q", L"-a", L"-m", L"Bytes") && DO(L"evil2", L"push", L"-q", L"origin", L"evil2"));
    char odd[2400];
    sprintf(odd, "[filter \"b\xe9" "d\"]\n\tclean = \"sh '%s'\"\n", script);
    writeText(L"late.cfg", odd);
    ranOnce(L"evil2", L"evil2\\a.txt");
    lookAll();
    t = treeAt(L"evil2");
    MUST(t && groupOfTree(t) == T_LOOK && !wayOf(t) && (t->facts & F_BROKE) && !there(L"ran"));
    // The settings of the worktree turn bad between the question and the removal.
    writeText(L"late.cfg", text_);
    writeText(L"evil2\\.gitattributes", "*.txt filter=late\n");
    MUST(DO(L"evil2", L"commit", L"-q", L"-a", L"-m", L"Again") && DO(L"evil2", L"push", L"-q", L"origin", L"evil2"));
    ranOnce(L"evil2", L"evil2\\a.txt");
    lookAll();
    judgedAs(L"evil2", T_SAFE, WAY_REMOVE, 0);
    ASK(AX_REMOVE, L"evil2");
    writeText(L"late.cfg", odd);
    runFell(NULL);
    MUST(fell.cut[0].state != X_DONE && there(L"evil2\\a.txt") && !there(L"ran"));
    endFell();
    // And the normal removal, for which Git looks into the worktree by itself.
    writeText(L"late.cfg", text_);
    lookAll();
    ASK(AX_REMOVE, L"evil2");
    runFell(NULL);
    cutEnded(0, X_DONE, L"");
    endFell();
    MUST(!there(L"ran") && !there(L"evil2") && hasBranch(L"main", L"evil2"));
    puts("OK hostile settings of one worktree, and names that are no text: nothing ran");
}
static void checkHostile(void) { // Each of these would leave a file behind if it ever ran.
    WCHAR mark_[900];
    char u[900], text_[1200];
    wcscpy(mark_, inBed(L"ran"));
    for (WCHAR *p = mark_; *p; p++)
        if (*p == '\\')
            *p = '/';
    WideCharToMultiByte(CP_UTF8, 0, mark_, -1, u, sizeof u, NULL, NULL);
    sprintf(text_, "#!/bin/sh\necho x >> '%s'\ncat\n", u);
    writeText(L"evil.sh", text_);
    WCHAR run_[1000], hooks[900];
    wcscpy(run_, inBed(L"evil.sh"));
    for (WCHAR *p = run_; *p; p++)
        if (*p == '\\')
            *p = '/';
    WCHAR quoted[1000];
    swprintf(quoted, len(quoted), L"sh '%ls'", run_);
    sprout(L"main", L"evil", L"evil");
    wcscpy(hooks, inBed(L"hooks"));
    writeText(L"hooks\\post-index-change", text_);
    writeText(L"hooks\\reference-transaction", text_);
    writeText(L"evil\\.gitattributes", "*.txt filter=bad diff=bad\n");
    MUST(DO(L"evil", L"add", L".") && DO(L"evil", L"commit", L"-q", L"-m", L"Attributes") && DO(L"evil", L"push", L"-q", L"origin", L"evil"));
    static const WCHAR *names[] = {L"core.fsmonitor", L"filter.bad.clean", L"filter.bad.smudge", L"filter.bad.process", L"diff.external", L"diff.bad.textconv", L"diff.bad.command",
                                   L"core.pager", L"gpg.program", L"core.sshCommand", L"credential.helper"};
    WCHAR plain[900];
    wcscpy(plain, inBed(L"plain.cfg"));
    MUST(CopyFileW(inBed(L"main\\.git\\config"), plain, 0));
    for (int i = 0; i < len(names); i++)
        MUST(DO(L"main", L"config", names[i], quoted));
    MUST(DO(L"main", L"config", L"filter.bad.required", L"true") && DO(L"main", L"config", L"core.hooksPath", hooks) && DO(L"main", L"config", L"log.showSignature", L"true"));
    writeText(L"evil\\a.txt", "changed\n");
    DO(L"evil", L"status"); // The control: plain Git runs them.
    MUST(there(L"ran") && DeleteFileW(inBed(L"ran")));
    scanBed();
    lookAll();
    judgedAs(L"evil", T_LOOK, WAY_FORCE, F_CHANGED);
    MUST(!there(L"ran"));
    ASK(AX_FORCE, L"evil");
    runFell(NULL);
    cutEnded(0, X_DONE, L"");
    endFell();
    MUST(!there(L"ran") && !there(L"evil"));
    puts("OK hostile settings: no hook, monitor, filter, diff program or pager ran");
    char script[900];
    WideCharToMultiByte(CP_UTF8, 0, run_, -1, script, sizeof script, NULL, NULL);
    MUST(CopyFileW(plain, inBed(L"main\\.git\\config"), 0)); // From here on only the new trick is at work.
    checkSneaky(script);
}
static void checkOdds(void) {
    // Git takes the folders for somebody else's. Plain Git refuses, and Luma still reads them without changing a setting.
    gitExtra = L"GIT_TEST_ASSUME_DIFFERENT_OWNER=1";
    SetEnvironmentVariableW(L"GIT_TEST_ASSUME_DIFFERENT_OWNER", L"1");
    SetEnvironmentVariableW(L"GIT_CONFIG_NOSYSTEM", L"1"); // The settings of this PC may trust every folder.
    SetEnvironmentVariableW(L"GIT_CONFIG_GLOBAL", L"NUL");
    MUST(!DO(L"loose", L"status"));
    SetEnvironmentVariableW(L"GIT_CONFIG_NOSYSTEM", NULL);
    SetEnvironmentVariableW(L"GIT_CONFIG_GLOBAL", NULL);
    MUST(SetEnvironmentVariableW(L"GIT_TEST_ASSUME_DIFFERENT_OWNER", NULL));
    lookAll();
    judgedAs(L"loose", T_SAFE, WAY_REMOVE, 0);
    gitExtra = NULL;
    // A program that works in it.
    WCHAR cmd[] = L"cmd.exe /c pause";
    STARTUPINFOW s = {.cb = sizeof s};
    PROCESS_INFORMATION p;
    MUST(CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW | CREATE_NEW_CONSOLE & 0, NULL, inBed(L"loose"), &s, &p));
    Sleep(300);
    lookAll();
    Tree *t = judgedAs(L"loose", T_BUSY, WAY_OWN, F_OPEN);
    MUST(!_wcsicmp(t->by, L"cmd"));
    ASK(AX_FORCE, L"loose");
    fell.cut[0].chosen = 1; // Even then: Luma closes no program.
    runFell(NULL);
    cutEnded(0, X_SKIPPED, L"In use");
    endFell();
    MUST(there(L"loose\\a.txt"));
    TerminateProcess(p.hProcess, 0);
    WaitForSingleObject(p.hProcess, 5000);
    CloseHandle(p.hProcess);
    CloseHandle(p.hThread);
    // Stopping, and no Git at all.
    MUST(startGrove());
    dropGrove();
    WCHAR held[1000];
    wcscpy(held, gitPath);
    *gitPath = 0;
    MUST(startGrove() && WaitForSingleObject(grove.thread, 20000) == WAIT_OBJECT_0 && grove.noGit && !grove.n);
    wcscpy(gitPath, held);
    dropGrove();
    puts("OK other owner, a program inside, stop, no Git");
}
static Peek *peekAt(const WCHAR *tree_, int kind, const WCHAR *name) { // Reads at once, without the window.
    const Tree *t = treeAt(tree_);
    const Edit *e = (const Edit *)changeOf_(t, kind, name);
    if (!e)
        line(L"%ls: no %ls", tree_, name);
    MUST(e != NULL);
    Peek *p = peekFile(t, e);
    MUST(p != NULL);
    readFile_(p);
    return p;
}
static int saysLine(const Peek *p, char kind, const WCHAR *s) {
    for (U i = 0; i < p->lines; i++)
        if (p->line[i].kind == kind && !wcscmp(p->text + p->line[i].text, s))
            return 1;
    return 0;
}
static int leaks(const Peek *p, const WCHAR *s) { // Is this text anywhere in what the window could draw?
    for (U i = 0; i < p->lines; i++)
        if (StrStrIW(p->text + p->line[i].text, s))
            return 1;
    return StrStrIW(p->blank, s) || StrStrIW(p->note, s);
}
static void checkPeek(void) {
    Peek *p;
    writeText(L"main\\win.txt", "one\r\ntwo\r\n");
    writeText(L"main\\config\\prod.env", "PASSWORD=old\n");
    writeText(L"main\\pic.bin", "a");
    writeAll(inBed(L"main\\pic.bin"), (const BYTE *)"a\0b\0", 4);
    MUST(DO(L"main", L"add", L"-A") && DO(L"main", L"commit", L"-q", L"-m", L"More") && DO(L"main", L"push", L"-q", L"origin", L"main"));
    sprout(L"main", L"look", L"look");
    writeText(L"look\\a.txt", "one\nTWO\nthree\nfour");
    writeText(L"look\\win.txt", "one\ntwo\n");
    writeText(L"look\\config\\prod.env", "PASSWORD=hunter2\n");
    writeAll(inBed(L"look\\pic.bin"), (const BYTE *)"a\0c\0dd", 6);
    MUST(DeleteFileW(inBed(L"look\\b.txt")) && DO(L"look", L"mv", L"c.txt", L"sub dir/ren\x00e4med \x6587.txt") == 0); // The folder is missing.
    putFolder(L"look\\sub dir");
    MUST(DO(L"look", L"mv", L"c.txt", L"sub dir/ren\x00e4med \x6587.txt"));
    writeText(L"look\\new.txt", "first\r\nsecond\twith tab\r\n");
    writeText(L"look\\empty.txt", "");
    writeText(L"look\\western.txt", "caf\xe9\n");
    writeText(L"look\\trick.txt", "safe\xe2\x80\xae" "live\x07\n");
    writeAll(inBed(L"look\\wide.txt"), (const BYTE *)"\xff\xfeh\0i\0\n\0", 8);
    writeAll(inBed(L"look\\blob.dat"), (const BYTE *)"\1\0\2\0", 4);
    writeText(L"look\\.env", "TOKEN=hunter2\n");
    writeText(L"look\\id_rsa", "-----BEGIN hunter2\n");
    writeText(L"look\\scratch\\notes.txt", "my notes\n");
    char *big = malloc(5000001);
    for (int i = 0; i < 5000000; i++)
        big[i] = i % 50 == 49 ? '\n' : 'a' + i % 26;
    big[5000000] = 0;
    writeText(L"look\\big.txt", big);
    memset(big, 'z', 100000);
    big[100000] = 0;
    writeText(L"look\\long.txt", big);
    free(big);
    putFolder(L"outside");
    writeText(L"outside\\secret.txt", "outside hunter2\n");
    WCHAR s[2400];
    swprintf(s, len(s), L"cmd /c mklink \"%ls\" \"%ls\" >nul 2>nul", inBed(L"look\\pointer.txt"), inBed(L"outside\\secret.txt"));
    int symbolic = !_wsystem(s);
    scanBed();
    lookAll();
    p = peekAt(L"look", C_TRACKED, L"a.txt");
    MUST(saysLine(p, ' ', L"one") && saysLine(p, '-', L"two") && saysLine(p, '+', L"TWO") && saysLine(p, '+', L"four") && saysLine(p, '!', L"No line end at the end of the file") && p->added == 2 && p->dropped == 1);
    MUST(p->line[0].kind == '@' && p->line[1].old_ == 1 && p->line[1].new_ == 1);
    freePeek(p);
    p = peekAt(L"look", C_TRACKED, L"win.txt");
    MUST(p->added == 2 && p->dropped == 2 && wcsstr(p->note, L"from CRLF to LF"));
    freePeek(p);
    p = peekAt(L"look", C_TRACKED, L"b.txt");
    MUST(saysLine(p, '-', L"bee") && !p->added);
    freePeek(p);
    p = peekAt(L"look", C_TRACKED, L"sub dir\\ren\x00e4med \x6587.txt");
    MUST(!p->lines && *p->blank); // A new name only.
    freePeek(p);
    p = peekAt(L"look", C_TRACKED, L"pic.bin");
    MUST(!p->lines && wcsstr(p->blank, L"not a text file"));
    freePeek(p);
    p = peekAt(L"look", C_TRACKED, L"config\\prod.env");
    MUST(!p->lines && wcsstr(p->blank, L"passwords or keys") && wcsstr(p->blank, L"17 B") && !leaks(p, L"hunter2") && !leaks(p, L"PASSWORD="));
    freePeek(p);
    static const WCHAR *closed[] = {L"id_rsa"};
    p = peekAt(L"look", C_UNTRACKED, closed[0]);
    MUST(!p->lines && !leaks(p, L"hunter2") && wcsstr(p->blank, L"passwords or keys"));
    freePeek(p);
    p = peekAt(L"look", C_IGNORED, L".env");
    MUST(!p->lines && !leaks(p, L"hunter2") && !leaks(p, L"TOKEN=") && wcsstr(p->blank, L"14 B"));
    freePeek(p);
    p = peekAt(L"look", C_UNTRACKED, L"new.txt");
    MUST(p->lines == 2 && saysLine(p, '+', L"first") && saysLine(p, '+', L"second  with tab") && wcsstr(p->note, L"CRLF"));
    freePeek(p);
    p = peekAt(L"look", C_UNTRACKED, L"empty.txt");
    MUST(!p->lines && wcsstr(p->blank, L"empty"));
    freePeek(p);
    p = peekAt(L"look", C_UNTRACKED, L"western.txt");
    MUST(saysLine(p, '+', L"caf\x00e9") && wcsstr(p->note, L"Not UTF-8"));
    freePeek(p);
    p = peekAt(L"look", C_UNTRACKED, L"trick.txt");
    MUST(saysLine(p, '+', L"safe[U+202E]live[U+0007]"));
    freePeek(p);
    p = peekAt(L"look", C_UNTRACKED, L"wide.txt");
    MUST(saysLine(p, '+', L"hi") && wcsstr(p->note, L"UTF-16"));
    freePeek(p);
    p = peekAt(L"look", C_UNTRACKED, L"blob.dat");
    MUST(!p->lines && wcsstr(p->blank, L"not a text file"));
    freePeek(p);
    p = peekAt(L"look", C_IGNORED, L"scratch\\notes.txt");
    MUST(saysLine(p, '+', L"my notes"));
    freePeek(p);
    double t = now();
    p = peekAt(L"look", C_UNTRACKED, L"big.txt");
    MUST(p->lines == PEEK_LINES && wcsstr(p->note, L"Only the beginning") && now() - t < 2000);
    freePeek(p);
    p = peekAt(L"look", C_UNTRACKED, L"long.txt");
    MUST(p->lines == 1 && wcsstr(p->text + p->line[0].text, L"99,000") == NULL && wcsstr(p->text + p->line[0].text, L"99000 more"));
    freePeek(p);
    if (symbolic) {
        p = peekAt(L"look", C_UNTRACKED, L"pointer.txt");
        MUST(!p->lines && wcsstr(p->blank, L"link") && !leaks(p, L"hunter2"));
        freePeek(p);
    }
    // A folder is swapped for a junction between the list and the click.
    MUST(DeleteFileW(inBed(L"look\\scratch\\notes.txt")) && RemoveDirectoryW(inBed(L"look\\scratch")));
    writeText(L"outside\\notes.txt", "outside hunter2\n");
    junction(L"look\\scratch", L"outside");
    p = peekAt(L"look", C_IGNORED, L"scratch\\notes.txt");
    MUST(!p->lines && wcsstr(p->blank, L"link") && !leaks(p, L"hunter2"));
    freePeek(p);
    puts("OK preview of files: states, line ends, encodings, binary, large, links, and never what a key file holds");

    // Commits: one on a branch only, then one that exists nowhere else.
    sprout(L"main", L"work", L"work");
    writeText(L"work\\a.txt", "one\nchanged\n");
    writeText(L"work\\.env.local", "TOKEN=hunter2\n");
    MUST(DO(L"work", L"mv", L"b.txt", L"bb.txt") && DO(L"work", L"add", L"-f", L"-A") && DO(L"work", L"commit", L"-q", L"-m", L"Work \x6587 one"));
    sprout(L"main", NULL, L"alone");
    MUST(DO(L"alone", L"reset", L"-q", L"--hard", L"work"));
    writeText(L"alone\\late.txt", "late\n");
    MUST(DO(L"alone", L"add", L"late.txt") && DO(L"alone", L"commit", L"-q", L"-m", L"Alone"));
    sprout(L"main", L"clash", L"clash");
    writeText(L"clash\\a.txt", "one\nclash\n");
    MUST(DO(L"clash", L"commit", L"-q", L"-a", L"-m", L"Clash") && !DO(L"clash", L"merge", L"-q", L"work"));
    scanBed();
    lookAll();
    p = peekCommits(treeAt(L"work"));
    readCommits(p);
    MUST(p->commits_ == 1 && !wcscmp(p->commit[0].subject, L"Work \x6587 one") && p->commit[0].files == 3 && !p->commit[0].lost && p->commit[0].date + 5 > clockNow());
    U seen = 0;
    for (U i = 0; i < p->touches; i++) {
        const Touch *f = p->touch + i;
        const WCHAR *name = p->text + f->path;
        Peek *q = peekTouch(treeAt(L"work"), p, p->commit, f);
        readFile_(q);
        if (!wcscmp(name, L"a.txt"))
            seen |= (f->state == 'M' && saysLine(q, '+', L"changed") && saysLine(q, '-', L"two")) << 0;
        else if (!wcscmp(name, L"bb.txt"))
            seen |= (f->state == 'R' && !wcscmp(p->text + f->from - 1, L"b.txt")) << 1;
        else if (!wcscmp(name, L".env.local"))
            seen |= (f->state == 'A' && f->secret && !q->lines && !leaks(q, L"hunter2")) << 2;
        freePeek(q);
    }
    MUST(seen == 7);
    freePeek(p);
    p = peekCommits(treeAt(L"alone"));
    readCommits(p);
    MUST(p->commits_ == 2 && p->commit[0].lost && !p->commit[1].lost && !wcscmp(p->commit[0].subject, L"Alone"));
    freePeek(p);
    p = peekAt(L"clash", C_TRACKED, L"a.txt");
    MUST(p->lines && (saysLine(p, '+', L"=======") || saysLine(p, ' ', L"=======")));
    freePeek(p);
    puts("OK preview of commits: files, renames, diffs, conflicts, and which ones exist nowhere else");
}
// The same folder, scanned through a link and through its short name. Git answers with the real names.
static void checkSpelling(void) {
    U trees = 0, repos = 0;
    WCHAR way[900], root[900];
    wcscpy(root, inBed(L""));
    swprintf(way, len(way), L"%ls\\way", bed);
    WCHAR make_[2000];
    swprintf(make_, len(make_), L"cmd /c mklink /J \"%ls\" \"%ls\" >nul", way, bed);
    MUST(!_wsystem(make_));
    wcscat(way, L"\\tree"); // The link lies above, for Luma does not scan a folder that is one itself.
    for (int pass = 0; pass < 3; pass++) {
        clearIndex();
        reset(&db);
        InterlockedExchange(&stop, 0);
        if (pass == 2 && (!GetShortPathNameW(root, way, len(way)) || !_wcsicmp(way, root))) {
            puts("(this drive has no short names)");
            break;
        }
        wcscpy(db.root, pass ? way : root);
        scan(&db);
        db.key = identify(db.root);
        forgetTree();
        MUST(!db.stopped && !db.errors && indexSpans(&db));
        lookAll();
        if (!pass)
            trees = grove.n, repos = grove.repos;
        MUST(trees && repos && grove.n == trees && grove.repos == repos);
        MUST(idOfPath(inBed(L"loose\\a.txt")) != ALL && idOfPath(inBed(L"loose\\none")) == ALL);
    }
    swprintf(way, len(way), L"%ls\\way", bed);
    MUST(RemoveDirectoryW(way));
    scanBed();
    puts("OK a scan through a link or a short name finds everything once");
}
static int treesTest(const WCHAR *folder, const WCHAR *part) { // part: 1, 2, 3 or nothing for all. They can run side by side.
    DWORD n = GetFullPathNameW(folder, len(bed), bed, NULL);
    if (n && n < len(bed)) // The temp folder can have a short name, and Git never answers with one.
        n = GetLongPathNameW(bed, bed, len(bed));
    if (!n || n > 300 || !PathIsDirectoryW(bed) || !PathIsDirectoryEmptyW(bed)) {
        puts("Give an existing, empty folder.");
        return 71;
    }
    if (!findGit()) {
        puts("SKIPPED: Git is not installed.");
        return 0;
    }
    setvbuf(stdout, NULL, _IONBF, 0);
    swprintf(dataHome, len(dataHome), L"%ls\\data", bed);
    neverKeep = 1;
    plantRepo();
    if (!*part || *part == '3')
        checkPeek();
    if (!*part || *part == '1') {
        checkGroups();
        checkFelling();
        checkMain();
        checkTidy();
    }
    if (!*part || *part == '2') {
        if (*part == '2') {
            groveAge = 3 * 1440;
            putFolder(L"outside");
            putFile(L"outside\\keep.txt", 100);
            putFolder(L"outside\\deep");
            putFile(L"outside\\deep\\too.txt", 100);
            sprout(L"main", NULL, L"loose");
        }
        checkSpelling();
        checkSlim();
        checkMarks();
        checkOdds();
        checkHostile();
    }
    puts("OK all worktree checks");
    return 0;
}

// The page in a real, hidden window. Everything lies in the folder given.
static void pageTestStart(const WCHAR *folder) {
    DWORD n = GetFullPathNameW(folder, len(bed), bed, NULL);
    if (n && n < len(bed)) // The temp folder can have a short name, and Git never answers with one.
        n = GetLongPathNameW(bed, bed, len(bed));
    MUST(n && n < 300 && PathIsDirectoryW(bed) && PathIsDirectoryEmptyW(bed));
    if (!findGit()) {
        puts("SKIPPED: Git is not installed.");
        ExitProcess(0);
    }
    swprintf(dataHome, len(dataHome), L"%ls\\data", bed);
    groveAge = 3 * 1440;
    plantRepo();
    for (int i = 0; i < 14; i++) {
        WCHAR name[40];
        swprintf(name, len(name), L"safe-%02d", i);
        sprout(L"main", name, name);
    }
    writeText(L"safe-00\\node_modules\\a\\index.js", "x");
    sprout(L"main", L"dirty", L"dirty");
    writeText(L"dirty\\a.txt", "one\nTWO\nthree\n");
    writeText(L"dirty\\.env", "TOKEN=hunter2\n");
    sprout(L"main", L"ahead", L"ahead");
    writeText(L"ahead\\a.txt", "ahead\n");
    MUST(DO(L"ahead", L"commit", L"-q", L"-a", L"-m", L"Only here"));
    sprout(L"main", L"locked", L"locked");
    MUST(DO(L"main", L"worktree", L"lock", inBed(L"locked")));
    sprout(L"main", L"gone", L"gone");
    MUST(DO(L"main", L"clone", L"-q", inBed(L"origin.git"), inBed(L"side"))); // A second project.
    sprout(L"side", L"side-safe", L"side-safe");
    sprout(L"side", L"side-new", L"side-new");
    writeText(L"side-new\\new.txt", "new\n");
    WCHAR s[1200];
    swprintf(s, len(s), L"cmd /c rmdir /s /q \"%ls\"", inBed(L"gone"));
    MUST(!_wsystem(s));
}
static void pageLooks(void) { // The threads end here, so that nothing has to wait for messages.
    MUST(grove.thread && WaitForSingleObject(grove.thread, 60000) == WAIT_OBJECT_0);
    onlyOurs();
    groveStep(1);
    while (peeks.runs) {
        MSG m;
        MUST(GetMessageW(&m, app, PEEK_STEP, PEEK_STEP) > 0);
        peeked((Peek *)m.lParam);
    }
    drawNow();
}
static void pageSizes(void) {
    int widths[] = {1440, 1061, 1059, 820, 1900}, scales[] = {96, 192}, saved = dpi;
    for (int s = 0; s < len(scales); s++) {
        dpi = scales[s];
        applyScale();
        for (int k = 0; k < len(widths); k++) {
            SetWindowPos(app, NULL, 0, 0, D(widths[k]), D(k & 1 ? 540 : 860), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
            layout();
            drawNow();
            checkZones();
        }
    }
    dpi = saved;
    applyScale();
    SetWindowPos(app, NULL, 0, 0, D(1440), D(900), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    layout();
    drawNow();
}
static void pageRuns(void) {
    fell.phase = S_RUNS;
    fellItems();
    drawNow();
    runFell(NULL);
    fellDone();
    drawNow();
    checkZones();
}
static U rowOfTree(const WCHAR *tail) {
    Tree *t = treeAt(tail);
    if (!t)
        line(L"No worktree %ls", tail);
    MUST(t != NULL);
    listGlade();
    for (U i = 0; i < glade.rows; i++)
        if (!glade.row[i].head && grove.tree + glade.row[i].tree == t)
            return i;
    MUST(0);
    return 0;
}
// Takes hold of a scroll bar with the mouse, drags it to the end and back, and clicks beside its thumb.
static void dragBar(U n, const float *where) {
    U key = KEY(K_SCROLL, n);
    int popup = pop.kind;
    float early = *where;
    MUST(findZone(key) && slides[n].most > 0 && wide(slides[n].track) >= F(16));
    for (float x = F(1); x < F(16); x += F(7)) { // Its whole width takes the pointer.
        Slide s = slides[n];
        POINT p = {(int)(s.track.l + x), (int)((s.thumb.t + s.thumb.b) / 2)};
        mouseMove(p, 0);
        MUST(hot == key);
        mouseDown(p, 0, 0);
        MUST(pressed == key && pop.kind == popup && fabsf(*where - early) < 1); // Taking hold alone moves nothing.
        p.x = 1; // Off the bar sideways it keeps its hold.
        p.y = (int)s.track.b + 500;
        mouseMove(p, MK_LBUTTON);
        drawNow();
        MUST(*where > early && fabs(slides[n].thumb.b - slides[n].track.b) < 1.5);
        p.y = (int)s.track.t - 500;
        mouseMove(p, MK_LBUTTON);
        drawNow();
        MUST(*where == 0 && pop.kind == popup);
        mouseUp(p);
        MUST(!pressed && pop.kind == popup);
        early = 0;
    }
    POINT end = {(int)slides[n].track.r - 2, (int)slides[n].track.b - 2};
    mouseDown(end, 0, 0);
    mouseUp(end);
    drawNow();
    MUST(*where > 0 && pop.kind == popup);
    setHot(0);
}
static U headOf(const WCHAR *tail) { // The row of the group that this worktree is in.
    U i = rowOfTree(tail);
    while (!glade.row[i].head)
        i--;
    return i;
}
static void pageRanges(void) { // Shift, the tick of Check first, and the menu that selects.
    static const int what[] = {CMD_TREES_SAFE, CMD_TREES_LOOKS, CMD_TREES_LEAN};
    U first = rowOfTree(L"safe-00"), last = 0, look = 0, looks = 0;
    for (U i = 0; i < glade.rows; i++) {
        const GladeRow *r = glade.row + i;
        if (r->head)
            continue;
        first = groupOfTree(grove.tree + r->tree) == T_SAFE ? min(first, i) : first;
        last = groupOfTree(grove.tree + r->tree) == T_SAFE ? max(last, i) : last;
        if (groupOfTree(grove.tree + r->tree) == T_LOOK)
            look = look ? look : i, looks += wayOf(grove.tree + r->tree) != WAY_NEVER;
    }
    MUST(last > first + 5 && look == last + 2 && looks > 1);
    run(CMD_TREES_CLEAR, 0);
    SetFocus(app);
    focusKey = KEY(K_LIST, 6);
    pickGlade(first + 1);
    pressKey(VK_DOWN, SHIFT, 0);
    pressKey(VK_DOWN, SHIFT, 0);
    MUST(glade.ticks == 3 && glade.at == first + 3 && grove.tree[glade.row[first + 1].tree].ticked);
    pressKey(VK_UP, SHIFT, 0); // Shorter again, then past its start to the other side.
    MUST(glade.ticks == 2 && !grove.tree[glade.row[first + 3].tree].ticked);
    pressKey(VK_UP, SHIFT, 0);
    pressKey(VK_UP, SHIFT, 0);
    MUST(glade.ticks == 2 && grove.tree[glade.row[first].tree].ticked && !grove.tree[glade.row[first + 2].tree].ticked);
    run(CMD_TREES_CLEAR, 0);
    glade.scroll = 0;
    drawNow();
    for (int i = 0; i < 2; i++) { // The tick box, then the row. The first click without Shift, the next with it.
        Box a = boxOf(KEY(i ? K_TREE : K_PICK, first)), b = boxOf(KEY(i ? K_TREE : K_PICK, first + 2));
        mouseDown((POINT){(int)(a.l + a.r) / 2, (int)(a.t + a.b) / 2}, 0, 0);
        mouseUp((POINT){0, 0});
        mouseDown((POINT){(int)(b.l + b.r) / 2, (int)(b.t + b.b) / 2}, SHIFT, 0);
        mouseUp((POINT){0, 0});
        MUST(glade.ticks == 3 && glade.at == first + 2);
        if (i)
            break;
        tickTree(first); // Cleared: Shift now clears as well.
        tickRange(first + 2);
        MUST(!glade.ticks);
    }
    tickRange(look); // Over a heading, into the next group.
    MUST(grove.tree[glade.row[look].tree].ticked == (wayOf(grove.tree + glade.row[look].tree) != WAY_NEVER) && glade.ticks >= last - first + 1);
    pickGlade(first);
    tickRange(glade.rows - 1);
    MUST(!treeAt(L"gone")->ticked); // Never one that no button could take.
    run(CMD_TREES_CLEAR, 0);
    tickTree(headOf(L"ahead"));
    MUST(glade.ticks == looks && glade.forces && glade.removes + glade.forces == looks && treeAt(L"ahead")->ticked && !treeAt(L"locked")->ticked);
    tickTree(headOf(L"ahead"));
    MUST(!glade.ticks);
    drawNow();
    activate(KEY(K_CMD, CMD_TREES_CHOOSE));
    MUST(pop.kind == P_MENU && pop.count == 4);
    drawNow();
    checkZones();
    cancelPopup();
    for (int k = 0; k < len(what); k++) {
        U n = takable(k);
        run(what[k], 0);
        MUST(glade.ticks == n && !treeAt(L"locked")->ticked && (k != TAKE_LOOK || n == looks));
        for (U i = 0; i < grove.n; i++)
            MUST(!grove.tree[i].ticked || k != TAKE_SLIM || slimmable(grove.tree + i));
        run(CMD_TREES_CLEAR, 0);
    }
}
static void pageProjects(void) { // The same list by project.
    pickGlade(rowOfTree(L"ahead"));
    run(CMD_TREES_GROUP, 1);
    drawNow();
    MUST(treesByProject && glade.rows == 22 && chosenTree() == treeAt(L"ahead") && glade.at == rowOfTree(L"ahead"));
    U main_ = headOf(L"ahead"), side = headOf(L"side-new"), heads = 0;
    for (U i = 0; i < glade.rows; i++) {
        heads += glade.row[i].head;
        if (!glade.row[i].head)
            MUST(grove.tree[glade.row[i].tree].repo == grove.repo + glade.row[i].group);
    }
    MUST(heads == 2 && main_ != side && headOf(L"safe-05") == main_ && headOf(L"gone") == main_ && headOf(L"side-safe") == side);
    MUST(findZone(KEY(K_CMD, CMD_TREES_TIDY)) && !findZone(KEY(K_CMD, CMD_TREES_TIDY))->off); // It moved to the top.
    pageSizes();
    // The tick of a project takes its safe ones, never those that need force, and leaves other projects alone.
    tickTree(headOf(L"side-new"));
    MUST(glade.ticks == 1 && treeAt(L"side-safe")->ticked);
    tickTree(headOf(L"ahead"));
    MUST(glade.ticks == 15 && glade.removes == 15 && !treeAt(L"ahead")->ticked && !treeAt(L"locked")->ticked && !treeAt(L"side-new")->ticked);
    tickTree(headOf(L"side-new"));
    MUST(glade.ticks == 14 && !treeAt(L"side-safe")->ticked && treeAt(L"safe-05")->ticked);
    run(CMD_TREES_CLEAR, 0);
    // Folding one project hides its own rows. By state it stays open.
    focusKey = KEY(K_LIST, 6);
    pickGlade(headOf(L"side-new"));
    pressKey(VK_LEFT, 0, 0);
    MUST(glade.rows == 20);
    drawNow();
    pickGlade(0);
    run(CMD_TREES_GROUP, 0);
    MUST(!treesByProject && glade.rows == 24 && rowOfTree(L"side-new"));
    pickGlade(rowOfTree(L"side-new")); // Chosen, so its project opens again.
    run(CMD_TREES_GROUP, 1);
    MUST(glade.rows == 22);
    run(CMD_TREES_GROUP, 0);
    MUST(glade.rows == 24 && !glade.ticks);
    drawNow();
}
static void pageSmoke(void) {
    WCHAR name[4600];
    switch (phase++) {
    case 0:
        pressKey('6', CTRL, 0);
        MUST(view == V_TREES);
        if (busy)
            return;
    case 1:
        phase = 2; // Also when step 0 came straight here.
        needTrees();
        pageLooks();
        MUST(grove.n == 20 && glade.rows == 24 && !glade.ticks); // Nothing is ticked by itself.
        MUST(findZone(KEY(K_CMD, CMD_TREES_REMOVE))->off && findZone(KEY(K_CMD, CMD_TREES_FORCE))->off);
        pageSizes();
        glade.scroll = 0;
        drawNow();
        dragBar(SL_TREES, &glade.scroll);
        pageProjects();
        pageRanges();
        // Select safe takes the safe ones and nothing else.
        run(CMD_TREES_SAFE, 0);
        MUST(glade.ticks == 15 && glade.removes == 15 && !glade.forces && !treeAt(L"dirty")->ticked && !treeAt(L"ahead")->ticked && !treeAt(L"locked")->ticked);
        for (U i = 0; i < glade.rows; i++) // The tick of a group exists for Safe and Check first only.
            if (glade.row[i].head && glade.row[i].group != T_SAFE && glade.row[i].group != T_LOOK)
                tickTree(i);
        MUST(glade.ticks == 15 && fell.phase == S_NONE);
        tickTree(rowOfTree(L"gone"));
        MUST(glade.ticks == 15 && !treeAt(L"gone")->ticked);
        // The normal question. Enter and Esc both keep everything.
        for (int i = 0; i < 2; i++) {
            SetFocus(app);
            pressKey(VK_DELETE, 0, 0);
            MUST(pop.kind == P_FELL && fell.kind == AX_REMOVE && fell.n == 15 && !pop.cur && pop.item[0].cmd == CMD_FELL_END && indexHeld());
            pageSizes();
            speak(findZone(KEY(K_POPUP, 0)), name, len(name));
            MUST(wcsstr(name, L"Remove 15 worktrees?") && wcsstr(name, L"keeps their branches"));
            if (!i)
                dragBar(SL_FELL, &fell.scroll); // The question stays open.
            pressKey(i ? VK_RETURN : VK_ESCAPE, 0, 0);
            MUST(!pop.kind && fell.phase == S_NONE && !indexHeld() && there(L"safe-00") && glade.ticks == 15);
        }
        run(CMD_TREES_CLEAR, 0);
        MUST(!glade.ticks);
        // The differences of a changed file, and nothing of the key file.
        pickGlade(rowOfTree(L"dirty"));
        pageLooks();
        MUST(glade.file && glade.file->lines && findZone(KEY(K_LIST, 8)));
        pageSizes();
        {
            U key = 0;
            for (U i = 0; i < glade.items; i++)
                if (glade.item[i].kind == PA_FILE && treeAt(L"dirty")->change[glade.item[i].a].secret)
                    key = i;
            MUST(key);
            pickItem(key);
            pageLooks();
            MUST(glade.file && !glade.file->lines && !leaks(glade.file, L"hunter2"));
            for (int i = 0; i < zoneCount; i++)
                MUST(!zones[i].name || !wcsstr(zones[i].name, L"hunter2"));
        }
        // Force delete is a question of its own. Its button is off until the user agrees.
        tickTree(rowOfTree(L"dirty"));
        tickTree(rowOfTree(L"locked"));
        tickTree(rowOfTree(L"safe-01"));
        MUST(glade.ticks == 3 && glade.removes == 1 && glade.forces == 2);
        run(CMD_TREES_REMOVE, 0);
        MUST(fell.kind == AX_REMOVE && fell.n == 1 && fell.ways == 2);
        cancelPopup();
        run(CMD_TREES_FORCE, 0);
        MUST(pop.kind == P_FELL && fell.kind == AX_FORCE && fell.n == 2 && fell.ways == 1 && !pop.cur && pop.item[1].off && pop.item[1].danger);
        pageSizes();
        runItem(1); // Off, so nothing happens.
        startFell();
        MUST(fell.phase == S_REVIEW && there(L"dirty\\a.txt"));
        run(CMD_FELL_AGREE, 0);
        MUST(!pop.item[1].off && !pop.cur);
        run(CMD_FELL_OWN, fell.cut[0].own ? 0 : 1); // More goes now, so agree again.
        MUST(pop.item[1].off);
        run(CMD_FELL_AGREE, 0);
        MUST(!pop.item[1].off);
        writeText(L"dirty\\b.txt", "changed after it was shown\n");
        pageRuns();
        MUST(fell.phase == S_DONE && fell.again && there(L"dirty\\b.txt") && there(L"locked") && treeAt(L"dirty")->changed == 2);
        run(CMD_FELL_AGAIN, 0); // The question comes back with what is there now, and with no answer given.
        MUST(pop.kind == P_FELL && fell.kind == AX_FORCE && fell.phase == S_REVIEW && !fell.agreed && pop.item[1].off && StrStrIW(fell.cut[0].text, L"2 uncommitted"));
        run(CMD_FELL_AGREE, 0);
        pageRuns();
        MUST(!there(L"dirty") && there(L"locked") && there(L"ahead") && there(L"safe-01") && hasBranch(L"main", L"dirty"));
        cancelPopup();
        MUST(!pop.kind && fell.phase == S_NONE);
        return; // request() has run. The next step comes when the index is ready.
    case 2: {
        MUST(!chosenTree() || !chosenTree()->dropped);
        run(CMD_TREES_CLEAR, 0);
        run(CMD_TREES_SAFE, 0);
        run(CMD_TREES_REMOVE, 0);
        MUST(fell.n == 15);
        pageRuns();
        MUST(!there(L"safe-00") && !there(L"safe-13") && hasBranch(L"main", L"safe-07") && there(L"main\\a.txt"));
        cancelPopup();
        return;
    }
    case 3:
        run(CMD_TREES_TIDY, 0);
        MUST(fell.kind == AX_TIDY && fell.n == 1 && !needsWord());
        pageRuns();
        MUST(!there(L"main\\.git\\worktrees\\gone") && hasBranch(L"main", L"gone"));
        cancelPopup();
        return;
    case 4:
        // The buttons: a folder is marked once for the project, the rule can be seen and removed, and Slim takes what is ticked.
        fillCache(L"side-new");
        writeText(L"side-new\\node_modules\\a.js", "x");
        writeText(L"side-new\\scratch\\cache\\.env", "TOKEN=hunter2\n");
        findTrees();
        pageLooks();
        pickGlade(rowOfTree(L"side-new"));
        pageLooks();
        MUST(findZone(KEY(K_CMD, CMD_SAID_MENU)) && !findZone(KEY(K_CMD, CMD_SAID_LIST)) && findZone(KEY(K_CMD, CMD_TREES_SLIMS))->off);
        pageSizes();
        activate(KEY(K_CMD, CMD_SAID_MENU));
        MUST(pop.kind == P_MENU && pop.count == 3 && !wcscmp(pop.item[1].label, L"scratch\\cache") && !wcscmp(pop.item[2].label, L"scratch"));
        drawNow();
        checkZones();
        runItem(1);
        MUST(pop.kind == P_NOTICE && !pop.cur && wcsstr(pop.title, L"scratch\\cache") && wcsstr(pop.body, L"side") && !vows.n);
        pageSizes();
        cancelPopup();
        MUST(!vows.n);
        run(CMD_SAID_ASK, 0);
        runItem(1);
        MUST(vows.n == 1 && grove.phase != GROVE_NONE);
        pageLooks();
        MUST(chosenTree() == treeAt(L"side-new") && chosenTree()->facts & F_IGNORED && changeOf_(chosenTree(), C_IGNORED, L"scratch\\cache\\.env"));
        MUST(findZone(KEY(K_CMD, CMD_SAID_LIST)) != NULL);
        pageSizes();
        tickTree(rowOfTree(L"side-new"));
        tickTree(rowOfTree(L"locked"));
        drawNow();
        MUST(glade.slims == 1 && !findZone(KEY(K_CMD, CMD_TREES_SLIMS))->off);
        run(CMD_TREES_CLEAR, 0);
        run(CMD_TREES_LEAN, 0);
        MUST(glade.ticks == 1 && treeAt(L"side-new")->ticked);
        tickTree(rowOfTree(L"locked"));
        activate(KEY(K_CMD, CMD_TREES_SLIMS));
        MUST(pop.kind == P_FELL && fell.kind == AX_SLIM && fell.n == 2 && !pop.cur && !pop.item[1].off && !needsWord());
        drawNow();
        speak(findZone(KEY(K_POPUP, 0)), name, len(name));
        MUST(wcsstr(name, L"Slim 1 worktree?") && wcsstr(name, L"1 ticked one is left alone"));
        pageSizes();
        pageRuns();
        speak(findZone(KEY(K_POPUP, 0)), name, len(name));
        MUST(wcsstr(name, L"Slimmed 1 worktree") && wcsstr(name, L"1 skipped"));
        MUST(!there(L"side-new\\node_modules") && there(L"side-new\\new.txt") && there(L"side-new\\scratch\\cache\\.env") && there(L"locked\\a.txt"));
        MUST(!glade.ticks);
        cancelPopup();
        run(CMD_TREES_CLEAR, 0);
        drawNow();
        activate(KEY(K_CMD, CMD_SAID_LIST));
        MUST(pop.kind == P_MENU && pop.count == 2 && !wcscmp(pop.item[1].label, L"side:  scratch\\cache"));
        runItem(1);
        MUST(!vows.n);
        pageLooks();
        drawNow();
        MUST(!findZone(KEY(K_CMD, CMD_SAID_LIST)) && changeOf_(treeAt(L"side-new"), C_IGNORED, L"scratch\\cache"));
        // One that the scan never saw, as on another drive, counts in what came back.
        sprout(L"main", L"late", L"late");
        putFolder(L"late\\node_modules");
        putFolder(L"late\\node_modules\\a");
        putFile(L"late\\node_modules\\a\\big.js", 300000);
        writeText(L"late\\new.txt", "new\n");
        MUST(!busy && !fellHolds());
        findTrees();
        pageLooks();
        tickTree(rowOfTree(L"late"));
        tickTree(rowOfTree(L"side-new")); // The scan did see this one.
        run(CMD_TREES_FORCE, 0);
        MUST(fell.n == 2 && fell.frees >= 300000);
        run(CMD_FELL_AGREE, 0);
        pageRuns();
        MUST(!there(L"late") && !there(L"side-new") && fell.frees >= 300000);
        cancelPopup();
        for (U i = 1; i < db.n; i++) { // The index has forgotten what is gone.
            WCHAR path[CAP];
            MUST(bit(removed, i) || !full(i, path) || (wcsncmp(path, inBed(L"safe-0"), wcslen(inBed(L"safe-0"))) && !wcsstr(path, L"\\worktrees\\safe-0")));
        }
        puts("OK page: groups, projects, marked folders, slimming many, scroll bars, sizes, ticks, both questions, a change stops force, results, index");
        PostQuitMessage(0);
    }
}
