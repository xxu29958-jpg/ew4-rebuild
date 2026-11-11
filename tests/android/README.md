# Display snapshot and complete AI-round probe

These tests exercise the production JNI action/snapshot path and `DisplaySnapshot` on Android. They run only inside the separate `org.ew4.rebuild.aiperf68` package and never seed the main game.

Build the normal APK first, then create the probe from its unchanged DEX, native libraries and assets:

```powershell
python tools/build_android_display_probe.py <completed-build-directory> <new-probe-directory> --sdk <android-sdk> --keystore <development-keystore>
adb -s <qa-serial> install -r <new-probe-directory>/qa.apk
adb -s <qa-serial> install -r <new-probe-directory>/test.apk
adb -s <qa-serial> push <copied-career-fixture.ew4save> /data/local/tmp/ew4-display-fixture.ew4save
adb -s <qa-serial> shell run-as org.ew4.rebuild.aiperf68 mkdir -p files
adb -s <qa-serial> shell run-as org.ew4.rebuild.aiperf68 cp /data/local/tmp/ew4-display-fixture.ew4save files/perf-seed.ew4save
adb -s <qa-serial> shell am instrument -w -e samples 1 -e compact true -e verify true -e transitions true org.ew4.rebuild.aiperf68.tests/org.ew4.rebuild.AiRoundProbe
```

Use a copied independent career with a live human turn. For a fixture saved at its initial round prompt, add `-e acknowledgeStart true`; this invokes the real acknowledgement action before measurement. The probe resets only its own `files/perf-run/career/slot-a.ew4save` and `slot-b.ew4save` before each sample. Transition checks also create a development campaign in that isolated directory.

Require `INSTRUMENTATION_CODE: -1` and the PASS result. ADB may exit zero for a failed instrumentation; its exit code alone is insufficient. Read `files/ai-native-report.json` through `run-as` only after success. The report includes per-action timing, the complete final display state, protocol checks and optional transition checks.

For timing, omit `verify` and `transitions`, and use `-e samples 20 -e compact true`. Full-snapshot comparison adds substantial work and must not be reported as normal runtime performance. A legacy full-snapshot comparison uses `-e compact false`. Record fixture/build hashes and device conditions separately. These measurements exclude rendering, animations and time spent waiting for user acknowledgement.

`SnapshotChecks` covers rejected incomplete/out-of-order packets, row identity, immutable prior snapshots and full resynchronization. `AiRoundProbe` can compare every reconstructed frame against the production full snapshot, and exercise lost responses, a recreated receiver and switching to another map and back. Final authoritative saves must also be compared with the existing host state comparator; visual equivalence alone does not prove unchanged rules.

## Actual UI playthrough driver

`--ui-driver --test-only` builds `UiPlaythroughProbe` instrumentation while reusing the installed QA app. Verify that app's APK hash against the previously qualified exact-payload QA APK before use. The main package is rejected. This driver uses API 33+ accessibility cache control; phase70 runs on the existing API36 QA emulator.

```powershell
python tools/build_android_display_probe.py <completed-build-directory> <new-probe-directory> --sdk <android-sdk> --keystore <development-keystore> --ui-driver --test-only
adb -s <qa-serial> install -r <new-probe-directory>/test.apk
adb -s <qa-serial> shell am instrument -w org.ew4.rebuild.aiperf68.tests/org.ew4.rebuild.UiPlaythroughProbe
```

The driver starts the real activity and accepts one caller's JSON commands through the QA application's `files/ui-request.json`. Write a temporary file, then rename it into place. Each request needs a fresh integer `id` and `op`; wait for the matching `files/ui-response.json` before sending another. A cold start ignores the preceding session's last request. Idle sessions fail after twenty minutes.

After startup, obtain a successful `dump` before interacting. The activity can already have a display snapshot while the accessibility service is still attaching; `state` alone does not establish that an active UI window is available. A rejected click must not be recorded as accepted or followed by an expected-action comparison.

- `dump` returns live accessibility labels, bounds and enabled/selected state.
- `state` reads the activity's existing display snapshot and busy/animation flags. It is diagnostic data, not authority to replace a saved game.
- `click` requires `label`, optionally `prefix: true`, and exactly one visible, enabled, clickable match. It dispatches the actual accessibility action.
- `swipe` takes `dx`/`dy`, derives its start and bounds from the visible map node, and injects a touch gesture.
- `screenshot` writes a named PNG in the QA files directory; `name` permits letters, numbers, `_` and `-`.
- `stop` ends instrumentation. Its success means only that the driver stopped, never that a battle passed.

The driver neither invokes JNI nor changes saves, random state, animation duration or enemy AI. Save any starting QA data before loading a copied career. Distinguish a natural saved continuation from a controlled fixture. Record actual accepted inputs, result screenshots and authoritative final saves, then compare the complete career against a host replay from the same device-entry state. Do not inject forecast output into Android and call it a playthrough.
