// Standalone test. Creates its own fresh fixture in the working directory.
// clang -Wno-deprecated-declarations -O2 -ffunction-sections action_test.c -o action_test.exe
// -Xlinker /opt:ref -lole32 -lshell32 -lshlwapi -luuid -luser32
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
    assert(RemoveDirectoryW(db.root));
    wprintf(L"Fixture: %ls\n", db.root);
    CoUninitialize();
    return 0;
}
