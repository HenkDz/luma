// Settings leaves the current location, view and search in place.
static U settingsBack;
static int settingsDrives, settingsDrivePage = 1;
static const WCHAR *const settingsNames[] = {L"Updates", L"Saved scans", L"Display", L"Search list", L"Worktrees"};
static const WCHAR *const settingsIcons[] = {L"\xe896", L"\xe74e", L"\xe7f4", L"\xe721", L"\xe8b7"};

static void openPreferences(int section) {
    if (!settingsOpen)
        settingsBack = GetFocus() == edit ? 1 : focusKey;
    settingsOpen = 1;
    settingsSection = section;
    if (section == SET_SEARCH) findStart();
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

static void settingFocus(U key, Box b) {
    if (focused(key))
        ring(grow4(b, F(2), F(2)), F(10));
}

static void settingLine(Box row) {
    gfxFill((Box){row.l + F(16), row.b - 1, row.r - F(16), row.b}, ink.line);
}

static void settingLabel(Box row, float end, const WCHAR *title, const WCHAR *detail, U fact) {
    float left = row.l + F(16), y = row.t + F(12);
    text((Box){left, y, end, y + F(22)}, title, type.strong, ink.text, TEXT_LEFT);
    WCHAR spoken[280];
    swprintf(spoken, len(spoken), L"%ls. %ls", title, detail);
    Box desc = {left, y + F(23), end, row.b};
    gfxWrap(detail, -1, desc, type.fine, ink.soft, 1);
    zone(KEY(K_FACT, fact), (Box){left, y, end, row.b}, keep(spoken), AS_TEXT);
}

static Box settingActionBox(Box row, float width) {
    float right = row.r - F(16), y = (row.t + row.b) / 2;
    return (Box){right - F(width), y - F(17), right, y + F(17)};
}

static void settingSwitch(Box box, U cmd, const WCHAR *name, int on, int slot) {
    static Glide slides[2];
    static int known[2];
    Glide *slide = &slides[slot];
    if (!known[slot]) {
        known[slot] = 1;
        slide->to = (float)on;
    } else
        glideTo(slide, (float)on, 130);
    U key = KEY(K_CMD, cmd);
    zone(key, box, name, AS_TOGGLE)->on = on;
    float pos = glideAt(slide), heat = warmth(key);
    float cy = (box.t + box.b) / 2, right = box.r - F(3);
    Box track = {right - F(44), cy - F(11), right, cy + F(11)};
    Ink back = contrast ? (on ? ink.select : ink.night) :
               blend(blend(ink.raised, ink.violet, pos), ink.lifted, heat * .18f);
    if (pressed == key && hot == key)
        back = blend(back, ink.night, .25f);
    gfxRound(track, F(11), back);
    gfxOutline(track, F(11), 1, contrast ? ink.text : blend(ink.line, ink.violet, pos));
    float cx = track.l + F(11) + pos * F(22);
    Ink thumb = contrast && on ? sys(COLOR_HIGHLIGHTTEXT) : ink.text;
    gfxRound((Box){cx - F(7), cy - F(7), cx + F(7), cy + F(7)}, F(7), thumb);
    settingFocus(key, box);
}

static void settingChoice(Box box) {
    const WCHAR *names[] = {L"Size on disk", L"Logical size"};
    gfxRound(box, F(8), ink.field);
    gfxOutline(box, F(8), 1, ink.line);
    for (int i = 0; i < len(names); i++) {
        float step = wide(box) / 2, x = box.l + step * i;
        Box part = {x + F(3), box.t + F(3), x + step - F(3), box.b - F(3)};
        U key = KEY(K_CMD, i ? CMD_UNITS | (2u << 16) : CMD_UNITS);
        int on = logical == i;
        zone(key, part, names[i], AS_TOGGLE)->on = on;
        float heat = warmth(key);
        int down = pressed == key && hot == key;
        if (on || heat > 0 || down) {
            Ink fill = on ? (contrast ? ink.select : ink.violet) :
                       contrast ? ink.select : fade(ink.violet, down ? .22f : .15f * heat);
            if (on && down && !contrast)
                fill = blend(fill, ink.night, .18f);
            gfxRound(part, F(6), fill);
        }
        Ink ink_ = contrast && (on || heat > 0 || down) ? sys(COLOR_HIGHLIGHTTEXT) : on ? ink.onLight : ink.text;
        text(part, names[i], on ? type.fineStrong : type.body, ink_, TEXT_CENTER);
        settingFocus(key, part);
    }
}

static void settingLink(U cmd, float x, float y, const WCHAR *name) {
    U key = KEY(K_CMD, cmd);
    Box b = {x, y, x + gfxWidth(name, -1, type.body) + F(35), y + F(34)};
    zone(key, b, name, AS_LINK);
    float heat = warmth(key);
    int active = heat > 0 || pressed == key;
    if (active)
        gfxRound(b, F(7), contrast ? ink.select : fade(ink.violet, pressed == key ? .25f : .15f * heat));
    Ink color = contrast && active ? sys(COLOR_HIGHLIGHTTEXT) : ink.soft;
    glyph(x + F(12), y + F(17), L"\xe8a7", type.iconSmall, color);
    text((Box){x + F(25), b.t, b.r, b.b}, name, type.body, color, TEXT_LEFT);
    settingFocus(key, b);
}

static void settingNav(int i, Box box) {
    U key = KEY(K_CMD, CMD_SETTINGS_SECTION | ((i + 1) << 16));
    int on = settingsSection == i, down = pressed == key && hot == key;
    float heat = warmth(key);
    zone(key, box, settingsNames[i], AS_TAB)->on = on;
    if (on || heat > 0 || down)
        gfxRound(box, F(7), contrast ? ink.select :
                 on ? (down ? ink.raised : blend(ink.raised, ink.lifted, .3f)) : fade(ink.violet, down ? .24f : .13f * heat));
    Ink color = contrast && (on || heat > 0 || down) ? sys(COLOR_HIGHLIGHTTEXT) : on ? ink.text : ink.soft;
    glyph(box.l + F(18), (box.t + box.b) / 2, settingsIcons[i], type.icon, on && !contrast ? ink.violet : color);
    text((Box){box.l + F(37), box.t, box.r, box.b}, settingsNames[i], on ? type.strong : type.body, color, TEXT_LEFT);
    settingFocus(key, box);
}

static Q searchDiskBytes(void) {
    WCHAR path[700];
    if (!*findHome)
        return 0;
    wcscpy(path, findHome);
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
    DWORD attached = GetLogicalDrives();
    int drive[26], count = 0;
    UINT kinds[26];
    for (int i = 0; i < 26; i++) {
        if (!(attached & (1u << i)))
            continue;
        WCHAR root[] = {L'A' + i, L':', L'\\', 0};
        UINT kind = GetDriveTypeW(root);
        if (kind == DRIVE_FIXED || kind == DRIVE_REMOVABLE) {
            drive[count] = i;
            kinds[count++] = kind;
        }
    }
    int fit = max(1, (int)((tall(b) - F(160)) / F(33)));
    if (count > fit)
        fit = max(1, fit - 1);
    settingsDrivePage = fit;
    settingsDrives = count > fit ? min(settingsDrives, max(0, count - fit)) : 0;
    int end = min(count, settingsDrives + fit);
    float y = b.t + F(34), left = b.l + F(16), right = b.r - F(16);
    float split = left + F(83), items = right - F(107);
    Box table = {b.l, b.t, b.r, y + F(33 * max(1, end - settingsDrives))};
    card(table, F(10));
    text((Box){left, b.t, split, y}, L"Drive", type.fineStrong, ink.soft, TEXT_LEFT);
    text((Box){split, b.t, items, y}, L"Index status", type.fineStrong, ink.soft, TEXT_LEFT);
    text((Box){items, b.t, right, y}, L"Listed items", type.fineStrong, ink.soft, TEXT_RIGHT);
    for (int n = settingsDrives; n < end; n++) {
        int i = drive[n];
        UINT kind = kinds[n];
        int state_ = findState[i], searchable = findSearchable[i];
        U unread = findUnread[i], listed = findListedCount[i];
        const WCHAR *state = kind == DRIVE_REMOVABLE ? L"Removable, excluded"
                               : nativeListing[i] && searchable ? L"Relisting drive"
                               : (findRepair[i] || state_ == FIND_SAVED) && state_ != FIND_ERROR &&
                                 state_ != FIND_RETRYING ? L"Catching up"
                               : findUncertain[i] && state_ == FIND_READY ? L"Saved details may be old"
                               : state_ == FIND_READY || state_ == FIND_PARTIAL ? L"Up to date"
                               : state_ == FIND_NONE ? L"Waiting to list" : findStateText(state_);
        WCHAR details[90], entries[40], missing[40];
        if (unread)
            swprintf(details, len(details), L"%ls, %ls unreadable", state, countText(unread, missing));
        else if (state_ == FIND_PARTIAL)
            swprintf(details, len(details), L"%ls, some items skipped", state);
        else
            wcscpy(details, state);
        U count = state_ == FIND_BUILDING ? max(0, findEntryCount[i] - 1) : listed;
        const WCHAR *shown = searchable || state_ == FIND_BUILDING ? countText(count, entries) : L"—";
        WCHAR letter[] = {L'A' + i, L':', 0};
        Box row = {b.l, y, b.r, y + F(33)};
        settingLine((Box){b.l, y - F(1), b.r, y + 1});
        glyph(left + F(7), y + F(16), L"\xeda2", type.iconSmall, ink.violet);
        text((Box){left + F(25), y, split, row.b}, letter, type.strong, ink.text, TEXT_LEFT);
        text((Box){split, y, items, row.b}, details, type.fine, ink.soft, TEXT_LEFT);
        text((Box){items, y, right, row.b}, shown, type.body, ink.soft, TEXT_RIGHT);
        swprintf(info, len(info), L"Drive %ls, %ls, %ls listed items", letter, details, shown);
        zone(KEY(K_FACT, 30 + i), row, keep(info), AS_TEXT);
        y = row.b;
    }
    if (!count)
        settingText((Box){left, y + F(6), right, 0}, L"No local drives found.", type.body, ink.soft, 22);
    y = table.b + F(10);
    if (count > fit) {
        button(KEY(K_CMD, CMD_SETTINGS_DRIVES | (1u << 16)), (Box){right - F(252), y, right - F(126), y + F(30)},
               NULL, L"Previous drives", GHOST, -1, !settingsDrives);
        button(KEY(K_CMD, CMD_SETTINGS_DRIVES | (2u << 16)), (Box){right - F(120), y, right, y + F(30)},
               NULL, L"Next drives", GHOST, -1, end >= count);
        y += F(34);
    }
    Box totals = {b.l, y, b.r, y + F(96)};
    card(totals, F(10));
    const WCHAR *labels[] = {L"Search cache on disk", L"Luma private memory"}, *values[] = {disk, memory};
    for (int i = 0; i < len(labels); i++) {
        Box row = {b.l, y, b.r, y + F(48)};
        text((Box){left, row.t, items, row.b}, labels[i], type.strong, ink.text, TEXT_LEFT);
        text((Box){items, row.t, right, row.b}, values[i], type.body, ink.soft, TEXT_RIGHT);
        swprintf(info, len(info), L"%ls, %ls", labels[i], values[i]);
        zone(KEY(K_FACT, 21 + i), row, keep(info), AS_TEXT);
        y = row.b;
        if (!i)
            settingLine(row);
    }
}

static void drawUpdateSettings(Box panel) {
    card(panel, F(10));
    Choice c;
    readChoice(&c);
    Q when = max(c.last, max(up.checked, c.checked));
    U result = when && when == up.checked ? up.result : when && when == c.checked ? c.result : CHECK_NONE;
    WCHAR date[70] = L"", time[36] = L"", last[150], title[160], detail[700], v[24];
    FILETIME utc = {(DWORD)when, (DWORD)(when >> 32)}, local;
    SYSTEMTIME dateTime;
    if (when && FileTimeToLocalFileTime(&utc, &local) && FileTimeToSystemTime(&local, &dateTime)) {
        GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, &dateTime, NULL, date, len(date), NULL);
        GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &dateTime, NULL, time, len(time));
    }
    if (*date && *time)
        swprintf(last, len(last), L"Last checked %ls at %ls", date, time);
    else
        wcscpy(last, L"No check recorded yet.");

    float l = panel.l + F(16), r = panel.r - F(16), top = panel.t;
    text((Box){l, top + F(10), r, top + F(29)}, L"Installed version", type.fineStrong, ink.soft, TEXT_LEFT);
    text((Box){l, top + F(25), r, top + F(78)}, versionText(up.own, v), type.head, ink.text, TEXT_LEFT);
    swprintf(title, len(title), L"Installed version %ls", v);
    zone(KEY(K_FACT, 21), (Box){l, top + F(10), r, top + F(78)}, keep(title), AS_TEXT);

    Box row = {panel.l, top + F(85), panel.r, top + F(155)};
    settingLine((Box){panel.l, top + F(83), panel.r, row.t});
    updateWords(title, detail, len(detail));
    if (!*title) {
        const WCHAR *past[] = {when ? L"No result saved" : L"Check for a new version", L"Luma was up to date", L"A new version was found",
                              L"The last check failed", L"The last check was cancelled"};
        lstrcpynW(title, past[result <= CHECK_CANCELLED ? result : 0], len(title));
    }
    Box action = settingActionBox(row, 155);
    settingLabel(row, action.l - F(14), title, last, 20);
    button(KEY(K_CMD, CMD_UPDATE_CHECK), action, NULL, L"Check for updates", SOLID, -1,
           up.state == UP_CHECKS || updateBusy());
    settingLine(row);
    row.t = row.b;
    row.b += F(70);
    action = settingActionBox(row, 52);
    settingLabel(row, action.l - F(14), L"Check daily", L"Ask GitHub for the latest release once a day.", 24);
    int daily = c.check == KEEP_ON;
    settingSwitch(action, daily ? CMD_UPDATES_OFF : CMD_UPDATES_ON, L"Check daily", daily, 0);
    settingLine(row);
    settingLink(CMD_RELEASE_NOTES, l - F(2), row.b + F(6), L"Release notes");
    settingLink(CMD_PROJECT_PAGE, l + F(134), row.b + F(6), L"Project page");
}

static void drawSettings(Box win) {
    float x = max(F(24), (win.r - F(1190)) / 2), r = win.r - x;
    text((Box){x, F(60), r, F(108)}, L"Settings", type.head, ink.text, TEXT_LEFT);
    button(KEY(K_CMD, CMD_SETTINGS_BACK), (Box){r - F(116), F(65), r, F(101)},
           L"\xe72b", L"Back", SOLID, -1, 0);
    float top = F(124), side = x + F(wide(win) >= F(1000) ? 190 : 162);
    for (int i = 0; i < SET_SECTIONS; i++) {
        float y = top + F(44 * i);
        settingNav(i, (Box){x, y, side, y + F(38)});
    }
    Box heading = {side + F(24), top, r, top + F(36)};
    text(heading, settingsNames[settingsSection], type.figure, ink.text, TEXT_LEFT);
    zone(KEY(K_FACT, 19), heading, settingsNames[settingsSection], AS_HEAD);
    Box panel = {heading.l, heading.b + F(13), r, heading.b + F(83)};
    switch (settingsSection) {
    case SET_UPDATES:
        panel.b = panel.t + F(271);
        drawUpdateSettings(panel);
        break;
    case SET_SAVED: {
        card(panel, F(10));
        int saving = keepingNow == KEEP_ON;
        Box action = settingActionBox(panel, 52);
        settingLabel(panel, action.l - F(14), L"Keep scans", L"Save completed scans on this PC to reopen and compare later.", 21);
        settingSwitch(action, saving ? CMD_KEEP_OFF : CMD_KEEP_ON, L"Keep scans", saving, 1);
        panel.t = panel.b + F(20);
        panel.b = panel.t + F(70);
        card(panel, F(10));
        action = settingActionBox(panel, 148);
        settingLabel(panel, action.l - F(14), L"Delete stored scans", L"Remove saved scans and their comparison history.", 22);
        U key = KEY(K_CMD, CMD_DELETE_SAVED);
        const WCHAR *label = L"Delete scans…";
        zone(key, action, label, AS_BUTTON);
        float heat = warmth(key);
        int down = pressed == key && hot == key;
        gfxRound(action, F(7), contrast ? (heat || down ? ink.select : ink.night) :
                 fade(ink.rose, down ? .25f : .07f + .10f * heat));
        gfxOutline(action, F(7), 1, contrast ? ink.line : fade(ink.rose, .50f));
        text(action, label, type.strong, contrast ? (heat || down ? sys(COLOR_HIGHLIGHTTEXT) : ink.text) : 0xffffc2cd, TEXT_CENTER);
        settingFocus(key, action);
        break;
    }
    case SET_DISPLAY: {
        card(panel, F(10));
        Box action = settingActionBox(panel, 225);
        settingLabel(panel, action.l - F(12), L"File size", L"Sets how Luma sorts files and sizes the map.", 21);
        settingChoice(action);
        break;
    }
    case SET_SEARCH:
        panel.b = win.b - F(24);
        drawSearchSettings(panel);
        break;
    case SET_WORKTREES: {
        card(panel, F(10));
        Box action = settingActionBox(panel, 148);
        settingLabel(panel, action.l - F(14), L"Reusable folders", L"Review folders marked as safe to recreate across linked worktrees.", 21);
        button(KEY(K_CMD, CMD_SAID_LIST), action, NULL, L"Manage rules…", SOLID, -1, 0);
        break;
    }
    }
    if (*said && now() - saidAt < 5000) {
        Box message = {x, win.b - F(22), r, win.b};
        text(message, said, type.fine, ink.soft, TEXT_LEFT);
        zone(KEY(K_FACT, 2), message, said, AS_TEXT);
    }
}
