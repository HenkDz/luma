// Unprivileged journal records carry file references, without names.
#ifndef FSCTL_READ_UNPRIVILEGED_USN_JOURNAL
#define FSCTL_READ_UNPRIVILEGED_USN_JOURNAL CTL_CODE(FILE_DEVICE_FILE_SYSTEM, 234, METHOD_NEITHER, FILE_ANY_ACCESS)
#endif

typedef struct {
    Q journal, cursor, next;
    Q parents[2300];
    U count, at;
    int changed, unread;
} NativeReplay;

static int nativeRefOrder(const void *a, const void *b) {
    Q x = *(const Q *)a, y = *(const Q *)b;
    return (x > y) - (x < y);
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
        if (!parent || replay->count + 2 > len(replay->parents)) return 0;
        replay->parents[replay->count++] = parent;
        if (file && (flags & FILE_ATTRIBUTE_DIRECTORY) &&
            (reason & (USN_REASON_SECURITY_CHANGE | USN_REASON_REPARSE_POINT_CHANGE)))
            replay->parents[replay->count++] = file;
    }
    qsort(replay->parents, replay->count, sizeof(Q), nativeRefOrder);
    U count = 0;
    for (U i = 0; i < replay->count; i++)
        if (!count || replay->parents[count - 1] != replay->parents[i])
            replay->parents[count++] = replay->parents[i];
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

static int nativeJournalPath(FindVolume *volume, int drive, Q ref, WCHAR output[CAP]) {
    FILE_ID_DESCRIPTOR id = {.dwSize = sizeof id, .Type = FileIdType, .FileId.QuadPart = ref};
    HANDLE file = OpenFileById(volume->journal, &id, FILE_READ_ATTRIBUTES,
                               FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                               FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT);
    if (file == INVALID_HANDLE_VALUE)
        return GetLastError() == ERROR_ACCESS_DENIED ? -1 : 0;
    BY_HANDLE_FILE_INFORMATION info;
    WCHAR native[CAP + 16];
    DWORD chars = 0;
    if (GetFileInformationByHandle(file, &info) && info.dwVolumeSerialNumber == volume->volume &&
        (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) == FILE_ATTRIBUTE_DIRECTORY)
        chars = GetFinalPathNameByHandleW(file, native, len(native), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    CloseHandle(file);
    if (chars < 7 || chars - 4 >= CAP || wcsncmp(native, L"\\\\?\\", 4) ||
        towupper(native[4]) != 'A' + drive || native[5] != ':' || native[6] != '\\')
        return 0;
    wcscpy(output, native + 4);
    return 1;
}
