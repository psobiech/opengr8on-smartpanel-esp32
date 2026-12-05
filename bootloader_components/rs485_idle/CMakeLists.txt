# Bootloader hook: RS485 TX high (bus idle) before anything else runs. ESP-IDF links the hook in
# (bootloader main forces the bootloader_hooks_include symbol).
idf_component_register(SRCS "rs485_idle.c" PRIV_REQUIRES esp_rom soc)
