CORE  := ../../components/panel_core
MAIN  := ../../main
BOOT  := ../../bootloader_components/rs485_idle
PROTO := ../../external/clu-esp32/components/clu_proto
PUFF  := ../../external/puff
# LVGL as idf.py downloads it (the version pinned in dependencies.lock); LVGL=<dir> for another copy.
LVGL  ?= ../../managed_components/lvgl__lvgl
# Everything built (test binaries, gcov data, coverage reports) goes here.
OUT := out
$(shell mkdir -p $(OUT))

# make COVERAGE=1 ...: instrument the code under test (gcov); `make coverage` does the whole run.
COVERAGE ?= 0
COV := $(if $(filter 1,$(COVERAGE)),--coverage)
# Coverage builds run unoptimised: -O1 merges lines and turns switches into tables gcov cannot attribute.
OPT := $(if $(COV),-O0,-O1)
# AddressSanitizer (with LeakSanitizer: a leak fails the test at exit) and UBSan; any sanitizer
# report aborts the test instead of printing and passing.
CFLAGS := -std=gnu11 -Wall -Wextra -Werror $(OPT) -g -fsanitize=address,undefined -fno-sanitize-recover=all $(COV)
# Firmware sources compile against the ESP-IDF stand-ins in stubs/ (declarations only: each test
# defines the fakes it needs).
FW_INC := -Istubs -I$(CORE) -I$(MAIN) -I. -I$(LVGL)
STUBS := $(wildcard stubs/*.h stubs/*/*.h) lv_conf.h
HDRS := $(wildcard $(CORE)/*.h $(MAIN)/*.h)

# The real LVGL with lv_conf.h, as a library: third-party, so neither sanitized nor instrumented,
# warnings off. Built once per `make clean` (make -j helps).
LVGL_OBJS := $(patsubst $(LVGL)/src/%.c,$(OUT)/lvgl/%.o,$(shell find $(LVGL)/src -name '*.c' 2>/dev/null))
LVGL_CFLAGS := -std=gnu11 -O1 -g -w -I. -I$(LVGL)
UI_FONT_OBJS := $(patsubst $(MAIN)/%.c,$(OUT)/fonts/%.o,$(wildcard $(MAIN)/ui_font_*.c))

TESTS := $(addprefix $(OUT)/,test_panel test_png test_icons test_bus test_main test_ch422g test_display test_ui_model test_ui test_gt911 test_touch test_temperature test_loop_stats test_rs485_idle)

# The CLU-side parser (clu_proto, from the clu-esp32 submodule) checks every frame the panel sends.
$(OUT)/test_panel: test_panel.c $(CORE)/panel_core.c $(PROTO)/tfbus_frame.c $(HDRS)
	$(CC) $(CFLAGS) -I$(CORE) -I$(PROTO)/include -o $@ $(filter %.c,$^)

# PNG fixtures: python3 tools/gen_png_fixtures.py (committed in fixtures/)
$(OUT)/test_png: test_png.c $(CORE)/png_icon.c $(PUFF)/puff.c $(HDRS)
	$(CC) $(CFLAGS) -I$(CORE) -I$(PUFF) -o $@ $(filter %.c,$^)

# The real decoder on the fixtures, read from a directory standing in for the card.
$(OUT)/test_icons: test_icons.c $(MAIN)/icons.c $(CORE)/png_icon.c $(PUFF)/puff.c $(STUBS) $(HDRS)
	$(CC) $(CFLAGS) $(FW_INC) -I$(PUFF) -o $@ test_icons.c $(CORE)/png_icon.c $(PUFF)/puff.c

# main/*.c and the bootloader hook are included by their tests (static functions); the core is the real one.
$(OUT)/test_bus: test_bus.c $(MAIN)/panel_bus.c $(CORE)/panel_core.c $(STUBS) $(HDRS)
	$(CC) $(CFLAGS) $(FW_INC) -o $@ test_bus.c $(CORE)/panel_core.c

$(OUT)/test_main: test_main.c $(MAIN)/main.c $(CORE)/panel_core.c $(STUBS) $(HDRS)
	$(CC) $(CFLAGS) $(FW_INC) -o $@ test_main.c $(CORE)/panel_core.c

$(OUT)/test_ch422g: test_ch422g.c $(MAIN)/ch422g.c $(STUBS) $(HDRS)
	$(CC) $(CFLAGS) $(FW_INC) -o $@ test_ch422g.c

$(OUT)/test_display: test_display.c $(MAIN)/display.c $(STUBS) $(HDRS) $(LVGL)/lvgl.h
	$(CC) $(CFLAGS) $(FW_INC) -o $@ test_display.c

$(OUT)/test_ui_model: test_ui_model.c $(MAIN)/ui_model.c $(CORE)/panel_core.c $(STUBS) $(HDRS)
	$(CC) $(CFLAGS) $(FW_INC) -o $@ test_ui_model.c $(CORE)/panel_core.c

$(OUT)/test_gt911: test_gt911.c $(MAIN)/gt911.c $(STUBS) $(HDRS)
	$(CC) $(CFLAGS) $(FW_INC) -o $@ test_gt911.c

$(OUT)/test_touch: test_touch.c $(MAIN)/touch.c $(MAIN)/ui_model.c $(CORE)/panel_core.c $(STUBS) $(HDRS)
	$(CC) $(CFLAGS) $(FW_INC) -o $@ test_touch.c $(MAIN)/ui_model.c $(CORE)/panel_core.c

$(OUT)/test_loop_stats: test_loop_stats.c $(MAIN)/loop_stats.c $(STUBS) $(HDRS)
	$(CC) $(CFLAGS) $(FW_INC) -o $@ test_loop_stats.c

$(OUT)/test_temperature: test_temperature.c $(MAIN)/temperature.c $(CORE)/panel_core.c $(STUBS) $(HDRS)
	$(CC) $(CFLAGS) $(FW_INC) -o $@ test_temperature.c $(CORE)/panel_core.c -lm

# The screen rendered by the real LVGL, from the real UI model and panel core.
$(OUT)/test_ui: test_ui.c $(MAIN)/ui.c $(MAIN)/ui_draw.c $(MAIN)/ui_model.c $(CORE)/panel_core.c $(STUBS) $(HDRS) $(UI_FONT_OBJS) \
		$(OUT)/liblvgl.a
	$(CC) $(CFLAGS) $(FW_INC) -o $@ test_ui.c $(MAIN)/ui_draw.c $(MAIN)/ui_model.c $(CORE)/panel_core.c $(UI_FONT_OBJS) $(OUT)/liblvgl.a -lm

# The generated UI fonts (tools/gen_fonts.sh): data, built like LVGL.
$(OUT)/fonts/%.o: $(MAIN)/%.c lv_conf.h | $(LVGL)/lvgl.h
	@mkdir -p $(dir $@)
	$(CC) $(LVGL_CFLAGS) -c -o $@ $<

$(OUT)/liblvgl.a: $(LVGL)/lvgl.h $(LVGL_OBJS)
	$(AR) rcs $@ $(LVGL_OBJS)

$(OUT)/lvgl/%.o: $(LVGL)/src/%.c lv_conf.h | $(LVGL)/lvgl.h
	@mkdir -p $(dir $@)
	@$(CC) $(LVGL_CFLAGS) -c -o $@ $<

$(LVGL)/lvgl.h:
	@echo "LVGL not found in $(LVGL): run idf.py reconfigure (managed_components/) or make LVGL=<LVGL checkout>" >&2
	@exit 1

$(OUT)/test_rs485_idle: test_rs485_idle.c $(BOOT)/rs485_idle.c $(STUBS)
	$(CC) $(CFLAGS) -Istubs -o $@ test_rs485_idle.c

# make test CAPTURE=<tfbus capture log>: also replays a real bus capture through the panel.
.PHONY: test clean coverage preview
test: $(TESTS)
	$(OUT)/test_panel
	$(if $(CAPTURE),$(OUT)/test_panel "$(CAPTURE)")
	$(OUT)/test_png
	$(OUT)/test_icons
	$(OUT)/test_bus
	$(OUT)/test_main
	$(OUT)/test_ch422g
	$(OUT)/test_display
	$(OUT)/test_ui_model
	$(OUT)/test_ui
	$(OUT)/test_gt911
	$(OUT)/test_touch
	$(OUT)/test_temperature
	$(OUT)/test_loop_stats
	$(OUT)/test_rs485_idle

clean:
	rm -rf $(OUT) && mkdir -p $(OUT) # recreated: `make clean test` reuses the parse-time mkdir

# Line/branch coverage of the firmware sources (components/, main/, bootloader_components/): summary
# on stdout, $(OUT)/coverage/summary.md (Markdown table) and $(OUT)/coverage/coverage.json. Needs
# gcc/gcov, python3. FAIL_UNDER=<pct> fails the run when total line coverage is lower; VERBOSE=1
# lists the uncovered lines.
coverage:
	$(MAKE) clean
	$(MAKE) COVERAGE=1 test
	python3 coverage.py $(if $(FAIL_UNDER),--fail-under $(FAIL_UNDER)) $(if $(VERBOSE),--verbose)

# README screenshots: the screen rendered as test_ui renders it -> docs/screenshot_*.png (needs
# zlib).
DOCS := ../../docs
$(OUT)/preview: preview.c $(MAIN)/ui.c $(MAIN)/ui_draw.c $(MAIN)/ui_model.c $(CORE)/panel_core.c $(CORE)/png_icon.c \
		$(PUFF)/puff.c $(STUBS) $(HDRS) $(UI_FONT_OBJS) $(OUT)/liblvgl.a
	$(CC) $(CFLAGS) $(FW_INC) -I$(PUFF) -o $@ preview.c $(MAIN)/ui_draw.c $(MAIN)/ui_model.c $(CORE)/panel_core.c \
		$(CORE)/png_icon.c $(PUFF)/puff.c $(UI_FONT_OBJS) $(OUT)/liblvgl.a -lz -lm

preview: $(OUT)/preview
	mkdir -p $(DOCS)
	$(OUT)/preview $(DOCS)
