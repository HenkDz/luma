// The history in the Changes view: one bar for each saved scan, for the selected item or the whole location.
// A bar is also a choice: it becomes the scan that today is compared with.
static void dayText(Q when, WCHAR *out, int cap);
static struct {      // An item that no longer exists. Nothing in the index stands for it.
    U depth;         // 0 when none is chosen.
    Q chain[DEEPEST];
    WCHAR name[300];
} lost;
static struct {      // The item on the chart. Worked out again only when something moved.
    U of, id;        // What was asked for, and what is shown. They differ for a path too deep to follow.
    Q key, born, loaded;
    U removed_;
    WCHAR name[300];
    Trace trace;
} past_;
static Q trailLoads; // Counts, so that the chart notices new summaries.
static int historyBase = -1; // The column compared with.
static float chartRight; // Where the row above the chart ends.

static int needsTrail(void) {
    return view == V_DIFF && !page && pastCount && !db.stopped && !db.limited && !trailFits();
}
static U historyId(void) {
    if (pickedCount)
        lost.depth = 0; // A selection made elsewhere, such as on the map, takes over.
    return lost.depth ? ALL : pickedCount == 1 && isPicked(focusId) ? focusId : 0;
}
static const Trace *historyNow(void) {
    U id = historyId();
    Q key = lost.depth ? lost.chain[lost.depth - 1] : 0;
    if (!past_.trace.n || past_.of != id || past_.key != key || past_.born != db.born || past_.loaded != trailLoads || past_.removed_ != removedCount) {
        Q keys[DEEPEST];
        U depth = lost.depth;
        if (id == ALL)
            memcpy(keys, lost.chain, depth * 8ull), wcscpy(past_.name, lost.name);
        else
            depth = pathKeys(db.par, db.off, db.pool, id, keys), displayName(id, past_.name, len(past_.name));
        if (!depth) // Deeper than any path number. Show the whole location instead.
            depth = pathKeys(db.par, db.off, db.pool, id = 0, keys), displayName(0, past_.name, len(past_.name));
        traceItem(&trail, keys, depth, id, &past_.trace);
        past_.of = historyId();
        past_.id = id;
        past_.key = key;
        past_.born = db.born;
        past_.loaded = trailLoads;
        past_.removed_ = removedCount;
    }
    historyBase = -1;
    for (int c = 0; c + 1 < past_.trace.n; c++)
        if (change.ready && past_.trace.born[c] == change.past.h.born)
            historyBase = c;
    return &past_.trace;
}
// Compare with the scan of this column.
static void pickBar(int c) {
    if (busy || c < 0 || c + 1 >= past_.trace.n)
        return;
    for (int i = 0; i < pastCount; i++)
        if (pasts[i].born == past_.trace.born[c]) {
            announce(KEY(K_BAR, c));
            run(CMD_SINCE_PICK, i);
        }
}
static int isToday(Q when) {
    WCHAR s[40];
    dayText(when, s, len(s));
    return !wcsncmp(s, L"today", 5);
}
// Below a bar: "17 Dec", the time for an earlier scan of today, and "Today" for the scan on screen.
static void barDay(const Trace *h, int c, WCHAR *out) {
    dayText(h->born[c], out, 40);
    if (isToday(h->born[c]))
        c == h->n - 1 ? wcscpy(out, L"Today") : memmove(out, out + 6, (wcslen(out + 6) + 1) * sizeof(WCHAR));
}
// "20 and 22 Dec", "28 Nov and 1 Dec", "22 Dec and today" or "09:10 and 14:05 today".
static void spanText(Q from, Q to, WCHAR *out, int cap) {
    WCHAR a[40], b[40];
    dayText(from, a, len(a));
    dayText(to, b, len(b));
    WCHAR *x = wcschr(a, ' '), *y = wcschr(b, ' ');
    if (x && y && *a < 'A' && *b < 'A' && !wcscmp(x, y) && wcscmp(a, b))
        *x = 0;
    if (isToday(to) && isToday(from)) {
        swprintf(out, cap, L"%ls and %ls today", a + 6, b + 6);
        return;
    }
    if (isToday(to))
        wcscpy(b, L"today");
    swprintf(out, cap, L"%ls and %ls", a, b);
}
typedef struct {
    WCHAR head[420], more[300], caveat[300];
    long long step; // Named in `more`, drawn in its own color. 0 for none.
    int rough;      // step is only about right.
    U to;           // The scan after that step.
} Story;
// The chart in words. It never claims more than the summaries know.
static void tellHistory(const Trace *h, int base, Story *s) {
    WCHAR day[40], size[40], least[40], span[90];
    const WCHAR *name = past_.name;
    int last = h->n - 1, gone = past_.id == ALL;
    Q is = h->size[last];
    ZeroMemory(s, sizeof *s);
    bytes(is, size);
    if (!last) {
        dayText(h->born[0], day, len(day));
        swprintf(s->head, len(s->head), isToday(h->born[0]) ? L"History starts today" : L"History starts on %ls", day);
        wcscpy(s->more, L"Luma adds a bar each time it scans this location. Nothing is known about earlier sizes.");
        return;
    }
    if (h->how[last] == UNKNOWN) {
        swprintf(s->head, len(s->head), L"%.160ls cannot be read now", name);
        wcscpy(s->more, L"Windows did not let the last scan look inside, so its size today is unknown.");
        return;
    }
    U owner = gone ? ALL : ownerOf(&db, past_.id);
    if (owner != ALL && owner != past_.id) { // Zero here is a matter of counting, not of history.
        WCHAR other[300];
        displayName(owner, other, len(other));
        swprintf(s->head, len(s->head), L"%.160ls shares its space with another name", name);
        swprintf(s->more, len(s->more), L"The space counts at \x201c%.120ls\x201d and so does its history.", other);
        return;
    }
    if (base < 0) {
        swprintf(s->head, len(s->head), gone ? L"%.160ls is gone" : L"%.160ls takes %ls", name, size);
        return;
    }
    dayText(h->born[base], day, len(day));
    int how = h->how[base];
    long long amount = (long long)(is - h->size[base]);
    if (how == PARTLY) { // The comparison leaves out what only one of the two scans could read.
        amount = 0;
        if (changeOf(past_.id, &amount) == UNREAD)
            how = UNKNOWN;
        else
            wcscpy(s->caveat, L"Striped: only one of the two scans could read every folder inside. The rest is compared.");
    }
    if (how == UNKNOWN || how == DAMAGED) {
        gone ? swprintf(s->head, len(s->head), L"%.160ls is gone", name) : swprintf(s->head, len(s->head), L"%.160ls takes %ls now", name, size);
        swprintf(s->more, len(s->more), how == DAMAGED ? L"The saved summary of %ls cannot be read, so its size then is unknown."
                                                      : L"The scan of %ls could not read it, so its size then is unknown.", day);
        return;
    }
    Q floor_ = h->least[base];
    int vague = how == SMALL && floor_ > 1;
    bytes(floor_, least);
    if (vague && !gone && is < floor_) { // It may have been there all the time, at the same size.
        swprintf(s->head, len(s->head), L"%.160ls takes %ls", name, size);
        swprintf(s->more, len(s->more), L"Its size on %ls is unknown: under %ls or not there. Summaries only list larger items.", day, least);
        return;
    }
    if (vague && is / 4 < floor_) {
        swprintf(s->head, len(s->head), gone ? L"%.160ls is gone" : L"%.160ls is new or grew since %ls", name, day);
        swprintf(s->more, len(s->more), L"On %ls it was under %ls or not there. Older summaries only list larger items.", day, least);
        return;
    }
    bytes(size64(amount), size);
    if (!amount)
        swprintf(s->head, len(s->head), L"%.160ls has not grown or shrunk since %ls", name, day);
    else if (gone)
        swprintf(s->head, len(s->head), L"%.160ls is gone, %ls less since %ls", name, size, day);
    else if (how == SMALL && !vague)
        swprintf(s->head, len(s->head), L"%.160ls is new or was empty, %ls more since %ls", name, size, day);
    else
        swprintf(s->head, len(s->head), L"%.160ls is %ls %ls%ls since %ls", name, amount > 0 ? L"up" : L"down", vague ? L"about " : L"", size, day);
    // What to know about the bars.
    int first = base;
    while (first < last && h->how[first] != SEEN)
        first++;
    if (how == SMALL && !vague) // Luma goes by the path.
        swprintf(s->caveat, len(s->caveat), L"On %ls it was empty or not at this place. A moved or renamed item starts a new history.", day);
    else if (gone)
        wcscpy(s->caveat, L"It is not at this place any more. It may have been deleted, moved or renamed.");
    else if (!(db.par[past_.id] & DIR) && db.files[past_.id])
        wcscpy(s->caveat, L"This file has several names. Its space counts at one of them, which can differ between scans.");
    if (vague) {
        dayText(h->born[first], day, len(day));
        swprintf(s->caveat, len(s->caveat), L"Before %ls it was under %ls or not there. Older summaries only list larger items.", day, least);
    }
    for (int c = 0; c < last && !*s->caveat; c++)
        if (h->how[c] == UNKNOWN || h->how[c] == DAMAGED) {
            dayText(h->born[c], day, len(day));
            swprintf(s->caveat, len(s->caveat), h->how[c] == DAMAGED ? L"The saved summary of %ls cannot be read, so its size then is unknown." : L"The scan of %ls could not read it, so its size then is unknown.", day);
        }
    for (int c = 0; c < last && !*s->caveat; c++)
        if (h->how[c] == PARTLY) {
            dayText(h->born[c], day, len(day));
            swprintf(s->caveat, len(s->caveat), L"Striped: the scan of %ls and the latest one could read different folders inside.", day);
        }
    // When did it happen?
    Q sizes[COLUMNS];
    BYTE known[COLUMNS], rough[COLUMNS];
    U pair[2] = {0};
    settleTrace(h, base, sizes, known, rough);
    U leap = lens_leap(sizes, h->n, known, h->n, base, pair, 2);
    if (leap) {
        s->step = (long long)(sizes[pair[1]] - sizes[pair[0]]);
        s->rough = rough[pair[0]] || rough[pair[1]];
        s->to = pair[1];
        const WCHAR *all = s->step == amount && !vague && !s->rough ? L"All" : L"Most";
        const WCHAR *up[] = {L"It grew in several steps, the largest between %ls", L"The largest step was between %ls, and some of it is gone again"};
        const WCHAR *down[] = {L"It shrank in several steps, the largest between %ls", L"The largest step was between %ls, and some of it came back"};
        spanText(h->born[pair[0]], h->born[pair[1]], span, len(span));
        if (leap == 1)
            swprintf(s->more, len(s->more), amount > 0 ? L"%ls of it arrived between %ls" : L"%ls of it went away between %ls", all, span);
        else
            swprintf(s->more, len(s->more), (amount > 0 ? up : down)[leap - 2], span);
    } else if (*s->caveat) {
        wcscpy(s->more, s->caveat);
        *s->caveat = 0;
    } else
        wcscpy(s->more, base ? L"Choose an earlier bar to look further back." : L"Luma adds a bar each time it scans this location.");
}
// A label only where it does not touch one that matters more.
typedef struct {
    float l[2 * COLUMNS], r[2 * COLUMNS];
    int n;
} Taken;
static int tryLabel(Taken *t, Box in, float x, float y, const WCHAR *s, int font, Ink c, Ink back) {
    float w = gfxWidth(s, -1, font) + F(2), l = max(in.l, min(x - w / 2, in.r - w));
    for (int i = 0; i < t->n; i++)
        if (l < t->r[i] + F(5) && l + w + F(5) > t->l[i])
            return 0;
    t->l[t->n] = l;
    t->r[t->n++] = l + w;
    if (back) // Keeps the dashed line out of the figure.
        gfxFill((Box){l - F(2), y - F(7), l + w + F(2), y + F(7)}, back);
    text((Box){l - F(2), y - F(9), l + w + F(2), y + F(9)}, s, font, c, TEXT_CENTER);
    return 1;
}
static void drawBar_(Box b, Ink c, int hollow) {
    float r = min(F(3), min(tall(b), wide(b)) / 2);
    if (hollow)
        gfxOutline(b, r, 1, c);
    else {
        gfxRound(b, r, c);
        if (tall(b) > 2 * r)
            gfxFill((Box){b.l, b.b - r, b.r, b.b}, c);
    }
}
// For a size that is not known, or not comparable.
static void drawStripes(Box b) {
    float h = tall(b), step = F(7), w = F(2);
    gfxPushClip(b);
    for (float x = b.l - h; x < b.r; x += step) {
        float p[] = {x, b.b, x + h, b.t, x + h + w, b.t, x + w, b.b};
        gfxPolygon(p, 4, contrast ? ink.text : fade(ink.dim, .55f));
    }
    gfxPopClip();
    gfxOutline(b, F(3), 1, ink.dim);
}
static float wholeWidth(void) { return gfxWidth(L"Show whole location", -1, type.body) + F(24); }
// thin: only the bars, for a low window.
static void drawChart(Box b, const Trace *h, int base, U jump, int thin) {
    int last = h->n - 1;
    float cell = min(wide(b) / h->n, F(80)), bar_ = max(F(4), min(F(28), cell * .62f));
    b.r = b.l + cell * h->n;
    Q most = 1, spread = 0, from = base < 0 ? 0 : h->size[base];
    int fair = base >= 0 && h->how[base] == SEEN && from;
    for (int c = 0; c <= last; c++)
        if (h->how[c] == SEEN || h->how[c] == PARTLY) {
            most = max(most, h->size[c]);
            if (h->how[c] == SEEN)
                spread = max(spread, size64((long long)(h->size[c] - from)));
        }
    // A change that is small next to the whole would not show, so draw the differences.
    int apart = fair && spread && spread < most / 10;
    Q scale = apart ? spread : most;
    int unit = 0;
    while (unit < 5 && scale >> 10 * (unit + 1))
        unit++;
    Box plot = {b.l, b.t + F(thin ? 3 : 22), b.r, b.b - F(thin ? 3 : 22)};
    if (apart && !thin)
        plot.b -= F(14);
    float zero = apart ? (plot.t + plot.b) / 2 : plot.b, high = apart ? tall(plot) / 2 : tall(plot);
    Zone *z = zone(KEY(K_LIST, 5), b, L"Saved scans, oldest first. Choose one to compare with", AS_LIST);
    z->tab = last > 0;
    if (base >= 0) {
        Box column = {b.l + base * cell + 1, b.t, b.l + (base + 1) * cell - 1, b.b};
        gfxRound(column, F(7), ink.select);
        gfxOutline(column, F(7), 1, contrast ? ink.line : ink.violet);
        if (focused(KEY(K_LIST, 5)))
            ring(column, F(7));
    } else if (focused(KEY(K_LIST, 5)))
        ring(b, F(7));
    if (!apart)
        gfxFill((Box){b.l, zero, b.r, zero + 1}, ink.line);
    float mid[COLUMNS], tip[COLUMNS];
    for (int c = 0; c <= last; c++) {
        WCHAR name[260], day[40], size[40];
        float x = b.l + c * cell + (cell - bar_) / 2, part = (float)((double)h->size[c] / scale);
        int how = h->how[c], later = base >= 0 && c > base;
        U key = c == last ? KEY(K_FACT, 60) : KEY(K_BAR, c);
        Box whole = {b.l + c * cell, b.t, b.l + (c + 1) * cell, b.b}, r = {x, 0, x + bar_, zero};
        float heat = c == last || c == base ? 0 : warmth(key);
        if (heat > 0)
            gfxRound((Box){whole.l + 1, whole.t, whole.r - 1, whole.b}, F(7), contrast ? ink.select : fade(ink.violet, .16f * heat));
        int lit = contrast && (c == base || heat > 0);
        Ink plain = contrast ? on(ink.text, lit) : c == base ? ink.violet : blend(later ? 0xff6a6196 : 0xff4d4577, ink.text, heat * .15f);
        mid[c] = x + bar_ / 2;
        r.t = zero - max(1, part * high);
        if (how == UNKNOWN || how == DAMAGED) {
            r.t = zero - high * (apart ? .5f : .85f);
            drawStripes(r);
        } else if (how == SMALL) {
            r.t = zero - F(7);
            r.b = zero - F(1);
            gfxOutline(r, F(3), 1, lit ? plain : ink.dim);
        } else if (apart) {
            long long d = (long long)(h->size[c] - from);
            float tall_ = max(F(2), (float)((double)size64(d) / scale) * high);
            Ink tone = contrast ? plain : !later ? plain : changeInk(d > 0 ? GREW : SHRANK);
            if (how == PARTLY) {
                r.t = zero - high * .5f;
                drawStripes(r);
            } else if (c != base && d) {
                r = d > 0 ? (Box){x, zero - tall_, x + bar_, zero} : (Box){x, zero, x + bar_, zero + tall_};
                gfxRound(r, F(3), tone);
            } else
                r.t = zero;
        } else if (how == PARTLY)
            drawStripes(r);
        else if (!h->size[c])
            r.t = zero;
        else if (later && h->size[c] > from && (fair || h->how[base] == SMALL)) {
            float level = zero - (float)((double)from / scale) * high;
            drawBar_(r, contrast ? ink.text : ink.ember, 0);
            if (from && level < zero - 1) {
                gfxFill((Box){r.l, level, r.r, zero}, contrast ? ink.panel : plain);
                if (contrast)
                    gfxOutline((Box){r.l, level, r.r, zero}, 0, 1, ink.text);
            }
        } else
            drawBar_(r, plain, contrast && c != base);
        tip[c] = r.t;
        if (apart && r.b > zero + 1)
            tip[c] = r.b + F(18);
        dayText(h->born[c], day, len(day));
        bytes(h->size[c], size);
        if (how == UNKNOWN)
            wcscpy(size, L"could not be read");
        else if (how == DAMAGED)
            wcscpy(size, L"summary damaged");
        else if (how == SMALL && h->least[c] > 1) {
            WCHAR least[40];
            bytes(h->least[c], least);
            swprintf(size, len(size), L"under %ls or not there", least);
        } else if (how == SMALL)
            wcscpy(size, L"empty or not there");
        else if (c == last && past_.id == ALL)
            wcscpy(size, L"gone");
        swprintf(name, len(name), c == last ? L"Now, %ls%ls%ls" : L"%ls, %ls%ls%ls", c == last ? size : day, c == last ? L"" : size,
                 how == PARTLY ? L", not every folder readable" : L"", c == last ? L"" : c == base ? L", compared with now" : L"");
        zone(key, whole, keep(name), c == last ? AS_TEXT : AS_ITEM)->on = c == base;
    }
    if (fair || (base >= 0 && apart)) { // The level that the later bars are measured against.
        float y = apart ? zero : zero - (float)((double)from / scale) * high;
        for (float x = apart ? b.l : b.l + (base + 1) * cell; x < b.r; x += F(7))
            gfxFill((Box){x, y, min(x + F(3), b.r), y + 1}, contrast ? ink.text : fade(ink.violet, .8f));
    }
    if (thin)
        return;
    // The chosen scan first, then today, then the biggest step, then what still fits.
    int order[2 * COLUMNS], n = 0;
    if (base >= 0)
        order[n++] = base;
    order[n++] = last;
    int wanted = n;
    if (jump && (int)jump < last && (int)jump != base)
        order[n++] = jump, wanted = n;
    for (int c = last - 1; c >= 0; c--)
        if (c != base && (n < 3 || c != order[wanted - 1]))
            order[n++] = c;
    Taken days = {0}, sizes = {0};
    for (int i = 0; i < n; i++) {
        WCHAR s[40];
        int c = order[i], how = h->how[c], strong = c == base || c == last;
        Ink tone = c == base ? on(ink.text, 1) : c == last ? ink.sun : ink.soft;
        barDay(h, c, s);
        tryLabel(&days, b, mid[c], b.b - F(11), s, strong ? type.fineStrong : type.fine, tone, 0);
        if (i >= wanted && !apart && how == SEEN)
            continue;
        if (how == UNKNOWN || how == PARTLY || how == DAMAGED)
            wcscpy(s, L"?");
        else if (how == SMALL)
            wcscpy(s, h->least[c] > 1 ? L"small" : L"none");
        else if (apart && c == base) {
            bytes(h->size[c], s);
            if (gfxWidth(s, -1, type.fineStrong) > cell - F(8))
                continue; // The tooltip has it.
        } else if (c == last && past_.id == ALL)
            wcscpy(s, L"gone");
        else if (apart && h->size[c] == from)
            wcscpy(s, L"0");
        else {
            double v = (double)(apart ? size64((long long)(h->size[c] - from)) : h->size[c]);
            for (int k = 0; k < unit; k++)
                v /= 1024;
            if (apart && v < .05)
                wcscpy(s, L"0"); // Not a signed zero.
            else
                swprintf(s, len(s), !unit || v >= 100 ? L"%ls%.0f" : L"%ls%.1f", !apart ? L"" : h->size[c] > from ? L"+" : L"\x2212", v);
        }
        tryLabel(&sizes, b, mid[c], max(b.t + F(9), tip[c] - F(10)), s, type.fineStrong, c == base || c == last ? tone : i < wanted ? ink.text : ink.soft,
                 c > base && base >= 0 && !apart ? ink.panel : 0);
    }
    static const WCHAR *units[] = {L"bytes", L"KiB", L"MiB", L"GiB", L"TiB", L"PiB"};
    WCHAR s[80];
    float x = b.l, right = past_.id ? chartRight - wholeWidth() - F(8) : chartRight, w = min(gfxWidth(past_.name, -1, type.strong) + F(2), (right - x) * .7f);
    text((Box){x, b.t - F(32), x + w, b.t - F(8)}, past_.name, type.strong, ink.text, TEXT_LEFT);
    swprintf(s, len(s), apart ? L"change on disk, %ls" : L"size on disk, %ls", units[unit]);
    text((Box){x + w + F(8), b.t - F(32), right, b.t - F(8)}, s, type.fine, ink.soft, TEXT_LEFT);
}
// Headline, chart and hint at the top of the Changes view. Returns where the list may begin.
static float drawHistory(Box b) {
    const Trace *h = historyNow();
    Story s;
    WCHAR both[1100], a[44] = L"";
    int base = historyBase;
    tellHistory(h, base, &s);
    if (s.step)
        signedBytes(s.step, a);
    float room_ = tall(b) - F(180 + 190), size = min(F(144), room_), y; // The list keeps at least four rows. With less room, only a strip of bars is left.
    int thin = size < F(92), whole = past_.id != 0;
    // The strip has no line for the caveat, so it is at least read out.
    swprintf(both, len(both), L"%ls. %ls %ls%ls%ls%ls", s.head, s.more, s.rough ? L"about " : L"", a, thin && *s.caveat ? L" " : L"", thin ? s.caveat : L"");
    zone(KEY(K_FACT, 6), (Box){b.l, b.t, b.r, b.t + F(76)}, keep(both), AS_TEXT);
    Box in = {b.l + F(20), b.t, b.r - F(16), b.b};
    text((Box){in.l, b.t + F(10), in.r, b.t + F(46)}, s.head, gfxWidth(s.head, -1, type.figure) < wide(in) ? type.figure : type.medium, ink.text, TEXT_LEFT);
    float amount = s.step ? gfxWidth(a, -1, type.strong) + F(s.rough ? 60 : 18) : 0;
    if (gfxWidth(s.more, -1, type.fine) + amount > wide(in)) // The words matter more. The headline has a size too.
        amount = 0;
    int font = gfxWidth(s.more, -1, type.strong) + amount < wide(in) ? type.strong : type.fine;
    float w = min(gfxWidth(s.more, -1, font) + F(2), wide(in) - amount);
    text((Box){in.l, b.t + F(46), in.l + w, b.t + F(68)}, s.more, s.step ? font : type.fine, s.step ? ink.text : ink.soft, TEXT_LEFT);
    if (amount) {
        swprintf(both, len(both), s.rough ? L"(about %ls)" : L"(%ls)", a);
        text((Box){in.l + w + F(5), b.t + F(46), in.r, b.t + F(68)}, both, type.strong, changeInk(s.step > 0 ? GREW : SHRANK), TEXT_LEFT);
    }
    gfxFill((Box){b.l + F(12), b.t + F(78), b.r - F(12), b.t + F(78) + 1}, ink.line);
    chartRight = in.r;
    if (thin) {
        y = b.t + F(84);
        drawChart((Box){in.l, y, in.r - (whole ? F(38) : 0), y + F(34)}, h, base, 0, 1);
        if (whole)
            button(KEY(K_CMD, CMD_WHOLE), (Box){in.r - F(34), y + F(2), in.r, y + F(32)}, L"\xe80f", L"Show whole location", SOLID, -1, 0);
        y += F(40);
    } else {
        y = b.t + F(120);
        if (whole)
            button(KEY(K_CMD, CMD_WHOLE), (Box){in.r - wholeWidth(), y - F(34), in.r, y - F(8)}, NULL, L"Show whole location", SOLID, -1, 0);
        drawChart((Box){in.l, y, in.r, y + size}, h, base, s.to, 0);
        y += size;
        const WCHAR *hint = *s.caveat ? s.caveat : h->n < 2 ? L"" : L"One bar per saved scan. Choose a bar to compare it with the latest.";
        text((Box){in.l, y + F(5), in.r, y + F(23)}, hint, type.fine, ink.dim, TEXT_LEFT);
        if (*s.caveat)
            zone(KEY(K_FACT, 61), (Box){in.l, y + F(5), in.r, y + F(23)}, keep(s.caveat), AS_TEXT);
        y += F(30);
    }
    if (h->n > 1)
        gfxFill((Box){b.l + F(12), y, b.r - F(12), y + 1}, ink.line);
    return y + F(4);
}
