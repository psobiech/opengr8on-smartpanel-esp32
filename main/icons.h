// Button icons (PANEL_BUTTON IconA / IconB) from the SD card, as the RP2350 panel: /icons/<name>.png,
// "~name" the same file as a negative, decoded (png_icon.c: up to 96x96, shown at most 64x64) into a
// cache in PSRAM by the icon task (core 1), so neither the UI nor the bus ever waits for the card.
// The card (1-bit SD mode, FatFS, D3 held high by the CH422G) is mounted by the task when it starts and again
// at most every ICONS_RETRY_US while an icon on screen needs it; without a card the buttons show
// their labels only. A cached icon stays until its place is needed for another one, so a changed
// file shows after a restart.
#pragma once

#include <stdint.h>

#include "esp_err.h"
#include "png_icon.h"

// A missing card / a failed icon on screen: tried again this often
#define ICONS_RETRY_US 30000000ll

typedef struct {
    uint32_t id; // unique per load (never 0): a cache place reused for another icon gets a new one
    png_icon_t image;
} icon_t;

// The icon task (it mounts the card). An error leaves the buttons without icons.
esp_err_t icons_start(void);

// The cached icon for a CLU icon name. NULL for "", before icons_start() succeeded, while it is
// still loading and when the card, the file or its decoding failed. A name not seen before is
// queued for the icon task. Any task; the icon stays as it is while it is looked up at least every
// second (the UI does so every refresh): only an icon not looked up for a second is replaced.
const icon_t *icons_find(const char *name);
