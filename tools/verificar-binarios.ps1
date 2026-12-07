# Confere se o build.cmd gerou todos os binarios esperados em bin\ (teste de fumaca do CI).
# Uso: powershell -NoProfile -ExecutionPolicy Bypass -File tools\verificar-binarios.ps1
# Sai com codigo 1 e lista o que faltou, para o GitHub Actions falhar quando um alvo deixa de compilar.
# A lista abaixo e a saida de: build.cmd (padrao), build.cmd janelas, build.cmd dialogo, build.cmd bandeja.
param([string]$Bin = (Join-Path $PSScriptRoot '..\bin'))

$ErrorActionPreference = 'Stop'
$Bin = [System.IO.Path]::GetFullPath($Bin)

$esperados = @(
    # build.cmd (padrao): Shell, Setup, Finder, MenuTeste e os apps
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
    # build.cmd janelas (inclui :titulos)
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
    if ($tam -le 0) { $faltando += "$rel (vazio)"; continue }
    $texto = $tam.ToString('N0', [System.Globalization.CultureInfo]::InvariantCulture)
    '{0,-32} {1,12} bytes' -f $rel, $texto
}

if ($faltando.Count -gt 0) {
    Write-Host ''
    Write-Host "FALTANDO $($faltando.Count) de $($esperados.Count):" -ForegroundColor Red
    $faltando | ForEach-Object { Write-Host "  $_" -ForegroundColor Red }
    exit 1
}

Write-Host ''
Write-Host "OK: $($esperados.Count) binarios presentes em $Bin" -ForegroundColor Green
exit 0
