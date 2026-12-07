# WacOS — Developer Changelog

> Engineered change log, written in English at the request of the project owner.
> This records **engineering/documentation changes made during the autonomous agent
> sessions**, as required by the master instruction (Phase F — REPORT).
>
> The project's own human-authored, user-facing change log is
> [registro-mudancas.txt](file:///e:/OS/WacOS/docs/registro-mudancas.txt) (Portuguese). Keep
> that one; use this one for engineering work, measurements and reversibility.

---

## 2026-12-07 — Conservative performance optimization, Phase 3 (Batch C — desktop rendering)

### What changed

Phase 3 of the "Conservative Performance Optimization" plan (Prompt C). Batch C is the desktop
rendering path in `mesa.cpp`. The change memoizes the static-wallpaper label brightness used to pick
the desktop-icon label colour, so the per-label measurement runs once per label position instead of on
every paint.

`LabelOnLight(lb)` decides whether a desktop icon's name must be drawn dark (light wallpaper) or
white. For a static wallpaper it measured the average luminance by `StretchBlt`-ing the label's region
of the wallpaper bitmap down to 1×1 and calling `GdiFlush()`. That measurement ran for every
non-selected icon on **every** paint (`DrawIcons` iterates all items, independent of the dirty clip),
including the many paints produced by hover, click, selection rectangle dragging and icon dragging.

The result depends only on (a) the wallpaper bitmap and (b) the label rectangle. All labels have the
same size (`CELL_W*s-6*s` × `LABEL_H*s`), so the rectangle is uniquely identified by its top-left
corner — exactly the key the live/video path already uses (`g_liveLight` / `LabelKey`). The change adds
a UI-thread `std::map<std::pair<int,int>, bool> g_staticLight` (mirroring `g_liveLight`) and looks up /
stores the boolean by `LabelKey(lb)`. It is cleared at the top of `LoadWallpapers()` — the single choke
point through which every wallpaper content change passes (initial creation, `SPI_SETDESKWALLPAPER`,
the registry-change tick, and `WM_MS_WALLNOW`). A failed measurement (`StretchBlt` returns false, or
the wallpaper is not ready) returns without storing, so it is retried on the next paint exactly as
before.

### Why it changed

Remove redundant per-icon work without changing any UI/UX, feature, animation, transparency, wallpaper
quality, frame rate, or interaction, per the plan's prohibitions. Same inputs now produce the same
result after one measurement instead of N, and the `GdiFlush()` (a GDI synchronisation point) no longer
runs per icon per paint.

### Files modified / added / removed

| File | Change |
|---|---|
| `src/shell/mesa.cpp` | Phase 3: added `g_staticLight`; `LabelOnLight` now caches by `LabelKey`; `LoadWallpapers()` clears it |

### New dependencies

None.

### Build commands executed + results

| Command | Result |
|---|---|
| `build.cmd shell` | **not run** — no MSVC/Windows SDK/Media Foundation headers in this environment |

### Tests performed + results

- Static analysis only. Source-level proof that (i) the static-case brightness is deterministic for a
  given wallpaper + label rectangle, (ii) every label rectangle is uniquely identified by `LabelKey`,
  and (iii) every wallpaper content change goes through `LoadWallpapers()`.
- **No runtime measurements** were taken; no performance improvement is claimed as measured.
- All call sites of `LabelOnLight` remain on the UI thread (`DrawIcons` via `Paint` / `PaintLayered`);
  `g_staticLight` is UI-thread-only, so no new synchronisation is required.

### Performance observations (before → after)

Expected (unmeasured): one `StretchBlt` + `GdiFlush` per non-selected icon per paint is reduced to one
per label position per wallpaper. Benefit scales with the number of icons and the paint frequency
(hover / selection / band-drag). No regression path introduced: a cache miss recomputes exactly the old
code path.

### Known limitations

- Not runtime-verified here; `build.cmd shell` + a real run on Windows are required.
- `g_staticLight` is keyed by label corner and grows only with distinct corner positions over a
  session (DPI/monitor changes); it shrinks on the next `LoadWallpapers()`.

### Manual steps required from the owner

1. Run `build.cmd shell` on Windows to compile the Phase 3 change.
2. With a static (light and dark) wallpaper, confirm icon label colours are unchanged; change the
   wallpaper and confirm label colours update correctly; DPI/monitor change and confirm again.

### How to revert

Remove the `g_staticLight` map, the `LabelOnLight` lookup/store, and the `g_staticLight.clear();` in
`LoadWallpapers()` in `mesa.cpp`.

---

## 2026-12-07 — Conservative performance optimization, Phase 1 + Phase 2

### What changed

Phases 1–2 of the "Conservative Performance Optimization" plan (Prompt C). Phase 1 removed one
provably-dead full-frame `BitBlt` from the desktop paint path. Phase 2 audited the animated-wallpaper
decoder lifecycle end to end and found **no safe change** (the lifecycle is already conservative), so
no code was modified in Phase 2.

**Phase 1 (Batch A — native wallpaper pipeline, `mesa.cpp`):** in `Paint()`, the static-wallpaper
`BitBlt` that ran before every animated frame was eliminated when a decoded frame is ready. The video
is composed with `StretchDIBits` using cover scaling, so the drawn destination rectangle always fully
covers the painted clip region — the preceding `BitBlt` was overwritten entirely and was pure wasted
copy work. When no frame is ready, the original `BitBlt` still runs (behavior preserved).

**Phase 2 (Batch B — decoder lifecycle, `papel_animado.cpp`):** no code change. Each requirement was
verified against the source: thread create/shutdown, `Parar()`, MF sample lifetime, COM ownership,
`ReadSample` blocking, pause/resume, loop, and video replacement. All guards hold.

### Why it changed

Reduce redundant work without changing any UI/UX, feature, animation, transparency, wallpaper quality,
frame rate, or interaction, per the plan's prohibitions.

### Files modified / added / removed

| File | Change |
|---|---|
| `src/shell/mesa.cpp` | Phase 1: skip the dead full-frame `BitBlt` when an animated frame is drawn |
| `src/shell/papel_animado.cpp` | Phase 2: **not modified** (audit only) |

### New dependencies

None.

### Build commands executed + results

| Command | Result |
|---|---|
| `build.cmd shell` | **not run** — no MSVC/Windows SDK/Media Foundation headers in this environment |

The Phase 1 diff is commit `7092cd2` (1 file, +6/-3). Because Phase 2 changed no code, the tree matches
the Phase 1 baseline.

### Tests performed + results

- Static analysis only (source-level proof that the `BitBlt` destination was always overwritten).
- **No runtime measurements** were taken; no performance improvement is claimed as measured.
- Phase 2 lifecycle verified against the source for all Batch B concerns (see report).

### Performance observations (before → after)

Expected (unmeasured): Phase 1 removes one full-clip-size `BitBlt` per paint whenever an animated frame
is present. Benefit scales with monitor area and paint frequency. No regression path introduced (the
static fallback is unchanged).

### Known limitations

- Neither phase is runtime-verified here; `build.cmd shell` + a real run on Windows are required.
- Phase 2 documented two limitations left unchanged: a blocked `ReadSample` on a slow source can delay
  `Parar()`'s `join()`, and `MFStartup`/`MFShutdown` run once per decoder start. Both need a redesign the
  plan forbids.

### Manual steps required from the owner

1. Run `build.cmd shell` on Windows to compile the Phase 1 change.
2. Run the shell with an animated wallpaper and confirm no visual difference (frame, icons, glass).

### How to revert

Phase 1: restore the unconditional `BitBlt` before `papelanim::Desenhar(...)` in `mesa.cpp` (`Paint()`).
Phase 2: nothing to revert.

---

## 2026-12-02 — CI smoke build of every target

### What changed

GitHub Actions now compiles the two targets the default build skips (`dialogo`, `bandeja`) in
addition to `build.cmd` and `build.cmd janelas`, then asserts that all 30 expected binaries exist.

### Why it changed

`build.cmd` deliberately omits `janelas`, `dialogo` and `bandeja`, and CI only added `janelas`.
A change could break `DialogoMac.dll` or the tray prototype without any pipeline noticing.

### Files modified / added / removed

| File | Change |
|---|---|
| `.github/workflows/build.yml` | split into five fail-fast steps; added `dialogo`, `bandeja`, verifier |
| `tools/verificar-binarios.ps1` | **new**: checks the 30 expected outputs in `bin\` |
| `docs/BUILD_AND_RELEASE.md` | §7 CI rewritten; §8 lists the verifier |
| `docs/KNOWN_ISSUES.md` | "no automated tests" → "no behavioral tests" (build coverage noted) |
| `docs/FEATURE_ROADMAP.md` | F item marked done |

### New dependencies

None. The verifier uses built-in PowerShell only.

### Build commands executed + results

| Command | Result |
|---|---|
| `build.cmd dialogo` | exit 0 — `DialogoMac.dll`, `DialogoTeste.exe` |
| `build.cmd bandeja` | exit 0 — `BandejaTeste.exe` |
| `build.cmd janelas` | exit 0 — x64/x86 title-bar DLLs + `WacOSTitleBars.exe` |
| `tools\verificar-binarios.ps1` | exit 0 — 30/30 present |
| `tools\verificar-binarios.ps1 -Bin bin\nonexistente` | exit 1 — all 30 listed as missing |

### Tests performed + results

- Workflow YAML parsed with PyYAML: 6 steps, commands and runner correct.
- Verifier success and failure paths exercised (above).
- The workflow itself was **not executed on GitHub Actions** (no runner available here).

### Performance observations (before → after)

No runtime effect (CI-only). Adds roughly 2–3 minutes of runner time for the extra targets.

### Known limitations

- No behavioral tests; the pipeline still cannot detect a binary that builds but misbehaves.
- CI execution is unverified locally; the first push to `main` is the real test.

### Manual steps required from the owner

1. Push/merge and watch the `build` workflow on GitHub.
2. If a target fails on the runner but passed locally, compare the MSVC/SDK version.

### How to revert

Restore `.github/workflows/build.yml` to the two-step version, delete
`tools/verificar-binarios.ps1`, and revert the three doc edits.

---

## 2026-12-01 — Engineering baseline session (docs only, no product code)

### What changed

Added the seven engineering documents required by the master instruction. **No source file,
build script, resource or binary was modified.** This session only inspected, built and
documented.

### Files added

| File | Purpose |
|---|---|
| [ARCHITECTURE.md](file:///e:/OS/WacOS/docs/ARCHITECTURE.md) | Reconstructed system architecture from source |
| [DEPENDENCY_MAP.md](file:///e:/OS/WacOS/docs/DEPENDENCY_MAP.md) | Targets→sources, rebuild cascades, IPC, settings, API surface |
| [BUILD_AND_RELEASE.md](file:///e:/OS/WacOS/docs/BUILD_AND_RELEASE.md) | Build system, targets, packaging, CI, verification |
| [PERFORMANCE_BASELINE.md](file:///e:/OS/WacOS/docs/PERFORMANCE_BASELINE.md) | Machine profile, static baseline, methodology |
| [FEATURE_ROADMAP.md](file:///e:/OS/WacOS/docs/FEATURE_ROADMAP.md) | Consolidated backlog from existing docs |
| [CHANGELOG_DEV.md](file:///e:/OS/WacOS/docs/CHANGELOG_DEV.md) | This file |
| [KNOWN_ISSUES.md](file:///e:/OS/WacOS/docs/KNOWN_ISSUES.md) | Consolidated issues, warnings, debt |

### Verification performed

| Step | Command | Result |
|---|---|---|
| Full compile | `& "e:\OS\WacOS\build.cmd"` | **exit 0**; warnings only (5× C4244) |
| Artifact listing | `Get-ChildItem bin -File` | 21 files, ≈ 45 MB |
| Machine profile | `Get-CimInstance Win32_Processor/ComputerSystem/OperatingSystem` | Ryzen 5 7520U, 14,157 MB, Win11 build 26200 |
| Runtime state | `Get-Process WacOS*` | shell **not running** (runtime baseline NOT MEASURED) |
| Git state | `git status` | branch `main`, HEAD `db39716`; 3 deletions, 2 new docs |

### Performance observations

No runtime measurement (the shell was not launched — see PERFORMANCE_BASELINE.md §3.1).
Static baseline captured (binary sizes, source scale). Build produced only warnings, no errors.

### Known limitations of this session

- Runtime performance/resource baseline is **not measured** (launching the shell would hide the
  taskbar — a system change requiring owner approval).
- Only the 7 engineering docs are new; the pre-existing Portuguese docs were left as-is.

### Manual steps required from the owner

1. (Optional) Approve launching `WacOSShell.exe` so the runtime baseline in
   PERFORMANCE_BASELINE.md can be filled in.
2. Decide what to do with the 3 files deleted from the worktree
   (`LICENSE`, `CONTRIBUTING.md`, `THIRD-PARTY-NOTICES.md`) — currently left deleted per owner
   decision.
3. Nothing is committed: the docs are untracked in the worktree, reviewed and committed by the
   owner.

### How to revert

Delete the seven added files under `docs\`. No product code, build script or resource was
touched, so nothing else needs reverting.

---

## Template for future entries

```
## <YYYY-MM-DD> — <short title>

### What changed
### Why it changed
### Files modified / added / removed
### New dependencies
### Build commands executed + results
### Tests performed + results
### Performance observations (before → after)
### Known limitations
### Manual steps required from the owner
### How to revert
```
