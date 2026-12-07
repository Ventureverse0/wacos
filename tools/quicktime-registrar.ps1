# Registers QuickTime Player (WacOSQuickTime.exe) as user video app (HKCU): appears in "Open with" and in
# Settings > Apps > Default apps, where user chooses QuickTime as default (Windows doesn't let
# a program change the default on its own). -Desfazer deletes everything created here.
#   powershell -File tools\quicktime-registrar.ps1 [-Exe <path to WacOSQuickTime.exe>] [-Desfazer] [-AbrirAjustes]
param([string]$Exe = (Join-Path (Split-Path $PSScriptRoot -Parent) 'bin\WacOSQuickTime.exe'), [switch]$Desfazer, [switch]$AbrirAjustes)
$ErrorActionPreference = 'Stop'
$prog = 'SequoiaQuickTime.Video'
$exts = '.mp4', '.mov', '.m4v', '.mkv', '.avi', '.wmv', '.webm', '.mpg', '.mpeg', '.3gp'
$cls = 'HKCU:\Software\Classes'
$capKey = 'HKCU:\Software\SequoiaShell\QuickTime\Capabilities'
$regName = 'WacOS QuickTime Player'
$regAntigo = 'QuickTime Player (Sequoia)'  # old version name

if ($Desfazer) {
    foreach ($e in $exts) { Remove-ItemProperty "$cls\$e\OpenWithProgids" -Name $prog -ErrorAction SilentlyContinue }
    Remove-Item "$cls\$prog" -Recurse -ErrorAction SilentlyContinue
    Remove-Item "$cls\Applications\WacOSQuickTime.exe" -Recurse -ErrorAction SilentlyContinue
    Remove-ItemProperty 'HKCU:\Software\RegisteredApplications' -Name $regName, $regAntigo -ErrorAction SilentlyContinue
    Remove-Item 'HKCU:\Software\SequoiaShell\QuickTime' -Recurse -ErrorAction SilentlyContinue
    "QuickTime: registration undone"
} else {
    if (-not (Test-Path $Exe)) { throw "didn't find $Exe" }
    $cmd = "`"$Exe`" `"%1`""
    New-Item "$cls\$prog\shell\open\command" -Force | Out-Null
    Set-ItemProperty "$cls\$prog" -Name '(default)' -Value 'Movie'
    Set-ItemProperty "$cls\$prog" -Name 'FriendlyTypeName' -Value 'Movie'
    New-Item "$cls\$prog\DefaultIcon" -Force | Out-Null
    Set-ItemProperty "$cls\$prog\DefaultIcon" -Name '(default)' -Value "`"$Exe`",0"
    Set-ItemProperty "$cls\$prog\shell\open\command" -Name '(default)' -Value $cmd
    New-Item "$cls\Applications\WacOSQuickTime.exe\shell\open\command" -Force | Out-Null
    Set-ItemProperty "$cls\Applications\WacOSQuickTime.exe" -Name 'FriendlyAppName' -Value 'QuickTime Player'
    Set-ItemProperty "$cls\Applications\WacOSQuickTime.exe\shell\open\command" -Name '(default)' -Value $cmd
    New-Item "$cls\Applications\WacOSQuickTime.exe\SupportedTypes" -Force | Out-Null
    New-Item "$capKey\FileAssociations" -Force | Out-Null
    Set-ItemProperty $capKey -Name 'ApplicationName' -Value 'QuickTime Player'
    Set-ItemProperty $capKey -Name 'ApplicationDescription' -Value 'WacOS QuickTime Player'
    Set-ItemProperty $capKey -Name 'ApplicationIcon' -Value "`"$Exe`",0"
    foreach ($e in $exts) {
        # without -Force on existing key: New-Item -Force recreates key and erased other apps from it
        if (-not (Test-Path "$cls\$e\OpenWithProgids")) { New-Item "$cls\$e\OpenWithProgids" -Force | Out-Null }
        New-ItemProperty "$cls\$e\OpenWithProgids" -Name $prog -PropertyType None -Value ([byte[]]@()) -Force | Out-Null
        Set-ItemProperty "$cls\Applications\WacOSQuickTime.exe\SupportedTypes" -Name $e -Value ''
        Set-ItemProperty "$capKey\FileAssociations" -Name $e -Value $prog
    }
    # same: with -Force key was recreated and all apps registered in Windows disappeared from it
    if (-not (Test-Path 'HKCU:\Software\RegisteredApplications')) { New-Item 'HKCU:\Software\RegisteredApplications' -Force | Out-Null }
    Remove-ItemProperty 'HKCU:\Software\RegisteredApplications' -Name $regAntigo -ErrorAction SilentlyContinue
    Set-ItemProperty 'HKCU:\Software\RegisteredApplications' -Name $regName -Value 'Software\SequoiaShell\QuickTime\Capabilities'
    "QuickTime registered ($Exe)"
}
# notify Explorer that associations changed
# notify Explorer: via WacOSShell.exe (helper mode), no embedded C# in script
$ajudante = Join-Path $PSScriptRoot '..\bin\WacOSShell.exe'
function AvisarIcones { if (Test-Path $ajudante) { Start-Process $ajudante -ArgumentList '--avisar-icones' -Wait } }
AvisarIcones
if ($AbrirAjustes -and -not $Desfazer) { Start-Process ("ms-settings:defaultapps?registeredAppUser=" + [uri]::EscapeDataString($regName)) }
