// Host tests for the button icon cache (main/icons.c, included: its state is static), ported from
// the RP2350 panel's test_icons.c. The card is a directory of the host (out/card, the PNG fixtures
// copied into its icons/), the decoder the real png_icon.c; the mount, the task and the lock are
// faked. Covered: start-up and its errors, the task (mount first, then one queued icon per
// turn), the missing card and its retry every ICONS_RETRY_US, the card lost (an open error other
// than a missing file, a read error), file name checks (the name comes from the CLU), file / decode
// errors, the negative ('~name'), the ids, eviction of icons not on screen, the 64-name table, the
// lock released on every path.
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define CARD_DIRECTORY "out/card"
#define ICONS_MOUNT_POINT CARD_DIRECTORY

#include "../../main/icons.c"

#define FAKE_LOCK ((SemaphoreHandle_t)0x10)

static int failures;

static int64_t s_now_us = 1000000;
static BaseType_t s_task_result = pdPASS;
static void (*s_created_task)(void *);
static const char *s_created_task_name;
static UBaseType_t s_created_task_priority;
static BaseType_t s_created_task_core;
static uint32_t s_created_task_stack;
static TickType_t s_last_delay;
static jmp_buf s_task_end;
static esp_err_t s_mount_result = ESP_OK;
static sdmmc_card_t s_fake_card;
static sdmmc_host_t s_mounted_host;
static sdmmc_slot_config_t s_mounted_slot;
static esp_vfs_fat_mount_config_t s_mount_config;
static char s_mount_path[32];
static int s_mounts;
static int s_unmounts;
static int s_lock_depth;
static bool s_wrong_lock;
static char s_logs[1024];

static void test_start(void);
static void test_task(void);
static void test_without_card(void);
static void test_load_and_cache(void);
static void test_file_names(void);
static void test_file_errors(void);
static void test_card_lost(void);
static void test_eviction(void);
static void test_name_table(void);
static void check(const char *name, int condition);
static void reset_cache(void);
static void add_file(const char *name, const uint8_t *data, size_t size);
static void add_fixture(const char *name, const char *fixture);
static void icon_path(char *path, size_t path_size, const char *name);
static const icon_t *find_after_load(const char *name);
static bool unlocked(void);

int main(void)
{
    if (system("rm -rf " CARD_DIRECTORY " && mkdir -p " CARD_DIRECTORY "/icons") != 0) {
        printf("FAIL cannot create " CARD_DIRECTORY "\n");
        return EXIT_FAILURE;
    }
    test_start();
    test_task();
    test_without_card();
    test_load_and_cache();
    test_file_names();
    test_file_errors();
    test_card_lost();
    test_eviction();
    test_name_table();

    printf("\n%s (%d failures)\n", failures ? "FAILED" : "PASSED", failures);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}

// ---- tests -----------------------------------------------------------------------------------

static void test_start(void)
{
    s_task_result = pdFAIL;
    check("start: task not created", icons_start() == ESP_ERR_NO_MEM);
    check("not started: no icon, nothing queued", icons_find("bulb_on") == NULL && find_entry("bulb_on") == NULL);
    s_task_result = pdPASS;

    check("start: ok", icons_start() == ESP_OK);
    check("start: task 'icons' on core 1, priority 1, 4 KB stack",
          s_created_task == icons_task && strcmp(s_created_task_name, "icons") == 0 && s_created_task_core == 1 &&
              s_created_task_priority == 1 && s_created_task_stack == 4096);
    check("start: nothing mounted yet (the task does it)", s_mounts == 0);
    check("empty name: no icon, nothing queued", icons_find("") == NULL && find_entry("") == NULL);
}

// The card mounted first, then a queued icon per turn, ICONS_POLL_MS apart.
static void test_task(void)
{
    s_mount_result = ESP_FAIL;
    s_logs[0] = '\0';
    icons_find("bulb_on");
    if (setjmp(s_task_end) == 0) {
        icons_task(NULL);
    }
    check("task: the card mounted first: SDMMC slot 1, 1-bit SD mode, CMD 11, CLK 12, D0 13, internal pull-ups",
          s_mounts == 1 && strcmp(s_mount_path, CARD_DIRECTORY) == 0 && s_mounted_host.slot == SDMMC_HOST_SLOT_1 &&
              s_mounted_slot.width == 1 && s_mounted_slot.cmd == 11 && s_mounted_slot.clk == 12 &&
              s_mounted_slot.d0 == 13 && (s_mounted_slot.flags & SDMMC_SLOT_FLAG_INTERNAL_PULLUP));
    check("task: no other pins (the default D1 is the touch INT), status checked, never formatted",
          s_mounted_slot.d1 == GPIO_NUM_NC && s_mounted_slot.d2 == GPIO_NUM_NC && s_mounted_slot.d3 == GPIO_NUM_NC &&
              s_mount_config.disk_status_check_enable && !s_mount_config.format_if_mount_failed &&
              s_mount_config.max_files == 1);
    check("task: no card logged, the queued icon failed without another mount, then 20 ms",
          strcmp(s_logs, "W icons: no SD card (ESP_FAIL): buttons show their labels only, tried again in 30 s\n"
                         "W icons: bulb_on: no SD card\n") == 0 &&
              find_entry("bulb_on")->state == ICON_FAILED && s_last_delay == 20);
    check("task: the lock released", unlocked());
    s_mount_result = ESP_OK;
}

static void test_without_card(void)
{
    load_next();
    check("nothing queued: no mount, no change", s_mounts == 1 && find_entry("bulb_on")->state == ICON_FAILED);
    add_fixture("bulb_on", "bulb_on.png");
    s_now_us += ICONS_RETRY_US - 1;
    check("failed icon: not retried before ICONS_RETRY_US",
          icons_find("bulb_on") == NULL && find_entry("bulb_on")->state == ICON_FAILED);
    s_now_us += 1;
    check("failed icon on screen: queued again after ICONS_RETRY_US",
          icons_find("bulb_on") == NULL && find_entry("bulb_on")->state == ICON_QUEUED);
    s_logs[0] = '\0';
    load_next();
    check("card inserted meanwhile: mounted on the retry, logged",
          s_mounts == 2 && s_card == &s_fake_card &&
              strstr(s_logs, "I icons: SD card mounted: button icons from out/card/icons/<name>.png\n") != NULL);
    const icon_t *icon = icons_find("bulb_on");
    check("card inserted meanwhile: the icon loads, logged",
          icon && icon->image.width == 64 && icon->image.height == 64 && icon->id != 0 &&
              strstr(s_logs, "I icons: out/card/icons/bulb_on.png: 64x64\n") != NULL);

    reset_cache();
    s_mount_result = ESP_ERR_TIMEOUT;
    s_card = NULL;
    s_mount_attempt_us = s_now_us - ICONS_RETRY_US;
    icons_find("bulb_on");
    load_next();
    check("still no card after ICONS_RETRY_US: mount tried again, icon failed",
          s_mounts == 3 && s_card == NULL && find_entry("bulb_on")->state == ICON_FAILED && unlocked());
    s_mount_result = ESP_OK;
}

static void test_load_and_cache(void)
{
    reset_cache();
    add_fixture("bulb_off", "bulb_off.png");
    icons_find("bulb_on");
    icons_find("bulb_off");
    load_next();
    check("one icon per turn", find_entry("bulb_on")->state == ICON_READY && find_entry("bulb_off")->state == ICON_QUEUED);
    load_next();
    const icon_t *bulb_on = icons_find("bulb_on");
    const icon_t *bulb_off = icons_find("bulb_off");
    check("both loaded, in their own places, each with its own id",
          bulb_on && bulb_off && bulb_on != bulb_off && bulb_on->id && bulb_off->id && bulb_on->id != bulb_off->id);
    add_fixture("bulb_off", "rgba8.png"); // changed on the card: the cached one stays (until a restart)
    check("cached: the same icon again", icons_find("bulb_off") == bulb_off && bulb_off->image.width == 64);
    add_fixture("bulb_off", "bulb_off.png");

    const icon_t *negative = find_after_load("~bulb_on");
    bool inverted = negative && negative != bulb_on && negative->id != bulb_on->id &&
                    negative->image.width == bulb_on->image.width;
    int opaque = 0;
    for (int i = 0; inverted && i < bulb_on->image.width * bulb_on->image.height; i++) {
        if (bulb_on->image.alphas[i] == 255) {
            opaque++;
            inverted = negative->image.alphas[i] == 255 &&
                       (uint16_t)(negative->image.colors[i] ^ bulb_on->image.colors[i]) == 0xffff;
        }
    }
    check("'~name': the same file as a negative (colours inverted, alpha kept), cached separately",
          inverted && opaque > 100);
    check("lock released", unlocked());
}

static void test_file_names(void)
{
    static const char *const k_bad_names[] = {"../secret", "dir/icon", "dir\\icon", "c:icon", ".hidden", "~",
                                              "star*",     "what?",    "quote\"",   "a<b",    "a|b",     "tab\tname"};
    reset_cache();
    for (size_t i = 0; i < sizeof k_bad_names / sizeof k_bad_names[0]; i++) {
        char message[64];
        snprintf(message, sizeof message, "not a file name, never opened: \"%s\"", k_bad_names[i]);
        s_logs[0] = '\0';
        char expected[64];
        snprintf(expected, sizeof expected, "W icons: \"%s\": not a file name\n", k_bad_names[i]);
        check(message, find_after_load(k_bad_names[i]) == NULL && find_entry(k_bad_names[i])->state == ICON_FAILED &&
                           strcmp(s_logs, expected) == 0);
    }
    check("a 16-character name is kept whole",
          find_after_load("bulb_on_16_chars") == NULL && find_entry("bulb_on_16_chars") != NULL);
}

static void test_file_errors(void)
{
    reset_cache();
    s_logs[0] = '\0';
    check("missing file: failed, the card stays mounted",
          find_after_load("absent") == NULL && s_card == &s_fake_card && s_unmounts == 0 &&
              strcmp(s_logs, "W icons: out/card/icons/absent.png: No such file or directory\n") == 0);
    static uint8_t large_file[WORK_BYTES + 1];
    add_file("large", large_file, sizeof large_file);
    static uint8_t exact_file[WORK_BYTES];
    add_file("exact", exact_file, sizeof exact_file);
    s_logs[0] = '\0';
    check("file larger than the work buffer: failed, the card stays mounted",
          find_after_load("large") == NULL && s_card == &s_fake_card &&
              strcmp(s_logs, "W icons: out/card/icons/large.png: file too large\n") == 0);
    s_logs[0] = '\0';
    check("file as large as the work buffer: read, not a PNG",
          find_after_load("exact") == NULL && strcmp(s_logs, "W icons: out/card/icons/exact.png: not a PNG file\n") == 0);
    static const uint8_t not_png[] = "GIF89a, not a PNG";
    add_file("gif", not_png, sizeof not_png);
    check("not a PNG: failed", find_after_load("gif") == NULL && find_entry("gif")->state == ICON_FAILED);
    add_fixture("interlaced", "interlaced.png");
    s_logs[0] = '\0';
    check("decode error: logged", find_after_load("interlaced") == NULL && strstr(s_logs, "interlaced.png: ") != NULL);
    bool place_free = true;
    for (int place = 0; place < ICON_PLACES; place++) {
        place_free &= !s_place_taken[place];
    }
    check("failed places are free again, the lock released", place_free && unlocked());
}

// An open error other than a missing file (here: the icons directory a file), a read error (here: a
// directory named like the icon): the card unmounted, mounted again on the next icon.
static void test_card_lost(void)
{
    reset_cache();
    mkdir(CARD_DIRECTORY "/icons/folder.png", 0755);
    s_logs[0] = '\0';
    check("read error: failed, unmounted",
          find_after_load("folder") == NULL && s_unmounts == 1 && s_card == NULL &&
              strcmp(s_logs, "W icons: out/card/icons/folder.png: read error\n") == 0);
    rmdir(CARD_DIRECTORY "/icons/folder.png");

    reset_cache();
    if (system("mv " CARD_DIRECTORY "/icons " CARD_DIRECTORY "/icons.away && touch " CARD_DIRECTORY "/icons") != 0) {
        check("card lost: icons directory replaced", false);
    }
    s_logs[0] = '\0';
    check("open error other than a missing file: failed, unmounted",
          find_after_load("bulb_on") == NULL && s_unmounts == 2 && s_card == NULL &&
              strcmp(s_logs, "W icons: out/card/icons/bulb_on.png: Not a directory\n") == 0);
    if (system("rm " CARD_DIRECTORY "/icons && mv " CARD_DIRECTORY "/icons.away " CARD_DIRECTORY "/icons") != 0) {
        check("card lost: icons directory restored", false);
    }
    s_now_us += ICONS_RETRY_US;
    int mounts_before = s_mounts;
    check("card back: mounted again, the icon loads", find_after_load("bulb_on") != NULL && s_mounts == mounts_before + 1);
}

static void test_eviction(void)
{
    char names[ICON_PLACES + 1][16];
    reset_cache();
    for (int i = 0; i <= ICON_PLACES; i++) {
        snprintf(names[i], sizeof names[i], "icon%d", i);
        add_fixture(names[i], "rgba8.png");
    }
    for (int i = 0; i < ICON_PLACES; i++) {
        find_after_load(names[i]);
    }
    bool all_loaded = true;
    for (int i = 0; i < ICON_PLACES; i++) {
        all_loaded &= icons_find(names[i]) != NULL;
    }
    check("24 icons fill the cache", all_loaded);
    icons_find(names[ICON_PLACES]);
    load_next();
    check("all on screen: one more waits in the queue", find_entry(names[ICON_PLACES])->state == ICON_QUEUED);
    s_now_us += ICON_IN_USE_US;
    for (int i = 1; i < ICON_PLACES; i++) { // icon0 left the screen
        icons_find(names[i]);
    }
    const icon_t *icon0 = icons_find(names[0]);
    uint32_t id_of_icon0 = icon0->id;
    s_now_us += ICON_IN_USE_US;
    for (int i = 1; i < ICON_PLACES; i++) {
        icons_find(names[i]);
    }
    const icon_t *last = find_after_load(names[ICON_PLACES]);
    check("the icon off screen gives its place, with a new id",
          last == icon0 && last->id != id_of_icon0 && find_entry(names[0]) == NULL);
    check("an evicted icon loads again when shown again",
          find_after_load(names[0]) == NULL && find_entry(names[0])->state == ICON_QUEUED);
    check("lock released", unlocked());
}

static void test_name_table(void)
{
    reset_cache();
    char name[16];
    for (int i = 0; i < ICON_NAMES; i++) {
        snprintf(name, sizeof name, "name%d", i);
        icons_find(name);
    }
    check("64 names on screen: a new name is not taken", icons_find("one_more") == NULL && find_entry("one_more") == NULL);
    s_now_us += ICON_IN_USE_US;
    find_entry("name0")->state = ICON_LOADING; // off screen, but being loaded: kept
    for (int i = 2; i < ICON_NAMES; i++) {    // name0 and name1 left the screen
        snprintf(name, sizeof name, "name%d", i);
        icons_find(name);
    }
    icons_find("one_more");
    check("a new name replaces the one off screen, not the one loading",
          find_entry("one_more") != NULL && find_entry("name1") == NULL && find_entry("name0") != NULL);
    check("lock released", unlocked());
}

// ---- helpers ---------------------------------------------------------------------------------

static void check(const char *name, int condition)
{
    printf("%s %s\n", condition ? "ok  " : "FAIL", name);
    failures += !condition;
}

// Empty cache, card mounted; the files stay.
static void reset_cache(void)
{
    memset(s_entries, 0, sizeof s_entries);
    memset(s_place_taken, 0, sizeof s_place_taken);
    s_card = &s_fake_card;
    s_now_us += 10 * ICONS_RETRY_US;
}

static void add_file(const char *name, const uint8_t *data, size_t size)
{
    char path[64];
    icon_path(path, sizeof path, name);
    FILE *stream = fopen(path, "wb");
    if (!stream || fwrite(data, 1, size, stream) != size) {
        printf("FAIL cannot write %s\n", path);
        exit(EXIT_FAILURE);
    }
    fclose(stream);
}

static void add_fixture(const char *name, const char *fixture)
{
    char path[64];
    snprintf(path, sizeof path, "fixtures/%s", fixture);
    FILE *stream = fopen(path, "rb");
    if (!stream) {
        printf("FAIL cannot open %s (run from test/host)\n", path);
        exit(EXIT_FAILURE);
    }
    static uint8_t contents[WORK_BYTES];
    size_t size = fread(contents, 1, sizeof contents, stream);
    fclose(stream);
    add_file(name, contents, size);
}

static void icon_path(char *path, size_t path_size, const char *name)
{
    snprintf(path, path_size, CARD_DIRECTORY "/icons/%s.png", name);
}

// Look the icon up, let the task load what is queued, look it up again.
static const icon_t *find_after_load(const char *name)
{
    icons_find(name);
    load_next();
    return icons_find(name);
}

static bool unlocked(void)
{
    return s_lock_depth == 0 && !s_wrong_lock;
}

// ---- fakes -----------------------------------------------------------------------------------

int64_t esp_timer_get_time(void)
{
    return s_now_us;
}

esp_err_t esp_vfs_fat_sdmmc_mount(const char *base_path, const sdmmc_host_t *host_config, const void *slot_config,
                                  const esp_vfs_fat_mount_config_t *mount_config, sdmmc_card_t **out_card)
{
    s_mounts++;
    snprintf(s_mount_path, sizeof s_mount_path, "%s", base_path);
    s_mounted_host = *host_config;
    s_mounted_slot = *(const sdmmc_slot_config_t *)slot_config;
    s_mount_config = *mount_config;
    *out_card = s_mount_result == ESP_OK ? &s_fake_card : NULL;
    return s_mount_result;
}

esp_err_t esp_vfs_fat_sdcard_unmount(const char *base_path, sdmmc_card_t *card)
{
    if (strcmp(base_path, CARD_DIRECTORY) == 0 && card == &s_fake_card) {
        s_unmounts++;
    }
    return ESP_OK;
}

SemaphoreHandle_t xSemaphoreCreateMutexStatic(StaticSemaphore_t *mutex_buffer)
{
    (void)mutex_buffer;
    return FAKE_LOCK;
}

BaseType_t xSemaphoreTake(SemaphoreHandle_t semaphore, TickType_t ticks_to_wait)
{
    if (semaphore != FAKE_LOCK || ticks_to_wait != portMAX_DELAY || s_lock_depth) {
        s_wrong_lock = true;
    }
    s_lock_depth++;
    return pdTRUE;
}

BaseType_t xSemaphoreGive(SemaphoreHandle_t semaphore)
{
    if (semaphore != FAKE_LOCK || s_lock_depth != 1) {
        s_wrong_lock = true;
    }
    s_lock_depth--;
    return pdTRUE;
}

BaseType_t xTaskCreatePinnedToCore(void (*task_function)(void *), const char *name, uint32_t stack_depth,
                                   void *parameters, UBaseType_t priority, TaskHandle_t *created_task,
                                   BaseType_t core_id)
{
    (void)parameters;
    (void)created_task;
    s_created_task = task_function;
    s_created_task_name = name;
    s_created_task_stack = stack_depth;
    s_created_task_priority = priority;
    s_created_task_core = core_id;
    return s_task_result;
}

void vTaskDelay(TickType_t ticks_to_delay)
{
    s_last_delay = ticks_to_delay;
    longjmp(s_task_end, 1);
}

// Appends while there is room: a full buffer (many loads logged between two resets) keeps what it has.
void host_log(char level, const char *tag, const char *format, ...)
{
    size_t used = strlen(s_logs);
    char line[256];
    int prefix_length = snprintf(line, sizeof line, "%c %s: ", level, tag);
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(line + prefix_length, sizeof line - (size_t)prefix_length, format, arguments);
    va_end(arguments);
    snprintf(s_logs + used, sizeof s_logs - used, "%s\n", line);
}
