// Settings leaves the current location, view and search in place.
static U settingsBack;
static int settingsDrives;
static const WCHAR *const settingsNames[] = {L"Updates", L"Saved scans", L"Display", L"Search list", L"Worktrees"};

static void openPreferences(int section) {
    if (!settingsOpen)
        settingsBack = GetFocus() == edit ? 1 : focusKey;
    settingsOpen = 1;
    settingsSection = section;
    layout();
    SetFocus(app);
    SetWindowTextW(app, L"Luma - Settings");
    focusKey = KEY(K_CMD, CMD_SETTINGS_SECTION | ((section + 1) << 16));
    announce(focusKey);
    redraw();
}

static void settingText(Box b, const WCHAR *s, int font, Ink color, U id) {
    float h = gfxWrap(s, -1, b, font, color, 1);
    b.b = b.t + h;
    zone(KEY(K_FACT, id), b, keep(s), AS_TEXT);
}

static void settingButton(int cmd, Box b, const WCHAR *label, int style, int checked, int off) {
    button(KEY(K_CMD, cmd), b, NULL, label, style, checked, off);
}

static Q searchDiskBytes(void) {
    WCHAR path[700];
    if (!homeOf(path, len(path), L"\\file-search-v1"))
        return 0;
    DWORD attrs = GetFileAttributesW(path);
    if (attrs == INVALID_FILE_ATTRIBUTES || attrs & FILE_ATTRIBUTE_REPARSE_POINT)
        return 0;
    WCHAR *tail = path + wcslen(path);
    wcscpy(tail, L"\\*");
    WIN32_FIND_DATAW entry;
    HANDLE files = FindFirstFileW(path, &entry);
    if (files == INVALID_HANDLE_VALUE)
        return 0;
    Q total = 0;
    do {
        if (entry.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
            continue;
        swprintf(tail, len(path) - (tail - path), L"\\%ls", entry.cFileName);
        HANDLE file = CreateFileW(path, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                  NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
        if (file != INVALID_HANDLE_VALUE) {
            FILE_STANDARD_INFO info;
            if (GetFileInformationByHandleEx(file, FileStandardInfo, &info, sizeof info))
                total += (Q)info.AllocationSize.QuadPart;
            CloseHandle(file);
        }
    } while (FindNextFileW(files, &entry));
    FindClose(files);
    return total;
}

static void drawSearchSettings(Box b) {
    WCHAR disk[40], memory[40], info[140];
    static double sampled;
    static Q used;
    if (!sampled || now() - sampled > 1000)
        used = searchDiskBytes(), sampled = now();
    PROCESS_MEMORY_COUNTERS_EX mem = {.cb = sizeof mem};
    GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&mem, sizeof mem);
    bytes(used, disk);
    bytes(mem.PrivateUsage, memory);
    swprintf(info, len(info), L"Search cache on disk   %ls     ·     Luma private memory   %ls", disk, memory);
    settingText(b, info, type.body, ink.soft, 21);
    DWORD attached = GetLogicalDrives();
    int shown = 0, count = 0;
    for (int i = 0; i < 26; i++) {
        if (!(attached & (1u << i)))
            continue;
        WCHAR root[] = {L'A' + i, L':', L'\\', 0};
        UINT kind = GetDriveTypeW(root);
        if (kind != DRIVE_FIXED && kind != DRIVE_REMOVABLE)
            continue;
        if (count++ < settingsDrives || shown >= 6)
            continue;
        float y = b.t + F(48 + shown++ * 32);
        const WCHAR *state = kind == DRIVE_REMOVABLE ? L"Removable, excluded"
                               : findRepair[i] && findState[i] != FIND_ERROR ? L"Recovering missed changes"
                               : findUncertain[i] && findState[i] == FIND_READY ? L"Saved details may be old"
                               : findState[i] == FIND_NONE ? L"Search has not started" : findStateText(findState[i]);
        swprintf(info, len(info), L"%c:    %ls", root[0], state);
        gfxRound((Box){b.l, y, b.r, y + F(28)}, F(6), ink.field);
        text((Box){b.l + F(12), y, b.r, y + F(28)}, info, type.body, ink.text, TEXT_LEFT);
        zone(KEY(K_FACT, 30 + i), (Box){b.l, y, b.r, y + F(28)}, keep(info), AS_TEXT);
    }
    if (!count)
        settingText((Box){b.l, b.t + F(48), b.r, 0}, L"No local drives found.", type.body, ink.soft, 22);
    if (count > 6) {
        float y = b.t + F(252);
        button(KEY(K_CMD, CMD_SETTINGS_DRIVES | (1u << 16)), (Box){b.l, y, b.l + F(120), y + F(34)},
               NULL, L"Previous drives", SOLID, -1, !settingsDrives);
        button(KEY(K_CMD, CMD_SETTINGS_DRIVES | (2u << 16)), (Box){b.l + F(132), y, b.l + F(252), y + F(34)},
               NULL, L"Next drives", SOLID, -1, settingsDrives + shown >= count);
    }
}

static void drawSettings(Box win) {
    float x = max(F(24), (win.r - F(940)) / 2), r = win.r - x;
    text((Box){x, F(60), r, F(108)}, L"Settings", type.head, ink.text, TEXT_LEFT);
    button(KEY(K_CMD, CMD_SETTINGS_BACK), (Box){r - F(116), F(65), r, F(101)},
           L"\xe72b", L"Back", SOLID, -1, 0);
    float top = F(120), side = x + F(164);
    for (int i = 0; i < SET_SECTIONS; i++) {
        float y = top + F(44 * i);
        button(KEY(K_CMD, CMD_SETTINGS_SECTION | ((i + 1) << 16)), (Box){x, y, side, y + F(38)},
               NULL, settingsNames[i], SOLID, settingsSection == i, 0);
    }
    Box panel = {side + F(16), top, r, min(win.b - F(20), top + F(392))};
    card(panel, F(14));
    float l = panel.l + F(20), edge = panel.r - F(20), y = top + F(16);
    text((Box){l, y, edge, y + F(35)}, settingsNames[settingsSection], type.figure, ink.text, TEXT_LEFT);
    zone(KEY(K_FACT, 19), (Box){l, y, edge, y + F(35)}, settingsNames[settingsSection], AS_HEAD);
    y += F(48);
    Box body = {l, y, edge, 0};
    switch (settingsSection) {
    case SET_UPDATES: {
        Choice c;
        WCHAR title[160], detail[700], status[900], v[24], current[70];
        readChoice(&c);
        swprintf(current, len(current), L"Installed version   %ls", versionText(up.own, v));
        settingText(body, current, type.body, ink.soft, 21);
        y += F(36);
        settingButton(CMD_UPDATE_CHECK, (Box){l, y, l + F(165), y + F(36)}, L"Check for updates", SOLID, -1,
                      up.state == UP_CHECKS || updateBusy());
        int daily = c.check == KEEP_ON;
        settingButton(daily ? CMD_UPDATES_OFF : CMD_UPDATES_ON, (Box){l + F(177), y, l + F(357), y + F(36)},
                      daily ? L"Daily check: on" : L"Daily check: off", SOLID, daily, 0);
        y += F(51);
        updateWords(title, detail, len(detail));
        swprintf(status, len(status), *detail ? L"%ls. %ls" : L"%ls", title, detail);
        settingText((Box){l, y, edge, 0}, *status ? status : L"Check GitHub for the latest release. An update is installed only when you choose Update now.",
                    type.body, ink.text, 20);
        y += F(88);
        settingButton(CMD_RELEASE_NOTES, (Box){l, y, l + F(138), y + F(36)}, L"Release notes", GHOST, -1, 0);
        settingButton(CMD_PROJECT_PAGE, (Box){l + F(148), y, l + F(286), y + F(36)}, L"Project page", GHOST, -1, 0);
        break;
    }
    case SET_SAVED: {
        int saving = keepingNow == KEEP_ON;
        settingText(body, L"Keep completed scans on this PC so you can reopen them and compare changes.", type.body, ink.soft, 21);
        y += F(60);
        settingButton(saving ? CMD_KEEP_OFF : CMD_KEEP_ON, (Box){l, y, l + F(156), y + F(36)},
                      saving ? L"Saved scans: on" : L"Saved scans: off", SOLID, saving, 0);
        settingButton(CMD_DELETE_SAVED, (Box){l + F(168), y, l + F(340), y + F(36)}, L"Delete saved scans…", SOLID, -1, 0);
        break;
    }
    case SET_DISPLAY:
        settingText(body, L"Choose which size to use for sorting, shares and the map.", type.body, ink.soft, 21);
        y += F(54);
        settingButton(CMD_UNITS, (Box){l, y, l + F(144), y + F(36)}, L"Size on disk", SOLID, !logical, 0);
        button(KEY(K_CMD, CMD_UNITS | (2u << 16)), (Box){l + F(156), y, l + F(300), y + F(36)}, NULL,
               L"Logical size", SOLID, logical, 0);
        break;
    case SET_SEARCH:
        drawSearchSettings(body);
        break;
    case SET_WORKTREES:
        settingText(body, L"Review folders you marked as safe to make again in a project's linked worktrees.", type.body, ink.soft, 21);
        y += F(60);
        settingButton(CMD_SAID_LIST, (Box){l, y, l + F(166), y + F(36)}, L"Manage rules…", SOLID, -1, 0);
        break;
    }
    if (*said && now() - saidAt < 5000) {
        Box message = {x, win.b - F(22), r, win.b};
        text(message, said, type.fine, ink.soft, TEXT_LEFT);
        zone(KEY(K_FACT, 2), message, said, AS_TEXT);
    }
}
