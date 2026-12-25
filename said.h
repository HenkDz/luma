// Folders the user said can be made again, such as tmp\phpstan of one project. A rule belongs to a repository and holds
// for all of its worktrees. It speaks about ignored files only: what Git tracks or would add still counts, and so do
// private files, databases and documents inside such a folder. Links are never followed, because nothing here opens a
// folder; grove.h compares the names it has already read.
//
// folders.txt in Luma's own folder: a first line with the version, then one rule per line, <Git folder>|<path>, in UTF-8.
extern U lens_said(char *, size_t);
#define SAID_MOST 80
typedef struct {
    WCHAR *repo; // The shared Git folder, as in Repo.
    char *path;  // Below a worktree, with backslashes.
} Said;
static struct {
    Said list[SAID_MOST];
    U n;
    int bad;     // The file is there and makes no sense, so it is left alone.
} vows;
static const char saidHead[] = "luma-folders=1";
static void dropSaid(void) {
    for (U i = 0; i < vows.n; i++) {
        free(vows.list[i].repo);
        free(vows.list[i].path);
    }
    ZeroMemory(&vows, sizeof vows);
}
static int saidPath(const char *s) { // A plain way down from the worktree: no drive, no "..", nothing of Git.
    size_t n = strlen(s);
    if (!n || n > 1000 || s[n - 1] == '\\')
        return 0;
    for (const char *p = s; *p;) {
        size_t k = strcspn(p, "\\");
        if (!k || p[k - 1] == '.' || p[k - 1] == ' ' || (k == 4 && !_strnicmp(p, ".git", 4)))
            return 0;
        for (size_t i = 0; i < k; i++)
            if ((BYTE)p[i] < 32 || strchr("/:|*?\"<>", p[i]))
                return 0;
        p += k + (p[k] == '\\');
    }
    return 1;
}
static int putSaid(const WCHAR *repo, const char *path) {
    if (vows.n == SAID_MOST || !saidPath(path) || !*repo || repo[1] != ':' || wcschr(repo, '|'))
        return 0;
    for (U i = 0; i < vows.n; i++)
        if (!_wcsicmp(vows.list[i].repo, repo) && !_stricmp(vows.list[i].path, path))
            return 1;
    Said s = {_wcsdup(repo), _strdup(path)};
    if (!s.repo || !s.path) {
        free(s.repo);
        free(s.path);
        return 0;
    }
    vows.list[vows.n++] = s;
    return 1;
}
static void readSaid(void) { // Not while a search runs: its threads read the list.
    static char text_[1 << 18];
    WCHAR path[700];
    DWORD n = 0;
    dropSaid();
    if (!homeOf(path, len(path), L"\\folders.txt"))
        return;
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        vows.bad = GetLastError() != ERROR_FILE_NOT_FOUND && GetLastError() != ERROR_PATH_NOT_FOUND;
        return;
    }
    int ok = ReadFile(h, text_, sizeof text_ - 1, &n, NULL) && n < sizeof text_ - 1;
    CloseHandle(h);
    text_[ok ? n : 0] = 0;
    ok = ok && strlen(text_) == n;
    int first = 1;
    for (char *p = text_, *end; ok && *p; p = end) {
        end = p + strcspn(p, "\r\n");
        while (*end == '\r' || *end == '\n')
            *end++ = 0;
        WCHAR repo[1200];
        char *bar = strchr(p, '|');
        if (first)
            ok = !strcmp(p, saidHead);
        else if ((ok = bar != NULL)) {
            *bar = 0;
            ok = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, p, -1, repo, len(repo)) && putSaid(repo, bar + 1);
        }
        first = 0;
    }
    if (!ok || first) { // Half a list could say less than the user meant, but never more. Nothing is safer still.
        dropSaid();
        vows.bad = 1;
    }
}
static int writeSaid(void) {
    WCHAR path[700], temp[760];
    DWORD n;
    if (!homeOf(path, len(path), L"") || !makeFolder(path) || !homeOf(path, len(path), L"\\folders.txt"))
        return 0;
    swprintf(temp, len(temp), L"%ls.%lu.tmp", path, GetCurrentProcessId());
    HANDLE h = CreateFileW(temp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    int ok = h != INVALID_HANDLE_VALUE;
    char line_[5000];
    for (U i = 0; ok && i <= vows.n; i++) {
        int k = i ? WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, vows.list[i - 1].repo, -1, line_, 3700, NULL, NULL) - 1 : 0;
        ok = k >= 0;
        if (ok)
            k += i ? sprintf(line_ + k, "|%s\r\n", vows.list[i - 1].path) : sprintf(line_, "%s\r\n", saidHead);
        ok = ok && WriteFile(h, line_, k, &n, NULL) && n == (DWORD)k;
    }
    ok = ok && FlushFileBuffers(h);
    if (h != INVALID_HANDLE_VALUE)
        CloseHandle(h);
    ok = ok && MoveFileExW(temp, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    if (!ok && h != INVALID_HANDLE_VALUE)
        DeleteFileW(temp);
    return ok;
}
// Adds a rule, or takes one away. What another window saved in the meantime stays. 0: nothing was changed.
static int changeSaid(const WCHAR *repo, const char *path, int add_) {
    HANDLE lock = lockHome(NULL);
    if (!lock)
        return 0;
    readSaid();
    int ok = !vows.bad;
    if (ok && add_)
        ok = putSaid(repo, path);
    for (U i = 0; ok && !add_ && i < vows.n; i++)
        if (!_wcsicmp(vows.list[i].repo, repo) && !_stricmp(vows.list[i].path, path)) {
            free(vows.list[i].repo);
            free(vows.list[i].path);
            vows.list[i--] = vows.list[--vows.n];
        }
    ok = ok && writeSaid();
    if (!ok)
        readSaid();
    unlockHome(lock);
    return ok;
}
// Is this path one of those folders, or inside one?
static int saidAgain(const WCHAR *repo, const char *path, size_t n) {
    for (U i = 0; i < vows.n; i++) {
        size_t k = strlen(vows.list[i].path);
        if (n >= k && (n == k || path[k] == '\\') && !_strnicmp(path, vows.list[i].path, k) && !_wcsicmp(vows.list[i].repo, repo))
            return 1;
    }
    return 0;
}
static const WCHAR *saidWhere(U i, WCHAR *out, int cap) { // "shop: tmp\phpstan"
    WCHAR s[1200], way[1100];
    lstrcpynW(s, vows.list[i].repo, len(s));
    if (!_wcsicmp(PathFindFileNameW(s), L".git"))
        PathRemoveFileSpecW(s);
    if (!MultiByteToWideChar(CP_UTF8, 0, vows.list[i].path, -1, way, len(way)))
        *way = 0;
    swprintf(out, cap, L"%.60ls:  %.180ls", PathFindFileNameW(s), way);
    return out;
}
