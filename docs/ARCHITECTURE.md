# WacOS — Architecture

> Status: initial reconstruction from source inspection (2026-12-01).
> Sources of truth, in order: the code (`src/`), then `build.cmd`, then the Portuguese
> docs (`docs/BRIEFING.md`, `docs/dock-e-barra-de-menus.md`, `docs/sem-explorer.md`).
> Where this document and the code disagree, the code wins — fix this document.
> Items that could not be confirmed in code are marked **UNKNOWN**.

## 1. What WacOS is

WacOS is a replacement desktop shell for Windows 11. It is **native C++20 / Win32**, drawn with
**Direct2D + DirectWrite**, presented through **DirectComposition / Windows.UI.Composition**, and
integrated with **Windows Shell / DWM / WinRT** APIs. There is no Electron, Chromium, web view, or
managed runtime in the shipped code.

It replaces the visible surface of Windows (taskbar, Start, Explorer windows, menus, message boxes,
boot visuals) with macOS-styled equivalents while the kernel, drivers and applications are
unchanged. It ships four themes: **macOS Sequoia** (default), **macOS Tahoe** (Liquid Glass),
**macOS 27 Golden Gate**, and **Mac OS X Leopard**.

The WacOS lock screen was retired on 2026-11-21 (`src/shell/bloqueio.cpp:907`, comment "A tela de
bloqueio do WacOS saiu"). `wWinMain` no longer calls `bloqueio::Create`, so `bloqueio::Lock()` takes
its `!g_hi` path and calls `LockWindows()` — the native Windows lock. The old lock-screen drawing
code survives only behind `WacOSShell.exe --testar-bloqueio` and `--bloqueio-png` (both go through
`bloqueio::Preview`/`RenderPng`, which set `g_preview` and call `Create` themselves).

Non-goals / out of scope (by design, per `docs/BRIEFING.md` and `docs/problemas-conhecidos.md`):
UAC prompts, the Windows secure desktop, firmware boot logo, and the Windows Hello prompt stay
native and un-themed.

## 2. Design principles (observed in code and stated in the briefing)

1. **Preserve and reuse.** New code reuses `ui::`, `anim::`, `backdrop::`, `ctxmenu::`, `vidro::`,
   `sombra.h`, and the shared Finder drawing files rather than re-implementing.
2. **Reversible.** Everything the shell changes about the system has an undo path, recorded in
   `docs/registro-mudancas.txt`.
3. **Idle must be idle.** No polling while nothing is happening; event-driven (`SetWinEventHook`,
   `RegisterShellHookWindow`, registered messages). Timers exist only while work is pending.
4. **Animation on the display clock, never `SetTimer`.** `SetTimer` (~15.6 ms / 64 Hz) causes judder
   on high-refresh displays; animations run on `DwmFlush` via `ui::FrameClock`, or entirely inside
   the DWM via Composition animations.
5. **Nothing heavy on the UI thread.** Indexing, thumbnails, menu-extension loading, `ShellExecute`,
   and settings writes are pushed to worker threads.
6. **Configuration over hardcoding.** User preferences live in `%APPDATA%\Shell\ajustes.txt`.

## 3. Build targets (binaries)

Produced by `build.cmd` (see `docs/BUILD_AND_RELEASE.md`). Names are authoritative in
`src/comum/nomes.h`.

| Binary | Source | Purpose |
|---|---|---|
| `WacOSShell.exe` | `src/shell` (68 files, ~49k lines) | The shell: menu bar, Dock, Spotlight, Control Center, Notification Center, Mission Control, Launchpad, boot screen, desktop, widgets, Alt-Tab, genie, indexing, Game/Light mode. Lock now defers to Windows (`bloqueio::Lock` → `LockWindows`). |
| `WacOSFinder.exe` | `src/finder` | Finder (file manager). Also hosts the reserved hidden instance for instant window open. |
| `WacOSSettings.exe` | `src/ajustes` | System Settings; drives real Windows APIs. |
| `WacOSActivityMonitor.exe` | `src/monitor` | Activity Monitor. |
| `WacOSTerminal.exe` | `src/terminal` | Terminal (ConPTY). |
| `WacOSCalculator.exe` | `src/calculadora` | Calculator. |
| `WacOSNotes.exe` | `src/notas` | Notes (rich text). |
| `WacOSScreenshot.exe` | `src/captura` | Screenshot tool (Win+Shift+3/4/5). |
| `WacOSPreview.exe` | `src/preview` | Preview (images, PDF). |
| `WacOSReminders/Calendar/TextEdit/Clock/Weather/Contacts/Photos/TimeMachine/Music/QuickTime/ForceQuit.exe` | `src/*` | Smaller built-in apps, each its own process. |
| `WacOSTitleBars.exe` | `src/titulos` + `src/shell/janelas.cpp` | Mac title bars for other apps, standalone (without the full shell). |
| `WacOSWindow.dll` / `WacOSWindow32.dll` | `src/janelas` | Title-bar/control replacement injected into eligible windows (64- and 32-bit). |
| `WacOSGancho.dll` / `WacOSGancho32.dll` | `src/janelas/gancho.cpp` | Fixed, CRT-free loader that Windows hooks load; it then loads the current `WacOSWindow*.dll`. |
| `WacOSSetup.exe` | `src/setup` | Installer / updater / uninstaller (native, single window). |
| `DialogoMac.dll` | `src/dialogo` | Replaces the system Open/Save dialog with the Finder UI (HKCU CLSID override). `DialogoMac32.dll` is named by `tools\empacotar.ps1` and `tools\dialogo-ligar.ps1` but **no build target produces it** — `build.cmd dialogo` builds only the 64-bit DLL (see `BUILD_AND_RELEASE.md` §6). |

Build-only helpers (not shipped) live in `src/tools`: `menu_teste.cpp`, `bandeja_teste.cpp`,
`dialogo_teste.cpp`, `perfil.cpp`, `svg2png.cpp`.

**UNKNOWN:** `docs/BRIEFING.md` mentions a "native mode" built from `barra-nativa\MacBarra.dll`
where the shell runs as the taskbar inside `explorer.exe`. No build target for `MacBarra.dll` exists
in `build.cmd` and the folder is not present in the repository. Treat native mode as external/absent.

## 4. Shell runtime

### 4.1 Entry sequence

Entry point: `wWinMain` in `src/shell/main.cpp`.

1. Command-line helpers: `--depois-de <pid>` (restart handoff — waits up to 20 s for the old process,
   then up to 60 s for the `ShellProprioUmaInstancia` mutex), `--vigia` / `--mesa-vigia` (watchdog
   children, dispatched before anything else), and the preview/test switches `--bloqueio-png`,
   `--senha-bloqueio`, `--testar-bloqueio`, `--testar-boot`. `--testar-bloqueio` and `--bloqueio-png`
   are the only entry points that still construct the retired WacOS lock screen
   (`bloqueio::Preview`/`RenderPng`). Before all of that, `AjudanteRodar` (`ajudante.cpp:53`) handles
   the installer helper verbs (`--sair`, `--aplicar-cursor`, …) and `migrar::TrocarPeloNovo`
   (`migrar.cpp:80`) relaunches a legacy `SequoiaShell.exe` as `WacOSShell.exe`.
2. Single-instance mutex `ShellProprioUmaInstancia`; `SetProcessDpiAwarenessContext`.
3. Open `shell.log` (rotated to `shell-anterior.log`); background log-writer thread.
4. `OleInitialize`, `ctxmenu::Init()`, `ui::Init()` (D2D/DWrite factories), `LoadSettings()`, then
   `migrar::Registro()` (rewrites registry paths still carrying the old `Sequoia` name) and the
   `finder_volta` re-arm that restores Finder-as-default after "Turn off WacOS".
5. `boot::Show()` (Mac boot screen, off by default), crash filter, save original work area
   (`SPI_GETWORKAREA` → `g_origWork`), `simbolo::Dir()` (SF Symbols), `apps::Load`/`apps::Refresh`.
6. Create the message window of class **`ShellMensagens`** (`g_msg`) with `MsgProc`; whitelist the
   `WacOSMenuVidro` message through UIPI; `atualizacao::Start(g_msg)`.
7. Create the main panels: `menubar`, `dock`, `launchpad`, `missioncontrol`, `central`, `spotlight`,
   `alertas`, `sobre`, `seletor`, `som`. A failure here calls `Restore()` and exits `1`.
8. Start background subsystems: `instalados`, `indice`, `revelar`, `ponteiro`, `genio`, `palco`,
   `widgets`, `notificacoes`, `ilha`, `notarapida`, `progresso`, `cantos`, `jogo`, `leve`, `brilho`,
   `tray`, `mesa`, `menus`, `dialogs`, `janelas`, `encaixe`, `memoria`, `pastas`, `limites`,
   `sombras`. Many of these are skipped when `shell::SoDock()` is on ("Menu Bar and Dock only"
   mode): `revelar`, `ponteiro`, `widgets`, `notarapida`, `progresso`, `cantos`, `dialogs`, `janelas`,
   `encaixe`, `memoria`, `pastas`, `sombras` belong to the Windows desktop and stay with Explorer.
9. Hide the Windows taskbars (`HideTaskbars`), install a WinEvent hook that re-hides them if they
   reappear, disable secondary taskbars and taskbar auto-hide, then `shell::ApplyWorkArea()`.
10. Register `SHELLHOOK` (`RegisterShellHookWindow`, `RegisterWindowMessageW(L"SHELLHOOK")`);
    `RegisterHotKey` Ctrl+Alt+Shift+F12 (quit); `EnsureKeyThread()` (keyboard hook thread);
    foreground-change WinEvent hook; timers (1 s general, 200 ms tray keepalive, 3 s menu warmup).
11. `mesa::RunStartupApps()`, `PreloadApps()`, `sentinela::Start(g_msg)`, then the `GetMessageW` loop.

**Exit path:** the loop ends → `Restore()` (work area, taskbars, Explorer) → `DeregisterShellHookWindow`
→ flush the log → `ReleaseMutex` → `TerminateProcess(GetCurrentProcess(), 0)`. The process is killed
on purpose instead of returning from `wWinMain`, because C++ teardown/`OleUninitialize` would run while
background threads (real glass, index, notifications) still write to the closed log — a historical
`0xC0000005` on restart (`main.cpp:1721-1728`). So **no global destructors run on normal exit**; any
cleanup must happen in `Restore()` or before `TerminateProcess`.

(Line numbers: the exact offsets are in the companion `docs/DEPENDENCY_MAP.md`.)

**Second entry point (native mode):** `shell::RodarNativo` (`main.cpp:1738`, declared at
`shell.h:733`) repeats the same setup but is meant to be called by `barra-nativa\MacBarra.dll` from
inside `explorer.exe`; it also routes `AbrirFinder` to a `MacFinder.dll` instead of
`WacOSFinder.exe`. Neither DLL exists in this repository, so this path is dead code here (see §3).

### 4.2 Message window and inter-process communication

`ShellMensagens` is the shell's control plane. Subsystems, the Settings app, the title-bar DLL, the
Dock/Finder, and the installer talk to it through **registered window messages** (see the message
table in `docs/DEPENDENCY_MAP.md`) plus `WM_COPYDATA` and `SHELLHOOK`.

Notable: the Settings app sends `WM_COPYDATA` with id `0x534A5354` ("SJST") carrying `key=value`
as a fallback for when it runs in a container with a virtualized `%APPDATA%`, then broadcasts
`ShellAjustesMudaram`; the shell calls `shell::SetSetting` and reloads.

### 4.3 Threading model

| Worker | Owner | Role |
|---|---|---|
| Keyboard hook thread | `main.cpp` `EnsureKeyThread`/`KeyThread` | Low-level `WH_KEYBOARD_LL` hook; runs `THREAD_PRIORITY_HIGHEST` and opts out of EcoQoS so a busy/weak CPU cannot delay every keystroke. |
| Log writer thread | `main.cpp` `Log()` (`std::call_once`) | Drains a queue of log lines to disk off the UI thread. |
| Settings write thread | `main.cpp` `SetSetting()` | Coalesces and writes `ajustes.txt` atomically off the UI thread. |
| Frame clock thread | `ui.cpp` `FrameClock` | `DwmFlush` loop; posts one frame message per vsync, one frame in flight. |
| File index threads | `indice.cpp` | Builds/refreshes the Spotlight file index below normal priority. |
| Update check thread | `atualizacao.cpp` | GitHub check ~90 s after start and every 6 h. |
| Sentinel thread | `sentinela.cpp` | Posts `WM_NULL` every 250 ms; if the UI thread stalls ≥ 1 s it logs the message, window class and a stack (a second stack past 4 s); it only diagnoses (max 30 records per run) and never kills the shell — the `mesa`/lock watchdogs do the killing. |
| Preload thread | `main.cpp` `PreloadApps` | Warms app binaries into the file cache at background priority. |
| Subsystem threads | `ilha`, `notificacoes`, `tray`, `mesa`, `sombras`, `janelas`, `bem-estar`, `jogo`, `leve`, `memoria`, etc. | Each background feature owns its worker(s). |

Watchdog **processes** (separate `WacOSShell.exe` instances, dispatched at `main.cpp:1588-1589`):

- `--mesa-vigia <pid>` — spawned by `mesa::Start` on **every** normal start (`mesa.cpp:2288`, all modes
  except native). It waits on the `SequoiaMesaFim-<pid>` event; if the shell exits cleanly it does
  nothing, if the shell dies without the event it reopens the shell (falling back to Explorer if that
  fails), and if the shell window stops answering it `TerminateProcess`es the shell and relaunches it
  (`mesa.cpp:2417-2460`). This is the component that actually recovers a hung shell.
- `--vigia <pid> <policySet>` — lock-screen watchdog (`bloqueio.cpp:828-838`), spawned only from the
  retired lock path (`bloqueio::Create`/`Preview`), so it does not run in the shipped shell.

### 4.4 Rendering model

Three presentation paths coexist; the choice is per window:

- **`ui::Surface`** (`ui.cpp`): CPU DIB (`CreateDIBSection`) + `ID2D1DCRenderTarget`; presented with
  `UpdateLayeredWindow` (per-pixel alpha) or `BitBlt` over acrylic. Used for static/simple panels.
- **`ui::GpuSurface`** (`ui.cpp`): DXGI swap chain for composition (`CreateSwapChainForComposition`),
  premultiplied alpha, attached to a DirectComposition visual on a `WS_EX_NOREDIRECTIONBITMAP`
  window. Used for anything animated. `GpuEnd` calls `Present(0,0)` — pacing comes from FrameClock.
- **`backdrop::`** (`backdrop.cpp`): frameless glass using Windows.UI.Composition (`HostBackdropBrush`,
  tint sprite, rounded-rect clip), with `liquid::` drawing specular rims/tiles on top. Multi-piece
  glass (`SetPieces`) supports goo/metaball and notch shapes.

**Real glass** (`vidro_real`, Tahoe/Golden Gate): the shell captures the windows *behind* each glass
piece with **Windows.Graphics.Capture** into composition surfaces, then applies blur, vibrance,
edge refraction (convex lens displacement) and tint. It uses the 24H2+ `DirtyRegionMode::ReportOnly`
to rebuild only when a changed screen region actually passes behind a piece, and throttles capture
rate when nothing relevant is moving. Shell windows mark themselves `WDA_EXCLUDEFROMCAPTURE` so the
glass doesn't capture itself. If capture keeps failing (e.g. some VMs/admin contexts), it falls back
to frosted glass.

**Frame pacing:** `ui::FrameClock(hwnd, msg, on)` starts a `DwmFlush` loop and posts `msg` each
refresh; `ui::FrameAck` (and a `WH_GETMESSAGE` hook) keep exactly one frame in flight. Light mode
(`leve::Ativo`) drops to ~60 Hz on high-refresh displays. Composition animations (`GpuMotionAnim`,
`GpuSlide`, `backdrop::FadeAnim`) run inside the DWM with no per-frame CPU cost.

#### Control Center width

The Tahoe Control Center keeps its existing four-column grid, cell dimensions, gaps, controls
and right-edge anchor (`src/shell/central.cpp`: `LayoutCCFor`, `PanelW`, `Place`). In its
normal state the window width follows the right edge of the last occupied grid cell rather
than reserving all four columns. The width expands back to the full grid while editing
controls or showing an expanded module, since those views use the full-width layout. The
legacy Control Center and its fixed width are unchanged.

#### Live wallpaper (`papel_animado`)

A video wallpaper plays *inside the existing desktop window* (`SequoiaMesa`), not in a new desktop
surface and not in a topmost window (`src/shell/papel_animado.{h,cpp}`):

- **Decoder thread** (`Trabalhar`): Media Foundation `IMFSourceReader` on an MTA thread, video stream
  only (audio is never selected, so playback stays muted), `MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING`
  + `MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS` (hardware *MFTs*; DXVA also needs
  `MF_SOURCE_READER_D3D_MANAGER`, which is not set, so frames are decoded in software), output
  `MFVideoFormat_RGB32` normally capped to the largest monitor and to 2560×1440. If the reader rejects
  the requested frame rate, it retries the capped size without that constraint before trying native
  size (only up to 3840×2160). The decoder worker runs below normal priority, caps publication at 30
  frames per second, and avoids copying frames while a desktop update is already queued. If decoding
  falls behind, it reanchors timing rather than repeatedly dropping late frames. It still uses
  synchronous `ReadSample` only on this worker; Microsoft documents that the synchronous call blocks
  its caller, so it must not be moved onto the shell's UI thread.
- **Buffer layout**: `IMF2DBuffer::Lock2D` is preferred when available; it provides the top scanline
  and signed pitch without forcing a contiguous copy. The fallback honors `MF_MT_DEFAULT_STRIDE`
  (positive means top-down; negative means bottom-up) and calculates the RGB32 stride when omitted.
  This fixes the previous inverted row-order interpretation. See Microsoft Learn:
  [Uncompressed Video Buffers](https://learn.microsoft.com/en-us/windows/win32/medfound/uncompressed-video-buffers),
  [MF_MT_DEFAULT_STRIDE](https://learn.microsoft.com/en-us/windows/win32/medfound/mf-mt-default-stride-attribute),
  and [IMF2DBuffer::Lock2D](https://learn.microsoft.com/en-us/windows/win32/api/mfobjects/nf-mfobjects-imf2dbuffer-lock2d).
- **Draw**: `WM_QUADRO` invalidates the desktop; `mesa.cpp` `Paint` blits the static wallpaper, then
  `papelanim::Desenhar` stretch-blits the current frame into the same DIB (`StretchDIBits`, cover-fit
  per monitor), then Direct2D draws the icons on top. Icon hit-testing, drag/select, context menus,
  the Dock and window z-order are untouched — the wallpaper is just the bottom of the existing paint.
  `Desenhar` now reports GDI stretch failures instead of treating them as successful paints.
- **Pause matrix** (`DefinirPausa` bits): user pause, desktop not visible, display off
  (`RegisterPowerSettingNotification`), suspend (`PowerRegisterSuspendResumeNotification`, because the
  message-only control window never receives the broadcast `PBT_APMSUSPEND`), session locked
  (`WM_WTSSESSION_CHANGE`), full-screen app (`SHQueryUserNotificationState`) and a third-party live
  wallpaper inside Progman/WorkerW (the desktop then goes layered and shows only icons). Any bit set
  blocks the decode thread on an event: no decoding, no copies.
- **Settings** (`%APPDATA%\Shell\ajustes.txt`): `papel_animado`, `papel_animado_arquivo`,
  `papel_animado_pausado`, `papel_animado_loop`; the UI is System Settings > Background.
  `ShellAjustesMudaram` → `mesa::SettingsChanged` → `papelanim::AjustesMudaram` starts, stops or
  restarts playback live, without restarting the shell.
- **Failure and teardown**: missing/invalid media or a read error logs, clears `g_ativo`, posts
  `WM_PAROU` (the desktop repaints its static wallpaper) and leaves the settings alone; enabling again
  or pressing play retries. Open failures include the Media Foundation stage and HRESULT in the log.
  `WacOSShell.exe --testar-papel "<video>" "<report-file>"` runs synthetic top-down/bottom-up row
  checks, then an isolated decoder plus off-screen render check before the shell's single-instance
  setup; exit code 0 means all checks passed, 1 means a check failed, and the report file contains the
  diagnostic. `Parar` (disable, `DestroyDesk`, `mesa::Stop`) joins the thread, shuts Media Foundation
  down and frees the frames.

Known limits: the same video covers each monitor independently (it does not span displays); audio is
never decoded (no unmute option); the frame reaches the screen through GDI (`StretchDIBits` +
`BitBlt`), so very high-resolution videos cost CPU on integrated GPUs. The preferred output is capped
at 2560×1440 / 30 fps, but decoder fallback can retain native resolution up to 3840×2160.
The configured 4K clip's smoke test negotiated 3840×2160 at 30 fps, so reduced-resolution playback
is not currently verified; `IMF2DBuffer::Lock2D` avoids a contiguous-buffer conversion where supported
but does not reduce the decoder's output dimensions.

### 4.5 Window lifecycle and the Windows desktop

- The shell hides `Shell_TrayWnd`/`Shell_SecondaryTrayWnd`, prevents their reappearance, reserves the
  work area per monitor (`SPI_SETWORKAREA`) for the menu bar and Dock, and restores the saved
  `g_origWork` and taskbars on exit (`Restore()` in `main.cpp`).
- **Without Explorer** (`mesa.cpp`, `explorer=0/fundo`): the shell becomes the desktop (wallpaper
  and icons) and closes Explorer; a watchdog reopens Explorer on shell crash. See `docs/sem-explorer.md`.
- **Finder interruption of Explorer** (`pastas.cpp`): when another app opens a folder
  (`CabinetWClass` born), the shell hides that window, reads the folder/selection via `IShellWindows`,
  opens the Finder in its place, and only closes the Explorer window once the Finder is foreground.

### 4.6 Settings

`%APPDATA%\Shell\ajustes.txt`, UTF-8 with BOM, `key=value` lines. Read/written through
`src/comum/ajustes_arquivo.h` (`ajarq::Ler`/`Gravar`, atomic `.tmp` + `MoveFileEx`). The shell holds
the map in `g_settings` behind an SRW lock (`shell::Setting` shared, `SetSetting` exclusive + async
flush). The Settings app reads/writes the same file and notifies via `ShellAjustesMudaram` (+ the
`SJST` `WM_COPYDATA` fallback). Other state files in `%APPDATA%\Shell`: `dock.txt`, `mesa.txt`,
`dialogo.txt`, `janelas-excluidas.txt`, `Notas\`, `indice.db`, `jogos.txt`; Finder state in
`%APPDATA%\Arquivos\`.

### 4.7 Themes and appearance

Theme is derived in `backdrop::Reload()` into `backdrop::Style` from keys `liquid_glass`,
`golden_gate`, `leopard` and `reduzir_transparencia`. Light/dark from `tema` (+ Windows
`AppsUseLightTheme` when `auto`, watched with `RegNotifyChangeKeyValue`); accent from `destaque`;
icon style from `estilo_icones`. Each theme's specifics are drawn by `menubar.cpp`, `dock.cpp`,
`liquid.cpp`, `backdrop.cpp`, `menu/context_menu.cpp`, with Leopard using its own `comum/leopard.h`
and `semicircle`/Aqua drawing.

### 4.8 Keyboard

One low-level keyboard hook (`keybd_event` re-injection tagged `KEY_MARK`) implements the macOS
shortcuts: Windows key alone → Launchpad; Win+Space → Spotlight; Win+Tab → Mission Control;
Alt+Tab → Mac app switcher; Win+Q/H/W → quit/hide/close; Win+I → Settings; Win+S → Siri;
Win+Shift+3/4/5 → Screenshot; Ctrl+Shift+Esc → Activity Monitor; Ctrl+Alt+Esc → Force Quit;
Ctrl+Alt+Shift+F12 → quit shell; Ctrl+Alt+Shift+F11 → emergency (restore Explorer). Win+L goes
through `bloqueio::Lock()`, which now uses the native Windows lock (`LockWindows`) since the WacOS
lock screen was retired on 2026-11-21. `LockWindows()` (`bloqueio.cpp:91`) first calls `PolicyOff()`,
because `DisableLockWorkstation` must be *off* for `LockWorkStation()` to succeed; if a
machine-level policy keeps it on, `LockWindows()` falls back to `WTSDisconnectSession`.

### 4.9 Subsystem map (where to look, what to touch)

Each row is a self-contained area with its own entry point. This is the intended navigation map for a
feature change; the cascade to binaries is in `DEPENDENCY_MAP.md`.

| Area | Primary files | Entry point(s) | Depends on | Extension point / risk |
|---|---|---|---|---|
| Menu bar | `shell/menubar.cpp`, `shell/tempo.cpp`, `shell/controles.cpp` | `menubar::Create` (called from `main.cpp:1656`) | `ui::`, `backdrop::`, `simbolo::`, `apps::` | Draws menus/clock/status; settings keys `barra_*`. Risk: work-area reservation is global. |
| Dock | `shell/dock.cpp`, `shell/pilhas.cpp` | `dock::Create` (`main.cpp:1656`); API `dock::Hwnd`, `Fundo`, `ReservedHeight`, `ReloadSettings`, `SetFullscreen` | `apps::`, `ui::`, `backdrop::`, `dock_*` settings | Two windows: an acrylic background (`back`) and a per-pixel-alpha icons surface (`icons`). Extension: new stack/indicator via `dock::OpenAppsStack`/`OpenDownloadsStack`. Risk: reservation feeds `ApplyWorkArea`. |
| Desktop / no-Explorer | `shell/mesa.cpp` | `mesa::Start` (`main.cpp:1680`), `mesa::Pulse` (per message), `mesa::Watchdog` (`--mesa-vigia`) | `explorer` setting, wallpaper `icones\`, `widgets` | When `explorer=0` the shell owns wallpaper+icons and closes Explorer; `SequoiaMesa` class does the drawing. Risk: a crash here strands the desktop; the watchdog exists for that. |
| Glass / composition | `shell/backdrop.cpp`, `shell/liquid.cpp`, `comum/vidro.h` | `backdrop::Reload` (theme), `Attach`, `Set`, `SetPieces`, `FadeAnim`, `CaptureVisible` | `Windows.UI.Composition`, `Windows.Graphics.Capture`, `DwmFlush` | Per-window material; `Style` derives from `liquid_glass`/`golden_gate`/`leopard`. Risk: capture fallbacks differ per VM/session; self-capture is masked with `WDA_EXCLUDEFROMCAPTURE`. |
| Window control | `shell/janelas.cpp`, `janelas/macjanela.cpp`, `janelas/controles.cpp`, `janelas/gancho.cpp` | `janelas::Start` (`main.cpp:1683`), `janelas::Foreground`; DLL entry `WacOSHost` in `rundll32.exe` | WinEvent hooks, `WacOSGancho*.dll`, `WacOSWindow*.dll` | 64-bit DLL injected directly, 32-bit via `rundll32.exe` + `MacJanela32Host` window. Risk: hook/injection is the most antivirus- and anti-cheat-sensitive part; games/admin windows are excluded. |
| Memory / power | `shell/memoria.cpp`, `shell/jogo.cpp`, `shell/leve.cpp` | `memoria::Start` (`main.cpp:1685`), `jogo::Start`, `leve::Start` | `CreateToolhelp32Snapshot`/QoS, audio sessions, battery/AC | Memory pressure levels, App Nap/EcoQoS throttling, discardable memory (`memoria::Level`, `Napping`). Risk: throttling the wrong process is user-visible; exclusions matter. |
| Finder | `finder/main.cpp` (~440 KB), `finder/finder.h`, `finder/{gfx,shadow,textfield,tahoe}.cpp` | `wWinMain`; hidden/`--quieto` reserved instance; `finder::Start/Request` thumbnail thread | `ui::`, `backdrop::`, shared drawing files, `context_menu.obj` | Separate process; also the folder-window replacement target of `pastas.cpp`. Risk: the large single file makes merge conflicts likely; the four shared drawing files also compile into other apps. |

The Finder's modern `Render` path (`src/finder/main.cpp`) draws the full-window composition blur
through a reference-matched glass film (alpha 0.285) and a restrained top sheen, with neutral
white tint in light mode and smoked sage tint in dark mode. Icon-view items retain the existing
cell spacing and are drawn directly on that surface, without a separate card behind each folder,
image, or file. The `finder::DrawFolder` art uses fanned violet, amber, and white papers behind a
0.42-opacity frosted pocket, tinted white in light mode and smoked sage in dark mode. This adapts
`references/AuroraShell.cpp` while preserving Finder navigation and file operations. Compact
toolbar and path icons retain their existing shapes.

The shared `src/comum/interruptor.h` draws the Liquid Glass orange-glow switch in Settings,
Control Center, Finder, Clock, and Time Machine. It maintains the supplied switch reference's
dark track and frosted thumb in both appearance modes, with theme-aware edge contrast.

System Settings' Tahoe `Render` path (`src/ajustes/main.cpp`) now applies the composition glass
across the full window, with a separate floating sidebar. Golden Gate and Leopard rendering paths
remain unchanged. These are rendering changes only; settings controls, persistence, and input
behavior remain unchanged. Build with `build.cmd finder` and `build.cmd ajustes`. Launchpad remains
a separate follow-up phase.

## 5. Title bars in other applications

`src/janelas` injects `WacOSWindow*.dll` into eligible windows. Windows hooks a small fixed
CRT-free loader (`WacOSGancho.dll`, deterministic `/Brepro`) which loads the current title-bar DLL
(so updating WacOS doesn't exhaust Windows' limited hook slots). The 32-bit path runs inside the
system 32-bit `rundll32.exe` (entry point `WacOSHost`, control window class `MacJanela32Host`;
the comment at `src/shell/janelas.cpp:3` still says `MacJanela32Host.exe`, which is stale). Games, launchers, and anti-cheat are never injected (list in
`src/comum/jogos.h` + `%APPDATA%\Shell\janelas-excluidas.txt`); admin windows are excluded because
the shell isn't elevated. Chromium/Electron windows keep their own bar and get only the Mac shadow
(`sombras.cpp`). The dialog/control reskin for eligible apps is `src/janelas/controles.cpp`.

## 6. Shared code (src/comum, src/menu)

- `src/menu/context_menu.cpp/.h`: WacOS's own context menu built on the real Windows shell
  extensions (`IContextMenu` → read `HMENU` → draw in the Mac style, glass on Tahoe). API:
  `ctxmenu::Init/Show/ShowItems/Warmup/WarmupAsync/Close/IsOpen`.
- `src/comum/`: `nomes.h` (binary names), `idioma.h` + `idioma_*.inc` (13 languages, `Tr()`),
  `vidro.h`, `sombra.h`, `ampliacao.h`, `simbolos.h`, `gpu.h`, `squircle.h`, `leopard.h`,
  `ajustes_arquivo.h`, `nuvem.h`, `siri.h`, `jogos.h`, `docicone.h`, `fonte_cjk.h`,
  `navegador.h/.cpp` (file navigation, see below).
- `src/comum/navegador.{h,cpp}` — **the only file-navigation implementation**. `nav::LerPasta`
  enumerates one directory (`FindFirstFileExW` + `FindExInfoBasic` + `FIND_FIRST_EX_LARGE_FETCH`),
  applies the hidden rule (HIDDEN/SYSTEM, and the Mac dot-name rule; with hidden shown, only
  HIDDEN+SYSTEM together stay out), fills `nav::Entrada` metadata (size, FILETIME mtime/ctime,
  attributes, shortcut label), sorts (natural `StrCmpLogicalW`, folders first, optional
  name/date/type/size) and stops at `Opcoes::limite`. Also: `Checar`/`Existe`/`EPasta` and
  `Erro`/`TextoErro` classification (`NaoExiste`, `NaoEPasta`, `SemAcesso`, `Desconectado`),
  `Juntar`/`Pai`/`Nome`/`CaminhoLongo` (`\\?\` above MAX_PATH)/`MesmoCaminho`/`Migalhas`/`Tamanho`,
  `Discos()` (mounted fixed/removable/remote volumes, no content scan), `IconePasta()` (known
  folder glyph), `Buscar()` (BFS name walk, no reparse points, cancellable) and `Historico`
  (back/forward). `nav::Pedido` runs one enumeration on a worker thread with
  generation-based cancellation and hands the `Resultado` back to whatever thread callback the
  caller gave it (callers `PostMessageW` to their own window).
  Consumers: the Finder (`ReadEntries`, sidebar drives, `search::Walk`) and the Dock
  (`pilhas.cpp` stack/panel listing, `dock.cpp` folder icon and latest downloads). No listing,
  sorting, hidden-file or error logic is duplicated in either UI; thumbnails stay per-UI because
  only the Finder has the tag/emblem/cover-flow needs and the Dock renders at a different size.
- Dock folder browsing: `pilhas::ShowFolder(anchor, path)` reuses the existing Dock popover
  (`src/shell/pilhas.cpp`) in a browse mode — fixed 9×2 grid page (`POR_PAGINA`), title = folder
  name, back chevron (`nav::Historico`, else parent folder), wheel paging, click-to-select /
  double-click-to-open (`shell::Abrir("open", …)` = Windows association), Enter/arrows/Backspace,
  right-click menu, "Abrir no Finder" footer. Enumeration is asynchronous (`nav::Pedido` +
  `WM_PL_LISTA`), thumbnails lazily on a background thread with a generation check and drop on
  close. Folders are attached from the Dock background menu ("Adicionar Pasta ao Dock…",
  `IFileOpenDialog` with `FOS_PICKFOLDERS`) and persisted in `dock-pastas.txt`; they are
  shortcuts — files are never put in the dock itself. The panel footer shows the page (`2 / 5`, `+` past
  the 4000-item cap) and the selected item's size and date from entries already enumerated (no extra I/O,
  no new state). The open folder is watched with `FindFirstChangeNotificationW` on one process-wide
  thread blocked in `WaitForMultipleObjects` — no polling, one handle only while the panel is open and
  released on hide; a change debounces 200 ms and re-reads through `nav::Pedido`, keeping the page and
  the selected item. "Mostrar no Finder" on a file hands the file path to the Finder, which opens its
  folder with the file selected. Plan and budget: `docs/plano-navegador.md`.
- Finder drawing files reused by other apps: `src/finder/gfx.cpp`, `shadow.cpp`, `textfield.cpp`,
  `tahoe.cpp` (compiled directly into Settings, Activity Monitor and Notes).

## 7. Known architectural risks / debt

- **`src/shell` is large and central** (~49k lines in one target). `shell.h` is a single ~830-line
  header declaring ~60 namespaces; the shell is a monolith process rather than a plugin host.
- **The mandatory briefing is stale**: `docs/BRIEFING.md` still uses the old "Sequoia" binary names
  and line counts. Reconcile it.
- **`docs/*.md` (Portuguese) versus the requested English engineering docs**: this file and its
  siblings are English; the rest of `docs/` remains Portuguese.
- **No automated behavioral tests.** CI compiles every target and verifies all 30 artifacts, but
  behavior is still checked manually (logs, screenshots, Desktop Duplication recordings).
- **Retired-but-present lock screen.** `bloqueio.cpp` still contains a complete lock-screen UI and a
  `--vigia` watchdog, but `wWinMain` never calls `bloqueio::Create`; only `--testar-bloqueio` /
  `--bloqueio-png` reach it. Keep the dead path from being mistaken for shipped behavior.
- **Stale comments.** `src/shell/janelas.cpp:3` still says 32-bit apps go through
  `MacJanela32Host.exe` (they go through `rundll32.exe`); `src/shell/shell.h:576` and `:751` still
  describe the retired lock screen and its clock.
- **Release packaging is blocked in the current tree.** `tools/empacotar.ps1:107` copies `LICENSE`
  under `$ErrorActionPreference = 'Stop'`, and `LICENSE` is deleted in the working tree, so packaging
  aborts. See `KNOWN_ISSUES.md` §6.
- **`DialogoMac32.dll` is referenced but never built.** `empacotar.ps1` and `dialogo-ligar.ps1`
  expect it; `build.cmd dialogo` produces only the 64-bit DLL, so 32-bit apps keep the Windows dialog.
- **Native mode (`MacBarra.dll`)** is referenced but absent from the repo (see §3).
- **`%APPDATA%` virtualization**: the repo notes that agents running in an MSIX container may see a
  virtualized `%APPDATA%`/registry; real writes must go through WMI-launched processes. This affects
  any automation.

## 8. Open questions

1. Is native mode (`MacBarra.dll`) still a intended direction, or abandoned?
2. Should the stale Portuguese briefing be rewritten to match the code, or kept as history?
3. What is the first concrete feature to implement?
