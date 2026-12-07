idf_component_register(
    SRCS "main.c" "panel_bus.c" "ch422g.c" "display.c" "ui_model.c" "ui.c" "gt911.c" "touch.c" "temperature.c" "ui_font_montserrat_20.c" "ui_font_montserrat_28.c"
    INCLUDE_DIRS "."
    REQUIRES panel_core esp_driver_uart esp_driver_gpio esp_driver_i2c esp_driver_tsens esp_lcd esp_timer esp_hw_support esp_rom freertos log
)
