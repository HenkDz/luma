// A bounded extension histogram. Store no per-file strings or UI objects.
typedef struct {
    char ext[17];
    U count;
    Q disk, size;
} Kind;
#define KINDS 8192
static Kind *kinds;
static U kindCount;
static int typesDirty;
static Q kindBytes(const Kind *k) { return logical ? k->size : k->disk; }
static int rankKind(const void *a, const void *b) {
    Q x = kindBytes(a), y = kindBytes(b);
    return x > y ? -1 : x < y ? 1 : strcmp(((const Kind *)a)->ext, ((const Kind *)b)->ext);
}
static U extKey(U id, char *out) {
    char *start = db.pool + db.off[id], *end = db.pool + db.off[id + 1], *p = end;
    while (p > start && end - p <= 16 && p[-1] != '.')
        p--;
    if (p <= start + 1 || p == end || end - p > 16)
        return 0;
    U h = 0;
    while (p < end) {
        unsigned char c = *p++;
        if (c >= 'A' && c <= 'Z')
            c += 32;
        if (!(c >= 'a' && c <= 'z') && !(c >= '0' && c <= '9') && c != '_' && c != '-')
            return 0;
        *out++ = c;
        h = h * 31 + c;
    }
    *out = 0;
    return h ? h : 1;
}
static void typeIndex(void) {
    typesDirty = 0;
    kindCount = 0;
    if (!kinds)
        kinds = malloc(sizeof(Kind) * KINDS);
    if (!kinds)
        return;
    memset(kinds, 0, sizeof(Kind) * KINDS);
    for (U i = 1; i < db.n; i++) {
        if ((db.par[i] & DIR) || bit(removed, i))
            continue;
        char ext[17];
        U hash = extKey(i, ext);
        if (!hash)
            continue;
        for (U j = 0; j < 32; j++) {
            Kind *k = kinds + ((hash + j) & (KINDS - 1));
            if (!k->count)
                strcpy(k->ext, ext);
            else if (strcmp(k->ext, ext))
                continue;
            k->count++;
            k->disk += db.disk[i];
            k->size += db.size[i];
            break;
        }
    }
    for (U i = 0; i < KINDS; i++)
        if (kinds[i].count)
            kinds[kindCount++] = kinds[i];
    qsort(kinds, kindCount, sizeof(Kind), rankKind);
}
