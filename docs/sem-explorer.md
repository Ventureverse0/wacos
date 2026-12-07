# Shell without explorer.exe

SequoiaShell draws the desktop (wallpaper + icons) on its own (`src/shell/mesa.cpp`), so
explorer.exe can be closed. The mode is chosen in `%APPDATA%\Shell\ajustes.txt`:

| setting | what happens |
|---|---|
| `explorer=1` (default) | as before: Explorer is the desktop. If it crashes or is closed, Shell's desktop appears in 3s (without registering as shell) and disappears when it returns. |
| `explorer=0` | Shell asks Explorer to exit (message `WM_USER+436` to its `Shell_TrayWnd`, same as "Exit Explorer" from Ctrl+Shift+right-click on taskbar; if it doesn't exit in 8s, `TerminateProcess` code 0) and takes over. Right after login, waits for Explorer to have 30s of life so it can open startup apps. If Explorer comes back on its own 3 times, Shell gives up and keeps it. |

Changing the setting with Shell open takes effect immediately (Settings notifies via `ShellAjustesMudaram`):
`explorer=1` again → our desktop closes and explorer.exe opens.

**Never without a desktop:** when exiting Shell (Apple menu, Ctrl+Alt+Shift+F12) its desktop closes and
explorer.exe opens again. If Shell crashes, a watchdog (`SequoiaShell.exe --mesa-vigia <pid>`, another
process) waits 1.5s and opens explorer.exe if no shell window exists. At end of Windows session
nothing is opened.

## Inventory: what Explorer did for us

| dependency | where | replacement |
|---|---|---|
| Wallpaper and desktop icons (Progman/WorkerW/SHELLDLL_DefView) | — | `mesa.cpp`: `SequoiaMesa` window per monitor, always at bottom (`WM_WINDOWPOSCHANGING` → `HWND_BOTTOM`). Wallpaper from registry (`HKCU\Control Panel\Desktop` WallPaper/WallpaperStyle/TileWallpaper; if file missing, `Themes\TranscodedWallpaper`), with center/tile/stretch/fit/fill (span = fill per monitor). Reloads with `WM_SETTINGCHANGE SPI_SETDESKWALLPAPER`. |
| Desktop Icons | — | User + public folders, only real files (no hidden/system). Mac grid from top-right, not under widgets or bar/Dock. Positions in `%APPDATA%\Shell\mesa.txt`. Icons/thumbnails via `IShellItemImageFactory` on a thread. |
| Moving icons | — | click, Ctrl+click, selection rectangle, double-click/Enter opens (folders and folder shortcuts in Finder), drag with `SHDoDragDrop` (to Finder, to a desktop folder, or to another grid cell), drop from outside (target of Desktop folder via its own `IDropTarget`), F2 renames (`IFileOperation::RenameItem`), Delete → Trash, Shift+Delete deletes (with confirmation), Ctrl+A/C/X/V, Ctrl+I, Ctrl+Shift+N, F5. Auto-updates (`FindFirstChangeNotification` on both folders + `SHChangeNotifyRegister`). |
| Context menu | — | Items: our menu (`ctxmenu::Show`, real Windows extensions). Background: New Folder, Get Info, Paste, Change Desktop Background… (Settings → `fundo`), Clean Up, Clean Up By (Name/Type/Date/Size), More Windows Options…. "Use Stacks" not yet. |
| Widgets just above desktop | `widgets.cpp` `DesktopTop` | `mesa::IsDeskClass` recognizes `SequoiaMesa`; `widgets::Areas()` tells desktop where they are. |
| Click empty shows desktop | `revelar.cpp` (UIA on icons) | on our desktop asks `mesa::IconAt`; without Explorer doesn't create `IVirtualDesktopManager`. |
| Genie, fullscreen, desktop, shadows, Quick Note, menu bar ("Finder" active on desktop), Dock | `genio`, `main`, `sombras`, `notarapida`, `menubar`, `apps`, `missioncontrol` | all `Progman`/`WorkerW` checks moved to `mesa::IsDeskClass`. |
| Virtual desktops | `mesas.cpp` (`IVirtualDesktopManagerInternal`) | interface belongs to Explorer: without it no virtual desktops. `mesas::*` return false; Mission Control shows only current desktop. |
| Shell window / Taskman / `HSHELL_*` messages | `main.cpp` `RegisterShellHookWindow` | without Explorer: `SetShellWindow(mesa)` and `SetTaskmanWindow(ShellMensagens)` (user32). Ctrl+Esc (`SC_TASKLIST`) opens Launchpad. Shell's 1s timer keeps re-reading windows even if some `HSHELL_*` don't arrive. |
| Minimized become bars in corner | — | `SPI_SETMINIMIZEDMETRICS` with `ARW_HIDE`, session only (no registry write); reverts on exit. |
| Tray (notification area) | `tray.cpp` | already ours (own `Shell_TrayWnd`). Without Explorer nowhere to forward; on takeover, `TaskbarCreated` sent for apps to re-register icons. `SHAppBarMessage` (third-party appbars) gets no response. |
| Taskbar, Start | — | already replaced (Dock, Launchpad). |
| Win+E, Win+R, Win+D | Explorer shortcuts | keyboard hook (`main.cpp`): Finder, Run (shell32 #61), minimize/restore windows. Other Win+… from Explorer (Win+X, Win+number, Win+Ctrl+arrows) do nothing. |
| Open folder / "Show in Explorer" | `spotlight.cpp` `explorer /select`, special folders in Finder | opens explorer.exe as **folder window** (with our shell window it doesn't become desktop). Stays this way for now. |
| Wallpaper in Settings | `src/ajustes/sistema.cpp`, `paginas.cpp` (`IDesktopWallpaper`, from Explorer) | without it: `SystemParametersInfo(SPI_SETDESKWALLPAPER, SPIF_UPDATEINIFILE | SPIF_SENDCHANGE)` and `WallpaperStyle`/`TileWallpaper` in registry. |
| Context menus, copy, trash, Properties | — | run inside our process (`IContextMenu`, `IFileOperation`), don't need Explorer. |
| Startup apps (Run, Startup folder) | Explorer at login | in `explorer=0` mode Explorer still opens at login and runs them (Shell waits 30s). If Shell ever becomes Windows shell (below), this must be done by Shell. |
| Notifications (Windows banners), AutoPlay, touch desktops | Explorer / ShellExperienceHost | **to test** without Explorer. |

## Registry Changes

- `HKCU\Control Panel\Desktop` `WallPaper`, `WallpaperStyle`, `TileWallpaper`: only when wallpaper is changed
  by Settings **without** Explorer (same values Windows writes when changing wallpaper).
- Nothing else: `SetShellWindow`, `SetTaskmanWindow` and `ARW_HIDE` are session-only.

## Undo

- Back to normal: `explorer=1` in `%APPDATA%\Shell\ajustes.txt` (or delete the line). Explorer returns immediately.
- Explorer gone and Shell not running: Ctrl+Shift+Esc → Run new task → `explorer.exe`.

## Shell as Windows Shell (done 08/11/2026, at user request)

Registry changed (didn't exist in HKCU before; HKLM remains `explorer.exe`, untouched):

```
HKCU\Software\Microsoft\Windows NT\CurrentVersion\Winlogon  Shell = %USERPROFILE%\Documents\shell-proprio\bin\SequoiaShell.exe
```

Undo (Explorer becomes shell again on next login):

```
reg delete "HKCU\Software\Microsoft\Windows NT\CurrentVersion\Winlogon" /v Shell /f
```

If Shell doesn't open at login (black screen): Ctrl+Shift+Esc → Run new task → run the `reg delete` above
(or `cmd`), then sign out and back in.

What changes with registry:
- At login Windows opens SequoiaShell instead of explorer.exe. Scheduled task `SequoiaShell` still runs
  (second copy exits on its own: mutex `ShellProprioUmaInstancia`).
- With registry, Shell always runs without Explorer (setting `explorer=1` stops working).
- Startup apps: Shell runs `Run` (HKCU, HKLM 64 and 32-bit) and Startup folders (user and all users),
  skipping disabled in `StartupApproved` (Task Manager → Startup). Once per session
  (global atom `SequoiaShellInicializacao`) and only if Explorer wasn't open when Shell opened.
  `RunOnce` is **not** run.
- Exit Shell: since explorer.exe only becomes desktop when it's the configured shell, Shell swaps
  value to `explorer.exe` for ~2s, opens Explorer and restores value (tested: "Explorer is desktop"). If
  Shell crashes after 30s running, watchdog opens Shell again; if before, opens Explorer.

Setting `explorer` with registry: `explorer=1` → Explorer remains desktop (at login Shell opens
explorer.exe and doesn't run startup apps); `explorer=0` or no line → no Explorer.
Today (08/11) file has `explorer=1`.

Not yet tested: a real login with registry (only live swap was tested).

## Freeze of 08/11 (12:18–12:22) and Safety Nets

PC "froze" (apps running, nothing clickable) with Explorer open: `explorer=0` hadn't reached
Shell yet. Cause: frame clock (`ui::FrameClock`) was turning off clocks of "hidden" windows; the
"click on desktop shows desktop" (`revelar.cpp`) is message-only, so animation stopped mid-way and its
layer (`ShellRevelarCamada`, on top of everything, monitor-sized) stayed on screen swallowing clicks
(log: "frame clock: ShellRevelar ... was on with window hidden; turned off"). Fix was
removed from `ui.cpp` at 12:24.

Safety nets (always on, with or without Explorer):
- `revelar.cpp`: animation stuck for 2.5s is forced to end and layer disappears.
- Watchdog (`SequoiaShell.exe --mesa-vigia <pid>`, another process): **Ctrl+Alt+Shift+F11** brings back Explorer
  (Shell exits cleanly; if it doesn't respond, it's terminated and Explorer opens). If Shell doesn't respond for
  5s while someone uses mouse/keyboard, same happens automatically. Watchdog writes to `shell.log`.

Note for other sessions: Claude sessions run isolated and what they write to `%APPDATA%` doesn't reach
the real file (the `explorer=0`/`explorer=1` written by them didn't count). To change `ajustes.txt` or the
registry, use the app's terminal (outside isolation) or System Settings.
