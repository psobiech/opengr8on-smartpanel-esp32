// RS485 TX high as the first thing the bootloader does.
//
// The board's SP3485 switches direction by itself: it drives the bus while TX is low. After reset
// the pin is an undriven input, so until the application's UART takes it (ROM loader, bootloader,
// PSRAM init: ~0.3 s) the bus can be jammed, and real Grenton modules drop their address on that.
// The pin keeps this state into the application (main/panel_bus.c drives it again, then hands it to
// the UART, which idles high).
#include <stdbool.h>
#include <stdint.h>

#include "esp_rom_gpio.h"
#include "soc/gpio_reg.h"
#include "soc/gpio_sig_map.h"
#include "soc/soc.h"

#define RS485_TX_GPIO 16 // same pin as RS485_TX_GPIO in main/panel_bus.c (net "RS485_RXD" on the schematic)

// Referenced by the bootloader link (-u bootloader_hooks_include): pulls this file in.
void bootloader_hooks_include(void)
{
}

// Runs before the bootloader's own init (no BSS, no flash): registers and ROM functions only.
void bootloader_before_init(void)
{
    REG_WRITE(GPIO_OUT_W1TS_REG, 1u << RS485_TX_GPIO); // level first, so enabling the output never drives low
    esp_rom_gpio_pad_select_gpio(RS485_TX_GPIO);
    esp_rom_gpio_connect_out_signal(RS485_TX_GPIO, SIG_GPIO_OUT_IDX, false, false); // GPIO output, enabled
}
