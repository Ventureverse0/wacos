# WacOS — Dependency Map

> Status: initial reconstruction (2026-12-01) from `build.cmd`, `src/comum/nomes.h`,
> `src/shell/shell.h`, and a source grep of `RegisterWindowMessageW`. Reconstructed from code;
> verify after significant refactors.

## 1. Build targets → sources (authoritative: `build.cmd`)

All targets are compiled directly by `cl.exe`; there is no `.vcxproj`/MSBuild project. `bin\obj\`
holds objects; `context_menu.obj` is built once and linked into most apps.

| Target (output) | Sources compiled | Extra libs linked |
|---|---|---|
| `WacOSFinder.exe` | `src/finder\*.cpp` + `bin\obj\context_menu.obj` | d3d11 dxgi dcomp windowscodecs |
| `WacOSSettings.exe` | `src/ajustes\*.cpp` + `src\finder\{gfx,shadow,textfield,tahoe}.cpp` + `context_menu.obj` | d3d11 dxgi dcomp windowscodecs |
| `WacOSActivityMonitor.exe` | `src/monitor\main.cpp` + `src\finder\{gfx,shadow,tahoe}.cpp` + `context_menu.obj` | windowscodecs d3d11 dxgi dcomp |
| `WacOSTerminal.exe` | `src/terminal\main.cpp` + `context_menu.obj` | windowscodecs |
| `WacOSCalculator.exe` | `src/calculadora\main.cpp` + `context_menu.obj` | windowscodecs |
| `WacOSNotes.exe` | `src/notas\*.cpp` + `src\finder\{gfx,shadow,textfield}.cpp` + `context_menu.obj` | d3d11 dxgi dcomp windowscodecs imm32 |
| `WacOSScreenshot.exe` | `src/captura\main.cpp` + `context_menu.obj` | d3d11 dxgi windowscodecs winmm |
| `WacOSPreview.exe` | `src/preview\main.cpp` | windowscodecs |
| `WacOSReminders/Calendar/Clock/Weather/Contacts/Photos/TimeMachine/Music/QuickTime/ForceQuit.exe` | `src/<app>\main.cpp` (+ `context_menu.obj` for TextEdit) | (ForceQuit: version) |
| `WacOSShell.exe` | `src\shell\*.cpp` + `context_menu.obj` | version wlanapi powrprof propsys windowscodecs d3d11 dxgi dcomp dxguid |
| `WacOSTitleBars.exe` | `src\titulos\main.cpp` + `src\shell\janelas.cpp` | — |
| `WacOSWindow.dll` | `src\janelas\macjanela.cpp` + `src\janelas\controles.cpp` | standard |
| `WacOSWindow32.dll` | same (x86 toolset) | standard |
| `WacOSGancho.dll` | `src\janelas\gancho.cpp` (/GS- /NODEFAULTLIB /ENTRY:DllMain, /Brepro) | kernel32 user32 |
| `WacOSGancho32.dll` | same (x86) | kernel32 user32 |
| `WacOSSetup.exe` | `src\setup\main.cpp` | windowscodecs taskschd winhttp bcrypt |
| `DialogoMac.dll` | `src\dialogo\dialogo.cpp` | standard (target `dialogo`) |
| `bin\ferramentas\MenuTeste.exe` | `src\tools\menu_teste.cpp` + `context_menu.obj` | — |
| `bin\ferramentas\BandejaTeste.exe` | `src\tools\bandeja_teste.cpp` | — |
| `bin\ferramentas\DialogoTeste.exe` | `src\tools\dialogo_teste.cpp` | — |

**Rebuild cascades.** Any edit to `src/menu/context_menu.*` requires rebuilding every app that links
`context_menu.obj` (Finder, Settings, Monitor, Terminal, Calculator, Notes, Screenshot, TextEdit,
Shell, MenuTeste). Any edit to a shared `src/comum/*.h` (especially `nomes.h`, `idioma.h`,
`ajustes_arquivo.h`, `vidro.h`, `sombra.h`) rebuilds all consumers. Any edit to
`src/finder/{gfx,shadow,textfield,tahoe}.cpp` requires rebuilding Finder, Settings, Monitor and Notes.

### 1.1 Per-file rebuild cascade

`build.cmd` has **no dependency tracking** — it recompiles the sources listed on the command line on
every invocation. So "what rebuilds" is really "which targets list this file":

| Changed file | Targets that must be rebuilt |
|---|---|
| Any `src\comum\*.h` | Essentially every target (included tree-wide). Widest cascade. |
| `src\comum\nomes.h` | Every target (binary-name macros/`EXE_*`). |
| `src\menu\context_menu.cpp` / `.h` | `context_menu.obj` → Shell, Finder, Settings, Activity Monitor, Terminal, Calculator, Notes, Screenshot, TextEdit, MenuTeste. |
| `src\finder\gfx.cpp` | Finder, Settings, Activity Monitor, Notes. |
| `src\finder\shadow.cpp` | Finder, Settings, Activity Monitor, Notes. |
| `src\finder\textfield.cpp` | Finder, Settings, Notes. |
| `src\finder\tahoe.cpp` | Finder, Settings, Activity Monitor. |
| Other `src\finder\*.cpp` | Finder only. |
| Any `src\shell\*.cpp` | Shell (`src\shell\*.cpp` glob). |
| `src\shell\janelas.cpp` | Shell **and** `WacOSTitleBars.exe` (also compiled by `build.cmd titulos`). |
| `src\titulos\main.cpp` | `WacOSTitleBars.exe` only. |
| `src\ajustes\*.cpp` | `WacOSSettings.exe`. |
| `src\notas\*.cpp` | `WacOSNotes.exe`. |
| `<app>\main.cpp` (monitor, terminal, calculadora, captura, preview, textedit, and the small apps) | That app only. |
| `src\janelas\macjanela.cpp` or `controles.cpp` | `WacOSWindow.dll` **and** `WacOSWindow32.dll` (only via `build.cmd janelas`). |
| `src\janelas\gancho.cpp` | `WacOSGancho.dll` **and** `WacOSGancho32.dll` (only via `build.cmd janelas`). |
| `src\dialogo\dialogo.cpp` | `DialogoMac.dll` + `DialogoTeste.exe` (only via `build.cmd dialogo`; no 32-bit output). |
| `src\setup\main.cpp` | `WacOSSetup.exe`. |
| `tools\recursos.ps1` | All `.res` files → every target must relink. |
| `build.cmd` itself | Nothing automatically; re-run the desired target. |

## 2. Binary name mapping

`src/comum/nomes.h` maps logical names to output names (`EXE_SHELL` → `WacOSShell.exe`, etc.). Old
"Sequoia"/"Shell.exe"/"Arquivos.exe" strings survive only to recognize legacy processes; prefer the
`EXE_*` macros.

## 3. Shared code graph

```
src/comum/*.h ─┬─ nomes.h        (binary names; included by shell.h and apps)
               ├─ idioma.h + idioma_*.inc   (Tr(), 13 languages; used everywhere)
               ├─ ajustes_arquivo.h (ajarq::Ler/Gravar; shell + settings)
               ├─ vidro.h / sombra.h / ampliacao.h / simbolos.h / squircle.h
               ├─ gpu.h (pick the display GPU), nuvem.h, siri.h, jogos.h, docicone.h, fonte_cjk.h
               └─ app2d.h / barra_mac.h / barra_video.h / pressao.h / temperatura.h ...
src/menu/context_menu.* ──── linked into most apps (own context menu over real shell extensions)
src/finder/{gfx,shadow,textfield,tahoe}.cpp ──── reused by Settings, Monitor, Notes
src/shell/janelas.cpp ──── also compiled into WacOSTitleBars.exe (src/titulos)
```

## 4. Registered-message IPC (control plane)

Messages registered with `RegisterWindowMessageW`. Sender → receiver, confirmed by grep
(file:line).

| Message | Key senders | Key receivers |
|---|---|---|
| `ShellAjustesMudaram` | `src/ajustes/main.cpp:233`, `macjanela.cpp:2494`, `app2d.h:596` | `shell/main.cpp:1178` |
| `ShellReiniciar` | `ajustes/paginas.cpp:735,742,2723` | `shell/main.cpp:1180` |
| `ShellReiniciarVidro` | `ajustes/paginas.cpp:1500` | `shell/main.cpp:1233` |
| `ShellAbrirCentral` / `ShellAbrirNotificacoes` / `ShellAbrirSpotlight` | shortcuts, apps | `shell/main.cpp:1179,1196,1198` |
| `ShellAbrirPainel` | `timemachine/main.cpp:235`, shortcuts | `shell/main.cpp:1202` (indexed panels) |
| `ShellBloquearTela` | `shell/bloqueio.cpp:800` | `bloqueio.cpp:886` (control window) |
| `ShellIconeMudou` | `apps.cpp`, `ajustes/main.cpp:2411` | `shell/main.cpp:1291`, `menubar.cpp:1189` |
| `ShellAmpliarFoto` / `ShellAmpliarPronto` | `macjanela.cpp:1526`, `ampliacao.h:35` | `shell/main.cpp:1289,1293` |
| `ShellMenuVerde` | `macjanela.cpp:1749`, `ampliacao.h:56` | `shell/main.cpp:1295` |
| `ShellJanelaAbrir` / `ShellJanelaFechar` | `macjanela.cpp:3208,3288`, `barras.cpp:1142` | `shell/main.cpp:1297,1299`, `ampliacao.h` |
| `MacJanelaAbriu` | `shell/abrir.cpp:88` | `macjanela.cpp:3357`, `ampliacao.h:118` |
| `MacJanelaMostrar` | `shell/ampliar.cpp:149`, `macjanela.cpp:2513` | `macjanela.cpp`, `ampliacao.h:41` |
| `MacJanelaDesfazer` / `MacJanelaAmpliar` / `MacJanelaEncaixar` | `macjanela.cpp:3366-3368`, `shell/main.cpp:1457`, `shell/encaixe.cpp` | `shell/ajudante.cpp:32` |
| `MacJanelaMover` | `shell/limites.cpp:105` | `macjanela.cpp:2515` |
| `ShellCapturaVisivel` / `ShellCapturaFeita` | `captura/main.cpp:175,666` | `shell/main.cpp:1235,1237`, `backdrop.cpp:610` |
| `SequoiaCaptura` | `captura/main.cpp:1774` | `shell/main.cpp:919,982`, `central.cpp` |
| `WacOSMenuVidro` | `menu/context_menu.cpp:798` | `shell/menus.cpp:823`, `shell/main.cpp:1652,1760` |
| `ShellVidroFoto` / `ShellVidroMesaPreta` | diagnostics | `backdrop.cpp:611,613` |
| `ShellAtualizacaoDisponivel` | `atualizacao.cpp:105` | shell notification |
| `SHELLHOOK` | Windows | registered at `shell/main.cpp:1695,1795`, handled in `MsgProc` |
| `TaskbarCreated` | `tray.cpp:170,179,208`, `mesa.cpp:1813` | tray apps, broadcast |
| `SequoiaForcarEncerrarModo` | `forcar/main.cpp:427` | `forcar/main.cpp:363` (legacy name) |

Note: `SequoiaCaptura` and `SequoiaForcarEncerrarModo` still carry the old "Sequoia" prefix — a
rebranding inconsistency, not a functional bug.

Also used: `WM_COPYDATA` (Settings app → shell, id `0x534A5354` "SJST" carrying `key=value`) and
`WM_APP+30..45` internal command messages posted by the keyboard hook.

## 5. Settings keys → consumers

Authoritative key list lives in `docs/BRIEFING.md` §7.1 (Portuguese) and in code via
`shell::Setting(L"key", def)`. Groups and primary consumers:

| Group | Examples | Consumed by |
|---|---|---|
| Theme/appearance | `tema`, `liquid_glass`, `golden_gate`, `leopard`, `destaque`, `estilo_icones`, `liquid_estilo`, `liquid_refracao`, `vidro_tinta`, `vidro_real`, `reduzir_transparencia` | `ui.cpp`, `backdrop.cpp`, `liquid.cpp`, `menubar.cpp`, `dock.cpp` |
| Dock | `tamanho`, `ampliacao`, `dock_posicao`, `dock_espaco`, `dock_margem`, `dock_raio`, `dock_opacidade`, `dock_cor`, `dock_indicador`, `dock_launchpad`, `pilhas`, `pilha_ordem`, `pilha_ver` | `dock.cpp`, `pilhas.cpp` |
| Menu bar | `barra_*`, `barra_todos_monitores`, `barra_embaixo`, `relogio_formato`, `relogio_curto` | `menubar.cpp` |
| Desktop / mesa | `explorer`, `mesa_icone_tamanho`, `mesa_espaco`, `mesa_texto`, `widget.*`, `ocultar` | `mesa.cpp`, `widgets.cpp` |
| Behavior | `genio`, `genio_motor`, `animar_*`, `clique_mostra_mesa`, `limitar_janelas`, `janelas_mac`, `progresso_mac`, `menus_do_windows`, `sombras_mac`, `sacudir_ponteiro`, `tecla_windows_launchpad`, `atalhos_mac` | many shell modules |
| Perf / power | `modo_jogo`, `modo_leve`, `jogos.txt` | `jogo.cpp`, `leve.cpp` |
| Lock / boot | `bloqueio`, `bloqueio_winl`, `bloqueio_ao_apagar`, `boot` | `bloqueio.cpp`, `boot.cpp` |
| Island / notifications | `ilha`, `ilha_estilo`, `ilha_notificacoes`, `ilha_volume`, `ilha_letra`, `notif_duracao` | `ilha.cpp`, `notificacoes.cpp` |
| AI / Siri | provider, key (DPAPI-encrypted), model | `siri.cpp`, `src/comum/siri.h` |
| Language | `idioma` | `comum/idioma.h` everywhere |

(To be completed and de-duplicated against code: run `rg 'Setting\(L"' src` and reconcile.)

## 6. External Windows API surface (per subsystem)

| Area | APIs used |
|---|---|
| Composition / glass | `Windows.UI.Composition`, `DirectComposition`, `SetWindowCompositionAttribute` (acylic fallback), `DwmSetWindowAttribute` (`DWMWA_USE_HOSTBACKDROPBRUSH`, `DWMWA_CLOAKED`), `Windows.Graphics.Capture` |
| Rendering | Direct2D 1.1, DirectWrite, DXGI, D3D11, WIC, `DwmFlush` |
| Shell integration | `RegisterShellHookWindow`/`SHELLHOOK`, `IShellWindows`, `IShellLink`/`IShellItem`, `SHGetKnownFolderPath`, `IContextMenu`, `SetWinEventHook` |
| Input | `WH_KEYBOARD_LL` / `WH_MOUSE_LL`, `RegisterRawInputDevices` (pointer shake), `RegisterHotKey` |
| System state | `SystemParametersInfo` (work area, animation), `Windows.Devices.Radios`, `Windows.Devices.Enumeration` (Wi-Fi/BT), power (`powrprof`, battery), WMI (brightness), DDC/CI |
| Installer | Task Scheduler COM (`taskschd`), WinHTTP, BCrypt (SHA-256), DPAPI (key encryption) |
| Terminal | ConPTY (`CreatePseudoConsole`) |

## 7. Unknowns

- Native mode `MacBarra.dll` (see `ARCHITECTURE.md` §3) — no source in repo.
- Exact full settings-key inventory (see §5 note).
- Whether `docs/dock-e-barra-de-menus.md` / `docs/sem-explorer.md` still match the code (not yet
  cross-checked).
