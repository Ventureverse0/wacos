# Publishes a new WacOS version on GitHub with the FULL package (programs, icons, SF fonts, macOS sounds and
# cursor), built on this PC: the fonts, sounds and cursor are not in the repository, so GitHub Actions can't build
# this package (it only checks that the code compiles).
#   1. next version = build-<highest build-N + 1>
#   2. writes bin\versao.txt (version, commit, date): the updater compares it with the latest release
#   3. tools\empacotar.ps1 -SemSistema -SemAjustes (no personal settings) -> dist\WacOS-<date>.zip
#   4. git push, then a release with that zip as the latest
# Run it from a normal PowerShell of the user (it reads the installed fonts and the cursor in use).
#   BETA-TEST: with the generated Rust edition (rust-teste\build-rust.ps1 -Zip), WacOSTroca.exe goes in bin\ of the package
#   and WacOS-Rust.zip goes as asset of the same release (WacOSTroca --instalar downloads from it). -RustDist points to the folder
#   dist of the Rust edition (default: the worktree's of the port).
param([string]$Notas = '', [string]$RustDist = '')
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
Set-Location $root
$repo = 'Ventureverse0/wacos'
$log = Join-Path $root 'dist\publicar.log'
function L($s) { $s | Tee-Object -FilePath $log -Append | Write-Host }
New-Item -ItemType Directory -Force (Join-Path $root 'dist') | Out-Null
"" | Set-Content $log

# highest build-N + 1 (not the count: builds 1 to 16 were deleted on 20/11/2026, during license change)
$n = (@(gh release list -R $repo --limit 1000 --json tagName --jq '.[].tagName' | Where-Object { $_ -match '^build-(\d+)$' } | ForEach-Object { [int]($_ -replace '^build-', '') }) + @(17) | Measure-Object -Maximum).Maximum + 1
$tag = "build-$n"
git push -q origin main 2>&1 | Out-Null
$sha = (git rev-parse HEAD).Trim()
L "version: $tag ($sha)"
Set-Content -Encoding utf8 (Join-Path $root 'bin\versao.txt') @($tag, $sha, (Get-Date -Format 'yyyy-MM-dd HH:mm'))

# BETA-TEST: the switcher enters the C++ package and the Rust edition zip goes along in the release
if (-not $RustDist) {
    foreach ($c in @((Join-Path $root 'rust-teste\dist'), (Join-Path $root '.claude\worktrees\rust-port-teste-23da8b\rust-teste\dist'))) {
        if (Test-Path (Join-Path $c 'WacOS-Rust.zip')) { $RustDist = $c; break }
    }
}
$rustZip = $null
if ($RustDist -and (Test-Path (Join-Path $RustDist 'WacOS-Rust.zip'))) {
    $rustZip = Get-Item (Join-Path $RustDist 'WacOS-Rust.zip')
    $troca = Join-Path $RustDist 'WacOS-Rust\bin\WacOSTroca.exe'
    if (Test-Path $troca) { Copy-Item $troca (Join-Path $root 'bin\WacOSTroca.exe') -Force; L "beta: WacOSTroca.exe copied to bin" }
    else { L 'WARNING: WacOSTroca.exe not found; BETA-TEST will not work in this build' }
} else { L 'WARNING: WacOS-Rust.zip not found; release goes out without Rust edition (BETA-TEST)' }

& powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'empacotar.ps1') -SemSistema -SemAjustes *>&1 | ForEach-Object { L "$_" }
if ($LASTEXITCODE -ne 0) { L 'ERROR: empacotar.ps1 failed'; exit 1 }  # otherwise it would upload the latest zip from another round
$zip = Get-ChildItem (Join-Path $root 'dist') -Filter 'WacOS-*.zip' | Sort-Object LastWriteTime -Descending | Select-Object -First 1
if (-not $zip) { L 'ERROR: package was not generated'; exit 1 }

if (-not $Notas) {
    $antes = gh release list -R $repo --limit 1 --json tagName --jq '.[0].tagName'
    $Notas = if ($antes) { (git log --pretty=format:'- %s' "$antes..HEAD") -join "`n" } else { '- New version' }
}
$nf = Join-Path $root 'dist\notas.md'
Set-Content -Encoding utf8 $nf $Notas
$assets = @($zip.FullName)
if ($rustZip) { $assets += $rustZip.FullName }  # WacOSTroca --instalar looks for WacOS-Rust*.zip in latest release
gh release create $tag @assets -R $repo --target $sha --title "WacOS $tag" --notes-file $nf --latest 2>&1 | ForEach-Object { L "$_" }
L "published: $tag ($([math]::Round($zip.Length / 1MB)) MB)"
