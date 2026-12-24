// Standalone test. Creates its own fresh fixture in the working directory.
// Build and run with ./test.ps1.
#include <assert.h>
#define lens_run static unused_launch
#include "win.c"
static void make(U parent, const WCHAR *name, int folder) {
    U id = db.n;
    assert(wideAdd(name, parent | (folder ? DIR : 0), 0));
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
    assert(add("root", 4, DIR, 0));
    assert(!validTarget(0, path, 1));
    // A link must be refused, and so must anything reached through it.
    WCHAR command[2 * CAP + 40];
    make(0, L"real", 1);
    U real = db.n - 1;
    make(real, L"kept.txt", 0);
    assert(wideAdd(L"link", DIR, 0));
    assert(wideAdd(L"kept.txt", (db.n - 1) | 0, 0));
    swprintf(command, len(command), L"cmd /c mklink /J \"%ls\\link\" \"%ls\\real\" >nul", db.root, db.root);
    assert(!_wsystem(command));
    assert(validTarget(real, path, 1) && validTarget(real + 1, path, 0));
    assert(!validTarget(real + 2, path, 1) && !validTarget(real + 2, path, 0));
    assert(!validTarget(real + 3, path, 1) && !validTarget(real + 3, path, 0));
    puts("links refused");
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
        Selection s = {selection, count, 0, which ? ERASE_ITEMS : RECYCLE_ITEMS, S_OK};
        HRESULT hr = deleteBatch(&s);
        printf("operation=%d hr=%08lx remaining=%u\n", s.command, hr, s.skipped);
        assert(SUCCEEDED(hr) && !s.skipped);
        assert(full(start + 6, path) && PathIsDirectoryW(path));
        assert(RemoveDirectoryW(path));
    }
    assert(full(real + 2, path) && RemoveDirectoryW(path)); // Removes the link only.
    assert(full(real + 1, path) && DeleteFileW(path));
    assert(full(real, path) && RemoveDirectoryW(path));
    assert(RemoveDirectoryW(db.root));
    wprintf(L"Fixture: %ls\n", db.root);
    CoUninitialize();
    return 0;
}
