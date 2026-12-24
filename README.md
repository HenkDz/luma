# Luma for Windows x64 - 0.5.1

Portable local file search and disk usage tools. Start either EXE without an installer. Both can run alone. On a normal first launch, choose a drive and press Scan drive, or choose Browse folder to start a narrower scan. Arrow keys and Enter also work. No folder scan starts automatically. Use Drives to return to the picker. An explicit folder supplied on the command line starts a scan immediately. The two launchers share the in-memory index when switching modes in an existing session.

## Reading a scan
The path identifies one active location. Up to six workers enumerate folders concurrently. The live tree starts largest first by allocated space. Click ON DISK to reverse the direction. Each expanded level is ranked separately as the totals change. Expand a folder by clicking its row and scroll with the wheel. Queued means there is work waiting anywhere inside that branch. Scanning indicates at least one active reader in that branch. Done means the folder and all discovered descendants finished. Partial flags read errors. Links and other reparse points are skipped separately. Stop or Escape keeps partial results.

The bar is the ratio of directory listings read to directories discovered so far. It can move backwards as new folders appear. It does not predict time remaining. The completed count waits for all descendants, so it can be lower than the number of folders read.

## On disk vs logical size
The disk map uses Windows allocation by default. Logical size measures file length, which can include holes in sparse files. Click the On disk / Logical button to change the metric used for sorting, size filters, percentages and the map. The disk table shows both. Counts may differ from recoverable space due to hard links, resident data, filesystem metadata, compression, shared blocks and excluded files. Values use binary units.

## File search
Search all descendants of the indexed root. Combine terms with spaces. Click the Name or Size column to sort and click it again to reverse. Double-click a folder to inspect it in Folder tree. Double-click a file to reveal it in Explorer. Double-clicking never executes a file.

- invoice ext:pdf >1mb -draft
- "annual report" type:file
- path:photos ext:png,jpg,jpeg
- type:dir >2gb
- IMG_????.jpg

Terms use substring matching. Quotation marks group spaces. A leading minus excludes a substring. path: matches a single ancestor name. Wildcards match the entire filename (* any bytes, ? one UTF-8 byte). Use lowercase operator names. ASCII matching ignores case. Other characters retain case. Sizes use powers of 1024. Use > or < and a number with B, KB, MB, GB or TB. For files only, add type:file. Folder sizes include descendants.

## Folder tree
If you leave the scan tree alone, Luma opens up to two folders that each account for over 60% of their parent. Click a chevron or double-click a folder to expand or collapse it in place. Left collapses or selects the parent. Right opens or selects the first child. Up and Backspace select the parent. Each level sorts independently. Share is relative to the full parent size. Filtering shows matches with their ancestors. Clear restores your expanded branches.

Selecting a folder maps its largest 96 nonempty children. Selecting a file maps its parent. Click a tile to locate the item in the tree. The completed tree uses eight bytes per contiguous sibling batch plus one expansion bit per entry. Filtering uses two extra bits per entry. The native tree adapter is in tree.h.

Ctrl+L focuses the location. Ctrl+F searches. Down moves from search to results. Ctrl+C in the table copies all selected paths, one per line. F5 rescans. Stop or Esc during a scan keeps a partial snapshot. The footer reports skipped links, errors and partial scans.

## Storage by type
The right panel shows the whole scan when the client area is at least 1090 logical pixels wide and over 550 high. Scroll the list to see additional extensions. Hover over a ring segment or extension to see its size. Click either to replace the current query. Hover over treemap tiles to see the full path in the footer. The ring chart shows the eight largest extensions, with remaining space in gray. The index tracks common extensions up to 16 ASCII letters, digits, underscores or hyphens with a bounded 8192-slot table. Unsupported or untracked extensions still count toward the scan total.

Largest files switches to a flat ranking across the scan. Folders and > 1 GiB replace the current filter. File Search displays locations relative to the scan root. Select a single result and use Tree to reveal its ancestors.

## Windows tools
Use Ctrl+E to select in Explorer or Ctrl+C to copy paths. For a single item the menu includes Properties (Alt+Enter), Open folder, PowerShell, Command Prompt and the native Explorer menu. Terminals start in the selected directory or a file's parent. Commands on the native menu follow Windows and installed applications' own confirmation rules. Press F5 after external changes.

Scan this folder as root replaces the current scan. Recycle indexed contents keeps the chosen folder and submits its indexed direct children, including filtered results. Windows moves entire selected subfolders, including data inside them that the index may have skipped. The scan root is protected in Luma's own delete commands.

## Batch actions
In either completed view use Ctrl+click or Shift+click to select rows. Right-click to select in Explorer (grouped by parent), move to the Recycle Bin (Delete), or permanently delete (Shift+Delete). The scan root cannot be deleted. Expand branches before making the selection. Refreshing the rows resets multi-selection.

One confirmation covers the batch. Deleting a folder includes all of its current contents, even items hidden by filters, skipped during scanning or created since the scan. Selected descendants of selected folders are submitted only once. Windows handles the operation and may issue separate warnings if recycling is impossible. Recycling is restricted to local fixed drives. Unsupported paths and links in the selected path are rejected. Successful operations update the index in memory. Recycled items are removed from their original locations in the view. Rescan with F5 for external changes. Incomplete operations trigger a rescan. Windows can partially complete a batch.

## Scope and limits
- Uses standard Windows directory metadata APIs. No admin rights, raw MFT access, background service, telemetry, stored index or automatic live monitoring. File changes require a rescan. Large, remote and cold drives can take substantially longer than the benchmark. Stop waits for an outstanding OS directory call.
- File allocation comes from Windows directory metadata. For sparse and compressed files the scanner also requests the compressed size from Windows. If that fails, it retains the allocation field and counts the error. File contents are not indexed.
- Each hard link counts as an entry. Cloud placeholders, junctions and other reparse points are skipped. Inaccessible locations and unsupported directory information calls count as errors.
- The index cap is 64 million entries and just under 4 GiB of name data. The running index uses approximately 32 bytes per item plus the UTF-8 filename. The live tree uses an additional 40 bytes per directory during scanning, then releases that storage. Virtual address reservations are larger than committed memory.
- Local unsigned Windows x64 builds. Close the older version before switching. These utilities are independent of WizFile and WizTree.

## Implementation and validation
Blood 0.0.22 implements the directory traversal loop, recursive aggregation, search expressions, matching, size ranking and treemap layout. A C adapter owns the native Windows controls, Win32 enumeration, virtual-memory buffers, background worker, name sort and shell actions. No web runtime. The same engine powers both views. Windows enumeration and live progress are implemented in scan.h and surface.h.

See results for the measured run. Synthetic build_ms includes generated names and rollups, not disk I/O. Query medians are 11 warm runs without typing debounce or rendering. The hidden native-window test uses both modes in one process. Scan tests use 100 folders and 10,000 generated files on disk, including Unicode paths. No whole-drive or head-to-head Wiz utility comparison was performed.

## Building from source
In the source folder use PowerShell 7, Blood 0.0.22 Windows x64, Clang 21, Visual Studio C++ tools with the Windows SDK, and Python 3. Put blood, clang, lld-link, editbin and python on PATH. Run ./build.ps1, then ./verify.ps1. The verification script creates 10,000 files in a unique temporary folder, prints the path and leaves that fixture for inspection. LumaBench.exe --bench 1000000 runs the synthetic benchmark. For a real scan supply an absolute folder path instead of the number.

