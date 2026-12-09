---
sessionId: session-261209-105508-1622
---

# Requirements

### Goal
Give the user a safe, copy-and-paste Windows `cmd.exe` walkthrough to build and verify a release package whose setup installer installs the current WacOS application files.

### Scope and safety
- Explain that `WacOSSetup.exe` is not a self-contained app bundle: when extracted beside `bin\WacOSShell.exe`, it treats that directory as the package source and copies its `bin`, `tools`, and related assets during installation.
- Show how to verify the source revision, build output, three-line `bin\versao.txt`, and exact SHA-256 identity of the installer and application files included in the ZIP.
- Use a new isolated build/packaging workspace; leave the active checkout, installed WacOS, and production distribution untouched. Do not stage, commit, push, or replace production files.
- Treat a failed packaging privacy scan as a hard stop. Do not disable or bypass it, and do not describe the package as ready if the ZIP was not created.

# Technical Design

### Confirmed workflow and important distinction
- `build.cmd` compiles the complete shell and apps, creates `bin\WacOSSetup.exe`, and invokes `tools\versao.ps1`. Version metadata is generated entirely from local Git state: line 1 is a unique `local-<12-character-commit>-<timestamp>` identifier, line 2 is the full local `HEAD`, and line 3 is the build timestamp. It is not a published `build-N` release number.
- `tools\empacotar.ps1` places the installer at the ZIP root and application executables under `bin\`; it creates the archive only after its account-string scan passes. The script deletes its `dist\WacOS` staging folder and any ZIP at the requested destination, so use a disposable source clone and a new unique ZIP path.
- `src\setup\main.cpp` confirms that setup detects a package when `bin\WacOSShell.exe` is beside it, sets that directory as its source, copies the package payload, and reads `bin\versao.txt`. `instalador\README.txt` likewise instructs users to extract the ZIP and run the packaged `WacOSSetup.exe`.

### Walkthrough constraints
- Use CMD commands, calling the repository's existing PowerShell scripts where necessary. Check command exit codes and file existence after each build step.
- Verify the local source commit before building; do not query or depend on any remote repository, and do not assume a successful build creates a Git commit.
- Build and package in a fresh clone/workspace because the packager has destructive behavior inside its own `dist\WacOS` staging path.
- If the account-name scan rejects the package, report the exact blocker and stop. Do not alter the scan, mask matched strings, or distribute a ZIP produced by an alternate bypass.
- Installation testing must use a disposable Windows VM or test machine, not the user's active installation. Runtime playback and package-byte verification are separate checks.

# Validation

### Checkpoints in the walkthrough
- Confirm the isolated worktree is at the intended commit and contains the GPU wallpaper source files.
- Confirm `build.cmd` and `build.cmd janelas` succeed; inspect `bin\versao.txt` and ensure its commit line equals the built `HEAD`.
- Record SHA-256 hashes of `WacOSSetup.exe`, `bin\WacOSShell.exe`, and `bin\versao.txt`; after extraction, compare the package copies with the build outputs.
- Confirm ZIP layout has `WacOSSetup.exe` at its root plus current application payload and version metadata under `bin\`.
- If the official package check fails, stop before installation or publication. Distinguish source/build verification from installation and live-wallpaper runtime verification.

# Delivery Steps

### ✓ Step 1: Create an isolated CMD build workspace and verify the source revision
The guide starts from a clean disposable clone of the exact source revision available in the user's local checkout; no remote repository is required.
- Provide CMD commands to record the local branch, `HEAD`, and working-tree status, then create a clone from the local Git object database.
- Preserve the active checkout and its uncommitted changes; verify the expected live wallpaper backend sources are present in the isolated clone.
- Show how to confirm the isolated workspace is on the intended local source commit before building.

### ✓ Step 2: Build the application and confirm its version identity
The isolated build contains the current application, Settings, setup executable, and matching version metadata.
- Run `build.cmd` and `build.cmd janelas` from CMD, checking each exit code.
- Generate `bin\versao.txt` using only local Git metadata and a local-build identifier; compare its commit line with `git rev-parse HEAD` without network access.
- Record sizes and SHA-256 hashes for the setup, Shell, Settings, and version file without touching production binaries.

### ✓ Step 3: Package and prove setup matches the application payload
The candidate ZIP is accepted only when the official packager succeeds and extracted payload hashes match the isolated build.
- Run the existing packager in the local disposable clone with a unique ZIP destination; do not query or publish to a remote source.
- Extract the candidate ZIP to a temporary verification folder; check root-level `WacOSSetup.exe`, `bin\WacOSShell.exe`, and `bin\versao.txt`, then compare hashes against the build outputs.
- Explain that setup is a launcher/installer for its neighboring package tree, not the sole distributable file. If the privacy scan cancels packaging, stop and preserve the flagged-file report.

### ✓ Step 4: Install only the verified candidate on a disposable test system
The user can establish installation correctness without replacing the active machine's WacOS installation.
- Give the documented extraction-and-run sequence for the candidate package, restricted to a disposable VM or test machine.
- Check the installed executable hashes and local version metadata against the candidate package; distinguish this from online updates and live playback/GPU verification.
- State that no release or production replacement is safe until the official scan passes and the candidate installation is verified.