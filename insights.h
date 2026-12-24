static int typeOffset;
static void mode(int value);
static RECT typeRows[24], quick[3], rail;
static int typeRowsShown, sidebar, hot = -1;
static COLORREF swatches[] = {RGB(190, 158, 255), RGB(255, 163, 115), RGB(121, 203, 239),
                              RGB(246, 129, 161), RGB(111, 219, 188), RGB(246, 205, 117),
                              RGB(132, 148, 255), RGB(205, 129, 229)};
#include "orbit.h"
static int dialX, dialY, dialR;
static int dialAt(POINT pt) {
    if (!sidebar || busy || page || !db.n || !metric()[0])
        return -1;
    double x = pt.x - dialX, y = pt.y - dialY;
    double r = sqrt(x * x + y * y);
    if (r > dialR || r < dialR - D(15))
        return -1;
    double a = atan2(x, -y) / 6.283185307;
    if (a < 0)
        a++;
    double sum = 0;
    for (U i = 0; i < min(kindCount, 8); i++) {
        sum += (double)kindBytes(kinds + i) / metric()[0];
        if (a < sum)
            return 200 + i;
    }
    return -1;
}
static int hitInsight(POINT pt) {
    if (page || busy)
        return -1;
    for (int i = 0; i < 3; i++)
        if (PtInRect(quick + i, pt))
            return 100 + i;
    for (int i = 0; i < typeRowsShown; i++)
        if (PtInRect(typeRows + i, pt))
            return i;
    if (tree && PtInRect(&map, pt))
        for (U i = 0; i < nt; i++)
            if (PtInRect(box + i, pt))
                return 300 + i;
    return dialAt(pt);
}
static void chooseInsight(int i) {
    WCHAR q[128];
    if (i < 0 || busy)
        return;
    if (i >= 200) {
        typeOffset = 0;
        i -= 200;
    }
    if (i < 100) {
        if (i + typeOffset >= kindCount)
            return;
        swprintf(q, len(q), L"type:file ext:%hs", kinds[i + typeOffset].ext);
    } else
        wcscpy(q, i == 100 ? L"type:file" : i == 101 ? L"type:dir" : L">1gb");
    SetWindowTextW(edit, q);
    if (i == 100 && tree) {
        mode(0);
        return;
    }
    sortBy = 1;
    reverse = 0;
    request(0);
    SetFocus(edit);
}
static void insights(HDC dc, int w, int h) {
    typeRowsShown = 0;
    int x = w - sidebar - D(405);
    static const int widths[] = {115, 88, 79};
    static LPCWSTR tags[] = {L"Largest files", L"Folders", L"> 1 GiB"};
    WCHAR filter[1024];
    GetWindowTextW(edit, filter, len(filter));
    for (int i = 0; i < 3; i++) {
        int width = D(widths[i]);
        quick[i] = (RECT){x, D(149), x + width, D(185)};
        int active = !wcscmp(filter, i == 0 ? L"type:file" : i == 1 ? L"type:dir" : L">1gb");
        roundBox(dc, quick[i], 8,
                 active           ? PALE
                 : hot == 100 + i ? LINE
                                  : WHITE,
                 active ? BLUE : LINE);
        label(dc, quick[i], tags[i], bold, active ? BLUE : NAV, DT_CENTER);
        x += width + D(7);
    }
    if (!sidebar)
        return;
    rail = (RECT){w - sidebar - D(5), D(102), w - D(20), h - D(43)};
    roundBox(dc, rail, 12, WHITE, LINE);
    int left = rail.left + D(18), right = rail.right - D(18), span = right - left;
    textAt(dc, left, D(116), span, D(29), L"Storage", figureFace, NAV, 0);
    textAt(dc, left, D(119), span, D(25), L"Whole scan", smallFont, DIM, DT_RIGHT);
    if (busy || !db.n)
        return;
    Q total = metric()[0];
    WCHAR sz[50];
    int r = min(D(94), span / 2);
    dialX = (left + right) / 2;
    dialY = D(155) + r;
    dialR = r;
    distribution(dc, dialX, dialY, r, total);
    int y = D(170) + 2 * r;
    fill(dc, (RECT){left, y, right, y + 1}, LINE);
    textAt(dc, left, y + D(9), span, D(24), L"File types", bold, NAV, 0);
    textAt(dc, left, y + D(9), span, D(24), L"Click to filter", smallFont, DIM, DT_RIGHT);
    y += D(40);
    int capacity = min((int)len(typeRows), max(1, (rail.bottom - y - 1) / D(47)));
    typeOffset = min(typeOffset, max(0, (int)kindCount - capacity));
    if (kindCount > capacity) {
        int h = rail.bottom - y - D(7), offset = MulDiv(h, typeOffset, kindCount);
        int thumb = max(D(9), MulDiv(h, capacity, kindCount));
        int top = min(y + h - thumb, y + offset);
        roundBox(dc, (RECT){rail.right - D(6), top, rail.right - D(3), top + thumb}, 1, LINE, LINE);
    }
    for (U i = 0; i < min(kindCount - typeOffset, len(typeRows)) && y + D(47) < rail.bottom;
         i++, y += D(47)) {
        Kind *k = kinds + i + typeOffset;
        RECT row = {left - D(9), y, right + D(9), y + D(46)};
        typeRows[typeRowsShown++] = row;
        WCHAR name[48], qty[64], amount[32], q[80];
        swprintf(q, len(q), L"type:file ext:%hs", k->ext);
        if (hot == (int)i || hot == 200 + (int)i + typeOffset || !wcscmp(q, filter))
            roundBox(dc, row, 7, PALE, PALE);
        COLORREF c = swatches[(i + typeOffset) % len(swatches)];
        roundBox(dc, (RECT){left, y + D(10), left + D(10), y + D(20)}, 3, c, c);
        swprintf(name, len(name), L".%hs", k->ext);
        bytes(kindBytes(k), sz);
        countText(k->count, amount);
        swprintf(qty, len(qty), L"%ls file%ls", amount, k->count == 1 ? L"" : L"s");
        textAt(dc, left + D(19), y + D(2), span - D(110), D(23), name, bold, NAV, 0);
        textAt(dc, right - D(96), y + D(2), D(96), D(23), sz, bold, NAV, DT_RIGHT);
        textAt(dc, left + D(19), y + D(22), span - D(20), D(18), qty, smallFont, DIM, 0);
        swprintf(qty, len(qty), L"%.1f%%", total ? 100. * kindBytes(k) / total : 0.);
        textAt(dc, left, y + D(22), span, D(18), qty, smallFont, GRAY, DT_RIGHT);
    }
    if (!kindCount)
        textAt(dc, left, y, span, D(24), L"No file extensions found", font, DIM, 0);
}
