# Home Screen UI, Stage 1: Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A test build with the new font, four-menu navigation, Home, see-through quick menu, save states and Settings. Games, Wi-Fi and cartridge backup keep their old look inside it.

**Architecture:** A new component `mcu/components/ui` holds the fonts, painter and navigator. Each screen has one `Paint` function. It runs every tick without drawing to hash its output; only a changed hash invalidates the single full-screen LVGL object, whose draw event runs `Paint` again for real. Screens live in `mcu/components/osd/screens`. Existing setting files keep their storage and are driven through their getters and `OnButton`.

**Tech Stack:** C11, ESP-IDF v5.3, LVGL 8, CMake host tests, Python 3 for font generation.

**Spec:** `docs/superpowers/specs/2026-12-12-home-screen-ui-design.md`

## Global Constraints

- Screen 160x144, RGB565. See-through colour is `0xF81F` (`lv_color_hex(0xFF00FF)`); nothing else may paint it.
- LVGL pool is 32 KB. At most one screen has objects. App partition is 1,703,936 bytes.
- Title bar 13 px. Rows 14 px. Hint bar y 132 to 143.
- A = open or next value. B = back, or back to the game on a main menu. Left / Right = other main menu, or previous / next value on a settings page.
- All seven themes, through `MenuTheme_*` only. Classic accents per tab of origin.
- No FPGA change, no new or changed NVS keys, no SD format change.
- British spelling on screen. No em dashes. No ROMs or links to them.
- Commit with `git -c user.name=callmemitch27 -c user.email=callmemitch27@users.noreply.github.com commit`, message ending `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`.
- Never flash or connect to the Chromatic without the owner's OK each time.
- Expected failures on this Mac: the three host tests that need Pillow.

## Review Focus

1. The menu closes or the game changes while a screen one level down is open: next opening starts at the first main menu, nothing is drawn while hidden. (Task 3)
2. Titles with 60 characters, or bytes the font lacks: scroll or cut inside their box, never over the value or battery. (Task 2)
3. Save or load still running when Left, B or A is pressed: input is ignored until it finishes, as in 0.3.0. (Task 7)
4. Palette list left by closing the menu instead of A or B: the saved palette comes back. (Task 5)
5. No last game, no SD card, or a cover that never arrives: Home still opens at once, Games selected or a plain tile shown. (Task 6)

---

### Task 1: Fonts

**Files:**
- Create: `mcu/tools/generate_ui_font.py`, `mcu/components/ui/ui_font.c`, `mcu/components/ui/ui_font_bold.c`, `mcu/components/ui/ui_font.h`, `mcu/components/ui/CMakeLists.txt`
- Test: `mcu/tests/host/ui_test.c` (new, added to `mcu/tests/host/CMakeLists.txt` as `ui_screens`)

**Interfaces:**
- Produces: `extern const lv_font_t halcyon_ui, halcyon_ui_bold;` line height 9, cap height 7, `.fallback = &fingfai`.

- [ ] Write `TestFonts()`: every code 0x20 to 0x7E plus U+2026 and U+00D7 has a glyph in both fonts; every advance is 1 to 9; no glyph reaches outside line height 9; `lv_txt_get_width("Game Boy Color")` is at most 80.
- [ ] Run it and see it fail to link (`halcyon_ui` undefined).
- [ ] Write the generator from the approved mockup glyphs (`G`, `own()`, `bold()`), drawing the missing ones: `" # $ % * ; < = ? @ [ \ ] ^ _ \` { | } ~`. Output in the same `lv_font_fmt_txt` format as `progress_font.c`.
- [ ] Run the test, see it pass. Render a sheet of both fonts and look at it.
- [ ] Commit.

### Task 2: Painter

**Files:**
- Create: `mcu/components/ui/ui_paint.c`, `mcu/components/ui/ui_paint.h`
- Test: `mcu/tests/host/ui_test.c`

**Interfaces:**
- Produces:

```c
typedef struct { lv_draw_ctx_t *Ctx; uint32_t Hash; lv_color_t Accent, Selected, Panel, Text, Muted; uint32_t NowMs; bool Glass; } UiPaint_t;  /* Ctx NULL: hash only */
typedef struct { const char *Name, *Value; bool Disabled, Arrow, Star; } UiRow_t;
typedef struct { const char *Button, *Text; } UiHint_t;
void UiPaint_Begin(UiPaint_t *P, lv_draw_ctx_t *Ctx, uint32_t StockAccent, bool Glass, uint32_t NowMs);
void UiPaint_Rect(UiPaint_t *P, int X, int Y, int W, int H, lv_color_t C);
void UiPaint_Text(UiPaint_t *P, int X, int Y, int W, const char *T, bool Bold, lv_color_t C);       /* cut with an ellipsis */
void UiPaint_Scroll(UiPaint_t *P, int X, int Y, int W, const char *T, bool Bold, lv_color_t C, uint32_t SinceMs);
void UiPaint_Title(UiPaint_t *P, const char *T, bool MainMenu);
void UiPaint_Hints(UiPaint_t *P, const UiHint_t *H, unsigned N);
void UiPaint_List(UiPaint_t *P, int Y, int RowH, unsigned Shown, unsigned Count, unsigned Selected, uint32_t SinceMs, void (*Row)(unsigned Index, UiRow_t *Out));
void UiPaint_Note(UiPaint_t *P, int Y, const char *T);            /* up to two lines */
void UiPaint_Image(UiPaint_t *P, int X, int Y, const lv_img_dsc_t *Image, uint32_t Version);
int  UiPaint_Width(const char *T, bool Bold);
```

- [ ] Write tests that paint into the 160x144 host buffer: a 60-character name with value "Stretch" leaves at least 4 px between them; the selected row is bold when it fits and regular when it does not; a disabled row is muted; a list of 12 with 8 shown keeps the selected row visible; with `Glass`, the space between rows is exactly `0xF81F` and title and hint bars are solid; painting the same content twice gives equal hashes, and a changed value, theme or row gives a different one.
- [ ] See them fail, implement, see them pass, commit.

### Task 3: Navigator

**Files:**
- Create: `mcu/components/ui/ui_nav.c`, `mcu/components/ui/ui_nav.h`
- Modify: `mcu/components/battery/battery.c`, `battery.h` (compact battery in the title bar: `Battery_SetTitleBar(bool On, lv_color_t Ink)`; level colours stay when low)
- Test: `mcu/tests/host/ui_test.c`

**Interfaces:**
- Produces:

```c
typedef struct UiScreen {
    const char *Name;
    uint32_t StockAccent;
    void (*Open)(void);                                  /* optional */
    void (*Paint)(UiPaint_t *P);                         /* NULL for a screen that draws its own objects */
    void (*Draw)(lv_obj_t *Screen);                      /* those screens, every tick */
    bool (*Button)(Button_t B);                          /* pressed; true = used */
    void (*Close)(void);                                 /* optional; frees objects */
    bool (*Glass)(void);                                 /* optional */
} UiScreen_t;
enum { kUiMain_First, kUiMain_Games, kUiMain_Favourites, kUiMain_Settings, kNumUiMain };
OSD_Result_t UiNav_Initialize(OSD_Widget_t *Widget);
void UiNav_SetMain(unsigned Slot, const UiScreen_t *(*Pick)(void));  /* Pick NULL: slot skipped */
void UiNav_Push(const UiScreen_t *S);
void UiNav_Back(void);
void UiNav_GoMain(unsigned Slot);
const UiScreen_t *UiNav_Current(void);
bool UiNav_AtMain(void);
void UiNav_RegisterResume(bool (*GameRunning)(void), void (*CloseMenu)(void));
```

Rules: the stack holds 4. Unused Left / Right on a main menu switches menu; unused B goes back, or closes the menu when a game runs, or goes to the first menu. Each opening starts at slot 0. Up / Down repeat after 350 ms, then every 90 ms, from `Button_GetHeldBits`.

- [ ] Write tests with three stub screens: ring order and wrap both ways; a NULL slot skipped; Left / Right not stolen when a screen uses them; B rules in all three cases; `Close` called exactly once per leave; hidden then shown returns to slot 0 with the old screen closed; a theme change repaints; nothing is painted while hidden; object count does not grow over 100 switches.
- [ ] See them fail, implement, see them pass, commit.

### Task 4: Settings table and pages

**Files:**
- Create: `mcu/components/osd/screens/settings_ui.c`, `settings_ui.h`, `settings_table.c`, `settings_table.h`
- Test: `mcu/tests/host/ui_settings_test.c` (new, `ui_settings`), linked with the real setting files and a fake `Settings_Update`

**Interfaces:**
- Produces:

```c
typedef struct { const char *Name, *Help; const char *(*Value)(void); void (*Step)(int Direction); const char *(*Blocked)(void); const UiScreen_t *(*Open)(void); } SettingItem_t;
typedef struct { const char *Name; uint32_t StockAccent; const SettingItem_t *Items; unsigned Count; const char *(*Value)(void); const UiScreen_t *(*Direct)(void); } SettingPage_t;
extern const SettingPage_t SettingPages[]; extern const unsigned SettingPageCount;
extern const UiScreen_t SettingsUI_Main;
```

Pages, rows and values exactly as the spec's Settings table. `Step` calls the module's `OnButton` with `kButton_A` (next) or `kButton_B` (previous), so saving is unchanged. Values: Frame blend Off/On; Streaming colour Raw/Corrected; Transitions Classic/Smooth; Lynx/SMS screen Original/Stretch; Low battery icon Always/Blink/Hide; Silent mode Off/On; Diagonals Allow/Ignore; Save state shortcuts Off/On; Game list Covers/List only; Start-up Last game/Home; USB transfers Off/On; Player number 1 to 8.

- [ ] Write a test that steps every item forward once round and back once round and checks: the same setting key and value are saved as the 0.3.0 `OnButton` saves, and the shown value matches the getter. Add one check that every 0.3.0 setting key except `ColorCorrectLCD` is reachable from some page or sub-screen.
- [ ] Write tests for blocked rows: USB transfers with Wi-Fi on, and when `PCBackupMode`'s unavailable text is set, shows the reason and does not change.
- [ ] See them fail, implement, see them pass, commit.

### Task 5: Brightness, palette, colour temperature, shortcuts, About

**Files:**
- Create: `mcu/components/osd/screens/palette_ui.c`, `info_ui.c` with headers
- Modify: `style.c/.h` (`const char *Style_Name(unsigned)`, `void Style_Save(void)`, names moved from `osd_default.c`), `gbc_color_temp.h` (name getter), `fw.c/.h` (version string getters), `serial_num.c/.h` (string getter), `brightness.c/.h` (`bool Brightness_IsOverridden(void)`)
- Test: `mcu/tests/host/ui_settings_test.c`

- [ ] Tests: palette Up / Down applies without saving; A saves and goes back; B, and closing the menu, restores the saved one; custom palettes are listed after the 15 built-in ones; palette blocked in colour games and colour temperature blocked in Game Boy games, following `Style_IsGBCMode`; Colours & theme and the palette list are glass only while a game runs; brightness shows "Power save mode is on" and ignores steps under the low-power override; About hides Serial number when absent.
- [ ] See them fail, implement, see them pass, commit.

### Task 6: Home and the cartridge case

**Files:**
- Create: `mcu/components/osd/screens/home_ui.c`, `home_ui.h`
- Modify: `rom_browser_ui.h` (`bool (*LastGameArt)(char *Path, size_t Size, RomPlatform_t *Platform)` in the data source; `void (*CopyArtHalf)`-style getter in the async table: `bool (*CopyArtHalf)(uint32_t Token, uint16_t Pixels[64 * 46], bool *Valid)`), `mcu/main/rom_browser.c`, `rom_browser_worker.c`, `boot_resume.c/.h` (`bool BootResume_CartridgePlaying(void)`: true when the start-up check found a normal cartridge and no game has been started since)
- Test: `mcu/tests/host/ui_home_test.c` (new, `ui_home`), `browser_worker_test.c`, `boot_resume_test.c`

- [ ] Tests: card selected with a last game, Games selected without one; A continues, Start resumes slot A only when offered; the cover request is sent once per title and a late or failed cover leaves the tile; half-size pixels are the average of each 2x2 block and never `0xF81F`; with a cartridge playing the first menu is CARTRIDGE with Resume, Last game, Cartridge backup and Resume selected; after an SD game starts it is the normal quick menu.
- [ ] See them fail, implement, see them pass, commit. Counts and the Favourites row arrive in stage 2.

### Task 7: Quick menu and save states

**Files:**
- Rewrite: `quick_sheet_ui.c/.h` as `mcu/components/osd/screens/quick_menu_ui.c/.h`, `native_state_ui.c` drawing as `states_ui.c`; keep the `NativeStateUI_Register / RequestOpen / ReadView / Request` functions and their callers in `native_state_control.c` unchanged
- Test: `mcu/tests/host/ui_home_test.c`

- [ ] Tests: rows and order as in the spec; A, A on Save state saves to the slot used last; Load starts on slot A when it holds a state; Save never offers slot A; input ignored while waiting, saving or loading; unavailable rows explain why; Quit asks once, and any move cancels it; 2x speed stays on through Resume and turns off when leaving to another main menu; a shortcut opens the result screen directly, and its closing message shows; both screens are glass.
- [ ] See them fail, implement, see them pass, commit.

### Task 8: Old screens inside the new navigation

**Files:**
- Create: `mcu/components/osd/screens/legacy_ui.c`, `legacy_ui.h`
- Modify: `osd_default.c` (registers the new screens, no tabs), `menu_mgr.c/.h` (exports `lv_obj_t *MenuMgr_LegacyFrame(lv_obj_t *Screen, lv_color_t Accent)`), component CMake files
- Test: `mcu/tests/host/ui_nav_legacy_test.c` (new, `ui_legacy`)

**Interfaces:**
- Produces: `extern const UiScreen_t LegacyUI_Games, LegacyUI_Wifi, LegacyUI_CartBackup;`

`menu_mgr.c` stays only for this frame and for `osd_test`; stages 2 and 3 remove both.

- [ ] Tests: the games browser opens, enters a folder, jumps letters with Left / Right there, and switches main menu with Left / Right at its top; Wi-Fi keeps its buttons while open and B leaves it; backup cannot be left with B while it runs; leaving each frees its objects.
- [ ] See them fail, implement, see them pass, commit. `osd_test` still passes.

### Task 9: Pictures, test build, checklist

**Files:**
- Modify: `CHANGES.md` (also fix the stale 0.3.0 line "Not yet installed through the installer"), version `halcyon-1.0.0-test.1`
- Create: `docs/superpowers/plans/2026-12-12-settings-checklist.md`

- [ ] Render every stage 1 screen in all seven themes to pictures and look at each one.
- [ ] List every 0.3.0 tab item and button action with its new place, and tick each against a test or picture.
- [ ] Log free heap and LVGL pool when Home, the quick menu and a game folder open.
- [ ] Build with `bash mcu/tools/build_wifi.sh`: only the three Pillow tests fail; image smaller than 1,703,936 bytes.
- [ ] Ask the owner before installing. On the Chromatic: see-through text over bright, dark and fast games; cover speed; memory against 0.3.0; palette, brightness and theme survive a power cycle.
