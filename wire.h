// The only code that talks to a network. It reads two fixed places on GitHub over HTTPS, and only when asked by update.h.
// Windows does the work (WinHTTP): the certificate checks and the proxy settings are those of the system, and nothing
// here turns a check off. The library is loaded on first use, so without a check Luma does not even have one in memory.
#include <winhttp.h>
#define WIRE_CALLS(X) X(Open) X(SetOption) X(SetTimeouts) X(SetStatusCallback) X(Connect) X(OpenRequest) X(SendRequest) \
    X(ReceiveResponse) X(QueryHeaders) X(ReadData) X(CloseHandle)
static struct {
#define X(name) __typeof__(WinHttp##name) *name;
    WIRE_CALLS(X)
#undef X
} http;
enum { WIRE_OK, WIRE_OFFLINE, WIRE_TIMEOUT, WIRE_UNSAFE, WIRE_LIMIT, WIRE_STATUS, WIRE_NONE, WIRE_REFUSED, WIRE_LONG, WIRE_CUT, WIRE_STOPPED, WIRE_SINK };
enum { FROM_API, FROM_FILES };
#ifdef LUMA_TEST // Never part of a published Luma.exe. inspect_exe.py looks for the marks of this build.
static struct {
    int port, tls, full, stop, hidden, quick, timeout, act, plain, view;
    WCHAR log[600];
} rig;
static void stopPoint(int n) { // Like a power cut: no cleanup of any kind.
    if (rig.stop == n)
        TerminateProcess(GetCurrentProcess(), 200 + n);
}
// The old version can die before the new one has looked at it, or after. Which one comes first is chance, so a test says it.
static HANDLE rigMoment(void) {
    WCHAR name[40];
    swprintf(name, sizeof name / sizeof *name, L"LumaRigMoment%d", rig.port);
    return CreateEventW(NULL, TRUE, FALSE, name);
}
#else
#define stopPoint(n) ((void)0)
#endif

static int loadWire(void) {
    if (http.Open)
        return 1;
    HMODULE dll = LoadLibraryExW(L"winhttp.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!dll)
        return 0;
#define X(name) \
    if (!(*(FARPROC *)&http.name = GetProcAddress(dll, "WinHttp" #name))) { \
        http.Open = NULL; \
        return 0; \
    }
    WIRE_CALLS(X)
#undef X
    return 1;
}
// Which address may be read. The first one is always built by Luma. A file on GitHub is handed on to one of two
// download hosts, and nothing else is followed: no other host, port or user name, and never plain HTTP.
static const WCHAR *mayVisit(const WCHAR *url, int from, int hop, WCHAR *host) {
    static const WCHAR start[] = L"https://";
    static const WCHAR *stores[] = {L"release-assets.githubusercontent.com", L"objects.githubusercontent.com"};
    if (wcsncmp(url, start, 8))
        return NULL;
    url += 8;
    size_t n = wcscspn(url, L"/");
    if (!url[n] || n >= 64)
        return NULL;
    wmemcpy(host, url, n);
    host[n] = 0;
    int ok = !hop ? !wcscmp(host, from == FROM_API ? L"api.github.com" : L"github.com") : 0;
    for (int i = 0; hop && from == FROM_FILES && i < 2; i++)
        ok |= !wcscmp(host, stores[i]);
    for (const WCHAR *p = url + n; ok && *p; p++)
        ok = *p > 0x20 && *p < 0x7f && *p != '#' && *p != '\\';
    return ok ? url + n : NULL;
}

typedef struct {
    HANDLE step, closed, cancel;
    DWORD error, got;
    Q until; // Give up at this tick count, however slowly something still arrives.
} Call;
static void CALLBACK wireSays(HINTERNET h, DWORD_PTR context, DWORD what, void *info, DWORD n) {
    Call *c = (Call *)context;
    if (!c)
        return;
    switch (what) {
    case WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING:
        SetEvent(c->closed);
        return;
    case WINHTTP_CALLBACK_STATUS_REQUEST_ERROR:
        c->error = ((WINHTTP_ASYNC_RESULT *)info)->dwError;
        break;
    case WINHTTP_CALLBACK_STATUS_READ_COMPLETE:
        c->got = n;
        break;
    case WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE:
    case WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE:
        break;
    default:
        return;
    }
    SetEvent(c->step);
}
static int wireError(DWORD e) {
    return e == ERROR_WINHTTP_TIMEOUT ? WIRE_TIMEOUT : e == ERROR_WINHTTP_SECURE_FAILURE ? WIRE_UNSAFE : e == ERROR_WINHTTP_HEADER_SIZE_OVERFLOW ? WIRE_LONG : WIRE_OFFLINE;
}
// Waits for the step that `began` started.
static int wireWait(Call *c, BOOL began) {
    if (!began)
        return wireError(GetLastError());
    HANDLE both[] = {c->cancel, c->step};
    Q t = GetTickCount64();
    DWORD r = WaitForMultipleObjects(2, both, FALSE, t >= c->until ? 0 : (DWORD)min(c->until - t, 0x7ffffffeull));
    if (r == WAIT_OBJECT_0)
        return WIRE_STOPPED;
    if (r != WAIT_OBJECT_0 + 1)
        return WIRE_TIMEOUT;
    return c->error ? wireError(c->error) : WIRE_OK;
}
static int header(HINTERNET r, DWORD id, const WCHAR *name, WCHAR *out, DWORD chars) {
    DWORD n = (chars - 1) * sizeof(WCHAR);
    *out = 0;
    if (!http.QueryHeaders(r, id, name, out, &n, NULL))
        return 0;
    out[n / 2] = 0;
    return 1;
}
typedef int Sink(void *to, const BYTE *p, DWORD n);
// One address. On a redirect, `url` holds the next one.
static int visit(HINTERNET session, WCHAR *url, int cap, int from, int hop, Q most, DWORD seconds, HANDLE cancel, Sink *sink, void *to, int *moved) {
    WCHAR host[64], s[40];
    const WCHAR *path = mayVisit(url, from, hop, host);
    if (!path)
        return WIRE_REFUSED;
    INTERNET_PORT port = INTERNET_DEFAULT_HTTPS_PORT;
    DWORD flags = WINHTTP_FLAG_SECURE;
    const WCHAR *peer = host;
#ifdef LUMA_TEST // The address was checked above as it stands. Only the last step goes to the test server.
    peer = L"127.0.0.1";
    port = (INTERNET_PORT)rig.port;
    if (!rig.tls)
        flags = 0;
#endif
    Call c = {.step = CreateEventW(NULL, FALSE, FALSE, NULL), .closed = CreateEventW(NULL, TRUE, FALSE, NULL), .cancel = cancel, .until = GetTickCount64() + seconds * 1000ull};
    Call *me = &c;
    BYTE *part = malloc(1 << 16);
    HINTERNET site = http.Connect(session, peer, port, 0);
    HINTERNET r = site && part && c.step && c.closed ? http.OpenRequest(site, L"GET", path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags) : NULL;
    int result = WIRE_OFFLINE, told = 0;
    *moved = 0;
    if (!r)
        goto end;
    // Redirects come back here to be checked. Cookies are neither kept nor sent.
    DWORD off = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES;
    told = http.SetOption(r, WINHTTP_OPTION_CONTEXT_VALUE, &me, sizeof me);
    if (!told || !http.SetOption(r, WINHTTP_OPTION_DISABLE_FEATURE, &off, sizeof off))
        goto end;
    const WCHAR *ask = from == FROM_API ? L"Accept: application/vnd.github+json\r\nX-GitHub-Api-Version: 2022-11-28" : L"Accept: application/octet-stream";
#ifdef LUMA_TEST
    WCHAR more[200];
    swprintf(more, len(more), L"%ls\r\nX-Test-Host: %ls", ask, host);
    ask = more;
#endif
    if ((result = wireWait(&c, http.SendRequest(r, ask, (DWORD)-1, NULL, 0, 0, (DWORD_PTR)me))) ||
        (result = wireWait(&c, http.ReceiveResponse(r, NULL))))
        goto end;
    if (!header(r, WINHTTP_QUERY_STATUS_CODE, NULL, s, len(s))) {
        result = WIRE_STATUS;
        goto end;
    }
    int status = _wtoi(s);
    if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
        *moved = header(r, WINHTTP_QUERY_LOCATION, NULL, url, cap);
        result = *moved ? WIRE_OK : WIRE_REFUSED;
        goto end;
    }
    if (status != 200) {
        int spent = header(r, WINHTTP_QUERY_CUSTOM, L"X-RateLimit-Remaining", s, len(s)) && !wcscmp(s, L"0");
        result = status == 429 || (status == 403 && (spent || header(r, WINHTTP_QUERY_CUSTOM, L"Retry-After", s, len(s)))) ? WIRE_LIMIT
                 : status == 404 ? WIRE_NONE : WIRE_STATUS;
        goto end;
    }
    Q size = ~0ull, sum = 0;
    if (header(r, WINHTTP_QUERY_CONTENT_LENGTH, NULL, s, len(s)) && (size = _wcstoui64(s, NULL, 10)) > most) {
        result = WIRE_LONG;
        goto end;
    }
    for (;;) {
        c.got = 0;
        if ((result = wireWait(&c, http.ReadData(r, part, 1 << 16, NULL)))) {
            if (result == WIRE_OFFLINE)
                result = WIRE_CUT;
            goto end;
        }
        if (!c.got)
            break;
        sum += c.got;
        if (sum > most) {
            result = WIRE_LONG;
            goto end;
        }
        if (!sink(to, part, c.got)) {
            result = WIRE_SINK;
            goto end;
        }
    }
    result = size != ~0ull && sum != size ? WIRE_CUT : WIRE_OK;
end:
    if (r) {
        http.CloseHandle(r);
        if (told) // From here on no callback uses this stack and no read writes into `part`.
            WaitForSingleObject(c.closed, INFINITE);
    }
    if (site)
        http.CloseHandle(site);
    if (c.step)
        CloseHandle(c.step);
    if (c.closed)
        CloseHandle(c.closed);
    free(part);
    return result;
}
// Reads one address into `sink`, at most `most` bytes and `seconds` seconds per address.
static int fetch(const WCHAR *address, int from, Q most, DWORD seconds, HANDLE cancel, Sink *sink, void *to) {
    enum { LONGEST = 4096 };
    if (!loadWire())
        return WIRE_OFFLINE;
    DWORD access = WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, wait = 15000;
#ifdef LUMA_TEST
    access = WINHTTP_ACCESS_TYPE_NO_PROXY;
    if (rig.timeout)
        seconds = rig.timeout;
#endif
    // The same name for everybody: no version, no number that could tell one PC from another.
    HINTERNET session = http.Open(L"Luma", access, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, WINHTTP_FLAG_ASYNC);
    WCHAR *url = malloc(LONGEST * sizeof(WCHAR));
    int result = WIRE_OFFLINE;
    if (session && url) {
        DWORD tls = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 | WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
        if (!http.SetOption(session, WINHTTP_OPTION_SECURE_PROTOCOLS, &tls, sizeof tls)) { // Before Windows 11.
            tls = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
            http.SetOption(session, WINHTTP_OPTION_SECURE_PROTOCOLS, &tls, sizeof tls);
        }
        http.SetTimeouts(session, wait, wait, wait, 2 * wait);
        lstrcpynW(url, address, LONGEST);
        if (http.SetStatusCallback(session, wireSays, WINHTTP_CALLBACK_FLAG_ALL_COMPLETIONS | WINHTTP_CALLBACK_FLAG_HANDLES, 0) != WINHTTP_INVALID_STATUS_CALLBACK) {
            result = WIRE_REFUSED; // After too many redirects.
            for (int hop = 0, moved = 1; moved && hop < 4; hop++)
                if ((result = visit(session, url, LONGEST, from, hop, most, seconds, cancel, sink, to, &moved)))
                    break;
                else if (moved)
                    result = WIRE_REFUSED;
        }
    }
    if (session)
        http.CloseHandle(session);
    free(url);
    return result;
}
