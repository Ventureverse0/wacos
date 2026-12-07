# Runs INSIDE VM (C:\SequoiaMac\authux-mac.ps1), as administrator.
# Swaps System32\AuthUX.dll (Windows 7 logon) for Mac-style version (C:\SequoiaMac\AuthUX-mac.dll), saving original.
#   aplicar | desfazer
param([string]$Acao = 'aplicar')
$dll = "$env:WINDIR\System32\AuthUX.dll"
$orig = 'C:\SequoiaMac\originais\AuthUX-win7.dll'
$out = New-Object System.Collections.Generic.List[string]
New-Item -ItemType Directory -Force (Split-Path $orig) | Out-Null
function Gravar($src) {
    try { Copy-Item $src $dll -Force -ErrorAction Stop }
    catch {
        $velho = "$dll.$([DateTime]::Now.Ticks).old"
        Rename-Item $dll $velho -ErrorAction Stop
        Copy-Item $src $dll -Force -ErrorAction Stop
        $out.Add("old was in use: renamed to $velho")
    }
}
try {
    if ($Acao -eq 'aplicar') {
        if (-not (Test-Path $orig)) { Copy-Item $dll $orig; $out.Add("original saved to $orig") }
        Gravar 'C:\SequoiaMac\AuthUX-mac.dll'
        $out.Add('Mac-style AuthUX installed')
    } else {
        if (Test-Path $orig) { Gravar $orig; $out.Add('Windows 7 AuthUX restored') } else { $out.Add('no original saved') }
    }
    # NVIDIA driver files brought from PC (GPU-P): C:\SequoiaMac\nv -> System32/SysWOW64
    foreach ($dir in 'System32', 'SysWOW64') {
        $src = "C:\SequoiaMac\nv\$dir"
        if (Test-Path $src) {
            $k = 0
            foreach ($f in Get-ChildItem $src -File) {
                $dst = "$env:WINDIR\$dir\$($f.Name)"
                if (-not (Test-Path $dst)) { Copy-Item $f.FullName $dst -Force -ErrorAction SilentlyContinue; $k++ }
            }
            $out.Add("NVIDIA driver: $k new files in $dir")
        }
    }
    # dynamic Tahoe wallpaper (video + 1st frame), light and dark
    if (Test-Path C:\SequoiaMac\tahoe) {
        $dst = "$env:WINDIR\Web\Screen\macOS"
        New-Item -ItemType Directory -Force $dst | Out-Null
        Copy-Item C:\SequoiaMac\tahoe\* $dst -Force
        $out.Add("dynamic wallpaper in $dst: " + ((Get-ChildItem $dst -Filter 'tahoe-*' | ForEach-Object Name) -join ', '))
    }
    $f = Get-Item $dll
    $out.Add("System32\AuthUX.dll: $($f.Length) bytes, $($f.LastWriteTime)")
} catch { $out.Add("error: $($_.Exception.Message)") }
$out | Set-Content C:\SequoiaMac\resumo.txt -Encoding utf8
Start-Process notepad.exe C:\SequoiaMac\resumo.txt