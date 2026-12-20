<!-- SPDX-License-Identifier: GPL-3.0-only -->
Before asking the user to press RST, start a foreground USB watcher that checks the port every 0.1 seconds, then tell them when it is waiting. After screen-layout changes, check text bounds and nearby items, flash the device, and verify the result on its display.

Make unsigned commits as you work.

## Atlas updates

Build the timetable indexes and compressed files on the host. Include them in the verified atlas transfer. Use the badge to read the finished files.

## Position accuracy

Always use both the [mean energy score](docs/offline-flight.md#score-the-position-distribution) of the full predicted distributions and their calibration to judge accuracy. Compare versions at the same times against the same withheld observations. Include receiver uncertainty. Report observed coverage at several probability levels and by time since the last fix. Report missing and partial forecasts separately. Use marker errors only as secondary diagnostics. Reserve whole journeys for validation after tuning.

## Position evidence

Keep as much evidence as possible, including weak, partial and conflicting observations. Preserve the source, measurement time and uncertainty. If storage limits require compression, retain the effect on the estimate and document the loss.

Combine observations in [one probability distribution](docs/rail-model-audit.md) over trains, routes and motion. Use tunable likelihoods, weights and decay times. Account for shared errors and count each observation once. Reserve hard exclusions for invalid data, physical constraints and explicit rider choices. Add [evidence tests](tests/test_evidence_contract.cpp) that show how weak evidence changes the odds and later evidence can restore an unlikely hypothesis.
