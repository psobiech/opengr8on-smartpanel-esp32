# opengr8on-smartpanel-esp32 — implementation plan

Grenton **SMART_PANEL_FM_4** emulator (TFBUS module) for the
[Waveshare ESP32-S3-Touch-LCD-4.3](https://docs.waveshare.com/ESP32-S3-Touch-LCD-4.3), the ESP32
sibling of [opengr8on-smartpanel-rp2350](../opengr8on-smartpanel-rp2350).
Use /home/sobiechp/Praca/own/opengr8on-clu-esp32 as an example of ESP32 project.

Goal: **feature parity** with the RP2350 panel (its `FEATURES.md`), not a replica of its code or
look. ESP32-only code: nothing here has to stay portable. Where this board lacks hardware (IMU,
buzzer, backlight PWM) the feature is replaced or dropped, as listed below.

## Board (from the Waveshare docs; verify against the schematic / demo package)

| Function | Pins / part |
|---|---|
| SoC | ESP32-S3-WROOM-1-N16R8: 16 MB flash (QIO), 8 MB octal PSRAM |
| LCD | 800×480 IPS, ST7262, 16-bit RGB565 parallel: DE 5, VSYNC 3, HSYNC 46, PCLK 7; R3..R7 1, 2, 42, 41, 40; G2..G7 39, 0, 45, 48, 47, 21; B3..B7 14, 38, 18, 17, 10. No command interface (pure RGB). |
| Touch | GT911, I2C SDA 8 / SCL 9, INT 4, RST on CH422G EXIO1 |
| IO expander | CH422G on the same I2C: EXIO1 touch reset, EXIO2 backlight enable (on/off only), EXIO3 LCD reset (Waveshare demo), EXIO4 SD CS, EXIO5 USB / CAN select |
| RS485 | SP3485, automatic direction (no DE pin): our TX 16 (net "RS485_RXD", drives DE/RE through S1), our RX 15 (net "RS485_TXD", from RO); 120 Ω termination on J1 pads 2–3 |
| SD card | SPI MOSI 11, SCK 12, MISO 13, CS on CH422G EXIO4 |
| USB | CH343P USB-UART (console, flashing); native USB on GPIO 19/20 shared with CAN (EXIO5) |
| Other | PCF85063A RTC, CAN (TJA1051, GPIO 19/20), I2C header (HY2.0 4P), ADC sensor header, Li-ion charger |

Missing compared with the RP2350-Touch-LCD-4: IMU (QMI8658: temperature, tap wake), buzzer,
backlight PWM.

## Decisions

- **ESP-IDF v6.1.1, C** — same toolchain and conventions as opengr8on-clu-esp32.
- **TFBUS logic copied from smartpanel-rp2350** (`core/panel_core.c` at c0e0987 →
  `components/panel_core`). Why: the protocol behaviour is the part that must match (checked against a
  real CLU and bus captures); rewriting it would only re-learn the same details. Why a copy, not a
  submodule: the code is ESP32-only from here on and may change freely (e.g. ESP-IDF logging);
  protocol fixes are ported between the projects by hand.
- **UI on LVGL v9** (`esp_lvgl_port`), the RP2350 panel's look laid out for 800×480: its drawing
  (`main/ui_draw.c`: dithered gradients, brackets, LED halos, OLED dots) into one screen canvas, LVGL
  labels over it for the text. Why LVGL: on the ESP32-S3 with 8 MB PSRAM it is the supported path and
  gives anti-aliased fonts with Polish letters (the RP2350 panel shows ASCII only) and partial
  redraws. Why not LVGL's own shapes and gradients: no dithering in
  LVGL 9, a faint gradient shows bands in RGB565. Cost: ~300 KB of flash (16 MB here).
- **No Wi-Fi / BLE by default.** The panel is a TFBUS module: network adds configuration and attack
  surface. Revisit only for an optional feature (see "Not planned").
- **Serial numbers 0x0f05e000..0x0f05efff** (from the MAC address, or set in menuconfig). Why: away
  from real panels (0x0f057bxx) and from the RP2350 panels (0x0f05f000..0x0f05ffff), so an ESP32 and an
  RP2350 panel on one bus never get the same derived SN.
- **Options in menuconfig (Kconfig)**, the ESP-IDF equivalent of the RP2350 CMake options.
- **One board, no CMake presets yet.** `idf.py build` with `sdkconfig.defaults`; presets (like the
  CLU) when a second board is added.

## Steps

### 1. Headless TFBUS module — done (reset check on a scope open)

A panel the CLU can discover, address and poll, without display or touch: the base everything else
is tested on.

- [x] repository: `AGENTS.md`, `TODO.md`, `LICENSE.txt` (AGPLv3, as the sibling projects), `.gitignore`
- [x] ESP-IDF project: `CMakeLists.txt`, `sdkconfig.defaults` (N16R8, octal PSRAM 80 MHz, 1 kHz
  tick), `partitions.csv` (2 × 4 MB OTA slots: step 7 needs them; changing the table later means a
  USB reflash)
- [x] `components/panel_core`: the RP2350 core, copied
- [x] RS485 TX held high from the bootloader (`bootloader_components/rs485_idle`) and again first in
  `app_main`. Why: the auto-direction transceiver drives the bus while TX is low; real Grenton
  modules drop their address on that (RP2350 README, "Magistrala"). Why the bootloader: the ROM
  loader, bootloader and PSRAM init take ~0.3 s before `app_main`. OTA does not update the
  bootloader: a USB flash installs it.
- [x] `main/panel_bus.c`: UART1 115200 8N1 in plain UART mode (no DE), RX events after 3 symbols of
  silence → `panel_rx()`, `panel_tick()` every 1 ms, replies 800 µs after the request (the ESP32
  CLU still holds DE before that), UART errors counted and the buffer dropped on overflow, stats
  every 5 s (`I (…) rs485: …`). Own echo (if the transceiver echoes) is ignored by the core
  (destination 0x00).
- [x] `main/main.c`: SN, `OM.LUA` line on the console, core log → `ESP_LOG` (tag `tfbus`)
- [x] check on the CLU: DISCOVER, ADDR_ASSIGN, polls, button-less status replies. 2026-12-07:
  addressed (10), ~65 polls/s, 0 UART errors, 0 bad frames over 100 s. Before that the CLU never
  found the panel (`rx 0 bytes`, the RX line never low): TX and RX were swapped. The Waveshare
  docs / schematic name the nets from the SP3485's side: "RS485_TXD" (IO15) is RO (our RX),
  "RS485_RXD" (IO16) drives DE/RE through transistor S1 with DI tied to GND (our TX). Fixed: TX
  GPIO16, RX GPIO15, the bootloader hook holds GPIO16 high (before: GPIO16 floated, S1 off, DE
  high: the panel held the bus at 0).
- [ ] no lost address on other modules during a panel reset (TX low time on a scope / logic
  analyser)

### 2. Display and UI — done

Status (2026-12-07): RGB panel, LVGL, UI layout as the RP2350 panel, OLED, page dots, status bar and
fonts with Polish letters checked on the board. The first bring-up showed a white screen: LVGL's
empty default screen (no UI yet), not a scan-out fault.

- [x] RGB panel (`main/display.c`, `esp_lcd_new_rgb_panel`), two framebuffers in PSRAM, bounce buffer
  in internal RAM, `esp_lvgl_port` with tearing avoidance (LVGL task on core 1); the backlight
  (`display_backlight()`) is owned by the UI (on with the first frame, off while blank);
  `test_display.c`. Managed components: `main/idf_component.yml`. Timing from the Waveshare demo
  (PCLK 16 MHz, HSYNC/VSYNC pulse 4, porches 8/8, `pclk_active_neg`).
- [x] board check: steady picture, colours right, no `E main` lines, the CLU keeps polling.
- [x] UI model (`main/ui_model.c`, `test_ui_model.c`): the panel state the screen shows, taken under the
  panel lock; labels as UTF-8 for the LVGL font.
- [x] UI, first slice (`main/ui.c`, `test_ui.c`): status bar (CLU link waiting / addressed / online,
  SN or address, temperature), 4 fields (label, LED green / red, location LED, press highlight);
  redrawn from the model every 20 ms when it changed (LVGL timer, panel lock inside the LVGL lock).
  Host test renders with the real LVGL (`managed_components/`, `test/host/lv_conf.h`, not counted
  in the coverage) and checks pixels. Fonts: see below.
- [x] UI as the RP2350 panel, look included (`main/ui_draw.c`, ported from its `src/ui.c`; `ui.c`
  puts it on one 800x480 RGB565 canvas in PSRAM, 750 KB, `CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY`):
  dark background gradient, faint dividers between the quadrants, in each screen corner an L bracket
  with the LED (halo) or location LED in its crook and the label beside it (LVGL label, one line with
  "...", dim at rest); the OLED 3x in a rounded bezel (lit dots with a halo, unlit dots dark), page
  pill and dots above it, link dot (green with a glow / amber / grey) and status text ("CLU  |
  address N", "address N, no polls", "waiting for CLU  |  SN n") with the temperature below it.
  Everything 4x4-dithered RGB565; a region is drawn again only when it changed.
- [x] press glow: the bracket turns accent, the label bright and opaque, a glow (accent 0x38c6ff,
  70/255 x (1 - d/150)^2) from the screen corner while held, fading out in 260 ms after the release
  in 8 steps (one redraw each: only the 150x110 corner box, integer mixing with per-pixel weights
  worked out once; drawing the whole band with floats per pixel made the fade ~3 fps). Core: `panel_t.slot_release_us` (a tap shorter than a refresh still
  fades). Tests: `test_ui_model.c`, `test_ui.c`, `test_panel.c`.
- [x] UI font: Noto Sans Medium 19 px (labels and status line; the RP2350 panel's font, its 15 px at
  ~170 dpi is ~19 px at this screen's ~213 dpi) with ASCII, Latin-1 and the Polish letters, generated
  by `tools/gen_fonts.sh` (lv_font_conv) into `main/ui_font_noto_19.c`; button labels larger, 24 px
  (`main/ui_font_noto_24.c`, line height 29: the side icon starts 10 px from the field's top so one
  line fits under it); `test_ui.c` checks every
  character `ui_model_label()` keeps has a glyph. LVGL's built-in Montserrat fonts not enabled.
- [x] board check (2026-12-07): the RP2350 look, press glow and fade (smooth), label size.
- [x] monostable LED (core, `panel_slot_led`): green while held and `PANEL_RELEASE_FADE_US` (260 ms)
  after the release, so a quick tap shows too, unless the CLU set the LED (as the bistable ON green);
  the UI fades that green with the press glow (`panel_slot_led_fading`, model `led_level`), off with
  the glow's last step.
- [x] the CLU's screen methods wake the display as SwitchOnDisplay does (OnDisplayOn, ProximityTimeout
  restarted): LED_CMD (ShowOK / ShowError / SetLED*), PrintText, ClearScreen, Draw / DisplayContent,
  page changes, a changed label or icon; settings and the buzzer do not. Tests: `test_panel.c`.
- [x] board check (2026-12-07): monostable green, wake on a CLU method.
- [x] side column instead of page 4: buttons 13..16 always visible in 4 square side fields (120x120,
  slots 4..7) in a column on the right, each with a top-right bracket, LED and press glow (its box cut
  at the divider), the label under the bracket (centred, 2 lines, "..."); the page's quadrants, OLED,
  page dots and status line in the 680x480 main area beside it.
  Core: `PANEL_SLOTS` 8 (`PANEL_PAGE_SLOTS` + `PANEL_SIDE_SLOTS`), `PANEL_PAGES` 3 (SetPageNr 4
  ignored, wrap 3 -> 1). Tests: `test_panel.c`, `test_ui_model.c`, `test_ui.c`, `test_touch.c`.
- [ ] board check: side column layout, side field presses, labels fit.
- [x] icons: step 6.
- [x] `CH422G` driver (`main/ch422g.c` over `i2c_master`, `test_ch422g.c`): backlight, LCD reset,
  touch reset, SD CS; at boot touch / LCD out of reset, backlight off, SD CS (D3) high (step 6: SD mode); an I2C error is
  logged, the TFBUS module keeps running. Why not `esp_io_expander_ch422g`: two I2C writes do not
  need a dependency. Mode write (0x24 ← 0x01) before the levels (0x38): works on the board.
- Screen, features as on the RP2350 panel, layout for 800×480:
  - 4 button quadrants (in the square) and 4 side fields, each with bracket, label, LED (green / red / off, ShowOK / ShowError flash
    2 s, location LED in ButtonsLEDMode 1, green for a bistable ON), press glow,
  - 128×64 "OLED" from `panel_oled_pixel()` (3× scaled, dot-matrix look): PrintText,
    Draw / DisplayContent, ClearScreen, `! TIMEOUT !`, gesture text,
  - page dots, status bar: CLU link (online / addressed / waiting), address or SN, temperature.
- Redraw when the UI model changes (checked every 20 ms, LED flash phases included); LVGL repaints
  every 16 ms: a press shows within ~40 ms.
- Polish letters: LVGL font with the Polish glyphs and `°`; the core's ASCII transliteration stays
  only for the 5×7 OLED font.
- Display / LVGL task on core 1, TFBUS task on core 0. Known ESP32-S3 risk: RGB drift while flash is
  written (OTA, NVS) — `CONFIG_SPIRAM_XIP_FROM_PSRAM`, or display off during the write.

### 3. Touch — done

- [x] `main/gt911.c` (`test_gt911.c`): reset through the CH422G with INT (GPIO4) low → 0x5D, product
  id, levels written only when different (menuconfig Touch, 60 / 40), polled reports with track ids.
- [x] `main/touch.c` (`test_touch.c`): the RP2350 finger handling below, task on core 1 every 10 ms;
  any finger restarts the display countdown (`panel_display_touch`). Started after the display,
  also when the display failed.
- [x] latency: a tap is pressed as soon as the finger is gone (only the release waits the 40 ms
  debounce); UI check every 20 ms, LVGL repaint every 16 ms (`CONFIG_LV_DEF_REFR_PERIOD`). A hold
  still waits 80 ms (a drag must not press).
- [x] board check (2026-12-07): GT911 found, coordinates match the screen, taps / holds / swipes
  work, latency fine after the changes above.
- [x] palm (not on the RP2350 panel): the GT911's large-touch flag (status bit 6), a contact of
  `CONFIG_PANEL_PALM_SIZE` (165) or `CONFIG_PANEL_PALM_CONTACTS` contacts at once (3, `CONFIG_PANEL_PALM_BY_CONTACTS` on by default,
  menuconfig Touch) cancels the fingers' presses and holds button 1
  until the touch lifts (`panel_button_hold`: any page, the display blank or not; a field showing it
  glows); the rest of the touch is swallowed as the waking touch. Logged with the contacts and the
  largest size, and the release; every touch logged when it ends (largest contact, most contacts,
  the flag) for tuning.
- [x] board check (2026-12-07), "touch ended" lines: fingertips 19..37 (at most 2 contacts, no
  flag); palms 56..153 largest contact, 2..5 contacts, the flag in 10 of 47 (with 0 contacts), all
  detected (36 by 3 contacts, 10 by the flag, 1 by size 150); a full thumb 125..170 (1 contact,
  no flag): size cannot tell a thumb from a palm; `PANEL_PALM_SIZE` 165, above most thumbs (a full
  thumb press of 165+ is a palm); every palm above had 3 contacts or the flag.
- [ ] board check: no gesture before a palm.

Plan:
- GT911 over `i2c_master` (address 0x5D: INT low during the CH422G reset), read at 100 Hz or on INT;
  `esp_lcd_touch_gt911` if it exposes the track id per point, else an own reader. GT911 touch / leave
  level rewritten only when different (60 / 40, menuconfig).
- Finger handling as on the RP2350 panel, ESP32-only code: up to 5 fingers, a finger keeps the field
  it started on, press after 80 ms without moving or on release (short tap), drag > 24 px is not a
  press (cancels one), swipe > 80 px → `panel_gesture()` (left / right flip the page in
  PageControlMode 1), the middle of the OLED takes swipes only, release debounce 40 ms, stale
  reports 150 ms. Not through LVGL input: it handles one pointer, the panel needs per-field
  multi-touch.

### 4. Display sleep — done

- [x] Sleep phase in the UI model (`ui_model_sleep`: awake / dimmed when the core turns the display
  off, `panel_t.display_off_us` / blank 10 s later); `ui.c`: dark layer (60 %) while dimmed,
  backlight off while blank (the UI owns the backlight now, written only on a change), the whole
  screen in one container shifted by the pixel shift (`ui_model_shift`, kept across wake-ups);
  `touch.c`: the touch that wakes a blank display is swallowed until all fingers are gone for 40 ms.
  Menuconfig "Display sleep": dim level (% darker, 60), blank on / off (off), blank after (10 s).
  Tests: `test_ui_model.c`, `test_ui.c`, `test_touch.c`, `test_panel.c` (off time).
- [x] board check (2026-12-07): dim after ProximityTimeout, dark 10 s later, a touch wakes it.

Plan:
- After ProximityTimeout (core `display_on`): dim, then blank 10 s later; wake on touch or
  `SwitchOnDisplay`, the waking touch on a blank display is swallowed.
- Backlight is on/off only (CH422G EXIO2): dim = a semi-transparent black layer over the UI (still
  readable, buttons work); blank = backlight off. Why not PWM: no PWM line to the backlight converter
  on this board revision.
- Pixel shift while dimmed / blank (1 px around a ±2 px square, at most every 2 min): screen content
  offset.
- No tap wake: no IMU (see step 10 for a proximity sensor).

### 5. Temperature — done

- [x] `main/temperature.c` (`test_temperature.c`): internal sensor (-10..80 C range), task on core 1
  every 1 s, median of the last 5 good samples, -30..85 C else dropped, menuconfig Temperature
  offset (0.1 C), never below 0 C, a log line every 30 samples (`I temp: raw …`). Started without
  board IO (on the chip).
- [x] board check (2026-12-07): shown and reported; offset -14.8 C measured against a thermometer,
  the menuconfig default.

Plan:
- ESP32-S3 internal sensor (`driver/temperature_sensor.h`), 1 s, median of 5, -30..85 °C, offset in
  menuconfig. Why: the only sensor on the board. Weakness: it measures the die (load, backlight
  heat); step 10 adds an external sensor option.

### 6. Button icons from the SD card — done (board check open)

- [x] `main/icons.c` (`test_icons.c`): the card in 1-bit SD mode on the SDMMC host (slot 1 through
  the GPIO matrix: CMD 11, CLK 12, D0 13, internal pull-ups; the CH422G holds EXIO4 = D3 high).
  The slot is wired for SPI; SD mode as the RP2350 panel (SDIO). Board: an 8 GB card works; a 32 GB
  card that works in the RP2350 panel timed out here in both SPI (CS held low, the vendor demo's
  way) and SD mode (`sdmmc_card_init failed (0x107)`): card-specific, not the mode. FatFS from ESP-IDF (long names on, FAT32 only: ESP-IDF builds
  FatFS without exFAT), mounted by the icon task (core 1, priority 1) when it starts and again at
  most every 30 s while an icon on screen needs it; unmounted after an open error other than a
  missing file or a read error. The RP2350 cache in that task: names queued by `icons_find()` (the UI,
  every refresh), one loaded per 20 ms turn, 24 decoded icons in PSRAM, 64 names, an icon not looked
  up for 1 s can be replaced; a failed icon on screen is tried again every 30 s. Log tag `icons`.
- [x] PNG: the RP2350 panel's decoder (`components/panel_core/png_icon.c` with `external/puff`,
  `test_png.c`, `tools/gen_png_fixtures.py`, `test/host/fixtures/`), not LVGL's: no allocation, runs
  in the icon task without the LVGL lock, already tested; up to 96×96, shown ≤ 64×64, `~name` =
  negative (colours inverted, alpha kept); IconB while a bistable button is ON, else IconA (core).
- [x] Drawn in the corner box (`ui_draw.c`, as the RP2350 panel: over the glow, under the bracket and
  LED, opaque pixels exact): in a quadrant half way across, centred 72 px from its top / bottom edge
  (the box now 202 px wide: up to the icon's place); in a side field at its top-left (64×64 place
  16 / 10 px from the field's left / top edge), the label then one line under it; without a label
  centred in the field. The model carries
  the icon and its id (a new load is a change). Tests: `test_ui.c`, `test_main.c`.
- [x] board check (2026-12-07): card mounted in SD mode (8 GB), icon loaded and shown.
- [x] board check (2026-12-07): glow fade still smooth with the wider corner box.
- [ ] board check: card pulled out / put back.

### 7. Firmware update from the SD card

- `smartpanel.bin` in the card root → `esp_ota_*` into the other slot, renamed `.done`, reboot;
  `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE`, image marked valid after 5 s of main loop (parity with the
  RP2350 TBYB flow), status dot pink until then.
- RS485 TX stays high during the write; display off during flash writes (RGB drift).

### 8. Buzzer

- None on the board: `Beep` and the key click are logged only. Optional: menuconfig GPIO for an
  external passive buzzer (LEDC PWM, 30–5700 Hz, volume 0–16, BuzzerValue). Why optional: extra
  hardware.

### 9. Diagnostics, options, tests, CI — done (`update` tag comes with step 7)

- [x] Log tags as the RP2350 panel: `tfbus` (core), `rs485` (bus stats), `temp`, `loop`, `icons`;
  plus `main`, `touch`, `ui`. `update` comes with step 7.
- [x] Stalls (`main/loop_stats.c`, `test_loop_stats.c`): no single main loop here, so each task turn
  that keeps the panel responsive reports its duration: `tfbus` (bus turn: panel lock wait, panel
  work, turnaround), `touch` (GT911 read, lock wait), `ui` (refresh: lock wait, drawing into the
  canvas). The longest step of the last 5 s is logged (`W loop: longest step in the last 5 s: …`)
  when it took ≥ 20 ms; a spinlock keeps it (both cores report), the line is logged after it.
- [x] Menuconfig: serial number, dim level, blank on/off and delay, touch / leave level,
  temperature offset.
- [x] Host tests: `test_panel.c` for `components/panel_core` (copied from RP2350; CLU parser from
  the `external/clu-esp32` submodule), `test_png.c`, `test_icons.c`, `test_bus.c`, `test_main.c`, `test_ch422g.c`,
  `test_rs485_idle.c`, `test_display.c`, `test_ui_model.c`, `test_ui.c`, `test_gt911.c`,
  `test_touch.c`, `test_temperature.c`, `test_loop_stats.c`.
- [x] GitHub Actions: `.github/workflows/firmware.yml`, `espressif/esp-idf-ci-action` (v6.1.1)
  build, host tests with the 95% coverage gate, release on `v*` tags: app `.bin` (update) and merged
  image (USB flashing).
- [x] README.md (Polish, like the sibling projects) and FEATURES.md.

### 10. Optional sensors on the I2C header

- Temperature / humidity (e.g. SHT4x): room temperature instead of the die.
- Proximity + light + gesture (e.g. APDS-9960): proximity wake, light reporting and touchless
  gestures — closer to the real panel than the RP2350 board gets. Why later: extra hardware; the
  core already sends the display / proximity records.

## Not planned (why not)

- **Wi-Fi OTA / icon upload**: network on a bus module; the SD card covers both. Reconsider if the
  card slot is hard to reach once mounted.
- **CAN**: the TFBUS is RS485; CAN would also take the native USB pins.
- **Native USB console**: the CH343 port already gives console and flashing.
- **RTC (PCF85063A)**: the panel does not need wall-clock time.
- **3D case**: Waveshare sells a case for this board; reconsider for wall mounting.

## Open risks

- **Bus jam at reset**: from reset until the bootloader hook (ROM boot) and in download mode TX is not
  driven. Check whether the board has a pull-up on the transceiver input; if not, document the
  external 4.7–10 kΩ pull-up as on the RP2350 panel.
- **Strapping pins in the RGB bus** (GPIO 0, 3, 45, 46): fine at boot by board design; do not drive
  them before the LCD init.
- **SD card in SD mode on an SPI-wired slot**: CMD / D0 rely on pull-ups (internal ones enabled; the
  board's, if any); D1 / D2 unconnected, so 1-bit only (step 6 board check).
- **Bus task busy-wait**: up to 800 µs per reply on core 0; fine for one panel's poll rate, revisit
  if core 0 gets more work.
