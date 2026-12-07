# WacOS — Developer Changelog

> Engineered change log, written in English at the request of the project owner.
> This records **engineering/documentation changes made during the autonomous agent
> sessions**, as required by the master instruction (Phase F — REPORT).
>
> The project's own human-authored, user-facing change log is
> [registro-mudancas.txt](file:///e:/OS/WacOS/docs/registro-mudancas.txt) (Portuguese). Keep
> that one; use this one for engineering work, measurements and reversibility.

---

## 2026-12-07 — Conservative performance optimization, Phase 1 (Batch A — wallpaper)

### What changed

In the desktop `mesa` paint path (`mesa.cpp`, `Paint(Mon& m)`), the static wallpaper was `BitBlt`-ed into
the dirty region **and then** the animated wallpaper video (`papelanim::Desenhar`) drew over the same
region. The two writes targeted the same pixels. Now the animated draw runs first and its boolean
result decides whether the static `BitBlt` is needed at all:

- `bool videoPintou = papelanim::Ativo() && papelanim::Desenhar(m.bufDC, W, H, &u);`
- `if (!videoPintou) BitBlt(... m.wallDC ...);`

`papelanim::Desenhar` already returns `bool` (`false` when it abstains because there is no ready frame,
or when `StretchDIBits` fails). It paints with "cover" scaling, i.e. the whole window, so on success the
static copy was pure duplication.

### Why it changed

When an animated wallpaper is active, every dirty-region repaint copied the static wallpaper pixels and
then immediately overwrote them with the decoded video frame. The static copy is a full-region
GDI `BitBlt` (a memory-to-memory blit over the DIB section); skipping it removes the redundant blit
without changing a single output pixel. When the video has no frame (paused, EOF-hold, decoder
catching up, or `StretchDIBits` failing), `videoPintou` is `false` and the static wallpaper is still
blitted exactly as before — no blank region, no regression.

### Files modified

| File | Change |
|---|---|
| `src/shell/mesa.cpp` | `Paint(Mon&)`: gate the static-wallpaper `BitBlt` on `papelanim::Desenhar` returning false |

(Diff: the `mesa.cpp` hunk of the `Paint()` change; see the Phase 3 entry for the rest of `mesa.cpp`.)

### New dependencies

None.

### Build commands executed + results

**Not executed.** This session runs in a Linux sandbox with no MSVC toolchain, no MinGW cross compiler
and no Windows SDK / Media Foundation headers (`cl.exe` and `x86_64-w64-mingw32-g++` are absent; only
`clang++`/`g++` without Windows headers). Per the project's verification rules, no build result is
claimed. The change must be compiled on Windows with `build.cmd shell`.

### Tests performed + results

Static only: the diff was reviewed against the surrounding code; `papelanim::Desenhar` is already
declared to return `bool` in `papel_animado.h` and is used elsewhere as a value; the guarded `BitBlt`
keeps its arguments unchanged.

### Performance observations (before → after)

**Not measured** (no runtime here). Expected: one full-region GDI `BitBlt` removed per repaint while an
animated wallpaper is active. The gain scales with repaint frequency and dirty-region size. No visual
change (the skipped pixels were overwritten by the video in the same call).

### Known limitations

- Unverified at runtime / not compiled here.
- Only helps while the animated wallpaper actually paints; with a static wallpaper the branch is the
  same as before (that is, behaviour is unchanged there).

### Manual steps required from the owner

1. On Windows: `build.cmd shell` (must exit 0).
2. With an animated wallpaper set, move a window / open Mission Control over the desktop and confirm it
   looks identical to before (no flicker, no static-wallpaper flashes where the video should be).

### How to revert

`git checkout -- src/shell/mesa.cpp`, or restore the `Paint()` hunk: drop the `videoPintou` gate and
return to `BitBlt(...)` followed by `if (papelanim::Ativo()) papelanim::Desenhar(...)`.

---

## 2026-12-07 — Conservative performance optimization, Phase 2 (Batch B — decoder lifecycle)

### What changed

In `papel_animado.cpp` (`Decodificar`, the loop-end-of-stream branch), the "jump back to the start"
seek passed an empty `PROPVARIANT` (`v.vt = VT_EMPTY`). It now passes the documented form — a `VT_I8`
holding the target position in 100-ns units:

```cpp
PROPVARIANT v{}; v.vt = VT_I8; v.hVal.QuadPart = 0;
HRESULT volta = rd->SetCurrentPosition(GUID_NULL, v);
if (SUCCEEDED(volta)) { confirmarArquivo(); quadroDesdeVolta = false; baseTs = ultimoTs = ultimoQuadro = -1; continue; }
Log(L"papel animado: busca ao início falhou (0x%08X); reabrindo o vídeo", (unsigned)volta);
```

When the seek succeeds, the decoder seeks in place and continues. When it fails, the existing (and
unchanged) reopen path still runs: release the reader, `MFStartup`/`AbrirLeitor` again.

### Why it changed

`IMFSourceReader::SetCurrentPosition` expects a `VT_I8` `PROPVARIANT` (position in 100-ns units);
`VT_EMPTY` is not the documented input, so the seek was effectively a no-op/failure. Every time the
looping wallpaper reached the end of the video it therefore fell through to the expensive reopen path:
`Release()` the source reader, tear down and re-init Media Foundation, re-open the file, and rebuild
the output type — a per-loop cost that is entirely avoidable when the decoder can simply seek to zero.
With the correct variant the loop is a seek on the existing reader.

### Files modified

| File | Change |
|---|---|
| `src/shell/papel_animado.cpp` | `Decodificar`: loop-back `SetCurrentPosition` uses a `VT_I8` `PROPVARIANT`, and on success continues without reopening; failure still falls back to reopen |

(Diff: +5 / −1 in `papel_animado.cpp`.)

### New dependencies

None. `PROPVARIANT`, `VT_I8` and `hVal` come from the already-included `<mfidl.h>` / `<propidl.h>`.

### Build commands executed + results

**Not executed.** (Same sandbox limitation as Phase 1.) Must be compiled on Windows with
`build.cmd shell`.

### Tests performed + results

Static only: the change is inside the existing `if (quadroDesdeVolta)` branch; the `continue` returns
to the loop top exactly like the reopen path does after `AbrirLeitor`; the `Log(...)` fallback and the
reopen code below it are untouched.

### Performance observations (before → after)

**Not measured** (no runtime here). Expected: on a looping video wallpaper, each wrap-around no longer
tears down and rebuilds the Media Foundation reader (a multi-operation, allocation-heavy path) — it
becomes a single decoder seek. Wraps happen once per video length, so the effect is periodic, not
per-frame. If a given reader rejects the documented seek, behaviour is exactly as before (reopen).

### Known limitations

- Unverified at runtime / not compiled here.
- Whether the previous `VT_EMPTY` seek in fact always failed is inferred from the documented contract
  of `SetCurrentPosition`; the sandbox cannot execute the MF stack to confirm. If some reader was
  accepting `VT_EMPTY`, the practical effect is simply "still correct, possibly no change".

### Manual steps required from the owner

1. On Windows: `build.cmd shell` (must exit 0).
2. Set a short looping video wallpaper and let it wrap several times; confirm playback loops smoothly
   with no visible hitch at the loop point and no growth in handles/commit over time.

### How to revert

`git checkout -- src/shell/papel_animado.cpp`, or restore `PROPVARIANT v{}; v.vt = VT_EMPTY;` and drop
the early `if (SUCCEEDED(volta)) { ... continue; }`.

---

## 2026-12-07 — Conservative performance optimization, Phase 3 (Batch C — desktop rendering)

### What changed

In `mesa.cpp`, the desktop-icon label colour for a **static** wallpaper was recomputed for every label
on every frame: a `StretchBlt` of the label's wallpaper region down to a 1×1 DIB, then `GdiFlush()`, then
a luminance test. The result is now cached per label position and only recomputed when the wallpaper
itself changes:

- New globals in the file's anonymous namespace: `std::map<std::pair<int,int>, bool> g_staticLight;` and
  `HBITMAP g_staticLightWall = nullptr;` (beside the existing live-wallpaper `g_liveLight`).
- `LabelOnLight(const D2D1_RECT_F& lb)`: if `p->wall != g_staticLightWall`, the cache is cleared and the
  new wallpaper remembered; if `LabelKey(lb)` is already cached, the cached boolean is returned.
  Otherwise the existing measurement runs and its result is stored.

### Why it changed

`LabelOnLight` is called once per desktop icon label per painted frame. For a static wallpaper the
answer ("is the name over a light background?") cannot change while the wallpaper bitmap and the
label's position are the same, yet the code paid a `StretchBlt` + `GdiFlush` (a GDI command that
forces the batch to drain) for every label every frame. `GdiFlush` in particular serialises the GDI
batching, which is exactly the kind of per-frame stall this optimisation program targets. Caching by
`(label position)` and invalidating on `HBITMAP` change (`LoadWallpapers` creates a new bitmap on a
wallpaper change) removes the repeated device work while keeping the result correct across wallpaper
switches. The animated-wallpaper path (`g_live`) is untouched.

### Files modified

| File | Change |
|---|---|
| `src/shell/mesa.cpp` | new `g_staticLight` / `g_staticLightWall` cache; `LabelOnLight` reads/writes the cache and invalidates on wallpaper change |

(Diff: the cache globals + the `LabelOnLight` hunk; combined with Phase 1 this file is +19 / −4.)

### New dependencies

None.

### Tests performed + results

Static only: `g_staticLight` and `g_staticLightWall` were confirmed to live in the same anonymous
namespace (first namespace, lines 44–1263) as `g_liveLight` and `LabelKey`, so they are file-scoped and
used only on the UI thread (same thread rule as `g_liveLight`, documented in the source). The label
call site is `const bool claro = !it.sel && LabelOnLight(lb);`; only the return path changed.

### Performance observations (before → after)

**Not measured** (no runtime here). Expected: for a static wallpaper, the per-frame per-label
`StretchBlt` 1×1 + `GdiFlush` is eliminated after the first frame at each position; subsequent frames
are a `std::map` lookup. Correctness is preserved: a wallpaper change allocates a new `HBITMAP`, which
invalidates the cache.

### Known limitations

- Unverified at runtime / not compiled here.
- Cache keyed on rounded label position: if a label moves to a new integer pixel position the entry is
  simply recomputed (no stale reuse). If two labels ever shared a rounded key it would be a cache miss,
  not a wrong colour, because only exact positions are served.
- Only the static-wallpaper branch is cached; the live/animated branch keeps its existing
  `g_liveLight` mechanism (unchanged).

### Manual steps required from the owner

1. On Windows: `build.cmd shell` (must exit 0).
2. With a static wallpaper, confirm desktop-label text is legible (correct light/dark colour) on light
   and dark regions; then switch wallpapers and confirm labels recolour correctly.

### How to revert

`git checkout -- src/shell/mesa.cpp` (removes both the Phase 1 and Phase 3 hunks), or delete
`g_staticLight`/`g_staticLightWall` and the two cache blocks in `LabelOnLight` so it measures every
call as before.

---

## 2026-12-07 — Conservative performance optimization, Phase 5 (Batch E — animation)

### What changed

In `anim.cpp`, `anim::SpringDuration(float response, float damping)` is now memoised per
`(response, damping)` pair, and the new standard headers `<mutex>`, `<utility>`, `<vector>` were added.

```cpp
float anim::SpringDuration(float response, float damping) {
    struct Par { float r, d; };
    static std::mutex mx;
    static std::vector<std::pair<Par, float>> memo;
    { std::lock_guard<std::mutex> l(mx);
      for (const auto& m : memo) if (m.first.r == response && m.first.d == damping) return m.second; }
    float resultado = 4;
    for (float t = 0.05f; t < 4; t += 0.01f) { /* settle scan, unchanged */ if (settled) { resultado = t; break; } }
    { std::lock_guard<std::mutex> l(mx); memo.push_back({ { response, damping }, resultado }); }
    return resultado;
}
```

The scan body is byte-for-byte unchanged; only the entry memo and the two guards around the memo were
added.

### Why it changed

`SpringDuration` finds the time for a spring to settle by brute force: ~200 outer steps × ~15 inner
samples, each evaluating `Spring` (which uses `exp`, `sin`, `cos`). Its callers pass constants
(`missioncontrol.cpp`, `revelar.cpp`, `widgets.cpp`) but call it at the start of every open — on the
UI thread, right when the animation is about to begin, which is the worst moment for a burst of
transcendental math. The settle time for a given `(response, damping)` never changes, so it is computed
once and reused.

### Files modified

| File | Change |
|---|---|
| `src/shell/anim.cpp` | `SpringDuration` memoised per `(response, damping)`; added `<mutex>`, `<utility>`, `<vector>` |

(Diff: +21 / −2 in `anim.cpp`.)

### New dependencies

Standard library only (`<mutex>`, `<utility>`, `<vector>`) — already used elsewhere in the project.

### Build commands executed + results

**Not executed.** (Same sandbox limitation as Phase 1.) Must be compiled on Windows with
`build.cmd shell`.

### Tests performed + results

Static only: the loop body and the return value semantics are unchanged; the memo returns the identical
value the scan would have produced; `memo`/`mx` are function-local statics (thread-safe initialisation,
guarded access). Callers were inspected and pass constants, so the memo holds a handful of entries.

### Performance observations (before → after)

**Not measured** (no runtime here). Expected: the brute-force settle scan runs once per distinct
`(response, damping)` instead of once per animation start, removing a burst of `exp`/`sin`/`cos` on the
UI thread at the moment an animation opens. The value returned is unchanged, so animation timing is
identical.

### Known limitations

- Unverified at runtime / not compiled here.
- The memo is never evicted; it holds one entry per distinct parameter pair, which is a small, bounded
  set in this codebase (callers use constants).

### Manual steps required from the owner

1. On Windows: `build.cmd shell` (must exit 0).
2. Open Mission Control, Reveal, and a Widget; confirm open/close animation timing is unchanged
   (identical duration and feel).

### How to revert

`git checkout -- src/shell/anim.cpp`, or delete the memo (`Par`, `mx`, `memo`, the two guards) and
restore `if (settled) return t; ... return 4;`.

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
