$ErrorActionPreference = 'Stop'
Add-Type -Namespace W -Name U -MemberDefinition @'
[DllImport("user32.dll")] public static extern IntPtr SendMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
[DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
[StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
'@
$exe = 'E:\OS\WacOS\bin\WacOSFinder.exe'
$test = 'E:\OS\WacOS\temp\navtest'
$p = Start-Process -FilePath $exe -ArgumentList "`"$test`" --padrao" -PassThru
$h = [IntPtr]::Zero
for ($i = 0; $i -lt 40 -and $h -eq [IntPtr]::Zero; $i++) {
    Start-Sleep -Milliseconds 250
    $q = Get-Process -Id $p.Id -ErrorAction SilentlyContinue
    if ($q) { $h = $q.MainWindowHandle }
}
if ($h -eq [IntPtr]::Zero) { Write-Host 'NO WINDOW'; Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue; exit 1 }
Start-Sleep -Seconds 2

foreach ($pt in @(@(122,33), @(167,33), @(375,33), @(172,153))) {
    $c = New-Object W.U+POINT
    $c.x = $pt[0]; $c.y = $pt[1]
    [void][W.U]::ClientToScreen($h, [ref]$c)
    $lp = [IntPtr]((($c.y) -shl 16) -bor ($c.x -band 0xFFFF))
    $r = [W.U]::SendMessageW($h, 0x0084, [IntPtr]::Zero, $lp)
    Write-Host ("dip {0},{1} -> screen {2},{3} NCHITTEST {4}" -f $pt[0], $pt[1], $c.x, $c.y, $r)
}
Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue
