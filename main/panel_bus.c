// TFBUS link: one task owns the UART. Each turn it waits up to one tick for a UART event, feeds the
// received bytes to panel_rx(), runs panel_tick(), and sends what the panel queued (on_transmit)
// TX_TURNAROUND_US after the request. All panel calls hold the panel lock; the replies go out after
// it is released.
#include "panel_bus.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "loop_stats.h"
#include "sdkconfig.h"

#define RS485_UART              UART_NUM_1
// Waveshare names the nets from the transceiver's side (schematic, SP3485 U7): "RS485_RXD" (IO16)
// drives DE/RE through transistor S1 (DI is tied to GND) and is our TX; "RS485_TXD" (IO15) comes
// from RO through R64 and is our RX.
#define RS485_TX_GPIO           GPIO_NUM_16 // same pin in bootloader_components/rs485_idle
#define RS485_RX_GPIO           GPIO_NUM_15
#define RS485_BAUD              115200
#define RX_BUFFER_BYTES         512 // driver ring buffer (must exceed the 128-byte hardware FIFO)
#define RX_TIMEOUT_SYMBOLS      3   // RX event after ~3 byte times of silence: a frame end (~260 us)
#define UART_EVENT_QUEUE_LENGTH 16
// Replies leave TX_TURNAROUND_US after the request: the master needs time to release its driver
// (DE). The RP2350 panel answering ~300 us after the last byte collided with the ESP32 CLU, which
// lost the first bytes of every reply. Counted from the RX event, itself RX_TIMEOUT_SYMBOLS after
// the last byte.
#define TX_TURNAROUND_US        800
#define STATS_INTERVAL_US       5000000
#define BUS_TASK_STACK_BYTES    4096
#define BUS_TASK_PRIORITY       (configMAX_PRIORITIES - 2)
#define BUS_TASK_CORE           0 // core 1 is left for the display (TODO.md step 2)

// The task waits one tick per turn: panel_tick() needs >= 1 ms resolution (PANEL_GAP_US, DISCOVER slots).
_Static_assert(CONFIG_FREERTOS_HZ >= 1000, "the TFBUS task needs a tick of 1 ms or less (CONFIG_FREERTOS_HZ)");

static const char *TAG = "rs485";

static panel_t *s_panel;
static SemaphoreHandle_t s_panel_lock;
static QueueHandle_t s_uart_events;

// Frames the panel queued (on_transmit, called with the panel lock held), sent by the bus task.
static uint8_t s_tx_queue[64];
static size_t s_tx_queue_length;

// Diagnostics, printed every STATS_INTERVAL_US while bytes arrive or the RX line is seen low
static uint32_t s_rx_bytes, s_rx_errors, s_tx_frames, s_tx_dropped;
static uint8_t s_rx_last[8];
// RX line level read once per task turn, beside the UART: low samples without UART bytes mean the
// signal reaches the pin but not the UART; none while the CLU sends mean no signal at the pin (wiring,
// A/B, transceiver). Idle is high; always low: A/B swapped or the bus not biased.
static uint32_t s_rx_line_samples, s_rx_line_low;

static void bus_task(void *argument);
static void handle_uart_event(const uart_event_t *uart_event, int64_t now_us);
static void receive_bytes(size_t pending_bytes, int64_t now_us);
static size_t take_tx_queue(uint8_t *destination);
static void send_reply(const uint8_t *reply, size_t reply_length, int64_t request_us);
static void print_stats(void);
static void on_transmit(const uint8_t *frame, size_t frame_length, void *context);

void panel_bus_hold_idle(void)
{
    gpio_set_level(RS485_TX_GPIO, 1); // level first, so enabling the output never drives low
    const gpio_config_t tx_config = {.pin_bit_mask = 1ULL << RS485_TX_GPIO, .mode = GPIO_MODE_OUTPUT};
    ESP_ERROR_CHECK(gpio_config(&tx_config));
}

void panel_bus_start(panel_t *panel, SemaphoreHandle_t panel_lock)
{
    s_panel = panel;
    s_panel_lock = panel_lock;
    panel->transmit = on_transmit; // before the task starts: nothing else runs the panel yet

    const uart_config_t uart_config = {
        .baud_rate = RS485_BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    ESP_ERROR_CHECK(uart_driver_install(RS485_UART, RX_BUFFER_BYTES, 0, UART_EVENT_QUEUE_LENGTH, &s_uart_events, 0));
    ESP_ERROR_CHECK(uart_param_config(RS485_UART, &uart_config));
    // Plain UART mode: the transceiver switches direction itself (no DE pin). Our own frames may come
    // back as echo; the core ignores them (destination 0x00, a module reply).
    ESP_ERROR_CHECK(uart_set_pin(RS485_UART, RS485_TX_GPIO, RS485_RX_GPIO, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
    ESP_ERROR_CHECK(uart_set_rx_timeout(RS485_UART, RX_TIMEOUT_SYMBOLS));
    ESP_LOGI(TAG, "RS485 on UART%d tx=%d rx=%d @%d", RS485_UART, RS485_TX_GPIO, RS485_RX_GPIO, RS485_BAUD);

    BaseType_t created = xTaskCreatePinnedToCore(bus_task, "tfbus", BUS_TASK_STACK_BYTES, NULL, BUS_TASK_PRIORITY,
                                                 NULL, BUS_TASK_CORE);
    if (created != pdPASS) {
        ESP_LOGE(TAG, "bus task not created");
        abort();
    }
}

static void bus_task(void *argument)
{
    (void)argument;
    int64_t next_stats_us = esp_timer_get_time() + STATS_INTERVAL_US;
    for (;;) {
        uart_event_t uart_event;
        bool has_event = xQueueReceive(s_uart_events, &uart_event, 1) == pdTRUE; // one tick
        int64_t now_us = esp_timer_get_time();
        uint8_t reply[sizeof s_tx_queue];
        s_rx_line_samples++;
        s_rx_line_low += gpio_get_level(RS485_RX_GPIO) == 0;

        xSemaphoreTake(s_panel_lock, portMAX_DELAY);
        if (has_event) {
            handle_uart_event(&uart_event, now_us);
        }
        panel_tick(s_panel, (uint64_t)now_us);
        size_t reply_length = take_tx_queue(reply);
        xSemaphoreGive(s_panel_lock);

        if (reply_length) {
            send_reply(reply, reply_length, now_us);
        }
        loop_stats_step_done("tfbus", now_us); // the lock wait, panel work and turnaround
        if (now_us >= next_stats_us) {
            next_stats_us = now_us + STATS_INTERVAL_US;
            print_stats();
        }
    }
}

static void handle_uart_event(const uart_event_t *uart_event, int64_t now_us)
{
    switch (uart_event->type) {
    case UART_DATA:
        receive_bytes(uart_event->size, now_us);
        break;
    case UART_FIFO_OVF:
    case UART_BUFFER_FULL: // bytes lost: drop what is buffered (the torn frame fails its XOR check anyway)
        s_rx_errors++;
        uart_flush_input(RS485_UART);
        xQueueReset(s_uart_events);
        break;
    case UART_FRAME_ERR:
    case UART_PARITY_ERR:
    case UART_BREAK: // wrong baud rate, A/B swapped, noise
        s_rx_errors++;
        break;
    default:
        break;
    }
}

static void receive_bytes(size_t pending_bytes, int64_t now_us)
{
    uint8_t chunk[64];
    while (pending_bytes > 0) {
        size_t wanted_bytes = pending_bytes < sizeof chunk ? pending_bytes : sizeof chunk;
        int read_length = uart_read_bytes(RS485_UART, chunk, wanted_bytes, 0);
        if (read_length <= 0) {
            return;
        }
        for (int i = 0; i < read_length; i++) {
            s_rx_last[s_rx_bytes++ % sizeof s_rx_last] = chunk[i];
        }
        panel_rx(s_panel, chunk, (size_t)read_length, (uint64_t)now_us);
        pending_bytes -= (size_t)read_length;
    }
}

// Panel lock held.
static size_t take_tx_queue(uint8_t *destination)
{
    size_t queued_length = s_tx_queue_length;
    memcpy(destination, s_tx_queue, queued_length);
    s_tx_queue_length = 0;
    return queued_length;
}

// Busy-waits the rest of the turnaround (< TX_TURNAROUND_US): a tick is too coarse, and the bytes
// arriving meanwhile wait in the driver's buffer. Without a TX buffer uart_write_bytes() returns
// once the frame is in the 128-byte hardware FIFO.
static void send_reply(const uint8_t *reply, size_t reply_length, int64_t request_us)
{
    int64_t wait_us = request_us + TX_TURNAROUND_US - esp_timer_get_time();
    if (wait_us > 0) {
        esp_rom_delay_us((uint32_t)wait_us);
    }
    uart_write_bytes(RS485_UART, reply, reply_length);
}

// Only while new bytes arrived or the RX line was seen low. The panel counters read here are written
// by this task only.
static void print_stats(void)
{
    static uint32_t reported_rx_bytes = UINT32_MAX;
    static uint32_t reported_rx_line_low = UINT32_MAX;
    if (s_rx_bytes == reported_rx_bytes && s_rx_line_low == reported_rx_line_low) {
        return;
    }
    reported_rx_bytes = s_rx_bytes;
    reported_rx_line_low = s_rx_line_low;
    uint8_t last_rx[sizeof s_rx_last];
    for (size_t i = 0; i < sizeof last_rx; i++) {
        last_rx[i] = s_rx_last[(s_rx_bytes + i) % sizeof s_rx_last];
    }
    ESP_LOGI(TAG,
             "rx %lu bytes (%lu errors), frames ok %lu bad %lu, polls %lu, tx %lu (dropped %lu), addr %u, "
             "last rx %02x %02x %02x %02x %02x %02x %02x %02x, rx line low %lu of %lu samples",
             (unsigned long)s_rx_bytes, (unsigned long)s_rx_errors, (unsigned long)s_panel->frames_rx,
             (unsigned long)s_panel->frames_bad, (unsigned long)s_panel->polls, (unsigned long)s_tx_frames,
             (unsigned long)s_tx_dropped, s_panel->address, last_rx[0], last_rx[1], last_rx[2], last_rx[3],
             last_rx[4], last_rx[5], last_rx[6], last_rx[7], (unsigned long)s_rx_line_low,
             (unsigned long)s_rx_line_samples);
}

// Core transmit callback: called from panel_rx() / panel_tick(), panel lock held.
static void on_transmit(const uint8_t *frame, size_t frame_length, void *context)
{
    (void)context;
    if (s_tx_queue_length + frame_length > sizeof s_tx_queue) {
        s_tx_dropped++;
        return;
    }
    memcpy(s_tx_queue + s_tx_queue_length, frame, frame_length);
    s_tx_queue_length += frame_length;
    s_tx_frames++;
}
