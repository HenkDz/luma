// DirectWrite text plus a small software rasterizer, behind the C interface in gfx.h.
// Everything draws into one 32-bit DIB. Direct2D was measured first: its software path loads
// WARP and costs 25 to 40 MiB per process, several times more than the whole of Luma.
#include "gfx.h"
#include <dwrite.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

struct Picture {
    IDWriteBitmapRenderTarget *text;
    uint32_t *px;
    int w, h, stride;
};
struct Font {
    int face, weight;
    float size;
    IDWriteTextFormat *format;
};
struct Clip {
    int l, t, r, b;
};
static IDWriteFactory *writer;
static IDWriteGdiInterop *interop;
static IDWriteRenderingParams *params;
static Picture screen, side, *target;
static HDC screenDC;
static Clip clips[16], clip, screenClip;
static int clipDepth, screenDepth;
static Font fonts[48];
static int fontCount;

template <class T> static void drop(T *&p) {
    if (p)
        p->Release();
    p = nullptr;
}
static inline float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static inline int mini(int a, int b) { return a < b ? a : b; }
static inline int maxi(int a, int b) { return a > b ? a : b; }
static inline int snap(float v) { return (int)floorf(v + .5f); }

// Source-over with an extra coverage from 0 to 256.
static inline uint32_t over(uint32_t below, Ink c, unsigned coverage) {
    unsigned a = ((c >> 24) + (c >> 31)) * coverage >> 8, b = 256 - a;
    uint32_t rb = ((below & 0xff00ff) * b + (c & 0xff00ff) * a) >> 8 & 0xff00ff;
    uint32_t g = ((below & 0xff00) * b + (c & 0xff00) * a) >> 8 & 0xff00;
    return rb | g;
}
static Ink mix(Ink x, Ink y, float t) {
    t = clampf(t, 0, 1);
    Ink out = 0;
    for (int s = 0; s < 32; s += 8) {
        float a = (float)(x >> s & 255), b = (float)(y >> s & 255);
        out |= (Ink)(a + (b - a) * t + .5f) << s;
    }
    return out;
}
static inline uint32_t hash(uint32_t x, uint32_t y) {
    uint32_t s = x * 2747636419u + y * 2654435769u;
    s ^= s >> 15;
    s *= 2246822519u;
    return s ^ (s >> 13);
}
static inline uint32_t *row(int y) { return target->px + (size_t)y * target->stride; }
static Clip inside(Box b) {
    return {maxi(snap(b.l), clip.l), maxi(snap(b.t), clip.t), mini(snap(b.r), clip.r),
            mini(snap(b.b), clip.b)};
}
static void span(uint32_t *p, int n, Ink c, unsigned coverage) {
    if (n <= 0)
        return;
    if ((c >> 24) == 255 && coverage >= 256) {
        uint32_t v = c & 0xffffff;
        for (int i = 0; i < n; i++)
            p[i] = v;
        return;
    }
    for (int i = 0; i < n; i++)
        p[i] = over(p[i], c, coverage);
}

// Surfaces --------------------------------------------------------------------------------
static int makeSurface(Picture *p, HDC dc, int w, int h) {
    if (p->text && p->w == w && p->h == h)
        return 1;
    HRESULT hr = p->text ? p->text->Resize(w, h) : interop->CreateBitmapRenderTarget(dc, w, h, &p->text);
    if (FAILED(hr))
        return 0;
    p->text->SetPixelsPerDip(1);
    DIBSECTION d = {};
    if (!GetObjectW(GetCurrentObject(p->text->GetMemoryDC(), OBJ_BITMAP), sizeof d, &d) ||
        !d.dsBm.bmBits || d.dsBm.bmBitsPixel != 32)
        return 0;
    p->px = (uint32_t *)d.dsBm.bmBits;
    p->w = w;
    p->h = h;
    p->stride = d.dsBm.bmWidthBytes / 4;
    return 1;
}
int gfxStart(void) {
    if (writer)
        return 1;
    return SUCCEEDED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                         reinterpret_cast<IUnknown **>(&writer))) &&
           SUCCEEDED(writer->GetGdiInterop(&interop)) &&
           SUCCEEDED(writer->CreateRenderingParams(&params));
}
void gfxStop(void) {
    for (int i = 0; i < fontCount; i++)
        drop(fonts[i].format);
    fontCount = 0;
    drop(screen.text);
    screen = Picture{};
    drop(params);
    drop(interop);
    drop(writer);
}
int gfxBegin(HDC dc, int w, int h, const RECT *dirty) {
    if (!writer || w < 1 || h < 1 || !makeSurface(&screen, dc, w, h))
        return 0;
    target = &screen;
    screenDC = dc;
    clip = {maxi(0, dirty->left), maxi(0, dirty->top), mini(w, dirty->right), mini(h, dirty->bottom)};
    clipDepth = 0;
    return 1;
}
void gfxEnd(void) {
    Clip c = clipDepth ? clips[0] : clip;
    HDC mem = screen.text->GetMemoryDC();
    GdiFlush();
    BitBlt(screenDC, c.l, c.t, c.r - c.l, c.b - c.t, mem, c.l, c.t, SRCCOPY);
    target = nullptr;
}
int pictureBegin(int w, int h) {
    HDC dc = target ? screenDC : GetDC(nullptr);
    side = Picture{};
    int ok = w > 0 && h > 0 && makeSurface(&side, dc, w, h);
    if (!target)
        ReleaseDC(nullptr, dc);
    if (!ok) {
        drop(side.text);
        return 0;
    }
    screenClip = clip;
    screenDepth = clipDepth;
    target = &side;
    clip = {0, 0, w, h};
    return 1;
}
Picture *pictureEnd(void) {
    Picture *p = (Picture *)malloc(sizeof *p);
    if (p)
        *p = side;
    else
        drop(side.text);
    GdiFlush();
    side = Picture{};
    target = &screen;
    clip = screenClip;
    clipDepth = screenDepth;
    return p;
}
void pictureFree(Picture *p) {
    if (p) {
        drop(p->text);
        free(p);
    }
}
void gfxPushClip(Box b) {
    if (clipDepth < 16)
        clips[clipDepth] = clip;
    clipDepth++;
    clip = inside(b);
}
void gfxPopClip(void) {
    clipDepth--;
    if (clipDepth < 16)
        clip = clips[clipDepth];
}

// Shapes ----------------------------------------------------------------------------------
void gfxFill(Box b, Ink c) {
    Clip r = inside(b);
    for (int y = r.t; y < r.b; y++)
        span(row(y) + r.l, r.r - r.l, c, 256);
}
struct Rounded {
    float l, t, r, b, radius;
    // Horizontal inset of the edge at the center of row y, or 0 on straight parts.
    float inset(int y) const {
        float v = y + .5f, d = v < t + radius ? t + radius - v : v > b - radius ? v - b + radius : 0;
        return d <= 0 ? 0 : d >= radius ? radius : radius - sqrtf(radius * radius - d * d);
    }
    float cover(int x, int y) const {
        float px = x + .5f, py = y + .5f;
        float dx = maxf(l + radius - px, px - r + radius), dy = maxf(t + radius - py, py - b + radius);
        if (dx <= 0 || dy <= 0)
            return px > l && px < r && py > t && py < b ? 1.f : 0.f;
        return clampf(radius - sqrtf(dx * dx + dy * dy) + .5f, 0, 1);
    }
    static float maxf(float a, float b) { return a > b ? a : b; }
};
template <class Paint> static void rounded(Box box, float radius, Paint paint) {
    Box b = {(float)snap(box.l), (float)snap(box.t), (float)snap(box.r), (float)snap(box.b)};
    Rounded s = {b.l, b.t, b.r, b.b, 0};
    s.radius = clampf(radius, 0, Rounded::maxf(0, (b.r - b.l < b.b - b.t ? b.r - b.l : b.b - b.t) / 2));
    Clip r = inside(b);
    for (int y = r.t; y < r.b; y++) {
        uint32_t *p = row(y);
        int edge = s.radius < .5f ? 0 : (int)ceilf(s.inset(y)) + 1;
        if (y + .5f >= s.t + s.radius && y + .5f <= s.b - s.radius)
            edge = 0;
        int a = mini(maxi(r.l, (int)b.l + edge), r.r), z = maxi(mini(r.r, (int)b.r - edge), a);
        for (int x = r.l; x < a; x++)
            paint(p + x, 1, x, y, (unsigned)(s.cover(x, y) * 256));
        if (z > a)
            paint(p + a, z - a, a, y, 256);
        for (int x = z; x < r.r; x++)
            paint(p + x, 1, x, y, (unsigned)(s.cover(x, y) * 256));
    }
}
void gfxRound(Box b, float radius, Ink c) {
    rounded(b, radius, [=](uint32_t *p, int n, int, int, unsigned k) { span(p, n, c, k); });
}
void gfxRoundFade(Box b, float radius, Ink top, Ink bottom) {
    float h = b.b - b.t;
    rounded(b, radius, [=](uint32_t *p, int n, int, int y, unsigned k) {
        span(p, n, mix(top, bottom, (y - b.t) / h), k);
    });
}
void gfxRoundSweep(Box b, float radius, Ink left, Ink right) {
    float w = b.r - b.l;
    rounded(b, radius, [=](uint32_t *p, int n, int x, int, unsigned k) {
        for (int i = 0; i < n; i++)
            p[i] = over(p[i], mix(left, right, (x + i - b.l) / w), k);
    });
}
void gfxOutline(Box box, float radius, float width, Ink c) {
    Rounded o = {(float)snap(box.l), (float)snap(box.t), (float)snap(box.r), (float)snap(box.b), radius};
    float w = Rounded::maxf(1, floorf(width + .5f));
    Rounded i = {o.l + w, o.t + w, o.r - w, o.b - w, Rounded::maxf(0, radius - w)};
    Clip r = inside(box);
    int corner = (int)ceilf(Rounded::maxf(radius, w)) + 1;
    for (int y = r.t; y < r.b; y++) {
        uint32_t *p = row(y);
        int middle = y >= o.t + corner && y < o.b - corner;
        for (int x = r.l; x < r.r; x++) {
            // Skip the hollow part and take the straight top and bottom edges in one go.
            if (x == (int)o.l + corner && (int)o.r - corner > x) {
                int end = mini((int)o.r - corner, r.r);
                if (!middle && (y < o.t + w || y >= o.b - w))
                    span(p + x, end - x, c, 256);
                x = end;
                if (x >= r.r)
                    break;
            }
            float k = o.cover(x, y) - i.cover(x, y);
            if (k > 0)
                p[x] = over(p[x], c, (unsigned)(k * 256));
        }
    }
}
void gfxShadow(Box b, float radius, float spread, Ink c) {
    Clip r = inside({b.l - spread, b.t - spread, b.r + spread, b.b + spread});
    for (int y = r.t; y < r.b; y++) {
        uint32_t *p = row(y);
        for (int x = r.l; x < r.r; x++) {
            float dx = Rounded::maxf(b.l + radius - x, x - b.r + radius),
                  dy = Rounded::maxf(b.t + radius - y, y - b.b + radius);
            if (dx < 0 && dy < 0 && x > b.l + radius && x < b.r - radius) {
                x = maxi(x, mini((int)(b.r - radius), r.r) - 1); // Never step back: the edge may be fractional.
                continue;
            }
            dx = Rounded::maxf(dx, 0);
            dy = Rounded::maxf(dy, 0);
            float d = 1 - (sqrtf(dx * dx + dy * dy) - radius) / spread;
            if (d > 0)
                p[x] = over(p[x], c, (unsigned)(256 * (d >= 1 ? 1 : d * d * d)));
        }
    }
}
void gfxDisc(float cx, float cy, float radius, Ink c) {
    Clip r = inside({cx - radius - 1, cy - radius - 1, cx + radius + 1, cy + radius + 1});
    for (int y = r.t; y < r.b; y++)
        for (int x = r.l; x < r.r; x++) {
            float dx = x + .5f - cx, dy = y + .5f - cy;
            float k = clampf(radius - sqrtf(dx * dx + dy * dy) + .5f, 0, 1);
            if (k > 0)
                row(y)[x] = over(row(y)[x], c, (unsigned)(k * 256));
        }
}
// Even-odd fill with four sub-scanlines and exact horizontal coverage.
void gfxPolygon(const float *xy, int n, Ink c) {
    if (n < 3)
        return;
    Box b = {xy[0], xy[1], xy[0], xy[1]};
    for (int i = 1; i < n; i++) {
        b.l = fminf(b.l, xy[2 * i]);
        b.r = fmaxf(b.r, xy[2 * i]);
        b.t = fminf(b.t, xy[2 * i + 1]);
        b.b = fmaxf(b.b, xy[2 * i + 1]);
    }
    Clip r = inside({floorf(b.l), floorf(b.t), ceilf(b.r), ceilf(b.b)});
    float cover[512];
    int width = mini(r.r - r.l, 512);
    for (int y = r.t; y < r.b && width > 0; y++) {
        memset(cover, 0, width * sizeof(float));
        for (int s = 0; s < 4; s++) {
            float v = y + (s + .5f) / 4, cross[16];
            int m = 0;
            for (int i = 0; i < n && m < 16; i++) {
                const float *p = xy + 2 * i, *q = xy + 2 * ((i + 1) % n);
                if ((p[1] <= v) != (q[1] <= v)) {
                    float x = p[0] + (v - p[1]) * (q[0] - p[0]) / (q[1] - p[1]);
                    int k = m++;
                    while (k && cross[k - 1] > x) {
                        cross[k] = cross[k - 1];
                        k--;
                    }
                    cross[k] = x;
                }
            }
            for (int k = 0; k + 1 < m; k += 2) {
                float a = clampf(cross[k] - r.l, 0, (float)width),
                      z = clampf(cross[k + 1] - r.l, 0, (float)width);
                for (int x = (int)a; x < width && x < z; x++)
                    cover[x] += (fminf(z, x + 1.f) - fmaxf(a, (float)x)) / 4;
            }
        }
        for (int x = 0; x < width; x++)
            if (cover[x] > .002f)
                row(y)[r.l + x] = over(row(y)[r.l + x], c, (unsigned)(fminf(cover[x], 1) * 256));
    }
}
void gfxRing(float cx, float cy, float radius, float width, float from, float to, Ink c) {
    Clip r = inside({cx - radius - 1, cy - radius - 1, cx + radius + 1, cy + radius + 1});
    int whole = to - from > .9999f;
    if (to <= from)
        return;
    for (int y = r.t; y < r.b; y++)
        for (int x = r.l; x < r.r; x++) {
            float dx = x + .5f - cx, dy = y + .5f - cy, d = sqrtf(dx * dx + dy * dy);
            float k = clampf(fminf(radius - d, d - radius + width) + .5f, 0, 1);
            if (k <= 0)
                continue;
            if (!whole) {
                float a = atan2f(dx, -dy) / 6.2831853f;
                a += a < 0;
                k *= clampf(fminf(to - a, a - from) * 6.2831853f * d + .5f, 0, 1);
            }
            if (k > 0)
                row(y)[x] = over(row(y)[x], c, (unsigned)(k * 256));
        }
}
void gfxSky(Box b, const Ink *c, const float *at, int n) {
    Clip r = inside(b);
    for (int y = r.t; y < r.b; y++) {
        float t = (y - b.t) / (b.b - b.t);
        int i = 0;
        while (i < n - 2 && t > at[i + 1])
            i++;
        t = clampf((t - at[i]) / (at[i + 1] - at[i]), 0, 1);
        float v[3];
        for (int s = 0; s < 3; s++) {
            float p = (float)(c[i] >> 8 * s & 255), q = (float)(c[i + 1] >> 8 * s & 255);
            v[s] = p + (q - p) * t;
        }
        uint32_t *px = row(y);
        for (int x = r.l; x < r.r; x++) {
            float d = (hash(x, y) & 1023) / 1024.f;
            px[x] = (int)(v[0] + d) | (int)(v[1] + d) << 8 | (int)(v[2] + d) << 16;
        }
    }
}
void gfxGlow(float cx, float cy, float rx, float ry, Box area, Ink c, float power) {
    Clip r = inside(area);
    float alpha = (c >> 24) / 255.f;
    float v[3] = {(float)(c & 255), (float)(c >> 8 & 255), (float)(c >> 16 & 255)};
    for (int y = r.t; y < r.b; y++) {
        float dy = (y + .5f - cy) / ry, reach = 1 - dy * dy;
        if (reach <= 0)
            continue;
        reach = sqrtf(reach) * rx;
        uint32_t *px = row(y);
        int end = mini(r.r, (int)(cx + reach) + 1);
        for (int x = maxi(r.l, (int)(cx - reach)); x < end; x++) {
            float dx = (x + .5f - cx) / rx, k = 1 - sqrtf(dx * dx + dy * dy);
            if (k <= 0)
                continue;
            k = alpha * (power == 2 ? k * k : powf(k, power));
            float d = (hash(x, y) & 1023) / 1024.f;
            uint32_t p = px[x], out = 0;
            for (int s = 0; s < 3; s++) {
                float q = (float)(p >> 8 * s & 255);
                out |= (uint32_t)(q + (v[s] - q) * k + d) << 8 * s;
            }
            px[x] = out;
        }
    }
}
void gfxTerrain(Box b, const float *tops, Ink top, Ink bottom, float depth) {
    Clip r = inside(b);
    int left = snap(b.l), n = snap(b.r) - left, reach = maxi(1, (int)(depth * .5f));
    // The light follows a smoothed ridge line, or every notch in it would draw a streak down the slope.
    float *soft = (float *)malloc((size_t)maxi(1, n) * sizeof(float)), sum = 0;
    if (!soft)
        return;
    for (int x = -reach; x < n + reach; x++) {
        sum += tops[mini(n - 1, maxi(0, x))];
        if (x >= reach) {
            soft[x - reach] = sum / (2 * reach + 1);
            sum -= tops[maxi(0, x - 2 * reach)];
        }
    }
    for (int y = r.t; y < r.b; y++) {
        uint32_t *px = row(y);
        for (int x = r.l; x < r.r; x++) {
            float d = y + 1 - tops[x - left], shade = y + 1 - soft[x - left] + depth * .15f;
            if (d > 0)
                px[x] = over(px[x], mix(top, bottom, clampf((shade + (hash(x, y) & 7) * .5f) / depth, 0, 1)),
                             (unsigned)(fminf(d, 1) * 256));
        }
    }
    free(soft);
}
void pictureDraw(const Picture *p, Box to, const Box *from, float opacity) {
    if (!p || opacity <= 0)
        return;
    Box src = from ? *from : Box{0, 0, (float)p->w, (float)p->h};
    Clip r = inside(to);
    unsigned k = (unsigned)(clampf(opacity, 0, 1) * 256);
    float sx = (src.r - src.l) / (to.r - to.l), sy = (src.b - src.t) / (to.b - to.t);
    if (fabsf(sx - 1) < 1e-4f && fabsf(sy - 1) < 1e-4f) {
        int ox = snap(src.l) - snap(to.l), oy = snap(src.t) - snap(to.t);
        r.l = maxi(r.l, -ox);
        r.t = maxi(r.t, -oy);
        r.r = mini(r.r, p->w - ox);
        r.b = mini(r.b, p->h - oy);
        for (int y = r.t; y < r.b && r.r > r.l; y++) {
            const uint32_t *in = p->px + (size_t)(y + oy) * p->stride + ox;
            uint32_t *out = row(y);
            if (k == 256)
                memcpy(out + r.l, in + r.l, (size_t)(r.r - r.l) * 4);
            else
                for (int x = r.l; x < r.r; x++)
                    out[x] = over(out[x], in[x] | 0xff000000, k);
        }
        return;
    }
    int step = (int)(sx * 65536);
    for (int y = r.t; y < r.b; y++) {
        int v = (int)((src.t + (y + .5f - to.t) * sy - .5f) * 256);
        v = mini(maxi(v, 0), (p->h - 1) << 8);
        const uint32_t *a = p->px + (size_t)(v >> 8) * p->stride,
                       *b = (v >> 8) + 1 < p->h ? a + p->stride : a;
        uint32_t fy = v & 255, *out = row(y);
        long long u = (long long)((src.l + (r.l + .5f - to.l) * sx - .5f) * 65536);
        long long limit = (long long)(p->w - 1) << 16;
        for (int x = r.l; x < r.r; x++, u += step) {
            long long w = u < 0 ? 0 : u > limit ? limit : u;
            int i = (int)(w >> 16), j = i + 1 < p->w ? i + 1 : i;
            uint32_t fx = (uint32_t)(w >> 8) & 255;
            const uint32_t m = 0xff00ff;
#define LERP(p0, p1, f)                                                                            \
    ((((p0) & m) * (256 - (f)) + ((p1) & m) * (f)) >> 8 & m) |                                     \
        ((((p0) >> 8 & m) * (256 - (f)) + ((p1) >> 8 & m) * (f)) & ~m)
            uint32_t s = LERP(a[i], a[j], fx), t = LERP(b[i], b[j], fx), c = LERP(s, t, fy);
#undef LERP
            out[x] = k == 256 ? c & 0xffffff : over(out[x], c | 0xff000000, k);
        }
    }
}

// Text ------------------------------------------------------------------------------------
class Renderer : public IDWriteTextRenderer {
  public:
    COLORREF ink;
    // DirectWrite probes for newer renderer interfaces. Claim only the ones implemented here.
    STDMETHOD(QueryInterface)(REFIID id, void **out) {
        int known = id == __uuidof(IUnknown) || id == __uuidof(IDWritePixelSnapping) ||
                    id == __uuidof(IDWriteTextRenderer);
        *out = known ? this : nullptr;
        return known ? S_OK : E_NOINTERFACE;
    }
    STDMETHOD_(ULONG, AddRef)() { return 1; }
    STDMETHOD_(ULONG, Release)() { return 1; }
    STDMETHOD(IsPixelSnappingDisabled)(void *, BOOL *off) {
        *off = FALSE;
        return S_OK;
    }
    STDMETHOD(GetCurrentTransform)(void *, DWRITE_MATRIX *m) {
        *m = {1, 0, 0, 1, 0, 0};
        return S_OK;
    }
    STDMETHOD(GetPixelsPerDip)(void *, FLOAT *v) {
        *v = 1;
        return S_OK;
    }
    STDMETHOD(DrawGlyphRun)
    (void *, FLOAT x, FLOAT y, DWRITE_MEASURING_MODE mode, const DWRITE_GLYPH_RUN *run,
     const DWRITE_GLYPH_RUN_DESCRIPTION *, IUnknown *) {
        float em = run->fontEmSize, end = x + em;
        for (UINT32 i = 0; i < run->glyphCount; i++)
            end += run->glyphAdvances ? run->glyphAdvances[i] : em;
        Clip all = {maxi(0, (int)(x - em)), maxi(0, (int)(y - 1.5f * em)), mini(target->w, (int)end + 1),
                    mini(target->h, (int)(y + .7f * em) + 1)};
        if (all.l >= all.r || all.t >= all.b)
            return S_OK;
        if (all.l >= clip.l && all.r <= clip.r && all.t >= clip.t && all.b <= clip.b)
            return target->text->DrawGlyphRun(x, y, mode, run, params, ink, nullptr);
        // DirectWrite ignores the clip region of the DC, so put back what lies outside our clip.
        int w = all.r - all.l, h = all.b - all.t;
        uint32_t *kept = (uint32_t *)malloc((size_t)w * h * 4);
        if (!kept)
            return S_OK;
        GdiFlush();
        for (int i = 0; i < h; i++)
            memcpy(kept + (size_t)i * w, row(all.t + i) + all.l, (size_t)w * 4);
        HRESULT hr = target->text->DrawGlyphRun(x, y, mode, run, params, ink, nullptr);
        GdiFlush();
        for (int i = 0; i < h; i++) {
            int inRow = all.t + i >= clip.t && all.t + i < clip.b;
            int l = inRow ? mini(maxi(clip.l, all.l), all.r) : all.r, r = inRow ? maxi(mini(clip.r, all.r), l) : all.r;
            memcpy(row(all.t + i) + all.l, kept + (size_t)i * w, (size_t)(l - all.l) * 4);
            memcpy(row(all.t + i) + r, kept + (size_t)i * w + (r - all.l), (size_t)(all.r - r) * 4);
        }
        free(kept);
        return hr;
    }
    STDMETHOD(DrawUnderline)(void *, FLOAT, FLOAT, const DWRITE_UNDERLINE *, IUnknown *) { return S_OK; }
    STDMETHOD(DrawStrikethrough)(void *, FLOAT, FLOAT, const DWRITE_STRIKETHROUGH *, IUnknown *) {
        return S_OK;
    }
    STDMETHOD(DrawInlineObject)
    (void *context, FLOAT x, FLOAT y, IDWriteInlineObject *object, BOOL sideways, BOOL rtl,
     IUnknown *effect) {
        return object->Draw(context, this, x, y, sideways, rtl, effect);
    }
};
static int installed(const WCHAR *family) {
    IDWriteFontCollection *all = nullptr;
    UINT32 index;
    BOOL found = FALSE;
    if (SUCCEEDED(writer->GetSystemFontCollection(&all, FALSE)))
        all->FindFamilyName(family, &index, &found);
    drop(all);
    return found;
}
static const WCHAR *family(int face) {
    static const WCHAR *names[FACES];
    if (!names[face]) {
        static const WCHAR *wanted[FACES][3] = {
            {L"Segoe UI Variable Text", L"Segoe UI", L"Segoe UI"},
            {L"Sitka Display", L"Sitka", L"Georgia"},
            {L"Segoe Fluent Icons", L"Segoe MDL2 Assets", L"Segoe UI Symbol"},
            {L"Cascadia Mono", L"Consolas", L"Courier New"}};
        int i = 0;
        while (i < 2 && !installed(wanted[face][i]))
            i++;
        names[face] = wanted[face][i];
    }
    return names[face];
}
int gfxFont(int face, float size, int weight) {
    for (int i = 0; i < fontCount; i++)
        if (fonts[i].face == face && fonts[i].size == size && fonts[i].weight == weight)
            return i;
    if (fontCount == ARRAYSIZE(fonts) || !writer)
        return 0;
    Font f = {face, weight, size, nullptr};
    if (FAILED(writer->CreateTextFormat(family(face), nullptr, (DWRITE_FONT_WEIGHT)weight,
                                        DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size,
                                        L"", &f.format)))
        return 0;
    f.format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    f.format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    IDWriteInlineObject *dots = nullptr;
    if (SUCCEEDED(writer->CreateEllipsisTrimmingSign(f.format, &dots))) {
        DWRITE_TRIMMING trim = {DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        f.format->SetTrimming(&trim, dots);
        drop(dots);
    }
    fonts[fontCount] = f;
    return fontCount++;
}
static IDWriteTextLayout *lay(const WCHAR *s, int n, int font, float w, float h) {
    IDWriteTextLayout *t = nullptr;
    if (n < 0)
        n = (int)wcslen(s);
    if (n && font < fontCount)
        writer->CreateTextLayout(s, n, fonts[font].format, w, h, &t);
    if (t && fonts[font].face == FACE_DISPLAY) { // Sitka's default figures dip below the line.
        static IDWriteTypography *lining;
        if (!lining && SUCCEEDED(writer->CreateTypography(&lining)))
            lining->AddFontFeature({DWRITE_FONT_FEATURE_TAG_LINING_FIGURES, 1});
        if (lining)
            t->SetTypography(lining, {0, (UINT32)n});
    }
    return t;
}
static void show(IDWriteTextLayout *t, float x, float y, Ink c) {
    Renderer renderer;
    renderer.ink = RGB(c >> 16 & 255, c >> 8 & 255, c & 255);
    t->Draw(nullptr, &renderer, x, y);
}
void gfxText(const WCHAR *s, int n, Box b, int font, Ink c, int align) {
    if (b.r <= b.l || b.b <= clip.t || b.t >= clip.b || b.r <= clip.l || b.l >= clip.r)
        return;
    IDWriteTextLayout *t = lay(s, n, font, b.r - b.l, b.b - b.t);
    if (!t)
        return;
    if (align)
        t->SetTextAlignment(align == TEXT_RIGHT ? DWRITE_TEXT_ALIGNMENT_TRAILING
                                                : DWRITE_TEXT_ALIGNMENT_CENTER);
    show(t, b.l, b.t, c);
    drop(t);
}
float gfxWrap(const WCHAR *s, int n, Box b, int font, Ink c, int draw) {
    IDWriteTextLayout *t = lay(s, n, font, b.r - b.l, 100000);
    if (!t)
        return 0;
    t->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
    t->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    DWRITE_TEXT_METRICS m = {};
    t->GetMetrics(&m);
    if (draw)
        show(t, b.l, b.t, c);
    drop(t);
    return m.height;
}
float gfxWidth(const WCHAR *s, int n, int font) {
    IDWriteTextLayout *t = lay(s, n, font, 100000, 100);
    if (!t)
        return 0;
    DWRITE_TEXT_METRICS m = {};
    t->GetMetrics(&m);
    drop(t);
    return m.widthIncludingTrailingWhitespace;
}
