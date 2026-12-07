# Study: How the System Tray (Notification Area) Works

Sources read: ReactOS `base/shell/explorer/syspager.cpp` (GPL, reference only) and
ManagedShell `src/ManagedShell.WindowsTray` (MIT, base of Cairo Desktop). No code was copied;
the prototype (`src/tools/bandeja_teste.cpp`) is ours.

## The Protocol

1. An app calls `Shell_NotifyIcon(NIM_ADD, &nid)`. The `shell32` looks for the window of class
   **`Shell_TrayWnd`** (`FindWindow`, first in Z-order) and sends a **`WM_COPYDATA`**:
   - `dwData = 1` → `SHELLTRAYDATA { DWORD dwSignature (0x34753423); DWORD dwMessage (NIM_*); NOTIFYICONDATA32 nid }`
   - `dwData = 0` → AppBar messages (`SHAppBarMessage`: docked bars, fullscreen...)
   - `dwData = 3` → `Shell_NotifyIconGetRect` (where the icon is on screen)
2. The `NOTIFYICONDATA` that arrives has a **fixed 32-bit layout** (HWND and HICON as DWORD), even coming
   from 64-bit apps. HICON and HWND are global objects: can use the icon in our process
   (we copy with `CopyIcon`, because the app may destroy its own).
3. Messages: `NIM_ADD`, `NIM_MODIFY` (change icon/tip/state), `NIM_DELETE`, `NIM_SETVERSION`
   (3 = legacy, 4 = modern), `NIM_SETFOCUS`. Icon identified by (hWnd, uID) or by `guidItem`.
4. When the tray is born (or reborn), it sends **`TaskbarCreated`** (registered message) by
   broadcast. Every well-behaved app responds by redoing its `NIM_ADD`. That's how we
   "catch" icons from apps that were already open.

## Clicks: What to Send Back to the App

The app chose a callback message (`uCallbackMessage`). We send to the icon's `hWnd`:

| version | wParam | lParam |
|---|---|---|
| ≤ 3 | uID | event (WM_LBUTTONUP...) |
| 4 | x,y of click (MAKEWPARAM) | MAKELPARAM(event, uID) |

Sequence Explorer uses (ManagedShell confirms): left button → `WM_LBUTTONDOWN`,
`WM_LBUTTONUP`, then **`NIN_SELECT`**; right → `WM_RBUTTONDOWN`, `WM_RBUTTONUP`, then
**`WM_CONTEXTMENU`** (Explorer sends these two "version 4" messages to version 3 too).
Before that, **`AllowSetForegroundWindow(app pid)`**: without it the app's menu opens behind or doesn't
close when clicking outside.

## Coexisting with Explorer (Before Becoming the Shell)

ManagedShell creates its own `Shell_TrayWnd` as an **invisible topmost window** and re-asserts it at
the top every 100 ms: so apps' `FindWindow` finds ours first. Everything we don't handle
(AppBar, GetRect, WM_USER+ messages) is **forwarded** to Explorer's `Shell_TrayWnd`.

Our difference: we also forward `NIM_*` to Explorer, so Windows taskbar keeps the icons while we test.
On close, we send `TaskbarCreated` again for apps to re-register only with Explorer. That is: closing
the prototype undoes everything.

## Known Limits

- On Windows 11, **Wi-Fi, sound, and battery are not tray icons**: they're part of Explorer's XAML bar.
  We'll have to make our own (network APIs, audio `IMMDevice`, power `GetSystemPowerStatus`).
- Icons from apps that don't respond to `TaskbarCreated` only appear when the app updates the icon
  or reopens. (ManagedShell also reads the list from inside Explorer with `ReadProcessMemory`;
  leaving for later.)
- Balloons/notifications (`NIF_INFO`) on Windows 10+ become system notifications; we ignore them.
