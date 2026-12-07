# Runs INSIDE VM, as admin: swaps C:\Windows\System32\AuthUX.dll with C:\SequoiaMac\AuthUX-novo.dll
# without reboot (old one, if in use by LogonUI, is renamed to AuthUX-old-HHmmss.dll).
# Result in C:\Users\Public\AuthUX-trocar.txt
$r = @("$(Get-Date -Format s) swap AuthUX")
try {
    $novo = 'C:\SequoiaMac\AuthUX-novo.dll'
    $alvo = 'C:\Windows\System32\AuthUX.dll'
    if (-not (Test-Path $novo)) { throw "didn't find $novo" }
    Get-ChildItem 'C:\Windows\System32\AuthUX-old-*.dll' -ErrorAction SilentlyContinue | Remove-Item -Force -ErrorAction SilentlyContinue
    if (Test-Path $alvo) {
        takeown.exe /f $alvo /a 2>&1 | Out-Null
        icacls.exe $alvo /grant '*S-1-5-32-544:F' /q 2>&1 | Out-Null
        Rename-Item $alvo ("AuthUX-old-{0}.dll" -f (Get-Date -Format 'HHmmss')) -ErrorAction Stop
    }
    Copy-Item $novo $alvo -Force -ErrorAction Stop
    $r += "swapped: $((Get-Item $alvo).Length) bytes"
} catch { $r += "error: $($_.Exception.Message)" }
$r | Set-Content 'C:\Users\Public\AuthUX-trocar.txt' -Encoding utf8