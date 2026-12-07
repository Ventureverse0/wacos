# Builds icones\tahoe from MacTahoe theme (github.com/vinceliuice/MacTahoe-icon-theme, GPL-3.0).
# The theme is Linux (SVG, freedesktop names); here each icon becomes a 512 px PNG with the name
# that Shell looks for (same as Sequoia package: "Finder", "Settings", "folder downloads", "trashempty@2x"...).
# Personal use: icons are from theme author (see CREDITOS.txt generated in folder).
#   powershell -File tools\icones-mactahoe.ps1 -Tema <unzipped MacTahoe-icon-theme-main folder>
param(
    [Parameter(Mandatory = $true)][string]$Tema,
    [string]$Pasta = (Join-Path (Split-Path $PSScriptRoot -Parent) "icones\tahoe"),
    [int]$Tamanho = 512,
    # MacTahoe app icon drawing occupies 87% of image; Shell was calibrated with Sequoia package's 80% (Dock, Launchpad, Alt+Tab): 0.92 keeps drawing at same 80%. Folders and Trash stay full.
    [double]$EscalaApps = 0.92
)
$ErrorActionPreference = "Stop"
$svg2png = Join-Path (Split-Path $PSScriptRoot -Parent) "bin\ferramentas\svg2png.exe"
if (-not (Test-Path $svg2png)) { throw "Missing bin\ferramentas\svg2png.exe (cl src\tools\svg2png.cpp)" }
New-Item -ItemType Directory -Force $Pasta | Out-Null

# Shell name -> theme names (first that exists)
$mapa = [ordered]@{
    "Finder"            = "nautilus", "org.gnome.Nautilus", "system-file-manager"
    "Settings"          = "gnome-control-center", "org.gnome.Settings", "preferences-system", "systemsettings"
    "Calculator"        = "gnome-calculator", "org.gnome.Calculator", "accessories-calculator"
    "Terminal"          = "utilities-terminal", "org.gnome.Terminal", "terminal"
    "Activity Monitor"  = "gnome-system-monitor", "utilities-system-monitor", "system-monitor"
    "Notes"             = "org.gnome.Notes", "gnome-notes", "notes", "accessories-notes"
    "Launchpad"         = "appgrid", "launchpad", "view-app-grid"
    "Screenshot"        = "org.gnome.Screenshot", "gnome-screenshot", "accessories-screenshot"
    "Preview"           = "org.gnome.Loupe", "eog", "org.gnome.eog", "image-viewer"
    "Photos"            = "org.gnome.Photos", "gnome-photos", "shotwell"
    "Music"             = "org.gnome.Music", "gnome-music", "rhythmbox"
    "Safari"            = "safari"
    "App Store"         = "org.gnome.Software", "gnome-software", "system-software-install"
    "Mail"              = "org.gnome.Evolution", "evolution", "internet-mail", "thunderbird"
    "Calendar"          = "org.gnome.Calendar", "gnome-calendar", "calendar"
    "Weather"           = "org.gnome.Weather", "gnome-weather"
    "Clock"             = "org.gnome.clocks", "gnome-clocks"
    "Maps"              = "org.gnome.Maps", "gnome-maps"
    "Contacts"          = "org.gnome.Contacts", "gnome-contacts"
    "TextEdit"          = "org.gnome.TextEditor", "gedit", "accessories-text-editor"
    "Google Chrome"     = "google-chrome"
    "Firefox"           = "firefox"
    "Microsoft Edge"    = "microsoft-edge", "msedge"
    "Discord"           = "discord"
    "Spotify"           = "spotify-client", "spotify"
    "Steam"             = "steam"
    "Telegram"          = "telegram", "org.telegram.desktop"
    "Visual Studio Code" = "visual-studio-code", "code", "vscode", "com.visualstudio.code"
    "OBS Studio"        = "com.obsproject.Studio", "obs"
    "VLC"               = "vlc"
    "Claude"            = "claude"
    "folder default"    = "folder", "blue-folder", "folder-blue"
    "folder downloads"  = "folder-download", "blue-folder-download"
    "folder docs"       = "folder-documents", "blue-folder-documents"
    "folder desktop"    = "user-desktop", "blue-user-desktop"
    "folder home"       = "user-home", "blue-user-home"
    "folder music"      = "folder-music", "blue-folder-music"
    "folder pictures"   = "folder-pictures", "folder-images", "blue-folder-images"
    "folder videos"     = "folder-videos", "blue-folder-videos"
    "folder cloud"      = "folder-cloud", "blue-folder-cloud"
    "folder games"      = "folder-games", "blue-folder-games"
    "folder library"    = "folder-library"
    "trashempty@2x"     = "user-trash"
    "trashfull@2x"      = "user-trash-full"
}

$dirs = foreach ($d in "src\apps\scalable", "links\apps\scalable", "src\places\scalable", "links\places\scalable", "src\devices\scalable", "links\devices\scalable") {
    $p = Join-Path $Tema $d; if (Test-Path $p) { $p }
}

# in GitHub zip symbolic links become text files with target path
function Resolver([string]$f, [int]$n = 0) {
    if ($n -gt 6 -or -not (Test-Path $f)) { return $null }
    $len = (Get-Item $f).Length
    if ($len -lt 300) {
        $t = ([IO.File]::ReadAllText($f)).Trim()
        if (-not $t.StartsWith("<")) {
            $prox = Join-Path (Split-Path $f) $t
            if (-not (Test-Path $prox)) {  # target usually in src\..., link in links\...
                foreach ($d in $dirs) { $c = Join-Path $d (Split-Path $t -Leaf); if (Test-Path $c) { $prox = $c; break } }
            }
            return Resolver $prox ($n + 1)
        }
    }
    return (Resolve-Path $f).Path
}

$ok = 0; $faltam = @()
$cred = @("Icons from MacTahoe theme by vinceliuice (https://github.com/vinceliuice/MacTahoe-icon-theme), GPL-3.0.", "Converted from SVG to PNG ($Tamanho px) by tools\icones-mactahoe.ps1. Personal use.", "")
foreach ($alvo in $mapa.Keys) {
    $src = $null
    foreach ($nome in $mapa[$alvo]) {
        foreach ($d in $dirs) { $c = Join-Path $d ($nome + ".svg"); if (Test-Path $c) { $src = Resolver $c; if ($src) { break } } }
        if ($src) { break }
    }
    if (-not $src) { $faltam += $alvo; continue }
    $out = Join-Path $Pasta ($alvo + ".png")
    $k = if ($alvo -like "folder *" -or $alvo -like "trash*") { 1 } else { $EscalaApps }
    & $svg2png $src $out $Tamanho $k
    if ($LASTEXITCODE -eq 0) { $ok++; $cred += "$alvo`t$(Split-Path $src -Leaf)" } else { $faltam += "$alvo (SVG didn't render)" }
}
Set-Content -Encoding UTF8 (Join-Path $Pasta "CREDITOS.txt") $cred
Write-Output "converted: $ok"
if ($faltam) { Write-Output ("missing from theme: " + ($faltam -join ", ")) }