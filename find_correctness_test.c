// Deterministic native packed-search regressions. Pass a fresh scratch folder and a case name.
#include <assert.h>
#define LUMA_TEST 1
#define lens_run static unused_launch
#include "win.c"
#include <aclapi.h>

_Static_assert(sizeof(PackRow) == 21, "the packed row format is unchanged");

// The C fixture exercises the packed filters; Blood's unit tests cover quantity parsing.
Q lens_search_amount(const char *text, size_t bytes) {
    assert(bytes == 3 && !memcmp(text, "32b", bytes));
    return 32;
}
Q lens_search_age(const char *text, size_t bytes) {
    assert(!"fixture does not use age filters");
    return 0;
}

static PackView fixtureView;

static void fixturePath(const WCHAR *relative, WCHAR out[CAP]) {
    int n = swprintf(out, CAP, L"%ls\\%ls", findLogRoot, relative);
    assert(n > 0 && n < CAP);
}

static void directory(const WCHAR *relative) {
    WCHAR path[CAP], native[CAP + 16];
    fixturePath(relative, path);
    assert(nativePath(path, native, len(native)) && CreateDirectoryW(native, NULL));
}

static void fileSize(const WCHAR *relative, LONG bytes) {
    WCHAR path[CAP], native[CAP + 16];
    fixturePath(relative, path);
    assert(nativePath(path, native, len(native)));
    HANDLE file = CreateFileW(native, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    LARGE_INTEGER size = {.QuadPart = bytes};
    assert(file != INVALID_HANDLE_VALUE && SetFilePointerEx(file, size, NULL, FILE_BEGIN) && SetEndOfFile(file));
    assert(CloseHandle(file));
}

static void move(const WCHAR *from, const WCHAR *to) {
    WCHAR a[600], b[600];
    assert(swprintf(a, len(a), L"%ls\\%ls", findLogRoot, from) > 0);
    assert(swprintf(b, len(b), L"%ls\\%ls", findLogRoot, to) > 0);
    assert(MoveFileW(a, b));
}

static void removeEntry(const WCHAR *relative, int dir) {
    WCHAR path[CAP];
    fixturePath(relative, path);
    assert(dir ? RemoveDirectoryW(path) : DeleteFileW(path));
}

static void seed(void) {
    assert(!nativeIndexDrive(NULL));
}

static int updateFolder(const WCHAR *relative, int deep) {
    WCHAR path[CAP];
    fixturePath(relative, path);
    if (!*relative) wcscpy(path, findLogRoot);
    return nativeUpdateFolder(0, path, deep, &fixtureView);
}

static void hit(const WCHAR *query, int expected, const WCHAR *folderSuffix, Q size) {
    FindFilter filter = {0};
    FindAnchor anchor = {0};
    FindPage *page = calloc(1, sizeof(*page));
    assert(page);
    page->serial = findSerial;
    findParse(&filter, query);
    int ok = packReadDrive(page, &filter, 0, 1, 0, &anchor);
    int pass = ok && page->count == expected && page->total == (Q)expected;
    if (folderSuffix && page->count) {
        const WCHAR *folder = page->row[0].folder;
        size_t n = wcslen(folder), suffix = wcslen(folderSuffix);
        pass = pass && n >= suffix && !wcscmp(folder + n - suffix, folderSuffix);
    }
    if (size != UINT64_MAX) pass = pass && page->count == 1 && page->row[0].size == size;
    if (!pass)
        fwprintf(stderr, L"'%ls': ok=%d count=%d total=%llu expected=%d folder='%ls' size=%llu\n",
                 query, ok, page->count, page->total, expected,
                 page->count ? page->row[0].folder : L"", page->count ? page->row[0].size : 0);
    freeFindPage(page);
    if (!pass) exit(1);
}

typedef struct { DWORD action; const WCHAR *path; } TestNotice;

static void notify(const TestNotice *notices, U count) {
    _Alignas(DWORD) BYTE packet[4096] = {0};
    DWORD bytes = 0;
    for (U i = 0; i < count; i++) {
        DWORD chars = (DWORD)wcslen(notices[i].path);
        DWORD used = (offsetof(FILE_NOTIFY_INFORMATION, FileName) + chars * sizeof(WCHAR) + 3) & ~3u;
        assert(bytes + used <= sizeof(packet));
        FILE_NOTIFY_INFORMATION *record = (void *)(packet + bytes);
        record->Action = notices[i].action;
        record->FileNameLength = chars * sizeof(WCHAR);
        record->NextEntryOffset = i + 1 < count ? used : 0;
        wmemcpy(record->FileName, notices[i].path, chars);
        bytes += used;
    }
    assert(nativeNotifyFolders(0, packet, bytes, &fixtureView, NULL, NULL));
}

static void swapFolders(void) {
    directory(L"P");
    directory(L"P\\Left");
    directory(L"P\\Right");
    fileSize(L"P\\Left\\left-only.txt", 8);
    fileSize(L"P\\Right\\right-only.txt", 64);
    seed();
    move(L"P\\Left", L"P\\Temp");
    move(L"P\\Right", L"P\\Left");
    move(L"P\\Temp", L"P\\Right");
    const TestNotice notices[] = {
        {FILE_ACTION_RENAMED_OLD_NAME, L"P\\Left"}, {FILE_ACTION_RENAMED_NEW_NAME, L"P\\Temp"},
        {FILE_ACTION_RENAMED_OLD_NAME, L"P\\Right"}, {FILE_ACTION_RENAMED_NEW_NAME, L"P\\Left"},
        {FILE_ACTION_RENAMED_OLD_NAME, L"P\\Temp"}, {FILE_ACTION_RENAMED_NEW_NAME, L"P\\Right"}
    };
    notify(notices, len(notices));
    hit(L"left-only.txt", 1, L"\\P\\Right", 8);
    hit(L"right-only.txt", 1, L"\\P\\Left", 64);
    hit(L"type:dir left >32b", 1, L"\\P", 64);
    hit(L"type:dir right <32b", 1, L"\\P", 8);
}

static void folderSizes(int add) {
    directory(L"outer");
    if (!add) {
        directory(L"outer\\size-proof");
        fileSize(L"outer\\size-proof\\data.bin", 8);
    }
    seed();
    if (add) directory(L"outer\\size-proof");
    fileSize(L"outer\\size-proof\\data.bin", 64);
    assert(updateFolder(add ? L"outer" : L"outer\\size-proof", 0));
    for (int phase = 0; phase < 2; phase++) {
        hit(L"type:dir size-proof >32b", 1, L"\\outer", 64);
        hit(L"type:dir outer >32b", 1, L"\\files", 64);
        if (!phase) assert(nativeCompact(0, 0));
    }
    removeEntry(L"outer\\size-proof\\data.bin", 0);
    removeEntry(L"outer\\size-proof", 1);
    assert(updateFolder(L"outer", 0));
    hit(L"type:dir outer <32b", 1, L"\\files", 0);
}

static void nested(WCHAR *path, int depth) {
    while (depth--) {
        wcscat(path, L"\\a");
        directory(path);
    }
    wcscat(path, L"\\depth-proof.txt");
    fileSize(path, 13);
}

static void depthQuery(void) {
    WCHAR leaf[CAP] = L"start";
    directory(leaf);
    nested(leaf, 513);
    fileSize(L"depth-proof.txt", 9);
    seed();
    hit(L"depth-proof.txt", 2, NULL, UINT64_MAX);
    hit(L"path:start depth-proof.txt", 1, NULL, 13);
    fileSize(leaf, 21);
    *wcsrchr(leaf, '\\') = 0;
    assert(updateFolder(leaf, 0));
    hit(L"path:start depth-proof.txt", 1, NULL, 21);
    move(L"start", L"destination");
    assert(updateFolder(L"", 0));
    hit(L"path:destination depth-proof.txt", 1, NULL, 21);
    hit(L"path:start depth-proof.txt", 0, NULL, UINT64_MAX);
    assert(nativeCompact(0, 0));
    hit(L"depth-proof.txt", 2, NULL, UINT64_MAX);
}

static void compactLegacySizes(void) {
    directory(L"size-proof");
    fileSize(L"size-proof\\data.bin", 8);
    seed();
    fileSize(L"size-proof\\data.bin", 64);
    assert(packOpen(0, &fixtureView));
    const PackHeader *h = fixtureView.header;
    assert(!h->epoch && !h->generation && h->count == 3 && packParent(fixtureView.rows + 2) == 1);
    BYTE raw[sizeof(PackChange) + sizeof("data.bin")] = {0};
    PackChange *frame = (void *)raw;
    *frame = (PackChange){.magic = PACK_LOG_MAGIC, .bytes = sizeof(raw), .flags = PACK_LOG_PUT,
                         .sequence = 1, .size = 64, .id = 2, .parent = 1};
    memcpy(frame + 1, "data.bin", sizeof("data.bin"));
    frame->seal = packChangeSeal(frame);
    WCHAR path[660];
    packPath(0, path, len(path), L".changes");
    HANDLE log = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD bytes;
    assert(log != INVALID_HANDLE_VALUE && WriteFile(log, raw, sizeof(raw), &bytes, NULL) && bytes == sizeof(raw));
    assert(CloseHandle(log));
    hit(L"type:dir size-proof <32b", 1, NULL, 8);
    assert(nativeCompact(0, 0));
    hit(L"type:dir size-proof >32b", 1, NULL, 64);
}

static void typeTransitions(void) {
    directory(L"P");
    directory(L"P\\swap");
    fileSize(L"P\\swap\\old.txt", 8);
    fileSize(L"P\\second", 16);
    seed();
    removeEntry(L"P\\swap\\old.txt", 0);
    removeEntry(L"P\\swap", 1);
    fileSize(L"P\\swap", 32);
    removeEntry(L"P\\second", 0);
    directory(L"P\\second");
    fileSize(L"P\\second\\temporary.txt", 4);
    assert(updateFolder(L"P", 0));
    hit(L"type:file swap", 1, L"\\P", 32);
    hit(L"temporary.txt", 1, L"\\P\\second", 4);
    hit(L"old.txt", 0, NULL, UINT64_MAX);
    removeEntry(L"P\\swap", 0);
    directory(L"P\\swap");
    fileSize(L"P\\swap\\new.txt", 64);
    removeEntry(L"P\\second\\temporary.txt", 0);
    removeEntry(L"P\\second", 1);
    fileSize(L"P\\second", 24);
    assert(updateFolder(L"P", 0));
    for (int phase = 0; phase < 2; phase++) {
        hit(L"new.txt", 1, L"\\P\\swap", 64);
        hit(L"old.txt", 0, NULL, UINT64_MAX);
        hit(L"temporary.txt", 0, NULL, UINT64_MAX);
        hit(L"type:file second", 1, L"\\P", 24);
        if (!phase) assert(nativeCompact(0, 0));
    }
}

static void movedSubfolder(void) {
    directory(L"P");
    directory(L"P\\Source");
    directory(L"P\\Source\\Sub");
    fileSize(L"P\\Source\\sibling.txt", 8);
    fileSize(L"P\\Source\\Sub\\nested.txt", 9);
    seed();
    move(L"P\\Source", L"P\\Dest");
    fileSize(L"P\\Dest\\Sub\\nested.txt", 17);
    const TestNotice notices[] = {
        {FILE_ACTION_RENAMED_OLD_NAME, L"P\\Source"}, {FILE_ACTION_RENAMED_NEW_NAME, L"P\\Dest"},
        {FILE_ACTION_MODIFIED, L"P\\Dest\\Sub\\nested.txt"}
    };
    notify(notices, len(notices));
    hit(L"nested.txt", 1, L"\\P\\Dest\\Sub", 17);
    hit(L"sibling.txt", 1, L"\\P\\Dest", 8);
}

static int caseSensitive(const WCHAR *relative) {
    WCHAR path[CAP];
    fixturePath(relative, path);
    HANDLE folder = CreateFileW(path, FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    assert(folder != INVALID_HANDLE_VALUE);
    FILE_CASE_SENSITIVE_INFO mode = {.Flags = 1};
    int ok = SetFileInformationByHandle(folder, FileCaseSensitiveInfo, &mode, sizeof(mode));
    DWORD error = ok ? ERROR_SUCCESS : GetLastError();
    assert(CloseHandle(folder));
    if (!ok) printf("Case-sensitive directory setup failed with Win32 error %lu\n", error);
    return ok;
}

static int caseSiblings(void) {
    directory(L"base");
    if (!caseSensitive(L"base")) return 0;
    directory(L"base\\Cat");
    directory(L"base\\cat");
    fileSize(L"base\\Cat\\upper-original.txt", 8);
    fileSize(L"base\\cat\\lower-original.txt", 16);
    seed();
    directory(L"delta");
    if (!caseSensitive(L"delta")) return 0;
    directory(L"delta\\Cat");
    directory(L"delta\\cat");
    assert(updateFolder(L"", 0));
    fileSize(L"base\\Cat\\upper-base.txt", 24);
    fileSize(L"base\\cat\\lower-base.txt", 40);
    fileSize(L"delta\\Cat\\upper-delta.txt", 56);
    fileSize(L"delta\\cat\\lower-delta.txt", 72);
    const TestNotice notices[] = {
        {FILE_ACTION_MODIFIED, L"base\\Cat\\upper-base.txt"},
        {FILE_ACTION_MODIFIED, L"base\\cat\\lower-base.txt"},
        {FILE_ACTION_MODIFIED, L"delta\\Cat\\upper-delta.txt"},
        {FILE_ACTION_MODIFIED, L"delta\\cat\\lower-delta.txt"}
    };
    notify(notices, len(notices));
    hit(L"upper-base.txt", 1, L"\\base\\Cat", 24);
    hit(L"lower-base.txt", 1, L"\\base\\cat", 40);
    hit(L"upper-delta.txt", 1, L"\\delta\\Cat", 56);
    hit(L"lower-delta.txt", 1, L"\\delta\\cat", 72);
    return 1;
}

static void unreadableFolder(void) {
    directory(L"protected-later");
    fileSize(L"protected-later\\old.txt", 8);
    seed();
    WCHAR folder[CAP];
    fixturePath(L"protected-later", folder);
    HANDLE token;
    assert(OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token));
    _Alignas(TOKEN_USER) BYTE user[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE];
    DWORD bytes;
    assert(GetTokenInformation(token, TokenUser, user, sizeof(user), &bytes));
    assert(CloseHandle(token));
    PACL original, deny;
    PSECURITY_DESCRIPTOR descriptor;
    assert(GetNamedSecurityInfoW(folder, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION,
                                 NULL, NULL, &original, NULL, &descriptor) == ERROR_SUCCESS);
    EXPLICIT_ACCESSW entry = {.grfAccessPermissions = FILE_LIST_DIRECTORY, .grfAccessMode = DENY_ACCESS,
                             .grfInheritance = NO_INHERITANCE};
    BuildTrusteeWithSidW(&entry.Trustee, ((TOKEN_USER *)user)->User.Sid);
    assert(SetEntriesInAclW(1, &entry, original, &deny) == ERROR_SUCCESS);
    assert(SetNamedSecurityInfoW(folder, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION,
                                 NULL, NULL, deny, NULL) == ERROR_SUCCESS);
    DWORD attrs = GetFileAttributesW(folder);
    HANDLE denied = CreateFileW(folder, FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    DWORD deniedError = GetLastError();
    if (denied != INVALID_HANDLE_VALUE) CloseHandle(denied);
    int status = updateFolder(L"protected-later", 0);
    assert(SetNamedSecurityInfoW(folder, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION,
                                 NULL, NULL, original, NULL) == ERROR_SUCCESS);
    LocalFree(deny);
    LocalFree(descriptor);
    assert(attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY));
    assert(denied == INVALID_HANDLE_VALUE && deniedError == ERROR_ACCESS_DENIED);
    printf("Unreadable relist status %d\n", status);
    hit(L"old.txt", 0, NULL, UINT64_MAX);
    hit(L"type:dir protected-later <32b", 1, NULL, 0);
    assert(status == 2);
    assert(updateFolder(L"protected-later", 0) == 1);
    hit(L"old.txt", 1, L"\\protected-later", 8);
}

static void logCapacity(void) {
    directory(L"changes");
    seed();
    assert(packOpen(0, &fixtureView));
    for (int i = 0; i < 8; i++)
        assert(packLogAppend(0, fixtureView.header, PACK_LOG_DELETE, 200, 0, 0, 0, NULL));
    packTestLogLimit = 512;
    fileSize(L"changes\\small.txt", 4);
    assert(!updateFolder(L"changes", 0) && GetLastError() == ERROR_BUFFER_OVERFLOW);
    hit(L"small.txt", 0, NULL, UINT64_MAX);
    WCHAR folder[CAP];
    fixturePath(L"changes", folder);
    NativeNotices list = {0};
    assert(nativeNotifyPush(&list, folder, 0));
    assert(nativeApplyNotifications(0, &list, &fixtureView, NULL, NULL) && list.count == 1 && list.retryAt);
    assert(nativeCompact(0, 0));
    InterlockedIncrement(nativeSwapped);
    assert(nativeApplyNotifications(0, &list, &fixtureView, NULL, NULL) && !list.count);
    hit(L"small.txt", 1, L"\\changes", 4);
    assert(nativeCompact(0, 0));

    for (int i = 0; i < 16; i++) {
        WCHAR name[64];
        swprintf(name, len(name), L"changes\\large-%02d.txt", i);
        fileSize(name, i + 1);
    }
    assert(!updateFolder(L"changes", 0) && GetLastError() == ERROR_FILE_TOO_LARGE);
    hit(L"large-", 0, NULL, UINT64_MAX);
    assert(nativeNotifyPush(&list, folder, 0));
    assert(!nativeApplyNotifications(0, &list, &fixtureView, NULL, NULL) && !list.count && (findRecheck & 1));
    nativeClearNotices(&list);
    NativeReplay replay = {0};
    FindVolume volume = {0};
    assert(nativeRebuild(0, &volume, &fixtureView, &replay, 1));
    hit(L"large-15.txt", 1, L"\\changes", 16);
    hit(L"small.txt", 1, L"\\changes", 4);
}

static void notificationPressure(void) {
    enum { targets = 600, stride = 128 };
    BYTE *packet = calloc(targets, stride);
    assert(packet);
    for (int i = 0; i < targets; i++) {
        FILE_NOTIFY_INFORMATION *record = (void *)(packet + i * stride);
        int chars = swprintf(record->FileName, (stride - offsetof(FILE_NOTIFY_INFORMATION, FileName)) / sizeof(WCHAR),
                             L"parent-%03d\\file.bin", i);
        assert(chars > 0);
        record->FileNameLength = chars * sizeof(WCHAR);
        record->NextEntryOffset = i + 1 < targets ? stride : 0;
        record->Action = FILE_ACTION_REMOVED;
    }
    seed();
    NativeNotices list = {0};
    assert(nativeQueueNotifications(0, packet, targets * stride, &list, NULL));
    assert(nativeQueueNotifications(0, packet + (targets - 1) * stride, stride, &list, NULL));
    assert(list.count == targets);
    while (list.count) assert(nativeApplyNotifications(0, &list, &fixtureView, NULL, NULL));
    nativeClearNotices(&list);
    free(packet);
}

static void added(NativeNotices *list, const WCHAR *path, int chars) {
    FILE_NOTIFY_INFORMATION *record = calloc(1, sizeof(*record) + (chars + 2) * sizeof(WCHAR));
    assert(record);
    record->Action = FILE_ACTION_ADDED;
    record->FileNameLength = chars * sizeof(WCHAR);
    memcpy(record->FileName, path, record->FileNameLength);
    DWORD bytes = (offsetof(FILE_NOTIFY_INFORMATION, FileName) + record->FileNameLength + 3) & ~3u;
    assert(nativeQueueNotifications(0, (BYTE *)record, bytes, list, NULL));
    free(record);
}

// Unpacking an archive reports every new folder. Reading the first one with everything below it must settle the rest,
// without touching a neighbour whose name only begins the same way. Folders that share their name with many others, at
// any depth, must be found at once.
static void nestedBurst(void) {
    enum { depth = 400, trees = 6 };
    directory(L"start-0-next");
    seed();
    double took = 0;
    for (int tree_ = 0; tree_ < trees; tree_++) {
        NativeNotices list = {0};
        WCHAR leaf[CAP], neighbour[60], query[60];
        swprintf(leaf, len(leaf), L"start-%d", tree_);
        swprintf(neighbour, len(neighbour), L"start-0-next\\neighbour-%d.txt", tree_);
        directory(leaf);
        nested(leaf, depth);
        fileSize(neighbour, 5);
        added(&list, neighbour, (int)wcslen(neighbour));
        for (const WCHAR *end = leaf;; end++) {
            if (*end && *end != '\\') continue;
            added(&list, leaf, (int)(end - leaf));
            if (!*end) break;
        }
        assert(list.count > depth);
        int turns = 0;
        double start = now();
        for (; list.count; turns++) assert(nativeApplyNotifications(0, &list, &fixtureView, NULL, NULL));
        while (nativeBranches[0].count) assert(nativeApplyBranches(0, &fixtureView, NULL, NULL));
        took += now() - start;
        assert(!list.pathBytes && turns <= 6);
        nativeClearNotices(&list);
        swprintf(query, len(query), L"path:start-%d depth-proof.txt", tree_);
        hit(query, 1, NULL, 13);
        hit(wcschr(neighbour, '\\') + 1, 1, L"\\start-0-next", 5);
    }
    wprintf(L"%d nested folders in %.0f ms\n", depth * trees, took);
    assert(took < 5000);
}

// A large new branch is read a part at a time. What changes meanwhile, even inside it, must not wait for the rest.
static void largeBranch(void) {
    enum { folders = 300 };
    WCHAR path[CAP];
    directory(L"small");
    seed();
    directory(L"large");
    for (int i = 0; i < folders; i++) {
        swprintf(path, len(path), L"large\\part-%03d", i);
        directory(path);
        wcscat(path, L"\\inner");
        directory(path);
        swprintf(path, len(path), L"large\\part-%03d\\inner\\branch-%03d.bin", i, i);
        fileSize(path, 7);
    }
    fileSize(L"small\\outside.txt", 5);
    nativeSlice = -1000; // Every slice ends after one folder.
    NativeNotices list = {0};
    added(&list, L"large", 5);
    added(&list, L"small\\outside.txt", 17);
    added(&list, L"large\\part-150\\inner\\branch-150.bin", 35);
    while (list.count) assert(nativeApplyNotifications(0, &list, &fixtureView, NULL, NULL));
    assert(nativeBranches[0].count > folders / 2);
    hit(L"outside.txt", 1, L"\\small", 5);
    hit(L"branch-150.bin", 1, L"\\large\\part-150\\inner", 7);
    while (nativeBranches[0].count) assert(nativeApplyBranches(0, &fixtureView, NULL, NULL));
    FindFilter filter = {0};
    FindAnchor anchor = {0};
    FindPage *page = calloc(1, sizeof(*page));
    assert(page);
    page->serial = findSerial;
    findParse(&filter, L"branch- ext:bin");
    assert(packReadDrive(page, &filter, 0, 1, 0, &anchor) && page->total == folders);
    freeFindPage(page);
    hit(L"folder: large", 1, NULL, folders * 7);
    nativeClearNotices(&list);
    nativeSlice = 100;
}

int wmain(int argc, WCHAR **argv) {
    assert(argc == 3);
    assert(QueryPerformanceFrequency(&hz));
    assert(findLogHome(argv[1]));
    if (!wcscmp(argv[2], L"swap")) swapFolders();
    else if (!wcscmp(argv[2], L"size-edit")) folderSizes(0);
    else if (!wcscmp(argv[2], L"size-add")) folderSizes(1);
    else if (!wcscmp(argv[2], L"depth-query")) depthQuery();
    else if (!wcscmp(argv[2], L"compact-legacy")) compactLegacySizes();
    else if (!wcscmp(argv[2], L"type")) typeTransitions();
    else if (!wcscmp(argv[2], L"moved-subfolder")) movedSubfolder();
    else if (!wcscmp(argv[2], L"case-siblings")) {
        if (!caseSiblings()) return 77;
    } else if (!wcscmp(argv[2], L"unreadable")) unreadableFolder();
    else if (!wcscmp(argv[2], L"log-capacity")) logCapacity();
    else if (!wcscmp(argv[2], L"notification-pressure")) notificationPressure();
    else if (!wcscmp(argv[2], L"nested-burst")) nestedBurst();
    else if (!wcscmp(argv[2], L"large-branch")) largeBranch();
    else assert(!"unknown case");
    packClose(&fixtureView);
    packClose(packViews);
    wprintf(L"PASS %ls\n", argv[2]);
    return 0;
}
