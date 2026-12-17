# Replay AwayPad packet timing offline

Use this test to measure how long AwayPad waits for missing video units and when extra waiting helps reconstruct a frame. It builds in a temporary directory with a C11 compiler and the checkout’s Jerasure and GF-Complete submodules. It leaves the live **16 ms** timeout unchanged. It never opens a socket or launches AwayPad.

Run from the checkout root with the built-in cases, or add one private packet timing file to include a case labeled `trace`.

```sh
./script/test_reorder_replay.sh
./script/test_reorder_replay.sh "$study"/chiaki-*/video-units.csv
```

For a new capture, add `CHIAKI_CAPTURE_REORDER=1` to the [frame study launch](macos-frame-study.md#compare-two-live-policies-on-one-connection) with frame diagnostics enabled. Pacing comparison is optional. Capture stops at 60 seconds or 131,072 video units, whichever comes first. Disconnect normally and let the app finish writing before reading the file.

Use a single session per invocation. Keep the file outside the repository. The optional input has six unsigned decimal columns without a header, in arrival order.

| Column | Meaning |
| --- | --- |
| 1 | Microseconds since the first observed video unit, before reordering |
| 2 | Video packet sequence relative to the first packet, modulo 65,536 |
| 3 | Frame number relative to the first frame, modulo 65,536 |
| 4 | Zero-based unit index in this frame |
| 5 | Total source and parity units in this frame |
| 6 | Number of parity units included in the total |

The first three values start at zero. Preserve duplicate arrivals, ties and rollover. The first unit index can be nonzero. The replay subtracts it from the first packet number to initialize the queue. A [frame study](macos-frame-study.md) containing only frame summaries lacks individual packet arrivals and cannot be converted to this format.

## Interpret the results

All six fixed deadlines and the additional `-repair` policy see the same arrivals. Build 8 uses the 16 ms deadline as an upper bound. It can release a gap earlier if the current frame has enough distinct, compatible units for repair, or if the missing packets are trailing parity for a completed frame. A gap before the first packet of a frame retains the ordinary deadline. The test runs the production 64-entry reorder queue, timeout logic and frame processor. It creates synthetic 16-byte units in memory, encodes parity when needed and checks reconstructed bytes. It uses exact microsecond timers with expiration winning ties. Live socket wakeups, processor scheduling and decoding can change the outcome.

- **ready** counts observed frames that produced complete data. **repaired** is the subset that used forward error correction (FEC). This tests whether the observed unit pattern can be repaired. It cannot establish whether the original stream decoded.
- **incomplete** counts observed frames without enough accepted units. **edge_incomplete** identifies the subset at the beginning or end, which can reflect capture boundaries. A frame absent from the entire recording has no known unit geometry and falls outside the frame count.
- **unsupported** counts frames requiring FEC beyond 256 total units or exceeding the frame processor’s slot limit. These are excluded from both ready and incomplete counts.
- **late_frames** counts frames with at least one distinct unit arriving behind the queue head. A frame can still be repaired. **over_budget** counts complete frames taking more than 16,667 µs from first observed unit to assembly. **evicted** counts queue drops under pressure. **skipped_sequences** counts missing packet positions passed on timeout or early release.
- **blocked_ms** counts wall time with a hole ahead of buffered video. Overlapping waits count once. **waited** counts complete frames delivered after enough distinct units had arrived. **frame_wait_sum_ms** sums those extra delays across frames and can exceed blocked time.
- **over50** and **max_gap_ms** measure intervals between consecutive assembled frames. These exclude the first frame and omit rendering, display and controller timing.

## Regression cases

The steady case sends 1,812 frames at 60 fps. The ordered burst case delays six frames every ten seconds. Every deadline shows three gaps above 50 ms and zero queue blocking. A deadline cannot shorten silence before any later packet arrives.

The reordered case uses those same bursts and delays selected source units by 3, 9 and 17 ms. Each frame has four source units and one parity unit. The boundary case covers sequence wrap, a duplicate and an arrival exactly at 16 ms.

| Deadline | Repaired | Incomplete | Frames with late units | Blocked time |
| --- | ---: | ---: | ---: | ---: |
| 8 ms | 2 | 2 | 4 | 22.2 ms |
| 12 ms | 1 | 1 | 2 | 27.1 ms |
| 16 ms | 1 | 1 | 2 | 31.1 ms |
| 16 ms with early repair | 5 | 1 | 6 | 28.2 ms |
| 20 ms | 0 | 0 | 0 | 32.0 ms |

In the synthetic reordered case, early repair cuts cumulative waiting across complete frames from 124.7 ms to 96.6 ms. The longest assembly gap falls from 126.567 ms to 110.767 ms. More units arrive after their frame is repaired, which can affect reported loss. One frame still lacks enough units by the deadline.

The `multi` case drops two separated source units across a packet sequence wrap. The `parity` case drops the final parity packet as the frame number wraps. Early repair eliminates 15.9 ms and 15.7 ms of extra waiting respectively. All four deadlines still produce three long assembly gaps. Compare multiple real captures before changing a live timeout.
