Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class Nat {
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc f, IntPtr l);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowTextW(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint p);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint flags);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
  [DllImport("user32.dll")] public static extern bool IsIconic(IntPtr h);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
  [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern bool GetCursorPos(out POINT p);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
}
"@
[Nat]::SetProcessDPIAware() | Out-Null

function FindFinder() {
    $script:found = New-Object System.Collections.ArrayList
    [Nat]::EnumWindows({ param($w, $l) $c = New-Object System.Text.StringBuilder 256
        [Nat]::GetClassNameW($w, $c, 256) | Out-Null
        if ($c.ToString() -eq 'ArquivosJanela' -and [Nat]::IsWindowVisible($w)) { [void]$script:found.Add($w) }
        return $true }, [IntPtr]::Zero) | Out-Null
    if ($script:found.Count -gt 0) { return $script:found[0] }
    return [IntPtr]::Zero
}

Stop-Process -Name WacOSFinder -Force -ErrorAction SilentlyContinue
Start-Sleep -Milliseconds 500
Start-Process -FilePath "E:\OS\WacOS\bin\WacOSFinder.exe" -ArgumentList ('"' + $env:USERPROFILE + '"') | Out-Null
$h = [IntPtr]::Zero
for ($i = 0; $i -lt 40; $i++) { Start-Sleep -Milliseconds 250; $h = FindFinder; if ($h -ne [IntPtr]::Zero) { break } }
if ($h -ne [IntPtr]::Zero) {
    $wp = 0; [Nat]::GetWindowThreadProcessId($h, [ref]$wp) | Out-Null
    $pp = (Get-Process -Id $wp -ErrorAction SilentlyContinue).Path
    Write-Output ("processo da janela: {0} -> {1}" -f $wp, $pp)
}
if ($h -eq [IntPtr]::Zero) { Write-Output "SEM JANELA"; exit 1 }

[Nat]::ShowWindow($h, 9) | Out-Null
Start-Sleep -Milliseconds 700
$tbuf = New-Object System.Text.StringBuilder 256
[Nat]::GetWindowTextW($h, $tbuf, 256) | Out-Null
$dpi = [Nat]::GetDpiForWindow($h); $sc = $dpi / 96.0
$r0 = New-Object Nat+RECT
[Nat]::GetWindowRect($h, [ref]$r0) | Out-Null
Write-Output ("janela={0} titulo={1} dpi={2} scale={3} rect={4},{5} {6}x{7}" -f $h, $tbuf.ToString(), $dpi, $sc, $r0.Left, $r0.Top, ($r0.Right - $r0.Left), ($r0.Bottom - $r0.Top))

$cur = New-Object Nat+POINT
[Nat]::GetCursorPos([ref]$cur) | Out-Null

function Shot($name) {
    $r = New-Object Nat+RECT
    [Nat]::GetWindowRect($h, [ref]$r) | Out-Null
    $w = $r.Right - $r.Left; $hh = $r.Bottom - $r.Top
    $bmp = New-Object Drawing.Bitmap $w, $hh
    $g = [Drawing.Graphics]::FromImage($bmp)
    $g.CopyFromScreen($r.Left, $r.Top, 0, 0, $bmp.Size)
    $bmp.Save("E:\OS\WacOS\$name", [Drawing.Imaging.ImageFormat]::Png)
    $g.Dispose(); $bmp.Dispose()
    Write-Output ("shot {0} {1}x{2}" -f $name, $w, $hh)
}
function LParamClient($dx, $dy) {
    $cx = [int]($dx * $sc); $cy = [int]($dy * $sc)
    return [IntPtr]([int64](($cy -shl 16) -bor ($cx -band 0xFFFF)))
}
function ScreenOf($dx, $dy) {
    $pt = New-Object Nat+POINT
    $pt.X = [int]($dx * $sc); $pt.Y = [int]($dy * $sc)
    [Nat]::ClientToScreen($h, [ref]$pt) | Out-Null
    return $pt
}
function MouseMove($dx, $dy) {
    $c = ScreenOf $dx $dy
    [Nat]::SetCursorPos($c.X, $c.Y) | Out-Null
    [Nat]::PostMessageW($h, 0x0200, [IntPtr]::Zero, (LParamClient $dx $dy)) | Out-Null
}
function Click($dx, $dy) {
    [Nat]::PostMessageW($h, 0x0201, [IntPtr]1, (LParamClient $dx $dy)) | Out-Null
    Start-Sleep -Milliseconds 90
    [Nat]::PostMessageW($h, 0x0202, [IntPtr]::Zero, (LParamClient $dx $dy)) | Out-Null
}
function Wheel($dx, $dy, $notches) {
    $c = ScreenOf $dx $dy
    $lp = [IntPtr]([int64](($c.Y -shl 16) -bor ($c.X -band 0xFFFF)))
    for ($k = 0; $k -lt $notches; $k++) {
        [Nat]::PostMessageW($h, 0x020A, [IntPtr][int64]0xFF880000, $lp) | Out-Null
        Start-Sleep -Milliseconds 120
    }
}

[Nat]::SetForegroundWindow($h) | Out-Null
Start-Sleep -Milliseconds 800
Shot "_rail_1_tall.png"

MouseMove 36 285
Start-Sleep -Milliseconds 1400
Shot "_rail_2_hover.png"

Click 36 285
Start-Sleep -Milliseconds 900
Shot "_rail_3_click.png"

[Nat]::SetWindowPos($h, [IntPtr]::Zero, $r0.Left, $r0.Top, 1000, 470, 0x0040) | Out-Null
Start-Sleep -Milliseconds 800
Shot "_rail_4_short.png"

Wheel 36 200 6
Start-Sleep -Milliseconds 500
Shot "_rail_5_scrolled.png"

[Nat]::SetWindowPos($h, [IntPtr]::Zero, $r0.Left, $r0.Top, ($r0.Right - $r0.Left), ($r0.Bottom - $r0.Top), 0x0040) | Out-Null
[Nat]::SetCursorPos($cur.X, $cur.Y) | Out-Null
Write-Output "fim"
