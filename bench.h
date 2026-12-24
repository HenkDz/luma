static Q fileBytes(const WCHAR *path) {
    WIN32_FILE_ATTRIBUTE_DATA d;
    return GetFileAttributesExW(path, GetFileExInfoStandard, &d) ? (Q)d.nFileSizeHigh << 32 | d.nFileSizeLow : 0;
}
// Saves, opens and compares this index in a temporary folder that is removed again.
static int benchSaving(void) {
    static volatile LONG no;
    Index *back = calloc(1, sizeof *back);
    WCHAR scan[700], past[700];
    Place *p = calloc(1, sizeof *p);
    DWORD k = GetTempPathW(500, dataHome);
    if (!p || !back || !k || k > 400 || !locate(dataHome, p))
        return 9;
    swprintf(dataHome + k, 60, L"Luma-bench-%lu", GetCurrentProcessId());
    db.key = p->key;
    db.born = fileClock();
    GetTempPathW(500, db.root);
    double t = now();
    int ok = writeScan(&db, NULL, p, scan, &no), more = writePast(&db, NULL, p, past, &no);
    double saved = now() - t;
    wcscpy(back->root, db.root);
    t = now();
    ok = ok && more && readScan(scan, p, back) && indexSpans(back);
    double opened_ = now() - t;
    ok = ok && back->n == db.n && back->disk[0] == db.disk[0] && back->size[0] == db.size[0];
    printf("save_ms=%.1f open_ms=%.1f scan_bytes=%llu summary_bytes=%llu\n", saved, opened_, fileBytes(scan), fileBytes(past));
    t = now();
    ok = ok && readPast(past, db.key, &change.past);
    if (ok)
        compareWith(&change);
    printf("compare_ms=%.1f lines=%d\n", now() - t, change.lines);
    ok = ok && change.ready && !change.lines && !change.net;
    dropChange(&change);
    // The largest history: twelve summaries.
    for (pastCount = 0; pastCount < PASTS_KEPT; pastCount++) {
        pasts[pastCount].born = db.born;
        wcscpy(pasts[pastCount].name, wcsrchr(past, '\\') + 1);
    }
    t = now();
    planTrail(&trail);
    loadTrail(&trail);
    double loaded = now() - t;
    Trace all;
    Q root_[1];
    ok = ok && pathKeys(db.par, db.off, db.pool, 0, root_) == 1;
    t = now();
    traceItem(&trail, root_, 1, 0, &all);
    root_[0] = 1; // Not in any summary, which is the slowest answer.
    traceItem(&trail, root_, 1, ALL, &all);
    printf("history_ms=%.1f item_ms=%.2f items=%u\n", loaded, (now() - t) / 2, trail.stop[0].n);
    ok = ok && !trail.stop[0].failed && all.how[0] == SMALL;
    dropTrail(&trail);
    pastCount = 0;
    reset(back);
    DeleteFileW(scan);
    DeleteFileW(past);
    if (homeOf(scan, len(scan), L"\\Scans"))
        RemoveDirectoryW(scan);
    RemoveDirectoryW(dataHome);
    *dataHome = 0;
    free(p);
    free(back);
    return ok ? 0 : 9;
}
// Benchmarks without a window. A number builds that many synthetic files; a folder is scanned for real.
static int bench(const WCHAR *arg) {
    double t = now();
    U num = (U)_wtoi(arg);
    Q expected = 0;
    if (num) {
        if (num > 10000000)
            return 2;
        add(&db, "root", 4, DIR, 0);
        U dirs = (num + 99) / 100;
        for (U i = 0; i < dirs; i++) {
            char n[48];
            int k = sprintf(n, "project-%06u", i);
            if (!add(&db, n, k, DIR, 0))
                return 3;
        }
        for (U i = 0; i < num; i++) {
            char n[64];
            int k = sprintf(n, "%s-%08u.%s", i % 100 == 0 ? "Invoice" : "document", i,
                            i % 5 ? "txt" : "pdf");
            Q v = ((Q)i * 8191) % 50000000;
            expected += v;
            if (!add(&db, n, k, 1 + i / 100, v))
                return 3;
            db.when[db.n - 1] = clockNow() - i % 4000 * 1440 / 4;
        }
        addUp(&db);
        if (expected != db.size[0] || db.files[0] != num)
            return 4;
        scanMs = now() - t;
    } else {
        DWORD k = GetFullPathNameW(arg, CAP, db.root, NULL);
        if (!k || k >= CAP - 16 || !PathIsDirectoryW(db.root))
            return 5;
        scan(&db);
    }
    if (testing == 2)
        return 0;
    printf("allocated=%llu folders=%u complete=%u limited=%d\n", db.n ? db.disk[0] : 0, discovered,
           complete, db.limited);
    printf("entries=%u files=%u bytes=%llu build_ms=%.2f errors=%u skipped=%u\n", db.n,
           db.n ? db.files[0] : 0, db.n ? db.size[0] : 0, scanMs, db.errors, db.links);
    printf("shared=%u bad=%u\n", db.shared, db.bads);
    double typesAt = now();
    typeIndex();
    printf("types_ms=%.2f\n", now() - typesAt);
    job.scope = ALL;
    char *qs[] = {"invoice", "ext:pdf >1mb", "missingxyz", "document", "type:file"};
    for (int j = 0; j < 5; j++) {
        strcpy(job.query, qs[j]);
        search();
        double ms[11];
        for (int k = 0; k < 11; k++) {
            search();
            int z = k;
            while (z && ms[z - 1] > queryMs) {
                ms[z] = ms[z - 1];
                z--;
            }
            ms[z] = queryMs;
        }
        printf("%s hits=%u median_ms=%.3f\n", qs[j], db.hits, ms[5]);
        if (num && ((j == 0 && db.hits != (num + 99) / 100) || (j == 4 && db.hits != num)))
            return 6;
    }
    char *fresh[] = {"kind:document >1mb", "older:1y type:file"};
    for (int j = 0; j < 2; j++) {
        strcpy(job.query, fresh[j]);
        job.order = j ? BY_DATE : BY_SIZE;
        search();
        printf("%s hits=%u sorted_ms=%.3f\n", fresh[j], db.hits, queryMs);
    }
    job.query[0] = 0;
    job.order = 1;
    job.scope = 0;
    search();
    printf("root_items=%u rank_ms=%.3f\n", db.hits, queryMs);
    for (U j = 1; j < db.hits; j++)
        if (metric()[db.ids[j]] > metric()[db.ids[j - 1]])
            return 7;
    PROCESS_MEMORY_COUNTERS_EX m = {0};
    GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&m, sizeof m);
    printf("private_MiB=%.2f working_MiB=%.2f peak_working_MiB=%.2f\n", m.PrivateUsage / 1048576.,
           m.WorkingSetSize / 1048576., m.PeakWorkingSetSize / 1048576.);
    return db.limited ? 8 : benchSaving();
}
