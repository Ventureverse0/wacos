# WacOS Live Wallpaper Test Instance - Launch & Exit Documentation

## Test Installation Location
`E:\OS\WacOS\test_install\`

## Contents
```
test_install/
├── bin/
│   ├── WacOSShell.exe        (6,046,208 bytes - built 2026-12-02 21:10)
│   ├── WacOSSettings.exe     (3,107,328 bytes - built 2026-12-02 19:30)
│   ├── WacOSFinder.exe       (2,933,248 bytes)
│   ├── WacOSWindow.dll       (465,920 bytes)
│   └── WacOSGancho.dll       (4,608 bytes)
├── icones/                    (complete icon set including bloqueio/tahoe-claro.mp4, tahoe-escuro.mp4)
└── ajustes.txt               (test configuration)
```

## Test Configuration (ajustes.txt)
```ini
papel_animado=1
papel_animado_arquivo=E:\OS\WacOS\icones\bloqueio\tahoe-claro.mp4
papel_animado_pausado=0
papel_animado_loop=1
explorer=fundo
mesa_icones=1
finder_padrao=0
modo=completo
liquid_glass=0
leopard=0
reduzir_transparencia=0
```

## How to Launch Test Instance

### Method 1: Direct Launch (Recommended for Testing)
```cmd
cd E:\OS\WacOS\test_install\bin
WacOSShell.exe
```

### Method 2: With Custom Settings
```cmd
cd E:\OS\WacOS\test_install\bin
# Copy test settings to APPDATA
copy ..\ajustes.txt %APPDATA%\Shell\ajustes.txt
WacOSShell.exe
```

### Method 3: Using Settings App
```cmd
cd E:\OS\WacOS\test_install\bin
WacOSSettings.exe
# Navigate to "Papel de Parede" > "Papel de Parede Animado"
# Select "Escolher..." and pick a video file
# Toggle "Reproduzir" and "Repetir"
```

## How to Exit Test Instance Safely

### Graceful Exit (Preserves Settings)
1. **Via Shell Menu**: Right-click Desktop > "Sair do WacOS" (or Ctrl+Alt+Shift+F12)
2. **Via Task Manager**: End "WacOSShell.exe" process
3. **Via Command**: `taskkill /IM WacOSShell.exe /F` (forces exit)

### What Happens on Exit
- WacOS restores Windows Explorer as desktop (`explorer=fundo` mode: Explorer was running in background)
- Live wallpaper decoder thread stops (`Parar()` called, joins thread, releases Media Foundation)
- Desktop wallpaper returns to static image
- All WacOS UI (menu bar, Dock, widgets) closes
- Settings persist in `%APPDATA%\Shell\ajustes.txt`

### Verification of Clean Exit
```cmd
# Check shell log for clean shutdown
type E:\OS\WacOS\test_install\bin\shell.log
# Look for:
# "mesa: papel de parede animado desligado"
# "mesa: janelas da mesa fechadas"
# "mesa: Explorador aberto de novo"
```

## Safety Notes

### ✅ What This Test Does NOT Do
- Does NOT register WacOS as Windows shell (Winlogon Shell unchanged)
- Does NOT terminate Explorer.exe (runs in background with `explorer=fundo`)
- Does NOT modify Windows startup settings
- Does NOT affect production WacOS installation in `E:\OS\WacOS\bin\`

### ⚠️ What This Test DOES Do
- Reads/writes `%APPDATA%\Shell\ajustes.txt` (shared with production)
- Creates log at `E:\OS\WacOS\test_install\bin\shell.log`
- Starts Watchdog process (`WacOSShell.exe --mesa-vigia <pid>`)

### 🔄 Restoring Production Settings
If test modifies settings you want to revert:
```cmd
# Backup was created at:
%APPDATA%\Shell\ajustes.txt.production_backup

# To restore:
copy %APPDATA%\Shell\ajustes.txt.production_backup %APPDATA%\Shell\ajustes.txt
```

## Test Videos Available
- `E:\OS\WacOS\icones\bloqueio\tahoe-claro.mp4` (1280x720, 30 fps)
- `E:\OS\WacOS\icones\bloqueio\tahoe-escuro.mp4` (1280x720, 30 fps)

## Key Test Behaviors to Verify
1. Video plays behind desktop icons
2. Pause/Resume via `papel_animado_pausado` in ajustes.txt
3. Loop toggle via `papel_animado_loop`
4. Video switch by changing `papel_animado_arquivo`
5. Static wallpaper returns when `papel_animado=0`
6. Full-screen app pauses video
7. Lock screen pauses video
8. Settings persist after restart

## Monitoring
```cmd
# Watch log in real-time
tail -f E:\OS\WacOS\test_install\bin\shell.log

# Check process memory
# In PowerShell: Get-Process WacOSShell | Select Id, WorkingSet, CPU
```
