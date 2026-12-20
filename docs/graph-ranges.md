<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Use phone GPS signals before train identification

## Operation

The local rail model can use two or more GPS L1 observations from one phone measurement.
The rider can stay in automatic mode. The search interval and the phone recording mode stay the same.

1. The badge resolves the satellite positions and clocks. It saves the source observations with the available orbits.
2. The range model removes a common receiver clock and a common drift. Two signals give one range difference.
   Their rates can also give one rate difference. More signals use the same common clock.
3. The badge scores the distance intervals on each retained track, at the measurement time.
   It integrates over distance, an unknown height and a speed error along the tangent.
   A delayed group uses the [backward travel model](../tools/ridebook/position_factor.hpp).
4. The [rail fan](../tools/ridebook/rail_fan.hpp) keeps log likelihoods for each road prefix and motion cell.
   A shared approach passes its evidence to both exits. An observation can restore an unlikely exit.
   The map, camera and energy score read the same distribution.
5. The graph, timetable and walking hypotheses use the same observations on their own possible positions.
   Each hypothesis has its own cursor. When a train loads, the timetable gets the original measurements.
   The phone solution shares error with its ranges. Use the same-epoch guard and proximity weight for both rail models.

The [bank](../firmware/atlas_pro/src/card_ranges.h) holds 64 groups or 384 channels, whichever fills first.
During a gap, retain the path and motion rank likelihoods. When a receiver fix passes the group time,
integrate the earlier observation at five normal quadrature points per directed edge.
Keep the edge odds, mean distance, mean speed and joint covariance. The next fix carries these moments through the track graph.
This approximation replaces the detailed shape within an edge. A separate receiver checkpoint supports corrections.
A late insertion, a revised shared solution or a change of geometry can require fresh likelihoods.
The previous projection is cleared before a rebuild. A display query reads the existing likelihoods.
A group that leaves the buffer can still affect the current projection until the next rebuild.
Use the journal for a longer record. The timetable retains access to the original groups in the bank.
The local update redistributes the retained mass.
The graph search and its [known omitted mass](estimator-limits.md) still limit the result.

## Blinded experiment

Use the [prepared edition and cache](fusion-lab.md#prepare-a-private-work-directory).
Use one continuous phone recording. Supply one interval per test.
Repeat `--ride` for badge recordings from separate boots.
Omit `--ride` to use phone positions as references.

```sh
python3 tests/check_europe_badge.py "$EDITION" --cache "$CACHE" --fast "$FAST" \
    --graph-ranges "$PHONE" "$START" "$END" --ride "$RIDE"
```

* Use the first phone fix with speed, course and accuracy in each 30 s bin as a possible seed.
  Withhold train identity, destination and all later position fixes from this trial.
* Use the Java encoder, badge packet decoder and the orbits available at each callback.
  Offer raw observations from 120 s through just before 135 s after the seed.
  Check the callback time against each forecast time.
* Use the first withheld position in each of three 30 s windows. The age column gives the start in seconds since the seed.
  Use a reference once per age group. Different age groups can share a seed or reference.
* Load reachable track from the seed and horizon. Use the same graph for all comparisons.
  Score the conditional rail distribution with the [energy score](offline-flight.md#score-the-position-distribution).
  Each cell gives the mean score in metres and observed coverage at 50/80/90/95%, including receiver uncertainty.
  A partial comparison has a partial projection in at least one test. Each test uses the same paired rows.
* **Two once** uses the two strongest usable signals in the first epoch. **All once** uses that whole epoch.
  **Burst** uses the available signals throughout the 15 s window. Later epochs use the actual gap and a 12 s memory.
  **Code only** removes range rate from the burst. **30 s memory** changes the correlation time within the burst.
* The graph replay uses the Sidecar 1.21 time and lock rules. **Complete times only** removes
  [partial GPS times](phone-assist.md#partial-gps-code-times) and their range rates.
  An epoch with fewer than two remaining signals contributes zero weight in this comparison.
  **Phase available** reports the paired subset where at least one resolved partial signal entered the burst.
  The two comparisons use the same positions, measurement times and orbit pages.

The badge references cover IC 21 and IC 641 on 13 December 2026.
The phone comparisons also use RE80, the sleeper and the UK rail interval on 16–17 December.
RE80 had zero usable bursts. The Eurostar interval had zero eligible seed and target pairs.
One 600 s sleeper case lacked a forecast. All other missing counts were zero.

These tests simulate a withheld solution. The phone supplied fixes during every usable burst with an independent badge reference.
The phone-only tests share receiver errors with the inputs. The smaller subset with zero fixes during the burst
uses a later phone position. Adjacent trials overlap. Reserve the next full trip for validation.

## Interpretation

With independent badge references at 150–179 s, the burst reduced the mean score by 21%.
Coverage at 80% rose from 41% to 54%. The 63 comparisons include 58 partial projections.
At 600–629 s all 34 were partial. A burst reduced the score by 8% but coverage at 50% fell to 3%.
A single pair reduced the score at every age on these data and kept more coverage at 600 s.

**Fixed rank** carries the same progress percentile into the future.
**Motion noise** mixes that percentile with a fresh draw on the same path.
The weight of the old percentile uses the correlation of position errors from the acceleration model.
A turnout retains its posterior odds. This change raised 80% coverage in the 600 s phone trials
from 48.5% to 58.4%. The score rose from 3115 to 3116 m. The badge comparisons show a larger cost.
Use motion noise for the field test. Check each gap on the next journey before tuning the power.
Keep the [receiver memory settings](receiver-memory.md) for now.

## Partial code times: IC 641, 20 December replay

The test used the 13 December 2026 recording from 15:04 to 19:07 UTC.
It compared complete times against the same measurements plus partial times and their rates.
The host advanced the observation cursor after each update, as the live range bank does.
Two controls checked the isolation of the comparisons. With complete signals only, both bursts gave identical scores.
With fewer than two complete signals in each epoch, the complete-time result matched the seed alone.

Each cell gives mean energy score in metres and coverage at 50/80/90/95%, including receiver uncertainty.
The rows include all paired forecasts with a resolved partial signal. The partial count describes incomplete track support
in at least one comparison. All age groups had zero missing forecasts and zero failed updates.

| Reference | Age since seed (s) | Pairs | Partial | Complete times | With partial times |
|---|---:|---:|---:|---|---|
| Badge | 150–179 | 25 | 24 | 754.72 · 16/32/36/40 | 645.90 · 16/40/52/60 |
| Badge | 300–329 | 23 | 22 | 1370.37 · 21.7/34.8/43.5/47.8 | 1306.43 · 21.7/30.4/52.2/60.9 |
| Badge | 600–629 | 13 | 13 | 4660.55 · 0/15.4/15.4/15.4 | 4480.16 · 0/7.7/15.4/15.4 |
| Phone | 150–179 | 311 | 195 | 409.39 · 33.8/57.6/71.4/77.5 | 361.29 · 32.5/56.3/69.1/77.8 |
| Phone | 300–329 | 295 | 201 | 1409.59 · 26.4/50.2/61.4/68.8 | 1353.99 · 24.4/48.8/63.4/70.2 |
| Phone | 600–629 | 266 | 235 | 3715.16 · 21.4/48.9/58.3/64.3 | 3666.35 · 20.7/47.0/58.3/63.5 |

The mean score decreased at each age. The 80% region still covered too few targets.
For the 13 long-gap badge comparisons it covered one target with partial codes and two with complete times only.
All 13 forecasts had incomplete track support. The [track and motion audit](graph-motion.md) separates branch loss from progress errors.
The phone had a fix during every burst with a badge reference. The phone comparisons share receiver errors.
These overlapping trials use the local track model. Reserve the next trip for independent tests of the full journey distribution.

## Check the ESP32-S3

Build with `H752_SEARCH_BENCH` or `H752_PACK_TRIAL` for the USB benchmark. Send `!win0` on USB power.
The benchmark loads a private graph. It measures four synthetic groups of each size and 16 projections per case.
Check `phase=0` for complete times and `phase=1` for the wall-clock phase calculation.
The timing excludes graph loading and panel drawing.
Two runs on the same board gave these mean times in milliseconds:

| Work | Initial build `5b03d51` | Field build `dd58cf1` |
|---|---:|---:|
| One group, two satellites | 154.2 / 154.1 | 12.2 / 12.1 |
| One group, eight satellites | 319.9 / 320.4 | 19.3 / 19.2 |
| Project, before a group | 1.66 / 1.64 | 1.82 / 1.64 |
| Project, after eight satellites | 2.46 / 2.47 | 2.56 / 2.55 |

The [local geometry calculation](../tools/ridebook/local_codes.hpp) uses double precision for satellite geometry
and clock subtraction at the centre of each patch. It uses the hardware float unit for nearby differences.
A distant point starts a fresh expansion. With fixed ranks, the maximum difference between reported group means
was 0.01 m. Coverage counts agreed across the replay tests. The motion noise trial is a separate change.

Check `PHONE graph` on USB, or `graph_epochs` and `graph_passes` in the [host replay](field-twin.md).
An indoor recording supplied nine distinct groups. The final host replay made 2828 evaluations of these groups as the anchor, motion model and graph changed.
The firmware processes one group per work step. Repeated computation still costs time and power.
The controlled burst tests measure the potential value of those observations. The indoor recording tests delivery.

The [20 December stationary test](field-twin.md#stationary-test-20-december-2026) supplied 52 distinct groups.
The original host replay completed 638,163 graph evaluations during the full boot.
The extended check also queries the map before each phone fix and during the 584 s gap.
With those same queries the original host made 638,204 evaluations.
The checkpoint version made 1,060 and used all 52 groups. The host finishes pending work between inputs.
The badge processes one group per work step. Use `!win0` to check 64 consecutive fixes after the final synthetic burst.
Check `first=4`, `repeated=0`, `pending=0` and `closed=1`.

Two runs on build `4ed3a9d` passed all four checks. The first fix integrated four groups.
The next 63 fixes carried their effects forward. The satellite work took 20.28 / 21.00 ms
in total across 64 fixes. The separate receiver update took 22.64 / 22.68 ms per fix.
During the preceding gap, a group of two satellites took 12.13 / 12.12 ms on average.
A group of eight took 19.43 / 21.48 ms.

The following comparison uses the original model and 311 paired stationary references. All forecasts had a result.
With and without the local rail updates, the mean energy score and coverage agreed to two decimal places in each age group.
Removing all range updates kept coverage unchanged. The mean score stayed at 47.09 map metres for the 295 complete forecasts.
For the 16 partial forecasts it increased from 45.85 to 46.01 map metres.
The area distribution dominated most forecasts. Test rail accuracy on a separate moving journey.

## Scores

The rows combine weighted sums from the individual journey reports. Scores can differ by one centimetre due to rounding.

### Independent badge references

| Age | Forecast | Count | Seed only | Two once | All once | Burst |
|---|---|---:|---|---|---|---|
| 150 | complete | 5 | 2018.76 · 40.0/40.0/40.0/40.0 | 1997.08 · 40.0/40.0/40.0/40.0 | 1996.59 · 40.0/40.0/40.0/40.0 | 1983.26 · 40.0/40.0/40.0/40.0 |
| 150 | partial | 58 | 958.92 · 31.0/41.4/51.7/53.4 | 901.30 · 31.0/44.8/53.4/55.2 | 838.86 · 32.8/50.0/56.9/56.9 | 721.65 · 32.8/55.2/56.9/65.5 |
| 150 | all | 63 | 1043.03 · 31.7/41.3/50.8/52.4 | 988.26 · 31.7/44.4/52.4/54.0 | 930.75 · 33.3/49.2/55.6/55.6 | 821.78 · 33.3/54.0/55.6/63.5 |
| 300 | complete | 1 | 1291.12 · 0.0/0.0/0.0/0.0 | 1278.41 · 0.0/0.0/0.0/0.0 | 1275.12 · 0.0/0.0/0.0/0.0 | 1255.88 · 0.0/0.0/0.0/0.0 |
| 300 | partial | 50 | 1720.07 · 24.0/44.0/50.0/50.0 | 1641.12 · 24.0/46.0/50.0/52.0 | 1599.75 · 26.0/44.0/48.0/56.0 | 1515.50 · 22.0/40.0/50.0/56.0 |
| 300 | all | 51 | 1711.65 · 23.5/43.1/49.0/49.0 | 1634.01 · 23.5/45.1/49.0/51.0 | 1593.38 · 25.5/43.1/47.1/54.9 | 1510.41 · 21.6/39.2/49.0/54.9 |
| 600 | partial | 34 | 4811.91 · 20.6/38.2/52.9/58.8 | 4627.77 · 20.6/50.0/52.9/58.8 | 4489.07 · 20.6/41.2/52.9/58.8 | 4406.67 · 2.9/35.3/44.1/55.9 |
| 600 | all | 34 | 4811.91 · 20.6/38.2/52.9/58.8 | 4627.77 · 20.6/50.0/52.9/58.8 | 4489.07 · 20.6/41.2/52.9/58.8 | 4406.67 · 2.9/35.3/44.1/55.9 |

### Phone references

| Age | Forecast | Count | Seed only | Two once | All once | Burst |
|---|---|---:|---|---|---|---|
| 150 | complete | 828 | 371.53 · 67.3/78.7/81.3/84.5 | 310.13 · 69.8/79.8/83.6/85.5 | 254.67 · 68.4/81.2/84.8/87.7 | 189.92 · 63.3/80.2/85.6/90.5 |
| 150 | partial | 838 | 618.37 · 43.8/61.7/69.3/75.3 | 516.29 · 45.7/65.8/73.0/77.6 | 451.02 · 47.6/69.0/76.1/80.4 | 355.15 · 47.3/66.7/77.9/82.8 |
| 150 | all | 1666 | 495.69 · 55.5/70.2/75.3/79.9 | 413.83 · 57.7/72.7/78.3/81.5 | 353.43 · 57.9/75.0/80.4/84.0 | 273.03 · 55.2/73.4/81.8/86.6 |
| 300 | complete | 559 | 1002.82 · 63.3/75.0/78.7/80.0 | 902.32 · 65.7/76.2/79.8/81.4 | 822.44 · 63.0/77.5/80.7/81.9 | 721.00 · 54.4/76.0/81.0/83.9 |
| 300 | partial | 1059 | 1547.51 · 39.0/58.4/66.6/70.3 | 1421.68 · 40.0/57.9/66.4/70.7 | 1346.64 · 39.3/58.3/66.5/72.0 | 1240.70 · 34.7/54.4/65.3/72.0 |
| 300 | all | 1618 | 1359.32 · 47.4/64.1/70.8/73.6 | 1242.25 · 48.9/64.2/71.0/74.4 | 1165.53 · 47.5/64.9/71.4/75.5 | 1061.15 · 41.5/61.9/70.8/76.1 |
| 600 | complete | 145 | 2472.55 · 51.7/64.8/69.7/72.4 | 2398.40 · 54.5/65.5/69.7/73.8 | 2320.33 · 54.5/66.9/71.7/75.9 | 2191.42 · 47.6/69.0/75.2/75.9 |
| 600 | partial | 1400 | 3591.32 · 41.0/58.7/66.7/71.4 | 3428.83 · 42.1/59.5/66.8/71.3 | 3324.29 · 41.1/59.6/66.7/70.8 | 3212.11 · 36.9/57.4/64.6/69.9 |
| 600 | all | 1545 | 3486.32 · 42.0/59.3/67.0/71.5 | 3332.12 · 43.3/60.1/67.1/71.5 | 3230.07 · 42.3/60.3/67.2/71.3 | 3116.32 · 37.9/58.4/65.6/70.5 |

### Phone references after windows with zero phone fixes

| Age | Forecast | Count | Seed only | Two once | All once | Burst |
|---|---|---:|---|---|---|---|
| 150 | complete | 4 | 170.67 · 75.0/100.0/100.0/100.0 | 99.39 · 100.0/100.0/100.0/100.0 | 101.52 · 100.0/100.0/100.0/100.0 | 88.65 · 100.0/100.0/100.0/100.0 |
| 150 | partial | 7 | 804.00 · 42.9/57.1/57.1/71.4 | 668.56 · 71.4/71.4/71.4/71.4 | 643.76 · 71.4/71.4/71.4/71.4 | 611.95 · 57.1/57.1/71.4/71.4 |
| 150 | all | 11 | 573.70 · 54.5/72.7/72.7/81.8 | 461.59 · 81.8/81.8/81.8/81.8 | 446.58 · 81.8/81.8/81.8/81.8 | 421.66 · 72.7/72.7/81.8/81.8 |
| 300 | complete | 3 | 1142.93 · 100.0/100.0/100.0/100.0 | 1053.56 · 100.0/100.0/100.0/100.0 | 981.91 · 100.0/100.0/100.0/100.0 | 947.74 · 100.0/100.0/100.0/100.0 |
| 300 | partial | 18 | 1117.59 · 61.1/72.2/88.9/94.4 | 977.34 · 66.7/77.8/88.9/88.9 | 929.88 · 66.7/77.8/88.9/88.9 | 883.00 · 72.2/77.8/88.9/88.9 |
| 300 | all | 21 | 1121.21 · 66.7/76.2/90.5/95.2 | 988.23 · 71.4/81.0/90.5/90.5 | 937.32 · 71.4/81.0/90.5/90.5 | 892.25 · 76.2/81.0/90.5/90.5 |
| 600 | partial | 20 | 3462.58 · 50.0/60.0/65.0/70.0 | 3287.48 · 55.0/65.0/65.0/75.0 | 3264.61 · 55.0/65.0/65.0/65.0 | 3237.42 · 55.0/65.0/65.0/70.0 |
| 600 | all | 20 | 3462.58 · 50.0/60.0/65.0/70.0 | 3287.48 · 55.0/65.0/65.0/75.0 | 3264.61 · 55.0/65.0/65.0/65.0 | 3237.42 · 55.0/65.0/65.0/70.0 |

### Effect of burst settings

| Reference | Age | Forecast | Count | Fixed rank | Motion noise | Code only | 30 s memory |
|---|---|---|---:|---|---|---|---|
| badge | 150 | complete | 5 | 1983.05 · 40.0/40.0/40.0/40.0 | 1983.26 · 40.0/40.0/40.0/40.0 | 1983.89 · 40.0/40.0/40.0/40.0 | 1990.42 · 40.0/40.0/40.0/40.0 |
| badge | 150 | partial | 58 | 720.27 · 34.5/55.2/56.9/65.5 | 721.65 · 32.8/55.2/56.9/65.5 | 727.49 · 32.8/55.2/56.9/63.8 | 783.78 · 36.2/50.0/55.2/58.6 |
| badge | 150 | all | 63 | 820.49 · 34.9/54.0/55.6/63.5 | 821.78 · 33.3/54.0/55.6/63.5 | 827.20 · 33.3/54.0/55.6/61.9 | 879.55 · 36.5/49.2/54.0/57.1 |
| badge | 300 | complete | 1 | 1247.13 · 0.0/0.0/0.0/0.0 | 1255.88 · 0.0/0.0/0.0/0.0 | 1256.58 · 0.0/0.0/0.0/0.0 | 1266.99 · 0.0/0.0/0.0/0.0 |
| badge | 300 | partial | 50 | 1494.60 · 24.0/38.0/44.0/54.0 | 1515.50 · 22.0/40.0/50.0/56.0 | 1515.62 · 22.0/40.0/50.0/56.0 | 1556.42 · 24.0/44.0/50.0/56.0 |
| badge | 300 | all | 51 | 1489.75 · 23.5/37.3/43.1/52.9 | 1510.41 · 21.6/39.2/49.0/54.9 | 1510.54 · 21.6/39.2/49.0/54.9 | 1550.74 · 23.5/43.1/49.0/54.9 |
| badge | 600 | partial | 34 | 4311.49 · 2.9/29.4/41.2/50.0 | 4406.67 · 2.9/35.3/44.1/55.9 | 4401.12 · 5.9/35.3/44.1/58.8 | 4426.29 · 14.7/38.2/50.0/58.8 |
| badge | 600 | all | 34 | 4311.49 · 2.9/29.4/41.2/50.0 | 4406.67 · 2.9/35.3/44.1/55.9 | 4401.12 · 5.9/35.3/44.1/58.8 | 4426.29 · 14.7/38.2/50.0/58.8 |
| phone | 150 | complete | 828 | 189.14 · 63.4/80.0/85.7/90.0 | 189.92 · 63.3/80.2/85.6/90.5 | 191.61 · 63.8/80.3/86.5/90.6 | 220.87 · 65.9/79.8/86.6/88.9 |
| phone | 150 | partial | 838 | 354.21 · 47.3/66.5/77.8/82.6 | 355.15 · 47.3/66.7/77.9/82.8 | 359.58 · 46.8/67.2/78.3/83.1 | 402.20 · 46.9/68.6/77.7/81.6 |
| phone | 150 | all | 1666 | 272.17 · 55.3/73.2/81.8/86.3 | 273.03 · 55.2/73.4/81.8/86.6 | 276.10 · 55.2/73.7/82.4/86.8 | 312.08 · 56.4/74.2/82.1/85.2 |
| phone | 300 | complete | 559 | 688.68 · 47.9/66.7/75.0/80.9 | 721.00 · 54.4/76.0/81.0/83.9 | 724.67 · 54.4/76.6/81.0/83.9 | 767.45 · 58.9/77.5/80.7/81.9 |
| phone | 300 | partial | 1059 | 1221.81 · 30.9/47.7/58.4/65.0 | 1240.70 · 34.7/54.4/65.3/72.0 | 1248.62 · 34.9/54.9/65.4/72.1 | 1292.80 · 37.0/56.8/65.6/71.6 |
| phone | 300 | all | 1618 | 1037.62 · 36.8/54.3/64.1/70.5 | 1061.15 · 41.5/61.9/70.8/76.1 | 1067.60 · 41.7/62.4/70.8/76.2 | 1111.29 · 44.6/63.9/70.8/75.2 |
| phone | 600 | complete | 145 | 2129.81 · 36.6/60.0/64.8/69.7 | 2191.42 · 47.6/69.0/75.2/75.9 | 2198.97 · 47.6/68.3/75.2/75.9 | 2255.89 · 49.0/66.9/73.8/76.6 |
| phone | 600 | partial | 1400 | 3217.24 · 28.2/47.3/57.5/63.7 | 3212.11 · 36.9/57.4/64.6/69.9 | 3222.51 · 36.9/57.5/64.9/70.4 | 3264.35 · 38.6/58.9/65.6/70.2 |
| phone | 600 | all | 1545 | 3115.18 · 29.0/48.5/58.2/64.3 | 3116.32 · 37.9/58.4/65.6/70.5 | 3126.45 · 37.9/58.5/65.8/70.9 | 3169.71 · 39.6/59.6/66.4/70.8 |

### Windows with zero usable pairs

Every test keeps the same original distribution for these rows.

| Reference | Age | Forecast | Count | All tests |
|---|---|---|---:|---|
| badge | 150 | complete | 8 | 390.30 · 62.5/62.5/87.5/87.5 |
| badge | 150 | partial | 13 | 856.65 · 46.2/61.5/69.2/69.2 |
| badge | 300 | complete | 1 | 364.70 · 0.0/100.0/100.0/100.0 |
| badge | 300 | partial | 17 | 2413.91 · 17.6/52.9/58.8/58.8 |
| badge | 600 | partial | 6 | 2307.13 · 50.0/66.7/66.7/66.7 |
| phone | 150 | complete | 34 | 409.57 · 61.8/64.7/73.5/76.5 |
| phone | 150 | partial | 66 | 736.68 · 36.4/57.6/66.7/71.2 |
| phone | 300 | complete | 13 | 1379.06 · 61.5/69.2/69.2/69.2 |
| phone | 300 | partial | 95 | 1794.96 · 27.4/54.7/58.9/65.3 |
| phone | 600 | complete | 1 | 373.04 · 100.0/100.0/100.0/100.0 |
| phone | 600 | partial | 103 | 4501.56 · 25.2/44.7/54.4/59.2 |
