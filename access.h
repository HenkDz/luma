// Screen reader support. One IAccessible object describes the zones of the last frame, so everything
// that can be clicked also has a name, a role, a state, a place and a default action.
// Child n is zones[n - 1]. The search box is a real edit control and speaks for itself.
#include <initguid.h> // Makes oleacc.h define its two GUIDs here, no extra library.
#include <oleacc.h>
static U pendingFocus, pendingFact;
static void activate(U key);
static void announce(U key) {
    if (KIND(key) == K_FACT)
        pendingFact = key;
    else
        pendingFocus = key;
}
// Events name a child by its index, which is only known once the new frame is drawn.
static void announceNow(void) {
    U keys[] = {pendingFocus, pendingFact};
    DWORD event[] = {EVENT_OBJECT_FOCUS, EVENT_SYSTEM_ALERT};
    pendingFocus = pendingFact = 0;
    for (int k = 0; k < 2; k++)
        for (int i = 0; keys[k] && i < zoneCount; i++)
            if (zones[i].key == keys[k])
                NotifyWinEvent(event[k], app, OBJID_CLIENT, i + 1);
}
static void speak(const Zone *z, WCHAR *out, int cap) {
    U key = z->key;
    WCHAR name[1024], size[40], date[40];
    *out = 0;
    if (KIND(key) == K_SPLIT || KIND(key) == K_SCROLL)
        lstrcpynW(out, KIND(key) == K_SPLIT ? L"Divider between tree and map" : L"Scroll bar", cap);
    else if (z->name)
        lstrcpynW(out, z->name, cap);
    else if (busy)
        return;
    else if (KIND(key) == K_TYPE && ARG(key) < kindCount) {
        Kind *k = kinds + ARG(key);
        bytes(kindBytes(k), size);
        swprintf(out, cap, L".%hs files, %ls, %u files, %ls", k->ext, size, k->count, families[k->family].name);
    } else if ((KIND(key) == K_ROW && ARG(key) < db.hits) || (KIND(key) == K_TILE && (int)ARG(key) < tileCount)) {
        Tile *t = KIND(key) == K_TILE ? tiles + ARG(key) : NULL;
        U id = t ? t->id : db.ids[ARG(key)];
        if (t && t->kind == REST) {
            swprintf(out, cap, L"%u smaller items", t->count);
            return;
        }
        int folder = (db.par[id] & DIR) != 0;
        displayName(id, name, 700);
        bytes(metric()[id], size);
        dateText(db.when[id], date, 40);
        Q up = metric()[parentId(id)];
        if (folder)
            swprintf(out, cap, L"%ls, folder, %ls, %.1f%% of its parent, %u files, changed %ls", name, size,
                     up ? 100. * metric()[id] / up : 0., db.files[id], *date ? date : L"unknown");
        else
            swprintf(out, cap, L"%ls, %ls, changed %ls", name, size, *date ? date : L"unknown");
        U others = namesOf(&db, id) - 1;
        if (others)
            swprintf(out + wcslen(out), cap - wcslen(out), others == 1 ? L", shares its space with 1 other name" : L", shares its space with %u other names", others);
        int sug = showsClean() ? findOf(id) : -1;
        if (sug >= 0)
            swprintf(out + wcslen(out), cap - wcslen(out), L", cleanup: %ls", spokenLabel(clean.find + sug));
        long long amount;
        int state = showsChange() ? changeOf(id, &amount) : SAME;
        if (state != SAME) {
            signedBytes(amount, size);
            swprintf(out + wcslen(out), cap - wcslen(out), L", %ls %ls", stateName(state), state == UNREAD ? L"" : size);
        }
    }
}
static LONG roleOf(const Zone *z) {
    static const LONG roles[] = {ROLE_SYSTEM_PUSHBUTTON, ROLE_SYSTEM_PAGETAB, ROLE_SYSTEM_CHECKBUTTON,
                                 ROLE_SYSTEM_MENUITEM, ROLE_SYSTEM_LISTITEM, ROLE_SYSTEM_OUTLINEITEM,
                                 ROLE_SYSTEM_LINK, ROLE_SYSTEM_LIST, ROLE_SYSTEM_OUTLINE, ROLE_SYSTEM_GRAPHIC,
                                 ROLE_SYSTEM_STATICTEXT, ROLE_SYSTEM_LISTITEM, ROLE_SYSTEM_COLUMNHEADER,
                                 ROLE_SYSTEM_DIALOG};
    return roles[z->role];
}
static U focusNow(void) {
    if (pop.kind && pop.cur >= 0 && pop.cur < pop.count)
        return KEY(K_ITEM, pop.cur);
    if (focusKey == KEY(K_LIST, 0))
        return KEY(K_ROW, cursor);
    if (focusKey == KEY(K_LIST, 1))
        return KEY(K_DRIVE, selected);
    if (focusKey == KEY(K_LIST, 3))
        return KEY(K_CHANGE, trendAt);
    if (focusKey == KEY(K_LIST, 4))
        return KEY(K_CLEAN, tidyAt);
    if (focusKey == KEY(K_LIST, 6))
        return KEY(K_TREE, glade.at);
    if (focusKey == KEY(K_LIST, 7) && glade.itemAt != ALL)
        return KEY(K_FILE, glade.itemAt);
    if (focusKey == KEY(K_LIST, 5) && historyBase >= 0)
        return KEY(K_BAR, historyBase);
    return focusKey;
}
static LONG stateOf(const Zone *z) {
    LONG s = 0;
    U key = z->key, kind = KIND(key);
    int row = z->role == AS_ROW || z->role == AS_TREE_ROW || z->role == AS_ITEM;
    if (z->off)
        s |= STATE_SYSTEM_UNAVAILABLE;
    if (z->tab || row || z->role == AS_MENU)
        s |= STATE_SYSTEM_FOCUSABLE;
    if (row)
        s |= STATE_SYSTEM_SELECTABLE | (z->on ? STATE_SYSTEM_SELECTED : 0);
    else if (z->on)
        s |= STATE_SYSTEM_CHECKED;
    if (z->role == AS_TEXT)
        s |= STATE_SYSTEM_READONLY;
    if (z->role == AS_LINK)
        s |= STATE_SYSTEM_LINKED;
    if (kind == K_ROW && !busy && tree && ARG(key) < db.hits && hasKids(db.ids[ARG(key)]))
        s |= expanded(db.ids[ARG(key)]) ? STATE_SYSTEM_EXPANDED : STATE_SYSTEM_COLLAPSED;
    if (kind == K_BRANCH)
        for (U i = 0; i < snap.count; i++)
            if (snap.rows[i].id == ARG(key) && snap.rows[i].child)
                s |= snap.rows[i].open ? STATE_SYSTEM_EXPANDED : STATE_SYSTEM_COLLAPSED;
    if (key == hot)
        s |= STATE_SYSTEM_HOTTRACKED;
    if (key == focusNow() && GetFocus() == app)
        s |= STATE_SYSTEM_FOCUSED;
    return s;
}
static const Zone *child(VARIANT v) {
    return v.vt == VT_I4 && v.lVal > 0 && v.lVal <= zoneCount ? zones + v.lVal - 1 : NULL;
}
static int isSelf(VARIANT v) { return v.vt == VT_I4 && v.lVal == CHILDID_SELF; }

typedef IAccessible Acc;
static LONG accRefs = 1;
static HRESULT STDMETHODCALLTYPE aQuery(Acc *a, REFIID id, void **out) {
    if (IsEqualIID(id, &IID_IUnknown) || IsEqualIID(id, &IID_IDispatch) || IsEqualIID(id, &IID_IAccessible)) {
        *out = a;
        InterlockedIncrement(&accRefs);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE aAddRef(Acc *a) { return InterlockedIncrement(&accRefs); }
static ULONG STDMETHODCALLTYPE aRelease(Acc *a) { return InterlockedDecrement(&accRefs); }
static HRESULT STDMETHODCALLTYPE aTypeCount(Acc *a, UINT *n) {
    *n = 0;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE aTypeInfo(Acc *a, UINT i, LCID l, ITypeInfo **t) {
    *t = NULL;
    return E_NOTIMPL;
}
static HRESULT STDMETHODCALLTYPE aIds(Acc *a, REFIID r, LPOLESTR *n, UINT c, LCID l, DISPID *d) { return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE aInvoke(Acc *a, DISPID d, REFIID r, LCID l, WORD w, DISPPARAMS *p, VARIANT *v,
                                         EXCEPINFO *e, UINT *u) {
    return E_NOTIMPL;
}
static HRESULT STDMETHODCALLTYPE aParent(Acc *a, IDispatch **out) {
    *out = NULL;
    return AccessibleObjectFromWindow(app, (DWORD)OBJID_WINDOW, &IID_IDispatch, (void **)out);
}
static HRESULT STDMETHODCALLTYPE aCount(Acc *a, long *n) {
    *n = zoneCount;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE aChild(Acc *a, VARIANT v, IDispatch **out) {
    *out = NULL;
    return S_FALSE; // Children are simple elements.
}
static HRESULT STDMETHODCALLTYPE aName(Acc *a, VARIANT v, BSTR *out) {
    static WCHAR s[4600];
    *out = NULL;
    const Zone *z = child(v);
    if (z)
        speak(z, s, len(s));
    else if (isSelf(v))
        GetWindowTextW(app, s, len(s));
    else
        return E_INVALIDARG;
    if (*s)
        *out = SysAllocString(s);
    return *out ? S_OK : S_FALSE;
}
static HRESULT STDMETHODCALLTYPE aNone(Acc *a, VARIANT v, BSTR *out) {
    *out = NULL;
    return S_FALSE;
}
static HRESULT STDMETHODCALLTYPE aRole(Acc *a, VARIANT v, VARIANT *out) {
    const Zone *z = child(v);
    out->vt = VT_I4;
    out->lVal = z ? roleOf(z) : ROLE_SYSTEM_CLIENT;
    return z || isSelf(v) ? S_OK : E_INVALIDARG;
}
static HRESULT STDMETHODCALLTYPE aState(Acc *a, VARIANT v, VARIANT *out) {
    const Zone *z = child(v);
    out->vt = VT_I4;
    out->lVal = z ? stateOf(z) : STATE_SYSTEM_FOCUSABLE;
    return z || isSelf(v) ? S_OK : E_INVALIDARG;
}
static HRESULT STDMETHODCALLTYPE aTopic(Acc *a, BSTR *f, VARIANT v, long *t) { return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE aKeys(Acc *a, VARIANT v, BSTR *out) {
    const Zone *z = child(v);
    static const struct {
        U cmd;
        const WCHAR *key;
    } keys[] = {{CMD_VIEW_TREE, L"Ctrl+1"}, {CMD_VIEW_MAP, L"Ctrl+2"}, {CMD_VIEW_LIST, L"Ctrl+3"}, {CMD_VIEW_DIFF, L"Ctrl+4"}, {CMD_VIEW_CLEAN, L"Ctrl+5"}, {CMD_VIEW_TREES, L"Ctrl+6"}, {CMD_TREES_COPY, L"Ctrl+C"}, {CMD_TREES_SHOW, L"Ctrl+E"}, {CMD_PLACE, L"Ctrl+L"},
                {CMD_RESCAN, L"F5"}, {CMD_CLEAR, L"Esc"}, {RECYCLE_ITEMS, L"Delete"}, {COPY_PATHS, L"Ctrl+C"},
                {REVEAL_ITEMS, L"Ctrl+E"}};
    *out = NULL;
    for (int i = 0; z && i < len(keys); i++)
        if (z->key == KEY(K_CMD, keys[i].cmd))
            *out = SysAllocString(keys[i].key);
    return *out ? S_OK : S_FALSE;
}
static HRESULT STDMETHODCALLTYPE aFocus(Acc *a, VARIANT *out) {
    U key = focusNow();
    out->vt = VT_EMPTY;
    if (GetFocus() != app && !pop.kind)
        return S_FALSE;
    out->vt = VT_I4;
    out->lVal = CHILDID_SELF;
    for (int i = 0; i < zoneCount; i++)
        if (zones[i].key == key)
            out->lVal = i + 1;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE aSelection(Acc *a, VARIANT *out) {
    out->vt = VT_EMPTY;
    for (int i = 0; i < zoneCount; i++)
        if (KIND(zones[i].key) == K_ROW && zones[i].on) {
            out->vt = VT_I4;
            out->lVal = i + 1;
            return S_OK;
        }
    return S_FALSE;
}
static HRESULT STDMETHODCALLTYPE aAction(Acc *a, VARIANT v, BSTR *out) {
    const Zone *z = child(v);
    *out = z && z->role != AS_TEXT && z->role != AS_DIALOG ? SysAllocString(L"Press") : NULL;
    return *out ? S_OK : S_FALSE;
}
static HRESULT STDMETHODCALLTYPE aSelect(Acc *a, long flags, VARIANT v) {
    const Zone *z = child(v);
    if (!z || acting)
        return E_INVALIDARG;
    if (KIND(z->key) == K_ROW)
        setCursor(ARG(z->key), flags & SELFLAG_ADDSELECTION ? TOGGLE : REPLACE, 0);
    else if (KIND(z->key) == K_CHANGE)
        pickTrend(ARG(z->key));
    else if (KIND(z->key) == K_CLEAN)
        pickTidy(ARG(z->key));
    else if (KIND(z->key) == K_TREE)
        pickGlade(ARG(z->key));
    else if (KIND(z->key) == K_FILE)
        pickItem(ARG(z->key));
    else if (KIND(z->key) == K_BAR)
        pickBar((int)ARG(z->key));
    else if (z->tab) {
        SetFocus(app);
        focusKey = z->key;
        redraw();
    }
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE aLocation(Acc *a, long *x, long *y, long *w, long *h, VARIANT v) {
    const Zone *z = child(v);
    RECT r;
    GetClientRect(app, &r);
    if (z)
        r = (RECT){(LONG)z->box.l, (LONG)z->box.t, (LONG)z->box.r, (LONG)z->box.b};
    MapWindowPoints(app, NULL, (POINT *)&r, 2);
    *x = r.left, *y = r.top, *w = r.right - r.left, *h = r.bottom - r.top;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE aNavigate(Acc *a, long dir, VARIANT v, VARIANT *out) {
    long at = v.vt == VT_I4 ? v.lVal : 0;
    out->vt = VT_EMPTY;
    long to = dir == NAVDIR_FIRSTCHILD ? 1 : dir == NAVDIR_LASTCHILD ? zoneCount
              : dir == NAVDIR_NEXT && at ? at + 1 : dir == NAVDIR_PREVIOUS && at ? at - 1 : 0;
    if (to < 1 || to > zoneCount)
        return S_FALSE;
    out->vt = VT_I4;
    out->lVal = to;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE aHit(Acc *a, long x, long y, VARIANT *out) {
    POINT p = {x, y};
    ScreenToClient(app, &p);
    RECT r;
    GetClientRect(app, &r);
    out->vt = VT_EMPTY;
    if (!PtInRect(&r, p))
        return S_FALSE;
    out->vt = VT_I4;
    out->lVal = CHILDID_SELF;
    for (int i = popupZone; i < zoneCount; i++)
        if (within(zones[i].box, p))
            out->lVal = i + 1;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE aPress(Acc *a, VARIANT v) {
    const Zone *z = child(v);
    if (!z || z->off || acting || (popupZone && z - zones < popupZone))
        return E_INVALIDARG;
    PostMessageW(app, WM_APP + 6, z->key, 0); // Return before a dialog can open.
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE aPut(Acc *a, VARIANT v, BSTR s) { return E_NOTIMPL; }
static IAccessibleVtbl accTable = {
    aQuery, aAddRef, aRelease, aTypeCount, aTypeInfo, aIds, aInvoke, aParent, aCount, aChild, aName, aNone, aNone,
    aRole, aState, aNone, aTopic, aKeys, aFocus, aSelection, aAction, aSelect, aLocation, aNavigate, aHit, aPress,
    aPut, aPut};
static IAccessible accessible = {&accTable};
static void nameEdit(HWND h, const WCHAR *name) {
    IAccPropServices *s = NULL;
    if (SUCCEEDED(CoCreateInstance(&CLSID_AccPropServices, NULL, CLSCTX_INPROC_SERVER, &IID_IAccPropServices, (void **)&s))) {
        s->lpVtbl->SetHwndPropStr(s, h, (DWORD)OBJID_CLIENT, CHILDID_SELF, PROPID_ACC_NAME, name);
        s->lpVtbl->Release(s);
    }
}
