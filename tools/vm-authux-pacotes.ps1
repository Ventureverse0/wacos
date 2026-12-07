# Creates a data disk (pacotes.vhdx) with updates 26200.9711 and AuthUX, attaches to AuthUX-Teste VM and opens VM window.
# Usage: powershell -ExecutionPolicy Bypass -File tools\vm-authux-pacotes.ps1   (asks for admin)
# -Perfil: caller's profile (if elevated with another account, USERPROFILE would be admin's)
param([switch]$Admin, [string]$Perfil = $env:USERPROFILE)
$root = Split-Path $PSScriptRoot -Parent
$out  = Join-Path $root 'docs\ultima-execucao-vm.txt'
$log  = Join-Path $root 'docs\registro-mudancas.txt'
$uup  = "$Perfil\Downloads\26200.9711_amd64_en-us_professional_85096553_convert\UUPs"
$nome = 'AuthUX-Teste'
$vhd  = "$Perfil\Hyper-V\$nome\pacotes.vhdx"

if (-not $Admin) {
    Remove-Item $out -ErrorAction SilentlyContinue
    $p = Start-Process powershell.exe -Verb RunAs -Wait -PassThru -WindowStyle Hidden -ArgumentList "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`" -Admin -Perfil `"$Perfil`""
    exit $p.ExitCode
}

$r = @()
try {
    if (-not (Test-Path $vhd)) {
        New-VHD -Path $vhd -SizeBytes 12GB -Dynamic | Out-Null
        $d = Mount-VHD -Path $vhd -Passthru | Initialize-Disk -PartitionStyle GPT -PassThru |
             New-Partition -UseMaximumSize -AssignDriveLetter | Format-Volume -FileSystem NTFS -NewFileSystemLabel PACOTES -Confirm:$false
        $l = $d.DriveLetter
        New-Item -ItemType Directory "${l}:\atualizacoes", "${l}:\authux" | Out-Null
        foreach ($f in 'Windows11.0-KB5043080-x64.msu', 'Windows11.0-KB5127648-x64.msu', 'Windows11.0-KB5054156-x64.cab') {
            Copy-Item (Join-Path $uup $f) "${l}:\atualizacoes\"
        }
        Copy-Item "$Perfil\Documents\AuthUX\x64\Release.GE\AuthUX.dll" "${l}:\authux\"
        @'
@echo off
rem Run as admin INSIDE VM. Order: 24H2 checkpoint, 26100.9711 cumulative, 25H2 enablement (26200).
cd /d %~dp0
dism /online /add-package /packagepath:Windows11.0-KB5043080-x64.msu /norestart
dism /online /add-package /packagepath:Windows11.0-KB5127648-x64.msu /norestart
dism /online /add-package /packagepath:Windows11.0-KB5054156-x64.cab /norestart
echo.
echo Done. Reboot VM.
pause
'@ | Set-Content "${l}:\atualizacoes\instalar.cmd" -Encoding ascii
        Dismount-VHD -Path $vhd
        $r += "pacotes.vhdx created with atualizacoes\ (KB5043080, KB5127648, KB5054156, instalar.cmd) and authux\AuthUX.dll"
    }
    if (-not (Get-VMHardDiskDrive -VMName $nome | Where-Object Path -eq $vhd)) {
        Add-VMHardDiskDrive -VMName $nome -Path $vhd
        $r += "pacotes.vhdx attached to VM"
    }
    Start-Process vmconnect.exe -ArgumentList "localhost `"$nome`""
    $r += "VM window opened"
    $agora = Get-Date -Format 'yyyy-MM-dd HH:mm'
    Add-Content $log -Encoding utf8 ("`r`n[$agora] VM ${nome}: data disk %USERPROFILE%\Hyper-V\$nome\pacotes.vhdx (updates 26200.9711 + AuthUX.dll) attached to VM (tools\vm-authux-pacotes.ps1). Only affects VM.")
    ("ok`r`n" + ($r -join "`r`n")) | Set-Content $out -Encoding utf8
} catch {
    ("error: $($_.Exception.Message)`r`n" + ($r -join "`r`n")) | Set-Content $out -Encoding utf8
    exit 1
}