# SMART_PANEL_FM_4 logic (TFBUS framing, addressing, status replies, LED / OLED state). Copied from
# opengr8on-smartpanel-rp2350 core/ at c0e0987; ESP32-only code from here on (protocol fixes are
# ported between the two projects by hand).
idf_component_register(
    SRCS "panel_core.c"
    INCLUDE_DIRS "."
)
