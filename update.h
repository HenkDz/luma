// Finding and installing a new version. Luma.exe is never without a whole program at any moment:
//
//  1. The new version is downloaded beside Luma.exe under a name of its own, locked against writing, and checked.
//  2. It starts from there, unseen, while this Luma still runs. It opens its window and the saved scan and says "ready".
//  3. Only then this Luma closes, and the new one puts itself in the place of Luma.exe with a single rename.
//
// If the new one does not get to "ready", its file goes away and nothing has happened. The lock from step 1 is handed on
// until the rename, so what was checked is what runs and what stays.
#define UPDATED (WM_APP + 14)
enum { UP_IDLE, UP_CHECKS, UP_CURRENT, UP_OFFER, UP_GETS, UP_PROVES, UP_HOLDS, UP_STARTS, UP_FAILED, UP_LEAVES };
enum { F_NONE, F_OFFLINE, F_TIMEOUT, F_UNSAFE, F_LIMIT, F_SERVER, F_NORELEASE, F_ANSWER, F_FILES, F_CANCELLED, F_SPACE, F_FOLDER, F_CUT, F_SUM,
       F_VERIFY, F_START, F_TWO, F_SETTINGS };
enum { CHECK_NONE, CHECK_CURRENT, CHECK_AVAILABLE, CHECK_FAILED, CHECK_CANCELLED };
#define PAGE_URL L"https://github.com/HenkDz/luma/releases/latest"
static struct {
    int state, fail, quiet; // quiet: the daily check, which speaks up only when there is something new.
    int later, asked;       // Put off until the next check. The question was open in this window.
    Version own;
    Q checked;
    int result;
    Release offer, next;    // The worker writes `next`. The window copies it.
    HANDLE thread, cancel, go;
    volatile LONG got, phase;
    const WCHAR *volatile why;
    float scroll, all;
} up;
static const WCHAR *windowClass = L"LumaIndexV60";
static WCHAR *forwarded; // Options of this start that the new version gets as well.

// The choice, in a file of its own so that 0.8 and earlier leave it alone -------------------------------------
typedef struct {
    int check; // NOT_ASKED, KEEP_OFF or KEEP_ON.
    Q last;    // The last daily check, successful or not.
    Version skip;
    Q checked; // The latest manual or daily result shown in Settings.
    U result;
} Choice;
static volatile LONG updatesOff; // Turned off in this window, whatever the file says.
static void readChoice(Choice *c) {
    WCHAR path[700];
    char s[300] = {0};
    DWORD n = 0;
    *c = (Choice){KEEP_OFF};
    if (!homeOf(path, len(path), L"\\update.txt"))
        return;
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        if (!updatesOff && (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND))
            c->check = NOT_ASKED;
        return;
    }
    int ok = ReadFile(h, s, sizeof s - 1, &n, NULL) && n < sizeof s - 1 && strlen(s) == n, check_ = NOT_ASKED;
    CloseHandle(h);
    for (char *p = s; ok && *p;) {
        char *end = strchr(p, '\n');
        if (!end || end - p < 2 || end[-1] != '\r') { // Cut short.
            ok = 0;
            break;
        }
        end[-1] = 0;
        if (!strncmp(p, "check=", 6)) {
            ok = (p[6] == '0' || p[6] == '1') && !p[7];
            check_ = p[6] == '1' ? KEEP_ON : KEEP_OFF;
        } else if (!strncmp(p, "last=", 5)) {
            char *stop_;
            c->last = _strtoui64(p + 5, &stop_, 10);
            ok = p[5] >= '0' && p[5] <= '9' && !*stop_;
        } else if (!strncmp(p, "checked=", 8)) {
            char *end_;
            Q value = _strtoui64(p + 8, &end_, 10);
            if (p[8] >= '0' && p[8] <= '9' && !*end_)
                c->checked = value;
        } else if (!strncmp(p, "result=", 7)) {
            if (p[7] >= '1' && p[7] <= '0' + CHECK_CANCELLED && !p[8])
                c->result = p[7] - '0';
        } else if (!strncmp(p, "skip=", 5))
            ok = readVersion(p + 5, &c->skip); // Other names may come from a later version.
        p = end + 1;
    }
    c->check = ok && !updatesOff ? check_ : KEEP_OFF;
    if (!ok || !c->checked)
        c->result = CHECK_NONE;
}
static int writeChoice(const Choice *c) {
    WCHAR path[700], temp[700];
    char s[200];
    DWORD n = 0;
    static volatile LONG serial;
    if (!homeOf(path, len(path), L"") || !makeFolder(path) || !homeOf(path, len(path), L"\\update.txt"))
        return 0;
    swprintf(temp, len(temp), L"%ls.%lu-%ld.tmp", path, GetCurrentProcessId(), InterlockedIncrement(&serial));
    int k = c->check == NOT_ASKED ? 0 : sprintf(s, "check=%d\r\n", c->check == KEEP_ON);
    if (c->last)
        k += sprintf(s + k, "last=%llu\r\n", c->last);
    if (c->skip.part[0] | c->skip.part[1] | c->skip.part[2])
        k += sprintf(s + k, "skip=%u.%u.%u\r\n", c->skip.part[0], c->skip.part[1], c->skip.part[2]);
    if (c->checked && c->result)
        k += sprintf(s + k, "checked=%llu\r\nresult=%u\r\n", c->checked, c->result);
    HANDLE h = CreateFileW(temp, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    int ok = h != INVALID_HANDLE_VALUE && WriteFile(h, s, k, &n, NULL) && n == (DWORD)k && FlushFileBuffers(h);
    if (h != INVALID_HANDLE_VALUE)
        CloseHandle(h);
    ok = ok && MoveFileExW(temp, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    if (!ok && h != INVALID_HANDLE_VALUE)
        DeleteFileW(temp);
    return ok;
}

// The downloaded file ------------------------------------------------------------------------
// Its name is written down before it exists, so a later start can remove exactly this file after a crash.
static HANDLE lockUpdate(DWORD wait) {
    const WCHAR *name = L"Local\\Luma-update";
#ifdef LUMA_TEST // Each test plays a PC of its own.
    WCHAR mine[60];
    swprintf(mine, len(mine), L"%ls-%d", name, rig.port);
    name = mine;
#endif
    HANDLE m = CreateMutexW(NULL, FALSE, name);
    DWORD r = m ? WaitForSingleObject(m, wait) : WAIT_FAILED;
    if (r == WAIT_OBJECT_0 || r == WAIT_ABANDONED)
        return m;
    if (m)
        CloseHandle(m);
    return NULL;
}
static int isUpdateName(const WCHAR *path) { // Luma-update-<16 hex digits>.exe
    static const WCHAR head[] = L"Luma-update-";
    const WCHAR *s = wcsrchr(path, '\\');
    if (!s++ || wcslen(s) != len(head) - 1 + 20 || wcsncmp(s, head, len(head) - 1) || wcscmp(s + len(head) - 1 + 16, L".exe"))
        return 0;
    for (s += len(head) - 1; *s != '.'; s++)
        if (!((*s >= '0' && *s <= '9') || (*s >= 'a' && *s <= 'f')))
            return 0;
    return 1;
}
static int recordPath(WCHAR *out) { return homeOf(out, 700, L"\\update-file.txt"); }
static int writeRecord(const WCHAR *file) {
    WCHAR path[700];
    DWORD n, bytes_ = (DWORD)wcslen(file) * 2;
    if (!homeOf(path, len(path), L"") || !makeFolder(path) || !recordPath(path))
        return 0;
    HANDLE h = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    int ok = WriteFile(h, file, bytes_, &n, NULL) && n == bytes_ && FlushFileBuffers(h);
    CloseHandle(h);
    return ok;
}
static void dropRecord(void) {
    WCHAR path[700];
    if (recordPath(path))
        DeleteFileW(path);
}
// Removes what an interrupted update left. Needs lockUpdate(). Returns 0 while the file is still there.
static int clearLeftover(void) {
    WCHAR path[700];
    DWORD n = 0;
    if (!recordPath(path))
        return 1;
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND;
    WCHAR *file = calloc(CAP + 1, sizeof(WCHAR));
    int ok = file && ReadFile(h, file, CAP * sizeof(WCHAR), &n, NULL);
    CloseHandle(h);
    if (ok && isUpdateName(file)) {
        DWORD a = GetFileAttributesW(file);
        if (a != INVALID_FILE_ATTRIBUTES && !(a & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
            ok = DeleteFileW(file); // Fails while it runs, for example because it could not take its place.
    }
    free(file);
    if (ok)
        dropRecord();
    return ok;
}
// Where a program really is now. A program that renamed itself is found under its new name.
static int imagePath(HANDLE process, WCHAR *out) { // CAP + 16 characters, ready for long paths.
    WCHAR *s = malloc(CAP * sizeof(WCHAR));
    DWORD n = CAP;
    int ok = s && QueryFullProcessImageNameW(process, 0, s, &n);
    if (ok && !wcsncmp(s, L"\\\\?\\", 4))
        wcscpy(out, s);
    else
        ok = ok && nativePath(s, out, CAP + 16);
    free(s);
    return ok;
}
static int folderFail(DWORD e) { return e == ERROR_DISK_FULL || e == ERROR_HANDLE_DISK_FULL || e == ERROR_DISK_QUOTA_EXCEEDED ? F_SPACE : F_FOLDER; }

// The workers ---------------------------------------------------------------------------------
typedef struct {
    char *p;
    size_t n, cap;
} Pile;
static int pileUp(void *to, const BYTE *p, DWORD n) {
    Pile *a = to;
    if (n > a->cap - a->n)
        return 0;
    memcpy(a->p + a->n, p, n);
    a->n += n;
    return 1;
}
static int wireFail(int r) {
    static const BYTE to[] = {[WIRE_OFFLINE] = F_OFFLINE, [WIRE_TIMEOUT] = F_TIMEOUT, [WIRE_UNSAFE] = F_UNSAFE, [WIRE_LIMIT] = F_LIMIT, [WIRE_STATUS] = F_SERVER,
                              [WIRE_NONE] = F_NORELEASE, [WIRE_REFUSED] = F_UNSAFE, [WIRE_LONG] = F_ANSWER, [WIRE_CUT] = F_CUT, [WIRE_STOPPED] = F_CANCELLED, [WIRE_SINK] = F_ANSWER};
    return to[r];
}
#define A_DAY (24ull * 3600 * 10000000)
static DWORD WINAPI checkWork(void *quiet) {
    int fail = F_NONE;
    if (quiet) { // Yes must stand in the file, and the time is noted first. If either fails, nobody is contacted.
        Choice c;
        HANDLE m = lockUpdate(0);
        Q t = fileClock();
        readChoice(&c);
        int due = m && c.check == KEEP_ON && (t >= c.last ? t - c.last >= A_DAY : c.last - t > A_DAY);
        if (due) {
            c.last = t;
            due = writeChoice(&c);
        }
        if (m)
            unlockHome(m);
        if (!due) {
            PostMessageW(app, UPDATED, UP_IDLE, 0);
            return 0;
        }
    }
    Pile a = {malloc(ANSWER_MOST), 0, ANSWER_MOST};
    int r = a.p ? fetch(L"https://api.github.com/repos/HenkDz/luma/releases/latest", FROM_API, ANSWER_MOST, 40, up.cancel, pileUp, &a) : WIRE_OFFLINE;
    if (r)
        fail = wireFail(r);
    else {
        r = readAnswer(a.p, a.n, &up.next);
        fail = r == READ_OK ? F_NONE : r == READ_UNFINISHED ? F_NORELEASE : r == READ_FILES ? F_FILES : F_ANSWER;
    }
    free(a.p);
    PostMessageW(app, UPDATED, fail ? UP_FAILED : newer(up.next.is, up.own) > 0 ? UP_OFFER : UP_CURRENT, fail);
    return 0;
}
static HANDLE saving; // The download.
static DWORD saveError;
static int saveSome(void *to, const BYTE *p, DWORD n) {
    DWORD done;
#ifdef LUMA_TEST
    if (rig.full && up.got > 200000) {
        saveError = ERROR_DISK_FULL;
        return 0;
    }
#endif
    if (!WriteFile(saving, p, n, &done, NULL) || done != n) {
        saveError = GetLastError();
        return 0;
    }
    InterlockedAdd(&up.got, (LONG)n);
    if (up.got > 300000)
        stopPoint(3);
    return 1;
}
static void quoteTo(WCHAR *out, const WCHAR *s) { // One more argument, the way CommandLineToArgvW reads it.
    out += wcslen(out);
    *out++ = ' ';
    *out++ = '"';
    for (int slashes = 0;; s++) {
        if (*s == '\\') {
            slashes++;
            *out++ = *s;
            continue;
        }
        if (*s == '"' || !*s)
            while (slashes--)
                *out++ = '\\';
        if (!*s)
            break;
        if (*s == '"')
            *out++ = '\\';
        *out++ = *s;
        slashes = 0;
    }
    *out++ = '"';
    *out = 0;
}
static WCHAR *resumeAt; // Filled by the window before the new version starts: view, window place and location.
// Starts the checked file and waits until it is ready to take over. Returns F_NONE when it is.
static int startNew(const WCHAR *file, HANDLE lock) {
    HANDLE ready = CreateEventW(&(SECURITY_ATTRIBUTES){sizeof(SECURITY_ATTRIBUTES), NULL, TRUE}, TRUE, FALSE, NULL), self = NULL;
    HANDLE me = GetCurrentProcess();
    WCHAR *cmd = malloc(2 * CAP * sizeof(WCHAR)), handles[80];
    SIZE_T room_ = 0;
    int fail = F_START;
    DuplicateHandle(me, me, me, &self, SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, TRUE, 0);
    SetHandleInformation(lock, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
    InitializeProcThreadAttributeList(NULL, 1, 0, &room_);
    LPPROC_THREAD_ATTRIBUTE_LIST list = malloc(room_);
    HANDLE pass[] = {self, lock, ready};
    if (ready && self && cmd && list && InitializeProcThreadAttributeList(list, 1, 0, &room_)) {
        // Only these three handles go to the new version.
        STARTUPINFOEXW si = {.StartupInfo = {.cb = sizeof si}, .lpAttributeList = list};
        PROCESS_INFORMATION pi;
        swprintf(handles, len(handles), L"%llx,%llx,%llx", (Q)self, (Q)lock, (Q)ready);
        wcscpy(cmd, L"Luma.exe");
        wcscat(cmd, forwarded ? forwarded : L"");
        quoteTo(cmd, L"--after-update");
        quoteTo(cmd, handles);
        wcscat(cmd, resumeAt ? resumeAt : L"");
        if (UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, pass, sizeof pass, NULL, NULL) &&
            CreateProcessW(file, cmd, NULL, NULL, TRUE, EXTENDED_STARTUPINFO_PRESENT, NULL, NULL, &si.StartupInfo, &pi)) {
            stopPoint(6);
#ifdef LUMA_TEST
            if (rig.stop == 7)
                WaitForSingleObject(rigMoment(), 20000);
#endif
            stopPoint(7);
            HANDLE any[] = {ready, pi.hProcess, up.cancel};
            AllowSetForegroundWindow(pi.dwProcessId);
            DWORD patience = 60000;
#ifdef LUMA_TEST
            if (rig.timeout)
                patience = rig.timeout * 1000;
#endif
            DWORD r = WaitForMultipleObjects(3, any, FALSE, patience);
            if (r == WAIT_OBJECT_0)
                fail = F_NONE;
            else {
                TerminateProcess(pi.hProcess, 16);
                WaitForSingleObject(pi.hProcess, 10000);
                if (r == WAIT_OBJECT_0 + 2)
                    fail = F_CANCELLED;
            }
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
        DeleteProcThreadAttributeList(list);
    }
    SetHandleInformation(lock, HANDLE_FLAG_INHERIT, 0);
    free(list);
    free(cmd);
    if (self)
        CloseHandle(self);
    if (ready)
        CloseHandle(ready);
    return fail;
}
static void stage(int to) {
    InterlockedExchange(&up.phase, to);
    PostMessageW(app, UPDATED, to, 0);
}
static int getInto(WCHAR *target, WCHAR *file, const Release *r) {
    WCHAR url[200], v[24];
    BYTE sum[32], hash[32], key[8];
    char line[256];
    Pile a = {line, 0, sizeof line};
    versionText(r->is, v);
    // Can Luma.exe be replaced at all? Asked first, so nobody downloads something that cannot be used.
    if (!imagePath(GetCurrentProcess(), target))
        return F_FOLDER;
    HANDLE h = CreateFileW(target, DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (h != INVALID_HANDLE_VALUE)
        CloseHandle(h);
    else if (GetLastError() != ERROR_SHARING_VIOLATION) // In use for the moment is not the same as forbidden.
        return F_FOLDER;
    if (BCryptGenRandom(NULL, key, sizeof key, BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0 || wcslen(target) + 60 > CAP)
        return F_FOLDER;
    wcscpy(file, target);
    WCHAR *name = wcsrchr(file, '\\') + 1;
    *name = 0;
    ULARGE_INTEGER left;
    if (GetDiskFreeSpaceExW(file, &left, NULL, NULL) && left.QuadPart < r->size + (1 << 20))
        return F_SPACE;
    swprintf(name, 40, L"Luma-update-%02x%02x%02x%02x%02x%02x%02x%02x.exe", key[0], key[1], key[2], key[3], key[4], key[5], key[6], key[7]);
    if (!clearLeftover() || !writeRecord(file))
        return F_SETTINGS;
    stopPoint(1);
    saveError = 0;
    up.got = 0;
    saving = CreateFileW(file, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (saving == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        dropRecord();
        return folderFail(e);
    }
    stopPoint(2);
    // The addresses are put together here from the checked version. The ones in GitHub's answer are not used.
    swprintf(url, len(url), L"https://github.com/HenkDz/luma/releases/download/v%ls/Luma.exe.sha256", v);
    int w = fetch(url, FROM_FILES, sizeof line - 1, 40, up.cancel, pileUp, &a), fail = w ? wireFail(w) : F_NONE;
    if (!fail && (!readSum(line, a.n, sum) || memcmp(sum, r->digest, 32)))
        fail = F_SUM;
    if (!fail) {
        wcsrchr(url, '.')[0] = 0; // The program itself.
        if ((w = fetch(url, FROM_FILES, r->size, 3600, up.cancel, saveSome, NULL)))
            fail = w == WIRE_SINK ? folderFail(saveError) : w == WIRE_LONG ? F_SUM : wireFail(w);
        else if ((Q)up.got != r->size)
            fail = F_CUT;
        else if (!FlushFileBuffers(saving))
            fail = folderFail(GetLastError());
    }
    CloseHandle(saving);
    if (fail)
        return fail;
    stopPoint(4);
    stage(UP_PROVES);
    // From here to the rename nobody can write to it, rename it or delete it. Everything is checked through this handle.
    HANDLE lock = INVALID_HANDLE_VALUE;
    for (int i = 0; i < 40 && lock == INVALID_HANDLE_VALUE; i++) { // A virus scanner may look at it first.
        if (i)
            Sleep(100);
        lock = CreateFileW(file, GENERIC_READ | DELETE, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    }
    up.why = L"Another program is using it.";
    if (lock == INVALID_HANDLE_VALUE)
        return F_VERIFY;
    up.why = L"Its checksum is not the one of the release.";
    if (!hashFile(lock, r->size, hash) || memcmp(hash, r->digest, 32))
        fail = F_SUM;
    else if ((up.why = notLuma(lock, file, r->is)))
        fail = F_VERIFY;
    stopPoint(5);
    if (!fail) {
        stage(UP_HOLDS);
        HANDLE any[] = {up.cancel, up.go};
        if (WaitForMultipleObjects(2, any, FALSE, INFINITE) == WAIT_OBJECT_0)
            fail = F_CANCELLED;
        else
            fail = startNew(file, lock);
    }
    CloseHandle(lock);
    return fail;
}
static DWORD WINAPI getWork(void *unused) {
    WCHAR *target = malloc((CAP + 16) * sizeof(WCHAR)), *file = calloc(CAP + 16, sizeof(WCHAR));
    HANDLE m = lockUpdate(0);
    int fail = !m ? F_TWO : target && file ? getInto(target, file, &up.offer) : F_FOLDER;
    if (fail && m && isUpdateName(file)) {
        int gone = 0;
        for (int i = 0; i < 40 && !gone; i++) {
            gone = DeleteFileW(file) || GetFileAttributesW(file) == INVALID_FILE_ATTRIBUTES;
            if (!gone)
                Sleep(50);
        }
        if (gone)
            dropRecord(); // Otherwise the next start tries again.
    }
    if (m)
        unlockHome(m);
    free(target);
    free(file);
    PostMessageW(app, UPDATED, fail ? UP_FAILED : UP_LEAVES, fail);
    return 0;
}

// The new version's side -----------------------------------------------------------------------
static struct {
    HANDLE old, file, ready;
    WCHAR *target;
    int place[6], homeless; // homeless: it runs, but could not take the place of Luma.exe yet.
} taking;
static int sameFolder(const WCHAR *a, const WCHAR *b) {
    size_t n = wcsrchr(a, '\\') - a, m = wcsrchr(b, '\\') - b;
    return n == m && !_wcsnicmp(a, b, n);
}
// Takes the handles only if they are what they should be: this very file, started by a program in the same folder.
static int beginTaking(const WCHAR *arg) {
    Q h[3];
    int used = 0;
    FILE_ID_INFO a, b;
    WCHAR *own = malloc((CAP + 16) * sizeof(WCHAR));
    taking.target = malloc((CAP + 16) * sizeof(WCHAR));
    if (swscanf(arg, L"%llx,%llx,%llx%n", h, h + 1, h + 2, &used) != 3 || arg[used] || !own || !taking.target)
        return 0;
    taking.old = (HANDLE)h[0], taking.file = (HANDLE)h[1], taking.ready = (HANDLE)h[2];
    for (int i = 0; i < 3; i++)
        if (!SetHandleInformation((HANDLE)h[i], HANDLE_FLAG_INHERIT, 0))
            return 0;
#ifdef LUMA_TEST
    if (rig.stop == 6)
        WaitForSingleObject(taking.old, 20000);
#endif
    int ok = imagePath(GetCurrentProcess(), own) && imagePath(taking.old, taking.target) && isUpdateName(own) && sameFolder(own, taking.target) &&
             _wcsicmp(own, taking.target);
    if (ok) {
        HANDLE f = CreateFileW(own, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
        ok = f != INVALID_HANDLE_VALUE && GetFileInformationByHandleEx(f, FileIdInfo, &a, sizeof a) &&
             GetFileInformationByHandleEx(taking.file, FileIdInfo, &b, sizeof b) && !memcmp(&a, &b, sizeof a);
        if (f != INVALID_HANDLE_VALUE)
            CloseHandle(f);
    }
    free(own);
#ifdef LUMA_TEST
    if (rig.stop == 7 && ok) {
        SetEvent(rigMoment());
        WaitForSingleObject(taking.old, 20000);
    }
#endif
    return ok;
}
static int swapNow(void) {
    size_t n = wcslen(taking.target);
    FILE_RENAME_INFO *r = calloc(1, sizeof *r + n * 2);
    DWORD a = GetFileAttributesW(taking.target);
    int locked = a != INVALID_FILE_ATTRIBUTES && a & FILE_ATTRIBUTE_READONLY;
    if (!r)
        return 0;
    r->ReplaceIfExists = TRUE;
    r->FileNameLength = (DWORD)n * 2;
    wmemcpy(r->FileName, taking.target, n);
    if (locked) // Windows replaces no read-only file. The new one gets the mark back.
        SetFileAttributesW(taking.target, a & ~FILE_ATTRIBUTE_READONLY);
    int ok = SetFileInformationByHandle(taking.file, FileRenameInfo, r, (DWORD)(sizeof *r + n * 2));
    if (locked)
        SetFileAttributesW(taking.target, a);
    free(r);
    return ok;
}
static void settled_(void) { // In place. Nothing is left to clean up.
    CloseHandle(taking.file);
    taking.file = NULL;
    taking.homeless = 0;
    HANDLE m = lockUpdate(5000);
    if (m) {
        dropRecord();
        unlockHome(m);
    }
}
static void takeOver(void) {
    WCHAR s[160], v[24];
    RECT r;
    GetClientRect(app, &r); // Draw once where nobody sees it. A version that cannot do that must not take over.
    HDC dc = GetDC(app), mem = CreateCompatibleDC(dc);
    HBITMAP bmp = CreateCompatibleBitmap(dc, max(1, r.right), max(1, r.bottom));
    HGDIOBJ old = SelectObject(mem, bmp);
    zoneCount = 0;
    SendMessageW(app, WM_PRINTCLIENT, (WPARAM)mem, 0);
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(app, dc);
    if (!zoneCount)
        ExitProcess(15);
    stopPoint(10);
#ifdef LUMA_TEST
    if (rig.stop == 20) // A new version that hangs.
        Sleep(INFINITE);
#endif
    SetEvent(taking.ready);
    stopPoint(11);
    if (WaitForSingleObject(taking.old, 60000) != WAIT_OBJECT_0)
        ExitProcess(14); // The old one is still there and stays.
    stopPoint(12);
    CloseHandle(taking.ready);
    CloseHandle(taking.old);
    taking.old = NULL;
    int ok = 0;
    for (int i = 0; i < 60 && !(ok = swapNow()); i++)
        Sleep(50);
    stopPoint(13);
    if (ok)
        settled_();
    else
        taking.homeless = 1;
    int *p = taking.place;
    RECT to = {p[2], p[3], p[4], p[5]};
    if (to.right - to.left >= 200 && to.bottom - to.top >= 200 && MonitorFromRect(&to, MONITOR_DEFAULTTONULL)) {
        WINDOWPLACEMENT w = {.length = sizeof w, .showCmd = SW_HIDE, .rcNormalPosition = to};
        SetWindowPlacement(app, &w);
    }
#ifdef LUMA_TEST
    if (!rig.hidden)
#endif
        ShowWindow(app, p[1] ? SW_SHOWMAXIMIZED : SW_SHOW);
    UpdateWindow(app);
    SetForegroundWindow(app);
    if (ok)
        swprintf(s, len(s), L"Luma is now version %ls", versionText(up.own, v));
    else
        swprintf(s, len(s), L"This is version %ls, but another program holds Luma.exe. Luma keeps trying to put it in place.", versionText(up.own, v));
    say(s);
}
