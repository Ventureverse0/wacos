# Checks if build.cmd generated all expected binaries in bin\ (CI smoke test).
# Usage: powershell -NoProfile -ExecutionPolicy Bypass -File tools\verificar-binarios.ps1
# Exits with code 1 and lists what's missing, so GitHub Actions fails when a target stops compiling.
# The list below is the output of: build.cmd (default), build.cmd janelas, build.cmd dialogo, build.cmd bandeja.
param([string]$Bin = (Join-Path $PSScriptRoot '..\bin'))

$ErrorActionPreference = 'Stop'
$Bin = [System.IO.Path]::GetFullPath($Bin)

$esperados = @(
    # build.cmd (default): Shell, Setup, Finder, MenuTeste and apps
    'WacOSShell.exe'
    'WacOSSetup.exe'
    'WacOSFinder.exe'
    'ferramentas\MenuTeste.exe'
    'WacOSSettings.exe'
    'WacOSActivityMonitor.exe'
    'WacOSTerminal.exe'
    'WacOSCalculator.exe'
    'WacOSNotes.exe'
    'WacOSScreenshot.exe'
    'WacOSPreview.exe'
    'WacOSReminders.exe'
    'WacOSCalendar.exe'
    'WacOSTextEdit.exe'
    'WacOSClock.exe'
    'WacOSWeather.exe'
    'WacOSContacts.exe'
    'WacOSPhotos.exe'
    'WacOSTimeMachine.exe'
    'WacOSMusic.exe'
    'WacOSQuickTime.exe'
    'WacOSForceQuit.exe'
    # build.cmd janelas (includes :titulos)
    'WacOSWindow.dll'
    'WacOSGancho.dll'
    'WacOSTitleBars.exe'
    'WacOSWindow32.dll'
    'WacOSGancho32.dll'
    # build.cmd dialogo
    'DialogoMac.dll'
    'ferramentas\DialogoTeste.exe'
    # build.cmd bandeja
    'ferramentas\BandejaTeste.exe'
)

$faltando = @()
foreach ($rel in $esperados) {
    $p = Join-Path $Bin $rel
    if (-not (Test-Path -LiteralPath $p -PathType Leaf)) { $faltando += $rel; continue }
    $tam = (Get-Item -LiteralPath $p).Length
    if ($tam -le 0) { $faltando += "$rel (empty)"; continue }
    $texto = $tam.ToString('N0', [System.Globalization.CultureInfo]::InvariantCulture)
    '{0,-32} {1,12} bytes' -f $rel, $texto
}

if ($faltando.Count -gt 0) {
    Write-Host ''
    Write-Host "MISSING $($faltando.Count) of $($esperados.Count):" -ForegroundColor Red
    $faltando | ForEach-Object { Write-Host "  $_" -ForegroundColor Red }
    exit 1
}

Write-Host ''
Write-Host "OK: $($esperados.Count) binaries present in $Bin" -ForegroundColor Green
exit 0
