# Grenton SMART_PANEL_FM_4 emulator for the Waveshare ESP32-S3-Touch-LCD-4.3 (ESP-IDF v6.1.1).
#
#   idf.py build flash monitor
cmake_minimum_required(VERSION 3.22)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# Our options (main/Kconfig.panel) at the menuconfig root, every ESP-IDF / component option under
# "Advanced (ESP-IDF)", as in opengr8on-clu-esp32: IDF sources Kconfig.projbuild menus only after its
# own "Build type" menu, so wrap the IDF root Kconfig instead. IDF's own mainmenu line inside it
# only renames the title.
set(PANEL_ROOT_KCONFIG "${CMAKE_BINARY_DIR}/Kconfig.root")
file(WRITE "${PANEL_ROOT_KCONFIG}.tmp"
    "mainmenu \"OpenGr8on Smart Panel ESP32 Configuration\"\n"
    "source \"${CMAKE_CURRENT_LIST_DIR}/main/Kconfig.panel\"\n"
    "menu \"Advanced (ESP-IDF)\"\n"
    "source \"$ENV{IDF_PATH}/Kconfig\"\n"
    "endmenu\n")
configure_file("${PANEL_ROOT_KCONFIG}.tmp" "${PANEL_ROOT_KCONFIG}" COPYONLY) # rewrite only on change
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/main/Kconfig.panel")
idf_build_set_property(__ROOT_KCONFIG "${PANEL_ROOT_KCONFIG}")

project(opengr8on_smartpanel_esp32)

# CONFIG_LV_ATTRIBUTE_FAST_MEM_USE_IRAM: LVGL 9 puts IRAM_ATTR on both the declaration and the
# definition of its hot render functions, each gets its own .iram1.<counter> section and GCC
# rejects the second one (-Werror=attributes). The first one stays, so the function still lands
# in IRAM: silence the warning for LVGL only.
idf_component_get_property(lvgl_library lvgl__lvgl COMPONENT_LIB)
target_compile_options(${lvgl_library} PRIVATE -Wno-attributes)
