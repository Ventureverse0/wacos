# Writes local build identity to bin\versao.txt: line 1 local-<short commit>-<timestamp>,
# line 2 the full local Git commit, line 3 the build timestamp. No remote release lookup is required.
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$f = Join-Path $root 'bin\versao.txt'
$sha = (& git -C $root rev-parse HEAD 2>$null)
if ($LASTEXITCODE -ne 0 -or $sha -notmatch '^[0-9a-fA-F]{40}$') {
    throw 'Cannot write build metadata: this source directory has no valid local Git HEAD.'
}
$sha = $sha.Trim().ToLowerInvariant()
$builtAt = Get-Date
$tag = 'local-{0}-{1}' -f $sha.Substring(0, 12), $builtAt.ToString('yyyyMMddHHmmss')
New-Item -ItemType Directory -Force (Split-Path -Parent $f) | Out-Null
Set-Content -LiteralPath $f -Encoding utf8 -Value @($tag, $sha, $builtAt.ToString('yyyy-MM-dd HH:mm:ss'))
