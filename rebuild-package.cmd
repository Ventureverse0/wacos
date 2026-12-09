@echo off
setlocal EnableExtensions

rem Build and verify a release candidate in a disposable local workspace.
rem This script never deploys binaries or bypasses the official privacy scan.

set "SOURCE=%~dp0"
for /f "delims=" %%H in ('git -C "%SOURCE%" rev-parse HEAD') do set "COMMIT=%%H"
if not defined COMMIT goto :no_git

for /f "delims=" %%I in ('powershell.exe -NoProfile -Command "Get-Date -Format yyyyMMdd-HHmmss"') do set "STAMP=%%I"
if not defined STAMP goto :failed

set "BASE=C:\WacOSBuild"
set "ROOT=%BASE%\candidate-%STAMP%"
set "ZIP=%BASE%\WacOS-%STAMP%.zip"
set "VERIFY=%BASE%\verify-%STAMP%"

if exist "%ROOT%" goto :collision
if exist "%ZIP%" goto :collision
if exist "%VERIFY%" goto :collision
if not exist "%BASE%" mkdir "%BASE%"
if errorlevel 1 goto :failed

echo Source commit: %COMMIT%
echo Creating isolated workspace: %ROOT%
git clone --local --no-checkout "%SOURCE%" "%ROOT%"
if errorlevel 1 goto :failed
git -C "%ROOT%" checkout --detach "%COMMIT%"
if errorlevel 1 goto :failed

rem Overlay current tracked edits and untracked source/assets, excluding generated outputs and local artifacts.
robocopy "%SOURCE%" "%ROOT%" /E /XD "%SOURCE%.git" "%SOURCE%bin" "%SOURCE%dist" "%SOURCE%.idea" "%SOURCE%.junie" "%SOURCE%memory" "%SOURCE%temp" "%SOURCE%test_install" "%SOURCE%test_wallpaper"
if errorlevel 8 goto :copy_failed

rem Keep tracked deletions from the current working tree instead of restoring them from HEAD.
for /f "usebackq delims=" %%F in (`git -C "%SOURCE%" diff HEAD --name-only --diff-filter=D`) do if exist "%ROOT%\%%F" del /q "%ROOT%\%%F"

git -C "%ROOT%" rev-parse HEAD
git -C "%ROOT%" status --short --branch
if not exist "%ROOT%\src\shell\papel_animado_gpu.cpp" goto :missing_source
if not exist "%ROOT%\src\shell\papel_animado_gpu.h" goto :missing_source

pushd "%ROOT%"
call build.cmd
if errorlevel 1 goto :build_failed
call build.cmd janelas
if errorlevel 1 goto :build_failed

rem build.cmd suppresses version-script errors, so run and validate metadata explicitly.
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tools\versao.ps1
if errorlevel 1 goto :build_failed
powershell.exe -NoProfile -Command "$v=@(Get-Content -LiteralPath 'bin\versao.txt'); $h=(git rev-parse HEAD).Trim(); if ($v.Count -ne 3 -or $v[1].Trim() -ne $h -or $v[0].Trim() -notmatch '^local-[0-9a-f]{12}-\d{14}$') { throw 'Version metadata is missing, malformed, or does not match local HEAD' }"
if errorlevel 1 goto :metadata_failed

for %%F in (WacOSShell.exe WacOSFinder.exe WacOSSettings.exe WacOSActivityMonitor.exe WacOSTerminal.exe WacOSCalculator.exe WacOSNotes.exe WacOSScreenshot.exe WacOSPreview.exe WacOSReminders.exe WacOSCalendar.exe WacOSTextEdit.exe WacOSClock.exe WacOSWeather.exe WacOSContacts.exe WacOSPhotos.exe WacOSTimeMachine.exe WacOSMusic.exe WacOSQuickTime.exe WacOSForceQuit.exe WacOSTitleBars.exe WacOSWindow.dll WacOSWindow32.dll WacOSGancho.dll WacOSGancho32.dll WacOSSetup.exe versao.txt) do if not exist "bin\%%F" goto :missing_output

echo Running the official packager. Any privacy-scan failure is a hard stop.
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tools\empacotar.ps1 -SemSistema -SemAjustes -Zip "%ZIP%"
if errorlevel 1 goto :package_failed
if not exist "%ZIP%" goto :package_failed

powershell.exe -NoProfile -Command "$ErrorActionPreference='Stop'; Expand-Archive -LiteralPath '%ZIP%' -DestinationPath '%VERIFY%'; $pairs=@(@{src='bin\WacOSSetup.exe';dst='%VERIFY%\WacOSSetup.exe'},@{src='bin\WacOSShell.exe';dst='%VERIFY%\bin\WacOSShell.exe'},@{src='bin\WacOSSettings.exe';dst='%VERIFY%\bin\WacOSSettings.exe'},@{src='bin\versao.txt';dst='%VERIFY%\bin\versao.txt'}); foreach($p in $pairs){if(!(Test-Path -LiteralPath $p.dst)){throw ('Package file missing: '+$p.dst)}; $a=(Get-FileHash -LiteralPath $p.src -Algorithm SHA256).Hash; $b=(Get-FileHash -LiteralPath $p.dst -Algorithm SHA256).Hash; if($a -ne $b){throw ('Package hash mismatch: '+$p.dst)}; Write-Output ('MATCH '+$p.dst+' '+$a)}"
if errorlevel 1 goto :verify_failed

popd
echo.
echo Candidate ZIP verified: %ZIP%
echo Isolated build workspace: %ROOT%
certutil -hashfile "%ZIP%" SHA256
echo No installation, publication, or production-file replacement was performed.
exit /b 0

:no_git
echo STOP: Git could not identify the local source commit.
exit /b 1

:collision
echo STOP: A candidate path already exists. Run again at a later time or choose a new timestamp.
exit /b 1

:copy_failed
echo STOP: The current source snapshot could not be copied completely.
goto :failed

:missing_source
echo STOP: The expected native GPU wallpaper source files are missing.
goto :failed

:build_failed
popd
echo STOP: A build command failed. Do not package or distribute this candidate.
goto :failed

:metadata_failed
popd
echo STOP: Local version metadata did not validate. Do not package this candidate.
goto :failed

:missing_output
popd
echo STOP: A required application or installer output is missing. Do not package this candidate.
goto :failed

:package_failed
popd
echo STOP: Official packaging failed or created no ZIP. Preserve its exact privacy-scan report; do not bypass it.
goto :failed

:verify_failed
popd
echo STOP: Extracted package contents did not match the candidate build hashes.
goto :failed

:failed
echo Candidate was not verified. No production files were changed.
exit /b 1