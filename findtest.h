#ifdef LUMA_TEST
static unsigned findPackImport(const WCHAR *source, const WCHAR *target) {
    WCHAR home[600];
    DWORD sourceLength = GetFullPathNameW(source, len(home), home, NULL);
    DWORD targetLength = GetFullPathNameW(target, len(findHome), findHome, NULL);
    if (!sourceLength || sourceLength >= len(home) || !targetLength || targetLength >= len(findHome) ||
        !makeFolder(findHome)) return 111;
    int count = 0;
    for (int drive = 0; drive < 26; drive++) {
        WCHAR path[660];
        swprintf(path, len(path), L"%ls\\%c.sqlite", home, 'A' + drive);
        if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) continue;
        packPath(drive, path, len(path), L".changes");
        if (GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES) return 111;
        packPath(drive, path, len(path), L".packed");
        if (GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES) {
            PackView previous = {0};
            int ok = packOpen(drive, &previous) && !previous.header->epoch && !previous.header->generation;
            packClose(&previous);
            if (!ok) return 111;
        }
        double started = now();
        sqlite3 *s = findOpenAt(home, drive, 0);
        int ok = s && packExport(drive, s, 1);
        sqlite3_close(s);
        if (!ok) return 111;
        PackView view = {0};
        if (!packOpen(drive, &view)) return 111;
        printf("imported,%c,%u,%llu,%.1f\n", 'A' + drive, view.header->count, view.header->bytes, now() - started);
        fflush(stdout);
        packClose(&view);
        count++;
    }
    return count ? 0 : 111;
}
static unsigned findPackSeed(const WCHAR *folder) {
    if (wcslen(folder) >= len(findHome))
        return 98;
    wcscpy(findHome, folder);
    for (int i = 0; i < 26; i++) {
        WCHAR path[660];
        packPath(i, path, len(path), L".sqlite");
        if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES)
            continue;
        double at = now();
        sqlite3 *s = findOpen(i, 1);
        if (!s || !packTrack(s) || !packPublish(i, s)) {
            sqlite3_close(s);
            return 99;
        }
        sqlite3_close(s);
        packPath(i, path, len(path), L".packed");
        WIN32_FILE_ATTRIBUTE_DATA data;
        if (!GetFileAttributesExW(path, GetFileExInfoStandard, &data))
            return 99;
        printf("%c packed in %.1f ms, %llu bytes\n", 'A' + i, now() - at,
               ((Q)data.nFileSizeHigh << 32) | data.nFileSizeLow);
        fflush(stdout);
    }
    return 0;
}
static unsigned findProbeDrive(const WCHAR *root) {
    if (wcslen(root) != 3 || root[0] < 'A' || root[0] > 'Z' || root[1] != ':' || root[2] != '\\')
        return 97;
    WCHAR native[16];
    if (!nativePath(root, native, len(native)))
        return 97;
    double start = now();
    printf("%lc: opening root\n", root[0]);
    fflush(stdout);
    HANDLE h = CreateFileW(native, FILE_LIST_DIRECTORY,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    DWORD openError = h == INVALID_HANDLE_VALUE ? GetLastError() : 0;
    printf("open %.1f ms, error %lu\n", now() - start, openError);
    fflush(stdout);
    if (h == INVALID_HANDLE_VALUE)
        return 97;
    BYTE buffer[65536] __attribute__((aligned(8)));
    start = now();
    int ok = GetFileInformationByHandleEx(h, FileFullDirectoryRestartInfo, buffer, sizeof(buffer));
    DWORD readError = ok ? 0 : GetLastError();
    printf("first listing %.1f ms, error %lu\n", now() - start, readError);
    CloseHandle(h);
    return ok ? 0 : 97;
}
static int findCheckQuery(int drive, const WCHAR *query, int order, int expected, const WCHAR *first) {
    FindFilter filter = {0};
    FindAnchor anchor = {0};
    FindPage page = {0};
    findParse(&filter, query);
    findReadDrive(&page, &filter, drive, order, 0, &anchor);
    int ok = !page.error && (expected < 0 || page.count == expected) &&
             (!first || (page.count && !wcscmp(page.row[0].name, first)));
    if (!ok)
        fwprintf(stderr, L"Search check '%ls': got %d expected %d, first '%ls', error %d\n",
                 query, page.count, expected, page.count ? page.row[0].name : L"", page.error);
    for (int i = 0; i < page.count; i++) {
        free(page.row[i].name);
        free(page.row[i].folder);
    }
    return ok;
}
static int findCheckPack(int drive, const WCHAR *query, int expected, const WCHAR *first) {
    FindFilter filter = {0};
    FindAnchor anchor = {0};
    FindPage *page = calloc(1, sizeof(*page));
    if (!page)
        return 0;
    page->serial = findSerial;
    findParse(&filter, query);
    int ok = packReadDrive(page, &filter, drive, 0, 0, &anchor) && !page->error &&
             page->count == min(expected, FIND_PAGE) && page->total == (Q)expected &&
             (!first || (page->count && !wcscmp(page->row[0].name, first)));
    if (!ok)
        fwprintf(stderr, L"Packed check '%ls': got %d expected %d, total %llu\n",
                 query, page->count, expected, page->total);
    freeFindPage(page);
    return ok;
}
static unsigned findCheck(const WCHAR *folder) {
    WCHAR fixture[600], photos[620], path[660];
    if (!GetFullPathNameW(folder, len(fixture), fixture, NULL) || wcslen(fixture) > 480 ||
        !makeFolder(fixture))
        return 81;
    swprintf(findHome, len(findHome), L"%ls\\index", fixture);
    swprintf(photos, len(photos), L"%ls\\photos", fixture);
    if (!CreateDirectoryW(findHome, NULL) || !CreateDirectoryW(photos, NULL))
        return 82;
    static const WCHAR *const names[] = {L"cat.pdf", L"cathedral.docx", L"tabby-cat.jpg", L"تقرير-صورة.jpg",
                                         L"before.txt", L"École.txt", L"emoji-\U0001f431.txt",
                                         L"longext.abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyz"};
    for (int i = 0; i < len(names); i++) {
        swprintf(path, len(path), L"%ls\\%ls", photos, names[i]);
        HANDLE h = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h == INVALID_HANDLE_VALUE)
            return 83;
        DWORD got = 0;
        if (!WriteFile(h, "file", 4, &got, NULL) || got != 4) {
            CloseHandle(h);
            return 83;
        }
        CloseHandle(h);
    }
    static const WCHAR *const ranked[] = {L"studio-plan", L"StudioPlan", L"Studio.plan.notes", L"archived studio plan"};
    for (int i = 0; i < len(ranked); i++) {
        swprintf(path, len(path), L"%ls\\%ls", photos, ranked[i]);
        if (!CreateDirectoryW(path, NULL))
            return 83;
    }
    sqlite3 *s = findOpen(0, 1);
    FindBuild b = {0};
    int ok = s && findBeginBuild(&b, s) && findSQL(s, "BEGIN") &&
             findSaveItem(&b, 0, fixture, fixture, 1, 0, 0) && findWalk(&b, 0) &&
             findSQL(s, "COMMIT");
    findEndBuild(&b);
    sqlite3_close(s);
    if (!ok || !findCheckQuery(0, L"cat.pdf", 0, 1, L"cat.pdf") ||
        !findCheckQuery(0, L"cat", 0, 3, L"cat.pdf") ||
        !findCheckQuery(0, L"cathedral ext:pdf;docx", 0, 1, L"cathedral.docx") ||
        !findCheckQuery(0, L"folder: photos", 0, 1, L"photos") ||
        !findCheckQuery(0, L"pic: صورة", 0, 1, L"تقرير-صورة.jpg") ||
        !findCheckQuery(0, L"ÉCOLE", 0, 1, L"École.txt") ||
        !findCheckQuery(0, L"emoji-?.txt", 0, 1, L"emoji-\U0001f431.txt") ||
        !findCheckQuery(0, L">3b newer:1d doc:", 1, 5, NULL) ||
        !findCheckQuery(0, L"path:photos jpg tabby", 0, 1, L"tabby-cat.jpg") ||
        !findCheckQuery(0, L"\\photos\\cat", 0, 2, L"cat.pdf") ||
        !findCheckQuery(0, L"\\photos\\", 0, 12, NULL) ||
        !findCheckQuery(0, L"folder: studio plan", 0, 4, L"studio-plan") ||
        !findCheckQuery(0, L"folder: studio plan -studio-plan", 0, 3, L"StudioPlan") ||
        !findCheckQuery(0, L"ext:pdf", 0, 1, L"cat.pdf") ||
        !findCheckQuery(0, L"nonesuch-97ZZ45", 0, 0, NULL))
        return 84;
    if (fileNameMark(L"sheet.xlsx", 0) != FILE_MARK_SHEET ||
        fileNameMark(L"sample.docx", 0) != FILE_MARK_WORD ||
        fileNameMark(L"picture.png", 0) != FILE_MARK_PICTURE ||
        fileNameMark(L"sample.pdf", 1) != FILE_MARK_FOLDER)
        return 84;
    swprintf(path, len(path), L"%ls\\before.txt", photos);
    WCHAR next[660];
    swprintf(next, len(next), L"%ls\\after.txt", photos);
    if (!MoveFileW(path, next))
        return 85;
    s = findOpen(0, 1);
    b = (FindBuild){0};
    ok = s && findBeginBuild(&b, s) && findSQL(s, "BEGIN; UPDATE entry SET stamp=-1 WHERE name='photos';") &&
         findWalk(&b, 0) && findSQL(s, "COMMIT;");
    findEndBuild(&b);
    sqlite3_close(s);
    if (!ok || !findCheckQuery(0, L"before", 0, 0, NULL) || !findCheckQuery(0, L"after", 0, 1, L"after.txt"))
        return 86;
    // The indexed folder must be updated even if the rest of its volume is still building.
    int drive = towupper(fixture[0]) - L'A';
    if (drive < 0 || drive >= 26)
        return 87;
    s = findOpen(drive, 1);
    b = (FindBuild){0};
    ok = s && findBeginBuild(&b, s) && findSQL(s, "BEGIN; DELETE FROM volume; INSERT INTO volume VALUES(1);");
    if (ok && drive != 0)
        ok = findSaveItem(&b, 0, fixture, fixture, 1, 0, 0) && findWalk(&b, 0);
    ok = ok && findSQL(s, "COMMIT;");
    findEndBuild(&b);
    sqlite3_close(s);
    swprintf(path, len(path), L"%ls\\live-create.txt", photos);
    HANDLE file = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (!ok || file == INVALID_HANDLE_VALUE)
        return 87;
    CloseHandle(file);
    DWORD packet[340] = {0};
    FILE_NOTIFY_INFORMATION *event = (void *)packet;
    event->Action = FILE_ACTION_ADDED;
    event->FileNameLength = (DWORD)(wcslen(path + 3) * sizeof(WCHAR));
    memcpy(event->FileName, path + 3, event->FileNameLength);
    FindVolume building = {.volume = 1, .cold = 1};
    if (findApply(drive, &building, (BYTE *)packet,
                  offsetof(FILE_NOTIFY_INFORMATION, FileName) + event->FileNameLength) != 1 ||
        !findCheckQuery(drive, L"live-create.txt", 0, 1, L"live-create.txt"))
        return 88;
    WCHAR subtree[660];
    swprintf(subtree, len(subtree), L"%ls\\new-subtree", photos);
    if (!CreateDirectoryW(subtree, NULL))
        return 89;
    swprintf(path, len(path), L"%ls\\moved-child.txt", subtree);
    file = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE)
        return 89;
    CloseHandle(file);
    event->FileNameLength = (DWORD)(wcslen(subtree + 3) * sizeof(WCHAR));
    memcpy(event->FileName, subtree + 3, event->FileNameLength);
    building.stage = FIND_SYNC_SWEEP;
    // The sweep has already advanced past the newly discovered subtree.
    building.cursor = INT64_MAX;
    if (findApply(drive, &building, (BYTE *)packet,
                  offsetof(FILE_NOTIFY_INFORMATION, FileName) + event->FileNameLength) != 1 ||
        findSync(drive, &building) == FIND_ERROR ||
        !findCheckQuery(drive, L"moved-child.txt", 0, 1, L"moved-child.txt"))
        return 90;
    findTestRoots[drive] = fixture;
    s = findOpen(drive, 1);
    ok = s && packTrack(s) && packPublish(drive, s);
    sqlite3_close(s);
    if (!ok ||
        !findCheckPack(drive, L"cat", 3, L"cat.pdf") ||
        !findCheckPack(drive, L"ÉCOLE", 1, L"École.txt") ||
        !findCheckPack(drive, L"pic: صورة", 1, L"تقرير-صورة.jpg") ||
        !findCheckPack(drive, L"emoji-?.txt", 1, L"emoji-\U0001f431.txt") ||
        !findCheckPack(drive, L"longext", 1, L"longext.abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyz") ||
        !findCheckPack(drive, L"folder: studio plan -studio-plan", 3, L"StudioPlan") ||
        !findCheckPack(drive, L"\\photos\\cat", 2, L"cat.pdf") ||
        !findCheckPack(drive, L"ext:pdf;docx >3b", 2, NULL) ||
        !findCheckPack(drive, L"moved-child.txt", 1, L"moved-child.txt"))
        return 94;
    s = findOpen(drive, 1);
    sqlite3_stmt *parent = findPrepare(s, "SELECT id FROM entry WHERE path=?;");
    findBind(parent, 1, photos);
    sqlite3_int64 folderId = sqlite3_step(parent) == SQLITE_ROW ? sqlite3_column_int64(parent, 0) : 0;
    sqlite3_finalize(parent);
    b = (FindBuild){0};
    ok = folderId && findBeginBuild(&b, s) && findSQL(s, "BEGIN;") &&
         findSaveItem(&b, folderId, L"cat.pdf", NULL, 0, 8, 0) &&
         findSaveItem(&b, folderId, L"cat.pdf", NULL, 0, 9, 0) && findSQL(s, "COMMIT;");
    findEndBuild(&b);
    sqlite3_close(s);
    if (!ok || !findCheckPack(drive, L"cat.pdf >8b <10b", 1, L"cat.pdf"))
        return 94;
    swprintf(path, len(path), L"%ls\\moved-child.txt", subtree);
    swprintf(next, len(next), L"%ls\\New-Delta.txt", subtree);
    if (!MoveFileW(path, next))
        return 95;
    event->FileNameLength = (DWORD)(wcslen(next + wcslen(fixture) + 1) * sizeof(WCHAR));
    memcpy(event->FileName, next + wcslen(fixture) + 1, event->FileNameLength);
    if (findApply(drive, &building, (BYTE *)packet,
                  offsetof(FILE_NOTIFY_INFORMATION, FileName) + event->FileNameLength) != 1 ||
        !findCheckPack(drive, L"moved-child.txt", 0, NULL) ||
        !findCheckPack(drive, L"new-delta.txt", 1, L"New-Delta.txt"))
        return 95;
    packClose(packViews + drive);
    packPath(drive, path, len(path), L".packed");
    file = CreateFileW(path, GENERIC_WRITE, 0, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE)
        return 96;
    DWORD wrote = 0;
    ok = WriteFile(file, "x", 1, &wrote, NULL) && wrote == 1;
    CloseHandle(file);
    if (!ok || packOpen(drive, packViews + drive) || !packBad[drive])
        return 96;
    s = findOpen(drive, 1);
    ok = s && packPublish(drive, s);
    sqlite3_close(s);
    if (!ok || !findCheckPack(drive, L"new-delta.txt", 1, L"New-Delta.txt"))
        return 96;
    packClose(packViews + drive);
    findTestRoots[drive] = NULL;
    puts("OK file search query and refresh");
    return 0;
}
static WCHAR findLogRoot[560];
static const PackHeader findOldLog = {0};
static int findLogHome(const WCHAR *folder) {
    WCHAR base[520];
    DWORD chars = GetFullPathNameW(folder, len(base), base, NULL);
    if (!chars || chars >= len(base) || !makeFolder(base)) return 0;
    swprintf(findLogRoot, len(findLogRoot), L"%ls\\files", base);
    swprintf(findHome, len(findHome), L"%ls\\cache", base);
    if (!makeFolder(findLogRoot) || !makeFolder(findHome)) return 0;
    findTestRoots[0] = findLogRoot;
    findTestFrozen = 1;
    return 1;
}
static unsigned findLogCheck(const WCHAR *folder) {
    WCHAR file[620];
    if (!findLogHome(folder)) return 101;
    swprintf(file, len(file), L"%ls\\before.txt", findLogRoot);
    HANDLE sample = CreateFileW(file, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (sample == INVALID_HANDLE_VALUE) return 101;
    CloseHandle(sample);
    if (nativeIndexDrive(NULL) || !findCheckPack(0, L"before", 1, L"before.txt")) return 102;
    if (!packLogAppend(0, &findOldLog, PACK_LOG_PUT, 1, 0, 81, 0, L"After.txt") ||
        !findCheckPack(0, L"before", 0, NULL) || !findCheckPack(0, L"after >80b", 1, L"After.txt")) return 103;
    if (!packLogAppend(0, &findOldLog, PACK_LOG_PUT, 2, 0, 2, 0, L"Override.bin") ||
        !findCheckPack(0, L"ext:bin", 1, L"Override.bin")) return 104;
    HANDLE log = packLogFile(0, &findOldLog, 1);
    DWORD bytes = 0;
    PackChange shortTail = {.magic = PACK_LOG_MAGIC, .bytes = sizeof(PackChange) + 30};
    LARGE_INTEGER zero = {0};
    if (log == INVALID_HANDLE_VALUE) return 105;
    int ok = SetFilePointerEx(log, zero, NULL, FILE_END) && WriteFile(log, &shortTail, sizeof(shortTail) - 1, &bytes, NULL);
    CloseHandle(log);
    PackChanges changes = {0};
    ok = ok && packLogLoad(0, &findOldLog, &changes) && changes.torn && changes.count == 2 && changes.lastSequence == 2;
    packChangesClose(&changes);
    if (!ok || !findCheckPack(0, L"ext:bin", 1, L"Override.bin") ||
        !packLogAppend(0, &findOldLog, PACK_LOG_DELETE, 2, 0, 0, 0, NULL) ||
        !findCheckPack(0, L"ext:bin", 0, NULL)) return 106;
    ok = packLogLoad(0, &(PackHeader){.generation = 2}, &changes) &&
         !changes.torn && changes.count == 1 && changes.lastSequence == 3;
    packChangesClose(&changes);
    if (!ok) return 107;
    if (!packLogAppend(0, &findOldLog, PACK_LOG_PUT, 3, 0, 5, 0, L"Survives.txt") ||
        !findCheckPack(0, L"survives", 1, L"Survives.txt")) return 108;
    if (!packLogAppend(0, &findOldLog, PACK_LOG_PUT | PACK_LOG_FOLDER, 4, 0, 3, 0, L"Before-folder") ||
        !packLogAppend(0, &findOldLog, PACK_LOG_PUT, 5, 4, 3, 0, L"Nested.txt") ||
        !findCheckPack(0, L"path:before-folder nested", 1, L"Nested.txt") ||
        !packLogAppend(0, &findOldLog, PACK_LOG_PUT | PACK_LOG_FOLDER, 4, 0, 3, 0, L"After-folder") ||
        !findCheckPack(0, L"path:before-folder nested", 0, NULL) ||
        !findCheckPack(0, L"path:after-folder nested", 1, L"Nested.txt")) return 108;
    puts("OK standalone packed search, durable changes and a torn tail");
    return 0;
}
static unsigned findLogProbe(const WCHAR *folder) {
    if (!findLogHome(folder) || !findCheckPack(0, L"after >80b", 1, L"After.txt") ||
        !findCheckPack(0, L"ext:bin", 0, NULL) || !findCheckPack(0, L"survives", 1, L"Survives.txt") ||
        !findCheckPack(0, L"path:after-folder nested", 1, L"Nested.txt")) return 109;
    printf("OK packed generation %llu\n", packViews[0].header->generation);
    return 0;
}
static unsigned findLogCompact(const WCHAR *folder, int pause) {
    if (!findLogHome(folder)) return 110;
    HANDLE lease = nativeWriterLease();
    if (lease == INVALID_HANDLE_VALUE) return 110;
    nativeDiscardStages();
    int ok = nativeCompact(0, pause);
    CloseHandle(lease);
    return ok ? 0 : 110;
}
static unsigned findLogQuery(const WCHAR *folder, const WCHAR *query, int count) {
    if (!findLogHome(folder) || !findCheckPack(0, query, count, NULL)) return 112;
    return 0;
}
static void findTestNoSpace(void) { packTestWritable = 0; }
static void findTestCloseListing(void) { InterlockedExchange(&findClosing, 1); }
static unsigned findReliabilityStorage(const WCHAR *mode) {
    int close = !wcscmp(mode, L"close");
    WCHAR path[660];
    // What a power cut leaves behind must not stop the next listing.
    for (int i = 0; i < 2; i++) {
        packPath(0, path, len(path), i ? L".native-names" : L".native-rows");
        HANDLE left = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        DWORD wrote;
        int made = left != INVALID_HANDLE_VALUE && WriteFile(left, "left", 4, &wrote, NULL);
        if (left != INVALID_HANDLE_VALUE) CloseHandle(left);
        if (!made) return 127;
    }
    if (nativeIndexDrive(NULL) ||
        !packLogAppend(0, &findOldLog, PACK_LOG_PUT, 1, 0, 29, 0, L"retained.txt"))
        return 127;
    PackView before = {0}, after = {0};
    if (!packOpen(0, &before)) return 127;
    nativeTestAfterRows = close ? findTestCloseListing : findTestNoSpace;
    int failed = nativeBuildDrive(0, NULL, 1);
    nativeTestAfterRows = NULL;
    packTestWritable = SIZE_MAX;
    InterlockedExchange(&findClosing, 0);
    int ok = failed && packOpen(0, &after) && packSameFile(&before.key, &after.key) &&
             findCheckPack(0, L"retained >20b", 1, L"retained.txt");
    if (ok && !close) {
        packTestWritable = sizeof(PackHeader);
        failed = !nativeCompact(0, 0);
        packTestWritable = SIZE_MAX;
        ok = failed && packOpen(0, &after) && packSameFile(&before.key, &after.key) &&
             findCheckPack(0, L"retained >20b", 1, L"retained.txt");
    }
    packClose(&after);
    packClose(&before);
    swprintf(path, len(path), L"%ls\\*", findHome);
    WIN32_FIND_DATAW found;
    HANDLE list = FindFirstFileW(path, &found);
    if (list == INVALID_HANDLE_VALUE) return 127;
    do {
        if (wcsstr(found.cFileName, L"pending") || wcsstr(found.cFileName, L".native-")) ok = 0;
    } while (FindNextFileW(list, &found));
    FindClose(list);
    if (!ok || !nativeCompact(0, 0) || !findCheckPack(0, L"retained >20b", 1, L"retained.txt"))
        return 127;
    puts(close ? "Cancelled listing retained previous pack and log" :
                 "Failed stage writes retained previous pack and log");
    return 0;
}

static unsigned findReliabilityGrowth(void) {
    PackView view = {0};
    DWORD before = 0, after = 0;
    SIZE_T memory = 0;
    for (int turn = 0; turn < 64; turn++) {
        if (nativeBuildDrive(0, NULL, 1) || !packOpen(0, &view) ||
            !packLogAppend(0, view.header, PACK_LOG_PUT, 1, 0, 29, 0, L"retained.txt") ||
            !nativeCompact(0, 0) || !findCheckPack(0, L"retained >20b", 1, L"retained.txt"))
            return 128;
        packClose(&view);
        packClose(packViews);
        PROCESS_MEMORY_COUNTERS_EX current = {.cb = sizeof current};
        if (!GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&current, sizeof current) ||
            !GetProcessHandleCount(GetCurrentProcess(), &after)) return 128;
        if (turn == 7) {
            before = after;
            memory = current.PrivateUsage;
        } else if (turn > 7 && (after > before + 2 || current.PrivateUsage > memory + 8 * 1024 * 1024))
            return 128;
    }
    printf("64 cycles, handles %lu to %lu\n", before, after);
    return 0;
}

static unsigned findReliability(const WCHAR *mode, const WCHAR *folder) {
    if (!findLogHome(folder)) return 120;
    if (!wcscmp(mode, L"cleanup-depth")) {
        WCHAR ordinary[1800], path[1808];
        wcscpy(ordinary, findLogRoot);
        for (int level = 0; level < 513; level++) {
            wcscat(ordinary, L"\\a");
            if (!nativePath(ordinary, path, len(path)) || !CreateDirectoryW(path, NULL)) return 130;
        }
        if (!nativePath(findLogRoot, path, len(path))) return 130;
        Digest d = {0};
        const WCHAR *failure = digestDisk(path, wcslen(path), 0, &d, 1000);
        if (failure != cleanTooDeep || !nativePath(findLogRoot, path, len(path))) return 131;
        WCHAR file[80];
        if (loadedFile(path, wcslen(path), file, len(file), 0) != -1 ||
            !nativePath(findLogRoot, path, len(path))) return 131;
        Joints joints = {0};
        takeOffAll(path, wcslen(path), &joints, 0);
        int safe = joints.failed == 2 && !joints.n;
        putBack(&joints, 1);
        return safe ? 0 : 131;
    }
    if (!wcscmp(mode, L"diskfull") || !wcscmp(mode, L"close"))
        return findReliabilityStorage(mode);
    if (!wcscmp(mode, L"growth")) return findReliabilityGrowth();
    if (!wcscmp(mode, L"observe")) {
        PackView view = {0};
        WIN32_FILE_ATTRIBUTE_DATA log = {0};
        InterlockedExchange(&packObserving, 1);
        nativeObserve(0, &view, &log, 1);
        int ok = findState[0] == FIND_OBSERVING && findSearchable[0] &&
                 findCheckPack(0, L"survives", 1, L"Survives.txt");
        packClose(&view);
        return ok ? 0 : 129;
    }
    if (!wcscmp(mode, L"lease")) {
        HANDLE lease = nativeWriterLease();
        if (lease == INVALID_HANDLE_VALUE) return 129;
        CloseHandle(lease);
        return 0;
    }
    if (!wcscmp(mode, L"hardlink")) {
        WCHAR log[660], other[660];
        packPath(0, log, len(log), L".changes");
        packPath(0, other, len(other), L".fixture");
        HANDLE file = CreateFileW(other, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        if (file == INVALID_HANDLE_VALUE) return 121;
        CloseHandle(file);
        if (!CreateHardLinkW(log, other, NULL)) return 121;
        file = packLogFile(0, &findOldLog, 1);
        if (file == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_INVALID_DATA ? 0 : 121;
        CloseHandle(file);
        puts("Writable opener accepted a multiply linked log");
        return 122;
    }
    if (!wcscmp(mode, L"transaction")) {
        if (!packLogAppend(0, &findOldLog, PACK_LOG_PUT, 1, 0, 1, 0, L"committed.txt")) return 123;
        PackLogWriter writer = {0};
        if (!packLogBegin(&writer, 0, &findOldLog) ||
            !packLogPut(&writer, PACK_LOG_PUT, 2, 0, 2, 0, L"uncommitted.txt")) return 123;
        // Simulate a process that ended in the middle of its write, before the commit.
        DWORD wrote = 0;
        if (!WriteFile(writer.file, writer.pending->frames, writer.pendingBytes, &wrote, NULL) || wrote != writer.pendingBytes) return 123;
        CloseHandle(writer.file);
        packLogDrop(&writer);
        packChangesClose(&writer.old);
        PackChanges changes = {0};
        int ok = packLogLoad(0, &findOldLog, &changes) && changes.count == 1 &&
                 packChangesFind(&changes, 1) && !packChangesFind(&changes, 2);
        printf("Readable rows after abandoned batch: %u\n", changes.count);
        packChangesClose(&changes);
        return ok ? 0 : 124;
    }
    int freshEpoch = !wcscmp(mode, L"epoch-corrupt");
    PackView view = {0};
    if (nativeBuildDrive(0, NULL, freshEpoch) || !packOpen(0, &view)) return 125;
    WCHAR path[660];
    packLogPath(0, path, len(path), view.header);
    packClose(&view);
    HANDLE file = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return 125;
    PackChange bad = {0};
    DWORD written = 0;
    int ok = WriteFile(file, &bad, sizeof(bad), &written, NULL) && written == sizeof(bad);
    if (ok && !wcscmp(mode, L"oversize")) {
        LARGE_INTEGER end = {.QuadPart = PACK_LOG_LIMIT + 1};
        ok = SetFilePointerEx(file, end, NULL, FILE_BEGIN) && SetEndOfFile(file);
    }
    CloseHandle(file);
    if (!ok) return 125;
    swprintf(path, len(path), L"%ls\\restored.txt", findLogRoot);
    file = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return 125;
    CloseHandle(file);
    NativeReplay replay = {0};
    FindVolume volume = {0};
    if (nativeRestoreCursor(0, &view, &replay)) return 125;
    ok = nativeRebuild(0, &volume, &view, &replay, 0) &&
         findSearchable[0] && findCheckPack(0, L"restored", 1, L"restored.txt");
    packClose(&view);
    if (!ok) puts("Fresh snapshot remained unsearchable after encountering the same bad log");
    return ok ? 0 : 126;
}
static unsigned findLogWatch(const WCHAR *folder) {
    WCHAR status[580], stop[580];
    if (!findLogHome(folder)) return 113;
    swprintf(status, len(status), L"%ls\\..\\watch-status", findLogRoot);
    swprintf(stop, len(stop), L"%ls\\..\\watch-stop", findLogRoot);
    FindVolume volume = {0};
    PackView view = {0};
    int ok = findInitVolume(&volume, 0) && !nativeIndexDrive(NULL);
    U repaired = 0, packets = 0;
    NativeNotices notices = {0};
    double limit = now() + 180000;
    while (ok && now() < limit && GetFileAttributesW(stop) == INVALID_FILE_ATTRIBUTES) {
        FILE *out = _wfopen(status, L"wb");
        if (out) {
            fprintf(out, "%u %u\n", packets, repaired);
            fclose(out);
        }
        int lost = 0;
        if (WaitForSingleObject(volume.watch.hEvent, notices.count ? 0 : 50) == WAIT_OBJECT_0) {
            DWORD bytes = 0;
            BOOL completed = GetOverlappedResult(volume.handle, &volume.watch, &bytes, FALSE);
            BYTE *copy = completed && bytes && bytes <= FIND_WATCH_BYTES ? malloc(bytes) : NULL;
            if (copy) memcpy(copy, volume.buffer, bytes);
            ok = findArm(&volume);
            lost = !copy || !nativeQueueNotifications(0, copy, bytes, &notices, NULL);
            free(copy);
            if (ok) packets++;
        }
        if (ok && !nativeApplyNotifications(0, &notices, &view, NULL, NULL)) lost = 1;
        if (ok && lost) {
            ok = nativeUpdateFolder(0, findLogRoot, 1, &view);
            if (ok) repaired++;
        }
    }
    nativeClearNotices(&notices);
    packClose(&view);
    findCloseVolume(&volume);
    return ok ? 0 : 113;
}
static unsigned findWatchCheck(const WCHAR *folder) {
    WCHAR base[520], a[560], b[560], status[560], stopPath[560];
    DWORD length = GetFullPathNameW(folder, len(base), base, NULL);
    if (!length || length >= len(base))
        return 91;
    swprintf(a, len(a), L"%ls\\first", base);
    swprintf(b, len(b), L"%ls\\second", base);
    swprintf(findHome, len(findHome), L"%ls\\index", base);
    swprintf(status, len(status), L"%ls\\status", base);
    swprintf(stopPath, len(stopPath), L"%ls\\stop", base);
    if (!makeFolder(findHome) || !makeFolder(a) || !makeFolder(b))
        return 92;
    findMask = 3;
    findState[0] = findState[1] = FIND_QUEUED;
    findTestRoots[0] = a;
    findTestRoots[1] = b;
    HANDLE writer = CreateThread(NULL, 0, findMaintain, NULL, 0, NULL);
    if (!writer)
        return 93;
    double limit = now() + 180000;
    while (GetFileAttributesW(stopPath) == INVALID_FILE_ATTRIBUTES && now() < limit) {
        FILE *f = _wfopen(status, L"wb");
        if (f) {
            fprintf(f, "%ld %ld %ld %ld\n", findState[0], findState[1], findRepair[0], findRepair[1]);
            fclose(f);
        }
        Sleep(20);
    }
    InterlockedExchange(&findClosing, 1);
    WaitForSingleObject(writer, INFINITE);
    CloseHandle(writer);
    return 0;
}
#endif
