<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Learn a weight for competing services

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
  The live estimator shares two route windows across competing services.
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
