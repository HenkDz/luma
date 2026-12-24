// Storage by type: a ring or a band by family, and every extension below it. Hovering lights the map.
static int typeOffset, typeRowsShown, typeColumns = 1;
static Glide familyShare[FAMILIES];
static Box typeArea;
static float ringX, ringY, ringR;
// Rings are not boxes, so they get their own hit test.
static U ringAt(POINT p) {
    float dx = p.x - ringX, dy = p.y - ringY, d = sqrtf(dx * dx + dy * dy);
    if (!ringR || d > ringR + F(3) || d < ringR - F(21))
        return 0;
    float a = atan2f(dx, -dy) / 6.2831853f, sum = 0;
    a += a < 0;
    for (int f = 0; f < FAMILIES; f++)
        if ((sum += familyShare[f].to) >= a)
            return KEY(K_FAMILY, f);
    return 0;
}
static float shareOf(int f, Q total) {
    glideTo(&familyShare[f], total ? (float)((double)familyBytes[f] / total) : 0, 320);
    return glideAt(&familyShare[f]);
}
static void lightTypes(void) {
    int family = KIND(hot) == K_FAMILY ? (int)ARG(hot) : -1, kind = KIND(hot) == K_TYPE ? (int)ARG(hot) : -1;
    if (family != litFamily || kind != litKind) {
        litFamily = family;
        litKind = kind;
        mapStale = 1;
    }
}
static void typeCell(int i, Box b, Q total, int roomy) {
    Kind *k = kinds + i;
    WCHAR s[64], token[32], q[1024];
    U key = KEY(K_TYPE, i);
    swprintf(s, 40, L".%hs", k->ext);
    swprintf(token, 32, L"ext:%hs", k->ext);
    GetWindowTextW(edit, q, len(q));
    int active = hasToken(q, token);
    Zone *z = zone(key, b, NULL, AS_TOGGLE);
    z->on = active;
    float heat = max(warmth(key), active ? 1 : 0);
    if (heat > 0)
        gfxRound(b, F(6), contrast ? ink.select : fade(ink.violet, .20f * heat));
    float y = (b.t + b.b) / 2, x = b.l + F(8);
    int lit = contrast && heat > 0;
    gfxDisc(x + F(4), y, F(4.5f), on(familyInk[k->family], lit));
    text((Box){x + F(16), b.t, b.r - F(76), b.b}, s, type.strong, on(ink.text, lit), TEXT_LEFT);
    if (roomy) {
        WCHAR n[40];
        swprintf(s, len(s), k->count == 1 ? L"%ls file" : L"%ls files", countText(k->count, n));
        text((Box){x + F(84), b.t, b.r - F(78), b.b}, s, type.fine, on(ink.dim, lit), TEXT_LEFT);
    }
    bytes(kindBytes(k), s);
    text((Box){b.l, b.t, b.r - F(8), b.b}, s, type.fine, on(ink.soft, lit), TEXT_RIGHT);
    if (focused(key))
        ring(b, F(6));
}
static void typeGrid(Box b, Q total, float cellWidth, int roomy) {
    float row = F(26);
    int across = max(1, (int)((wide(b) + F(6)) / cellWidth)), down = max(1, (int)(tall(b) / row));
    float w = (wide(b) + F(6)) / across - F(6);
    int rows = ((int)kindCount + across - 1) / across;
    typeColumns = across;
    typeArea = b;
    typeOffset = max(0, min(typeOffset, rows - down));
    typeRowsShown = down;
    for (int r = 0; r < down; r++)
        for (int c = 0; c < across; c++) {
            U i = (r + typeOffset) * across + c;
            if (i < kindCount) {
                float x = b.l + c * (w + F(6)), y = b.t + r * row;
                typeCell(i, (Box){x, y, x + w, y + row - F(1)}, total, roomy);
            }
        }
    if (rows > down) {
        float h = tall(b), part = (float)down / rows, y = b.t + (h * typeOffset) / rows;
        gfxRound((Box){b.r + F(5), y, b.r + F(8), y + max(F(14), h * part)}, F(1.5f),
                 contrast ? ink.text : 0xff5a5088);
    }
    if (!kindCount)
        text(b, L"No file extensions in this scan", type.body, ink.soft, TEXT_CENTER);
}
static void familyName(int f, Q total, WCHAR *out) {
    WCHAR size[40];
    bytes(familyBytes[f], size);
    swprintf(out, 120, L"%ls, %ls, %.1f%% of the scan", families[f].name, size,
             total ? 100. * familyBytes[f] / total : 0.);
}
static void drawTypes(Box b, int asRing) {
    card(b, F(12));
    ringR = 0;
    if (!db.n || !kinds)
        return;
    Q total = metric()[0];
    Box in = {b.l + F(16), b.t + F(10), b.r - F(16), b.b - F(10)};
    WCHAR s[120], q[1024];
    GetWindowTextW(edit, q, len(q));
    int over = KIND(hot) == K_FAMILY ? (int)ARG(hot) : -1;
    if (!asRing) {
        Box head = {in.l, in.t, in.r, in.t + F(20)};
        if (over >= 0)
            familyName(over, total, s);
        else
            swprintf(s, len(s), kindCount == 1 ? L"%u extension in the whole scan" : L"%u extensions in the whole scan", kindCount);
        text(head, L"File types", type.strong, ink.text, TEXT_LEFT);
        text(head, s, type.fine, over >= 0 ? familyInk[over] : ink.dim, TEXT_RIGHT);
        Box band = {in.l, in.t + F(26), in.r, in.t + F(38)};
        gfxRound(band, F(4), contrast ? ink.night : 0xff2f2955);
        float x = band.l;
        for (int f = 0; f < FAMILIES; f++) {
            float w = shareOf(f, total) * wide(band);
            if (w < 1)
                continue;
            U key = KEY(K_FAMILY, f);
            Box part = {x, band.t, min(band.r, x + w), band.b}, reach = grow4(part, 0, F(5));
            familyName(f, total, s);
            zone(key, reach, keep(s), AS_TOGGLE);
            float lift = F(2) * warmth(key);
            gfxFill((Box){part.l, part.t - lift, max(part.l + 1, part.r - F(2)), part.b + lift},
                    over >= 0 && over != f ? blend(familyInk[f], ink.panel, .55f) : familyInk[f]);
            if (focused(key))
                ring(grow4(part, F(2), F(4)), F(4));
            x += w;
        }
        typeGrid((Box){in.l - F(8), band.b + F(8), in.r - F(2), in.b}, total, F(172), 0);
        return;
    }
    float r = min(F(92), (wide(in) - F(20)) / 2), cx = (in.l + in.r) / 2, cy = in.t + F(34) + r;
    ringX = cx, ringY = cy, ringR = r;
    text((Box){in.l, in.t, in.r, in.t + F(24)}, L"Whole scan by type", type.strong, ink.text, TEXT_LEFT);
    gfxRing(cx, cy, r, F(18), 0, 1, contrast ? ink.night : 0xff2f2955);
    float a = 0;
    for (int f = 0; f < FAMILIES; f++) {
        float w = shareOf(f, total);
        if (w > .002f)
            gfxRing(cx, cy, r + F(3) * warmth(KEY(K_FAMILY, f)), F(18), a, a + max(.001f, w - .004f),
                    over >= 0 && over != f ? blend(familyInk[f], ink.panel, .55f) : familyInk[f]);
        a += w;
    }
    bytes(over >= 0 ? familyBytes[over] : total, s);
    text((Box){cx - r, cy - F(20), cx + r, cy + F(10)}, s, type.figure, ink.text, TEXT_CENTER);
    text((Box){cx - r, cy + F(9), cx + r, cy + F(27)}, over >= 0 ? families[over].name : logical ? L"logical size" : L"on disk",
         type.fine, over >= 0 ? familyInk[over] : ink.soft, TEXT_CENTER);
    // Family keys in two columns double as the ring's targets.
    float y = cy + r + F(16), half = wide(in) / 2;
    int n = 0;
    for (int f = 0; f < FAMILIES; f++) {
        if (!familyBytes[f])
            continue;
        U key = KEY(K_FAMILY, f);
        Box c = {in.l + (n % 2) * half - F(6), y + (n / 2) * F(24), in.l + (n % 2) * half + half - F(8), 0};
        c.b = c.t + F(23);
        familyName(f, total, s);
        swprintf(words + wordsUsed, 40, L"kind:%hs", families[f].term);
        int active = hasToken(q, words + wordsUsed);
        zone(key, c, keep(s), AS_TOGGLE)->on = active;
        if (warmth(key) > 0 || active)
            gfxRound(c, F(6), contrast ? ink.select : fade(ink.violet, active ? .22f : .18f * warmth(key)));
        int lit = contrast && (hot == key || active);
        gfxDisc(c.l + F(11), (c.t + c.b) / 2, F(4.5f), on(familyInk[f], lit));
        text((Box){c.l + F(22), c.t, c.r, c.b}, families[f].name, type.fine, on(ink.text, lit), TEXT_LEFT);
        swprintf(s, 40, L"%.0f%%", total ? 100. * familyBytes[f] / total : 0.);
        text((Box){c.l, c.t, c.r - F(6), c.b}, s, type.fine, on(ink.soft, lit), TEXT_RIGHT);
        if (focused(key))
            ring(c, F(6));
        n++;
    }
    y += (n + 1) / 2 * F(24) + F(8);
    gfxFill((Box){in.l, y, in.r, y + 1}, ink.line);
    if (in.b - y > F(50))
        typeGrid((Box){in.l - F(8), y + F(8), in.r - F(2), in.b}, total, F(400), 1);
}
