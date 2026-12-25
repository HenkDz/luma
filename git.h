// Runs git.exe for the Worktrees page. The scanned repositories are not trusted: nothing that their settings name may
// run. Hooks, file watchers, filters, external diffs, pagers and downloads are off for each command, by its
// environment only. No settings file is ever written. Arguments never pass through a shell.
typedef struct {
    char *out; // Always ends with a zero that n does not count.
    size_t n;
    int code, started, late, cut; // late: stopped after its time. cut: there was more than the caller wanted.
    char err[900];
} Reply;
typedef struct {
    const WCHAR *folder;    // The Git folder: of the repository, or of one worktree.
    const WCHAR *work;      // The checkout, or NULL.
    const WCHAR *config;    // Further settings for this repository: name, value, name, value and an empty string.
    volatile LONG *cancel;
    int wait;               // Milliseconds. 0 waits until it ends and never kills it: for commands that change something.
    size_t most;            // Bytes of output.
} Ask;
static WCHAR gitPath[1000];
static int gitTried;
static const WCHAR *gitExtra; // Tests add a variable here, such as the one that makes Git see another owner.
static volatile LONG gitRuns;

static int isFile(const WCHAR *path) {
    DWORD a = GetFileAttributesW(path);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}
static int gitUnder(const WCHAR *top) { // The program itself, not the small one in cmd that starts it.
    static const WCHAR *tails[] = {L"mingw64\\bin\\git.exe", L"clangarm64\\bin\\git.exe", L"mingw32\\bin\\git.exe"};
    for (int i = 0; i < len(tails); i++)
        if (swprintf(gitPath, len(gitPath), L"%ls\\%ls", top, tails[i]) > 0 && isFile(gitPath))
            return 1;
    return *gitPath = 0;
}
static int findGit(void) {
    if (gitTried)
        return *gitPath != 0;
    gitTried = 1;
    WCHAR top[700];
    HKEY roots[] = {HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER};
    for (int i = 0; i < 2; i++) {
        DWORD n = sizeof top;
        if (RegGetValueW(roots[i], L"SOFTWARE\\GitForWindows", L"InstallPath", RRF_RT_REG_SZ, NULL, top, &n) == ERROR_SUCCESS && trimSlash(top) && gitUnder(top))
            return 1;
    }
    // Then PATH, whole paths only. The current folder never counts.
    DWORD n = GetEnvironmentVariableW(L"PATH", NULL, 0);
    WCHAR *all = malloc((n + 2ull) * sizeof(WCHAR));
    if (all && GetEnvironmentVariableW(L"PATH", all, n + 1)) {
        for (WCHAR *p = all, *end; p && *p && !*gitPath; p = end) {
            if ((end = wcschr(p, ';')))
                *end++ = 0;
            PathUnquoteSpacesW(p);
            if (!iswalpha(p[0]) || p[1] != ':' || p[2] != '\\' || wcslen(p) > 600)
                continue;
            trimSlash(p);
            swprintf(gitPath, len(gitPath), L"%ls\\git.exe", p);
            if (!isFile(gitPath)) {
                *gitPath = 0;
                continue;
            }
            lstrcpynW(top, p, len(top)); // In cmd or bin lies a starter. Prefer what it starts.
            PathRemoveFileSpecW(top);
            if (!gitUnder(top))
                swprintf(gitPath, len(gitPath), L"%ls\\git.exe", p);
        }
    }
    free(all);
    return *gitPath != 0;
}
// The environment: ours without anything about Git, then what keeps this command quiet.
static WCHAR *gitWorld(const Ask *a) {
    static const WCHAR *fixed[] = {
        L"GIT_OPTIONAL_LOCKS=0", L"GIT_NO_LAZY_FETCH=1", L"GIT_TERMINAL_PROMPT=0", L"GIT_PAGER=", L"GIT_EDITOR=:", L"GIT_ASKPASS=", L"GIT_ALLOW_PROTOCOL=none",
        L"GIT_LITERAL_PATHSPECS=1", L"GIT_NO_REPLACE_OBJECTS=1", L"GIT_ATTR_NOSYSTEM=1", L"LC_ALL=C", L"LANGUAGE=C", L"NoDefaultCurrentDirectoryInExePath=1"};
    static const WCHAR *settings[] = {L"core.fsmonitor", L"false", L"core.hooksPath", L"/dev/null", L"core.longpaths", L"true", L"core.pager", L"",
                                      L"protocol.allow", L"never", L"log.showSignature", L"false", L"diff.external", L"", L"core.untrackedCache", L"false",
                                      L"core.quotePath", L"false", L"color.ui", L"false", L"status.showUntrackedFiles", L"all", L"gc.auto", L"0", L"maintenance.auto", L"false",
                                      L"core.preloadIndex", L"false", L"advice.detachedHead", L"false", L""};
    WCHAR *own = GetEnvironmentStringsW();
    size_t n = 4000, more = 0;
    for (const WCHAR *p = own; p && *p; p += wcslen(p) + 1)
        n += wcslen(p) + 1;
    for (const WCHAR *p = a->config; p && *p; p += wcslen(p) + 1, more++)
        n += wcslen(p) + 40;
    WCHAR *out = malloc(n * sizeof(WCHAR)), *to = out;
    for (const WCHAR *p = own; out && p && *p; p += wcslen(p) + 1)
        if (_wcsnicmp(p, L"GIT_", 4) && _wcsnicmp(p, L"LC_ALL=", 7) && _wcsnicmp(p, L"LANGUAGE=", 9) && _wcsnicmp(p, L"NoDefaultCurrent", 16)) {
            wcscpy(to, p);
            to += wcslen(p) + 1;
        }
    if (own)
        FreeEnvironmentStringsW(own);
    if (!out)
        return NULL;
    for (int i = 0; i < len(fixed); i++)
        to += swprintf(to, n - (to - out), L"%ls", fixed[i]) + 1;
    if (gitExtra)
        to += swprintf(to, n - (to - out), L"%ls", gitExtra) + 1;
    int k = 0;
    const WCHAR *name = NULL;
    for (int i = 0; i + 1 < len(settings); i += 2, k++) {
        to += swprintf(to, n - (to - out), L"GIT_CONFIG_KEY_%d=%ls", k, settings[i]) + 1;
        to += swprintf(to, n - (to - out), L"GIT_CONFIG_VALUE_%d=%ls", k, settings[i + 1]) + 1;
    }
    for (const WCHAR *p = a->config; p && *p; p += wcslen(p) + 1)
        if (!name)
            name = p;
        else { // A single dash stands for an empty value.
            to += swprintf(to, n - (to - out), L"GIT_CONFIG_KEY_%d=%ls", k, name) + 1;
            to += swprintf(to, n - (to - out), L"GIT_CONFIG_VALUE_%d=%ls", k++, wcscmp(p, L"-") ? p : L"") + 1;
            name = NULL;
        }
    to += swprintf(to, n - (to - out), L"GIT_CONFIG_COUNT=%d", k) + 1;
    *to = 0;
    return out;
}
typedef struct {
    HANDLE ours, theirs, event;
    OVERLAPPED o;
    char part[16384];
    int open;
} Pipe;
static int openPipe(Pipe *p) {
    static volatile LONG count;
    WCHAR name[80];
    swprintf(name, len(name), L"\\\\.\\pipe\\LumaGit.%lu.%ld", GetCurrentProcessId(), InterlockedIncrement(&count));
    SECURITY_ATTRIBUTES heir = {sizeof heir, NULL, TRUE};
    ZeroMemory(p, sizeof *p);
    p->event = CreateEventW(NULL, TRUE, FALSE, NULL);
    p->ours = CreateNamedPipeW(name, PIPE_ACCESS_INBOUND | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE, PIPE_TYPE_BYTE | PIPE_REJECT_REMOTE_CLIENTS, 1, 0, 65536, 0, NULL);
    p->theirs = p->ours == INVALID_HANDLE_VALUE ? INVALID_HANDLE_VALUE : CreateFileW(name, GENERIC_WRITE, 0, &heir, OPEN_EXISTING, 0, NULL);
    p->open = p->event && p->theirs != INVALID_HANDLE_VALUE;
    return p->open;
}
static void shutPipe(Pipe *p) {
    if (p->ours && p->ours != INVALID_HANDLE_VALUE)
        CloseHandle(p->ours);
    if (p->theirs && p->theirs != INVALID_HANDLE_VALUE)
        CloseHandle(p->theirs);
    if (p->event)
        CloseHandle(p->event);
}
static void readMore(Pipe *p) {
    ResetEvent(p->event);
    p->o = (OVERLAPPED){.hEvent = p->event};
    if (!ReadFile(p->ours, p->part, sizeof p->part, NULL, &p->o) && GetLastError() != ERROR_IO_PENDING)
        p->open = 0;
}
static void freeReply(Reply *r) {
    free(r->out);
    r->out = NULL;
    r->n = 0;
}
// Returns 1 when Git ran, ended by itself, said yes and was heard to the end.
static int git(const Ask *a, Reply *r, const WCHAR *const *arg, int args) {
    ZeroMemory(r, sizeof *r);
    size_t room_ = 200, cap = 65536, heard = 0, most = a->most ? a->most : 64 << 20;
    const WCHAR *first[] = {L"--no-pager", L"--git-dir", a->folder, a->work ? L"--work-tree" : NULL, a->work};
    for (int i = 0; i < len(first); i++)
        room_ += first[i] ? 2 * wcslen(first[i]) + 4 : 0;
    for (int i = 0; i < args; i++)
        room_ += 2 * wcslen(arg[i]) + 4;
    WCHAR *line = room_ < 32000 ? calloc(room_, sizeof(WCHAR)) : NULL, *world = gitWorld(a), home[MAX_PATH];
    Pipe *pipe = calloc(2, sizeof(Pipe));
    PROCESS_INFORMATION p = {0};
    STARTUPINFOEXW s = {.StartupInfo = {.cb = sizeof s, .dwFlags = STARTF_USESTDHANDLES}};
    SIZE_T size = 0;
    HANDLE none = INVALID_HANDLE_VALUE, job_ = NULL;
    SECURITY_ATTRIBUTES heir = {sizeof heir, NULL, TRUE};
    r->out = calloc(cap, 1);
    if (!line || !world || !pipe || !r->out || !*gitPath)
        goto done;
    wcscpy(line, L"git");
    for (int i = 0; i < len(first); i++)
        if (first[i])
            quoteTo(line, first[i]);
    for (int i = 0; i < args; i++)
        quoteTo(line, arg[i]);
    none = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &heir, OPEN_EXISTING, 0, NULL);
    if (!openPipe(pipe) || !openPipe(pipe + 1) || none == INVALID_HANDLE_VALUE)
        goto done;
    // Only these three handles reach Git, not those of other commands that start at the same time.
    HANDLE pass[] = {none, pipe[0].theirs, pipe[1].theirs};
    InitializeProcThreadAttributeList(NULL, 1, 0, &size);
    s.lpAttributeList = malloc(size);
    if (!s.lpAttributeList || !InitializeProcThreadAttributeList(s.lpAttributeList, 1, 0, &size))
        goto done;
    UpdateProcThreadAttribute(s.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, pass, sizeof pass, NULL, NULL);
    s.StartupInfo.hStdInput = pass[0];
    s.StartupInfo.hStdOutput = pass[1];
    s.StartupInfo.hStdError = pass[2];
    if (a->wait && (job_ = CreateJobObjectW(NULL, NULL))) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit = {.BasicLimitInformation = {.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE}};
        SetInformationJobObject(job_, JobObjectExtendedLimitInformation, &limit, sizeof limit);
    }
    GetSystemDirectoryW(home, len(home)); // Never a scanned folder, which could hold a program of the same name.
    r->started = CreateProcessW(gitPath, line, NULL, NULL, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT | BELOW_NORMAL_PRIORITY_CLASS,
                                world, home, &s.StartupInfo, &p);
    DeleteProcThreadAttributeList(s.lpAttributeList);
    if (!r->started)
        goto done;
    InterlockedIncrement(&gitRuns);
    if (job_)
        AssignProcessToJobObject(job_, p.hProcess);
    for (int i = 0; i < 2; i++) {
        CloseHandle(pipe[i].theirs);
        pipe[i].theirs = NULL;
        readMore(pipe + i);
    }
    ResumeThread(p.hThread);
    double from = now();
    while (pipe[0].open || pipe[1].open) {
        HANDLE on_[2];
        int which[2], n = 0;
        for (int i = 0; i < 2; i++)
            if (pipe[i].open)
                on_[n] = pipe[i].event, which[n++] = i;
        DWORD hit = WaitForMultipleObjects(n, on_, FALSE, 100);
        if (hit < WAIT_OBJECT_0 + n) {
            int i = which[hit - WAIT_OBJECT_0];
            DWORD got = 0;
            if (!GetOverlappedResult(pipe[i].ours, &pipe[i].o, &got, FALSE) || !got) {
                pipe[i].open = 0;
                continue;
            }
            if (i) {
                DWORD n_ = min(got, (DWORD)(sizeof r->err - 1 - heard));
                memcpy(r->err + heard, pipe[i].part, n_);
                heard += n_;
            } else {
                DWORD n_ = (DWORD)min((size_t)got, most - r->n);
                if (r->n + n_ + 1 > cap) {
                    char *more_ = realloc(r->out, cap = max(cap * 2, r->n + n_ + 1));
                    if (!more_) {
                        r->cut = 1;
                        break;
                    }
                    r->out = more_;
                }
                memcpy(r->out + r->n, pipe[i].part, n_);
                r->n += n_;
                r->cut |= n_ < got;
            }
            readMore(pipe + i);
        }
        if (a->wait && ((r->late = now() - from > a->wait || (a->cancel && *a->cancel)) || r->cut))
            break;
    }
    if (a->wait && (r->late || r->cut)) {
        if (!job_ || !TerminateJobObject(job_, 1))
            TerminateProcess(p.hProcess, 1);
    }
    for (int i = 0; i < 2; i++)
        if (pipe[i].open) { // The buffer must not go away under a read that is still waiting.
            DWORD got;
            CancelIoEx(pipe[i].ours, &pipe[i].o);
            GetOverlappedResult(pipe[i].ours, &pipe[i].o, &got, TRUE);
        }
    WaitForSingleObject(p.hProcess, a->wait ? 10000 : INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(p.hProcess, &code);
    r->code = (int)code;
    r->out[r->n] = 0;
done:
    if (p.hProcess)
        CloseHandle(p.hProcess), CloseHandle(p.hThread);
    if (job_)
        CloseHandle(job_);
    if (none != INVALID_HANDLE_VALUE)
        CloseHandle(none);
    if (pipe)
        shutPipe(pipe), shutPipe(pipe + 1);
    free(pipe);
    free(s.lpAttributeList);
    free(line);
    free(world);
    return r->started && !r->code && !r->late && !r->cut;
}
#define GIT(ask, reply, ...) git(ask, reply, (const WCHAR *const[]){__VA_ARGS__}, len(((const WCHAR *const[]){__VA_ARGS__})))
static WCHAR *widen(const char *s, size_t n) { // From UTF-8, on the heap.
    int m = MultiByteToWideChar(CP_UTF8, 0, s, (int)n, NULL, 0);
    WCHAR *out = malloc((m + 1ull) * sizeof(WCHAR));
    if (out) {
        MultiByteToWideChar(CP_UTF8, 0, s, (int)n, out, m);
        out[m] = 0;
    }
    return out;
}
// Git's last words, for a message.
static void gitSaid(const Reply *r, WCHAR *out, int cap) {
    const char *s = r->err;
    if (!strncmp(s, "fatal: ", 7) || !strncmp(s, "error: ", 7))
        s += 7;
    size_t n = strcspn(s, "\r\n");
    WCHAR *w = widen(s, n);
    lstrcpynW(out, !r->started ? L"Git could not be started" : r->late ? L"Git took too long" : r->cut ? L"Git had too much to say" : w && *w ? w : L"Git reported an error", cap);
    free(w);
}
