// What the user sees of updates: the question, a quiet button when there is something new, and one dialog for the rest.
static int otherLuma(void) {
    for (HWND h = NULL; (h = FindWindowExW(NULL, h, windowClass, NULL));)
        if (h != app)
            return 1;
    return 0;
}
// What has to end before Luma may be replaced. NULL when nothing is in the way.
static const WCHAR *waitsFor(void) {
    if (sweepHolds())
        return L"the cleanup to finish";
    if (fellHolds())
        return L"the worktrees to be removed";
    if (acting || batch.ids)
        return L"the deletion to finish";
    if (refreshing || (busy && job.scan) || rescan)
        return L"the scan to finish";
    if (busy || queued)
        return L"the search to finish";
    if (saver && WaitForSingleObject(saver, 0) == WAIT_TIMEOUT)
        return L"the scan to be saved";
    if (otherLuma())
        return L"the other Luma window. Please close it";
    return NULL;
}
static int updateBusy(void) { return up.state == UP_GETS || up.state == UP_PROVES || up.state == UP_HOLDS || up.state == UP_STARTS; }
static int offering(void) { return up.state == UP_OFFER && !up.later; }
static void updateItems(void) {
    pop.count = 0;
    switch (up.state) {
    case UP_CHECKS:
    case UP_GETS:
    case UP_PROVES:
    case UP_HOLDS:
        addItem(CMD_UPDATE_CANCEL, 0, NULL, L"Cancel", NULL);
        break;
    case UP_OFFER:
        addItem(CMD_UPDATE_GET, 0, NULL, L"Update now", NULL);
        addItem(CMD_UPDATE_LATER, 0, NULL, L"Later", NULL);
        addItem(CMD_UPDATE_SKIP, 0, NULL, L"Skip this version", NULL);
        break;
    case UP_CURRENT:
        addItem(CMD_UPDATE_LATER, 0, NULL, L"Close", NULL);
        addItem(CMD_UPDATES, 0, NULL, L"Settings...", NULL);
        break;
    case UP_FAILED:
        addItem(CMD_UPDATE_LATER, 0, NULL, L"Close", NULL);
        if (up.fail != F_FOLDER)
            addItem(CMD_UPDATE_CHECK, 0, NULL, L"Try again", NULL);
        addItem(CMD_UPDATE_PAGE, 0, NULL, L"Open download page", NULL);
    }
    pop.cur = pop.count ? 0 : -1;
}
static void setUpdate(int to) {
    up.state = to;
    up.scroll = 0;
    if (pop.kind == P_UPDATE) {
        updateItems();
        announce(KEY(K_POPUP, 0));
    }
    redraw();
}
static void showUpdate(void) {
    openPopup(P_UPDATE, (Box){0});
    updateItems();
    announce(KEY(K_POPUP, 0));
}
static int startUpdate(LPTHREAD_START_ROUTINE work_, void *arg) {
    if (up.thread)
        CloseHandle(up.thread);
    if (!up.cancel)
        up.cancel = CreateEventW(NULL, TRUE, FALSE, NULL), up.go = CreateEventW(NULL, TRUE, FALSE, NULL);
    ResetEvent(up.cancel);
    ResetEvent(up.go);
    up.thread = CreateThread(NULL, 0, work_, arg, 0, NULL);
    return up.thread != NULL;
}
static int updateRuns(void) { return up.thread && WaitForSingleObject(up.thread, 0) == WAIT_TIMEOUT; }
static void checkForUpdates(int quiet) {
    if (updateBusy() || (quiet && (updateRuns() || up.state != UP_IDLE)))
        return;
    if (!quiet) {
        up.quiet = up.later = 0;
        if (up.state == UP_CHECKS && updateRuns()) { // The daily check is under way. Show it instead of asking twice.
            showUpdate();
            return;
        }
        if (updateRuns() && WaitForSingleObject(up.thread, 2000)) // A cancelled one is about to end.
            return;
    }
    up.quiet = quiet;
    up.state = UP_CHECKS;
    up.fail = F_NONE;
    if (!startUpdate(checkWork, quiet ? &up : NULL)) {
        up.state = UP_FAILED;
        up.fail = F_OFFLINE;
    }
    if (!quiet)
        showUpdate();
}
static void getUpdate(void) {
    if (up.state != UP_OFFER || (updateRuns() && WaitForSingleObject(up.thread, 2000)))
        return;
    up.got = 0;
    up.phase = UP_GETS;
    up.why = NULL;
    setUpdate(UP_GETS);
    SetTimer(app, 11, 100, NULL);
    if (!startUpdate(getWork, NULL)) {
        up.fail = F_START;
        setUpdate(UP_FAILED);
    }
}
// Where the new version should continue.
static void noteResume(void) {
    WCHAR s[120];
    WINDOWPLACEMENT w = {.length = sizeof w};
    GetWindowPlacement(app, &w);
    RECT r = w.rcNormalPosition;
    free(resumeAt);
    resumeAt = calloc(2 * CAP + 200, sizeof(WCHAR));
    if (!resumeAt)
        return;
    swprintf(s, len(s), L"%d,%d,%ld,%ld,%ld,%ld", view, IsZoomed(app) != 0, r.left, r.top, r.right, r.bottom);
    quoteTo(resumeAt, L"--at");
    quoteTo(resumeAt, s);
    if (!page && db.n)
        quoteTo(resumeAt, db.root);
}
// While the download is ready and waits, look again every tenth of a second.
static void updateTick(void) {
    if (up.state == UP_HOLDS && !waitsFor()) {
        noteResume();
        setUpdate(UP_STARTS);
        SetEvent(up.go);
    }
    if (!updateBusy())
        KillTimer(app, 11);
    redraw();
}
static void updated(int to, int fail) {
    if (up.state == UP_CHECKS) {
        if (to == UP_OFFER) {
            Choice c;
            readChoice(&c);
            memcpy(&up.offer, &up.next, sizeof up.offer);
            if (up.quiet && !newer(up.offer.is, c.skip))
                to = UP_IDLE;
        } else if (up.quiet) // The daily check keeps its troubles to itself.
            to = UP_IDLE;
        if (to == UP_FAILED && fail == F_CANCELLED && !(pop.kind == P_UPDATE))
            to = UP_IDLE;
        up.fail = fail;
        setUpdate(to);
        if (to == UP_OFFER && pop.kind != P_UPDATE)
            announce(KEY(K_CMD, CMD_UPDATE_SHOW));
        return;
    }
    if (!updateBusy())
        return;
    if (to == UP_LEAVES) { // The new version is ready and waits for this one to go.
        DestroyWindow(app);
        return;
    }
    if (to == UP_FAILED) {
        up.fail = fail;
        KillTimer(app, 11);
    }
    setUpdate(to);
}
static void stopUpdate(void) { // Esc or Cancel.
    if (up.state == UP_CHECKS || (updateBusy() && up.state != UP_STARTS))
        SetEvent(up.cancel);
}
static void endUpdate(void) { // The dialog closes.
    if (up.state == UP_OFFER)
        up.later = 1;
    else
        up.state = UP_IDLE;
}
static void finishUpdate(void) { // Luma closes. A check just ends with it. A download takes its file along.
    if (updateBusy() && updateRuns()) {
        SetEvent(up.cancel);
        WaitForSingleObject(up.thread, 3000);
    }
    if (taking.homeless)
        swapNow() ? settled_() : (void)0;
}
static void chooseUpdates(int on_) {
    Choice c;
    if (!on_)
        InterlockedExchange(&updatesOff, 1);
    HANDLE m = lockUpdate(2000);
    readChoice(&c);
    c.check = on_ ? KEEP_ON : KEEP_OFF;
    int ok = m && writeChoice(&c);
    if (m)
        unlockHome(m);
    if (ok)
        InterlockedExchange(&updatesOff, 0);
    if (!ok)
        notice(L"This choice could not be stored", on_ ? L"The settings file cannot be written, so Luma does not look for new versions by itself. You can still press \x201c" L"Check for updates\x201d."
               : L"This window looks for no new versions by itself. But the settings file cannot be written, so the daily check may be on again after a restart. Try again later.");
    else if (on_) {
        say(L"Luma looks for a new version once a day.");
        checkForUpdates(1);
    } else
        say(L"Luma looks for new versions only when you ask it to.");
}
static void skipUpdate(void) {
    Choice c;
    HANDLE m = lockUpdate(2000);
    int was = updatesOff;
    updatesOff = 0; // Read what the file says, so that skipping does not change it.
    readChoice(&c);
    updatesOff = was;
    c.skip = up.offer.is;
    int ok = m && writeChoice(&c);
    if (m)
        unlockHome(m);
    closePopup();
    up.state = UP_IDLE;
    say(ok ? L"Skipped. Luma mentions the next version again." : L"This could not be stored, so Luma may mention this version again.");
}
static const WCHAR contacts[] = L"It asks GitHub, where Luma is published. GitHub sees your IP address, as with any download. Luma sends nothing about your files or this PC.";
static void openUpdates(void) {
    Choice c;
    WCHAR v[24];
    readChoice(&c);
    int on_ = c.check == KEEP_ON;
    if (updateBusy())
        return;
    openPopup(P_NOTICE, (Box){0});
    wcscpy(pop.title, on_ ? L"Luma looks for updates once a day" : L"Luma looks for updates only when you ask");
    swprintf(pop.body, len(pop.body), L"You have version %ls. %ls\n\n%ls", versionText(up.own, v),
             on_ ? L"After a start, at most once a day, Luma checks for a new version. It never downloads or installs anything without your click."
                 : L"Without your click Luma contacts nobody.", contacts);
    *pop.note = 0;
    addItem(CMD_NO, 0, NULL, L"Close", NULL);
    addItem(CMD_UPDATE_CHECK, 0, NULL, L"Check now", NULL);
    addItem(on_ ? CMD_UPDATES_OFF : CMD_UPDATES_ON, 0, NULL, on_ ? L"Turn off" : L"Check once a day", NULL);
    pop.cur = 0;
    announce(KEY(K_ITEM, 0));
}
// Asked once, in a session that asked nothing else, when results are on screen and nothing is going on.
static void askForUpdates(void) {
    openPopup(P_NOTICE, (Box){0});
    wcscpy(pop.title, L"Look for new versions once a day?");
    swprintf(pop.body, len(pop.body), L"After it starts, Luma can check whether there is a newer version. It never downloads or installs anything without your click.\n\n%ls\n\n"
             L"If you say no, Luma contacts nobody, unless you press \x201c" L"Check for updates\x201d.", contacts);
    wcscpy(pop.note, L"You can change this at any time: press Ctrl+K and type \x201cupdates\x201d.");
    addItem(CMD_UPDATES_ON, 0, NULL, L"Yes, once a day", NULL);
    addItem(CMD_UPDATES_OFF, 0, NULL, L"No", NULL);
    pop.cur = -1; // As with saved scans, a key meant for something else must not answer.
    pop.answer = CMD_UPDATES_OFF; // Closing it without an answer is a no.
    up.asked = 1;
    announce(KEY(K_POPUP, 0));
}
// Runs every second or two from the start until there is nothing left to do. Never while anything waits for it.
static void housekeeping(void) {
    static int tidied, daily, settle;
    if (!tidied) {
        HANDLE m = taking.homeless ? NULL : lockUpdate(0);
        if (m) {
            clearLeftover();
            unlockHome(m);
        }
        tidied = 1;
    }
    if (taking.homeless) {
        if (swapNow()) {
            settled_();
            say(L"The new version has taken its place.");
        }
        return;
    }
    if (!daily) {
        Choice c;
        readChoice(&c);
        daily = c.check == NOT_ASKED ? 2 : 1;
        if (c.check == KEEP_ON)
            checkForUpdates(1);
    }
    if (daily == 2) {
        if (savingAsked) // One question per session is enough.
            daily = 1;
        else if (!page && db.n && !unsettled() && !refreshing && !waiting && !GetWindowTextLengthW(edit) && !updateBusy()) {
            if (++settle < 2)
                return;
            daily = 1;
            if (keeping() != NOT_ASKED) // The question about saved scans goes first.
                askForUpdates();
        } else
            settle = 0;
    }
    if (daily == 1)
        KillTimer(app, 10);
}

static void updateWords(WCHAR *title, WCHAR *body, int cap) {
    WCHAR v[24], own[24], a[40], b[40];
    versionText(up.offer.is, v);
    versionText(up.own, own);
    bytes(up.offer.size, b);
    switch (up.state) {
    case UP_CHECKS:
        wcscpy(title, L"Checking for updates");
        swprintf(body, cap, L"Asking GitHub for the latest version.");
        break;
    case UP_CURRENT:
        wcscpy(title, L"Luma is up to date");
        if (newer(up.own, up.next.is) > 0)
            swprintf(body, cap, L"You have version %ls. The latest release is %ls.", own, versionText(up.next.is, v));
        else
            swprintf(body, cap, L"You have version %ls, the latest release.", own);
        break;
    case UP_OFFER:
        swprintf(title, 160, L"Luma %ls is available", v);
        swprintf(body, cap, L"You have version %ls. The download is %ls. Luma then restarts and opens this place again. Your settings and saved scans stay.", own, b);
        break;
    case UP_GETS:
        swprintf(title, 160, L"Downloading Luma %ls", v);
        bytes((Q)up.got, a);
        swprintf(body, cap, L"%ls of %ls", a, b);
        break;
    case UP_PROVES:
        wcscpy(title, L"Checking the download");
        swprintf(body, cap, L"Luma compares it with the checksums of the release.");
        break;
    case UP_HOLDS: {
        const WCHAR *for_ = waitsFor();
        swprintf(title, 160, L"Luma %ls is ready", v);
        swprintf(body, cap, for_ ? L"Waiting for %ls. The update goes on by itself after that." : L"Starting.", for_);
        break;
    }
    case UP_STARTS:
        swprintf(title, 160, L"Starting Luma %ls", v);
        swprintf(body, cap, L"This window closes when the new version is ready. If it does not start, this one stays.");
        break;
    case UP_FAILED: {
        static const WCHAR *const says[][2] = {
            [F_OFFLINE] = {L"GitHub cannot be reached", L"Check the internet connection and try again."},
            [F_TIMEOUT] = {L"GitHub did not answer in time", L"The connection may be slow. Try again later."},
            [F_UNSAFE] = {L"The connection is not safe", L"Windows could not confirm that this is GitHub, or the answer led somewhere else. Luma stopped there."},
            [F_LIMIT] = {L"GitHub asks to wait", L"Too many requests came from your internet address. Try again in about an hour."},
            [F_SERVER] = {L"GitHub has a problem", L"It answered with an error. Try again later."},
            [F_NORELEASE] = {L"No release found", L"GitHub names no finished release at the moment."},
            [F_ANSWER] = {L"The answer cannot be used", L"Luma could not read what GitHub sent, so it offers nothing."},
            [F_FILES] = {L"The release is not complete", L"A file is missing or not described as it should be. Try again later."},
            [F_CANCELLED] = {L"Update cancelled", L""},
            [F_SPACE] = {L"Not enough space", L"The drive that holds Luma is full. Free some space and try again."},
            [F_FOLDER] = {L"Luma cannot write to its folder", L"The new version belongs where this one is, but your account may not change that folder. Luma does not ask for admin rights. "
                                                             L"You can download the new version yourself, or move Luma to a folder of your own."},
            [F_CUT] = {L"The download broke off", L"The connection ended too early. Try again."},
            [F_SUM] = {L"The download is not the right file", L"Its size or checksum is not the one of the release. Luma removed it without starting it."},
            [F_VERIFY] = {L"The download is not the right file", L"Luma removed it without starting it."},
            [F_START] = {L"The new version did not start", L"Luma removed it. This version goes on as before."},
            [F_TWO] = {L"Another Luma window is updating", L"Let it finish first."},
            [F_SETTINGS] = {L"Luma cannot write its settings", L"Without them it could not clean up after an interrupted update, so it does not begin one."},
        };
        wcscpy(title, says[up.fail][0]);
        int n = swprintf(body, cap, L"%ls", says[up.fail][1]);
        if (up.fail == F_VERIFY && up.why)
            n += swprintf(body + n, cap - n, L" %ls", up.why);
        swprintf(body + n, cap - n, L"%lsNothing was changed. You have version %ls.", n ? L" " : L"", own);
        break;
    }
    default:
        *title = *body = 0;
    }
}
static void drawUpdate(Box win) {
    WCHAR title[160], body[700], all[900];
    updateWords(title, body, len(body));
    int offer = up.state == UP_OFFER && *up.offer.notes;
    float w = min(F(offer ? 640 : 560), wide(win) - F(40)), pad = F(26), x = (win.l + win.r - w) / 2;
    float words_ = gfxWrap(body, -1, (Box){0, 0, w - 2 * pad, 0}, type.body, 0, 0);
    float list = 0, inner = w - 2 * pad - F(36);
    if (offer) {
        up.all = gfxWrap(up.offer.notes, -1, (Box){0, 0, inner, 0}, type.body, 0, 0) + F(24);
        list = max(F(60), min(up.all, min(F(300), tall(win) - F(260) - words_)));
    }
    float extra = offer ? list + F(44) : up.state == UP_GETS ? F(26) : 0;
    float h = F(66) + words_ + extra + F(84), y = max(F(12), (win.b - h) * .40f);
    pop.box = (Box){x, y, x + w, y + h};
    sheet(pop.box, F(14));
    swprintf(all, len(all), L"%ls. %ls", title, body);
    zone(KEY(K_POPUP, 0), pop.box, keep(all), AS_DIALOG);
    text((Box){x + pad, y + F(18), x + w - pad, y + F(54)}, title, type.figure, ink.text, TEXT_LEFT);
    gfxWrap(body, -1, (Box){x + pad, y + F(64), x + w - pad, 0}, type.body, ink.text, 1);
    float at_ = y + F(64) + words_ + F(14);
    if (up.state == UP_GETS)
        meter((Box){x + pad, at_, x + w - pad, at_ + F(8)}, up.offer.size ? (float)((double)up.got / up.offer.size) : 0, ink.sun);
    if (offer) {
        text((Box){x + pad, at_, x + w - pad, at_ + F(22)}, L"What is new, in the words of the release page", type.fineStrong, ink.dim, TEXT_LEFT);
        Box v = {x + pad, at_ + F(26), x + w - pad, at_ + F(26) + list};
        gfxRound(v, F(8), ink.field);
        if (contrast)
            gfxOutline(v, F(8), 1, ink.line);
        up.scroll = max(0, min(up.scroll, up.all - list));
        gfxPushClip(v);
        gfxWrap(up.offer.notes, -1, (Box){v.l + F(16), v.t + F(12) - up.scroll, v.l + F(16) + inner, 0}, type.body, ink.soft, 1);
        gfxPopClip();
        zone(KEY(K_FACT, 7), v, up.offer.notes, AS_TEXT);
        if (up.all > list) {
            float bar = max(F(24), list * list / up.all), t = v.t + (list - bar) * up.scroll / (up.all - list);
            gfxRound((Box){v.r - F(7), t, v.r - F(3), t + bar}, F(2), contrast ? ink.text : 0xff5a5088);
        }
    }
    float right = x + w - pad, by = pop.box.b - F(60);
    for (int i = 0; i < pop.count; i++) {
        Item *it = pop.item + i;
        float bw = max(F(96), gfxWidth(it->label, -1, type.strong) + F(40));
        Box b = {right - bw, by, right, by + F(38)};
        button(KEY(K_ITEM, i), b, NULL, it->label, it->cmd == CMD_UPDATE_GET ? PRIMARY : i ? PLAIN : SOLID, -1, 0);
        if (pop.cur == i && keyboardUsed)
            ring(grow4(b, F(3), F(3)), F(10));
        right -= bw + F(12);
    }
}
static void scrollUpdate(float by) {
    up.scroll = max(0, up.scroll + by);
    redraw();
}
static int updateKey(int vk, int mods) {
    float line = F(40);
    if (vk == VK_ESCAPE)
        cancelPopup();
    else if (vk == VK_UP || vk == VK_DOWN)
        scrollUpdate(vk == VK_UP ? -line : line);
    else if (vk == VK_PRIOR || vk == VK_NEXT)
        scrollUpdate(vk == VK_PRIOR ? -5 * line : 5 * line);
    else if (vk == VK_TAB || vk == VK_LEFT || vk == VK_RIGHT)
        movePopup(vk == VK_LEFT || (vk == VK_TAB && !(mods & 2)) ? 1 : -1);
    else if ((vk == VK_RETURN || vk == VK_SPACE) && usable(pop.cur))
        runItem(pop.cur);
    return 1;
}
// On the start screen: the button that checks. Anywhere: the button that says there is something new. Returns its left edge.
static float drawOffer(Box win) {
    WCHAR s[60], v[24];
    float right = win.r - F(150);
    if (page > 1 || (!offering() && page != 1))
        return right;
    if (offering())
        swprintf(s, len(s), L"Update to %ls", versionText(up.offer.is, v));
    else
        wcscpy(s, L"Check for updates");
    float w = gfxWidth(s, -1, type.strong) + F(48);
    button(KEY(K_CMD, offering() ? CMD_UPDATE_SHOW : CMD_UPDATE_CHECK), (Box){right - w, F(8), right, F(40)}, offering() ? L"\xe896" : L"\xe72c", keep(s), offering() ? PRIMARY : SOLID, -1, 0);
    return right - w - F(8);
}
