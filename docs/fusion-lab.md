<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Test position forecasts on recorded journeys

Use the [energy score and calibration](offline-flight.md#score-the-position-distribution) together.
A lower mean score is better. The four coverage targets are 50, 80, 90 and 95 percent.
Each test uses the same withheld observations for both forecasts. Include the receiver error in the score and coverage.
Separate complete, partial and missing forecasts. Check each group by fix age. Keep whole journeys for validation.

Use the [field replay](field-twin.md) to test the six-clock firmware and combinations of evidence.
The commands below also cover the earlier two-clock experiments.

## Prepare a private work directory

Use the Europe SD edition from the journey. Set `EDITION` to its root and `CACHE` to the compact orbit file.
Set `WORK` to a new private directory. Use the project compiler cache and job scheduler for builds and replays.
Keep the inputs, scores, model selections and logs private. Run these commands from the repository root.

```sh
umask 077
mkdir -p "$WORK"
LAB="$WORK/build"
python3 tests/check_europe_badge.py "$EDITION" --cache "$CACHE" --lab-dir "$LAB"
replay() { "$LAB/europe" "$EDITION" "$LAB" "$LAB" "$CACHE" "$@"; }
```

For the optional fast atlas, add `--fast "$FAST"` to the build. Export `LILY_TEST_FAST="$FAST"` for the replays.
The host uses the badge SD reader and estimator. It completes pending reads between observations.
Panel timing, task scheduling and radio energy require a device test.

## Replay the evidence that reached the badge

Use one intact boot from a `.ride` file or an exported session directory. Set `PHONE` to the continuous phone recording.
Use UTC endpoints. Repeat `--window` in time order for the train legs. These intervals select reference times only.
Earlier observations still reach the estimator. Use `--audit` in place of `--phone FILE` for an input count alone.

```sh
python3 tests/fusion_lab.py prepare "$RIDE" "$WORK/checked.ride" \
    --phone "$PHONE" --window "$FROM" "$UNTIL" > "$WORK/refs"
replay --recorded "$WORK/checked.ride" < "$WORK/refs" > "$WORK/replay"
python3 tests/fusion_lab.py report "$WORK/replay"
```

[The decoder](../firmware/atlas_pro/src/journey_input.h) separates measurement time from delivery time.
[The host](../tests/recorded_replay.h) applies receiver readings, rider choices, sleep gaps, radio reports,
terrain observations, network positions and eligible code groups in file order.
The recorded forecast headers supply the query clock and file offsets only. A missing original marker still gives a query time.
The scorer uses the nearest phone observation within 750 ms. It reserves each reference once.
It excludes samples shared through Assist and measurement times used for network or range input.
Adjacent fixes on one phone can share errors. Use a second receiver when possible.

`all` uses every available source. `no-phone` removes phone GPS positions. `no-badge` removes onboard GPS positions.
`no-network` removes provider positions. `no-ranges` removes phone codes and rates. `no-rate` removes just the rate likelihood.
`no-counts` sets reception weight to zero and keeps the clock for directional surveys.
`no-shadows` removes terrain comparisons. `no-rf` removes both. The rider's service selections stay in all runs.
Each comparison has its own paired set. Read the missing counts first.

### Nice to Shanklin, 16–17 December 2026

The host restored all five choices, 119 phone fixes, 116 earlier badge fixes and 8,657 local surveys.
It applied 20 directional panels. A repeat produced identical score rows.
The older recorder counted 251 applied phone range groups and 93 phone sky surveys. It saved only their totals.
Keep [reconstructed range trials](rail-reception.md#check-the-two-satellite-opportunity-separately) separate from this replay.
The newer overnight recording restored and applied all nine eligible range groups and two distinct network positions.
[Type 30](offline-flight.md#replay-inputs) now stores individual phone sky surveys, including complete empty surveys.

| Full replay | Pairs | Mean score (m) | Coverage (%) |
| --- | ---: | ---: | --- |
| Complete, <10 s | 8 | 35.43 | 37.5 / 62.5 / 87.5 / 100 |
| Complete, 10–59 s | 113 | 99.99 | 46.0 / 73.5 / 84.1 / 91.2 |
| Complete, 60–299 s | 361 | 585.75 | 41.3 / 62.1 / 72.0 / 81.4 |
| Complete, 300–599 s | 188 | 1,453.82 | 46.3 / 62.8 / 70.2 / 77.1 |
| Complete, ≥600 s | 59 | 2,145.04 | 11.9 / 57.6 / 74.6 / 76.3 |
| Complete, all | 729 | 854.48 | 40.9 / 63.6 / 73.8 / 81.6 |
| Partial, all | 132 | 3,515.55 | 23.5 / 34.8 / 40.9 / 42.4 |

The full replay gave a forecast at all 861 times. Removing phone GPS left 746 missing, 112 partial and three complete pairs.
Removing badge GPS gave the same scores. The last onboard fix preceded the train legs.
With count weight zero, the complete mean was 845.59 m with 40.7 / 63.8 / 73.8 / 81.6% coverage.
With both radio inputs removed, it was 856.03 m with 41.0 / 63.8 / 73.8 / 81.6% coverage.
Removing terrain alone gave the same rounded means as the full run. Test reception on more carriages before changing its weight.

Use the [GPS vector test](rail-turns.md#test-bearings-that-reach-the-badge) to compare heading and signed turns on the same recorded inputs.

## Create controlled GPS gaps and fit the motion parameters

Use a continuous phone recording. Supply `--leg` for each train. Use `@pin` with `--choices FILE` for a recorded service selection.
Add `--reference FILE` for each independent badge boot. Keep walks and transfers outside these intervals.

```sh
python3 tests/assist_timing.py extract "$PHONE" --leg "$FROM" "$UNTIL" "$TRAIN" > "$WORK/train"
python3 tests/blackouts.py plan > "$WORK/plan"
{ tail -n +1 "$WORK/plan"; tail -n +1 "$WORK/train"; } | replay --blackouts > "$WORK/gaps"
python3 tests/blackouts.py fit "$WORK/plan" "$WORK/gaps" "$WORK/frozen.json"
python3 tests/blackouts.py report "$WORK/plan" "$WORK/gaps" --index "$(jaq -r .index "$WORK/frozen.json")"
```

For validation, extract the other journey into `$WORK/test`. Use its own time intervals and train identities.

```sh
python3 tests/blackouts.py plan --selection "$WORK/frozen.json" --stride 60 > "$WORK/check"
{ tail -n +1 "$WORK/check"; tail -n +1 "$WORK/test"; } | replay --blackouts > "$WORK/results"
python3 tests/blackouts.py report "$WORK/check" "$WORK/results" --selection "$WORK/frozen.json"
```

This test assumes the service is known. It isolates the motion forecast after a GPS observation.
The first second of every 15-second block supplies phone references only.
[The runner](../tests/blackout_replay.h) takes up to three observations from the preceding 30 seconds, one per ten seconds.
Each observation must have arrived by its sampling time. A measured fix in the last ten seconds starts a trial.
The report counts skipped starts and starts that lack references separately. These rules select experiments only.

Advance the clock by 30, 60, 120, 300, 600 and 1,800 seconds from the cutoff.
Score the first observation per receiver in the second that starts at each horizon. Preserve the exact measurement time.
Each setting gets a fresh copy of the input history. The rail graph can load more pages during the gap.
Repeated gaps can overlap. Treat their scores as correlated observations.

[The fitter](../tests/blackouts.py) tests the field settings, 14 changes to a single parameter and 24 joint settings.
The default seed is 1219. The parameters control running scatter at low and high speed, relative rate uncertainty,
speed and pace memory, velocity correlation time and future dwell weight.
Use complete phone forecasts for fitting. A candidate must preserve every complete baseline case.
Give each horizon equal weight. For each horizon, divide the mean score by the baseline mean.
Compute the mean absolute deviation of the four coverage fractions from their targets.
Require both averages to match or improve on the baseline. Minimise their sum.
The selection file records the settings, losses and time span. The report checks the actual parameters and disjoint time spans.
Use a new whole journey for the final test. Earlier journeys also informed development of the field model.

### Fit on 16–17 December and check on 13 December 2026

Use a two-minute stride for fitting and one minute for the checks. The development run had 470 trial starts.
Of these, 117 lacked a recent input and one lacked a reference. The other 352 supplied 1,912 forecasts.
All 64 Eurostar starts lacked a recent input. The sleeper supplied 326 starts and 641 of the 744 complete forecasts.
Use the separate recorded replay to check the sparse legs.

The initial test kept rail pages fixed at the cutoff. It missed 67 forecasts on the sleeper.
Allowing the reader to fetch more rail pages restored all 67 as partial forecasts.
Two runs with the field parameters gave identical results at all 1,912 times.

Setting 22 reduced the mean of the six score ratios from 1 to 0.942.
Mean absolute coverage error fell from 16.5 to 12.7 percentage points.
The candidate used scatter 6.693 and 3.972, rate deviation 1.071, memory 115.35 and 151.68 s,
correlation time 38.14 s and dwell weight 0.416. Freeze these values before the check.

| Phone references | Pairs | Mean score (m), field → trial | Field coverage (%) | Trial coverage (%) |
| --- | ---: | ---: | --- | --- |
| Development, complete | 744 | 1,073 → 1,046 | 41.3 / 64.0 / 73.3 / 78.1 | 49.1 / 73.7 / 80.7 / 84.5 |
| Development, partial | 1,168 | 2,789 → 2,711 | 35.8 / 55.4 / 64.8 / 71.2 | 41.1 / 63.2 / 72.4 / 78.0 |
| IC 641, complete | 834 | 2,014 → 1,923 | 34.2 / 57.4 / 67.2 / 71.8 | 41.0 / 64.8 / 72.2 / 75.8 |
| IC 641, partial | 37 | 567 → 606 | 37.8 / 67.6 / 75.7 / 86.5 | 59.5 / 75.7 / 83.8 / 86.5 |
| IC21, RE80 and C3, complete | 238 | 322 → 342 | 46.2 / 61.3 / 69.3 / 75.6 | 42.9 / 64.3 / 71.9 / 79.8 |

The three shorter trains had complete forecasts at all comparison times. Their individual scores all increased.
The IC 641 check also had nine complete badge references. The score increased from 118 to 140 m.
Coverage stayed at 33.3 / 55.6 / 66.7 / 66.7%. All checks had zero missing forecasts.

| IC 641 complete phone forecasts, gap | Pairs | Mean score (m), field → trial | Field coverage (%) | Trial coverage (%) |
| --- | ---: | ---: | --- | --- |
| 30 s | 155 | 59 → 57 | 57.4 / 76.1 / 89.0 / 91.0 | 65.8 / 85.2 / 92.3 / 93.5 |
| 1 min | 152 | 136 → 134 | 53.9 / 77.6 / 78.9 / 86.2 | 59.9 / 80.9 / 86.8 / 89.5 |
| 2 min | 146 | 379 → 374 | 26.0 / 68.5 / 76.0 / 79.5 | 37.7 / 71.2 / 79.5 / 82.2 |
| 5 min | 141 | 1,548 → 1,491 | 22.7 / 42.6 / 54.6 / 59.6 | 28.4 / 49.6 / 59.6 / 63.1 |
| 10 min | 129 | 3,941 → 3,696 | 16.3 / 34.1 / 51.2 / 56.6 | 21.7 / 45.7 / 53.5 / 60.5 |
| 30 min | 111 | 7,821 → 7,505 | 20.7 / 35.1 / 43.2 / 48.6 | 23.4 / 46.9 / 52.3 / 57.7 |

Keep the field settings. A long gap on the delayed train still gives an overconfident forecast.
A wider running model also increased the score at 70 complete development targets with a stationary start, from 447 to 569 m.
The next fit needs separate evidence for a stop, ordinary running and disruption.

## Check automatic service discovery

```sh
replay --discovery "$WORK/checked.ride" < "$WORK/refs" > "$WORK/discovery"
python3 tests/fusion_lab.py report "$WORK/discovery"
```

Check each `Search` row for measured visits, total matches and resident routes.
The `Candidate` rows show the first page in rank order. Slot zero means that the route is outside the resident pair.
The `State` row before each score gives the manual selection and transfer flags, visits, matches,
resident routes, partial status, speed status, local mass, rail mass and source.
Use a later rider choice as an audit label only.

For a separate test, start with an empty badge at each leg boundary.
Supply one 15-second phone window every ten minutes.
Set `--automatic` to the first request offset in seconds.

```sh
python3 tests/assist_timing.py extract "$PHONE" --leg "$FROM" "$UNTIL" - --automatic 0 |
    replay --assist-timing > "$WORK/automatic"
python3 tests/fusion_lab.py report "$WORK/automatic"
```

The test uses the UTC limits only. It keeps all unmapped legs.
The scorer reserves reference epochs before the request simulation.
Check the `Received` rows for the actual sample times and the number of resident routes.
Keep each request offset in a separate file. Use `report --pool` to pair within each file, then combine the scores.
Different offsets share the same journey. Read counts in the last column depend on cache state.
Use a fresh cache per test for I/O comparisons.

### Automatic discovery results

The `pace` test compares measured speed with the acceleration and braking profile for each timetable interval.
The stopping profile has a broad alternative for passing times and abnormal running.
The `platform` test uses one earlier position to support services with a nearby departure.
It discounts speed, position error, time since capture and the difference between the two inferred delays.
One measured burst contributes once to the proposal. Each dated service gets at most one bonus.
This keeps a brief platform fix separate from the measured dwell log.
The SD search covers the 256 retained service keys and the station index within 450 m.
A missing index match leaves the motion likelihood intact.

`combined` applies both factors. Build the optional badge trial with `-DH752_DISCOVERY_TRIAL=1`.
The regular build keeps the original weights. `temper` halves the original log odds of the first two routes.
`mild` halves those odds after both factors. `flat` gives the two selected routes equal mass at launch.
`neutral` repeats the baseline at the end. The report checks for identical controls, phone samples and rider choices.

The first moving fix after Waterloo put the Portsmouth service seventh in the original list.
The two resident routes represented other services. Both factors together put the service in the second route window.
The rider's subsequent choice supplied the label for this check.
On the 72 partial forecasts in automatic mode, the mean energy score fell from 5,168 to 3,943 m.
Coverage changed from 8/14/15/15 to 6/10/13/39 percent. The two central intervals still need work.

The following table compares the original and combined models.
The first journey uses actual delivery times. The other tests use 15-second phone windows every 600 seconds.
The simulated receiver warm-up was five seconds. Each test uses ten first-request offsets from 0 to 540 seconds in steps of 60.
Counts include repeated scores of the same observations. All tests are development results.

| Journey | Forecasts | Count | Mean energy (m) | Coverage 50/80/90/95 (%) |
|---|---|---:|---|---|
| Nice–Shanklin | complete | 729 | 854.48 → 854.50 | 41/64/74/82 → 41/64/74/82 |
| Nice–Shanklin | partial | 132 | 3516 → 2847 | 23/35/41/42 → 22/33/39/55 |
| IC 641 | complete | 5 | 141 → 141 | 20/40/40/40 → 20/40/40/40 |
| IC 641 | partial | 6917 | 1381 → 1332 | 38/65/78/86 → 39/66/79/86 |
| IC21, RE80 and C3 | complete | 172 | 1776 → 1776 | 18/24/26/33 → 18/24/26/33 |
| IC21, RE80 and C3 | partial | 2079 | 1263 → 1197 | 55/76/83/88 → 55/76/84/88 |

Both versions missed 0, 188 and 679 forecasts respectively. The simulated first request can follow several reference times.
For partial forecasts, the results depend on the age of the last fix:

| Journey | Age (s) | Count | Mean energy (m) | Coverage 50/80/90/95 (%) |
|---|---:|---:|---|---|
| Nice–Shanklin | 10–59 | 8 | 80 → 35 | 75/88/100/100 → 75/88/100/100 |
| | 60–299 | 46 | 1570 → 1171 | 26/37/41/41 → 22/30/37/65 |
| | 300–599 | 65 | 5293 → 4223 | 18/31/31/32 → 18/31/31/42 |
| | 600+ | 13 | 3628 → 3628 | 8/15/54/62 → 8/15/54/62 |
| IC 641 | 0–9 | 64 | 22 → 22 | 88/91/100/100 → 88/91/100/100 |
| | 10–59 | 606 | 63 → 62 | 61/81/92/96 → 61/81/92/96 |
| | 60–299 | 2451 | 579 → 588 | 39/67/81/89 → 39/67/81/88 |
| | 300–599 | 2817 | 1748 → 1748 | 36/66/78/85 → 39/66/78/85 |
| | 600+ | 979 | 3236 → 2867 | 21/49/63/76 → 23/53/66/77 |
| IC21, RE80 and C3 | 0–9 | 51 | 40 → 40 | 86/96/98/98 → 84/96/98/98 |
| | 10–59 | 176 | 91 → 80 | 65/86/92/96 → 66/87/93/97 |
| | 60–299 | 705 | 422 → 405 | 52/70/78/84 → 53/72/79/85 |
| | 300–599 | 588 | 601 → 572 | 40/66/78/84 → 39/67/78/85 |
| | 600+ | 559 | 3502 → 3310 | 69/87/92/92 → 67/86/91/92 |

The first two offsets made `mild` look promising. At ten offsets it raised the partial score on the three shorter services to 1,353 m.
The combined test also had individual regressions. At a 420-second offset, the IC 641 partial score rose by 346 m.
Keep a new journey for validation. Test the period before the first moving observation separately.
A stationary fix alone leaves the departure time and route unresolved.
See [service odds](route-odds.md) for the separate tests with two to six services and learned weights.

## Allow a departure after a stationary fix

Use the same `--discovery` and `--automatic` tests as above. See [Assist timing](assist-timing.md#request-a-fix-after-a-predicted-departure)
for a separate experiment with a known train.

The [rail model](../tools/ridebook/rail_fan.hpp) keeps the measured position, time and speed.
Before it has a service clock, the train can wait or leave in either direction.
The probability of departure by age `t` seconds is `p × (1 − exp(−t / 300))` at rest.
Use `wait` for p = 0.45, `leave` for p = 0.80 and `all` for the baseline value of zero.
The [`empirical` trial](station-waits.md#before-service-identification) also uses actual stop durations and the measured wait.
The `WaitClock` rows give the estimated stand in seconds and the probability of departure within two minutes.
The departure adds a normal acceleration towards 18 m/s. Its effect decreases as measured speed increases.
The model pairs larger progress with higher quantiles of the original motion distribution.
At a switch, only the probability that reaches it can take a branch. Graph limits can make the forecast partial.

### Nice to Shanklin, original evidence

At the 108 automatic queries, the mean energy score changed from 4,028 to 3,931 m with `wait`.
Coverage changed from 8/20/21/22 to 9/20/21/24%. With `leave`, the score was 3,724 m
and coverage was 8/26/39/50%. The 95% region still missed half of the withheld positions.

The table includes rider choices. A pair is partial when either forecast is partial.
The wider model made 36 complete forecasts partial. Both models gave a forecast at all 861 query times.
All 753 forecasts with a rider selection kept the same scores.

| Group | Pairs | Mean score (m), field → leave | Coverage 50/80/90/95 (%) |
|---|---:|---|---|
| Complete | 693 | 808 → 808 | 43/65/76/84 → 43/65/76/84 |
| Partial | 168 | 3,137 → 2,941 | 20/35/39/41 → 20/38/51/59 |
| Partial, 10–59 s | 8 | 80 → 80 | 75/88/100/100 → 75/88/100/100 |
| Partial, 60–299 s | 58 | 1,264 → 1,229 | 22/45/48/50 → 22/45/50/66 |
| Partial, 300–599 s | 87 | 4,593 → 4,260 | 16/25/25/26 → 16/31/45/49 |
| Partial, 600+ s | 15 | 3,565 → 3,437 | 7/20/53/60 → 7/27/60/67 |

Check stationary and walking intervals with `replay --rest-departures` in place of `replay --rest` below.
The report checks that a second field run gives identical forecasts.
At rest, all four automatic runs gave 16.97 m and 85/95/97/97% coverage on 142 complete forecasts.
On the walk all gave 23.98 m and 71/83/89/93% on 82 complete forecasts.
They gave 21.10 m and 83/97/99/100% on 75 partial forecasts. All queries had forecasts.
The `empirical` trial reproduced these results. These checks cover up to 90 seconds of silence.
Use a long platform wait on a new journey to test the trial.

## Test stationary periods and receiver drift

```sh
python3 tests/fusion_lab.py mobility "$RIDE" "$FROM" "$UNTIL" > "$WORK/movement"
replay --rest < "$WORK/movement" > "$WORK/rest"
python3 tests/fusion_lab.py rest "$WORK/rest"
```

Alternate 90 seconds of onboard input and 90 seconds of withheld observations. Score at 5, 15, 30, 60 and 90 seconds of fix age.
[The trial](../tests/rest_replay.h) changes only the area component of the position distribution.
It keeps the rail probability. Speed and position consistency change the odds of standing still.
The odds can recover after a departure or a new stop. The trial combines the position moments of the two states.

`field` uses the current filter. `white` adds a stationary state with independent position noise.
`drift` estimates the physical position with a 25 m receiver bias that decays over 180 seconds.
`repeat` predicts the position the same receiver will report, including the remaining bias.
The last comparison measures repeatability. An independent reference is necessary to measure the true position error.

### Between trains, 18–19 December 2026

| Recording | Method | Complete | Mean score (m) | Coverage (%) |
| --- | --- | ---: | ---: | --- |
| At rest | field | 142 | 16.84 | 83.8 / 95.1 / 96.5 / 97.2 |
| At rest | white | 142 | 14.74 | 71.8 / 90.1 / 93.7 / 95.8 |
| At rest | drift | 142 | 20.85 | 63.4 / 88.7 / 93.7 / 95.1 |
| At rest | repeat | 142 | 15.14 | 85.2 / 95.1 / 96.5 / 97.2 |
| Walk | field | 157 | 22.56 | 73.9 / 89.8 / 92.4 / 96.2 |
| Walk | white | 157 | 22.69 | 73.2 / 88.5 / 90.4 / 94.9 |
| Walk | drift | 157 | 24.58 | 72.0 / 87.3 / 91.1 / 93.0 |
| Walk | repeat | 157 | 22.89 | 72.6 / 88.5 / 91.1 / 94.3 |

All Between trains forecasts were complete. At rest after 90 seconds, the mean changed from 31.14 to 27.41 m with `white`.
Coverage changed from 85.7 / 96.4 / 96.4 / 96.4 to 71.4 / 92.9 / 96.4 / 96.4% on 28 pairs.
The automatic walk test gave 82 complete and 75 partial forecasts. Both modes had zero missing forecasts.
Keep the field model for travel. Test station stops against a separate receiver and measured [phone motion](rail-turns.md).
