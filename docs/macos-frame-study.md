# Measure frame pacing in AwayPad

Use this when a 60 fps stream looks uneven. First try the **Frame diagnostics** tab in [the Mac guide](macos-native.md#inspect-frame-timing). It keeps the most recent 4,096 frames in memory. The longer comparison below writes a private directory to disk and only runs when requested.

## Check the offline model

Run these commands from the checkout root. They need a C++17 compiler and Python 3.10 or newer. They do not contact PSN.

```sh
python3 script/analyze_frame_study.py --self-test
./script/test_pacing_replay.sh
```

The replay uses the same arrival sequence for each policy at four staggered refresh phases at 60 and 120 Hz. Each frame has a modeled 1 ms render budget. The cases include steady input, bursts, jitter, closely spaced frames, missed predictions and visibility changes. Immediate release, the current periodic predictor, an experimental shorter prediction window and a one-slot scheduling experiment run on the same clock. The one-slot experiment can delay a frame until the next refresh and is available only in the simulator.

Check whether fewer display intervals exceed 25 ms while the queue is still receiving frames regularly (`over25_without_input_gap`). Compare median and 95th percentile delay, displayed age and gaps over 50 ms as well. At 120 Hz, exactly three refreshes take 25 ms and fall outside this strict threshold. All four simulated phases share the same arrivals and are pooled. Fixed refresh and exact timer wakes omit compositor and driver variability. A modeled win needs verification on a real display.

## Compare two live policies on one connection

1. Use a direct 60 fps PS5 connection over PSN. Keep the same resolution, codec, bitrate target, screen, VSync and video preset. Before connecting, open AwayPad’s laptop settings and enable **Record frame timings in memory** and **Predict recurring gaps**.
2. Quit AwayPad and any other Remote Play clients. Launch from the checkout root as shown below. This can wake your PS5 through auto-connect. Keep the game visible for about 21 minutes. Avoid changing displays, opening overlays, or switching applications. Repeat similar gameplay in each block.
3. Use **Disconnect** when done, then quit the app. The PS5 stays awake. The shell prints the study results once the app exits.

```sh
app="$(cat build/packaged-path)"
study="$(mktemp -d)"
CHIAKI_NO_FILE_LOG=1 CHIAKI_FRAME_STUDY_DIR="$study" CHIAKI_COMPARE_PACING=1 \
    "$app/Contents/MacOS/chiaki" >/dev/null 2>&1
python3 script/analyze_frame_study.py "$study"/chiaki-*
./script/test_pacing_replay.sh "$study"/chiaki-*
```

Use one study directory per invocation. If the app reconnected, select a single subdirectory for each command. Omit `CHIAKI_COMPARE_PACING` for observation without changing policy. The comparison needs prediction enabled at launch. It never writes playback preferences.

Each block counts 155 seconds of exposed native Metal playback sampled once a second. Two consecutive visible ticks must each have a fresh nonzero Metal presentation timestamp. This pauses the clock if the window stays exposed while the display locks. Pauses of two seconds or more do not count. The order is **on/off, off/on, off/on, on/off**. A switch waits for an empty presentation queue. The predictor starts cold after switching back on. The original policy returns on completion or after a 30-minute wall-time limit when the queue is empty. Hidden windows, sleep and disconnects can shorten the measured run. Check the eligible seconds per block.

### Try the shorter prediction window

For a single experimental launch, leave **Predict recurring gaps** enabled and add the environment variable below. Use the same app normally to return to the default.

```sh
app="$(cat build/packaged-path)"
CHIAKI_SHORT_GAP_PREDICTION=1 "$app/Contents/MacOS/chiaki" >/dev/null 2>&1
```

The experimental predictor starts accumulating its reserve 250 ms before a predicted interruption. The default starts 950 ms before. Both cap the planned delay at 50 ms and return to immediate delivery when the burst arrives. Shorter preparation holds fewer frames but spaces them farther apart. A mistimed prediction can still add latency. Use the same variable with the study command to compare the short window against immediate release. Keep those results separate from a default-window run.

### Optional video unit replay

For a [packet reorder experiment](macos-reorder-replay.md), add `CHIAKI_CAPTURE_REORDER=1` to the study command. After a normal disconnect, the session writes `video-units.csv` with at most the first 60 seconds or 131,072 timed video units. The receiver keeps only numeric timing and packet layout fields in reserved memory. Writing starts after the receiver stops. A forced quit may lose this file. The regular study and normal playback leave this collection off.

### Read the results

- `windows.csv` contains relative time, visible state, block, prediction mode, the app’s video bitrate estimate in Mbps, its packet loss fraction, the prediction window in milliseconds and a display progress flag. A false flag pauses block advancement. The analyzer retains skipped submissions and reports exposed ticks without fresh presentations. Older recordings have no progress flag. Exclude runs without confirmed presentations from gameplay comparisons. A 20 Mbps target can produce much lower values in a quiet scene. Examine the workload in both modes.
- Every 45 seconds a worker exports overlapping frame snapshots. Keep the files together. The analyzer deduplicates by local frame ordinal and removes a second at either edge of each continuous segment or block. It never joins a missing part of the recording. Replay uses the queue arrivals and removes 350 ms at each edge.
- **fps** counts distinct presentation intervals divided by their total duration. **skip_pct** counts zero or repeated Metal presentation timestamps among resolved presentations. Review discarded, dropped, lost and superseded frames separately.
- **hold** measures actual queue residence including scheduling. **planned_hold** measures deliberate delay. The live study measures displayed age from local decoder output. The simulator uses queue arrival. Time-weighted age increases while the screen keeps showing an old frame.
- **gap_stage** is conservative. A receive wait can occur inside a frame or end just before a dropped frame. The independent receive counts include intervening skipped and dropped submissions. A long receive wait alone cannot locate the cause, and decode-to-display timing cannot measure controller latency.
- The files contain relative times, numerical counters and fixed labels. There are no raw packets, audio, video, key events or account identifiers. The study files persist until you remove them.
