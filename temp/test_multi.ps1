$ErrorActionPreference = 'Stop'
Add-Type -Namespace W -Name U -MemberDefinition @'
[DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
'@
$root = 'E:\OS\WacOS'
$exe = Join-Path $root 'bin\WacOSFinder.exe'
$dir = Join-Path $root 'temp\multitest'
New-Item -ItemType Directory -Force -Path $dir | Out-Null
foreach ($n in 'a.txt', 'b.txt', 'c.txt') { Set-Content -Path (Join-Path $dir $n) -Value $n }
$res = Join-Path $root 'temp\multi_result.txt'
$log = Join-Path $root 'bin\arquivos.log'
if (Test-Path $res) { Remove-Item $res }
$before = (Get-Item $log).Length

$p = Start-Process -FilePath $exe -ArgumentList "`"$dir`" --escolher abrir --multi --resultado `"$res`" --padrao" -PassThru
$h = [IntPtr]::Zero
for ($i = 0; $i -lt 40 -and $h -eq [IntPtr]::Zero; $i++) {
    Start-Sleep -Milliseconds 250
    $q = Get-Process -Id $p.Id -ErrorAction SilentlyContinue
    if ($q) { $h = $q.MainWindowHandle }
}
if ($h -eq [IntPtr]::Zero) { Write-Host 'NO WINDOW'; Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue; exit 1 }
Start-Sleep -Seconds 2

function MakeLP([int]$x, [int]$y) { [IntPtr](($y -shl 16) -bor ($x -band 0xFFFF)) }

[void][W.U]::PostMessageW($h, 0x0201, [IntPtr]1, (MakeLP 300 300))
Start-Sleep -Milliseconds 80
[void][W.U]::PostMessageW($h, 0x0200, [IntPtr]1, (MakeLP 500 200))
Start-Sleep -Milliseconds 80
[void][W.U]::PostMessageW($h, 0x0200, [IntPtr]1, (MakeLP 700 60))
Start-Sleep -Milliseconds 80
[void][W.U]::PostMessageW($h, 0x0202, [IntPtr]0, (MakeLP 700 60))
Start-Sleep -Milliseconds 500

[void][W.U]::PostMessageW($h, 0x0100, [IntPtr]13, [IntPtr]1)
Start-Sleep -Seconds 1

if (Test-Path $res) {
    Write-Host '--- result file:'
    Get-Content $res | ForEach-Object { Write-Host "RES| $_" }
} else {
    Write-Host '--- NO RESULT FILE'
}
$fs = [System.IO.File]::Open($log, 'Open', 'Read', 'ReadWrite')
$fs.Seek($before, 'Begin') | Out-Null
$sr = New-Object System.IO.StreamReader($fs, [System.Text.Encoding]::UTF8)
$txt = $sr.ReadToEnd(); $sr.Close(); $fs.Close()
($txt -split "`r?`n") | Where-Object { $_ -match '^(pasta|TESTE)' } | ForEach-Object { Write-Host "LOG| $_" }
Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue
