# WacOS release package walkthrough (`cmd.exe`)

This procedure shows how to build and verify a candidate package so that the extracted `WacOSSetup.exe` installs the application files built from the intended source revision. It does not publish a release or replace files in the active checkout or installed WacOS.

## Important distinction

`WacOSSetup.exe` is not a self-contained application bundle. The official ZIP contains `WacOSSetup.exe` at its root and the application payload under `bin\`, alongside `tools\` and other assets. When run from the extracted package folder, Setup detects the neighboring `bin\WacOSShell.exe` and copies the packaged `bin`, icons, sounds, tools, and supported assets into `%LOCALAPPDATA%\Programs\WacOS`. Running only the EXE without extracting the ZIP does not deliver the current application payload.

A build does not create a Git commit. `git rev-parse HEAD` identifies the source commit; SHA-256 hashes identify the exact built and packaged files.

## 1. Check the source and create an isolated workspace

Run these commands in `cmd.exe`. The existing local checkout is the source; these commands do not contact any remote service:

```bat
git -C E:\OS\WacOS status --short --branch
git -C E:\OS\WacOS rev-parse HEAD
for /f %H in ('git -C E:\OS\WacOS rev-parse HEAD') do set "COMMIT=%H"
echo Local source commit: %COMMIT%
```

Use the local `HEAD` shown above as the intended application source revision. Review `git status` before proceeding: a local clone contains committed files only, not uncommitted changes. Do not assume unrelated working-tree edits are included. The two local build-script changes are intentionally copied into the isolated workspace below; if other uncommitted application-source changes must be included, stop and prepare a reviewed, separate source copy. Do not stage or commit changes as part of this procedure.

Choose a new, unused folder outside the Windows user profile. The following example paths are fixed for this walkthrough; if any already exists, change the suffix consistently before continuing. Never reuse a candidate ZIP path because the packager deletes an existing ZIP at its requested destination.

```bat
set "ROOT=C:\WacOSBuild\release-local-20261209-1943"
set "ZIP=C:\WacOSBuild\WacOS-local-20261209-1943.zip"
set "VERIFY=C:\WacOSBuild\verify-local-20261209-1943"
if exist "%ROOT%" echo STOP: choose a different ROOT folder.
if exist "%ZIP%" echo STOP: choose a different ZIP path.
if exist "%VERIFY%" echo STOP: choose a different VERIFY folder.
if not exist C:\WacOSBuild mkdir C:\WacOSBuild
git clone --local --no-checkout E:\OS\WacOS "%ROOT%"
```

This makes a clone from the existing local Git object database and does not use a network URL. Check the `git clone` exit code immediately (`echo %ERRORLEVEL%`). If it is nonzero, stop. Then pin and verify the source:

```bat
git -C "%ROOT%" checkout --detach "%COMMIT%"
echo %ERRORLEVEL%
git -C "%ROOT%" rev-parse HEAD
git -C "%ROOT%" status --short --branch
if not exist "%ROOT%\src\shell\papel_animado_gpu.cpp" echo STOP: GPU wallpaper source missing.
if not exist "%ROOT%\src\shell\papel_animado_gpu.h" echo STOP: GPU wallpaper header missing.
```

The printed `HEAD` must equal `%COMMIT%`; the isolated clone should initially have no modified or untracked files. This change set updates the local version-generation script and build comment without committing them, so copy only those two intended files into the isolated workspace and verify the copies. Do not copy the whole dirty working tree or unrelated files:

```bat
copy /y E:\OS\WacOS\build.cmd "%ROOT%\build.cmd"
copy /y E:\OS\WacOS\tools\versao.ps1 "%ROOT%\tools\versao.ps1"
fc /b E:\OS\WacOS\build.cmd "%ROOT%\build.cmd"
fc /b E:\OS\WacOS\tools\versao.ps1 "%ROOT%\tools\versao.ps1"
git -C "%ROOT%" status --short
```

Both `fc /b` commands should report no differences. The isolated clone will now show these two files as local modifications; do not stage or commit them. The application source commit remains `%COMMIT%`; the modified build scripts are separately identified by their byte-for-byte copies. If the local checkout lacks the requested commit or Git objects, stop; do not substitute a remote repository.

## 2. Build and verify the version identity

Open the isolated root and build the complete application. `build.cmd` builds the shell, Settings, applications, and `WacOSSetup.exe`; `build.cmd janelas` produces the additional title-bar components used by the package. Run each command separately and inspect its exit code before continuing:

```bat
cd /d "%ROOT%"
call build.cmd
echo %ERRORLEVEL%
```

If the exit code is not `0`, stop. Otherwise:

```bat
call build.cmd janelas
echo %ERRORLEVEL%
```

Again, stop if the exit code is not `0`. Confirm that required outputs exist and record their sizes:

```bat
if not exist bin\WacOSShell.exe echo STOP: WacOSShell.exe missing.
if not exist bin\WacOSSettings.exe echo STOP: WacOSSettings.exe missing.
if not exist bin\WacOSSetup.exe echo STOP: WacOSSetup.exe missing.
if not exist bin\WacOSWindow.dll echo STOP: 64-bit window DLL missing.
if not exist bin\WacOSWindow32.dll echo STOP: 32-bit window DLL missing.
for %F in (bin\WacOSShell.exe bin\WacOSSettings.exe bin\WacOSSetup.exe bin\WacOSWindow.dll bin\WacOSWindow32.dll) do @echo %~zF bytes  %F
```

`build.cmd` invokes `tools\versao.ps1`, but suppresses that script's console output and does not fail the application build if version metadata generation fails. The script uses local Git metadata only and writes three lines to `bin\versao.txt`: a unique `local-<12-character-commit>-<timestamp>` identifier, the full local commit, and the build timestamp. This is a local build identity, not a published `build-N` release number. A successful build alone therefore does not prove that `versao.txt` exists or is current.

```bat
if not exist bin\versao.txt echo STOP: versao.txt was not generated; do not package.
type bin\versao.txt
powershell -NoProfile -Command "$v=Get-Content -LiteralPath 'bin\versao.txt'; if ($v.Count -ne 3) { Write-Error 'Expected exactly three version lines'; exit 1 }; $h=(git rev-parse HEAD).Trim(); if ($v[1].Trim() -ne $h) { Write-Error 'Version commit does not match local HEAD'; exit 1 }; if ($v[0].Trim() -notmatch '^local-[0-9a-f]{12}-\d{14}$') { Write-Error 'Expected a local build identifier, not a published release label'; exit 1 }; $v"
echo %ERRORLEVEL%
```

Require exactly three lines and an exit code of `0`. Line 2 must match local `git rev-parse HEAD`; line 1 must match the local-build format and must not be presented as a published release version. If the file is missing, run the local metadata script directly and check its actual exit code:

```bat
powershell -NoProfile -ExecutionPolicy Bypass -File tools\versao.ps1
echo %ERRORLEVEL%
if not exist bin\versao.txt echo STOP: local version metadata was not generated; do not package.
```

If the script fails, reports that the local checkout has no valid Git `HEAD`, or leaves the file missing, stop and fix the local source workspace. Do not hand-write a guessed release number or commit line. Rerun the three-line validation after the script. This build workflow does not contact or require any remote repository.

This changes build-time metadata only. The optional in-app update checker is separate and still targets its existing online release source; it is not needed to build, package, extract, or install this local candidate. Do not treat that online update check as verification that the candidate is current.

Record SHA-256 hashes and sizes from the isolated build. Keep these results to compare with the extracted ZIP:

```bat
for %F in (bin\WacOSSetup.exe bin\WacOSShell.exe bin\WacOSSettings.exe bin\versao.txt) do @echo %~zF bytes  %F
certutil -hashfile bin\WacOSSetup.exe SHA256
certutil -hashfile bin\WacOSShell.exe SHA256
certutil -hashfile bin\WacOSSettings.exe SHA256
certutil -hashfile bin\versao.txt SHA256
certutil -hashfile build.cmd SHA256
certutil -hashfile tools\versao.ps1 SHA256
```

## 3. Package and compare the actual payload

Only run the official packager from this disposable clone, after all required build outputs and version checks pass. The packager copies the optional update helper into the ZIP but does not execute it or query a remote release source. Use the unique ZIP path set above:

```bat
powershell -NoProfile -ExecutionPolicy Bypass -File tools\empacotar.ps1 -SemSistema -SemAjustes -Zip "%ZIP%"
echo %ERRORLEVEL%
```

`-SemSistema -SemAjustes` omits system-modifying components and this PC's personal settings. The script also gathers assets from the build environment and checks package files for Windows account-name strings. **If it reports `package cancelled` or any nonzero exit code, stop. Copy/save the exact reported file list, do not disable or work around the scan, and do not install or distribute a ZIP.** The previous attempt on this machine was rejected on `ADMIN` matches, including ordinary text/font data; a clean build directory can avoid profile-path leakage but does not cure scan false positives. Treat any new scan failure as a hard blocker.

If the packager exits successfully, confirm the ZIP exists and extract it to a new verification folder:

```bat
if not exist "%ZIP%" echo STOP: packager did not create the ZIP.
mkdir "%VERIFY%"
powershell -NoProfile -Command "Expand-Archive -LiteralPath '%ZIP%' -DestinationPath '%VERIFY%'"
echo %ERRORLEVEL%
```

Confirm the required layout. The packager can print `missing:` warnings and still create an archive, so a ZIP's existence alone is not sufficient:

```bat
if not exist "%VERIFY%\WacOSSetup.exe" echo STOP: root-level WacOSSetup.exe missing.
if not exist "%VERIFY%\bin\WacOSShell.exe" echo STOP: packaged shell missing.
if not exist "%VERIFY%\bin\WacOSSettings.exe" echo STOP: packaged Settings missing.
if not exist "%VERIFY%\bin\versao.txt" echo STOP: packaged version metadata missing.
dir "%VERIFY%"
dir "%VERIFY%\bin"
```

Compare build outputs with the files in the extracted ZIP. This PowerShell command exits nonzero on any mismatch:

```bat
powershell -NoProfile -Command "$pairs=@(@{src='bin\WacOSSetup.exe';dst='%VERIFY%\WacOSSetup.exe'},@{src='bin\WacOSShell.exe';dst='%VERIFY%\bin\WacOSShell.exe'},@{src='bin\WacOSSettings.exe';dst='%VERIFY%\bin\WacOSSettings.exe'},@{src='bin\versao.txt';dst='%VERIFY%\bin\versao.txt'}); foreach($p in $pairs){$a=(Get-FileHash -LiteralPath $p.src -Algorithm SHA256).Hash; $b=(Get-FileHash -LiteralPath $p.dst -Algorithm SHA256).Hash; if($a -ne $b){Write-Error ('HASH MISMATCH: '+$p.dst); exit 1}; Write-Output ('MATCH '+$p.dst+' '+$a)}"
echo %ERRORLEVEL%
```

Proceed only if all four hashes match. This proves that the ZIP contains the exact candidate installer, Shell, Settings, and version metadata. It does not mean the installer EXE contains all application files: users must receive and extract the complete ZIP, then run its root-level `WacOSSetup.exe` beside the `bin\` folder.

## 4. Optional installation verification (disposable system only)

Do not install this candidate over the active WacOS installation. Use a disposable Windows VM or dedicated test machine/account. Copy the verified ZIP there as `C:\WacOSReleaseTest\candidate.zip`; use a new test folder that does not already exist. Extract it to a normal test folder (not the active install and preferably not `%TEMP%`), then launch the extracted package's installer:

```bat
mkdir C:\WacOSReleaseTest\Package
powershell -NoProfile -Command "Expand-Archive -LiteralPath 'C:\WacOSReleaseTest\candidate.zip' -DestinationPath 'C:\WacOSReleaseTest\Package'"
set "PKG=C:\WacOSReleaseTest\Package"
start "" "%PKG%\WacOSSetup.exe"
```

Choose the full WacOS installation. Setup installs per-user to `%LOCALAPPDATA%\Programs\WacOS`. After installation, compare installed files with the verified extracted package:

```bat
set "INST=%LOCALAPPDATA%\Programs\WacOS"
powershell -NoProfile -Command "$pairs=@(@{src='%PKG%\bin\WacOSShell.exe';dst='%INST%\bin\WacOSShell.exe'},@{src='%PKG%\bin\WacOSSettings.exe';dst='%INST%\bin\WacOSSettings.exe'},@{src='%PKG%\bin\versao.txt';dst='%INST%\bin\versao.txt'}); foreach($p in $pairs){$a=(Get-FileHash -LiteralPath $p.src -Algorithm SHA256).Hash; $b=(Get-FileHash -LiteralPath $p.dst -Algorithm SHA256).Hash; if($a -ne $b){Write-Error ('INSTALLED HASH MISMATCH: '+$p.dst); exit 1}; Write-Output ('MATCH '+$p.dst+' '+$a)}"
echo %ERRORLEVEL%
type "%INST%\bin\versao.txt"
```

All three hashes must match. The first line of `versao.txt` is a local build identifier, not a published release number. This verifies installation file identity, not live wallpaper playback, GPU decoding, smoothness, or other runtime behavior; those require separate manual testing in the disposable environment. Do not use the separate online update checker as a substitute for these hash comparisons, and do not publish a release or replace production files unless the official privacy scan passes and the candidate package and installation checks succeed.