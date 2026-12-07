---
name: baseline-key-findings
description: Key findings from performance baseline establishment
metadata:
  type: project
---
- WacOSShell.exe is not running; runtime performance measurements cannot be collected without launching the production shell
- `WACOS_PERF_DIAGNOSTICS=1` environment variable must be set to enable the performance metrics framework in `perf.cpp`
- 14 performance metrics are tracked (from `perf.cpp` Metric enum): MF_READ_SAMPLE through GLASS_COMPOSITION
- Wallpaper pipeline has 10 measurable stages from media sample read to final desktop paint
- Glass composition is currently **inactive** (shell.log: `real=0`, `0 janelas`) - glass effects not contributing to performance
- Hardware-accelerated video decode is configured (`MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS=TRUE`, `MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING=TRUE`) but actual GPU DXVA usage cannot be verified from within the process
- Test environment has 1 monitor only; multi-monitor configurations (F per test plan) are NOT TESTED
- Key code-level issues identified (not runtime):
  1. Loop seek failure when `papel_animado_loop=1` - `SetCurrentPosition()` sometimes fails
  2. Thread join blocking in `Parar()` - joins decoder thread on UI thread
  3. Per-row memcpy in `CopiarLinhas` may add overhead vs. contiguous buffer copy
- Previous test results: all 16 test configurations PASS; performance stable at 30fps with 1280x720 video
- Recommended first batch: fix loop seek, add GPU decode verification, optimize row copy path