// The RP2350 panel's icon cache (its src/icons.c) in a task of its own: the UI looks icons up
// (icons_find, under s_lock), the icon task mounts the card and loads the queued ones. A place's
// pixels are written by the task without the lock while the place is reserved (s_place_taken) and
// its entry ICON_LOADING: nobody else reads or reuses it then.
#include "icons.h"

#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/sdmmc_host.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sdmmc_cmd.h"

#ifndef ICONS_MOUNT_POINT
#define ICONS_MOUNT_POINT "/sdcard" // the host test points it at a directory of its own
#endif
#define ICON_PLACES         24          // decoded icons in PSRAM (12.3 KB each): the 8 on screen and more
#define ICON_NAMES          64          // names known: queued, loading, loaded or failed
#define WORK_BYTES          (48 * 1024) // a PNG file + its decoded rows (37 KB for a 96x96 RGBA image)
#define ICON_IN_USE_US      1000000ll   // looked up this recently: on screen, never replaced
#define ICONS_POLL_MS       20          // the task looks for a queued icon this often
#define ICONS_TASK_STACK    4096        // the inflate (puff) takes ~1.5 KB of it
#define ICONS_TASK_PRIORITY 1
#define ICONS_TASK_CORE     1 // core 0 runs the TFBUS task
// Card slot, wired for SPI (MOSI 11, SCK 12, MISO 13, CS on the CH422G's EXIO4) and driven in 1-bit
// SD mode by the SDMMC host (slot 1: any pins through the GPIO matrix): MOSI is CMD, MISO D0, CS D3,
// held high (main.c) so the card stays in SD mode. Why SD mode: as the RP2350 panel (SDIO), and
// its CS stays a plain level (the vendor demo's SPI mode needs it held low). Checked with an 8 GB
// card; a 32 GB card that works in the RP2350 panel answered in neither mode here (ESP_ERR_TIMEOUT).
#define CARD_CMD_GPIO GPIO_NUM_11
#define CARD_CLK_GPIO GPIO_NUM_12
#define CARD_D0_GPIO  GPIO_NUM_13

typedef enum { ICON_UNUSED = 0, ICON_QUEUED, ICON_LOADING, ICON_READY, ICON_FAILED } icon_state_t;

typedef struct {
    char name[17]; // as the CLU sent it ('~' prefix: negative)
    icon_state_t state;
    int8_t place;          // s_places index while ICON_READY
    int64_t last_used_us;  // last icons_find
    int64_t failed_us;     // ICON_FAILED since (queued again after ICONS_RETRY_US)
} icon_entry_t;

static const char *TAG = "icons";

static bool s_started;
static SemaphoreHandle_t s_lock; // the entries, s_place_taken, s_last_id
static StaticSemaphore_t s_lock_storage;
static icon_entry_t s_entries[ICON_NAMES];
static EXT_RAM_BSS_ATTR icon_t s_places[ICON_PLACES];
static bool s_place_taken[ICON_PLACES];
static uint32_t s_last_id;
// The icon task's own: the file and its decoded rows, the card
static EXT_RAM_BSS_ATTR uint8_t s_work[WORK_BYTES];
static sdmmc_card_t *s_card; // NULL: not mounted
static int64_t s_mount_attempt_us;

static void icons_task(void *argument);
static icon_entry_t *find_entry(const char *name);
static icon_entry_t *new_entry(int64_t now_us);
static void load_next(void);
static void finish(icon_entry_t *entry, int place, bool loaded, int64_t now_us);
static bool mount_card(int64_t now_us);
static int free_place(int64_t now_us);
static void forget(icon_entry_t *entry);
static bool load(const char *name, png_icon_t *image);
static bool valid_file_name(const char *file_name);
static void unmount_card(void);

esp_err_t icons_start(void)
{
    s_lock = xSemaphoreCreateMutexStatic(&s_lock_storage);
    BaseType_t created = xTaskCreatePinnedToCore(icons_task, "icons", ICONS_TASK_STACK, NULL, ICONS_TASK_PRIORITY,
                                                 NULL, ICONS_TASK_CORE);
    if (created != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    s_started = true;
    return ESP_OK;
}

const icon_t *icons_find(const char *name)
{
    if (!name[0] || !s_started) {
        return NULL;
    }
    int64_t now_us = esp_timer_get_time();
    xSemaphoreTake(s_lock, portMAX_DELAY);
    icon_entry_t *entry = find_entry(name);
    if (!entry) {
        entry = new_entry(now_us);
        if (entry) {
            snprintf(entry->name, sizeof entry->name, "%s", name);
            entry->state = ICON_QUEUED;
            entry->place = -1;
        }
    }
    const icon_t *icon = NULL;
    if (entry) {
        entry->last_used_us = now_us;
        if (entry->state == ICON_FAILED && now_us - entry->failed_us >= ICONS_RETRY_US) {
            entry->state = ICON_QUEUED; // still on screen: the card or the file may be there by now
        }
        icon = entry->state == ICON_READY ? &s_places[entry->place] : NULL;
    }
    xSemaphoreGive(s_lock);
    return icon;
}

// The card first (it may take a while without one): the boot does not wait for it.
static void icons_task(void *argument)
{
    (void)argument;
    mount_card(esp_timer_get_time());
    for (;;) {
        load_next();
        vTaskDelay(pdMS_TO_TICKS(ICONS_POLL_MS));
    }
}

static icon_entry_t *find_entry(const char *name)
{
    for (int i = 0; i < ICON_NAMES; i++) {
        if (s_entries[i].state != ICON_UNUSED && !strcmp(s_entries[i].name, name)) {
            return &s_entries[i];
        }
    }
    return NULL;
}

// An unused entry, else the least recently used one that is neither on screen nor loading
// (forgotten first). NULL: none.
static icon_entry_t *new_entry(int64_t now_us)
{
    icon_entry_t *oldest = NULL;
    for (int i = 0; i < ICON_NAMES; i++) {
        icon_entry_t *entry = &s_entries[i];
        if (entry->state == ICON_UNUSED) {
            return entry;
        }
        if (entry->state != ICON_LOADING && now_us - entry->last_used_us >= ICON_IN_USE_US &&
            (!oldest || entry->last_used_us < oldest->last_used_us)) {
            oldest = entry;
        }
    }
    if (oldest) {
        forget(oldest);
    }
    return oldest;
}

// One queued icon: the card mounted if it is not (at most every ICONS_RETRY_US), a cache place
// reserved, the file decoded into it outside the lock.
static void load_next(void)
{
    int64_t now_us = esp_timer_get_time();
    xSemaphoreTake(s_lock, portMAX_DELAY);
    icon_entry_t *entry = NULL;
    for (int i = 0; i < ICON_NAMES && !entry; i++) {
        entry = s_entries[i].state == ICON_QUEUED ? &s_entries[i] : NULL;
    }
    if (entry) {
        entry->state = ICON_LOADING; // its name and the place stay as they are meanwhile
    }
    xSemaphoreGive(s_lock);
    if (!entry) {
        return;
    }
    if (!s_card && (now_us - s_mount_attempt_us < ICONS_RETRY_US || !mount_card(now_us))) {
        ESP_LOGW(TAG, "%s: no SD card", entry->name);
        finish(entry, -1, false, now_us);
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    int place = free_place(now_us);
    if (place >= 0) {
        s_place_taken[place] = true;
    } else {
        entry->state = ICON_QUEUED; // every place holds an icon on screen: tried again on the next turn
    }
    xSemaphoreGive(s_lock);
    if (place >= 0) {
        finish(entry, place, load(entry->name, &s_places[place].image), now_us);
    }
}

// Loaded: ICON_READY in its place with a new id. Else ICON_FAILED, the place (if any) free again.
static void finish(icon_entry_t *entry, int place, bool loaded, int64_t now_us)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (loaded) {
        s_places[place].id = ++s_last_id;
        entry->place = (int8_t)place;
        entry->state = ICON_READY;
    } else {
        if (place >= 0) {
            s_place_taken[place] = false;
        }
        entry->failed_us = now_us;
        entry->state = ICON_FAILED;
    }
    xSemaphoreGive(s_lock);
}

static bool mount_card(int64_t now_us)
{
    s_mount_attempt_us = now_us;
    const sdmmc_host_t host = SDMMC_HOST_DEFAULT(); // slot 1, 20 MHz
    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = 1;
    slot.clk = CARD_CLK_GPIO;
    slot.cmd = CARD_CMD_GPIO;
    slot.d0 = CARD_D0_GPIO;
    slot.d1 = GPIO_NUM_NC; // the defaults are other boards' pins (D1: our touch INT)
    slot.d2 = GPIO_NUM_NC;
    slot.d3 = GPIO_NUM_NC;
    slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP; // CMD and D0 need pull-ups in SD mode
    const esp_vfs_fat_mount_config_t mount_config = {
        .format_if_mount_failed = false,
        .max_files = 1,
        .disk_status_check_enable = true, // a card pulled out fails the next open (unmounted, mounted again)
    };
    esp_err_t result = esp_vfs_fat_sdmmc_mount(ICONS_MOUNT_POINT, &host, &slot, &mount_config, &s_card);
    if (result != ESP_OK) {
        s_card = NULL;
        ESP_LOGW(TAG, "no SD card (%s): buttons show their labels only, tried again in %d s", esp_err_to_name(result),
                 (int)(ICONS_RETRY_US / 1000000));
        return false;
    }
    ESP_LOGI(TAG, "SD card mounted: button icons from " ICONS_MOUNT_POINT "/icons/<name>.png");
    return true;
}

// A free place, else the one of the least recently used icon not on screen (that name is
// forgotten: loaded again when it is shown again). -1: all on screen. With s_lock held.
static int free_place(int64_t now_us)
{
    for (int place = 0; place < ICON_PLACES; place++) {
        if (!s_place_taken[place]) {
            return place;
        }
    }
    icon_entry_t *oldest = NULL;
    for (int i = 0; i < ICON_NAMES; i++) {
        icon_entry_t *entry = &s_entries[i];
        if (entry->state == ICON_READY && now_us - entry->last_used_us >= ICON_IN_USE_US &&
            (!oldest || entry->last_used_us < oldest->last_used_us)) {
            oldest = entry;
        }
    }
    if (!oldest) {
        return -1;
    }
    int place = oldest->place;
    forget(oldest);
    return place;
}

static void forget(icon_entry_t *entry)
{
    if (entry->state == ICON_READY) {
        s_place_taken[entry->place] = false;
    }
    entry->state = ICON_UNUSED;
}

// The file into s_work, decoded into image. A failure is logged; an open error other than a missing
// file, or a read error, unmounts the card.
static bool load(const char *name, png_icon_t *image)
{
    bool negative = name[0] == '~';
    const char *file_name = name + negative;
    if (!valid_file_name(file_name)) {
        ESP_LOGW(TAG, "\"%s\": not a file name", name);
        return false;
    }
    char path[64];
    snprintf(path, sizeof path, ICONS_MOUNT_POINT "/icons/%s.png", file_name);
    FILE *file = fopen(path, "rb");
    if (!file) {
        int open_error = errno;
        ESP_LOGW(TAG, "%s: %s", path, strerror(open_error));
        if (open_error != ENOENT) {
            unmount_card();
        }
        return false;
    }
    size_t file_length = fread(s_work, 1, sizeof s_work, file);
    bool read_error = ferror(file);
    bool too_large = !read_error && file_length == sizeof s_work && fgetc(file) != EOF;
    fclose(file);
    if (read_error || too_large) {
        ESP_LOGW(TAG, "%s: %s", path, read_error ? "read error" : "file too large");
        if (read_error) {
            unmount_card();
        }
        return false;
    }
    png_icon_result_t decoded = png_icon_decode(s_work, file_length, sizeof s_work, negative, image);
    if (decoded != PNG_ICON_OK) {
        ESP_LOGW(TAG, "%s: %s", path, png_icon_result_text(decoded));
        return false;
    }
    ESP_LOGI(TAG, "%s: %ux%u%s", path, image->width, image->height, negative ? ", negative" : "");
    return true;
}

// The name comes from the CLU: a plain file name in /icons only, without the characters FAT rejects.
static bool valid_file_name(const char *file_name)
{
    if (!file_name[0] || file_name[0] == '.') {
        return false;
    }
    for (const char *character = file_name; *character; character++) {
        if (strchr("/\\:*?\"<>|", *character) || (unsigned char)*character < 0x20) {
            return false;
        }
    }
    return true;
}

// Card gone or failing: mounted again on the next attempt.
static void unmount_card(void)
{
    esp_vfs_fat_sdcard_unmount(ICONS_MOUNT_POINT, s_card);
    s_card = NULL;
}
