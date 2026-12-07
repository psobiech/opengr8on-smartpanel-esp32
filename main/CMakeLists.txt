idf_component_register(
    SRCS "main.c" "panel_bus.c" "ch422g.c" "display.c" "ui_model.c" "ui.c" "ui_draw.c" "gt911.c" "touch.c" "temperature.c" "loop_stats.c" "icons.c" "ui_font_noto_19.c" "ui_font_noto_24.c"
    INCLUDE_DIRS "."
    REQUIRES panel_core esp_driver_uart esp_driver_gpio esp_driver_i2c esp_driver_tsens esp_driver_sdmmc fatfs sdmmc esp_lcd esp_timer esp_hw_support esp_rom freertos log
)
