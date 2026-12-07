# WacOS — Feature Roadmap

> Engineered reference, written in English at the request of the project owner.
> This is a **consolidation of items already recorded in the repository**, not an invented
> plan. Each item cites where it came from. Nothing here is a commitment; it is the current
> known backlog, to be prioritized with the owner.
>
> Sources: [README.md](file:///e:/OS/WacOS/README.md) (Roadmap), 
> [pendencias.md](file:///e:/OS/WacOS/docs/pendencias.md) (Portuguese, "pending"),
> [problemas-conhecidos.md](file:///e:/OS/WacOS/docs/problemas-conhecidos.md) (Portuguese,
> "known issues" — consciously-out-of-scope items), and the owner's master instruction
> (long-term objectives).

Legend: 🟢 already implemented · 🟡 in progress / partially done · 🔴 open / not started ·
⛔ out of scope on Windows.

---

## A. Stated by the project itself

| # | Item | Status | Source |
|---|---|---|---|
| A1 | **Dynamic Island**: more activities (inspired by Atoll; no code copied) | 🟡 | README Roadmap |
| A2 | **Signed releases**, so antivirus heuristics stop flagging the installer scripts | 🔴 | README Roadmap |
| A3 | Ghost button menu (green traffic light) | 🟢 done | pendencias.md |
| A4 | Stacks in the Dock; desktop Stacks | 🟢 done | pendencias.md |
| A5 | Exposé of the app (Ctrl+Win+↓); Win+Q/H/W | 🟢 done | pendencias.md |
| A6 | Tahoe "Apps" panel (shake, drag, ×, Bring Back) | 🟢 done | pendencias.md |
| A7 | Hot Corners; Spotlight/Launchpad right-click "Show More" | 🟢 done | pendencias.md |
| A8 | Quick Look with Space, Stage Manager, Preview app | 🟢 done | pendencias.md |
| A9 | Reminders, Calendar, TextEdit, folder color/symbol, index icon styles | 🟢 done | pendencias.md |
| A10 | Memory management (pressure, App Nap, purgeable) + Force Quit + Monitor column | 🟢 done (high/critical cleanup **untested for real**) | pendencias.md |

## B. Finish / verify (recorded as "to confirm on screen")

These are implemented but **not verified by a human at the keyboard**. They should be tested
rather than rebuilt.

- Spotlight: whether the slow frames while typing are gone (needs typed searches).
- Memory: high-pressure cleanup and the automatic window at critical pressure (never exercised
  on a nearly-full RAM); Ctrl+Alt+Esc / Apple-menu Force Quit; the App Nap column.
- Open/animation for 32-bit apps.
- Control Center expanded modules, green-button menu, glass hover, press scale (1.06),
  segmented Monitor "gota", Reduce Motion, Apps at 7 columns, Finder bar, centered alert,
  pointer shake; Spotlight drag-out (copy) and "Show in Finder"; folder color/symbol and index
  icon styles in Launchpad/Spotlight.
- Copy/delete window in the Mac style; each app in English.
- Undo of the second system-icon pass (`tools\icones-sistema-extra.ps1 -Desfazer`).

## C. Refinement vs. the macOS 26 Tahoe reference video (from pendencias.md)

Still different from the reference:

- Control Center "Edit Controls" gallery (add/remove/drag modules).
- Lock screen: huge glass clock (translucent numerals showing the wallpaper), small date above.
- Folder colors (Automatic + colors) and folders with emoji/symbol (Finder and desktop).
- Spotlight modes (e.g. Clipboard): mode name + "⌘4" shortcut in the capsule, highlighted mode
  circle; filters as chips in the field (Files).
- Icon styles also in Launchpad/Apps, Spotlight and widgets (today only the Dock).
- ~~Tint windows with the wallpaper and larger corners~~ 🟢 done (new-app sidebar; 16 pt corners
  in Tahoe).
- iPhone Live Activities in the menu bar — ⛔ does not apply on Windows.

## D. Consciously out of scope / Windows limits (do not "fix" blindly)

From `problemas-conhecidos.md`; these are decisions, not bugs:

- Open/Save dialogs of other apps, UAC and the login screen stay in the Windows style (they
  run in a protected desktop or are owned by the system).
- Larger window corners for Chromium/Electron apps: their content is composited by the GPU via
  DirectComposition, so `SetWindowRgn` cannot clip it (tested on Edge 157). Corners stay at the
  Windows 8 px there.
- The sidebar uses Windows acrylic (a frost layer over it), so less of the background color
  passes through than Mac vibrancy; the blur **without** that layer
  (`SetWindowCompositionAttribute`) was tested and DWM paints it over the content, erasing text
  and icons.
- Replacing the Windows shell itself (taskbar, desktop, Recycle Bin, "Show in folder" from other
  apps) would need registering a full custom shell — marked "**future phase**".
- Mission Control: no Ctrl+↑ / F3 (already taken by other Windows apps); main display only;
  dragging a window to another Space not implemented.
- Spotlight: no content search, no `type:pdf` filters, no dictionary; the field has no movable
  caret and no IME.
- SF Pro / SF Mono / macOS sounds / cursors are **not distributed** with the project (Apple
  license) — the user installs them.

## E. Long-term architecture objectives (owner's master instruction)

These are the owner's stated long-term goals. They should be built **incrementally**, not by
premature framework work:

- Configuration-driven features.
- Scriptable extensions.
- Safe hot reload for supported components.
- Modular native DLL extensions where justified.
- AI-assisted development and diagnostics.
- Independent application updates.
- Background resource coordination.
- A reliable update and recovery mechanism.

## F. Engineering-hygiene items (raised while writing these docs)

Not product features — debt to schedule deliberately:

- **Stale documentation**: `docs\BRIEFING.md` still says `SequoiaShell.exe` / 46 files / ~27k
  lines; the code is WacOS / 164 files / ~124k lines. Update or retire it.
- **Language split**: repo docs and comments are Portuguese; the owner asked for these
  engineering docs in English. Decide a policy for new docs.
- **No automated tests**: 🟢 CI now builds every target (`janelas`, `dialogo`, `bandeja`) and
  verifies all 30 artifacts with `tools\verificar-binarios.ps1`; behavioral tests are still absent.
- **`MacBarra.dll` native mode**: `shell.h` references `barra-nativa\MacBarra.dll`, which is
  **not present** in the tree. Either implement it or remove the reference.
- **Build warnings**: 5 C4244 conversions (see KNOWN_ISSUES.md).

---

## How to use this document

Pick items, confirm scope with the owner, and turn each into a Phases A–F work item
(UNDERSTAND → DESIGN → CHECKPOINT → IMPLEMENT → VERIFY → REPORT) as required by the master
instruction. Record the outcome in [CHANGELOG_DEV.md](file:///e:/OS/WacOS/docs/CHANGELOG_DEV.md).
