$ErrorActionPreference = 'Stop'
Add-Type -Namespace W -Name U -MemberDefinition @'
[DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
'@
$exe = 'C:\Users\ADMIN\AppData\Local\Programs\WacOS\bin\WacOSFinder.exe'
$log = 'C:\Users\ADMIN\AppData\Local\Programs\WacOS\bin\arquivos.log'
$test = 'E:\OS\WacOS\temp\navtest'
$before = (Get-Item $log).Length

$p = Start-Process -FilePath $exe -ArgumentList "`"$test`" --padrao" -PassThru
$h = [IntPtr]::Zero
for ($i = 0; $i -lt 40 -and $h -eq [IntPtr]::Zero; $i++) {
    Start-Sleep -Milliseconds 250
    $q = Get-Process -Id $p.Id -ErrorAction SilentlyContinue
    if ($q) { $h = $q.MainWindowHandle }
}
if ($h -eq [IntPtr]::Zero) { Write-Host 'NO WINDOW'; Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue; exit 1 }

function MakeLP([double]$dx, [double]$dy) {
    $x = [int][math]::Round($dx); $y = [int][math]::Round($dy)
    [IntPtr](($y -shl 16) -bor ($x -band 0xFFFF))
}
function Click([double]$dx, [double]$dy) {
    $lp = MakeLP $dx $dy
    [void][W.U]::PostMessageW($h, 0x0201, [IntPtr]1, $lp)
    Start-Sleep -Milliseconds 40
    [void][W.U]::PostMessageW($h, 0x0202, [IntPtr]0, $lp)
    Start-Sleep -Milliseconds 700
}
function DblClick([double]$dx, [double]$dy) {
    $lp = MakeLP $dx $dy
    [void][W.U]::PostMessageW($h, 0x0201, [IntPtr]1, $lp)
    [void][W.U]::PostMessageW($h, 0x0202, [IntPtr]0, $lp)
    [void][W.U]::PostMessageW($h, 0x0203, [IntPtr]1, $lp)
    [void][W.U]::PostMessageW($h, 0x0202, [IntPtr]0, $lp)
    Start-Sleep -Milliseconds 900
}
function Tail {
    $fs = [System.IO.File]::Open($log, 'Open', 'Read', 'ReadWrite')
    $fs.Seek($before, 'Begin') | Out-Null
    $sr = New-Object System.IO.StreamReader($fs, [System.Text.Encoding]::UTF8)
    $txt = $sr.ReadToEnd(); $sr.Close(); $fs.Close()
    ($txt -split "`r?`n") | Where-Object { $_ -match '^(pasta|visão)' } | ForEach-Object { Write-Host "LOG| $_" }
}

Start-Sleep -Seconds 2
Write-Host '--- start'; Tail
Write-Host '--- double click item 0 (138,122)'; DblClick 138 122; Tail
Write-Host '--- BACK 98,26'; Click 98 26; Tail
Write-Host '--- FORWARD 134,26'; Click 134 26; Tail
Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue
