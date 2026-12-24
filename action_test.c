// Standalone test. Creates its own fresh fixture in the working directory.
// Build and run with ./test.ps1.
#include <assert.h>
#define lens_run static unused_launch
#include "win.c"
// The real one is in saved.blood. Here it only has to tell places apart.
Q lens_hash(const BYTE *p, size_t n, Q seed) {
    for (size_t i = 0; i < n; i++)
        seed = (seed ^ p[i]) * 1099511628211ull;
    return seed;
}
static void make(U parent, const WCHAR *name, int folder) {
    U id = db.n;
    assert(wideAdd(&db, name, parent | (folder ? DIR : 0), 0));
    WCHAR path[CAP];
    assert(full(id, path));
    if (folder)
        assert(CreateDirectoryW(path, NULL));
    else {
        HANDLE file =
            CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        assert(file != INVALID_HANDLE_VALUE);
        CloseHandle(file);
    }
}
int main(void) {
    assert(SUCCEEDED(CoInitializeEx(NULL, COINIT_APARTMENTTHREADED)));
    WCHAR cwd[MAX_PATH], path[CAP];
    DWORD n = GetCurrentDirectoryW(MAX_PATH, cwd);
    assert(n && n < MAX_PATH);
    swprintf(db.root, CAP, L"%ls\\LumaFixture-%lu-%llu", cwd, GetCurrentProcessId(),
             GetTickCount64());
    assert(CreateDirectoryW(db.root, NULL));
    assert(add(&db, "root", 4, DIR, 0));
    assert(!validTarget(0, path, 1));
    // A link must be refused, and so must anything reached through it.
    WCHAR command[2 * CAP + 40];
    make(0, L"real", 1);
    U real = db.n - 1;
    make(real, L"kept.txt", 0);
    assert(wideAdd(&db, L"link", DIR, 0));
    assert(wideAdd(&db, L"kept.txt", (db.n - 1) | 0, 0));
    swprintf(command, len(command), L"cmd /c mklink /J \"%ls\\link\" \"%ls\\real\" >nul", db.root, db.root);
    assert(!_wsystem(command));
    assert(validTarget(real, path, 1) && validTarget(real + 1, path, 0));
    assert(!validTarget(real + 2, path, 1) && !validTarget(real + 2, path, 0));
    assert(!validTarget(real + 3, path, 1) && !validTarget(real + 3, path, 0));
    puts("links refused");
    // On a saved scan, a file must still be the one that the scan saw.
    WIN32_FILE_ATTRIBUTE_DATA now_;
    assert(full(real + 1, path) && GetFileAttributesExW(path, GetFileExInfoStandard, &now_));
    db.stale = 1;
    db.when[real + 1] = minutesOf((Q)now_.ftLastWriteTime.dwHighDateTime << 32 | now_.ftLastWriteTime.dwLowDateTime);
    assert(validTarget(real + 1, path, 0));
    db.size[real + 1] = 7;
    assert(!validTarget(real + 1, path, 0));
    db.size[real + 1] = 0;
    db.when[real + 1] -= 2;
    assert(!validTarget(real + 1, path, 0));
    db.stale = 0;
    // The path must still lead to the disk and folder that were scanned.
    db.key = identify(db.root);
    assert(db.key && samePlace(db.root, db.key));
    db.key ^= 1;
    U one = real + 1;
    Selection other = {.ids = &one, .count = 1, .command = ERASE_ITEMS};
    assert(FAILED(deleteBatch(&other)) && other.skipped == 1); // Nobody was asked about it.
    other.skipped = 0;
    assert(freeze(&other) && !samePlace(db.root, db.key) && FAILED(deleteBatch(&other)) && other.skipped == 1);
    thaw(&other);
    assert(full(real + 1, path) && PathFileExistsW(path));
    db.key = 0;
    puts("outdated items and other disks refused");
    for (U which = 0; which < 2; which++) {
        U start = db.n;
        make(0, which ? L"LumaPermanentA" : L"LumaRecycleA", 1);
        make(start, L"inside", 1);
        make(start + 1, L"deeper", 1);
        make(start + 2, L"sample.txt", 0);
        make(0, which ? L"LumaPermanentB" : L"LumaRecycleB", 1);
        make(start + 4, L"second.txt", 0);
        make(0, which ? L"keepB" : L"keepA", 1);
        U selection[] = {start + 3, start, start + 1, start + 4, start + 5};
        U count = reduceSelection(selection, len(selection));
        assert(count == 2 && selection[0] == start && selection[1] == start + 4);
        Selection s = {.ids = selection, .count = count, .command = which ? ERASE_ITEMS : RECYCLE_ITEMS};
        assert(freeze(&s));
        // Were the index replaced now, the same numbers would lead to the folder that must stay.
        Index real_ = db;
        ZeroMemory(&db, sizeof db);
        wcscpy(db.root, real_.root);
        add(&db, "root", 4, DIR, 0);
        for (U i = 1; i < real_.n; i++)
            add(&db, which ? "keepB" : "keepA", 5, DIR, 0);
        HRESULT hr = deleteBatch(&s);
        thaw(&s);
        reset(&db);
        db = real_;
        printf("operation=%d hr=%08lx remaining=%u\n", s.command, hr, s.skipped);
        assert(SUCCEEDED(hr) && !s.skipped);
        assert(full(start + 6, path) && PathIsDirectoryW(path));
        assert(RemoveDirectoryW(path));
    }
    puts("only what was confirmed is deleted, whatever the index says by then");
    assert(full(real + 2, path) && RemoveDirectoryW(path)); // Removes the link only.
    assert(full(real + 1, path) && DeleteFileW(path));
    assert(full(real, path) && RemoveDirectoryW(path));
    assert(RemoveDirectoryW(db.root));
    wprintf(L"Fixture: %ls\n", db.root);
    CoUninitialize();
    return 0;
}
