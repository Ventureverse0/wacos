# Known Issues and Exceptions

Living list: what still doesn't work like macOS, or is a Windows limitation.

## Context Menu (src/menu)
- Items that only exist in the new Windows 11 menu (`IExplorerCommand` from packaged apps, e.g., "Open in Terminal" from the Store) don't appear.
- Folder background menu lacks Paste, View, and Sort By: these items depend on the Explorer window. In Arquivos, Ctrl+V pastes normally.
- Texts come from Windows (in English on this PC). Mac-style translation/renaming is for later.
- "Send to" in folders fills gradually; the submenu is re-read when opened.

## Files (src/finder)
### Views
- All four views work: icons, list (sortable columns, groups), columns (with file preview), and gallery.
- Grouping works in list; in other views it only changes order.
- Columns: the row starts at the folder opened via sidebar/path; no manual horizontal scrolling (follows the rightmost column).
- Gallery: no metadata panel on the right like Finder.
- "Show View Options" (Cmd+J) doesn't exist yet.

### Glass, corners, and shadows (Windows limits)
- The sidebar uses Windows acrylic, which adds a frosted layer on top: passes less background color than Mac glass. Blur without this layer (SetWindowCompositionAttribute) was tested: DWM draws it on top of content and erases text and icons.
- Window corners: Windows 11 rounds with 8 px (Mac ~10 px). Larger corners would require disabling glass.
- Chromium/Electron apps (Chrome, Edge, Discord, VS Code, Obsidian...): corners are Windows (8 px, the DLL requests rounding and swaps the border for the Mac outline). Larger corners aren't possible: their content comes from GPU via DirectComposition and window clipping (SetWindowRgn) doesn't cut it (tested on Edge 157, 11/20/2026). On a PC/VM where Windows doesn't round anything (no video acceleration), these windows stay with square corners.
- The Mac title bar never enters games or programs with anti-cheat (src/comum/jogos.h). An unrecognized game
  can be added to %APPDATA%\Shell\jogos.txt or janelas-excluidas.txt.
- Shadow: beyond Windows' short shadow, a custom window draws the Mac's large diffuse shadow (src/finder/shadow.cpp).

### Tags and sidebar
- Tags live on the file itself (NTFS stream "Arquivos.Etiquetas"); file dates are preserved. Only on local NTFS drives: on FAT/exFAT USB drives and network drives tagging isn't possible.
- OneDrive doesn't sync alternate streams: on a OneDrive file the tag only works on this PC.
- A tag's list comes from the index (%APPDATA%\Arquivos\etiquetas.txt): items tagged outside Arquivos (or on another PC) only appear after being opened here.
- Tag names and colors are fixed (Finder lets you rename and create new ones).
- Favorites live in %APPDATA%\Arquivos\favoritos.txt. Only the Favorites section is editable; OneDrive, Locations, and Tags are fixed.

### Font
- macOS Sequoia uses SF Pro. Arquivos (and the context menu) use **SF Pro Text if installed on the PC**; otherwise Inter.
- SF Pro **does not ship with the project** (Apple license). Anyone wanting the identical look installs the font themselves.
- Weights: with SF Pro, text in Regular (matches Mac in comparison). With Inter, Medium, to compensate for Windows' thinner stroke.

### Other
- Missing from Sequoia: AirDrop and Network in the sidebar.
- Documents without thumbnails are drawn by the app (sheet with zipper, lines, note, extension); programs (.exe, .msi, shortcuts) use the Windows icon itself, like apps on Mac.
- "Applications" opens the all-users Start Menu shortcuts folder (your user-only shortcuts are in another folder).
- System folder names appear as they are on disk ("Documents", "Music"), without desktop.ini translation.
- Only known special folders get engraved symbol.
- Search uses Windows Search index: "This Computer" only finds what's indexed (user folders by default). Folder outside index falls back to name scan (slower). 3000 result limit. Results don't auto-refresh.
- In an open tag, search only filters its items.
- Quick Look plays audio/video via Media Foundation (MP4, MOV, MP3, AAC, WAV, FLAC...). MKV/WebM/AV1/HEVC depend on video extensions installed in Windows; without codec, shows icon. No volume control (mute only) and no fullscreen.
- Enter renames (like Mac). To open: double-click, Ctrl+O, or Ctrl+↓.
- Drag image shows only the first selected item.
- Scrollbar is indicator only (can't drag).
- Long names are truncated at end with "…" (Mac truncates in middle).
- Default (`--padrao on`): folders, drives, Win+E, and This Computer open in Arquivos. Still in Explorer: Recycle Bin, Control Panel, "Open in folder" from other apps (browsers etc. call Explorer directly), Desktop and taskbar (are explorer.exe itself; replacing requires registering a custom shell, future phase).

## System Settings (bin\Ajustes.exe)
- Opens with Win+I, from Apple menu, from Control Center, and from the Settings icon pinned to the Dock. Our menus' `ms-settings:` links go to the equivalent page.
- Actually changes: Wi‑Fi (on, connect with password, disconnect), Bluetooth (on, paired list), power mode and screen/sleep times, brightness (only monitors with DDC/CI), resolution and refresh rate, wallpaper and fit, sound (volume, mute, default output/input device), light/dark/auto theme (7am–7pm, Shell switches), scrollbars, screensaver, startup items (HKCU), keyboard, mouse, window snapping, default printer, notifications, and everything for Dock and menu bar.
- The rest (accessibility, privacy, accounts, updates, Windows Hello...) opens the corresponding Windows page. Apple Intelligence, iCloud, and Game Center show equivalents (Copilot/Speech, OneDrive, Games); Wallet and Apple Pay don't exist.
- Icons: real SF Symbols (SVGs from SF Pro font in `icones\simbolos`, personal use). Bluetooth doesn't exist in SF Symbols and uses the Windows glyph.
- Window size fixed at 715 pt wide like Mac (only grows if dragged). No page-switch animation.
- The Wallpaper grid lists the current wallpaper folder, Pictures subfolders with "wallpaper", "papel", "fundo", or "background" in the name, and Windows images.

## Mission Control (Win+Tab)
- Replaces Windows Task View. Shows windows of the current virtual desktop (live DWM thumbnails), in rows like Mac; click brings window to front, click empty/Esc/right-click closes.
- Desktops = Windows virtual desktops (registry names). Click to switch (Win+Ctrl+arrows) and "+" creates new (Win+Ctrl+D); Mac stays in Mission Control after creating, here it closes. Drag window to another desktop doesn't exist yet.
- Chromium-based apps (Chrome, Discord, Claude, VS Code...) stop drawing when fully covered by another window; if already covered before Mission Control opened, thumbnail is black. Opened from Dock or Launchpad, they get `--disable-features=CalculateNativeWinOcclusion` (detected by browser name or Electron files; Discord by Update.exe's `--process-start-args`; packaged apps by Windows activator). No shortcuts are modified; disable with `chromium_sem_oclusao=0` in ajustes.txt. Opened by other means (auto-start, link from another app with browser closed), they keep running without the option.
- No Ctrl+↑ or F3 (on Windows these shortcuts belong to other programs). Primary monitor only.

## Control Center (menu bar icon)
- Wi‑Fi and Bluetooth: the circle toggles the radio (Windows.Devices.Radios); the name opens the page in Settings. No network list inside the panel (Mac shows it).
- AirDrop = Windows Nearby Sharing: shows status and opens Windows settings on click.
- Focus = silence notifications (same "Allow notifications" from Settings), not Windows 11's Do Not Disturb with schedules.
- Instead of Stage Manager and Mirroring: Mission Control and "Mirror Screen" (Win+K, Cast).
- Brightness only on monitors with DDC/CI (otherwise control stays full and stuck); volume and sound output (right button) work; scroll mouse over panel changes volume.
- Now Playing uses Windows media control (cover, play/pause, next); only shows what apps report to Windows.
- Also opens via registered message "ShellAbrirCentral" (for shortcuts).

## Mac Title Bar on Other Programs (MacJanela.dll)
- Only on windows with standard Windows title bar (Ableton, common Win32/Qt/Java programs). Programs that draw their own bar (Chrome, Discord, Claude, VS Code, Office, Store apps, FL Studio) stay as-is.
- Shell installs a hook only on each eligible window's thread (never global): games, launchers, and anti-cheat (list in `src\shell\janelas.cpp` + `%APPDATA%\Shell\janelas-excluidas.txt`) never receive the DLL. Programs opened as admin are also excluded (Windows doesn't allow it).
- Without Windows buttons, Windows would maximize over the menu bar and Dock and ignore Win+↑/↓: the DLL fixes maximized size (work area) and Shell handles Win+↑ (maximize) and Win+↓ (restore/minimize) on these windows.
- Bar with app's own color (read from top of its area), forced rounded corners, and Mac's large shadow (inside the program, no lag). Other windows (Chrome, Discord...) get the same shadow from Shell (`sombras_mac=0` disables), which may lag slightly when dragging.
- In the window: title, icon, and Windows buttons disappear; bar gets Mac bar color; on top, the three buttons (close/minimize/maximize, with symbols on hover) and centered title. The window's menu bar goes to Shell's menu bar. Double-click bar maximizes. Right-click bar no longer opens system menu.
- The bar is the Windows bar with color swapped: height is Windows (~31 px), not Mac's 28 pt, and isn't "unified" with the app's toolbar like Mac apps.
- On Shell exit, everything reverts to Windows look. DLL stays loaded in the program until it closes (to avoid crash if Shell dies); recompiling the DLL with these programs open requires renaming the old file.
- Disable: `janelas_mac=0` in ajustes.txt.

## Spotlight (Win+Space or menu bar magnifier)
- Glass field at top of screen; typing shows Top Hit, Applications, System Settings, Documents, Folders, Images, Music, Movies, Others, and "Search the Web" (Google), with preview on right. Simple calculations (+ − × ÷ ^ %, parentheses) become Top Hit; Enter copies value.
- ↑/↓ select, Enter opens, Ctrl+Enter reveals file in Files, Esc clears then closes, Ctrl+A/Ctrl+V/Ctrl+Backspace in field. Reopens with last search selected, like Mac.
- Holding Win, each Space toggles open/close (no space goes to app below).
- Win+Space is Windows' keyboard language switch; with Shell open it becomes Spotlight (switch still works on Alt+Shift and tray icon).
- Files: custom index (`src\shell\indice.cpp`), name only. Covers user folder (no AppData) and all fixed drives, including external (excludes Windows, Program Files, ProgramData, Users, `node_modules`, dot folders). Drive plugged/unplugged with Shell open rebuilds index immediately; log shows item count per drive. Stays in memory and in `%APPDATA%\Shell\indice.db` (~70 bytes/item; ~66 MB with 900k items). On Shell open, saved file is read and a new scan runs in background (seconds); folder changes rebuild index after 10s quiet, max every 2 minutes. Until index is ready first time, search uses Windows Search.
- No file content search, no filters ("kind:pdf"), no dictionary definitions.
- Field has no movable cursor (text edits at end) and no IME.

## Dialogs and Alerts in Mac Look
- Dialogs of programs that get the Mac bar (Mouse Properties, Sound, etc.): Mac background and text (light/dark), SF Pro font (shrinks to 85% when doesn't fit), Mac buttons with blue default, blue checkboxes and radios, tabs as segmented control over a box, groups as rounded boxes, dropdown menus with arrows in blue square, fields with rounded borders, lists in dark theme, sliders with blue track and white thumb (`src\janelas\controles.cpp`). Disable with `HKCU\Software\ShellProprio\MacJanela\Controles = 0`.
- Stay as Windows: dialogs' own images (white background), program-drawn controls, progress bars, open dropdown lists, and "DirectUI" parts of new dialogs.
- Message boxes (errors, confirmations) from these programs become Mac alerts: no title bar (drag by background), app icon (or yellow triangle with app in corner for warnings/errors), bold title, informative text, full-width buttons, blue default on right.
- Explorer delete confirmations (and any program: "Delete File", "Delete Multiple Items"...): Shell reads the question via UI Automation, hides the Windows window and shows the Mac alert with Trash, in Portuguese ("Tem certeza de que deseja apagar “x” permanentemente? Você não pode desfazer esta ação."). Cancel/Esc and Delete/Enter respond in the original window (`src\shell\alertas.cpp`).
- Admin password (UAC) and login screens stay in Windows look: they run in a protected desktop where no program can draw.

## macOS Sounds
- Sounds come from github.com/ThisIsNoahEvans/BigSurSounds (extracted from macOS; system sounds and 14 classic alerts are the same in Sequoia), converted to WAV in `sons\mac` (originals in `sons\mac\original`). Personal use: folder stays out of git.
- "macOS Sequoia" sound scheme in registry (`HKCU\AppEvents\Schemes`, key `macsequoia`, already active): default alert/info/question = Tink, warning = Funk, error = Basso, device connect/disconnect = Volume_Mount/Volume_Unmount, email = new-mail, notification/reminder = Glass, messages = ReceivedMessage, low battery = Sosumi, empty Trash = empty_trash. Windows sign in, sign out, and unlock stay silent, like Mac.
- Shell plays "poof" when dragging an icon out of the Dock and the pop when releasing volume in Control Center.
- Missing: new Sonoma/Sequoia alerts (Boop, Breeze, Bubble...), not found for download, startup sound, and alarm/call ringtones (keep Windows ones).
- Undo: `reg import "%APPDATA%\Shell\sons-windows-backup.reg"` (copy of `HKCU\AppEvents` before switch) or choose "Windows Default" scheme in Sound Control Panel.

## Windows Key
- Alone opens Launchpad; with another key goes to Windows (Win+E, Win+D...), except Win+I (our Settings) and Win+Tab (Mission Control). With Ctrl/Shift/Alt already held goes straight to Windows; held >1s with no other key does nothing.

## Out of Scope (briefing decision)
- Other apps' open/save dialogs, UAC, login screen: stay with Windows look.

## Click Empty Shows Desktop, Google Suggestions, and Desktops (Mission Control)

- **Click empty area of desktop** (including next to Dock) pushes windows to edges,
  like macOS Sonoma/Sequoia; another empty click or activating a window brings all back.
  Maximized windows are minimized and return maximized. Disable: `clique_mostra_mesa=0` in
  `%APPDATA%\Shell\ajustes.txt`. On Shell exit, windows return to place instantly.
- **Spotlight with Google suggestions**: typed text goes to `suggestqueries.google.com` (the
  suggestions appear in the "Google Suggestions" section). Disable: `spotlight_google=0`.
- **Desktops**: the X (hover thumbnail with bar open) closes the Desktop; its windows go
  to the neighbor. Close/create/switch use Explorer's internal interface (Windows 11 24H2/25H2),
  verified against registry before each use; if it doesn't match, Shell uses Win+Ctrl+arrows/D/F4.

## Activity Monitor (MonitorAtividade.exe)

- Task manager in Mac look: CPU, Memory, Energy, Disk, Network, and GPU tabs, sortable table,
  search, Quit / Force Quit (X), Info (i), and ⋯ menu. Build: `build.cmd monitor`.
- **Ctrl+Shift+Esc** opens Monitor instead of Task Manager while Shell runs (Shell's keyboard hook); without Shell, back to Windows. "Force Quit…" from Apple menu too.
- **Start Menu Shortcut** (for Launchpad/Spotlight to find):
  `%APPDATA%\Microsoft\Windows\Start Menu\Programs\Monitor de Atividade.lnk`. To undo, delete the shortcut.
- System processes and other users' processes can only be quit with Monitor running as admin.
- Network tab shows open connections per process (Windows doesn't give bytes per process without ETW);
  bottom totals (packets and data) are from real network adapters.
- **GPU**: % and GPU time, GPU memory, and engine in use (3D, video, copy, compute) per process, from
  same counters as Task Manager ("GPU Engine", "GPU Process Memory"); GPU name and total memory
  come from DXGI. "Context Switches" (CPU tab) is sum of threads per second — the closest Windows
  equivalent to Mac's "Idle Wakeups".

## Terminal (Terminal.exe)

- Mac Terminal (dark "Basic" profile) running PowerShell (`Terminal.exe`) or Command Prompt
  (`Terminal.exe --cmd`) in a pseudoconsole (ConPTY, same as Windows Terminal). Build: `build.cmd terminal`.
- Title shows "Folder — shell — columns×rows". Folder comes from an invisible mark in the prompt (OSC 9;9),
  placed only in this Terminal's windows: in PowerShell, a `prompt` that wraps yours (your profile still works);
  in cmd, this process's PROMPT variable only. Nothing is written to your profile or registry.
- Shortcuts: Ctrl+C copies if selection exists (else interrupts); Ctrl+V pastes; Ctrl+Shift+C/V/A; Ctrl+K clears
  scrollback; Ctrl+Shift+N new window; Shift+PgUp/PgDn and mouse wheel scroll history (10,000 lines).
- Start Menu shortcuts (Launchpad/Spotlight): `Terminal.lnk` and `Terminal - Prompt de Comando.lnk` in
  `%APPDATA%\Microsoft\Windows\Start Menu\Programs`. To undo, delete them.
- cmd/PowerShell opened by Run (Win+R) or other programs stay in Windows console:
  changing Windows' "default terminal" requires COM integration that Terminal doesn't have yet.
- **SF Mono Font** (user-provided, personal use): installed per-user in
  `%LOCALAPPDATA%\Microsoft\Windows\Fonts\SFMono*.otf`, registered in
  `HKCU\Software\Microsoft\Windows NT\CurrentVersion\Fonts` ("SF Mono ... (OpenType)"). To undo, delete
  the "SF Mono*" values from that key and the files.

## Notes (Notas.exe)

- Sequoia Notes: translucent sidebar (Math Notes, iCloud, On My Mac, New Folder), list
  grouped by date (Pinned, Today, Yesterday, 7/30 Days Earlier, months) or gallery, and editor. Build: `build.cmd notas`.
- **Data**: `%APPDATA%\Shell\Notas\` — one `<id>.nota` per note (UTF-8 text), `pastas.txt` and `estado.txt`
  (window, widths, open folder and note). Auto-saves 0.6s after each change and on close. No real iCloud:
  "iCloud" and "On My Mac" are just two local sections.
- Rich text: Title/Heading/Subheading/Body/Monospaced (Ctrl+Shift+T/H/J/B/M), bold/italic/underline
  (Ctrl+B/I/U), strikethrough (Ctrl+Shift+X), bullet/dash/numbered lists (Ctrl+Shift+7/8/9, or type
  "* ", "- ", "1. "), checklist (Ctrl+Shift+L, check with Ctrl+Shift+U), indent (Tab/Shift+Tab,
  Ctrl+]/[), purple/pink/orange/mint/blue highlights (Aa panel), collapsible sections (arrow left of titles).
- Math Notes in all notes: `name = expression` creates variable (highlighted yellow); line ending in
  `=` shows result (+ − × ÷ ^ %, parentheses, √, sqrt/sin/cos/tan/ln/log). Numbers in pt-BR
  ("1.500", "12,50").
- Delete sends to Recently Deleted (gone after 30 days); there, recover or delete permanently
  (with confirmation). Drag a note to a sidebar folder moves it. Empty notes vanish on exit.
- Search (magnifier or Ctrl+F) across all notes, with highlighted snippets. Ctrl+N new note, Ctrl+Shift+N new folder,
  Ctrl+1/2 list/gallery, Ctrl+Alt+S sidebar, Ctrl+Shift+P pin. Right-click: note/folder menus
  (pin, move, duplicate, rename, sort by edited/created/title, group by date).
- Still do nothing (show a menu saying so): table, record audio, photos, collaborate, and lock.
- **Quick Note** (hot corner, like Mac): touching pointer to bottom-right screen corner pops a square
  with a note sliding out; clicking opens `Notas.exe --nota-rapida`, a floating window (always on top) with a
  new note in the "Quick Notes" folder. Empty, disappears on close. The corner lives in Shell (`src/shell/notarapida.cpp`); doesn't
  trigger with mouse button held or fullscreen app in front. Disable: `canto_nota_rapida=0` in
  `%APPDATA%\Shell\ajustes.txt`. Open Notes brings new quick notes when it becomes active again.
- **Start Menu Shortcut** (Launchpad/Spotlight): `%APPDATA%\Microsoft\Windows\Start Menu\Programs\Notas.lnk`,
  with icon `bin\Notas.ico` (made from Sequoia's Notes.png, personal use). To undo, delete both.
- Test without touching your data: `Notas.exe --dados=<folder>`; `--captura=file.png [--light|--dark]
  [--size=1100x680] [--folder=id] [--note=n] [--gallery] [--aa] [--search=text]` renders a frame to a PNG.

## Genie Effect (minimize)

- Minimizing a window does the Mac genie effect to its Dock spot; clicking the thumbnail in the Dock
  does the reverse path. Done with horizontal strips of the window's live thumbnail (DWM), one every ~4 px.
- To avoid two animations, Windows' minimize animation is disabled **only while Shell runs**
  (`SPI_SETANIMATION` without writing to profile: nothing goes to registry). On Shell exit it returns to previous;
  if Shell crashes unexpectedly, it returns on next login. Disable genie: `genio=0` in
  `%APPDATA%\Shell\ajustes.txt`.

## Boot Screen (src/shell/boot.cpp)

- Black screen with the Apple logo and Mac progress bar (no "About N minutes remaining" text, no sound),
  on all monitors (logo and bar only on primary). Measurements from a Sonoma boot video and a MacBook photo: logo ~96 pt, bar 220 × 6 pt with rounded corners, dark gray track, white on top.
- **Not the Windows boot**: firmware logo and spinning dots continue (changing them would require modifying
  boot files). The screen appears when Shell opens **up to 2 min after login** (counts from session's
  `sihost.exe` start); manually restarting Shell shows nothing.
- Real progress: Shell parts created → Explorer ready → startup apps (waits for CPU below 35% for 1.5s, max 12s). Minimum 3s, maximum 25s. At end, logo and bar disappear, screen goes black briefly and fades revealing desktop. Click exits immediately. Pointer hides over it.
- **Disabled by default** (since 11/09/2026): user wants the Apple logo only on Windows boot (HackBGRT, below),
  not on login or after. Enable: `boot=1` in `%APPDATA%\Shell\ajustes.txt` (only right after login) or
  `boot=always` (even when Shell is restarted). A `boot=0` written by Claude's terminal fell into the virtualized
  `%APPDATA%` copy and Shell didn't see it; that's why it became default in code.
- **Preview** without reboot: `bin\SequoiaShell.exe --testar-boot` (just the screen, ~6s; doesn't affect running Shell).
- **Apple on Windows boot (applied 11/07/2026, at user's request)**: HackBGRT 2.6.0
  (github.com/Metabolix/HackBGRT) replaces firmware logo (BGRT) with centered white Apple on black, with progress bar
  below (image `maca.bmp` 231×314: Apple 84×100 centered, bar 229×6 at 151 px below, ~12% full). The bar
  is **static**: Windows boot image is static and nothing but the dots can animate there. Firmware doesn't
  report resolution (GOP), so HackBGRT calculates for 1024×768 and Windows centers.
  Installed with `setup.exe batch install enable-bcdedit`: "HackBGRT" boot entry before Windows Boot
  Manager, files in `\EFI\HackBGRT` of EFI partition; Windows loader wasn't overwritten.
  Secure Boot and BitLocker were off. Copy of installer and image: `%APPDATA%\Shell\HackBGRT`.
  - Spinning dots were hidden with `bcdedit /set {globalsettings} custom:16000069 true`
    (appears as `nobootuxprogress`). The previous `bootuxdisabled` was removed, because it would hide the Apple.
  - ASUS logo still flashes briefly before (comes from firmware). Windows update may restore the
    loader: just reinstall. May affect PIN (TPM) and anti-cheat (Vanguard/EAC); if PIN fails, sign in with
    password and "I forgot my PIN".
  - **Undo** (Admin Prompt): `%APPDATA%\Shell\HackBGRT\setup.exe batch uninstall` and
    `bcdedit /deletevalue {globalsettings} custom:16000069`. If PC won't boot, choose "Windows Boot Manager" in
    motherboard boot menu (F8 on ASUS) and uninstall.
  - Copy of boot config before everything: `%APPDATA%\Shell\bcd-backup-antes-bootux`.

## Lock Screen (src/shell/bloqueio.cpp)

- Win+L, "Lock Screen" in Apple menu, and screen turning off/sleep show the Sequoia lock screen
  (measured from reference video): desktop wallpaper on all monitors, large date and clock with
  vibration (text painted with own wallpaper blurred and lightened), Windows account photo and name,
  "Enter Password" field that shakes on wrong password, input source, and power button
  (Sleep / Restart… / Shut Down…) in corner. Enter with empty field uses Windows Hello (PIN/face/fingerprint).
- **Custom lock screen password** (optional): `Shell.exe --senha-bloqueio` sets a password just for this screen (the
  Windows account password doesn't change). Only the PBKDF2-SHA256 hash with salt goes to `%APPDATA%\Shell\bloqueio-senha.txt`;
  deleting this file (or "Use Windows password" in the same window) reverts to account password.
- Shortcuts: Win+L (with policy below) and Ctrl+Win+Q (Mac's Control+Command+Q, always works).
- Without custom password, password is verified with `LogonUserW` (interactive logon, local or Microsoft account) in a thread; never
  stored and copy is zeroed. Errors that aren't "wrong password" (e.g., expired password, denied logon type)
  **don't unlock** (issue #78): screen shows error, offers Windows Hello, and logs to `bin\shell.log`; the exit is
  Ctrl+Alt+Del → Lock (below). After 3 wrong passwords screen waits
  1 min (4: 5 min; 5+: 15 min), to avoid triggering Windows account lockout (10 attempts).
- **Emergency exits** (none leave session open):
  - Ctrl+Alt+Del → Lock → unlock with Windows PIN/password: on return, our screen disappears automatically.
  - Ctrl+Alt+Shift+F12 (exit Shell) or Shell crashing with screen locked: Windows is actually locked
    (`LockWorkStation`). A watchdog in another process (`Shell.exe --vigia <pid>`) does the same if Shell is
    killed forcefully (e.g., Task Manager via Ctrl+Alt+Del).
- With screen locked, keyboard hook blocks Win, Alt+Tab, Alt+Esc, Alt+F4, Ctrl+Esc, and Ctrl+Shift+Esc.
  Ctrl+Alt+Del can't be blocked in user mode (it's the exit above). No policies, registry, or real Windows
  lock screen settings are changed.
- **Win+L**: Windows handles the shortcut before any keyboard hook, so it only reaches Shell with the
  policy `DisableLockWorkstation=1` in `HKCU\Software\Microsoft\Windows\CurrentVersion\Policies\System`.
  Shell tries to enable it on open and disable on exit (also via watchdog), but this key only accepts writes
  from admin: on a standard account the write fails (`bloqueio: ... ERROR enabling` in shell.log) and Win+L
  keeps using Windows screen. On this PC it was enabled by admin on 11/07/2026 (user request): stays permanent (Shell can't
  delete it): without Shell Win+L does nothing, "Lock" disappears from Ctrl+Alt+Del, and secure lock
  starts disconnecting the session (`WTSDisconnectSession`: Windows login screen, returns with PIN). Undo (admin):
  `reg delete "HKCU\Software\Microsoft\Windows\CurrentVersion\Policies\System" /v DisableLockWorkstation /f`.
  `bloqueio_winl=0` makes Shell not even try. Requires Windows key hook (`tecla_windows_launchpad=1`).
- Settings in `%APPDATA%\Shell\ajustes.txt`:
  - `bloqueio=0` disables: Win+L and "Lock Screen" go back to Windows lock.
  - `bloqueio_ao_apagar=0`: don't lock when screen turns off or PC sleeps (default: locks, like Mac).
    If Windows also asks for login on wake, unlocking there already removes ours.
  - `bloqueio_desfoque=1`: blurred wallpaper (Sequoia video shows sharp, which is default).
- Tests without locking anything: `Shell.exe --testar-bloqueio` (screen for ~3.5s, shakes on its own, doesn't verify
  password) and `Shell.exe --bloqueio-png output.png 1920 1080 <phase 1-3> <ms> [shake_ms] [n_dots]` (image).
- Limits: photo comes from `HKLM\...\AccountPicture\Users\<SID>` (no photo: monogram); no Wi-Fi in corner
  (video only shows input source and power; battery appears on laptops). Windows Hello window is system's,
  not Mac look. If your account only signs in with PIN and Microsoft account password was never typed
  on this PC, `LogonUserW` may reject the password: use Windows Hello (Enter) or the Ctrl+Alt+Del exit.

## Automatic Shell Startup

The Shell starts automatically on Windows login via the `ShellProprio` entry in `HKCU\Software\Microsoft\Windows\CurrentVersion\Run` (value: path to `bin\Shell.exe`), created on 11/07/2026.
To undo: `Remove-ItemProperty HKCU:\Software\Microsoft\Windows\CurrentVersion\Run -Name ShellProprio`.


### Windows Lock Screen with Sequoia Look (Windhawk Mod)

- Folder `docs/windhawk/bloqueio-sequoia/`: local `sequoia-lockscreen` Windhawk mod for `LockApp.exe` (the
  Windows clock screen, runs in user account). It's Windows 11 Settings Styler (m417z, GPLv3) with the
  target changed to LockApp and no statistics counter (no network access). The password/PIN field
  (`LogonUI.exe`, system) remains Windows.
- Styles (`estilos.py` → `sequoia-lockscreen.reg`): clock and date in SF Pro Display Semibold (133/28), date
  above clock, widgets/weather/"Learn more"/search/status icons hidden, no background dimming.
  Element names (`TimeText`, `DateText`, `TimeAndDatePanel`...) were read from `MainPage.xbf` inside
  LockApp's `resources.pri`; some types are guessed (one rule per probable type). Fine positions
  (how much date rises/clock drops) need testing with locked screen and adjustment.
- Background: Windows lock screen image was replaced (API `LockScreen.SetImageFileAsync`, same as
  Settings) with `icones/bloqueio/sequoia-floresta.jpg`. Before it was `C:\Windows\Web\Screen\img100.jpg`
  (with Windows Spotlight on). Revert: Settings > Personalization > Lock screen.
- Install/update (admin): `python estilos.py <name>.dll` (no admin) then
  `instalar.ps1` as admin. Disable: `desligar.ps1` as admin, or disable mod in Windhawk window. Recompile dll: `compilar.cmd` (Windhawk's own clang++, a few minutes).
