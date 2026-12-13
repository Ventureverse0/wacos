# Builds WacOS installer for another PC: dist\WacOS-YYYY-MM-DD.zip
# Inside: programs (no logs or test tools), icons, sounds, SF fonts installed on this
# PC, the Mac cursor in use, and instalar.cmd / desinstalar.cmd. On other PC: extract and run instalar.cmd.
# Icons, sounds, fonts and Mac cursor are from Apple: package is for personal use only, on your PCs.
# -SemSistema: without what modifies Windows itself (Mac Open/Save dialog injected into programs and system
# icons swapped in registry); the rest (apps, Dock, Finder, fonts, optional cursor) continues
# -Atualizacao (GitHub Actions): update-only package: no fonts, cursor, or this PC's settings; -Zip chooses the name
param([switch]$SemAjustes, [switch]$SemSistema, [switch]$Atualizacao, [string]$Zip = '')
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$bin  = Join-Path $root 'bin'
$data = Get-Date -Format 'yyyy-MM-dd'
$pkg  = Join-Path $root "dist\WacOS"
$zip  = if ($Zip) { $Zip } else { Join-Path $root "dist\WacOS-$data.zip" }
if ($Atualizacao) { $SemAjustes = $true }

if (Test-Path $pkg) { Remove-Item $pkg -Recurse -Force }
New-Item -ItemType Directory -Force "$pkg\bin" | Out-Null

# programs: only what Shell uses (bin\ferramentas, bin\obj, logs and .run/.old copies stay out)
$progs = 'WacOSShell.exe', 'WacOSFinder.exe', 'WacOSSettings.exe', 'WacOSActivityMonitor.exe', 'WacOSTerminal.exe',
         'WacOSCalculator.exe', 'WacOSNotes.exe', 'WacOSScreenshot.exe', 'WacOSPreview.exe', 'WacOSReminders.exe', 'WacOSCalendar.exe', 'WacOSTextEdit.exe', 'WacOSClock.exe', 'WacOSWeather.exe', 'WacOSContacts.exe', 'WacOSPhotos.exe', 'WacOSTimeMachine.exe', 'WacOSMusic.exe', 'WacOSQuickTime.exe', 'WacOSForceQuit.exe', 'WacOSTitleBars.exe', 'WacOSWindow.dll', 'WacOSWindow32.dll', 'WacOSGancho.dll', 'WacOSGancho32.dll',
         'DialogoMac.dll', 'DialogoMac32.dll'
if ($SemSistema) { $progs = $progs | Where-Object { $_ -notlike 'DialogoMac*' } }
$progs += 'versao.txt'  # version (GitHub Actions writes; updater compares)
if (Test-Path "$bin\WacOSTroca.exe") { $progs += 'WacOSTroca.exe' }  # BETA-TEST: switch to Rust edition (comes from publicar.ps1)
foreach ($p in $progs) {
    if (Test-Path "$bin\$p") { Copy-Item "$bin\$p" "$pkg\bin\$p" } else { Write-Host "missing: bin\$p" }
}

# optional installer extras: Mac icons in Windows itself and Mac Open/Save dialog
# (scripts find things by parent folder: <install>\bin\icones-sistema and <install>\docs)
# UNDO scripts always go (even with -SemSistema): a PC that got these extras from an old package
# needs them for uninstall to restore icons and Windows dialog
New-Item -ItemType Directory -Force "$pkg\tools" | Out-Null
foreach ($s in 'icones-sistema.ps1', 'icones-sistema-extra.ps1', 'dialogo-desligar.ps1', 'musica-registrar.ps1', 'quicktime-registrar.ps1', 'atualizar-github.ps1', 'baixar-apple.ps1') { Copy-Item "$PSScriptRoot\$s" "$pkg\tools\$s" }
if (-not $SemSistema) {
    New-Item -ItemType Directory -Force "$pkg\bin\icones-sistema" | Out-Null
    Get-ChildItem "$bin\icones-sistema" -File | Where-Object { $_.Extension -in '.ico', '.ps1' } | Copy-Item -Destination "$pkg\bin\icones-sistema"
    Copy-Item "$PSScriptRoot\dialogo-ligar.ps1" "$pkg\tools\dialogo-ligar.ps1"
}

# icons and sounds (entire folder of each, with icones\leopard: Mac OS X Leopard theme released 20/11/2026)
foreach ($pasta in 'icones', 'sons') {
    if (Test-Path "$root\$pasta") { robocopy "$root\$pasta" "$pkg\$pasta" /E /NFL /NDL /NJH /NJS /NP | Out-Null }
}
# Leopard theme cursor (Shell applies on theme enter and restores previous on exit: ponteiro::TemaLeopard)
if (Test-Path "$root\cursor\Leopard") { robocopy "$root\cursor\Leopard" "$pkg\cursor-leopard\Leopard" /E /NFL /NDL /NJH /NJS /NP | Out-Null }

# SF fonts installed on this PC (per-user and system)
if (-not $Atualizacao) {
New-Item -ItemType Directory -Force "$pkg\fontes" | Out-Null
foreach ($d in (Join-Path $env:LOCALAPPDATA 'Microsoft\Windows\Fonts'), (Join-Path $env:WINDIR 'Fonts')) {
    # only families and weights apps use (Text, Display, Rounded, Mono; Light to Heavy; italic only in
    # Text, for Notes). Without this package exceeded 230 MB (variable "SF Pro" alone is 40 MB)
    Get-ChildItem $d -File -ErrorAction SilentlyContinue | Where-Object {
        $n = $_.Name
        $n -match '^SF' -and $_.Extension -in '.otf', '.ttf' -and $n -notmatch '^SF-Pro(-Italic)?\.ttf$' -and
        $n -notmatch '(?i)ultralight|thin|black' -and ($n -notmatch '(?i)italic' -or $n -match '^SF-Pro-Text')
    } |
        ForEach-Object { if (-not (Test-Path "$pkg\fontes\$($_.Name)")) { Copy-Item $_.FullName "$pkg\fontes\" } }
}
}

# cursor in use (if it's a custom scheme folder): its folder and role=file map
$creg = Get-ItemProperty 'HKCU:\Control Panel\Cursors'
# with Leopard theme active on this PC the cursor in use is Leopard's (that goes separately in cursor-leopard): goes what Shell saved
# before switching (%APPDATA%\Shell\cursor-antes.txt, role=path), the Tahoe cursor
$antes = Join-Path $env:APPDATA 'Shell\cursor-antes.txt'
if ((Split-Path (Split-Path $creg.Arrow) -Leaf) -eq 'Leopard' -and (Test-Path $antes)) {
    $creg = [pscustomobject]@{}
    foreach ($l in Get-Content $antes -Encoding utf8) { if ($l -match '^([^=]+)=(.*)$') { $creg | Add-Member -NotePropertyName $Matches[1] -NotePropertyValue $Matches[2] -Force } }
}
$arrow = $creg.Arrow
if (-not $Atualizacao -and $arrow -and (Test-Path $arrow)) {
    $cdir = Split-Path $arrow
    $nome = Split-Path $cdir -Leaf
    robocopy $cdir "$pkg\cursor\$nome" /E /NFL /NDL /NJH /NJS /NP | Out-Null
    $mapa = foreach ($papel in 'AppStarting', 'Arrow', 'Crosshair', 'Hand', 'Help', 'IBeam', 'No', 'NWPen', 'Person', 'Pin', 'SizeAll',
                               'SizeNESW', 'SizeNS', 'SizeNWSE', 'SizeWE', 'UpArrow', 'Wait') {
        $v = $creg.$papel
        if ($v -and (Split-Path $v) -eq $cdir) { "$papel=$(Split-Path $v -Leaf)" }
    }
    Set-Content -Encoding utf8 "$pkg\cursor\cursores.txt" $mapa
}

# this PC's settings (running as you, not Claude: his AppData is another copy)
if (-not $SemAjustes) {
    $cfg = Join-Path $env:APPDATA 'Shell'
    New-Item -ItemType Directory -Force "$pkg\ajustes" | Out-Null
    $cfgs = 'ajustes.txt', 'janelas-excluidas.txt', 'dialogo.txt', 'mesa.txt'
    if ($SemSistema) { $cfgs = $cfgs | Where-Object { $_ -ne 'dialogo.txt' } }
    foreach ($f in $cfgs) {
        if (Test-Path "$cfg\$f") { Copy-Item "$cfg\$f" "$pkg\ajustes\$f" }
    }
    # what's only valid on this PC: old Windows taskbar value on other monitors (Shell would restore
    # this PC's on the other) and Dock monitor (monitor name is this PC's)
    $aj = "$pkg\ajustes\ajustes.txt"
    if (Test-Path $aj) {
        $linhas = Get-Content $aj -Encoding utf8 | Where-Object { $_ -notmatch '^(barra_windows_monitores_antes|dock_monitor)=' }
        Set-Content $aj $linhas -Encoding utf8
    }
}

Copy-Item "$root\instalador\*" $pkg
Copy-Item "$root\LICENSE" "$pkg\LICENSE.txt"  # license goes with package (no redistribution)
# single installer (install, update, uninstall), at package root: what the person opens
if (Test-Path "$bin\WacOSSetup.exe") { Copy-Item "$bin\WacOSSetup.exe" "$pkg\WacOSSetup.exe" } else { Write-Host 'missing: bin\WacOSSetup.exe' }
if (Test-Path $zip) { Remove-Item $zip }

# nothing in package carries the Windows account path (/DEBUG wrote .pdb path in WacOSShell.exe):
# only the path form "\Users\<account>" counts; the bare name is too common (account "ADMIN" hits "administrator")
# searches UTF-8 and UTF-16, case-insensitive; ajustes\ stays out (personal, publicar.ps1 doesn't take it)
$latin1 = [Text.Encoding]::GetEncoding(28591)  # one byte = one char
$marcas = foreach ($conta in @($env:USERNAME, (Split-Path $env:USERPROFILE -Leaf)) | Select-Object -Unique) {
    if ($conta) {
        foreach ($sep in '\', '/') {
            $p = $sep + 'Users' + $sep + $conta
            $latin1.GetString([Text.Encoding]::UTF8.GetBytes($p)); $latin1.GetString([Text.Encoding]::Unicode.GetBytes($p))
        }
    }
}
if (-not $marcas) { throw 'account check: USERNAME and USERPROFILE empty' }
$raizPkg = (Get-Item $pkg).FullName
$vazou = foreach ($arq in Get-ChildItem $pkg -Recurse -File -Force) {
    $rel = $arq.FullName.Substring($raizPkg.Length + 1)
    if ($rel -like 'ajustes\*') { continue }
    $texto = $latin1.GetString([IO.File]::ReadAllBytes($arq.FullName))
    foreach ($m in $marcas) { if ($texto.IndexOf($m, [StringComparison]::OrdinalIgnoreCase) -ge 0) { $rel; break } }
}
if ($vazou) {
    Remove-Item $pkg -Recurse -Force
    throw "package cancelled, Windows account name appears in: $($vazou -join ', ')"
}
Compress-Archive -Path "$pkg\*" -DestinationPath $zip -CompressionLevel Optimal
Remove-Item $pkg -Recurse -Force
"Done: $zip ({0:N0} MB)" -f ((Get-Item $zip).Length / 1MB)