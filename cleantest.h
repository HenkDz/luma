// Hidden tests for Cleanup: LumaBench --clean <empty folder>. Everything they touch lies in that folder, which
// also stands in for the user's profile. --suggest <folder> only reads and prints what Cleanup would suggest.
static void plant(const WCHAR *tail, U size, int daysOld) {
    WCHAR dir[900];
    wcscpy(dir, inBed(tail));
    PathRemoveFileSpecW(dir);
    int made = SHCreateDirectoryExW(NULL, dir, NULL);
    MUST(made == ERROR_SUCCESS || made == ERROR_ALREADY_EXISTS || made == ERROR_FILE_EXISTS);
    putFile(tail, size);
    if (daysOld) {
        HANDLE h = CreateFileW(inBed(tail), FILE_WRITE_ATTRIBUTES, 0, NULL, OPEN_EXISTING, 0, NULL);
        Q t = fileClock() - daysOld * 864000000000ull;
        FILETIME f = {(DWORD)t, (DWORD)(t >> 32)};
        MUST(h != INVALID_HANDLE_VALUE && SetFileTime(h, NULL, NULL, &f));
        CloseHandle(h);
    }
}
static void plantTag(const WCHAR *tail, int real) {
    plant(tail, 1, 0);
    writeAll(inBed(tail), (const BYTE *)(real ? "Signature: 8a477f597d28d172789f06886806bc55\n" : "Signature: something else entirely, not a tag\n"), 44);
}
static const Find *suggested(const WCHAR *tail) {
    U id = entry(tail);
    MUST(id != ALL);
    int k = findOf(id);
    return k >= 0 && clean.find[k].id == id ? clean.find + k : NULL;
}
static void wants(const WCHAR *tail, int group, int safe, const WCHAR *how) {
    const Find *f = suggested(tail);
    if (!f || f->group != group || f->safe != safe || (how && wcscmp(howBack(f), how)))
        printf("expected as suggestion: %ls (%s)\n", tail, f ? "wrong kind" : "missing");
    MUST(f && f->group == group && f->safe == safe && (!how || !wcscmp(howBack(f), how)));
    WCHAR s[400];
    whyIs(f, s, len(s));
    MUST(*whatIs(f) && *s);
}
static void refuses(const WCHAR *tail, const WCHAR *because) {
    WCHAR s[400];
    U id = entry(tail);
    if (id == ALL || findOf(id) >= 0)
        printf("must not be suggested: %ls\n", tail);
    MUST(id != ALL && findOf(id) < 0);
    whyNot(id, s, len(s));
    if (because && !StrStrIW(s, because))
        printf("reason for %ls: %ls\n", tail, s);
    MUST(*s && (!because || StrStrIW(s, because)));
}
static void checkRules(void) {
    // Work stands for one big checkout, Loose for folders outside any.
    plant(L"Work\\.git\\HEAD", 50, 0);
    plant(L"Loose\\app\\package.json", 50, 0);
    plant(L"Loose\\app\\package-lock.json", 50, 0);
    plant(L"Loose\\app\\node_modules\\a\\x.js", 5000, 0);
    plant(L"Loose\\python\\Lib\\__pycache__\\os.pyc", 5000, 0);
    plant(L"Loose\\site\\wp-content\\plugins\\p\\composer.json", 50, 0);
    plant(L"Loose\\site\\wp-content\\plugins\\p\\composer.lock", 50, 0);
    plant(L"Loose\\site\\wp-content\\plugins\\p\\vendor\\autoload.php", 5000, 0);
    plant(L"Home\\AppData\\Local\\agent\\.git\\HEAD", 50, 0);
    plant(L"Home\\AppData\\Local\\agent\\package.json", 50, 0);
    plant(L"Home\\AppData\\Local\\agent\\package-lock.json", 50, 0);
    plant(L"Home\\AppData\\Local\\agent\\node_modules\\a\\x.js", 5000, 0);
    // Projects. Each suggestion has a twin without its evidence.
    plant(L"Work\\web\\package.json", 50, 0);
    plant(L"Work\\web\\package-lock.json", 50, 0);
    plant(L"Work\\web\\node_modules\\a\\index.js", 5000, 0);
    plant(L"Work\\web\\node_modules\\a\\.env", 50, 0); // Packages ship examples.
    plant(L"Work\\web\\node_modules\\a\\node_modules\\b\\index.js", 5000, 0);
    plant(L"Work\\web\\.next\\cache\\x.bin", 5000, 0);
    plant(L"Work\\web\\src\\main.ts", 500, 0);
    plant(L"Work\\mono\\pnpm-lock.yaml", 50, 0);
    plant(L"Work\\mono\\apps\\one\\package.json", 50, 0);
    plant(L"Work\\mono\\apps\\one\\node_modules\\a\\x.js", 5000, 0);
    plant(L"Work\\nolock\\package.json", 50, 0);
    plant(L"Work\\nolock\\node_modules\\a\\x.js", 5000, 0);
    plant(L"Work\\orphan\\node_modules\\a\\x.js", 5000, 0);
    plant(L"Work\\linked\\package.json", 50, 0);
    plant(L"Work\\linked\\node_modules\\mine\\.git\\HEAD", 50, 0);
    plant(L"Work\\rust\\Cargo.toml", 50, 0);
    plant(L"Work\\rust\\target\\debug\\app.exe", 5000, 0);
    plant(L"Work\\aim\\target\\debug\\photo.bin", 5000, 0);
    plant(L"Work\\aim2\\Cargo.toml", 50, 0);
    plant(L"Work\\aim2\\target\\notes.bin", 5000, 0);
    plant(L"Work\\jvm\\pom.xml", 50, 0);
    plant(L"Work\\jvm\\target\\classes\\A.class", 5000, 0);
    plant(L"Work\\andro\\build.gradle.kts", 50, 0);
    plant(L"Work\\andro\\build\\out.apk", 5000, 0);
    plant(L"Work\\andro\\.gradle\\x.bin", 5000, 0);
    plant(L"Work\\report\\build.gradle", 50, 0);
    plant(L"Work\\report\\build\\thesis.docx", 5000, 0);
    plant(L"Work\\house\\build\\plan.bin", 5000, 0);
    plant(L"Work\\flut\\pubspec.yaml", 50, 0);
    plant(L"Work\\flut\\build\\app.bin", 5000, 0);
    plant(L"Work\\flut\\.dart_tool\\x.bin", 5000, 0);
    plant(L"Work\\py\\requirements.txt", 50, 0);
    plant(L"Work\\py\\.venv\\pyvenv.cfg", 50, 0);
    plant(L"Work\\py\\.venv\\Lib\\x.py", 5000, 0);
    plant(L"Work\\py\\pkg\\__pycache__\\a.cpython-312.pyc", 5000, 0);
    plant(L"Work\\py2\\env\\pyvenv.cfg", 50, 0);
    plant(L"Work\\py2\\__pycache__\\a.pyc", 5000, 0);
    plant(L"Work\\py2\\__pycache__\\mine.txt", 5000, 0);
    plant(L"Work\\cm\\CMakeLists.txt", 50, 0);
    plant(L"Work\\cm\\build\\CMakeCache.txt", 5000, 0);
    plant(L"Work\\cmin\\CMakeLists.txt", 50, 0);
    plant(L"Work\\cmin\\CMakeCache.txt", 5000, 0);
    plant(L"Work\\tf\\main.tf", 50, 0);
    plant(L"Work\\tf\\.terraform\\providers\\p.exe", 5000, 0);
    plant(L"Work\\net\\App.csproj", 50, 0);
    plant(L"Work\\net\\obj\\project.assets.json", 5000, 0);
    plant(L"Work\\net\\bin\\Debug\\App.dll", 5000, 0);
    plant(L"Work\\tools\\bin\\Debug\\App.dll", 5000, 0);
    plant(L"Work\\php\\composer.json", 50, 0);
    plant(L"Work\\php\\composer.lock", 50, 0);
    plant(L"Work\\php\\vendor\\autoload.php", 5000, 0);
    plant(L"Work\\gosrc\\vendor\\x.go", 5000, 0);
    plant(L"Work\\game\\ProjectSettings\\p.asset", 50, 0);
    plant(L"Work\\game\\Assets\\a.asset", 50, 0);
    plant(L"Work\\game\\Library\\x.bin", 5000, 0);
    plant(L"Work\\books\\Library\\x.bin", 5000, 0);
    plant(L"Work\\tagged\\store\\x.bin", 5000, 0);
    plantTag(L"Work\\tagged\\store\\CACHEDIR.TAG", 1);
    plant(L"Work\\faked\\store\\x.bin", 5000, 0);
    plantTag(L"Work\\faked\\store\\CACHEDIR.TAG", 0);
    plant(L"Work\\bare.git\\HEAD", 50, 0);
    plant(L"Work\\bare.git\\refs\\x", 50, 0);
    plant(L"Work\\bare.git\\objects\\x", 5000, 0);
    // An installed program, and a checkout in a hidden folder.
    plant(L"Work\\editor\\resources\\app\\package.json", 50, 0);
    plant(L"Work\\editor\\resources\\app\\node_modules\\a\\x.js", 5000, 0);
    plant(L".trees\\one\\.git", 50, 0);
    plant(L".trees\\one\\package.json", 50, 0);
    plant(L".trees\\one\\yarn.lock", 50, 0);
    plant(L".trees\\one\\node_modules\\a\\x.js", 5000, 0);
    plant(L".trees\\two\\package.json", 50, 0);
    plant(L".trees\\two\\node_modules\\a\\x.js", 5000, 0);
    // The profile.
#define LOCAL L"Home\\AppData\\Local\\"
    plant(LOCAL L"npm-cache\\_cacache\\x.bin", 5000, 0);
    plant(LOCAL L"npm-cache\\_logs\\x.log", 5000, 0);
    plant(L"Work\\npm-cache\\_cacache\\x.bin", 5000, 0); // The name in another place.
    plant(L"Home\\.cargo\\registry\\src\\x.rs", 5000, 0);
    plant(L"Home\\.cargo\\bin\\tool.exe", 5000, 0);
    plant(L"Home\\.m2\\repository\\x.jar", 5000, 0);
    plant(L"Home\\.cache\\huggingface\\hub\\models--one\\blobs\\x", 5000, 0);
    plant(L"Home\\.cache\\huggingface\\hub\\models--two\\blobs\\x", 5000, 0);
    plant(L"Home\\.cache\\huggingface\\token", 50, 0);
    plant(L"Home\\.cache\\tool\\x.bin", 5000, 0);
    plant(L"Home\\.cache\\keeper\\index.db", 5000, 0);
    plant(L"Home\\.ollama\\models\\blobs\\x", 5000, 0);
    plant(L"Home\\.ollama\\id_ed25519", 50, 0);
    static const WCHAR *profile[] = {L"Cookies", L"Login Data", L"History", L"Bookmarks", L"Web Data"};
    for (int i = 0; i < len(profile); i++) {
        WCHAR s[200];
        swprintf(s, len(s), LOCAL L"Google\\Chrome\\User Data\\Default\\%ls", profile[i]);
        plant(s, 5000, 0);
    }
    plant(LOCAL L"Google\\Chrome\\User Data\\Default\\Cache\\Cache_Data\\f_1", 5000, 0);
    plant(LOCAL L"Google\\Chrome\\User Data\\Default\\IndexedDB\\x\\1.bin", 5000, 0);
    plant(LOCAL L"Google\\Chrome\\User Data\\Default\\Local Storage\\x.bin", 5000, 0);
    plant(LOCAL L"Google\\Chrome\\User Data\\Default\\Service Worker\\CacheStorage\\x.bin", 5000, 0);
    plant(LOCAL L"Mozilla\\Firefox\\Profiles\\p.default\\cache2\\e.bin", 5000, 0);
    plant(L"Home\\AppData\\Roaming\\Mozilla\\Firefox\\Profiles\\p.default\\key4.db", 5000, 0);
    plant(L"Home\\AppData\\Roaming\\Mozilla\\Firefox\\Profiles\\p.default\\logins.json", 5000, 0);
    plant(L"Home\\AppData\\Roaming\\Chat\\Cache\\Cache_Data\\x.bin", 5000, 0);
    plant(L"Home\\AppData\\Roaming\\Chat\\messages\\x.bin", 5000, 0);
    plant(LOCAL L"D3DSCache\\x.bin", 5000, 0);
    plant(LOCAL L"CrashDumps\\app.dmp", 5000, 0);
    plant(LOCAL L"Microsoft\\Windows\\Explorer\\thumbcache_256.db", 5000, 0);
    plant(LOCAL L"Microsoft\\Windows\\Explorer\\other.db", 5000, 0);
    plant(LOCAL L"Temp\\old\\x.tmp", 5000, 30);
    plant(LOCAL L"Temp\\new\\x.tmp", 5000, 1);
    plant(LOCAL L"Temp\\half\\old.tmp", 5000, 30);
    plant(LOCAL L"Temp\\half\\new.tmp", 5000, 1);
    plant(LOCAL L"Temp\\letter\\cv.docx", 5000, 30);
    plant(LOCAL L"Temp\\shots\\a.jpg", 5000, 30);
    plant(LOCAL L"Temp\\code\\main.py", 5000, 30);
    plant(LOCAL L"Temp\\data\\app.sqlite", 5000, 30);
    plant(LOCAL L"Temp\\repo\\.git\\HEAD", 5000, 30);
    plant(LOCAL L"Temp\\vm\\disk.vhdx", 5000, 30);
    plant(L"Home\\Downloads\\tool-setup.exe", 5000, 200);
    plant(L"Home\\Downloads\\fresh-setup.exe", 5000, 10);
    plant(L"Home\\Downloads\\game.exe", 5000, 200);
    plant(L"Home\\Downloads\\app.msi", 5000, 200);
    plant(L"Home\\Downloads\\more\\deep.msi", 5000, 200);
    plant(L"Home\\Downloads\\invoice.pdf", 5000, 200);
    plant(L"Home\\Documents\\letter.docx", 5000, 200);
    plant(L"Home\\Pictures\\a.jpg", 5000, 200);
    plant(L"Home\\VMs\\box.vhdx", 5000, 200);
    plant(L"Windows.old\\Windows\\x.dll", 5000, 200);
    plant(L"Windows\\SoftwareDistribution\\Download\\x.cab", 5000, 200);
    plant(L"Windows\\node\\package.json", 50, 0);
    plant(L"Windows\\node\\node_modules\\x.js", 5000, 0);
    plant(L"Program Files\\app\\package.json", 50, 0);
    plant(L"Program Files\\app\\node_modules\\x.js", 5000, 0);
    scanBed();
    cleanLeast = 1;
    findClean(&clean);
    MUST(clean.ready);

    wants(L"Work\\web\\node_modules", G_DEPS, 1, L"npm install");
    wants(L"Work\\mono\\apps\\one\\node_modules", G_DEPS, 1, L"pnpm install");
    wants(L".trees\\one\\node_modules", G_DEPS, 1, L"yarn install");
    wants(L"Work\\nolock\\node_modules", G_DEPS, 0, NULL);
    wants(L"Work\\web\\.next", G_BUILD, 1, NULL);
    wants(L"Work\\rust\\target", G_BUILD, 1, L"cargo build");
    wants(L"Work\\jvm\\target", G_BUILD, 1, L"mvn package");
    wants(L"Work\\andro\\build", G_BUILD, 1, NULL);
    wants(L"Work\\andro\\.gradle", G_BUILD, 1, NULL);
    wants(L"Work\\report\\build", G_BUILD, 0, NULL);
    wants(L"Work\\flut\\build", G_BUILD, 1, NULL);
    wants(L"Work\\flut\\.dart_tool", G_BUILD, 1, NULL);
    wants(L"Work\\py\\.venv", G_DEPS, 1, NULL);
    wants(L"Work\\py\\pkg\\__pycache__", G_BUILD, 1, NULL);
    wants(L"Work\\py2\\env", G_DEPS, 0, NULL);
    wants(L"Work\\cm\\build", G_BUILD, 1, L"cmake");
    wants(L"Work\\tf\\.terraform", G_DEPS, 0, NULL);
    wants(L"Work\\net\\obj", G_BUILD, 1, NULL);
    wants(L"Work\\net\\bin", G_BUILD, 0, NULL);
    wants(L"Work\\php\\vendor", G_DEPS, 1, NULL);
    wants(L"Work\\game\\Library", G_BUILD, 1, NULL);
    wants(L"Work\\tagged\\store", G_APPS, 0, NULL);
    wants(LOCAL L"npm-cache\\_cacache", G_PACKAGES, 1, NULL);
    wants(L"Home\\.cargo\\registry", G_PACKAGES, 1, NULL);
    wants(L"Home\\.m2\\repository", G_PACKAGES, 0, NULL);
    wants(L"Home\\.cache\\huggingface\\hub\\models--one", G_MODELS, 1, NULL);
    wants(L"Home\\.cache\\huggingface\\hub\\models--two", G_MODELS, 1, NULL);
    wants(L"Home\\.cache\\tool", G_APPS, 0, NULL);
    wants(L"Home\\.ollama\\models", G_MODELS, 0, NULL);
    wants(LOCAL L"Google\\Chrome\\User Data\\Default\\Cache\\Cache_Data", G_BROWSER, 1, NULL);
    wants(LOCAL L"Google\\Chrome\\User Data\\Default\\Service Worker\\CacheStorage", G_BROWSER, 0, NULL);
    wants(LOCAL L"Mozilla\\Firefox\\Profiles\\p.default\\cache2", G_BROWSER, 1, NULL);
    wants(L"Home\\AppData\\Roaming\\Chat\\Cache\\Cache_Data", G_APPS, 1, NULL);
    wants(LOCAL L"D3DSCache", G_SHADER, 1, NULL);
    wants(LOCAL L"Microsoft\\Windows\\Explorer\\thumbcache_256.db", G_SHADER, 1, NULL);
    wants(LOCAL L"CrashDumps", G_CRASH, 0, NULL);
    wants(LOCAL L"Temp\\old", G_TEMP, 0, NULL);
    wants(L"Home\\Downloads\\tool-setup.exe", G_SETUP, 0, NULL);
    wants(L"Home\\Downloads\\app.msi", G_SETUP, 0, NULL);
    wants(L"Windows.old", G_WINDOWS, 0, NULL);
    wants(L"Windows\\SoftwareDistribution\\Download", G_WINDOWS, 0, NULL);
    wants(L"Loose\\app\\node_modules", G_DEPS, 0, NULL);
    U yes = 42, all = clean.n;

    refuses(L"Loose\\python\\Lib\\__pycache__", NULL);
    refuses(L"Loose\\site\\wp-content\\plugins\\p\\vendor", NULL);
    refuses(L"Home\\AppData\\Local\\agent\\node_modules", L"known caches");
    refuses(L"Work\\orphan\\node_modules", L"package.json");
    refuses(L"Work\\linked\\node_modules", L"Git");
    refuses(L"Work\\aim\\target", L"Cargo.toml");
    refuses(L"Work\\aim2\\target", L"built");
    refuses(L"Work\\house\\build", L"project file");
    refuses(L"Work\\cmin", NULL);
    refuses(L"Work\\py2\\__pycache__", NULL);
    refuses(L"Work\\tools\\bin", L"project file");
    refuses(L"Work\\gosrc\\vendor", NULL);
    refuses(L"Work\\books\\Library", NULL);
    refuses(L"Work\\faked\\store", NULL);
    refuses(L"Work\\bare.git", L"Git");
    refuses(L"Work\\editor\\resources\\app\\node_modules", L"program");
    refuses(L".trees\\two\\node_modules", NULL);
    refuses(L"Work\\npm-cache\\_cacache", NULL);
    refuses(LOCAL L"npm-cache\\_logs", NULL);
    refuses(L"Home\\.cargo\\bin", NULL);
    refuses(L"Home\\.cache\\huggingface", L"suggestions");
    refuses(L"Home\\.cache\\huggingface\\token", NULL);
    refuses(L"Home\\.cache\\keeper", L"databases");
    refuses(L"Home\\.ollama\\id_ed25519", NULL);
    for (int i = 0; i < len(profile); i++) {
        WCHAR s[200];
        swprintf(s, len(s), LOCAL L"Google\\Chrome\\User Data\\Default\\%ls", profile[i]);
        refuses(s, NULL);
    }
    refuses(LOCAL L"Google\\Chrome\\User Data", L"holds 2 suggestions");
    refuses(LOCAL L"Google\\Chrome\\User Data\\Default\\Cache", L"holds 1 suggestion");
    refuses(LOCAL L"Google\\Chrome\\User Data\\Default\\IndexedDB", NULL);
    refuses(LOCAL L"Google\\Chrome\\User Data\\Default\\Local Storage", NULL);
    refuses(L"Home\\AppData\\Roaming\\Mozilla\\Firefox\\Profiles\\p.default", L"private");
    refuses(L"Home\\AppData\\Roaming\\Chat\\messages", NULL);
    refuses(LOCAL L"Microsoft\\Windows\\Explorer\\other.db", NULL);
    refuses(LOCAL L"Temp\\new", NULL);
    refuses(LOCAL L"Temp\\half", NULL);
    refuses(LOCAL L"Temp\\letter", L"documents");
    refuses(LOCAL L"Temp\\shots", L"photos");
    refuses(LOCAL L"Temp\\code", L"source");
    refuses(LOCAL L"Temp\\data", L"databases");
    refuses(LOCAL L"Temp\\repo", L"Git");
    refuses(LOCAL L"Temp\\vm", L"virtual");
    refuses(L"Home\\Downloads\\fresh-setup.exe", NULL);
    refuses(L"Home\\Downloads\\game.exe", NULL);
    refuses(L"Home\\Downloads\\more\\deep.msi", NULL);
    refuses(L"Home\\Downloads\\invoice.pdf", NULL);
    refuses(L"Home\\Documents", L"documents");
    refuses(L"Home\\Pictures", L"photos");
    refuses(L"Home\\VMs", L"virtual");
    refuses(L"Windows\\node\\node_modules", L"Windows");
    refuses(L"Program Files\\app\\node_modules", L"program");
    if (all != yes)
        for (U i = 0; i < clean.n; i++) {
            WCHAR *p = malloc(CAP * 2);
            full(clean.find[i].id, p);
            printf("  %ls\n", p + wcslen(db.root));
        }
    MUST(all == yes); // Nothing else on the whole made-up drive.
    MUST(findOf(entry(L"Work\\web\\node_modules\\a\\node_modules\\b\\index.js")) == findOf(entry(L"Work\\web\\node_modules")));
    for (U i = 1; i < clean.n; i++) // Largest first inside a category, and Windows last.
        MUST(clean.find[i].group != clean.find[i - 1].group || clean.find[i].disk <= clean.find[i - 1].disk);
    MUST(clean.find[clean.n - 1].group == G_WINDOWS);
    printf("OK rules: %u matches, and nothing without its evidence\n", all);
}
static int protects(const GUID *id) {
    PWSTR p = NULL;
    SHGetKnownFolderPath(id, 0, NULL, &p);
    int yes = p && protectedPath(p);
    CoTaskMemFree(p);
    return yes;
}
static void checkProtected(void) {
    WCHAR s[700];
    MUST(protectedPath(L"C:\\") && protectedPath(L"C:") && protectedPath(L"\\\\server\\share\\x") && protectedPath(L"D:\\Windows\\Temp\\x") &&
         protectedPath(L"C:\\Users") && protectedPath(L"C:\\$Recycle.Bin\\x") && protectedPath(L"C:\\Program Files\\x\\node_modules"));
    MUST(protects(&FOLDERID_Documents) && protects(&FOLDERID_Profile) && protects(&FOLDERID_LocalAppData) && protects(&FOLDERID_Windows) &&
         protects(&FOLDERID_Downloads) && protects(&FOLDERID_ProgramData));
    MUST(!protectedPath(L"D:\\Work\\web\\node_modules"));
    MUST(homeOf(s, len(s), L"\\Scans") && protectedPath(s));
    puts("OK drive roots, system folders and the user's own folders are protected");
}
static int suggest_(const WCHAR *folder) {
    WCHAR *path = malloc(CAP * 2), size[40], label[200];
    DWORD n = GetFullPathNameW(folder, CAP, db.root, NULL);
    if (!n || n >= CAP)
        return 2;
    neverKeep = 1;
    scan(&db);
    indexSpans(&db);
    findClean(&clean);
    printf("entries %u, scan %.0f ms, suggestions %u in %.1f ms\n", db.n, scanMs, clean.n, clean.ms);
    for (U i = 0; i < clean.n; i++) {
        const Find *f = clean.find + i;
        if (!i || f->group != f[-1].group) {
            bytes(clean.sum[f->group], size);
            printf("== %ls: %u, %ls (%u small)\n", groups[f->group].name, clean.count[f->group], size, clean.tinies[f->group]);
        }
        full(f->id, path);
        bytes(f->disk, size);
        labelOf(f, label, len(label));
        printf("%10ls  %ls  [%ls, %ls]\n", size, path, whatIs(f), label);
    }
    return 0;
}
// Removing. One run over many projects, and something else happens to each between the review and the move.
static void project(const WCHAR *name, U size) {
    static const WCHAR *files[] = {L"package.json", L"package-lock.json", L"node_modules\\a\\x.js", L"node_modules\\b\\deep\\y.js"};
    for (int i = 0; i < 4; i++) {
        WCHAR s[300];
        swprintf(s, len(s), L"Del\\%ls\\%ls", name, files[i]);
        plant(s, i < 2 ? 50 : size + i, 3);
    }
}
static int there(const WCHAR *tail) { return GetFileAttributesW(inBed(tail)) != INVALID_FILE_ATTRIBUTES; }
static void setDate(const WCHAR *tail, int daysOld) {
    HANDLE h = CreateFileW(inBed(tail), FILE_WRITE_ATTRIBUTES, 0, NULL, OPEN_EXISTING, 0, NULL);
    Q t = fileClock() - daysOld * 864000000000ull;
    FILETIME f = {(DWORD)t, (DWORD)(t >> 32)};
    MUST(h != INVALID_HANDLE_VALUE && SetFileTime(h, NULL, NULL, &f) && CloseHandle(h));
}
static void junction(const WCHAR *tail, const WCHAR *to) {
    WCHAR s[2200];
    swprintf(s, len(s), L"cmd /c mklink /J \"%ls\" \"%ls\" >nul", inBed(tail), inBed(to));
    MUST(!_wsystem(s) && (GetFileAttributesW(inBed(tail)) & FILE_ATTRIBUTE_REPARSE_POINT));
}
static void lookAgain(void) {
    dropClean(&clean);
    scanBed();
    findClean(&clean);
    MUST(clean.ready);
}
static void tickAll(void) {
    for (U i = 0; i < clean.n; i++)
        clean.find[i].ticked = removable(clean.find + i);
}
static Toss *tossed(const WCHAR *tail) {
    const WCHAR *want = inBed(tail);
    for (U i = 0; i < sweep.n; i++)
        if (!_wcsicmp(tossPath(sweep.item + i), want))
            return sweep.item + i;
    printf("not in the review: %ls\n", tail);
    MUST(!"in the review");
    return NULL;
}
static void ended(const WCHAR *tail, int state, const WCHAR *because) {
    Toss *t = tossed(tail);
    if (t->state != state || (*because && !StrStrIW(t->reason, because)) || there(tail) != (state != T_MOVED))
        printf("%ls: state %d, %ls\n", tail, t->state, t->reason);
    MUST(t->state == state && (*because ? StrStrIW(t->reason, because) != NULL : !*t->reason));
    MUST(there(tail) == (state != T_MOVED));
}
static void checkSweep(void) {
    static const WCHAR *names[] = {L"good", L"added", L"edited", L"dated", L"lost", L"gone", L"link", L"twin", L"proof", L"locked", L"large", L"fine", L"behind\\app"};
    for (int i = 0; i < len(names); i++)
        project(names[i], wcscmp(names[i], L"large") ? 5000 : 90000);
    plant(L"Home\\Downloads\\sweep-setup.exe", 5000, 200);
    plant(L"Home\\Downloads\\busy-setup.exe", 5000, 200);
    plant(L"Home\\Downloads\\young-setup.exe", 5000, 200);
    plant(L"Mine\\precious.txt", 5000, 0);
    lookAgain();
    for (U i = 0; i < clean.n; i++)
        MUST(!clean.find[i].ticked); // Nothing is ticked at the start.
    MUST(prepareSweep() && !sweep.phase);
    static const WCHAR *files[] = {L"Home\\Downloads\\sweep-setup.exe", L"Home\\Downloads\\busy-setup.exe", L"Home\\Downloads\\young-setup.exe"};
    for (int i = 0; i < len(names) + len(files); i++) {
        WCHAR s[300];
        swprintf(s, len(s), i < len(names) ? L"Del\\%ls\\node_modules" : L"%ls", i < len(names) ? names[i] : files[i - len(names)]);
        MUST(suggested(s) != NULL);
        clean.find[findOf(entry(s))].ticked = 1;
    }
    // What may never start.
    db.stale = 1;
    MUST(prepareSweep() && !sweep.phase && !sweep.item);
    db.stale = 0;
    db.stopped = 1;
    MUST(prepareSweep() && !sweep.phase);
    db.stopped = 0;
    {
        int k = findOf(entry(L"Del\\good\\node_modules")), m = findOf(entry(L"Del\\fine\\node_modules"));
        U was = clean.find[m].id;
        clean.find[m].id = entry(L"Del\\good\\node_modules\\a");
        MUST(prepareSweep() && !sweep.phase); // Nested.
        clean.find[m].id = clean.find[k].id;
        MUST(prepareSweep() && !sweep.phase); // Twice.
        clean.find[m].id = was;
    }
    MUST(!prepareSweep() && sweep.phase == S_REVIEW && sweep.n == len(names) + len(files) && sweepHolds());

    putFile(L"Del\\added\\node_modules\\b\\new.js", 10);
    putFile(L"Del\\edited\\node_modules\\b\\deep\\y.js", 5004);
    setDate(L"Del\\edited\\node_modules\\b\\deep\\y.js", 3);
    setDate(L"Del\\dated\\node_modules\\a\\x.js", 1);
    MUST(DeleteFileW(inBed(L"Del\\lost\\node_modules\\a\\x.js")));
    MUST(MoveFileW(inBed(L"Del\\gone\\node_modules"), inBed(L"Del\\gone\\elsewhere")));
    MUST(MoveFileW(inBed(L"Del\\link\\node_modules"), inBed(L"Del\\link\\real")));
    junction(L"Del\\link\\node_modules", L"Del\\link\\real");
    MUST(MoveFileW(inBed(L"Del\\behind"), inBed(L"Del\\moved")));
    junction(L"Del\\behind", L"Del\\moved");
    MUST(MoveFileW(inBed(L"Del\\twin\\node_modules"), inBed(L"Del\\twin\\first")));
    plant(L"Del\\twin\\node_modules\\a\\x.js", 5002, 3); // The same to look at, but another folder.
    plant(L"Del\\twin\\node_modules\\b\\deep\\y.js", 5003, 3);
    MUST(DeleteFileW(inBed(L"Del\\proof\\package.json")));
    setDate(L"Home\\Downloads\\young-setup.exe", 2);
    HANDLE held = CreateFileW(inBed(L"Del\\locked\\node_modules\\b\\deep\\y.js"), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    HANDLE held2 = CreateFileW(inBed(L"Home\\Downloads\\busy-setup.exe"), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    MUST(held != INVALID_HANDLE_VALUE && held2 != INVALID_HANDLE_VALUE);
    testBin = 60000;
    sweep.phase = S_RUNS;
    runSweep(NULL);
    testBin = ~0ull;
    CloseHandle(held);
    CloseHandle(held2);

    ended(L"Del\\good\\node_modules", T_MOVED, L"");
    ended(L"Del\\fine\\node_modules", T_MOVED, L"");
    ended(L"Home\\Downloads\\sweep-setup.exe", T_MOVED, L"");
    ended(L"Del\\added\\node_modules", T_SKIPPED, L"added");
    ended(L"Del\\edited\\node_modules", T_SKIPPED, L"changed");
    ended(L"Del\\dated\\node_modules", T_SKIPPED, L"changed");
    ended(L"Del\\lost\\node_modules", T_SKIPPED, L"changed");
    MUST(tossed(L"Del\\gone\\node_modules")->state == T_SKIPPED && StrStrIW(tossed(L"Del\\gone\\node_modules")->reason, L"already gone"));
    ended(L"Del\\link\\node_modules", T_SKIPPED, L"link");
    ended(L"Del\\behind\\app\\node_modules", T_SKIPPED, L"link");
    ended(L"Del\\twin\\node_modules", T_SKIPPED, L"taken its place");
    ended(L"Del\\proof\\node_modules", T_SKIPPED, L"rule");
    ended(L"Del\\locked\\node_modules", T_SKIPPED, L"y.js is open");
    ended(L"Del\\large\\node_modules", T_SKIPPED, L"too large");
    ended(L"Home\\Downloads\\busy-setup.exe", T_SKIPPED, L"In use");
    MUST(tossed(files[2])->state == T_SKIPPED && there(files[2]));
    // Nothing that stayed lost anything, and nothing beside or behind it was touched.
    MUST(there(L"Del\\locked\\node_modules\\a\\x.js") && there(L"Del\\locked\\node_modules\\b\\deep\\y.js") && there(L"Del\\large\\node_modules\\a\\x.js") &&
         there(L"Del\\link\\real\\a\\x.js") && there(L"Del\\moved\\app\\node_modules\\a\\x.js") && there(L"Del\\twin\\node_modules\\a\\x.js") &&
         there(L"Del\\twin\\first\\a\\x.js") && there(L"Del\\good\\package.json") && there(L"Mine\\precious.txt"));
    endSweep();
    puts("OK removal: 3 moved to the Recycle Bin; 13 changed, replaced, linked, locked or too large ones skipped whole");

    // Stop keeps the rest.
    MUST(RemoveDirectoryW(inBed(L"Del\\link\\node_modules")) && RemoveDirectoryW(inBed(L"Del\\behind")));
    lookAgain();
    tickAll();
    MUST(!prepareSweep() && sweep.n > 20);
    U kept = sweep.n;
    sweep.phase = S_RUNS;
    sweep.stop_ = 1;
    runSweep(NULL);
    for (U i = 0; i < sweep.n; i++)
        MUST(sweep.item[i].state == T_SKIPPED && GetFileAttributesW(tossPath(sweep.item + i)) != INVALID_FILE_ATTRIBUTES);
    // Windows managed files never get a tick, so they are never in a review.
    for (U i = 0; i < sweep.n; i++)
        MUST(sweep.item[i].rule < R_MANAGED);
    // The guard says no when Windows would delete for good, and when the folder was swapped at the last moment.
    Toss *t = tossed(L"Del\\added\\node_modules");
    Guard g = {{&guardTable}, t};
    MUST(gPreDelete(&g.face, 0, NULL) == E_ABORT && g.noBin && !g.swapped);
    g.noBin = 0;
    MUST(gPreDelete(&g.face, TSF_DELETE_RECYCLE_IF_POSSIBLE, NULL) == S_OK);
    t->file.FileId.Identifier[0] ^= 1;
    MUST(SUCCEEDED(CoInitializeEx(NULL, COINIT_APARTMENTTHREADED)));
    MUST(FAILED(recycleOne(tossPath(t), &g)) && g.swapped && there(L"Del\\added\\node_modules\\a\\x.js"));
    CoUninitialize();
    endSweep();
    printf("OK stop keeps the other %u items, and the last guard refuses a permanent delete and a swapped folder\n", kept);

    // Once more without any trouble: what was skipped can be taken after a new scan.
    lookAgain();
    clean.find[findOf(entry(L"Del\\locked\\node_modules"))].ticked = 1;
    MUST(!prepareSweep() && sweep.n == 1);
    sweep.phase = S_RUNS;
    runSweep(NULL);
    ended(L"Del\\locked\\node_modules", T_MOVED, L"");
    endSweep();
    dropClean(&clean);
}

// The whole flow in a window: LumaBench --sweep <empty folder>. One phase per finished job.
static int sweepPhase;
static void sweepTestStart(const WCHAR *folder) {
    DWORD n = GetFullPathNameW(folder, len(bed), bed, NULL);
    MUST(n && n < 300 && PathIsDirectoryW(bed) && PathIsDirectoryEmptyW(bed));
    swprintf(dataHome, len(dataHome), L"%ls\\data", bed);
    putFolder(L"");
    cleanBed = _wcsdup(inBed(L""));
    cleanLeast = 1;
    for (int i = 0; i < 9; i++) {
        WCHAR s[40];
        swprintf(s, len(s), L"app-%d", i);
        project(s, 20000 - i * 1000);
    }
    plant(L"Del\\.git\\HEAD", 50, 0);
    plant(L"Home\\Downloads\\old-setup.exe", 30000, 200);
    plant(L"Windows.old\\Windows\\x.dll", 5000, 200);
    plant(L"Mine\\letter.docx", 5000, 0);
}
static U tidyRow(const WCHAR *tail) {
    U id = entry(tail);
    for (U i = 0; i < tidyCount; i++)
        if (tidy[i].kind == AT_ITEM && clean.find[tidy[i].find].id == id)
            return i;
    printf("not listed: %ls\n", tail);
    MUST(!"listed");
    return 0;
}
static void showAll(void) {
    drawNow();
    checkZones();
}
static void sweepSmoke(void) {
    static Q before;
    LONG_TEXT(s);
    switch (sweepPhase++) {
    case 0:
        MUST(!page && !clean.ready);
        setView(V_TREE);
        return;
    case 1:
        pressKey('5', CTRL, 0);
        MUST(view == V_CLEAN && busy); // The worker looks for suggestions.
        return;
    case 2: {
        { // Safe items are selected at the start, and nothing else. A choice of the user then stands.
            U safe = 0;
            for (U i = 0; i < clean.n; i++) {
                safe += clean.find[i].safe && removable(clean.find + i);
                MUST(clean.find[i].ticked == (clean.find[i].safe && removable(clean.find + i)));
            }
            MUST(clean.ready && clean.n == 11 && safe && safe < clean.n && ticks.count == safe && !tidyOwn);
            loseClean();
            MUST(cleanNow() && ticks.count == safe);
            run(CMD_UNTICK, 0);
            MUST(!ticks.count && tidyOwn);
            loseClean();
            MUST(cleanNow() && !ticks.count);
            setView(V_TREE);
            request(0);
            sweepPhase = 100;
            return;
        }
    }
    case 100: // Leaving and coming back does not select again. Asking for it does.
        setView(V_CLEAN);
        MUST(!ticks.count);
        run(CMD_TICK_SAFE, 0);
        MUST(ticks.count && !safeLeft());
        run(CMD_UNTICK, 0);
        sweepPhase = 3;
        {
        focusResults();
        MUST(focusKey == KEY(K_LIST, 4));
        showAll();
        MUST(findZone(KEY(K_CMD, CMD_REVIEW))->off && !findZone(KEY(K_CMD, RECYCLE_ITEMS)));
        pressKey(VK_HOME, 0, 0);
        MUST(tidyAt == 0 && tidy[0].kind == AT_HEAD);
        pressKey(VK_DOWN, 0, 0);
        MUST(tidy[tidyAt].kind == AT_ITEM && focusId == clean.find[tidy[tidyAt].find].id && !ticks.count);
        pickTidy(tidyRow(L"Windows.old"));
        U one = 0; // The tree is behind now, but the actions still reach what is chosen here.
        MUST(pickedCount == 1 && pickedIds(&one, 1) == 1 && one == entry(L"Windows.old"));
        pickTidy(1);
        pressKey(VK_SPACE, 0, 0);
        MUST(ticks.count == 1);
        pressKey(VK_SPACE, 0, 0);
        MUST(!ticks.count);
        // Neither Delete nor Ctrl+A does anything here.
        pressKey(VK_DELETE, 0, 0);
        pressKey(VK_DELETE, SHIFT, 0);
        pressKey('A', CTRL, 0);
        performSelection(RECYCLE_ITEMS);
        performSelection(ERASE_ITEMS);
        MUST(!modal() && !batch.ids && !ticks.count);
        U rows = tidyCount; // Five of nine, then the line for the rest.
        pressKey(VK_HOME, 0, 0);
        pressKey(VK_LEFT, 0, 0);
        MUST(tidyCount < rows);
        pressKey(VK_RIGHT, 0, 0);
        MUST(tidyCount == rows);
        openTidy(G_DEPS, 1);
        MUST(tidyCount == rows + 3);
        pressKey(VK_HOME, 0, 0);
        pressKey(VK_SPACE, 0, 0); // The whole category.
        MUST(ticks.count == 9);
        tickRow(tidyRow(L"Windows.old")); // Windows keeps this one.
        MUST(ticks.count == 9);
        U k = tidyRow(L"Del\\app-8\\node_modules");
        speak(findZone(KEY(K_LIST, 4)), s, CAP);
        tickRow(k);
        MUST(ticks.count == 8);
        showAll();
        speak(findZone(KEY(K_CLEAN, 1)), s, CAP);
        MUST(wcsstr(s, L"npm install") && wcsstr(s, L"Ticked"));
        // The menu offers the same, and never a delete.
        pickOnly(focusId = entry(L"Del\\app-8\\node_modules"));
        selectionMenu((POINT){300, 300});
        int add = 0;
        for (int i = 0; i < pop.count; i++) {
            add |= pop.item[i].cmd == CMD_TICK_THESE;
            MUST(pop.item[i].cmd != RECYCLE_ITEMS && pop.item[i].cmd != ERASE_ITEMS && pop.item[i].cmd != NATIVE_MENU);
        }
        MUST(add);
        cancelPopup();
        run(CMD_TICK_THESE, 0);
        MUST(ticks.count == 9);
        pickOnly(focusId = entry(L"Del\\app-8\\node_modules\\a\\x.js")); // A file inside stands for its folder.
        run(CMD_UNTICK_THESE, 0);
        MUST(ticks.count == 8 && bit(cleanWays, entry(L"Del")) && !bit(cleanWays, entry(L"Mine")));
        run(CMD_TICK_THESE, 0);
        MUST(ticks.count == 9);
        pickOnly(focusId = entry(L"Mine"));
        run(CMD_WHY_NOT, 0);
        MUST(pop.kind == P_NOTICE);
        showAll();
        cancelPopup();
        wcscpy(s, L"tree and map");
        setView(V_TREE);
        return;
    }
    case 3: { // Marks stay in the other views.
        int shown = 0;
        showAll();
        for (int i = 0; i < columnCount; i++)
            shown |= columns[i].id == C_CLEAN;
        MUST(shown && ticks.count == 9);
        setView(V_MAP);
        request(0); // Changing between these views needs no work, so ask for the next phase.
        return;
    }
    case 4:
        showAll();
        MUST(tileCount > 0 && showsClean());
        setView(V_CLEAN);
        request(0);
        return;
    case 5: // Ticks survive a refresh. The file moves every entry to another number.
        putFile(L"Del\\aaa.txt", 100);
        refreshNow();
        return;
    case 6:
        if (busy || waiting || refreshing || entry(L"Del\\aaa.txt") == ALL || !clean.ready) {
            sweepPhase--;
            if (!busy && !waiting && !refreshing)
                request(0);
            return;
        }
        MUST(ticks.count == 9 && clean.n == 11);
        tickRow(tidyRow(L"Home\\Downloads\\old-setup.exe"));
        MUST(ticks.count == 10);
        db.stale = 1; // A saved scan may be looked at only.
        run(CMD_REVIEW, 0);
        showAll();
        MUST(!modal() && !sweep.phase && findZone(KEY(K_CMD, CMD_REVIEW))->off);
        db.stale = 0;
        run(CMD_REVIEW, 0);
        MUST(pop.kind == P_REVIEW && sweep.phase == S_REVIEW && sweep.n == 10 && indexHeld());
        before = sweep.frees;
        MUST(before == ticks.frees && before > 0);
        showAll();
        for (int i = 0; i < 3; i++)
            pressKey(VK_NEXT, 0, 0);
        showAll();
        MUST(pop.item[pop.cur].cmd == CMD_SWEEP_END); // Enter means no.
        pressKey(VK_RETURN, 0, 0);
        MUST(!modal() && !sweep.phase && !indexHeld() && there(L"Del\\app-0\\node_modules") && ticks.count == 10);
        run(CMD_REVIEW, 0);
        pressKey(VK_ESCAPE, 0, 0);
        MUST(!modal() && !sweep.phase && there(L"Del\\app-0\\node_modules"));
        run(CMD_REVIEW, 0);
        putFile(L"Del\\app-3\\node_modules\\new.js", 10);
        pressKey(VK_TAB, 0, 0);
        MUST(pop.item[pop.cur].cmd == CMD_SWEEP_GO);
        pressKey(VK_RETURN, 0, 0);
        MUST(sweep.phase == S_RUNS && indexHeld() && pop.kind == P_REVIEW);
        showAll();
        return;
    case 7: { // The results, while the list is made again behind them.
        MUST(sweep.phase == S_DONE && pop.kind == P_REVIEW);
        MUST(!there(L"Del\\app-0\\node_modules") && !there(L"Home\\Downloads\\old-setup.exe") && there(L"Del\\app-3\\node_modules\\a\\x.js") && there(L"Mine\\letter.docx"));
        U moved = 0;
        for (U i = 0; i < sweep.n; i++)
            moved += sweep.item[i].state == T_MOVED;
        MUST(moved == 9 && cleanedItems == 9 && sweep.frees < before && cleanedSpace == sweep.frees);
        showAll();
        MUST(clean.ready && clean.n == 2 && ticks.count == 1);
        pressKey(VK_RETURN, 0, 0);
        MUST(!modal() && !sweep.phase);
        tryAdopt();
        return;
    }
    default:
        if (busy || again || waiting || refreshing || entry(L"Del\\app-3\\node_modules\\new.js") == ALL || !clean.ready) {
            MUST(sweepPhase++ < 60);
            if (!busy && !waiting && !refreshing)
                refreshNow();
            return;
        }
        MUST(clean.n == 2 && entry(L"Del\\app-0\\node_modules") == ALL);
        showAll();
        puts("OK window: keys, ticks, marks, refresh, review, removal and results");
        PostQuitMessage(0);
    }
}
static int cleanTest(const WCHAR *folder) {
    DWORD n = GetFullPathNameW(folder, len(bed), bed, NULL);
    if (!n || n > 300 || !PathIsDirectoryW(bed) || !PathIsDirectoryEmptyW(bed)) {
        puts("Give an existing, empty folder.");
        return 71;
    }
    swprintf(dataHome, len(dataHome), L"%ls\\data", bed);
    putFolder(L"");
    cleanBed = _wcsdup(inBed(L""));
    checkRules();
    checkProtected();
    checkSweep();
    puts("OK all cleanup checks");
    return 0;
}
