# "Windows Mac" — swaps Windows' own look for Mac INSIDE the AuthUX-Teste VM (Hyper-V).
# Nothing on the real PC is changed: everything runs in the VM via PowerShell Direct. No SequoiaShell, only native features.
# Usage (asks for admin):
#   tools\vm-windows-mac.ps1 -Acao estado|checkpoint|copiar|aplicar|desfazer|reiniciar|fotos
# The work inside the VM is done by tools\vm-windows-mac-dentro.ps1 (copied to C:\SequoiaMac in the VM).
# Result of each run: docs\ultima-execucao-vm.txt
param([switch]$Admin, [string]$Acao = 'estado', [string]$Nome = 'AuthUX-Teste')
$root = Split-Path $PSScriptRoot -Parent
$out  = Join-Path $root 'docs\ultima-execucao-vm.txt'
$log  = Join-Path $root 'docs\registro-mudancas.txt'
if (-not $Admin) {
    Remove-Item $out -ErrorAction SilentlyContinue
    $p = Start-Process powershell.exe -Verb RunAs -Wait -PassThru -WindowStyle Hidden -ArgumentList "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`" -Admin -Acao $Acao -Nome `"$Nome`""
    exit $p.ExitCode
}
$r = New-Object System.Collections.Generic.List[string]
function Cred {
    $sec = ConvertTo-SecureString 'teste123' -AsPlainText -Force
    New-Object System.Management.Automation.PSCredential('.\Teste', $sec)
}
function Nota($s) { Add-Content $log -Encoding utf8 ("`r`n[$(Get-Date -Format 'yyyy-MM-dd HH:mm')] Only in AuthUX-Teste VM (not on PC): " + $s) }
try {
    switch ($Acao) {
        'checkpoint' {
            Checkpoint-VM -Name $Nome -SnapshotName 'antes do Windows Mac'
            $r.Add('checkpoint "antes do Windows Mac" created')
            Nota "checkpoint 'antes do Windows Mac' created (tools\vm-windows-mac.ps1 -Acao checkpoint). Rollback: Restore-VMSnapshot -VMName AuthUX-Teste -Name 'antes do Windows Mac'."
        }
        'authux-mac' {
            # checkpoint + sends Mac-style AuthUX (Documents\AuthUX\x64\Release.GE) and its installer
            if (-not (Get-VMSnapshot -VMName $Nome -Name 'antes do AuthUX Mac' -ErrorAction SilentlyContinue)) {
                Checkpoint-VM -Name $Nome -SnapshotName 'antes do AuthUX Mac'
                $r.Add('checkpoint "antes do AuthUX Mac" created')
            }
            Enable-VMIntegrationService -VMName $Nome -Name 'Guest Service Interface'
            $dll = Join-Path (Split-Path $root -Parent) 'AuthUX\x64\Release.GE\AuthUX.dll'
            Copy-VMFile -Name $Nome -SourcePath $dll -DestinationPath 'C:\SequoiaMac\AuthUX-mac.dll' -FileSource Host -CreateFullPath -Force
            Copy-VMFile -Name $Nome -SourcePath (Join-Path $PSScriptRoot 'vm-resolucao.ps1') -DestinationPath 'C:\SequoiaMac\resolucao.ps1' -FileSource Host -CreateFullPath -Force
            # dynamic Tahoe wallpaper (light/dark): goes to C:\SequoiaMac\tahoe and authux-mac.ps1 puts in Windows\Web\Screen\macOS
            foreach ($f in Get-ChildItem (Join-Path $root 'icones\bloqueio') -File -Filter 'tahoe-*') {
                $marca = "C:\SequoiaMac\tahoe\$($f.Name)"
                Copy-VMFile -Name $Nome -SourcePath $f.FullName -DestinationPath $marca -FileSource Host -CreateFullPath -Force
                $r.Add("dynamic wallpaper sent: $($f.Name) ($([int]($f.Length/1MB)) MB)")
            }
            Copy-VMFile -Name $Nome -SourcePath (Join-Path $PSScriptRoot 'vm-gpu-estado.ps1') -DestinationPath 'C:\SequoiaMac\gpu.ps1' -FileSource Host -CreateFullPath -Force
            Copy-VMFile -Name $Nome -SourcePath (Join-Path $PSScriptRoot 'vm-authux-mac-dentro.ps1') -DestinationPath 'C:\SequoiaMac\authux-mac.ps1' -FileSource Host -CreateFullPath -Force
            $r.Add("AuthUX-mac.dll ($((Get-Item $dll).Length) bytes) and authux-mac.ps1 sent to C:\SequoiaMac")
            Nota "checkpoint 'antes do AuthUX Mac' and Mac-style AuthUX sent to C:\SequoiaMac (install in VM: C:\SequoiaMac\authux-mac.ps1 aplicar; undo: authux-mac.ps1 desfazer or restore checkpoint)."
        }
        'copiar' {
            $s = New-PSSession -VMName $Nome -Credential (Cred) -ErrorAction Stop
            Invoke-Command -Session $s { foreach ($d in 'fontes','cursor','sons','icones','papel') { New-Item -ItemType Directory -Force "C:\SequoiaMac\$d" | Out-Null } }
            $dist = Join-Path $root 'dist\SequoiaShell-2026-11-10'
            Copy-Item (Join-Path $dist 'fontes\*') -Destination 'C:\SequoiaMac\fontes' -ToSession $s -Force
            Copy-Item (Join-Path $dist 'cursor\MacOS Tahoe Cursor (With Shadow)\*') -Destination 'C:\SequoiaMac\cursor' -ToSession $s -Force
            Copy-Item (Join-Path $root 'sons\mac\*.wav') -Destination 'C:\SequoiaMac\sons' -ToSession $s -Force
            Copy-Item (Join-Path $root 'bin\icones-sistema\*.ico') -Destination 'C:\SequoiaMac\icones' -ToSession $s -Force
            Copy-Item (Join-Path $root 'icones\bloqueio\sequoia-floresta.jpg') -Destination 'C:\SequoiaMac\papel' -ToSession $s -Force
            Copy-Item (Join-Path $PSScriptRoot 'vm-windows-mac-dentro.ps1') -Destination 'C:\SequoiaMac' -ToSession $s -Force
            $r.AddRange([string[]](Invoke-Command -Session $s { Get-ChildItem C:\SequoiaMac -Directory | ForEach-Object { "$($_.Name): $((Get-ChildItem $_.FullName -File).Count) files" } }))
            Remove-PSSession $s
            Nota "Mac resources copied to C:\SequoiaMac in VM (SF Pro fonts, cursor, sounds, .ico icons, wallpaper)."
        }
        { $_ -in 'aplicar','desfazer','estado' } {
            $s = New-PSSession -VMName $Nome -Credential (Cred) -ErrorAction Stop
            Copy-Item (Join-Path $PSScriptRoot 'vm-windows-mac-dentro.ps1') -Destination 'C:\SequoiaMac' -ToSession $s -Force -ErrorAction SilentlyContinue
            $res = Invoke-Command -Session $s -ArgumentList $Acao {
                param($a)
                if (-not (Test-Path C:\SequoiaMac\vm-windows-mac-dentro.ps1)) { return 'C:\SequoiaMac does not exist in VM yet (run -Acao copiar)' }
                & C:\SequoiaMac\vm-windows-mac-dentro.ps1 -Acao $a 2>&1 | ForEach-Object { "$_" }
            }
            $r.AddRange([string[]]@($res))
            Remove-PSSession $s
            if ($Acao -eq 'aplicar') { Nota ("Windows swapped for Mac look natively (tools\vm-windows-mac.ps1 -Acao aplicar): icons inside imageres.dll.mun, SF Pro fonts instead of Segoe UI, Mac cursor and sounds, wallpaper and lock screen, light theme and blue accent, lean taskbar, for all users and default profile. Originals and registry backup in C:\SequoiaMac\originais in VM. Undo: tools\vm-windows-mac.ps1 -Acao desfazer (and reboot VM) or restore checkpoint 'antes do Windows Mac'.`r`n" + (($res | Where-Object { $_ -like '*->*' -or $_ -like 'arquivo*' } | ForEach-Object { "    $_" }) -join "`r`n")) }
            if ($Acao -eq 'desfazer') { Nota "Windows Mac UNDONE in VM (tools\vm-windows-mac.ps1 -Acao desfazer): registry and original files restored from C:\SequoiaMac\originais." }
        }
        'enviar' {
            # without credentials: sends scripts via Hyper-V integration (Guest Service Interface)
            Enable-VMIntegrationService -VMName $Nome -Name 'Guest Service Interface'
            Start-Sleep 3
            Copy-VMFile -Name $Nome -SourcePath (Join-Path $PSScriptRoot 'vm-windows-mac-dentro.ps1') -DestinationPath 'C:\SequoiaMac\vm-windows-mac-dentro.ps1' -FileSource Host -CreateFullPath -Force
            Copy-VMFile -Name $Nome -SourcePath (Join-Path $PSScriptRoot 'vm-windows-mac-rodar.ps1') -DestinationPath 'C:\SequoiaMac\rodar.ps1' -FileSource Host -CreateFullPath -Force
            Copy-VMFile -Name $Nome -SourcePath (Join-Path $PSScriptRoot 'vm-windows-mac-rsrc.cs') -DestinationPath 'C:\SequoiaMac\rsrc.cs' -FileSource Host -CreateFullPath -Force
            Copy-VMFile -Name $Nome -SourcePath (Join-Path $PSScriptRoot 'vm-windows-mac-conferir.ps1') -DestinationPath 'C:\SequoiaMac\conferir.ps1' -FileSource Host -CreateFullPath -Force
            $r.Add('scripts sent to C:\SequoiaMac (dentro + rodar.ps1)')
        }
        'reiniciar' {
            Invoke-Command -VMName $Nome -Credential (Cred) { shutdown.exe /r /t 5 /f /c "Windows Mac: restarting to apply" }
            $r.Add('VM restarting (5 s)')
        }
        'video' {
            $v = Get-VMVideo -VMName $Nome
            $r.Add("video: $($v.ResolutionType) $($v.HorizontalResolution)x$($v.VerticalResolution); VM: $((Get-VM $Nome).State)")
            $r.Add("enhanced session on host: $((Get-VMHost).EnableEnhancedSessionMode)")
        }
        'video2k' {
            # 2560x1440 on virtual monitor (VM must be off to change)
            if ((Get-VM $Nome).State -ne 'Off') { Stop-VM -Name $Nome -Force; $r.Add('VM stopped (normal Windows shutdown)') }
            Set-VMVideo -VMName $Nome -HorizontalResolution 2560 -VerticalResolution 1440 -ResolutionType Maximum
            Start-VM -Name $Nome
            $v = Get-VMVideo -VMName $Nome
            $r.Add("video now: $($v.ResolutionType) $($v.HorizontalResolution)x$($v.VerticalResolution); VM started")
            Nota "VM virtual monitor up to 2560x1440 (Set-VMVideo -ResolutionType Maximum). Rollback: Set-VMVideo -VMName AuthUX-Teste -HorizontalResolution 1920 -VerticalResolution 1080 with VM off."
        }
        'gpu' {
            # query only: PC GPUs Hyper-V can partition (GPU-P) and what VM has today
            $r.Add("Partitionable GPUs on PC: " + ((Get-VMHostPartitionableGpu -ErrorAction SilentlyContinue | ForEach-Object { $_.Name }) -join ' | '))
            $r.Add("GPU in VM: " + ((Get-VMGpuPartitionAdapter -VMName $Nome -ErrorAction SilentlyContinue | Measure-Object).Count) + " adapter(s)")
            $r.Add("VM: generation $((Get-VM $Nome).Generation), checkpoints: $((Get-VMSnapshot -VMName $Nome | Measure-Object).Count)")
            $m = Get-VMMemory -VMName $Nome
            $r.Add("memory: dynamic=$($m.DynamicMemoryEnabled), startup=$([int]($m.Startup/1MB)) MB")
            $a = Get-VMGpuPartitionAdapter -VMName $Nome -ErrorAction SilentlyContinue
            if ($a) { $r.Add("adapter: VRAM $($a.MinPartitionVRAM)-$($a.MaxPartitionVRAM)") }
            $v = Get-VM $Nome
            $r.Add("MMIO: low $([int]($v.LowMemoryMappedIoSpace/1MB)) MB, high $([int]($v.HighMemoryMappedIoSpace/1MB)) MB, cache $($v.GuestControlledCacheTypes)")
        }
        'gpu-ligar' {
            # GPU-P: partitions PC's NVIDIA GPU with VM and copies PC driver to VM (HostDriverStore).
            # VM is stopped; with VM stopped also installs new AuthUX directly on its disk.
            # Undo: tools\vm-windows-mac.ps1 -Acao gpu-desligar (removes adapter; copied files become inert).
            $vm = Get-VM $Nome
            if ($vm.State -ne 'Off') { Stop-VM -Name $Nome -Force; $r.Add('VM stopped') }
            $gpu = Get-VMHostPartitionableGpu | Where-Object Name -like '*VEN_10DE*' | Select-Object -First 1
            if (-not $gpu) { throw 'partitionable NVIDIA GPU not found' }
            if (-not (Get-VMGpuPartitionAdapter -VMName $Nome -ErrorAction SilentlyContinue)) {
                Add-VMGpuPartitionAdapter -VMName $Nome -InstancePath $gpu.Name
            }
            Set-VMGpuPartitionAdapter -VMName $Nome -MinPartitionVRAM 80000000 -MaxPartitionVRAM 100000000 -OptimalPartitionVRAM 100000000 `
                -MinPartitionEncode 80000000 -MaxPartitionEncode 100000000 -OptimalPartitionEncode 100000000 `
                -MinPartitionDecode 80000000 -MaxPartitionDecode 100000000 -OptimalPartitionDecode 100000000 `
                -MinPartitionCompute 80000000 -MaxPartitionCompute 100000000 -OptimalPartitionCompute 100000000
            Set-VM -VMName $Nome -GuestControlledCacheTypes $true -LowMemoryMappedIoSpace 1GB -HighMemoryMappedIoSpace 32GB -AutomaticStopAction TurnOff
            $r.Add("GPU attached to VM: NVIDIA ($((Get-CimInstance Win32_VideoController | Where-Object PNPDeviceID -like '*VEN_10DE*').Name))")

            # VM disk mounted on PC only during copy
            $vhd = (Get-VMHardDiskDrive -VMName $Nome | Select-Object -First 1).Path
            $disk = Mount-VHD -Path $vhd -PassThru | Get-Disk
            try {
                $win = $null
                foreach ($p in ($disk | Get-Partition)) {
                    if (-not $p.DriveLetter) { $p | Add-PartitionAccessPath -AssignDriveLetter -ErrorAction SilentlyContinue; $p = Get-Partition -DiskNumber $p.DiskNumber -PartitionNumber $p.PartitionNumber }
                    if ($p.DriveLetter -and (Test-Path "$($p.DriveLetter):\Windows\System32")) { $win = "$($p.DriveLetter):" }
                }
                if (-not $win) { throw 'Windows of VM not found on disk' }
                # NVIDIA driver files from PC (same method as Easy-GPU-PV)
                $dev = Get-CimInstance Win32_PnPSignedDriver | Where-Object { $_.DeviceID -like '*VEN_10DE*' -and $_.DeviceClass -eq 'DISPLAY' } | Select-Object -First 1
                $files = Get-CimAssociatedInstance -InputObject (Get-CimInstance Win32_PnPSignedDriver -Filter "DeviceID='$($dev.DeviceID.Replace('\','\\'))'") -ResultClassName Win32_PnPSignedDriverCIMDataFile -ErrorAction SilentlyContinue
                $n = 0
                foreach ($f in $files) {
                    $src = $f.Name
                    if ($src -match '\\DriverStore\\FileRepository\\') { $dst = $win + ($src.Substring(2) -replace '\\DriverStore\\FileRepository\\', '\HostDriverStore\FileRepository\') }
                    else { $dst = $win + $src.Substring(2) }
                    if (-not (Test-Path $src)) { continue }
                    New-Item -ItemType Directory -Force (Split-Path $dst) | Out-Null
                    Copy-Item $src $dst -Force -ErrorAction SilentlyContinue
                    $n++
                }
                # entire driver folder in FileRepository (some files don't appear in list)
                $inf = (Get-CimInstance Win32_PnPSignedDriver | Where-Object DeviceID -eq $dev.DeviceID).InfName
                $repo = Get-ChildItem "$env:WINDIR\System32\DriverStore\FileRepository" -Directory | Where-Object { Test-Path (Join-Path $_.FullName 'nvlddmkm.sys') } | Sort-Object LastWriteTime -Descending | Select-Object -First 1
                if ($repo) { Copy-Item $repo.FullName "$win\Windows\System32\HostDriverStore\FileRepository\" -Recurse -Force; $r.Add("driver: $($repo.Name)") }
                $r.Add("driver files copied: $n (inf $inf)")
                # new AuthUX directly in VM's System32
                $dll = Join-Path (Split-Path $root -Parent) 'AuthUX\x64\Release.GE\AuthUX.dll'
                Copy-Item $dll "$win\Windows\System32\AuthUX.dll" -Force
                $r.Add("new AuthUX.dll installed on VM disk ($((Get-Item $dll).Length) bytes)")
            } finally {
                Dismount-VHD -Path $vhd
            }
            Start-VM -Name $Nome
            $r.Add('VM started again')
            Nota "GPU-P: PC's NVIDIA GPU partitioned with VM (Add-VMGpuPartitionAdapter, MMIO 1GB/32GB, AutomaticStopAction TurnOff) and PC driver copied to Windows\System32\HostDriverStore of VM with disk mounted on PC only during copy. With GPU-P Hyper-V doesn't create new checkpoints. Undo: tools\vm-windows-mac.ps1 -Acao gpu-desligar."
        }
        'gpu-arquivos' {
            # NVIDIA driver files in PC's System32/SysWOW64 (nvapi64.dll etc.): without them GPU shows error in VM. Copied via Hyper-V integration with VM running; takes effect after reboot.
            $n = 0
            foreach ($dir in 'System32', 'SysWOW64') {
                foreach ($f in Get-ChildItem "$env:WINDIR\$dir" -File -Filter 'nv*' -ErrorAction SilentlyContinue) {
                    # VM's System32 doesn't accept direct copy: goes to C:\SequoiaMac\nv and authux-mac.ps1 moves (as admin)
                    try { Copy-VMFile -Name $Nome -SourcePath $f.FullName -DestinationPath "C:\SequoiaMac\nv\$dir\$($f.Name)" -FileSource Host -CreateFullPath -Force -ErrorAction Stop; $n++ }
                    catch { $r.Add("failed $dir\$($f.Name): $($_.Exception.Message)") }
                }
            }
            $r.Add("nv* files copied to VM: $n")
            Nota "GPU-P: nv* files from PC's System32/SysWOW64 copied to VM ($n files)."
        }
        'resgate' {
            # VM stuck on logon screen: stops, mounts disk on PC and returns Windows 7 AuthUX saved
            if ((Get-VM $Nome).State -ne 'Off') { Stop-VM -Name $Nome -Force; $r.Add('VM stopped') }
            $vhd = (Get-VMHardDiskDrive -VMName $Nome | Select-Object -First 1).Path
            $disk = Mount-VHD -Path $vhd -PassThru | Get-Disk
            try {
                $win = $null
                foreach ($p in ($disk | Get-Partition)) {
                    if (-not $p.DriveLetter) { $p | Add-PartitionAccessPath -AssignDriveLetter -ErrorAction SilentlyContinue; $p = Get-Partition -DiskNumber $p.DiskNumber -PartitionNumber $p.PartitionNumber }
                    if ($p.DriveLetter -and (Test-Path "$($p.DriveLetter):\Windows\System32")) { $win = "$($p.DriveLetter):" }
                }
                if (-not $win) { throw 'Windows of VM not found' }
                $orig = "$win\SequoiaMac\originais\AuthUX-win7.dll"
                if (-not (Test-Path $orig)) { throw "original not found at $orig" }
                Copy-Item $orig "$win\Windows\System32\AuthUX.dll" -Force
                $r.Add("Windows 7 AuthUX returned ($((Get-Item $orig).Length) bytes)")
            } finally { Dismount-VHD -Path $vhd }
            Start-VM -Name $Nome
            $r.Add('VM started')
            Nota "rescue: Windows 7 AuthUX returned with disk mounted on PC (Mac version was hiding PIN lock message)."
        }
        'authux-offline' {
            # installs Mac-style AuthUX (Documents\AuthUX\x64\Release.GE) with VM stopped and disk mounted on PC
            if ((Get-VM $Nome).State -ne 'Off') { Stop-VM -Name $Nome -Force; $r.Add('VM stopped') }
            $vhd = (Get-VMHardDiskDrive -VMName $Nome | Select-Object -First 1).Path
            $disk = Mount-VHD -Path $vhd -PassThru | Get-Disk
            try {
                $win = $null
                foreach ($p in ($disk | Get-Partition)) {
                    if (-not $p.DriveLetter) { $p | Add-PartitionAccessPath -AssignDriveLetter -ErrorAction SilentlyContinue; $p = Get-Partition -DiskNumber $p.DiskNumber -PartitionNumber $p.PartitionNumber }
                    if ($p.DriveLetter -and (Test-Path "$($p.DriveLetter):\Windows\System32")) { $win = "$($p.DriveLetter):" }
                }
                if (-not $win) { throw 'Windows of VM not found' }
                $dll = Join-Path (Split-Path $root -Parent) 'AuthUX\x64\Release.GE\AuthUX.dll'
                Copy-Item $dll "$win\Windows\System32\AuthUX.dll" -Force
                $r.Add("Mac AuthUX installed ($((Get-Item $dll).Length) bytes)")
                # session black transitions (rundll32 AuthUX.dll,MacFadeIn in Userinit) and no "apps preventing
                # shutdown" screen (BlockedShutdownResolverUX -> AuthUX, which closes apps like Mac)
                $hive = 'HKLM\VM_SOFT'
                reg.exe load $hive "$win\Windows\System32\config\SOFTWARE" | Out-Null
                try {
                    Add-Type -ErrorAction SilentlyContinue @'
using System; using System.Runtime.InteropServices;
public static class RegOff {
  [DllImport("advapi32.dll", CharSet=CharSet.Unicode)] static extern int RegCreateKeyExW(IntPtr hKey, string sub, int res, string cls, int opt, int sam, IntPtr sa, out IntPtr result, out int disp);
  [DllImport("advapi32.dll", CharSet=CharSet.Unicode)] static extern int RegSetValueExW(IntPtr h, string name, int res, int type, byte[] data, int cb);
  [DllImport("advapi32.dll", CharSet=CharSet.Unicode)] static extern int RegQueryValueExW(IntPtr h, string name, IntPtr res, out int type, byte[] data, ref int cb);
  [DllImport("advapi32.dll")] static extern int RegCloseKey(IntPtr h);
  [DllImport("advapi32.dll", SetLastError=true)] static extern bool OpenProcessToken(IntPtr p, int acc, out IntPtr tok);
  [DllImport("advapi32.dll", SetLastError=true, CharSet=CharSet.Unicode)] static extern bool LookupPrivilegeValueW(string sys, string name, out long luid);
  [StructLayout(LayoutKind.Sequential, Pack=4)] struct TP { public int Count; public long Luid; public int Attr; }
  [DllImport("advapi32.dll", SetLastError=true)] static extern bool AdjustTokenPrivileges(IntPtr tok, bool dis, ref TP n, int len, IntPtr p, IntPtr r);
  [DllImport("kernel32.dll")] static extern IntPtr GetCurrentProcess();
  public static void Enable(string n) { IntPtr t; OpenProcessToken(GetCurrentProcess(), 0x28, out t); TP tp = new TP(); tp.Count = 1; LookupPrivilegeValueW(null, n, out tp.Luid); tp.Attr = 2; AdjustTokenPrivileges(t, false, ref tp, 0, IntPtr.Zero, IntPtr.Zero); }
  public static string Get(string sub, string name) {
    IntPtr h; int d; IntPtr hklm = new IntPtr(unchecked((int)0x80000002));
    if (RegCreateKeyExW(hklm, sub, 0, null, 4, 0x20019, IntPtr.Zero, out h, out d) != 0) return null;
    byte[] b = new byte[4096]; int cb = b.Length; int type;
    int r = RegQueryValueExW(h, name, IntPtr.Zero, out type, b, ref cb); RegCloseKey(h);
    if (r != 0) return null; return System.Text.Encoding.Unicode.GetString(b, 0, cb).TrimEnd('\0');
  }
  public static int Set(string sub, string name, string val, int type) {
    IntPtr h; int d; IntPtr hklm = new IntPtr(unchecked((int)0x80000002));
    int r = RegCreateKeyExW(hklm, sub, 0, null, 4, 0x20006, IntPtr.Zero, out h, out d); if (r != 0) return r;
    byte[] b = System.Text.Encoding.Unicode.GetBytes(val + "\0");
    r = RegSetValueExW(h, name, 0, type, b, b.Length); RegCloseKey(h); return r;
  }
}
'@
                    [RegOff]::Enable('SeRestorePrivilege'); [RegOff]::Enable('SeBackupPrivilege')
                    $orig = "$win\SequoiaMac\originais"
                    New-Item -ItemType Directory -Force $orig | Out-Null
                    $wl = 'VM_SOFT\Microsoft\Windows NT\CurrentVersion\Winlogon'
                    $ui = [RegOff]::Get($wl, 'Userinit')
                    if (-not (Test-Path "$orig\userinit.txt")) { Set-Content "$orig\userinit.txt" $ui -Encoding utf8 }
                    if ($ui -notmatch 'MacFadeIn') {
                        $novo = $ui.TrimEnd(',') + ',rundll32.exe C:\Windows\System32\AuthUX.dll,MacFadeIn,'
                        $r.Add("Userinit -> $novo : " + [RegOff]::Set($wl, 'Userinit', $novo, 1))
                    }
                    $bs = 'VM_SOFT\Microsoft\WindowsRuntime\ActivatableClassId\Windows.Internal.UI.Logon.Controller.BlockedShutdownResolverUX'
                    $dp = [RegOff]::Get($bs, 'DllPath')
                    if (-not (Test-Path "$orig\bsdr.txt")) { Set-Content "$orig\bsdr.txt" $dp -Encoding utf8 }
                    $r.Add("BlockedShutdownResolverUX DllPath (before $dp) -> AuthUX : " + [RegOff]::Set($bs, 'DllPath', '%SystemRoot%\System32\AuthUX.dll', 2))
                } finally { [GC]::Collect(); reg.exe unload $hive | Out-Null }
                $web = "$win\Windows\Web\Screen\macOS"
                New-Item -ItemType Directory -Force $web | Out-Null
                Copy-Item (Join-Path $root 'icones\bloqueio\tahoe-*') $web -Force
                $r.Add("dynamic Tahoe wallpaper in Windows\Web\Screen\macOS")
            } finally { Dismount-VHD -Path $vhd }
            Start-VM -Name $Nome
            $r.Add('VM started')
            Nota "Mac AuthUX (Windows messages from 3rd wrong PIN; fixed block) installed with VM disk mounted on PC. Undo: -Acao resgate."
        }
        'gpu-driver' {
            # rebuilds VM's NVIDIA driver (GPU-P): VM stopped, disk mounted on PC.
            #  - deletes NVIDIA drivers Windows Update installed inside VM (DriverStore\FileRepository\nv*)
            #  - recopies PC driver folder to Windows\System32\HostDriverStore\FileRepository
            #  - copies nv*.dll/exe from PC's System32 and SysWOW64
            #  - blocks drivers via Windows Update in VM (policy ExcludeWUDriversInQualityUpdate)
            if ((Get-VM $Nome).State -ne 'Off') { Stop-VM -Name $Nome -Force; $r.Add('VM stopped') }
            $vhd = (Get-VMHardDiskDrive -VMName $Nome | Select-Object -First 1).Path
            $disk = Mount-VHD -Path $vhd -PassThru | Get-Disk
            $hive = $null
            try {
                $win = $null
                foreach ($p in ($disk | Get-Partition)) {
                    if (-not $p.DriveLetter) { $p | Add-PartitionAccessPath -AssignDriveLetter -ErrorAction SilentlyContinue; $p = Get-Partition -DiskNumber $p.DiskNumber -PartitionNumber $p.PartitionNumber }
                    if ($p.DriveLetter -and (Test-Path "$($p.DriveLetter):\Windows\System32")) { $win = "$($p.DriveLetter):" }
                }
                if (-not $win) { throw 'Windows of VM not found' }
                $bak = "$win\SequoiaMac\originais\drivers-nvidia-vm"
                New-Item -ItemType Directory -Force $bak | Out-Null
                # 1) NVIDIA drivers from VM itself (from Windows Update): saved and removed
                foreach ($d in Get-ChildItem "$win\Windows\System32\DriverStore\FileRepository" -Directory -Filter 'nv*' -ErrorAction SilentlyContinue) {
                    if (Test-Path (Join-Path $d.FullName 'nvlddmkm.sys')) {
                        takeown.exe /f $d.FullName /r /d y /a 2>&1 | Out-Null
                        icacls.exe $d.FullName /grant '*S-1-5-32-544:F' /t /q 2>&1 | Out-Null
                        Move-Item $d.FullName (Join-Path $bak $d.Name) -Force
                        $r.Add("VM NVIDIA driver removed (saved): $($d.Name)")
                    }
                }
                # 2) PC driver folder
                $repo = Get-ChildItem "$env:WINDIR\System32\DriverStore\FileRepository" -Directory -Filter 'nv*' | Where-Object { Test-Path (Join-Path $_.FullName 'nvlddmkm.sys') } | Sort-Object LastWriteTime -Descending | Select-Object -First 1
                $hds = "$win\Windows\System32\HostDriverStore\FileRepository"
                if (Test-Path $hds) {
                    takeown.exe /f "$win\Windows\System32\HostDriverStore" /r /d y /a 2>&1 | Out-Null
                    icacls.exe "$win\Windows\System32\HostDriverStore" /grant '*S-1-5-32-544:F' /t /q 2>&1 | Out-Null
                    Remove-Item "$hds\*" -Recurse -Force -ErrorAction SilentlyContinue
                }
                New-Item -ItemType Directory -Force $hds | Out-Null
                Copy-Item $repo.FullName $hds -Recurse -Force
                $n = (Get-ChildItem (Join-Path $hds $repo.Name) -Recurse -File).Count
                $r.Add("PC driver copied: $($repo.Name) ($n files)")
                # 3) nv* from System32 and SysWOW64
                $k = 0
                foreach ($dir in 'System32', 'SysWOW64') {
                    foreach ($f in Get-ChildItem "$env:WINDIR\$dir" -File -Filter 'nv*' -ErrorAction SilentlyContinue) {
                        $dst = "$win\Windows\$dir\$($f.Name)"
                        if (Test-Path $dst) { takeown.exe /f $dst /a 2>&1 | Out-Null; icacls.exe $dst /grant '*S-1-5-32-544:F' /q 2>&1 | Out-Null }
                        try { Copy-Item $f.FullName $dst -Force -ErrorAction Stop; $k++ } catch { $r.Add("failed $dir\$($f.Name)") }
                    }
                }
                $r.Add("nv* files from System32/SysWOW64 copied: $k")
                # 4) no drivers via Windows Update (VM's SOFTWARE registry)
                $hive = 'HKLM\VM_SOFTWARE'
                reg.exe load $hive "$win\Windows\System32\config\SOFTWARE" | Out-Null
                reg.exe add "$hive\Policies\Microsoft\Windows\WindowsUpdate" /v ExcludeWUDriversInQualityUpdate /t REG_DWORD /d 1 /f | Out-Null
                reg.exe add "$hive\Microsoft\Windows\CurrentVersion\DriverSearching" /v SearchOrderConfig /t REG_DWORD /d 0 /f | Out-Null
                $r.Add('VM Windows Update without drivers (ExcludeWUDriversInQualityUpdate=1, SearchOrderConfig=0)')
            } finally {
                if ($hive) { [GC]::Collect(); reg.exe unload $hive | Out-Null }
                Dismount-VHD -Path $vhd
            }
            Start-VM -Name $Nome
            $r.Add('VM started')
            Nota "GPU-P: VM NVIDIA driver rebuilt (Windows Update drivers saved to C:\SequoiaMac\originais\drivers-nvidia-vm, PC driver recopied to HostDriverStore, nv* from System32/SysWOW64, Windows Update without drivers). Undo: tools\vm-windows-mac.ps1 -Acao gpu-desligar."
        }
        'log-offline' {
            # reads end of Mac AuthUX log with VM stopped (disk mounted on PC) and starts again
            if ((Get-VM $Nome).State -ne 'Off') { Stop-VM -Name $Nome -Force }
            $vhd = (Get-VMHardDiskDrive -VMName $Nome | Select-Object -First 1).Path
            $disk = Mount-VHD -Path $vhd -PassThru | Get-Disk
            try {
                foreach ($p in ($disk | Get-Partition)) {
                    if (-not $p.DriveLetter) { $p | Add-PartitionAccessPath -AssignDriveLetter -ErrorAction SilentlyContinue; $p = Get-Partition -DiskNumber $p.DiskNumber -PartitionNumber $p.PartitionNumber }
                    $f = "$($p.DriveLetter):\Users\Public\AuthUX-mac.log"
                    if ($p.DriveLetter -and (Test-Path $f)) {
                        Copy-Item $f (Join-Path $root 'docs\authux-mac-vm.log') -Force
                        $r.AddRange([string[]](Get-Content $f -Tail 40 -Encoding UTF8))
                    }
                }
            } finally { Dismount-VHD -Path $vhd }
            Start-VM -Name $Nome
        }
        { $_ -in 'shell-instalar', 'shell-desfazer' } {
            # SequoiaShell as Windows shell in VM (instead of explorer.exe), with VM stopped:
            #  - programs in C:\SequoiaShell (bin without obj/obj32/logs, icons, sounds)
            #  - Winlogon\Shell (HKLM and each user, including default profile) -> SequoiaShell.exe
            #  - each user's settings: explorer=0 (no Explorer), finder_padrao=1 (folders in Finder)
            # shell-desfazer returns values saved in C:\SequoiaMac\originais\shell-*.txt
            $desfazer = $Acao -eq 'shell-desfazer'
            if ((Get-VM $Nome).State -ne 'Off') { Stop-VM -Name $Nome -Force; $r.Add('VM stopped') }
            $vhd = (Get-VMHardDiskDrive -VMName $Nome | Select-Object -First 1).Path
            $disk = Mount-VHD -Path $vhd -PassThru | Get-Disk
            $loaded = @()
            try {
                $win = $null
                foreach ($p in ($disk | Get-Partition)) {
                    if (-not $p.DriveLetter) { $p | Add-PartitionAccessPath -AssignDriveLetter -ErrorAction SilentlyContinue; $p = Get-Partition -DiskNumber $p.DiskNumber -PartitionNumber $p.PartitionNumber }
                    if ($p.DriveLetter -and (Test-Path "$($p.DriveLetter):\Windows\System32")) { $win = "$($p.DriveLetter):" }
                }
                if (-not $win) { throw 'Windows of VM not found' }
                $orig = "$win\SequoiaMac\originais"
                New-Item -ItemType Directory -Force $orig | Out-Null
                $exe = 'C:\SequoiaShell\bin\SequoiaShell.exe'
                if (-not $desfazer) {
                    $dst = "$win\SequoiaShell"
                    New-Item -ItemType Directory -Force "$dst\bin" | Out-Null
                    robocopy (Join-Path $root 'bin') "$dst\bin" /E /XD obj obj32 /XF *.log /NFL /NDL /NJH /NJS /NP | Out-Null
                    robocopy (Join-Path $root 'icones') "$dst\icones" /E /NFL /NDL /NJH /NJS /NP | Out-Null
                    robocopy (Join-Path $root 'sons') "$dst\sons" /E /NFL /NDL /NJH /NJS /NP | Out-Null
                    $r.Add("programs copied to C:\SequoiaShell ($((Get-ChildItem $dst -Recurse -File).Count) files)")
                }
                # HKLM
                $hive = 'HKLM\VM_SOFT2'
                reg.exe load $hive "$win\Windows\System32\config\SOFTWARE" | Out-Null; $loaded += $hive
                $k = "$hive\Microsoft\Windows NT\CurrentVersion\Winlogon"
                $old = (reg.exe query $k /v Shell 2>$null | Select-String 'REG_SZ\s+(.*)$').Matches.Groups[1].Value
                if ($desfazer) {
                    $val = if (Test-Path "$orig\shell-hklm.txt") { (Get-Content "$orig\shell-hklm.txt" -Raw).Trim() } else { 'explorer.exe' }
                    reg.exe add $k /v Shell /t REG_SZ /d $val /f | Out-Null; $r.Add("HKLM Shell -> $val")
                } else {
                    if (-not (Test-Path "$orig\shell-hklm.txt")) { Set-Content "$orig\shell-hklm.txt" $old -Encoding utf8 }
                    reg.exe add $k /v Shell /t REG_SZ /d $exe /f | Out-Null; $r.Add("HKLM Shell: $old -> $exe")
                }
                # each user (and default profile)
                foreach ($u in Get-ChildItem "$win\Users" -Directory -Force) {
                    $nt = Join-Path $u.FullName 'NTUSER.DAT'
                    if (-not (Test-Path $nt) -or $u.Name -in 'All Users', 'Public', 'Default User') { continue }
                    $h = "HKU\VM_U_$($u.Name -replace '[^A-Za-z0-9]', '')"
                    reg.exe load $h $nt 2>&1 | Out-Null
                    if ($LASTEXITCODE -ne 0) { $r.Add("profile $($u.Name): didn't load"); continue }
                    $loaded += $h
                    $uk = "$h\Software\Microsoft\Windows NT\CurrentVersion\Winlogon"
                    $bk = "$orig\shell-user-$($u.Name).txt"
                    if ($desfazer) {
                        if ((Test-Path $bk) -and (Get-Content $bk -Raw).Trim()) { reg.exe add $uk /v Shell /t REG_SZ /d (Get-Content $bk -Raw).Trim() /f | Out-Null }
                        else { reg.exe delete $uk /v Shell /f 2>&1 | Out-Null }
                        $r.Add("profile $($u.Name): Shell restored")
                    } else {
                        $uold = ''
                        $mm = reg.exe query $uk /v Shell 2>$null | Select-String 'REG_SZ\s+(.*)$'
                        if ($mm) { $uold = $mm.Matches[0].Groups[1].Value }
                        if (-not (Test-Path $bk)) { Set-Content $bk "$uold" -Encoding utf8 }
                        reg.exe add $uk /v Shell /t REG_SZ /d $exe /f | Out-Null
                        $cfg = Join-Path $u.FullName 'AppData\Roaming\Shell'
                        New-Item -ItemType Directory -Force $cfg | Out-Null
                        $aj = Join-Path $cfg 'ajustes.txt'
                        if (-not (Test-Path $aj)) { Set-Content $aj "explorer=0`r`nfinder_padrao=1" -Encoding utf8 }
                        $r.Add("profile $($u.Name): Shell -> SequoiaShell, settings $aj")
                    }
                }
                # new AuthUX (entry expects Shell's Dock and menu bar)
                if (-not $desfazer) {
                    Copy-Item (Join-Path (Split-Path $root -Parent) 'AuthUX\x64\Release.GE\AuthUX.dll') "$win\Windows\System32\AuthUX.dll" -Force
                }
            } finally {
                [GC]::Collect(); [GC]::WaitForPendingFinalizers()
                foreach ($h in $loaded) { reg.exe unload $h 2>&1 | Out-Null }
                Dismount-VHD -Path $vhd
            }
            Start-VM -Name $Nome
            $r.Add('VM started')
            if ($desfazer) { Nota "SequoiaShell is no longer VM's shell (Winlogon\Shell restored; tools\vm-windows-mac.ps1 -Acao shell-desfazer)." }
            else { Nota "SequoiaShell installed as VM's Windows shell (C:\SequoiaShell; Winlogon\Shell HKLM and each user; settings explorer=0, finder_padrao=1). Old values in C:\SequoiaMac\originais\shell-*.txt. Undo: tools\vm-windows-mac.ps1 -Acao shell-desfazer (VM stopped) or Ctrl+Alt+Shift+F11 inside VM restores Explorer instantly." }
        }
        { $_ -in 'barra-instalar', 'barra-desfazer', 'barra-log' } {
            # Taskbar rewritten (barra-nativa\MacBarra.dll, Mac Dock), with VM stopped:
            #  - barra-instalar: copies Taskbar.dll and explorer.exe from VM to docs\vm-barra, checks if interfaces
            #    ITrayUI/ITrayUIHost are in order MacBarra expects (barra-nativa\conferir-interfaces.ps1) and only then
            #    puts MacBarra.dll in System32 and swaps HKLM\SOFTWARE\Classes\CLSID\{88FC85D3...}\InProcServer32
            #    ("TrayUI Component", which explorer.exe creates to build the bar) from Taskbar.dll to MacBarra.dll
            #  - barra-desfazer: restores original value (saved in C:\SequoiaMac\originais\barra-clsid.txt)
            #  - barra-log: only copies C:\Users\Public\MacBarra.log from VM to docs\vm-barra
            if ((Get-VM $Nome).State -ne 'Off') { Stop-VM -Name $Nome -Force; $r.Add('VM stopped') }
            $vhd = (Get-VMHardDiskDrive -VMName $Nome | Select-Object -First 1).Path
            $disk = Mount-VHD -Path $vhd -PassThru | Get-Disk
            $hive = $null
            try {
                $win = $null
                foreach ($p in ($disk | Get-Partition)) {
                    if (-not $p.DriveLetter) { $p | Add-PartitionAccessPath -AssignDriveLetter -ErrorAction SilentlyContinue; $p = Get-Partition -DiskNumber $p.DiskNumber -PartitionNumber $p.PartitionNumber }
                    if ($p.DriveLetter -and (Test-Path "$($p.DriveLetter):\Windows\System32")) { $win = "$($p.DriveLetter):" }
                }
                if (-not $win) { throw 'Windows of VM not found' }
                $orig = "$win\SequoiaMac\originais"
                New-Item -ItemType Directory -Force $orig | Out-Null
                $bn = Join-Path $root 'barra-nativa'
                $pasta = Join-Path $root 'docs\vm-barra'
                New-Item -ItemType Directory -Force $pasta | Out-Null
                foreach ($f in 'MacBarra.log', 'MacBarra-falhas.txt') {
                    $src = "$win\Users\Public\$f"
                    if (Test-Path $src) { Copy-Item $src (Join-Path $pasta $f) -Force }
                }
                if (Test-Path "$win\Users\Public\MacBarra.log") { $r.Add('--- end of MacBarra.log from VM:'); $r.AddRange([string[]](Get-Content "$win\Users\Public\MacBarra.log" -Tail 40 -Encoding UTF8)) }
                if ($Acao -ne 'barra-log') {
                    # reg load (RegLoadKey) from this PC fails for any hive ("name too long"); RegLoadAppKey
                    # loads VM's SOFTWARE hive privately (stays open only while it has a handle)
                    Add-Type -ErrorAction SilentlyContinue @'
using System; using System.Runtime.InteropServices;
public static class RegApp {
  [DllImport("advapi32.dll", CharSet=CharSet.Unicode)] static extern int RegLoadAppKeyW(string file, out IntPtr key, int sam, int opt, int res);
  [DllImport("advapi32.dll", CharSet=CharSet.Unicode)] static extern int RegCreateKeyExW(IntPtr hKey, string sub, int res, string cls, int opt, int sam, IntPtr sa, out IntPtr result, out int disp);
  [DllImport("advapi32.dll", CharSet=CharSet.Unicode)] static extern int RegOpenKeyExW(IntPtr hKey, string sub, int opt, int sam, out IntPtr result);
  [DllImport("advapi32.dll", CharSet=CharSet.Unicode)] static extern int RegSetValueExW(IntPtr h, string name, int res, int type, byte[] data, int cb);
  [DllImport("advapi32.dll", CharSet=CharSet.Unicode)] static extern int RegQueryValueExW(IntPtr h, string name, IntPtr res, out int type, byte[] data, ref int cb);
  [DllImport("advapi32.dll")] static extern int RegCloseKey(IntPtr h);
  [DllImport("advapi32.dll", SetLastError=true)] static extern bool OpenProcessToken(IntPtr p, int acc, out IntPtr tok);
  [DllImport("advapi32.dll", SetLastError=true, CharSet=CharSet.Unicode)] static extern bool LookupPrivilegeValueW(string sys, string name, out long luid);
  [StructLayout(LayoutKind.Sequential, Pack=4)] struct TP { public int Count; public long Luid; public int Attr; }
  [DllImport("advapi32.dll", SetLastError=true)] static extern bool AdjustTokenPrivileges(IntPtr tok, bool dis, ref TP n, int len, IntPtr p, IntPtr r);
  [DllImport("kernel32.dll")] static extern IntPtr GetCurrentProcess();
  public static IntPtr Raiz = IntPtr.Zero;
  public static void Enable(string n) { IntPtr t; OpenProcessToken(GetCurrentProcess(), 0x28, out t); TP tp = new TP(); tp.Count = 1; LookupPrivilegeValueW(null, n, out tp.Luid); tp.Attr = 2; AdjustTokenPrivileges(t, false, ref tp, 0, IntPtr.Zero, IntPtr.Zero); }
  public static int Carregar(string arq) { return RegLoadAppKeyW(arq, out Raiz, 0xF003F, 0, 0); }
  public static void Fechar() { if (Raiz != IntPtr.Zero) { RegCloseKey(Raiz); Raiz = IntPtr.Zero; } }
  public static string Get(string sub, string name) {
    IntPtr h;
    if (RegOpenKeyExW(Raiz, sub, 0, 0x20019, out h) != 0) return null;
    byte[] b = new byte[4096]; int cb = b.Length; int type;
    int r = RegQueryValueExW(h, name, IntPtr.Zero, out type, b, ref cb); RegCloseKey(h);
    if (r != 0) return null; return System.Text.Encoding.Unicode.GetString(b, 0, cb).TrimEnd('\0');
  }
  // opens parent key with backup/restore (bypasses TrustedInstaller ACL) and creates/opens child via it
  public static int SetSub(string pai, string filha, string name, string val, int type) {
    IntPtr hp, h; int d;
    int r = RegCreateKeyExW(Raiz, pai, 0, null, 4, 0, IntPtr.Zero, out hp, out d);
    if (r != 0) { r = RegOpenKeyExW(Raiz, pai, 0, 0xF003F, out hp); if (r != 0) return 1000 + r; }
    r = RegCreateKeyExW(hp, filha, 0, null, 0, 0xF003F, IntPtr.Zero, out h, out d);
    if (r != 0) r = RegCreateKeyExW(hp, filha, 0, null, 4, 0, IntPtr.Zero, out h, out d);
    RegCloseKey(hp); if (r != 0) return 2000 + r;
    byte[] b = System.Text.Encoding.Unicode.GetBytes(val + "\0");
    r = RegSetValueExW(h, name, 0, type, b, b.Length); RegCloseKey(h); return r == 0 ? 0 : 3000 + r;
  }
}
'@
                    [RegApp]::Enable('SeRestorePrivilege'); [RegApp]::Enable('SeBackupPrivilege')
                    $c0 = [RegApp]::Carregar("$win\Windows\System32\config\SOFTWARE")
                    $r.Add("VM SOFTWARE registry opened (RegLoadAppKey): code $c0")
                    if ($c0 -ne 0) { throw "couldn't open VM SOFTWARE registry (code $c0)" }
                    $hive = 'app'
                    $ck = 'Classes\CLSID\{88FC85D3-7090-4F53-8F7A-EB0268162788}\InProcServer32'
                    $atual = [RegApp]::Get($ck, '')
                    $r.Add("TrayUI Component now: '$atual' (order: '$([RegApp]::Get($ck, 'MacBarraOrdem'))')")
                    function GravarClsid([string]$nome, [string]$valor) {
                        $c = [RegApp]::SetSub('Classes\CLSID', '{88FC85D3-7090-4F53-8F7A-EB0268162788}\InProcServer32', $nome, $valor, 1)
                        if ($c -eq 0) { return 'ok' }
                        return "FAILED (code $c)"
                    }
                    if ($Acao -eq 'barra-desfazer') {
                        $volta = if (Test-Path "$orig\barra-clsid.txt") { (Get-Content "$orig\barra-clsid.txt" -Raw).Trim() } else { '' }
                        if (-not $volta) { $volta = 'C:\Windows\System32\Taskbar.dll' }
                        $r.Add("TrayUI Component -> $volta : " + (GravarClsid '' $volta))
                        Nota "original taskbar restored (TrayUI Component -> $volta; tools\vm-windows-mac.ps1 -Acao barra-desfazer)."
                    } else {
                        Copy-Item "$win\Windows\System32\Taskbar.dll", "$win\Windows\explorer.exe" $pasta -Force
                        $conf = & (Join-Path $bn 'conferir-interfaces.ps1') -Pasta $pasta 2>&1
                        $confOk = $LASTEXITCODE -eq 0
                        $r.AddRange([string[]]($conf | ForEach-Object { "$_" }))
                        if (-not $confOk) {
                            $r.Add('MacBarra NOT activated: VM Windows interfaces differ from what bar expects')
                        } else {
                            Copy-Item (Join-Path $bn 'bin\MacBarra.dll') "$win\Windows\System32\MacBarra.dll" -Force
                            $bk = "$orig\barra-clsid.txt"
                            if ($atual -and $atual -notmatch 'MacBarra' -and (-not (Test-Path $bk) -or -not (Get-Content $bk -Raw).Trim())) { Set-Content $bk $atual -Encoding utf8 }
                            $r.Add("MacBarra.dll copied ($((Get-Item (Join-Path $bn 'bin\MacBarra.dll')).Length) bytes)")
                            $r.Add('TrayUI Component -> C:\Windows\System32\MacBarra.dll : ' + (GravarClsid '' 'C:\Windows\System32\MacBarra.dll'))
                            $r.Add('ThreadingModel Apartment : ' + (GravarClsid 'ThreadingModel' 'Apartment'))
                            $ordem = ($conf | ForEach-Object { "$_" } | Where-Object { $_ -match '^ORDEM=(\d+)' } | Select-Object -First 1) -replace '^ORDEM=', ''
                            $r.Add("MacBarraOrdem = $ordem : " + (GravarClsid 'MacBarraOrdem' $ordem))
                            $r.Add("after: '$([RegApp]::Get($ck, ''))' ThreadingModel '$([RegApp]::Get($ck, 'ThreadingModel'))' order '$([RegApp]::Get($ck, 'MacBarraOrdem'))'")
                            Remove-Item "$win\Users\Public\MacBarra-falhas.txt", "$win\Users\Public\MacBarra-desligada.txt" -ErrorAction SilentlyContinue
                            Nota "taskbar rewritten (Mac Dock) installed: MacBarra.dll in System32 and HKLM\SOFTWARE\Classes\CLSID\{88FC85D3-7090-4F53-8F7A-EB0268162788}\InProcServer32 (TrayUI Component, before $atual) -> MacBarra.dll. If explorer crashes 3 times DLL falls back to original bar; C:\Users\Public\MacBarra-desligada.txt also disables. Undo: tools\vm-windows-mac.ps1 -Acao barra-desfazer."
                        }
                    }
                }
            } finally {
                if ($hive) { [RegApp]::Fechar(); [GC]::Collect(); [GC]::WaitForPendingFinalizers(); Start-Sleep -Milliseconds 500 }
                Dismount-VHD -Path $vhd
                Start-VM -Name $Nome
                $r.Add('VM started')
            }
        }
        'authux-dll' {
            # only swaps AuthUX.dll (Documents\AuthUX\x64\Release.GE) with VM stopped; doesn't touch registry
            if ((Get-VM $Nome).State -ne 'Off') { Stop-VM -Name $Nome -Force; $r.Add('VM stopped') }
            $vhd = (Get-VMHardDiskDrive -VMName $Nome | Select-Object -First 1).Path
            $disk = Mount-VHD -Path $vhd -PassThru | Get-Disk
            try {
                $win = $null
                foreach ($p in ($disk | Get-Partition)) {
                    if (-not $p.DriveLetter) { $p | Add-PartitionAccessPath -AssignDriveLetter -ErrorAction SilentlyContinue; $p = Get-Partition -DiskNumber $p.DiskNumber -PartitionNumber $p.PartitionNumber }
                    if ($p.DriveLetter -and (Test-Path "$($p.DriveLetter):\Windows\System32")) { $win = "$($p.DriveLetter):" }
                }
                if (-not $win) { throw 'Windows of VM not found' }
                $dll = Join-Path (Split-Path $root -Parent) 'AuthUX\x64\Release.GE\AuthUX.dll'
                Copy-Item $dll "$win\Windows\System32\AuthUX.dll" -Force
                $r.Add("AuthUX.dll swapped ($((Get-Item $dll).Length) bytes)")
                $logVm = "$win\Users\Public\AuthUX-mac.log"
                if (Test-Path $logVm) { Copy-Item $logVm (Join-Path $root 'docs\authux-mac-vm.log') -Force; $r.AddRange([string[]](Get-Content $logVm -Tail 25 -Encoding UTF8)) }
            } finally {
                Dismount-VHD -Path $vhd
                Start-VM -Name $Nome
                $r.Add('VM started')
            }
            Nota "AuthUX.dll swapped with VM stopped (Ctrl+Alt+Del with entry fade and Esc = Cancel)."
        }
        'registro-diag' {
            # read only: why VM registry reg load fails (config files and attempt to load each hive)
            if ((Get-VM $Nome).State -ne 'Off') { Stop-VM -Name $Nome -Force; $r.Add('VM stopped') }
            $vhd = (Get-VMHardDiskDrive -VMName $Nome | Select-Object -First 1).Path
            $r.Add("disk: $vhd")
            $disk = Mount-VHD -Path $vhd -PassThru | Get-Disk
            try {
                foreach ($p in ($disk | Get-Partition)) {
                    if (-not $p.DriveLetter) { $p | Add-PartitionAccessPath -AssignDriveLetter -ErrorAction SilentlyContinue; $p = Get-Partition -DiskNumber $p.DiskNumber -PartitionNumber $p.PartitionNumber }
                    $r.Add("partition $($p.PartitionNumber) letter '$($p.DriveLetter)' $([int]($p.Size/1GB)) GB type $($p.Type)")
                    if ($p.DriveLetter -and (Test-Path "$($p.DriveLetter):\Windows\System32\config")) {
                        $cfg = "$($p.DriveLetter):\Windows\System32\config"
                        Get-ChildItem $cfg -Force -File | Where-Object { $_.Name -match '^(SOFTWARE|SYSTEM)' } | ForEach-Object { $r.Add("  $($_.Name) $($_.Length) $($_.Attributes) $($_.LastWriteTime)") }
                        foreach ($h in 'SOFTWARE', 'SYSTEM') {
                            $o = reg.exe load "HKLM\VMDIAG_$h" "$cfg\$h" 2>&1
                            $r.Add("  reg load $h -> $LASTEXITCODE $o")
                            if ($LASTEXITCODE -eq 0) {
                                $q = reg.exe query "HKLM\VMDIAG_$h\Classes\CLSID\{88FC85D3-7090-4F53-8F7A-EB0268162788}\InProcServer32" 2>&1
                                if ($h -eq 'SOFTWARE') { $r.AddRange([string[]]@($q | ForEach-Object { "    $_" })) }
                                [GC]::Collect(); reg.exe unload "HKLM\VMDIAG_$h" 2>&1 | Out-Null
                            }
                        }
                    }
                }
            } finally {
                Dismount-VHD -Path $vhd
                Start-VM -Name $Nome
                $r.Add('VM started')
            }
        }
        'gpu-desligar' {
            if ((Get-VM $Nome).State -ne 'Off') { Stop-VM -Name $Nome -Force }
            Remove-VMGpuPartitionAdapter -VMName $Nome -ErrorAction SilentlyContinue
            Start-VM -Name $Nome
            $r.Add('GPU removed from VM and VM started')
            Nota "GPU-P removed from VM (Remove-VMGpuPartitionAdapter)."
        }
        default { $r.Add("unknown action: $Acao") }
    }
    ("ok`r`n" + ($r -join "`r`n")) | Set-Content $out -Encoding utf8
} catch {
    ("erro: $($_.Exception.Message)`r`n" + ($r -join "`r`n")) | Set-Content $out -Encoding utf8
    exit 1
}