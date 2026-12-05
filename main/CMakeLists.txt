idf_component_register(
    SRCS "main.c" "panel_bus.c"
    INCLUDE_DIRS "."
    REQUIRES panel_core esp_driver_uart esp_driver_gpio esp_timer esp_hw_support esp_rom freertos log
)
