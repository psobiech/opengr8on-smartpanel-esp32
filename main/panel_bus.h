// TFBUS link of the panel: RS485 on UART1 (TX GPIO16, RX GPIO15, 115200 8N1) through the board's
// auto-direction SP3485, which drives the bus while TX is low (TX low: transistor S1 off, DE pulled
// high, DI tied to GND: the bus held at 0).
#pragma once

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "panel_core.h"

// Drive TX high (bus idle) until the UART takes the pin. The bootloader hook already did it; this
// covers a bootloader without the hook (the bootloader is not updated with the application).
void panel_bus_hold_idle(void);

// Install the UART and start the bus task. The task calls panel_rx() / panel_tick() with panel_lock
// held (every other panel_* call must hold it too) and sends the panel's replies TX_TURNAROUND_US
// after the request. Sets panel->transmit.
void panel_bus_start(panel_t *panel, SemaphoreHandle_t panel_lock);
