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

Wait for `INSTRUMENTATION_STATUS: ui_driver_ready=pid=...` before sending the first request, then obtain a successful `dump` before interacting. The readiness marker follows both the previous-request check and attachment to the target accessibility window. Sending a request earlier can make it look like an old request that should be ignored. `state` alone does not establish that an active UI window is available. A rejected click must not be recorded as accepted or followed by an expected-action comparison.

- `dump` returns live accessibility labels, bounds and enabled/selected state.
- `state` reads the activity's existing display snapshot and busy/animation flags. It is diagnostic data, not authority to replace a saved game.
- `click` requires `label`, optionally `prefix: true`, and exactly one visible, enabled, clickable match. It dispatches the actual accessibility action.
- `swipe` takes `dx`/`dy`, derives its start and bounds from the visible map node, and injects a touch gesture.
- `screenshot` writes a named PNG in the QA files directory; `name` permits letters, numbers, `_` and `-`.
- `stop` ends instrumentation. Its success means only that the driver stopped, never that a battle passed.

For an ordinary visible-round measurement, add `"measureRound": true` to an exact `click` on `结束回合`, then poll `round-report`. This is allowed only once per process, from a ready human turn with no test timing acceleration used. The start timestamp is taken immediately before the real accessibility action. A read-only frame callback ends the measurement after the next round of the same human country is ready on two consecutive callbacks. Require a nonzero `finishedNs`, an empty `error`, ordinary timing and a complete saved-career replay comparison; an accepted click, unfinished report or stopped driver is not a passed sample.

The report uses Android elapsed realtime, not host/ADB arrival times. `phaseDurationsNs` partitions observed wall time into submitted transaction, presentation, prompt and scheduled/idle states at frame boundaries; it is not CPU time or an exact profiler breakdown. Retain the frame count and maximum observer gap. Do not include interrupted, paused or accelerated samples in ordinary timing percentiles. Record sample count, fixed input, normal speed/audio settings, emulator configuration and percentile method separately. `stop` cancels an unfinished frame observer.

The driver does not invoke JNI or change saves, random state or enemy AI. Its default mode also preserves animation timing. Save any starting QA data before loading a copied career. Distinguish a natural saved continuation from a controlled fixture. Record actual accepted inputs, result screenshots and authoritative final saves, then compare the complete career against a host replay from the same device-entry state. Do not inject forecast output into Android and call it a playthrough.

For long functional runs, the explicit instrumentation argument `-e fastDisplay true`, or a JSON command `{"op":"timing","fastDisplay":true,"id":<fresh-id>}`, shortens wall-clock waits only. The test driver requeues the production animation-completion and AI-delay callbacks only when those callbacks are already scheduled. It does not create a tick, dispatch a native command directly, change game speed settings, or bypass the activity's normal guards, saving and rendering. `state` reports the mode and separate counts of shortened animation and AI waits; `timing` with `false` restores ordinary scheduling. Stopping instrumentation removes the test timer.

An accelerated run must first pass a complete saved-state comparison at a real round boundary and also pass the final full-career replay comparison. Record the mode in its evidence. It qualifies functional progression only; reuse separate ordinary-timing visual evidence and do not report accelerated timings as normal animation, user experience or performance results.

Since phase87, production AI continues on the next animation frame rather than through the old fixed Handler delay. The test timing pump retains compatibility with delayed older candidates; on the current candidate only already-scheduled action animation waits are shortened. Do not add an artificial production delay to preserve a historical acceleration counter.

`tools/android_ui_playthrough.py` provides the single-caller client and a trace runner:

```powershell
python tools/android_ui_playthrough.py --adb <adb> --serial <qa-serial> --output <run-directory> dump
python tools/android_ui_playthrough.py --adb <adb> --serial <qa-serial> --output <run-directory> play <actions.tsv> <compiled-assets> <run-name>
```

The runner uses real tile and menu controls for movement, attacks, purchases, end-turn and acknowledgement. An `elimination` trace row records an observed prompt; the following `ack` is the actual input. Commander purchases are rejected during preflight because this runner does not yet implement their controls. During a run, do not send another client's requests to the same driver.

Each input gets a pending journal before dispatch and enters the accepted trace only after the UI transaction finishes. An unresolved journal or response timeout stops the client instead of repeating a potentially applied action. Inspect the saved state and replay the accepted prefix before deciding whether to resume. `--stop-after N` ends at a completed input boundary; without that option, the full trace must reach victory before a final checkpoint and screenshot are captured. A recorded accepted trace still requires a complete saved-state comparison; successful clicks alone do not establish equivalence.

The final wait continues across idle gaps between scheduled AI callbacks. It sends no input, waits for settled victory, and rejects a defeat, an additional player prompt, an unfinished human turn, or timeout. `tests/android_ui_playthrough_test.py` covers these boundaries. A host timeout does not authorize replaying an accepted trace.

For planning, `ew4-playthrough forecast <assets> <career> <new-directory> <max-round> lean <advisor-seed>` can vary only the human command advisor's random stream. The actual battle and enemy AI retain their saved random states. The optional `passive` policy ends human turns without giving orders. Both policies remain host-only planning; replay their accepted commands from the unchanged original career, then compare the complete result with the device. Neither policy is a new game difficulty or a production AI change.

`ew4-playthrough verify-resumed <assets> <before-career> <after-career>` retains the historical pre-phase85 initialization boundary, including missing profile systems, technology synchronization and entry draws. It does not model phase85's process-stream reset and must not qualify current cold starts. For a current initialized career, use `music-entry-test --cold-entry <assets> <before> <after>` at the actual entry boundary. `ew4-playthrough verify-prefix <assets> <entry-career> <after-career>` checks the AI continuation after an actual end-turn input and does not apply cold-start preparation. Both comparisons require the entire career to match and do not acknowledge prompts or silently skip differences.

The historical phase75 `music-entry-test --prepare-resume` helper is retired: reversing one music draw no longer models current entry, which now includes constructor reseeding. Existing phase75 fixed-input playthrough evidence retains its original build/input boundary. For current entries, `music-entry-test --entry <assets> <before> <after>` checks the entire career; `--manual <assets> <current> <source-slot> <after>` additionally checks shared-profile preservation. `--qualify-entry-rng evidence/baseline/manual-slot-entry-random.txt` compares the two observed original entry sequences. Never inject intermediate forecast results into an actual playthrough.

Do not run another instrumentation on the same emulator while a UI playthrough is active. Phase76 overlapped a separate package probe with the long run and observed a read-only RPC timeout; the same live driver subsequently responded and its accepted-prefix state matched. The precise timeout cause remains unproven. A timeout alone is not permission to restart the driver or repeat an input: inspect its actual process, pending journal and saved state first.

## Product grant transaction probe

`tools/build_android_display_probe.py <completed-build> <new-probe-directory> --sdk <sdk> --keystore <key> --product-grants` creates the exact-payload `org.ew4.rebuild.artgrants76` QA package and `ProductGrantProbe` instrumentation. Install those two APKs only on a dedicated QA emulator. Supply a copied fully initialized active career as that package's `files/grant-seed.ew4save`; never use the primary package or player directory.

Run `am instrument -w -e mode apply org.ew4.rebuild.artgrants76.tests/org.ew4.rebuild.ProductGrantProbe`, then `mode reload` in a distinct process. Require the explicit PASS and instrumentation code -1. Apply requires a new `files/grant-run` directory and tests uninitialized/invalid calls plus eight actual save failures and retries. Reload consumes another grant from the loaded final career. Pull `grant-run/product-0.ew4save` through `product-7.ew4save` and `reloaded-product-0.ew4save`; compare each against its predecessor with `product-grant-test --compare <assets> <before> <after> <id>` (the final reload uses id 0). Only those whole-career comparisons qualify resulting balances, battle state and RNG. This probe does not expose a player button or approve an offline payment policy.

Phase80 also observed a host request-publication `adb shell mv` failure while waiting on a read-only state query. The Android driver remained alive; no player-input journal existed, and all 265 accepted inputs replayed to the complete round-107 career. Only the host client was resumed. `Client.adb` now prints captured stderr while preserving the original exception and stopping behavior; it never automatically retries a possibly applied input. Check live process identity, the pending journal and complete accepted-prefix state before resuming.

## Original unit frame cache

Build with `--unit-frames`, install only in the separate QA package, and provide a copied fully initialized career as `files/unit-frame-seed.ew4save`. Run `am instrument -w org.ew4.rebuild.aiperf68.tests/org.ew4.rebuild.UnitFrameProbe`. The probe requires a fresh `files/unit-frame-check` directory and writes `unit-frame-report.json` plus the worst visual comparison. It compares original component drawing with cached drawing across distinct ready clips, facing, zoom and animation time; checks repeated cache hits, visible extents, unchanged animation, enlarged direct fallback, retained memory budget and unchanged native snapshot. It never submits game actions.

`-e fractional true` runs a separate bounded subset at fractional screen origins in `files/unit-frame-fractional-check`, with separately named reports. Preserve prior run directories and require the explicit PASS plus instrumentation code -1. Pixel sampling differences are reported for inspection, not silently labeled exact equality. Hardware map drawing, zoom/pan, whole-career comparisons and measured performance remain separate qualification steps.
