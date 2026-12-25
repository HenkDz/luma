// The dialog of the Worktrees page. The question, the progress and the results share it, as in Cleanup. "No" is first
// and has the focus. Force delete is a question of its own, and its button stays off until the user has agreed.
enum { FELL_NO, FELL_YES, FELL_TICKS };
static const WCHAR *goLabel(void) {
    static WCHAR s[60];
    U n = 0;
    for (U i = 0; i < fell.n; i++)
        n += !fell.cut[i].own || fell.cut[i].chosen;
    if (fell.kind == AX_SLIM)
        return L"Move to Recycle Bin";
    swprintf(s, len(s), fell.kind == AX_FORCE ? L"Force delete %u" : fell.kind == AX_TIDY ? L"Drop %u" : L"Remove %u", n);
    return s;
}
static void fellItems(void) {
    int cur = pop.cur;
    pop.count = 0;
    if (fell.phase == S_REVIEW) {
        addItem(CMD_FELL_END, 0, NULL, L"No, keep everything", NULL);
        Item *go = addItem(CMD_FELL_GO, 0, NULL, goLabel(), NULL);
        go->off = !mayGo();
        go->danger = fell.kind == AX_FORCE;
        if (needsWord())
            addItem(CMD_FELL_AGREE, 0, NULL, fell.kind == AX_FORCE ? L"I understand that these files are deleted for good. They do not go to the Recycle Bin." : L"I understand that the commits named above are lost.", NULL)->check = (BYTE)fell.agreed;
        for (U i = 0; i < fell.n; i++) {
            WCHAR why[240], label[260];
            if (!fell.cut[i].own)
                continue;
            whyTree(fell.cut[i].of, why, len(why));
            swprintf(label, len(label), L"Delete it although: %.200ls", why);
            addItem(CMD_FELL_OWN, i, NULL, label, NULL)->check = fell.cut[i].chosen;
        }
        pop.cur = cur > 0 && cur < pop.count && !pop.item[cur].off ? cur : 0;
        return;
    }
    if (fell.phase == S_RUNS)
        addItem(CMD_FELL_STOP, 0, NULL, L"Stop", NULL)->off = fell.stop_ != 0;
    else {
        addItem(CMD_FELL_END, 0, NULL, L"Done", NULL);
        if (fell.again)
            addItem(CMD_FELL_AGAIN, 0, NULL, L"Look at it again...", NULL);
    }
    pop.cur = 0;
}
static void openFell(int kind, Tree *only) {
    if (busy || page || modal() || acting || sweep.phase || fell.phase)
        return;
    const WCHAR *bad = gladeBlocked();
    if (!bad)
        bad = prepareFell(kind, only);
    if (bad) {
        endFell();
        say(bad);
        return;
    }
    openPopup(P_FELL, (Box){0});
    fellItems();
    announce(KEY(K_ITEM, 0));
}
static void startFell(void) {
    if (fell.phase != S_REVIEW || !mayGo())
        return;
    const WCHAR *bad = busy ? L"Luma is still working on the list." : gladeBlocked();
    if (bad) {
        closePopup();
        say(bad);
        return;
    }
    stopSaver();
    fell.phase = S_RUNS;
    fell.scroll = 0;
    fellItems();
    HANDLE h = CreateThread(NULL, 0, runFell, NULL, 0, NULL);
    if (h)
        CloseHandle(h);
    else {
        fell.phase = S_REVIEW;
        closePopup();
        say(L"Could not start. Nothing was changed.");
    }
    redraw();
}
static void takeFresh(Tree *t, Tree *fresh) { // What was just seen replaces what was seen before.
    if (!fresh->path)
        return;
    Tree old = *t;
    fresh->ready = 1;
    fresh->ticked = old.ticked && wayOf(fresh);
    fresh->dropped = old.dropped;
    *t = *fresh;
    *fresh = old;
}
static void fellDone(void) {
    U *ids = malloc((2ull * fell.n + 1) * 4), n = 0, partly = 0, done = 0;
    Q outside = 0; // What the scan does not know, such as a worktree on another drive.
    for (U i = 0; i < fell.n && fell.kind != AX_TIDY; i++) {
        const Cut *c = fell.cut + i;
        if (fell.many)
            c->of->ticked = 0; // The tick was for this. Left on, it would point at Force delete.
        if (c->state == X_DONE && idOfPath(c->name) == ALL)
            outside += fell.kind == AX_SLIM ? c->of->part[c->part].disk : c->of->disk;
    }
    fell.again = 0;
    for (U i = 0; i < fell.n; i++) {
        Cut *c = fell.cut + i;
        U id = c->state == X_DONE && fell.kind != AX_TIDY ? idOfPath(c->name) : ALL;
        if (ids && id != ALL)
            ids[n++] = id;
        id = c->state == X_DONE && fell.kind != AX_SLIM && c->of->admin ? idOfPath(c->of->admin) : ALL; // Git's record of it is gone as well.
        if (ids && id != ALL)
            ids[n++] = id;
        done += c->state == X_DONE;
        partly |= c->state == X_FAILED;
        fell.again |= c->state == X_CHANGED && !fell.stop_;
        if (c->state == X_DONE && fell.kind != AX_SLIM)
            c->of->dropped = 1, c->of->ticked = 0;
        else if (c->looked)
            takeFresh(c->of, &c->fresh);
    }
    for (U i = 0; i < fell.redos; i++)
        takeFresh(fell.redo[i].of, &fell.redo[i].fresh);
    fell.frees = fell.stays = 0;
    if (n) {
        n = reduceSelection(ids, n);
        fell.frees = reclaim(ids, n, &fell.stays);
    }
    fell.frees += outside;
    int ok = !n || forgetItems(ids, n);
    free(ids);
    fell.phase = S_DONE;
    fell.scroll = fell.width = 0;
    int closes = fell.closing;
    if (pop.kind == P_FELL) {
        fellItems();
        announce(KEY(K_ITEM, 0));
    } else
        endFell();
    listGlade();
    showTree();
    if (!chosenTree())
        glade.sel = 0;
    if (n && ok) {
        request(0);
        afterRemoval();
    }
    if (partly || !ok)
        renewSoon();
    if (closes)
        PostMessageW(app, WM_CLOSE, 0, 0);
    redraw();
}
static void fellAgain(void) { // Something had changed. The same question once more, with what is there now.
    int kind = fell.kind;
    for (U i = 0; i < grove.n; i++)
        grove.tree[i].ticked = 0;
    const Tree *only = NULL;
    for (U i = 0; i < fell.n; i++)
        if (fell.cut[i].state == X_CHANGED || fell.cut[i].state == X_WAITS) {
            Tree *t = fell.cut[i].of;
            t->ticked = !t->dropped && wayOf(t);
            only = only ? only : t;
        }
    if (only)
        glade.sel = (U)(only - grove.tree) + 1, listGlade(), showGladeRow(), showTree();
    closePopup();
    tallyTrees();
    openFell(kind, NULL);
}
static void fellTitle(WCHAR *title, WCHAR *body, int cap) {
    WCHAR a[40], b[40];
    U done[5] = {0};
    int k = fell.kind, n;
    for (U i = 0; i < fell.n; i++)
        done[fell.cut[i].state]++;
    bytes(fell.frees, a);
    bytes(fell.stays, b);
    if (fell.phase == S_REVIEW) {
        static const WCHAR *one[] = {L"Remove 1 worktree?", L"Force delete 1 worktree?", L"Slim this worktree?", L"Drop 1 entry of a folder that is gone?"};
        static const WCHAR *more_[] = {L"Remove %u worktrees?", L"Force delete %u worktrees?", L"Slim this worktree?", L"Drop %u entries of folders that are gone?"};
        swprintf(title, 160, fell.n == 1 ? one[k] : more_[k], fell.n);
        U trees = slimCount(X_WAITS, 1), folders = slimCount(X_WAITS, 0), stay = slimCount(X_SKIPPED, 1);
        if (fell.many)
            swprintf(title, 160, trees == 1 ? L"Slim 1 worktree?" : trees ? L"Slim %u worktrees?" : L"None of these can be slimmed now", trees);
        if (k == AX_REMOVE)
            n = swprintf(body, cap, L"Git deletes these folders and keeps their branches. Frees %ls. They do not go to the Recycle Bin.", a);
        else if (k == AX_FORCE)
            n = swprintf(body, cap, L"Everything in these folders is deleted for good, also what is listed below. Frees %ls.", a);
        else if (fell.many && !trees)
            n = swprintf(body, cap, L"The reason stands below each one.");
        else if (fell.many) {
            n = swprintf(body, cap, folders == 1 ? L"Moves %u folder that a tool can make again to the Recycle Bin. Frees %ls once you empty it. Everything else in the worktrees stays." : L"Moves %u folders that a tool can make again to the Recycle Bin. Frees %ls once you empty it. Everything else in the worktrees stays.", folders, a);
            if (stay)
                n += swprintf(body + n, cap - n, L" %u ticked %ls left alone. The end of the list says why.", stay, stay == 1 ? L"one is" : L"ones are");
        } else if (k == AX_SLIM)
            n = swprintf(body, cap, L"Moves only what a tool can make again to the Recycle Bin. Frees %ls once you empty it.", a);
        else
            n = swprintf(body, cap, L"Git still lists these worktrees although their folders are gone. Only the entries go, no file. One on a drive that is not connected is not among them.");
        if (fell.stays && k != AX_TIDY)
            n += swprintf(body + n, cap - n, L" %ls more stays, because other names of the same files remain.", b);
        if (fell.ways)
            n += swprintf(body + n, cap - n, k == AX_FORCE ? L" %u other ticked can go without force and stay for now." : L" %u other ticked need Force delete and stay.", fell.ways);
        swprintf(body + n, cap - n, k == AX_FORCE ? L" Luma looks at each one again right before it goes, stops when anything has changed, and never closes a program." : k == AX_TIDY ? L"" : L" Luma looks at each one again right before it goes and skips what has changed or is in use.");
    } else if (fell.phase == S_RUNS) {
        swprintf(title, 160, L"Checking %u of %u", min((U)fell.at + 1, fell.n), fell.n);
        lstrcpynW(body, fell.stop_ ? L"Stopping after this one." : L"Each one is checked right before it goes. Stop keeps the rest.", cap);
    } else {
        static const WCHAR *verbs[] = {L"Removed", L"Deleted", L"Moved", L"Dropped"};
        swprintf(title, 160, done[X_DONE] == fell.n ? L"%ls %u" : L"%ls %u of %u", verbs[k], done[X_DONE], fell.n);
        n = !done[X_DONE] ? swprintf(body, cap, L"Nothing was changed.") : k == AX_TIDY ? swprintf(body, cap, L"Git no longer lists them.") : swprintf(body, cap, k == AX_SLIM ? L"%ls comes back once you empty the Recycle Bin." : L"%ls came back.", a);
        if (fell.many) {
            U trees = slimCount(X_DONE, 1);
            swprintf(title, 160, trees == 1 ? L"Slimmed 1 worktree" : trees ? L"Slimmed %u worktrees" : L"Nothing was moved", trees);
            if (done[X_DONE])
                n = swprintf(body, cap, done[X_DONE] == 1 ? L"Moved %u folder. %ls comes back once you empty the Recycle Bin." : L"Moved %u folders. %ls comes back once you empty the Recycle Bin.", done[X_DONE], a);
        }
        if (done[X_CHANGED])
            n += swprintf(body + n, cap - n, L" %u had changed after it was shown and stays%ls.", done[X_CHANGED], fell.kind == AX_FORCE ? L", so Luma stopped there" : L"");
        if (done[X_SKIPPED])
            n += swprintf(body + n, cap - n, fell.many ? L" %u skipped, with the reason below each." : L" %u skipped.", done[X_SKIPPED]);
        if (done[X_FAILED])
            swprintf(body + n, cap - n, L" %u failed.", done[X_FAILED]);
    }
}
static void scrollFell(float by) {
    fell.scroll = max(0, fell.scroll + by);
    redraw();
}
static void drawChoice(int i, Box b, int lit) { // A line with a tick in front.
    Item *it = pop.item + i;
    Zone *z = zone(KEY(K_ITEM, i), b, it->label, AS_TOGGLE);
    z->on = it->check;
    Box tick = {b.l + F(6), (b.t + b.b) / 2 - F(8), b.l + F(22), (b.t + b.b) / 2 + F(8)};
    if (it->check && !contrast)
        gfxRound(tick, F(4), ink.rose);
    gfxOutline(tick, F(4), F(1.5f), contrast ? ink.text : it->check ? ink.rose : ink.soft);
    if (it->check)
        glyph((tick.l + tick.r) / 2, (tick.t + tick.b) / 2, L"\xe73e", type.iconSmall, contrast ? ink.text : ink.onLight);
    text((Box){b.l + F(32), b.t, b.r, b.b}, it->label, lit ? type.strong : type.body, ink.text, TEXT_LEFT);
    if (pop.cur == i)
        ring(b, F(6));
}
static int ownItem(U cut) { // Which item is the tick of this one?
    for (int i = FELL_TICKS; i < pop.count; i++)
        if (pop.item[i].cmd == CMD_FELL_OWN && pop.item[i].arg == cut)
            return i;
    return -1;
}
static const WCHAR *cutLine(const Cut *c, int runs, WCHAR *out, int cap) {
    static const WCHAR *done[] = {L"Removed", L"Deleted", L"Moved to the Recycle Bin", L"Dropped"};
    if (runs)
        return L"Checking...";
    if (c->state == X_DONE)
        swprintf(out, cap, *c->reason ? L"%ls. %ls" : L"%ls", done[fell.kind], c->reason);
    else if (c->state == X_SKIPPED || c->state == X_FAILED || c->state == X_CHANGED)
        swprintf(out, cap, c->state == X_FAILED ? L"Failed. %ls" : L"Kept. %ls", c->reason);
    else if (fell.phase == S_DONE)
        return L"Kept. Luma stopped before it came to this one";
    else
        return c->text;
    return out;
}
static void slideFell(double y) { fell.scroll = (float)y; }
static void drawFell(Box win) {
    float w = min(F(820), wide(win) - F(40)), pad = F(26), x = (win.l + win.r - w) / 2;
    WCHAR title[160], body[900], size[40], all[1300], line_[400];
    fellTitle(title, body, len(body));
    float words_ = gfxWrap(body, -1, (Box){0, 0, w - 2 * pad, 0}, type.body, 0, 0);
    float column_ = w - 2 * pad - F(44) - F(100), room_ = w - 2 * pad - F(60);
    int asks = fell.phase == S_REVIEW, word = asks && needsWord();
    if (fell.width != column_ || !asks) { // Long paths wrap, so every one is readable in full.
        fell.width = column_;
        fell.all = 0;
        for (U i = 0; i < fell.n; i++) {
            Cut *c = fell.cut + i;
            int runs = fell.phase == S_RUNS && (U)fell.at == i && c->state == X_WAITS;
            c->tall = gfxWrap(c->name, -1, (Box){0, 0, column_, 0}, type.body, 0, 0) + gfxWrap(cutLine(c, runs, line_, len(line_)), -1, (Box){0, 0, room_, 0}, type.fine, 0, 0) + F(18) + (asks && c->own ? F(32) : 0);
            fell.all += c->tall;
        }
    }
    float head = F(66) + words_ + F(14), foot = F(word ? 116 : 76), most = tall(win) - F(40) - head - foot, list = min(max(F(80), fell.all), max(F(80), most));
    float h = head + list + foot, y = max(F(12), (win.b - h) * .42f);
    pop.box = (Box){x, y, x + w, y + h};
    sheet(pop.box, F(14));
    swprintf(all, len(all), L"%ls. %ls", title, body);
    zone(KEY(K_POPUP, 0), pop.box, keep(all), AS_DIALOG);
    text((Box){x + pad, y + F(18), x + w - pad, y + F(54)}, title, type.figure, fell.kind == AX_FORCE && asks ? ink.rose : ink.text, TEXT_LEFT);
    gfxWrap(body, -1, (Box){x + pad, y + F(60), x + w - pad, 0}, type.body, ink.soft, 1);
    Box view_ = {x + pad, y + head, x + w - pad, y + head + list};
    gfxRound(view_, F(8), ink.field);
    fell.scroll = max(0, min(fell.scroll, fell.all - list));
    if (asks && pop.cur >= FELL_TICKS && pop.item[pop.cur].cmd == CMD_FELL_OWN && keyboardUsed) { // Bring the tick into sight.
        float above_ = 0;
        for (U i = 0; i < pop.item[pop.cur].arg; i++)
            above_ += fell.cut[i].tall;
        float to = above_ + fell.cut[pop.item[pop.cur].arg].tall;
        fell.scroll = max(min(fell.scroll, above_), to - list);
    }
    gfxPushClip(view_);
    float top = view_.t - fell.scroll;
    for (U i = 0; i < fell.n; i++) {
        Cut *c = fell.cut + i;
        Box r = {view_.l, top, view_.r, top + c->tall};
        top = r.b;
        if (r.b <= view_.t || r.t >= view_.b)
            continue;
        int runs = fell.phase == S_RUNS && (U)fell.at == i && c->state == X_WAITS, own = asks && c->own ? ownItem(i) : -1;
        static const WCHAR *icons[] = {L"\xe8b7", L"\xe73e", L"\xe72a", L"\xe7ba", L"\xe72a"};
        int loses = fell.kind == AX_FORCE || (fell.kind == AX_TIDY && !wcsncmp(c->text, L"WARNING", 7));
        Ink tone = contrast ? ink.text : c->state == X_DONE ? 0xff7fd6a4 : c->state == X_FAILED ? ink.rose : c->state || runs ? ink.sun : loses ? ink.rose : ink.dim;
        glyph(r.l + F(20), r.t + F(17), runs ? L"\xe72c" : icons[c->state], type.icon, tone);
        float down = r.t + F(7) + gfxWrap(c->name, -1, (Box){r.l + F(44), r.t + F(7), r.l + F(44) + column_, 0}, type.body, ink.text, 1);
        Q disk = fell.kind == AX_SLIM ? 0 : c->of->disk;
        if (asks && fell.kind == AX_SLIM)
            disk = c->part == ALL ? 0 : c->of->part[c->part].disk;
        bytes(disk, size);
        if (disk && (asks || fell.kind != AX_SLIM))
            text((Box){r.r - F(100), r.t + F(5), r.r - F(16), r.t + F(26)}, size, type.strong, ink.text, TEXT_RIGHT);
        else
            *size = 0;
        const WCHAR *line = cutLine(c, runs, line_, len(line_));
        gfxWrap(line, -1, (Box){r.l + F(44), down + F(2), r.l + F(44) + room_, 0}, type.fine, c->state || runs ? tone : loses && !contrast ? 0xffffc2cd : ink.soft, 1);
        swprintf(all, len(all), L"%.500ls, %ls. %ls", c->name, size, line);
        zone(KEY(K_FACT, 4000 + min(i, 100000)), (Box){r.l, max(r.t, view_.t), r.r, min(r.b, view_.b)}, keep(all), AS_TEXT);
        if (own >= 0) {
            Box pick_ = {r.l + F(38), r.b - F(34), r.r - F(16), r.b - F(6)};
            int from = zoneCount;
            if (pick_.b > view_.t && pick_.t < view_.b)
                drawChoice(own, pick_, 0);
            clampZones(from, view_);
        }
    }
    gfxPopClip();
    slider(SL_FELL, view_, fell.scroll, list, fell.all, slideFell);
    if (word)
        drawChoice(FELL_TICKS, (Box){x + pad - F(6), view_.b + F(12), x + w - pad, view_.b + F(42)}, 1);
    float right = x + w - pad, by = pop.box.b - F(58);
    for (int i = 0; i < min(pop.count, FELL_TICKS); i++) { // "No" sits on the right, where Enter lands.
        Item *it = pop.item + i;
        float bw = max(F(96), gfxWidth(it->label, -1, type.strong) + F(40));
        Box b = {right - bw, by, right, by + F(38)};
        U key = KEY(K_ITEM, i);
        if (it->danger) {
            zone(key, b, it->label, AS_BUTTON)->off = it->off;
            gfxRound(b, F(8), fade(ink.rose, it->off ? .04f : .10f + .25f * warmth(key)));
            gfxOutline(b, F(8), 1, it->off ? ink.dim : ink.rose);
            text(b, it->label, type.body, it->off ? ink.dim : contrast ? ink.text : 0xffffc2cd, TEXT_CENTER);
        } else
            button(key, b, NULL, it->label, i ? PLAIN : SOLID, -1, it->off);
        if (pop.cur == i && !it->off)
            ring(grow4(b, F(3), F(3)), F(10));
        right -= bw + F(12);
    }
}
static int fellKey(int vk, int mods) {
    float line = F(44);
    if (vk == VK_ESCAPE)
        cancelPopup();
    else if (vk == VK_UP || vk == VK_DOWN)
        scrollFell(vk == VK_UP ? -line : line);
    else if (vk == VK_PRIOR || vk == VK_NEXT)
        scrollFell(vk == VK_PRIOR ? -6 * line : 6 * line);
    else if (vk == VK_HOME || vk == VK_END)
        scrollFell(vk == VK_HOME ? -1e9f : 1e9f);
    else if (vk == VK_TAB || vk == VK_LEFT || vk == VK_RIGHT)
        movePopup(vk == VK_LEFT || (vk == VK_TAB && !(mods & 2)) ? 1 : -1);
    else if ((vk == VK_RETURN || vk == VK_SPACE) && usable(pop.cur) && !(vk == VK_RETURN && pop.cur >= FELL_TICKS)) // Enter answers. Only Space ticks.
        runItem(pop.cur);
    return 1;
}
static void runGlade(U cmd, U arg) {
    int idle = !busy && !page && db.n;
    switch (cmd) {
    case CMD_TREES_AGAIN:
        if (idle && view != V_TREES)
            run(CMD_VIEW_TREES, 0);
        if (idle)
            findTrees();
        break;
    case CMD_TREES_STOP:
        InterlockedExchange(&grove.stop_, 1);
        break;
    case CMD_TREES_SAFE:
        if (view == V_TREES && !fellHolds())
            tickMany(TAKE_SAFE, 1, ALL), sayTrees(L"Selected the safe ones");
        break;
    case CMD_TREES_LOOKS:
        if (view == V_TREES && !fellHolds())
            tickMany(TAKE_LOOK, 1, ALL), sayTrees(L"Selected those under Check first");
        break;
    case CMD_TREES_LEAN:
        if (view == V_TREES && !fellHolds())
            tickMany(TAKE_SLIM, 1, ALL), sayTrees(L"Selected those that can be slimmed");
        break;
    case CMD_TREES_CHOOSE:
        chooseMenu();
        break;
    case CMD_TREES_CLEAR:
        for (U i = 0; i < grove.n && !fellHolds(); i++)
            grove.tree[i].ticked = 0;
        glade.anchor = glade.reach = 0;
        tallyTrees();
        break;
    case CMD_TREES_PICK:
        tickTree(glade.at);
        break;
    case CMD_TREES_GROUP:
        groupTrees(arg == 1);
        break;
    case CMD_TREES_REMOVE:
    case CMD_TREES_FORCE:
    case CMD_TREES_TIDY:
        openFell(cmd == CMD_TREES_REMOVE ? AX_REMOVE : cmd == CMD_TREES_FORCE ? AX_FORCE : AX_TIDY, NULL);
        break;
    case CMD_TREES_SLIM:
        if (chosenTree())
            openFell(AX_SLIM, chosenTree());
        break;
    case CMD_TREES_SLIMS:
        openFell(AX_SLIM, NULL);
        break;
    case CMD_SAID_MENU:
        markMenu(NULL);
        break;
    case CMD_SAID_ASK:
        askMark(arg);
        break;
    case CMD_SAID_YES:
        changeMark(1);
        break;
    case CMD_SAID_LIST:
        listMarks();
        break;
    case CMD_SAID_DROP:
        if (arg < vows.n && setMark(vows.list[arg].repo, vows.list[arg].path))
            changeMark(0);
        break;
    case CMD_TREES_SHOW:
        exploreTree();
        break;
    case CMD_TREES_COPY:
        copyTreePath();
        break;
    case CMD_FELL_GO:
        startFell();
        break;
    case CMD_FELL_STOP:
        InterlockedExchange(&fell.stop_, 1);
        fellItems();
        break;
    case CMD_FELL_END:
        cancelPopup();
        break;
    case CMD_FELL_AGREE:
        fell.agreed = !fell.agreed;
        fellItems();
        break;
    case CMD_FELL_OWN:
        if (fell.phase == S_REVIEW && arg < fell.n && fell.cut[arg].own)
            fell.cut[arg].chosen ^= 1, fell.agreed = 0, fellItems(); // More goes now, so agree again.
        break;
    case CMD_FELL_AGAIN:
        fellAgain();
        break;
    }
}
