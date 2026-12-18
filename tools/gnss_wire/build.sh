#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Build the small RAM probe with the S3 SDK and the Espressif RAM linker script.
set -eu
out=$(realpath -m "$1"); mkdir -p "$out"; here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
packages=${PLATFORMIO_PACKAGES_DIR:-$HOME/.platformio/packages}; sdk=$packages/framework-arduinoespressif32/tools/sdk/esp32s3
stub=$packages/tool-esptoolpy/flasher_stub; cc=$packages/toolchain-xtensa-esp32s3/bin/xtensa-esp32s3-elf-gcc
export CCACHE_DIR=${CCACHE_DIR:-$HOME/.cache/ccache}
mode=""; source=range_probe.c
case ${2:-read-only} in
  read-only) ;;
  quiet) mode=-DQUIET_TRIAL ;;
  fast) mode=-DFAST_TRIAL ;;
  legacy) mode=-DLEGACY_TRIAL ;;
  full) mode=-DFULL_TRIAL ;;
  alias) mode=-DALIAS_TRIAL ;;
  ride|ride-window)
    for id in "$3" "${4:-00000000}"; do
        case "$id" in *[!0-9a-fA-F]*) exit 2 ;; esac
        test "${#id}" = 8
    done
    test "$3" != 00000000
    mode="-DFIRST_BOOT=0x${3}u -DSECOND_BOOT=0x${4:-00000000}u"
    if [ "$2" = ride-window ]; then
        test "${4:-00000000}" != 00000000
        mode="$mode -DRIDE_WINDOW"
    fi
    source=ride_probe.c ;;
  *) exit 2 ;;
esac
ccache "$cc" $mode -std=c99 -Os -Wall -Wextra -Werror -fno-builtin -mtext-section-literals -mlongcalls -ffunction-sections \
    -I"$sdk/include/soc/esp32s3/include" -I"$sdk/include/soc/include" -I"$sdk/include/esp_common/include" -I"$sdk/qio_opi/include" \
    -c "$here/$source" -o "$out/probe.o"
"$cc" -nostdlib -Wl,--gc-sections -L"$stub/ld" -Tstub_32s3.ld -T"$sdk/ld/esp32s3.rom.newlib.ld" "$out/probe.o" -lgcc -o "$out/probe.elf"
# Use the PlatformIO Python environment for esptool and its pyserial dependency.
py=$(head -n1 "$(command -v pio)" | cut -c3-)
"$py" "$packages/tool-esptoolpy/esptool.py" --chip esp32s3 elf2image -o "$out/probe.bin" "$out/probe.elf"
wc -c "$out/probe.bin"; sha256sum "$out/probe.bin"
