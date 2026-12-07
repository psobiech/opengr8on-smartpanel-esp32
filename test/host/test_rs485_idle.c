// Host test for the bootloader hook (bootloader_components/rs485_idle, included): RS485 TX (GPIO16)
// driven high, with the level set before the pin becomes a GPIO output so it never drives low.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../bootloader_components/rs485_idle/rs485_idle.c"

static int failures;
static char s_calls[256];

static void check(const char *name, int condition);

int main(void)
{
    bootloader_hooks_include(); // link anchor only: does nothing
    check("hooks include: no register access", s_calls[0] == '\0');

    bootloader_before_init();
    check("before init: GPIO16 output level set, then pad to GPIO, then GPIO output signal enabled",
          strcmp(s_calls, "write 0x60004008=0x00010000; pad 16; out 16 signal 256 inv 0 oen_inv 0; ") == 0);

    printf("\n%s (%d failures)\n", failures ? "FAILED" : "PASSED", failures);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}

static void check(const char *name, int condition)
{
    printf("%s %s\n", condition ? "ok  " : "FAIL", name);
    if (!condition) {
        failures++;
    }
}

// ---- fakes -----------------------------------------------------------------------------------

void host_reg_write(uint32_t register_address, uint32_t value)
{
    snprintf(s_calls + strlen(s_calls), sizeof s_calls - strlen(s_calls), "write 0x%08lx=0x%08lx; ",
             (unsigned long)register_address, (unsigned long)value);
}

void esp_rom_gpio_pad_select_gpio(uint32_t iopad_num)
{
    snprintf(s_calls + strlen(s_calls), sizeof s_calls - strlen(s_calls), "pad %lu; ", (unsigned long)iopad_num);
}

void esp_rom_gpio_connect_out_signal(uint32_t gpio_num, uint32_t signal_idx, bool out_inv, bool oen_inv)
{
    snprintf(s_calls + strlen(s_calls), sizeof s_calls - strlen(s_calls), "out %lu signal %lu inv %d oen_inv %d; ",
             (unsigned long)gpio_num, (unsigned long)signal_idx, out_inv, oen_inv);
}
