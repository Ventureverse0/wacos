# Screenshot helper for runtime testing (reads screen; does not modify anything)
param([string]$Out = "E:\OS\WacOS\test_wallpaper\screen.png", [int]$Monitor = -1)
Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName System.Drawing
$bounds = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
if ($Monitor -ge 0 -and $Monitor -lt [System.Windows.Forms.Screen]::AllScreens.Count) {
    $bounds = [System.Windows.Forms.Screen]::AllScreens[$Monitor].Bounds
}
$bmp = New-Object System.Drawing.Bitmap($bounds.Width, $bounds.Height)
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.CopyFromScreen($bounds.Location, [System.Drawing.Point]::Empty, $bounds.Size)
$g.Dispose()
$bmp.Save($Out, [System.Drawing.Imaging.ImageFormat]::Png)
$bmp.Dispose()
Write-Output "Saved: $Out ($($bounds.Width)x$($bounds.Height))"
