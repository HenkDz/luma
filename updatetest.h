// Tests of the updater. All of this exists only in LumaBench.exe and in the throwaway copies that update_test.py makes of
// it. A published Luma.exe has none of these options, and inspect_exe.py fails the build if one shows up there.
#ifdef LUMA_TEST
static WCHAR rigClass[40];
// port=N,tls=1,full=1,stop=N,hidden=1,quick=1,timeout=SECONDS,act=N,view=N
static void readRig(const WCHAR *s) {
    struct {
        const WCHAR *name;
        int *to;
    } all[] = {{L"port=", &rig.port}, {L"tls=", &rig.tls}, {L"full=", &rig.full}, {L"stop=", &rig.stop}, {L"hidden=", &rig.hidden},
               {L"quick=", &rig.quick}, {L"timeout=", &rig.timeout}, {L"act=", &rig.act}, {L"plain=", &rig.plain}, {L"view=", &rig.view}};
    for (int i = 0; i < len(all); i++) {
        const WCHAR *at = wcsstr(s, all[i].name);
        if (at)
            *all[i].to = _wtoi(at + wcslen(all[i].name));
    }
    swprintf(rigClass, len(rigClass), L"LumaRig%d", rig.port); // The owner's own Luma windows must not matter to a test.
    windowClass = rigClass;
}
static void rigSays(const char *form, ...) {
    WCHAR path[700];
    char s[1200];
    DWORD n;
    va_list list;
    va_start(list, form);
    int k = vsprintf(s, form, list);
    va_end(list);
    homeOf(path, len(path), L"\\rig.log");
    HANDLE h = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS, 0, NULL);
    WriteFile(h, s, k, &n, NULL);
    CloseHandle(h);
}
enum { ACT_LOOK = 1, ACT_UPDATE, ACT_CANCEL, ACT_SKIP, ACT_WATCH, ACT_CLOSE, ACT_NO, ACT_IDLE, ACT_REFUSE };
static void autopilot(void) {
    static int step, ticks, shown;
    static const WCHAR *waited;
    WCHAR v[24];
    ticks++;
    if (taking.target) { // The new version, after it took over.
        if (!busy && !refreshing && (taking.homeless ? ticks > 20 : 1)) {
            char root[900] = "";
            WideCharToMultiByte(CP_UTF8, 0, page ? L"-" : db.root, -1, root, sizeof root, NULL, NULL);
            if (view == V_DIFF) // The history has to be there again as well.
                rigSays("bars %d\n", trail.ready && trailFits() && change.ready ? trail.n : -1);
            rigSays("new %ls view=%d root=%s homeless=%d keep=%d\n", versionText(up.own, v), view, root, taking.homeless, keeping());
            if (!taking.homeless)
                DestroyWindow(app);
            else
                KillTimer(app, 12);
        }
        return;
    }
    if (rig.act == ACT_WATCH || rig.act == ACT_IDLE) { // Does nothing itself. Says what Luma does without being asked.
        if (ticks == (rig.act == ACT_IDLE ? 40 : 30)) {
            rigSays("watched state=%d library=%d question=%d\n", up.state, GetModuleHandleW(L"winhttp.dll") != NULL, pop.kind == P_NOTICE && pop.answer == CMD_UPDATES_OFF);
            DestroyWindow(app);
        }
        return;
    }
    if (rig.act == ACT_NO)
        return;
    if (rig.act == ACT_REFUSE) { // Closes the question without an answer. That is a no, but asking by hand still works.
        if (pop.kind == P_NOTICE && pop.answer == CMD_UPDATES_OFF) {
            cancelPopup();
            Choice c;
            readChoice(&c);
            rigSays("refused choice=%d library=%d\n", c.check, GetModuleHandleW(L"winhttp.dll") != NULL);
            rig.act = ACT_LOOK;
        }
        return;
    }
    if (!step) {
        if (busy || refreshing)
            return;
        if (rig.view && view != rig.view) {
            setView(rig.view);
            return;
        }
        step = 1;
        run(CMD_UPDATE_CHECK, 0);
        return;
    }
    if (up.state == UP_OFFER && step == 1) {
        if (!shown) {
            rigSays("offer %ls %llu\n", versionText(up.offer.is, v), up.offer.size);
            shown = 1;
        }
        if (rig.act == ACT_LOOK)
            DestroyWindow(app);
        else if (rig.act == ACT_SKIP) {
            runItem(2);
            Choice c;
            readChoice(&c);
            rigSays("skipped %ls state=%d\n", versionText(c.skip, v), up.state);
            DestroyWindow(app);
        } else {
            step = 2;
            runItem(0);
        }
    } else if (up.state == UP_CURRENT || up.state == UP_FAILED) {
        rigSays(up.state == UP_CURRENT ? "current\n" : "failed %d\n", up.fail);
        cancelPopup();
        DestroyWindow(app);
    } else if (up.state == UP_GETS && rig.act == ACT_CANCEL && up.got > 100000 && step == 2) {
        step = 3;
        runItem(0);
    } else if (up.state == UP_GETS && rig.act == ACT_CLOSE && up.got > 100000 && step == 2) {
        double t = now();
        step = 3;
        SendMessageW(app, WM_CLOSE, 0, 0);
        rigSays("closed in %.0f ms\n", now() - t);
    } else if (up.state == UP_HOLDS) {
        const WCHAR *w = waitsFor();
        if (w && w != waited)
            rigSays("waits for %ls\n", waited = w);
    }
}

static const char goodAnswer[] =
    "{\"url\":\"https://evil.example/x\",\"tag_name\":\"v1.2.3\",\"draft\":false,\"immutable\":false,\"prerelease\":false,\"n\":[1,-2.5e+3,true,null,{}],\n"
    " \"assets\":[{\"name\":\"LICENSES.txt\",\"state\":\"uploaded\",\"size\":9,\"digest\":null},"
    "{\"uploader\":{\"login\":\"x\",\"size\":\"y\"},\"name\":\"Luma.exe\",\"state\":\"uploaded\",\"size\":1110016,"
    "\"digest\":\"sha256:fd578aefaa51cfeeae44a754d0a8125ff34eba76aa79a06302307e5a37d1486b\",\"browser_download_url\":\"https://evil.example/Luma.exe\"},"
    "{\"name\":\"Luma.exe.sha256\",\"state\":\"uploaded\",\"size\":75}],\"body\":\"## New\\r\\n- **Bold** `x` \\u202egnp.exe \\ud83d\\ude00\"}";
static size_t edited(char *out, const char *from, const char *to) {
    const char *at = strstr(goodAnswer, from);
    check(at != NULL, 101);
    size_t n = at - goodAnswer;
    memcpy(out, goodAnswer, n);
    strcpy(out + n, to);
    strcat(out, at + strlen(from));
    return strlen(out);
}
static unsigned answerTest(const WCHAR *folder) {
    static Release r, good;
    static char s[1 << 16];
    printf("updates: ");
    check(readAnswer(goodAnswer, sizeof goodAnswer - 1, &good) == READ_OK && good.is.part[1] == 2 && good.size == 1110016 && good.digest[0] == 0xfd, 102);
    check(!wcscmp(good.notes, L"New\n- Bold x gnp.exe \xd83d\xde00"), 103);
    static const struct {
        const char *from, *to;
        int want;
    } edits[] = {{"\"draft\":false", "\"draft\":true", READ_UNFINISHED}, {"\"prerelease\":false", "\"prerelease\":true", READ_UNFINISHED},
                 {"\"draft\":false", "\"draft\":\"false\"", READ_BAD}, {"\"draft\":false", "\"draft\":0", READ_BAD}, {"\"draft\":false,", "", READ_BAD},
                 {"\"prerelease\":false,", "", READ_BAD}, {"\"draft\":false", "\"draft\":false,\"draft\":false", READ_BAD},
                 {"v1.2.3", "1.2.3", READ_BAD}, {"v1.2.3", "v1.2", READ_BAD}, {"v1.2.3", "v1.2.3-beta", READ_BAD}, {"v1.2.3", "v1.2.3.4", READ_BAD},
                 {"v1.2.3", "v01.2.3", READ_BAD}, {"v1.2.3", "v1.2.70000", READ_BAD}, {"v1.2.3", "v1.2.4294967299", READ_BAD}, {"v1.2.3", "v1.2.3/../..", READ_BAD},
                 {"v1.2.3", "v1.2.3\\u0000", READ_BAD}, {"v1.2.3", " v1.2.3", READ_BAD}, {"v1.2.3", "v-1.2.3", READ_BAD}, {"v1.2.3", "", READ_BAD},
                 {"v1.2.3\"", "v1.2.3\",\"tag_name\":\"v9.9.9\"", READ_BAD}, {"\"name\":\"Luma.exe\"", "\"name\":\"luma.exe\"", READ_FILES},
                 {"\"name\":\"Luma.exe\"", "\"name\":\"Luma.exe\",\"name\":\"x\"", READ_BAD}, {"LICENSES.txt", "Luma.exe", READ_FILES},
                 {"Luma.exe.sha256\"", "Luma.sha256\"", READ_FILES}, {"sha256:fd", "sha256:FD", READ_FILES}, {"sha256:fd", "sha1:fd", READ_FILES},
                 {"sha256:fd", "sha256:f", READ_FILES}, {"1110016", "0", READ_FILES}, {"1110016", "99999999999", READ_FILES}, {"1110016", "-5", READ_BAD},
                 {"1110016", "1110016.5", READ_BAD}, {"1110016", "\"1110016\"", READ_BAD}, {"1110016", "01110016", READ_BAD}, {"null,{}", "nul,{}", READ_BAD},
                 {"true,null", "true null", READ_BAD}, {"-2.5e+3", "-.5", READ_BAD}, {"\"n\":", "\"n\":[],", READ_BAD}, {"evil", "\xff\xfe", READ_BAD},
                 {"evil", "\x01", READ_BAD}, {"evil", "\\x41", READ_BAD}, {"\\ude00\"}", "\\ude00\"}}", READ_BAD}, {"\\ude00\"}", "\\ude00\"", READ_BAD},
                 {"\\ude00\"}", "\\ude00\"} x", READ_BAD}, {"\"body\":\"", "\"body\":null,\"other\":\"", READ_OK}, {"\\ud83d\\ude00", "\\ud83d", READ_OK}};
    for (int i = 0; i < len(edits); i++) {
        int got = readAnswer(s, edited(s, edits[i].from, edits[i].to), &r);
        if (got != edits[i].want)
            printf("%s -> %s gave %d\n", edits[i].from, edits[i].to, got);
        check(got == edits[i].want, 104);
    }
    char *deep = malloc(ANSWER_MOST + 2);
    memset(deep, '[', ANSWER_MOST + 1);
    check(readAnswer(deep, ANSWER_MOST, &r) == READ_BAD && readAnswer(deep, ANSWER_MOST + 1, &r) == READ_BAD && readAnswer("", 0, &r) == READ_BAD, 105);
    free(deep);
    for (size_t n = 0; n < sizeof goodAnswer - 1; n++) { // Cut anywhere, in a block of exactly that size.
        char *cut = malloc(n + 1);
        memcpy(cut, goodAnswer, n);
        check(readAnswer(cut, n, &r) == READ_BAD, 106);
        free(cut);
    }
    int through = 0, rounds = 60000;
    U seed = 12345;
#define NEXT (seed = seed * 1664525u + 1013904223u, seed >> 8)
    for (int i = 0; i < rounds; i++) {
        size_t n = sizeof goodAnswer - 1;
        memcpy(s, goodAnswer, n);
        for (U k = 1 + NEXT % 3; k--;) {
            U at_ = NEXT % n, how = NEXT % 3;
            static const char odd[] = "\"\\{}[]:,0189.v-\n\xff";
            if (how == 0)
                s[at_] = odd[NEXT % (sizeof odd - 1)];
            else if (how == 1)
                memmove(s + at_, s + at_ + 1, --n - at_);
            else
                s[at_] ^= 1 << NEXT % 8;
        }
        if (readAnswer(s, n, &r) == READ_OK) {
            through++;
            check(r.size >= PROGRAM_LEAST && r.size <= PROGRAM_MOST && r.is.part[0] < 65536 && r.is.part[1] < 65536 && r.is.part[2] < 65536 && wcslen(r.notes) < NOTES_MOST, 107);
        }
    }
    printf("%d edited, %u cut and %d changed answers, ", (int)len(edits), (U)sizeof goodAnswer - 1, rounds);
    // Addresses.
    WCHAR host[64];
    check(mayVisit(L"https://api.github.com/a", FROM_API, 0, host) && mayVisit(L"https://github.com/a", FROM_FILES, 0, host) &&
              mayVisit(L"https://release-assets.githubusercontent.com/a?b=c", FROM_FILES, 1, host) && mayVisit(L"https://objects.githubusercontent.com/a", FROM_FILES, 2, host), 108);
    static const WCHAR *bad[] = {L"http://github.com/a", L"HTTPS://github.com/a", L"https://github.com", L"https://github.com:443/a", L"https://github.com.evil.example/a", L"https://evil.example/github.com/",
                                 L"https://x@github.com/a", L"https://github.com\\a/b", L"https://raw.githubusercontent.com/a", L"//github.com/a", L"/a", L"", L"file:///c:/a", L"https:///a",
                                 L"http://objects.githubusercontent.com/a", L"https://objects.githubusercontent.com/a b", L"https://objects.githubusercontent.com/a#b", L"https://objects.githubusercontent.com:80/a"};
    for (int i = 0; i < len(bad); i++)
        for (int hop = 0; hop < 3; hop++)
            check(!mayVisit(bad[i], FROM_API, hop, host) && !mayVisit(bad[i], FROM_FILES, hop, host), 109);
    check(!mayVisit(L"https://api.github.com/a", FROM_API, 1, host) && !mayVisit(L"https://github.com/a", FROM_FILES, 1, host) && !mayVisit(L"https://objects.githubusercontent.com/a", FROM_API, 1, host), 110);
    // Checksum file.
    BYTE sum[32];
#define SUM "fd578aefaa51cfeeae44a754d0a8125ff34eba76aa79a06302307e5a37d1486b"
    static const char *sums[] = {SUM "  Luma.exe\n", SUM "  Luma.exe\r\n", SUM "  Luma.exe", SUM " Luma.exe\n", SUM "  luma.exe\n", SUM "\n", SUM "  Luma.exe\n\n", SUM "0  Luma.exe\n", "x" SUM "  Luma.exe", ""};
    for (int i = 0; i < len(sums); i++)
        check(readSum(sums[i], strlen(sums[i]), sum) == (i < 3), 111);
    // The choice. Whatever is wrong with the file, the answer is no.
    wcscpy(dataHome, folder);
    static const struct {
        const char *text;
        int want;
    } files[] = {{"check=1\r\nlast=5\r\nskip=1.2.3\r\n", KEEP_ON}, {"check=0\r\n", KEEP_OFF}, {"check=1\r\nfuture=x y\r\n", KEEP_ON}, {"skip=1.2.3\r\n", NOT_ASKED}, {"", NOT_ASKED},
                 {"check=1", KEEP_OFF}, {"check=1\n", KEEP_OFF}, {"check=2\r\n", KEEP_OFF}, {"check=11\r\n", KEEP_OFF}, {"check=1\r\nlast=x\r\n", KEEP_OFF}, {"check=1\r\nskip=1.2\r\n", KEEP_OFF},
                 {"check=1\r\n\r\n", KEEP_OFF}, {"check=1\r\n\0\r\n", KEEP_OFF}, {"\xff\xfe", KEEP_OFF}};
    WCHAR path[700];
    swprintf(path, len(path), L"%ls\\update.txt", folder);
    Choice c, back;
    readChoice(&c);
    check(c.check == NOT_ASKED, 112);
    for (int i = 0; i < len(files); i++) {
        DWORD n;
        HANDLE h = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
        WriteFile(h, files[i].text, (DWORD)strlen(files[i].text) + (i == 12 ? 3 : 0), &n, NULL);
        readChoice(&c); // Still locked by this handle, as when it cannot be read.
        check(c.check == KEEP_OFF, 113);
        CloseHandle(h);
        readChoice(&c);
        if (c.check != files[i].want)
            printf("choice %d gave %d\n", i, c.check);
        check(c.check == files[i].want, 114);
    }
    c = (Choice){.check = KEEP_ON, .last = 77, .skip = {{4, 5, 6}}, .checked = 88, .result = CHECK_CURRENT};
    check(writeChoice(&c), 115);
    readChoice(&back);
    check(!memcmp(&c, &back, sizeof c), 116);
    updatesOff = 1;
    readChoice(&back);
    check(back.check == KEEP_OFF, 117);
    updatesOff = 0;
    // Only names the updater gives, and only through the record.
    check(isUpdateName(L"C:\\x\\Luma-update-0123456789abcdef.exe") && !isUpdateName(L"C:\\x\\Luma-update-0123456789abcdeF.exe") && !isUpdateName(L"C:\\x\\Luma-update-0123456789abcdef.exe.exe") &&
              !isUpdateName(L"C:\\x\\Luma.exe") && !isUpdateName(L"Luma-update-0123456789abcdef.exe") && !isUpdateName(L"C:\\Luma-update-0123456789abcdef.exe\\a.exe"), 118);
    // Arguments come back as they were.
    static const WCHAR *args[] = {L"C:\\", L"C:\\a b\\", L"a\"b", L"a\\\"b\\\\", L"", L"\x6587\x4ef6 \xe9", L"\\\\server\\share\\"};
    WCHAR line[600] = L"x";
    for (int i = 0; i < len(args); i++)
        quoteTo(line, args[i]);
    int n = 0;
    WCHAR **v = CommandLineToArgvW(line, &n);
    check(n == len(args) + 1, 119);
    for (int i = 0; i < len(args); i++)
        check(!wcscmp(v[i + 1], args[i]), 120);
    // Numbers, not text, decide what is newer.
    Version a = {{0, 9, 0}}, b = {{0, 10, 0}};
    check(newer(b, a) > 0 && newer(a, b) < 0 && !newer(a, a), 121);
    printf("addresses, checksum files, settings and arguments OK (%d harmless changes)\n", through);
    return 0;
}
#endif
