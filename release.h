// What GitHub says about the latest release, and whether a downloaded file is that release. Every byte here comes from
// outside, so the reader is strict: the whole answer must be valid, and whatever Luma uses must be there exactly once.
#include <bcrypt.h>
#include <winver.h>
#define ANSWER_MOST (1u << 20)
#define PROGRAM_MOST (64u << 20)
#define PROGRAM_LEAST 4096
#define NOTES_MOST 12000
typedef struct {
    U part[3];
} Version;
typedef struct {
    Version is;
    Q size;
    BYTE digest[32];
    WCHAR notes[NOTES_MOST];
} Release;
enum { READ_OK, READ_BAD, READ_UNFINISHED, READ_FILES }; // Unfinished: a draft or a prerelease.

static int newer(Version a, Version b) {
    for (int i = 0; i < 3; i++)
        if (a.part[i] != b.part[i])
            return a.part[i] > b.part[i] ? 1 : -1;
    return 0;
}
// Exactly three plain numbers. "0.9", "0.9.0-beta", "00.9.0" and "0.9.0 " are not versions.
static int readVersion(const char *s, Version *v) {
    for (int i = 0; i < 3; i++) {
        U n = 0;
        int digits = 0;
        for (; *s >= '0' && *s <= '9'; s++) {
            if (digits && !n)
                return 0;
            n = n * 10 + (*s - '0');
            if (++digits > 5)
                return 0;
        }
        if (!digits || n > 65535 || *s++ != (i < 2 ? '.' : 0))
            return 0;
        v->part[i] = n;
    }
    return 1;
}
static WCHAR *versionText(Version v, WCHAR *out) {
    swprintf(out, 24, L"%u.%u.%u", v.part[0], v.part[1], v.part[2]);
    return out;
}
static int readHex(const char *s, BYTE *out) { // 64 small digits.
    for (int i = 0; i < 64; i++) {
        int c = s[i], d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        if (d < 0)
            return 0;
        out[i / 2] = (BYTE)(i & 1 ? out[i / 2] | d : d << 4);
    }
    return 1;
}
// Luma.exe.sha256 is one line, "<hash>  Luma.exe", and nothing else.
static int readSum(const char *s, size_t n, BYTE *out) {
    static const char tail[] = "  Luma.exe";
    if (n && s[n - 1] == '\n')
        n--;
    if (n && s[n - 1] == '\r')
        n--;
    return n == 64 + sizeof tail - 1 && !memcmp(s + 64, tail, sizeof tail - 1) && readHex(s, out);
}

// JSON -------------------------------------------------------------------------------------
typedef struct {
    const char *p, *end;
    int bad;
} Json;
static int peek(Json *j) {
    while (j->p < j->end && (*j->p == ' ' || *j->p == '\t' || *j->p == '\r' || *j->p == '\n'))
        j->p++;
    return j->p < j->end ? (BYTE)*j->p : -1;
}
static int eat(Json *j, int c) {
    if (peek(j) != c)
        return 0;
    j->p++;
    return 1;
}
static int hex4(Json *j) {
    int v = 0;
    for (int i = 0; i < 4; i++) {
        int c = j->p < j->end ? *j->p++ : 0;
        int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0) {
            j->bad = 1;
            return 0;
        }
        v = v * 16 + d;
    }
    return v;
}
// Copies what fits and returns the full length, so a cut string never passes for a short one.
static size_t jsonText(Json *j, char *out, size_t cap) {
    size_t n = 0;
    if (!eat(j, '"')) {
        j->bad = 1;
        return 0;
    }
#define PUT(c) (n < cap - 1 ? (void)(out[n] = (char)(c)) : (void)0, n++)
    while (!j->bad) {
        int c = j->p < j->end ? (BYTE)*j->p++ : -1;
        if (c == '"')
            break;
        if (c < 0x20) { // Also the end.
            j->bad = 1;
        } else if (c != '\\')
            PUT(c);
        else {
            c = j->p < j->end ? *j->p++ : 0;
            static const char from[] = "\"\\/bfnrt", to[] = "\"\\/\b\f\n\r\t";
            const char *at = c ? strchr(from, c) : NULL;
            if (at)
                PUT(to[at - from]);
            else if (c != 'u')
                j->bad = 1;
            else {
                U u = hex4(j);
                if (u >= 0xd800 && u < 0xdc00 && j->end - j->p >= 6 && j->p[0] == '\\' && j->p[1] == 'u') {
                    const char *back = j->p;
                    j->p += 2;
                    U low = hex4(j);
                    if (low >= 0xdc00 && low < 0xe000)
                        u = 0x10000 + ((u - 0xd800) << 10) + (low - 0xdc00);
                    else
                        j->p = back;
                }
                if (!u)
                    j->bad = 1;
                if (u >= 0xd800 && u < 0xe000)
                    u = 0xfffd;
                if (u < 0x80)
                    PUT(u);
                else if (u < 0x800)
                    PUT(0xc0 | u >> 6), PUT(0x80 | (u & 63));
                else if (u < 0x10000)
                    PUT(0xe0 | u >> 12), PUT(0x80 | (u >> 6 & 63)), PUT(0x80 | (u & 63));
                else
                    PUT(0xf0 | u >> 18), PUT(0x80 | (u >> 12 & 63)), PUT(0x80 | (u >> 6 & 63)), PUT(0x80 | (u & 63));
            }
        }
    }
#undef PUT
    out[min(n, cap - 1)] = 0;
    return n;
}
static int jsonWord(Json *j, const char *word) {
    size_t n = strlen(word);
    peek(j);
    if ((size_t)(j->end - j->p) < n || memcmp(j->p, word, n))
        return 0;
    j->p += n;
    return 1;
}
static void jsonDigits(Json *j) {
    const char *from = j->p;
    while (j->p < j->end && *j->p >= '0' && *j->p <= '9')
        j->p++;
    j->bad |= j->p == from;
}
static void jsonSkip(Json *j, int depth) {
    char s[2];
    int c = peek(j);
    if (depth > 24)
        j->bad = 1;
    if (j->bad)
        return;
    if (c == '"')
        jsonText(j, s, sizeof s);
    else if (c == '{' || c == '[') {
        int close = c == '{' ? '}' : ']';
        j->p++;
        if (eat(j, close))
            return;
        do {
            if (c == '{') {
                jsonText(j, s, sizeof s);
                j->bad |= !eat(j, ':');
            }
            jsonSkip(j, depth + 1);
        } while (!j->bad && eat(j, ','));
        j->bad |= !eat(j, close);
    } else if (c == '-' || (c >= '0' && c <= '9')) {
        j->p += c == '-';
        if (j->p < j->end && *j->p == '0')
            j->p++;
        else
            jsonDigits(j);
        if (j->p < j->end && *j->p == '.')
            j->p++, jsonDigits(j);
        if (j->p < j->end && (*j->p == 'e' || *j->p == 'E')) {
            j->p++;
            if (j->p < j->end && (*j->p == '+' || *j->p == '-'))
                j->p++;
            jsonDigits(j);
        }
    } else if (!jsonWord(j, "true") && !jsonWord(j, "false") && !jsonWord(j, "null"))
        j->bad = 1;
}
static int jsonFlag(Json *j) { // 1 for true, 0 for false. Nothing else will do.
    int yes = jsonWord(j, "true");
    if (!yes && !jsonWord(j, "false"))
        j->bad = 1;
    return yes;
}
// The next name in an object, with `first` starting at 1.
static int jsonNext(Json *j, int *first, char *name, size_t cap) {
    if (j->bad)
        return 0;
    if (*first ? eat(j, '}') : !eat(j, ',')) {
        if (!*first)
            j->bad |= !eat(j, '}');
        return 0;
    }
    *first = 0;
    if (jsonText(j, name, cap) >= cap)
        *name = 0; // Longer than any name of interest.
    j->bad |= !eat(j, ':');
    return !j->bad;
}
typedef struct {
    char name[40], state[16], digest[80];
    Q size;
} Asset;
static void readAsset(Json *j, Asset *a) {
    char key[24];
    int first = 1, seen = 0;
    ZeroMemory(a, sizeof *a);
    if (!eat(j, '{')) {
        j->bad = 1;
        return;
    }
#define ONCE(bit) (j->bad |= (seen & (bit)) != 0, seen |= (bit))
    while (jsonNext(j, &first, key, sizeof key)) {
        if (!strcmp(key, "name")) {
            ONCE(1);
            if (jsonText(j, a->name, sizeof a->name) >= sizeof a->name)
                *a->name = 0;
        } else if (!strcmp(key, "state")) {
            ONCE(2);
            if (jsonText(j, a->state, sizeof a->state) >= sizeof a->state)
                *a->state = 0;
        } else if (!strcmp(key, "digest") && peek(j) == '"') { // null on old releases.
            ONCE(4);
            if (jsonText(j, a->digest, sizeof a->digest) >= sizeof a->digest)
                *a->digest = 0;
        } else if (!strcmp(key, "size")) {
            ONCE(8);
            int c = peek(j), digits = 0;
            for (; j->p < j->end && *j->p >= '0' && *j->p <= '9' && digits < 13; j->p++, digits++)
                a->size = a->size * 10 + (*j->p - '0');
            j->bad |= !digits || (c == '0' && digits > 1) || (j->p < j->end && *j->p != ',' && *j->p != '}' && *j->p > ' ');
        } else
            jsonSkip(j, 3);
    }
}
// Notes are shown as plain words. Marks that could reorder or hide text go away, and so does the simplest markup.
static void plainNotes(const char *s, WCHAR *out) {
    static WCHAR raw[NOTES_MOST]; // One check runs at a time.
    int k = MultiByteToWideChar(CP_UTF8, 0, s, (int)strlen(s), raw, NOTES_MOST), at = 0, blank = 2;
    while (k && raw[k - 1] == 0xfffd)
        k--; // The cut may have split the last character.
    for (int i = 0; i < k; i++) {
        WCHAR c = raw[i];
        if (c == '\n') {
            if (blank < 2)
                out[at++] = c;
            blank++;
            continue;
        }
        if (blank && c == '#')
            continue;
        if (blank && (c == ' ' || c == '\t'))
            continue;
        if (c == '\t')
            c = ' ';
        if (c < 0x20 || (c >= 0x7f && c < 0xa0) || c == '`' || (c == '*' && i + 1 < k && raw[i + 1] == '*') || (c == '*' && i && raw[i - 1] == '*') ||
            (c >= 0x200b && c <= 0x200f) || (c >= 0x2028 && c <= 0x202e) || (c >= 0x2060 && c <= 0x206f) || c == 0xfeff || c == 0x061c)
            continue;
        out[at++] = c;
        blank = 0;
    }
    while (at && out[at - 1] == '\n')
        at--;
    out[at] = 0;
}
static int readAnswer(const char *s, size_t n, Release *r) {
    Json j = {s, s + n};
    char key[24], tag[24] = "";
    int first = 1, seen = 0, draft = 1, early = 1, programs = 0, sums = 0;
    Asset program = {0};
    ZeroMemory(r, sizeof *r);
    if (!n || n > ANSWER_MOST || !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, (int)n, NULL, 0) || !eat(&j, '{'))
        return READ_BAD;
    char *body = malloc(NOTES_MOST);
    if (!body)
        return READ_BAD;
    *body = 0;
#define ONLY(bit) (j.bad |= (seen & (bit)) != 0, seen |= (bit))
    while (jsonNext(&j, &first, key, sizeof key)) {
        if (!strcmp(key, "tag_name")) {
            ONLY(1);
            if (jsonText(&j, tag, sizeof tag) >= sizeof tag)
                *tag = 0;
        } else if (!strcmp(key, "draft")) {
            ONLY(2);
            draft = jsonFlag(&j);
        } else if (!strcmp(key, "prerelease")) {
            ONLY(4);
            early = jsonFlag(&j);
        } else if (!strcmp(key, "body") && peek(&j) == '"') {
            ONLY(8);
            jsonText(&j, body, NOTES_MOST);
        } else if (!strcmp(key, "assets")) {
            ONLY(16);
            if (!eat(&j, '['))
                j.bad = 1;
            else if (!eat(&j, ']')) {
                do {
                    Asset a;
                    readAsset(&j, &a);
                    if (!strcmp(a.name, "Luma.exe"))
                        program = a, programs++;
                    if (!strcmp(a.name, "Luma.exe.sha256") && !strcmp(a.state, "uploaded"))
                        sums++;
                } while (!j.bad && eat(&j, ','));
                j.bad |= !eat(&j, ']');
            }
        } else
            jsonSkip(&j, 1);
    }
#undef ONLY
#undef ONCE
    int result = j.bad || peek(&j) != -1 || (seen & 7) != 7 ? READ_BAD : draft || early ? READ_UNFINISHED
                 : *tag != 'v' || !readVersion(tag + 1, &r->is) ? READ_BAD
                 : programs != 1 || sums != 1 || strcmp(program.state, "uploaded") || strncmp(program.digest, "sha256:", 7) || strlen(program.digest) != 71 ||
                       !readHex(program.digest + 7, r->digest) || program.size < PROGRAM_LEAST || program.size > PROGRAM_MOST ? READ_FILES : READ_OK;
    r->size = program.size;
    if (result == READ_OK)
        plainNotes(body, r->notes);
    free(body);
    return result;
}

// The file ---------------------------------------------------------------------------------
static Version ownVersion(void) { // From this program's own file properties. All zero when it has none.
    Version v = {0};
    HRSRC at = FindResourceW(NULL, MAKEINTRESOURCEW(1), MAKEINTRESOURCEW(16));
    HGLOBAL h = at ? LoadResource(NULL, at) : NULL;
    const BYTE *p = h ? LockResource(h) : NULL;
    if (p && SizeofResource(NULL, at) >= 40 + sizeof(VS_FIXEDFILEINFO)) { // The key "VS_VERSION_INFO" fills 40 bytes with its header.
        const VS_FIXEDFILEINFO *f = (const VS_FIXEDFILEINFO *)(p + 40);
        if (f->dwSignature == 0xfeef04bd)
            v = (Version){{HIWORD(f->dwProductVersionMS), LOWORD(f->dwProductVersionMS), HIWORD(f->dwProductVersionLS)}};
    }
    return v;
}
static int hashFile(HANDLE f, Q size, BYTE *out) { // All of it, and it must be exactly `size` long.
    BCRYPT_HASH_HANDLE h = NULL;
    LARGE_INTEGER zero = {0};
    BYTE *part = malloc(1 << 16);
    Q sum = 0;
    DWORD n = 0;
    int ok = part && BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE, &h, NULL, 0, NULL, 0, 0) >= 0 && SetFilePointerEx(f, zero, NULL, FILE_BEGIN);
    while (ok && (ok = ReadFile(f, part, 1 << 16, &n, NULL)) && n) {
        sum += n;
        ok = sum <= size && BCryptHashData(h, part, n, 0) >= 0;
    }
    ok = ok && sum == size && BCryptFinishHash(h, out, 32, 0) >= 0;
    if (h)
        BCryptDestroyHash(h);
    free(part);
    return ok;
}
// NULL when this is a 64-bit Windows program that calls itself Luma and has this version.
static const WCHAR *notLuma(HANDLE f, const WCHAR *path, Version want) {
    BYTE b[4096];
    DWORD n = 0, pe;
    LARGE_INTEGER zero = {0};
    if (!SetFilePointerEx(f, zero, NULL, FILE_BEGIN) || !ReadFile(f, b, sizeof b, &n, NULL) || n != sizeof b)
        return L"It cannot be read.";
    pe = *(DWORD *)(b + 60);
    if (b[0] != 'M' || b[1] != 'Z' || pe < 64 || pe > sizeof b - 256 || pe & 3 || memcmp(b + pe, "PE\0", 4))
        return L"It is not a Windows program.";
#define WORD_AT(o) (*(WORD *)(b + pe + (o)))
    if (WORD_AT(4) != IMAGE_FILE_MACHINE_AMD64 || WORD_AT(24) != 0x20b || !(WORD_AT(22) & IMAGE_FILE_EXECUTABLE_IMAGE) || WORD_AT(22) & IMAGE_FILE_DLL || WORD_AT(24 + 68) != IMAGE_SUBSYSTEM_WINDOWS_GUI)
        return L"It is not a 64-bit Windows program with a window.";
#undef WORD_AT
    DWORD none, size = GetFileVersionInfoSizeExW(FILE_VER_GET_NEUTRAL, path, &none);
    void *info = size && size < 1 << 20 ? malloc(size) : NULL, *p = NULL;
    UINT m = 0;
    const WCHAR *bad = L"It does not say that it is Luma.";
    if (info && GetFileVersionInfoExW(FILE_VER_GET_NEUTRAL, path, 0, size, info)) {
        if (VerQueryValueW(info, L"\\StringFileInfo\\040904b0\\ProductName", &p, &m) && m == 5 && !wmemcmp(p, L"Luma", 5)) {
            bad = L"It is not the version that GitHub named.";
            if (VerQueryValueW(info, L"\\", &p, &m) && m >= sizeof(VS_FIXEDFILEINFO)) {
                VS_FIXEDFILEINFO *v = p;
                DWORD high = want.part[0] << 16 | want.part[1], low = want.part[2] << 16;
                if (v->dwSignature == 0xfeef04bd && v->dwFileVersionMS == high && v->dwProductVersionMS == high && v->dwFileVersionLS == low && v->dwProductVersionLS == low)
                    bad = NULL;
            }
        }
    }
    free(info);
    return bad;
}
