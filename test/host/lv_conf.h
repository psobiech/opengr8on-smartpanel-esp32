// LVGL configuration of the host tests: the firmware's (LVGL Kconfig, sdkconfig.defaults) where the
// UI depends on it, every other option at LVGL's default (lv_conf_internal.h fills them in), RGB565
// colour format included.
#ifndef LV_CONF_H
#define LV_CONF_H

#include <stdlib.h> // abort()

// Fonts of main/ui.c: CONFIG_LV_FONT_MONTSERRAT_20 / _28 in sdkconfig.defaults
#define LV_FONT_MONTSERRAT_20 1
#define LV_FONT_MONTSERRAT_28 1

// LVGL's own heap: twice the firmware's 64 KB, for the 64-bit pointers of the host
#define LV_MEM_SIZE (128 * 1024)

// A failed LVGL assertion aborts the test instead of hanging in a loop
#define LV_ASSERT_HANDLER abort();

#endif
