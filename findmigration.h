// The legacy directory is retired as a unit. A crash never leaves half a SQLite database at its 0.12 path.
typedef struct { DWORD disk, high, low; } LegacyDirectory;
static const WCHAR *const legacySuffixes[] = {L".sqlite", L".sqlite-wal", L".sqlite-shm", L".sqlite-journal"};

static int legacyIdentity(const WCHAR *path, LegacyDirectory *id) {
    HANDLE folder = CreateFileW(path, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (folder == INVALID_HANDLE_VALUE) return 0;
    BY_HANDLE_FILE_INFORMATION info;
    int ok = GetFileInformationByHandle(folder, &info) &&
             (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) == FILE_ATTRIBUTE_DIRECTORY;
    if (ok) *id = (LegacyDirectory){info.dwVolumeSerialNumber, info.nFileIndexHigh, info.nFileIndexLow};
    CloseHandle(folder);
    return ok;
}

static int legacyContents(const WCHAR *folder, BYTE files[26], int retiring) {
    WCHAR path[660];
    swprintf(path, len(path), L"%ls\\*", folder);
    WIN32_FIND_DATAW item;
    HANDLE list = FindFirstFileW(path, &item);
    if (list == INVALID_HANDLE_VALUE) return 0;
    int ok = 1;
    do {
        if (!wcscmp(item.cFileName, L".") || !wcscmp(item.cFileName, L"..")) continue;
        int drive = item.cFileName[0] - 'A', kind = 0;
        while (kind < len(legacySuffixes) && wcscmp(item.cFileName + 1, legacySuffixes[kind])) kind++;
        if (drive < 0 || drive >= 26 || kind == len(legacySuffixes) ||
            (item.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) {
            ok = 0;
            break;
        }
        swprintf(path, len(path), L"%ls\\%ls", folder, item.cFileName);
        HANDLE file = CreateFileW(path, FILE_READ_ATTRIBUTES | DELETE, 0, NULL, OPEN_EXISTING,
                                  FILE_FLAG_OPEN_REPARSE_POINT, NULL);
        BY_HANDLE_FILE_INFORMATION info;
        ok = file != INVALID_HANDLE_VALUE && GetFileInformationByHandle(file, &info) && info.nNumberOfLinks == 1 &&
             !(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT));
        if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
        if (ok) files[drive] |= 1u << kind;
    } while (ok && FindNextFileW(list, &item));
    ok = ok && GetLastError() == ERROR_NO_MORE_FILES;
    FindClose(list);
    for (int i = 0; ok && retiring && i < 26; i++)
        if (files[i] && !(files[i] & 1)) ok = 0;
    return ok;
}

static int legacyMarker(LegacyDirectory *id, int writing) {
    WCHAR path[660];
    swprintf(path, len(path), L"%ls\\legacy-retirement", findHome);
    HANDLE file = CreateFileW(path, GENERIC_READ | (writing ? GENERIC_WRITE : 0), 0, NULL,
                              writing ? OPEN_ALWAYS : OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (file == INVALID_HANDLE_VALUE) return 0;
    BY_HANDLE_FILE_INFORMATION info;
    DWORD bytes = 0;
    int ok = GetFileInformationByHandle(file, &info) && info.nNumberOfLinks == 1 &&
             !(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT));
    if (ok && writing)
        ok = SetEndOfFile(file) && WriteFile(file, id, sizeof(*id), &bytes, NULL) && FlushFileBuffers(file);
    else if (ok)
        ok = !info.nFileSizeHigh && info.nFileSizeLow == sizeof(*id) && ReadFile(file, id, sizeof(*id), &bytes, NULL);
    CloseHandle(file);
    return ok && bytes == sizeof(*id);
}

static int legacyImport(int drive, U serial) {
    LegacyDirectory id;
    if (!*findLegacyHome || !legacyIdentity(findLegacyHome, &id)) return 0;
    sqlite3 *source = findOpenAt(findLegacyHome, drive, 0);
    sqlite3_stmt *q = source ? findPrepare(source, "SELECT serial FROM volume;") : NULL;
    int ok = q && sqlite3_step(q) == SQLITE_ROW && (U)sqlite3_column_int64(q, 0) == serial;
    sqlite3_finalize(q);
    ok = ok && packExport(drive, source, 1);
    sqlite3_close(source);
    return ok;
}

static void legacyFinishRetirement(void) {
    LegacyDirectory actual, expected;
    BYTE files[26] = {0};
    if (!legacyIdentity(findRetiredHome, &actual) || !legacyMarker(&expected, 0) ||
        memcmp(&actual, &expected, sizeof(actual)) || !legacyContents(findRetiredHome, files, 0)) return;
    WCHAR path[660];
    int ok = 1;
    for (int drive = 0; drive < 26; drive++)
        for (int suffix = 0; suffix < len(legacySuffixes); suffix++)
            if (files[drive] & (1u << suffix)) {
                swprintf(path, len(path), L"%ls\\%c%ls", findRetiredHome, 'A' + drive, legacySuffixes[suffix]);
                if (!DeleteFileW(path)) ok = 0;
            }
    if (ok && RemoveDirectoryW(findRetiredHome)) {
        swprintf(path, len(path), L"%ls\\legacy-retirement", findHome);
        DeleteFileW(path);
    }
}

static void legacyRetire(void) {
    if (!*findLegacyHome) return;
    legacyFinishRetirement();
    LegacyDirectory source;
    BYTE files[26] = {0};
    if (!legacyIdentity(findLegacyHome, &source) || !legacyContents(findLegacyHome, files, 1)) return;
    int drives = 0;
    for (int drive = 0; drive < 26; drive++) {
        if (!files[drive]) continue;
        if (findState[drive] != FIND_READY && findState[drive] != FIND_PARTIAL) return;
        PackView packed = {0};
        int ok = packOpen(drive, &packed);
        sqlite3 *old = ok ? findOpenAt(findLegacyHome, drive, 0) : NULL;
        sqlite3_stmt *serial = old ? findPrepare(old, "SELECT serial FROM volume;") : NULL;
        int partial = 0;
        ok = serial && sqlite3_step(serial) == SQLITE_ROW && findCoverage(old, &partial) &&
             (U)sqlite3_column_int64(serial, 0) == packed.header->volume;
        sqlite3_finalize(serial);
        sqlite3_close(old);
        packClose(&packed);
        if (!ok) return;
        drives++;
    }
    LegacyDirectory current;
    if (drives && legacyIdentity(findLegacyHome, &current) && !memcmp(&source, &current, sizeof(source)) &&
        legacyMarker(&source, 1) && MoveFileExW(findLegacyHome, findRetiredHome, MOVEFILE_WRITE_THROUGH))
        legacyFinishRetirement();
}
