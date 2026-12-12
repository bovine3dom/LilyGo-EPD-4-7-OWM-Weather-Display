#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Build the small RAM probe with the S3 SDK and the Espressif RAM linker script.
set -eu
out=$(realpath -m "$1"); mkdir -p "$out"; here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
packages=${PLATFORMIO_PACKAGES_DIR:-$HOME/.platformio/packages}; sdk=$packages/framework-arduinoespressif32/tools/sdk/esp32s3
stub=$packages/tool-esptoolpy/flasher_stub; cc=$packages/toolchain-xtensa-esp32s3/bin/xtensa-esp32s3-elf-gcc
export CCACHE_DIR=${CCACHE_DIR:-$HOME/.cache/ccache}
mode=""; case ${2:-read-only} in read-only) ;; quiet) mode=-DQUIET_TRIAL ;; fast) mode=-DFAST_TRIAL ;; legacy) mode=-DLEGACY_TRIAL ;; *) exit 2 ;; esac
ccache "$cc" $mode -std=c99 -Os -Wall -Wextra -Werror -fno-builtin -mtext-section-literals -mlongcalls -ffunction-sections \
    -I"$sdk/include/soc/esp32s3/include" -I"$sdk/include/soc/include" -I"$sdk/include/esp_common/include" -I"$sdk/qio_opi/include" \
    -c "$here/range_probe.c" -o "$out/probe.o"
"$cc" -nostdlib -Wl,--gc-sections -L"$stub/ld" -Tstub_32s3.ld -T"$sdk/ld/esp32s3.rom.newlib.ld" "$out/probe.o" -lgcc -o "$out/probe.elf"
# Use the PlatformIO Python environment for esptool and its pyserial dependency.
py=$(head -n1 "$(command -v pio)" | cut -c3-)
"$py" "$packages/tool-esptoolpy/esptool.py" --chip esp32s3 elf2image -o "$out/probe.bin" "$out/probe.elf"
wc -c "$out/probe.bin"; sha256sum "$out/probe.bin"
