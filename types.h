// File families and a bounded extension histogram. No per-file strings or UI objects.
enum { VIDEO, IMAGE, AUDIO, DOCUMENT, ARCHIVE, CODE, PROGRAM, DATA, OTHER, FAMILIES };
static const struct {
    const char *term;     // As written after kind:
    const WCHAR *name;
    const char *endings;  // Space separated and space terminated.
} families[FAMILIES] = {
    {"video", L"Video",
     " mp4 mkv mov avi wmv webm m4v mpg mpeg flv m2ts mts vob 3gp ogv braw r3d mxf "},
    {"image", L"Images",
     " jpg jpeg png gif heic heif webp bmp tif tiff svg raw cr2 cr3 nef arw dng orf rw2 raf psd psb "
     "ai xcf ico avif jxl exr hdr tga dds kra afphoto "},
    {"audio", L"Audio", " mp3 flac wav m4a aac ogg opus wma aiff aif alac mid midi ape dsf m4b "},
    {"document", L"Documents",
     " pdf doc docx xls xlsx xlsm ppt pptx odt ods odp txt rtf md epub mobi azw3 csv tex pages key "
     "numbers one msg eml pst ost djvu xps "},
    {"archive", L"Archives",
     " zip 7z rar tar gz tgz bz2 xz zst lz4 cab iso img dmg wim esd jar war whl nupkg deb rpm lzma "
     "br z "},
    {"code", L"Code",
     " c h cc cpp cxx hpp hxx cs java js mjs cjs jsx tsx py pyc pyi rb go rs php swift kt kts scala "
     "sql sh bash ps1 psm1 bat cmd html htm css scss sass less json jsonc yaml yml toml xml vue svelte "
     "lua r m mm pl dart ex exs erl hs clj fs vb asm s lock map ipynb proto graphql cmake gradle ini "
     "cfg conf blood "},
    {"app", L"Apps",
     " exe dll sys msi msix msixbundle appx ocx drv cpl scr com efi so dylib lib a o obj pdb pyd node "
     "apk aab ipa app mui winmd ttf otf woff woff2 fon "},
    {"data", L"Data",
     " vhd vhdx vdi vmdk qcow2 ova bin dat db sqlite sqlite3 mdb accdb mdf ldf parquet arrow npy npz "
     "h5 hdf5 pt pth ckpt safetensors gguf onnx pak bak dump dmp log etl evtx edb idx pack cache "
     "blob rdb wal vpk uasset ucas utoc bundle "},
    {"other", L"Other", ""},
};
typedef struct {
    char ext[17];
    BYTE family;
    U count;
    Q disk, size;
} Kind;
#define KINDS 8192
// The worker fills `freshKinds`; the window swaps it in, so drawing never sees a half-built table.
static Kind *kinds, *freshKinds;
static U kindCount, freshKindCount;
static Q familyBytes[FAMILIES], freshFamilyBytes[FAMILIES];
static int typesDirty, typesFresh;
static Q kindBytes(const Kind *k) { return logical ? k->size : k->disk; }
static int rankKind(const void *a, const void *b) {
    Q x = kindBytes(a), y = kindBytes(b);
    return x > y ? -1 : x < y ? 1 : strcmp(((const Kind *)a)->ext, ((const Kind *)b)->ext);
}
static U extIn(const Index *x, U id, char *out) {
    char *start = x->pool + x->off[id], *end = x->pool + x->off[id + 1], *p = end;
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
static U extKey(U id, char *out) { return extIn(&db, id, out); }
static int familyOf(const char *ext) {
    char word[20];
    size_t n = strlen(ext);
    if (!n || n > sizeof(word) - 3 || strchr(ext, ' '))
        return OTHER;
    word[0] = word[n + 1] = ' ';
    memcpy(word + 1, ext, n);
    word[n + 2] = 0;
    for (int f = 0; f < OTHER; f++)
        if (strstr(families[f].endings, word))
            return f;
    return OTHER;
}
// A folder takes the family of the largest file below it, so a closed folder still has a color.
static void tintFolders(Index *x) {
    U *best = VirtualAlloc(NULL, (size_t)x->n * 4, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!best)
        return;
    for (U i = x->n - 1; i; i--) {
        U p = x->par[i] & ~DIR;
        U weight = (x->par[i] & DIR) ? best[i] : (U)min(x->disk[i] >> 10, 0xfffffffeull) + 1;
        if (weight > best[p]) {
            best[p] = weight;
            x->kin[p] = x->kin[i];
        }
    }
    release(best);
}
// Families for an index that is not on screen yet.
static void findKinds(Index *x) {
    if (!(x->kin = malloc(x->n)))
        return;
    memset(x->kin, OTHER, x->n);
    // Few extensions cover most files, so remember the last answers.
    static struct { // Only a refresh comes here, one at a time.
        char ext[17];
        BYTE family;
    } known[1024];
    ZeroMemory(known, sizeof known);
    for (U i = 1; i < x->n; i++) {
        char ext[17];
        U hash = (x->par[i] & DIR) ? 0 : extIn(x, i, ext);
        if (!hash)
            continue;
        int k = hash & 1023;
        if (strcmp(known[k].ext, ext)) {
            strcpy(known[k].ext, ext);
            known[k].family = familyOf(ext);
        }
        x->kin[i] = known[k].family;
    }
    tintFolders(x);
}
static void typeIndex(void) {
    int first = !db.kin;
    typesDirty = 0;
    if (!freshKinds)
        freshKinds = malloc(sizeof(Kind) * KINDS);
    if (first && db.n && (db.kin = malloc(db.n)))
        memset(db.kin, OTHER, db.n);
    if (!freshKinds || !db.kin)
        return;
    memset(freshKinds, 0, sizeof(Kind) * KINDS);
    memset(freshFamilyBytes, 0, sizeof freshFamilyBytes);
    freshKindCount = 0;
    for (U i = 1; i < db.n; i++) {
        if ((db.par[i] & DIR) || bit(removed, i))
            continue;
        char ext[17];
        U hash = extKey(i, ext);
        for (U j = 0; hash && j < 32; j++) {
            Kind *k = freshKinds + ((hash + j) & (KINDS - 1));
            if (!k->count) {
                strcpy(k->ext, ext);
                k->family = familyOf(ext);
            } else if (strcmp(k->ext, ext))
                continue;
            k->count++;
            k->disk += db.disk[i];
            k->size += db.size[i];
            db.kin[i] = k->family;
            break;
        }
        freshFamilyBytes[db.kin[i]] += metric()[i];
    }
    if (first)
        tintFolders(&db);
    for (U i = 0; i < KINDS; i++)
        if (freshKinds[i].count)
            freshKinds[freshKindCount++] = freshKinds[i];
    qsort(freshKinds, freshKindCount, sizeof(Kind), rankKind);
    typesFresh = 1;
}
static void showTypes(void) {
    if (!typesFresh)
        return;
    free(kinds);
    kinds = freshKinds;
    freshKinds = NULL;
    kindCount = freshKindCount;
    Kind *less = realloc(kinds, sizeof(Kind) * (kindCount + 1)); // Most of the table is empty.
    kinds = less ? less : kinds;
    memcpy(familyBytes, freshFamilyBytes, sizeof familyBytes);
    typesFresh = 0;
}
