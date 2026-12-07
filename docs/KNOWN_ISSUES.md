# WacOS — Known Issues

> Engineered reference, written in English at the request of the project owner.
> This consolidates issues recorded elsewhere plus items found while documenting the codebase.
> It is a living list. The detailed, human-facing version (Portuguese, richer per-subsystem
> notes) is [problemas-conhecidos.md](file:///e:/OS/WacOS/docs/problemas-conhecidos.md); the
> pending-work list is [pendencias.md](file:///e:/OS/WacOS/docs/pendencias.md).

Severity is a judgement: **High** = breaks a feature or risks data; **Med** = visible wrong
behavior, workaround exists; **Low** = cosmetic / docs / hygiene.

---

## 1. Build warnings (Low)

Produced by a clean `build.cmd` on 2026-12-01 (exit code 0, warnings only):

| Severity | Location | Warning | Note |
|---|---|---|---|
| Low | [menubar.cpp](file:///e:/OS/WacOS/src/shell/menubar.cpp#L1802-L1803) :1802, :1803 | C4244 `int`→`float` | implicit narrowing; verify intended |
| Low | [menus.cpp](file:///e:/OS/WacOS/src/shell/menus.cpp#L668) :668 | C4244 `LRESULT`→`BOOL` | e.g. returning a message result as a bool |
| Low | [tempo.cpp](file:///e:/OS/WacOS/src/shell/tempo.cpp#L295) :295 | C4244 `int`→`float` | |
| Low | [main.cpp](file:///e:/OS/WacOS/src/setup/main.cpp#L1011) :1011 | C4244 `int`→`float` | setup |

These are candidates for explicit casts. Not urgent; none break the build.

---

## 2. Architecture / engineering debt (Med → High)

| Sev | Issue | Evidence |
|---|---|---|
| High | **No behavioral tests.** CI compiles every target and verifies all 30 artifacts, but nothing exercises runtime behavior; correctness relies on manual testing after each change. | [build.yml](file:///e:/OS/WacOS/.github/workflows/build.yml) + [verificar-binarios.ps1](file:///e:/OS/WacOS/tools/verificar-binarios.ps1) |
| Med | **Stale documentation.** `docs\BRIEFING.md` says `SequoiaShell.exe`, 46 files, ~27k lines; reality is WacOS, 164 files, ~124k lines. | [BRIEFING.md](file:///e:/OS/WacOS/docs/BRIEFING.md) |
| Med | **Monolithic shell.** `src\shell` is one flat folder of 68 files / ~49k lines; `shell/main.cpp` owns the message window, hooks, settings and timers. Hard to test or isolate. | [ARCHITECTURE.md](file:///e:/OS/WacOS/docs/ARCHITECTURE.md) §7 |
| Med | **Retired-but-present lock screen.** `bloqueio.cpp` still carries a full lock-screen UI and `--vigia` watchdog, but `wWinMain` never calls `bloqueio::Create`; only `--testar-bloqueio`/`--bloqueio-png` reach it. Dead code that looks shipped. | [bloqueio.cpp](file:///e:/OS/WacOS/src/shell/bloqueio.cpp#L907) |
| Med | **Referenced-but-absent binary.** `shell.h` mentions `barra-nativa\MacBarra.dll` (native menu-bar mode); the file is not in the tree. | [shell.h](file:///e:/OS/WacOS/src/shell/shell.h) |
| Low | **Language split.** Repo docs/comments are Portuguese; the owner asked for these engineering docs in English. Decide a policy. | this docs set |

---

## 3. Platform limits (Windows) — not bugs to "fix"

Recorded in `problemas-conhecidos.md`; repeated here so they are not mistaken for regressions:

- **Open/Save dialogs of other apps, UAC and the login screen** stay in the Windows style
  (protected desktop / system-owned).
- **Larger window corners for Chromium/Electron apps**: their GPU-composited content cannot be
  clipped by `SetWindowRgn` (tested on Edge 157). Corners remain the Windows 8 px there.
- **Finder/sidebar acrylic**: the Windows acrylic layer mutes background colors vs. Mac vibrancy;
  the un-layered blur (`SetWindowCompositionAttribute`) is drawn over content by DWM and erases
  text/icons.
- **Fonts/sounds/cursors**: SF Pro, SF Mono, the macOS sounds and cursors are not distributed
  (Apple license); without SF Pro the Finder/menu fall back to Inter.
- **Screen lock / Win+L**: since 2026-11-21 the shell no longer shows its own lock screen; Win+L goes
  through `bloqueio::Lock()` → `LockWindows()` (the native Windows lock). The WacOS lock-screen UI is
  retained only as a preview (`WacOSShell.exe --testar-bloqueio`, `--bloqueio-png`) and no longer
  needs `DisableLockWorkstation` to be *on*. `LockWindows()` (`bloqueio.cpp:91`) turns the policy off
  before calling `LockWorkStation()` and falls back to `WTSDisconnectSession` if a machine policy
  still blocks it.
- **Anti-cheat / games**: the title-bar DLL is never injected into games, launchers or
  anti-cheat processes (by design).

---

## 4. Functional gaps recorded as open

From `problemas-conhecidos.md` and `pendencias.md`:

| Sev | Area | Issue |
|---|---|---|
| Med | Context menu | Items that exist only in the new Windows 11 menu (`IExplorerCommand` of packaged apps, e.g. "Open in Terminal") do not appear; background menu lacks Paste/View/Sort; texts come from Windows (English on this PC). |
| Med | Finder | Columns view has no manual horizontal scroll and no metadata pane in Gallery; "Show View Options" (Cmd+J) missing; scrollbar is indicator-only; long names cut at the end (Mac cuts in the middle). |
| Med | Finder | Tags only on local NTFS (alternate data stream); not on FAT/exFAT/network; OneDrive does not sync them; tag lists come from a local index. |
| Med | Mission Control | Chromium/Electron windows opened outside the shell can render black in thumbnails (occlusion); dragging a window to another Space not implemented. |
| Low | Spotlight | No content search, no `type:` filters, no dictionary; field has no movable caret and no IME. |
| Low | Focus | "Do Not Disturb" maps to silencing notifications, not Windows 11 DND with schedules. |
| Low | Brightness | Only on monitors with DDC/CI. |
| Low | Notes | Table, record audio, photos, collaborate and lock show a "not available" menu. |
| Low | Quick Look | MKV/WebM/AV1/HEVC depend on installed Windows codecs; no volume control and no fullscreen. |

---

## 5. Behavior to verify (untested for real)

These are implemented but **not confirmed by a human**, so they may still misbehave:

- Memory pressure **high/critical** cleanup and the automatic window (never exercised on a
  nearly-full RAM).
- `tools\icones-sistema-extra.ps1 -Desfazer` (the undo of the second system-icon pass).
- Spotlight slow frames while typing (needs typed searches).
- Each app rendered in English.
- The Mac-style copy/delete progress window.
- Control Center expanded modules; green-button menu; glass hover; press scale; Reduce Motion;
  Finder toolbar; centered alert; pointer shake; Spotlight drag-out.

---

## 6. Environment / packaging risks

| Sev | Issue |
|---|---|
| **High** | **Release packaging is blocked: `LICENSE` is missing.** `empacotar.ps1` runs with `$ErrorActionPreference='Stop'` and copies `LICENSE` at line 107; `git status` shows `D LICENSE`, so packaging and `publicar.ps1` abort before producing a zip. Restore the license before releasing. |
| Med | **`DialogoMac32.dll` is referenced but never built.** `empacotar.ps1:23` and `tools\dialogo-ligar.ps1` expect it; `build.cmd dialogo` builds only the 64-bit DLL. Packaging only warns (`faltando:`), so 32-bit apps silently keep the Windows Open/Save dialog. |
| Med | **`%APPDATA%` virtualization.** A settings write from an elevated/sandboxed context can land in a virtual store the shell does not read; a `boot=0` set this way was once ignored (recorded in `problemas-conhecidos.md`). |
| Med | **Loaded DLLs can't be replaced in place.** Rebuilding `WacOSWindow*.dll` while an app has it loaded requires renaming the old file; the old image stays mapped until the app closes. |
| Low | **Antivirus false positives.** The shell's behavior (sign-in task, keyboard/mouse hooks, injecting a title-bar DLL) trips heuristics; the fixed CRT-free Gancho loader and signed builds are the mitigations (signing is still on the roadmap). |
| Low | **`build.cmd` regenerates all `.rc`/`.res` every run**, so a build always touches `bin\obj\res\` — expected, do not mistake for churn. |
| Low | **Stale comments around the retired lock screen.** `src\shell\shell.h:576` still calls it "tela de bloqueio do Sequoia"; `:751` mentions its clock; `src\shell\janelas.cpp:3` says 32-bit apps use `MacJanela32Host.exe` (they use `rundll32.exe`); `build.cmd:16` says `apps` builds 3 apps (it builds 11). |

---

## 7. Unverified claims (treat as targets, not facts)

- The README's "≈ 750 MB RAM / < 1% CPU" and "no GPU time at rest" are **claims on the author's
  hardware**; they were not re-measured here. See
  [PERFORMANCE_BASELINE.md](file:///e:/OS/WacOS/docs/PERFORMANCE_BASELINE.md) §3.
- The record of VirusTotal "1/66" and the stress-test results are from the project's own notes,
  not reproduced here.

---

## How to add an issue

Add a row with severity, area, one-line description and a link to the responsible file. If it
comes from a user report, note the source. If it is fixed, note the commit/date and move it to
[CHANGELOG_DEV.md](file:///e:/OS/WacOS/docs/CHANGELOG_DEV.md).
