// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include "periodicgap.h"

#include <cstdio>
#include <cstdlib>

#define CHECK(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "line %d: %s\n", __LINE__, #condition); std::exit(1); \
} } while (0)

static constexpr int64_t frame = 16667;
static constexpr int64_t first = 1000000;
static constexpr int64_t period = 600 * frame;

static int64_t train(PeriodicGap &clock)
{
    // One unrelated interruption must not erase the other observations.
    for (int i = 0; i <= 1206; ++i) {
        if (i % 600 > 0 && i % 600 < 6)
            continue;
        if (i > 210 && i < 215)
            continue;
        int64_t now = first + i * frame;
        CHECK(clock.deadline(now) == now);
    }
    CHECK(clock.prediction() == first + 3 * period);
    return first + 1206 * frame;
}

int main()
{
    PeriodicGap clock;
    for (int i = 0; i < 7200; ++i) {
        const int64_t now = first + i * frame + i % 7 * 700;
        CHECK(clock.deadline(now) == now);
        CHECK(!clock.prediction());
    }

    for (bool miss : {false, true}) {
        clock = {};
        int64_t previous = train(clock);
        const int64_t expected = clock.prediction();
        int64_t last = previous;
        for (int64_t now = previous + frame; now <= expected; now += frame) {
            int64_t due = clock.deadline(now);
            CHECK(due >= now && due <= now + PeriodicGap::maxHold);
            CHECK(due > last && due - last <= 17600);
            if (now < expected - 950000)
                CHECK(due == now);
            last = due;
        }
        CHECK(last - expected >= 48000);
        if (miss) {
            // A missed prediction used to release the last pair 1.34 ms
            // apart when the remaining hold fell below one frame.
            int64_t totalHold = 0;
            for (int i = 1; i <= 30; ++i) {
                int64_t now = expected + i * frame;
                int64_t due = clock.deadline(now);
                CHECK(due - last >= 13666);
                CHECK(due >= now && due <= now + PeriodicGap::maxHold);
                totalHold += due - now;
                if (i >= 22)
                    CHECK(due == now);
                last = due;
            }
            CHECK(totalHold <= 450000);
            CHECK(!clock.prediction());
        } else {
            const int64_t next = expected + 6 * frame;
            CHECK(clock.deadline(next) == next);
            CHECK(next - last < 53000);
            CHECK(clock.prediction() == expected + period);
            // After the gap, a burst immediately returns to direct delivery.
            for (int i = 1; i <= 6; ++i)
                CHECK(clock.deadline(next + i * 1000) == next + i * 1000);
        }
    }

    // A shorter ramp leaves the preceding 700 ms untouched. Confirm the
    // ordered reserve, then both actual and missed interruption paths.
    for (bool missed : {false, true}) {
        clock = {};
        int64_t previous = train(clock);
        const auto expected = clock.prediction();
        int held = 0;
        for (auto now = previous + frame; now <= expected; now += frame) {
            const auto due = clock.deadline(now, true);
            if (now < expected - 250000)
                CHECK(due == now);
            CHECK(due > previous && due - previous <= 20500);
            CHECK(due >= now && due - now <= 50000);
            held += due > now;
            previous = due;
        }
        CHECK(held > 0 && held <= 16 && previous - expected == 50000);
        if (missed) {
            for (int i = 1; i <= 24; ++i) {
                const auto now = expected + frame * i;
                const auto due = clock.deadline(now, true);
                CHECK(due - previous >= 13666 && due >= now && due <= now + 50000);
                if (i >= 22)
                    CHECK(due == now);
                previous = due;
            }
        } else {
            const auto next = expected + 6 * frame;
            CHECK(clock.deadline(next, true) == next);
        }
    }

    clock = {};
    const auto t = train(clock);
    CHECK(clock.deadline(t + 1000000) == t + 1000000);
    CHECK(!clock.prediction());
    clock = {};
    train(clock);
    CHECK(clock.deadline(first) == first);
    CHECK(!clock.prediction());
    return 0;
}
