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
    puts("OK all cleanup checks");
    return 0;
}
