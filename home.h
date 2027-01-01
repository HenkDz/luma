// The first screen: the whole window is the landscape, and the drives stand in front of it.
static int page = 1, driveCount, selected = -1, driveColumns = 1, driveTop;
static WCHAR note[260], lostPlace[300];
static Saved saves[SCANS_KEPT]; // Locations with a saved scan, newest first.
static int saveCount, keepingNow = NOT_ASKED;
static void agoText(Q when, WCHAR *out);
static struct Drive {
    WCHAR root[8], name[128];
    Q total, free;
    UINT kind;
    int saved; // Index into saves, or -1.
} drives[26];
// Saved scans may come and go with other windows, so look whenever they are about to be shown.
static void findSaves(void) {
    keepingNow = keeping();
    saveCount = keepingNow == KEEP_ON ? listSaved(L"*.luma", "LUMASCAN", 0, saves, len(saves), 0) : 0;
    for (int i = 0; i < driveCount; i++) {
        WCHAR volume[52] = L"";
        drives[i].saved = -1;
        if (!saveCount || drives[i].kind == DRIVE_REMOTE || !GetVolumeNameForVolumeMountPointW(drives[i].root, volume, len(volume)))
            continue;
        for (int k = saveCount; k--;)
            if (saves[k].h.relChars == 1 && !_wcsicmp(saves[k].h.volume, volume))
                drives[i].saved = k;
    }
}
static void drivesList(void) {
    WCHAR was = selected >= 0 ? drives[selected].root[0] : 0;
    driveCount = 0;
    selected = -1;
    DWORD bits = GetLogicalDrives();
    DWORD oldMode = 0;
    SetThreadErrorMode(SEM_FAILCRITICALERRORS, &oldMode);
    for (int i = 0; i < 26; i++)
        if (bits & (1u << i)) {
            struct Drive *d = &drives[driveCount];
            ZeroMemory(d, sizeof *d);
            swprintf(d->root, 8, L"%c:\\", L'A' + i);
            d->kind = GetDriveTypeW(d->root);
            if (d->kind != DRIVE_FIXED && d->kind != DRIVE_REMOVABLE && d->kind != DRIVE_RAMDISK)
                continue;
            if (d->kind == DRIVE_FIXED) {
                GetVolumeInformationW(d->root, d->name, 128, NULL, NULL, NULL, NULL, 0);
                GetDiskFreeSpaceExW(d->root, NULL, (ULARGE_INTEGER *)&d->total,
                                    (ULARGE_INTEGER *)&d->free);
            }
            if (!*d->name)
                wcscpy(d->name, d->kind == DRIVE_REMOVABLE ? L"Removable drive" : L"Local disk");
            if (selected < 0 || d->root[0] == (was ? was : L'C'))
                selected = driveCount;
            driveCount++;
        }
    findSaves();
    SetThreadErrorMode(oldMode, NULL);
}
static Scene homeScene;
static void drawDrive(int i, Box b) {
    struct Drive *d = drives + i;
    U key = KEY(K_DRIVE, i);
    int on_ = i == selected;
    float heat = warmth(key);
    WCHAR name[180], line[140], a[40], z[40];
    swprintf(name, len(name), L"%ls (%c:)", d->name, d->root[0]);
    if (d->total) {
        bytes(d->free, a);
        bytes(d->total, z);
        swprintf(line, len(line), L"%ls free of %ls", a, z);
    } else
        wcscpy(line, d->kind == DRIVE_REMOVABLE ? L"Removable drive" : L"Local drive");
    if (d->saved >= 0) {
        agoText(saves[d->saved].h.born, a);
        swprintf(line + wcslen(line), 60, L"  \x00b7  scanned %ls", a);
    }
    WCHAR spoken[340];
    swprintf(spoken, len(spoken), L"%ls, %ls", name, line);
    zone(key, b, keep(spoken), AS_ITEM)->on = on_;
    gfxRound(b, F(12), contrast ? ink.night : on_ ? 0xf0352a68 : blend(0xff1b1638, 0xff2a2250, heat) & 0xe8ffffff);
    gfxOutline(b, F(12), on_ ? F(2) : 1, on_ ? ink.sun : contrast ? ink.line : 0xff3d3468);
    WCHAR letter[2] = {d->root[0], 0};
    text((Box){b.l + F(14), b.t, b.l + F(62), b.b - F(4)}, letter, type.head, on_ ? ink.sun : ink.violet, TEXT_CENTER);
    float x = b.l + F(74), r = b.r - F(20);
    text((Box){x, b.t + F(13), r, b.t + F(35)}, d->name, type.medium, ink.text, TEXT_LEFT);
    text((Box){x, b.t + F(35), r, b.t + F(55)}, line, type.fine, ink.soft, TEXT_LEFT);
    if (d->total) {
        double used = (double)(d->total - d->free) / d->total;
        Box m = {x, b.b - F(20), r, b.b - F(14)};
        meter(m, 0, 0);
        if (contrast)
            meter(m, (float)used, ink.text);
        else // The bar warms up as the drive fills.
            gfxRoundSweep((Box){m.l, m.t, m.l + max(F(6), wide(m) * (float)used), m.b}, F(3), ink.violet,
                          blend(ink.violet, ink.ember, (float)(used * used)));
    }
}
static void drawHome(Box win) {
    float w = wide(win), h = tall(win);
    int low = h < F(660);
    float y = low ? F(56) : max(F(84), h * .17f), first = y + F(low ? 88 : 104);
    if (!testing && y < F(108))
        first += F(108) - y, y = F(108);
    // The far ridge follows the first row of drives, so the sun always stands clear above it.
    scene(&homeScene, win, w > F(900) ? .76f : .82f, .92f, (first + F(26)) / h);
    float side = max(F(32), (w - F(980)) / 2), l = side, r = w - side;
    driveColumns = r - l > F(620) ? 2 : 1;
    int rows = (driveCount + driveColumns - 1) / driveColumns;
    float ch = F(92), gap = F(12), foot = F(118);
    text((Box){l, y, r, y + F(46)}, L"What is filling your disk?", type.head, ink.text, TEXT_LEFT);
    text((Box){l, y + F(48), r, y + F(72)}, L"Pick a drive to scan, or browse to a folder for a quicker look.",
         type.body, contrast ? ink.text : 0xffe4dcf5, TEXT_LEFT);
    int fit = max(1, (int)((h - foot - first + gap) / (ch + gap)));
    driveTop = max(0, min(driveTop, rows - fit));
    if (selected >= 0 && selected / driveColumns < driveTop)
        driveTop = selected / driveColumns;
    if (selected >= 0 && selected / driveColumns >= driveTop + fit)
        driveTop = selected / driveColumns - fit + 1;
    float cw = (r - l - gap * (driveColumns - 1)) / driveColumns;
    Zone *z = zone(KEY(K_LIST, 1), (Box){l, first, r, first + min(rows, fit) * (ch + gap)}, L"Drives", AS_LIST);
    z->tab = driveCount > 0;
    for (int i = driveTop * driveColumns; i < min(driveCount, (driveTop + fit) * driveColumns); i++) {
        float x = l + (i % driveColumns) * (cw + gap), t = first + (i / driveColumns - driveTop) * (ch + gap);
        Box b = {x, t, x + cw, t + ch};
        drawDrive(i, b);
        if (focused(KEY(K_LIST, 1)) && i == selected)
            ring(grow4(b, F(4), F(4)), F(15));
    }
    y = first + min(rows, fit) * (ch + gap) + F(6);
    if (!driveCount) {
        text((Box){l, first, r, first + F(30)}, L"No local drives found. Browse to a folder instead.", type.body, ink.text, TEXT_LEFT);
        y = first + F(44);
    }
    WCHAR s[80] = L"Scan";
    if (selected >= 0)
        swprintf(s, len(s), drives[selected].saved >= 0 ? L"Open drive %c:" : L"Scan drive %c:", drives[selected].root[0]);
    float bw = F(160);
    if (selected >= 0)
        button(KEY(K_CMD, CMD_SCAN_DRIVE), (Box){l, y, l + bw, y + F(42)}, L"\xe721", keep(s), PRIMARY, -1, 0);
    else
        bw = -F(12);
    button(KEY(K_CMD, CMD_BROWSE), (Box){l + bw + F(12), y, l + bw + F(172), y + F(42)}, L"\xe838", L"Browse folder", SOLID, -1, 0);
    if (db.n && !busy)
        button(KEY(K_CMD, CMD_BACK), (Box){l + bw + F(184), y, l + bw + F(354), y + F(42)}, L"\xe72b", L"Back to results", SOLID, -1, 0);
    Box saved = {r - F(150), y, r, y + F(42)};
    button(KEY(K_CMD, CMD_SAVED), saved, L"\xe81c", keepingNow == KEEP_ON ? L"Saved scans: on" : L"Saved scans: off", GHOST, -1, 0);
    if (rows > fit && saved.l - l - bw > F(500))
        text((Box){l, y, saved.l - F(10), y + F(42)}, L"Scroll for more drives", type.fine, ink.soft, TEXT_RIGHT);
    Box line = {l, y + F(48), r, y + F(72)};
    if (*note) {
        float nw = gfxWidth(note, -1, type.body) + F(40);
        gfxRound((Box){l, line.t + F(2), min(r, l + nw), line.b + F(6)}, F(8), contrast ? ink.night : 0xff3a1a2c);
        glyph(l + F(17), (line.t + line.b) / 2 + F(4), L"\xe7ba", type.icon, ink.ember);
        text((Box){l + F(32), line.t + F(2), r, line.b + F(6)}, note, type.body, ink.text, TEXT_LEFT);
        zone(KEY(K_FACT, 9), line, note, AS_TEXT);
    } else
        text(line, keepingNow == KEEP_ON ? L"Luma only reads names, sizes and dates, and keeps scans in your own app data. Nothing about your files leaves this PC."
                   : keepingNow == KEEP_OFF ? L"Luma only reads names, sizes and dates. Nothing about your files leaves this PC and nothing is saved."
                   : L"Luma only reads names, sizes and dates. Nothing about your files leaves this PC. After the first scan it asks before saving anything.", type.fine,
             contrast ? ink.text : 0xffcfc6e6, TEXT_LEFT);
}
static void moveDrive(int vk) {
    int step = vk == VK_LEFT ? -1 : vk == VK_RIGHT ? 1 : vk == VK_UP ? -driveColumns : driveColumns;
    int to = selected + step;
    if (to < 0 || to >= driveCount)
        return;
    selected = to;
    *note = 0;
    announce(KEY(K_DRIVE, to));
    redraw();
}
