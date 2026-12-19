<!-- SPDX-License-Identifier: GPL-3.0-only -->
# How long will a train stay at a station?

A fix at a platform gives a time when the train was there.
The train could have arrived several minutes earlier.
Long stops have more chances to appear in a position sample.
The [badge](../tools/ridebook/rail_traffic.hpp) accounts for this from the first observation.

For travel between calls, see [departure history and intermediate timing points](darwin-progress.md).

## Before service identification

The [departure trial](../tools/ridebook/rail_departure.hpp) applies to the local rail part of the position distribution.
It uses the same coefficients for every railway. A timed route uses the scheduled stop model below.
The [running-time experiment](darwin-progress.md) has its own switch.

Set `PLATFORMIO_BUILD_FLAGS=-DH752_DEPARTURE_TRIAL` for the Europe SD build.
The badge uses 14 survival values in flash. It can run offline with any timetable edition.
The source of the first fit is Darwin, which reports British train movements.
Other sources can supply actual stop durations. Keep forecast times separate from actual events.

For a public stop of length `d`, a random observation can start at `max(0, d − t)` different seconds
and still include another observation `t` seconds later. Use seconds throughout:

```text
J(t) = sum(max(0, d − t)) / sum(d)
S(t) = b × J(t) + (1 − b) × exp(−t / 300)
P(clock departure within x | observed stop t) = p × (1 − S(t + x) / S(t))
```

* Interpolate `J` between the fitted points. Beyond 30 minutes use an inverse-square tail with the same initial slope.
* Start with `b = 0.5` for public stops. The exponential term allows for other waits, including boarding.
  The observed duration changes the relative odds of both waits.
* Use `p = 0.8` for the contribution of the clock. The other 20% keeps the receiver projection.
  Apply this weight after conditioning on duration. A long wait can precede a departure from the origin.
  Both weights are trial settings. The public stop fit estimates only `J`.
* The [stand filter](../tools/ridebook/rail_evidence.hpp) estimates the duration and probability of a continuous stop.
  Use their product for `t`. A later position without speed reduces this duration with a 180-second decay time.
  Reprocess the 80-epoch history in measurement order for late fixes. A display update leaves `t` unchanged.
* The [rail projection](../tools/ridebook/rail_fan.hpp) shares the wait quantiles across possible tracks and display frames.
  The speed response reduces extra motion as measured speed increases. The off-rail distribution stays separate until the final mixture.
  Check the [recorded clock values](offline-flight.md#score-a-frozen-european-forecast) against the reference journey.

### Fit and check the public stop curve

Use the [fitter](../tools/ridebook/stop_survival.py) with the archive reader below. Run one job with one thread.

```sh
python3 tools/ridebook/stop_survival.py --darwin "$ARCHIVE/data/gb_darwin_realtime_push" \
  --fit 2026-11-16 2026-11-19 2026-11-21 --check 2026-11-26 2026-11-29 2026-12-01
python3 tools/ridebook/stop_survival.py --fit training.csv --check validation.csv
```

For other networks, supply `dwell_s` in seconds and an optional `count` for each duration.
Use one actual arrival and departure pair per public visit. Keep whole services in one set.
To check the British fit on another network, keep the three training dates and use `--check other-network.csv`.
The fitter accepts dates and CSV files together. It reports empty duration groups separately.
Check the printed values against `publicStop` when changing the fit.

The training dates supplied 172,729 pairs and the check dates supplied 152,037 pairs.
The reader counted 17,718 incomplete and 1,938 reversed pairs separately.
The times have minute precision. The 28,075 training and 25,024 check pairs with equal times contribute zero observed seconds.
The check estimates the time left in a known public stop. The comparison uses a 300-second exponential wait.
Use the one-dimensional energy score (CRPS) in seconds and central intervals at 50/80/90/95%.

| Observed s | Exposure min | Chance of 120 s more | CRPS, exponential → fitted | Coverage %, exponential → fitted |
|---:|---:|---:|---:|---|
| 0 | 206,282 | 16.3% | 117.00 → 53.06 | 26/66/84/92 → 50/80/90/95 |
| 60 | 79,269 | 25.0% | 127.77 → 81.83 | 29/67/84/92 → 50/80/90/95 |
| 120 | 33,706 | 40.5% | 145.00 → 125.47 | 39/73/86/92 → 49/80/90/95 |
| 300 | 10,111 | 60.2% | 203.42 → 201.55 | 47/76/86/91 → 51/81/92/96 |
| 600 | 3,166 | 70.1% | 320.42 → 308.57 | 41/67/78/85 → 52/82/93/97 |

The `first` control uses the same fitted curve at every observation. It ignores the observed duration.
After two minutes, its score was 138.65 s and coverage was 36/62/78/88%.
After ten minutes, its score was 417.24 s and coverage was 18/36/52/65%.
The duration helps most on long waits. The sample also gets smaller as the wait increases.

### Check the full position distribution

Run the [automatic matching tests](fusion-lab.md#allow-a-departure-after-a-stationary-fix) with and without a timed route.
Compare `all` with `empirical` at the same times. Include phone receiver error. Use mean energy score in metres.
Coverage targets are 50/80/90/95%. A pair is partial when either distribution is partial.

**Nice to Shanklin, 16–17 December.** All 861 forecasts paired. All 753 forecasts with a rider selection kept the same scores.
The trial made 36 complete forecasts partial. All 108 automatic pairs were partial.
An earlier trial conditioned the chance of continued rest on the observed duration too.
That trial gave 4,002 m and 9/20/22/22% automatic coverage. The field baseline gave 4,028 m and 8/20/21/22%.
The revised trial gave 3,739 m and 8/23/37/48%. The exponential `leave` trial gave 3,724 m and 8/26/39/50%.
The host build with the badge switch enabled matched the 861 trial scores, coverage ranks and service states.
Use this journey for development. Reserve the next journey for validation.

| Scope and fix age | Pairs | Mean score, baseline → trial | Coverage %, baseline → trial |
|---|---:|---:|---|
| Complete | 693 | 808 → 808 | 43/65/76/84 → same |
| Complete, <10 s | 8 | 35 → 35 | 38/63/88/100 → same |
| Complete, 10–59 s | 113 | 100 → 100 | 46/73/84/91 → same |
| Complete, 60–299 s | 349 | 603 → 603 | 42/62/72/81 → same |
| Complete, 300–599 s | 166 | 1,312 → 1,312 | 51/70/78/86 → same |
| Complete, 600+ s | 57 | 2,110 → 2,110 | 12/58/75/77 → same |
| Partial | 168 | 3,137 → 2,951 | 20/35/39/41 → 20/36/49/58 |
| Partial, 10–59 s | 8 | 80 → 80 | 75/88/100/100 → same |
| Partial, 60–299 s | 58 | 1,264 → 1,230 | 22/45/48/50 → 22/45/48/66 |
| Partial, 300–599 s | 87 | 4,593 → 4,276 | 16/25/25/26 → 16/28/44/47 |
| Partial, 600+ s | 15 | 3,565 → 3,444 | 7/20/53/60 → 7/27/60/67 |

**13 December, Switzerland, Italy and France.** Use IC21 667, RE80 25519, IC 641 and C3 86076.
Simulate 15-second phone requests every ten minutes with a five-second warmup. Pool initial offsets of 0 and 300 seconds.
Both models missed 98 forecasts. The two offsets use the same journeys. The exponential model scored 1,329 m
and 40/64/79/84% on the partial pairs. The trial gave a higher score on the eight complete pairs and on long gaps.

| Scope and fix age | Pairs | Mean score, baseline → trial | Coverage %, baseline → trial |
|---|---:|---:|---|
| Complete | 8 | 24.86 → 35.52 | 100/100/100/100 → same |
| Complete, <10 s | 1 | 17.30 → 17.30 | 100/100/100/100 → same |
| Complete, 10–59 s | 3 | 18.01 → 19.35 | 100/100/100/100 → same |
| Complete, 60–299 s | 4 | 31.88 → 52.20 | 100/100/100/100 → same |
| Partial | 1,902 | 1,355 → 1,324 | 40/64/77/83 → 40/64/78/85 |
| Partial, <10 s | 26 | 22.17 → 22.15 | 92/100/100/100 → same |
| Partial, 10–59 s | 164 | 74.23 → 74.12 | 54/79/89/96 → 54/79/89/98 |
| Partial, 60–299 s | 689 | 531 → 520 | 43/64/81/87 → 43/64/82/89 |
| Partial, 300–599 s | 765 | 1,728 → 1,660 | 34/60/73/78 → 34/61/75/82 |
| Partial, 600+ s | 258 | 3,397 → 3,404 | 40/60/71/75 → 40/60/71/77 |

## What the station reports show

Use [the archive reader](../tools/ridebook/dwell_delays.py) with the local datagrabber archives.
The Darwin reader needs `orjson` and `zstandard`. The RFI reader needs `duckdb` and `pyarrow`.
Run each command as a single-thread job with the project scheduler.

```sh
python3 tools/ridebook/dwell_delays.py darwin "$ARCHIVE/data/gb_darwin_realtime_push" --day 2026-11-18
python3 tools/ridebook/dwell_delays.py rfi "$HOME/projects/on_voie_tous/rfi/hive"
```

**Britain.** Use public departures from 11:00 to 15:59 UTC on six winter dates in 2026.
Join actual arrival and departure by service, station and both public times.
Apply updates and withdrawals in order. Each call contributes once. Times have minute precision.
The sample has 348,044 pairs. The reader counted 16,673 incomplete pairs and 2,029 reversed pairs separately.
Four malformed records occurred on 25 November.

Let `a` and `d` be the arrival and departure delays.
Use `d − max(0, a)` for the extra minutes. This allows for the public departure time after an early arrival.
A value below zero can indicate recovery or early departure.

| Arrival delay | Calls | At least 5 extra min | At least 10 extra min |
|---|---:|---:|---:|
| Below 5 min, including early | 310,559 | 994 (0.32%) | 227 |
| 5–14 min | 30,899 | 240 (0.78%) | 60 |
| 15 min or more | 6,586 | 109 (1.66%) | 26 |

The rate for the last group varied. It was 2.78% on 18 and 21 November together.
It was 0.86% on 25 November and 3 December, and 1.80% on 28 November and 4 December.
Trains can share one disruption. Treat the rates as estimates for the initial model.

On 28 November and 4 December, select calls with two scheduled minutes and an arrival at or after the public time.
For each actual dwell `D`, count `max(0, D − t)` minutes that can contain an observed span of `t` minutes.
Count `max(0, D − t − 5)` minutes that can also contain a further five minutes.
Divide the sums to estimate the chance of a further five minutes at a random observation.

| Arrival delay | First sample | After two observed minutes |
|---|---:|---:|
| 0–4 min | 144/4,875 (2.95%) | 83/791 (10.49%) |
| 5–14 min | 60/1,810 (3.31%) | 35/372 (9.41%) |
| 15 min or more | 29/669 (4.33%) | 15/179 (8.38%) |

These denominators count minutes. The last row contains only 278 calls.
The observed duration gives useful information even when the arrival delay is small.

**Italy.** Use the RFI training export from `on_voie_tous` for 152 stations.
It covers parts of 30 March through 5 October 2026. The export selects services with platform data.
Use its last available training snapshot close to the estimated departure.
Match service day, train number, carrier and destination. Require different stations and 5–60 scheduled minutes between reports.
The 47,514 pairs include travel time, recovery and revisions to the board.
The reported delay increased by at least five minutes in 3,074 of 41,411 pairs (7.4%) below five minutes of initial delay.
At 15 minutes or more, the rate was 116 of 799 (14.5%). Use these reports for delay evolution only.

## Model

* [Yuan, Goverde and Hansen](https://www.witpress.com/Secure/elibrary/papers/CR02/CR02096FU.pdf)
  found different distributions for late arrival and extra dwell at The Hague HS.
* [Monechi and colleagues](https://arxiv.org/abs/1707.08632) found a longer tail on the late side in Italy and Germany.
  They studied increases and recovery between stations separately.
* [Lindfeldt](https://www.witpress.com/Secure/elibrary/papers/CR06/CR06051FU1.pdf) relates crossing delays to
  the two trains' timing and the layout of a single-track line.

The following distribution is an engineering choice for the badge.
It describes possible additional seconds `H` at a regular passenger call.
Keep probability `1 − p` at zero. Use this survival law for `x ≥ 0`:

```text
P(H > x) = p × (b / (b + x))³
E[H] = p × b / 2
```

Use the median service delay in seconds, with a minimum of zero.
The [field settings](../tools/ridebook/rail_fusion.hpp) move `p` from 0.09 towards 0.23 and `b` from 150 towards 270 seconds.
Both responses reach half their change at 900 seconds of delay.

For a planned stop of length `L` and an observed span `t`, the probability of at least `r` more seconds is:

```text
J(t) = max(0, L − t) + E[H] × (b / (b + max(0, t − L)))²
P(remaining > r | present throughout t) = J(t + r) / J(t)
```

Use the inverse of this law on the existing ordered trajectories.
For the infinite endpoint, use the centre probability of the first cell.
The finite set of trajectories limits the duration of the longest wait in the forecast.
Restrict the observed span to time since scheduled arrival. Preserve the public departure constraint.
A rider's boarding interval supplies the first release time.
Use the latest of the release requirements on each path. This avoids charging twice for the same wait.
Only observations can add a visit to the trip log.

For a future stop, the running time and wait share one motion percentile.
Use half the additional seconds to reduce the effect of this correlation.
Share one extra wait across successive calls until a new anchor.
The first trial used the full extra time. On the IC badge references it raised the all-times score from 490.71 to 498.57 m.
The smaller allowance limits that cost. Both settings need a new journey for validation.

### Opposing traffic

Use the [outgoing track and timetable overlap](rail-fusion.md#test-opposing-traffic-on-single-track) from the current SD window.
Mix local and hourly exposure equally. Use the same delay for all trajectories to keep the order across sharp peaks.
Multiply the odds of an extra wait by `1 + exposure × weight`.
The weight rises from 0.1 towards 1. It reaches half its change at 1,200 seconds of delay.
Use the general wait distribution when the card lacks a matching traffic table.
The card describes a possible conflict. The actual position of the opposing train remains unknown.

## Test with fixed phone searches

Use [the two Assist recordings](assist-timing.md#recordings-and-measures).
Compare the same withheld observations with receiver uncertainty.
Use five initial cooldowns for each leg. These are repeated tests of two journeys.
Both journeys informed the model. Reserve a new journey for independent validation.
The IC badge and phone had different periods of reception.

Each cell gives **mean energy score in metres · coverage in percent at 50/80/90/95%**.
A smaller score is better. Compare coverage with the four target percentages.
Use the earlier model's measurement age. Put a reference in the partial group if any version has a partial forecast.
The station group uses a radius of 500 m around public stops for scoring only.

All four versions used the same searches and the same replies.
IC had 118 searches and 92 positions. NS had 426 searches and 342 positions.
All reference times had forecasts. The partial forecasts were all away from stations.

| Journey / receiver | Forecast | Group | Samples | Earlier | New |
|---|---|---|---:|---|---|
| IC / badge | complete | station | 545 | 81.96 · 26.2/62.4/70.1/75.8 | 82.56 · 26.2/62.2/70.1/75.8 |
| IC / phone | complete | station | 1465 | 1786.30 · 26.8/48.3/59.4/68.1 | 1565.72 · 30.0/52.8/64.0/72.8 |
| IC / badge | complete | all | 1435 | 490.71 · 45.6/70.2/74.6/78.3 | 494.87 · 45.7/70.7/77.8/81.5 |
| IC / phone | complete | all | 3545 | 1529.04 · 37.3/61.1/69.9/75.2 | 1426.95 · 38.8/63.1/73.3/78.8 |
| IC / badge | complete | &lt;300s | 750 | 418.12 · 46.5/62.3/68.3/72.0 | 419.00 · 46.7/62.5/70.1/72.8 |
| IC / phone | complete | &lt;300s | 1520 | 600.69 · 42.0/64.7/73.6/79.1 | 556.23 · 43.6/66.5/75.9/81.0 |
| IC / badge | complete | 300-599s | 618 | 486.43 · 47.7/76.5/79.6/83.7 | 492.88 · 47.7/77.5/84.8/90.1 |
| IC / phone | complete | 300-599s | 1390 | 2290.98 · 35.3/56.3/65.0/69.3 | 2091.72 · 37.2/58.6/69.1/74.7 |
| IC / badge | complete | 600s+ | 67 | 1342.68 · 16.4/100.0/100.0/100.0 | 1362.46 · 16.4/100.0/100.0/100.0 |
| IC / phone | complete | 600s+ | 635 | 2083.39 · 30.6/63.0/72.1/78.9 | 2056.02 · 30.7/64.6/76.1/82.5 |
| NS / phone | complete | station | 1185 | 171.14 · 48.7/76.6/86.6/90.3 | 167.58 · 49.4/77.5/88.0/91.4 |
| NS / phone | complete | all | 12042 | 1242.92 · 36.7/63.5/75.4/81.0 | 1241.51 · 36.8/63.7/75.7/81.2 |
| NS / phone | partial | all | 1778 | 3664.29 · 44.8/65.0/68.8/73.8 | 3664.29 · 44.8/65.0/68.8/73.8 |
| NS / phone | complete | &lt;300s | 6077 | 619.70 · 41.9/68.3/78.6/84.7 | 618.53 · 42.1/68.5/78.8/84.9 |
| NS / phone | partial | &lt;300s | 520 | 749.67 · 56.9/73.1/75.6/82.1 | 749.67 · 56.9/73.1/75.6/82.1 |
| NS / phone | complete | 300-599s | 5150 | 1851.53 · 31.2/57.8/70.9/76.3 | 1849.18 · 31.3/58.0/71.3/76.4 |
| NS / phone | partial | 300-599s | 1031 | 2502.67 · 42.7/63.5/66.0/70.5 | 2502.67 · 42.7/63.5/66.0/70.5 |
| NS / phone | complete | 600s+ | 815 | 2044.11 · 32.4/63.6/80.7/83.8 | 2046.89 · 32.4/63.6/80.7/83.8 |
| NS / phone | partial | 600s+ | 227 | 15616.89 · 26.4/53.3/66.5/70.0 | 15616.89 · 26.4/53.3/66.5/70.0 |

### Separate the causes

Add each change to the preceding column. Use the same scoring method.
The exposure column gives the hourly fraction for each outgoing passenger leg.

| IC phone group | Exposure | Earlier | Observed stop | Add future stops | Add traffic |
|---|---:|---|---|---|---|
| All stations | — | 1786 · 26.8/48.3/59.4/68.1 | 1592 · 30.0/51.9/62.3/70.0 | 1571 · 30.0/52.6/63.3/72.2 | 1566 · 30.0/52.8/64.0/72.8 |
| Savona | 0% | 3480 · 40.4/53.9/57.8/62.0 | 2961 · 47.9/59.8/62.6/64.4 | 2940 · 47.9/59.8/62.8/64.6 | 2940 · 47.9/59.8/62.8/64.6 |
| Finale Ligure Marina | 49% | 2596 · 24.3/34.9/46.0/54.0 | 2497 · 27.7/45.1/54.0/61.3 | 2411 · 27.7/47.2/56.2/65.1 | 2374 · 27.7/47.7/58.3/67.2 |
| Albenga | 70% | 151 · 60.0/87.7/95.4/95.4 | 151 · 60.0/87.7/95.4/95.4 | 151 · 60.0/87.7/95.4/95.4 | 151 · 60.0/87.7/95.4/95.4 |
| Alassio | 60% | 823 · 4.0/33.3/45.3/52.0 | 823 · 4.0/33.3/45.3/52.0 | 829 · 4.0/34.7/49.3/68.0 | 837 · 4.0/36.0/54.7/73.3 |

Savona and Finale Ligure account for the IC station score gain.
The other 725 phone station references scored 344.5 · 18.2/48.7/64.8/76.8 before and 346.5 · 18.2/49.5/66.6/80.4 after.
The other calls still show substantial overconfidence.
See the [station offset test](station-offsets.md) for the position of the antenna along the platform.

## Test with the value scheduler

The scheduler sees the new distributions. This can change the times of later observations.
The NS counts stayed at 414 searches, 333 positions and 105 checks.
IC changed from 112 searches, 92 positions and 28 checks to 114 searches, 88 positions and 27 checks.
Three NS phone reference times lacked forecasts in both builds. Every IC reference time had a forecast.

| Journey / receiver | Forecast | Group | Samples | Earlier | New |
|---|---|---|---:|---|---|
| IC / badge | complete | station | 545 | 88.84 · 29.2/68.4/76.1/78.5 | 92.01 · 24.0/74.7/81.7/84.2 |
| IC / phone | complete | station | 1465 | 1885.20 · 24.8/47.4/58.7/66.1 | 1814.84 · 26.3/49.0/62.3/70.6 |
| IC / badge | complete | all | 1435 | 435.17 · 52.7/74.4/80.7/83.8 | 437.21 · 54.4/82.1/87.1/89.2 |
| IC / phone | complete | all | 3545 | 1797.59 · 36.3/60.8/70.0/74.4 | 1488.43 · 38.0/61.2/72.8/80.2 |
| IC / badge | complete | &lt;300s | 736 | 391.21 · 46.7/63.3/70.9/76.0 | 384.10 · 49.0/75.7/79.5/81.4 |
| IC / phone | complete | &lt;300s | 1495 | 637.78 · 38.1/61.7/71.6/77.5 | 944.33 · 34.4/58.9/70.8/78.3 |
| IC / badge | complete | 300-599s | 593 | 502.45 · 57.7/83.5/89.4/90.7 | 536.19 · 62.9/88.4/94.3/97.0 |
| IC / phone | complete | 300-599s | 1354 | 2338.71 · 37.8/62.7/70.3/71.8 | 2152.99 · 42.4/62.9/71.5/78.6 |
| IC / badge | complete | 600s+ | 106 | 364.02 · 66.0/100.0/100.0/100.0 | 252.25 · 44.3/91.5/100.0/100.0 |
| IC / phone | complete | 600s+ | 696 | 3236.12 · 29.3/55.0/65.9/72.8 | 1364.33 · 37.2/62.5/79.6/87.4 |
| NS / phone | complete | station | 1185 | 169.99 · 51.6/78.8/87.6/91.1 | 165.16 · 52.8/79.7/88.9/91.7 |
| NS / phone | complete | all | 12011 | 1234.84 · 36.7/62.4/75.2/81.2 | 1233.11 · 37.0/62.7/75.5/81.3 |
| NS / phone | partial | all | 1806 | 3775.99 · 41.4/62.8/69.2/75.6 | 3775.99 · 41.4/62.8/69.2/75.6 |
| NS / phone | complete | &lt;300s | 5966 | 606.04 · 41.9/67.6/78.9/85.4 | 604.56 · 42.2/68.0/79.0/85.5 |
| NS / phone | partial | &lt;300s | 525 | 790.79 · 61.0/76.2/79.8/82.1 | 790.79 · 61.0/76.2/79.8/82.1 |
| NS / phone | complete | 300-599s | 5136 | 1779.05 · 31.8/56.7/70.5/76.6 | 1776.49 · 32.0/57.0/70.9/76.7 |
| NS / phone | partial | 300-599s | 999 | 2520.09 · 36.5/58.6/64.3/71.5 | 2520.09 · 36.5/58.6/64.3/71.5 |
| NS / phone | complete | 600s+ | 909 | 2286.88 · 30.6/60.9/77.6/79.3 | 2288.21 · 30.6/60.9/77.6/79.3 |
| NS / phone | partial | 600s+ | 282 | 13782.64 · 22.0/52.8/66.7/78.0 | 13782.64 · 22.0/52.8/66.7/78.0 |

On IC, the changed schedule increased the score at times when the earlier model had a measurement below 300 s of age.
At Finale Ligure the station score increased from 2,767 to 3,112 m.
Coverage changed from 25.5/39.1/52.3/58.7 to 21.3/42.6/57.0/62.1.
At Savona the score fell from 3,762 to 3,238 m. Coverage changed from 37.8/53.5/56.2/57.4 to 43.2/58.4/60.2/62.0.
Check the effect of moving GPS requests on a future trip.

## Reproduce the tests

Use [the timing replay](assist-timing.md#reproduce-the-test) with the December 13 card edition.
Run `--budget` with 60, 180, 300, 420 and 540 seconds in turn.
For fixed searches add `--dwell` to `extract`. Pass all five outputs to `report`.
For a breakdown by station use `diagnose --arm` with `original`, `present`, `all-calls` or `traffic`.
For the scheduler test use `--policy` with builds `d026c7e` and `52cb960`.
Run `python3 tests/assist_timing.py compare --pair BEFORE AFTER`.
Repeat `--pair` for each matching initial cooldown on the same journey.
