// Render the real toolbar on a private desktop, with the data engine stubbed.
// clang -Wno-deprecated-declarations -O2 resize_test.c -o resize_test.exe -luser32 -lgdi32
// -lcomctl32 -lole32 -lshell32 -lshlwapi -luuid -lpsapi
#include "win.c"
Q lens_total(U *a, size_t b, Q *c, size_t d, U *e, size_t f) { return 0; }
U lens_query(U *a, size_t b, U *c, size_t d, char *e, size_t f, Q *g, size_t h, char *i, size_t j,
             U k, U *l, size_t m) {
    return 0;
}
U lens_sort(Q *a, size_t b, U *c, size_t d, U *e, size_t f) { return 0; }
U lens_map(U *a, size_t b, Q *c, size_t d, U *e, size_t f, U g, U h) { return 0; }
Q lens_allocated(U *a, size_t b, Q *c, size_t d) { return 0; }
U lens_scan(void) { return 0; }
static DWORD pixels(HWND wnd, int *varied) {
    RECT r;
    GetClientRect(wnd, &r);
    HDC dc = GetDC(wnd), mem = CreateCompatibleDC(dc);
    BITMAPINFO bi = {0};
    bi.bmiHeader = (BITMAPINFOHEADER){.biSize = sizeof(BITMAPINFOHEADER),
                                      .biWidth = r.right,
                                      .biHeight = -r.bottom,
                                      .biPlanes = 1,
                                      .biBitCount = 32};
    DWORD *data = NULL;
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void **)&data, NULL, 0);
    HGDIOBJ old = SelectObject(mem, bmp);
    DWORD hash = 17;
    *varied = 0;
    if (data && BitBlt(mem, 0, 0, r.right, r.bottom, dc, 0, 0, SRCCOPY)) {
        GdiFlush();
        for (int y = 5; y < r.bottom - 5; y++)
            for (int x = 5; x < r.right - 5; x++) {
                DWORD c = data[y * r.right + x] & 0xffffff;
                if (c != (data[5 * r.right + 5] & 0xffffff))
                    *varied = 1;
                hash = hash * 31 + c;
            }
    }
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(wnd, dc);
    return hash;
}

int main(void) {
    WCHAR name[80];
    swprintf(name, 80, L"LumaResize%lu", GetCurrentProcessId());
    HDESK desk = CreateDesktopW(name, NULL, NULL, 0, GENERIC_ALL, NULL);
    if (!desk || !SetThreadDesktop(desk))
        return 2;
    SetProcessDPIAware();
    INITCOMMONCONTROLSEX ic = {sizeof(ic), ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&ic);
    WNDCLASSW c = {.lpfnWndProc = proc, .hInstance = GetModuleHandleW(NULL), .lpszClassName = name};
    RegisterClassW(&c);
    HWND win = CreateWindowExW(0, name, L"Resize test", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, 0, 0,
                               1100, 740, NULL, NULL, c.hInstance, NULL);
    if (!win)
        return 3;
    int failed = 0, checked = 0;
    for (int view = 0; view < 2; view++) {
        mode(view);
        showPage(0);
        ShowWindow(win, SW_SHOWNOACTIVATE);
        int widths[] = {1250, 1190, 1175, 1160, 1140, 1080, 1010, 915, 1140, 1150, 1290, 1190};
        int ids[] = {23, 22, 19, 15, 13, 14, 20};
        for (int k = 0; k < 12; k++) {
            SetWindowPos(win, NULL, 10, 10, widths[k], 710, SWP_NOZORDER | SWP_NOACTIVATE);
            RedrawWindow(win, NULL, NULL, RDW_UPDATENOW | RDW_ALLCHILDREN);
            DWORD before[7];
            int valid[7];
            for (int i = 0; i < 7; i++)
                before[i] = pixels(GetDlgItem(win, ids[i]), &valid[i]);
            RedrawWindow(win, NULL, NULL,
                         RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW | RDW_ERASE);

            for (int i = 0; i < 7; i++) {
                int ok;
                DWORD after = pixels(GetDlgItem(win, ids[i]), &ok);
                if (!ok || !valid[i])
                    continue;
                checked++;
                if (before[i] != after)
                    failed++;
            }
        }
    }
    printf("Compared %d button images in two views. %d differed after forced redraw.\n", checked,
           failed);
    DestroyWindow(win);
    return checked != 168 || failed;
}
