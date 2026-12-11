# Spleen on the H752-01

## Why 24 px appeared broken

The departures app uses [Adafruit GFX custom fonts](https://github.com/adafruit/Adafruit-GFX-Library/blob/1.13.0/src/Adafruit_GFX.cpp). Its drawing loop keeps a single bit counter from the first pixel of a glyph to the last. [Spleen's BDF source](https://github.com/fcambus/spleen/tree/5116f8eac7f65da2cfa169626ec43b5d041665fe) byte-aligns each input row.

The old converter copied the BDF row padding into the GFX output. A 12 × 24 glyph received 48 bytes (two bytes per row). GFX reads 288 consecutive bits, or 36 bytes. Padding in one row appears as pixels in the next. The 16 × 32 font has two whole bytes per row; the two layouts already agree. The map's station names take a separate path from BDF glyphs to baked pages.

The corrected departures converter in `T5S3-4.7-e-paper-PRO/tools/fonts/generate_spleen_gfx.py` packs continuous pixels and aligns each new glyph. Its regression test compares each source pixel of 95 ASCII glyphs in five generated fonts. The regenerated departures headers contain exactly the 24 px and 32 px bitmap bytes in the Pro's test card.

## Check the full drawing path

On boot the [Pro check](../firmware/atlas_pro/src/font_check.h) draws text through the installed Adafruit GFX code into a real native framebuffer. It compares with an independently prepared 1-bit [reference card](../examples/field-atlas/zurich-chur/font-probe.png). The card includes 24 and 32 px text at 1× and 2× and uses a non-byte-aligned starting X. On this ESP32-S3 both rotation 0 and rotation 3 had **zero differing pixels**. Scaling passed this framebuffer test too. Physical contrast and residual ink are a separate observation.

The on-device menu now uses this space for **Power off**. Read the two `FONT GFX` lines at startup to check the current firmware. Use the linked reference image to inspect the four rows.
