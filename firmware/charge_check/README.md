# H752-01 charge check

This recovery app turns off the front light and GPS/LoRa supply. It keeps Wi-Fi and the panel idle. **The e-paper retains the previous app's image.** Read current measurements from the laptop's buffered serial log:

```sh
ssh -p 2222 127.0.0.1 '~/.local/bin/lilygo_serial_log.py --since 25 --tail 60' | rg 'CHARGE |gauge='
```

`net` and `avg` are signed BQ27220 battery currents. Positive means current into the cell. `pg=1` means input power is good. `phase=2` means fast charge; `fault=00/00` gives the historical and current BQ25896 fault registers. `initial-copy` repeats the boot snapshot. Use the rows with increasing `t` for live readings.

## Confirmed on the GPS Pro

The departures app showed `VBAT 3.52 V` and `CHG no`. The first diagnostic measured `src=7`, `otg=1`, `pg=0`, `enable=1` and battery current **−93 mA**. The charger was in USB boost mode with charge already enabled. In the repaired configuration the charger reported `otg=0`, `pg=1`, 5.0 V input, fast charge and zero faults. After one minute the gauge reported 3.63 V, **+403 mA** and a **+395 mA** moving average. At nine minutes the gauge showed **15%**, 3.663 V and **+403 mA** average.

[The USB sink policy](../common/h752_charge.h) clears the boost bit even when input power-good is low. It checks power-good, battery presence, temperature, voltage and faults before requesting charge. It caps the USB input setting at 500 mA, the charge current setting at 384 mA and the cell target at 4.192 V. Each cap preserves a lower existing setting. The charger retains its thermistor, precharge, termination, safety timer and BATFET settings. Register writes use read-modify-write with readback. The [TI BQ25896 datasheet](https://www.ti.com/lit/gpn/BQ25896) describes the power roles and status bits.

The [register regression test](../../tests/test_h752_charge.cpp) covers boost with input power-good low, lower current settings, low input power, temperature guards, recorded faults and I²C read errors. It uses a simulated bus.

## Build and installation

```sh
sogotf --wait --cpu shared --approx-execution-time 50 -- sh -ec '
  export CCACHE_DIR=/home/olie/.cache/ccache PATH=/usr/lib/ccache/bin:$PATH
  pio run -d firmware/charge_check -e h752_charge -j "$SOGOTF_THREADS"'
```

The guarded installer uses the previous successful application and the board's USB by-id link. [The VM utility](../../tools/field_atlas/stage_app.py) stages files with resumable rsync and SHA-256 verification. Run `python3 tools/field_atlas/stage_app.py --help` for the required identifiers. `--start` dispatches a detached systemd user unit on the laptop. Select a unique operation ID. After a network interruption, inspect `~/.local/state/lilygo-flash/incoming/OP/status.json` and `flash.log` on the laptop. Each dispatched ID runs once.

[The laptop worker](../../tools/field_atlas/flash_app_local.py) takes the serial/flash lock, stops the serial server, verifies the installed partition table and OTA selector, and reads back the previous application to `rollback.bin`. It compares that copy with the previous deployment before writing app0 at `0x10000`. It preserves the bootloader, partition table, NVS and filesystem, then restarts the serial service. The working charge recovery deployment is `sink-20261210T090834Z-f058cd`. The original departures deployment is `20261209T215814-4876`.
