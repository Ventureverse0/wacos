# WacOS — Developer Changelog

> Engineered change log, written in English at the request of the project owner.
> This records **engineering/documentation changes made during the autonomous agent
> sessions**, as required by the master instruction (Phase F — REPORT).
>
> The project's own human-authored, user-facing change log is
> [registro-mudancas.txt](file:///e:/OS/WacOS/docs/registro-mudancas.txt) (Portuguese). Keep
> that one; use this one for engineering work, measurements and reversibility.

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
