# Enables Mac-style Open/Save dialog (DialogoMac.dll) for current user only (HKCU),
# for 64-bit programs (DialogoMac.dll) and 32-bit programs (DialogoMac32.dll).
# Only programs listed in %APPDATA%\Shell\dialogo.txt use the Finder ("*" = all); others
# get the original Windows dialog. Undo: tools\dialogo-desligar.ps1
$bin = (Resolve-Path "$PSScriptRoot\..\bin").Path
$alvos = @(@{ raiz = 'HKCU:\Software\Classes\CLSID'; dll = "$bin\DialogoMac.dll" })
if (Test-Path "$bin\DialogoMac32.dll") { $alvos += @{ raiz = 'HKCU:\Software\Classes\WOW6432Node\CLSID'; dll = "$bin\DialogoMac32.dll" } }
foreach ($a in $alvos) {
    foreach ($clsid in '{DC1C5A9C-E88A-4dde-A5A1-60F82A20AEF7}', '{C0B4E2F3-BA21-4773-8DBA-335EC946EB8B}') {
        $k = "$($a.raiz)\$clsid\InprocServer32"
        New-Item -Force $k | Out-Null
        Set-ItemProperty $k -Name '(default)' -Value $a.dll
        Set-ItemProperty $k -Name 'ThreadingModel' -Value 'Apartment'
    }
}
$lista = Join-Path $env:APPDATA 'Shell\dialogo.txt'
if (-not (Test-Path $lista)) { New-Item -ItemType Directory -Force (Split-Path $lista) | Out-Null; Set-Content -Encoding utf8 $lista "dialogoteste.exe" }
"Enabled ($($alvos.Count) architecture(s)). Programs in list ($lista):"; Get-Content $lista
