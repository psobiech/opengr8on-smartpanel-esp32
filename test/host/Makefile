CORE  := ../../components/panel_core
PROTO := ../../external/clu-esp32/components/clu_proto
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
HDRS := $(wildcard $(CORE)/*.h)

TESTS := $(addprefix $(OUT)/,test_panel)

# The CLU-side parser (clu_proto, from the clu-esp32 submodule) checks every frame the panel sends.
$(OUT)/test_panel: test_panel.c $(CORE)/panel_core.c $(PROTO)/tfbus_frame.c $(HDRS)
	$(CC) $(CFLAGS) -I$(CORE) -I$(PROTO)/include -o $@ $(filter %.c,$^)

# make test CAPTURE=<tfbus capture log>: also replays a real bus capture through the panel.
.PHONY: test clean coverage
test: $(TESTS)
	$(OUT)/test_panel
	$(if $(CAPTURE),$(OUT)/test_panel "$(CAPTURE)")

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
