# LilyGo-EPD-4-7-OWM-Weather-Display

[How to get started quickly](https://youtu.be/bTdW0QTEK70)

For the H752-01 GPS Pro, see the [Swiss and Riviera field atlas](examples/field-atlas/switzerland/README.md), [Zürich HB–Chur map and replay](examples/field-atlas/zurich-chur/README.md), [map firmware](firmware/atlas_pro/README.md), [USB charge recovery](firmware/charge_check/README.md), [the overnight battery test](docs/field-power.md), [the offline card budget](docs/offline-card.md), [offline train identification and measured trip statistics](docs/offline-rides.md), and the [Train, Hike and Badge plan](docs/field-map-plan.md).

For the SD card work, see the [European rail atlas, including Britain and Ireland](docs/europe-rail-map.md). It includes a one-bit map preview and offline timetable checks.

# FAQ

1. After flash is completed, burning cannot continue. Please put the device into download mode.
   1. Connect the board via the USB cable
   2. Press and hold the BOOT(**IO0**) button , While still pressing the BOOT(**IO0**) button, press **REST**
   3. Release the **REST**
   4. Release the BOOT(**IO0**) button
   5. Upload sketch

## Private build settings

1. Copy `.env.example` to `.env`.
2. Set the Wi-Fi, OpenWeather, weather location, Transitous contact, tram stop and walking-time fields in `.env`. Set `SNORKEL_URL` to the snorkel board's `/data` URL.
3. Build and upload firmware with `pio run -e T5_4_7Inc_Plus_V2 -t upload`.
4. Upload the generated SPIFFS settings with `pio run -e T5_4_7Inc_Plus_V2 -t uploadfs`.

Git ignores `.env`. The build script writes private settings under `.pio`. The firmware contains the configured location, service URL and Transitous contact. Share firmware images with care. HTTPS uses the ISRG Root X1 certificate.

## Debug settings

Set `DEBUG_FAKE_WEATHER=1` to use sample weather data. Set `DEBUG_SERIAL_WAKE_SECONDS` to a positive number to add timer wakes for serial access. Set each value to `0` for normal operation. These settings can also be supplied as environment variables for one build.

## Transit data

Transit data is from [Transitous sources](https://transitous.org/sources/).

## Refresh schedule

The display updates every hour from 08:00 through 21:00 local time. The first successful update each day uses a full refresh. The 08:00 update also uses a full refresh. The display uses a full refresh after five partial updates.

The estimated remaining runtime controls the update interval:

| Estimated remaining runtime | Interval |
| --- | --- |
| More than 4 days | 1 hour |
| More than 2 days | 2 hours |
| More than 1 day | 4 hours |
| More than 12 hours | 8 hours |
| Up to 12 hours | Once daily at 08:00 |

The longer intervals start at 08:00 each day. The estimate includes a 20% margin. It uses the measured battery voltage and assumes similar use in each cycle.

Set `BATTERY_FLOOR_MV` to the board's reported voltage near the end of a discharge. Set `BATTERY_RUNTIME_DAYS` to the approximate runtime of a full charge. The firmware uses these values for its first estimates. It records voltage samples at least two hours apart and can learn from a long discharge. A voltage rise or a long gap starts a new trace. The estimated runtime can change with battery age, temperature and device use.

The battery history uses two files in SPIFFS. Each file has a checksum. The device keeps the previous copy during a write. A SPIFFS image upload replaces these files. Back up the files before you upload a new SPIFFS image if you want to keep the history.

The `ntp.timezone` setting uses a POSIX time-zone string. The default `CET-1CEST,M3.5.0,M10.5.0/3` follows Central European summer time. The device applies the configured transition rules automatically.

## Fonts

The display uses [Spleen](https://github.com/fcambus/spleen) by Frederic Cambus. The licence is in `fonts/Spleen.LICENSE`. Run `python3 scripts/generate_spleen.py` to regenerate `fonts/spleen.h` from the pinned upstream revision.

