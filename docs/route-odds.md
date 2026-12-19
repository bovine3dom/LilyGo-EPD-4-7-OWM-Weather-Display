<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Learn a weight for competing services

See the [live service trial](live-service-trial.md) for the continuous replays and the badge build.
Keep the field weights for travel. The 19 December 2026 experiment found a large difference between journeys.
A small tree table fits the badge. The number of independent journeys limits the accuracy of the fit.

## Give the model one job

[The badge](../firmware/atlas_pro/src/card_passage.h) keeps one distribution over services, routes and movement.
The automatic search supplies initial odds for two services. Let `p` be the probability of the second service.
[The tree table](../tools/ridebook/route_weight.hpp) can supply one correction `d` to those odds:

```text
odds(second : first) = p / (1 − p) × exp(d)
```

Limit the sum to ±1 in natural log units. This changes the odds by a factor of 0.37 to 2.72.
Each service keeps its conditional position distribution. A later observation can reverse the effect.
Apply the correction once when the moving search loads both proposed services.
A refresh of the same pair keeps the posterior. A rider selection gives the selected train all the service probability.
A missing table, a fallback service or an invalid field gives the original weights.

The inputs are the measured speed and position uncertainty, the leading service's delay, two score gaps,
the number of candidates, the leg duration and the time to the next call.
The age input stays at zero for this correction. All horizons and both receivers must agree on the initial features.
Train identifiers, coordinates and reference observations stay outside the tree.

## Fit with the position score

For position distributions A and B, use the same receiver noise as the [flight scorer](offline-flight.md#score-the-position-distribution).
Let `S` be the energy score and `w` the adjusted second probability.
Draw A, A′, B and B′ independently from the corresponding distributions with receiver noise.

```text
D = E|A − B| − ½ E|A − A′| − ½ E|B − B′|
S(mixture) = (1 − w) S(A) + w S(B) − w (1 − w) D
dS/dd = w (1 − w) [S(B) − S(A) + (2w − 1) D]
```

The cross term rewards the correct spread. A weighted average of the two scores alone favours a single winner.
[The fitter](../tests/route_boost.py) uses the gradient and the positive curvature term `2D w² (1 − w)²`.
It fits at most 12 trees with one split each. Each side needs at least six distinct forecast starts.
Use a learning rate of 0.12 and a penalty of 20% of the total curvature per tree.
Weight each start equally across its available horizons. Keep the badge reference for evaluation.
Round each leaf to units of 1/2048 before the next step. The constant comparison uses the same settings.

[NGBoost](https://proceedings.mlr.press/v119/duan20a.html) describes boosting distribution parameters with proper scores.
This experiment uses the scalar derivative above. [emlearn](https://github.com/emlearn/emlearn/blob/master/docs/tree_based_models.rst)
describes integer features for small processors. The badge uses a local C++ evaluator and a fixed table.

### Storage on ESP32-S3

The coefficients use 96 bytes for 12 trees. The private file adds a four-byte format tag.
An isolated Xtensa build of [the probe](../tests/route_weight_probe.cpp) with `-Os` used 107 bytes of instructions,
12 bytes of literals and 32 bytes of static stack space. The evaluator uses up to 12 comparisons and additions.
It uses zero heap allocations. These figures cover the correction function. Board timing and the cost of the search are separate measurements.

## Run the experiment

Use the [private replay setup](fusion-lab.md#prepare-a-private-work-directory).
Repeat the first three commands for each recording. Use one file per recording.
Repeat `--leg` in chronological order. Add `--reference FILE` for the second receiver.

```sh
python3 tests/assist_timing.py extract "$PHONE" --leg "$FROM" "$UNTIL" - \
    --automatic 0 > "$WORK/$NAME.input"
replay --pair-bank 120 < "$WORK/$NAME.input" > "$WORK/$NAME.pair"
replay --route-bank 120 < "$WORK/$NAME.input" > "$WORK/$NAME.wide"
python3 tests/route_boost.py --train "$WORK/a.pair" "$WORK/b.pair" \
    --test "$WORK/c.pair" --shrink --output "$WORK/pair.bin"
python3 tests/route_boost.py --train "$WORK/a.wide" "$WORK/b.wide" --test "$WORK/c.wide"
replay --pair-replay "$WORK/pair.bin" "$WORK/checked.ride" < "$WORK/refs" > "$WORK/weighted"
python3 tests/fusion_lab.py report "$WORK/weighted"
```

Keep a complete journey for the outer test. Use its own checked ride and references in the last replay.
The optional `--shrink` step omits one training leg at a time. It compares 33 correction strengths from zero to one.
Each omitted leg has equal weight. The final table includes the strength in the integer coefficients.

[The experiment](../tests/route_bank.h) starts a new automatic search every 120 seconds.
It uses the latest delivered phone observation within 60 seconds when it has a usable direction.
It reserves reference times before selecting inputs. Forecasts use horizons of 30, 60, 120, 300, 600 and 1,800 seconds.
Overlapping forecasts share observations. Counts are pairs of forecasts.

* `--pair-bank` compares the leading service with the second distinct service.
* `--route-bank` compares the first two with up to four additional services. Keep relative search weights within each group.
  The wider trial can use forecast age. The badge replay accepts only a pair table.
* Both tests load one service at a time. Each can use both route alternatives.
  This measures the value of the represented services, conditional on one fix.
  The control estimator shares two route windows across competing services.
* `--pair-replay` tests the actual badge path. It keeps all measured history and rider selections.
  Its final control repeats the field run. The report checks for identical controls and matching rider choices.

## Separate journeys, 13 and 16–17 December

Train on IC 641, IC21, RE80 and C3 (13 Dec) and evaluate on Nice–Shanklin (NS). Then reverse the split.
Treat both journeys as development data after these tests. Reserve a new trip for validation.
The tables show mean energy scores in metres and coverage at 50/80/90/95% with receiver uncertainty.
Use the same reference times for each pair. The report gives full results by leg, receiver and fix age.

### Initial service odds

| Test | Scope | Pairs | Fixed → tree (m) | Coverage (%) |
|---|---|---:|---|---|
| NS, phone | Complete | 17 | 1,399 → 1,425 | 53/94/94/94 → 76/94/94/94 |
| NS, phone | Partial | 1,161 | 2,204 → 2,168 | 32/58/73/79 → 34/63/72/78 |
| 13 Dec, phone | Partial | 389 | 1,230 → 1,534 | 53/77/82/88 → 52/76/82/88 |
| 13 Dec, badge | Partial | 4 | 1,641 → 3,083 | 25/50/75/75 → 50/75/75/75 |

On the partial phone targets the fitted constant gave 2,307 m on NS and 1,562 m on 13 Dec.
Using the leader alone gave 2,490 and 1,172 m.
The NS test had 221 starts with a scored pair. The 13 Dec test had 99.
The search lacked a directed fix at 146 and 100 cutoffs respectively.
NS had 676 targets with fewer than two distinct services and zero missing projections.
The 13 Dec test had five missing phone projections and zero complete forecasts.

| Partial phone, age (s) | Pairs | Fixed → tree (m) | Coverage (%) |
|---|---:|---|---|
| NS, 10–59 | 211 | 125 → 126 | 43/69/80/83 → 46/69/78/82 |
| NS, 60–299 | 407 | 467 → 468 | 33/63/77/84 → 37/66/75/83 |
| NS, 300–599 | 193 | 1,717 → 1,710 | 33/55/70/76 → 32/60/69/78 |
| NS, 600+ | 350 | 5,745 → 5,627 | 24/49/67/72 → 25/58/66/71 |
| 13 Dec, 10–59 | 67 | 101 → 111 | 69/82/85/91 → 72/81/87/93 |
| 13 Dec, 60–299 | 141 | 299 → 336 | 55/85/88/93 → 55/83/87/93 |
| 13 Dec, 300–599 | 65 | 726 → 851 | 43/68/80/86 → 45/72/82/89 |
| 13 Dec, 600+ | 116 | 3,296 → 4,196 | 47/68/74/82 → 42/67/72/78 |

All twelve splits from 13 Dec used delay. The NS fit used speed and service features.
Both internal checks chose full strength. On NS the sleeper supplied 1,043 of 1,161 partial phone targets.
Its score fell from 2,302 to 2,246 m. On the Waterloo leg the score rose from 1,924 to 2,128 m.
Coverage on that leg changed from 36/54/70/81 to 35/51/55/70%.
When trained on NS, the tree raised the score on all four 13 Dec legs.

In the full NS replay, the 729 complete forecasts scored 854.48 → 854.47 m with coverage of 41/64/74/82%.
The 132 partial forecasts scored 3,516 → 3,326 m with coverage of 23/35/41/42 → 23/35/41/42%.
All queries had forecasts. All 753 rider-selected forecasts retained their scores.
The partial automatic group still covered only 15% of targets in the 95% region.

### Capacity for additional services

This test requires at least three distinct services. It uses a different set of targets.
A partial flag indicates missing probability support in either conditional group or a truncated shortlist.
The NS test had 819 targets with fewer than three services. All remaining targets had forecasts.
The 13 Dec test had seven missing projections.

| Test | Scope | Pairs | Two → up to six (m) | Coverage (%) | Tree (m) |
|---|---|---:|---|---|---:|
| NS, phone | Complete | 165 | 1,849 → 1,793 | 30/63/92/97 → 33/68/92/97 | 1,812 |
| NS, phone | Partial | 870 | 2,315 → 2,222 | 34/58/68/74 → 36/61/72/76 | 2,249 |
| 13 Dec, phone | Complete | 5 | 153 → 153 | 0/60/80/80 → 0/60/80/80 | 153 |
| 13 Dec, phone | Partial | 382 | 1,139 → 1,182 | 54/77/82/88 → 56/79/85/91 | 1,302 |
| 13 Dec, badge | Partial | 4 | 1,641 → 2,114 | 25/50/75/75 → 50/75/75/75 | 3,128 |

The wider set improved the score in each partial phone age group on NS.
The 13 Dec score rose in each group. At 600 seconds or more, NS changed from 6,069 to 5,877 m
with 30/53/64/67 → 32/56/66/70% coverage. The 13 Dec score changed from 2,981 to 3,076 m
with 47/68/75/82 → 50/70/77/85% coverage.

### Read cost

The host reports file bytes on standard error. Each new search resets the service history.
The atlas keeps its page cache. The table shows means for searches that found six distinct services.
The counts include starts without a later reference. The first two loads can bring shared pages into RAM.

| Recording | Searches | Search (B) | First two services (B) | Four extra services (B) |
|---|---:|---:|---:|---:|
| NS | 135 | 127,200 | 19,206 | 48,211 |
| IC 641 | 71 | 35,415 | 16,269 | 29,191 |
| IC21, RE80 and C3 | 43 | 78,384 | 17,051 | 28,577 |

The compressed and plain editions gave identical forecast files in all three wider trials.
The host test with the compressed files passed the full SD replay.
In the separate Berlin startup test, that reader used 1,267,200 bytes.
The plain reader used 1,368,064 bytes before and after the change. Its test limit is 1,300,000 bytes.
These are file reads with the host cache. Physical card latency and energy require a device measurement.

## Choose a service budget

The control build records which services an adaptive budget would request.
The live trial uses that plan to load up to six departure clocks.
See [Inspect service decisions](offline-flight.md#inspect-service-decisions) for the field check.

1. Take the first six distinct departures on the published page, or all if fewer are available.
   Use the same rule as the moving search for two publishers of one departure.
2. Set `w = exp((best_score − score) / 600)` for each.
3. Compute the effective count `(sum w)² / sum(w²)`.
   Round up and keep at least two if available.
4. Record membership before any extra route reads. Keep the rider's service constraint in force.

Use the same inputs as the wider trial. The [comparison](../tests/route_capacity.py) checks the C++ decision at each eligible start.

```sh
replay --route-budget 120 < "$WORK/$NAME.input" > "$WORK/$NAME.budget"
python3 tests/route_capacity.py "$WORK/nice.budget"
python3 tests/route_capacity.py "$WORK/ic.budget" "$WORK/extra.budget"
```

The host loads each service in turn. Each service can have two alignments.
The scorer includes the energy terms between services and the receiver uncertainty.
The table gives mean energy score and measured coverage at 50/80/90/95% for two, adaptive and up to six services.
Use the widest forecast to group the same targets for all three tests.
The complete group means that the widest forecast had complete support.
The narrower policies can still omit keys. On NS, the adaptive policy trimmed 1,024 of 1,035 paired forecasts.
On 13 December it trimmed all 391 paired forecasts, including four with badge references.

| Recording | Scope | Pairs | Energy (m) | Coverage (%) |
|---|---|---:|---|---|
| NS, phone | complete | 165 | 1849 → 1851 → 1793 | 30/63/92/97 → 31/64/92/97 → 33/68/92/97 |
| NS, phone | partial | 870 | 2315 → 2245 → 2222 | 34/58/68/74 → 35/59/71/76 → 36/61/72/76 |
| 13 Dec, phone | complete | 5 | 153 → 153 → 153 | 0/60/80/80 → 0/60/80/80 → 0/60/80/80 |
| 13 Dec, phone | partial | 382 | 1139 → 1125 → 1182 | 54/77/82/88 → 54/77/83/90 → 56/79/85/91 |
| 13 Dec, badge | partial | 4 | 1641 → 1524 → 2114 | 25/50/75/75 → 25/50/75/75 → 50/75/75/75 |

The test counted starts without a course separately: 146 on NS and 100 on 13 December.
NS had 819 targets with fewer than three services. All other NS targets had forecasts.
On 13 December, five phone projections were missing with two services. Seven were missing with each wider policy.
The paired table excludes those seven. A live expansion should preserve the last valid distribution if a later load fails.

### Age of the last fix

Each row compares two services with the adaptive budget. The age includes the time since measurement at the start of the test.

| Recording | Scope | Age (s) | Pairs | Energy (m) | Coverage (%) |
|---|---|---:|---:|---|---|
| NS, phone | complete | 10–59 | 30 | 91 → 91 | 50/67/93/97 → 50/67/93/97 |
| NS, phone | complete | 60–299 | 58 | 309 → 310 | 36/79/97/98 → 36/79/97/98 |
| NS, phone | complete | 300–599 | 27 | 1148 → 1141 | 30/67/93/100 → 30/67/93/100 |
| NS, phone | complete | 600+ | 50 | 5069 → 5076 | 10/40/86/94 → 14/42/86/94 |
| NS, phone | partial | 10–59 | 160 | 130 → 126 | 44/69/76/79 → 44/69/79/80 |
| NS, phone | partial | 60–299 | 307 | 500 → 477 | 34/59/71/80 → 35/61/74/81 |
| NS, phone | partial | 300–599 | 145 | 1892 → 1782 | 33/51/63/69 → 34/53/67/72 |
| NS, phone | partial | 600+ | 258 | 6069 → 5924 | 30/53/64/67 → 31/55/64/69 |
| 13 Dec, phone | complete | 10–59 | 1 | 100 → 100 | 0/0/0/0 → 0/0/0/0 |
| 13 Dec, phone | complete | 60–299 | 2 | 133 → 133 | 0/50/100/100 → 0/50/100/100 |
| 13 Dec, phone | complete | 300–599 | 1 | 325 → 325 | 0/100/100/100 → 0/100/100/100 |
| 13 Dec, phone | complete | 600+ | 1 | 74 → 74 | 0/100/100/100 → 0/100/100/100 |
| 13 Dec, phone | partial | 10–59 | 65 | 101 → 98 | 71/83/86/92 → 71/83/86/94 |
| 13 Dec, phone | partial | 60–299 | 139 | 301 → 300 | 56/86/88/93 → 56/86/88/94 |
| 13 Dec, phone | partial | 300–599 | 64 | 733 → 734 | 44/67/80/86 → 45/70/81/89 |
| 13 Dec, phone | partial | 600+ | 114 | 2981 → 2935 | 47/68/75/82 → 48/68/75/82 |
| 13 Dec, badge | partial | 60–299 | 2 | 1575 → 1340 | 0/50/50/50 → 0/50/50/50 |
| 13 Dec, badge | partial | 300–599 | 1 | 983 → 983 | 100/100/100/100 → 100/100/100/100 |
| 13 Dec, badge | partial | 600+ | 1 | 2432 → 2432 | 0/0/100/100 → 0/0/100/100 |

### Read cost at eligible starts

Each mean includes searches with at least three distinct proposals, including starts without later references.
Additional bytes measure the extra windows after the first two, with the same host page cache.
The omitted share is the mean fraction of initial search weight outside the budget among the first six distinct proposals.

| Recording | Starts | Mean adaptive width | Search (B) | First two (B) | Extra adaptive (B) | Extra through six (B) | Omitted share, two → adaptive |
|---|---:|---:|---:|---:|---:|---:|---:|
| NS | 200 | 2.34 | 96,343 | 14,950 | 9,912 | 34,222 | 6.84% → 2.57% |
| 13 Dec | 114 | 2.37 | 51,622 | 16,564 | 2,838 | 28,959 | 9.82% → 3.97% |

The adaptive trial saved 71% and 90% of the additional reads respectively.
The host build uses 172,352 bytes per full route branch. Four extra branches alone would take about 673 KiB on that build.
The control uses a fixed logging queue and the original curve budget.
The [continuous test](live-service-trial.md) measures the effect of reading extra curves and keeping the clocks across searches.

### Check the selected trains in the recorded NS replay

Four rider choices followed an automatic search in the same leg.
The Nice sleeper and the Island Line train both led the search. Two cases need different checks:

* At Paris, the last moving search was 21 minutes and 25 seconds before the scheduled departure of Eurostar 9015.
  It lacked that service. Test the departure search at a station separately from the moving search.
* At Waterloo, the two publications of SW164500 to Portsmouth Harbour ranked seventh and eighth.
  The two live windows held other services. The adaptive trial requested five distinct departures.
  It included the seventh entry. The rider later chose the eighth.
  The log links both publications and keeps the selected key and its exact service times separate.

These checks use the recorded selections only after the trial. A retained window lets the model test a service.
The check measures availability. Use the paired forecasts above to measure position accuracy.
