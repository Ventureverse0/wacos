# WacOS — Developer Changelog

> Engineered change log, written in English at the request of the project owner.
> This records **engineering/documentation changes made during the autonomous agent
> sessions**, as required by the master instruction (Phase F — REPORT).
>
> The project's own human-authored, user-facing change log is
> [registro-mudancas.txt](file:///e:/OS/WacOS/docs/registro-mudancas.txt) (Portuguese). Keep
> that one; use this one for engineering work, measurements and reversibility.

---

## 2026-12-07 — Conservative performance optimization, Phase 4 (Batch D — glass/backdrop)

### What changed

In the real-glass renderer (`backdrop.cpp`), the three D2D brushes that every piece uses — the tint
(`ID2D1SolidColorBrush`), the white inner veil (another `ID2D1SolidColorBrush`) and the 2.5% noise
(`ID2D1BitmapBrush`) — were created and released on **every** `DrawPiece()` call. That is the same
"per-piece, per-frame allocation" pattern the file already fixed for its D2D **effects** in
November 2026 (the `FxCache`/`Fx` comment at the top of `DrawPiece`).

The effects cache was extended to hold the brushes too, reusing the identical lifetime/ownership rule
(the cached resources belong to one `ID2D1DeviceContext`; switching context releases the old set
before adopting the new one, and the context is held with an `AddRef` so its address cannot be
reused):

- `struct FxCache` gained `ID2D1SolidColorBrush* solido` and `ID2D1BitmapBrush* ruido`.
- New helpers `FxSolta()` / `FxSegura(dc)` / `PincelSolido(dc)` / `PincelRuido(dc)`.
- `Fx()` now delegates the context switch to `FxSegura()` (no behaviour change).
- `DrawPiece()` uses `PincelSolido(dc)` for both the tint and the veil (the colour is applied with
  `SetColor()` per piece instead of recreating the brush) and `PincelRuido(dc)` for the noise.

### Why it changed

`DrawPiece()` runs once per glass piece per redraw. When content behind the glass changes (a video,
text scrolling behind the Dock, a window being dragged), that is up to ~60 times per second. Before
this change each call allocated and freed up to three D2D brush resources; the effects next to them
were already cached, so the brushes were the remaining per-frame resource churn. The tint and veil
colours vary per call, but a D2D solid-colour brush can be recoloured with `SetColor()` — no need to
recreate it; the noise brush is fully constant.

### Files modified

| File | Change |
|---|---|
| `src/shell/backdrop.cpp` | `FxCache` + new `FxSolta`/`FxSegura`/`PincelSolido`/`PincelRuido`; `Fx()` refactored onto `FxSegura()`; `DrawPiece()` brush use sites rewritten |

(Diff: +34 / −17 in `backdrop.cpp`.)

### New dependencies

None.

### Build commands executed + results

**Not executed.** This session runs in a Linux sandbox with no MSVC toolchain, no MinGW cross
compiler and no Windows SDK / Media Foundation headers (`cl.exe` and `x86_64-w64-mingw32-g++` are
absent; only `clang++`/`g++` without Windows headers). Per the project's verification rules, no
build result is claimed. The change must be compiled on Windows with `build.cmd shell`.

### Tests performed + results

Static only: the diff was reviewed against the surrounding code; all references to `g_fx` and the new
helpers are self-contained in `backdrop.cpp`; the old per-call `CreateSolidColorBrush` /
`CreateBitmapBrush` sites are all replaced; no other translation unit references `g_fx`.

### Performance observations (before → after)

**Not measured** (no runtime here). Expected: up to three D2D brush creations/`Release`s removed per
`DrawPiece()` call, i.e. up to ~180 resource operations per second per visible real-glass piece under
sustained content change. Note the real glass is only active when Liquid Glass + "Real glass" are on
(`vidro_real=1`); when the glass is off (which the baseline notes recorded as `real=0`), `DrawPiece`
is not called and this change has no effect. No visual output is altered: same colours, same opacity,
same noise bitmap and parameters.

### Known limitations

- Unverified at runtime / not compiled here.
- Cached brushes, like the cached effects beside them, are tied to one device context; alternating
  between different glass surfaces still recreates them (identical to the existing effect-cache
  behaviour — no regression, just no gain in that case). With one surface redrawn repeatedly (the
  common case) the brush is reused.
- Device-loss handling is unchanged (this file did not recreate the cached effects on device loss
  either).

### Manual steps required from the owner

1. On Windows: `build.cmd shell` (must exit 0).
2. Run with Liquid Glass + Real glass on and a video/animating window behind the Dock or menu bar;
   confirm the glass looks identical (tint, veil, noise) to before.

### How to revert

`git checkout -- src/shell/backdrop.cpp` (or restore the single hunk): revert `DrawPiece()` to create
and `Release()` the three brushes per call and drop the `solido`/`ruido` members and the
`FxSolta`/`FxSegura`/`PincelSolido`/`PincelRuido` helpers.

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
