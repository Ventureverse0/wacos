# Installs WacOS on this PC (current user only; no admin needed).
#  - Programs in %LOCALAPPDATA%\Programs\WacOS (bin, icones, sons)
#  - SF Pro fonts per-user only (if they come in the "fontes" folder)
#  - "WacOS" shortcut in Start Menu and, if you want, auto-start on Windows sign-in
# Everything changed is logged in %LOCALAPPDATA%\Programs\WacOS\instalacao.log
# To undo: desinstalar.cmd
# -Update (atualizar.cmd): only swaps programs, icons and sounds of an existing install; doesn't touch
# settings, fonts, cursor, shortcut or auto-start, and doesn't ask beyond closing what's open.
# -Silent (the Settings "Update Now" button, tools\atualizar-github.ps1): no prompts; closes whatever is open
# What to install (asked at start; stored in modo.txt and update keeps it): full WacOS, only chosen apps
# (shortcuts in Start Menu, "WacOS" folder), only Mac title bars on other programs
# (WacOSTitleBars.exe) or apps + title bars. Outside full: Windows taskbar, Explorer and folders
# stay as-is and there's no Shell login task.
param([switch]$Atualizar, [switch]$Silencioso)
$ErrorActionPreference = 'Stop'
$src  = $PSScriptRoot
$dest = Join-Path $env:LOCALAPPDATA 'Programs\WacOS'
$log  = Join-Path $dest 'instalacao.log'
# old name (Sequoia Shell, until 11/16/2026): old install is replaced by this
$velho = Join-Path $env:LOCALAPPDATA 'Programs\SequoiaShell'
$temVelho = Test-Path (Join-Path $velho 'bin\SequoiaShell.exe')

function Pergunta($texto) { if ($Silencioso) { return $true }; (Read-Host "$texto (y/n)").Trim().ToLower().StartsWith('y') }
function Sair { if (-not $Silencioso) { Read-Host 'Press Enter to exit' }; exit }
function Anota($linha) { Add-Content -Encoding utf8 $log ("{0:yyyy-MM-dd HH:mm:ss} {1}" -f (Get-Date), $linha) }

Write-Host ("WacOS - " + $(if ($Atualizar) { "update`n" } else { "installer`n" }))
# Run from source code (GitHub "Code > Download ZIP"): doesn't have compiled programs. The correct package is
# WacOS.zip from the releases page (11/17/2026: on the other PC got "Start-Process ... cannot find the file specified")
if (-not (Test-Path (Join-Path $src '..\bin\WacOSShell.exe')) -and -not (Test-Path (Join-Path $src 'bin\WacOSShell.exe'))) {
    Write-Host "This folder is the WacOS source code, without the compiled programs." -ForegroundColor Yellow
    Write-Host "`nDownload the ready-made WacOS.zip from:"
    Write-Host "  https://github.com/renzyxx/WacOS/releases/latest"
    Write-Host "`nExtract it and run instalar.cmd from inside it."
    Start-Process 'https://github.com/renzyxx/WacOS/releases/latest' -ErrorAction SilentlyContinue
    Sair
}
if ($Atualizar -and -not (Test-Path (Join-Path $dest 'bin\WacOSShell.exe')) -and -not $temVelho) {
    Write-Host "WacOS is not yet installed on this PC ($dest). Use instalar.cmd."
    Sair
}
$shellAberto = [bool](Get-Process WacOSShell, SequoiaShell -ErrorAction SilentlyContinue)
$build = [Environment]::OSVersion.Version.Build
if ($build -lt 22621) {
    Write-Host "Warning: this Windows (build $build) is older than Windows 11 22H2. Parts of the Shell (glass, capture) may not work."
    if (-not (Pergunta 'Continue anyway?')) { exit }
}

# Shell open (update): closes properly, returning Windows taskbar. The package's WacOSShell.exe does the closing
# (--sair, src\shell\ajudante.cpp), no embedded C# in script (antivirus flagged it)
# a WacOSShell.exe that already has the helper mode (old ones would open the Shell instead of helping)
function Ajudante([string[]]$lista) {
    foreach ($e in $lista) {
        if (-not (Test-Path $e)) { continue }
        $b = [IO.File]::ReadAllBytes($e)
        foreach ($o in 0, 1) { if ([Text.Encoding]::Unicode.GetString($b, $o, $b.Length - $o).Contains('--desfazer-janelas')) { return (Resolve-Path $e).Path } }
    }
    return $null
}
$ajudante = Ajudante @((Join-Path $src '..\bin\WacOSShell.exe'), (Join-Path $src 'bin\WacOSShell.exe'), (Join-Path $dest 'bin\WacOSShell.exe'))
if (Get-Process WacOSShell, SequoiaShell -ErrorAction SilentlyContinue) {
    if (-not $Atualizar -and -not (Pergunta 'WacOS is open. Close it to install the new version?')) { exit }
    if ($Atualizar) { Write-Host 'Closing WacOS to update (it reopens at the end)...' }
    if ($ajudante) { Start-Process $ajudante -ArgumentList '--sair' -Wait }  # same as "exit Shell" shortcut
    else { Write-Host 'Quit WacOS with Ctrl+Alt+Shift+F12.' }
    for ($i = 0; $i -lt 40 -and (Get-Process WacOSShell, SequoiaShell -ErrorAction SilentlyContinue); $i++) { Start-Sleep -Milliseconds 500 }
    if (Get-Process WacOSShell, SequoiaShell -ErrorAction SilentlyContinue) { Write-Host "Shell didn't close. Close it (Ctrl+Alt+Shift+F12) and run installer again."; Sair }
}
# our open apps also hold the files
# title bars only (WacOSTitleBars): on exit returns windows to Windows; --sair requests that
$barrasAbertas = [bool](Get-Process WacOSTitleBars -ErrorAction SilentlyContinue)
if ($barrasAbertas) {
    $tb = Join-Path $dest 'bin\WacOSTitleBars.exe'
    if (Test-Path $tb) { Start-Process $tb -ArgumentList '--sair' -Wait }
    for ($i = 0; $i -lt 20 -and (Get-Process WacOSTitleBars -ErrorAction SilentlyContinue); $i++) { Start-Sleep -Milliseconds 250 }
}
$apps = 'WacOSFinder','WacOSSettings','WacOSActivityMonitor','WacOSTerminal','WacOSCalculator','WacOSNotes','WacOSScreenshot','WacOSWindow32Host',
        'WacOSPreview','WacOSReminders','WacOSCalendar','WacOSTextEdit','WacOSClock','WacOSWeather','WacOSContacts','WacOSPhotos',
        'WacOSTimeMachine','WacOSMusic','WacOSQuickTime','WacOSForceQuit','WacOSTitleBars',
        'SequoiaFinder','SequoiaSettings','SequoiaActivityMonitor','SequoiaTerminal','SequoiaCalculator','SequoiaNotes','SequoiaScreenshot','SequoiaWindow32Host'
$abertos = Get-Process $apps -ErrorAction SilentlyContinue
if ($abertos) {
    Write-Host ("Open: " + (($abertos | Select-Object -ExpandProperty ProcessName -Unique) -join ', '))
    if (-not (Pergunta 'Close these apps?')) { exit }
    $abertos | Stop-Process -Force
    Start-Sleep 1
}

# 1. Programs, icons and sounds
New-Item -ItemType Directory -Force $dest | Out-Null
Anota "installing from $src"
# cursor-leopard: the Mac OS X Leopard theme cursor, in <install>\cursor\Leopard (Shell applies on theme enter)
if (Test-Path "$src\cursor-leopard\Leopard") {
    robocopy "$src\cursor-leopard\Leopard" "$dest\cursor\Leopard" /E /NFL /NDL /NJH /NJS /NP | Out-Null
    Anota 'copied: cursor\Leopard'
}
foreach ($pasta in 'bin', 'icones', 'sons', 'tools') {
    if (Test-Path "$src\$pasta") {
        robocopy "$src\$pasta" "$dest\$pasta" /E /NFL /NDL /NJH /NJS /NP /XF *.log | Out-Null
        Anota "copied: $pasta"
    }
}
Get-ChildItem $dest -Recurse -File | Unblock-File  # came from internet/zip: no "downloaded file" warning
# 32-bit host became Windows rundll32 (build-12): old exe removed
Remove-Item "$dest\bin\WacOSWindow32Host.exe" -Force -ErrorAction SilentlyContinue
# new installer (build-15) comes along: Settings "Update Now" opens it (without it, falls back to this script)
if (Test-Path "$src\WacOSSetup.exe") { Copy-Item "$src\WacOSSetup.exe" "$dest\WacOSSetup.exe" -Force -ErrorAction SilentlyContinue; Unblock-File "$dest\WacOSSetup.exe" -ErrorAction SilentlyContinue }
Write-Host "Programs copied to $dest"

# 1b. Install with old name (Sequoia Shell): login task and shortcut switch to WacOS and old folder
#     exits. Paths Windows saved (Win+E, Music, Windows Shell) WacOSShell fixes on open.
if ($temVelho) {
    $exeNovo = Join-Path $dest 'bin\WacOSShell.exe'
    $t = Get-ScheduledTask -TaskName 'SequoiaShell' -ErrorAction SilentlyContinue
    if ($t) {
        $a = New-ScheduledTaskAction -Execute $exeNovo -WorkingDirectory (Split-Path $exeNovo)
        Register-ScheduledTask -TaskName 'WacOS' -Action $a -Trigger $t.Triggers -Settings $t.Settings -Principal $t.Principal `
            -Description 'Starts WacOS on Windows sign-in (desinstalar.cmd removes)' -Force | Out-Null
        Unregister-ScheduledTask -TaskName 'SequoiaShell' -Confirm:$false
        Anota 'scheduled task: SequoiaShell replaced by WacOS'
    }
    $lnkVelho = Join-Path ([Environment]::GetFolderPath('Programs')) 'Sequoia Shell.lnk'
    if (Test-Path $lnkVelho) {
        Remove-Item $lnkVelho
        $ws0 = New-Object -ComObject WScript.Shell
        $l0 = $ws0.CreateShortcut((Join-Path ([Environment]::GetFolderPath('Programs')) 'WacOS.lnk'))
        $l0.TargetPath = $exeNovo; $l0.WorkingDirectory = Split-Path $exeNovo; $l0.IconLocation = "$exeNovo,0"
        $l0.Description = 'WacOS (Mac menu bar and Dock)'; $l0.Save()
        Anota 'shortcut: Sequoia Shell.lnk replaced by WacOS.lnk'
    }
    # only programs with old name leave: Mac cursor and system icons in registry point to
    # files in old folder (cursor\, bin\icones-sistema\), which stay where they are
    Get-ChildItem (Join-Path $velho 'bin') -File -ErrorAction SilentlyContinue | Where-Object { $_.Name -like 'Sequoia*' } | Remove-Item -Force -ErrorAction SilentlyContinue
    Anota "old programs (Sequoia*) removed from $velho\bin; cursor and system icons remain there"
    Write-Host 'Old install (Sequoia Shell) was replaced by WacOS.'
}

# 1d. What to install. Update and -Silent: what was there before (modo.txt; if missing, full)
$modoArq = Join-Path $dest 'modo.txt'
$modo = if (Test-Path $modoArq) { (Get-Content $modoArq -Encoding utf8 | Select-Object -First 1).Trim() } else { 'completo' }
# apps that can be installed standalone: exe|name in Start Menu
$catalogo = @(
    'WacOSFinder|Finder', 'WacOSSettings|System Settings', 'WacOSActivityMonitor|Activity Monitor', 'WacOSTerminal|Terminal',
    'WacOSCalculator|Calculator', 'WacOSNotes|Notes', 'WacOSScreenshot|Screenshot', 'WacOSPreview|Preview', 'WacOSReminders|Reminders',
    'WacOSCalendar|Calendar', 'WacOSTextEdit|TextEdit', 'WacOSClock|Clock', 'WacOSWeather|Weather', 'WacOSContacts|Contacts',
    'WacOSPhotos|Photos', 'WacOSTimeMachine|Time Machine', 'WacOSMusic|Music', 'WacOSQuickTime|QuickTime Player',
    'WacOSForceQuit|Force Quit Applications'
) | ForEach-Object { $p = $_ -split '\|'; [pscustomobject]@{ Exe = $p[0]; Nome = $p[1] } } | Where-Object { Test-Path (Join-Path $dest "bin\$($_.Exe).exe") }
if (-not $Atualizar -and -not $Silencioso) {
    Write-Host ""
    Write-Host "What to install? / What to install?"
    Write-Host "  1) Full WacOS (menu bar, Dock, Finder...) / Full WacOS (menu bar, Dock, Finder...)"
    Write-Host "  2) Only the apps I choose / Only the apps I choose"
    Write-Host "  3) Only Mac title bars on other apps / Only the Mac title bars on other apps"
    Write-Host "  4) Apps + title bars / Apps + title bars"
    $r = (Read-Host "1-4 [1]").Trim()
    $modo = switch ($r) { '2' { 'apps' } '3' { 'barras' } '4' { 'apps+barras' } default { 'completo' } }
}
$completo = $modo -eq 'completo'
$escolhidos = @()
if ($modo -like 'apps*') {
    $ja = @(Get-Content $modoArq -Encoding utf8 -ErrorAction SilentlyContinue | Select-Object -Skip 1)  # chosen from previous run
    if ($Atualizar -or $Silencioso) { $escolhidos = @($catalogo | Where-Object { $ja -contains $_.Exe }) }
    else {
        Write-Host ""
        for ($i = 0; $i -lt $catalogo.Count; $i++) { Write-Host ("  {0,2}) {1}" -f ($i + 1), $catalogo[$i].Nome) }
        $r = Read-Host "Numbers separated by commas, or Enter for all / Numbers separated by commas, or Enter for all"
        if ($r.Trim()) { $escolhidos = @($r -split '[,; ]+' | Where-Object { $_ -match '^\d+$' -and [int]$_ -ge 1 -and [int]$_ -le $catalogo.Count } | ForEach-Object { $catalogo[[int]$_ - 1] }) }
        else { $escolhidos = @($catalogo) }
    }
}
Set-Content -Encoding utf8 $modoArq (@($modo) + @($escolhidos | ForEach-Object { $_.Exe }))
Anota ("mode: $modo " + (($escolhidos | ForEach-Object { $_.Exe }) -join ','))

if ($Atualizar) {  # only files; the rest (settings, fonts, cursor, shortcut, auto-start) stays as was
    # Music/QuickTime already registered by this install: re-register (English names since GitHub issue #2)
    foreach ($r in @(@('SequoiaMusic.Audio', 'musica-registrar.ps1', 'WacOSMusic.exe'), @('SequoiaQuickTime.Video', 'quicktime-registrar.ps1', 'WacOSQuickTime.exe'))) {
        $cmdAtual = (Get-ItemProperty "HKCU:\Software\Classes\$($r[0])\shell\open\command" -ErrorAction SilentlyContinue).'(default)'
        $scr = Join-Path $dest "tools\$($r[1])"
        if ($cmdAtual -and $cmdAtual -like "*$dest\bin\*" -and (Test-Path $scr)) { & $scr -Exe (Join-Path $dest "bin\$($r[2])") | Out-Null }
    }
    Anota 'update completed'
    if ($barrasAbertas) { Start-Process (Join-Path $dest 'bin\WacOSTitleBars.exe') -WorkingDirectory (Join-Path $dest 'bin') }
    $exe = Join-Path $dest 'bin\WacOSShell.exe'
    if ($shellAberto) { Start-Process $exe -WorkingDirectory (Split-Path $exe); Write-Host "`nUpdated. WacOS reopened." }
    elseif ($Silencioso) { Write-Host "`nUpdated." }
    else { Write-Host "`nUpdated."; if (Pergunta 'Open WacOS now?') { Start-Process $exe -WorkingDirectory (Split-Path $exe) } }
    exit
}

# 1c. What belongs to Apple and doesn't come in GitHub package (SF fonts, alert sounds, cursor): downloaded
#     here, on this PC, from where Apple and authors publish (tools\baixar-apple.ps1). Full package made on
#     author's PC already includes them.
$baixar = Join-Path $src 'tools\baixar-apple.ps1'
if (-not (Test-Path $baixar)) { $baixar = Join-Path $dest 'tools\baixar-apple.ps1' }
$apple = Join-Path $env:TEMP 'wacos-apple'
$temFontes = [bool](Get-ChildItem "$src\fontes" -File -Include *.otf, *.ttf -Recurse -ErrorAction SilentlyContinue)
$temSons = [bool](Get-ChildItem "$dest\sons\mac" -Filter *.wav -ErrorAction SilentlyContinue)
$temCursor = [bool](Get-ChildItem "$src\cursor" -Directory -ErrorAction SilentlyContinue)
if ((Test-Path $baixar) -and -not $temFontes -and
    (Pergunta 'Download SF Pro and SF Mono fonts from Apple site (developer.apple.com/fonts; Apple license)?')) {
    & powershell -NoProfile -ExecutionPolicy Bypass -File $baixar -Fontes "$apple\fontes"
}
if ($completo -and (Test-Path $baixar) -and -not $temSons -and
    (Pergunta 'Download macOS alert sounds (github.com/extratone/macOSsystemsounds)?')) {
    & powershell -NoProfile -ExecutionPolicy Bypass -File $baixar -Sons "$dest\sons\mac"
    Anota "macOS sounds downloaded to $dest\sons\mac"
}
if ($completo -and (Test-Path $baixar) -and -not $temCursor -and
    (Pergunta 'Use macOS Tahoe cursor (downloaded from DeviantArt, author jimmyxd2)?')) {
    & powershell -NoProfile -ExecutionPolicy Bypass -File $baixar -Cursor "$apple\cursor"
}

# 2. Fonts (current user only)
$fontes = @(Get-ChildItem "$src\fontes" -File -Include *.otf, *.ttf -Recurse -ErrorAction SilentlyContinue) +
          @(Get-ChildItem "$apple\fontes" -File -Include *.otf, *.ttf -Recurse -ErrorAction SilentlyContinue)
if ($fontes) {
    $fdir = Join-Path $env:LOCALAPPDATA 'Microsoft\Windows\Fonts'
    $freg = 'HKCU:\Software\Microsoft\Windows NT\CurrentVersion\Fonts'
    New-Item -ItemType Directory -Force $fdir | Out-Null
    if (-not (Test-Path $freg)) { New-Item -Force $freg | Out-Null }
    $n = 0
    foreach ($f in $fontes) {
        $alvo = Join-Path $fdir $f.Name
        if (-not (Test-Path $alvo)) { Copy-Item $f.FullName $alvo; Anota "font: $alvo" }
        $nome = "$($f.BaseName) ($(if ($f.Extension -eq '.otf') { 'OpenType' } else { 'TrueType' }))"
        if ((Get-ItemProperty $freg -Name $nome -ErrorAction SilentlyContinue).$nome -ne $alvo) {
            Set-ItemProperty $freg -Name $nome -Value $alvo
            Anota "registry: $freg | $nome = $alvo"
        }
        $n++
    }
    Write-Host "Fonts installed: $n"
}

# 2b. Mac cursor (current user only; previous noted and uninstall restores)
$curRaiz = "$src\cursor"
if (-not (Get-ChildItem $curRaiz -Directory -ErrorAction SilentlyContinue)) { $curRaiz = "$apple\cursor" }  # the one just downloaded
$cur = Get-ChildItem $curRaiz -Directory -ErrorAction SilentlyContinue | Select-Object -First 1
if ($completo -and $cur -and ($curRaiz -like "$apple*" -or (Pergunta "Use Mac cursor ($($cur.Name))?"))) {
    $cdir = Join-Path $dest "cursor\$($cur.Name)"
    robocopy $cur.FullName $cdir /E /NFL /NDL /NJH /NJS /NP | Out-Null
    Get-ChildItem $cdir -File | Unblock-File
    $creg = 'HKCU:\Control Panel\Cursors'
    $mapa = Get-Content "$curRaiz\cursores.txt" -Encoding utf8  # role=file (e.g.: Arrow=arrowS.cur)
    $antes = Get-ItemProperty $creg
    foreach ($linha in $mapa) {
        if ($linha -notmatch '^([^=]+)=(.+)$') { continue }
        $papel = $Matches[1]; $arq = Join-Path $cdir $Matches[2]
        if (-not (Test-Path $arq)) { continue }
        Anota ("cursor-before: {0}={1}" -f $papel, $antes.$papel)
        Set-ItemProperty $creg -Name $papel -Value $arq
    }
    Anota ("cursor-before: (default)={0}" -f $antes.'(default)')
    Set-ItemProperty $creg -Name '(default)' -Value $cur.Name
    Set-ItemProperty $creg -Name 'Scheme Source' -Value 1 -Type DWord
    Anota "registry: $creg (Mac cursor)"
    if ($ajudante = Ajudante @((Join-Path $dest 'bin\WacOSShell.exe'))) { Start-Process $ajudante -ArgumentList '--aplicar-cursor' -Wait }  # SPI_SETCURSORS: applies now
    Write-Host 'Mac cursor applied.'
}

Remove-Item $apple -Recurse -Force -ErrorAction SilentlyContinue  # downloaded already copied

# 2c. Only apps and/or only title bars: Start Menu shortcuts (WacOS folder) and, for title bars, own
#     auto-start (task "WacOS Title Bars"). Nothing from Shell: no taskbar swap, Explorer
#     or folders changed, and no "WacOS" task. Apps read theme from %APPDATA%\Shell\ajustes.txt (System Settings).
if (-not $completo) {
    $menu = Join-Path ([Environment]::GetFolderPath('Programs')) 'WacOS'
    New-Item -ItemType Directory -Force $menu | Out-Null
    Get-ChildItem $menu -Filter *.lnk -ErrorAction SilentlyContinue | Remove-Item -Force  # remade by current choice
    Anota "start menu: $menu"
    $ws = New-Object -ComObject WScript.Shell
    function Atalho($nome, $exe) {
        $l = $ws.CreateShortcut((Join-Path $menu "$nome.lnk"))
        $l.TargetPath = $exe; $l.WorkingDirectory = Split-Path $exe; $l.IconLocation = "$exe,0"; $l.Save()
    }
    # what came from full WacOS: Shell doesn't auto-start anymore
    if (Get-ScheduledTask -TaskName 'WacOS' -ErrorAction SilentlyContinue) {
        Unregister-ScheduledTask -TaskName 'WacOS' -Confirm:$false
        Anota 'scheduled task WacOS removed (mode without Shell)'
    }
    Remove-Item (Join-Path ([Environment]::GetFolderPath('Programs')) 'WacOS.lnk') -ErrorAction SilentlyContinue
    foreach ($a in $escolhidos) { Atalho $a.Nome (Join-Path $dest "bin\$($a.Exe).exe") }
    if ($escolhidos) { Write-Host ("Apps in Start Menu (WacOS folder): " + (($escolhidos | ForEach-Object { $_.Nome }) -join ', ')) }
    if ($modo -like '*barras') {
        $tb = Join-Path $dest 'bin\WacOSTitleBars.exe'
        Atalho 'WacOS Title Bars' $tb
        if (Pergunta 'Start title bars alone at every sign-in? / Start the title bars at every sign-in?') {
            $user = "$env:USERDOMAIN\$env:USERNAME"
            $action = New-ScheduledTaskAction -Execute $tb -WorkingDirectory (Split-Path $tb)
            $trigger = New-ScheduledTaskTrigger -AtLogOn -User $user
            $settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -ExecutionTimeLimit ([TimeSpan]::Zero) -MultipleInstances IgnoreNew
            $principal = New-ScheduledTaskPrincipal -UserId $user -LogonType Interactive -RunLevel Limited
            Register-ScheduledTask -TaskName 'WacOS Title Bars' -Action $action -Trigger $trigger -Settings $settings -Principal $principal `
                -Description 'Mac title bars on other apps, without the WacOS Shell (desinstalar.cmd removes it)' -Force | Out-Null
            Anota 'scheduled task: WacOS Title Bars (on sign-in)'
        }
        Start-Process $tb -WorkingDirectory (Split-Path $tb)
        Write-Host 'Title bars are on. Turn off: WacOSTitleBars.exe --sair (or desinstalar.cmd).'
        Write-Host 'Title bars are on. Turn off: WacOSTitleBars.exe --sair (or desinstalar.cmd).'
    }
    if (($escolhidos | Where-Object { $_.Exe -eq 'WacOSMusic' }) -and (Test-Path "$dest\tools\musica-registrar.ps1") -and
        (Pergunta 'Register Music for audio files? / Register Music for audio files?')) {
        & (Join-Path $dest 'tools\musica-registrar.ps1') -Exe (Join-Path $dest 'bin\WacOSMusic.exe') -AbrirAjustes
        Anota 'Music registered as audio app (desinstalar.cmd removes)'
    }
    if (($escolhidos | Where-Object { $_.Exe -eq 'WacOSQuickTime' }) -and (Test-Path "$dest\tools\quicktime-registrar.ps1") -and
        (Pergunta 'Register QuickTime Player for videos? / Register QuickTime Player for videos?')) {
        & (Join-Path $dest 'tools\quicktime-registrar.ps1') -Exe (Join-Path $dest 'bin\WacOSQuickTime.exe') -AbrirAjustes
        Anota 'QuickTime registered as video app (desinstalar.cmd removes)'
    }
    Anota 'install completed (without Shell)'
    Write-Host "`nDone. Uninstall: desinstalar.cmd"
    Sair
}

# 3. Settings (if they come in package and this PC doesn't have its own yet)
$cfg = Join-Path $env:APPDATA 'Shell'
if (Test-Path "$src\ajustes") {
    New-Item -ItemType Directory -Force $cfg | Out-Null
    foreach ($f in Get-ChildItem "$src\ajustes" -File) {
        $alvo = Join-Path $cfg $f.Name
        if (-not (Test-Path $alvo)) { Copy-Item $f.FullName $alvo; Anota "setting: $alvo" }
    }
}

# 3b. New PC without settings: full Mac mode. explorer=fundo = desktop and right-click are
#     Shell's (Explorer stays hidden, running only for Store apps); folders open in Finder.
$ajustes = Join-Path $cfg 'ajustes.txt'
if (-not (Test-Path $ajustes)) {
    New-Item -ItemType Directory -Force $cfg | Out-Null
    Set-Content -Encoding utf8 $ajustes "explorer=fundo`nfinder_padrao=1"
    Anota "setting: $ajustes (defaults: explorer=fundo, finder_padrao=1)"
}
# folders, drives and Win+E open in Finder (HKCU only; uninstall restores)
$finder = Join-Path $dest 'bin\WacOSFinder.exe'
if ((Get-Content $ajustes -ErrorAction SilentlyContinue) -notcontains 'finder_padrao=0') {
    Start-Process $finder -ArgumentList '--quieto', '--padrao', 'on' -Wait
    Anota 'folders in Finder: WacOSFinder.exe --padrao on'
}

# 3c. Optional extras (each has undo in desinstalar.cmd)
New-Item -ItemType Directory -Force (Join-Path $dest 'docs') | Out-Null   # extras backups go here
$tools = Join-Path $dest 'tools'
if ((Test-Path "$tools\dialogo-ligar.ps1") -and (Test-Path "$src\bin\DialogoMac.dll") -and (Pergunta 'Use Mac Open/Save dialog in programs?')) {
    & powershell -NoProfile -ExecutionPolicy Bypass -File "$tools\dialogo-ligar.ps1" | Out-Null
    Anota 'extra: Mac dialog enabled (tools\dialogo-ligar.ps1)'
    Write-Host "Mac Open/Save dialog enabled (programs using it are in $cfg\dialogo.txt; '*' = all)."
}
if ((Test-Path "$tools\icones-sistema.ps1") -and (Test-Path "$src\bin\icones-sistema") -and (Pergunta 'Swap Windows' own icons (folders, drives, Trash, file types) for Mac ones?')) {
    & powershell -NoProfile -ExecutionPolicy Bypass -File "$tools\icones-sistema.ps1" | Out-Null
    Anota 'extra: system icons (HKCU) applied (tools\icones-sistema.ps1)'
    if (Pergunta 'Also in user folders (Documents, Downloads...) and system default folder icon? (requires admin)') {
        & powershell -NoProfile -ExecutionPolicy Bypass -File "$tools\icones-sistema-extra.ps1" | Out-Null
        Anota 'extra: folder icons and HKLM applied (tools\icones-sistema-extra.ps1)'
    }
    Write-Host 'Mac icons applied (may take a few seconds to appear).'
}

# 4. Start Menu shortcut
$exe = Join-Path $dest 'bin\WacOSShell.exe'
$lnk = Join-Path ([Environment]::GetFolderPath('Programs')) 'WacOS.lnk'
$ws = New-Object -ComObject WScript.Shell
$l = $ws.CreateShortcut($lnk)
$l.TargetPath = $exe; $l.WorkingDirectory = Split-Path $exe; $l.IconLocation = "$exe,0"
$l.Description = 'WacOS (Mac menu bar and Dock)'
$l.Save()
Anota "shortcut: $lnk"
Write-Host 'Shortcut "WacOS" created in Start Menu (to pin to taskbar: right-click > Pin to taskbar)'

# 5. Start with Windows
if (Pergunta 'Open WacOS automatically every time you sign in to Windows?') {
    $user = "$env:USERDOMAIN\$env:USERNAME"
    $action = New-ScheduledTaskAction -Execute $exe -WorkingDirectory (Split-Path $exe)
    $trigger = New-ScheduledTaskTrigger -AtLogOn -User $user
    $settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -ExecutionTimeLimit ([TimeSpan]::Zero) -Priority 4 -MultipleInstances IgnoreNew
    $principal = New-ScheduledTaskPrincipal -UserId $user -LogonType Interactive -RunLevel Limited
    Register-ScheduledTask -TaskName 'WacOS' -Action $action -Trigger $trigger -Settings $settings -Principal $principal `
        -Description 'Starts WacOS on Windows sign-in (desinstalar.cmd removes)' -Force | Out-Null
    Anota 'scheduled task: WacOS (on sign-in)'
    Write-Host 'Auto-start enabled.'
}

# 6. Music as audio app (appears in "Open with" and Windows default apps; you choose the default)
$mr = Join-Path $dest 'tools\musica-registrar.ps1'
if ((Test-Path $mr) -and (Pergunta 'Register Music for audio files (you choose as default in Windows Settings)?')) {
    & $mr -Exe (Join-Path $dest 'bin\WacOSMusic.exe') -AbrirAjustes
    Anota 'Music registered as audio app (HKCU\Software\Classes\SequoiaMusic.Audio; desinstalar.cmd removes)'
}

$qr = Join-Path $dest 'tools\quicktime-registrar.ps1'
if ((Test-Path $qr) -and (Pergunta 'Register QuickTime Player for videos (you choose as default in Windows Settings)?')) {
    & $qr -Exe (Join-Path $dest 'bin\WacOSQuickTime.exe') -AbrirAjustes
    Anota 'QuickTime registered as video app (HKCU\Software\Classes\SequoiaQuickTime.Video; desinstalar.cmd removes)'
}

Anota 'install completed'
Write-Host "`nDone. Quit Shell: Ctrl+Alt+Shift+F12. Emergency (restores Explorer): Ctrl+Alt+Shift+F11."
if (Pergunta 'Open WacOS now?') { Start-Process $exe -WorkingDirectory (Split-Path $exe) }
