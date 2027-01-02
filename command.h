// The list of commands and the item list every menu shares. popup.h shows it, control.h runs it.
enum { P_NONE, P_MENU, P_FILTER, P_PLACE, P_SUGGEST, P_PALETTE, P_CONFIRM, P_NOTICE, P_HEALTH, P_REVIEW, P_UPDATE, P_FELL };
enum { // Commands. The palette, menus, keys and buttons all go through run().
    CMD_NONE, CMD_VIEW_TREE, CMD_VIEW_MAP, CMD_VIEW_LIST, CMD_VIEW_DIFF, CMD_VIEW_CLEAN, CMD_VIEW_TREES, CMD_PLACE, CMD_HOME, CMD_BROWSE, CMD_RESCAN,
    CMD_STOP, CMD_BACK, CMD_UNITS, CMD_CLEAR, CMD_FILTER_KIND, CMD_FILTER_SIZE, CMD_FILTER_AGE, CMD_QUICK,
    CMD_TOKEN, CMD_TERM, CMD_RECENT, CMD_PALETTE, CMD_UP, CMD_HEALTH, CMD_SCAN_PATH, CMD_SCAN_DRIVE,
    CMD_SEARCH_FOR, CMD_SELECT_ALL, CMD_CLEAR_PICKS, CMD_MORE, CMD_SORT, CMD_YES, CMD_NO, CMD_FOCUS_SEARCH,
    CMD_MAP_FULL, CMD_MIN, CMD_MAX, CMD_CLOSE, CMD_EXPAND_ALL, CMD_FOLD_ALL,
    CMD_MARKS, CMD_SINCE, CMD_SINCE_PICK, CMD_SAVED, CMD_KEEP_ON, CMD_KEEP_OFF, CMD_DELETE_SAVED, CMD_DELETE_ALL, CMD_OPEN_SAVED,
    CMD_WHOLE, CMD_CLEAN_MARKS, CMD_REVIEW, CMD_UNTICK, CMD_TICK_SAFE, CMD_TICK_THESE, CMD_UNTICK_THESE, CMD_WHY_NOT, CMD_SWEEP_GO, CMD_SWEEP_STOP, CMD_SWEEP_END,
    CMD_UPDATES, CMD_UPDATES_ON, CMD_UPDATES_OFF, CMD_UPDATE_CHECK, CMD_UPDATE_SHOW, CMD_UPDATE_GET, CMD_UPDATE_LATER, CMD_UPDATE_SKIP,
    CMD_UPDATE_CANCEL, CMD_UPDATE_PAGE,
    CMD_TREES_AGAIN, CMD_TREES_STOP, CMD_TREES_SAFE, CMD_TREES_CLEAR, CMD_TREES_REMOVE, CMD_TREES_FORCE, CMD_TREES_SLIM, CMD_TREES_TIDY, CMD_TREES_SHOW,
    CMD_TREES_COPY, CMD_TREES_PICK, CMD_TREES_GROUP, CMD_TREES_SLIMS, CMD_TREES_CHOOSE, CMD_TREES_LOOKS, CMD_TREES_LEAN, CMD_SAID_MENU, CMD_SAID_ASK, CMD_SAID_YES, CMD_SAID_LIST, CMD_SAID_DROP, CMD_FELL_GO, CMD_FELL_STOP, CMD_FELL_END, CMD_FELL_AGREE, CMD_FELL_OWN, CMD_FELL_AGAIN,
    CMD_FIND_SCOPE, CMD_FIND_SCOPE_SET, CMD_FIND_TYPE_SET, CMD_FIND_SORT, CMD_FIND_OPEN,
    CMD_FIND_EXPLORER, CMD_FIND_COPY, CMD_FIND_TREE, CMD_FIND_RECYCLE, CMD_FIND_PREV, CMD_FIND_NEXT, CMD_FIND_RECHECK,
    CMD_SETTINGS, CMD_SETTINGS_BACK, CMD_SETTINGS_SECTION, CMD_PROJECT_PAGE, CMD_RELEASE_NOTES, CMD_SETTINGS_DRIVES,
    CMD_RESCAN_ALL,
    CMD_SELECTION = 300 // From here on: actions on the selection, see actions.h.
};
typedef struct {
    U cmd, arg;
    const WCHAR *icon;
    WCHAR label[260], hint[90];
    BYTE head, line, off, check, danger;
} Item;
static struct {
    int kind, count, cur, top, shown;
    Item item[96];
    Box anchor, box;
    double start;
    U back; // Focus to restore.
    WCHAR title[160], body[3600], note[400], yes[60];
    int danger;
    U answer; // What Yes runs.
} pop;
static int treesByProject; // How the Worktrees view groups its list.
enum { SET_UPDATES, SET_SAVED, SET_DISPLAY, SET_SEARCH, SET_WORKTREES, SET_SECTIONS };
static int settingsOpen, settingsSection;
static WCHAR rootsSeen[6][CAP > 520 ? 520 : CAP];
static int rootsCount;
static void run(U cmd, U arg);
static Box searchBox(void);
static void openPopup(int kind, Box anchor);
static void notice(const WCHAR *title, const WCHAR *body);
static void jumpTo(U id);
static void focusResults(void);
static void startAt(const WCHAR *path);
static int modal(void) { return pop.kind && pop.kind != P_SUGGEST; }

static Item *addItem(U cmd, U arg, const WCHAR *icon, const WCHAR *label, const WCHAR *hint) {
    if (pop.count == len(pop.item))
        pop.count--;
    Item *i = pop.item + pop.count++;
    *i = (Item){.cmd = cmd, .arg = arg, .icon = icon};
    lstrcpynW(i->label, label, len(i->label));
    lstrcpynW(i->hint, hint ? hint : L"", len(i->hint));
    return i;
}
static void addHead(const WCHAR *label) { addItem(0, 0, NULL, label, NULL)->head = 1; }
static void addLine(void) { addItem(0, 0, NULL, L"", NULL)->line = 1; }
