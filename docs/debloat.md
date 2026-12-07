# Debloat — 2026-11-07

Undo all: `powershell -ExecutionPolicy Bypass -File docs\debloat-desfazer.ps1` (requires UAC for admin portion).
Apply: `docs\debloat-aplicar.ps1` (user) + `-Admin` (UAC). Log: `docs\debloat-log.txt`.

## Kept on Purpose
Shell.exe/MacJanela, Explorer, StartAllBack, Windhawk, HackBGRT, WpnService/WpnUserService (Notification Center),
CDPSvc (Control Center reads `CDP\NearShareChannelUserAuthzPolicy`), **WSearch** (Finder `src/finder/search.cpp` and Spotlight
fallback use `Search.CollatorDSO`), Clock/Calendar (widgets open `ms-clock:` and `outlookcal:`), audio and music
licenses (Waves, CodeMeter, PACE, Antares, Sonarworks), Vanguard, NVIDIA, Xbox/Gaming Services, Defender, Malwarebytes, Okta, WSL,
SysMain, Spooler, Everything, reWASD, Armoury Crate, Discord/Proton/Chrome/Edge at boot (user preferred to keep).

## Changes (original value → new)

### Services (HKLM\SYSTEM\CurrentControlSet\Services\<name>\Start), admin
| Service | Original | New |
|---|---|---|
| DiagTrack | Automatic (2) | Manual (3) |
| InventorySvc | Delayed Automatic (2, Delayed=1) | Manual |
| PcaSvc | Delayed Automatic | Manual |
| TrkWks | Automatic | Manual |
| MapsBroker | Delayed Automatic | Manual |
| WSAIFabricSvc | Automatic | Manual |
| asus (ASUS Update) | Delayed Automatic | Manual |
| AsusUpdateCheck | Automatic | Manual |
| edgeupdate | Delayed Automatic | Manual |
| GoogleUpdaterService157.0.8089.0 | Automatic | Manual |
| GoogleUpdaterInternalService157.0.8089.0 | Automatic | Manual |

### Scheduled Tasks (all were Ready → Disabled), admin
`\MiniToolPartitionWizard`, `\MobaUpdater`, `\Launch Adobe CCXProcess`, `\Ubisoft\Ubisoft Connect Background Update`

### HKCU Registry
| Key \ value | Original | New |
|---|---|---|
| `...\BackgroundAccessApplications\<PFN>` Disabled, DisabledByUser — for WebExperience, StartExperiencesApp, WidgetsPlatformRuntime, YourPhone, CrossDevice, XboxGamingOverlay, GamingApp | didn't exist | 1, 1 |
| `...\Explorer\Advanced\TaskbarDa` | didn't exist | **not applied** (blocked by Windows UCPD; nothing changed) |
| `...\CurrentVersion\Mobility\CrossDeviceEnabled` | 1 | 0 |
| `...\CrossDeviceResume\Configuration\IsResumeAllowed` | 1 | 0 |
| `...\CurrentVersion\GameDVR\AppCaptureEnabled` | didn't exist | 0 |
| `HKCU\System\GameConfigStore\GameDVR_Enabled` | didn't exist | 0 |
| `HKCU\Software\Microsoft\GameBar\UseNexusForGameBarEnabled` | didn't exist | 0 |

### UWP Apps Removed (current user only; return via Store)
MicrosoftSolitaireCollection, BingNews, GetHelp, ZuneVideo, People, PowerAutomateDesktop, Windows.DevHome, BingSearch.
People and Dev Home were discontinued by Microsoft and may no longer be in the Store.

### Result
Restore point "Before debloat (shell-proprio)" created. RAM in use: 22,247 MB and 496 processes before → 21,649 MB and 491 processes
right after (no reboot; Manual services only stop starting on next boot).

### Unchanged
SoundID Reference at boot: entry in `StartupApproved\Run` is orphaned (no Run value or process), nothing to do.
