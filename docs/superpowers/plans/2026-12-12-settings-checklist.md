# 0.3.0 menu, item by item

Where each item and button action of the 0.3.0 menu is in stage 1 of 1.0.0, and the host test that covers it. Items checked only on a Chromatic are marked.

## Settings

| 0.3.0 | 1.0.0 | Test |
|---|---|---|
| Status: BRIGHTNESS | Settings, Brightness & sound | `ui_settings_test` |
| Status: SILENT MODE | Settings, Brightness & sound | `ui_settings_test` |
| Display: FRAME BLEND | Settings, Screen | `ui_settings_test` |
| Display: STREAMING | Settings, Screen, Streaming colour | `ui_settings_test` |
| Display: TRANSITIONS | Settings, Screen | `ui_settings_test` |
| Display: LYNX/SMS SCREEN | Settings, Screen | `ui_settings_test` |
| Display: LOW BATTERY | Settings, Screen, Low battery icon | `ui_settings_test` |
| Display: LCD COLOR CORR. | Was never in the build (`ENABLE_COLOR_CORRECTION` is not set) | none |
| Display: GAME LIST | Settings, Game library | `ui_settings_test` |
| Display: MENU THEME | Settings, Colours & theme | `ui_settings_test` |
| Controls: D-PAD | Settings, Controls, Diagonals | `ui_settings_test` |
| Controls: the six hot key pages | Settings, Controls, Button shortcuts | `ui_settings_test` |
| Palette: built-in and custom palettes | Settings, Colours & theme, Game Boy palette | `ui_settings_test` |
| Color Temp: COLOR TEMP | Settings, Colours & theme, Colour temperature | `ui_settings_test` |
| System: SAVE STATES, slots 1, 2 and A | Quick menu, Save state and Load state | `ui_quick_test` |
| System: SAVE STATES, Shortcuts ON/OFF | Settings, Controls, Save state shortcuts | `ui_settings_test` |
| System: FIRMWARE | Settings, About | `ui_settings_test` |
| System: PLAYER # | Settings, Wi-Fi & USB, Player number | `ui_settings_test` |
| System: CART BACKUP | Settings, Cartridge backup, and the menu while a cartridge plays | `ui_legacy_test`, `ui_home_test` |
| System: USB TRANSFERS | Settings, Wi-Fi & USB | `ui_settings_test` |
| System: WI-FI | Settings, Wi-Fi & USB (the screen itself is the old one) | `ui_legacy_test` |
| System: START-UP | Settings, Game library | `ui_settings_test` |
| System: SERIAL # | Settings, About | `ui_settings_test`; the case without a serial number is not tested |

## Games and buttons

| 0.3.0 | 1.0.0 | Test |
|---|---|---|
| Games tab: systems, folders, letter jumps, Find & Filter, cheats, previews, loading | Games (the old screen in the new menu) | `ui_legacy_test`, `osd_test` |
| Continue card: A starts, Start resumes slot A | Home, and still above the systems in Games | `ui_home_test`, `osd_test` |
| Quick sheet: RESUME, 2X SPEED, SAVE and LOAD STATE, CHEATS, QUIT | Quick menu, the same actions | `ui_quick_test` |
| Quick sheet: ALL GAMES | Right from the quick menu | `ui_menu_test` |
| Quick sheet: FULL MENU | Left or Right from the quick menu | `ui_menu_test` |
| B in the quick sheet goes back to the game | The same, and from every main menu | `ui_menu_test` |
| Save state shortcuts show their result | The same, over the quick menu | `ui_quick_test`, `ui_menu_test` |
| Left and Right change tab | Left and Right change main menu | `ui_test`, `ui_menu_test` |
| Up and Down repeat while held | The same | `ui_test` |
| Battery level and charging, Wi-Fi sign | In the title bar | `ui_test` |
| Menu button opens and closes; transitions; Menu + buttons | Unchanged code | Chromatic only |

Changed on purpose: 2X SPEED now also turns off when you go to another main menu, as FULL MENU did.
