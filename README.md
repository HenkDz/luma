# Luma for Windows x64 - 0.6.0

Portable local file search and disk usage. Start either EXE; there is no installer. LumaTree.exe opens on the folder tree and map, LumaFile.exe on the flat file list. Both contain everything, and starting one while the other is open switches the view of the open window.

On a normal first launch choose a drive and press Scan drive, or choose Browse folder for a quicker look. Nothing is scanned until you ask. A folder given on the command line is scanned at once.

![Folder tree and map](docs/images/after-tree.png)

## Three views
| View | Shows | Key |
| --- | --- | --- |
| Tree | Folder tree, map and file types side by side. Drag the divider between them. | Ctrl+1 |
| Map | The map across the whole window. | Ctrl+2 or F11 |
| List | Every result in one ranking, with its kind, date and folder, next to the type chart. | Ctrl+3 |

Selection, search and focus carry over between views. The sun marks the current item in the tree and on the map at the same time.

**Map.** Folders are frames and files are tiles, sized by the space they use and colored by kind: video, images, audio, documents, archives, code, apps, data and other. Click to select, double-click or scroll to zoom, and use the path above the map to go back. Rest the pointer on a tile for its size, share, date and path. Items too small to draw share one gray "smaller items" tile with their true share of the area. A search dims what does not match and leaves everything in its place.

**Tree.** Click a chevron, double-click or press Enter to open a folder. Right opens or enters, Left closes or goes to the parent, Backspace goes up. Each level is sorted on its own. Share is relative to the parent folder. If you leave the scan alone, Luma opens up to two folders that each hold over 60% of their parent.

**Types.** Hover over a type to find it on the map. Click a type or a kind to filter by it. The chart covers the whole scan.

## Search
Type a name, or use the Kind, Size and Changed filters. They write real search terms into the box, so you can combine and edit them. Suggestions appear while you type. Recent searches are kept in memory until you close Luma and are never saved. Matching text is highlighted.

- `invoice ext:pdf >1mb -draft`
- `"annual report" type:file`
- `kind:video >1gb`
- `older:1y >100mb type:file`
- `newer:7d`
- `path:photos ext:png,jpg,jpeg`
- `IMG_????.jpg`

| Term | Meaning |
| --- | --- |
| `word`, `"two words"`, `-word` | Name contains it, or does not |
| `kind:` | video, image, audio, document, archive, code, app, data, other |
| `ext:` or `*.ext` | Exact extensions, separated by commas |
| `>` `<` or `size:>` | Size, with B, KB, MB, GB or TB (powers of 1024). Folder sizes include everything inside |
| `older:` `newer:` | Last change, with d, w, m or y |
| `type:file` `type:dir` | Files or folders only |
| `path:` | Inside a folder with this name |
| `*` `?` | Wildcards match the whole name (`?` is one UTF-8 byte) |

Use lowercase operator names. ASCII matching ignores case. Other characters keep their case. Quick views (Largest files, Old and large, Oldest files, This week, and more in the palette) set the search, sorting and view together. Click a column to sort and click again to reverse.

## Keyboard
Ctrl+K opens the command palette. It runs every view, filter and tool by name, except permanent delete.

| Key | Action |
| --- | --- |
| Ctrl+F, Ctrl+L | Search, choose a location |
| Down or Enter in search | Move to the results |
| Tab, Shift+Tab, arrows | Reach and use every control, including the map |
| Shift or Ctrl with arrows or clicks, Ctrl+A | Select several items |
| Ctrl+E, Ctrl+C, Alt+Enter | Show in Explorer, copy paths, properties |
| Menu key or Shift+F10 | Actions for the selection |
| F5 | Scan again |
| Esc | Close a menu, clear the search, or stop a scan and keep what was read |
| Delete, Shift+Delete | Recycle, delete permanently. Both ask first |

## Reading a scan
The sun rises with the share of discovered folders that have been read. The bar can move back as new folders appear and does not predict the time left. Up to six workers read folders at once. The live tree ranks each level as totals change. Click On disk to reverse it. Queued means work is waiting inside that branch, Reading means it is active, Done means everything below it is finished, and Partial marks read errors. Afterwards the button at the bottom right shows whether the scan is complete, and explains skipped links, unreadable places or an early stop.

## On disk and logical size
Sizes use Windows allocation by default. Logical size is the file length, which can include holes in sparse files. The Size on disk button changes the measure for sorting, size filters, shares and the map. The details show both. Space you can recover may differ because of hard links, resident data, file system metadata, compression and shared blocks. Values use binary units.

## Working with files
Double-clicking a file shows it in Explorer. Luma never runs a file. The right-click menu has Open folder, Select in Explorer, Copy path, Properties, PowerShell, Command Prompt, Scan only this folder and the native Explorer menu. Commands on the native menu follow the rules of Windows and installed programs. Press F5 after changes made elsewhere.

When several items are selected, the footer shows how many and their real total, without counting an item twice when its folder is selected too. A selection only holds rows that are still shown, so an action never touches hidden picks.

**Deleting.** Move to Recycle Bin is in the footer, the menu and on Delete. Delete permanently is only in the last, red section of the menu and on Shift+Delete. Each asks once for the whole selection, lists what it will touch, and has No selected. The scan root is protected. Links and unsupported paths are refused, and recycling needs a local fixed drive. Deleting a folder includes everything in it now, even items that are filtered out, were skipped by the scan or are newer than it. Recycle what is inside keeps the folder and recycles its direct children. Windows does the work and may ask again. It can finish a batch only in part; Luma then rescans.

## Display and accessibility
The window follows the scaling of each monitor and works from 820 x 535 logical pixels. Animations are short, never block input, and are off when Windows animations are off. Windows high contrast colors are used when that mode is on. Every control has a name, role and state for screen readers through one accessibility tree, and visible focus on the keyboard.

`--tree` opens on the tree. For checks without changing Windows settings, `--scale 200` sets a scale in percent, `--contrast` uses the high contrast drawing with the current system colors, and `--still` turns motion off.

## Scope and limits
- Uses standard Windows directory APIs. No admin rights, raw disk access, background service, telemetry, stored index or live monitoring. Large, remote and cold drives can take much longer than the benchmark. Stop waits for an outstanding Windows call.
- Allocation comes from Windows directory metadata. For sparse and compressed files the scanner also asks for the compressed size. If that fails it keeps the metadata value and counts an error. File contents are never read.
- Each hard link counts as an entry. Cloud placeholders, junctions and other reparse points are skipped.
- The index holds up to 64 million entries and just under 4 GiB of names. It uses about 37 bytes per item plus the name: 5 bytes more than 0.5.1, for the date and kind. The live tree adds 40 bytes per folder during a scan. The window adds roughly one copy of its own pixels, about 5 MiB at 1440 x 900 and more on larger or high-DPI windows.
- Local unsigned Windows x64 builds. DLLs are loaded from System32 only. The utilities are independent of WizFile and WizTree.

## Implementation
Blood 0.0.22 implements the folder traversal, aggregation, search terms, matching, ranking and map layout (`main.blood`). C owns the window, Win32 enumeration, memory and shell actions. `win.c` includes one header per part and lists them at the top. `gfx.cpp` draws text with DirectWrite and shapes with a small rasterizer. There is no web runtime. The design notes are in [docs/design.md](docs/design.md).

## Building and checking
Use PowerShell 7, Blood 0.0.22 Windows x64, Clang 21, Visual Studio C++ tools with the Windows SDK, and Python 3, with blood, clang, clang++, lld-link and python on PATH.

- `./build.ps1` checks, tests and builds the three EXE files.
- `./verify.ps1` creates 10,000 files in a new temporary folder and leaves them there. It runs the benchmark, the window self-test and the million-entry test. The self-test drives the real window: search, selection, map, dialogs, 81 combinations of view, size and scale without overlapping controls, and a name for every control.
- `./test.ps1` checks live ranking, and real recycling, permanent deletion and link refusal on files it creates.
- `LumaBench.exe --bench 1000000` runs the synthetic benchmark. Give a folder instead of the number for a real scan. Query times are medians of 11 warm runs without sorting or drawing.
