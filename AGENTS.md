# Structure
ESP-IDF (CMake) firmware project.
Grenton SMART_PANEL_FM_4 emulator (TFBUS module) for the Waveshare ESP32-S3-Touch-LCD-4.3; the ESP32
sibling of opengr8on-smartpanel-rp2350. Plan and status: `TODO.md`.

- `main/` - firmware entry point (`main.c`: serial number, panel init) and board glue
  (`panel_bus.c`: RS485 / TFBUS link, `ch422g.c`: IO expander on the board I2C bus, `display.c`:
  RGB LCD + LVGL, `ui_model.c`: what the screen shows, `ui.c`: the screen on LVGL, `ui_draw.c`: its pixels (the RP2350 panel's look), `gt911.c`: touch
  controller, `touch.c`: fingers → field presses and gestures, a palm → button 1 held, `temperature.c`: internal sensor, `loop_stats.c`: stall report of the task steps,
  `icons.c`: button icons from the SD card, own task),
  `Kconfig.panel` (our menuconfig options, at the root; ESP-IDF's under "Advanced (ESP-IDF)", wired
  in the root `CMakeLists.txt`, as in the CLU), `idf_component.yml` (managed components: LVGL,
  esp_lvgl_port; `dependencies.lock` pins them)
- `components/panel_core` - SMART_PANEL_FM_4 TFBUS logic and the icons' PNG decoder (`png_icon.c`),
  copied from smartpanel-rp2350 `core/`; ESP32-only from here on (no portability requirement)
- `bootloader_components/rs485_idle` - bootloader hook: RS485 TX high before anything else runs
- `test/host/` - host-side unit tests (plain gcc, ASan/UBSan, gcov coverage); `Makefile`, `coverage.py`,
  `fixtures/` (PNG files from `tools/gen_png_fixtures.py`),
  `stubs/` (ESP-IDF stand-ins: declarations only, each test defines the fakes it needs), `lv_conf.h`
  (the real LVGL from `managed_components/`, built by the Makefile: run `idf.py reconfigure` once),
  `preview.c` (`make -C test/host preview`: the README screenshots `docs/screenshot_*.png`)
- `.github/workflows/firmware.yml` - CI: ESP-IDF build, host tests with the coverage gate, release on `v*` tags
- `fonts/` - NotoSans-Medium.ttf (SIL OFL, `OFL.txt`; the RP2350 panel's font); `tools/gen_fonts.sh`
  generates the UI font `main/ui_font_noto_*.c` from it (committed; generated data, not in the coverage)
- `external/clu-esp32` - git submodule (opengr8on-clu-esp32); host tests use its `clu_proto` as the
  CLU-side TFBUS parser
- `external/puff` - zlib's puff (inflate for `png_icon.c`), vendored as in smartpanel-rp2350
- Goal: feature parity with smartpanel-rp2350 (its `FEATURES.md`) and the same look (`main/ui_draw.c` ports
  its drawing); not a replica of its code otherwise
- `README.md` (Polish), `FEATURES.md` (Polish, feature list as the RP2350 panel's): user docs
- Root config: `CMakeLists.txt`, `sdkconfig.defaults`, `partitions.csv`

# Related projects and locations
- [opengr8on-node](../opengr8on-node)
  node.js library to communicate with Grenton devices (including basic virtual CLU), read .omp or device-interfaces files; includes repl and cli to interact with devices;
- [opengr8on-vscode](../opengr8on-vscode)
  vscode OM replacement; uses opengr8on-node
- [opengr8on-clu-esp32](../opengr8on-clu-esp32)
  ESP32 CLU (TFBUS master); same ESP-IDF version and conventions
- [opengr8on-smartpanel-rp2350](../opengr8on-smartpanel-rp2350)
  our TFBUS module on RP2350; reference for the features and the TFBUS behaviour
- [opengr8on](../opengr8on)
  initial Java version of virtual CLU

# Naming
- All variables and parameters must have self-descriptive names. Do not use 1–2 letter names
  (eg. `p`, `ev`, `n`, `tx`), except:
  - parameters/fields that are part of an external API
  - classic `for`/loop indexes (`i`, `j`, `k`).
- Prefer `receivedFrameLength` or `received_frame_length` over `len`, etc.

# Ordering
- Function declaration/definition is always below its usage, so the code can be read from top to bottom

# Tests
- Every change comes with host tests (`test/host/`): new code is covered when it is written, not later.
  A fix comes with a test that fails without it.
- Keep firmware logic host-testable: ESP-IDF / hardware calls stay thin, behind stubs in `test/host/stubs/`;
  a source no host test compiles is listed by `make -C test/host coverage` and must be added.
- Total line coverage of the firmware sources stays at or above the `FAIL_UNDER` used in CI (95%).
- Run: `make -C test/host test`; coverage: `make -C test/host coverage FAIL_UNDER=95`
  (`VERBOSE=1` lists uncovered lines).

# Building
- DO NOT BUILD or RUN TESTs yourself; output the command and I will run them
