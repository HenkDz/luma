// The traverse handle can query NTFS and read references without administrator rights.
enum { QUICK_OK, QUICK_FORCED, QUICK_NOT_NTFS, QUICK_NO_JOURNAL, QUICK_NO_CHECKPOINT,
       QUICK_NEW_JOURNAL, QUICK_WRAPPED, QUICK_MANY, QUICK_CHANGED, QUICK_READ_FAILED, QUICK_PENDING };
static int quickAccepted(int method) { return method == QUICK_OK || method == QUICK_PENDING; }

static int queryJournal(HANDLE volume, USN_JOURNAL_DATA_V0 *head) {
#ifdef LUMA_TEST
    if (GetEnvironmentVariableW(L"LUMA_TEST_NO_JOURNAL", NULL, 0)) return 0;
#endif
    DWORD size;
    return volume && volume != INVALID_HANDLE_VALUE &&
           DeviceIoControl(volume, FSCTL_QUERY_USN_JOURNAL, NULL, 0, head, sizeof *head, &size, NULL) &&
           size >= sizeof *head;
}
static int readJournalBatch(HANDLE volume, DWORD code, READ_USN_JOURNAL_DATA_V1 *call, BYTE *buffer, DWORD cap, DWORD *size) {
    USN next;
    if (!DeviceIoControl(volume, code, call, sizeof *call, buffer, cap, size, NULL) || *size < sizeof next)
        return 0;
    memcpy(&next, buffer, sizeof next);
    return next > call->StartUsn;
}

static Q handleRef(HANDLE h) {
    BY_HANDLE_FILE_INFORMATION info;
    if (!GetFileInformationByHandle(h, &info) || info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)
        return 0;
    return (Q)info.nFileIndexHigh << 32 | info.nFileIndexLow;
}
static HANDLE journalAt(const WCHAR *root, int *ntfs) {
    WCHAR path[CAP + 16], fs[32];
    *ntfs = -1;
    if (!nativePath(root, path, len(path)))
        return INVALID_HANDLE_VALUE;
    HANDLE h = CreateFileW(path, FILE_TRAVERSE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return h;
    if (GetVolumeInformationByHandleW(h, NULL, 0, NULL, NULL, NULL, fs, len(fs)))
        *ntfs = !wcscmp(fs, L"NTFS");
    if (*ntfs == 1)
        return h;
    CloseHandle(h);
    return INVALID_HANDLE_VALUE;
}
