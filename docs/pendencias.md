# Pending (noted 2026-11-11)

From the ideas list ("what else can be done"). Done: 1 (green button menu), 2 (Dock Stacks), 3 (App Exposé: Ctrl+Win+↓), 5 (Win+Q/H/W), 6 (Tahoe Apps panel: shake, drag, ×, Bring Back) and, off the list, Hot Corners and right-click/"Show More" in Spotlight and Launchpad.

## Mac Things Still Missing
4. ~~Desktop Stacks~~ done 2026-11-13 (right-click desktop > Use Stacks).
- Done 2026-11-13: Quick Look with Space (desktop, Downloads, Ctrl+Y in Spotlight), Stage Manager, Preview app. To verify on screen: Quick Look, Organizer bar, open/close stack.
- Done 2026-11-13 (afternoon): Reminders, Calendar, TextEdit, folder color/symbol, Organizer in Tahoe, icon style in Launchpad/Spotlight, Ctrl+1..4 in Spotlight, Spotify/VS Code menus, reminder/event notifications. To verify with click: create reminder/event, Customize Folder, Ctrl+1..4.

## Polish
7. **Spotlight**: measure if slow frames while typing are gone (needs typed searches).
8. ~~Open animation on 32-bit apps~~ done 2026-11-13 (needs screen verification).

## Memory Like Mac (2026-11-14)
- Done: memory pressure, App Nap, purgeable memory, Force Quit (Ctrl+Alt+Esc) and App Nap column in Monitor (details in registro-mudancas).
- To verify: cleanup at high pressure and automatic window at critical pressure only happen with memory nearly full (not really tested); Ctrl+Alt+Esc and Apple menu opening Force Quit; App Nap column.

## Maintenance
9. **Installer**: regenerate zip (current is 2026-11-10 16:50).
10. ~~Clean %LOCALAPPDATA%\SequoiaBinariosAntigos~~ done 2026-11-13 with permission (656 deleted, 653 MB; 2 in use remained). Zip regenerated at 22:47.

## Other Open Items
- Icons: .md and types without program with Mac sheet on desktop and in stacks (2026-11-13); in Explorer they still have Windows generic icon; .txt, images, music and videos stay with Store app icon (would only change by swapping default app).
- Icons: undo of second part (tools\icones-sistema-extra.ps1 -Desfazer) not yet tested.
- Languages: verify each app in English on screen.
- Mac-style copy/delete window: done in another session (summary in notas/progresso-copia.md); needs screen verification.
- ~~Downloads in Dock: "Display as Folder / Stack" option~~ already existed (pilhas.cpp).
- 2026-11-13: verified in code that "Edit Controls" gallery, lock screen glass clock, Spotlight modes (Ctrl+1..4), folder color/symbol and icon style in Launchpad/Spotlight already exist; 9to5Mac list below is current only for what remains open.
- 2026-11-13: Settings "Theme" was grayed out with "Reduce transparency" on; now always free.

## Refinement from 9to5Mac Video (macOS 26 Tahoe, Full Walkthrough) — 2026-11-11
Done: icon and widget styles (Default/Dark/Clear/Tinted) in Dock; glass capsule on icon of open panel (Control Center, Spotlight, clock, menus); Spotlight typing freeze (real glass).
Still different from video:
- Control Center: "Edit Controls" with control gallery (add/remove/drag modules).
- Lock screen: huge glass clock (translucent numerals showing wallpaper), small date on top.
- Folder colors (Automatic + colors) and folders with emoji/symbol (Finder and desktop).
- Spotlight in a mode (Clipboard etc.): mode name + "⌘4" shortcut in capsule, highlighted mode circle; filters as chips in field (Files).
- Icon styles also in Launchpad/Apps, Spotlight and widgets (today only Dock).
- ~~Tint windows with wallpaper and larger corners~~ done (new-app sidebar; 16pt corners in Tahoe).
- iPhone Live Activities in menu bar (doesn't apply on Windows).

## Tahoe Rebranding (macOS 26 Guide) — 2026-11-15
Guide: `Documents\macOS26-Theme-Reference\...\LIQUID_GLASS_MACOS26.md` (real macOS 26 measurements). What was applied
is in `registro-mudancas.txt` (2026-11-15 22:20). Verified in code that already matched guide: transparent menu bar
with bold app name, menus opening without animation and fading out in 160ms, icons next to menu items, 16pt corners (title only) and 26pt (with toolbar), traffic light colors, 344px Notification Center column, 5s banner, blue accent `#007AFF`, 13pt text, Reduce Transparency making glass nearly opaque, Dock icon styles (Default/Dark/Clear/Tinted), ⌘-Tab without animation.

Items left out: all implemented in second pass (registro-mudancas.txt, 2026-11-15 22:55).
Conscious differences: none (centered alert, bar vibrancy and light spring done 2026-11-15 23:08).
To verify with mouse (didn't simulate click): expanded Control Center modules, green button menu, glass hover,
press (1.06 scale), Monitor segmented "drop", Reduce Motion, Apps at 7 columns, Finder bar, centered alert, shake pointer,
Spotlight: drag result out (copies) and "Show in Finder" on right-click (2026-11-16).
