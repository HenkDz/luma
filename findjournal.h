// Unprivileged journal records carry file references, without names.
#ifndef FSCTL_READ_UNPRIVILEGED_USN_JOURNAL
#define FSCTL_READ_UNPRIVILEGED_USN_JOURNAL CTL_CODE(FILE_DEVICE_FILE_SYSTEM, 234, METHOD_NEITHER, FILE_ANY_ACCESS)
#endif

enum { JOURNAL_ALIAS = 4, JOURNAL_LINK_CHANGE = 8, JOURNAL_FILE_DELETE = 16 };

typedef struct {
    Q ref;
    U flags;
} NativeJournalTarget;

typedef struct {
    Q journal, cursor, next;
    NativeJournalTarget targets[2300];
    U count, at;
    int changed, unread;
} NativeReplay;

static int nativeRefOrder(const void *a, const void *b) {
    const NativeJournalTarget *x = a, *y = b;
    int type = (int)(y->flags & JOURNAL_ALIAS) - (int)(x->flags & JOURNAL_ALIAS);
    return type ? type : (x->ref > y->ref) - (x->ref < y->ref);
}

static int nativeJournalRefs(NativeReplay *replay, const BYTE *buffer, DWORD bytes) {
    if (bytes < sizeof(USN)) return 0;
    USN next;
    memcpy(&next, buffer, sizeof(next));
    if (next < 0 || (Q)next <= replay->cursor) return 0;
    replay->count = replay->at = 0;
    replay->next = (Q)next;
    for (DWORD at = sizeof(USN); at < bytes;) {
        if (bytes - at < sizeof(USN_RECORD_COMMON_HEADER)) return 0;
        const USN_RECORD_COMMON_HEADER *head = (const void *)(buffer + at);
        DWORD length = head->RecordLength;
        if (length > bytes - at || (length % 8)) return 0;
        Q file, parent;
        DWORD flags, reason;
        if (head->MajorVersion == 2 && length >= offsetof(USN_RECORD_V2, FileName)) {
            const USN_RECORD_V2 *record = (const void *)head;
            file = record->FileReferenceNumber;
            parent = record->ParentFileReferenceNumber;
            flags = record->FileAttributes;
            reason = record->Reason;
        } else if (head->MajorVersion == 3 && length >= offsetof(USN_RECORD_V3, FileName)) {
            const USN_RECORD_V3 *record = (const void *)head;
            Q files[2], parents[2];
            memcpy(files, &record->FileReferenceNumber, sizeof(files));
            memcpy(parents, &record->ParentFileReferenceNumber, sizeof(parents));
            if (files[1] || parents[1]) return 0;
            file = files[0];
            parent = parents[0];
            flags = record->FileAttributes;
            reason = record->Reason;
        } else return 0;
        at += length;
        if (!(reason & ~USN_REASON_CLOSE)) continue;
        if (!parent || replay->count + 2 > len(replay->targets)) return 0;
        replay->targets[replay->count++] = (NativeJournalTarget){parent, 0};
        if (flags & FILE_ATTRIBUTE_DIRECTORY) {
            DWORD deep = reason & (USN_REASON_FILE_CREATE | USN_REASON_RENAME_NEW_NAME |
                                   USN_REASON_REPARSE_POINT_CHANGE);
            if (file && (deep || (reason & USN_REASON_SECURITY_CHANGE)))
                replay->targets[replay->count++] = (NativeJournalTarget){file, deep ? NATIVE_RELIST_DEEP : 0};
        } else if (!(flags & FILE_ATTRIBUTE_REPARSE_POINT) &&
                   (reason & (USN_REASON_DATA_OVERWRITE | USN_REASON_DATA_EXTEND | USN_REASON_DATA_TRUNCATION |
                              USN_REASON_BASIC_INFO_CHANGE | USN_REASON_HARD_LINK_CHANGE | USN_REASON_FILE_DELETE))) {
            if (!file) return 0;
            U aliases = JOURNAL_ALIAS;
            if (reason & USN_REASON_HARD_LINK_CHANGE) aliases |= JOURNAL_LINK_CHANGE;
            if (reason & USN_REASON_FILE_DELETE) aliases |= JOURNAL_FILE_DELETE;
            replay->targets[replay->count++] = (NativeJournalTarget){file, aliases};
        }
    }
    qsort(replay->targets, replay->count, sizeof(*replay->targets), nativeRefOrder);
    U count = 0;
    for (U i = 0; i < replay->count; i++) {
        NativeJournalTarget target = replay->targets[i];
        if (!count || nativeRefOrder(replay->targets + count - 1, &target))
            replay->targets[count++] = target;
        else replay->targets[count - 1].flags |= target.flags;
    }
    replay->count = count;
    return 1;
}

static int nativeJournalBatch(FindVolume *volume, NativeReplay *replay, const USN_JOURNAL_DATA_V0 *head) {
    if (replay->cursor < (Q)max(head->FirstUsn, head->LowestValidUsn)) {
        SetLastError(ERROR_JOURNAL_ENTRY_DELETED);
        return 0;
    }
    if (replay->journal != head->UsnJournalID || replay->cursor > (Q)head->NextUsn) {
        SetLastError(ERROR_INVALID_DATA);
        return 0;
    }
    READ_USN_JOURNAL_DATA_V1 read = {.StartUsn = replay->cursor, .ReasonMask = UINT32_MAX,
        .UsnJournalID = replay->journal, .MinMajorVersion = 2, .MaxMajorVersion = 3};
    _Alignas(8) BYTE buffer[65536];
    DWORD bytes;
    if (!readJournalBatch(volume->journal, FSCTL_READ_UNPRIVILEGED_USN_JOURNAL, &read, buffer, sizeof buffer, &bytes))
        return 0;
    if (nativeJournalRefs(replay, buffer, bytes)) return 1;
    SetLastError(ERROR_INVALID_DATA);
    return 0;
}

static HANDLE nativeJournalOpen(FindVolume *volume, Q ref) {
    FILE_ID_DESCRIPTOR id = {.dwSize = sizeof id, .Type = FileIdType, .FileId.QuadPart = ref};
    return OpenFileById(volume->journal, &id, FILE_READ_ATTRIBUTES,
                        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT);
}

static int nativeJournalName(HANDLE file, int drive, WCHAR native[CAP + 16]) {
    DWORD chars = GetFinalPathNameByHandleW(file, native, CAP + 16, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    return chars >= 7 && chars - 4 < CAP && !wcsncmp(native, L"\\\\?\\", 4) &&
           towupper(native[4]) == 'A' + drive && native[5] == ':' && native[6] == '\\';
}

static int nativeJournalPath(FindVolume *volume, int drive, Q ref, WCHAR output[CAP]) {
    HANDLE file = nativeJournalOpen(volume, ref);
    if (file == INVALID_HANDLE_VALUE)
        return GetLastError() == ERROR_ACCESS_DENIED ? -1 : 0;
    BY_HANDLE_FILE_INFORMATION info;
    WCHAR native[CAP + 16];
    int ok = GetFileInformationByHandle(file, &info) && info.dwVolumeSerialNumber == volume->volume &&
        (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) == FILE_ATTRIBUTE_DIRECTORY &&
        nativeJournalName(file, drive, native);
    CloseHandle(file);
    if (ok) wcscpy(output, native + 4);
    return ok;
}

typedef int (*NativeAliasParent)(void *context, const WCHAR *parent);

static int nativeAliasParents(const WCHAR *native, DWORD links, NativeAliasParent addParent, void *context) {
    WCHAR path[CAP] = {native[4], ':'};
    DWORD chars = len(path) - 2;
    HANDLE names = FindFirstFileNameW(native, 0, &chars, path + 2);
    if (names == INVALID_HANDLE_VALUE) return 0;
    int ok;
    DWORD count = 0;
    do {
        WCHAR *leaf = wcsrchr(path + 2, '\\');
        ok = path[2] == '\\' && leaf && leaf[1] && ++count <= links;
        if (!ok) break;
        if (!findStoragePath(path) && (!*findTestNativeScope || findWithin(path, findTestNativeScope))) {
            if (leaf == path + 2) leaf++;
            *leaf = 0;
            ok = addParent(context, path);
            if (!ok) break;
        }
        chars = len(path) - 2;
    } while (FindNextFileNameW(names, &chars, path + 2));
    ok = ok && GetLastError() == ERROR_HANDLE_EOF && count == links;
    FindClose(names);
    return ok;
}

static int nativeNotifyAliases(const WCHAR *path, NativeAliasParent addParent, void *context) {
    WCHAR native[CAP + 16];
    if (!nativePath(path, native, len(native))) return 0;
    HANDLE file = CreateFileW(native, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                             NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        DWORD error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) return NATIVE_UPDATED;
        if (error == ERROR_ACCESS_DENIED || error == ERROR_SHARING_VIOLATION) return NATIVE_UPDATED_UNREADABLE;
        return 0;
    }
    BY_HANDLE_FILE_INFORMATION info;
    int ok = GetFileInformationByHandle(file, &info) &&
        ((info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
         info.nNumberOfLinks == 1 || nativeAliasParents(native, info.nNumberOfLinks, addParent, context));
    CloseHandle(file);
    return ok;
}
#define NATIVE_NOTIFY_ALIASES 1

typedef struct {
    NativeReplay *replay;
    DWORD volume;
} NativeAliasReplay;

static int nativeAliasQueue(void *context, const WCHAR *path) {
    NativeAliasReplay *aliases = context;
    NativeReplay *replay = aliases->replay;
    WCHAR native[CAP + 16];
    if (!nativePath(path, native, len(native))) return 0;
    HANDLE folder = CreateFileW(native, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (folder == INVALID_HANDLE_VALUE) return 0;
    BY_HANDLE_FILE_INFORMATION info;
    int ok = GetFileInformationByHandle(folder, &info) && info.dwVolumeSerialNumber == aliases->volume &&
        (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) == FILE_ATTRIBUTE_DIRECTORY;
    CloseHandle(folder);
    if (!ok) return 0;
    Q ref = ((Q)info.nFileIndexHigh << 32) | info.nFileIndexLow;
    for (U i = replay->at + 1; i < replay->count; i++) {
        if (!(replay->targets[i].flags & JOURNAL_ALIAS) && replay->targets[i].ref == ref) {
            replay->targets[i].flags |= NATIVE_RELIST_EXACT_FILES;
            return 1;
        }
    }
    if (replay->count == len(replay->targets)) return 0;
    replay->targets[replay->count++] = (NativeJournalTarget){ref, NATIVE_RELIST_EXACT_FILES};
    return 1;
}

static int nativeJournalAliases(FindVolume *volume, int drive, NativeJournalTarget target, NativeReplay *replay) {
    HANDLE file = nativeJournalOpen(volume, target.ref);
    if (file == INVALID_HANDLE_VALUE) {
        DWORD error = GetLastError();
        if (target.flags & JOURNAL_LINK_CHANGE) return 0;
        // The delete record may be in a later packet than the edit of this retired reference.
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND || error == ERROR_INVALID_PARAMETER)
            return 1;
        if (error == ERROR_ACCESS_DENIED || error == ERROR_SHARING_VIOLATION) {
            replay->unread = 1;
            return 1;
        }
        return 0;
    }
    BY_HANDLE_FILE_INFORMATION info;
    WCHAR native[CAP + 16];
    NativeAliasReplay aliases = {replay, volume->volume};
    int ok = GetFileInformationByHandle(file, &info) && info.dwVolumeSerialNumber == volume->volume &&
        ((info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
         (info.nNumberOfLinks == 1 && !(target.flags & (JOURNAL_LINK_CHANGE | JOURNAL_FILE_DELETE))) ||
         (nativeJournalName(file, drive, native) && nativeAliasParents(native, info.nNumberOfLinks, nativeAliasQueue, &aliases)));
    CloseHandle(file);
    return ok;
}
