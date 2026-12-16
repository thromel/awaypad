// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#pragma once

#include <algorithm>
#include <array>
#include <cstdint>

// For a 60 fps direct stream. All times are monotonic microseconds. The
// predictor never waits for future input and does not assume a fixed period.
class PeriodicGap
{
public:
    static constexpr int64_t maxHold = 50000;

    static constexpr int64_t leadUs(bool shortWindow) { return shortWindow ? 250000 : 950000; }

    int64_t deadline(int64_t arrival, bool shortWindow = false)
    {
        const int64_t interval = arrival - lastArrival;
        if (!lastArrival || interval <= 0 || interval > 500000) {
            *this = PeriodicGap();
            lastArrival = lastDeadline = arrival;
            return arrival;
        }

        // Learn the start of the gap, since the length of the following
        // interruption can vary. Discard a prediction after one missed cycle.
        if (predicted && lastArrival > predicted + tolerance) {
            predicted = 0;
            history = {};
        }
        if (interval >= 65000)
            observe(lastArrival);
        const bool draining = lastDeadline > lastArrival;
        lastArrival = arrival;

        // The opt-in short window delays fewer frames beforehand, at the
        // cost of wider spacing while building the same bounded reserve.
        // A real gap consumes it immediately in either mode.
        int64_t due = arrival;
        if (predicted && arrival >= predicted - leadUs(shortWindow) && arrival <= predicted + 20000) {
            due = std::clamp(lastDeadline + (shortWindow ? 20500 : 17600), arrival, arrival + maxHold);
        } else if (draining) {
            // Recover about 3 ms per 60 Hz frame, including the last
            // partial frame of reserve. A real gap clears it immediately.
            due = std::clamp(lastDeadline + 13666, arrival, arrival + maxHold);
        }
        lastDeadline = due;
        return due;
    }

    int64_t prediction() const { return predicted; }

private:
    static constexpr int64_t tolerance = 75000;
    int64_t lastArrival = 0;
    int64_t lastDeadline = 0;
    int64_t period = 0;
    int64_t predicted = 0;
    std::array<int64_t, 8> history{};

    void observe(int64_t start)
    {
        if (predicted) {
            const int64_t error = start - predicted;
            if (error >= -tolerance && error <= tolerance) {
                period += error / 4;
                predicted = start + period;
            }
            return;
        }

        // Require three interruptions with matching spacing. Allow
        // unrelated stalls between them without learning from every blip.
        for (std::size_t i = 0; i < history.size() && history[i]; ++i) {
            const int64_t candidate = start - history[i];
            if (candidate < 3000000 || candidate > 30000000)
                continue;
            for (std::size_t j = i + 1; j < history.size() && history[j]; ++j) {
                const int64_t error = history[i] - history[j] - candidate;
                if (error >= -tolerance && error <= tolerance) {
                    period = (start - history[j]) / 2;
                    predicted = start + period;
                    return;
                }
            }
        }
        std::move_backward(history.begin(), history.end() - 1, history.end());
        history.front() = start;
    }
};
