# Removes WacOS installed by instalar.ps1: closes Shell (returning Windows taskbar), removes
# auto-start, shortcut, fonts installer placed, and programs folder.
# Your settings (%APPDATA%\Shell) only go if you say yes.
$ErrorActionPreference = 'Continue'
$dest = Join-Path $env:LOCALAPPDATA 'Programs\WacOS'
$log  = Join-Path $dest 'instalacao.log'
function Pergunta($texto) { (Read-Host "$texto (y/n)").Trim().ToLower().StartsWith('y') }

Write-Host "WacOS - uninstall`n"
if (-not (Pergunta "Remove WacOS from $dest?")) { exit }

# Windows calls (close Shell, return windows, cursor) are done by WacOSShell.exe itself (helper mode,
# src\shell\ajudante.cpp), no embedded C# in script (antivirus flagged it)
# a WacOSShell.exe that already has helper mode (old ones would open Shell instead of helping)
function Ajudante([string[]]$lista) {
    foreach ($e in $lista) {
        if (-not (Test-Path $e)) { continue }
        $b = [IO.File]::ReadAllBytes($e)
        foreach ($o in 0, 1) { if ([Text.Encoding]::Unicode.GetString($b, $o, $b.Length - $o).Contains('--desfazer-janelas')) { return (Resolve-Path $e).Path } }
    }
    return $null
}
$ajudante = Ajudante @((Join-Path $dest 'bin\WacOSShell.exe'), (Join-Path $PSScriptRoot 'bin\WacOSShell.exe'), (Join-Path $PSScriptRoot '..\bin\WacOSShell.exe'))
if ($ajudante -and -not $ajudante.StartsWith($dest)) {  # package's: copied out, install folder removed at end
    $c = Join-Path $env:TEMP 'WacOSShell-ajudante.exe'; Copy-Item $ajudante $c -Force; $ajudante = $c
}
if (Get-Process WacOSShell -ErrorAction SilentlyContinue) {
    if ($ajudante) { Start-Process $ajudante -ArgumentList '--sair' -Wait }
    for ($i = 0; $i -lt 40 -and (Get-Process WacOSShell -ErrorAction SilentlyContinue); $i++) { Start-Sleep -Milliseconds 500 }
}
if (Get-Process WacOSShell -ErrorAction SilentlyContinue) { Write-Host "Shell didn't close: quit with Ctrl+Alt+Shift+F12 and run again."; Read-Host 'Press Enter to exit'; exit }

# Title bars only (WacOSTitleBars, install without Shell): exits returning windows to Windows
if (Get-Process WacOSTitleBars -ErrorAction SilentlyContinue) {
    $tb = Join-Path $dest 'bin\WacOSTitleBars.exe'
    if (Test-Path $tb) { Start-Process $tb -ArgumentList '--sair' -Wait }
    for ($i = 0; $i -lt 20 -and (Get-Process WacOSTitleBars -ErrorAction SilentlyContinue); $i++) { Start-Sleep -Milliseconds 250 }
    Get-Process WacOSTitleBars -ErrorAction SilentlyContinue | Stop-Process -Force
}

# App windows with Mac title bar: Shell tells each to return to normal on exit, but with little
# time (300ms) and once; busy app or hidden window stayed with Mac bar. Here we send again, with
# more time, to all still marked, and verify.
if ($ajudante) {
    $sobrou = (Start-Process $ajudante -ArgumentList '--desfazer-janelas' -Wait -PassThru).ExitCode
    if ($sobrou -gt 0) { Write-Host "$sobrou window(s) didn't respond (app frozen): return to normal when app is closed and reopened." }
}
Get-Process WacOSFinder, WacOSSettings, WacOSActivityMonitor, WacOSTerminal, WacOSCalculator, WacOSNotes, WacOSScreenshot, WacOSWindow32Host,
            WacOSPreview, WacOSReminders, WacOSCalendar, WacOSTextEdit, WacOSClock, WacOSWeather, WacOSContacts, WacOSPhotos,
            WacOSTimeMachine, WacOSMusic, WacOSQuickTime, WacOSForceQuit -ErrorAction SilentlyContinue | Stop-Process -Force
if (-not (Get-Process explorer -ErrorAction SilentlyContinue)) { Start-Process explorer.exe }

# Windows taskbar on other monitors (Shell disables while running and restores on exit; if it didn't restore, restore here)
$cfgAj = Join-Path $env:APPDATA 'Shell\ajustes.txt'
$antes = if (Test-Path $cfgAj) { (Get-Content $cfgAj -Encoding utf8 | Where-Object { $_ -match '^barra_windows_monitores_antes=(.+)$' } | Select-Object -First 1) } else { $null }
if ($antes -match '=(.+)$') {
    $v = $Matches[1].Trim(); $adv = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced'
    if ($v -eq 'x') { Remove-ItemProperty $adv -Name MMTaskbarEnabled -ErrorAction SilentlyContinue } else { Set-ItemProperty $adv -Name MMTaskbarEnabled -Value ([int]$v) -Type DWord }
    (Get-Content $cfgAj -Encoding utf8) | Where-Object { $_ -notmatch '^barra_windows_monitores_antes=' } | Set-Content $cfgAj -Encoding utf8
    Write-Host 'Windows taskbar on other monitors restored.'
}

Unregister-ScheduledTask -TaskName 'WacOS' -Confirm:$false -ErrorAction SilentlyContinue
Unregister-ScheduledTask -TaskName 'SequoiaShell' -Confirm:$false -ErrorAction SilentlyContinue  # old name
Unregister-ScheduledTask -TaskName 'WacOS Title Bars' -Confirm:$false -ErrorAction SilentlyContinue  # title bars only
# folders go back to opening in Explorer (undo --padrao on)
$finder = Join-Path $dest 'bin\WacOSFinder.exe'
if (Test-Path $finder) { Start-Process $finder -ArgumentList '--quieto', '--padrao', 'off' -Wait }
Remove-Item (Join-Path ([Environment]::GetFolderPath('Programs')) 'WacOS.lnk') -ErrorAction SilentlyContinue
Remove-Item (Join-Path ([Environment]::GetFolderPath('Programs')) 'WacOS') -Recurse -Force -ErrorAction SilentlyContinue  # standalone app shortcuts

# extras: Open/Save dialog and system icons return to Windows. Decide by what's actually applied
# (keys and backups), not just log: old install, updated, or lost log also reverts.
$dlg = $false
foreach ($raiz in 'HKCU:\Software\Classes\CLSID', 'HKCU:\Software\Classes\WOW6432Node\CLSID') {
    foreach ($clsid in '{DC1C5A9C-E88A-4dde-A5A1-60F82A20AEF7}', '{C0B4E2F3-BA21-4773-8DBA-335EC946EB8B}') {
        $k = "$raiz\$clsid"
        if ((Test-Path $k) -and ((Get-ItemProperty "$k\InprocServer32" -ErrorAction SilentlyContinue).'(default)' -match 'DialogoMac')) { Remove-Item -Recurse -Force $k; $dlg = $true }
    }
}
if ($dlg) { Write-Host 'Windows Open/Save dialog restored.' }
$docs = Join-Path $dest 'docs'
if ((Test-Path "$docs\backup-icones-sistema.json") -or (Test-Path "$docs\backup-desktopini") -or (Test-Path "$docs\backup-icones-maquina.json")) {
    if (Test-Path "$dest\tools\icones-sistema.ps1") {
        Write-Host 'Restoring Windows icons (if it asks for admin, accept: it's to undo the folders part)...'
        & powershell -NoProfile -ExecutionPolicy Bypass -File "$dest\tools\icones-sistema.ps1" -Desfazer
        Get-Content "$dest\bin\icones-sistema\ultima-execucao*.txt" -ErrorAction SilentlyContinue | ForEach-Object { Write-Host "  $_" }
        if ((Test-Path "$docs\backup-icones-sistema.json") -or (Test-Path "$docs\backup-desktopini") -or (Test-Path "$docs\backup-icones-maquina.json")) {
            Write-Host 'Some icons didn't revert. Install folder stays (backups are in it); run uninstall again.'
            Read-Host 'Press Enter to exit'; exit
        }
        Write-Host 'Windows icons restored.'
    } else { Write-Host "Mac icons are applied, but $dest\tools\icones-sistema.ps1 is missing to undo. Nothing was deleted."; Read-Host 'Press Enter to exit'; exit }
}

# Leopard theme enabled: its cursor (in $dest\cursor\Leopard, which will be deleted) gives way to what
# Shell saved on theme enter (%APPDATA%\Shell\cursor-antes.txt, role=path)
$curAntes = Join-Path $env:APPDATA 'Shell\cursor-antes.txt'
$curReg = 'HKCU:\Control Panel\Cursors'
if ((Test-Path $curAntes) -and ((Get-ItemProperty $curReg -ErrorAction SilentlyContinue).Arrow -like "$dest\cursor\Leopard\*")) {
    foreach ($l in Get-Content $curAntes -Encoding utf8) { if ($l -match '^([^=]+)=(.*)$') { Set-ItemProperty $curReg -Name $Matches[1] -Value $Matches[2] } }
    Remove-Item $curAntes -ErrorAction SilentlyContinue
    if ($ajudante) { Start-Process $ajudante -ArgumentList '--aplicar-cursor' -Wait }
    Write-Host 'Pre-Leopard theme cursor restored.'
}

# cursor: restore what was before
if (Test-Path $log) {
    $creg = 'HKCU:\Control Panel\Cursors'
    $voltou = $false
    foreach ($l in Get-Content $log) {
        if ($l -match 'cursor-antes: ([^=]+)=(.*)$') { Set-ItemProperty $creg -Name $Matches[1] -Value $Matches[2]; $voltou = $true }
    }
    if ($voltou) {
        if ($ajudante) { Start-Process $ajudante -ArgumentList '--aplicar-cursor' -Wait }
    }
}

# fonts and registry entries installer logged
if (Test-Path $log) {
    foreach ($l in Get-Content $log) {
        if ($l -match 'registro: (.+?) \| (.+?) = (.+)$') { Remove-ItemProperty -Path $Matches[1] -Name $Matches[2] -ErrorAction SilentlyContinue }
        elseif ($l -match 'fonte: (.+)$') { Remove-Item $Matches[1] -ErrorAction SilentlyContinue }
    }
}
Remove-Item 'HKCU:\Software\ShellProprio' -Recurse -Force -ErrorAction SilentlyContinue  # bar colors and window DLL options
Remove-Item 'HKCU:\Software\Classes\AppUserModelId\WacOS.Atualizacao' -Recurse -Force -ErrorAction SilentlyContinue  # update notification sender
# QuickTime registered as video app (tools\quicktime-registrar.ps1)
$qr = Join-Path $dest 'tools\quicktime-registrar.ps1'; if (Test-Path $qr) { & $qr -Desfazer }
# Music registered as audio app (tools\musica-registrar.ps1): leaves "Open with" and default apps
$mr = Join-Path $dest 'tools\musica-registrar.ps1'
if (Test-Path $mr) { & $mr -Desfazer } else {
    foreach ($e in '.mp3', '.m4a', '.flac', '.wav', '.aac', '.ogg', '.wma', '.aif', '.aiff', '.opus') { Remove-ItemProperty "HKCU:\Software\Classes\$e\OpenWithProgids" -Name 'SequoiaMusic.Audio' -ErrorAction SilentlyContinue }
    Remove-Item 'HKCU:\Software\Classes\SequoiaMusic.Audio', 'HKCU:\Software\Classes\Applications\WacOSMusic.exe', 'HKCU:\Software\SequoiaShell\Musica' -Recurse -ErrorAction SilentlyContinue
    Remove-ItemProperty 'HKCU:\Software\RegisteredApplications' -Name 'Música (Sequoia)', 'WacOS Music' -ErrorAction SilentlyContinue
}
Remove-Item $dest -Recurse -Force -ErrorAction SilentlyContinue
if (Test-Path $dest) { Write-Host "Some files were in use; delete $dest after rebooting PC." }

$cfg = Join-Path $env:APPDATA 'Shell'
if ((Test-Path $cfg) -and (Pergunta "Also delete your settings ($cfg)?")) { Remove-Item $cfg -Recurse -Force -ErrorAction SilentlyContinue }

# Full cleanup (optional, in a box): Windows caches Mac icons in icon and thumbnail caches
# and they kept appearing after uninstall; also leftover folders and keys from old versions.
Add-Type -AssemblyName System.Windows.Forms
$resp = [System.Windows.Forms.MessageBox]::Show(
    "Also clean Windows icon and thumbnail caches and WacOS leftovers?`n`n" +
    "- icon and thumbnail caches (Windows rebuilds on its own; stuck Mac icons disappear)`n" +
    "- old version folders (Sequoia Shell), Finder, old binaries`n" +
    "- leftover WacOS registry keys`n`n" +
    "Desktop and Windows taskbar will flash for a few seconds.",
    'WacOS - cleanup', [System.Windows.Forms.MessageBoxButtons]::YesNo, [System.Windows.Forms.MessageBoxIcon]::Question)
if ($resp -eq [System.Windows.Forms.DialogResult]::Yes) {
    # Explorer holds cache files: close, delete, reopen
    Stop-Process -Name explorer -Force -ErrorAction SilentlyContinue
    Start-Sleep -Milliseconds 800
    $exp = Join-Path $env:LOCALAPPDATA 'Microsoft\Windows\Explorer'
    Remove-Item (Join-Path $env:LOCALAPPDATA 'IconCache.db') -Force -ErrorAction SilentlyContinue
    Get-ChildItem $exp -Filter 'iconcache_*.db' -ErrorAction SilentlyContinue | Remove-Item -Force -ErrorAction SilentlyContinue
    Get-ChildItem $exp -Filter 'thumbcache_*.db' -ErrorAction SilentlyContinue | Remove-Item -Force -ErrorAction SilentlyContinue
    Start-Process explorer.exe
    Start-Process ie4uinit.exe -ArgumentList '-show' -ErrorAction SilentlyContinue  # tells Windows to reread icons
    # leftovers: old install (only if Mac cursor no longer in use), Finder, old binaries, registry
    $velho = Join-Path $env:LOCALAPPDATA 'Programs\SequoiaShell'
    $cursorEmUso = (Get-ItemProperty 'HKCU:\Control Panel\Cursors' -ErrorAction SilentlyContinue).Arrow -like "$velho*"
    if ((Test-Path $velho) -and -not $cursorEmUso) { Remove-Item $velho -Recurse -Force -ErrorAction SilentlyContinue }
    foreach ($p in (Join-Path $env:APPDATA 'Arquivos'), (Join-Path $env:LOCALAPPDATA 'SequoiaBinariosAntigos')) {
        if (Test-Path $p) { Remove-Item $p -Recurse -Force -ErrorAction SilentlyContinue }
    }
    foreach ($k in 'HKCU:\Software\SequoiaShell', 'HKCU:\Software\Classes\SequoiaMusic.Audio', 'HKCU:\Software\Classes\SequoiaQuickTime.Video',
                   'HKCU:\Software\Classes\Applications\WacOSMusic.exe', 'HKCU:\Software\Classes\Applications\WacOSQuickTime.exe',
                   'HKCU:\Software\Classes\Applications\SequoiaMusic.exe', 'HKCU:\Software\Classes\Applications\SequoiaQuickTime.exe') {
        Remove-Item $k -Recurse -Force -ErrorAction SilentlyContinue
    }
    Write-Host 'Icon cache and WacOS leftovers cleaned.'
}
Write-Host 'WacOS removed.'
Read-Host 'Press Enter to close'
