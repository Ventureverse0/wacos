# Registers Music (WacOSMusic.exe) as user audio app (HKCU): appears in "Open with" and in
# Settings > Apps > Default apps, where user chooses Music as default (Windows doesn't let
# a program change the default on its own). -Desfazer deletes everything created here.
#   powershell -File tools\musica-registrar.ps1 [-Exe <path to WacOSMusic.exe>] [-Desfazer] [-AbrirAjustes]
param([string]$Exe = (Join-Path (Split-Path $PSScriptRoot -Parent) 'bin\WacOSMusic.exe'), [switch]$Desfazer, [switch]$AbrirAjustes)
$ErrorActionPreference = 'Stop'
$prog = 'SequoiaMusic.Audio'
$exts = '.mp3', '.m4a', '.flac', '.wav', '.aac', '.ogg', '.wma', '.aif', '.aiff', '.opus'
$cls = 'HKCU:\Software\Classes'
$capKey = 'HKCU:\Software\SequoiaShell\Musica\Capabilities'
$regName = 'WacOS Music'
$regAntigo = 'Música (Sequoia)'  # old version name (in Portuguese: appeared like this in Default apps, issue #2)

if ($Desfazer) {
    foreach ($e in $exts) { Remove-ItemProperty "$cls\$e\OpenWithProgids" -Name $prog -ErrorAction SilentlyContinue }
    Remove-Item "$cls\$prog" -Recurse -ErrorAction SilentlyContinue
    Remove-Item "$cls\Applications\WacOSMusic.exe" -Recurse -ErrorAction SilentlyContinue
    Remove-ItemProperty 'HKCU:\Software\RegisteredApplications' -Name $regName, $regAntigo -ErrorAction SilentlyContinue
    Remove-Item 'HKCU:\Software\SequoiaShell\Musica' -Recurse -ErrorAction SilentlyContinue
    "Music: registration undone"
} else {
    if (-not (Test-Path $Exe)) { throw "didn't find $Exe" }
    $cmd = "`"$Exe`" `"%1`""
    New-Item "$cls\$prog\shell\open\command" -Force | Out-Null
    Set-ItemProperty "$cls\$prog" -Name '(default)' -Value 'Audio File'
    Set-ItemProperty "$cls\$prog" -Name 'FriendlyTypeName' -Value 'Audio File'
    New-Item "$cls\$prog\DefaultIcon" -Force | Out-Null
    Set-ItemProperty "$cls\$prog\DefaultIcon" -Name '(default)' -Value "`"$Exe`",0"
    Set-ItemProperty "$cls\$prog\shell\open\command" -Name '(default)' -Value $cmd
    New-Item "$cls\Applications\WacOSMusic.exe\shell\open\command" -Force | Out-Null
    Set-ItemProperty "$cls\Applications\WacOSMusic.exe" -Name 'FriendlyAppName' -Value 'Music'
    Set-ItemProperty "$cls\Applications\WacOSMusic.exe\shell\open\command" -Name '(default)' -Value $cmd
    New-Item "$cls\Applications\WacOSMusic.exe\SupportedTypes" -Force | Out-Null
    New-Item "$capKey\FileAssociations" -Force | Out-Null
    Set-ItemProperty $capKey -Name 'ApplicationName' -Value 'Music'
    Set-ItemProperty $capKey -Name 'ApplicationDescription' -Value 'WacOS Music'
    Set-ItemProperty $capKey -Name 'ApplicationIcon' -Value "`"$Exe`",0"
    foreach ($e in $exts) {
        # without -Force on existing key: New-Item -Force recreates key and erased other apps from it
        if (-not (Test-Path "$cls\$e\OpenWithProgids")) { New-Item "$cls\$e\OpenWithProgids" -Force | Out-Null }
        New-ItemProperty "$cls\$e\OpenWithProgids" -Name $prog -PropertyType None -Value ([byte[]]@()) -Force | Out-Null
        Set-ItemProperty "$cls\Applications\WacOSMusic.exe\SupportedTypes" -Name $e -Value ''
        Set-ItemProperty "$capKey\FileAssociations" -Name $e -Value $prog
    }
    # same: with -Force key was recreated and all apps registered in Windows disappeared from it
    if (-not (Test-Path 'HKCU:\Software\RegisteredApplications')) { New-Item 'HKCU:\Software\RegisteredApplications' -Force | Out-Null }
    Remove-ItemProperty 'HKCU:\Software\RegisteredApplications' -Name $regAntigo -ErrorAction SilentlyContinue
    Set-ItemProperty 'HKCU:\Software\RegisteredApplications' -Name $regName -Value 'Software\SequoiaShell\Musica\Capabilities'
    "Music registered ($Exe)"
}
# notify Explorer that associations changed
# notify Explorer: via WacOSShell.exe (helper mode), no embedded C# in script
$ajudante = Join-Path $PSScriptRoot '..\bin\WacOSShell.exe'
function AvisarIcones { if (Test-Path $ajudante) { Start-Process $ajudante -ArgumentList '--avisar-icones' -Wait } }
AvisarIcones
if ($AbrirAjustes -and -not $Desfazer) { Start-Process ("ms-settings:defaultapps?registeredAppUser=" + [uri]::EscapeDataString($regName)) }
