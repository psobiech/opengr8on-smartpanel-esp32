// Host tests for the TFBUS link (main/panel_bus.c, included for its static functions) with the real
// panel core. The bus task runs against a scripted UART: every xQueueReceive() is one turn of the
// task (an event, or a tick of silence); when the script ends the task is left with longjmp().
#include <setjmp.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../main/panel_bus.c"

#define TICK_US          1000 // one FreeRTOS tick (CONFIG_FREERTOS_HZ 1000)
#define EVENT_DELAY_US   300  // an RX event: ~3 symbols of silence after the last byte
#define TEST_SERIAL      0x0f057b79u // SN of the panel in the RP2350 test_panel captures
#define FAKE_LOCK        ((SemaphoreHandle_t)0x10)
#define FAKE_EVENT_QUEUE ((QueueHandle_t)0x20)

// One entry of the UART script: an event (with the bytes it announces) or ticks of silence.
typedef struct {
    bool is_event;
    uart_event_type_t type;
    const char *hex;       // UART_DATA: bytes put in the driver buffer
    size_t announced_size; // UART_DATA: event size; 0 = the length of hex
    int silent_ticks;      // !is_event: turns without an event
} script_entry_t;

static int failures;

// ---- fake clock, lock, task ------------------------------------------------------------------
static int64_t s_now_us = 1000000;
static int64_t s_turn_start_us;
static int64_t s_panel_work_us; // time the turn spends with the panel lock held
static int s_lock_depth;
static uint32_t s_delayed_us;
static void (*s_created_task)(void *);
static const char *s_created_task_name;
static BaseType_t s_created_task_core;
static uint32_t s_created_task_stack;
static UBaseType_t s_created_task_priority;
static BaseType_t s_task_create_result = pdPASS;
static sigjmp_buf s_abort_jump;

// ---- fake UART -------------------------------------------------------------------------------
static int s_installed_uart, s_installed_rx_buffer, s_installed_tx_buffer, s_installed_queue_length;
static uart_config_t s_uart_config;
static int s_pin_tx, s_pin_rx, s_pin_rts, s_pin_cts;
static uint8_t s_rx_timeout_symbols;
static uint8_t s_rx_buffer[512];
static size_t s_rx_buffered, s_rx_read_offset;
static int s_reads, s_flushes, s_queue_resets;
static char s_written_hex[1024];
static int s_writes;
static int64_t s_last_write_after_turn_start_us;
static int s_write_lock_depth;

// ---- fake GPIO -------------------------------------------------------------------------------
static char s_gpio_calls[256];
static int s_rx_line_level = 1; // GPIO15 as gpio_get_level() reads it: idle high

// ---- script ----------------------------------------------------------------------------------
static const script_entry_t *s_script;
static size_t s_script_length, s_script_index;
static int s_silent_ticks_left;
static jmp_buf s_script_end;

// ---- log -------------------------------------------------------------------------------------
static char s_last_log[512];
static int s_logs;

// ---- loop stats: the longest step reported since the test cleared it -------------------------
static const char *s_longest_step_name;
static int64_t s_longest_step_us;

static void test_hold_idle(void);
static void test_start(panel_t *panel);
static void test_seek_reply_after_turnaround(panel_t *panel);
static void test_late_turn_replies_at_once(panel_t *panel);
static void test_discover_reply_from_tick(panel_t *panel);
static void test_long_burst_read_in_chunks(panel_t *panel);
static void test_short_read(panel_t *panel);
static void test_uart_errors(panel_t *panel);
static void test_tx_queue_full(void);
static void test_stats(panel_t *panel);
static void test_task_not_created(void);
static void on_abort(int signal_number);
static void run_bus(const script_entry_t *script, size_t script_length);
static void reset_uart(void);
static void check(const char *name, int condition);
static size_t unhex(uint8_t *out, const char *hex);

int main(void)
{
    static panel_t test_panel;
    panel_init(&test_panel, TEST_SERIAL);

    test_hold_idle();
    test_start(&test_panel);
    test_seek_reply_after_turnaround(&test_panel);
    test_late_turn_replies_at_once(&test_panel);
    test_discover_reply_from_tick(&test_panel);
    test_long_burst_read_in_chunks(&test_panel);
    test_short_read(&test_panel);
    test_uart_errors(&test_panel);
    test_tx_queue_full();
    test_stats(&test_panel);
    test_task_not_created();

    printf("\n%s (%d failures)\n", failures ? "FAILED" : "PASSED", failures);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}

static void test_hold_idle(void)
{
    panel_bus_hold_idle();
    check("hold idle: TX level high before the pin becomes an output",
          strcmp(s_gpio_calls, "level 16=1; config mask=0x10000 mode=output; ") == 0);
}

static void test_start(panel_t *panel)
{
    panel_bus_start(panel, FAKE_LOCK);
    check("start: transmit callback set", panel->transmit == on_transmit);
    check("start: UART1 driver, 512-byte RX buffer, no TX buffer, 16 events",
          s_installed_uart == 1 && s_installed_rx_buffer == 512 && s_installed_tx_buffer == 0 &&
              s_installed_queue_length == 16 && s_uart_events == FAKE_EVENT_QUEUE);
    check("start: 115200 8N1, no flow control",
          s_uart_config.baud_rate == 115200 && s_uart_config.data_bits == UART_DATA_8_BITS &&
              s_uart_config.parity == UART_PARITY_DISABLE && s_uart_config.stop_bits == UART_STOP_BITS_1 &&
              s_uart_config.flow_ctrl == UART_HW_FLOWCTRL_DISABLE);
    check("start: TX 16, RX 15 (schematic nets RS485_RXD / RS485_TXD), no RTS / CTS (auto-direction transceiver)",
          s_pin_tx == 16 && s_pin_rx == 15 && s_pin_rts == UART_PIN_NO_CHANGE && s_pin_cts == UART_PIN_NO_CHANGE);
    check("start: RX event after 3 symbols of silence", s_rx_timeout_symbols == 3);
    check("start: bus task 'tfbus' on core 0, below the top priority",
          s_created_task == bus_task && strcmp(s_created_task_name, "tfbus") == 0 && s_created_task_core == 0 &&
              s_created_task_stack == 4096 && s_created_task_priority == configMAX_PRIORITIES - 2);
}

static void test_seek_reply_after_turnaround(panel_t *panel)
{
    (void)panel;
    reset_uart();
    s_longest_step_us = 0;
    const script_entry_t script[] = {
        {.is_event = true, .type = UART_DATA, .hex = "aaff2a7f"}, // SEEK -> ACK
        {.silent_ticks = 2},
    };
    run_bus(script, 2);
    check("SEEK: ACK written once", s_writes == 1 && strcmp(s_written_hex, "aa0001ab ") == 0);
    check("SEEK: ACK 800 us after the RX event (busy-wait for the master's DE)",
          s_last_write_after_turn_start_us == 800 && s_delayed_us == 800);
    check("SEEK: the turn reported as step 'tfbus', the turnaround included",
          s_longest_step_name && strcmp(s_longest_step_name, "tfbus") == 0 && s_longest_step_us == 800);
    check("SEEK: written with the panel lock released", s_write_lock_depth == 0 && s_lock_depth == 0);
}

static void test_late_turn_replies_at_once(panel_t *panel)
{
    (void)panel;
    reset_uart();
    s_panel_work_us = 900; // the turn took longer than the turnaround
    s_longest_step_us = 0;
    const script_entry_t script[] = {
        {.is_event = true, .type = UART_DATA, .hex = "aaff2a7f"},
        {.silent_ticks = 2},
    };
    run_bus(script, 2);
    s_panel_work_us = 0;
    check("late turn: ACK written without a busy-wait",
          s_writes == 1 && s_delayed_us == 0 && s_last_write_after_turn_start_us == 900);
    check("late turn: the step lasted the panel work", s_longest_step_us == 900);
}

// DISCOVER while unaddressed: the reply is due in this SN's slot (~445 ms), sent from panel_tick()
// in a silent turn, and it waits out the turnaround from that turn as well.
static void test_discover_reply_from_tick(panel_t *panel)
{
    reset_uart();
    uint32_t discovered_before = panel->discovered;
    const script_entry_t script[] = {
        {.is_event = true, .type = UART_DATA, .hex = "aaff085d"},
        {.silent_ticks = 600},
    };
    run_bus(script, 2);
    check("DISCOVER: one reply, SN little-endian, hwType 3 fwType 3 fwApiVer 4",
          s_writes == 1 && strcmp(s_written_hex, "aa0008797b050f030304ae ") == 0 &&
              panel->discovered == discovered_before + 1);
    check("DISCOVER: 800 us after its turn", s_last_write_after_turn_start_us == 800);
}

// More bytes than the 64-byte read chunk: two reads, every byte reaches the core.
static void test_long_burst_read_in_chunks(panel_t *panel)
{
    reset_uart();
    uint32_t received_before = s_rx_bytes;
    uint32_t frames_before = panel->frames_rx;
    char hex[2 * 100 + 1] = "";
    for (int i = 0; i < 25; i++) {
        strcat(hex, "aaff2a7f"); // 25 SEEKs = 100 bytes
    }
    const script_entry_t script[] = {
        {.is_event = true, .type = UART_DATA, .hex = hex},
        {.silent_ticks = 2},
    };
    run_bus(script, 2);
    check("burst: read in 64 + 36 bytes", s_reads == 2 && s_rx_bytes - received_before == 100);
    check("burst: every frame parsed", panel->frames_rx - frames_before == 25);
    check("burst: 16 ACKs fit the 64-byte TX queue, the other 9 dropped",
          s_writes == 1 && strlen(s_written_hex) == 16 * 9 && s_tx_dropped == 9);
    s_tx_dropped = 0;
}

// The event announces more bytes than the driver hands out: the task stops reading.
static void test_short_read(panel_t *panel)
{
    (void)panel;
    reset_uart();
    uint32_t received_before = s_rx_bytes;
    const script_entry_t script[] = {
        {.is_event = true, .type = UART_DATA, .hex = "aaff2a7f", .announced_size = 10},
        {.silent_ticks = 1},
    };
    run_bus(script, 2);
    check("short read: the 4 buffered bytes taken, then no more reads",
          s_rx_bytes - received_before == 4 && s_reads == 2 && s_writes == 1);
}

static void test_uart_errors(panel_t *panel)
{
    (void)panel;
    reset_uart();
    uint32_t errors_before = s_rx_errors;
    const script_entry_t lost_bytes[] = {
        {.is_event = true, .type = UART_FIFO_OVF},
        {.is_event = true, .type = UART_BUFFER_FULL},
    };
    run_bus(lost_bytes, 2);
    check("FIFO / buffer overflow: counted, driver buffer and event queue flushed",
          s_rx_errors - errors_before == 2 && s_flushes == 2 && s_queue_resets == 2);

    reset_uart();
    const script_entry_t line_errors[] = {
        {.is_event = true, .type = UART_FRAME_ERR},
        {.is_event = true, .type = UART_PARITY_ERR},
        {.is_event = true, .type = UART_BREAK},
    };
    run_bus(line_errors, 3);
    check("frame / parity error, break: counted, nothing flushed",
          s_rx_errors - errors_before == 5 && s_flushes == 0 && s_queue_resets == 0);

    reset_uart();
    const script_entry_t other_event[] = {{.is_event = true, .type = UART_PATTERN_DET}};
    run_bus(other_event, 1);
    check("other events: ignored", s_rx_errors - errors_before == 5 && s_flushes == 0 && s_reads == 0);
}

static void test_tx_queue_full(void)
{
    uint8_t frame[40] = {0xaa};
    uint8_t taken[sizeof s_tx_queue];
    uint32_t frames_before = s_tx_frames;
    on_transmit(frame, sizeof frame, NULL);
    on_transmit(frame, sizeof frame, NULL); // 80 > 64: dropped
    on_transmit(frame, 24, NULL);           // exactly fills the queue
    check("TX queue: a frame that does not fit is dropped, the rest kept",
          s_tx_frames - frames_before == 2 && s_tx_dropped == 1 && s_tx_queue_length == 64);
    check("TX queue: taken whole, then empty", take_tx_queue(taken) == 64 && s_tx_queue_length == 0 &&
                                                   take_tx_queue(taken) == 0);
    s_tx_dropped = 0;
}

// Every STATS_INTERVAL_US, only while bytes arrive or the RX line was low; the last 8 bytes oldest
// first; the RX line sampled once per task turn.
static void test_stats(panel_t *panel)
{
    reset_uart();
    s_rx_bytes = 0;
    s_rx_errors = 1;
    s_rx_line_samples = 0;
    s_rx_line_low = 0;
    memset(s_rx_last, 0, sizeof s_rx_last);
    const script_entry_t script[] = {
        {.is_event = true, .type = UART_DATA, .hex = "aaff2a7f"},
        {.silent_ticks = 5000}, // 5 s
    };
    int logs_before = s_logs;
    run_bus(script, 2);
    char expected[256];
    snprintf(expected, sizeof expected,
             "I rs485: rx 4 bytes (1 errors), frames ok %lu bad %lu, polls %lu, tx %lu (dropped 0), addr 0, "
             "last rx 00 00 00 00 aa ff 2a 7f, rx line low 0 of ",
             (unsigned long)panel->frames_rx, (unsigned long)panel->frames_bad, (unsigned long)panel->polls,
             (unsigned long)s_tx_frames);
    // The sample count depends on the turn the 5 s fall in: checked exactly below
    check("stats: one line after 5 s",
          s_logs - logs_before == 1 && strncmp(s_last_log, expected, strlen(expected)) == 0 &&
              strstr(s_last_log, " samples") != NULL);

    logs_before = s_logs;
    print_stats();
    check("stats: nothing while no bytes arrive", s_logs == logs_before);

    const uint8_t ten_bytes[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    for (size_t i = 0; i < sizeof ten_bytes; i++) {
        s_rx_last[s_rx_bytes++ % sizeof s_rx_last] = ten_bytes[i];
    }
    print_stats();
    check("stats: the ring holds the last 8 bytes, oldest first",
          s_logs == logs_before + 1 && strstr(s_last_log, "rx 14 bytes") &&
              strstr(s_last_log, "last rx 03 04 05 06 07 08 09 0a"));

    // No UART bytes, but the line low on 3 turns: the signal is at the pin, the UART misses it.
    reset_uart();
    s_rx_line_samples = 0;
    s_rx_line_level = 0;
    const script_entry_t low_line[] = {{.silent_ticks = 3}};
    run_bus(low_line, 1);
    s_rx_line_level = 1;
    check("stats: the RX line sampled once per task turn", s_rx_line_samples == 3 && s_rx_line_low == 3);
    logs_before = s_logs;
    print_stats();
    check("stats: printed when only the RX line was low",
          s_logs == logs_before + 1 && strstr(s_last_log, "rx 14 bytes") &&
              strstr(s_last_log, "rx line low 3 of 3 samples"));
    print_stats();
    check("stats: then nothing while the line stays high", s_logs == logs_before + 1);
}

// Without the bus task the panel is deaf: logged, then abort() (a reboot on the target). Only
// globals are used across sigsetjmp() (s_panel: the panel test_start gave the bus).
static void test_task_not_created(void)
{
    s_task_create_result = pdFAIL;
    volatile bool aborted = false;
    signal(SIGABRT, on_abort);
    if (sigsetjmp(s_abort_jump, 1) == 0) {
        panel_bus_start(s_panel, FAKE_LOCK);
    } else {
        aborted = true;
    }
    signal(SIGABRT, SIG_DFL);
    s_task_create_result = pdPASS;
    check("task not created: logged, aborted", aborted && strcmp(s_last_log, "E rs485: bus task not created") == 0);
}

static void on_abort(int signal_number)
{
    (void)signal_number;
    siglongjmp(s_abort_jump, 1);
}

// Runs the bus task over the script; returns when the script is used up.
static void run_bus(const script_entry_t *script, size_t script_length)
{
    s_script = script;
    s_script_length = script_length;
    s_script_index = 0;
    s_silent_ticks_left = 0;
    if (setjmp(s_script_end) == 0) {
        s_created_task(NULL);
    }
    check("panel lock released at the end of every turn", s_lock_depth == 0);
}

static void reset_uart(void)
{
    s_rx_buffered = s_rx_read_offset = 0;
    s_reads = s_flushes = s_queue_resets = s_writes = 0;
    s_written_hex[0] = '\0';
    s_delayed_us = 0;
    s_last_write_after_turn_start_us = -1;
}

static void check(const char *name, int condition)
{
    printf("%s %s\n", condition ? "ok  " : "FAIL", name);
    if (!condition) {
        failures++;
    }
}

static size_t unhex(uint8_t *out, const char *hex)
{
    size_t count = 0;
    for (; hex[0] && hex[1]; hex += 2) {
        unsigned value;
        sscanf(hex, "%2x", &value);
        out[count++] = (uint8_t)value;
    }
    return count;
}

// ---- fakes -----------------------------------------------------------------------------------

BaseType_t xQueueReceive(QueueHandle_t queue, void *item, TickType_t ticks_to_wait)
{
    if (queue != FAKE_EVENT_QUEUE || ticks_to_wait != 1) {
        check("bus task waits one tick on the UART event queue", 0);
    }
    if (s_silent_ticks_left > 0) {
        s_silent_ticks_left--;
        s_now_us += TICK_US;
        s_turn_start_us = s_now_us;
        return pdFALSE;
    }
    if (s_script_index == s_script_length) {
        longjmp(s_script_end, 1);
    }
    const script_entry_t *entry = &s_script[s_script_index++];
    if (!entry->is_event) {
        s_silent_ticks_left = entry->silent_ticks - 1;
        s_now_us += TICK_US;
        s_turn_start_us = s_now_us;
        return pdFALSE;
    }
    uart_event_t *uart_event = item;
    memset(uart_event, 0, sizeof *uart_event);
    uart_event->type = entry->type;
    if (entry->hex) {
        size_t added = unhex(s_rx_buffer + s_rx_buffered, entry->hex);
        s_rx_buffered += added;
        uart_event->size = entry->announced_size ? entry->announced_size : added;
    }
    s_now_us += EVENT_DELAY_US;
    s_turn_start_us = s_now_us;
    return pdTRUE;
}

BaseType_t xQueueReset(QueueHandle_t queue)
{
    check("event queue reset", queue == FAKE_EVENT_QUEUE);
    s_queue_resets++;
    return pdPASS;
}

BaseType_t xSemaphoreTake(SemaphoreHandle_t semaphore, TickType_t ticks_to_wait)
{
    (void)ticks_to_wait;
    if (semaphore != FAKE_LOCK) {
        check("panel lock taken", 0);
    }
    s_lock_depth++;
    return pdTRUE;
}

BaseType_t xSemaphoreGive(SemaphoreHandle_t semaphore)
{
    (void)semaphore;
    s_lock_depth--;
    s_now_us += s_panel_work_us;
    return pdTRUE;
}

BaseType_t xTaskCreatePinnedToCore(void (*task_function)(void *), const char *name, uint32_t stack_depth,
                                   void *parameters, UBaseType_t priority, TaskHandle_t *created_task,
                                   BaseType_t core_id)
{
    (void)parameters;
    (void)created_task;
    s_created_task = task_function;
    s_created_task_name = name;
    s_created_task_stack = stack_depth;
    s_created_task_priority = priority;
    s_created_task_core = core_id;
    return s_task_create_result;
}

int64_t esp_timer_get_time(void)
{
    return s_now_us;
}

void esp_rom_delay_us(uint32_t us)
{
    s_delayed_us += us;
    s_now_us += us;
}

esp_err_t gpio_set_level(gpio_num_t gpio_num, uint32_t level)
{
    snprintf(s_gpio_calls + strlen(s_gpio_calls), sizeof s_gpio_calls - strlen(s_gpio_calls), "level %d=%lu; ",
             gpio_num, (unsigned long)level);
    return ESP_OK;
}

// The RX pin only: another pin reads high, so a wrong pin never counts as a low line.
int gpio_get_level(gpio_num_t gpio_num)
{
    return gpio_num == GPIO_NUM_15 ? s_rx_line_level : 1;
}

esp_err_t gpio_config(const gpio_config_t *gpio_configuration)
{
    snprintf(s_gpio_calls + strlen(s_gpio_calls), sizeof s_gpio_calls - strlen(s_gpio_calls),
             "config mask=0x%llx mode=%s; ", (unsigned long long)gpio_configuration->pin_bit_mask,
             gpio_configuration->mode == GPIO_MODE_OUTPUT ? "output" : "input");
    return ESP_OK;
}

esp_err_t uart_driver_install(uart_port_t uart_num, int rx_buffer_size, int tx_buffer_size, int queue_size,
                              QueueHandle_t *uart_queue, int intr_alloc_flags)
{
    (void)intr_alloc_flags;
    s_installed_uart = uart_num;
    s_installed_rx_buffer = rx_buffer_size;
    s_installed_tx_buffer = tx_buffer_size;
    s_installed_queue_length = queue_size;
    *uart_queue = FAKE_EVENT_QUEUE;
    return ESP_OK;
}

esp_err_t uart_param_config(uart_port_t uart_num, const uart_config_t *uart_config)
{
    (void)uart_num;
    s_uart_config = *uart_config;
    return ESP_OK;
}

esp_err_t uart_set_pin(uart_port_t uart_num, int tx_io_num, int rx_io_num, int rts_io_num, int cts_io_num)
{
    (void)uart_num;
    s_pin_tx = tx_io_num;
    s_pin_rx = rx_io_num;
    s_pin_rts = rts_io_num;
    s_pin_cts = cts_io_num;
    return ESP_OK;
}

esp_err_t uart_set_rx_timeout(uart_port_t uart_num, uint8_t tout_thresh)
{
    (void)uart_num;
    s_rx_timeout_symbols = tout_thresh;
    return ESP_OK;
}

esp_err_t uart_flush_input(uart_port_t uart_num)
{
    (void)uart_num;
    s_rx_buffered = s_rx_read_offset = 0;
    s_flushes++;
    return ESP_OK;
}

int uart_read_bytes(uart_port_t uart_num, void *buf, uint32_t length, TickType_t ticks_to_wait)
{
    (void)uart_num;
    if (ticks_to_wait != 0) {
        check("UART read does not block", 0);
    }
    s_reads++;
    size_t available = s_rx_buffered - s_rx_read_offset;
    size_t taken = length < available ? length : available;
    memcpy(buf, s_rx_buffer + s_rx_read_offset, taken);
    s_rx_read_offset += taken;
    return (int)taken;
}

int uart_write_bytes(uart_port_t uart_num, const void *src, size_t size)
{
    (void)uart_num;
    const uint8_t *bytes = src;
    size_t used = strlen(s_written_hex);
    for (size_t i = 0; i < size && used + 3 < sizeof s_written_hex; i++) {
        used += (size_t)snprintf(s_written_hex + used, sizeof s_written_hex - used, "%02x", bytes[i]);
        // a space after each frame (every frame the core sends starts with 0xaa)
        if (i + 1 == size || bytes[i + 1] == 0xaa) {
            used += (size_t)snprintf(s_written_hex + used, sizeof s_written_hex - used, " ");
        }
    }
    s_writes++;
    s_write_lock_depth = s_lock_depth;
    s_last_write_after_turn_start_us = s_now_us - s_turn_start_us;
    return (int)size;
}

void loop_stats_step_done(const char *step_name, int64_t step_start_us)
{
    if (s_now_us - step_start_us > s_longest_step_us) {
        s_longest_step_us = s_now_us - step_start_us;
        s_longest_step_name = step_name;
    }
}

void host_log(char level, const char *tag, const char *format, ...)
{
    int prefix_length = snprintf(s_last_log, sizeof s_last_log, "%c %s: ", level, tag);
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(s_last_log + prefix_length, sizeof s_last_log - (size_t)prefix_length, format, arguments);
    va_end(arguments);
    s_logs++;
}
