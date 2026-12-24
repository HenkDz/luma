// Benchmarks without a window. A number builds that many synthetic files; a folder is scanned for real.
static int bench(const WCHAR *arg) {
    double t = now();
    U num = (U)_wtoi(arg);
    Q expected = 0;
    if (num) {
        if (num > 10000000)
            return 2;
        add("root", 4, DIR, 0);
        U dirs = (num + 99) / 100;
        for (U i = 0; i < dirs; i++) {
            char n[48];
            int k = sprintf(n, "project-%06u", i);
            if (!add(n, k, DIR, 0))
                return 3;
        }
        for (U i = 0; i < num; i++) {
            char n[64];
            int k = sprintf(n, "%s-%08u.%s", i % 100 == 0 ? "Invoice" : "document", i,
                            i % 5 ? "txt" : "pdf");
            Q v = ((Q)i * 8191) % 50000000;
            expected += v;
            if (!add(n, k, 1 + i / 100, v))
                return 3;
            db.when[db.n - 1] = clockNow() - i % 4000 * 1440 / 4;
        }
        lens_total(db.par, db.n, db.size, db.n, db.files, db.n);
        lens_allocated(db.par, db.n, db.disk, db.n);
        if (expected != db.size[0] || db.files[0] != num)
            return 4;
        lens_latest(db.par, db.n, db.when, db.n);
        scanMs = now() - t;
    } else {
        DWORD k = GetFullPathNameW(arg, CAP, db.root, NULL);
        if (!k || k >= CAP - 16 || !PathIsDirectoryW(db.root))
            return 5;
        scan();
    }
    if (testing == 2)
        return 0;
    printf("allocated=%llu folders=%u complete=%u limited=%d\n", db.n ? db.disk[0] : 0, discovered,
           complete, db.limited);
    printf("entries=%u files=%u bytes=%llu build_ms=%.2f errors=%u skipped=%u\n", db.n,
           db.n ? db.files[0] : 0, db.n ? db.size[0] : 0, scanMs, db.errors, db.links);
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
    return db.limited ? 8 : 0;
}
