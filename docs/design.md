# Luma interface notes

The first part is the plan for 0.6. What later versions added is at the end.

## File search

- The results overlay the current page. Browse state and the browsing scan live independently of the search index.
- Each fixed drive has a SQLite database under the user's Luma data folder. Entries share a parent directory record. The cache holds names, logical sizes and dates with no tree layout, scan history, file contents or query history.
- A single background writer inventories directories in batches using the same Windows directory information API as the browsing scanner. Each batch commits a searchable prefix of the drive. The results show when coverage is incomplete. A cancelled first index can resume from the remaining directories.
- A separate reader queries one drive at a time and keeps only one page of merged results. It cancels superseded searches. Windows SQLite's trigram tokenizer narrows the name and wildcard candidates when available. The same filter verifies every result, including when the tokenizer is unavailable.
- The tree, list, results and type picker use the same set of DirectWrite glyphs and file type colors. The query reader classifies each result once, and drawing uses the same system font at every scale. The window does not need to open files or load their individual icons. Relevance ignores separators when comparing exact names and prefixes. A clipped result shows the part around the match, and a tooltip wraps the full name.
- Local directory notifications queue changes while Luma is open. The update checks the current children of affected directories and follows any new branches. If notifications overflow, the same journal or directory timestamp catch-up used at restart rechecks coverage. Changes to file metadata can be missed on the timestamp fallback until their parent directory is read again.
- For a fixed NTFS volume the current account can open, Luma uses the existing USN journal to catch up a saved index. A changed journal ID, expired checkpoint, or inaccessible journal falls back to checking saved directory timestamps and listing changed directories. Without journal access, a file rewrite while Luma is closed can leave its cached size or date unchanged until the containing directory is read again.
- Luma requests no elevation and enables no Windows service. The ordinary folder reader obeys the current account's access and skips reparse points. A partial drive can include readable folders while leaving out protected ones.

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
  chart). In 0.6 and 0.7 LumaTree.exe opened in Tree and LumaFile.exe in List; since 0.8 see below. Selection, query and focus carry over.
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

# Added in 0.7

## One copy, several names

- **Rule.** Space is counted once, at the name whose path comes first alphabetically. That choice does not
  depend on which worker read a folder first, so two scans of the same disk give the same totals.
- **Identity.** The folder listing can return file IDs. For the Windows folder (about 314,000 items) that listing took
  as long as the plain one, 1.1 to 1.2 s. The listing that also returns short names took 6.5 to 8.1 s, and opening
  every file 6.8 s. So Luma uses the first and opens nothing. The method in Leech, a sibling
  project, was the starting point.
- **Display.** A later name says "shared" instead of a number, so nobody reads 0 B as an empty file. The link sign,
  the footer and `type:shared` explain the rest. The delete dialog says how much will really be freed.

## Saved scans

- 0.6 never started a scan by itself. 0.7 does so in one case: to refresh a location the user scanned and agreed to save.
- **Ask first.** The question comes after the first complete scan, when it is clear what it is about. Nothing is written
  before the answer. "Don't save" is as easy to reach as "Keep scans".
- **Say how old it is.** The age and the refresh progress sit next to the location, not in a dialog. The refresh fills an
  index of its own and replaces the old one in one step. Updating rows one by one would move them
  under the pointer. While a menu or dialog is open, the swap waits.
- **Trust nothing.** The file has a version, lengths and checksums. After those match, Blood still checks every parent,
  name, link group and size, and adds the totals up again, because a checksum can be forged.
- **Cost.** Two indexes exist during a refresh, so memory roughly doubles for that time. Keeping only one would mean
  an empty window or a list that jumps.

## Changes

- **A sentence first.** The headline answers "what happened to this" for the selected item or the whole location. The list gives the rest.
- **One row per cause.** A folder whose content mostly grew is one row. If the change sits in one or two items, the row
  is that item. No byte is listed twice.
- **Four marks.** Grew is ember, new is sun, shrank is sky and gone is violet. Each also has its own
  sign, so color is never the only clue. Red stays reserved for permanent deletion.
- **Same map.** The map keeps its layout and only changes color, so places stay where the user knows them.
- **Honest gaps.** A summary holds the 20,000 largest items. Smaller changes count in their folder and the view says
  so. Stopped scans are never compared, and folders that only one scan could read are left out and counted.

# Cleanup

- **A suggestion is not a verdict.** The list says what, why, how old and how to get it back. Since 0.9.1 what can be recreated is
  selected when the view opens, because the owner asked for it. The review with every path still comes first, "closer look" is never selected by itself, and there is no
  "clean all" button. Two labels are enough: can be recreated, needs a closer look. Doubt always means the second.
- **Evidence, not names.** `clean.blood` walks the finished index twice: once to note what each folder holds, and once to apply
  the rules from the top down. A project rule needs its project file or marker. A known cache needs its known location.
  No file is opened, except a `CACHEDIR.TAG` for its signature.
- **What is inside counts too.** Git data, disks, private files, documents, databases, photos and source code inside a
  candidate block it or move it to "needs a closer look", depending on the rule.
- **Windows cleans Windows.** Its leftovers are shown with their size, and the button opens Windows Settings.
- **Same map.** Green can be recreated, sun needs a closer look, a cool violet belongs to Windows. The rest is gray. A folder
  too small to show the suggestion inside it is a little lighter. Icons and words repeat what the colors say.
- **One way out.** This view only knows the Recycle Bin. Delete and Shift+Delete do nothing here.
- **Check late.** The review copies the path, the file identity and a digest of every name, size and date below it. Right before each
  move the disk is read again and compared. Then Windows is asked to recycle, and an object that listens to the operation
  refuses any delete that would not end in the bin.
- **One item, one result.** Items move one at a time. A problem with one never stops or hides the others.
- **Hold still.** While the review is open or items move, no refresh may replace the index.
- **Cost.** Two bytes per item, plus one bit, and only once the view was opened.

# Added in 0.8

- **One program.** Two EXE files held the same code and differed in the first view and the icon. That only raised the question
  which one to take. Luma.exe opens on the tree, the list is one click or Ctrl+3 away, and `--list` starts there.
- **Starting it twice** brings the open window forward and leaves its view alone, because nobody asked for another one.
- **Nothing to install.** The part of the C runtime that comes with Visual C++ is linked into the program. Before, Luma needed
  VCRUNTIME140.dll, which a fresh Windows does not have. The Universal CRT stays a DLL, because Windows 10 and later bring it.
- **Trust.** Releases are built on GitHub from the tag, with a checksum for the file. They are not code signed.

# Added in 0.9: updates

Until 0.8 Luma never used the network. Now it does, for its own updates and nothing else. `wire.h` is the only code that can.

- **Ask first.** The question comes when results are on screen and nothing is going on, and only in a session that did not ask
  about saved scans. It says who is contacted and what they see. No is as easy as Yes, and closing it is a No.
- **Off when in doubt.** The answer has its own file, `update.txt`, which older versions leave alone. A damaged or unreadable file means off.
  The time of a check is stored before the contact. If that fails there is no contact, so a full disk cannot turn once a day into every start.
- **Quiet.** The daily check shows a button when there is something new, and nothing otherwise, not even its errors.
- **Narrow.** WinHTTP, loaded only when needed. Two fixed addresses. Luma follows redirects itself: none for the API, up to three for files, and
  only to GitHub's download hosts over HTTPS. Every answer has a size and time limit.
- **All text is foreign.** The JSON reader accepts only well-formed UTF-8 and refuses doubled keys. A version is three plain numbers. Luma
  builds the download address from it instead of using the one in the answer. The notes are shown as plain text without links.

## Replacing a running program

1. Write the name of the new file to `update-file.txt`, so that a leftover can be found, then create that file beside Luma.exe. The name is random and must not exist yet.
2. Download into it. Nobody else can open it.
3. Open it again so that others may read it but not change, rename or delete it. Check it through that handle: size, both checksums, program type, name, version.
   The handle stays open until the end, so the file that was checked is the file that runs.
4. Wait until nothing is running and no other Luma window is open.
5. Start the new file. It opens its window out of sight, draws once and reports that it is ready. If it ends, or stays silent for a minute, it is removed and the old window goes on.
6. The old window closes. The new program renames its own file over Luma.exe, in one step of the file system.

Until step 6 the old Luma.exe has not been touched, so the way back is to delete the new file. There is no moment without a Luma.exe and no backup copy to restore.
If the old window crashes in step 5, one of two things happens. The new program looks at who started it before anything else. When the old one is
already dead by then, the new one ends, the old Luma.exe stays, and the next start removes the leftover. When the old one dies later, the new one was
already accepted and finishes the update alone. Luma.exe is whole both times.
If another program holds Luma.exe in step 6, the new version runs under its temporary name and keeps trying. Clean-up only removes the file
named in `update-file.txt`, and only if the name has the exact form Luma gives and it is a plain file.

Rejected: moving the old file away first (a power cut between two renames leaves no Luma.exe), a separate updater program, a script (both are
one more thing to trust), and asking for admin rights.

## What it proves

The two checksums come over two paths, but both from GitHub. They catch damage, a wrong upload and a proxy that changes files. They do not
help if somebody takes over the repository. **A possible next step is signing**: a Windows code signing certificate, which would also calm
SmartScreen, or a signature whose public key is built into Luma. Both need a key that somebody has to keep safe, so that is a decision for the owner.

Tests need made-up releases, but a switch for another address in the published program would be a way in. So the test switches exist only
in LumaBench.exe, which is compiled separately, and the build fails if Luma.exe holds any of them.

# History

- **When, not only how much.** The chart shows in which week the space went. The second line says it in words, and only names
  one step when that step is more than half of the change.
- **A bar is a control.** Choosing a scan in the chart and in the menu is the same choice. Bars are evenly spaced, because scans
  are not regular and a true time axis would push the recent ones together.
- **Nothing new is stored.** The chart reads the summaries that were already kept, so earlier scans show up at once. The file
  format did not change.
- **Unknown is not zero.** A folder that could not be read gets stripes and a question mark. An item below the floor of a
  summary is "small", and the headline then says "about" or "new or grew". Neither is ever drawn as a drop. The search for the largest
  step passes over what is not known.
- **Small changes stay visible.** When the largest difference is under a tenth of the total, the bars show differences.
- **What is gone keeps its past.** Selecting something that was deleted shows its bars up to the day it went.
- **No forecast.** A handful of scans at odd times cannot say when a drive will be full, so Luma does not guess.
- **Cost.** Up to twelve summaries are read when the view opens, about 10 ms on the worker for the largest ones. Scanning does nothing extra.

# Worktrees

- **Git's records, not folder names.** Every repository in the index is asked for its list. Names such as `.worktrees` prove nothing.
- **Safe has to be earned.** `worktrees.blood` gets the facts and one bit for each check that was made. A missing bit is a failed check, and a failed check is never Safe.
- **Two orders, one rule.** By project only changes the grouping. The tick of a project takes its Safe worktrees, never one that needs force.
- **The row says why.** One leading reason per worktree. The preview shows the rest.
- **Two ways out, far apart.** Remove takes what loses nothing. Force delete has its own button, its own question and a tick to agree, and
  is never what the tick of a project means. Only a choice that says so ticks what needs force: the heading of Check first, two entries of
  Select..., and Shift over the rows themselves. Nothing is ticked when the view opens, unlike Cleanup, because there is no Recycle Bin here.
- **Say what is really lost.** A branch keeps its commits, so they are not listed as lost. Those of a detached worktree are, when nothing else holds them.
- **Check late.** Each worktree is looked at again right before it goes. For force, a digest of every changed and ignored file must be the one that was shown.
- **A mark is a promise about a folder, not about its files.** Names of keys, databases and documents still count inside a marked folder. One of them keeps the whole folder out of Slim.
- **Marks belong to a repository.** They are kept by its Git folder, outside the repository, so a cloned project cannot bring its own.
- **One question for many, one check for each.** Slim for several worktrees shows what stays as well as what goes. Its ticks are cleared afterwards, so they never point at Force delete.
- **Links first.** `git worktree remove` can empty the target of a junction in an ignored folder. Luma takes junctions off before Git runs and puts them back if Git refuses.
- **Foreign code stays off.** A repository's settings can name programs. Luma runs Git with hooks, monitors, filters, external diffs and pagers
  switched off, without a shell, and with a time limit.
- **Settings as the worktree sees them.** A condition in the settings can add a filter for one worktree only. So Luma asks for the names from that
  worktree's own Git folder, each time, and keeps Git out of it when a name cannot be passed on byte for byte.
- **Missing is not gone.** A folder is gone only when its drive is there and the folder is not.
- **Cost.** Four workers. Nothing runs until the view is opened.
