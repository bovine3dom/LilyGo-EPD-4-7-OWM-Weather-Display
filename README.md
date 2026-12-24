<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Rail Atlas

Follow your train across Europe on an offline e-paper map. Check when you’ll reach the next station or find the name of a peak outside your window. The **LilyGO T5 4.7″ S3 Pro GPS (H752-01)** badge reads maps and timetables from a microSD card.

<p align="center">
  <a href="examples/field-atlas/switzerland/density-map.png"><img src="examples/field-atlas/switzerland/density-map.png" width="31%" alt="Train position and probability band beside Walensee, near Murg"></a>
  <a href="examples/field-atlas/switzerland/picker-ir26.png"><img src="examples/field-atlas/switzerland/picker-ir26.png" width="31%" alt="Matching trains with IR26 to Locarno as the best guess"></a>
  <a href="examples/field-atlas/europe/plan-calls.png"><img src="examples/field-atlas/europe/plan-calls.png" width="31%" alt="IR26 approaching Airolo, with a scheduled arrival of 13:01 and an estimated arrival of 13:03"></a>
</p>

In a tunnel, the badge uses the track, timetable and last GPS fix to estimate your position. The black band is widest where the train is most likely to be. A `~` marks an estimate.

[Watch the train at Walensee](examples/field-atlas/zurich-chur/walensee.gif) · [Replay Zürich–Chur on a computer](tools/field_atlas/README.md#replay-the-supplied-pack)

## On the train

- **Boarding:** Let the badge identify your train or tap the map footer to select it. Before the first GPS fix, [search by station](docs/europe-badge.md#start-a-trip-before-the-first-fix) with **From / To**.
- **Next stop:** Open **Home → Trip details → Calls** to compare scheduled and estimated times.
- **Changing trains:** Tap the map footer and choose **Change trains**. For a walk or ferry, choose **Between trains**, then **Resume matching** when you board.
- **At your destination:** Choose **Reset trip → Save and reset**. Open **Saved rides** to [replay the journey](docs/offline-rides.md#replay-a-ride).

## Set up the badge

1. [Install the Europe firmware](firmware/atlas_pro/README.md#build-and-installation) on the badge.
2. [Copy the atlas](docs/europe-badge.md#install-the-atlas) to a FAT32 card with 5 GiB free.
3. Try **Settings → Walensee replay** at home.

Optional: [Pair an Android phone](android/rail-sidecar/README.md#pair-a-badge) to share GPS fixes and help detect departures and unexpected stops.

[Badge controls](firmware/atlas_pro/README.md#controls) · [Battery life](docs/endurance.md) · [How position estimates work](docs/rail-model-audit.md#follow-one-observation)

Maps © [OpenStreetMap contributors](https://www.openstreetmap.org/copyright) · [Swiss map and timetable credits](examples/field-atlas/switzerland/README.md#sources-and-licences) · [Transitous sources](https://transitous.org/sources/) · [Spleen](fonts/Spleen.LICENSE) by Frederic Cambus
