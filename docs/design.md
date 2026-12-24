# Luma 0.6 interface plan

## What 0.5.1 gets wrong in use

I scanned a 44 GiB folder with 3,710 files and tried to answer four questions with the old
version: what is filling this disk, where are the big old files, which videos can go, and where
is that invoice.

1. The map answers the first question best, but it is a strip about 120 pixels high. It shows one level
   only, so Pictures is one 20 GiB block. It vanishes in search. At the smallest window it is unreadable.
2. Map colors follow rank order. The same red means Videos here and something else one level down.
3. Nothing shows age. "Old and big" cannot be asked at all.
4. The query syntax is powerful but invisible. The only hint is one example in the empty box.
5. Nine toolbar buttons have equal weight. "On disk" looks like an action but is a state.
6. Every refresh blanks the list and drops a multiple selection. Nothing says how much a selection adds up to.
7. The folder tree, map and chart do not point at each other.
8. White system scrollbars, a separate title bar strip, message boxes and plain menus break the look.
9. The picker, live scan, map and chart are drawn pixels with no keyboard focus and no screen reader text.
10. Scanning is a table of numbers. It does not feel like progress.

## Direction: one horizon

Luma's own picture is a sun behind dark ridges. In 0.5.1 it is a banner. In 0.6 it does a job:
**the light shows where you are.** The landscape fills the first screen. During a scan the sun rises with
the folders read. With results open it settles into a low band that is also the title bar. That is
the one bold element. Everything under it is quiet, dark and dense.

| Name | Value | Use |
| --- | --- | --- |
| Night | `#100D20` | window |
| Dusk | `#191532` | panels |
| Haze | `#241F44` | raised controls |
| Violet | `#B095FF` | interaction: focus, links, what is active |
| Ember | `#FF9E6D` | quantity: share bars, the main action, matches |
| Sun | `#FFD49A` | the current item, in the tree and on the map at the same time |

File families have fixed colors (video coral, image amber, audio pink, document sky, archive violet,
code teal, app indigo, data sage, other slate) in the map, chart, list and filters alike.
Red is kept for permanent deletion and nothing else.

Type: Sitka Display for the name, headlines and large figures; Segoe UI Variable for everything that is
read or clicked. Both ship with Windows. Sentence case throughout.

```
+--------------------------------------------------------------------------+
| * Luma   [C:\Studio v] (rescan)      ~~~ ridge, sun ~~~          _  []  x |
| [ Search names, kinds, sizes...               ] [Tree|Map|List] [On disk]|
+--------------------------------------------------------------------------+
| Largest  Oldest  Recent  |  Kind v  Size v  Age v         32 matches     |
| tree or list                  | Studio > Pictures > 2023      full map   |
|  v Studio          44.0 GiB   | +-----------------+----------+           |
|    > Pictures      20.1 GiB   | | nested map      |          |           |
|    > Videos         9.2 GiB   | +-----------------+----------+           |
|                               | ====== types ======  .jpg .mp4 .iso      |
| 3 selected, 4.1 GiB      Show in Explorer  Copy paths  Recycle   details |
+--------------------------------------------------------------------------+
```

## Decisions

- **Three views, one state.** Tree (tree and map), Map (map alone), List (flat results with the type
  chart). LumaTree.exe opens in Tree, LumaFile.exe in List. Selection, query and focus carry over.
- **Nested map.** Folders are frames, files are colored tiles. Zoom with a double-click, the wheel or the path
  above it. A filter dims what does not match instead of re-laying the map, so places stay put.
- **Filters write the query.** Chips and suggestions put real terms such as `kind:video` in the search
  box, so using them teaches the syntax. New terms: `kind:`, `older:`, `newer:`.
- **Modified dates** are indexed (4 bytes per item) for age filters, sorting and the Oldest view.
- **Ctrl+K** opens a command palette. The right-click menu, palette, dialogs and tooltips share one popup system.
- **Selection tray** in the footer: count, real total without counting nested items twice, and actions.
  A selection only ever holds rows that are visible in the results, so an action cannot touch hidden picks.
- **Deletion** keeps every 0.5.1 check. Recycle is in the tray and menu. Permanent delete is only in the last
  section of the right-click menu and on Shift+Delete, not in the tray or the palette. "No" holds the focus.
- **Motion** answers an action, lasts 140 to 320 ms, can be interrupted, and is off with Windows animations.

## Drawing

GDI has no anti-aliased shapes or gradients. Direct2D was built and measured first. Its GPU path put the
process at 94 MiB private and its software path at 40 to 68 MiB, against 4.5 MiB for all of 0.5.1.
So `gfx.cpp` uses DirectWrite for text and a small rasterizer for shapes, in one DIB: about 5 MiB plus the
frame buffer, and around 9 ms for a full window. It is the only C++ file. The rest stays C and Blood.

One registry (`ui.h`) records every control as it is drawn. Hit testing, keyboard focus and the
screen reader tree all read that registry, so a control cannot exist for the mouse only.
