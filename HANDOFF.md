# Handoff: Toucan 2 Central Display Showcase (`feat/keylog-showcase`)

## 1. Platform & Display Specs
- **ZMK / LVGL Version:** ZMK `v0.3` (Zephyr `v3.5.0+zmk-fixes`) -> **LVGL v8** (`lv_img_dsc_t`, `LV_IMG_CF_INDEXED_1BIT`, custom 1-bit `lv_font_t` callbacks).
- **Display Hardware:** `144x168` Sharp Memory-in-Pixel (MIP) LCD on central (`toucan_left`, `boards/shields/nice_view_gem/`).
- **Workqueue & Performance:** Dedicated low-priority display workqueue (`CONFIG_ZMK_DISPLAY_WORK_QUEUE_DEDICATED=y`, priority `10`, stack `2048`) in `boards/shields/toucan/toucan_left.conf`, Mouse layer `4` auto-pause, `140ms` (`~7 FPS`) minimum frame interval cap on animated profiles, and single shared static 1-bit `lv_canvas` buffer (`LV_CANVAS_BUF_SIZE_INDEXED_1BIT(144, 168)` = `3,032 B` RAM).
- **Runtime Theme Toggle (`&toggle_theme` on Adjust + `K`):**
  - Controlled by `static bool theme_dark = false;` in `boards/shields/nice_view_gem/widgets/screen.c` (resets to Light Mode on boot; no NVS/settings persistence).
  - Applies immediately to typing/keylog profiles, `brawl`, and `portrait` with a 1-second corner toast (`LIGHT` / `DARK`). `status`, GIF profiles, and `dancing_baby` keep their fixed polarity.
- **Zero Idle Power Drain:** Strictly event-driven redraws on key-down, profile switch, battery/BLE/endpoint updates (for `status`/`portrait`), or theme toggle only.
- **Keymap Untouched:** `config/toucan.keymap` has zero modifications from the Library + Menu refactor (`Adjust + J` = `&next_anim`, `Adjust + K` = `&toggle_theme`).

## 2. Folder Map ("Library + Menu" System)
```text
toucan2/
├── screens.json                                # Root menu: active_cycle order + full 15-screen catalog
├── SCREENS_GUIDE.md                            # 3-step quick reference guide
├── library/
│   ├── gifs/
│   │   ├── 20260423_123154.gif                 # Source GIF for "baby_gif" (3 frames, invert: true)
│   │   ├── config.json                         # Per-GIF crop/contrast/brightness/invert overrides
│   │   └── dancing_baby.mp4                    # Local untracked source video for "dancing_baby"
│   ├── portraits/
│   │   ├── homestar_strongbad_ref.png          # Source PNG for "brawl"
│   │   └── portrait_status.png                 # Source PNG for "portrait"
│   └── previews/                               # 4x visual previews (gitignored except portrait_status_preview.png)
├── scripts/
│   ├── sync_screens.py                         # Reads screens.json -> emits manifest & active GIF arrays
│   ├── build_animations.py                     # Multi-GIF 1-bit Atkinson generator (library/gifs/ -> custom_animations.{h,c})
│   ├── build_brawl_sprites.py                  # Homestar vs Strong Bad builder (library/portraits/ -> brawl_frames.{h,c})
│   ├── build_dancing_baby.py                   # PackBits RLE builder (library/gifs/dancing_baby.mp4 -> dancing_baby_frames.{h,c})
│   ├── build_portrait_status.py                # Portrait status builder (library/portraits/ -> portrait_status.{h,c})
│   └── build_keylog_fonts.py                   # keylog_font_6x8 / keylog_font_6x12 generator
└── boards/shields/nice_view_gem/
    ├── CMakeLists.txt                          # Reads screen_manifest_gen.h to exclude disabled .c files (0 B Flash)
    ├── assets/                                 # Generated C bitmaps & fonts (committed for standard ZMK CI)
    └── widgets/
        ├── screen_manifest_gen.h               # Auto-generated SCREEN_ENABLE_<ID> flags & ordered table macros
        ├── screen.{h,c}                        # Profile registry driven by SCREEN_PROFILES_TABLE
        ├── keylog.{h,c}                        # Guarded ring buffer, label walls, toast, timers
        └── keylog_canvas.{h,c}                 # Guarded shared 1-bit canvas visualizers & portrait renderer
```

## 3. Using `screens.json`
1. Edit `"active_cycle"` in [screens.json](screens.json) to pick and reorder active screens (all 15 catalog IDs are enabled by default in the original cycle order).
2. Run `python scripts/sync_screens.py` (Windows) or `python3 scripts/sync_screens.py` (macOS/Linux).
   - Validates every ID in `"active_cycle"` against `"catalog"`.
   - Rebuilds `assets/custom_animations.{h,c}` **only** for enabled GIFs (emits a 0-byte Flash stub when 0 GIFs are active).
   - Regenerates `widgets/screen_manifest_gen.h` with `#define SCREEN_ENABLE_<ID> 1`, derived `SCREEN_HAS_*` capability flags, and ordered `SCREEN_PROFILES_TABLE` / `SCREEN_KEYLOG_STYLE_*` macros.
   - `CMakeLists.txt` excludes disabled asset and widget `.c` files so disabled screens consume **0 bytes of Flash**.
3. Commit `screens.json`, `boards/shields/nice_view_gem/`, and push.

See [SCREENS_GUIDE.md](SCREENS_GUIDE.md) for adding new GIFs and optional `--check` / `--rebuild` flags.

## 4. Catalog & Default `active_cycle` Order (15 Screens)
| # | `screens.json` ID | Type | Toast | Source / Module | Theme | Notes |
|---|---|---|---|---|---|---|
| 0 | `status` | `status` | — | `status` | Stock Dark (fixed) | WPM chart, split battery arcs, layer, BLE HUD |
| 1 | `baby_gif` | `gif` | — | `library/gifs/20260423_123154.gif` | Stock Dark (fixed) | 3 frames, `9,096 B` Flash (`invert: true`) |
| 2 | `keylog_6x8` | `text_label` | `6x8` | `keylog_label` | Dynamic | 24x21 edge-to-edge, 3-char tokens |
| 3 | `keylog_8x8` | `text_label` | `8x8` | `keylog_label` | Dynamic | 18x18 `unscii_8`, 3-char tokens |
| 4 | `keylog_6x8_sym` | `text_label` | `6x8 SYM` | `keylog_label` | Dynamic | 23x20 bordered, 1-char symbols |
| 5 | `keylog_6x12_sym` | `text_label` | `6x12 SYM` | `keylog_label` | Dynamic | 23x13 bordered condensed, 1-char symbols |
| 6 | `badges` | `text_canvas` | `BADGES` | `keylog_canvas` | Dynamic | Inverted inline token badges |
| 7 | `recede` | `text_canvas` | `RECEDE` | `keylog_canvas` | Dynamic | 6x12 / 6x8 / 4x6 perspective scroll |
| 8 | `cad_hero` | `text_canvas` | `CAD HERO` | `keylog_canvas` | Dynamic | Top wall + framed hero keycap + LAST/INT/WPM |
| 9 | `cadence` | `text_canvas` | `CADENCE` | `keylog_canvas` | Dynamic | Rhythm bars + `<XXX>ms \| <chunk>` |
| 10 | `receipt` | `text_canvas` | `RECEIPT` | `keylog_canvas` | Dynamic | 22-col thermal tape with Backspace strikethrough |
| 11 | `crawl` | `text_canvas` | `CRAWL` | `keylog_canvas` | Dynamic | 3D perspective Star Wars opening crawl |
| 12 | `dancing_baby` | `text_canvas` | `BABY` | `library/gifs/dancing_baby.mp4` | Physical Dark (locked) | 162-frame PackBits RLE (`121,598 B` Flash) + lyrics |
| 13 | `brawl` | `brawl` | `BRAWL` | `library/portraits/homestar_strongbad_ref.png` | Dynamic | 5 frames (`15,120 B` Flash), 400ms idle reset |
| 14 | `portrait` | `portrait` | `PORTRAIT` | `library/portraits/portrait_status.png` | Dynamic | 1 frame (`3,024 B` Flash), split battery + 5-node BT halo |

## 5. Additional Fixes Included
- Fixed a stray bug in `boards/shields/nice_view_gem/widgets/keylog.c` (`keylog_widget_enter()`) introduced in `69fda61` where `kw->style = style;` was immediately overwritten with `kw->style = KEYLOG_STYLE_COUNT;`, preventing all 12 keylog/canvas/baby/brawl screens from rendering.
- **Portrait Screen Fixes (`9057d41`):**
  - **Chest Detailing Mismatch Root Cause & Fix:** Three issues caused the physical screen's chest to appear blank white compared to the preview: (1) `boards/shields/nice_view_gem/assets/portrait_status.c` was stale (not regenerated when `library/previews/portrait_status_preview.png` was updated in `4eeb1d0`); (2) `build_portrait_status.py`'s highlight roll-off washed out the white t-shirt's under-breast shadows to pure white before Atkinson dithering; and (3) `draw_portrait_battery_halo()` in `keylog_canvas.c` called `draw_circle_filled()` with large `r=16` / `r=19` white circles that erased the chest area underneath. Added `enhance_chest_contours()` to `scripts/build_portrait_status.py` so both `portrait_status.c` and `library/previews/portrait_status_preview.png` are generated from the exact same 144x168 pixel buffer, exported `LEFT_BATT_X/Y`, `RIGHT_BATT_X/Y`, and `portrait_bt_nodes` from `portrait_status.h`, removed `draw_circle_filled()`, and replaced the large circular clear with a tight **1px white halo hugging only the lit `5x10` battery digit pixels**.
  - **Bluetooth Star Flare on All Active Profiles (`0..4`):** Updated `draw_portrait_bt_sparkle()` in `keylog_canvas.c` so any active BT profile (`i == active_profile_index`) always renders the full flared starburst (long vertical/horizontal rays + outer ring + diagonal flare ticks), using a filled core when connected and a hollow center pixel when advertising/unconnected. Inactive profiles remain hollow 4-point diamonds. Confirmed `widget_output_status` subscribes to `zmk_ble_active_profile_changed` and immediately redraws the portrait screen.
  - **Layer Label `MOU` -> `MOUSE`:** Updated `portrait_layer_names[4]` in `keylog_canvas.c` (and `build_portrait_status.py`) from `"MOU"` to `"MOUSE"` and verified full clearance below `"ADJUST"` in both inactive (`3x5`) and active (`5x10`) states.

## 6. Memory Usage (`toucan_left rgbled_adapter nice_view_gem` + ZMK Studio)
- **Last CI Build with Recorded Memory Log (`07c5f5e`, job `155921553185`):**
  - **FLASH:** `524,580 B` / `788 KB` (**`65.01%`**)
  - **RAM:** `135,922 B` / `256 KB` (**`51.85%`**)
  - **IDT_LIST:** `0 B` / `2 KB` (`0.00%`)
- **Latest Verified CI Build (`9057d41`, Run `#29` / `50586894369`, `toucan_left` job `156092088441`):** **Passed (`success`)**. `portrait_status_bitmap` remains `3,024 B` Flash and `keylog_canvas.c` net code/rodata decreased slightly (removed `draw_circle_filled()` and duplicate `portrait_sparkle_nodes`), so Flash/RAM stay essentially unchanged (~`65%` Flash / ~`52%` RAM; exact byte table is in GitHub Actions job `156092088441` logs, as `gh` CLI is not installed locally).

## 7. Git & Verification Status
- **Branch:** `feat/keylog-showcase`
- **Latest Code Commit:** `9057d41` (`fix(display): restore portrait chest contours, flare all active BT stars, and rename MOU to MOUSE`)
- **CI Status:** GitHub Actions Run `#29` (`50586894369`) on `9057d41` completed with **`success`** across all jobs (`toucan_left`, `toucan_right`, `settings_reset`, and `Merge Output Artifacts`).
- **Keymap Integrity:** `config/toucan.keymap` untouched. All portrait screen updates remain strictly event-driven (zero polling timers).
