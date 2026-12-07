# WacOS — Performance Baseline

> Engineered reference, written in English at the request of the project owner.
> This document records what was **measured on this machine**, what is **claimed by the
> project** (and on which hardware), and the **methodology** to measure the rest.
> Anything not measured is marked **NOT MEASURED**.

The project's own rule (from `docs\BRIEFING.md`) is: *measure before and after every change.*
This file is the "before". Every future feature must be compared against it.

---

## 1. Test machine (this machine)

| Item | Value |
|---|---|
| CPU | AMD Ryzen 5 7520U with Radeon Graphics — 4 cores / 8 threads |
| RAM | 14,157 MB (≈ 13.8 GiB) total physical |
| OS | Windows 11 Pro, build **26200** (64-bit) |
| GPU | Integrated Radeon (no discrete GPU reported by `Win32_Processor`) |
| Display | **UNKNOWN** (resolution/refresh not captured) |

> This is a **much weaker** machine than the author's reference PC in the README
> (i9-14900K, RTX 3070 Ti, 3440×1440 @ 174 Hz). Figures are therefore **not comparable
> across the two machines**; this baseline is the local reference.

---

## 2. Static baseline — build artifact sizes (measured 2026-12-01)

Produced by a clean `build.cmd` (no arguments). Full table in
[BUILD_AND_RELEASE.md](file:///e:/OS/WacOS/docs/BUILD_AND_RELEASE.md#L4). Headline numbers:

| Metric | Value |
|---|---|
| Total `bin\` size (default build) | ≈ 45 MB, 21 files |
| Largest binary | `WacOSShell.exe` — 5,871 KB |
| Smallest binary | `WacOSSetup.exe` — 428 KB |
| Typical app floor | ≈ 1.8–3.0 MB (static CRT + Direct2D/DirectWrite) |

### Source scale (measured 2026-12-01)

| Metric | Value |
|---|---|
| Source files (`.cpp`/`.h` under `src\`) | 164 |
| Total lines | 124,257 |
| `src\shell` | 68 files / 49,481 lines |
| `src\comum` | 39 files / 26,043 lines |
| `src\finder` | 15 files / 10,896 lines |
| `src\notas` | 7 files / 7,458 lines |
| `src\ajustes` | 5 files / 6,210 lines |
| `src\janelas` | 3 files / 4,361 lines |

---

## 3. Runtime baseline

### 3.1 Measured

**NOT MEASURED.** `WacOSShell.exe` was **not running** when this baseline was taken, and this
agent did **not** launch it. Launching the shell is not a neutral action on this system: while
it runs it **hides the Windows taskbar**, reserves the work area, installs keyboard/mouse hooks
and (optionally) a real-glass capture pipeline. That is a system-affecting change and is left
to the human (see §4).

The only runtime facts captured were: *the shell and its companion apps were not running*, so
there was no live working-set number to record.

### 3.2 Claimed by the project (author's hardware — reference only)

From [README.md](file:///e:/OS/WacOS/README.md) "Performance" and "Is it safe?" sections:

| Metric | Claimed value (author's PC) |
|---|---|
| Shell RAM at rest | ≈ 350–500 MB (most of it the Spotlight file index) |
| Hidden Finder RAM | ≈ 100 MB |
| Total footprint | ≈ 750 MB |
| CPU at rest | < 1% of one core |
| CPU with a game in front (Game Mode) | ≈ 2% of one core |
| GPU at rest | "no GPU time" |
| Minimize (genie) preparation | ≈ 55 ms before the animation starts |
| Frame pacing | on the display refresh clock (via `DwmFlush`), **not** timers; "nothing polls while idle" |

These are **claims from the README, not measured here**. Treat them as targets, not facts.

---

## 4. Methodology — how to measure the runtime baseline

Run these **only after the human approves launching the shell** (it hides the taskbar).
Sample multiple times: cold start, then at rest for a few minutes, then under a benchmark
(a window dragged in front of the Dock to force real glass).

### Peak/steady memory and thread count

```powershell
# snapshot of every WacOS process
Get-Process WacOS* -ErrorAction SilentlyContinue |
  Select-Object Name, Id,
    @{N='WS_MB';   E={[math]::Round($_.WorkingSet64/1MB,1)}},
    @{N='Priv_MB'; E={[math]::Round($_.PrivateMemorySize64/1MB,1)}},
    @{N='Handles'; E={$_.HandleCount}},
    @{N='Threads'; E={$_.Threads.Count}} |
  Sort-Object WS_MB -Descending | Format-Table -AutoSize
```

### Idle CPU over a sampling window

```powershell
# CPU% of one core for the shell, averaged over 10 samples 1s apart
$p = Get-Process WacOSShell; $cores = [Environment]::ProcessorCount
$prev = $p.TotalProcessorTime
1..10 | ForEach-Object {
  Start-Sleep 1
  $now = (Get-Process WacOSShell).TotalProcessorTime
  '{0:N2}%' -f ((($now - $prev).TotalMilliseconds / 1000) / $cores * 100)
  $prev = $now
}
```

### GPU / GPU memory

Use Task Manager's Performance tab or the project's own **Activity Monitor**
(`WacOSActivityMonitor.exe`), which reads the same "GPU Engine" / "GPU Process Memory"
counters, and DXGI for adapter name/total VRAM (see `problemas-conhecidos.md`).

### Startup and latency

- Startup: time from sign-in (or manual launch) to the menu bar and Dock being interactive.
- Frame pacing: the project records animations with Desktop Duplication and inspects frame by
  frame (a normal screenshot cannot see compositor animations). Reproduce the genie minimize +
  Dock magnification path.
- Idle behavior: confirm **no continuous polling** — the shell's periodic timers are the 1 s
  clock, a 200 ms tray keepalive and a 3 s menu warm-up (`src\shell\main.cpp`); weather and
  update checks are on long intervals (15 min / 6 h). Verify the shell does not spin a core.

### Resource-pressure behaviors to exercise

- Memory pressure (macOS-like): high/critical pressure cleanup paths exist
  (`memoria::`) but, per `pendencias.md`, the high/critical cleanup is **not yet tested for
  real** on a nearly-full RAM. Record what happens.
- Game Mode: put a game/launcher in front and confirm GPU/CPU drop (real glass, mouse effects,
  Hot Corners and file indexing turn off).

---

## 5. Baseline acceptance targets

Until measured, the working targets (from the README and `BRIEFING.md`) are:

| Metric | Target |
|---|---|
| RAM at rest | ≤ 500 MB shell; ≤ 750 MB total |
| CPU at rest | < 1% of one core |
| GPU at rest | ≈ 0% |
| Idle polling | none (event/`DwmFlush`-driven) |
| Memory growth | flat across cycles (no leak) |
| Handles / GDI+USER objects | flat across open/close cycles |

---

## 6. How to update this document

1. Capture the measurements **before** a change (this file).
2. Make the change.
3. Capture the same measurements **after**.
4. Add a dated section to [CHANGELOG_DEV.md](file:///e:/OS/WacOS/docs/CHANGELOG_DEV.md) with
   the delta, and update the tables above when a number becomes the new norm.
