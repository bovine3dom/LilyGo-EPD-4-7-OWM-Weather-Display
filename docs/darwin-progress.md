<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Use departure history to forecast progress

The last two departure delays help predict the time at the next station.
They also help at a timing point between stations.
The strongest reason to keep both is the uncertainty after a disruption.

At 16,882 departures in the British check sample, the train had lost at least two minutes since the previous departure.
Of these departures, **2.38%** lost at least five more minutes before arrival. **28.11%** recovered at least two minutes.
The rates were 0.59% and 17.35% for 186,467 departures with a change of at most one minute in either direction.
Both tails matter. These are sample rates across all distances and initial delays.

## Test design

Use the [Darwin reader](../tools/ridebook/darwin_progress.py) with the local datagrabber archive.
Train on 16, 19 and 21 November 2026. Check on 26 and 29 November and 1 December 2026.
Use departures scheduled from 10:00 through 16:59 on the service date. Use GMT dates to match the archive clock.
Read files for hours 07 through 22 to include earlier calls and delayed reports.

* Combine train status updates by service date, run ID and scheduled visit. Apply actual times and withdrawals in order.
  Keep a forecast-only visit as a boundary. Use adjacent public visits in this record.
  Require two different stations, unique visit times and a scheduled run of 1–60 minutes.
* For an arrival, use the public departure and arrival times (`ptd`, `pta`) and their actuals.
  For a pass, select the working pass time (`wtp`) closest to the scheduled midpoint inside the leg.
  Select the point by the timetable before checking for its actual. Keep half minutes in the working times.
  The pass test can use a leg with a missing arrival report.
* Use the change in lateness from the previous public departure to the current one.
  Allow up to 60 scheduled minutes between these departures. Give missing history its own group.
  The target is the actual delay at the selected event minus the current departure delay.
  Each comparison uses exactly the same observations.

The training sample has 267,185 arrivals and 86,178 passes.
The check sample has 266,708 eligible legs. For arrivals, 29,801 lacked an actual and 468 had reversed times.
For passes, 176,740 lacked a timing point. A further 11,756 lacked an actual and 58 had reversed times.
The two tests can use the same leg. Reports on the same line can share a disruption.

## Compare distributions

Start with the histogram of all delay changes. Group the reports by scheduled time to the target.
Then subdivide each group by current departure delay. Compare two further divisions:

1. **History** uses only the availability of the previous departure.
2. **Trend** uses the size and direction of the change, or the missing-history group.

For each division, add 200 observations distributed like the parent group.
This preserves rare outcomes and gives a forecast for each check event.
Use the one-dimensional mean energy score (CRPS) in minutes. A lower value is better.
For the 50/80/90/95% central intervals, integrate the probability rank over ties at the reported minute.
This accounts for a large mass at exactly zero delay change.

| Target | Reports | Duration | + current delay | + history | + trend | Trend coverage (%) |
| --- | ---: | ---: | ---: | ---: | ---: | --- |
| Arrival | 236,439 | 0.61875 | 0.59794 | 0.59473 | 0.58612 | 50.09 / 80.01 / 89.93 / 94.89 |
| Pass | 78,154 | 0.60921 | 0.58916 | 0.58532 | 0.57856 | 50.40 / 80.25 / 90.04 / 94.91 |

The trend score improved over current delay alone on each check date for both targets.
The overall coverage hides a difference after a further loss of at least two minutes since the previous departure.

| Target after a loss | Reports | Model | Mean score (min) | Coverage (%) |
| --- | ---: | --- | ---: | --- |
| Arrival | 16,882 | Duration | 0.94151 | 44.30 / 73.88 / 84.74 / 90.94 |
| | | + current delay | 0.92532 | 46.53 / 75.92 / 86.31 / 92.23 |
| | | + trend | 0.91853 | 49.11 / 78.70 / 88.77 / 94.13 |
| Pass | 8,091 | Duration | 0.74601 | 46.60 / 75.28 / 86.08 / 92.12 |
| | | + current delay | 0.73517 | 47.90 / 77.31 / 87.65 / 93.26 |
| | | + trend | 0.73147 | 48.58 / 78.63 / 88.79 / 93.98 |

Check the horizon separately. Long runs still have too little coverage at some levels.

| Target and scheduled time | Reports | Duration score | Trend score | Trend coverage (%) |
| --- | ---: | ---: | ---: | --- |
| Arrival, <5 min | 140,347 | 0.43298 | 0.39881 | 49.94 / 79.92 / 89.90 / 94.88 |
| Arrival, 5 to <15 min | 81,905 | 0.77163 | 0.74046 | 50.45 / 80.31 / 90.10 / 95.01 |
| Arrival, 15–60 min | 14,187 | 1.57376 | 1.54803 | 49.49 / 79.14 / 89.16 / 94.33 |
| Pass, <5 min | 51,383 | 0.49252 | 0.45822 | 50.45 / 80.37 / 90.13 / 94.98 |
| Pass, 5 to <15 min | 24,920 | 0.80019 | 0.77566 | 50.20 / 80.14 / 89.95 / 94.82 |
| Pass, 15–60 min | 1,851 | 1.27733 | 1.26541 | 51.63 / 78.34 / 88.93 / 94.31 |

## Test an imprecise clock

Round each departure delay separately to the nearest five minutes. Fit the tables again.
Use the rounded departure as the reference for the target. Keep the actual event at its original precision.
This retains the starting time error in the score.

| Target | Current delay | History | Trend | Trend coverage (%) |
| --- | ---: | ---: | ---: | --- |
| Arrival | 0.80902 | 0.80791 | 0.78385 | 49.76 / 79.80 / 89.81 / 94.85 |
| Pass | 0.80651 | 0.80415 | 0.78262 | 49.80 / 79.79 / 89.90 / 94.95 |

The shared departure time, minute rounding and timetable allowances can all produce apparent recovery.
This trial measures the timing of reported events. The badge must also infer when the train left each station.
The [running clock](../tools/ridebook/darwin_prior.hpp) now uses the learned law as a trial transition between calls.
Each motion path has its own departure history. Keep [station waits](station-waits.md) separate from the next run.

## Size of the offline model

The one-minute training tables take **35,175 bytes** together: 17,969 for arrivals and 17,206 for passes.
Each file contains only training counts. The history control is separate from the trend model.
The replay can change the smoothing strength after export.
Use the files as private test data. The live badge still uses its field settings.

The little-endian `DP01` header has a 16-bit event code (arrival 0, pass 1) and a 16-bit rounding step in minutes.
Then 392 unsigned 32-bit offsets delimit 391 histograms. Offsets start at the first histogram byte.
Store the global histogram first, then six duration rows, 48 duration and delay rows, and 336 full rows.
The last feature varies fastest. Use [the feature bands](../tools/ridebook/darwin_progress.py) in increasing order.
The last change band holds missing history. An empty row inherits the parent distribution.

Each entry gives a signed 16-bit delay change in half minutes and a count byte.
A count byte of 255 introduces the full unsigned 32-bit count. This keeps both tails at the source resolution.

## Check the small table on the badge motion grid

The decoder pools the counts with the same parent weights as the archive test.
It spreads each tie over its reporting interval. This is one minute for arrivals and half a minute for passes.
It samples 25 quantiles at the boundaries of the 24 motion cells. Each outer endpoint uses half the outer cell mass.
The straight segments between quantiles approximate the tails and the peaks.
[Measure this loss](../tests/check_darwin_bank.py) at the archive resolution, with the original check days.

| Target | Events | Score with delay (min) | Score with trend (min) | Trend coverage (%) |
| --- | ---: | ---: | ---: | --- |
| Arrival | 236,439 | 0.59833 | 0.58641 | 51.41 / 81.56 / 91.18 / 95.80 |
| Pass | 78,154 | 0.58937 | 0.57873 | 51.36 / 81.36 / 90.92 / 95.68 |

The timing benefit survives the conversion. The small table gives slightly wide intervals.

## Use the clock in the position model

At each public departure, use the known departure delay or the delay on that path.
For a missing observation at a previous call, average over the changes in the archive.
For a service start, use the group with an unavailable previous departure.
A projected departure affects the next transition on its own path. The observation log stays intact.

Use the same probability rank for the arrival and the intermediate pass. Use half the scheduled run for the pass time.
The pass contributes 35% of the adjustment. These are two views of one running time.
The weight starts at 0.35. Multiply it by `run / (run + 60)` for a run in seconds.
Above one hour, divide by `1 + ((run − 3600) / 3600)²` to reduce extrapolation.
The clock applies to the whole public leg, including intermediate timing points.
Keep the measured velocity, line limits, braking, departure rule and dwell model.
The map, radio likelihoods and call sheet use the same paths.

[The comparisons](../tests/darwin_trial.h) include three methods:

* `darwin` blends seconds per metre at the same percentile. `arrival` and `passing` each use one target.
  `gentle` starts at weight 0.10. `no-trend` uses the duration and delay groups.
* `relative` takes the difference between the conditional and usual delay changes at the same percentile.
  Divide by scheduled time and apply `asinh` to limit the effect of long delays.
  Multiply the existing speed scale by `exp(−weight × adjustment)`.
* `increment` uses the same formula with the full conditional change. `neutral` uses weight zero.

### Recorded Nice to Shanklin journey, 16–17 December 2026

Replay the [original inputs](fusion-lab.md#replay-the-evidence-that-reached-the-badge).
Use the full spatial energy score in metres and the same withheld phone positions with receiver error.
All 861 forecasts paired. The neutral control reproduced the field results. The four coverage targets are 50/80/90/95%.

| Forecasts | Pairs | Field → relative score | Field coverage (%) | Relative coverage (%) |
| --- | ---: | ---: | --- | --- |
| Complete | 729 | 854.48 → 857.41 | 40.9 / 63.7 / 73.8 / 81.6 | 40.9 / 62.1 / 73.8 / 81.6 |
| <10 s | 8 | 35.43 → 35.51 | 37.5 / 62.5 / 87.5 / 100 | 37.5 / 62.5 / 87.5 / 100 |
| 10–59 s | 113 | 99.99 → 100.04 | 46.0 / 73.5 / 84.1 / 91.2 | 46.0 / 73.5 / 84.1 / 91.2 |
| 60–299 s | 361 | 585.75 → 585.13 | 41.3 / 62.1 / 72.0 / 81.4 | 41.3 / 62.1 / 72.0 / 81.4 |
| 300–599 s | 188 | 1,453.82 → 1,453.36 | 46.3 / 62.8 / 70.2 / 77.1 | 46.3 / 62.8 / 70.2 / 77.1 |
| ≥600 s | 59 | 2,145.04 → 2,186.48 | 11.9 / 57.6 / 74.6 / 76.3 | 11.9 / 39.0 / 74.6 / 76.3 |
| Partial | 132 | 3,515.55 → 3,512.01 | 23.5 / 34.9 / 40.9 / 42.4 | 23.5 / 34.9 / 40.9 / 42.4 |

The direct blend scored 860.24 m on complete forecasts, with coverage 37.2 / 62.1 / 74.2 / 81.5%.
The increment scored 865.24 m with coverage 40.2 / 64.8 / 74.2 / 81.9%.
On the two longer British samples the relative scores changed from 882.70 to 898.37 m and from 101.13 to 99.58 m.

In [controlled gaps](fusion-lab.md#create-controlled-gps-gaps-and-fit-the-motion-parameters), the results varied by journey.
Use a 120 s stride for 16–17 December and 60 s for 13 December. All targets paired.

| Phone forecasts | Pairs | Field → relative score (m) | Field coverage (%) | Relative coverage (%) |
| --- | ---: | ---: | --- | --- |
| Nice–Shanklin, complete | 744 | 1,073.08 → 1,073.51 | 41.3 / 64.0 / 73.3 / 78.1 | 41.0 / 63.7 / 73.3 / 78.1 |
| Nice–Shanklin, partial | 1,168 | 2,788.72 → 2,788.71 | 35.8 / 55.4 / 64.8 / 71.2 | 35.8 / 55.4 / 64.8 / 71.2 |
| IC 641, complete | 834 | 2,014.29 → 2,000.75 | 34.2 / 57.4 / 67.2 / 71.8 | 34.8 / 57.6 / 67.6 / 72.3 |
| IC 641, partial | 37 | 567.35 → 556.35 | 37.8 / 67.6 / 75.7 / 86.5 | 43.2 / 75.7 / 83.8 / 91.9 |
| Other legs, complete | 238 | 321.90 → 321.50 | 46.2 / 61.3 / 69.3 / 75.6 | 45.8 / 60.9 / 68.1 / 75.6 |

Keep the field model for daily use. The next check needs a new British journey with measured departure times.
Compare the departure clock and the position along each leg separately.

## Reproduce the test

Set `ARCHIVE` to the datagrabber root and `WORK` to a new private directory.
Install `orjson` and `zstandard`. Use a single-thread job with the project scheduler.
Only aggregate counts go into the CSV files. Use Bash for the date lists.

```sh
tool=tools/ridebook/darwin_progress.py
python3 "$tool" extract "$ARCHIVE/data/gb_darwin_realtime_push" "$WORK" \
    --day 2026-11-{16,19,21,26,29} 2026-12-01
for kind in arrival pass; do
    for step in 1 5; do
        python3 "$tool" report --train "$WORK/$kind"-2026-11-{16,19,21}.csv \
            --check "$WORK/$kind"-2026-{11-26,11-29,12-01}.csv --step "$step" \
            --pack "$WORK/$kind-$step.dp01"
    done
done

export PATH=/usr/lib/ccache/bin:$PATH
g++ -std=c++17 -O2 tests/test_darwin_prior.cpp -o "$WORK/bank"
for kind in arrival pass; do
    python3 tests/check_darwin_bank.py "$WORK/bank" \
        --train "$WORK/$kind"-2026-11-{16,19,21}.csv --check "$WORK/$kind"-2026-{11-26,11-29,12-01}.csv
done
```

Prepare `replay`, `checked.ride`, `refs` and `train` with the [host setup](fusion-lab.md). Use the same `WORK`.

```sh
replay --darwin-recorded "$WORK" "$WORK/checked.ride" < "$WORK/refs" > "$WORK/timing"
python3 tests/fusion_lab.py report "$WORK/timing"
{ printf '120 '; tail -n +1 "$WORK/train"; } | replay --darwin-gaps "$WORK" > "$WORK/timing-gaps"
python3 tests/blackouts.py trial "$WORK/timing-gaps"
```

For an experimental `h752_europe` build, set `LILY_DARWIN_TRIAL` to the directory with the two one-minute files.
The build includes private aggregate counts. The relative trial needs about 78 kB of PSRAM for both tables.
The fast Europe image used 6,501,232 bytes with the trial and 6,464,224 bytes with field settings.
The serial log shows the allocation result. A plain build uses the field model.
