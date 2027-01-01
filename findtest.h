#ifdef LUMA_TEST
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
                                         L"before.txt", L"École.txt", L"emoji-\U0001f431.txt"};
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
        !findCheckQuery(0, L"\\photos\\", 0, 11, NULL) ||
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
    puts("OK file search query and refresh");
    return 0;
}
#endif
