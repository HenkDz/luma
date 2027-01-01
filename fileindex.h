// Search owns its packed list and never borrows the browsing tree.
#define FIND_DONE (WM_APP + 52)
#define FIND_CHANGED (WM_APP + 53)
#define FIND_PAGE 512
enum { FIND_NONE, FIND_QUEUED, FIND_BUILDING, FIND_SAVED, FIND_READY, FIND_PARTIAL, FIND_ERROR };
static volatile LONG findState[26], findUnread[26], findUncertain[26], findRepair[26], findSerial, findClosing, findRecheck;
static WCHAR findHome[600];
static WCHAR findLegacyHome[600], findRetiredHome[600];
static volatile LONG findSearchable[26], findEntryCount[26];
static int findWithin(const WCHAR *path, const WCHAR *folder) {
    size_t n = wcslen(folder);
    return n && !_wcsnicmp(path, folder, n) && (!path[n] || path[n] == '\\');
}
static int findStoragePath(const WCHAR *path) {
    return findWithin(path, findHome) || findWithin(path, findLegacyHome) || findWithin(path, findRetiredHome);
}
static WCHAR findTestNativeScope[CAP];
#ifdef LUMA_TEST
static const WCHAR *findTestRoots[26];
static const WCHAR *findTestTrace;
static int findTestFrozen;
static int findTestQueryTimes;
static int findTestNativeLive;
#endif
static int findUsesPacked(void) {
#ifdef LUMA_TEST
    return findTestNativeLive || findTestFrozen;
#else
    return 1;
#endif
}
static const WCHAR *findRoot(int drive, WCHAR root[4]) {
#ifdef LUMA_TEST
    if (findTestRoots[drive])
        return findTestRoots[drive];
#endif
    root[0] = L'A' + drive;
    root[1] = L':';
    root[2] = L'\\';
    root[3] = 0;
    return root;
}
static HANDLE findWake, findWriter, findReader, findPacker;
#ifdef LUMA_TEST
static int packTrack(sqlite3 *s);
#endif
static int findDrive = -1, findOrder, findReverse;
static volatile LONG findMask;
static SRWLOCK findGate = SRWLOCK_INIT;
typedef struct {
    WCHAR *name, *folder;
    Q size;
    U changed;
    int dir, rank;
    int mark;
} FindRow;
typedef struct {
    WCHAR name[300], folder[CAP];
    Q size;
    U changed;
    int rank, pageDirection;
} FindAnchor;
static struct {
    WCHAR query[1100];
    int drive, order, reverse;
    LONG serial;
#ifdef LUMA_TEST
    double submitted;
#endif
    FindAnchor anchor;
} findJob;
typedef struct {
    LONG serial;
    int count, more, back, error;
    int totalKnown;
    Q total;
#ifdef LUMA_TEST
    double submitted, finished;
#endif
    FindRow row[FIND_PAGE + 1];
} FindPage;
static void freeFindPage(FindPage *p) {
    if (p) {
        for (int i = 0; i < p->count; i++) {
            free(p->row[i].name);
            free(p->row[i].folder);
        }
        free(p);
    }
}
static int findSQL(sqlite3 *s, const char *sql) { return sqlite3_exec(s, sql, NULL, NULL, NULL) == SQLITE_OK; }
static sqlite3_stmt *findPrepare(sqlite3 *s, const char *sql) {
    sqlite3_stmt *q = NULL;
    sqlite3_prepare_v2(s, sql, -1, &q, NULL);
    return q;
}
static void findBind(sqlite3_stmt *q, int k, const WCHAR *value) {
    sqlite3_bind_text16(q, k, value, -1, SQLITE_TRANSIENT);
}
static int findWrite(sqlite3_stmt *q) {
    int ok = sqlite3_step(q) == SQLITE_DONE;
    sqlite3_reset(q);
    return ok;
}
static int findAbort(void *serial) {
    return findClosing || (serial && findSerial != *(LONG *)serial);
}
static void findFold(const WCHAR *s, WCHAR *out, int cap) {
    if (!LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, s, -1, out, cap, NULL, NULL, 0))
        lstrcpynW(out, s, cap);
}
static sqlite3 *findOpenAt(const WCHAR *directory, int drive, int writing) {
    WCHAR path[650];
    swprintf(path, len(path), L"%ls\\%c.sqlite", directory, 'A' + drive);
    DWORD attrs = GetFileAttributesW(path);
    if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
        return NULL;
    char name[2600];
    if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, path, -1, name, len(name), NULL, NULL))
        return NULL;
    sqlite3 *s = NULL;
    int mode = writing ? SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE : SQLITE_OPEN_READONLY;
    if (sqlite3_open_v2(name, &s, mode | SQLITE_OPEN_NOMUTEX, NULL) != SQLITE_OK) {
        sqlite3_close(s);
        return NULL;
    }
    sqlite3_busy_timeout(s, 200);
    if (!findSQL(s, writing ? "PRAGMA journal_mode=WAL; PRAGMA synchronous=NORMAL; PRAGMA cache_size=-8192;"
                            : "PRAGMA cache_size=-1024; PRAGMA temp_store=FILE; PRAGMA query_only=ON;")) {
        sqlite3_close(s);
        return NULL;
    }
    return s;
}
#ifdef LUMA_TEST
static sqlite3 *findOpen(int drive, int writing) { return findOpenAt(findHome, drive, writing); }
#endif
static void findStatus(int drive, int status) {
    LONG previous = InterlockedExchange(findState + drive, status);
    PostMessageW(app, FIND_CHANGED, previous != status, 0);
}
static Q findTicks(FILETIME t) { return ((Q)t.dwHighDateTime << 32) | t.dwLowDateTime; }
static int findGoodName(const WCHAR *name, int n) {
    for (int i = 0; i < n; i++)
        if (name[i] >= 0xd800 && name[i] <= 0xdfff) {
            if (name[i] >= 0xdc00 || i + 1 == n || name[i + 1] < 0xdc00 || name[i + 1] > 0xdfff)
                return 0;
            i++;
        }
    return 1;
}

#ifdef LUMA_TEST
typedef struct {
    sqlite3 *db;
    sqlite3_stmt *put, *since, *list, *pending, *live, *queueChildren, *expired, *erase, *stamp;
    int partial;
} FindBuild;
static void findEndBuild(FindBuild *b) {
    sqlite3_finalize(b->put);
    sqlite3_finalize(b->since);
    sqlite3_finalize(b->list);
    sqlite3_finalize(b->pending);
    sqlite3_finalize(b->live);
    sqlite3_finalize(b->queueChildren);
    sqlite3_finalize(b->expired);
    sqlite3_finalize(b->erase);
    sqlite3_finalize(b->stamp);
}
static int findBeginBuild(FindBuild *b, sqlite3 *s) {
    b->db = s;
    if (!findSQL(s,
        "CREATE TABLE IF NOT EXISTS volume(serial INTEGER);"
        "CREATE TABLE IF NOT EXISTS coverage(complete INTEGER,partial INTEGER);"
        "CREATE TABLE IF NOT EXISTS entry(id INTEGER PRIMARY KEY,parent INTEGER NOT NULL,name TEXT NOT NULL,"
        " label TEXT NOT NULL,size INTEGER NOT NULL,changed INTEGER NOT NULL,dir INTEGER NOT NULL,"
        " path TEXT, stamp INTEGER NOT NULL,seen INTEGER NOT NULL, UNIQUE(parent,name));"
        "CREATE UNIQUE INDEX IF NOT EXISTS folders ON entry(path) WHERE path IS NOT NULL;"
        "CREATE INDEX IF NOT EXISTS pending ON entry(id) WHERE path IS NOT NULL AND stamp=-1;"
        "CREATE TABLE IF NOT EXISTS search_live(id INTEGER PRIMARY KEY);"
        "CREATE TEMP TABLE IF NOT EXISTS sized(id INTEGER PRIMARY KEY);"
        "CREATE TRIGGER IF NOT EXISTS folder_replaced AFTER UPDATE OF dir ON entry WHEN old.dir=1 AND new.dir=0 BEGIN"
        " DELETE FROM entry WHERE id IN (WITH RECURSIVE gone(id) AS (SELECT id FROM entry WHERE parent=old.id"
        " UNION ALL SELECT e.id FROM entry e JOIN gone g ON e.parent=g.id) SELECT id FROM gone); END;"))
        return 0;
    // Older Windows builds may ship SQLite without the trigram tokenizer.
    findSQL(s, "CREATE VIRTUAL TABLE IF NOT EXISTS names USING fts5(label,content='entry',content_rowid='id',"
               "tokenize='trigram case_sensitive 1',detail=none);"
               "CREATE TRIGGER IF NOT EXISTS names_insert AFTER INSERT ON entry BEGIN"
               " INSERT INTO names(rowid,label) VALUES(new.id,new.label); END;"
               "CREATE TRIGGER IF NOT EXISTS names_remove AFTER DELETE ON entry BEGIN"
               " INSERT INTO names(names,rowid,label) VALUES('delete',old.id,old.label); END;");
    b->put = findPrepare(s,
        "INSERT INTO entry(parent,name,label,size,changed,dir,path,stamp,seen) VALUES(?,?,?,?,?,?,?,-1,1)"
        " ON CONFLICT(parent,name) DO UPDATE SET size=CASE WHEN entry.dir=1 AND excluded.dir=1 THEN entry.size ELSE excluded.size END,"
        " changed=excluded.changed,seen=1,"
        " stamp=CASE WHEN entry.dir=excluded.dir THEN entry.stamp ELSE -1 END, dir=excluded.dir,path=excluded.path;");
    b->since = findPrepare(s, "UPDATE entry SET seen=0 WHERE parent=?");
    b->expired = findPrepare(s,
        "WITH RECURSIVE gone(id) AS (SELECT id FROM entry WHERE parent=? AND seen=0"
        " UNION ALL SELECT e.id FROM entry e JOIN gone g ON e.parent=g.id)"
        " DELETE FROM entry WHERE id IN gone;");
    b->erase = findPrepare(s,
        "WITH RECURSIVE gone(id) AS (SELECT id FROM entry WHERE path=? AND parent<>0"
        " UNION ALL SELECT e.id FROM entry e JOIN gone g ON e.parent=g.id)"
        " DELETE FROM entry WHERE id IN gone;");
    b->list = findPrepare(s, "SELECT id,path,stamp FROM entry WHERE id>? AND path IS NOT NULL ORDER BY id LIMIT 1");
    b->pending = findPrepare(s, "SELECT id,path,stamp FROM entry WHERE id>? AND path IS NOT NULL AND stamp=-1 ORDER BY id LIMIT 1");
    b->live = findPrepare(s, "SELECT e.id,e.path,e.stamp FROM search_live l CROSS JOIN entry e"
                            " WHERE l.id>? AND e.id=l.id AND e.stamp=-1 ORDER BY l.id LIMIT 1;");
    b->queueChildren = findPrepare(s, "INSERT OR IGNORE INTO search_live SELECT id FROM entry"
                                      " WHERE parent=? AND path IS NOT NULL AND stamp=-1;");
    b->stamp = findPrepare(s, "UPDATE entry SET stamp=? WHERE id=?");
    return b->put && b->since && b->expired && b->erase && b->list && b->pending && b->live && b->queueChildren && b->stamp;
}
static int findSaveItem(FindBuild *b, sqlite3_int64 parent, const WCHAR *name, const WCHAR *path,
                        int dir, Q size, Q changed) {
    WCHAR label[300];
    findFold(name, label, len(label));
    sqlite3_stmt *q = b->put;
    sqlite3_bind_int64(q, 1, parent);
    findBind(q, 2, name);
    findBind(q, 3, label);
    sqlite3_bind_int64(q, 4, size);
    sqlite3_bind_int64(q, 5, minutesOf(changed));
    sqlite3_bind_int(q, 6, dir);
    if (dir)
        findBind(q, 7, path);
    else
        sqlite3_bind_null(q, 7);
    return findWrite(q);
}
static int findFolder(FindBuild *b, sqlite3_int64 id, const WCHAR *path, Q stamp) {
    WCHAR native[CAP + 16], child[CAP];
    if (!nativePath(path, native, len(native)))
        return 0;
    HANDLE h = CreateFileW(native, FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    FILE_ATTRIBUTE_TAG_INFO tag;
    if (h == INVALID_HANDLE_VALUE ||
        !GetFileInformationByHandleEx(h, FileAttributeTagInfo, &tag, sizeof tag) ||
        (tag.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
        if (h != INVALID_HANDLE_VALUE)
            CloseHandle(h);
        b->partial = 1;
        sqlite3_bind_int64(b->stamp, 1, -2);
        sqlite3_bind_int64(b->stamp, 2, id);
        return findWrite(b->stamp);
    }
    sqlite3_bind_int64(b->since, 1, id);
    int ok = findWrite(b->since), complete = 1;
    BYTE buffer[65536] __attribute__((aligned(8)));
    const int prefix = (int)wcslen(path);
    while (ok && !findClosing) {
        if (!GetFileInformationByHandleEx(h, FileFullDirectoryInfo, buffer, sizeof buffer)) {
            if (GetLastError() != ERROR_NO_MORE_FILES && GetLastError() != ERROR_FILE_NOT_FOUND)
                b->partial = 1, complete = 0;
            break;
        }
        FILE_FULL_DIR_INFO *item = (FILE_FULL_DIR_INFO *)buffer;
        for (;;) {
            int n = item->FileNameLength / sizeof(WCHAR);
            const WCHAR *name = item->FileName;
            int dir = !!(item->FileAttributes & FILE_ATTRIBUTE_DIRECTORY);
            if (item->FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)
                b->partial = 1;
            if (n && n < 300 && prefix + n + 2 < CAP &&
                !(n <= 2 && name[0] == '.' && (n == 1 || name[1] == '.')) &&
                !(item->FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
                wcscpy(child, path);
                int at = prefix;
                if (child[at - 1] != '\\')
                    child[at++] = '\\';
                wmemcpy(child + at, name, n);
                child[at + n] = 0;
                if (!findGoodName(name, n))
                    b->partial = 1;
                else if (CompareStringOrdinal(child, -1, findHome, -1, TRUE) != CSTR_EQUAL)
                    ok = findSaveItem(b, id, child + at, child, dir, dir ? 0 : item->EndOfFile.QuadPart,
                                      item->LastWriteTime.QuadPart);
            }
            if (!ok || !item->NextEntryOffset)
                break;
            item = (FILE_FULL_DIR_INFO *)((BYTE *)item + item->NextEntryOffset);
        }
    }
    CloseHandle(h);
    sqlite3_bind_int64(b->expired, 1, id);
    sqlite3_bind_int64(b->stamp, 1, stamp);
    sqlite3_bind_int64(b->stamp, 2, id);
    if (!ok || findClosing || (complete && (!findWrite(b->expired) || !findWrite(b->stamp))))
        return 0;
    if (!complete) {
        sqlite3_bind_int64(b->stamp, 1, -2);
        sqlite3_bind_int64(b->stamp, 2, id);
        if (!findWrite(b->stamp))
            return 0;
    }
    sqlite3_stmt *sized = findPrepare(b->db, "INSERT OR IGNORE INTO sized VALUES(?);");
    sqlite3_bind_int64(sized, 1, id);
    ok = findWrite(sized);
    sqlite3_finalize(sized);
    return ok;
}
static int findTotals(FindBuild *b) {
    if (!findSQL(b->db, "WITH RECURSIVE ancestors(id) AS (SELECT id FROM sized UNION "
                        "SELECT e.parent FROM entry e JOIN ancestors a ON e.id=a.id WHERE e.parent<>0)"
                        " INSERT OR IGNORE INTO sized SELECT id FROM ancestors;"))
        return 0;
    sqlite3_stmt *list = findPrepare(b->db, "SELECT id FROM sized ORDER BY id DESC;");
    sqlite3_stmt *size = findPrepare(b->db, "UPDATE entry SET size=(SELECT coalesce(total(size),0)"
                                           " FROM entry WHERE parent=?) WHERE id=?;");
    int step, ok = list && size;
    while (ok && (step = sqlite3_step(list)) == SQLITE_ROW) {
        sqlite3_int64 id = sqlite3_column_int64(list, 0);
        sqlite3_bind_int64(size, 1, id);
        sqlite3_bind_int64(size, 2, id);
        ok = !findClosing && findWrite(size);
    }
    sqlite3_finalize(list);
    sqlite3_finalize(size);
    return ok && step == SQLITE_DONE;
}
static int findWalkSome(FindBuild *b, sqlite3_stmt *list, sqlite3_int64 *cursor, double until, int prioritizeChildren) {
    sqlite3_int64 id = *cursor;
    while (!findClosing) {
        sqlite3_bind_int64(list, 1, id);
        int step = sqlite3_step(list);
        if (step != SQLITE_ROW) {
            sqlite3_reset(list);
            return step == SQLITE_DONE && findTotals(b);
        }
        id = sqlite3_column_int64(list, 0);
        sqlite3_int64 before = sqlite3_column_int64(list, 2);
        WCHAR folder[CAP], native[CAP + 16];
        lstrcpynW(folder, sqlite3_column_text16(list, 1), CAP);
        sqlite3_reset(list);
        WIN32_FILE_ATTRIBUTE_DATA data;
        if (!nativePath(folder, native, len(native)) || !GetFileAttributesExW(native, GetFileExInfoStandard, &data)) {
            if (GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND) {
                findBind(b->erase, 1, folder);
                if (!findWrite(b->erase))
                    return 0;
            } else {
                b->partial = 1;
                sqlite3_bind_int64(b->stamp, 1, -2);
                sqlite3_bind_int64(b->stamp, 2, id);
                if (!findWrite(b->stamp))
                    return 0;
            }
        } else if ((data.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != FILE_ATTRIBUTE_DIRECTORY) {
            findBind(b->erase, 1, folder);
            if (!findWrite(b->erase))
                return 0;
        } else if (before != (sqlite3_int64)findTicks(data.ftLastWriteTime)) {
            if (!findFolder(b, id, folder, findTicks(data.ftLastWriteTime)))
                return 0;
            if (prioritizeChildren) {
                // Children of a moved-in or newly created folder are live work too.
                sqlite3_bind_int64(b->queueChildren, 1, id);
                if (!findWrite(b->queueChildren))
                    return 0;
            }
        }
        if (until && now() >= until) {
            *cursor = id;
            return findTotals(b) ? 2 : 0;
        }
    }
    return 0;
}
static int findWalk(FindBuild *b, int offline) {
    sqlite3_int64 cursor = 0;
    return findWalkSome(b, offline ? b->list : b->pending, &cursor, 0, 0);
}
#endif

typedef struct {
    HANDLE handle, journal;
    OVERLAPPED watch;
    BYTE *buffer;
    DWORD volume;
    int ready, cold, lost, sync, stage, swept, canCheckpoint;
    sqlite3_int64 cursor;
    USN_JOURNAL_DATA_V0 checkpoint;
    double retryAt;
} FindVolume;
enum { FIND_SYNC_BEGIN, FIND_SYNC_PENDING, FIND_SYNC_SWEEP };
#define FIND_WATCH_BYTES (4 * 1024 * 1024)
static int findArm(FindVolume *v) {
    ResetEvent(v->watch.hEvent);
    return ReadDirectoryChangesW(v->handle, v->buffer, FIND_WATCH_BYTES, TRUE,
                                 FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME |
                                 FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SIZE,
                                 NULL, &v->watch, NULL);
}
static int findInitVolume(FindVolume *v, int drive) {
    WCHAR fs[24], fallback[4], mount[CAP];
    const WCHAR *root = findRoot(drive, fallback);
    if (!GetVolumePathNameW(root, mount, len(mount)) ||
        !GetVolumeInformationW(mount, NULL, 0, &v->volume, NULL, NULL, fs, len(fs)))
        return 0;
    if (!wcscmp(fs, L"NTFS") && findUsesPacked()) {
        WCHAR native[CAP + 16];
        if (nativePath(root, native, len(native)))
            v->journal = CreateFileW(native, FILE_TRAVERSE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                    NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    }
#ifdef LUMA_TEST
    else if (root == fallback && !wcscmp(fs, L"NTFS")) {
        WCHAR volume[] = {'\\', '\\', '.', '\\', 'A' + drive, ':', 0};
        v->journal = CreateFileW(volume, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                 NULL, OPEN_EXISTING, 0, NULL);
    }
#endif
    v->watch.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    v->buffer = malloc(FIND_WATCH_BYTES);
    v->handle = CreateFileW(root, FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                            NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, NULL);
    return v->watch.hEvent && v->buffer && v->handle != INVALID_HANDLE_VALUE && findArm(v);
}
static int findVolumeCurrent(sqlite3 *s, DWORD id) {
    sqlite3_stmt *q = findPrepare(s, "SELECT serial FROM volume");
    int yes = sqlite3_step(q) == SQLITE_ROW && sqlite3_column_int64(q, 0) == id;
    sqlite3_finalize(q);
    return yes;
}
static int findCoverage(sqlite3 *s, int *partial) {
    sqlite3_stmt *q = findPrepare(s, "SELECT complete,partial FROM coverage;");
    int complete = 0;
    if (sqlite3_step(q) == SQLITE_ROW) {
        complete = sqlite3_column_int(q, 0);
        *partial = sqlite3_column_int(q, 1);
    }
    sqlite3_finalize(q);
    return complete;
}
static int findJournalHead(FindVolume *v, USN_JOURNAL_DATA_V0 *info) {
    DWORD size;
    return v->journal && v->journal != INVALID_HANDLE_VALUE &&
           DeviceIoControl(v->journal, FSCTL_QUERY_USN_JOURNAL, NULL, 0, info, sizeof *info, &size, NULL) &&
           size >= sizeof *info;
}
#ifdef LUMA_TEST
static int findJournalRead(FindBuild *b, FindVolume *v, Q journal, USN next, USN through) {
    READ_USN_JOURNAL_DATA_V1 call = { .StartUsn = next, .UsnJournalID = journal, .MinMajorVersion = 2, .MaxMajorVersion = 2,
        .ReasonMask = USN_REASON_FILE_CREATE | USN_REASON_FILE_DELETE | USN_REASON_RENAME_OLD_NAME |
                      USN_REASON_RENAME_NEW_NAME | USN_REASON_DATA_EXTEND | USN_REASON_DATA_TRUNCATION |
                      USN_REASON_DATA_OVERWRITE | USN_REASON_BASIC_INFO_CHANGE };
    BYTE buffer[65536] __attribute__((aligned(8)));
    sqlite3_stmt *touch = findPrepare(b->db, "UPDATE entry SET stamp=-1 WHERE path=? AND stamp<>-1;");
    int ok = touch != NULL;
    Q last = 0;
    while (ok && call.StartUsn < through && !findClosing) {
        DWORD size = 0;
        ok = DeviceIoControl(v->journal, FSCTL_READ_USN_JOURNAL, &call, sizeof call, buffer, sizeof buffer, &size, NULL)
             && size >= sizeof(USN) && *(USN *)buffer > call.StartUsn;
        if (!ok)
            break;
        for (DWORD at = sizeof(USN); ok && at < size;) {
            USN_RECORD_V2 *r = (USN_RECORD_V2 *)(buffer + at);
            if (size - at < offsetof(USN_RECORD_V2, FileName) || r->MajorVersion != 2 ||
                r->RecordLength < offsetof(USN_RECORD_V2, FileName) || r->RecordLength > size - at) {
                ok = 0;
                break;
            }
            at += r->RecordLength;
            if (r->Usn >= through || last == r->ParentFileReferenceNumber)
                continue;
            last = r->ParentFileReferenceNumber;
            FILE_ID_DESCRIPTOR id = {.dwSize = sizeof id, .Type = FileIdType, .FileId.QuadPart = last};
            HANDLE h = OpenFileById(v->journal, &id, FILE_READ_ATTRIBUTES,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                                    FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT);
            if (h != INVALID_HANDLE_VALUE) {
                WCHAR path[CAP];
                DWORD n = GetFinalPathNameByHandleW(h, path, CAP, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
                CloseHandle(h);
                int homeLen = (int)wcslen(findHome);
                if (n >= 7 && n < CAP && !wcsncmp(path, L"\\\\?\\", 4) && path[5] == ':' &&
                    !(n >= homeLen + 4 && !_wcsnicmp(path + 4, findHome, homeLen) &&
                      (!path[homeLen + 4] || path[homeLen + 4] == '\\'))) {
                    findBind(touch, 1, path + 4);
                    ok = findWrite(touch);
                }
            } else if (GetLastError() == ERROR_ACCESS_DENIED)
                b->partial = 1;
        }
        call.StartUsn = *(USN *)buffer;
    }
    sqlite3_finalize(touch);
    return ok && !findClosing;
}
static int findSync(int drive, FindVolume *v) {
    sqlite3 *s = findOpen(drive, 1);
    if (!s)
        return FIND_ERROR;
    sqlite3_progress_handler(s, 4096, findAbort, NULL);
    FindBuild b = {0};
    int ok = findBeginBuild(&b, s) && findSQL(s, "BEGIN IMMEDIATE;");
    WCHAR fallback[4];
    const WCHAR *root = findRoot(drive, fallback);
    if (ok && !findVolumeCurrent(s, v->volume)) {
        ok = findSQL(s, "DELETE FROM entry; DELETE FROM volume; DELETE FROM coverage; DELETE FROM search_live;"
                        " DROP TABLE IF EXISTS journal;") &&
             findSaveItem(&b, 0, root, root, 1, 0, 0);
        sqlite3_stmt *q = findPrepare(s, "INSERT INTO volume VALUES(?)");
        sqlite3_bind_int64(q, 1, v->volume);
        ok = ok && findWrite(q);
        sqlite3_finalize(q);
    }
    int complete = findCoverage(s, &b.partial);
    if (ok && v->stage == FIND_SYNC_BEGIN) {
        v->canCheckpoint = findJournalHead(v, &v->checkpoint);
        int replayed = 0;
        if (v->canCheckpoint && complete) {
            USN_JOURNAL_DATA_V0 j = v->checkpoint;
            sqlite3_stmt *q = findPrepare(s, "SELECT id,next FROM journal;");
            if (sqlite3_step(q) == SQLITE_ROW) {
                Q id = sqlite3_column_int64(q, 0);
                USN next = sqlite3_column_int64(q, 1);
                if (id == j.UsnJournalID && next >= max(j.FirstUsn, j.LowestValidUsn) && next <= j.NextUsn)
                    replayed = findJournalRead(&b, v, id, next, j.NextUsn);
            }
            sqlite3_finalize(q);
        }
        v->swept = complete && !replayed;
        v->stage = v->swept ? FIND_SYNC_SWEEP : FIND_SYNC_PENDING;
        v->cursor = 0;
    }
    sqlite3_int64 pending = 0;
    int sweep = v->stage == FIND_SYNC_SWEEP;
    double deadline = now() + 145;
    int done = ok ? findWalkSome(&b, b.live, &pending, deadline, 1) : 0;
    if (done && !findSQL(s, "DELETE FROM search_live WHERE NOT EXISTS"
                           " (SELECT 1 FROM entry WHERE id=search_live.id AND stamp=-1);"))
        done = 0;
    pending = 0;
    if (done == 1)
        done = findWalkSome(&b, sweep ? b.list : b.pending, sweep ? &v->cursor : &pending, deadline, 0);
    if (done == 1 && sweep) {
        v->stage = FIND_SYNC_PENDING;
        done = 2;
    }
    if (done == 1 && (v->cold || findState[drive] == FIND_SAVED)) {
        // Folder timestamps can miss changes made while notifications were unavailable.
        InterlockedExchange(findUncertain + drive, v->swept);
        sqlite3_stmt *unread = findPrepare(s, "SELECT count(*) FROM entry WHERE path IS NOT NULL AND stamp=-2;");
        if (sqlite3_step(unread) == SQLITE_ROW)
            InterlockedExchange(findUnread + drive, sqlite3_column_int(unread, 0));
        sqlite3_finalize(unread);
    }
    ok = done && findSQL(s, "DELETE FROM coverage;");
    sqlite3_stmt *coverage = findPrepare(s, "INSERT INTO coverage VALUES(?,?);");
    sqlite3_bind_int(coverage, 1, complete || done == 1);
    sqlite3_bind_int(coverage, 2, b.partial);
    ok = ok && findWrite(coverage);
    sqlite3_finalize(coverage);
    if (ok && v->canCheckpoint && done == 1) {
        ok = findSQL(s, "CREATE TABLE IF NOT EXISTS journal(id INTEGER,next INTEGER); DELETE FROM journal;");
        sqlite3_stmt *q = findPrepare(s, "INSERT INTO journal VALUES(?,?);");
        sqlite3_bind_int64(q, 1, v->checkpoint.UsnJournalID);
        sqlite3_bind_int64(q, 2, v->checkpoint.NextUsn);
        ok = ok && findWrite(q);
        sqlite3_finalize(q);
    }
    ok = ok && findSQL(s, "COMMIT;");
    findEndBuild(&b);
    sqlite3_close(s);
    v->sync = done == 2;
    if (done == 1) {
        v->stage = FIND_SYNC_BEGIN;
        v->canCheckpoint = 0;
    }
    return !ok ? FIND_ERROR : done == 2 ? (v->cold ? FIND_BUILDING : findState[drive]) : b.partial ? FIND_PARTIAL : FIND_READY;
}
static int findApply(int drive, FindVolume *v, const BYTE *data, DWORD size) {
    sqlite3 *s = NULL;
    sqlite3_stmt *touch = NULL;
    FindBuild b = {0};
    int ok = 1;
    int touched = 0;
#ifdef LUMA_TEST
    int traced = 0;
#endif
    WCHAR path[CAP], previous[CAP] = L"";
    WCHAR fallback[4];
    const WCHAR *root = findRoot(drive, fallback);
    const size_t rootLen = wcslen(root), prefix = rootLen + (root[rootLen - 1] != L'\\');
    wcscpy(path, root);
    path[prefix - 1] = L'\\';
    for (DWORD at = 0; ok && at + offsetof(FILE_NOTIFY_INFORMATION, FileName) <= size;) {
        const FILE_NOTIFY_INFORMATION *e = (const void *)(data + at);
        int n = e->FileNameLength / sizeof(WCHAR);
        if (n < 1 || prefix + n >= CAP || at + offsetof(FILE_NOTIFY_INFORMATION, FileName) + e->FileNameLength > size) {
            ok = 0;
            break;
        }
        path[prefix - 1] = L'\\';
        wmemcpy(path + prefix, e->FileName, n);
        path[prefix + n] = 0;
#ifdef LUMA_TEST
        if (findTestTrace && wcsstr(path, findTestTrace)) {
            fprintf(stderr, "file-watch %.0f %c notification action=%lu\n", now(), 'A' + drive, e->Action);
            traced++;
        }
#endif
        int homeLen = (int)wcslen(findHome), pathLen = (int)wcslen(path);
        if (!(pathLen >= homeLen && !_wcsnicmp(path, findHome, homeLen) &&
              (!path[homeLen] || path[homeLen] == '\\'))) {
            WCHAR *leaf = wcsrchr(path + prefix, '\\');
            if (leaf)
                *leaf = 0;
            else
                path[rootLen] = 0;
            if (wcscmp(path, previous)) {
                // A packet containing only cache writes must not open a writer and generate more notifications.
                if (!s) {
                    s = findOpen(drive, 1);
                    if (s)
                        sqlite3_progress_handler(s, 4096, findAbort, NULL);
                    ok = s && findBeginBuild(&b, s) && findVolumeCurrent(s, v->volume) &&
                         findSQL(s, "BEGIN IMMEDIATE; CREATE TEMP TABLE changed_folders(id INTEGER PRIMARY KEY);");
                    if (ok)
                        touch = findPrepare(s, "INSERT OR IGNORE INTO changed_folders SELECT id FROM entry WHERE path=?;");
                    if (!touch) {
                        ok = 0;
                        break;
                    }
                }
                findBind(touch, 1, path);
                ok = findWrite(touch);
                touched |= sqlite3_changes(s) != 0;
                wcscpy(previous, path);
            }
        }
        if (!e->NextEntryOffset || e->NextEntryOffset > size - at)
            break;
        at += e->NextEntryOffset;
    }
    if (!s)
        return ok ? 2 : 0;
    sqlite3_finalize(touch);
    if (ok && touched) {
        sqlite3_int64 cursor = 0;
        ok = findSQL(s, "UPDATE entry SET stamp=-1 WHERE id IN changed_folders;");
        sqlite3_stmt *changed = findPrepare(s, "SELECT e.id,e.path,e.stamp FROM changed_folders d CROSS JOIN entry e"
                                             " WHERE d.id>? AND e.id=d.id ORDER BY d.id LIMIT 1;");
        ok = ok && changed && findWalkSome(&b, changed, &cursor, now() + 145, 1);
        sqlite3_finalize(changed);
        ok = ok && findSQL(s, "INSERT OR IGNORE INTO search_live SELECT e.id FROM changed_folders d"
                              " CROSS JOIN entry e WHERE e.id=d.id AND e.stamp=-1;");
        // Finish any newly discovered subfolders, or the remainder of a large packet.
        if (!v->sync)
            v->stage = FIND_SYNC_PENDING;
        v->sync = 1;
    }
    if (ok && b.partial)
        ok = findSQL(s, "UPDATE coverage SET partial=1;");
    ok = ok && findSQL(s, "COMMIT;");
    findEndBuild(&b);
    sqlite3_close(s);
#ifdef LUMA_TEST
    if (traced)
        fprintf(stderr, "file-watch %.0f %c applied ok=%d touched=%d\n", now(), 'A' + drive, ok, touched);
#endif
    if (ok && b.partial && !v->cold && findState[drive] != FIND_SAVED)
        InterlockedExchange(findState + drive, FIND_PARTIAL);
    return ok ? touched ? 1 : 2 : 0;
}
static int findResetDrive(int drive, FindVolume *v) {
    sqlite3 *s = findOpen(drive, 1);
    if (!s)
        return 0;
    sqlite3_progress_handler(s, 4096, findAbort, NULL);
    int ok = findVolumeCurrent(s, v->volume) &&
             findSQL(s, "BEGIN; UPDATE entry SET stamp=-1 WHERE path IS NOT NULL;"
                         " UPDATE coverage SET complete=0,partial=0; COMMIT;");
    sqlite3_close(s);
    return ok;
}
#endif
static void findCloseVolume(FindVolume *v) {
    if (v->handle && v->handle != INVALID_HANDLE_VALUE) {
        DWORD bytes;
        CancelIoEx(v->handle, &v->watch);
        if (v->watch.hEvent)
            GetOverlappedResult(v->handle, &v->watch, &bytes, TRUE);
        CloseHandle(v->handle);
    }
    if (v->watch.hEvent)
        CloseHandle(v->watch.hEvent);
    if (v->journal && v->journal != INVALID_HANDLE_VALUE)
        CloseHandle(v->journal);
    free(v->buffer);
    *v = (FindVolume){0};
}
#ifdef LUMA_TEST
static void findWatchFailed(int drive, FindVolume *v) {
    findCloseVolume(v);
    v->retryAt = now() + 2000;
    InterlockedExchange(findRepair + drive, 1);
    findStatus(drive, FIND_ERROR);
}
static void findWatchDrive(int drive, FindVolume *v) {
    if (!findInitVolume(v, drive)) {
        findWatchFailed(drive, v);
        return;
    }
    v->ready = v->sync = 1;
    sqlite3 *s = findOpen(drive, 0);
    int partial = 0;
    int saved = s && findVolumeCurrent(s, v->volume);
    v->cold = !saved || !findCoverage(s, &partial);
    sqlite3_close(s);
    if (saved) {
        s = findOpen(drive, 1);
        if (s)
            packTrack(s);
        sqlite3_close(s);
    }
    findStatus(drive, v->cold ? FIND_BUILDING : FIND_SAVED);
}
static DWORD WINAPI findMaintainDrive(void *arg) {
    int i = (int)(intptr_t)arg;
    DWORD bit = 1u << i;
    FindVolume volume = {0}, *v = &volume;
    findWatchDrive(i, v);
    while (!findClosing) {
        if (!v->ready && v->retryAt && now() >= v->retryAt)
            findWatchDrive(i, v);
        if (v->ready && (InterlockedAnd(&findRecheck, (LONG)~bit) & bit)) {
            if (findResetDrive(i, v)) {
                v->cold = v->sync = 1;
                v->stage = FIND_SYNC_BEGIN;
                findStatus(i, FIND_BUILDING);
            } else
                findWatchFailed(i, v);
        }
        if (v->ready && WaitForSingleObject(v->watch.hEvent, v->sync ? 0 : 100) == WAIT_OBJECT_0) {
            DWORD size = 0;
            BOOL completed = GetOverlappedResult(v->handle, &v->watch, &size, FALSE);
#ifdef LUMA_TEST
            DWORD notifyError = completed ? 0 : GetLastError();
#endif
            BYTE *batch = completed && size && size <= FIND_WATCH_BYTES ? malloc(size) : NULL;
            if (batch)
                memcpy(batch, v->buffer, size);
            if (!findArm(v)) {
                findWatchFailed(i, v);
            } else {
                int update = batch ? findApply(i, v, batch, size) : 0;
                if (!update) {
#ifdef LUMA_TEST
                    if (findTestTrace)
                        fprintf(stderr, "file-watch %.0f %c loss bytes=%lu error=%lu phase=%d\n",
                                now(), 'A' + i, size, notifyError, v->stage);
#endif
                    InterlockedExchange(findRepair + i, 1);
                    if (v->sync && v->stage != FIND_SYNC_BEGIN)
                        v->lost = 1;
                    else
                        v->sync = 1;
                    if (!v->cold)
                        findStatus(i, FIND_SAVED);
                } else if (update == 1)
                    PostMessageW(app, FIND_CHANGED, 0, 0);
            }
            free(batch);
        }
        if (v->ready && v->sync && !findClosing) {
            int state = findSync(i, v);
            if (state == FIND_ERROR) {
                findWatchFailed(i, v);
                continue;
            }
            v->cold = state == FIND_BUILDING;
            if (!v->sync) {
                if (v->lost) {
                    v->lost = 0;
                    v->sync = 1;
                    state = FIND_SAVED;
                } else
                    InterlockedExchange(findRepair + i, 0);
            }
            findStatus(i, state);
        } else if (!v->ready)
            Sleep(100);
    }
    findCloseVolume(v);
    return 0;
}
static DWORD WINAPI findMaintain(void *unused) {
    HANDLE lanes[26];
    int count = 0;
    for (int i = 0; i < 26 && !findClosing; i++)
        if (findMask & (1u << i)) {
            HANDLE worker = CreateThread(NULL, 0, findMaintainDrive, (void *)(intptr_t)i, 0, NULL);
            if (worker)
                lanes[count++] = worker;
            else
                findStatus(i, FIND_ERROR);
        }
    while (!findClosing)
        Sleep(100);
    for (int i = 0; i < count; i++)
        CancelSynchronousIo(lanes[i]);
    if (count)
        WaitForMultipleObjects(count, lanes, TRUE, 1500);
    for (int i = 0; i < count; i++)
        CloseHandle(lanes[i]);
    return 0;
}
#endif

extern Q lens_search_amount(const char *, size_t);
extern Q lens_search_age(const char *, size_t);
enum { FIND_WORD, FIND_EXCLUDE, FIND_PATH, FIND_PATTERN, FIND_EXT, FIND_KIND, FIND_TYPE,
       FIND_MIN, FIND_MAX, FIND_OLDER, FIND_NEWER };
typedef struct {
    WCHAR *text;
    int kind;
    Q limit;
} FindTerm;
typedef struct {
    WCHAR words[2200], rank[1100], fts[4096];
    WCHAR pathSeed[1100], parentPath[CAP];
    const WCHAR *firstWord;
    sqlite3_int64 lastParent;
    int count, directory, volume;
    FindTerm terms[512];
} FindFilter;
static const struct {
    const WCHAR *prefix, *value;
    int kind;
} findAliases[] = {
    {L"folder:", L"dir", FIND_TYPE}, {L"file:", L"file", FIND_TYPE},
    {L"audio:", L"audio", FIND_KIND}, {L"zip:", L"archive", FIND_KIND},
    {L"doc:", L"document", FIND_KIND}, {L"exe:", L"app", FIND_KIND},
    {L"pic:", L"image", FIND_KIND}, {L"image:", L"image", FIND_KIND},
    {L"video:", L"video", FIND_KIND}
};
static int findPrefix(const WCHAR *s, const WCHAR *prefix) {
    return !wcsncmp(s, prefix, wcslen(prefix));
}
static const WCHAR *findLetter(const WCHAR *p) {
    return p + (p[0] >= 0xd800 && p[0] <= 0xdbff && p[1] >= 0xdc00 && p[1] <= 0xdfff ? 2 : 1);
}
static int findRankGap(WCHAR c) { return c == ' ' || c == '-' || c == '_' || c == '.'; }
static int findGram(const WCHAR *word, int wild, WCHAR *gram) {
    const WCHAR *p = word;
    for (int i = 0; i < 3; i++) {
        if (!*p || *p < 32 || *p == '"' || (wild && (*p == '*' || *p == '?')))
            return 0;
        p = findLetter(p);
    }
    int n = (int)(p - word);
    gram[0] = '"';
    wmemcpy(gram + 1, word, n);
    gram[n + 1] = '"';
    gram[n + 2] = 0;
    return 1;
}
static void findParse(FindFilter *f, const WCHAR *query) {
    WCHAR *out = f->words;
    const WCHAR *at = query;
    f->volume = -1;
    while (*at && f->count < len(f->terms)) {
        while (*at && iswspace(*at))
            at++;
        if (!*at)
            break;
        WCHAR term[1100], *p = term;
        int quoted = 0;
        do {
            if (*at == '"')
                quoted = !quoted;
            else
                *p++ = *at;
            at++;
        } while (*at && (quoted || !iswspace(*at)));
        *p = 0;
        if (p == term)
            continue;
        findFold(term, out, len(f->words) - (out - f->words));
        WCHAR *s = out;
        out += wcslen(out) + 1;
        for (int i = 0; i < len(findAliases); i++)
            if (findPrefix(s, findAliases[i].prefix) && f->count + 1 < len(f->terms)) {
                f->terms[f->count++] = (FindTerm){(WCHAR *)findAliases[i].value, findAliases[i].kind, 0};
                s += wcslen(findAliases[i].prefix);
                break;
            }
        if (!*s)
            continue;
        int k = FIND_WORD;
        Q limit = 0;
        if (findPrefix(s, L"size:"))
            s += 5;
        if (*s == '>' || *s == '<') {
            k = *s++ == '>' ? FIND_MIN : FIND_MAX;
            char value[1024];
            int n = WideCharToMultiByte(CP_UTF8, 0, s, -1, value, len(value), NULL, NULL);
            limit = n ? lens_search_amount(value, n - 1) : 0;
        } else if (findPrefix(s, L"older:") || findPrefix(s, L"newer:")) {
            k = *s == 'o' ? FIND_OLDER : FIND_NEWER;
            s += 6;
            char value[1024];
            int n = WideCharToMultiByte(CP_UTF8, 0, s, -1, value, len(value), NULL, NULL);
            Q age = n ? lens_search_age(value, n - 1) : 0, clock = clockNow();
            limit = age ? clock - min(age, clock) : k == FIND_OLDER ? 0 : UINT32_MAX;
        } else if (findPrefix(s, L"ext:"))
            k = FIND_EXT, s += 4;
        else if (findPrefix(s, L"kind:"))
            k = FIND_KIND, s += 5;
        else if (findPrefix(s, L"type:"))
            k = FIND_TYPE, s += 5;
        else if (*s == '-' && s[1])
            k = FIND_EXCLUDE, s++;
        else if (findPrefix(s, L"path:") || wcspbrk(s, L"\\/") || (s[0] >= 'a' && s[0] <= 'z' && s[1] == ':')) {
            if (findPrefix(s, L"path:"))
                s += 5;
            k = FIND_PATH;
            for (WCHAR *slash = s; *slash; slash++)
                if (*slash == '/')
                    *slash = '\\';
            if (s[0] >= 'a' && s[0] <= 'z' && s[1] == ':')
                f->volume = s[0] - 'a';
            if (!*f->pathSeed && !wcspbrk(s, L"*?")) {
                const WCHAR *end = s + wcslen(s);
                while (end > s && end[-1] == '\\')
                    end--;
                const WCHAR *start = end;
                while (start > s && start[-1] != '\\')
                    start--;
                if (start > s && end > start) {
                    wmemcpy(f->pathSeed, start, end - start);
                    f->pathSeed[end - start] = 0;
                }
            }
        } else if (wcspbrk(s, L"*?"))
            k = FIND_PATTERN;
        f->terms[f->count++] = (FindTerm){s, k, limit};
        if (k == FIND_WORD) {
            if (!f->firstWord)
                f->firstWord = s;
            WCHAR *rank = f->rank + wcslen(f->rank);
            for (const WCHAR *p = s; *p; p++)
                if (!findRankGap(*p))
                    *rank++ = *p;
            *rank = 0;
        }
        if (k == FIND_WORD || k == FIND_PATTERN) {
            // Every required literal contributes trigrams. Quoting avoids FTS query operators.
            for (const WCHAR *t = s; *t && wcslen(f->fts) < len(f->fts) - 14; t = findLetter(t)) {
                WCHAR gram[9];
                if (!findGram(t, k == FIND_PATTERN, gram) || wcsstr(f->fts, gram))
                    continue;
                if (*f->fts)
                    wcscat(f->fts, L" AND ");
                wcscat(f->fts, gram);
            }
        } else if (k == FIND_EXT && *s && !wcspbrk(s, L",;") && wcslen(f->fts) < len(f->fts) - 14) {
            WCHAR ending[1101], gram[9];
            swprintf(ending, len(ending), L".%ls", s);
            if (findGram(ending, 0, gram)) {
                if (*f->fts)
                    wcscat(f->fts, L" AND ");
                wcscat(f->fts, gram);
            }
        }
    }
    f->directory = -1;
    for (int i = 0; i < f->count; i++)
        if (f->terms[i].kind == FIND_TYPE && !wcscmp(f->terms[i].text, L"dir"))
            f->directory = 1;
        else if (f->terms[i].kind == FIND_TYPE && !wcscmp(f->terms[i].text, L"file"))
            f->directory = 0;
}
static int findGlob(const WCHAR *text, const WCHAR *pattern) {
    const WCHAR *star = NULL, *known = NULL;
    while (*text) {
        if (*pattern == '*')
            star = ++pattern, known = text;
        else if (*pattern == '?')
            pattern++, text = findLetter(text);
        else if (*pattern == *text)
            pattern++, text++;
        else if (star)
            pattern = star, text = known = findLetter(known);
        else
            return 0;
    }
    while (*pattern == '*')
        pattern++;
    return !*pattern;
}
static int findAmong(const WCHAR *set, const WCHAR *word) {
    size_t n = wcslen(word);
    if (!n)
        return 0;
    for (const WCHAR *p = set; p; ) {
        const WCHAR *end = wcspbrk(p, L",;");
        if ((end ? (size_t)(end - p) : wcslen(p)) == n && !wcsncmp(p, word, n))
            return 1;
        p = end ? end + 1 : NULL;
    }
    return 0;
}
static int findJoinPath(WCHAR *out, const WCHAR *folder, const WCHAR *name) {
    size_t n = wcslen(folder);
    return n && swprintf(out, CAP, L"%ls%ls%ls", folder, folder[n - 1] == '\\' ? L"" : L"\\", name) >= 0;
}
static int findShared(const WCHAR *folder, const WCHAR *name) {
    WCHAR path[CAP], native[CAP + 16];
    if (!findJoinPath(path, folder, name) || !nativePath(path, native, len(native)))
        return 0;
    HANDLE h = CreateFileW(native, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                            NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    BY_HANDLE_FILE_INFORMATION info;
    int shared = GetFileInformationByHandle(h, &info) && info.nNumberOfLinks > 1 &&
                 !(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT);
    CloseHandle(h);
    return shared;
}
static int findMatchFields(FindFilter *f, const WCHAR *name, const WCHAR *folder,
                           Q size, Q changed, int dir, const WCHAR *actual, sqlite3_int64 parent) {
    int ok = name != NULL;
    WCHAR folded[CAP];
    int pathReady = 0, shared = 0;
    for (int i = 0; i < f->count && ok; i++) {
        FindTerm *t = f->terms + i;
        WCHAR *s = t->text;
        switch (t->kind) {
        case FIND_WORD: ok = wcsstr(name, s) != NULL; break;
        case FIND_EXCLUDE: ok = wcsstr(name, s) == NULL; break;
        case FIND_PATTERN: ok = findGlob(name, s); break;
        case FIND_PATH:
            if (!pathReady) {
                if (f->lastParent != parent) {
                    if (!folder) {
                        ok = 0;
                        break;
                    }
                    findFold(folder, f->parentPath, CAP);
                    f->lastParent = parent;
                }
                size_t n = wcslen(f->parentPath);
                wmemcpy(folded, f->parentPath, n + 1);
                if (n && n + wcslen(name) + 2 < CAP) {
                    if (folded[n - 1] != '\\')
                        folded[n++] = '\\';
                    wcscpy(folded + n, name);
                }
                pathReady = 1;
            }
            ok = wcspbrk(s, L"*?") ? findGlob(folded, s) : wcsstr(folded, s) != NULL;
            break;
        case FIND_EXT:
        case FIND_KIND: {
            const WCHAR *dot = wcsrchr(name, '.');
            if (t->kind == FIND_EXT)
                ok = !dir && dot && dot != name && findAmong(s, dot + 1);
            else {
                char ext[17] = "";
                WCHAR family[24];
                if (dot && dot != name)
                    WideCharToMultiByte(CP_UTF8, 0, dot + 1, -1, ext, len(ext), NULL, NULL);
                ext[len(ext) - 1] = 0;
                swprintf(family, len(family), L"%hs", families[familyOf(ext)].term);
                ok = !dir && findAmong(s, family);
            }
            break;
        }
        case FIND_TYPE:
            if (!wcscmp(s, L"shared"))
                shared = 1, ok = !dir;
            else
                ok = dir ? !wcscmp(s, L"dir") : !wcscmp(s, L"file");
            break;
        case FIND_MIN: ok = size > t->limit; break;
        case FIND_MAX: ok = size < t->limit; break;
        case FIND_OLDER: ok = changed && changed < t->limit; break;
        case FIND_NEWER: ok = changed >= t->limit; break;
        }
    }
    if (ok && shared)
        ok = folder && actual && findShared(folder, actual);
    return ok;
}
#ifdef LUMA_TEST
static void findMatch(sqlite3_context *ctx, int argc, sqlite3_value **v) {
    FindFilter *f = sqlite3_user_data(ctx);
    sqlite3_result_int(ctx, findMatchFields(f, sqlite3_value_text16(v[0]), sqlite3_value_text16(v[1]),
                       sqlite3_value_int64(v[2]), sqlite3_value_int64(v[3]), sqlite3_value_int(v[4]),
                       sqlite3_value_text16(v[5]), sqlite3_value_int64(v[6])));
}
#endif
static int findRankName(const FindFilter *f, const WCHAR *name) {
    int rank = 2;
    if (name && *f->rank) {
        const WCHAR *wanted = f->rank;
        while (*wanted) {
            while (findRankGap(*name))
                name++;
            if (*name != *wanted)
                break;
            name++, wanted++;
        }
        if (!*wanted) {
            while (findRankGap(*name))
                name++;
            rank = *name ? 1 : 0;
        }
    }
    return rank;
}
#ifdef LUMA_TEST
static void findRank(sqlite3_context *ctx, int argc, sqlite3_value **v) {
    sqlite3_result_int(ctx, findRankName(sqlite3_user_data(ctx), sqlite3_value_text16(v[0])));
}
#endif
static int findCompareName(const WCHAR *a, const WCHAR *b) {
    return CompareStringOrdinal(a, -1, b, -1, TRUE) - CSTR_EQUAL;
}
static int findCompare(const FindRow *a, const FindRow *b, int order, int reverse) {
    int cmp = order == 0 ? a->rank - b->rank :
              order == 2 ? findCompareName(a->folder, b->folder) :
              order == 3 ? (a->size > b->size) - (a->size < b->size) :
              order == 4 ? (a->changed > b->changed) - (a->changed < b->changed) : 0;
    if (cmp)
        return reverse ? -cmp : cmp;
    cmp = findCompareName(a->name, b->name);
    if (cmp)
        return order == 1 && reverse ? -cmp : cmp;
    cmp = findCompareName(a->folder, b->folder);
    if (cmp)
        return cmp;
    cmp = wcscmp(a->name, b->name);
    return cmp ? cmp : wcscmp(a->folder, b->folder);
}
#ifdef LUMA_TEST
static int findCollate(void *unused, int an, const void *a, int bn, const void *b) {
    return CompareStringOrdinal(a, an / (int)sizeof(WCHAR), b, bn / (int)sizeof(WCHAR), TRUE) - CSTR_EQUAL;
}
typedef struct {
    FindRow row;
    int order, reverse, direction;
} FindBoundary;
static void findAfter(sqlite3_context *ctx, int argc, sqlite3_value **v) {
    FindBoundary *b = sqlite3_user_data(ctx);
    FindRow row = {(WCHAR *)sqlite3_value_text16(v[0]), (WCHAR *)sqlite3_value_text16(v[1]),
                   sqlite3_value_int64(v[2]), sqlite3_value_int64(v[3]), 0, sqlite3_value_int(v[4])};
    sqlite3_result_int(ctx, row.name && row.folder &&
                       b->direction * findCompare(&row, &b->row, b->order, b->reverse) > 0);
}
static void findReadDrive(FindPage *p, FindFilter *f, int drive, int order, int reverse, FindAnchor *anchor) {
    sqlite3 *s = findOpen(drive, 0);
    if (!s) {
        p->error = 1;
        return;
    }
    sqlite3_create_collation(s, "filename", SQLITE_UTF16, NULL, findCollate);
    f->lastParent = 0;
    sqlite3_create_function(s, "match_entry", 7, SQLITE_UTF16, f, findMatch, NULL, NULL);
    sqlite3_create_function(s, "rank_entry", 1, SQLITE_UTF16 | SQLITE_DETERMINISTIC, f, findRank, NULL, NULL);
    int back = anchor->pageDirection < 0;
    FindBoundary boundary = {{anchor->name, anchor->folder, anchor->size, anchor->changed, 0, anchor->rank},
                             order, reverse, anchor->pageDirection};
    if (anchor->pageDirection)
        sqlite3_create_function(s, "after_entry", 5, SQLITE_UTF16 | SQLITE_DETERMINISTIC, &boundary, findAfter, NULL, NULL);
    sqlite3_progress_handler(s, 512, findAbort, &p->serial);
    static const char *const orders[] = {"7", "e.name COLLATE filename", "d.path COLLATE filename", "e.size", "e.changed"};
    sqlite3_stmt *q = NULL;
    char sql[1300], area[420];
    WCHAR seedGram[9] = L"";
    findGram(f->pathSeed, 0, seedGram);
    for (int fts = *f->fts || *seedGram; fts >= 0 && !q; fts--) {
        *area = 0;
        if (*f->pathSeed)
            snprintf(area, len(area),
                "WITH RECURSIVE area(id) AS (SELECT seed.id FROM entry seed %s"
                " WHERE substr(seed.label,1,length(?3))=?3"
                " UNION SELECT child.id FROM area JOIN entry child ON child.parent=area.id)"
                " ",
                fts && *seedGram ? "JOIN names ON seed.id=names.rowid AND names MATCH ?4" : "");
        snprintf(sql, len(sql),
                 "%sSELECT e.name,d.path,e.size,e.changed,e.dir,e.id,rank_entry(e.label)"
                 " FROM %s JOIN entry d ON d.id=e.parent %s"
                 " WHERE 1 %s %s %s %s"
                 " ORDER BY %s %s,e.name COLLATE filename %s,d.path COLLATE filename %s,"
                 " e.name COLLATE binary %s,d.path COLLATE binary %s LIMIT %d;",
                 area, *area ? "area JOIN entry e ON e.id=area.id" : "entry e",
                 fts && *f->fts ? "JOIN names ON e.id=names.rowid AND names MATCH ?1" : "",
                 f->firstWord ? "AND instr(e.label,?2)>0" : "",
                 f->directory < 0 ? "" : f->directory ? "AND e.dir=1" : "AND e.dir=0",
                 f->count == 1 && (f->firstWord || f->directory >= 0) ? "" :
                     "AND match_entry(e.label,d.path,e.size,e.changed,e.dir,e.name,e.parent)",
                 anchor->pageDirection ? "AND after_entry(e.name,d.path,e.size,e.changed,rank_entry(e.label))" : "",
                 orders[order], (reverse ^ back) ? "DESC" : "ASC",
                 ((order == 1 && reverse) ^ back) ? "DESC" : "ASC", back ? "DESC" : "ASC",
                 back ? "DESC" : "ASC", back ? "DESC" : "ASC", FIND_PAGE + 1);
        q = findPrepare(s, sql);
        if (q && fts && *f->fts)
            findBind(q, 1, f->fts);
        if (q && f->firstWord)
            findBind(q, 2, f->firstWord);
        if (q && *area)
            findBind(q, 3, f->pathSeed);
        if (q && fts && *seedGram)
            findBind(q, 4, seedGram);
    }
    int step = SQLITE_DONE;
    while (q && (step = sqlite3_step(q)) == SQLITE_ROW && !findAbort(&p->serial)) {
        FindRow row = {NULL, NULL, sqlite3_column_int64(q, 2), sqlite3_column_int64(q, 3),
                       sqlite3_column_int(q, 4), sqlite3_column_int(q, 6)};
        const WCHAR *name = sqlite3_column_text16(q, 0), *path = sqlite3_column_text16(q, 1);
        if (!name || !path) {
            p->error = 1;
            break;
        }
        row.name = (WCHAR *)name;
        row.folder = (WCHAR *)path;
        // Each drive is sorted. Once a row falls past the page, the rest do too.
        int direction = back ? -1 : 1;
        if (p->count == FIND_PAGE && direction * findCompare(&row, p->row + p->count - 1, order, reverse) >= 0) {
            p->more = 1;
            break;
        }
        row.name = _wcsdup(name);
        row.folder = _wcsdup(path);
        if (!row.name || !row.folder) {
            free(row.name);
            free(row.folder);
            p->error = 1;
            break;
        }
        row.mark = fileNameMark(row.name, row.dir);
        int at = p->count;
        if (at == FIND_PAGE) {
            at--;
            free(p->row[at].name);
            free(p->row[at].folder);
            p->more = 1;
        } else
            p->count++;
        while (at && direction * findCompare(&row, p->row + at - 1, order, reverse) < 0) {
            p->row[at] = p->row[at - 1];
            at--;
        }
        p->row[at] = row;
    }
    if (!q || (step != SQLITE_ROW && step != SQLITE_DONE && step != SQLITE_INTERRUPT))
        p->error = 1;
    sqlite3_finalize(q);
    sqlite3_close(s);
}
#endif
#include "findpack.h"
#include "findmigration.h"
#include "findnative.h"
typedef struct {
    FindPage *page;
    FindFilter filter;
    FindAnchor *anchor;
    int drive, order, reverse;
} FindReadJob;
static DWORD WINAPI findQueryDrive(void *arg) {
    FindReadJob *job = arg;
    if (!packReadDrive(job->page, &job->filter, job->drive, job->order, job->reverse, job->anchor)) {
        job->page->totalKnown = 0;
#ifdef LUMA_TEST
        if (!findUsesPacked()) {
            findReadDrive(job->page, &job->filter, job->drive, job->order, job->reverse, job->anchor);
            return 0;
        }
#endif
        job->page->error = findState[job->drive] != FIND_BUILDING;
    }
    return 0;
}
static void findJoinPages(FindPage *page, FindPage *part, int order, int reverse, int sign) {
    FindRow merged[FIND_PAGE];
    int a = 0, b = 0, count = 0;
    while (count < FIND_PAGE && (a < page->count || b < part->count)) {
        if (b == part->count || (a < page->count &&
            sign * findCompare(page->row + a, part->row + b, order, reverse) <= 0))
            merged[count++] = page->row[a++];
        else
            merged[count++] = part->row[b++];
    }
    page->more |= part->more || a < page->count || b < part->count;
    page->error |= part->error;
    page->totalKnown &= part->totalKnown;
    page->total += part->total;
    while (a < page->count)
        packFreeRow(page->row + a++);
    while (b < part->count)
        packFreeRow(part->row + b++);
    memcpy(page->row, merged, count * sizeof(*merged));
    page->count = count;
    free(part);
}
static DWORD WINAPI findQueries(void *unused) {
    while (WaitForSingleObject(findWake, INFINITE) == WAIT_OBJECT_0 && !findClosing) {
        AcquireSRWLockShared(&findGate);
        typeof(findJob) task = findJob;
        ReleaseSRWLockShared(&findGate);
        if (!*task.query)
            continue;
        FindPage *p = calloc(1, sizeof *p);
        if (!p)
            continue;
        p->serial = task.serial;
        p->totalKnown = 1;
#ifdef LUMA_TEST
        p->submitted = task.submitted;
#endif
        FindFilter f = {0};
        findParse(&f, task.query);
        FindReadJob *jobs = calloc(26, sizeof(*jobs));
        HANDLE workers[26] = {0};
        int sign = task.anchor.pageDirection < 0 ? -1 : 1;
#ifdef LUMA_TEST
        double started = now();
#endif
        for (int i = 0; i < 26 && !findAbort(&p->serial); i++)
            if ((task.drive < 0 || task.drive == i) && (f.volume < 0 || f.volume == i) &&
                findState[i] >= FIND_BUILDING && findState[i] <= FIND_PARTIAL &&
#ifdef LUMA_TEST
                (findTestFrozen || !findUsesPacked() || findSearchable[i])) {
#else
                findSearchable[i]) {
#endif
                FindPage *part = jobs ? calloc(1, sizeof(*part)) : NULL;
                if (!part) {
                    p->totalKnown = 0;
                    p->error = 1;
                    continue;
                }
                part->serial = p->serial;
                part->totalKnown = 1;
                jobs[i] = (FindReadJob){part, f, &task.anchor, i, task.order, task.reverse};
                if (task.drive < 0 && f.volume < 0)
                    workers[i] = CreateThread(NULL, 0, findQueryDrive, jobs + i, 0, NULL);
                if (!workers[i])
                    findQueryDrive(jobs + i);
            }
        for (int i = 0; jobs && i < 26; i++)
            if (jobs[i].page) {
                if (workers[i]) {
                    WaitForSingleObject(workers[i], INFINITE);
                    CloseHandle(workers[i]);
                }
                findJoinPages(p, jobs[i].page, task.order, task.reverse, sign);
            }
        free(jobs);
        if (task.anchor.pageDirection < 0) {
            for (int i = 0, j = p->count - 1; i < j; i++, j--) {
                FindRow row = p->row[i];
                p->row[i] = p->row[j];
                p->row[j] = row;
            }
            p->back = p->more;
            p->more = 1;
        } else
            p->back = task.anchor.pageDirection > 0;
#ifdef LUMA_TEST
        p->finished = now();
        if (findTestQueryTimes && !findAbort(&p->serial))
            fprintf(stderr, "query %ld queue %.2f worker %.2f\n", p->serial, started - p->submitted, p->finished - started);
#endif
        if (findAbort(&p->serial) || !PostMessageW(app, FIND_DONE, 0, (LPARAM)p))
            freeFindPage(p);
    }
    for (int i = 0; i < 26; i++)
        packClose(packViews + i);
    return 0;
}
static void findStart(void) {
    if (findWake)
        return;
    WCHAR home[600];
#ifdef LUMA_TEST
    const WCHAR *cache = L"\\file-search-v1";
#else
    const WCHAR *cache = L"\\file-search-v2";
#endif
    if (!homeOf(home, len(home), L"") || !makeFolder(home) ||
        !homeOf(findHome, len(findHome), cache) || !makeFolder(findHome))
        return;
#ifndef LUMA_TEST
    if (!homeOf(findLegacyHome, len(findLegacyHome), L"\\file-search-v1") ||
        !homeOf(findRetiredHome, len(findRetiredHome), L"\\file-search-v1.retired")) return;
#endif
    DWORD connected = GetLogicalDrives();
    for (int i = 0; i < 26; i++) {
        WCHAR root[] = {'A' + i, ':', '\\', 0};
        if ((connected & (1u << i)) && GetDriveTypeW(root) == DRIVE_FIXED) {
            findMask |= 1u << i;
            findState[i] = FIND_QUEUED;
#ifdef LUMA_TEST
            if (findTestFrozen) {
                WCHAR path[660];
                packPath(i, path, len(path), L".packed");
                findState[i] = GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES ? FIND_ERROR : FIND_READY;
            }
#endif
        }
    }
    findWake = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (findWake) {
        findReader = CreateThread(NULL, 0, findQueries, NULL, 0, NULL);
#ifdef LUMA_TEST
        if (findTestFrozen)
            return;
        if (!findUsesPacked()) {
            findWriter = CreateThread(NULL, 0, findMaintain, NULL, 0, NULL);
            findPacker = CreateThread(NULL, 0, packMaintain, NULL, 0, NULL);
        } else
#endif
        {
            findWriter = CreateThread(NULL, 0, findNativeMaintain, NULL, 0, NULL);
            findPacker = CreateThread(NULL, 0, findNativePacker, NULL, 0, NULL);
        }
        if (findPacker)
            SetThreadPriority(findPacker, THREAD_PRIORITY_BELOW_NORMAL);
        if (findWriter)
            SetThreadPriority(findWriter, THREAD_PRIORITY_BELOW_NORMAL);
    }
}
