# Native Version Ended (2026-11-12): What Stayed Good

User abandoned native version (Shell inside explorer.exe via MacBarra.dll) on 2026-11-12: on his PC the
mouse pointer disappeared with it installed (cause not investigated). He uninstalled via Desfazer.cmd and uses only
the version that doesn't touch Windows (`bin\SequoiaShell.exe`). **Do not resume native version without him asking.**

Deleted: `barra-nativa\`, `dist\SequoiaNativo-2026-11-12\`, `tools\vm-barra-dentro.ps1`,
`tools\vm-apps-dentro.ps1` and test VM. Native sources (no binaries) are in
`docs\nativo-fontes-2026-11-12.zip`. Full history in `docs\registro-mudancas.txt`.

## Changes That Remain in Code and Serve Normal Version

They're in `src\`, don't depend on native mode. **Check if already compiled in current `bin\`** before telling
user they're active: in this session they were only compiled inside MacBarra.dll and tested in VM.

- **Mac Alerts** (`src\shell\alertas.cpp`): common message boxes from any program (MessageBox with 1, 2 or
  3 buttons) become Mac alert with program's icon; response returns via original button id. In Tahoe theme the
  alert has new design (icon top-left, left-aligned text, stacked capsule buttons, radius
  26) and own shadow. Setting `alertas_mac`.
- **Progress Window** (`src\shell\progresso.cpp`): ignores Minimize/Maximize/Close buttons on bar when reading
  copy window (without this every copy looked like a "question").
- **Real Glass Without Capture** (`src\shell\backdrop.cpp`): where Windows refuses window capture (`rg::semCaptura`),
  falls back to frosted glass with piece's radius and color, instead of going all black.
- **Lock Screen Background in Settings** (`src\ajustes\paginas.cpp`, `lockbg`): pick image or video (validates H.264
  via Media Foundation); saves to `%APPDATA%\Shell\bloqueio\`. The part publishing to `C:\Windows\Web\Screen\macOS`
  was for AuthUX and requires admin.
- **Settings Opening ms-settings** (`src\ajustes\main.cpp`, `OpenUri`): uses ActivateForProtocol.
- **Restore Admin Window via Dock** (`shell::Restaurar` in `src\shell\shell.h`, used in dock.cpp,
  genio.cpp, apps.cpp, menubar.cpp): when ShowWindow is refused, requests SC_RESTORE via message.
- **Fullscreen Registration** (`src\shell\main.cpp`, `CheckFullscreen`): logs which window made Dock and menu bar
  disappear.
- **Finder Thumbnails** (`src\finder\thumbs.cpp`): detached threads so they don't crash host process on exit.
- **Corners by Theme** (`src\janelas\macjanela.cpp`): 16pt in Tahoe, 12pt in Sequoia (`TemaTahoe`).
- **Fonts** (`tools\vm-windows-mac-dentro.ps1`): no longer replaces Segoe UI Variable (broke Terminal and XAML apps).

## Only Exists in Native Mode (Disabled in Normal Version)

The `shell::nativo` sections in `src\shell` (main, menus, mesa, pastas, dialogs, tray...) and entire `src\shell\barras.cpp`
remained in code, inert. `barras.cpp` was mid-change on traffic light symbols (compiles, not
tested). Ideas worth porting to SequoiaWindow.dll if user asks:

- traffic lights **on tab line** of Chrome/Edge/Electron, with tabs starting after them (user liked
  visual result a lot; copy-shift implementation brought click, drag and pointer issues);
- never move user's pointer by code: he complained twice.

## Lessons

- User tests on real PC; what only exists there (Chrome without "search tabs" button, real mouse) doesn't show in VM.
- Confirmation prompts must appear on top of everything: a Read-Host in background console went unnoticed.
