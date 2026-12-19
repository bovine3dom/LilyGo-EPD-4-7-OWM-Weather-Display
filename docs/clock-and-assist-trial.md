<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Service clocks, Assist and two cores, 19 December 2026

Firmware `67a6f9c` uses the Europe SD card and the existing phone protocol.
Use the [wide service trial](live-service-trial.md) as the control.
Keep the next complete journey for validation. The two earlier journeys supplied development data.

## Service evidence

On 13 December, the 420-second start gave IC 641 a probability of 55% before the second slow report.
After that report, RV 3029 had 99.79%. The change in log odds for IC 641 was −6.38.
Position contributed −3.67. Speed conditional on position contributed the remaining −2.71.
The same section of railway can carry trains with different public stops.

The badge now accounts for two possible causes of this error:

1. **A train can stop between calls.** Each clock carries a probability of disrupted running.
   Between measurements, move this probability towards 8% with a 1,200-second time constant.
   In the disrupted state, the extra probability of a stand is `0.5 × (1 − exp(−age / 90 s))`.
   Use the same position cells in both states. Integrate their joint position and speed likelihoods once.
   Use the disrupted part of that sum to update the state. Give the recovery component the prior state fractions.
   The next measured anchor scales the residual clearance time by one plus the disruption probability.
   Keep the clearance scale fixed while later observations change the weights on the same cells.
2. **Trains can share a delay.** Let `Lᵢ` be the measured likelihood on clock i and `Gᵢ` its lateral track likelihood.
   Use the service probabilities before the fix as weights for both means.
   In a common traffic delay, use `Gᵢ × mean(L) / mean(G)`.
   Mix this with `Lᵢ` at a shared fraction of `0.4 × (1 − exp(−gap / 600 s))`.
   This preserves total likelihood across supported clocks.
   On coincident tracks, some prior service mass survives a strong timing mismatch.
   A measurement on a separate railway still distinguishes tracks.
   Use this correction only for identity across competing services.
   Within each service, apply the original position observation with its full spatial resolution.
   A rider choice keeps all service probability on the selected train.

The stand model alone raised IC 641 from 0.21% to 0.33% at the difficult report.
The joint trial raised it to 16.61%. After the next report and expansion to four clocks, IC 641 retained 13.38%.
RV 3029 still led. The test exposes an error in the ranking and an improvement in the confidence.

## When to ask the phone

The normal request planner decides when a search has positive value and the budget permits it.
At that instant, project three equally weighted ranks per departure phase on each represented clock.
Compare a fix ten seconds from now with a fix 30, 60, 90 or 120 seconds later.
Use the same clock, conditional motion ranks and measured anchor as the live map.
The preview leaves the map cache at the current epoch.

For each pair of routes, use the probability of drawing that pair times its expected spatial separation.
The separation factor is one minus the overlap of two equal Gaussian receiver kernels.
Discount the gain for tunnel cover, current risk, waiting time and surprise.
An accepted offer sets one absolute deadline. A new fix, a replacement clock set, a rise in surprise or an Endurance retry releases the reservation.
Keep the ordinary cooldown and allow useful cache checks while there is time.

An earlier comparison used five start offsets and all three reasons to wait.
With a rider choice on 13 December, the mean energy score rose from 1,201 to 1,441 m.
Coverage at 50/80/90/95% fell from 43.9/66.7/76.2/82.5 to 41.5/61.9/69.1/74.7%.
Waiting for an opening alone gave 1,410 m and 42.0/63.3/71.2/76.5%.
These 5,000 pairs were complete. The trial therefore reserves searches for route separation only.
The existing tunnel protection remains active. Station and portal alternatives go to the log.

Type 29 uses flag 16 for a reservation and flag 32 for a new comparison.
The course field holds the remaining wait in seconds. On comparison rows, the quality and signal fields
hold the proposed station and portal waits in seconds. Zero means search now.
The [flight report](../tools/ridebook/flight_report.py) counts each reservation at its first review.

## Replay results

See the [full scores and calibration by fix age](clock-and-assist-coverage.md).
Use the mean energy score of the full spatial law, including receiver uncertainty.
Match each pair at the same withheld observation. A partial pair includes at least one partial forecast.

* **Recorded Nice–Shanklin (NS):** keep all five rider choices and measured inputs.
  The mean score for 693 complete pairs fell from 808.08 to 804.79 m.
  The 168 partial pairs changed by 0.02 m. Both runs supplied every forecast.
* **Fixed search times:** supply the same sparse phone measurements to both filters.
  On 13 December, the partial score fell from 1,363.63 to 1,346.24 m.
  On NS it rose from 4,532.47 to 4,534.74 m. The 80% region covered 68.0% and 66.2% respectively in the trial.
* **Live request clocks:** give each filter its own history. Supply the same train intervals,
  initial offset, ten-minute cooldown after each reply and 15-second search limit.
  A cache check returns an empty reply. Start automatic runs with an empty badge.
  Start rider runs with a selected service and one common position.
  Use the first second of every 15-second UTC interval for evaluation only.
  Simulate a five-second startup in the remaining phone data. Count every start, including failures.
  The continuous phone recording kept its receiver warm. Field acquisition and battery costs need separate checks.

| Input | Searches per arm | Cache checks per arm | Fixes, control → trial | Reservations |
|---|---:|---:|---:|---:|
| Automatic NS | 962 | 223 | 717 → 717 | 0 |
| Automatic 13 December | 421 | 133 | 263 → 263 | 0 |
| Rider choice NS | 830 | 210 | 669 → 676 | 8 |
| Rider choice 13 December | 386 | 135 | 255 → 255 | 0 |

All eight reservations came from repeated starts on the sleeper leg.
The reservation can change the time of every later search.
The seven additional fixes describe the net result across ten offsets on the same recording.
Automatic runs changed through the motion and service model alone.

The rider test on NS used all 41,597 phone positions in the five selected intervals before the reference split.
An earlier input with 24,958 positions had reserved two seconds in five for simulated turns.
The full input confirmed the search and fix counts. It changed the scores and coverage.
Use the full input for the tables here. The timing runner now checks for turn records.

Five of the ten NS starts had a reservation. The largest gain came from the 540-second start.
It accounted for four reservations and four extra fixes. The 120-second start lost one fix.
Both starts had zero missing forecasts. Each row gives the mean score and 50/80/90/95% coverage.

| Offset and pair | Pairs | Mean score (m) | Coverage (%), control → trial |
|---|---:|---|---|
| 120 s, complete | 2310 | 1122 → 1284 | 40.4/65.3/78.9/84.2 → 36.1/63.7/76.4/84.0 |
| 120 s, partial | 454 | 4756 → 4521 | 44.3/59.5/63.7/68.3 → 40.1/59.7/64.8/71.6 |
| 540 s, complete | 2297 | 1191 → 1125 | 39.6/67.2/77.6/82.3 → 42.3/66.7/79.5/83.5 |
| 540 s, partial | 467 | 2851 → 1647 | 39.0/63.2/72.8/83.1 → 50.3/68.7/74.3/77.7 |

## ESP32-S3 measurements

The badge ran the [private USB fixture](../firmware/atlas_pro/src/wide_probe.inc) with its Europe card.
Each search used the same 256 proposals. The six-clock limit loaded five clocks and seven motion paths.
Command order was `!win2`, `!win6`, `!win6`, `!win2`, `!win2`, `!win6`.
Each command ran cold and warm searches. Reverse the order of the serial and dual projections on the warm pass.
The table covers 96 projections per configuration, with three GPS updates per update configuration.
GPS updates used the worker on the cold search pass and the serial path on the warm pass.

| Operation | Two clocks | Five clocks |
|---|---:|---:|
| Mean projection, one → two cores | 5.96 → 3.70 ms | 32.00 → 23.05 ms |
| Slowest projection, one → two cores | 7.68 → 4.88 ms | 44.27 → 26.48 ms |
| GPS update, one → two cores | 9.00 → 5.09 ms | 44.80 → 34.74 ms |
| One Assist window comparison | 10.77 ms | 45.94 ms |
| Cold / warm SD search | 2.46 / 2.39 s | 3.12 / 3.03 s |

The 40 ms frame interval also has to cover drawing and panel work.
A five-clock Assist review can take a full frame on its own.
The SD search is still the largest individual cost.

The worker claims independent clocks. The application task combines the results in slot order.
Two alignments with a shared SD cache use serial GPS updates.
A single clock or insufficient internal RAM selects the serial path.
The minimum stack headroom was 5,692 bytes on the worker and 12,184 bytes on the application task.
Minimum free PSRAM was 1,784,879 bytes. All 12 passes had matching projection checksums,
16 frames per side, total mass one to six decimal places, and zero lost journal rows.
The live SD log passed verification. The live search count stayed at zero.
On the host, the serial and threaded versions gave byte-identical replay outputs for the recorded trip
and three sparse inputs at a 420-second offset.

## Repeat the trial

For the Europe SD build, add `-DH752_DUAL_CLOCKS -DH752_JOINT_TRIAL` to the [wide flags](live-service-trial.md#badge-configuration).
Send `l` over USB. Check `budget=6`, `dual=1` and `pace_pct=40`.
The USB benchmark gives the actual worker stack headroom. Zero indicates the serial fallback.

Use the [private work directory](fusion-lab.md#prepare-a-private-work-directory).
Repeat each phone test at offsets 0, 60, …, 540 seconds. Pool files by journey and experiment.
Use `@pin` and `--choices` for selections from a recording.
Use the service label for a known train from another journey.

```sh
replay --shared-pace "$WORK/checked.ride" < "$WORK/refs" > "$WORK/recorded"
python3 tests/fusion_lab.py report "$WORK/recorded"
python3 tests/assist_timing.py extract "$PHONE" --leg "$FROM" "$UNTIL" - \
    --automatic "$offset" > "$WORK/automatic"
replay --shared-pace < "$WORK/automatic" > "$WORK/fixed.$offset"
replay --assist-field < "$WORK/automatic" > "$WORK/auto.$offset"
python3 tests/assist_timing.py extract "$PHONE" --leg "$FROM" "$UNTIL" "$TRAIN" \
    --pinned-offset "$offset" | replay --assist-field > "$WORK/rider.$offset"
python3 tests/fusion_lab.py report --pool "$WORK"/rider.*
```

Compare `all` with `queue` for fixed requests and `junction` for the live planner.
The live report uses arm 0 for the control and arm 2 for the trial.
Use `--disruption` to separate the stand and clearance effects.
Use `--assist-plan` to compare separation, release and portal offers individually.
Set `LILY_TEST_DUAL=1` to dispatch independent clocks on two host threads.
