# SMART_PANEL_FM_4 logic (TFBUS framing, addressing, status replies, LED / OLED state). Copied from
# opengr8on-smartpanel-rp2350 core/ at c0e0987; ESP32-only code from here on (protocol fixes are
# ported between the two projects by hand). The button icons' PNG decoder (png_icon.c) from the same
# core/ at ac7602f, with its inflate (external/puff: puff.c from zlib's contrib, zlib licence).
idf_component_register(
    SRCS "panel_core.c" "png_icon.c" "../../external/puff/puff.c"
    INCLUDE_DIRS "."
    PRIV_INCLUDE_DIRS "../../external/puff"
)
