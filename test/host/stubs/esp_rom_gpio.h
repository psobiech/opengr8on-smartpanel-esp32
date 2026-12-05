// Host stub: the ROM GPIO calls of bootloader_components/rs485_idle; the test defines them.
#pragma once
#include <stdbool.h>
#include <stdint.h>

void esp_rom_gpio_pad_select_gpio(uint32_t iopad_num);
void esp_rom_gpio_connect_out_signal(uint32_t gpio_num, uint32_t signal_idx, bool out_inv, bool oen_inv);
