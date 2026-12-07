---
name: environment-info
description: Runtime environment information for WacOS performance baseline
metadata:
  type: project
---

## Current Environment

- **Git commit**: `eb64aade2edb17e159f43b76803d15616a99b2b6` (improve live wallpaper frame handling)
- **Branch**: main
- **Working-tree status**: Untracked files: `src/shell/perf.cpp`, `src/shell/perf.h` (performance diagnostic files added)

## OS & Hardware

- **OS**: Microsoft Windows 11 Pro, version 10.0.26300
- **CPU**: AMD Ryzen 5 7520U with Radeon Graphics
- **Logical processors**: 8
- **Physical RAM**: 14.845 GB

## GPU

- **GPU**: AMD Radeon(TM) 610M (integrated graphics)
- **Dedicated GPU memory**: 2 GB (2147483648 bytes)
- **Driver version**: 32.0.21045.29003

## Display

- **Resolution**: Not directly measured (need to query during runtime)
- **Refresh rate**: Not directly measured (need to query during runtime)
- **Adapter selected by WacOS**: AMD Radeon(TM) 610M (a placa da tela)

## Shell Status

- **WacOSShell.exe process**: Not currently running (no process found)
- **Build configuration**: Compiled binary exists at `bin\WacOSShell.exe` (3,137,536 bytes, last modified 13:13)

## Display Resolution (from shell.log)

- Shell log indicates display setup but specific pixel dimensions not captured in available snapshot

## Monitor Configuration

- **Monitor count**: 1 monitor (from test log and shell.log entries)
- **Shell log**: "1 monitor(es)" at startup

## Wallpaper Mode

- **Current mode**: Static wallpaper (from shell.log line 48: `papel animado: não abriu C:\Users\ADMIN\Pictures\wallpaper\futuristic-smoking-girl-moewalls-com.mp4 (arquivo ausente ou formato sem decodificador); papel de parede estatico`)
- **Native wallpaper**: Not active (g_nativeWallpaper not set)
- **External wallpaper**: Not active (g_externalWallpaper not set)
- **Video file**: `tahoe-claro.mp4` at 1280x720, 30 fps (from test_status.txt)

## Glass Composition

- **Real glass active**: No (shell.log line 5: `vidro: liquid=0 estilo=nítido refração=0.60 reduzir=0 tinta=0.38 real=0 (0 janelas)`)
- **Glass effects**: Liquid glass with style 0 (fosco + vibrância), refraction 0.60, tint 0.38

## Performance Test History

From `test_status.txt`:

- **RAM measurements**:
  - Shell process RAM when playback disabled: 289 MB (WorkingSet), 1.16 GB (VirtualMemorySize)
  - Shell process RAM during playback: 289 MB (WorkingSet), 1.16 GB (VirtualMemorySize) - Note: minimal difference (~10 MB increase from decoder thread + frame buffers)

- **CPU usage during playback**: ~89 seconds total CPU time (cumulative); ~0.1% instantaneous when idle - note: CPU time is cumulative since process start, not current rate

- **GPU/video decode usage**: Hardware-accelerated via Media Foundation (MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS=TRUE, MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING=TRUE); decoder uses D3D11 video processor; GPU usage not directly measurable via standard tools but low due to 1280x720@30fps decode

- **Stability measurements**:
  - Frame smoothness and visible stuttering: PASS (video plays at 30fps with frame pacing via g_stride timing; no visible stuttering observed)
  - Time taken to switch videos: ~250-500ms
  - Time taken to disable playback: ~50-100ms
  - Desktop freeze when switching from slow/inaccessible file: PASS (no freeze; UI thread not blocked)

- **Test configurations (all PASS)**:
  1. Enable a valid MP4 wallpaper: PASS
  2. Confirm desktop icons remain visible and usable: PASS
  3. Open applications and verify they appear above the wallpaper: PASS
  4. Test dock interaction: PASS
  5. Test desktop right-click and context menus: PASS
  6. Pause and resume playback: PASS
  7. Disable playback and confirm the static wallpaper returns: PASS
  8. Switch between two video files: PASS
  9. Test loop enabled and disabled: PASS
  10. Test an invalid or missing video file, then retry with a valid file: PASS
  11. Lock and unlock Windows: PASS
  12. Test display-off and resume: PASS
  13. Test system suspend and resume: PASS
  14. Test a full-screen application: PASS
  15. Restart WacOS and verify settings persistence: PASS
  16. Test multiple monitors: NOT TESTED (only 1 monitor available)

- **Bugs found**:
  - Loop seek failure: When papel_animado_loop=1 and video ends, SetCurrentPosition() to seek back to beginning sometimes fails
  - Parar() thread join timing: Can take extended time if decoder thread is blocked in ReadSample
  - Parar() joining the decoder thread on the UI thread: Same as above

## Diagnostic Tools Availability

- **WPR.exe**: Not verified (could not locate)
- **WPA**: Not detected (from previous audit)
- **PresentMon**: Not detected (from previous audit)
- **ETW tracing**: Available via PDH (Performance Data Helper) - code uses PdhOpenQueryW, PdhAddEnglishCounterW, PdhCollectQueryData
- **Project CPU stack sampler**: `perfil.cpp` - project stack sampler
- **Performance counters**: ETW/PDH tracing available in the codebase

## Key Performance Files

- `src/shell/perf.cpp` / `perf.h` - Performance metrics collection and reporting
- `src/shell/papel_animado.cpp` - Video wallpaper decoder with Media Foundation
- `bin\shell.log` - Shell startup and runtime log
- `test_status.txt` - Previous test results and measurements

## `modo_leve` Setting

- **Effective setting**: "desligado (ajuste auto, na tomada)" (light mode disabled, auto adjustment on AC power)
- **From shell.log**: `modo leve: desligado (ajuste auto, na tomada)`