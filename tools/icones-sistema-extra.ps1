# Second part of icon swap (first is tools\icones-sistema.ps1, HKCU only):
#  1) desktop.ini of user folders (Desktop, Documents, Downloads, Pictures, Music, Videos): IconResource -> Mac icon
#  2) HKLM "Shell Icons" 0/3/4 (generic file and folder) — Windows only reads folder icon from here. Requires admin.
#   apply:  powershell -ExecutionPolicy Bypass -File tools\icones-sistema-extra.ps1
#   undo:   powershell -ExecutionPolicy Bypass -File tools\icones-sistema-extra.ps1 -Desfazer
# Backups: docs\backup-desktopini\ (desktop.ini copies + list.json) and docs\backup-icones-maquina.json.
param([switch]$Desfazer, [switch]$Maquina)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$ico = Join-Path $root 'bin\icones-sistema'
$bdir = Join-Path $root 'docs\backup-desktopini'
$bini = Join-Path $bdir 'lista.json'
$bhk = Join-Path $root 'docs\backup-icones-maquina.json'
$log = Join-Path $root 'docs\registro-mudancas.txt'
$out = Join-Path $ico ($(if ($Maquina) { 'ultima-execucao-maquina.txt' } else { 'ultima-execucao-extra.txt' }))
$lines = New-Object System.Collections.Generic.List[string]
function Say($s) { $lines.Add($s) }
function Fim { $lines | Set-Content $out -Encoding utf8 }
function Stamp { Get-Date -Format 'yyyy-MM-dd HH:mm' }
# notify Explorer: via WacOSShell.exe (helper mode), no embedded C# in script
$ajudante = Join-Path $PSScriptRoot '..\bin\WacOSShell.exe'
function AvisarIcones { if (Test-Path $ajudante) { Start-Process $ajudante -ArgumentList '--avisar-icones' -Wait } }
function AvisarPasta($p) { if (Test-Path $ajudante) { Start-Process $ajudante -ArgumentList '--avisar-pasta', ('"' + $p + '"') -Wait } }
function Refresh {
    AvisarIcones  # SHCNE_ASSOCCHANGED
    try { Start-Process "$env:WINDIR\System32\ie4uinit.exe" -ArgumentList '-show' -Wait } catch {}
}
function Elevated($a) {
    try { $p = Start-Process powershell.exe -Verb RunAs -Wait -PassThru -ArgumentList "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`" -Maquina $a"; Say "machine part (admin): exit $($p.ExitCode)" }
    catch { Say "machine part: admin permission denied ($($_.Exception.Message))" }
}

# ---------------- HKLM (elevated process) ----------------
$SI = 'SOFTWARE\Microsoft\Windows\CurrentVersion\Explorer\Shell Icons'
if ($Maquina) {
    $LM = [Microsoft.Win32.Registry]::LocalMachine
    if ($Desfazer) {
        if (Test-Path $bhk) {
            $b = Get-Content $bhk -Raw -Encoding utf8 | ConvertFrom-Json
            $k = $LM.OpenSubKey($SI, $true)
            foreach ($it in $b.values) {
                if ($it.existed) { $k.SetValue($it.name, $it.old); Say "restored HKLM\$SI [$($it.name)] = $($it.old)" }
                else { try { $k.DeleteValue($it.name) } catch {}; Say "removed HKLM\$SI [$($it.name)]" }
            }
            $empty = $k.ValueCount -eq 0 -and $k.SubKeyCount -eq 0; $k.Close()
            if ($b.created -and $empty) { $LM.DeleteSubKey($SI, $false); Say "key deleted HKLM\$SI" }
            Remove-Item $bhk
            Refresh
            Add-Content $log -Encoding utf8 "`r`n[$(Stamp)] HKLM Shell Icons: UNDONE (tools\icones-sistema-extra.ps1 -Desfazer)."
        }
        Fim; exit
    }
    if (Test-Path $bhk) { Say 'HKLM already applied'; Fim; exit }
    $t = $LM.OpenSubKey($SI); $created = -not $t; if ($t) { $t.Close() }
    $k = $LM.CreateSubKey($SI)
    $vals = @()
    foreach ($pair in @(@('0', 'doc-generico'), @('3', 'pasta'), @('4', 'pasta'))) {
        $old = $k.GetValue($pair[0], $null, 'DoNotExpandEnvironmentNames')
        $vals += [pscustomobject]@{ name = $pair[0]; existed = ($old -ne $null); old = $old }
        $k.SetValue($pair[0], "$ico\$($pair[1]).ico,0", [Microsoft.Win32.RegistryValueKind]::String)
        Say "HKLM\$SI [$($pair[0])] = $ico\$($pair[1]).ico,0   (before: $(if ($old -ne $null) { $old } else { 'did not exist' }))"
    }
    $k.Close()
    [pscustomobject]@{ created = $created; values = $vals } | ConvertTo-Json -Depth 4 | Set-Content $bhk -Encoding utf8
    Refresh
    Add-Content $log -Encoding utf8 ("`r`n[$(Stamp)] HKLM Shell Icons (generic folder and file) -> Mac icons (tools\icones-sistema-extra.ps1, as admin). " +
        "Key $(if ($created) { 'created' } else { 'already existed' }). Backup docs\backup-icones-maquina.json; undo: tools\icones-sistema-extra.ps1 -Desfazer`r`n" + (($lines | % { "    $_" }) -join "`r`n"))
    Fim; exit
}

# ---------------- desktop.ini (user) ----------------
function ReadIni($p) {
    $bytes = [IO.File]::ReadAllBytes($p)
    $uni = $bytes.Length -ge 2 -and $bytes[0] -eq 0xFF -and $bytes[1] -eq 0xFE
    $enc = if ($uni) { [Text.Encoding]::Unicode } else { [Text.Encoding]::Default }
    return @{ text = $enc.GetString($bytes, $(if ($uni) { 2 } else { 0 }), $bytes.Length - $(if ($uni) { 2 } else { 0 })); uni = $uni }
}
function WriteIni($p, $text, $uni) {
    $enc = if ($uni) { New-Object Text.UnicodeEncoding($false, $true) } else { [Text.Encoding]::Default }
    if (Test-Path $p) { (Get-Item $p -Force).Attributes = 'Normal' }
    [IO.File]::WriteAllText($p, $text, $enc)
    (Get-Item $p -Force).Attributes = 'Hidden, System, Archive'
}

if ($Desfazer) {
    if (Test-Path $bini) {
        foreach ($it in (Get-Content $bini -Raw -Encoding utf8 | ConvertFrom-Json)) {
            $it.folder = [Environment]::ExpandEnvironmentVariables($it.folder)  # saved with %USERPROFILE%
            $p = Join-Path $it.folder 'desktop.ini'
            if ($it.existed) {
                if (Test-Path $p) { (Get-Item $p -Force).Attributes = 'Normal' }
                Copy-Item (Join-Path $bdir $it.copy) $p -Force
                (Get-Item $p -Force).Attributes = $it.attrs
                Say "restored $p"
            } else {
                if (Test-Path $p) { (Get-Item $p -Force).Attributes = 'Normal'; Remove-Item $p -Force }
                if ($it.folderAttrs) { (Get-Item $it.folder -Force).Attributes = $it.folderAttrs }
                Say "removed $p"
            }
            AvisarPasta $it.folder  # SHCNE_UPDATEDIR
        }
        Remove-Item $bdir -Recurse -Force
        Add-Content $log -Encoding utf8 "`r`n[$(Stamp)] User folders' desktop.ini: UNDONE (original copies restored)."
    } else { Say 'desktop.ini: no backup' }
    if (Test-Path $bhk) { Elevated '-Desfazer' }
    Refresh; Fim; exit
}

if (Test-Path $bini) { Say 'desktop.ini already applied' }
else {
    $usf = Get-ItemProperty 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Explorer\User Shell Folders'
    $dl = [Environment]::ExpandEnvironmentVariables($usf.'{374DE290-123F-4565-9164-39C4925E467B}')
    $folders = [ordered]@{
        ([Environment]::GetFolderPath('Desktop')) = 'pasta-desktop'
        ([Environment]::GetFolderPath('MyDocuments')) = 'pasta-docs'
        $dl = 'pasta-downloads'
        ([Environment]::GetFolderPath('MyPictures')) = 'pasta-pictures'
        ([Environment]::GetFolderPath('MyMusic')) = 'pasta-music'
        ([Environment]::GetFolderPath('MyVideos')) = 'pasta-videos'
    }
    New-Item -ItemType Directory -Force $bdir | Out-Null
    $list = @(); $n = 0
    foreach ($f in $folders.Keys) {
        if (-not $f -or -not (Test-Path $f)) { Say "  folder not found: $f"; continue }
        $p = Join-Path $f 'desktop.ini'
        $icon = "$ico\$($folders[$f]).ico,0"
        $n++
        if (Test-Path $p) {
            $copy = "$n-$(Split-Path $f -Leaf).ini"
            Copy-Item $p (Join-Path $bdir $copy) -Force
            (Get-Item (Join-Path $bdir $copy) -Force).Attributes = 'Normal'
            $attrs = (Get-Item $p -Force).Attributes.ToString()
            $r = ReadIni $p
            $ls = [Collections.Generic.List[string]]($r.text -split "`r?`n")
            $ls = [Collections.Generic.List[string]]@($ls | ? { $_ -notmatch '^\s*(IconResource|IconFile|IconIndex)\s*=' })
            $sec = -1; for ($i = 0; $i -lt $ls.Count; $i++) { if ($ls[$i] -match '^\s*\[\.ShellClassInfo\]') { $sec = $i; break } }
            if ($sec -lt 0) { $ls.Insert(0, '[.ShellClassInfo]'); $sec = 0 }
            $ls.Insert($sec + 1, "IconResource=$icon")
            WriteIni $p ($ls -join "`r`n") $r.uni
            $list += [pscustomobject]@{ folder = $f; existed = $true; copy = $copy; attrs = $attrs }
        } else {
            $fa = (Get-Item $f -Force).Attributes.ToString()
            WriteIni $p "[.ShellClassInfo]`r`nIconResource=$icon`r`n" $true
            (Get-Item $f -Force).Attributes = (Get-Item $f -Force).Attributes -bor [IO.FileAttributes]::ReadOnly  # Windows only reads desktop.ini of ReadOnly folder
            $list += [pscustomobject]@{ folder = $f; existed = $false; folderAttrs = $fa }
        }
        AvisarPasta $f
        Say "$p -> IconResource=$icon"
    }
    # list goes to GitHub: %USERPROFILE% instead of path with account name
    foreach ($it in $list) { if ($it.folder.StartsWith("$env:USERPROFILE\", 'OrdinalIgnoreCase')) { $it.folder = '%USERPROFILE%' + $it.folder.Substring($env:USERPROFILE.Length) } }
    ConvertTo-Json @($list) -Depth 3 | Set-Content $bini -Encoding utf8
    Add-Content $log -Encoding utf8 ("`r`n[$(Stamp)] User folders' desktop.ini -> Mac icons (tools\icones-sistema-extra.ps1). Original copies in docs\backup-desktopini\; undo: tools\icones-sistema-extra.ps1 -Desfazer`r`n" + (($lines | % { "    $_" }) -join "`r`n"))
}
Elevated ''
Refresh
Fim