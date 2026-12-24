// Colors, fonts, scaling and motion. Every color on screen comes from `ink`.
typedef struct {
    Ink night, panel, raised, lifted, line, text, soft, dim, violet, ember, sun, rose, select, field,
        onLight, onEmber;
} Theme;
static const Theme dusk = {
    .night = 0xff100d20,  .panel = 0xff191532,  .raised = 0xff241f44, .lifted = 0xff332c5e,
    .line = 0xff312a59,   .text = 0xfff5f0ff,   .soft = 0xffc0b8dc,   .dim = 0xff978fba,
    .violet = 0xffb59cff, .ember = 0xffff9e6d,  .sun = 0xffffd49a,    .rose = 0xffff7c96,
    .select = 0xff3b2f74, .field = 0xff17132e,  .onLight = 0xff17122c, .onEmber = 0xff2a1208,
};
static Theme ink = {0};
static int contrast; // Windows high contrast is on.
static int motion = 1;
static const Ink familyDusk[FAMILIES] = {0xffff8566, 0xffffb866, 0xfff277b0, 0xff86b4ff, 0xffab8bff,
                                         0xff5ccfc4, 0xff7384f2, 0xff9fcb7a, 0xff8b84a8};
static Ink familyInk[FAMILIES];

static int dpi = 96, forcedScale;
static int D(int n) { return MulDiv(n, dpi, 96); }
static float F(float n) { return n * dpi / 96.f; }

static struct {
    int body, strong, fine, fineStrong, medium, head, figure, huge, mark, icon, iconSmall, iconBig, code;
} type;

static Ink sys(int index) {
    COLORREF c = GetSysColor(index);
    return 0xff000000 | GetRValue(c) << 16 | GetGValue(c) << 8 | GetBValue(c);
}
static COLORREF gdi(Ink c) { return RGB(c >> 16 & 255, c >> 8 & 255, c & 255); }
static Ink fade(Ink c, float alpha) { return (c & 0xffffff) | (Ink)(255 * alpha + .5f) << 24; }
static Ink blend(Ink a, Ink b, float t) {
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    Ink out = 0xff000000;
    for (int s = 0; s < 24; s += 8) {
        float x = (float)(a >> s & 255), y = (float)(b >> s & 255);
        out |= (Ink)(x + (y - x) * t + .5f) << s;
    }
    return out;
}
static int forcedContrast, still; // Test switches, so nobody has to change Windows settings.
static void readSettings(void) {
    HIGHCONTRASTW hc = {.cbSize = sizeof hc};
    BOOL on = TRUE;
    contrast = SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof hc, &hc, 0) &&
               (hc.dwFlags & HCF_HIGHCONTRASTON);
    motion = !SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0) || on;
    contrast |= forcedContrast;
    motion &= !still;
    ink = dusk;
    memcpy(familyInk, familyDusk, sizeof familyInk);
    if (contrast) {
        Ink back = sys(COLOR_WINDOW), text = sys(COLOR_WINDOWTEXT), hot = sys(COLOR_HOTLIGHT),
            pick = sys(COLOR_HIGHLIGHT);
        ink = (Theme){.night = back, .panel = back, .raised = back, .lifted = pick, .line = text,
                      .text = text, .soft = text, .dim = text, .violet = hot, .ember = hot,
                      .sun = text, .rose = text, .select = pick, .field = back,
                      .onLight = back, .onEmber = back};
        for (int i = 0; i < FAMILIES; i++)
            familyInk[i] = text;
    }
}
// In high contrast, text on a selected or hovered surface needs its own system color.
static Ink on(Ink normal, int picked) {
    return contrast && picked ? sys(COLOR_HIGHLIGHTTEXT) : normal;
}
static void loadFonts(void) {
    type.body = gfxFont(FACE_TEXT, F(14), 400);
    type.strong = gfxFont(FACE_TEXT, F(14), 600);
    type.fine = gfxFont(FACE_TEXT, F(12), 400);
    type.fineStrong = gfxFont(FACE_TEXT, F(12), 600);
    type.medium = gfxFont(FACE_TEXT, F(16), 600);
    type.head = gfxFont(FACE_DISPLAY, F(30), 400);
    type.figure = gfxFont(FACE_DISPLAY, F(23), 400);
    type.huge = gfxFont(FACE_DISPLAY, F(64), 400);
    type.mark = gfxFont(FACE_DISPLAY, F(23), 600);
    type.icon = gfxFont(FACE_ICON, F(16), 400);
    type.iconSmall = gfxFont(FACE_ICON, F(11), 400);
    type.iconBig = gfxFont(FACE_ICON, F(24), 400);
    type.code = gfxFont(FACE_CODE, F(12.5f), 400);
}

// Motion. A Glide moves a number toward a target and can be redirected at any moment.
static double frameTime;
static int moving;
typedef struct {
    float from, to;
    double start;
    float ms;
} Glide;
static float ease(double t) {
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    t = 1 - t;
    return (float)(1 - t * t * t);
}
static float glideAt(Glide *g) {
    if (!motion || !g->start || frameTime >= g->start + g->ms)
        return g->to;
    moving = 1;
    return g->from + (g->to - g->from) * ease((frameTime - g->start) / g->ms);
}
static void glideTo(Glide *g, float to, float ms) {
    if (g->to == to)
        return;
    double t = frameTime;
    frameTime = now();
    g->from = glideAt(g);
    g->start = frameTime;
    frameTime = t;
    g->to = to;
    g->ms = ms;
}
