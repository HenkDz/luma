# Luma for Windows x64 - 0.13.0

See what fills a disk, find files at once, see what changed, and clean up what can be made again and Git worktrees that are no longer needed. Luma is one portable program: no installer, no service. It uses the network for one thing only: to look for a new version of itself on GitHub, and only if you allow it or ask for it.

## Download
Get **Luma.exe** from the [latest release](https://github.com/HenkDz/luma/releases/latest), put it anywhere and start it. To remove it, delete it and the folder `%LOCALAPPDATA%\Luma`, which holds your answers and any saved scans.

From 0.9.0 on Luma can update itself, see [Updates](#updates). Version 0.8.0 and earlier cannot, so download the latest version by hand once and replace the old file.

- **Windows.** 64-bit Intel or AMD. Tested on Windows 11 and Windows Server 2025. It should also run on Windows 10 from version 1703 on, which has every function Luma needs, but nobody has tested that yet. Nothing else has to be installed.
- **Not code signed.** Windows SmartScreen may warn because it does not know the publisher. Choose More info, then Run anyway, if you trust the file. The checksum below shows that it is the file from the release page.
- **Check the file.** Run this in PowerShell and compare the result with `Luma.exe.sha256` on the release page:

```powershell
(Get-FileHash .\Luma.exe -Algorithm SHA256).Hash
```

![Luma 0.13.0 showing the Sample Library folder tree, map, visible version and Settings gear](docs/images/tree.png)

On the first launch choose a drive and press Scan drive, or choose Browse folder for a quicker look. Nothing is scanned until you ask, and nothing is saved until you agree. After that Luma opens your last saved scan at once and refreshes it in the background. A folder given on the command line is scanned at once.

## Six views
| View | Shows | Key |
| --- | --- | --- |
| Tree | Folder tree, map and file types side by side. Drag the divider between them. | Ctrl+1 |
| Map | The map across the whole window. | Ctrl+2 or F11 |
| List | Every result in one ranking, with its kind, date and folder, next to the type chart. | Ctrl+3 |
| Changes | What grew, shrank, appeared or went away since an earlier scan, largest first, next to the map. | Ctrl+4 |
| Cleanup | What may be worth removing, by category, with the reason and how to get it back. | Ctrl+5 |
| Worktrees | Linked Git worktrees, whether they can go, and what would be lost. | Ctrl+6 |

Selection and focus carry over between browsing views. The sun marks the current item in the tree and on the map at the same time.

**Map.** Folders are frames and files are tiles, sized by the space they use and colored by kind: video, images, audio, documents, archives, code, apps, data and other. Click to select, double-click or scroll to zoom, and use the path above the map to go back. Rest the pointer on a tile for its size, share, date and path. Items too small to draw share one gray "smaller items" tile with their true share of the area.

![Full-window map sizing fictional media, project files, archives and documents by space used](docs/images/map.png)

**Tree.** Click a chevron, double-click or press Enter to open a folder. Right opens or enters, Left closes or goes to the parent, Backspace goes up. Each level is sorted on its own. Share is relative to the parent folder. If you leave the scan alone, Luma opens up to two folders that each hold over 60% of their parent.

**Types.** Hover over a type to find it on the map. Click a type or a kind to filter by it. The chart covers the whole scan.

**Changes.** The headline says what happened to the selected item, or to the whole location when nothing else is selected, such as "Downloads is up 19.5 GiB since 17 Dec". The line below says when most of that came or went. Under the chart is every change Luma can tell, with the old and new size. A folder is listed as a whole when most of it changed, otherwise the items inside it are. The map colors what changed and dims the rest. The button at the top left picks the earlier scan; without a choice Luma compares with the newest one that is at least an hour old, or else the newest. The same marks can be switched on in the tree and the full map. Changes are always measured in space on disk. A scan that was stopped early is never compared or saved. Folders that only one of the two scans could read are left out and counted above the list.

**History.** The chart has one bar for each saved scan and one for now. The bars are evenly spaced, so look at the dates, not the distance. Choose a bar, or use Left and Right on the keyboard, to compare that scan with today. Select something in the list or on the map to see its own history; Show whole location goes back. When a change is small next to the total, the chart shows the differences instead. A striped bar means that a folder could not be read in one of the scans. "small" means that the item was too small for that summary or not there, "none" that it was empty or not there. When an earlier size is not known, Luma says so and does not count it as zero. A file with several names has its history at the name that carries the space. Luma follows a path, so a renamed or moved folder starts a new history. It never scans in the background: more scans make a better history. In a low window only a strip of bars is left.

![Changes view comparing two Sample Library scans and highlighting a newly added video](docs/images/changes.png)

## Cleanup
Cleanup looks through the finished scan for things that programs can make again or that were left behind. It lists them by category, largest first. When you open it, everything that **can be recreated** is already selected, and nothing that needs a closer look. Clean up... shows the full list first and removes nothing before you confirm. Clear takes the selection away, Select safe brings it back, and after your first change Luma leaves the selection to you. Each suggestion shows what it is, why it is listed, its size on disk, when it last changed, and one of two labels: **can be recreated**, with the way to do it such as `npm install`, or **needs a closer look**. When Luma is not sure, it says the second.

![Cleanup suggestions for fictional projects, with reasons, selected recreatable folders and colored map tiles](docs/images/cleanup.png)

| Category | Examples | What Luma looks for |
| --- | --- | --- |
| Dependency folders | `node_modules`, `.venv`, Composer `vendor`, `.terraform` | The project file beside it, or the marker file inside. Without a lock file, a Git checkout, or with documents inside: closer look |
| Build output | `target`, `build`, `obj`, `bin`, `.next`, `.gradle`, `__pycache__`, Unity `Library` | `Cargo.toml`, `pom.xml`, a Gradle, .NET or CMake file, and so on, plus built files inside |
| Package caches | npm, Cargo, pip, NuGet, Maven, Gradle | The known location in your profile, or the one a setting of the tool names |
| Downloaded AI models | Hugging Face, Ollama and others | The known location. One line per Hugging Face model |
| Browser caches | Chrome, Edge, Firefox and others | Only the cache folder inside a profile |
| App, shader and thumbnail caches | Caches of desktop apps, DirectX, NVIDIA, AMD, Explorer | The known location, or a signed `CACHEDIR.TAG` |
| Temporary files, crash reports, old installers | Items in Temp, crash dumps, installers directly in Downloads | Temp items without a change for a week, installers for 90 days |
| Managed by Windows | Previous Windows version, Windows Update files, component store | Shown only. A button opens the matching page of Windows Settings |

A name alone is never enough. Browser profiles, cookies, saved logins, documents, photos, source code, Git data, virtual machines and databases are not suggested, and neither are folders that hold them, except where a project's own packages or build output contain such files. Suggestions under 1 MiB are counted but not listed.

While Cleanup is open, and afterwards until you switch the marks off, the tree and the map show the suggestions too. The right-click menu adds an item to the selection, takes it out, or says why it is not suggested.

**Review and move.** Clean up... lists every full path and the space that is really freed; space shared with files that stay counts as 0. Cleanup only uses the Recycle Bin, so the space comes back when you empty it. Just before each move Luma checks again that the item is the same real file or folder, is no link and lies behind none, still fits its rule, and that every name, size and date in it is as it was in the scan. Whatever does not pass, is in use, or is too large for the Recycle Bin stays where it is. At the end each item says moved, skipped or failed, and why. Stop keeps the rest. A saved or unfinished scan can be browsed, but nothing can be moved until a complete scan confirms it.

The check compares sizes and dates to the minute, not file contents. A change that keeps the size and falls in the same minute as the old date is not noticed.

## Worktrees
Programs such as Orca, Codex, Claude and Cursor make a linked Git worktree for each task and often leave it behind. This view finds the worktrees of every repository on the scanned location, whichever tool made them, and shows which of them can go. It asks Git itself, so it also finds worktrees on another drive and entries whose folder is gone. It needs Git for Windows. Nothing is written to a repository while Luma looks.

![Worktrees view showing safe, modified and locked checkouts in the fictional Northstar Studio project](docs/images/worktrees.png)

| Group | Means |
| --- | --- |
| Safe | No changed or new files, every commit is on a remote, not locked, no merge or rebase in progress, not used in the last day, no program in it, and every check was made |
| Check first | Something would be lost, or a check failed or took too long. The reason names it, such as 3 files with uncommitted changes, or an ignored `.env` or database that may exist only here |
| In use | Locked, used within a day, or a program runs from it or has something in it open. The row says which |
| Folder gone | Git still lists it, but the folder no longer exists |
| Not connected | Its drive is missing, or its path belongs to another system such as WSL. Luma leaves these alone |

Each row has the size, the branch, the date of the last commit, and how much of the size is dependencies and build output. The main checkout of a repository is never offered.

**By state or by project.** The list is grouped by what may happen to a worktree. Choose By project to group it by repository instead: each project shows how many of its worktrees are safe, and its tick takes those only.

**Preview.** Select a worktree to see its changed, staged, new, deleted, renamed and conflicted files, the ignored files that matter, and the commits that are on no remote. Choose a file to see its differences, or a commit to see the files it touched. For `.env` and key files Luma shows only that they exist, their size and their date, never what is in them.

**Remove** uses `git worktree remove` and keeps the branch. Nothing is ticked when the view opens. Select... ticks all safe worktrees, all under Check first, or all that can be slimmed, and the headings of Safe and Check first have a tick of their own. Hold Shift to tick everything from the last row you chose to the one you click, or use Shift with the arrow keys. Ticking alone removes nothing. Just before each removal Luma checks that worktree again and skips it, with the reason, if anything changed. Removed worktrees do not go to the Recycle Bin.

**Force delete** is for worktrees with changes. It is a separate button and a separate question, which says for each worktree how many files are lost and which commits exist nowhere else. Commits on a branch stay with the branch. Commits of a detached worktree that no branch, tag or remote holds are lost, and the question says so. The button works only after you tick that you agree. A worktree that is locked or in use has a choice of its own. If anything changed since you looked, Luma stops and shows it again. It never closes a program.

**Slim** keeps the worktree and moves only its dependencies and build output to the Recycle Bin, by the rules of Cleanup. A folder that holds a file Git tracks stays. Tick several worktrees and press Slim below the list to do them in one go: one question lists every folder that goes and every ticked worktree that is left alone, with the reason. Worktrees in the In use group are left alone. Each folder is checked again right before it goes, and the report names what was skipped and why. **Tidy** drops entries whose folder is gone, after showing them.

**Folders that can be made again.** Some tools keep a cache in an ignored folder that Luma does not know, so its files count as something to check. Select such a file or folder in the preview and choose Can be made again. The rule then holds for that folder in every worktree of the same repository, also later ones: its files no longer need a check, Slim may move the folder, and Remove deletes it with the worktree. Passwords, keys, databases and documents in it still need a check, and Slim then leaves the whole folder. A folder reached through a link is never covered. Luma marks nothing by itself. Rules, above the list, shows all rules and removes the one you choose. They are kept in `folders.txt` with Luma's settings, not in the repository.

Repositories are treated as untrusted: Luma switches off their hooks, file monitors, filters, external diff programs and pagers, and does not change your Git settings. When a repository names a filter that Luma cannot switch off, Git does not look into that worktree and Luma does not remove it. Links inside a worktree are removed as links; what they point to stays.

Limits: Luma cannot see which files a program of another Windows account, or one with admin rights, has open. Because filters are off, a file that uses one, such as Git LFS, can appear as changed. Commits that only the reflog of a detached worktree knows are not counted. Worktrees on network paths, and worktrees that hold another worktree, cannot be removed here. Up to 80 worktrees can be force deleted at once. Lists stop at 200 commits, and differences at 2 MB or 20,000 lines.

## Search
Type in the search box to open a flat list across local fixed drives. The drive menu limits the list to one drive. Each result shows a file type icon, its name, folder, logical size and date changed. Click any column to sort and click again to reverse. Best match puts exact names first, then names that start with the search. Spaces, dashes, underscores and dots are ignored for that order. A long name keeps the match in view. Rest the pointer on it to read the full name. Clear the search to return to browsing. Use **Show in tree** from a result's menu to locate it in the tree.

The **Everything** picker filters by file type and works with an empty search box. The choice lasts until you close Luma. Use the clear button next to the picker to reset it. Size and Date filters write editable terms into the box.

![Search results for fictional invoices showing PDF, archive, spreadsheet and document icons beside the open file type picker](docs/images/search.png)

![Short animation of Luma updating its results as the word invoice is typed](docs/images/search-typing.gif)

- `invoice ext:pdf >1mb -draft`
- `"annual report" type:file`
- `kind:video >1gb`
- `older:1y >100mb type:file`
- `newer:7d`
- `path:photos ext:png;jpg;jpeg`
- `IMG_????.jpg`

| Term | Meaning |
| --- | --- |
| `word`, `"two words"`, `-word` | Name contains it, or does not |
| `kind:` | video, image, audio, document, archive, code, app, data, other |
| `ext:` or `*.ext` | Exact extensions. Use commas or semicolons for a list |
| `>` `<` or `size:>` | Size, with B, KB, MB, GB or TB (powers of 1024). Folder sizes include everything inside |
| `older:` `newer:` | Last change, with d, w, m or y |
| `file:` `folder:` | Files or folders only. Also accepts `type:file` and `type:dir` |
| `audio:` `zip:` `doc:` `exe:` `image:` `pic:` `video:` | File types you can combine with words and other filters |
| `type:shared` | Files with more than one name (hard links) |
| `path:` or a term with a backslash | Match the full path. Quote a path that contains spaces |
| `*` `?` | Wildcards match the whole name or path. `?` matches one Unicode character |

Search folds case using Windows Unicode rules. Enter opens the selected result, Ctrl+Enter shows it in Explorer, and Ctrl+C copies its path. The menu also lets you recycle an item after confirmation.

The first search builds a separate local cache in `%LOCALAPPDATA%\Luma\file-search-v2`. This cache holds names and metadata, and works independently of the option to save browsing scans. Later searches can use the cache while drives catch up. Close Luma before deleting the search cache. Luma rebuilds it the next time you search. Open the drive menu to check coverage. Fixed local NTFS, ReFS and exFAT drives use the same reader. Search skips protected folders, junctions, cloud placeholders and names Windows cannot convert to Unicode. Removable and network drives are excluded. Press F5 in search to recheck the current scope if permissions changed or a file is missing. Restart Luma after attaching a new drive.

## Keyboard
Ctrl+K opens the command palette. It runs every view, filter and tool by name, except permanent delete.

| Key | Action |
| --- | --- |
| Ctrl+F, Ctrl+L | Search, choose a location |
| Ctrl+, | Open Settings |
| Up, Down, Enter in search | Select or open a result |
| Tab, Shift+Tab, arrows | Reach and use every control, including the map |
| Shift or Ctrl with arrows or clicks, Ctrl+A | Select several items |
| Ctrl+E, Ctrl+C, Alt+Enter | Show in Explorer, copy paths, properties |
| Shift with arrows, Space or clicks in Worktrees | Tick every worktree from the last one to this one |
| Menu key or Shift+F10 | Actions for the selection |
| F5 | Refresh. The current results stay usable meanwhile |
| Esc | Close a menu, clear the search, or stop a scan. A first scan keeps what was read, a refresh keeps the earlier results |
| Space, Enter, Left, Right in Cleanup | Tick an item or a category, show it in the tree or open Windows Settings, fold a category |
| Delete, Shift+Delete | Recycle, delete permanently. Both ask first. Neither works in Cleanup, which has its own review. In Worktrees, Delete opens the question for Remove |

## Reading a scan
The sun rises with the share of discovered folders that have been read. The bar can move back as new folders appear and does not predict the time left. Up to six workers read folders at once. The live tree ranks each level as totals change. Click On disk to reverse it. Queued means work is waiting inside that branch, Reading means it is active, Done means everything below it is finished, and Partial marks read errors. Afterwards the button at the bottom right shows whether the scan is complete, and explains skipped links, unreadable places or an early stop.

## On disk and logical size
**On disk** is the space Windows has allocated, and is used by default. A file can have several names, called hard links, that share one copy. Luma counts that space once per scan, at the name whose path comes first in alphabetical order. The other names show "shared" and count as 0 B, so every folder, share, type and map tile adds up to the total. A folder that only holds later names can therefore show 0 B. All names stay visible and searchable, a link sign marks them, and the footer says how many names share the space and whether some are outside the scan. "Go to its next name" in the right-click menu walks through them.

**Logical size** is the length of the file as programs see it. Every name counts with its full length, so shared files count once per name, and holes in sparse files count too. It answers "how much would I copy", not "how much space is used".

The Size on disk button changes the measure for sorting, size filters, shares and the map. The details show both. Removing one of several names frees nothing. Luma says so before you confirm, and moves the space to the next name. Space you recover may still differ because of resident data, file system metadata, compression and shared blocks. Values use binary units.

## Updates
Select the version beside **Luma** to open Updates in Settings. **Check for updates** shows the result there. The start screen and Ctrl+K also offer the check. Luma can check by itself at most once a day after a start. It asks before the first time, once, and separately from the question about saved scans. Until you say yes, it does not check by itself.

![Example update offer showing download size, sample release notes and Update now, Later and Skip choices](docs/images/update.png)

When there is a newer version, a button at the top says so. It opens the size and the release notes with three choices: Update now, Later, and Skip this version. Nothing is downloaded or installed without your click. Update now downloads the file, checks it, starts the new version in the same place and view, and then closes the old window. If a scan, a save, a deletion or a cleanup is running, or another Luma window is open, it says what it waits for. Settings and saved scans stay.

| | |
| --- | --- |
| Who is contacted | Only GitHub: `api.github.com` for the latest release, and, after Update now, `github.com` and GitHub's download servers under `githubusercontent.com`. Always over HTTPS, with the certificate check and proxy settings of Windows |
| What GitHub learns | Your IP address, as with any download, and that a program called "Luma" asks. Not your version, no identifier, nothing about your files or your PC |
| If you say no | Luma contacts nobody, unless you press Check for updates. Closing the question counts as no |
| Change it later | Open Settings and choose Updates. The answer is in `update.txt` in `%LOCALAPPDATA%\Luma`. If it cannot be read or saved, the daily check is off |

**What is checked.** The SHA-256 of the download must match both the checksum file of the release and the value GitHub itself gives for the file. The file must be a 64-bit Windows program that calls itself Luma and has the promised version. Drafts, test releases, and equal or older versions are never offered. This proves that you have the file from the GitHub release. It does not prove who built it: somebody who could change the release could change both checksums too. Luma is not code signed yet.

**If something goes wrong.** The old Luma.exe stays untouched until the new version has opened its window. Then the new file takes its place in a single step. If the new version does not start, it is removed and the old one goes on. After a crash or a power cut there is a working Luma.exe, and the next start removes the leftover. During an update a file called `Luma-update-` and 16 characters lies beside Luma.exe.

**If the folder is protected,** such as Program Files, Luma does not ask for admin rights. It says so and offers the download page. A renamed Luma.exe keeps its name.

## Saved scans and privacy
Luma asks before saving browsing scans. You can answer later or change your answer under **Saved scans** on the start screen or in the command palette. Turning saving off keeps existing scans and stops new browsing saves. Your answer is kept in a small settings file. [File Search](#search) uses its own cache.

| | |
| --- | --- |
| What | Names, sizes, dates and folder structure of each complete scan, the location and its volume, and smaller summaries of earlier scans. Never file contents, searches or selections |
| Where | `%LOCALAPPDATA%\Luma\Scans`. The folder is open to your Windows account, administrators and Windows itself. The files are packed, not encrypted. Luma never sends any of it anywhere |
| How much | Full scans of the 8 newest locations, up to 1 GiB together. Up to 12 summaries per location with its 20,000 largest items each, up to 64 MiB together. The oldest full scans are deleted first. Summaries are thinned out with age, so a few of them reach back months. A scan of 1 million items takes about 9 MB, its summary up to a few hundred KB |
| How to remove it | Choose **Delete saved scans** under **Saved scans**, or close Luma and delete the `Scans` folder |

A saved scan shows its age and "Refreshing" until the new scan is ready. Then the results change in one step, and your selection, open folders, zoom, scroll position and search stay. Until then treat the list as possibly out of date. Deleting checks the real item first and refuses if it is no longer the one listed.

For NTFS, Luma saves the change journal position from before the scan started and the file references it needs to read later changes. On refresh it re-lists the affected folders, retries folders it could not read before and adds the results back into the tree. The journal read works without administrator rights. An older save needs one full scan to record its position. If the journal is unavailable, has been replaced or has lost older records, or too much has changed, Luma scans everything and shows the reason in the footer. **Scan everything again** in Ctrl+K forces a full scan.

Luma checks for journal activity again after reading changed folders. It keeps the position from before it started reading, so the next refresh picks up newer changes anywhere in the tree. If a folder disappears before it can be read or appears under two parents during a move, Luma retries and runs a full scan if it still cannot build a consistent tree. Windows may record repeated writes to an open file only when it closes. Luma does not follow the browsing scan live.

Luma recognises a location by its volume, so a saved scan is found again under a new drive letter, and a different drive with the old letter is not mistaken for it. If the last location is not connected, Luma says so and waits. Files are written next to their place and swapped in, so a crash or a second Luma window cannot leave half a file. A damaged, cut off, older or altered file is refused, and Luma scans as usual. The checksums find damage; they do not prove who wrote a file, so its structure is checked in full as well and its totals are added up again.

## Working with files
Double-clicking a file shows it in Explorer. Luma never runs a file. The right-click menu has Open folder, Select in Explorer, Copy path, Properties, PowerShell, Command Prompt, Scan only this folder and the native Explorer menu. Commands on the native menu follow the rules of Windows and installed programs. Press F5 after changes made elsewhere.

When several items are selected, the footer shows how many and their real total, without counting an item twice when its folder is selected too. A selection only holds rows that are still shown, so an action never touches hidden picks.

**Deleting.** Move to Recycle Bin is in the footer, the menu and on Delete. Delete permanently is only in the last, red section of the menu and on Shift+Delete. Each asks once for the whole selection, lists what it will touch, and has No selected. The scan root is protected. Links and unsupported paths are refused, and recycling needs a local fixed drive. Deleting a folder includes everything in it now, even items that are filtered out, were skipped by the scan or are newer than it. Recycle what is inside keeps the folder and recycles its direct children. Windows does the work and may ask again. It can finish a batch only in part; Luma then refreshes.

## Display and accessibility

The gear at the top of the window opens Settings from any view. Settings brings together Updates, Saved scans, the size measure, Search list drive status and storage, and Worktrees rules.

![Settings showing installed Luma 0.13.0, the latest example update check, the daily switch and release links](docs/images/settings.png)
The window follows the scaling of each monitor and works from 820 x 535 logical pixels. Animations are short, never block input, and are off when Windows animations are off. Windows high contrast colors are used when that mode is on. Every control has a name, role and state for screen readers through one accessibility tree, and visible focus on the keyboard.

Luma opens on the tree. `Luma.exe --list` starts in the flat list instead, and `Luma.exe C:\Some\folder` scans that folder at once; both can be combined. When a Luma window is already open, starting Luma again brings it to the front, and with `--list` it changes to the list. For checks without changing Windows settings, `--scale 200` sets a scale in percent, `--contrast` uses the high contrast drawing with the current system colors, and `--still` turns motion off.

## Scope and limits
- Uses standard Windows directory APIs. No admin rights, raw disk access, background service, telemetry or live monitoring. The only network use is the [update check](#updates). Large, remote and cold drives can take much longer than the benchmark. Stop waits for an outstanding Windows call.
- Allocation comes from Windows directory metadata. For sparse and compressed files the scanner also asks for the compressed size. If that fails it keeps the metadata value and counts an error. File contents are not read, with one exception: Cleanup reads the first 43 bytes of a file called `CACHEDIR.TAG`, because only its signature makes it one. Worktrees reads the files you preview, and Git reads what it needs to compare.
- Hard links are found with file identities from the folder listing, so no file is opened for it. On NTFS this costs no measurable time. File systems that give no identity count each name on its own. Cloud placeholders, junctions and other reparse points are skipped.
- The index holds up to 64 million entries and just under 4 GiB of names. It uses about 37 bytes per item plus the name, with 8 more bytes for a file reference when NTFS journal refresh is available. The live tree adds 40 bytes per folder during a full scan. A refresh keeps the old index until the new one is complete, so it briefly needs about twice the memory. The window adds roughly one copy of its own pixels, about 5 MiB at 1440 x 900 and more on larger or high-DPI windows.
- The program is not code signed. It loads DLLs from System32 only and needs none that Windows does not have. Luma is independent of WizFile and WizTree.

## Implementation
Blood 0.0.22 implements the folder traversal, aggregation, scan filters, ranking and map layout (`main.blood`), hard link groups (`links.blood`), the checks on saved files (`saved.blood`), comparisons (`change.blood`), the cleanup rules (`clean.blood`) and the rules for worktrees (`worktrees.blood`). C owns the window, Win32 enumeration, memory and shell actions. The search cache uses packed snapshots and small change logs. The SQLite library that comes with Windows reads the older 0.12 search cache during migration. `win.c` includes one header per part and lists them at the top. `gfx.cpp` draws text with DirectWrite and shapes with a small rasterizer. There is no web runtime. The design notes are in [docs/design.md](docs/design.md).

## Building and checking
Use PowerShell 7, Blood 0.0.22 Windows x64, Clang 21, Visual Studio C++ tools with the Windows SDK, and Python 3, with blood, clang, clang++, lld-link and python on PATH.

- `./build.ps1` checks, tests and builds `Luma.exe`, and `LumaBench.exe`, the same code as a console program for tests and benchmarks. Only LumaBench.exe also holds the switches that send the updater to a test server. `inspect_exe.py` then checks the version details, the DLLs it needs, that no path or name of the building PC is inside, and that Luma.exe holds no test switch and no other web address.
- `./package.ps1` puts the release files into `dist`: the program, its SHA-256, the licences and the release notes.
- `./verify.ps1` creates 10,000 files in a new temporary folder and leaves them there. The worktrees it makes for its tests are removed again. It runs the benchmark, the window self-test, the million-entry test, and the tests for hard links, saved scans, comparisons, cleanup and worktrees. Those cut, change and forge thousands of save files. The self-test drives the real window: search, selection, map, dialogs, 162 combinations of view, size and scale without overlapping controls, and a name for every control.
- `./test.ps1` checks live ranking, and real recycling, permanent deletion and link refusal on files it creates.
- `python update_test.py` tests the updater with made-up releases from a server on this PC: wrong, cut and oversized answers, every check, a stop at each step of the replacement, and complete updates. It also confirms that Luma.exe ignores the test switches, and that a No means no connection. It needs OpenSSL, which Git for Windows brings. Add names of cases to run only those.
- `LumaBench.exe --bench 1000000` runs the synthetic benchmark. Give a folder instead of the number for a real scan. Query times are medians of 11 warm runs without sorting or drawing.
- `--data <folder>` stores saved scans and settings in another folder, for trying things out. `--check <empty folder>` and `--renew <empty folder>` run two of the test groups on their own. `--history <empty folder>` does the same for the chart of saved scans. `--clean <empty folder>` and `--sweep <empty folder>` do the same for Cleanup, the second in a real window. They move small files they made to the Recycle Bin, and need a folder outside AppData, where Cleanup suggests no projects. `--suggest <folder>` only reads, and prints what Cleanup would suggest. `--trees <empty folder> <1, 2 or 3>` and `--grove <empty folder>` test Worktrees on repositories they make there, the second in a real window. The folder must not lie inside a Git repository. `--worktrees <folder>` only reads, and prints the worktrees it finds with their group and reason.

The same steps run on GitHub for every pull request (`.github/workflows/windows.yml`), which also starts Luma on a Windows without developer tools. To release, set the version in `package.blood` and the first line of this file, add `docs/releases/v<version>.md`, merge, and push the tag `v<version>`. `.github/workflows/release.yml` then builds and tests again, stops if the tag and the version differ, lets the updater install the finished package, and uploads a draft. It publishes the draft only when GitHub lists every file under its right name and checksum, because installed copies of Luma look for exactly those.

### Measurements
One PC, warm cache, 0.6.0 against 0.7.0.

| | 0.6.0 | 0.7.0 |
| --- | --- | --- |
| Search 1 million items: `invoice`, `ext:pdf`, `document` | 9.4, 3.8, 7.9 ms | 8.4, 3.7, 8.0 ms |
| Window with 1 million items, private memory | 68.8 MiB | 69.1 MiB |
| Scan of a Windows folder, about 314,000 items | 1.1 s, 58.0 GiB | 1.1 s, 46.1 GiB |
| Scan of a system drive, 8.9 million items | 17.4 s | 17.4 s |
| Save, open, compare 1 million items | - | 78, 51, 19 ms |
| Reopen the 8.9 million item drive | 17.4 s | 1.2 s, then a refresh |

Cleanup against 0.7.0 on the same PC. It works on the finished index and adds nothing to the scan.

| | 0.7.0 | With Cleanup |
| --- | --- | --- |
| Scan of a Windows folder, about 314,000 items, median of 3 | 1.7 s | 1.7 s |
| Window with 1 million items, private memory | 69.1 MiB | 69.2 MiB, 69.8 MiB once Cleanup was opened |
| The same, peak working set | 80.0 to 80.8 MiB | 80.1 MiB, 82.4 MiB once Cleanup was opened |
| Find suggestions in 1 million items (made-up, no matches), draw the view | - | 8 to 36 ms, 3 to 10 ms, depending on what else the PC does |
| Find suggestions on real drives of 10 and 12 million items | - | 0.17, 0.19 s |

0.8.0 against 0.9.0 on the same PC.

| | 0.8.0 | 0.9.0 |
| --- | --- | --- |
| Size of Luma.exe | 1,103,872 bytes | 1,153,024 bytes |
| Scan of a program folder, 329,000 items, median of 7 | 0.42 s | 0.43 s |
| Start until the window takes input, median of 18 | 30 ms | 31 ms |
| Memory after the start, private | 16.2 MiB | 16.4 MiB |
| Window with 1 million items, private memory | 69.2 MiB | 69.4 MiB |

## Licence
MIT, see [LICENSE](LICENSE). Notices for the work of others are in [THIRD_PARTY.md](THIRD_PARTY.md) and come with every release as `LICENSES.txt`.
