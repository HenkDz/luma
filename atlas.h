// The map: nested tiles for one folder, colored by file family. The finished map is kept as a picture, so
// hovering and zooming only move pixels. The Blood engine lays out each folder's children.
#define FANOUT 512   // Most children laid out per folder. The rest share one "smaller items" tile.
#define TILEMAX 8000
enum { LEAF, FRAME, REST };
typedef struct {
    U id;  // For REST, the folder that holds the small items.
    Box box; // Relative to the map.
    BYTE kind, depth;
    U count; // Items inside a REST tile.
} Tile;
static Tile *tiles;
static int tileCount;
static U mapRoot;
static Box mapBox;
static Picture *mapPicture, *oldPicture;
static int mapDirty = 1, mapStale; // Dirty: lay out again. Stale: same places, new colors.
static int litFamily = -1, litKind = -1; // Emphasis from the type chart.
static struct {
    double start;
    Box from, to; // The camera moves between two boxes of the old map, or of the new one when leaving.
    int in;       // 1 zoom in, -1 zoom out, 0 cross-fade.
} zoom;

static void redrawMap(void) {
    mapStale = 1;
    redraw();
}
static int mapInside(U folder) {
    for (U p = mapRoot;; p = parentId(p)) {
        if (p == folder)
            return 1;
        if (!p)
            return 0;
    }
}
static Tile *tileOf(U id) {
    for (int i = 0; i < tileCount; i++)
        if (tiles[i].id == id && tiles[i].kind != REST)
            return tiles + i;
    return NULL;
}
static void layTiles(U folder, Box b, int depth) {
    U top[FANOUT], n = 0, all = 0;
    Q shown = 0, total = 0;
    float room = wide(b) * tall(b) / (F(9) * F(9)); // As many as can still be told apart.
    U most = room < 96 ? 96 : room > FANOUT ? FANOUT : (U)room;
    CHILDREN(folder, k, j) {
        Q size = metric()[j];
        if (!size || bit(removed, j))
            continue;
        all++;
        total += size;
        if (n == most && size <= metric()[top[n - 1]])
            continue;
        U pos = n < most ? n++ : most - 1;
        while (pos && metric()[top[pos - 1]] < size) {
            top[pos] = top[pos - 1];
            pos--;
        }
        top[pos] = j;
    }
    if (!n)
        return;
    for (U i = 0; i < n; i++)
        shown += metric()[top[i]];
    float gap = depth ? 1.f : F(2);
    if (all > n && total) { // Give the long tail its true share of the area.
        float part = (float)((double)(total - shown) / total);
        Box rest = b;
        if (wide(b) > tall(b))
            b.r = rest.l = floorf(b.r - wide(b) * part);
        else
            b.b = rest.t = floorf(b.b - tall(b) * part);
        if (wide(rest) >= 3 && tall(rest) >= 3 && tileCount < TILEMAX)
            tiles[tileCount++] = (Tile){folder, rest, REST, depth, all - n};
    }
    int w = (int)wide(b), h = (int)tall(b);
    if (w < 2 || h < 2)
        return;
    RECT box[FANOUT];
    lens_map(top, n, metric(), db.n, (U *)box, n * 4, w, h);
    for (U i = 0; i < n && tileCount < TILEMAX; i++) {
        Box t = {b.l + box[i].left, b.t + box[i].top, b.l + box[i].right - gap, b.t + box[i].bottom - gap};
        if (wide(t) < 2 || tall(t) < 2)
            continue;
        int folderHere = (db.par[top[i]] & DIR) != 0;
        int open = folderHere && depth < 7 && wide(t) > F(46) && tall(t) > F(42);
        tiles[tileCount++] = (Tile){top[i], t, open ? FRAME : LEAF, depth, 0};
        if (open) {
            float edge = F(3);
            layTiles(top[i], (Box){t.l + edge, t.t + F(20), t.r - edge + 1, t.b - edge + 1}, depth + 1);
        }
    }
}
// Is this tile part of what the search and the type chart point at?
static int tileLit(const Tile *t) {
    if (matched && !bit(matched, t->id))
        return 0;
    if (litFamily < 0 && litKind < 0)
        return 1;
    if (t->kind == REST || (db.par[t->id] & DIR))
        return litKind < 0 && t->kind == LEAF && db.kin && db.kin[t->id] == litFamily;
    char ext[17];
    if (litKind >= 0)
        return (U)litKind < kindCount && extKey(t->id, ext) && !strcmp(ext, kinds[litKind].ext);
    return db.kin && db.kin[t->id] == litFamily;
}
static int showsChange(void) { return change.ready && (marks || view == V_DIFF); }
static void drawTile(const Tile *t) {
    Box b = t->box;
    float w = wide(b), h = tall(b), r = min(F(5), min(w, h) / 5);
    int lit = tileLit(t);
    Ink hue = db.kin ? familyInk[db.kin[t->id]] : familyInk[OTHER];
    WCHAR name[1024], size[44];
    long long amount = 0;
    int state = showsChange() && t->kind != REST ? changeOf(t->id, &amount) : SAME;
    const Find *sug = NULL;
    if (showsClean() && t->kind != REST) {
        int k = findOf(t->id);
        sug = k >= 0 ? clean.find + k : NULL;
        state = SAME;
    }
    if (t->kind == FRAME) {
        Ink back = contrast ? ink.night : blend(ink.panel, 0xff3a2f6c, .35f + .12f * (t->depth % 3));
        if (state != SAME && !contrast)
            back = blend(back, changeInk(state), .16f);
        if (sug && !contrast)
            back = blend(back, cleanInk(sug), .22f);
        gfxRound(b, r, back);
        gfxOutline(b, r, 1, contrast ? ink.line : blend(back, 0xff8d7fd0, .30f));
        displayName(t->id, name, len(name));
        if (state != SAME && state != UNREAD)
            signedBytes(amount, size);
        else
            bytes(metric()[t->id], size);
        if (sug && sug->ticked && sug->id == t->id) { // What is ticked has a frame and a check of its own.
            gfxOutline(b, r, F(1.5f), contrast ? ink.text : ink.ember);
            glyph(b.r - F(11), b.t + F(11), L"\xe73e", type.iconSmall, contrast ? ink.text : ink.ember);
            b.r -= F(18);
        }
        float sw = w > F(150) ? gfxWidth(size, -1, type.fine) + F(10) : 0;
        Ink c = lit || litFamily >= 0 || litKind >= 0 ? ink.text : ink.dim;
        text((Box){b.l + F(7), b.t + F(1), b.r - F(4) - sw, b.t + F(20)}, name, type.fineStrong, c, TEXT_LEFT);
        if (sw)
            text((Box){b.r - sw - F(4), b.t + F(1), b.r - F(7), b.t + F(20)}, size, type.fine,
                 contrast ? c : state != SAME ? changeInk(state) : blend(c, back, .3f), TEXT_RIGHT);
        return;
    }
    if (t->kind == REST) {
        Ink c = blend(ink.panel, 0xff8b84a8, lit ? .22f : .08f);
        gfxRound(b, r, contrast ? ink.night : c);
        if (contrast)
            gfxOutline(b, r, 1, ink.line);
        if (w > F(70) && h > F(20)) {
            WCHAR s[80], n[40];
            swprintf(s, len(s), L"%ls smaller items", countText(t->count, n));
            text((Box){b.l + F(6), b.t, b.r - F(4), min(b.b, b.t + F(22))}, s, type.fine, ink.soft, TEXT_LEFT);
        }
        return;
    }
    if (showsClean())
        hue = sug ? cleanInk(sug) : cleanWays && bit(cleanWays, t->id) ? 0xff6d7f95 : 0xff5b5380; // Between the two: something inside.
    else if (showsChange()) { // Color says how it changed, strength says by how much of its size.
        double whole = (double)max(size64(amount), db.disk[t->id]);
        float strong = state == ADDED ? 1 : whole > 0 ? (float)min(1, .35 + size64(amount) / whole) : 0;
        hue = state == SAME || state == UNREAD ? 0xff5b5380 : blend(0xff5b5380, changeInk(state), strong);
    }
    // Lit from above, like everything else under this sky.
    int large = h > F(26); // Small tiles stay flat, or a wall of photos turns into noise.
    Ink top = blend(ink.night, hue, lit ? large ? .86f : .76f : .16f), bottom = blend(ink.night, hue, lit ? large ? .68f : .76f : .12f);
    int folder = (db.par[t->id] & DIR) != 0;
    if (contrast) {
        gfxRound(b, r, ink.night);
        gfxOutline(b, r, lit ? 1.f : 0.f, ink.line);
    } else {
        gfxRoundFade(b, r, top, bottom);
        if (h > F(12) && w > F(12) && lit)
            gfxFill((Box){b.l + r, b.t, b.r - r, b.t + 1}, blend(top, 0xffffffff, .35f));
    }
    if (sug && sug->ticked && sug->id == t->id && w > F(22) && h > F(22)) {
        gfxRound((Box){b.r - F(20), b.b - F(20), b.r - F(4), b.b - F(4)}, F(4), contrast ? ink.night : 0xff120c22);
        glyph(b.r - F(12), b.b - F(12), L"\xe73e", type.iconSmall, ink.ember);
    }
    if (w < F(50) || h < F(20))
        return;
    displayName(t->id, name, len(name));
    // Dark text on the bright end keeps at least 4.5 to 1 on every family color.
    Ink c = contrast ? ink.text : !lit ? ink.dim : hue == 0xff5b5380 ? ink.text : 0xff120c22;
    float line = F(19), y = b.t + F(1), pad = F(6);
    text((Box){b.l + pad, y, b.r - F(3), y + line}, name, folder ? type.fineStrong : type.fine, c, TEXT_LEFT);
    if (h > F(44) && w > F(58)) {
        if (state != SAME && state != UNREAD)
            signedBytes(amount, size);
        else
            bytes(metric()[t->id], size);
        text((Box){b.l + pad, y + line - F(3), b.r - F(3), y + 2 * line - F(3)}, size, type.fineStrong, c,
             TEXT_LEFT);
    }
}
static void buildMap(Box b) {
    int w = (int)wide(b), h = (int)tall(b), same = w == (int)wide(mapBox) && h == (int)tall(mapBox);
    if (!busy && (mapDirty || !same)) {
        if (!tiles)
            tiles = malloc(sizeof(Tile) * TILEMAX);
        tileCount = 0;
        if (tiles && db.spans && db.n && w > 8 && h > 8)
            layTiles(mapRoot, (Box){0, 0, (float)w, (float)h}, 0);
        mapDirty = 0;
        mapStale = 1;
    }
    mapBox = b;
    if (busy || !mapStale || w < 1 || h < 1)
        return;
    mapStale = 0;
    pictureFree(mapPicture);
    mapPicture = NULL;
    if (pictureBegin(w, h)) {
        gfxFill((Box){0, 0, (float)w, (float)h}, ink.panel);
        for (int i = 0; i < tileCount; i++)
            drawTile(tiles + i);
        mapPicture = pictureEnd();
    }
}
static Box mixBox(Box a, Box b, float t) {
    return (Box){a.l + (b.l - a.l) * t, a.t + (b.t - a.t) * t, a.r + (b.r - a.r) * t, a.b + (b.b - a.b) * t};
}
static void mapZoom(U folder) {
    if (!(db.par[folder] & DIR))
        folder = parentId(folder);
    if (busy || folder == mapRoot)
        return;
    U was = mapRoot;
    Tile *target = tileOf(folder);
    Box all = {0, 0, wide(mapBox), tall(mapBox)};
    pictureFree(oldPicture);
    oldPicture = NULL;
    zoom.start = 0;
    int animate = motion && mapPicture && tileCount && tall(mapBox) > 8;
    if (animate && target) {
        zoom.in = 1;
        zoom.from = all;
        zoom.to = target->box;
    } else
        zoom.in = 0;
    if (animate) {
        oldPicture = mapPicture;
        mapPicture = NULL;
        zoom.start = now();
    }
    mapRoot = folder;
    mapDirty = 1;
    buildMap(mapBox);
    if (animate && !target && (target = tileOf(was))) {
        zoom.in = -1;
        zoom.from = target->box;
        zoom.to = all;
    }
    hot = 0;
    redraw();
}
static void mapFollow(U id) {
    if (busy || !db.n || view == V_LIST)
        return;
    if (id == mapRoot || tileOf(id))
        return;
    // Too small to see or outside: show the folder that holds it.
    U home = id ? parentId(id) : 0;
    if (id && home == mapRoot)
        return;
    mapZoom(home);
}
static int tileAt(POINT p) {
    if (!within(mapBox, p))
        return -1;
    p.x -= (int)mapBox.l;
    p.y -= (int)mapBox.t;
    for (int i = tileCount; i--;)
        if (within(tiles[i].box, p))
            return i;
    return -1;
}
static Box onScreen(Box t) {
    return (Box){t.l + mapBox.l, t.t + mapBox.t, t.r + mapBox.l, t.b + mapBox.t};
}
// Where box t of a map lands when the camera shows only box c of that map.
static Box through(Box t, Box c) {
    float sx = wide(mapBox) / wide(c), sy = tall(mapBox) / tall(c);
    return (Box){mapBox.l + (t.l - c.l) * sx, mapBox.t + (t.t - c.t) * sy, mapBox.l + (t.r - c.l) * sx,
                 mapBox.t + (t.b - c.t) * sy};
}
static void drawMap(Box b) {
    buildMap(b);
    gfxPushClip(b);
    float t = zoom.start ? (float)((frameTime - zoom.start) / 300) : 1;
    if (t >= 1 || !motion) {
        zoom.start = 0;
        pictureFree(oldPicture);
        oldPicture = NULL;
        if (mapPicture)
            pictureDraw(mapPicture, b, NULL, 1);
    } else {
        moving = 1;
        float e = ease(t);
        Box camera = mixBox(zoom.from, zoom.to, e);
        if (zoom.in > 0) {
            pictureDraw(oldPicture, b, &camera, 1);
            pictureDraw(mapPicture, through(zoom.to, camera), NULL, e);
        } else if (zoom.in < 0) {
            pictureDraw(mapPicture, b, &camera, 1);
            pictureDraw(oldPicture, through(zoom.from, camera), NULL, 1 - e);
        } else {
            pictureDraw(oldPicture, b, NULL, 1);
            pictureDraw(mapPicture, b, NULL, e);
        }
    }
    int still = !zoom.start;
    Zone *z = zone(KEY(K_MAP, 0), b, L"Disk map", AS_GRAPHIC);
    z->tab = tileCount > 0;
    if (!tileCount && !busy) {
        text(b, L"This folder has nothing with a size to show", type.body, ink.soft, TEXT_CENTER);
        gfxPopClip();
        return;
    }
    if (still && !busy) {
        // Name the two top levels for screen readers. The pointer finds deeper tiles with tileAt().
        for (int i = 0, n = 0; i < tileCount && n < 150; i++)
            if (tiles[i].depth < 2) {
                zone(KEY(K_TILE, i), onScreen(tiles[i].box), NULL, AS_ITEM);
                n++;
            }
        if (KIND(hot) == K_TILE && (int)ARG(hot) < tileCount) {
            Box o = onScreen(tiles[ARG(hot)].box);
            if (!contrast && tiles[ARG(hot)].kind != FRAME)
                gfxRound(o, min(F(5), min(wide(o), tall(o)) / 5), fade(0xffffffff, .16f * glideAt(&hotGlide)));
            gfxOutline(o, F(5), F(1.5f), fade(ink.text, .85f));
        }
        Tile *here = focusId ? tileOf(focusId) : NULL;
        if (here) {
            Box o = grow4(onScreen(here->box), F(1), F(1));
            if (!contrast)
                gfxShadow(o, F(5), F(12), 0x70ffd49a);
            // The shadow only surrounds the tile, so its own picture stays clear.
            Box part = here->box;
            pictureDraw(mapPicture, onScreen(part), &part, 1);
            gfxOutline(o, F(5), F(2.5f), ink.sun);
        }
    }
    if (focused(KEY(K_MAP, 0)))
        ring(b, F(4));
    gfxPopClip();
}
// Arrow keys move to the nearest tile in that direction, among tiles at the same depth or closer.
static void mapStep(int vk) {
    Tile *from = tileOf(focusId);
    int best = -1;
    float close = 1e9f;
    float x = from ? (from->box.l + from->box.r) / 2 : 0, y = from ? (from->box.t + from->box.b) / 2 : 0;
    for (int i = 0; i < tileCount; i++) {
        Tile *t = tiles + i;
        if (t == from || t->kind == REST || (from && t->depth != from->depth))
            continue;
        float dx = (t->box.l + t->box.r) / 2 - x, dy = (t->box.t + t->box.b) / 2 - y;
        float along = vk == VK_LEFT ? -dx : vk == VK_RIGHT ? dx : vk == VK_UP ? -dy : dy;
        float off = fabsf(vk == VK_LEFT || vk == VK_RIGHT ? dy : dx);
        if (!from)
            along = 1, off = (float)i;
        if (along <= 1 || along + 2 * off >= close)
            continue;
        close = along + 2 * off;
        best = i;
    }
    if (best >= 0)
        jumpTo(tiles[best].id);
}
