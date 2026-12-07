# Complete Project Briefing (mandatory reference for any agent)

Updated 2026-11-11. Read entirely before changing anything. When this document and code
diverge, code wins; correct the document. Supporting docs: `docs/dock-e-barra-de-menus.md`,
`docs/sem-explorer.md`, `docs/problemas-conhecidos.md`, `docs/pendencias.md`, `docs/estudo-bandeja.md`,
`docs/registro-mudancas.txt` (everything that changed in the system).

---

## 1. What It Is

A "macOS on top of Windows 11": a custom shell in **C++ Win32 + Direct2D/DirectWrite +
DirectComposition / Windows.UI.Composition**, no frameworks, that replaces the Windows experience
(taskbar, Start, Explorer, menus, dialogs, lock screen) with the look and behavior of
**macOS Sequoia** and, with theme enabled, **macOS 26 Tahoe (Liquid Glass)**. Windows kernel, drivers and apps
stay the same.

Quality goal: **match the Mac** (measurements, curves, timings, pt-BR text), fluid
(at screen refresh rate, here 174 Hz) and reversible.

---

## 2. User Rules (Non-Negotiable)

1. **Always respond in Portuguese (pt-BR).** UI text in pt-BR, with English translation
   (section 7.4).
2. **Always reversible.** Every system change has an "undo" and is logged in
   `docs/registro-mudancas.txt` (date, what, old value, how to undo).
3. **Don't edit system files** on real PC (System32, imageres.dll etc.). Only registry (preferably
   HKCU) and own files. In **test VM** it's allowed (that's what it's for).
4. **Warn before any irreversible action** (shell registry, remove files, policies) and
   wait for OK.
5. **Don't register Shell as Windows shell** on real PC at this stage (HKLM/HKCU Winlogon Shell).
6. **Don't commit** unless user asks. No push.
7. **Can restart Shell without asking** (section 4.3), but **never** without the new executable existing.
8. **Don't close user's apps without asking.** Killing process requires OK every time.
   Closing windows the agent itself opened for testing (WM_CLOSE) is allowed.
9. **Avoid input simulation** (SendInput, keybd_event, mouse_event) on real PC. Direct messages
   to our own apps' windows (e.g. WM_MOUSEWHEEL to measure) are acceptable. In VM, Hyper-V's
   virtual keyboard and mouse can be used (section 10.3).
10. **Never repeat macosicons API key** (`%APPDATA%\Shell\macosicons.txt`).
11. **Never type user's Microsoft account passwords/PINs**; they type them. VM test credentials
    stay in `docs/vm-authux.txt` (don't repeat in conversation).
12. Secure Boot stays **off** on purpose (AudioCore driver uses `testsigning`); TPM stays on.
    Windows is **pinned to 25H2 / build 26200** by policy (`tools/travar-atualizacoes.ps1`).
13. Things that look weird but are user's: `version.dll` unsigned in Ableton (own mod),
    Insightful/Workpuls agent (work). Don't treat as malware.

---

## 3. Environment

- Windows 11 Pro 25H2, build 26200.9711. Monitor 3440×1440 at **174 Hz** (RTX 3070 Ti).
- Visual Studio Build Tools 2022 (MSVC v143), Windows SDK 10.0.26100.0, C++20.
- **Claude runs in an MSIX container**: HKCU and `%APPDATA%` it sees may be a **virtualized copy**.
  To read/write real registry and AppData, or to open programs "for real", launch via WMI:
  `Invoke-CimMethod -ClassName Win32_Process -MethodName Create -Arguments @{ CommandLine = '...' }`.
  Programs opened directly by Claude write settings to a copy Shell doesn't see.
- `DllImport` in PowerShell with `CharSet = CharSet.Unicode`.
- Windows PowerShell 5.1 `.ps1` scripts **with UTF-8 BOM** (without BOM accents break).
  `ajustes.txt` is UTF-8 with BOM.
- Explorer stays running "in background" (`explorer=fundo`): Store (UWP) apps need it. Never cycle
  Explorer on and off.

---

## 4. Build, Install in Place and Restart

### 4.1 Build
`build.cmd [target]` at root. Targets: (empty = all), `shell`, `finder`, `ajustes`, `monitor`, `terminal`,
`calculadora`, `notas`, `captura`, `menu` (MenuTeste bench), `titulos` (WacOSTitleBars.exe; also in `janelas`), `janelas` (SequoiaWindow.dll 64/32 +
32-bit host), `dialogo` (DialogoMac.dll), `bandeja`. The "all" build **does not** include `janelas` nor `dialogo`.
Icon and description for each exe: `tools/recursos.ps1` (generated at build).
Flags: `/O2 /W3 /std:c++20 /utf-8 /DUNICODE`. No MSBuild, no .vcxproj.

### 4.2 Before Building
1. Check if `cl.exe`/`link.exe` are running (another session may be building; shell PDB conflicts).
2. Executables in use can't be overwritten: **move** the exe in use to
   `%LOCALAPPDATA%\SequoiaBinariosAntigos\<name>-<date>.exe` before build (Windows allows renaming
   file in use). Only move what's locked. If you move something the target doesn't rebuild (e.g. 32-bit host
   in "all" build), put the copy back.

### 4.3 Restart Shell
`PostMessage(FindWindowW(L"ShellMensagens"), RegisterWindowMessageW(L"ShellReiniciar"))`.
**Only after confirming `bin\SequoiaShell.exe` exists.** If Shell died and no exe, restore
previous version from `SequoiaBinariosAntigos` and open via WMI (section 3).
Finder keeps a **reserve** hidden (window `ArquivosJanela` with title `\u200BArquivosReserva`)
of old exe: after rebuilding Finder, send `WM_CLOSE` to it; Shell opens another (`finder_reserva`).

### 4.4 Install Package
`tools/empacotar.ps1` (run via WMI to get real settings/fonts/cursor) generates
`dist/SequoiaShell-YYYY-MM-DD.zip`: `bin` (only production exes/dlls), `icones`, `sons`, `fontes` SF,
`cursor`, `ajustes`, `tools` (system icons and dialog) and `instalador/*`.
`instalador/instalar.ps1` installs to `%LOCALAPPDATA%\Programs\SequoiaShell` (no admin),
asks: Mac cursor, Mac Open/Save, Mac icons on Windows (HKCU and optionally HKLM/desktop.ini),
auto-start (scheduled task `SequoiaShell`), open now. `desinstalar.ps1` undoes everything via
`instalacao.log`. **Outside package:** logon screen swap (AuthUX, section 12).

---

## 5. Programs (bin\)

| Exe / DLL | Source | What It Is |
|---|---|---|
| `SequoiaShell.exe` | `src/shell` (46 files, ~27k lines) | menu bar, Dock, Launchpad, Spotlight, Control Center, Notifications, Mission Control, desktop, widgets, lock, Alt+Tab, genie, etc. |
| `SequoiaFinder.exe` | `src/finder` | Finder: icons/list/columns/gallery, tabs, Quick Look, tags, search, Get Info, Open/Save |
| `SequoiaSettings.exe` | `src/ajustes` | System Settings (Sequoia), changes Windows for real |
| `SequoiaActivityMonitor.exe` | `src/monitor` | Activity Monitor |
| `SequoiaTerminal.exe` | `src/terminal` | Terminal (PowerShell and cmd) |
| `SequoiaCalculator.exe` | `src/calculadora` | Calculator (Basic/Scientific/Programmer) |
| `SequoiaNotes.exe` | `src/notas` | Notes (rich text, `%APPDATA%\Shell\Notas`) |
| `SequoiaScreenshot.exe` | `src/captura` | Screenshot (Win+Shift+3/4/5) |
| `WacOSWindow.dll` / `WacOSWindow32.dll` | `src/janelas` | Mac title bar and controls on other apps' windows (64-bit hook by Shell; 32-bit by own DLL inside Windows' 32-bit rundll32, entry WacOSHost) |
| `WacOSTitleBars.exe` | `src/titulos` + `src/shell/janelas.cpp` | only Mac title bars, no Shell (`--sair` turns off; Shell closes and takes over). Apps without own buttons (app2d.h, Preview) load `WacOSWindow.dll` themselves (`src/comum/barra_mac.h`, entry `WacOSPropria`); Shell doesn't hook exe with "wacos" in name |
| `DialogoMac.dll` / `DialogoMac32.dll` | `src/dialogo` | replaces IFileOpenDialog/IFileSaveDialog with Finder (HKCU CLSID, `tools/dialogo-ligar.ps1`) |
| `ferramentas\MenuTeste.exe` | `src/tools/menu_teste.cpp` | context menu bench (`--dump`, `--demo`, `--demo <folder> --hot`) |

Old names (Shell.exe, Arquivos.exe, Ajustes.exe, MacJanela.dll...) only appear in `src/comum/nomes.h`
to recognize old processes. Always use `EXE_*` macros.

### 5.1 Shell Modules (src/shell)
abrir (window open animation, 180ms, DWM thumbnail), alertas (Explorer confirmations as Mac alert),
ampliar (green button zoom and animated close), anim (high-precision clock, macOS curves and springs),
apps (Dock: fixed in dock.txt, open, recent), atalhos (app tasks in Dock menu),
backdrop (glass: Composition + **real glass** via window capture), bloqueio (own lock screen),
boot (boot screen), cantos (Hot Corners), central (Control Center + Edit Controls),
dialogs (Open/Save replaced externally), dock, foto/fotogpu (window snapshots), genio (genie effect),
indice (Spotlight file index), instalados (app list), jogo (Game Mode: game in front turns off real glass, position/mouse hooks, Hot Corners and index; `modo_jogo`, `jogos.txt`), janelas (applies SequoiaWindow.dll),
launchpad (Launchpad/Tahoe Apps), leve (lightweight mode: weak PC or battery → no real glass, cheap frosted, ~60fps), limites (bar and Dock are window bounds), liquid (Tahoe drawing),
menubar, menus (apps' Win32 menus drawn in Mac look, no DLL injection), mesa (wallpaper and icons, no
Explorer), mesas (virtual desktops), missioncontrol (Mission Control and Exposé), notarapida, notificacoes,
pastas (replaces Explorer folder windows with Finder), pilhas (Dock Stacks), ponteiro (shake to locate),
progresso (Mac-style copy/delete), revelar (click wallpaper shows desktop),
seletor (Cmd+Tab on Alt+Tab), sobre (About This Mac), som (sound menu), sombras (Mac shadow on Chromium/Store apps),
spotlight, tray (own tray), ui (common drawing + FrameClock), verde (green button menu), widgets (desktop widgets).

### 5.2 Shared Code
- `src/menu/context_menu.cpp/.h`: **own context menu** over real Windows extensions
  (`IContextMenu` → reads HMENU → draws in Mac look, glass via Composition on Tahoe). Used by all
  apps. API: `ctxmenu::Init`, `Show`, `ShowItems`, `Warmup`, `WarmupAsync`, `Close`, `IsOpen`.
- `src/comum/`: `nomes.h` (exes), `idioma.h` + `idioma_en.inc` (translation), `vidro.h` (Liquid Glass border:
  `vidro::Borda`, `vidro::Gosma`), `sombra.h` (Mac large shadow), `ampliacao.h` (animated open/close
  by Shell for any of our apps), `simbolos.h` (SF Symbols in Direct2D).
- `src/finder/gfx.cpp, shadow.cpp, textfield.cpp, tahoe.cpp` reused by Settings, Monitor and Notes.

---

## 6. Visual Reference (Don't Deviate)

- **Font:** SF Pro Text/Display/Rounded/Mono if installed; else Inter; else Segoe UI Variable. Text
  in Regular with SF Pro; Medium with Inter. Font not in repo (Apple license; package includes
  for personal use).
- **Icons:** `icones/sequoia`, `icones/tahoe`, `icones/tahoe-macosicons`, `icones/simbolos` (SF Symbols in
  SVG), `icones/bloqueio`, `icones/extra`. Windows system icons swapped by `tools/icones-sistema*.ps1`
  (.ico in `bin/icones-sistema`, generated by `tools/icones-sistema.py`).
- **Menu bar:** 24pt, SF Pro 13pt, app name bold, rounded highlight (radius 4pt);
  on Tahoe, glass capsule on open panel item.
- **Dock:** icon 48pt, magnification up to 128pt (off by default), 4pt dot, label on hover,
  bounce on open. Order: Finder · fixed · | · open/recent · | · Downloads · Trash.
- **Tahoe Theme (Liquid Glass)** (`liquid_glass=1`): clear glass with lens (refraction via Snell's Law),
  specular border (`vidro::Borda`), metaballs in Spotlight (`vidro::Gosma`). Context menus: glass
  **tinted and much less transparent**. Control Center: only blur (no dark veil), clear glass modules.
- **Mac OS X Leopard Theme** (`leopard=1` without `liquid_glass`): Sequoia underneath and, on top, 2007 Aqua —
  22pt clear translucent menu bar (Lucida, graphite apple) and blue highlight; white menus with blue highlight edge-to-edge (`menubar.cpp`), Dock as glass shelf in perspective with reflection and blue light of open app (`dock.cpp`, no background glass), gel buttons (`semaforo::DrawGel`) and gray metal of "unified" windows (`comum/leopard.h`: window DLL, Finder, Settings).
  Finder and Settings stay always light (10.5 had no dark mode). Icons in `icones\leopard`
  (`tools/icones-leopard.py`, from user's "Leopard Icons" pack; missing comes from Sequoia). Aurora wallpaper
  is just suggestion (button in Appearance); switching theme never changes wallpaper.
  Cursor: on entering Leopard Shell applies "Mac OS X Leopard" scheme in HKCU (classic arrow and colored pinwheel; `cursor\Leopard`, `tools/cursor-leopard.py`) and saves previous in `%APPDATA%\Shell\cursor-antes.txt`,
  which returns on leaving theme (`ponteiro::TemaLeopard`). Finder: 55px bar (title centered on 22 line,
  buttons with metallic frame), blue folders from pack, blue gradient selection and Aqua scrollbar. Settings:
  Aqua gel checkboxes, popups and buttons, gray 232 background. Measurements from 10.5 captures at 1x.
  User rule: Leopard has OWN drawing (nothing reused from other themes). Pieces:
  Settings = 10.5 System Preferences (`RenderLeopard` in `ajustes/main.cpp`: no sidebar, "Show All"
  in category bands with icons `icones\leopard\pref <id>.png`, form panels with label on right);
  own Appearance (`AparenciaLeopard`: Blue/Graphite, Accent color, translucent menu bar); Finder = 55px bar with ◀▶/arrange/modes/gear/search, sidebar FAVORITES/DEVICES/SHARED/SEARCH BY
  (`search::Smart` in index), Cover Flow (4th view: list + 3D perspective covers with reflection, `DrawCoverFlow`),
  Quick Look in dark HUD; Shell = Spotlight stuck on magnifier (`spotlight.cpp PaintLeopard`), Exposé without
  Desktops bar, 10.5 alerts (`alertas.cpp`), About This Mac 10.5 (real PC data), Stack in dark Grid and Applications
  folder to right of Dock opening as stack (`pilhas::ShowApps`, Start Menu shortcuts), desktop Quick Look
  in HUD. Icons for apps without pack equivalent: modern icon "aquified" (`tools/aqua_icone.py`).
  Test without clicking: `ShellAbrirPainel` 2 Exposé, 7 Spotlight, 8 About, 11 Quick Look, 12 Applications stack.
- **Real Glass** (`vidro_real=1`): glass background assembled from windows behind (Windows window capture),
  so pieces appear in recordings. Draws only piece areas and only reassembles when **changed region** of a frame
  (Windows 11 24H2, `DirtyRegionMode::ReportOnly`) passes behind a piece.
- **Animations (reference timings):** open window 180ms (grows 94% to 100% with fade);
  menu fade-out 160ms; selected item flash 2×50ms; thumbnails enter with 150ms fade;
  Launchpad 220ms with spring; Spotlight with agile spring (96%→100%). Curves and springs in `src/shell/anim.cpp`.
  Context menu **opens instant** (like Mac) and only disappears with fade.
- **Text:** macOS names and order in pt-BR (e.g. "Ajustes do Sistema", "Obter Informações",
  "Mover para a Lixeira").

---

## 7. Configuration and Inter-Process Communication

### 7.1 Settings
File `%APPDATA%\Shell\ajustes.txt` (UTF-8 with BOM, `key=value`). Read: `shell::Setting(L"key",
L"default")`. After writing, notify with message `ShellAjustesMudaram` (broadcast). To write from
outside container: `bin/icones-sistema/ajuste.ps1` launched via WMI.

Keys (default): `ajustes_pagina=geral` `ampliacao=0` `ampliacao_tamanho=128` `animar_abertura=1`
`animar_janelas=1` `animar_paineis=1` `aparencia_auto` `apps_ordem` `atalhos_mac=1` `banners_mac=1`
`barra_bateria=1` `barra_bluetooth=1` `barra_fundo=1` `barra_icones` `barra_icones_todos=0` `barra_som=1`
`barra_spotlight=1` `barra_teclado=1` `barra_wifi=1` `bloqueio=1` `bloqueio_ao_apagar=1` `bloqueio_desfoque=0`
`bloqueio_winl=1` `boot=0` `canto_nota_rapida=1` `central_veu=1` `chromium_sem_oclusao=1`
`clique_mostra_mesa=1` `destaque=azul` `dialogo_por_fora=1` `dock_clique_oculta=1` `estilo_icones=padrao`
(padrao/escuro/transparente/tingido) `explorer` (1 / 0 / fundo) `finder_padrao=1` `finder_reserva=1`
`genio=1` `genio_motor=composicao` `idioma=pt` (pt/en) `indicadores=1` `janelas_mac=1`
`launchpad_motor=composicao` `launchpad_ocultos` `leopard` (Mac OS X Leopard theme; only works with `liquid_glass=0`) `limitar_janelas=1` `liquid_estilo=nitido`
`liquid_glass` `liquid_refracao=0.6` `mc_motor=composicao` `menus_do_windows=1` `menus_fade=1` `modo_leve=auto` (auto/1/0: leve.cpp) `ocultar=0`
`pilha_ordem=adicao` `pilha_ver=auto` `pilhas=1` `progresso_mac=1` `pulo_notificacao=1`
`reduzir_transparencia=0` `relogio_curto=0` `revelar_motor=composicao` `sacudir_ponteiro=1` `sombras_mac=1`
`spotlight_google=1` `tamanho=48` `tecla_windows_launchpad=1` `tema=auto` `vidro_real=1` `vidro_tinta=0.5`
`volume_mac=1` `cc_layout` (Control Center order) and `widget.*`.
Customization (empty = Mac default): `dock_espaco` `dock_margem` `dock_raio` (0-100) `dock_cor` (auto/clara/escura/destaque)
`dock_opacidade` (0-100) `dock_posicao=baixo` (esquerda/direita; Leopard always bottom) `dock_launchpad=1` `dock_separador=1` `dock_rotulos=1` `dock_indicador=ponto` (ou traco)
`mesa_icone_tamanho=64` `mesa_espaco=0` `mesa_texto=12` `notif_duracao=5`; custom app icons in `%APPDATA%\Shell\icones-dock`
(PNG named after .exe or app; also right-click Dock/Launchpad > Change Icon…, `apps::ChooseIcon`, notification `ShellIconeMudou`). Who gets window DLL (and who never gets it: games/anti-cheat): `src/comum/jogos.h`.
Other files in `%APPDATA%\Shell`: `dock.txt`, `mesa.txt` (positions), `dialogo.txt` (programs using Mac Open/Save; `*` = all), `janelas-excluidas.txt`, `Notas\`. Finder: `%APPDATA%\Arquivos\`
(`favoritos.txt`, `etiquetas.txt`, `padrao-backup.txt`).

### 7.2 Registered Messages (RegisterWindowMessageW)
`ShellReiniciar`, `ShellAjustesMudaram`, `ShellAbrirCentral`, `ShellAbrirNotificacoes`,
`ShellAbrirSpotlight`, `ShellBloquearTela`, `ShellMenuVerde`, `ShellJanelaAbrir`, `ShellJanelaFechar`,
`ShellAmpliarFoto`, `ShellAmpliarPronto`, `ShellCapturaVisivel`, `ShellVidroFoto` (glass diagnostics),
`MacJanelaAbriu`, `MacJanelaAmpliar`, `MacJanelaDesfazer`, `MacJanelaMostrar`, `MacJanelaMover`,
`SequoiaCaptura`, plus Windows `SHELLHOOK` and `TaskbarCreated`. Shell message window class:
`ShellMensagens`.

### 7.3 Global Shortcuts (Shell Keyboard Hook)
Win → Launchpad; Win+Space → Spotlight; Win+Tab / Ctrl+Win+↑ → Mission Control; Ctrl+Win+↓ → App Exposé; Win+Q/H/W (atalhos_mac); Win+E → Finder; Win+L → our lock screen when possible; Alt+Tab →
app switcher; Win+Shift+3/4/5 → Screenshot; exit Shell Ctrl+Alt+Shift+F12; emergency (restores Explorer) Ctrl+Alt+Shift+F11.

### 7.4 Translation
`idioma::Tr(L"pt text")` in all visible text; pairs in `src/comum/idioma_en.inc`
(`{ L"pt", L"en" },`). Every new text needs English pair.
Languages (`idioma=<code>` in ajustes.txt, Settings > General > Language): pt, en (default), es, fr, de, it, ja,
zh (simplified Chinese), ko, ru, pl, tr. One dictionary per language, `idioma_<code>.inc`, with same
Portuguese keys as `idioma_en.inc`; missing in a language falls back to English. `idioma::Code()`/`Locale()`
give code and locale (for APIs and DirectWrite); `idioma::En()`/`Pt()` remain. Dates and month/day names:
`idioma::Date(st, D_...)`, `DateTime`, `MonthName`, `DayName` (Windows format in chosen locale), never
`"%d de %ls"` nor fixed month tables. `python tools/idioma-conferir.py` lists missing keys per language
(new text: put in en and, if possible, others).

---

## 8. Windows Integration (What Exists and How)

- **No Explorer / own desktop**: see `docs/sem-explorer.md` (modes `explorer=1/0/fundo`).
- **Folders opened by other apps** (`pastas.cpp`): Shell grabs Explorer's `CabinetWClass` window
  **at birth** (EVENT_OBJECT_CREATE), makes it invisible (alpha layer 0) and off-screen, reads folder and selection
  (IShellWindows), opens Finder in its place and **only closes Explorer after Finder took focus**
  (otherwise focus returns to requester and Finder stays behind). Finder still defends for 3s (`T_FRENTE`)
  if another window takes focus without click/key.
- **Finder as default** (`finder/padrao.cpp`): only `.zip` (verb in CompressedFolder) and Win+E (HKCU),
  backup in `%APPDATA%\Arquivos\padrao-backup.txt`. Common folders go via `pastas.cpp`.
- **Mac Open/Save**: `DialogoMac.dll` registered in HKCU (64 and 32-bit) + fallback "external"
  (`dialogs.cpp`, `dialogo_por_fora`).
- **Mac title bar on other apps**: `SequoiaWindow.dll` via hook (64-bit) and 32-bit host; Chromium/Store apps get only shadow (`sombras.cpp`).
- **App menus** (`menus.cpp`): real Win32 menus drawn in Mac look, no DLL injection.
- **Windows icons swapped**: `tools/icones-sistema.ps1` (HKCU; backup `docs/backup-icones-sistema.json`;
  `-Desfazer`) and `tools/icones-sistema-extra.ps1` (desktop.ini of user folders + HKLM Shell Icons with
  admin; backups in `docs/`).
- **Own lock screen** (`bloqueio.cpp`): Windows Win+L can't be disabled without admin
  (`DisableLockWorkstation` is read-only for user), so Windows' still appears in some cases. Full Windows
  logon/lock screen swap is AuthUX work (section 12).
- **Updates**: pinned at 25H2 (`tools/travar-atualizacoes.ps1`, backup `docs/backup-atualizacoes.json`).

---

## 9. Performance and Fluidity Rules (Learned and Measured)

1. **Animation runs at screen refresh, never SetTimer.** `SetTimer` has ~15.6ms resolution (64Hz)
   and causes stutters on 174Hz screen. Use: `ui::FrameClock` (thread with `DwmFlush` + `ui::FrameAck`
   to not accumulate frames) in Shell; in Finder, animation step in `WM_PAINT` with `Present(1, 0)` and
   `Invalidate()` while there's movement; or Composition animations (run in DWM). Steps
   **by real time** (`QueryPerformanceCounter`), never "x% per tick".
   Measured: Finder scrolling from ~64 to 186 frames/s.
2. **Nothing heavy on UI thread.** Load menu extensions (`ctxmenu::WarmupAsync`), thumbnails
   (2-4 threads, most recent requests first), index and search go to threads.
3. **Preload what first click uses.** Menus: Shell preloads 3s after opening, Finder
   300ms after; menu glass (D3D/Composition) also created there. Cold menu: 500-750ms; preloaded:
   ~70ms.
4. **Never block waiting for exit animation.** Menu fade runs alone (`FadeOutAsync`), chosen action
   happens immediately and clicks pass through fading menu.
5. **Finder reserve**: a hidden process already ready; request arrives via `WM_COPYDATA`; window on screen
   in ~40-60ms and revealed in ~270ms. Finder notifies Shell to animate as soon as it draws
   (`ampliacao::Revelar`), without waiting for first paint.
6. **Idle must be idle.** Timers only exist while there's pending work; no re-reading lists 10×/s if
   Windows already notifies via events. Measured: idle Shell from ~6% to ~2% of one core.
7. **Screen GPU and lightweight hooks.** D3D device always via `gpu::CriarNaTela` (`src/comum/gpu.h`: GPU driving
   the monitor, not "default", which on hybrid laptop may be discrete); EVENT_OBJECT_LOCATIONCHANGE only via
   `jogo::GanchoPosicao` (one hook only); global hook thread calls `shell::ThreadDeGancho()`; `SetSetting` writes on thread.
8. **Measure before and after.** Logs already bring: `menu on screen in X ms`, `QueryContextMenu: X ms`,
   `open (reserve): ... X ms`, `folder: ... (N items, X ms)`, `scroll: N frames in X ms (F frames/s)`,
   `real glass: 10s: ... frames ... assemblies`.

---

## 10. Test and Verify

### 10.1 Logs (bin\)
`shell.log` (+ `shell-anterior.log`), `arquivos.log` (Finder), `dialogo.log`, `calculadora.log`,
`captura.log`, `monitor.log`, `notas*.log`, `terminal.log`, `ferramentas\menu-teste.log`.

### 10.2 Tools
- Menu without clicking: `bin\ferramentas\MenuTeste.exe --demo <folder> [--hot]` (opens menu of 1st line,
  measures and closes).
- Record screen to see flashes: `ffmpeg -f gdigrab -framerate 30 -t 5 -i desktop ...` and extract frames
  as mosaic (`-vf "select=...,tile=8x8"`).
- Measure Finder open: launch `SequoiaFinder.exe "<folder>"` and measure until new `ArquivosJanela`
  window is visible and uncloaked (`DWMWA_CLOAKED`).
- "Show in folder": `explorer.exe /select,"<file>"` and record foreground window every 15ms.
- Glass diagnostics: message `ShellVidroFoto` saves `bin\vidro-*.bmp`.

### 10.3 Test VM (Hyper-V `AuthUX-Teste`)
Windows 11 Pro en-US, Gen 2, vTPM, Secure Boot. Checkpoints: "before AuthUX",
"before Windows Mac". Tools (require UAC; launch via WMI):
`tools/vm-foto.ps1` (screen → `docs/vm-tela.png`), `tools/vm-digitar.ps1` (`-Text`, `-Enter`, `-Keys "9,13"`,
`-Combo "91,82"`, `-Click "x,y"`, `-Text CTRLALTDEL`), `tools/vm-enviar.ps1` (file from PC → VM, no
password), `tools/vm-authux.ps1`, `tools/vm-windows-mac*.ps1`, `tools/vm-resolucao.ps1`, `tools/vm-gpu-estado.ps1`.
Test account linked to Microsoft account: PowerShell Direct with local password **no longer works**;
use `vm-enviar.ps1` + Win+R. Don't reboot or logoff VM without telling user.

---

## 11. Checklist for Every Change

1. Read the file and its top comment (every .cpp explains the **why** of decisions; respect it).
2. Measure before, if performance.
3. Change in existing code style: comments in pt-BR explaining the **why**, names in pt-BR,
   `Log(L"...")` at important points, `Tr()` on all visible text + pair in `idioma_en.inc`.
4. Check `cl/link` running; move locked exes; build target; see `error`/`fatal`.
5. Confirm new exe exists; restart Shell (or close Finder reserve).
6. Verify for real (log, photo, recording, measurement). If couldn't verify, say so clearly.
7. Changed something in system? Log in `docs/registro-mudancas.txt` with undo.
8. Close test windows you opened. Don't commit.
9. Report in pt-BR: what changed, before/after numbers, what wasn't tested.

---

## 12. Windows Logon Screen (AuthUX) — VM Only

- Project `%USERPROFILE%\Documents\AuthUX` (fork of explorer7-team/AuthUX), `sdk/inc/version.h` with
  `CONSOLELOGON_FOR_GE` (builds 26100/26120/26200). Build: `MSBuild AuthUX.sln -p:Configuration=Release.GE
  -p:Platform=x64`.
- Installs by swapping 2 protected values: `HKLM\SOFTWARE\Microsoft\WindowsRuntime\ActivatableClassId\
  Windows.Internal.UI.Logon.Controller.LogonUX\DllPath` and `...LockScreenHost\DllPath` (defaults:
  `%SystemRoot%\system32\Windows.UI.Logon.dll` and `...\logoncontroller.dll`). Safe test: Ctrl+Alt+Del.
- Mac redesign: `AuthUX\mac\layout_mac.py`, `mac\gerar_recursos.py`, clock/blur/round avatar in
  `logonframe.cpp`/`usertileelement.cpp`; version with Windows.UI.Composition (glass pill, animations with
  own 60Hz clock). DirectUI rejects fully transparent BMP and premultiplies alpha itself
  (write alpha directly). Errors in `C:\Users\Public\AuthUX-mac.log` in VM.
- In VM working: Ctrl+Alt+Del, lock, unlock with password and Microsoft account PIN.
  Open: "Switch User" returns to locked account; "Welcome"/fade fixes on reboot still
  being tested. **None of this goes to real PC without explicit user OK.**

---

## 13. Pending (State 2026-11-11)

- Desktop Stacks (group desktop files by type).
- Open animation on 32-bit apps.
- Icons: .md and types without program still with generic icon; test HKLM `-Desfazer`.
- Verify every app in English (`idioma=en`) on screen.
- Downloads in Dock: "Display as Folder / Stack".
- From Tahoe video: folder color and emoji; Spotlight with mode name + "⌘4" and filter chips;
  icon style also in Launchpad/Spotlight/widgets; tint windows with wallpaper; larger
  corners.
- Menu bar ("replace Windows" session): Control Center still opens Windows quick settings
  in bottom corner; clock still doesn't open notifications.
- Regenerate package (the `dist\SequoiaShell-2026-11-11.zip` is before performance improvements).
- Clean `%LOCALAPPDATA%\SequoiaBinariosAntigos` (only with permission: deletes files).
- Known limitations: `docs/problemas-conhecidos.md`.
