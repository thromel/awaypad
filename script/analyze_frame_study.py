#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
"""Usage: python3 script/analyze_frame_study.py STUDY_DIRECTORY | --self-test

Read one local FrameStudy directory. Output aggregate JSON by default.
--replay STUDY_DIRECTORY writes only relative times for test_pacing_replay.sh. Times in ms
unless labeled otherwise. Visible runs exclude their first and last second,
including at mode, block, recording or segment breaks. Seconds and distinct
FPS use continuous presentation intervals. Bitrate averages sampled ticks.
Age integrates time since local decode while the image remained on screen.
Held counts released frames with an intentional delay. Bitrate thresholds
describe encoder throughput, not measured motion. Receive evidence counts
intervals with matching packet observations, including skipped or dropped
frames. A receive wait includes scheduling. No metric measures input latency.
"""
import csv
import json
import math
import sys
from bisect import bisect_right
from collections import Counter, defaultdict
from itertools import groupby
from pathlib import Path

SECOND = 1_000_000
STAGES = set(("packet arrival|packet collection|assembly|decoder input|decoder submission|"
              "decode|handoff|pacer|submission|GPU|presentation|packet reordering|"
              "media receive|video receive|unknown").split("|"))
STATES = set("pending submitted completed presented skipped discarded dropped failed fallback interrupted".split())


def rows(path):
    with path.open(newline="", encoding="utf-8") as stream:
        for row in csv.DictReader(stream):
            # A snapshot being written may end partway through a line.
            if None not in row and None not in row.values():
                yield row


def windows(root):
    runs = []
    current = None
    for row in rows(root / "windows.csv"):
        at, visible, block, mode = (int(row[k]) for k in ("elapsed_us", "visible", "block", "prediction"))
        if not visible or block == 8:  # terminal row restores the original mode
            current = None
            continue
        speed = float(row["video_mbps"])
        if visible != 1 or not 0 <= block < 8 or mode not in (0, 1) or not 0 <= speed <= 10000:
            raise ValueError
        if not current or current[:2] != (block, mode) or not 0 < at - current[2][-1][0] < 2 * SECOND:
            current = block, mode, []
            runs.append(current)
        current[2].append((at, speed))
    return runs


def frames(root):
    latest = {}
    for path in sorted(root.glob("frames-[0-9][0-9][0-9].csv")):
        for row in rows(path):
            key = int(row["frame"])
            if row["status"] not in STATES:
                continue
            # Completed callbacks supersede pending ones. A later snapshot's
            # first frame may no longer have its predecessor in the ring.
            previous = latest.get(key)
            if previous and not row["interval_us"]:
                row["gap_stage"] = previous["gap_stage"]
            latest[key] = row
    return [latest[key] for key in sorted(latest)]


def sample(row, name):
    value = row.get(name + "_us")
    return int(value) if value else None


class Stats:
    def __init__(self):
        self.count = Counter()
        self.stages = Counter()
        self.values = defaultdict(list)
        self.age_sum = self.age_span = 0
        self.span_by_block = Counter()
        self.receive = Counter()
        self.progress = Counter()

    def add(self, records, block):
        prev = None
        evidence = set()
        for row in records:
            state = row["status"]
            self.count[state] += 1
            for key in ("frames_lost", "decoder_discarded", "fec_recovered"):
                self.count[key] += int(row.get(key) or 0)
            for key in ("max_video_gap", "max_media_gap", "max_receive_wait"):
                value = sample(row, key)
                if value is not None:
                    self.values[key].append(value)
                    if value > 50000:
                        evidence.add(key)
            for key, start, end in (
                ("reorder", "received", "packet"), ("collection", "packet", "assembly_start"),
                ("assembly", "assembly_start", "assembled"), ("decode", "assembled", "decoded"),
                ("handoff", "decoded", "arrival"), ("planned_hold", "arrival", "planned"),
                ("hold", "arrival", "release"), ("submission", "release", "submit"),
                ("gpu", "submit", "gpu_end")):
                a, b = sample(row, start), sample(row, end)
                if a is not None and b is not None and b >= a:
                    self.values[key].append(b - a)
                    if key == "planned_hold" and b > a and sample(row, "release") is not None:
                        self.count["held"] += 1
            if state != "presented":
                if state not in ("skipped", "discarded", "dropped"):
                    prev = None
                    evidence.clear()
                continue
            shown = sample(row, "present")
            if shown is None:
                prev = None
                evidence.clear()
                continue
            decoded = sample(row, "decoded")
            if prev and shown == prev[0]:
                self.count["repeated"] += 1
                evidence.clear()
                prev = shown, decoded
                continue
            for start in ("decoded", "received"):
                stamp = sample(row, start)
                if stamp is not None and shown >= stamp:
                    self.values[start + "_to_present"].append(shown - stamp)
            if prev and shown > prev[0]:
                delta = shown - prev[0]
                self.values["interval"].append(delta)
                self.span_by_block[block] += delta
                # The first returning frame can be skipped. Collect evidence
                # across the interval independently of its strict gap stage.
                both = {"max_media_gap", "max_receive_wait"} <= evidence
                if delta > 50000:
                    self.receive.update(evidence)
                    self.receive["both"] += both
                    stage = row["gap_stage"]
                    self.stages[stage if stage in STAGES else "unknown"] += 1
                elif both:
                    self.receive["shorter"] += 1
                if prev[1] is not None and prev[1] <= prev[0]:
                    self.age_sum += delta * (prev[0] - prev[1] + delta / 2)
                    self.age_span += delta
            evidence.clear()
            prev = shown, decoded

    def report(self):
        def percentile(key, pct, scale=1000):
            values = self.values[key]
            if values:
                return round(values[math.ceil(len(values) * pct / 100) - 1] / scale, 3)

        for values in self.values.values():
            values.sort()
        c = self.count
        intervals, speed = self.values["interval"], self.values["mbps"]
        span = sum(intervals) / SECOND
        misses = c["skipped"] + c["repeated"]
        distinct = c["presented"] - c["repeated"]
        return {
            "presentation_confirmed": span > 0,
            "exposed_without_presentation_ticks": self.progress[0] if self.progress else None,
            "blocks": len(self.span_by_block), "seconds": round(span, 3),
            "seconds_by_block": {k: round(v / SECOND, 3) for k, v in self.span_by_block.items()},
            "video_mbps": round(sum(speed) / len(speed), 3) if speed else None,
            "video_mbps_p50": percentile("mbps", 50, 1), "video_mbps_p95": percentile("mbps", 95, 1),
            "video_samples": len(speed),
            **{f"samples_ge_{limit}_mbps": sum(v >= limit for v in speed) for limit in (10, 15, 18)},
            "fps": round(len(intervals) / span, 3) if span else None,
            "distinct": distinct, "skipped": c["skipped"], "repeated": c["repeated"],
            "skip_pct": round(100 * misses / (distinct + misses), 3) if distinct + misses else None,
            **{k: c[k] for k in ("held", "discarded", "dropped", "failed", "frames_lost", "decoder_discarded", "fec_recovered")},
            "over25": sum(d > 25000 for d in intervals), "over50": sum(self.stages.values()),
            "over50_per_min": round(60 * sum(self.stages.values()) / span, 3) if span else None,
            "gap_stage": dict(self.stages),
            "over50_with_video_gap_gt50": self.receive["max_video_gap"],
            "over50_with_media_gap_gt50": self.receive["max_media_gap"],
            "over50_with_receive_wait_gt50": self.receive["max_receive_wait"],
            "over50_with_media_and_wait_gt50": self.receive["both"],
            "le50_with_media_and_wait_gt50": self.receive["shorter"],
            "weighted_age_ms": round(self.age_sum / self.age_span / 1000, 3) if self.age_span else None,
            "age_coverage_s": round(self.age_span / SECOND, 3),
            "decoded_to_present_p50_ms": percentile("decoded_to_present", 50),
            "p95_ms": {k: percentile(k, 95) for k in ("interval", "reorder", "collection", "assembly",
                       "decode", "handoff", "hold", "submission", "gpu", "decoded_to_present", "received_to_present")},
            "p99_ms": {k: percentile(k, 99) for k in ("interval", "hold", "planned_hold")},
            "max_ms": {k: percentile(k, 100) for k in ("interval", "hold", "planned_hold", "max_video_gap",
                       "max_media_gap", "max_receive_wait")},
        }


def segments(root, runs):
    starts = [ticks[0][0] for _, _, ticks in runs]

    def groups():
        for offset, row in enumerate(frames(root)):
            at = next((sample(row, k) for k in ("arrival", "decoded", "present") if row.get(k + "_us")), -1)
            i = bisect_right(starts, at) - 1
            if i >= 0 and at <= runs[i][2][-1][0]:
                # An absent frame ordinal implies a recording hole.
                yield (i, int(row["segment"]), int(row["frame"]) - offset), at, row

    for (i, _, _), group in groupby(groups(), key=lambda record: record[0]):
        yield runs[i], list(group)


def replay(root):
    # Keep queue entries even when the original pacer discarded them. Reset
    # at each visibility change, mode switch, export hole or new generation.
    for _, data in segments(root, windows(root)):
        arrivals = [sample(r, "arrival") for _, _, r in data if r.get("arrival_us")]
        if len(arrivals) < 2:
            continue
        if min(arrivals) < 0 or max(arrivals) >= 10**12 or arrivals != sorted(arrivals):
            raise ValueError
        yield f"{arrivals[0] / SECOND:.6f} visible 1"
        for t in arrivals:
            yield f"{t / SECOND:.6f} arrival {t}"
        yield f"{arrivals[-1] / SECOND:.6f} visible 0"


def analyze(root):
    runs = windows(root)
    # Older recordings predate the experimental short window.
    leads = {int(r.get("lead_ms", 950)) for r in rows(root / "windows.csv")
             if r["prediction"] == "1" and r["block"] != "8"}
    if len(leads) > 1 or not leads.issubset({250, 950}):
        raise ValueError
    modes = {}
    for _, mode, _ in runs:
        modes.setdefault(mode, Stats())

    # Keep skipped submissions in the metrics. The independent display
    # signal controls the study clock, never which failures get counted.
    for row in rows(root / "windows.csv"):
        if row["visible"] == "1" and row["block"] != "8" and "display_progress" in row:
            if row["display_progress"] not in ("0", "1"):
                raise ValueError
            modes[int(row["prediction"])].progress[int(row["display_progress"])] += 1

    for (block, mode, ticks), data in segments(root, runs):
        start, end = data[0][1] + SECOND, data[-1][1] - SECOND
        if start >= end:
            continue
        stats = modes[mode]
        stats.values["mbps"].extend(speed for at, speed in ticks if start <= at <= end)
        stats.add((row for _, at, row in data if start <= at <= end and (sample(row, "present") or at) <= end), block)
    return {("prediction_on" if mode else "prediction_off"):
            {**stats.report(), "lead_ms": next(iter(leads), 950) if mode else 0}
            for mode, stats in modes.items()}


def self_test():
    from tempfile import TemporaryDirectory
    with TemporaryDirectory() as temp:
        root = Path(temp)
        (root / "windows.csv").write_text("elapsed_us,visible,block,prediction,video_mbps,loss\n" +
            "".join(f"{i*SECOND},{int(i != 5)},{int(i > 5)},{int(i < 5)},20,0\n" for i in range(11)))
        header = ("frame,segment,arrival_us,release_us,decoded_us,present_us,status,interval_us,gap_stage,"
                  "planned_us,max_video_gap_us,max_media_gap_us,max_receive_wait_us\n")
        def frame(i, at, state="presented", stage="", segment=1):
            display = at + 10000 if state == "presented" else ""
            gaps = "80000,70000,60000" if state == "dropped" else ",,"
            return f"{i},{segment},{at},{at+500},{at-2000},{display},{state},,{stage},{at+int(i==2)},{gaps}\n"
        (root / "frames-001.csv").write_text(header + frame(1, 0) + frame(2, 1200000) + frame(3, 1210000, "pending"))
        (root / "frames-002.csv").write_text(header + frame(3, 1210000, "dropped") +
            frame(4, 1250000, "skipped") + frame(5, 1260000, stage="private") + frame(6, 1260000) +
            frame(7, 1280000) + frame(8, 4000000) + frame(9, 5000000) + frame(10, 6000000) +
            frame(11, 7800000) + frame(12, 7820000) + frame(13, 10000000) + "14,")
        report = analyze(root)
        a, b = report["prediction_on"], report["prediction_off"]
        assert a["lead_ms"] == 950 and b["lead_ms"] == 0
        assert a["distinct"] == 3 and a["skipped"] == a["repeated"] == 1 and a["fps"] == 25
        assert a["dropped"] == a["held"] == a["over50_with_media_and_wait_gt50"] == 1
        assert not a["le50_with_media_and_wait_gt50"] and not b["over50_with_video_gap_gt50"]
        assert a["video_mbps_p95"] == 20 and a["video_samples"] == a["samples_ge_18_mbps"] == 3
        assert a["seconds_by_block"] == {0: 0.08}
        assert a["gap_stage"] == {"unknown": 1} and a["weighted_age_ms"] == 37
        assert a["p99_ms"]["hold"] == 0.5 and a["decoded_to_present_p50_ms"] == 12
        assert b["seconds"] == 0.02 and b["fps"] == 50 and not b["over25"]
        assert "private" not in json.dumps(report)
        encoded = list(replay(root))
        assert encoded and encoded[0].endswith("visible 1") and encoded[-1].endswith("visible 0")
        assert all(len(line.split()) == 3 and "private" not in line for line in encoded)
        (root / "frames-002.csv").write_text(header + frame(3, 1210000, segment=2) + frame(4, 4000000, segment=2))
        assert analyze(root)["prediction_on"]["fps"] is None
        assert a["presentation_confirmed"] and a["exposed_without_presentation_ticks"] is None
        # A locked session may stay exposed with only zero Metal timestamps.
        (root / "windows.csv").write_text("elapsed_us,visible,block,prediction,video_mbps,loss,lead_ms,display_progress\n" +
            "".join(f"{i*SECOND},1,0,1,20,0,950,0\n" for i in range(6)))
        (root / "frames-001.csv").write_text(header)
        (root / "frames-002.csv").write_text(header + "".join(frame(i + 1, i * SECOND, "skipped") for i in range(6)))
        locked = analyze(root)["prediction_on"]
        assert not locked["presentation_confirmed"] and locked["exposed_without_presentation_ticks"] == 6
        assert locked["fps"] is None and locked["skipped"] == 4 and locked["skip_pct"] == 100


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "--replay":
        try:
            for line in replay(Path(sys.argv[2])):
                print(line)
        except (OSError, ValueError, KeyError, OverflowError, csv.Error):
            sys.exit("Could not convert study to queue arrivals.")
        sys.exit(0)
    if len(sys.argv) != 2 or sys.argv[1] == "--help":
        print(__doc__)
        sys.exit(0 if len(sys.argv) == 2 else 2)
    if sys.argv[1] == "--self-test":
        self_test()
        print("Synthetic frame study passed.")
    else:
        try:
            print(json.dumps(analyze(Path(sys.argv[1])), indent=2, allow_nan=False))
        except (OSError, ValueError, KeyError, OverflowError, csv.Error):
            sys.exit("Could not read the frame study. Check directory and CSV format.")
