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
    NativeJournalTarget *targets;
    U count, at, capacity;
    int changed, unread;
    WCHAR covered[CAP]; // The last folder of this batch that was read with everything below it.
} NativeReplay;

static void nativeReplayClear(NativeReplay *replay) {
    free(replay->targets);
    *replay = (NativeReplay){0};
}

static int nativeReplayPush(NativeReplay *replay, Q ref, U flags) {
    if (replay->count == replay->capacity) {
        U capacity = max(1024u, replay->capacity * 2);
        NativeJournalTarget *targets = realloc(replay->targets, capacity * sizeof(*targets));
        if (!targets) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return 0; }
        replay->targets = targets;
        replay->capacity = capacity;
    }
    replay->targets[replay->count++] = (NativeJournalTarget){ref, flags};
    return 1;
}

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
    *replay->covered = 0;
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
        if (!parent || !nativeReplayPush(replay, parent, 0)) return 0;
        if (flags & FILE_ATTRIBUTE_DIRECTORY) {
            DWORD deep = reason & (USN_REASON_FILE_CREATE | USN_REASON_RENAME_NEW_NAME |
                                   USN_REASON_REPARSE_POINT_CHANGE);
            if (file && (deep || (reason & USN_REASON_SECURITY_CHANGE)) &&
                !nativeReplayPush(replay, file, deep ? NATIVE_RELIST_DEEP : 0)) return 0;
        } else if (!(flags & FILE_ATTRIBUTE_REPARSE_POINT) &&
                   (reason & (USN_REASON_DATA_OVERWRITE | USN_REASON_DATA_EXTEND | USN_REASON_DATA_TRUNCATION |
                              USN_REASON_BASIC_INFO_CHANGE | USN_REASON_HARD_LINK_CHANGE | USN_REASON_FILE_DELETE))) {
            if (!file) return 0;
            U aliases = JOURNAL_ALIAS;
            if (reason & USN_REASON_HARD_LINK_CHANGE) aliases |= JOURNAL_LINK_CHANGE;
            if (reason & USN_REASON_FILE_DELETE) aliases |= JOURNAL_FILE_DELETE;
            if (!nativeReplayPush(replay, file, aliases)) return 0;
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
        return nativeRefusal(GetLastError()) == NATIVE_UPDATED_UNREADABLE ? -1 : 0;
    BY_HANDLE_FILE_INFORMATION info;
    WCHAR native[CAP + 16];
    int ok = GetFileInformationByHandle(file, &info) && info.dwVolumeSerialNumber == volume->volume &&
        (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) == FILE_ATTRIBUTE_DIRECTORY &&
        nativeJournalName(file, drive, native);
    CloseHandle(file);
    if (ok) wcscpy(output, native + 4);
    return ok;
}

// Adds the folder of every name of a file with several. Names that appear or go meanwhile have their own changes,
// because NTFS reports each one with its own folder. Only running out of memory returns 0.
typedef int (*NativeAliasParent)(void *context, const WCHAR *parent);

static int nativeAliasParents(const WCHAR *native, NativeAliasParent addParent, void *context) {
    WCHAR path[CAP] = {native[4], ':'};
    DWORD chars = len(path) - 2;
    HANDLE names = FindFirstFileNameW(native, 0, &chars, path + 2);
    if (names == INVALID_HANDLE_VALUE) return nativeRefusal(GetLastError());
    int ok = 1;
    DWORD error;
    do {
        WCHAR *leaf = wcsrchr(path + 2, '\\');
        if (path[2] == '\\' && leaf && leaf[1] && !findStoragePath(path) &&
            (!*findTestNativeScope || findWithin(path, findTestNativeScope))) {
            if (leaf == path + 2) leaf++;
            *leaf = 0;
            ok = addParent(context, path);
        }
        chars = len(path) - 2;
        error = ok && !FindNextFileNameW(names, &chars, path + 2) ? GetLastError() : ERROR_SUCCESS;
    } while (ok && !error);
    int result = !ok ? 0 : error == ERROR_HANDLE_EOF ? NATIVE_UPDATED : nativeRefusal(error);
    FindClose(names);
    if (!ok) SetLastError(ERROR_NOT_ENOUGH_MEMORY);
    return result;
}

static int nativeNotifyAliases(const WCHAR *path, NativeAliasParent addParent, void *context) {
    WCHAR native[CAP + 16];
    if (!nativePath(path, native, len(native))) return NATIVE_UPDATED_UNREADABLE;
    HANDLE file = CreateFileW(native, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                             NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (file == INVALID_HANDLE_VALUE) return nativeRefusal(GetLastError());
    BY_HANDLE_FILE_INFORMATION info;
    int result = !GetFileInformationByHandle(file, &info) ? nativeRefusal(GetLastError()) :
        (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) || info.nNumberOfLinks == 1 ?
        NATIVE_UPDATED : nativeAliasParents(native, addParent, context);
    CloseHandle(file);
    return result;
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
    HANDLE folder = nativePath(path, native, len(native)) ?
        CreateFileW(native, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                    NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL) : INVALID_HANDLE_VALUE;
    BY_HANDLE_FILE_INFORMATION info;
    int ok = folder != INVALID_HANDLE_VALUE && GetFileInformationByHandle(folder, &info);
    if (!ok) replay->unread |= nativeRefusal(GetLastError()) == NATIVE_UPDATED_UNREADABLE;
    if (folder != INVALID_HANDLE_VALUE) CloseHandle(folder);
    if (!ok || info.dwVolumeSerialNumber != aliases->volume ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != FILE_ATTRIBUTE_DIRECTORY)
        return 1;
    Q ref = ((Q)info.nFileIndexHigh << 32) | info.nFileIndexLow;
    for (U i = replay->at + 1; i < replay->count; i++) {
        if (!(replay->targets[i].flags & JOURNAL_ALIAS) && replay->targets[i].ref == ref) {
            replay->targets[i].flags |= NATIVE_RELIST_EXACT_FILES;
            return 1;
        }
    }
    return nativeReplayPush(replay, ref, NATIVE_RELIST_EXACT_FILES);
}

static int nativeJournalAliases(FindVolume *volume, int drive, NativeJournalTarget target, NativeReplay *replay) {
    HANDLE file = nativeJournalOpen(volume, target.ref);
    BY_HANDLE_FILE_INFORMATION info;
    WCHAR native[CAP + 16];
    NativeAliasReplay aliases = {replay, volume->volume};
    int result = NATIVE_UPDATED;
    if (file == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(file, &info))
        result = nativeRefusal(GetLastError());
    else if (info.dwVolumeSerialNumber == volume->volume &&
             !(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) &&
             (info.nNumberOfLinks > 1 || (target.flags & (JOURNAL_LINK_CHANGE | JOURNAL_FILE_DELETE))))
        result = nativeJournalName(file, drive, native) ? nativeAliasParents(native, nativeAliasQueue, &aliases) :
                 nativeRefusal(GetLastError());
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    if (result == NATIVE_UPDATED_UNREADABLE) replay->unread = 1;
    return result != 0;
}
