// Re-list changed directories, using NTFS references to match them to the saved tree.
enum { DIRTY = 1, TOUCHED = 2, SUBTREE = 4, TOPOLOGY = 8 };
typedef struct {
    Q ref;
    U folder; // Old folder number + 1, or 0.
    U flags;
} QuickRef;
typedef struct {
    QuickRef *entries;
    U mask, used;
} QuickRefs;
#ifdef LUMA_TEST
static void (*quickTestAfterBuild)(void);
#endif

static QuickRef *quickSlot(QuickRefs *set, Q ref) {
    U at = (U)((ref * 0x9e3779b97f4a7c15ull) >> 32) & set->mask;
    while (set->entries[at].ref && set->entries[at].ref != ref)
        at = (at + 1) & set->mask;
    return set->entries + at;
}
static QuickRef *quickInsert(QuickRefs *set, Q ref) {
    if (!set->entries || set->used + set->used / 2 >= set->mask) {
        QuickRef *old = set->entries;
        U count = old ? set->mask + 1 : 0, capacity = count ? count * 2 : 1024;
        QuickRef *entries = calloc(capacity, sizeof(*entries));
        if (!entries)
            return NULL;
        set->entries = entries;
        set->mask = capacity - 1;
        for (U i = 0; i < count; i++)
            if (old[i].ref)
                *quickSlot(set, old[i].ref) = old[i];
        free(old);
    }
    QuickRef *slot = quickSlot(set, ref);
    if (!slot->ref) {
        slot->ref = ref;
        set->used++;
    }
    return slot;
}
static int quickMark(QuickRefs *set, Q ref, U flags) {
    QuickRef *slot = quickInsert(set, ref);
    if (slot)
        slot->flags |= flags;
    return slot != NULL;
}

static int journalChanges(HANDLE volume, const USN_JOURNAL_DATA_V0 *head, USN from, QuickRefs *set) {
    if (from < max(head->FirstUsn, head->LowestValidUsn) || from > head->NextUsn)
        return QUICK_WRAPPED;
    if (head->NextUsn - from > (64ll << 20))
        return QUICK_MANY;
    READ_USN_JOURNAL_DATA_V1 read = {.StartUsn = from, .ReasonMask = 0xffffffff, .UsnJournalID = head->UsnJournalID,
                                    .MinMajorVersion = 2, .MaxMajorVersion = 4};
    _Alignas(8) BYTE buffer[65536];
    U records = 0;
    while (read.StartUsn < head->NextUsn && !stop) {
        DWORD bytes;
        if (!readJournalBatch(volume, FSCTL_READ_UNPRIVILEGED_USN_JOURNAL, &read, buffer, sizeof buffer, &bytes))
            return GetLastError() == ERROR_JOURNAL_ENTRY_DELETED ? QUICK_WRAPPED : QUICK_READ_FAILED;
        for (DWORD at = sizeof(USN); at < bytes;) {
            const USN_RECORD_COMMON_HEADER *header = (const void *)(buffer + at);
            if (bytes - at < sizeof(*header) || header->RecordLength > bytes - at || header->RecordLength % 8)
                return QUICK_READ_FAILED;
            Q ref, parent;
            USN position;
            DWORD reason, attrs;
            if (header->MajorVersion == 2 && header->RecordLength >= offsetof(USN_RECORD_V2, FileName)) {
                const USN_RECORD_V2 *r = (const void *)header;
                ref = r->FileReferenceNumber;
                parent = r->ParentFileReferenceNumber;
                position = r->Usn;
                reason = r->Reason;
                attrs = r->FileAttributes;
            } else if (header->MajorVersion == 3 && header->RecordLength >= offsetof(USN_RECORD_V3, FileName)) {
                const USN_RECORD_V3 *r = (const void *)header;
                Q fileId[2], parentId[2];
                memcpy(fileId, &r->FileReferenceNumber, sizeof fileId);
                memcpy(parentId, &r->ParentFileReferenceNumber, sizeof parentId);
                if (fileId[1] || parentId[1])
                    return QUICK_READ_FAILED;
                ref = fileId[0];
                parent = parentId[0];
                position = r->Usn;
                reason = r->Reason;
                attrs = r->FileAttributes;
            } else
                return QUICK_READ_FAILED;
            at += header->RecordLength;
            if (!ref || !parent)
                return QUICK_READ_FAILED;
            if (position >= head->NextUsn || !(reason & ~USN_REASON_CLOSE))
                continue;
            if (++records > 150000)
                return QUICK_MANY;
            U flags = TOUCHED;
            if (reason & (USN_REASON_SECURITY_CHANGE | USN_REASON_REPARSE_POINT_CHANGE) && attrs & FILE_ATTRIBUTE_DIRECTORY)
                flags |= DIRTY | SUBTREE;
            if ((reason & USN_REASON_HARD_LINK_CHANGE) ||
                ((attrs & FILE_ATTRIBUTE_DIRECTORY) &&
                 (reason & (USN_REASON_FILE_CREATE | USN_REASON_FILE_DELETE | USN_REASON_RENAME_OLD_NAME |
                            USN_REASON_RENAME_NEW_NAME))))
                flags |= TOPOLOGY;
            if (!quickMark(set, ref, flags) || !quickMark(set, parent, DIRTY | (flags & TOPOLOGY)))
                return QUICK_READ_FAILED;
        }
        memcpy(&read.StartUsn, buffer, sizeof read.StartUsn);
    }
    return stop ? QUICK_READ_FAILED : QUICK_OK;
}

typedef struct {
    Index *out;
    U parent, force;
} QuickFolder;
static int quickAdd(QuickFolder *folder, const char *name, U chars, Q ref, U dir, Q size, Q disk, U time) {
    Index *x = folder->out;
    U id = x->n;
    if (!ref || !add(x, name, chars, folder->parent | dir, size) || !x->journal)
        return 0;
    x->refs[id] = ref;
    x->disk[id] = disk;
    x->when[id] = time;
    if (dir)
        x->files[id] = folder->force;
    else
        noteName(x, id, ref);
    return !stop && !names.failed;
}
static int quickBatch(void *context, Found *rows, int count) {
    QuickFolder *folder = context;
    for (int i = 0; i < count; i++) {
        Found *row = rows + i;
        if (!quickAdd(folder, row->name, row->n, row->ref, row->folder, row->size, row->disk, row->when)) {
            folder->out->limited = 1;
            return 0;
        }
    }
    return 1;
}
static int copyFolder(QuickFolder *folder, const Index *old, U parent) {
    for (U k = spanAt(old, parent); k < old->nspans && (old->par[old->spans[k].first] & ~DIR) == parent; k++)
        for (U i = old->spans[k].first; i < old->spans[k].end; i++) {
            U dir = old->par[i] & DIR;
            if (!quickAdd(folder, old->pool + old->off[i], old->off[i + 1] - old->off[i], old->refs[i], dir,
                          dir ? 0 : old->size[i], dir ? 0 : old->disk[ownerOf(old, i)], dir ? 0 : old->when[i]))
                return 0;
        }
    if (old->issueCount) {
        FolderIssue key = {.folder = parent};
        const FolderIssue *issue = bsearch(&key, old->issues, old->issueCount, sizeof(*old->issues), byIssue);
        if (issue)
            recordIssue(folder->out, folder->parent, issue->links, issue->errors);
    }
    return folder->out->journal != 0;
}
static int sameBranch(const Index *x, U a, const Index *old, U b) {
    U lenA = x->off[a + 1] - x->off[a], lenB = old->off[b + 1] - old->off[b];
    return x->refs[x->par[a] & ~DIR] == old->refs[old->par[b] & ~DIR] &&
           lenA == lenB && !memcmp(x->pool + x->off[a], old->pool + old->off[b], lenA);
}
static int listQuickFolder(QuickFolder *folder, HANDLE volume) {
    Index *x = folder->out;
    U id = folder->parent, links = 0, errors = 0;
    WCHAR path[CAP], native[CAP + 16];
    FILE_ID_DESCRIPTOR ref = {.dwSize = sizeof ref, .Type = FileIdType, .FileId.QuadPart = x->refs[id]};
    HANDLE h = OpenFileById(volume, &ref, FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                            NULL, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT);
    int ok = 0;
    if (h == INVALID_HANDLE_VALUE) {
        if (GetLastError() != ERROR_ACCESS_DENIED)
            return 0;
    } else {
        if (handleRef(h) != x->refs[id] || !fullIn(x, id, path) || !nativePath(path, native, len(native))) {
            CloseHandle(h);
            return 0;
        }
        ok = readFolder(h, native, quickBatch, folder, &links, &errors);
        CloseHandle(h);
    }
    recordIssue(x, id, links, errors);
    if (ok)
        return x->journal != 0 && !x->limited;
    if (!id || x->limited || stop)
        return 0;
    U *bad = realloc(x->bad, (x->bads + 1ull) * sizeof(*bad));
    if (!bad)
        return 0;
    x->bad = bad;
    x->bad[x->bads++] = id;
    x->errors++;
    return 1;
}
static int quickBuild(Index *x, const Index *old, QuickRefs *refs, HANDLE volume,
                      const USN_JOURNAL_DATA_V0 *head, U *listed) {
    x->journal = head->UsnJournalID;
    x->journalNext = head->NextUsn;
    x->born = fileClock();
    QuickFolder folder = {.out = x};
    listing = 0;
    names.mode = NTFS_REFS;
    if (!quickAdd(&folder, old->pool, old->off[1], old->refs[0], DIR, 0, 0, 0))
        return QUICK_READ_FAILED;
    for (U id = 0; id < x->n && !stop; id++) {
        if (!(x->par[id] & DIR))
            continue;
        x->folders++;
        folder.parent = id;
        const QuickRef *slot = quickSlot(refs, x->refs[id]);
        U prior = slot->folder ? slot->folder - 1 : ALL;
        folder.force = x->files[id] || prior == ALL || (slot->flags & SUBTREE) ||
                       (id && !sameBranch(x, id, old, prior));
        x->files[id] = 0;
        if (folder.force || (slot->flags & DIRTY)) {
            if (++*listed > max(64u, old->folders / 3))
                return QUICK_MANY;
            if (!listQuickFolder(&folder, volume))
                return QUICK_READ_FAILED;
            x->files[id] = DIR; // Cleared before calculating file counts.
        } else if (!copyFolder(&folder, old, prior))
            return QUICK_READ_FAILED;
    }
    return stop ? QUICK_READ_FAILED : QUICK_OK;
}

static int checkQuickHead(HANDLE volume, USN_JOURNAL_DATA_V0 *head, Q journal) {
    if (!queryJournal(volume, head))
        return QUICK_NO_JOURNAL;
    return head->UsnJournalID == journal ? QUICK_OK : QUICK_NEW_JOURNAL;
}
static int prepareQuickRefs(const Index *old, QuickRefs *refs) {
    for (U i = 0; i < old->n; i++) {
        Q ref = old->refs[i];
        if (old->par[i] & DIR) {
            QuickRef *slot = quickInsert(refs, ref);
            if (!slot || slot->folder)
                return 0;
            slot->folder = i + 1;
        }
        if (quickSlot(refs, ref)->flags & TOUCHED)
            if (!quickMark(refs, old->refs[old->par[i] & ~DIR], DIRTY))
                return 0;
    }
    for (U i = 0; i < old->bads; i++)
        if (!quickMark(refs, old->refs[old->bad[i]], DIRTY))
            return 0;
    return 1;
}
static int changesDuringRefresh(HANDLE volume, const Index *x) {
    USN_JOURNAL_DATA_V0 head;
    int result = checkQuickHead(volume, &head, x->journal);
    if (result != QUICK_OK || head.NextUsn == x->journalNext)
        return result;
    QuickRefs later = {0};
    result = journalChanges(volume, &head, x->journalNext, &later);
    if (result == QUICK_OK && later.entries) {
        for (U i = 0; i < x->n; i++) {
            U flags = quickSlot(&later, x->refs[i])->flags;
            if (!flags)
                continue;
            U folder = x->par[i] & DIR ? i : x->par[i] & ~DIR;
            if (flags & (SUBTREE | TOPOLOGY) || !(x->files[folder] & DIR)) {
                result = QUICK_CHANGED;
                break;
            }
            result = QUICK_PENDING;
        }
    }
    free(later.entries);
    return result;
}
static int quickScan(Index *x, const Index *old, U *listed) {
    int ntfs;
    HANDLE volume = journalAt(x->root, &ntfs);
    if (volume == INVALID_HANDLE_VALUE)
        return ntfs == 0 ? QUICK_NOT_NTFS : QUICK_NO_JOURNAL;
    int result = QUICK_NO_CHECKPOINT;
    for (int attempt = 0; attempt < 2 && !stop; attempt++) {
        if (!old->journal || !old->refs || !old->spans || !old->folders || old->refs[0] != handleRef(volume))
            break;
        USN_JOURNAL_DATA_V0 head;
        result = checkQuickHead(volume, &head, old->journal);
        QuickRefs refs = {0};
        if (result == QUICK_OK)
            result = journalChanges(volume, &head, old->journalNext, &refs);
        if (result == QUICK_OK && !prepareQuickRefs(old, &refs))
            result = QUICK_READ_FAILED;
        *listed = 0;
        if (result == QUICK_OK)
            result = quickBuild(x, old, &refs, volume, &head, listed);
        free(refs.entries);
        if (result == QUICK_OK) {
            joinNames(x);
#ifdef LUMA_TEST
            if (quickTestAfterBuild)
                quickTestAfterBuild();
#endif
            result = changesDuringRefresh(volume, x);
            // A full scan also sees a folder at the time it is listed. After one retry, retain that
            // result for continuing file writes in those folders. The earlier checkpoint replays them.
            if (result == QUICK_OK || (attempt && result == QUICK_PENDING)) {
                for (U i = 0; i < x->n; i++)
                    if (x->par[i] & DIR)
                        x->files[i] = 0;
                addUp(x);
            }
        }
        forgetNames();
        if ((result != QUICK_CHANGED && result != QUICK_PENDING) || attempt)
            break;
        WCHAR root[CAP];
        wcscpy(root, x->root);
        reset(x);
        wcscpy(x->root, root);
    }
    CloseHandle(volume);
    return result;
}
