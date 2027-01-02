// Controls are drawn each frame and register a Zone as they are drawn. Mouse hit testing, keyboard
// focus and the accessibility tree all read this one list.
enum { // What a zone refers to. Its argument fills the low 26 bits of the key.
    K_NONE, K_CMD, K_ROW, K_TILE, K_TYPE, K_FAMILY, K_DRIVE, K_CRUMB, K_ITEM, K_BRANCH, K_HEAD,
    K_LIST, K_MAP, K_TYPES, K_SPLIT, K_SCROLL, K_POPUP, K_FACT, K_CHANGE, K_CLEAN, K_TICK, K_PAGE, K_BAR,
    K_TREE, K_PICK, K_FILE, K_FIND_ROW
};
enum { CTRL = 1, SHIFT = 2, ALT = 4 };
#define KEY(kind, arg) ((U)(kind) << 26 | (U)(arg))
#define KIND(key) ((key) >> 26)
#define ARG(key) ((key) & 0x3ffffffu)
enum Role { AS_BUTTON, AS_TAB, AS_TOGGLE, AS_MENU, AS_ROW, AS_TREE_ROW, AS_LINK, AS_LIST, AS_TREE,
            AS_GRAPHIC, AS_TEXT, AS_ITEM, AS_HEAD, AS_DIALOG };
typedef struct {
    U key;
    Box box;
    const WCHAR *name;
    BYTE role, tab, on, off;
} Zone;
static Zone zones[2048];
static int zoneCount, popupZone; // Zones from popupZone on belong to the open popup.
static U hot, pressed, focusKey;
static int keyboardUsed;
static Glide hotGlide;
static WCHAR words[24000]; // Names built during this frame.
static int wordsUsed;
static HWND app, edit, field;

static float wide(Box b) { return b.r - b.l; }
static float tall(Box b) { return b.b - b.t; }
static Box grow4(Box b, float x, float y) { return (Box){b.l - x, b.t - y, b.r + x, b.b + y}; }
static int within(Box b, POINT p) { return p.x >= b.l && p.x < b.r && p.y >= b.t && p.y < b.b; }
static void redraw(void) { InvalidateRect(app, NULL, FALSE); }
static const WCHAR *keep(const WCHAR *s) {
    int n = (int)wcslen(s) + 1;
    if (wordsUsed + n > len(words))
        return L"";
    WCHAR *p = words + wordsUsed;
    memcpy(p, s, n * sizeof(WCHAR));
    wordsUsed += n;
    return p;
}
static Zone *zone(U key, Box b, const WCHAR *name, int role) {
    static Zone spare;
    Zone *z = zoneCount < len(zones) ? zones + zoneCount++ : &spare;
    *z = (Zone){.key = key, .box = b, .name = name, .role = role,
                .tab = role <= AS_TOGGLE || role == AS_LINK || role == AS_LIST || role == AS_TREE};
    return z;
}
static Zone *findZone(U key) {
    for (int i = zoneCount; i--;)
        if (zones[i].key == key)
            return zones + i;
    return NULL;
}
static U zoneAt(POINT p) {
    for (int i = zoneCount; i-- > popupZone;)
        if (within(zones[i].box, p) && !zones[i].off)
            return zones[i].key;
    return 0;
}
// Can the window be dragged here? Everywhere but on something that answers a click. Plain text does not.
static int dragsAt(POINT p) {
    for (int i = zoneCount; i-- > popupZone;)
        if (within(zones[i].box, p) && !zones[i].off && zones[i].role != AS_TEXT)
            return 0;
    return 1;
}
static float warmth(U key) { return hot == key ? glideAt(&hotGlide) : 0; }
static int focused(U key) {
    return focusKey == key && keyboardUsed && GetFocus() == app;
}
static void ring(Box b, float radius) { gfxOutline(b, radius, F(2), ink.sun); }

static void text(Box b, const WCHAR *s, int font, Ink c, int align) {
    gfxText(s, -1, b, font, c, align);
}
static void glyph(float cx, float cy, const WCHAR *icon, int font, Ink c) {
    float r = F(18);
    gfxText(icon, -1, (Box){cx - r, cy - r, cx + r, cy + r}, font, c, TEXT_CENTER);
}
static void card(Box b, float radius) {
    gfxRound(b, radius, ink.panel);
    if (contrast)
        gfxOutline(b, radius, 1, ink.line);
}
// Popups and tooltips float: they cast a shadow and have a lit top edge.
static void sheet(Box b, float radius) {
    if (!contrast)
        gfxShadow((Box){b.l, b.t + F(6), b.r, b.b + F(6)}, radius, F(26), 0xb0060412);
    gfxRound(b, radius, contrast ? ink.panel : 0xff211b40);
    gfxOutline(b, radius, 1, contrast ? ink.line : 0xff453b78);
}
enum { PLAIN, PRIMARY, GHOST, SOLID };
static void button(U key, Box b, const WCHAR *icon, const WCHAR *label, int style, int active,
                   int off) {
    Zone *z = zone(key, b, label, active >= 0 ? AS_TOGGLE : AS_BUTTON);
    z->on = active > 0;
    z->off = off;
    float heat = off ? 0 : warmth(key), radius = F(8);
    int down = pressed == key && hot == key;
    Ink back = style == PRIMARY  ? blend(ink.ember, ink.sun, heat)
               : active > 0      ? blend(ink.violet, ink.text, heat * .35f)
               : style == SOLID  ? blend(0xff221c42, ink.lifted, heat)
               : style == GHOST  ? 0
                                 : blend(ink.raised, ink.lifted, heat);
    Ink front = style == PRIMARY ? ink.onEmber : active > 0 ? ink.onLight : ink.text;
    if (contrast)
        front = active > 0 || heat > 0 ? sys(COLOR_HIGHLIGHTTEXT) : ink.text,
        back = active > 0 || heat > 0 ? ink.select : ink.night;
    if (off)
        front = ink.dim;
    if (down)
        back = blend(back, ink.night, .25f);
    if (style == GHOST && active <= 0 && !contrast) {
        if (heat > 0 || down)
            gfxRound(b, radius, fade(ink.violet, down ? .32f : .18f * heat));
    } else
        gfxRound(b, radius, back);
    if (contrast)
        gfxOutline(b, radius, 1, ink.line);
    float y = (b.t + b.b) / 2, x = b.l;
    int font = style == PRIMARY || active > 0 ? type.strong : type.body;
    const WCHAR *shown = icon && wide(b) < F(48) ? L"" : label;
    if (icon) {
        float w = *shown ? gfxWidth(shown, -1, font) : 0;
        float start = *shown ? (b.l + b.r - w - F(23)) / 2 : (b.l + b.r) / 2 - F(8);
        glyph(max(b.l + F(16), start + F(8)), y, icon, type.icon, front);
        x = max(b.l + F(28), start + F(23));
        if (*shown)
            text((Box){x, b.t, b.r - F(4), b.b}, shown, font, front, TEXT_LEFT);
    } else
        text((Box){b.l + F(4), b.t, b.r - F(4), b.b}, shown, font, front, TEXT_CENTER);
    if (focused(key))
        ring(grow4(b, F(2), F(2)), radius + F(2));
}
// Scroll bars. Each frame a list says where it stands, and the bar calls back while it is dragged. The strip that
// takes the pointer is wider than the bar, and the bar grows as soon as the pointer is on it.
enum { SL_ROWS, SL_TYPES, SL_TREND, SL_TIDY, SL_TREES, SL_ITEMS, SL_LINES, SL_FELL, SL_SWEEP, SL_NOTES, SLIDES };
typedef struct {
    Box track, thumb;
    double most;
    void (*to)(double);
} Slide;
static Slide slides[SLIDES];
static float grabbed; // Distance from the thumb's top, or from the divider.
static void slider(U n, Box b, double where, double page_, double all, void (*to)(double)) { // After the rows: the last zone wins.
    Slide *s = slides + n;
    double most = all - page_;
    *s = (Slide){0};
    if (most <= 0 || tall(b) < F(12))
        return;
    U key = KEY(K_SCROLL, n);
    float h = tall(b), size = min(h, max(F(28), (float)(h * page_ / all))), heat = pressed == key ? 1 : warmth(key), w = F(3) + F(6) * heat;
    float y = b.t + (h - size) * (float)max(0, min(1, where / most));
    *s = (Slide){{b.r - F(16), b.t, b.r, b.b}, {b.r - F(16), y, b.r, y + size}, most, to};
    zone(key, s->track, NULL, AS_GRAPHIC);
    if (heat > 0 && !contrast)
        gfxRound((Box){b.r - F(4) - w, b.t + F(2), b.r - F(4), b.b - F(2)}, w / 2, blend(ink.panel, ink.lifted, heat));
    gfxRound((Box){b.r - F(4) - w, y + F(2), b.r - F(4), y + size - F(2)}, w / 2,
             pressed == key ? ink.violet : contrast ? ink.text : blend(0xff5a5088, ink.violet, heat * .5f));
}
static void slideTo(U n, float y) { // The pointer is at y.
    const Slide *s = slides + n;
    double room = tall(s->track) - tall(s->thumb);
    if (s->to && room > 1)
        s->to(max(0, min(1, (y - grabbed - s->track.t) / room)) * s->most);
    redraw();
}
static void meter(Box b, float part, Ink c) {
    float r = tall(b) / 2;
    gfxRound(b, r, contrast ? ink.night : 0xff2f2955);
    if (contrast)
        gfxOutline(b, r, 1, ink.line);
    if (part > 0)
        gfxRound((Box){b.l, b.t, b.l + max(2 * r, wide(b) * min(1, part)), b.b}, r, c);
}
static void emblem(float x, float y, float size) {
    for (int k = 0; k < 12; k++) {
        float a = k * .52359878f, b = cosf(a), c = sinf(a), r = size * (k % 3 ? .72f : 1);
        float p[] = {x + b * size * .16f - c * size * .11f, y + c * size * .16f + b * size * .11f,
                     x + b * r, y + c * r,
                     x + b * size * .16f + c * size * .11f, y + c * size * .16f - b * size * .11f,
                     x - b * size * .05f, y - c * size * .05f};
        gfxPolygon(p, 4, contrast ? ink.text : blend(0xffffc27a, 0xffff7c96, .5f + .5f * c));
    }
    gfxDisc(x, y, size * .2f, contrast ? ink.text : 0xffffe3b0);
}

// Text helpers.
static void bytes(Q n, WCHAR *out) {
    static const WCHAR *u[] = {L"B", L"KiB", L"MiB", L"GiB", L"TiB", L"PiB"};
    int i = 0;
    double v = (double)n;
    while (v >= 1024 && i < 5) {
        i++;
        v /= 1024;
    }
    if (!i)
        swprintf(out, 40, L"%llu B", n);
    else
        swprintf(out, 40, v < 10 ? L"%.2f %ls" : v < 100 ? L"%.1f %ls" : L"%.0f %ls", v, u[i]);
}
static WCHAR *countText(Q n, WCHAR *out) {
    WCHAR s[40], *p = out;
    int m = swprintf(s, 40, L"%llu", n);
    for (int i = 0; i < m; i++) {
        if (i && (m - i) % 3 == 0)
            *p++ = L',';
        *p++ = s[i];
    }
    *p = 0;
    return out;
}
static void dateText(U when, WCHAR *out, int cap) {
    *out = 0;
    if (!when)
        return;
    Q t = (Q)when * 600000000u;
    FILETIME utc = {(DWORD)t, (DWORD)(t >> 32)}, local;
    SYSTEMTIME s;
    if (FileTimeToLocalFileTime(&utc, &local) && FileTimeToSystemTime(&local, &s))
        GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &s, L"d MMM yyyy", out, cap, NULL);
}
static void ageText(U when, WCHAR *out) {
    U t = clockNow(), days = when && t > when ? (t - when) / 1440 : 0;
    if (!when)
        wcscpy(out, L"unknown");
    else if (days < 1)
        wcscpy(out, L"today");
    else if (days < 60)
        swprintf(out, 40, L"%u day%ls ago", days, days == 1 ? L"" : L"s");
    else if (days < 730)
        swprintf(out, 40, L"%u months ago", days / 30);
    else
        swprintf(out, 40, L"%u years ago", days / 365);
}
