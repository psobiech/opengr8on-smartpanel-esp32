#!/bin/sh
# Regenerates the UI font (main/ui_font_noto_*.c) from fonts/NotoSans-Medium.ttf (SIL OFL 1.1,
# fonts/OFL.txt; the RP2350 panel's font) with lv_font_conv. The generated files are committed: the build does not run
# this. Glyphs: what ui_model_label() lets through (main/ui_model.c, font_has): ASCII, Latin-1 (with
# the degree sign) and the Polish letters; test_ui.c checks the two stay in step.
#
#   tools/gen_fonts.sh        (needs node / npx; downloads lv_font_conv once)
set -eu
cd "$(dirname "$0")/.."

ASCII=0x20-0x7E
LATIN1=0xA0-0xFF
POLISH=0x104-0x107,0x118-0x119,0x141-0x144,0x15A-0x15B,0x179-0x17C # Ą ą Ć ć Ę ę Ł ł Ń ń Ś ś Ź ź Ż ż

# Status line (main/ui.c), 19 px: the RP2350 panel's 15 px at its ~170 dpi is ~19 px at this
# screen's ~213 dpi; button labels 24 px, larger for reading at a distance
for size in 19 24; do
    npx --yes lv_font_conv@1.5.2 --no-compress --no-prefilter --bpp 4 --size "$size" \
        --font fonts/NotoSans-Medium.ttf -r "$ASCII,$LATIN1,$POLISH" \
        --format lvgl --lv-include lvgl.h --force-fast-kern-format \
        -o "main/ui_font_noto_$size.c" # the font's C name: the file name (ui_font_noto_$size)
done
