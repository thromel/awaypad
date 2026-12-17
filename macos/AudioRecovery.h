// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#pragma once
#include <algorithm>
#include <cstdint>

// Render-thread only. Bridge a short starvation from recent output, without
// waiting for another packet or advancing the state of the Opus decoder.
class AudioRecovery {
    static constexpr unsigned size = 2048;
    float samples[size][2] = {};
    unsigned cursor = 0, valid = 0, lag = 0, age = 0, blend = 0;
    unsigned overlap = 0, limit = 0;

    float past(unsigned offset, unsigned channel) const {
        return samples[(cursor-offset) & (size-1)][channel];
    }

public:
    void reset() { cursor = valid = lag = age = blend = 0; }

    void begin(unsigned rate, unsigned channels) {
        lag = age = blend = 0;
        overlap = rate / 500; // 2 ms
        limit = rate * 80 / 1000;
        if (!overlap || rate > 48000 || valid < rate / 50 + overlap) return;

        // Match a common period for both channels. Bound the work even for
        // noise. Read only private history, never a released producer slot.
        float best = 1e9f;
        for (unsigned d = 2*overlap; d <= rate/50; ++d) {
            float cost = 0;
            for (unsigned i = 1; i <= overlap; i += 3) {
                for (unsigned c = 0; c < channels; ++c) {
                    float delta = past(i,c) - past(d+i,c);
                    cost += delta*delta;
                }
                if (cost >= best) break;
            }
            if (cost < best) {
                best = cost;
                lag = d;
                if (best == 0) break; // Exact match, including silence.
            }
        }
    }

    bool fill(float *out, unsigned channels) {
        if (!lag || age >= limit) return false;
        // Overlap successive periods to avoid a click at each wrap. Fade
        // away during a long outage instead of sustaining a frozen note.
        unsigned offset = age % lag;
        unsigned distance = lag-offset;
        float gain = std::min(1.f, float(limit-age)/(limit*0.75f));
        for (unsigned c = 0; c < channels; ++c) {
            float value = past(distance,c);
            if (distance <= overlap) {
                float mix = float(distance)/overlap;
                value = mix*value + (1-mix)*past(lag+distance,c);
            }
            out[c] = value*gain;
        }
        ++age;
        return true;
    }

    void resume() {
        blend = lag && age < limit ? overlap : 0;
        if (!blend) valid = 0;
    }

    void accept(float *frame, unsigned channels) {
        if (blend) {
            float tail[2] = {};
            fill(tail, channels);
            float mix = float(blend--)/overlap;
            for (unsigned c = 0; c < channels; ++c)
                frame[c] += mix*(tail[c]-frame[c]);
            // Keep the loop fixed until the crossfade has finished.
            if (!blend) valid = 0;
            return;
        }
        for (unsigned c = 0; c < channels; ++c) samples[cursor][c] = frame[c];
        cursor = (cursor+1) & (size-1);
        valid = std::min(size,valid+1);
    }
    bool blending() const { return blend != 0; }
};
