// Console verification of the saved-scan and changed-folder paths.
static WCHAR duringQuick[CAP];
static const WCHAR quickRaceFile[] = L"\\new-file.txt";
static void changeDuringQuick(void) {
    quickTestAfterBuild = NULL;
    if (!CreateDirectoryW(duringQuick, NULL))
        ExitProcess(86);
    wcscat(duringQuick, quickRaceFile);
    HANDLE h = CreateFileW(duringQuick, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    if (h == INVALID_HANDLE_VALUE)
        ExitProcess(86);
    DWORD n;
    if (!WriteFile(h, "new", 3, &n, NULL) || n != 3)
        ExitProcess(87);
    CloseHandle(h);
}
static void quickTotals(const Index *x) {
    Q *paths = room(x->n * 8ull);
    if (!paths)
        ExitProcess(88);
    lens_paths(x->par, x->n, x->off, x->n + 1, x->pool, x->used, paths, x->n);
    Q sum = 0, mixed = 0, skipped = 0;
    for (U i = 0; i < x->n; i++) {
        Q values[] = {paths[i], x->par[i] & DIR, x->disk[i], x->size[i], x->when[i],
                      x->par[i] & DIR ? x->files[i] : namesOf(x, i)};
        Q value = lens_hash((const BYTE *)values, sizeof values, 0);
        sum += value;
        mixed ^= value;
    }
    for (U i = 0; i < x->bads; i++)
        skipped ^= paths[x->bad[i]];
    printf("entries=%u folders=%u files=%u disk=%llu logical=%llu hardlinks=%u links-skipped=%u errors=%u "
           "unreadable=%u digest=%016llx%016llx unreadable-digest=%016llx\n",
           x->n, x->folders, x->files[0], x->disk[0], x->size[0], x->shared, x->links, x->errors,
           x->bads, sum, mixed, skipped);
    release(paths);
}
static void quickMemory(double start, const char *label) {
    PROCESS_MEMORY_COUNTERS_EX info = {.cb = sizeof info};
    GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&info, sizeof info);
    printf("%s ms=%.2f private_MiB=%.2f peak_working_MiB=%.2f\n", label, now() - start,
           info.PrivateUsage / 1048576., info.PeakWorkingSetSize / 1048576.);
}
static int quickTest(const WCHAR *mode, const WCHAR *path, const WCHAR *data) {
    if (!GetFullPathNameW(data, len(dataHome), dataHome, NULL) ||
        !GetFullPathNameW(path, len(db.root), db.root, NULL))
        return 81;
    Place p;
    if (!locate(db.root, &p))
        return 82;
    double start = now();
    if (!wcscmp(mode, L"save") || !wcscmp(mode, L"save-old") || !wcscmp(mode, L"full")) {
        scan(&db);
        forgetTree();
        if (!db.n || db.limited || db.stopped || rootUnread(&db))
            return 83;
        quickMemory(start, "full");
        printf("journal=%d\n", db.journal != 0);
        if (wcscmp(mode, L"full")) {
            db.key = p.key;
            if (!wcscmp(mode, L"save-old"))
                db.journal = 0;
            start = now();
            if (!saveIndex(&db, NULL, &stop))
                return 84;
            quickMemory(start, "save");
        }
        quickTotals(&db);
        return 0;
    }
    WCHAR name[64], saved[700];
    swprintf(name, len(name), L"%016llx.luma", p.key);
    if (!scansPath(saved, len(saved), name) || !readScan(saved, &p, &db) || !indexSpans(&db))
        return 85;
    quickMemory(start, "open");
    if (!wcscmp(mode, L"wrapped"))
        db.journalNext = 0;
    else if (!wcscmp(mode, L"recreated"))
        db.journal ^= 1;
    else if (!wcscmp(mode, L"race")) {
        if (swprintf(duringQuick, len(duringQuick) - len(quickRaceFile), L"%ls\\during-quick", db.root) < 0)
            return 86;
        quickTestAfterBuild = changeDuringQuick;
    }
    wcscpy(fresh.root, db.root);
    start = now();
    U listed = 0;
    int result = quickScan(&fresh, &db, &listed);
    quickMemory(start, "quick");
    printf("method=%d folders-listed=%u %ls\n", result, listed, refreshReason(result));
    if (quickAccepted(result))
        quickTotals(&fresh);
    if ((!wcscmp(mode, L"save-quick") || !wcscmp(mode, L"race")) && quickAccepted(result)) {
        fresh.key = p.key;
        if (!saveIndex(&fresh, NULL, &stop))
            return 84;
    }
    if (!wcscmp(mode, L"wrapped"))
        return result != QUICK_WRAPPED;
    if (!wcscmp(mode, L"recreated"))
        return result != QUICK_NEW_JOURNAL;
    if (!wcscmp(mode, L"old"))
        return result != QUICK_NO_CHECKPOINT;
    return !quickAccepted(result);
}
