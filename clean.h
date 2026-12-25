// What Cleanup suggests. clean.blood finds project folders by the evidence around them. This part adds the places
// that Windows and well-known tools use, by their real location, and turns every match into words.
// Nothing here reads a file, except the 43-byte header of a cache tag. Finding is not deleting: sweep.h checks
// everything again on disk before it moves anything.
extern U lens_clues(U *, size_t, U *, size_t, char *, size_t, U *, size_t, BYTE *, size_t);
extern U lens_clean(U *, size_t, U *, size_t, char *, size_t, U *, size_t, BYTE *, size_t, BYTE *, size_t, BYTE *, size_t);
extern U lens_shuts(char *, size_t);
enum { // The same bits as in clean.blood.
    HAS_GIT = 1, HAS_PACKAGE = 16, HAS_NPM = 32, HAS_PNPM = 64, HAS_YARN = 128, HAS_BUN = 256, HAS_TAG = 1024,
    HAS_PYTHON = 4096, HAS_COMPOSER_LOCK = 1048576,
    HOLDS_GIT = 1, HOLDS_DISK = 2, HOLDS_PRIVATE = 4, HOLDS_DOCUMENT = 8, HOLDS_DATABASE = 16, HOLDS_SOURCE = 32,
    HOLDS_GAP = 64, HOLDS_PHOTO = 128,
    ZONE_SHUT = 250, ZONE_INSIDE, ZONE_SEALED, ZONE_REFUSED
};
enum { // Rules. The first ones are decided in clean.blood by number.
    R_NODE = 1, R_CARGO, R_WEB, R_VENV, R_PYCACHE, R_GRADLE, R_GRADLE_DIR, R_MAVEN, R_FLUTTER, R_CMAKE, R_TERRAFORM,
    R_OBJ, R_COMPOSER, R_UNITY, R_PODS, R_TAG, R_BIN, R_SAID, R_PROJECTS, // R_SAID: see said.h.
    R_KNOWN = 32,  // A cache at its known location.
    R_STRICT = 64, // The same, but refused when it holds documents, photos, databases or source code.
    R_MANAGED = 96 // Windows removes it. Shown only.
};
enum { G_BUILD, G_DEPS, G_PACKAGES, G_MODELS, G_BROWSER, G_APPS, G_SHADER, G_TEMP, G_CRASH, G_SETUP, G_WINDOWS, GROUPS };
static const struct {
    const WCHAR *name, *icon;
} groups[GROUPS] = {{L"Build output", L"\xe943"}, {L"Dependency folders", L"\xe8f1"}, {L"Package caches", L"\xe7b8"},
                    {L"Downloaded AI models", L"\xe945"}, {L"Browser caches", L"\xe774"}, {L"App caches", L"\xe71d"},
                    {L"Shader and thumbnail caches", L"\xe790"}, {L"Temporary files", L"\xe823"}, {L"Crash reports", L"\xe7ba"},
                    {L"Old installers in Downloads", L"\xe896"}, {L"Managed by Windows", L"\xe770"}};
typedef struct {
    int group, safe;
    const WCHAR *what, *why, *how, *beside, *inside; // beside and inside: a name that must still be there.
} Rule;
static const Rule rules[R_PROJECTS] = {
    [R_NODE] = {G_DEPS, 1, L"JavaScript packages", L"node_modules beside package.json", L"npm install", L"package.json"},
    [R_CARGO] = {G_BUILD, 1, L"Rust build output", L"target with built files beside Cargo.toml", L"cargo build", L"Cargo.toml"},
    [R_WEB] = {G_BUILD, 1, L"Web build output", L"A framework's build folder beside package.json", L"the next build", L"package.json"},
    [R_VENV] = {G_DEPS, 1, L"Python environment", L"Holds pyvenv.cfg, the mark of a virtual environment", L"python -m venv, then pip install", NULL, L"pyvenv.cfg"},
    [R_PYCACHE] = {G_BUILD, 1, L"Python cache", L"Python writes this next to the code it runs", L"the next run"},
    [R_GRADLE] = {G_BUILD, 1, L"Gradle build output", L"build beside a Gradle build file", L"gradle build", L"*.gradle*"},
    [R_GRADLE_DIR] = {G_BUILD, 1, L"Gradle project cache", L".gradle beside a Gradle build file", L"the next Gradle build", L"*.gradle*"},
    [R_MAVEN] = {G_BUILD, 1, L"Maven build output", L"target beside pom.xml", L"mvn package", L"pom.xml"},
    [R_FLUTTER] = {G_BUILD, 1, L"Flutter build output", L"Beside pubspec.yaml", L"flutter build", L"pubspec.yaml"},
    [R_CMAKE] = {G_BUILD, 1, L"CMake build folder", L"Holds CMakeCache.txt and no source project", L"cmake", NULL, L"CMakeCache.txt"},
    [R_TERRAFORM] = {G_DEPS, 0, L"Terraform providers", L".terraform beside .tf files. It also remembers the chosen workspace", L"terraform init", L"*.tf"},
    [R_OBJ] = {G_BUILD, 1, L".NET build output", L"obj beside a .NET project file", L"dotnet build", L"*.??proj"},
    [R_COMPOSER] = {G_DEPS, 1, L"PHP packages", L"vendor beside composer.json", L"composer install", L"composer.json"},
    [R_UNITY] = {G_BUILD, 1, L"Unity import cache", L"Library beside Assets and ProjectSettings", L"opening the project in Unity", L"ProjectSettings"},
    [R_PODS] = {G_DEPS, 1, L"CocoaPods packages", L"Pods beside a Podfile", L"pod install", L"Podfile"},
    [R_TAG] = {G_APPS, 0, L"Folder marked as a cache", L"The program that made it left a cache tag inside", NULL, NULL, L"CACHEDIR.TAG"},
    [R_BIN] = {G_BUILD, 0, L".NET build output", L"bin with Debug or Release beside a .NET project file", NULL, L"*.??proj"},
    [R_SAID] = {G_BUILD, 1, L"A folder you marked", L"You said that it can be made again", L"the tool that made it"},
};
enum { B_LOCAL, B_ROAM, B_LOW, B_HOME, B_DOWN, B_TEMP, B_WIN, B_DRIVE, BASES,
       E_NPM = BASES, E_CARGO, E_GOMOD, E_GOCACHE, E_NUGET, E_PIP, E_UV, E_HF, E_OLLAMA, E_GRADLE, E_YARN, E_PLAYWRIGHT, E_PNPM, E_END };
static const WCHAR *const variables[] = {L"npm_config_cache", L"CARGO_HOME", L"GOMODCACHE", L"GOCACHE", L"NUGET_PACKAGES", L"PIP_CACHE_DIR",
                                         L"UV_CACHE_DIR", L"HF_HOME", L"OLLAMA_MODELS", L"GRADLE_USER_HOME", L"YARN_CACHE_FOLDER",
                                         L"PLAYWRIGHT_BROWSERS_PATH", L"npm_config_store_dir"};
static const struct Known {
    int base;
    const WCHAR *path; // Below the base. A part may hold * and ?.
    int rule, safe, group, days; // days: only when nothing in it changed for so long.
    const WCHAR *what, *why, *how;
    const WCHAR *settings; // Windows-managed: the page that removes it.
} knowns[] = {
#define PACK(base, path, what, how) {base, path, R_KNOWN, 1, G_PACKAGES, 0, what, L"The known download cache of this tool", how, NULL}
#define LOOK(base, path, group, what, why) {base, path, R_KNOWN, 0, group, 0, what, why, NULL, NULL}
#define WEB_(base, path) {base, path, R_KNOWN, 1, G_BROWSER, 0, L"Browser cache", L"Copies of web pages. Logins, cookies and history are elsewhere", L"browsing again", NULL}
#define APP_(base, path) {base, path, R_KNOWN, 1, G_APPS, 0, L"App cache", L"The cache folder of an app built on Chromium", L"using the app again", NULL}
#define SHADE(base, path, what) {base, path, R_KNOWN, 1, G_SHADER, 0, what, L"The known location of this cache", L"using the app or game again", NULL}
#define KEEP_(base, path, what, why, page) {base, path, R_MANAGED, 0, G_WINDOWS, 0, what, why, NULL, page}
    PACK(B_LOCAL, L"npm-cache\\_cacache", L"npm cache", L"the next npm install"),
    PACK(E_NPM, L"_cacache", L"npm cache", L"the next npm install"),
    PACK(B_LOCAL, L"npm-cache\\_npx", L"npx cache", L"the next npx run"),
    PACK(B_LOCAL, L"pnpm\\store", L"pnpm store", L"the next pnpm install"),
    PACK(E_PNPM, L"v*", L"pnpm store", L"the next pnpm install"),
    PACK(B_DRIVE, L".pnpm-store", L"pnpm store", L"the next pnpm install"),
    PACK(B_LOCAL, L"pnpm-cache", L"pnpm cache", L"the next pnpm install"),
    PACK(B_LOCAL, L"Yarn\\Cache", L"Yarn cache", L"the next yarn install"),
    PACK(E_YARN, L"v*", L"Yarn cache", L"the next yarn install"),
    PACK(B_HOME, L".yarn\\berry\\cache", L"Yarn cache", L"the next yarn install"),
    PACK(B_HOME, L".bun\\install\\cache", L"Bun cache", L"the next bun install"),
    PACK(B_LOCAL, L"pip\\cache", L"pip cache", L"the next pip install"),
    PACK(E_PIP, L"http*", L"pip cache", L"the next pip install"),
    PACK(B_LOCAL, L"uv\\cache", L"uv cache", L"the next uv sync"),
    PACK(E_UV, L"archive-v*", L"uv cache", L"the next uv sync"),
    PACK(B_LOCAL, L"pypoetry\\Cache\\cache", L"Poetry cache", L"the next poetry install"),
    PACK(B_LOCAL, L"pypoetry\\Cache\\artifacts", L"Poetry cache", L"the next poetry install"),
    PACK(B_HOME, L".cargo\\registry", L"Cargo registry", L"the next cargo build"),
    PACK(E_CARGO, L"registry", L"Cargo registry", L"the next cargo build"),
    PACK(B_HOME, L"go\\pkg\\mod", L"Go module cache", L"the next go build"),
    PACK(E_GOMOD, L"cache", L"Go module cache", L"the next go build"),
    PACK(B_LOCAL, L"go-build", L"Go build cache", L"the next go build"),
    PACK(B_HOME, L".gradle\\caches", L"Gradle cache", L"the next Gradle build"),
    PACK(B_HOME, L".gradle\\wrapper\\dists", L"Gradle versions", L"the next Gradle build"),
    PACK(E_GRADLE, L"caches", L"Gradle cache", L"the next Gradle build"),
    LOOK(B_HOME, L".m2\\repository", G_PACKAGES, L"Maven repository", L"Mostly downloads, but it can hold packages that were only installed here"),
    PACK(B_HOME, L".nuget\\packages", L"NuGet packages", L"the next restore"),
    PACK(E_NUGET, L"*", L"NuGet package", L"the next restore"),
    PACK(B_LOCAL, L"NuGet\\v3-cache", L"NuGet cache", L"the next restore"),
    PACK(B_LOCAL, L"Composer\\files", L"Composer cache", L"the next composer install"),
    PACK(B_LOCAL, L"Composer\\repo", L"Composer cache", L"the next composer install"),
    PACK(B_LOCAL, L"Pub\\Cache\\hosted", L"Dart and Flutter packages", L"flutter pub get"),
    PACK(B_LOCAL, L"ms-playwright", L"Playwright browsers", L"npx playwright install"),
    PACK(E_PLAYWRIGHT, L"*-*", L"Playwright browser", L"npx playwright install"),
    PACK(B_HOME, L".cache\\puppeteer", L"Puppeteer browsers", L"the next npm install"),
    PACK(B_LOCAL, L"Cypress\\Cache", L"Cypress versions", L"npx cypress install"),
    PACK(B_LOCAL, L"electron\\Cache", L"Electron downloads", L"the next npm install"),
    PACK(B_LOCAL, L"electron-builder\\Cache", L"Electron builder downloads", L"the next build"),
    PACK(B_LOCAL, L"node-gyp\\Cache", L"node-gyp headers", L"the next native build"),
    PACK(B_LOCAL, L"deno\\npm", L"Deno cache", L"the next deno run"),
    PACK(B_LOCAL, L"deno\\deps", L"Deno cache", L"the next deno run"),
    PACK(B_LOCAL, L"deno\\gen", L"Deno cache", L"the next deno run"),
    PACK(B_LOCAL, L"vcpkg\\archives", L"vcpkg binary cache", L"the next vcpkg install"),
    PACK(B_HOME, L"scoop\\cache", L"Scoop downloads", L"the next scoop install"),
    LOOK(B_HOME, L"miniconda3\\pkgs", G_PACKAGES, L"Conda packages", L"Environments can share these files"),
    LOOK(B_HOME, L"anaconda3\\pkgs", G_PACKAGES, L"Conda packages", L"Environments can share these files"),
    PACK(B_LOCAL, L"ccache", L"ccache", L"the next build"),
    PACK(B_LOCAL, L"Mozilla\\sccache", L"sccache", L"the next build"),
    {B_LOCAL, L"JetBrains\\*\\caches", R_KNOWN, 1, G_APPS, 0, L"JetBrains IDE cache", L"The known cache folder of this IDE", L"opening the project again", NULL},

    {B_HOME, L".cache\\huggingface\\hub\\models--*", R_KNOWN, 1, G_MODELS, 0, L"Hugging Face model", L"One downloaded model in the Hugging Face cache", L"downloading it again", NULL},
    {B_HOME, L".cache\\huggingface\\hub\\datasets--*", R_KNOWN, 1, G_MODELS, 0, L"Hugging Face dataset", L"One downloaded dataset in the Hugging Face cache", L"downloading it again", NULL},
    {E_HF, L"hub\\models--*", R_KNOWN, 1, G_MODELS, 0, L"Hugging Face model", L"One downloaded model in the Hugging Face cache", L"downloading it again", NULL},
    LOOK(B_HOME, L".ollama\\models", G_MODELS, L"Ollama models", L"All models together. Models made on this PC cannot be downloaded again"),
    LOOK(E_OLLAMA, L"blobs", G_MODELS, L"Ollama models", L"All models together. Models made on this PC cannot be downloaded again"),
    LOOK(B_HOME, L".lmstudio\\models\\*\\*", G_MODELS, L"LM Studio model", L"One model. Models you added yourself cannot be downloaded again"),
    LOOK(B_HOME, L".cache\\lm-studio\\models\\*\\*", G_MODELS, L"LM Studio model", L"One model. Models you added yourself cannot be downloaded again"),
    LOOK(B_HOME, L".cache\\torch\\hub", G_MODELS, L"PyTorch Hub models", L"Models that PyTorch downloaded"),
    {B_HOME, L".cache\\whisper", R_KNOWN, 1, G_MODELS, 0, L"Whisper models", L"Speech models that Whisper downloaded", L"downloading them again", NULL},

#define CHROMIUM(base, home)                                                                                                    \
    WEB_(base, home L"\\*\\Cache\\Cache_Data"), WEB_(base, home L"\\*\\Code Cache"), WEB_(base, home L"\\*\\GPUCache"),          \
        LOOK(base, home L"\\*\\Service Worker\\CacheStorage", G_BROWSER, L"Offline data of websites",                            \
             L"Sites keep copies here for offline use, sometimes with your unsent work"),                                       \
        SHADE(base, home L"\\ShaderCache", L"Browser shader cache"), SHADE(base, home L"\\GrShaderCache", L"Browser shader cache"), \
        LOOK(base, home L"\\Crashpad\\reports", G_CRASH, L"Browser crash reports", L"Only useful for finding the cause of a crash")
    CHROMIUM(B_LOCAL, L"Google\\Chrome\\User Data"),
    CHROMIUM(B_LOCAL, L"Google\\Chrome Beta\\User Data"),
    CHROMIUM(B_LOCAL, L"Microsoft\\Edge\\User Data"),
    CHROMIUM(B_LOCAL, L"BraveSoftware\\Brave-Browser\\User Data"),
    CHROMIUM(B_LOCAL, L"Vivaldi\\User Data"),
    CHROMIUM(B_LOCAL, L"Chromium\\User Data"),
    WEB_(B_LOCAL, L"Opera Software\\*\\Cache\\Cache_Data"),
    WEB_(B_LOCAL, L"Mozilla\\Firefox\\Profiles\\*\\cache2"),
    WEB_(B_LOCAL, L"Mozilla\\Firefox\\Profiles\\*\\startupCache"),
    WEB_(B_LOCAL, L"Microsoft\\Windows\\INetCache\\IE"),
    APP_(B_ROAM, L"*\\Cache\\Cache_Data"),
    APP_(B_ROAM, L"*\\Code Cache"),
    APP_(B_ROAM, L"*\\GPUCache"),
    APP_(B_ROAM, L"*\\CachedData"),
    APP_(B_ROAM, L"*\\CachedExtensionVSIXs"),
    LOOK(B_ROAM, L"*\\Crashpad\\reports", G_CRASH, L"App crash reports", L"Only useful for finding the cause of a crash"),

    SHADE(B_LOCAL, L"D3DSCache", L"DirectX shader cache"),
    SHADE(B_LOCAL, L"NVIDIA\\DXCache", L"NVIDIA shader cache"),
    SHADE(B_LOCAL, L"NVIDIA\\GLCache", L"NVIDIA shader cache"),
    SHADE(B_LOW, L"NVIDIA\\PerDriverVersion\\DXCache", L"NVIDIA shader cache"),
    SHADE(B_LOCAL, L"AMD\\DxCache", L"AMD shader cache"),
    SHADE(B_LOCAL, L"AMD\\DxcCache", L"AMD shader cache"),
    SHADE(B_LOCAL, L"AMD\\VkCache", L"AMD shader cache"),
    SHADE(B_LOCAL, L"AMD\\GLCache", L"AMD shader cache"),
    SHADE(B_LOW, L"Intel\\ShaderCache", L"Intel shader cache"),
    SHADE(B_DRIVE, L"SteamLibrary\\steamapps\\shadercache", L"Steam shader cache"),
    SHADE(B_LOCAL, L"UnrealEngine\\Common\\DerivedDataCache", L"Unreal Engine cache"),
    {B_LOCAL, L"Microsoft\\Windows\\Explorer\\thumbcache_*.db", R_KNOWN, 1, G_SHADER, 0, L"Thumbnail cache", L"Small pictures of your files. Explorer usually has it open, then it is skipped", L"opening folders again", NULL},
    {B_LOCAL, L"Microsoft\\Windows\\Explorer\\iconcache_*.db", R_KNOWN, 1, G_SHADER, 0, L"Icon cache", L"Copies of icons. Explorer usually has it open, then it is skipped", L"opening folders again", NULL},

    LOOK(B_LOCAL, L"CrashDumps", G_CRASH, L"Crash dumps", L"Windows saved the memory of crashed apps here"),
    LOOK(B_LOCAL, L"Microsoft\\Windows\\WER\\ReportArchive", G_CRASH, L"Error reports", L"Reports that Windows already sent or closed"),
    LOOK(B_LOCAL, L"Microsoft\\Windows\\WER\\ReportQueue", G_CRASH, L"Error reports", L"Reports that wait to be sent"),
    {B_TEMP, L"*", R_STRICT, 0, G_TEMP, 7, L"Temporary item", L"In the Temp folder and not changed for a week", NULL, NULL},
#define SETUP(kind, what) {B_DOWN, kind, R_KNOWN, 0, G_SETUP, 90, what, L"An installer in Downloads, not changed for three months. It may not be offered anywhere now", NULL, NULL}
    SETUP(L"*.msi", L"Installer"), SETUP(L"*.msix", L"App package"), SETUP(L"*.msixbundle", L"App package"),
    SETUP(L"*.appx", L"App package"), SETUP(L"*setup*.exe", L"Installer"), SETUP(L"*install*.exe", L"Installer"),
    {B_HOME, L".cache\\*", R_STRICT, 0, G_APPS, 0, L"Tool cache", L"In the .cache folder, where tools keep what they can fetch again", NULL, NULL},

    KEEP_(B_DRIVE, L"Windows.old", L"Previous Windows version", L"Lets you go back to the version before the last upgrade", L"ms-settings:storagesense"),
    KEEP_(B_DRIVE, L"$WINDOWS.~BT", L"Windows upgrade files", L"Left by a Windows upgrade", L"ms-settings:storagesense"),
    KEEP_(B_DRIVE, L"$Windows.~WS", L"Windows upgrade files", L"Left by a Windows upgrade", L"ms-settings:storagesense"),
    KEEP_(B_DRIVE, L"$Recycle.Bin", L"Recycle Bin", L"What was deleted and can still be restored", L"ms-settings:storagesense"),
    KEEP_(B_WIN, L"SoftwareDistribution\\Download", L"Windows Update files", L"Updates that Windows downloaded", L"ms-settings:storagesense"),
    KEEP_(B_WIN, L"WinSxS", L"Windows component store", L"Windows needs most of this. Only Windows can tell what is old", L"ms-settings:storagesense"),
    KEEP_(B_WIN, L"Temp", L"Windows temporary files", L"Temporary files of Windows itself", L"ms-settings:storagesense"),
    KEEP_(B_WIN, L"Minidump", L"System crash dumps", L"Small records of blue screens", L"ms-settings:storagesense"),
    KEEP_(B_WIN, L"LiveKernelReports", L"System crash dumps", L"Records of driver problems", L"ms-settings:storagesense"),
    KEEP_(B_WIN, L"MEMORY.DMP", L"System memory dump", L"Memory saved at the last blue screen", L"ms-settings:storagesense"),
    KEEP_(B_WIN, L"ServiceProfiles\\NetworkService\\AppData\\Local\\Microsoft\\Windows\\DeliveryOptimization", L"Delivery Optimization files", L"Updates shared with other PCs", L"ms-settings:delivery-optimization"),
};

typedef struct {
    U id;
    short known; // Index into knowns, or -1 for a project rule.
    BYTE rule, group, safe, ticked, lock, mixed, loose; // lock: which package manager. mixed: holds documents or databases. loose: not in a Git checkout.
    Q disk;
} Find;
typedef struct {
    int ready, failed;
    Find *find;   // By category and size.
    U *byId, n;   // Indexes into find, by id.
    BYTE *state, *deep;
    Q sum[GROUPS], tiny[GROUPS]; // tiny: items below the limit for a row of their own.
    U count[GROUPS], tinies[GROUPS], entries;
    double ms;
} Clean;
static Clean clean, nextClean; // The worker fills nextClean. The window swaps it in when idle.
static Q cleanLeast = 1 << 20;
static WCHAR *cleanBed; // Stands in for the drive with the profile, for tests. Real system folders stay protected.

static void dropClean(Clean *c) {
    free(c->find);
    free(c->byId);
    free(c->state);
    free(c->deep);
    ZeroMemory(c, sizeof *c);
}
// Known folders -----------------------------------------------------------------------------
static int trimSlash(WCHAR *path) {
    size_t n = wcslen(path);
    while (n > 3 && path[n - 1] == '\\')
        path[--n] = 0;
    return n > 0;
}
static int basePath(int base, WCHAR *out, int cap) {
    static const WCHAR *beds[BASES] = {L"Home\\AppData\\Local", L"Home\\AppData\\Roaming", L"Home\\AppData\\LocalLow", L"Home",
                                       L"Home\\Downloads", L"Home\\AppData\\Local\\Temp", L"Windows", L""};
    static const GUID *ids[] = {&FOLDERID_LocalAppData, &FOLDERID_RoamingAppData, &FOLDERID_LocalAppDataLow, &FOLDERID_Profile, &FOLDERID_Downloads};
    *out = 0;
    if (cleanBed) {
        if (base >= BASES)
            return 0;
        swprintf(out, cap, *beds[base] ? L"%ls\\%ls" : L"%ls", cleanBed, beds[base]);
        return 1;
    }
    if (base <= B_DOWN) {
        PWSTR p = NULL;
        if (SUCCEEDED(SHGetKnownFolderPath(ids[base], KF_FLAG_DONT_VERIFY, NULL, &p)) && wcslen(p) < (size_t)cap)
            wcscpy(out, p);
        CoTaskMemFree(p);
    } else if (base == B_TEMP) {
        WCHAR brief[MAX_PATH + 2];
        DWORD n = GetTempPathW(len(brief), brief);
        if (!n || n >= len(brief) || !GetLongPathNameW(brief, out, cap))
            return *out = 0;
        trimSlash(out);
        const WCHAR *name = PathFindFileNameW(out);
        if (_wcsicmp(name, L"Temp") && _wcsicmp(name, L"tmp")) // A setting may point anywhere. Do not trust it alone.
            return *out = 0;
    } else if (base == B_WIN)
        GetSystemWindowsDirectoryW(out, cap);
    else if (base == B_DRIVE) // The drive that was scanned.
        lstrcpynW(out, db.root, min(cap, 4));
    else {
        DWORD n = GetEnvironmentVariableW(variables[base - BASES], out, cap);
        if (n >= (DWORD)cap || n < 4 || out[1] != ':' || out[2] != '\\')
            return *out = 0;
    }
    return trimSlash(out);
}
static int within_(const WCHAR *path, const WCHAR *top) { // Is path this folder or below it?
    size_t n = wcslen(top);
    while (n && top[n - 1] == '\\')
        n--;
    return n && !_wcsnicmp(path, top, n) && (!path[n] || path[n] == '\\');
}
// Folders that no rule may ever hand over, whatever the evidence says.
static int protectedPath(const WCHAR *path) {
    static const GUID *whole[] = {&FOLDERID_Windows, &FOLDERID_ProgramFiles, &FOLDERID_ProgramFilesX86, &FOLDERID_ProgramData};
    static const GUID *self[] = {&FOLDERID_Profile, &FOLDERID_UserProfiles, &FOLDERID_Public, &FOLDERID_Desktop, &FOLDERID_Documents, &FOLDERID_Pictures,
                                 &FOLDERID_Music, &FOLDERID_Videos, &FOLDERID_Downloads, &FOLDERID_LocalAppData, &FOLDERID_RoamingAppData,
                                 &FOLDERID_LocalAppDataLow, &FOLDERID_SkyDrive, &FOLDERID_SavedGames, &FOLDERID_Favorites, &FOLDERID_Contacts};
    WCHAR other[700];
    size_t n = wcslen(path);
    if (n < 4 || path[1] != ':' || path[2] != '\\')
        return 1;
    static const WCHAR *names[] = {L"Windows", L"Program Files", L"Program Files (x86)", L"ProgramData", L"System Volume Information",
                                   L"$Recycle.Bin", L"Recovery", L"Boot", L"EFI"};
    for (int i = 0; i < len(names); i++) { // On any drive.
        size_t m = wcslen(names[i]);
        if (!_wcsnicmp(path + 3, names[i], m) && (!path[3 + m] || path[3 + m] == '\\'))
            return 1;
    }
    for (int i = 0; i < len(whole) + len(self); i++) {
        PWSTR p = NULL;
        int hit = 0;
        if (SUCCEEDED(SHGetKnownFolderPath(i < len(whole) ? whole[i] : self[i - len(whole)], KF_FLAG_DONT_VERIFY, NULL, &p)) && p && *p)
            hit = within_(p, path) || (i < len(whole) && within_(path, p));
        CoTaskMemFree(p);
        if (hit)
            return 1;
    }
    if (GetModuleFileNameW(NULL, other, len(other)) < len(other) && within_(other, path))
        return 1; // Luma itself.
    return homeOf(other, len(other), L"") && (within_(other, path) || within_(path, other));
}

// Finding ------------------------------------------------------------------------------------
typedef struct {
    U id;
    int known;
} Seed;
static struct {
    Seed *list;
    U n, room;
    BYTE *state;
} seeds;
static int bySeed(const void *a, const void *b) { return ((Seed *)a)->id < ((Seed *)b)->id ? -1 : ((Seed *)a)->id > ((Seed *)b)->id; }
static int above(U id, U top) { // Is top a folder above id, or id itself?
    while (id > top)
        id = parentId(id);
    return id == top;
}
static void seedAt(U id, int k) {
    const struct Known *w = knowns + k;
    if (!id || seeds.state[id] || bit(removed, id))
        return;
    U t = clockNow();
    if (w->days && (!db.when[id] || t < db.when[id] || (t - db.when[id]) / 1440 < (U)w->days))
        return;
    for (U i = 0; i < seeds.n; i++) // What is named more exactly comes first in the table and stays.
        if (above(seeds.list[i].id, id))
            return;
    if (seeds.n == seeds.room) {
        Seed *more = realloc(seeds.list, (seeds.room = seeds.room ? 2 * seeds.room : 256) * sizeof(Seed));
        if (!more)
            return;
        seeds.list = more;
    }
    seeds.list[seeds.n++] = (Seed){id, k};
    seeds.state[id] = (BYTE)w->rule;
}
// One part of a path against a name, ignoring case.
static int fits(const WCHAR *name, const WCHAR *part) {
    return wcspbrk(part, L"*?") ? PathMatchSpecW(name, part) : !_wcsicmp(name, part);
}
static const WCHAR *cutPart(const WCHAR *path, WCHAR *part, int cap) {
    int n = 0;
    while (*path == '\\')
        path++;
    while (*path && *path != '\\') {
        if (n < cap - 1)
            part[n++] = *path;
        path++;
    }
    part[n] = 0;
    return path;
}
static void seedBelow(U id, const WCHAR *path, int k) {
    WCHAR part[300], name[1024];
    path = cutPart(path, part, len(part));
    if (!*part) {
        seedAt(id, k);
        return;
    }
    int more = *path != 0, exact = !wcspbrk(part, L"*?");
    CHILDREN(id, a, j) {
        if ((more && !(db.par[j] & DIR)) || (exact && db.off[j + 1] - db.off[j] < wcslen(part)))
            continue;
        if (itemName(j, name, len(name)) && fits(name, part)) {
            seedBelow(j, path, k);
            if (exact)
                return;
        }
    }
}
// The scan may start above the known place, or in the middle of the way to it.
static void seedKnown(int k) {
    static __declspec(thread) WCHAR whole[1400];
    WCHAR part[300], here[300];
    if (!basePath(knowns[k].base, whole, 1000))
        return;
    wcscat(whole, whole[wcslen(whole) - 1] == '\\' ? L"" : L"\\");
    wcscat(whole, knowns[k].path);
    const WCHAR *p = whole, *r = db.root;
    for (;;) {
        r = cutPart(r, here, len(here));
        if (!*here)
            break;
        p = cutPart(p, part, len(part));
        if (!*part || !fits(here, part))
            return;
    }
    while (*p == '\\')
        p++;
    if (*p)
        seedBelow(0, p, k);
}
// Does a path on disk still lie where this rule says?
static int knownStill(int k, const WCHAR *path) {
    WCHAR whole[1400], part[300], here[300];
    if (!basePath(knowns[k].base, whole, 1000))
        return 0;
    wcscat(whole, whole[wcslen(whole) - 1] == '\\' ? L"" : L"\\");
    wcscat(whole, knowns[k].path);
    const WCHAR *p = whole;
    for (;;) {
        path = cutPart(path, here, len(here));
        p = cutPart(p, part, len(part));
        if (!*here || !*part)
            return !*here && !*part;
        if (!fits(here, part))
            return 0;
    }
}
static int rootZone(void) {
    const WCHAR *r = db.root;
    WCHAR part[300];
    char u[900];
    int zone_ = 0;
    for (int i = 0;; i++) {
        r = cutPart(r, part, len(part));
        if (!*part)
            return zone_;
        int n = WideCharToMultiByte(CP_UTF8, 0, part, -1, u, sizeof u, NULL, NULL), wall = n > 1 ? lens_shuts(u, n - 1) : 0;
        if (wall == 3 || (wall == 2 && i == 1))
            return ZONE_SEALED;
        if (wall)
            zone_ = ZONE_SHUT;
    }
}
// Tools sign their cache tags. A file that only has the name proves nothing.
static int signedTag(const WCHAR *folder) {
    static const char want[] = "Signature: 8a477f597d28d172789f06886806bc55";
    WCHAR native[CAP + 40];
    char s[sizeof want] = {0};
    DWORD n = 0;
    if (wcslen(folder) > CAP - 40 || !nativePath(folder, native, CAP + 16))
        return 0;
    wcscat(native, L"\\CACHEDIR.TAG");
    HANDLE h = CreateFileW(native, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    int ok = ReadFile(h, s, sizeof want - 1, &n, NULL) && n == sizeof want - 1 && !memcmp(s, want, n);
    CloseHandle(h);
    return ok;
}
static int isRule(BYTE state) { return state && state < ZONE_SHUT; }
static const Find *sortingFinds;
static Q sortingSums[GROUPS];
static int byGroup(const void *a, const void *b) {
    const Find *x = a, *y = b;
    if (x->group != y->group) {
        if (x->group == G_WINDOWS || y->group == G_WINDOWS)
            return x->group == G_WINDOWS ? 1 : -1;
        Q p = sortingSums[x->group], q = sortingSums[y->group];
        return p != q ? p < q ? 1 : -1 : (int)x->group - (int)y->group;
    }
    return x->disk != y->disk ? x->disk < y->disk ? 1 : -1 : x->id < y->id ? -1 : 1;
}
static int byFindId(const void *a, const void *b) {
    U x = sortingFinds[*(U *)a].id, y = sortingFinds[*(U *)b].id;
    return x < y ? -1 : x > y;
}
static void sortClean(Clean *c) {
    memcpy(sortingSums, c->sum, sizeof sortingSums);
    qsort(c->find, c->n, sizeof(Find), byGroup);
    for (U i = 0; i < c->n; i++)
        c->byId[i] = i;
    sortingFinds = c->find;
    qsort(c->byId, c->n, sizeof(U), byFindId);
}
static int markedAbove(const Index *x, U id, const U *near_, U what) {
    for (;; id = x->par[id] & ~DIR) {
        if (near_[id] & what)
            return 1;
        if (!id)
            return 0;
    }
}
static void judge(const Index *x, Find *f, const U *near_, const BYTE *deep) { // grove.h also uses it, for one worktree.
    if (f->known >= 0) {
        f->safe = (BYTE)knowns[f->known].safe;
        f->group = (BYTE)knowns[f->known].group;
        return;
    }
    U id = f->id, up = x->par[id] & ~DIR;
    f->safe = (BYTE)rules[f->rule].safe;
    f->group = (BYTE)rules[f->rule].group;
    if (f->rule == R_NODE) { // A lock file here or in the workspace above says which versions come back.
        f->safe = 0;
        for (U p = up;; p = x->par[p] & ~DIR) {
            U lock = near_[p] & (HAS_NPM | HAS_PNPM | HAS_YARN | HAS_BUN);
            if (lock) {
                f->safe = 1;
                f->lock = lock & HAS_PNPM ? 2 : lock & HAS_YARN ? 3 : lock & HAS_BUN ? 4 : 1;
            }
            if (lock || !p || (near_[p] & HAS_GIT))
                break;
        }
    }
    if (f->rule == R_VENV)
        f->safe = (near_[up] & HAS_PYTHON) != 0;
    if (f->rule == R_COMPOSER)
        f->safe = (near_[up] & HAS_COMPOSER_LOCK) != 0;
    // Installed web apps ship their packages next to the same files. A checkout is the sign of a project.
    if ((f->rule == R_NODE || f->rule == R_COMPOSER) && f->safe && !markedAbove(x, up, near_, HAS_GIT))
        f->safe = 0, f->loose = 1;
    if (f->rule == R_CMAKE) {
        WCHAR name[300];
        nameIn(x, id, name, len(name));
        f->safe = StrStrIW(name, L"build") != NULL;
    }
    if (rules[f->rule].group == G_BUILD && (deep[id] & (HOLDS_DOCUMENT | HOLDS_DATABASE)))
        f->safe = 0, f->mixed = 1; // Somebody may have put these here.
}
static void findClean(Clean *c) {
    double t = now();
    WCHAR *path = malloc(CAP * sizeof(WCHAR));
    U *near_ = room(db.n * 4ull);
    ZeroMemory(c, sizeof *c);
    c->state = calloc(db.n, 1);
    c->deep = calloc(db.n, 1);
    c->failed = 1;
    c->entries = db.n;
    ZeroMemory(&seeds, sizeof seeds);
    seeds.state = c->state;
    if (!path || !near_ || !c->state || !c->deep || !db.spans)
        goto done;
    for (U i = 0; i < db.bads; i++)
        if (db.bad[i] < db.n)
            c->deep[db.bad[i]] = HOLDS_GAP;
    lens_clues(db.par, db.n, db.off, db.n + 1, db.pool, db.used, near_, db.n, c->deep, db.n);
    c->state[0] = near_[0] & HAS_GIT ? 0 : (BYTE)rootZone();
    for (int k = 0; k < len(knowns); k++)
        seedKnown(k);
    qsort(seeds.list, seeds.n, sizeof(Seed), bySeed);
    U most = lens_clean(db.par, db.n, db.off, db.n + 1, db.pool, db.used, near_, db.n, c->deep, db.n, removed,
                        removed ? (db.n + 7) / 8 : 0, c->state, db.n);
    if (!(c->find = malloc((most + 1ull) * sizeof(Find))) || !(c->byId = malloc((most + 1ull) * 4)))
        goto done;
    for (U i = 1; i < db.n && c->n < most; i++) {
        if (!isRule(c->state[i]))
            continue;
        Find f = {.id = i, .known = -1, .rule = c->state[i], .disk = db.disk[i]};
        if (f.rule >= R_KNOWN) {
            Seed want = {i}, *s = bsearch(&want, seeds.list, seeds.n, sizeof(Seed), bySeed);
            if (!s)
                continue;
            f.known = (short)s->known;
        }
        judge(&db, &f, near_, c->deep);
        if (!f.disk && f.group == G_WINDOWS)
            continue;
        if (f.rule == R_PYCACHE && !markedAbove(&db, i, near_, HAS_GIT | HAS_PYTHON)) { // Belongs to an installed Python.
            c->state[i] = ZONE_SHUT;
            continue;
        }
        if (!f.disk && (db.par[i] & DIR) && !db.files[i]) // An empty folder frees nothing.
            continue;
        if (f.rule < R_MANAGED && (!full(i, path) || protectedPath(path) || (f.rule == R_TAG && !signedTag(path)))) {
            c->state[i] = ZONE_SHUT;
            continue;
        }
        c->sum[f.group] += f.disk;
        c->count[f.group]++;
        if (f.disk < cleanLeast) {
            c->tiny[f.group] += f.disk;
            c->tinies[f.group]++;
            continue;
        }
        c->find[c->n++] = f;
    }
    sortClean(c);
    c->failed = 0;
done:
    release(near_);
    free(path);
    free(seeds.list);
    c->ready = !c->failed;
    c->ms = now() - t;
}
// The suggestion that this entry is, or is part of. -1 when it is none.
static int findOf(U id) {
    if (!clean.ready || id >= clean.entries)
        return -1;
    while (id && !isRule(clean.state[id])) {
        if (clean.state[id] != ZONE_INSIDE)
            return -1;
        id = parentId(id);
    }
    U lo = 0, hi = clean.n;
    while (lo < hi) {
        U mid = (lo + hi) / 2;
        if (clean.find[clean.byId[mid]].id < id)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo < clean.n && clean.find[clean.byId[lo]].id == id ? (int)clean.byId[lo] : -1;
}

// Words ---------------------------------------------------------------------------------------
static const WCHAR *whatIs(const Find *f) { return f->known >= 0 ? knowns[f->known].what : rules[f->rule].what; }
static const WCHAR *howBack(const Find *f) {
    static const WCHAR *installs[] = {L"npm install", L"npm install", L"pnpm install", L"yarn install", L"bun install"};
    return f->known >= 0 ? knowns[f->known].how : f->rule == R_NODE ? installs[f->lock] : rules[f->rule].how;
}
static void labelOf(const Find *f, WCHAR *out, int cap) {
    if (f->rule >= R_MANAGED)
        lstrcpynW(out, L"Windows removes this", cap);
    else if (f->safe)
        swprintf(out, cap, L"Can be recreated: %ls", howBack(f));
    else
        lstrcpynW(out, L"Needs a closer look", cap);
}
static void whyIs(const Find *f, WCHAR *out, int cap) {
    const WCHAR *why = f->known >= 0 ? knowns[f->known].why : rules[f->rule].why;
    const WCHAR *more = L"";
    if (f->mixed)
        more = L". It holds documents or databases";
    else if (f->loose)
        more = L". It is not in a Git checkout, so it may belong to an installed app";
    else if (f->rule == R_NODE && !f->safe)
        more = L", but no lock file says which versions come back";
    else if (f->rule == R_VENV && !f->safe)
        more = L". No list of its packages was found";
    else if (f->rule == R_COMPOSER && !f->safe)
        more = L", but there is no composer.lock";
    swprintf(out, cap, L"%ls%ls", why, more);
}
// Why an item is not suggested, in one or two sentences.
static void whyNot(U id, WCHAR *out, int cap) {
    WCHAR name[300];
    int at_ = findOf(id), folder = (db.par[id] & DIR) != 0;
    BYTE state = clean.state[id], deep = clean.deep[id];
    itemName(id, name, len(name));
    if (at_ >= 0) {
        WCHAR top[300];
        displayName(clean.find[at_].id, top, len(top));
        swprintf(out, cap, L"It is part of \x201c%.200ls\x201d, which is a suggestion. Cleanup handles that folder as a whole.", top);
        return;
    }
    if (isRule(state)) {
        lstrcpynW(out, L"It fits a rule, but it is smaller than 1 MiB. Cleanup only counts such items.", cap);
        return;
    }
    U inside = 0;
    for (U i = 0; folder && i < clean.n; i++)
        inside += above(clean.find[i].id, id);
    if (inside) {
        swprintf(out, cap, inside == 1 ? L"It holds 1 suggestion and other things. Only the suggestion itself can be ticked."
                                       : L"It holds %u suggestions and other things. Only the suggestions themselves can be ticked.", inside);
        return;
    }
    const WCHAR *held = deep & HOLDS_GIT ? L"Git data" : deep & HOLDS_DISK ? L"a virtual machine or disk image" : deep & HOLDS_PRIVATE ? L"logins, keys or other private data"
                        : state != ZONE_REFUSED ? NULL : deep & HOLDS_DOCUMENT ? L"documents" : deep & HOLDS_PHOTO ? L"photos or videos"
                        : deep & HOLDS_DATABASE ? L"databases" : L"source code";
    if (folder && (deep & HOLDS_GAP))
        lstrcpynW(out, L"Part of it could not be read, so Luma cannot tell what is in it.", cap);
    else if (folder && held)
        swprintf(out, cap, L"It holds %ls. Cleanup never suggests that.", held);
    else if (state == ZONE_SEALED || state == ZONE_REFUSED)
        lstrcpynW(out, L"It belongs to Windows, to an installed program or to the data of an app. There, Cleanup only suggests known caches.", cap);
    else if (folder && !_wcsicmp(name, L"node_modules"))
        lstrcpynW(out, L"There is no package.json beside it, or it belongs to an installed program. Then npm cannot bring it back.", cap);
    else if (folder && !_wcsicmp(name, L"target"))
        lstrcpynW(out, L"There is no Cargo.toml or pom.xml beside it, or nothing was built in it. The name alone proves nothing.", cap);
    else if (folder && (!_wcsicmp(name, L"build") || !_wcsicmp(name, L"bin") || !_wcsicmp(name, L"obj") || !_wcsicmp(name, L"vendor") || !_wcsicmp(name, L"dist")))
        lstrcpynW(out, L"No project file beside it says that a tool made it. The name alone proves nothing.", cap);
    else if (folder && (deep & (HOLDS_DOCUMENT | HOLDS_PHOTO | HOLDS_DATABASE | HOLDS_SOURCE)))
        swprintf(out, cap, L"No rule fits it, and it holds %ls.", deep & HOLDS_DOCUMENT ? L"documents" : deep & HOLDS_PHOTO ? L"photos or videos" : deep & HOLDS_DATABASE ? L"databases" : L"source code");
    else
        lstrcpynW(out, L"No rule fits it. Cleanup only suggests what a tool can make again, known caches, old temporary files and old installers.", cap);
}
