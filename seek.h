// The search box and everything that writes into it: filter menus, quick views, suggestions, recent searches.
static WCHAR recent[10][256];
static int recentCount;
static void setView(int);
static void findQuickOrder(int, int);

enum { T_WORD, T_WHAT, T_SIZE, T_AGE };
static int tokenClass(const WCHAR *t, int n) {
    static const struct {
        const WCHAR *start;
        int group;
    } known[] = {{L"kind:", T_WHAT}, {L"ext:", T_WHAT},   {L"*.", T_WHAT},   {L"type:", T_WHAT},
                 {L"size:", T_SIZE}, {L">", T_SIZE},      {L"<", T_SIZE},    {L"older:", T_AGE},
                 {L"newer:", T_AGE}};
    for (int i = 0; i < len(known); i++) {
        int k = (int)wcslen(known[i].start);
        if (n >= k && !wcsncmp(t, known[i].start, k))
            return known[i].group;
    }
    return T_WORD;
}
// Steps through the query and keeps quoted text whole. Returns 0 at the end.
static int nextToken(const WCHAR **at, const WCHAR **start, int *n) {
    const WCHAR *p = *at;
    while (*p == ' ')
        p++;
    if (!*p)
        return 0;
    *start = p;
    if (*p == '"') {
        p++;
        while (*p && *p != '"')
            p++;
        if (*p)
            p++;
    } else
        while (*p && *p != ' ')
            p++;
    *n = (int)(p - *start);
    *at = p;
    return 1;
}
static int hasToken(const WCHAR *q, const WCHAR *token) {
    const WCHAR *s;
    int n;
    while (nextToken(&q, &s, &n))
        if (n == (int)wcslen(token) && !wcsncmp(s, token, n))
            return 1;
    return 0;
}
static int groupToken(const WCHAR *q, int group, WCHAR *out, int cap) {
    const WCHAR *s;
    int n;
    *out = 0;
    while (nextToken(&q, &s, &n))
        if (tokenClass(s, n) == group) {
            lstrcpynW(out, s, min(cap, n + 1));
            return 1;
        }
    return 0;
}
static void setQuery(const WCHAR *q) {
    SetWindowTextW(edit, q);
    int n = (int)wcslen(q);
    SendMessageW(edit, EM_SETSEL, n, n);
    if (testing)
        request(0);
}
// Turn one filter on or off. Filters of one group replace each other; plain words stay.
static void toggleToken(const WCHAR *token) {
    WCHAR q[1024], out[2 * 1024 + 48] = L""; // Room for a space after every character.
    GetWindowTextW(edit, q, len(q));
    int was = hasToken(q, token), group = tokenClass(token, (int)wcslen(token)), n;
    const WCHAR *at = q, *s;
    while (nextToken(&at, &s, &n))
        if (tokenClass(s, n) != group || group == T_WORD) {
            wcsncat(out, s, n);
            wcscat(out, L" ");
        }
    if (!was && wcslen(out) + wcslen(token) < 1020)
        wcscat(out, token);
    n = (int)wcslen(out);
    while (n && out[n - 1] == ' ')
        out[--n] = 0;
    setQuery(out);
}
static void remember(void) {
    WCHAR q[256];
    if (!GetWindowTextW(edit, q, len(q)) || wcslen(q) < 2)
        return;
    int at = 0;
    while (at < recentCount && _wcsicmp(recent[at], q))
        at++;
    if (at == recentCount)
        at = recentCount < len(recent) ? recentCount++ : recentCount - 1;
    memmove(recent + 1, recent, at * sizeof *recent);
    wcscpy(recent[0], q);
}

// Quick views set the query, the order and the view together.
typedef struct {
    const WCHAR *name, *query, *help;
    int order, back;
} QuickView;
static const QuickView quick[] = {
    {L"Largest files", L"type:file", L"Every file, biggest first", BY_SIZE, 0},
    {L"Old and large", L"type:file >100mb older:1y", L"Over 100 MB and unchanged for a year", BY_SIZE, 0},
    {L"Oldest files", L"type:file >0", L"Unchanged for the longest time", BY_DATE, 1},
    {L"This week", L"type:file newer:7d", L"Files changed in the last 7 days", BY_DATE, 0},
    {L"Largest folders", L"type:dir", L"Every folder, biggest first", BY_SIZE, 0},
    {L"Over 1 GB", L"type:file >1gb", L"Single files above 1 GiB", BY_SIZE, 0},
};
static int quickActive(int i) {
    WCHAR q[1024];
    GetWindowTextW(edit, q, len(q));
    return view == V_LIST && sortBy == quick[i].order && reverse == quick[i].back && !wcscmp(q, quick[i].query);
}
static void openQuick(int i) {
    if (quickActive(i)) {
        setQuery(L"");
        return;
    }
    if (testing) {
        setView(V_LIST);
        sortBy = quick[i].order;
        reverse = quick[i].back;
        scrollPos = 0;
    } else
        findQuickOrder(quick[i].order, quick[i].back);
    setQuery(quick[i].query);
}

// Suggestions explain the syntax while it is typed.
static const struct {
    const WCHAR *term, *help;
} terms[] = {
    {L"kind:video", L"Video files"},          {L"kind:image", L"Images and photos"},
    {L"kind:audio", L"Music and audio"},      {L"kind:document", L"Documents, PDF, sheets, text"},
    {L"kind:archive", L"Archives and disk images"}, {L"kind:code", L"Source code and config"},
    {L"kind:app", L"Apps and libraries"},     {L"kind:data", L"Databases, virtual disks, caches"},
    {L"type:file", L"Files only"},            {L"type:dir", L"Folders only"},
    {L"ext:pdf,docx", L"Exact extensions"},   {L"path:photos", L"Inside a folder with this name"},
    {L">100mb", L"Larger than 100 MiB"},      {L">1gb", L"Larger than 1 GiB"},
    {L"<1mb", L"Smaller than 1 MiB"},         {L"older:1y", L"Not changed for a year"},
    {L"older:6m", L"Not changed for 6 months"}, {L"newer:7d", L"Changed in the last 7 days"},
    {L"newer:1d", L"Changed since yesterday"}, {L"IMG_????.jpg", L"Wildcards match the whole name"},
    {L"-draft", L"Leave out names with this word"}, {L"\"annual report\"", L"Words that belong together"},
    {L"type:shared", L"Files with several names (hard links)"},
};
// The word under the caret, which a suggestion would replace.
static int wordAtEnd(const WCHAR *q, const WCHAR **s) {
    int n = (int)wcslen(q), a = n;
    while (a && q[a - 1] != ' ')
        a--;
    *s = q + a;
    return n - a;
}
static int suggests(int i, const WCHAR *word, int n) {
    if (!n)
        return 0;
    if (!_wcsnicmp(terms[i].term, word, n))
        return (int)wcslen(terms[i].term) > n;
    if (n < 3)
        return 0;
    const WCHAR *colon = wcschr(terms[i].term, ':'), *hit = StrStrIW(terms[i].help, word);
    if (colon && !_wcsnicmp(colon + 1, word, n))
        return 1;
    return hit && (hit == terms[i].help || hit[-1] == ' ');
}
static void acceptTerm(const WCHAR *term) {
    WCHAR q[1100];
    const WCHAR *s;
    GetWindowTextW(edit, q, 1024);
    int n = wordAtEnd(q, &s);
    q[wcslen(q) - n] = 0;
    if (wcslen(q) + wcslen(term) < 1020)
        wcscat(q, term);
    setQuery(q);
}
