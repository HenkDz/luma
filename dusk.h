// The header is drawn once per window size. It is independent of the file index.
#include <math.h>
static HFONT displayFace, figureFace;
static HBITMAP horizon;
static int skyW, skyH;
static COLORREF blend(COLORREF a, COLORREF b, double t) {
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    return RGB(GetRValue(a) * (1 - t) + GetRValue(b) * t, GetGValue(a) * (1 - t) + GetGValue(b) * t,
               GetBValue(a) * (1 - t) + GetBValue(b) * t);
}
static U noiseAt(U x, U y) {
    U s = x * 2747636419u + y * 2654435769u;
    s ^= s >> 15;
    s *= 2246822519u;
    return s ^ (s >> 13);
}
static double ridge(double x, int seed) {
    double v = 0;
    for (int i = 0; i < 6; i++) {
        int k = (int)x;
        v += ((1 - x + k) * (noiseAt(k, seed) % 1000) + (x - k) * (noiseAt(k + 1, seed) % 1000) -
              500) /
             (500. * (1 << i));
        x = 2 * x + 17;
    }
    return v;
}
static U dibColor(COLORREF c) { return RGB(GetBValue(c), GetGValue(c), GetRValue(c)); }
static void buildHorizon(HDC dc, int w, int h) {
    if (horizon && w == skyW && h == skyH)
        return;
    if (horizon)
        DeleteObject(horizon);
    skyW = w;
    skyH = h;
    BITMAPINFO bi = {0};
    bi.bmiHeader = (BITMAPINFOHEADER){.biSize = sizeof(BITMAPINFOHEADER),
                                      .biWidth = w,
                                      .biHeight = -h,
                                      .biPlanes = 1,
                                      .biBitCount = 32,
                                      .biCompression = BI_RGB};
    U *px = NULL;
    horizon = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void **)&px, NULL, 0);
    if (!horizon)
        return;
    double sun = page ? w * .535 : w * .5 + D(34);
    COLORREF peaks[] = {RGB(192, 117, 158), RGB(129, 89, 163), RGB(75, 61, 129), RGB(45, 40, 86),
                        RGB(24, 23, 48)};
    for (int x = 0; x < w; x++) {
        double dx = (x - sun) / h;
        double glow = exp(-dx * dx * .22);
        double horizonY[5];
        for (int k = 0; k < 5; k++) {
            double f = 0.55 + k * .107 - .22 * min(1., fabs(dx) * .49) +
                       .148 * ridge(x / (h * .91) + k * 14, 7 + k);
            horizonY[k] = f + exp(-dx * dx * 2.) * .16;
        }
        for (int y = 0; y < h; y++) {
            double v = y / (double)h;
            U n = noiseAt(x, y);
            COLORREF c = blend(RGB(33, 26, 74), RGB(139, 99, 189), v * 1.42);
            c = blend(c, RGB(255, 134, 128), glow * (v * 1.48 + .12));
            double d = dx * dx + (v - .46) * (v - .46);
            c = blend(c, RGB(255, 193, 117), .9 * exp(-d * 4.8));
            if (d < .0484)
                c = blend(RGB(255, 250, 213), RGB(255, 194, 127), v - .2);
            else if (n % 380 == 1 && v < .52)
                c = blend(c, RGB(255, 245, 231), .24 + .64 * (n % 17) / 17.);
            for (int k = 0; k < 5; k++)
                if (v >= horizonY[k])
                    c = blend(peaks[k], RGB(255, 149, 126), glow * (4 - k) * .11);
            c = blend(c, INK, max(0., 1. - glow) * .86);
            c = blend(c, (n & 1) ? NAV : BG, (n % 32) / 1170.);
            px[y * w + x] = dibColor(c);
        }
    }
    // Fine evergreen silhouettes on the near ridge.
    for (int x = 1; x < w - 1; x += 2 + (noiseAt(x, 99) % 5)) {
        U n = noiseAt(x, 114);
        int base =
            h * (.99 - .20 * min(1., fabs((x - sun) / h) * .45) + .10 * ridge(x / (h * 1.6), 9));
        int ht = (int)(h * (.035 + .19 * (n % 71) / 71.));
        for (int j = 0; j < ht; j++) {
            int y = base - ht + j, span = (int)(j * (.09 + .14 * (noiseAt(j, x) % 100) / 100.));
            if (y >= 0 && y < h)
                for (int i = max(0, x - span); i <= min(w - 1, x + span); i++)
                    px[y * w + i] = dibColor(BG);
        }
        for (int y = max(0, base); y < h; y++)
            for (int i = x; i < min(w, x + 7); i++)
                px[y * w + i] = dibColor(BG);
    }
}
static void skySlice(HDC dc, int x, int y, int w, int h) {
    if (!horizon)
        return;
    HDC mem = CreateCompatibleDC(dc);
    HGDIOBJ prior = SelectObject(mem, horizon);
    BitBlt(dc, 0, 0, w, h, mem, x, y, SRCCOPY);
    SelectObject(mem, prior);
    DeleteDC(mem);
}
static HFONT editorial(int sz) {
    return CreateFontW(-D(sz), 0, 0, 0, 400, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY,
                       DEFAULT_PITCH, L"Georgia");
}
static void emblem(HDC dc, int x, int y) {
    HGDIOBJ pen = SelectObject(dc, GetStockObject(NULL_PEN)),
            brush = SelectObject(dc, GetStockObject(DC_BRUSH));
    for (int k = 0; k < 12; k++) {
        double a = k * .52359878, b = cos(a), c = sin(a);
        int radius = D(k % 3 ? 14 : 19);
        POINT p[] = {{x + b * D(3) - c * D(2), y + c * D(3) + b * D(2)},
                     {x + b * radius, y + c * radius},
                     {x + b * D(3) + c * D(2), y + c * D(3) - b * D(2)},
                     {x, y}};
        SetDCBrushColor(dc, blend(RGB(255, 186, 110), RGB(255, 117, 149), .5 + .5 * c));
        Polygon(dc, p, 4);
    }
    SelectObject(dc, pen);
    SelectObject(dc, brush);
}
static void topbar(HDC dc, int width) {
    RECT client;
    GetClientRect(app, &client);
    int h = page == 1 ? min(D(222), max(D(68), client.bottom - D(600))) : D(page ? 68 : 84);
    int row = page ? D(68) : h;
    buildHorizon(dc, width, h);
    fill(dc, (RECT){0, 0, width, h}, INK);
    skySlice(dc, 0, 0, width, h);
    emblem(dc, D(38), row / 2);
    textAt(dc, D(63), 0, D(94), row, L"Luma", displayFace, NAV, 0);
    if (page)
        textAt(dc, D(167), 0, D(230), row, tree ? L"Folder tree" : L"File search", medium, NAV, 0);
}
