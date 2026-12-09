$ErrorActionPreference = 'Stop'
Add-Type -Namespace W -Name U -MemberDefinition @'
[DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
'@
$root = 'E:\OS\WacOS'
$exe = Join-Path $root 'bin\WacOSFinder.exe'
$log = Join-Path $root 'bin\arquivos.log'
$test = Join-Path $root 'temp\navtest'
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
    Start-Sleep -Milliseconds 600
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
    ($txt -split "`r?`n") | Where-Object { $_ -match '^(pasta|TESTE)' } | ForEach-Object { Write-Host "LOG| $_" }
}

Start-Sleep -Seconds 2
Write-Host '--- start'; Tail
Write-Host '--- double click item 0 (138,122)'; DblClick 138 122; Tail
Write-Host '--- BACK'; Click 98 26; Tail
Write-Host '--- FORWARD'; Click 134 26; Tail
Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue
