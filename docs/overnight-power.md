<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Measure motion power overnight

Follow the [bedtime steps](../android/rail-sidecar/README.md#measure-battery-use-overnight) in Rail Sidecar 1.26.
Run the phone test first. Install the matching badge firmware before the second test.
Each device uses its own battery. Leave the USB cables disconnected during measurement.

## Phone only

Lock the screen. The phone waits ten minutes. It then runs four phases: **A B B A**.
Each phase lasts at least one hour. The foreground recorder stays active throughout the test.

| Phase | Sensor | Sidecar radio use |
| --- | --- | --- |
| A | Off | Assist off |
| B | [Train motion](imu-events.md#train-motion-in-sidecar-124) | Assist off |

B uses the same accelerometer, batch request and three-second calculation as a ride.
The recorder saves summaries when Android supplies batches. It keeps the sensor running across the two middle phases.
It asks the sensor to send the last batch before the final A phase.

An [inexact Android alarm](https://developer.android.com/develop/background-work/services/alarms) wakes the phone for a change.
A timer can make the change first if the processor is already awake. Both check the same elapsed deadline.
Sidecar limits the processor hold at a change to five seconds. The phone can sleep between changes.
The log includes actual elapsed time, delay, uptime, screen activity, battery saver state and charge at each boundary.
The phone ends the test if a change is more than one hour late.

## Phone and badge

The badge sets the schedule. It waits five minutes after the start exchange.
It then measures six 40-minute phases: **B C D D C B**. The phone uses the same sensor throughout.
Assist keeps its filtered scan active. The badge keeps its ordinary receiver running on the Bluetooth page.
Leave the light level constant. The phone skips location requests and orbit transfers during the test.

| Phase | Extra motion requests in 40 minutes | Interval |
| --- | ---: | ---: |
| B | 0 | — |
| C | 20 | 120 s |
| D | 40 | 60 s |

The badge makes one common exchange at each boundary. It puts each extra request in the middle of its time slot.
Each extra request uses the [motion-only transfer](phone-assist.md#request-motion-during-a-gps-gap).
The badge counts the received blocks and clears the test queue before it resumes trip processing.
On a ride, the badge can reuse a GPS search or a location check. That changes the number of extra requests.

The gauge gives remaining capacity in whole mAh. A change of 1 mAh over 40 minutes corresponds to 1.5 mA.
The badge saves a checkpoint in flash before it sends each reading. The most recent test stays there across a reset.
To read the backup later, send the USB command `v`. Match `NIGHT id` in hexadecimal to the phone's `nightSync.run` in decimal.
Each `NIGHT phase` row includes elapsed time, remaining capacity, radio time and delivery counts.
Divide `twice_mAms` by twice `sampled_ms` to check the sampled mean discharge current.
Use the gauge change as the primary measurement. Short bursts can fall between current samples.

The badge retries a missed boundary after 20 seconds. Three consecutive failed exchanges end the test.
At completion the badge enters ordinary BOOT sleep. The battery reserve policy stays active.
A charge below 30% on the badge ends the run. Leaving the Bluetooth page cancels the run.
The phone waits up to an hour for the next measurement after each boundary. It stops Assist when it closes the log.
A phone charger connection, a low battery alert or a reading below 16% ends the phone test.

## Read the result

Read **Battery** under **Recordings**. Export the file for a phase report:

```sh
python3 tools/ridebook/overnight_power.py rail-*-power.jsonl.gz
```

Supply one file at a time. The reader checks the gzip blocks. An interrupted recording can contain complete phases.
A complete comparison needs the first reading, each change, the final reading and a saved end record.

1. Check `issues`, `screen_off_s` and `awake_s`. The last value measures time awake for the whole phone.
2. Compare `coverage_pct`, `median_lag_s` and `max_lag_s`. The reader assigns each block by measurement time.
   A late batch can give high coverage and long delays. Check `with_motion` and `blocks_acknowledged` on the paired test.
3. Read `B-A` for the extra cost of monitoring. Read `C-B` and `D-B` for the extra cost of delivery.
   Keep phone and badge currents separate. Use the paired run to compare the two delivery intervals.
4. Check `first_mA` and `last_mA` before you use `change_mA`. Different signs or a large difference call for another night.

For the phone, divide the decrease in the [charge counter](https://developer.android.com/reference/android/os/BatteryManager#BATTERY_PROPERTY_CHARGE_COUNTER)
in µAh by elapsed milliseconds. Multiply by 3600 to get mA.
Each contrast uses one control on each side of the test. The result is the mean of the two differences.
This order reduces the effect of a steady drift. Other apps, temperature and gauge resolution can change the result.
A missing, rising or constant counter gives an unavailable current. A negative change between modes can occur through measurement noise.
For scale, 5 mA for ten hours uses 50 mAh, or 1% of a 5000 mAh battery.

## Link format

Only a manual **Sync clock** on an eligible badge sets bit 2 of the repeated request read.
Sidecar requests this capability during **Overnight with badge**. It appends `0x15` to the 15-byte clock reply.
The original request ID identifies the run. The first eight bytes of an ordinary clock request stay the same.

Each boundary has a fresh request ID. The 20-byte read uses little-endian fields:

| Bytes | Meaning |
| --- | --- |
| 0–7 | Version 1, SYNC, zero duration, profile 20, request ID |
| 8 | Boundary index, 0 to 6 |
| 9–12 | Run ID |
| 13–14 | Remaining mAh |
| 15–16 | Elapsed phase seconds |
| 17–19 | Extra requests, replies, replies with motion |

The receipt is `0x15` and the four-byte request ID. A repeated boundary keeps the same run ID and index.
The phone advances once per index. The test stops on a missing index. The phone and badge use their own elapsed clocks.

Run `python3 -m unittest discover -s tests -p test_overnight_power.py` to check the report and both wire codecs.
The test runs the badge schedule through a timer wrap and checks replies from the Java encoder.
