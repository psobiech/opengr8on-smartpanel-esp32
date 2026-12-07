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
