// The landscape. One picture per size and sun height: sky, stars, light, five ridges and a treeline.
static double ridge(double x, int seed) {
    double v = 0;
    for (int i = 0; i < 6; i++) {
        int k = (int)floor(x);
        U a = (U)k * 2747636419u + (U)seed * 2654435769u, b = a + 2747636419u;
        a ^= a >> 15, a *= 2246822519u, a ^= a >> 13;
        b ^= b >> 15, b *= 2246822519u, b ^= b >> 13;
        double f = x - k;
        v += ((1 - f) * (a % 1000) + f * (b % 1000) - 500) / (500. * (1 << i));
        x = 2 * x + 17;
    }
    return v;
}
static U grain(U x, U y) {
    U s = x * 2747636419u + y * 2654435769u;
    s ^= s >> 15;
    s *= 2246822519u;
    return s ^ (s >> 13);
}
typedef struct {
    Picture *picture;
    int w, h;
    float sun, at, land;
} Scene;
// `at` is the sun's place across the width. `rise` runs from 0 (first light) to 1 (clear of the ridges).
// `land` is where the farthest ridge starts, as a part of the height.
static void paintScene(float w, float h, float at, float rise, float land) {
    Box all = {0, 0, w, h};
    float unit = min(h / (1.2f - land), F(420)); // Ridge scale, independent of the window shape.
    float sx = w * at, sy = h * land + unit * (.10f - .34f * rise), r = unit * .125f;
    Ink low = blend(0xff5a3a86, 0xffc4698c, rise);
    gfxSky(all, (Ink[]){0xff130f2a, 0xff241a4c, blend(0xff33235f, 0xff5b3b8c, rise), low},
           (float[]){0, .32f, .62f, 1}, 4);
    for (U i = 0; i < 260; i++) {
        float x = (grain(i, 5) % 10000) / 10000.f * w, y = (grain(i, 9) % 10000) / 10000.f;
        float glow = 1 - min(1, fabsf(x - sx) / (unit * 2.2f));
        float light = (.25f + .65f * (grain(i, 12) % 100) / 100) * (1 - y) * (1 - .8f * glow * rise);
        gfxDisc(x, y * h * land, F(.5f + (grain(i, 3) % 5) * .13f), fade(0xfffff1dc, max(0, light)));
    }
    gfxGlow(sx, sy, unit * 3.4f, unit * 1.5f, all, fade(0xffff7f86, .30f + .45f * rise), 2);
    gfxGlow(sx, sy, unit * 1.5f, unit * .95f, all, fade(0xffffb169, .35f + .5f * rise), 2);
    gfxDisc(sx, sy, r * 1.06f, 0x40fff0c8);
    gfxDisc(sx, sy, r, blend(0xffffc98e, 0xfffff0cc, rise));
    static const Ink peaks[] = {0xff9a5f96, 0xff6d4a8f, 0xff463874, 0xff2b2453, 0xff191532};
    float *top = malloc((size_t)(w + 2) * sizeof(float));
    if (!top)
        return;
    float step = (1 - land) / 5.2f;
    for (int k = 0; k < 5; k++) {
        float lit = (4 - k) * .085f * (.4f + .6f * rise);
        for (int x = 0; x <= (int)w; x++) {
            float dx = (x - sx) / unit;
            top[x] = h * (land + step * k) +
                     unit * (.115f - .012f * k) * (float)ridge(x / (unit * (.95f - .09f * k)) + 40 + k * 14, 7 + k) +
                     unit * .07f * expf(-dx * dx * 1.4f); // A valley under the sun.
        }
        gfxTerrain(all, top, blend(peaks[k], 0xffff9a86, lit), blend(peaks[k], ink.night, .55f),
                   unit * (.42f - .04f * k));
    }
    // Evergreens on the near ridge.
    for (float x = 0; x < w; x += unit * (.012f + .02f * (grain((U)(x * 7), 99) % 100) / 100)) {
        U n = grain((U)(x * 3), 114);
        float base = top[(int)x] + unit * .04f, ht = unit * (.035f + .075f * (n % 71) / 71);
        for (int tier = 0; tier < 3; tier++) {
            float y = base - ht * (.28f * tier), half = ht * (.21f - .05f * tier);
            float p[] = {x - half, y, x, y - ht * .52f, x + half, y};
            gfxPolygon(p, 3, 0xff120f24);
        }
    }
    free(top);
}
static void scene(Scene *s, Box b, float at, float rise, float land) {
    int w = (int)wide(b), h = (int)tall(b);
    if (contrast) {
        gfxFill(b, ink.night);
        return;
    }
    rise = floorf(rise * 200) / 200;
    if (!s->picture || s->w != w || s->h != h || s->sun != rise || s->at != at || s->land != land) {
        pictureFree(s->picture);
        s->picture = NULL;
        if (pictureBegin(w, h)) {
            paintScene((float)w, (float)h, at, rise, land);
            s->picture = pictureEnd();
        }
        s->w = w, s->h = h, s->sun = rise, s->at = at, s->land = land;
    }
    if (s->picture)
        pictureDraw(s->picture, b, NULL, 1);
    else
        gfxFill(b, ink.night);
}
static void dropScene(Scene *s) {
    pictureFree(s->picture);
    s->picture = NULL;
}
