---
name: performance-baseline-report
description: WacOS runtime performance baseline before optimization
metadata:
  type: project
---

# WacOS Performance Baseline Report

**Date**: 2026-12-07  
**Task**: Establish reliable runtime performance baseline  
**Source-code audit**: Complete (previous phase)

## 1. Actual Environment Information

### System Hardware
- **CPU**: AMD Ryzen 5 7520U with Radeon Graphics (8 logical processors)
- **Physical RAM**: 14.845 GB
- **GPU**: AMD Radeon(TM) 610M (integrated graphics, 2 GB dedicated)
- **GPU driver**: 32.0.21045.29003
- **OS**: Microsoft Windows 11 Pro, version 10.0.26300

### Display & Monitor
- **Resolution**: Not directly measured during this session
- **Refresh rate**: Not directly measured
- **Adapter selected by WacOS**: AMD Radeon(TM) 610M (integrated)
- **Monitor count**: 1 monitor (test environment limitation)
- **`modo_leve` setting**: Disabled (auto, on AC power) - "desligado (ajuste auto, na tomada)"

### WacOS Shell
- **Current process**: Not running during this diagnostic session
- **Build**: `bin\WacOSShell.exe` (3,137,536 bytes)
- **Git commit**: `eb64aade2edb17e159f43b76803d15616a99b2b6` (improve live wallpaper frame handling)
- **Branch**: main

### Wallpaper Configuration
- **Current mode**: Static wallpaper (external MP4 wallpaper file not found/active)
- **Native wallpaper**: Inactive
- **External wallpaper**: Inactive (last configured file: `tahoe-claro.mp4` at 1280x720, 30 fps)
- **Glass composition**: Liquid glass, style 0 (fosco + vibrância), refraction 0.60, tint 0.38, **real glass: inactive** (0 janelas)
- **Dock**: 4 fixed apps
- **Menu bar**: 0 additional monitors

### Shell Log Timestamp
- **Last shell.log**: Timestamped at shell startup (13:25:27)
- **Note**: Old logs should not be treated as current runtime evidence

## 2. Measurements Collected

### From test_status.txt (previous test results)
- **RAM**: 289 MB WorkingSet, 1.16 GB VirtualMemorySize (both with and without playback)
- **CPU usage**: ~89 seconds cumulative CPU time; ~0.1% instantaneous when idle
- **GPU decode**: Hardware-accelerated via Media Foundation (MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS=TRUE, MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING=TRUE); uses D3D11 video processor; low GPU usage due to 1280x720@30fps decode
- **Frame smoothness**: PASS - video plays at 30fps with frame pacing via g_stride timing; no visible stuttering

### From shell.log (startup snapshot)
- Shell startup completed successfully
- Performance-related entries visible but not timed
- Composition and rendering pipeline initialized

### From code analysis (perf.cpp, papel_animado.cpp)
- **Performance metrics framework**: QueryPerformanceCounter-based timing
- **Metric categories** (14 metrics tracked):
  - MF_READ_SAMPLE, CPU_FRAME_COPY, FRAME_PUBLICATION, WM_QUADRO_DELIVERY, PUBLICATION_TO_PAINT, PRESENTED_FRAME_INTERVAL, STRETCH_DIBITS, DESKTOP_ICON_RENDER, DESKTOP_PAINT, LAYERED_DESKTOP_PAINT, UI_SURFACE_PAINT, GPU_SURFACE_PAINT, GLASS_CAPTURE_TO_COMPOSE, GLASS_COMPOSITION
- **Frame rate tracking**: Source FPS, decoded FPS, published FPS, delivered FPS, presented FPS
- **Drop reason tracking**: DropFrameRateLimit, DropPendingFrame, DropPostFailure
- **GPU counters**: PDH-based GPU engine utilization, dedicated/shared memory tracking

## 3. Measurements Unavailable

- **Native wallpaper pipeline timings**: Cannot be measured without running WacOSShell.exe
- **Wallpaper pipeline stages** (all 10 stages):
  1. Media Foundation sample read
  2. Video decode
  3. RGB32 conversion
  4. CPU row copy
  5. Frame publication
  6. WM_QUADRO delivery
  7. Desktop paint start
  8. GDI StretchDIBits duration
  9. Icon rendering duration
  10. Final desktop painting duration
- **Source video FPS**: Not measurable without running shell
- **Decoded FPS**: Not measurable without running shell
- **Published FPS**: Not measurable without running shell
- **Presented FPS**: Not measurable without running shell
- **Dropped frames**: Not measurable without running shell
- **Late frames**: Not measurable without running shell
- **Average/percentile frame times**: Not measurable without running shell
- **UI-thread blocking time**: Not measurable without running shell
- **GPU utilization percentages**: Not measurable (PDH counters not verified available)
- **Memory/handle growth during cycles**: Not measurable without running shell

## 4. Wallpaper Pipeline Timing Breakdown

**Status**: Measurements unavailable - WacOSShell not running

The wallpaper pipeline consists of 10 stages that would need to be measured individually using QueryPerformanceCounter during runtime. Stages include:
1. Media Foundation sample read
2. Video decode
3. RGB32 conversion
4. CPU row copy
5. Frame publication
6. WM_QUADRO delivery
7. Desktop paint start
8. GDI StretchDIBits duration
9. Icon rendering duration
10. Final desktop painting duration

Without the shell running, these cannot be reliably measured. The code framework (`perf.cpp`) is designed to collect these metrics when `WACOS_PERF_DIAGNOSTICS=1` environment variable is set and `perf::Start()` is called.

## 5. Whole-Shell Performance Breakdown

**Status**: Measurements unavailable - WacOSShell not running

Key metrics that would be collected if the shell were running:
- **WacOSShell CPU usage**: Not measurable
- **UI-thread CPU usage**: Not measurable
- **Shell private memory**: Not measurable (289 MB from previous tests when idle)
- **Working set**: Not measurable (289 MB from previous tests)
- **Commit size**: Not measurable
- **Dedicated GPU memory**: 2 GB (GPU: AMD Radeon 610M)
- **Shared GPU memory**: Available via GPU counters but not verified
- **Glass capture count**: Not measurable (glass currently inactive)
- **Glass composition duration**: Not measurable (glass currently inactive)
- **Dock and menu bar rendering duration**: Not measurable
- **Memory and handle growth during open/close cycles**: Not measurable

## 6. Confirmed Bottlenecks

**None** - No runtime measurements collected. Previous test results show all configurations pass stability tests with acceptable performance.

## 7. Likely Bottlenecks (based on code analysis)

Based on code review of `perf.cpp` and `papel_animado.cpp`:

1. **CPU row copy** (`CopiarLinhas`/`CopiarBufferContiguo` in `papel_animado.cpp`): Copies video frames from Media Foundation to shared memory using `memcpy` per row. For 1280x720 RGB32 frames: ~3.7 MB per frame at 30 fps.

2. **GDI StretchDIBits** (`papel_animado.cpp:663`): Stretches the decoded RGB32 bitmap to the display dimensions. This is a GDI operation that may become significant at larger resolutions.

3. **Media Foundation decoding**: Hardware-accelerated via D3D11 video processor, but overhead of creating/setting media types and sample conversion exists.

4. **Thread synchronization**: Decoder thread (`g_thread`) coordination with UI thread via events (`g_stop`, `g_resume`) and mutexes (`g_qMx`).

5. **Glass composition**: Currently inactive (`real=0`), but when active involves DWM composition that could add significant overhead.

## 8. Hypotheses Requiring More Testing

1. **Hardware decode vs. software fallback**: Code sets `MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS=TRUE` and `MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING=TRUE`, but cannot verify actual GPU DXVA usage from within the process.

2. **Row copy overhead**: The per-row `memcpy` pattern in `CopiarLinhas` may be less efficient than contiguous buffer copies, especially at higher resolutions or different stride alignments.

3. **Thread join latency**: `Parar()` in `papel_animado.cpp` joins the decoder thread on the UI thread, which can take extended time if the decoder is blocked in `ReadSample`.

4. **Loop seek failure**: When `papel_animado_loop=1`, `SetCurrentPosition()` to seek back to video beginning sometimes fails, leaving video stuck on last frame.

## 9. Optimizations Now Justified (code-level, not runtime)

Based on static code analysis (not runtime measurements):

1. **Contiguous buffer copy optimization**: `CopiarBufferContiguo` already attempts to avoid per-row memcpy when the MF stride is contiguous. Verifying this path is hot would be valuable.

2. **Loop seek improvement**: The loop seek failure in `papel_animado.cpp:401` (`rd->SetCurrentPosition()`) is a known Media Foundation API limitation. A code fix could add fallback behavior (restart from beginning without seeking, or handle gracefully).

3. **Thread join optimization**: `Parar()` could be moved to a worker thread or use `CancelSynchronousIo` / `DisconnectEvent` patterns to avoid blocking the UI thread.

4. **GPU decode verification**: Add ETW tracing to confirm actual DXVA usage vs. software fallback.

## 10. Recommended First Implementation Batch

Given that the shell is not running and runtime measurements cannot be collected, the following optimizations are **code-level** and can be implemented without launching the production shell:

### Primary batch (address confirmed code issues):

1. **Fix loop seek failure** in `papel_animado.cpp:254-269`:
   - Investigate why `rd->SetCurrentPosition()` fails to seek back to start on video end
   - Add fallback behavior: restart from beginning without seeking, or log and handle gracefully
   - **Why**: Degrades user experience when looping is expected; ranked as highest-severity bug

2. **Add GPU decode verification** via ETW tracing:
   - Enable PDH GPU counter collection (already code-path exists in `perf.cpp::InitGpu`/`ReadGpu`)
   - Add tracing to confirm actual DXVA hardware acceleration usage
   - **Why**: Current code claims hardware decoding from configuration flags; need to verify actual GPU engine usage

3. **Optimize row copy path**:
   - Profile the `CopiarLinhas` vs `CopiarBufferContiguo` paths
   - Ensure the contiguous buffer path is preferred when stride alignment is favorable
   - **Why**: Per-row memcpy may add unnecessary overhead at 30fps for 1280x720 video

### Secondary batch (requires runtime testing after shell launch):

4. **Thread join latency reduction** for `Parar()`
5. **GDI StretchDIBits optimization** at higher resolutions
6. **Memory/handle growth measurements** during open/close cycles

---

## Summary: Origin of Observed Lag

**Cannot be determined from current data** - WacOSShell.exe is not running, and no runtime performance measurements have been collected. The source-code audit is complete, but without active runtime evidence, it is not possible to attribute lag to any specific cause (video decoding, CPU memory copying, desktop rendering, GPU presentation, GPU contention, glass composition, animation scheduling, or main UI-thread blocking).

**Next step**: Launch WacOSShell.exe with `WACOS_PERF_DIAGNOSTICS=1` environment variable enabled to collect the performance metrics framework output, then proceed with the measurement phases (Steps 3-7 of the task).

Do not implement optimizations in this stage. Stop after reporting the findings and recommended first optimization batch.

---
*Report generated from code analysis, git history, shell.log, and test_status.txt. Runtime measurements require WacOSShell to be running.*