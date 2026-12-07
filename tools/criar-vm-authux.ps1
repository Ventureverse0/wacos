# Creates AuthUX test VM in Hyper-V (Generation 2, virtual TPM, Secure Boot) and checks ISO build.
# Usage: powershell -ExecutionPolicy Bypass -File tools\criar-vm-authux.ps1   (asks for admin)
# Undo: Remove-VM -Name AuthUX-Teste -Force; delete folder %USERPROFILE%\Hyper-V\AuthUX-Teste
# -Perfil: caller's profile (if elevated with another account, USERPROFILE would be admin's)
param([switch]$Admin, [string]$Perfil = $env:USERPROFILE)
$root = Split-Path $PSScriptRoot -Parent
$out  = Join-Path $root 'docs\ultima-execucao-vm.txt'
$log  = Join-Path $root 'docs\registro-mudancas.txt'
$iso  = "$Perfil\Downloads\26200.9711_amd64_en-us_professional_85096553_convert\26100.1.240331-1435.GE_RELEASE_CLIENTPRO_OEMRET_X64FRE_EN-US.ISO"
$nome = 'AuthUX-Teste'
$pasta = "$Perfil\Hyper-V\$nome"

if (-not $Admin) {
    Remove-Item $out -ErrorAction SilentlyContinue
    $p = Start-Process powershell.exe -Verb RunAs -Wait -PassThru -WindowStyle Hidden -ArgumentList "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`" -Admin -Perfil `"$Perfil`""
    exit $p.ExitCode
}

$r = @()
try {
    # ISO build (reads install.wim/esd without installing anything)
    $m = Mount-DiskImage -ImagePath $iso -PassThru
    $l = ($m | Get-Volume).DriveLetter
    $img = Get-ChildItem "${l}:\sources" -Include install.wim, install.esd -Recurse | Select-Object -First 1
    $i = Get-WindowsImage -ImagePath $img.FullName -Index 1
    $r += "ISO: $($i.ImageName)  version $($i.Version)  language $($i.Languages -join ',')"
    Dismount-DiskImage -ImagePath $iso | Out-Null

    if (Get-VM -Name $nome -ErrorAction SilentlyContinue) { throw "VM named $nome already exists" }
    New-Item -ItemType Directory -Force $pasta | Out-Null
    $vm = New-VM -Name $nome -Generation 2 -MemoryStartupBytes 8GB -Path "$Perfil\Hyper-V" `
                 -NewVHDPath "$pasta\disco.vhdx" -NewVHDSizeBytes 80GB -SwitchName 'Default Switch'
    Set-VM -VM $vm -ProcessorCount 4 -StaticMemory -AutomaticCheckpointsEnabled $false -CheckpointType Standard
    Set-VMFirmware -VM $vm -EnableSecureBoot On -SecureBootTemplate MicrosoftWindows
    Set-VMKeyProtector -VM $vm -NewLocalKeyProtector
    Enable-VMTPM -VM $vm
    $dvd = Add-VMDvdDrive -VM $vm -Path $iso -Passthru
    Set-VMFirmware -VM $vm -FirstBootDevice $dvd
    Set-VMVideo -VM $vm -HorizontalResolution 1920 -VerticalResolution 1080 -ResolutionType Single -ErrorAction SilentlyContinue
    $r += "VM $nome created: Generation 2, 4 vCPU, 8 GB, 80 GB disk (dynamic) at $pasta, virtual TPM, Secure Boot, Default Switch network"

    $pastaLog = "%USERPROFILE%\Hyper-V\$nome"  # log goes to GitHub: no account name
    $agora = Get-Date -Format 'yyyy-MM-dd HH:mm'
    Add-Content $log -Encoding utf8 ("`r`n[$agora] AuthUX test VM created in Hyper-V (tools\criar-vm-authux.ps1, as admin): $nome at $pastaLog, ISO 26200.9711 from UUP dump. Undo: Remove-VM -Name $nome -Force and delete folder $pastaLog.")
    ("ok`r`n" + ($r -join "`r`n")) | Set-Content $out -Encoding utf8
} catch {
    ("error: $($_.Exception.Message)`r`n" + ($r -join "`r`n")) | Set-Content $out -Encoding utf8
    exit 1
}