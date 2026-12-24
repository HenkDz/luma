// Top eight types plus an explicit remainder, measured against the entire scan.
static void distribution(HDC dc, int cx, int cy, int radius, Q total) {
    static double prev[9];
    static int side;
    static U *pixels;
    static BITMAPINFO info;
    double ends[9] = {0}, sum = 0;
    int n = radius * 2;
    for (int i = 0; i < 8; i++) {
        if (i < kindCount && total)
            sum += (double)kindBytes(kinds + i) / total;
        ends[i] = sum;
    }
    ends[8] = 1.;
    if (!pixels || n != side || memcmp(prev, ends, sizeof(ends))) {
        free(pixels);
        pixels = malloc(n * n * sizeof(U));
        if (!pixels)
            return;
        side = n;
        memcpy(prev, ends, sizeof(ends));
        info.bmiHeader = (BITMAPINFOHEADER){.biSize = sizeof(BITMAPINFOHEADER),
                                            .biWidth = n,
                                            .biHeight = -n,
                                            .biPlanes = 1,
                                            .biBitCount = 32,
                                            .biCompression = BI_RGB};
        for (int y = 0; y < n; y++)
            for (int x = 0; x < n; x++) {
                double dx = x + .5 - radius, dy = y + .5 - radius, r = sqrt(dx * dx + dy * dy);
                COLORREF c = WHITE;
                if (r > radius - D(15) && r <= radius) {
                    double angle = atan2(dx, -dy) / 6.283185307;
                    if (angle < 0)
                        angle++;
                    int k = 0;
                    while (k < 8 && angle > ends[k])
                        k++;
                    double edge =
                        min(ends[k] - angle, angle - (k ? ends[k - 1] : 0)) * 6.283185307 * r;
                    double opacity = min(radius - r, min(r - radius + D(15), edge - .85));
                    c = blend(WHITE, k == 8 ? LINE : swatches[k], opacity);
                }
                pixels[y * n + x] = dibColor(c);
            }
    }
    SetDIBitsToDevice(dc, cx - radius, cy - radius, n, n, 0, 0, 0, n, pixels, &info,
                      DIB_RGB_COLORS);
    WCHAR sz[56], hint[48];
    int hoverType = hot >= 200 && hot < 208 ? hot - 200
                    : hot >= 0 && hot < 100 ? hot + typeOffset
                                            : -1;
    if (hoverType >= 0 && hoverType < kindCount) {
        bytes(kindBytes(kinds + hoverType), sz);
        swprintf(hint, len(hint), L".%hs", kinds[hoverType].ext);
    } else {
        bytes(total, sz);
        wcscpy(hint, logical ? L"Logical size" : L"On disk");
    }
    int w = 2 * radius - D(32);
    textAt(dc, cx - w / 2, cy - D(26), w, D(34), sz, wcslen(sz) > 9 ? medium : figureFace, NAV,
           DT_CENTER);
    textAt(dc, cx - w / 2, cy + D(9), w, D(18), hint, smallFont, GRAY, DT_CENTER);
}
