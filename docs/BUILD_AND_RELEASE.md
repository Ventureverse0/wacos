# WacOS — Build and Release

> Engineered reference, written in English at the request of the project owner.
> Reconstructed from the actual build system in the repository (`build.cmd`,
> `tools\*.ps1`, `.github\workflows\build.yml`). Where a fact could not be
> verified from the source, it is marked **UNKNOWN**.
>
> Sources of truth (read these before changing anything):
> - [build.cmd](file:///e:/OS/WacOS/build.cmd) — the whole compile.
> - [empacotar.ps1](file:///e:/OS/WacOS/tools/empacotar.ps1) — the release package.
> - [build.yml](file:///e:/OS/WacOS/.github/workflows/build.yml) — CI.
> - [nomes.h](file:///e:/OS/WacOS/src/comum/nomes.h) — authoritative binary names.

---

## 1. Toolchain

| Item | Value |
|---|---|
| Language | C++20 (`/std:c++20`) |
| Compiler | MSVC `cl.exe` from Visual Studio 2022 **or** Build Tools 2022 (C++ workload) |
| Resource compiler | `rc.exe` |
| Build entry point | `build.cmd` (batch; no MSBuild, no `.sln`, no `.vcxproj`) |
| Linker | `link.exe`, `/SUBSYSTEM:WINDOWS /MANIFEST:EMBED` |
| Environment | `vcvars64.bat`, and `vcvarsall.bat x86` for the 32-bit DLLs |

`build.cmd` finds the toolchain like this:

1. `VSDIR = %ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools`.
2. If `vcvars64.bat` is missing there, it asks `%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe`
   for the newest install that has `Microsoft.VisualStudio.Component.VC.Tools.x86.x64`
   (this is the path used on the GitHub Actions runner, which has full VS, not Build Tools).
3. If still missing → prints "Visual Studio 2022 com C++ nao encontrado." and exits `1`.

### Base flags

```
CFLAGS = /nologo /EHsc /O2 /W3 /std:c++20 /utf-8 /DUNICODE /D_UNICODE /Fo:bin\obj\
LIBS   = user32 gdi32 ole32 oleaut32 shell32 shlwapi d2d1 dwrite dwmapi shcore uuid advapi32
LFLAGS = /link /SUBSYSTEM:WINDOWS /MANIFEST:EMBED <LIBS>
```

Objects go to `bin\obj\` (and `bin\obj32\` for 32-bit; targets with overlapping source names use
their own subfolders such as `bin\obj\shell\` and `bin\obj\notas\` so `main.obj` does not collide).

---

## 2. Pre-build resource generation

Before any compile, `build.cmd` runs two PowerShell steps:

1. `tools\versao.ps1` → writes `bin\versao.txt` (version label: last published build,
   commit, date). Failures here do **not** stop the build.
2. `tools\recursos.ps1 -Out bin\obj\res` → generates `.rc` sources containing the icon
   and the `VERSIONINFO` block for **26** names (WacOSShell, WacOSFinder, …,
   WacOSWindow, WacOSWindow32, WacOSGancho, WacOSGancho32). A failure here **does** stop
   the build (`|| exit /b 1`).

Then `rc.exe` compiles each generated `.rc` to `.res`, and the `.res` is linked into the
matching binary.

---

## 3. Build targets

`build.cmd` takes one optional argument. **No argument = build everything below.**

| Command | Produces | Notes |
|---|---|---|
| `build.cmd` | everything except `janelas`, `dialogo`, `bandeja` | compiles `context_menu.obj`, then MenuTeste, Finder, Settings, Monitor, Terminal, Calculator, Notes, Screenshot, Preview, the app bundle, Shell, and Setup |
| `build.cmd shell` | `WacOSShell.exe` (+ Setup) | the shell; the largest target |
| `build.cmd finder` | `WacOSFinder.exe` | Finder only |
| `build.cmd ajustes` | `WacOSSettings.exe` | System Settings |
| `build.cmd monitor` | `WacOSActivityMonitor.exe` | Activity Monitor |
| `build.cmd terminal` | `WacOSTerminal.exe` | Terminal (ConPTY) |
| `build.cmd calculadora` | `WacOSCalculator.exe` | |
| `build.cmd notas` | `WacOSNotes.exe` | uses `bin\obj\notas\` |
| `build.cmd captura` | `WacOSScreenshot.exe` | uses `bin\obj\captura\` |
| `build.cmd preview` | `WacOSPreview.exe` | uses `bin\obj\preview\` |
| `build.cmd apps` | Reminders, Calendar, TextEdit, Clock, Weather, Contacts, Photos, Time Machine, Music, QuickTime, Force Quit | one subfolder each under `bin\obj\` |
| `build.cmd menu` | `bin\ferramentas\MenuTeste.exe` only | the context-menu test bench |
| `build.cmd janelas` | `WacOSWindow.dll`, `WacOSGancho.dll` (x64) + `WacOSWindow32.dll`, `WacOSGancho32.dll` (x86) + calls `:titulos` | Mac title bars in other apps |
| `build.cmd titulos` | `WacOSTitleBars.exe` | title bars without the shell |
| `build.cmd setup` | `WacOSSetup.exe` | installer/updater/uninstaller |
| `build.cmd dialogo` | `DialogoMac.dll` (+ `bin\ferramentas\DialogoTeste.exe`) | Mac Open/Save panel |
| `build.cmd bandeja` | `bin\ferramentas\BandejaTeste.exe` | tray prototype |

> **Note on "everything":** the default build does **not** create the four title-bar DLLs,
> `WacOSTitleBars.exe`, `DialogoMac.dll` or `BandejaTeste.exe`. Those require
> `build.cmd janelas`, `build.cmd titulos`, `build.cmd dialogo` and `build.cmd bandeja`
> respectively. This is why a clean `bin\` right after `build.cmd` contains no `.dll`.
>
> The usage comment at `build.cmd:16` says `apps` builds only "Lembretes, Calendario e TextEdit";
> the code (`build.cmd:132-154`) builds eleven apps. Trust the code, not that comment.

### Live-wallpaper verification

After `build.cmd shell`, the built `bin\WacOSShell.exe` can verify a selected video without
starting or replacing the running desktop shell:

```powershell
.\bin\WacOSShell.exe --testar-papel "C:\path\to\wallpaper.mp4" "$env:TEMP\wacos-wallpaper-test.txt"
Get-Content -Encoding Unicode "$env:TEMP\wacos-wallpaper-test.txt"
```

Exit code `0` confirms Media Foundation opened the video, decoded a frame and rendered it to
an off-screen DIB; `1` reports a decode/render failure; `2` means invalid arguments; `3` means
the report could not be written. Remove the report after reviewing it. This check covers the
decoder and GDI frame-render path, not display-driver behavior or the complete interactive shell.

### Per-target special cases

- **Shell** is the only target built with debug info. Its translation units go to
  `bin\obj\shell\`, keeping its `main.obj` separate from Finder and other targets:
  `/Zi /Fd:bin\obj\shell.pdb … /DEBUG /OPT:REF /OPT:ICF /PDB:bin\obj\WacOSShell.pdb /PDBALTPATH:%_PDB%`.
  `/PDBALTPATH` strips the absolute path (which would leak the Windows account name) from the
  PDB reference kept inside the EXE. Extra libs: `version wlanapi powrprof propsys
  windowscodecs d3d11 dxgi dcomp dxguid`.
- **WacOSGancho / WacOSGancho32** are built standalone and **CRT-free**:
  `cl /O2 /W3 /GS- /Brepro /NODEFAULTLIB /ENTRY:DllMain …`. This fixed, deterministic loader is
  what Windows hooks; it loads the current `WacOSWindow*.dll` at runtime. The CRT was removed
  and `/Brepro` added so the same source always yields the same file, because a static-CRT
  build had been flagged by antivirus (Kaspersky, CrowdStrike) as a trojan false positive.
- The 32-bit DLLs are built after `call vcvarsall.bat x86`, output to `bin\obj32\`.

---

## 4. Build outputs (measured 2026-12-01)

After a clean `build.cmd` (no arguments) on this machine, `bin\` held 21 files. Sizes are from
that run; see [PERFORMANCE_BASELINE.md](file:///e:/OS/WacOS/docs/PERFORMANCE_BASELINE.md).

| Binary | KB |
|---|---|
| WacOSShell.exe | 5871.0 |
| WacOSSettings.exe | 3030.0 |
| WacOSFinder.exe | 2851.5 |
| WacOSNotes.exe | 2694.0 |
| WacOSActivityMonitor.exe | 2126.0 |
| WacOSCalculator.exe | 2119.0 |
| WacOSScreenshot.exe | 1986.5 |
| WacOSTextEdit.exe | 1979.0 |
| WacOSPhotos.exe | 1972.0 |
| WacOSPreview.exe | 1946.0 |
| WacOSCalendar.exe | 1944.0 |
| WacOSTerminal.exe | 1938.5 |
| WacOSContacts.exe | 1931.0 |
| WacOSWeather.exe | 1921.5 |
| WacOSMusic.exe | 1920.0 |
| WacOSClock.exe | 1912.0 |
| WacOSReminders.exe | 1911.5 |
| WacOSQuickTime.exe | 1867.5 |
| WacOSForceQuit.exe | 1860.5 |
| WacOSTimeMachine.exe | 1820.5 |
| WacOSSetup.exe | 428.0 |

`bin\ferramentas\` also receives `MenuTeste.exe` (and, when those targets are built,
`DialogoTeste.exe`, `BandejaTeste.exe`). Total `bin\` size after the default build: ≈ 45 MB
(mostly the ~1.8 MB per-binary floor from static linking plus WacOSShell's 5.9 MB).

---

## 5. Rebuild cascades (what a change forces)

Derived from the compile lines in `build.cmd`; see
[DEPENDENCY_MAP.md](file:///e:/OS/WacOS/docs/DEPENDENCY_MAP.md) for the full graph.

- Any header under `src\comum\*.h` → rebuilds essentially every target (it is included
  across the tree). This is the widest cascade.
- `src\menu\context_menu.cpp/.h` → `context_menu.obj` is linked into Shell, Finder, Settings,
  Monitor, Terminal, Calculator, Notes, Screenshot, TextEdit and the menu test bench, so those
  targets must be relinked.
- `src\finder\gfx.cpp`, `shadow.cpp`, `textfield.cpp`, `tahoe.cpp` → shared by Finder,
  Settings, Monitor and Notes; a change rebuilds all four.
- `src\shell\janelas.cpp` → shared by Shell and `WacOSTitleBars.exe`.
- The `.rc`/`.res` files in `bin\obj\res\` are regenerated on **every** invocation of
  `build.cmd` (via `tools\recursos.ps1`), so a build always touches them — this is expected,
  not an error.

There is **no incremental/dependency tracking**: `build.cmd` recompiles the listed sources
every time it runs. Building one named target avoids paying for the others.

---

## 6. Packaging a release

`tools\empacotar.ps1` assembles `dist\WacOS-<yyyy-MM-dd>.zip`. Two entry points exist:

- **`tools\empacotar.ps1`** — package only (local test package).
- **`tools\publicar.ps1`** — the real release: computes the next tag as `build-<highest existing build-N + 1>`
  (floor 17, because builds 1–16 were deleted on 2026-11-20), writes `bin\versao.txt` (version, commit,
  timestamp), optionally copies a Rust-beta `WacOSTroca.exe` into `bin\` and attaches `WacOS-Rust.zip`,
  runs `empacotar.ps1 -SemSistema -SemAjustes`, then `git push` + `gh release create` for
  `renzyxx/WacOS`. It must run from a normal user PowerShell on the author's PC because the SF fonts,
  macOS sounds and cursor are not in the repository.

```
powershell -NoProfile -ExecutionPolicy Bypass -File tools\empacotar.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File tools\publicar.ps1 [-Notas "<text>"] [-RustDist <dir>]
```

What it does (from the script):

- Creates `dist\WacOS\bin\` and copies only the **production** binaries into it (the `$progs`
  list: the shell, every app EXE, the title-bar DLLs, `DialogoMac*`, Gancho DLLs), plus
  `versao.txt`. Build tools, logs and `.run`/`.old` copies are excluded.
- Copies the undo/auxiliary scripts into `dist\WacOS\tools\` (`icones-sistema.ps1`,
  `icones-sistema-extra.ps1`, `dialogo-desligar.ps1`, `musica-registrar.ps1`,
  `quicktime-registrar.ps1`, `atualizar-github.ps1`, `baixar-apple.ps1`), and, unless
  `-SemSistema`, `dialogo-ligar.ps1` plus the system-icon pack.
- Copies `icones\`, `sons\`, the Leopard cursor (`cursor\Leopard` → `cursor-leopard\Leopard`),
  and the SF fonts installed on this PC.
- Switches: `-SemAjustes` (no local settings), `-SemSistema` (no Windows-modifying parts:
  injected Open/Save dialog and swapped system icons), `-Atualizacao` (update-only package:
  implies `-SemAjustes`, and drops fonts/cursor/local settings), `-Zip <path>` (custom name).

### Packaging blockers in the current tree (2026-12-01)

1. **`LICENSE` is missing and aborts packaging.** `empacotar.ps1` sets
   `$ErrorActionPreference = 'Stop'` at line 9 and at line 107 does
   `Copy-Item "$root\LICENSE" "$pkg\LICENSE.txt"`. The working tree has `LICENSE` deleted
   (`git status` shows `D LICENSE`), so `empacotar.ps1` — and therefore `publicar.ps1` — fails before
   creating the zip. Restore `LICENSE` from git history or add a valid one before releasing.
2. **`DialogoMac32.dll` is requested but never produced.** `empacotar.ps1` lists it in `$progs`
   (line 23) and `tools\dialogo-ligar.ps1` registers it under `WOW6432Node`, but `build.cmd dialogo`
   builds only the 64-bit `DialogoMac.dll`. The package step only prints `faltando: bin\DialogoMac32.dll`
   (line 28), so it does **not** abort — 32-bit apps simply keep the Windows dialog. Either add a
   32-bit build target or drop it from packaging and the registration script.
3. **`-SemSistema` strips both `DialogoMac*` files** (line 24). That is intentional for the public
   release built by `publicar.ps1`, which always passes `-SemSistema`; those builds never ship the
   Open/Save replacement.


The release `WacOSSetup.exe` (`src\setup\main.cpp`) is a single native app that installs,
updates, modifies and uninstalls. Install is **per-user**, no admin rights, into
`%LOCALAPPDATA%\Programs\WacOS`; everything it changes is logged in `instalacao.log` there.
It registers one sign-in scheduled task (Task Scheduler COM) and one entry under
Installed Apps (HKCU). Uninstall goes through Settings > Apps > WacOS, or `WacOSSetup.exe`
again.

### Setup CLI

```
WacOSSetup.exe                        install (or, if installed: update / modify / uninstall)
WacOSSetup.exe --atualizar            check GitHub for a new version and install it
WacOSSetup.exe --desinstalar          uninstall (used by Installed Apps)
WacOSSetup.exe --foto <folder>        render each screen to a PNG (light/dark), install nothing
WacOSSetup.exe --diagnostico <file>   query GitHub, download, check SHA-256, extract to temp
WacOSSetup.exe --teste <instalar|atualizar|desinstalar> <pkg>   headless run, no window (QA)
```

Two flags are **not** part of the setup CLI but are invoked on the shell by setup:
`WacOSShell.exe --desfazer-janelas` (give windows back their Windows look) and
`WacOSShell.exe --sair` (stop the running shell before replacing files). `src\setup\main.cpp:162`
holds the `--desfazer-janelas` key.

Update integrity: the package's SHA-256 is checked against the hash GitHub publishes
(`BCrypt`), the download uses `WinHTTP`, and API keys are sealed with DPAPI. The updater
replaces only programs, icons and sounds — user settings (`%APPDATA%\Shell`) are never
overwritten.

---

## 7. Continuous integration

`.github/workflows/build.yml` runs on GitHub Actions:

- Runner: `windows-2022`.
- Trigger: **push to `main`** and manual `workflow_dispatch` (there is no pull-request trigger).
- Steps, each failing fast:
  1. `build.cmd` — shell, Setup, Finder, MenuTeste and the app bundle.
  2. `build.cmd janelas` — the 32/64-bit title-bar DLLs (also builds `WacOSTitleBars.exe` via
     `:titulos`).
  3. `build.cmd dialogo` — `DialogoMac.dll` + `DialogoTeste.exe`.
  4. `build.cmd bandeja` — `BandejaTeste.exe`.
  5. `tools\verificar-binarios.ps1` — asserts all 30 expected outputs exist and are non-empty.
- It proves the tree compiles **every** target and that each expected binary was actually
  produced; it is a build smoke test, not a behavioral test. Releases are published from the
  author's PC with `tools\publicar.ps1` because the SF fonts, macOS sounds and cursor are not in
  the repository.

There are **no behavioral/unit tests** in the pipeline.

---

## 8. Verification and manual testing

There is **no unit-test framework**. Verification is manual, done after each change, and
recorded (in Portuguese) in [registro-mudancas.txt](file:///e:/OS/WacOS/docs/registro-mudancas.txt).
Available helpers:

- `tools\verificar-binarios.ps1` — after a full build, lists any missing artifact (exit 1);
  the same check CI runs.
- `bin\ferramentas\MenuTeste.exe` — exercises the context menu.
- `bin\ferramentas\BandejaTeste.exe` — tray prototype.
- Built-in screenshot/self-test switches on several apps, e.g. Notes
  (`WacOSNotes.exe --captura=<file.png> [--claro|--escuro] [--tamanho=WxH] …`; the usage comment in
  `src\notas\main.cpp:5` still spells it `Notas.exe`) and the shell
  (`WacOSShell.exe --testar-boot`, `--testar-bloqueio`, `--bloqueio-png …`).

### Build commands used on this machine (PowerShell)

```powershell
# full compile
& "e:\OS\WacOS\build.cmd"

# rebuild only the shell
& "e:\OS\WacOS\build.cmd" shell

# the title-bar DLLs (skipped by the default build)
& "e:\OS\WacOS\build.cmd" janelas

# the Open/Save dialog DLL
& "e:\OS\WacOS\build.cmd" dialogo

# the release package
powershell -NoProfile -ExecutionPolicy Bypass -File "e:\OS\WacOS\tools\empacotar.ps1"
```

> Run `build.cmd` **directly** (via the PowerShell call operator `&`). Invoking it through
> `cmd /c` is blocked in this environment.

---

## 9. Known build warnings (2026-12-01)

`build.cmd` exited **0** with only warnings:

| Location | Warning |
|---|---|
| `src\shell\menubar.cpp:1802`, `:1803` | C4244 conversion `int` → `float` |
| `src\shell\menus.cpp:668` | C4244 conversion `LRESULT` → `BOOL` |
| `src\shell\tempo.cpp:295` | C4244 conversion `int` → `float` |
| `src\setup\main.cpp:1011` | C4244 conversion `int` → `float` |

None are errors. See [KNOWN_ISSUES.md](file:///e:/OS/WacOS/docs/KNOWN_ISSUES.md) for tracking.

---

## 10. Pointers of caution

- **Do not assume a successful compile means a working install.** Development builds land in
  `bin\`; the *installed* copy under `%LOCALAPPDATA%\Programs\WacOS` is separate. Verify a test
  build before replacing the working installation.
- `%APPDATA%` may be virtualized (a known issue recorded in the project docs): a settings write
  from an elevated or sandboxed context can land in a virtual store the shell never reads back.
- Rebuilding a DLL that is currently loaded into a running app requires renaming/replacing the
  old file; the loader keeps the old image mapped until the app closes.

## 11. Unknowns

- Whether the published release is code-signed today: **UNKNOWN** — signing is listed as a roadmap
  item, and no signing step exists in `build.cmd`, `empacotar.ps1` or `publicar.ps1`.
- Whether `instalador\*.cmd`/`*.ps1` still matches the native `WacOSSetup.exe` flow (both are shipped;
  the native setup is authoritative, the scripts are legacy launchers).
