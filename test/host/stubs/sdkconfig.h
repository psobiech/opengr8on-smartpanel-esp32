// Host stub: the Kconfig values the host-tested sources read. A test may define any of them first
// (e.g. bound to a variable, to cover several configurations in one binary).
#pragma once
#ifndef CONFIG_FREERTOS_HZ
#define CONFIG_FREERTOS_HZ 1000
#endif
#ifndef CONFIG_PANEL_SN
#define CONFIG_PANEL_SN 0x0
#endif
#ifndef CONFIG_PANEL_TOUCH_LEVEL
#define CONFIG_PANEL_TOUCH_LEVEL 60
#endif
#ifndef CONFIG_PANEL_TOUCH_LEAVE_LEVEL
#define CONFIG_PANEL_TOUCH_LEAVE_LEVEL 40
#endif
#ifndef CONFIG_PANEL_PALM_SIZE
#define CONFIG_PANEL_PALM_SIZE 165
#endif
#ifndef CONFIG_PANEL_PALM_BY_CONTACTS
#define CONFIG_PANEL_PALM_BY_CONTACTS 1
#endif
#ifndef CONFIG_PANEL_PALM_CONTACTS
#define CONFIG_PANEL_PALM_CONTACTS 3
#endif
#ifndef CONFIG_PANEL_DISPLAY_DIM_PERCENT
#define CONFIG_PANEL_DISPLAY_DIM_PERCENT 60
#endif
#ifndef CONFIG_PANEL_DISPLAY_BLANK
#define CONFIG_PANEL_DISPLAY_BLANK 1
#endif
#ifndef CONFIG_PANEL_DISPLAY_BLANK_AFTER_S
#define CONFIG_PANEL_DISPLAY_BLANK_AFTER_S 10
#endif
#ifndef CONFIG_PANEL_TEMPERATURE_OFFSET_DECI
#define CONFIG_PANEL_TEMPERATURE_OFFSET_DECI 0
#endif
