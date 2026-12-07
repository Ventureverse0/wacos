# Dock and Menu Bar (Sequoia) — Specification

Program: `bin\Shell.exe` (`src\shell\`). Runs on top of Explorer in this phase: hides the Windows
taskbar while open and restores everything on close (logo menu → "Exit Shell").

Measurements in points (pt = px at 100%). Where there's no official number, measured system values
apply and are configurable in `%APPDATA%\Shell\ajustes.txt`.

## Menu Bar (top)

| | Sequoia | Here |
|---|---|---|
| Height | 24 pt (displays without notch) | 24 pt |
| Background | translucent, tinted by wallpaper | Windows acrylic, dark/light tint per theme |
| Font | SF Pro 13 pt; app name bold | SF Pro Text (if installed) / Inter / Segoe UI, 13 pt |
| Active item highlight | rounded translucent rectangle | same (radius 4 pt) |

Left → right: **logo** (own, not Apple's) · **active app name** (bold) · **app menus**.
Right ← left: **clock** ("Sat Nov 7 10:45") · **Control Center** · **Spotlight** ·
**status icons** (app tray, see `estudo-bandeja.md`).

Logo menu (equivalent to Apple menu):

| Mac | Windows |
|---|---|
| About This Mac | About This Computer → `ms-settings:about` |
| System Settings… | `ms-settings:` |
| App Store… | Microsoft Store |
| Recent Items ▸ | recent items from `shell:Recent` |
| Force Quit… | Task Manager |
| Sleep / Restart… / Shut Down… | sleep / restart / shut down (with confirmation) |
| Lock Screen | `LockWorkStation` |
| Log Out *user*… | logoff (with confirmation) |

Active app menus: if the window has a Win32 menu (`GetMenu`), the program's **real menus** appear
in the bar, in our look, and the chosen item goes to the program (`WM_COMMAND`). Programs without
menus (most modern ones) get the app menu (About, Hide, Hide Others, Show All, Quit)
and the **Window** menu (Minimize, Zoom, Bring All to Front, window list), like on Mac.

## Dock

| | Sequoia | Here |
|---|---|---|
| Icon size | 48 pt (default) | 48 pt |
| Magnification | off by default; up to 128 pt | same (`ampliacao=1` enables) |
| Background | rounded translucent glass, thin light border | acrylic + drawn border |
| Open app indicator | small dot below icon | 4 pt dot |
| Name | label above icon on hover | same |
| Open app | icon bounces until app opens | same (stops when window appears) |

Sections: **Files** (the Finder, always first) · pinned apps · (separator) · open non-pinned
and recent apps · (separator) · **Downloads** · user folders · minimized · **Trash**.

- Click: opens app; if already open, brings all its windows to front (restores minimized).
- Right-click (open app): window list · Options ▸ (Keep in Dock, Open at Login,
  Show in Finder) · Show All Windows · Hide · Quit. Closed app: Options ▸ · Open.
- Drag to reorder; drag out and release removes.
- Downloads: click shows recent items; "Open in Finder".
- User folders: one per line in `%APPDATA%\Shell\dock-pastas.txt` (environment variables work; `#` comments).
  Stay between Downloads and minimized windows, like on Mac. Click opens folder in Finder; right-click →
  "Open in Finder" / "Remove from Dock"; dragging files onto the icon moves them to the folder (with undo). Known
  folders (Desktop, Documents, Downloads, Music, Pictures, and Videos) use the drawing with their own glyph;
  others use the common blue folder.
- Trash: empty/full icon; click opens; right-click → Empty Trash.
- First run: apps pinned to Windows taskbar become Dock's pinned apps.

## Known Exceptions (This Phase)

- Minimized windows return via the app icon (Mac's "Minimize windows into application icon"
  option); still no thumbnails to the right of Dock nor "genie" effect.
- Primary monitor only.
- Trash opens in Explorer until Files gets the Trash view.
- Wi-Fi/sound/battery in Control Center open Windows pages; sliders later.
