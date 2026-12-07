# Plan: File Browser Continuation (Finder + Dock Folder Panel)

Starting State (2026-12-02): `nav::` (`src/comum/navegador.{h,cpp}`) is already the single copy of enumeration, order,
hidden, drives, search and history. Finder and Dock folder panel (`src/shell/pilhas.cpp`, navigation mode)
use this same engine. Nothing here recreates what already exists.

## Rules That Apply to Every Item

1. **Memory**: no storing the entire folder beyond what's already in `g_tudo` (cap of 4000 entries, one folder
   at a time). No mirrored lists, no new thumbnail cache, no parallel vectors.
2. **Latency**: no disk access on UI thread. Reading always via `nav::Pedido`; thumbnail always on
   own thread; panel drawing only uses what's already in memory.
3. **Idle CPU**: polling forbidden. Wait for system event (`WaitForMultipleObjects`), not a timer.
4. **Disk**: zero new files in `bin\`, zero assets, zero duplicated text in `.inc` (only missing keys).
5. **Nothing Destructive**: panel still has no drag-into; deleting file remains only `DockDrop`.

## Execution Order

### 1. Footer with Page and Selected Item Metadata — *done now*
- What: in footer, left: `2 / 5` (with `+` when folder exceeded 4000 cap) and, with an item selected,
  its size and date.
- Why: in a paginated folder user didn't know how many pages existed nor saw size/date, which Finder shows;
  data already came in enumeration and was being discarded.
- Cost: one extra `IDWriteTextFormat` and one text call per frame; no disk reads, no bytes on disk.

### 2. Open Folder Watcher (Change Notification) — *done now*
- What: `FindFirstChangeNotificationW` on open folder; single process thread blocked on
  `WaitForMultipleObjects` notifies window (`WM_PL_MUDOU`); panel re-reads via browser thread and returns to same
  page, with same item selected. Write burst (200ms) becomes single notification.
- Why: today panel only re-reads via "Reload" menu; a finished download doesn't appear, a deleted file
  stays in grid and opening item fails.
- Cost: one event, one notification handle **only while panel is open** (closed, zero), one idle thread
  blocked waiting. No `ReadDirectoryChangesW` with buffer, no polling.

### 3. "Show in Finder" on File — *done now*
- What: passes file path (Finder already splits file → folder + selection); without Finder `.exe`, opens folder.
- Why: opened only folder, selecting nothing — the only thing the item promises.

### 4. Missing Translations — *done now*
- What: `Abrir Pasta`, `Adicionar Pasta ao Dock` (and variant with `…`) in 12 `.inc`.
- Why: were the only visible keys without translation; rest of panel complete in 13 languages.
- Cost: 3 lines per language.

### 5. Sort / Show Hidden in Panel Itself — *done now*
- What: `Sort By` submenu on panel right-click (saves to `pilha_ordem`, key panel already reads, so
  panel and Stack show same order) + `Show Hidden Files` (new key `painel_ocultos`), both re-read folder
  keeping page and selected item. No new strings: Dock menu's serve.
- Why: today can only change via right-click on Dock icon; inside open folder there's no way.
- Cost: menu + one re-read; no new memory.

### 6. Drag Out of Panel — *next, larger*
- What: `IDropTarget`/`IDropSource` like `src/finder/drop.cpp` already does; drag copies (Alt creates alias).
- Why: it's the gesture missing compared to Finder and Spotlight (which already drag).
- Cost: one `IDataObject` per drag, released on drop; needs manual test with Explorer.

### 7. Breadcrumbs in Title — *later*
- What: use `nav::Migalhas` (declared, never called) in title, with clickable segment.
- Why: with deep folders title shows only last name; going back requires multiple Backspaces.
- Cost: measure text and hit maps; no extra reading.

### 8. Drives Entry in Panel — *later*
- What: "Drives" item in panel using `nav::Discos()` (already exists, doesn't read content).
- Why: reaching `D:\` via panel today requires Finder.

### 9. Shared Thumbnail Cache Finder/Panel — *only with measurement*
- Today each generates at its size and stores in bitmap; sharing requires a key (path + date + size) and
  eviction policy. Only worth it if `PERFORMANCE_BASELINE` shows relevant cost.

### 10. `nav::` Tests Outside UI — *when behavioral CI exists*
- A console target reading test folders (empty, hidden, long name, no access, 50k items) to not depend on
  manual verification. No visible gain to user; so stays last.

## This Round's Budget

| item | RAM | CPU | disk |
| --- | --- | --- | --- |
| footer | ~1 text format | 1 `DrawTextW`/frame | 0 |
| watcher | 1 event + 1 idle thread + 1 open handle | 0 idle; 1 read per change (200ms debounce) | 0 |
| "Show in Finder" | 0 | 0 | 0 |
| translations | 0 | 0 | ~3 lines × 12 |

## How to Verify (Manual, Not Automated)

1. Open a Dock folder with many files: footer shows `1 / n`; spin wheel changes to `2 / n`; pick a
   file shows size and date; pick a folder shows only date.
2. With panel open, save a file in folder from outside: it appears without "Reload" and page doesn't return to 1.
3. Delete the selected file from outside: it leaves grid, panel stays on same page.
4. Folder with more than 4000 items: footer with `+`.
5. "Show in Finder" on a file: Finder opens folder with file selected.
6. Close panel and check in Task Manager that Shell has no spent CPU (watcher stops on close).
