// Host tests for the step stall report (main/loop_stats.c, included for its state) on a fake clock:
// each step ends at the clock's time; the log lines are kept.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../main/loop_stats.c"

#define MS 1000

static int failures;

int host_critical_depth;
static int64_t s_now_us = 1000 * MS;
static char s_logs[512];
static int s_critical_depth_at_log = -1;

static void test_first_step_opens_window(void);
static void test_longest_step_reported(void);
static void test_window_restarts_after_report(void);
static void test_threshold(void);
static void test_closing_step_counts(void);
static void step(const char *step_name, int64_t duration_us);
static void idle(int64_t duration_us);
static void check(const char *name, int condition);

int main(void)
{
    test_first_step_opens_window();
    test_longest_step_reported();
    test_window_restarts_after_report();
    test_threshold();
    test_closing_step_counts();

    printf("\n%s (%d failures)\n", failures ? "FAILED" : "PASSED", failures);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}

static void test_first_step_opens_window(void)
{
    step("tfbus", 1 * MS);
    check("first step: short, nothing logged; the next report 5 s later",
          s_logs[0] == '\0' && s_next_report_us == s_now_us + LOOP_REPORT_INTERVAL_US && s_longest_step_us == 0);
    check("first step: spinlock released", host_critical_depth == 0);
}

// Steps of several tasks in one window: the longest is logged once, by the first step after it.
static void test_longest_step_reported(void)
{
    s_logs[0] = '\0';
    step("tfbus", 5 * MS);
    step("ui", 30 * MS);
    step("touch", 25 * MS);
    check("window open: nothing logged yet", s_logs[0] == '\0');
    idle(LOOP_REPORT_INTERVAL_US);
    step("tfbus", 1 * MS);
    check("window closed: the longest step logged", strcmp(s_logs, "W loop: longest step in the last 5 s: ui, 30 ms\n") == 0);
    check("logged after the spinlock is released", s_critical_depth_at_log == 0 && host_critical_depth == 0);
}

static void test_window_restarts_after_report(void)
{
    s_logs[0] = '\0';
    step("tfbus", 2 * MS);
    idle(LOOP_REPORT_INTERVAL_US);
    step("touch", 1 * MS);
    check("next window: only short steps, the 30 ms not reported again", s_logs[0] == '\0');
}

// LOOP_STALL_REPORT_US itself is a stall; 1 us less is not.
static void test_threshold(void)
{
    s_logs[0] = '\0';
    step("ui", LOOP_STALL_REPORT_US - 1);
    idle(LOOP_REPORT_INTERVAL_US);
    step("tfbus", 0);
    check("threshold: 19.999 ms not reported", s_logs[0] == '\0');
    step("touch", LOOP_STALL_REPORT_US);
    idle(LOOP_REPORT_INTERVAL_US);
    step("tfbus", 0);
    check("threshold: 20 ms reported", strcmp(s_logs, "W loop: longest step in the last 5 s: touch, 20 ms\n") == 0);
}

// A long step ending past the window closes it and is reported at once.
static void test_closing_step_counts(void)
{
    s_logs[0] = '\0';
    idle(LOOP_REPORT_INTERVAL_US - 10 * MS);
    step("ui", 120 * MS);
    check("closing step: reported in the window it closes",
          strcmp(s_logs, "W loop: longest step in the last 5 s: ui, 120 ms\n") == 0 && s_longest_step_us == 0);
}

static void step(const char *step_name, int64_t duration_us)
{
    s_now_us += duration_us;
    loop_stats_step_done(step_name, s_now_us - duration_us);
}

static void idle(int64_t duration_us)
{
    s_now_us += duration_us;
}

static void check(const char *name, int condition)
{
    printf("%s %s\n", condition ? "ok  " : "FAIL", name);
    if (!condition) {
        failures++;
    }
}

// ---- fakes -----------------------------------------------------------------------------------

int64_t esp_timer_get_time(void)
{
    return s_now_us;
}

void host_log(char level, const char *tag, const char *format, ...)
{
    s_critical_depth_at_log = host_critical_depth;
    size_t used = strlen(s_logs);
    used += (size_t)snprintf(s_logs + used, sizeof s_logs - used, "%c %s: ", level, tag);
    va_list arguments;
    va_start(arguments, format);
    used += (size_t)vsnprintf(s_logs + used, sizeof s_logs - used, format, arguments);
    va_end(arguments);
    snprintf(s_logs + used, sizeof s_logs - used, "\n");
}
