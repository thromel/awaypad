// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

// Offline scheduling model. No Metal calls, decoder, sockets or user settings.
// Input is the time a prepared frame reaches the presentation queue. Each
// visible segment gets a new predictor. Exact timer wakes and fixed refresh
// slots isolate policy costs from scheduler, compositor and GPU variability.
#include "periodicgap.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <fstream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace {
using Time = int64_t;
using Segment = std::vector<Time>; // microseconds, in arrival order
using Workload = std::vector<Segment>;

// One third of a microsecond per tick gives exact 60 and 120 Hz periods.
constexpr Time ticks = 3, ms = 1000 * ticks, second = 1000 * ms;
constexpr Time lead = ms; // Assume submission needs 1 ms before a refresh.
constexpr unsigned pairs = 4;
enum Policy { Immediate, Predictor, ShortPredictor, OneSlot, PolicyCount };
constexpr const char *names[] = {"immediate", "periodic", "short_prediction", "one_slot"};

void require(bool ok, const char *message)
{
    if (!ok) {
        std::fprintf(stderr, "Pacing replay failed. %s\n", message);
        std::exit(1);
    }
}

struct Display {
    Time period, phase;
    Time refresh(Time submission) const
    {
        return phase + ((submission + lead - phase + period - 1) / period) * period;
    }
};

struct Frame {
    Time arrival, release, display;
    int gapIndex;
};

struct Stats {
    size_t input = 0, discarded = 0, skipped = 0, held = 0, laterSlot = 0;
    size_t gaps25 = 0, gaps25WithoutInputGap = 0, gaps50 = 0;
    Time observed = 0;
    double ageIntegral = 0;
    std::vector<Time> intervals, delays, holds;

    double fps() const { return second * double(intervals.size()) / observed; }
    double age() const { return ageIntegral / observed / ms; }
    void measure(const Frame &frame, Time end)
    {
        const Time duration = end - frame.display;
        require(duration >= 0, "display time regressed");
        observed += duration;
        // Integrate the age of the image that remains on screen between
        // distinct presentations, including frozen intervals.
        ageIntegral += duration * (frame.display - frame.arrival + 0.5 * duration);
        delays.push_back(frame.display - frame.arrival);
    }

    void interval(const Frame &prev, const Frame &next)
    {
        measure(prev, next.display);
        const Time delta = next.display - prev.display;
        intervals.push_back(delta);
        if (delta > 25 * ms) {
            ++gaps25;
            if (prev.gapIndex == next.gapIndex)
                ++gaps25WithoutInputGap;
        }
        if (delta > 50 * ms)
            ++gaps50;
    }
};

void simulate(Stats &stats, const Segment &segment, Display screen, Policy policy)
{
    if (segment.size() < 2)
        return;
    PeriodicGap predictor;
    std::deque<Frame> waiting;
    Frame last{};
    Time previous = 0;
    int gapIndex = 0;
    // All policies stop at the same refresh. A held frame that cannot be
    // shown before the visibility boundary must not appear in the next run.
    const Time end = screen.refresh(segment.back() * ticks);
    auto drain = [&](Time now) {
        while (!waiting.empty() && waiting.front().release <= now) {
            Frame frame = waiting.front();
            waiting.pop_front();
            const Time hold = frame.release - frame.arrival;
            require(hold >= 0 && hold <= (policy == OneSlot ? screen.period : PeriodicGap::maxHold * ticks),
                    "hold exceeded policy bound");
            if (frame.display > end) {
                ++stats.discarded;
                continue;
            }
            stats.holds.push_back(hold);
            stats.held += hold > 0;
            stats.laterSlot += frame.display > screen.refresh(frame.arrival);
            if (last.display == frame.display) {
                // Latest submitted image wins at the refresh cutoff.
                ++stats.skipped;
            } else if (last.display) {
                stats.interval(last, frame);
            }
            last = frame;
        }
    };

    for (const auto us : segment) {
        const Time arrival = us * ticks;
        require(arrival >= previous, "out-of-order input");
        if (previous && arrival - previous > 25 * ms)
            ++gapIndex;
        previous = arrival;
        ++stats.input;
        drain(arrival);
        Time release = arrival;
        if (policy == Predictor || policy == ShortPredictor) {
            release = predictor.deadline(us, policy == ShortPredictor) * ticks;
            if (waiting.size() == 5) { // PresentationQueue::capacity
                waiting.pop_front();
                ++stats.discarded;
            }
        } else if (policy == OneSlot) {
            // Do not slow isolated frames. If this refresh is already
            // occupied, defer only the newest candidate until that refresh,
            // for at most one period. A fresher arrival replaces it.
            if (!waiting.empty()) {
                waiting.pop_front();
                ++stats.discarded;
            }
            if (screen.refresh(arrival) == last.display)
                release = std::min(last.display, arrival + screen.period);
        }
        require(waiting.empty() || waiting.back().release <= release, "release order changed");
        waiting.push_back({arrival, release, screen.refresh(release), gapIndex});
        drain(arrival);
    }
    drain(end);
    stats.discarded += waiting.size();
    require(last.display != 0, "no displayed frame");
    stats.measure(last, end);
}

// Four paired refresh phases per frequency. Reverse the order on alternate
// runs and keep the input and display phase identical within each pair.
void compare(const char *name, const Workload &input)
{
    for (int hz : {60, 120}) {
        std::array<Stats, PolicyCount> results;
        for (unsigned run = 0; run < pairs; ++run) {
            const Time period = second / hz;
            const Display display{period, period * (2 * run + 1) / (2 * pairs)};
            for (int i = 0; i < PolicyCount; ++i) {
                const auto policy = static_cast<Policy>(run % 2 ? PolicyCount - 1 - i : i);
                for (const auto &segment : input)
                    simulate(results[policy], segment, display, policy);
            }
        }
        for (int i = 0; i < PolicyCount; ++i) {
            auto &s = results[i];
            require(s.observed > 0 && s.observed == results[0].observed, "unequal measurement windows");
            require(s.input == results[0].input && s.input == s.discarded + s.skipped + s.delays.size(),
                    "frame accounting mismatch");
            require(i != Immediate || (!s.held && !s.laterSlot), "immediate path held a frame");
            require(i != OneSlot || !s.skipped, "one-slot policy sent two images to one refresh");
            if (std::string(name) == "steady" || std::string(name) == "visibility")
                require(!s.held && s.fps() >= 59.9 && s.fps() <= 60.1 && !s.discarded && !s.skipped &&
                        !s.gaps25, "steady or visible-segment regression");
            if (std::string(name) == "miss" && (i == Predictor || i == ShortPredictor))
                require(s.held && *std::max_element(s.holds.begin(), s.holds.end()) == PeriodicGap::maxHold * ticks,
                        "missed prediction did not exercise the hold limit");
            for (auto *values : {&s.holds, &s.intervals, &s.delays})
                std::sort(values->begin(), values->end());
            auto percentile = [](const std::vector<Time> &samples, size_t rank) {
                return double(samples[(rank * samples.size() + 99) / 100 - 1]) / ms;
            };
            std::printf("%s,%d,%s,%u,%zu,%zu,%.3f,%.3f,%zu,%zu,%zu,%zu,%.3f,%.3f,%.3f,%.3f,%.3f,"
                        "%.3f,%.3f,%.3f,%zu,%zu,%zu,%.3f,%.3f,%.3f\n",
                        name, hz, names[i], pairs, s.input, s.delays.size(), s.fps(),
                        100.0 * (s.skipped + s.discarded) / s.input,
                        s.discarded, s.skipped, s.laterSlot, s.held,
                        percentile(s.holds, 95), percentile(s.holds, 99), percentile(s.holds, 100),
                        percentile(s.intervals, 95), percentile(s.intervals, 100),
                        percentile(s.delays, 50), percentile(s.delays, 95), percentile(s.delays, 99),
                        s.gaps25, s.gaps25WithoutInputGap, s.gaps50, 60.0 * second * s.gaps50 / s.observed,
                        s.age(), s.age() - results[0].age());
        }
    }
}

Segment synthetic(bool jitter, int interruptions, bool burst)
{
    Segment stream;
    // End before a sixth prediction so the measurement cannot cut off a hold.
    for (Time i = 0; i <= 3480; ++i) {
        const Time phase = i % 600;
        const bool interrupted = i >= 600 && i / 600 <= interruptions && phase > 0 && phase <= 6;
        if (interrupted && !burst && phase < 6)
            continue;
        Time us = 1000000 + (i * 1000000 + 30) / 60;
        // Alternate long/short pairs, including two arrivals ~3 ms apart.
        if (jitter && i < 3420)
            us += i % 2 ? 6800 : -6800;
        if (interrupted && burst)
            us = 1000000 + (i / 600) * 10000000 + 100000 + (phase - 1) * 1500;
        stream.push_back(us);
    }
    return stream;
}

// Optional input is the already-filtered timing trace. Never print its
// lines or path. These are surviving queue entries, so earlier losses cannot
// be reconstructed. Never join the callback and pacing clock epochs.
Workload readTrace(const char *path)
{
    std::ifstream file(path);
    require(bool(file), "cannot open timing input");
    Workload result;
    bool visible = false;
    double start = 0, end = 0;
    std::vector<std::pair<double, Time>> entries;
    auto finish = [&] {
        Segment segment;
        for (auto [at, arrival] : entries)
            if (at >= start + 0.35 && at <= end - 0.35)
                segment.push_back(arrival);
        if (segment.size() > 1)
            result.push_back(std::move(segment));
        entries.clear();
    };
    std::string line;
    while (std::getline(file, line)) {
        std::istringstream row(line);
        double at;
        std::string type;
        if (!(row >> at >> type))
            continue;
        end = at;
        if (type == "visible") {
            int on;
            require(bool(row >> on) && (on == 0 || on == 1), "invalid visibility event");
            finish();
            visible = on;
            start = at;
        } else if (visible && type == "arrival") {
            Time arrival;
            require(bool(row >> arrival) && arrival >= 0 && arrival < 1000000000000LL,
                    "invalid queue arrival");
            entries.emplace_back(at, arrival + 1000000);
        } else if (visible && type == "pace") {
            Time arrival, due, released;
            int queued;
            std::string exposed;
            require(bool(row >> arrival >> due >> released >> queued >> exposed) &&
                    arrival >= 0 && arrival < 1000000000000LL, "invalid frame timing");
            if (exposed == "1" || exposed == "true")
                entries.emplace_back(at, arrival + 1000000);
            else {
                require(exposed == "0" || exposed == "false", "invalid exposure flag");
                finish();
                start = at;
            }
        }
    }
    finish();
    require(!result.empty(), "no visible pacing samples after trimming transitions");
    return result;
}
} // namespace

int main(int argc, char **argv)
{
    require(argc <= 2, "usage: test_pacing_replay.sh [filtered-timing-file]");
    if (argc == 2 && std::string(argv[1]) == "--help") {
        std::puts("Usage  test_pacing_replay.sh [filtered-timing-file]\n"
                  "Run deterministic paired simulations, alternating order over four refresh phases.\n"
                  "Counts pool the runs. Each policy gets identical arrivals and a 1 ms render budget.\n"
                  "discarded = before submission or cut by visibility, skipped = superseded on display.\n"
                  "later_slot counts submissions targeting a later refresh than immediate release.\n"
                  "Hold measures arrival to submission. Delay measures arrival to modeled display.\n"
                  "over25_without_input_gap excludes pairs spanning an input gap above 25 ms.\n"
                  "Age is time-weighted since arrival of the displayed frame. Added age compares\n"
                  "to immediate release. These idealized queue timings exclude game input latency.\n"
                  "Trace input uses visible events plus arrival or pace lines. Exclude 350 ms on each segment edge.");
        return 0;
    }
    std::puts("source,hz,policy,runs,input,shown,fps,unshown_pct,discarded,skipped,later_slot,held,"
              "hold_p95_ms,hold_p99_ms,hold_max_ms,interval_p95_ms,interval_max_ms,"
              "delay_p50_ms,delay_p95_ms,delay_p99_ms,over25,over25_without_input_gap,over50,"
              "over50_per_min,weighted_age_ms,added_age_ms");
    const auto steady = synthetic(false, 0, false);
    compare("steady", {steady});
    compare("jitter", {synthetic(true, 0, false)});
    compare("periodic", {synthetic(false, 5, false)});
    compare("burst", {synthetic(false, 5, true)});
    compare("miss", {synthetic(false, 3, false)});
    Segment resumed = steady;
    for (auto &time : resumed)
        time += 65000000;
    compare("visibility", {steady, resumed});
    // A close pair straddles the last available refresh when the view hides.
    Stats cut;
    const Display display{second / 120, 0};
    simulate(cut, {1000000, 1001000}, display, OneSlot);
    simulate(cut, {2000000, 2016667}, display, OneSlot);
    require(cut.discarded == 1 && cut.gaps25 == 0 && cut.intervals.size() == 1 &&
            cut.delays.size() == 3, "visibility boundary retained stale input");
    if (argc == 2)
        compare("trace", readTrace(argv[1]));
}
