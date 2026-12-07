// Stalls of the panel's periodic steps (the RP2350 panel's "loop" report): each task turn that keeps
// the panel responsive (bus turn, touch poll, UI refresh) reports its duration; the longest step is
// logged (tag "loop", every LOOP_REPORT_INTERVAL_US at most) when it took LOOP_STALL_REPORT_US or more.
#pragma once

#include <stdint.h>

#define LOOP_STALL_REPORT_US    20000
#define LOOP_REPORT_INTERVAL_US 5000000

// step_name: a string literal (kept, not copied). Any task, any core.
void loop_stats_step_done(const char *step_name, int64_t step_start_us);
