// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#pragma once
#include "AudioRecovery.h"
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>

// One producer (Opus), one consumer (Core Audio). The producer publishes only
// complete interleaved frames. The consumer owns the phase and read cursor.
// All time thresholds scale with the negotiated sample rate.
class AudioQueue {
    static constexpr unsigned capacity = 16384; // frames, power of two
    static constexpr unsigned mask = capacity - 1;
    int16_t pcm[capacity][2] = {};
    alignas(64) std::atomic<unsigned> read{0};
    alignas(64) std::atomic<unsigned> write{0};
    unsigned channels = 0, rate = 48000;
    bool playing = false, started = false;
    unsigned target = 0, stable = 0, drought = 0;
    double phase = 0, speed = 1;
    float envelope = 0, previous[2] = {};
    unsigned crossfade = 0;
    AudioRecovery recovery;

    unsigned ms(unsigned value) const { return rate * value / 1000; }
    float sample(unsigned index, unsigned c) const { return pcm[index & mask][c] / 32768.f; }

public:
    std::atomic<int> volume{128};
    std::atomic<uint64_t> rendered{0}, signal{0}, underruns{0}, missing{0}, trimmed{0}, overflow{0};
    std::atomic<uint64_t> concealed{0}, unfilled{0};
    std::atomic<unsigned> queued{0}, reserve{0};

    // Called before attaching the audio source, never while rendering.
    void configure(unsigned count, unsigned frequency) {
        recovery.reset();
        channels = count;
        rate = frequency;
        sampleRate = rate;
        target = ms(20);
        reserve = 20;
        read = write = 0;
        playing = started = false;
        stable = crossfade = drought = 0;
        phase = envelope = 0;
        speed = 1;
        previous[0] = previous[1] = 0;
    }
    double milliseconds(uint64_t frames) const { return frames * 1000.0 / sampleRate.load(); }
    std::atomic<unsigned> sampleRate{48000};
    void append(const int16_t *p, unsigned frames) {
        unsigned w = write.load(std::memory_order_relaxed);
        if (!channels || frames > capacity || w - read.load(std::memory_order_acquire) > capacity - frames) {
            overflow += frames;
            return;
        }
        if (!frames) return;
        if (channels == 2) {
            // Opus already supplies interleaved stereo. Publish both parts
            // of a wrapped packet together with the release store below.
            const unsigned offset = w & mask;
            const unsigned first = std::min(frames, capacity-offset);
            std::memcpy(pcm+offset, p, first * sizeof(pcm[0]));
            if (first < frames)
                std::memcpy(pcm, p + 2*first, (frames-first) * sizeof(pcm[0]));
        } else {
            for (unsigned f = 0; f < frames; ++f) pcm[(w+f)&mask][0] = p[f];
        }
        write.store(w+frames, std::memory_order_release);
    }

    // No heap, locks, syscalls, ARC, or network operations on the audio thread.
    void play(unsigned frames, float *left, float *right) {
        if (channels == 2) render<2>(frames,left,right);
        else if (channels == 1) render<1>(frames,left,nullptr);
    }

private:
    // Select the channel count once per callback so the inner sample
    // loops and recovery history writes can be unrolled.
    template<unsigned count>
    void render(unsigned frames, float *left, float *right) {
        unsigned r = read.load(std::memory_order_relaxed);
        const unsigned w = write.load(std::memory_order_acquire);
        const unsigned fade = std::max(1u,ms(2));
        const float gain = volume.load(std::memory_order_relaxed)/128.f;
        // Don't throw away a normal late burst. Recover gradually. Only
        // resynchronize for a severe backlog, e.g. after output was suspended.
        if (w-r > ms(150)) {
            trimmed += w-r-target;
            r = w-target;
            phase = 0;
            crossfade = fade;
        }
        if (!playing && w-r >= std::max(target, std::min(frames+2,capacity/2))) {
            // Grow only after actual starvation. A late burst is kept intact,
            // so its depth also tells us how much protection was missing.
            if (started) target = std::min(ms(50),target + std::max(ms(10),drought));
            if (started) recovery.resume();
            drought = 0;
            playing = started = true;
            phase = 0;
            envelope = recovery.blending() ? 1.f : 0.f;
            speed = 1;
        }
        if (playing) {
            // A small slew absorbs clock skew without deleting entire packets.
            const int error = int(w-r) - int(target);
            double desired = 1;
            if (error > int(ms(35))) desired = 1.012;
            else if (error > int(ms(10))) desired = 1.003;
            else if (error < -int(ms(6))) desired = 0.997;
            speed += (desired-speed)*0.1;
            if ((stable += frames) >= ms(15000)) {
                stable = 0;
                if (target > ms(20)) target = std::max(ms(20),target-ms(5));
            }
        }
        unsigned played = 0, audible = 0, filled = 0;
        float *outputs[2] = {left,right};
        for (unsigned f = 0; f < frames; ++f) {
            if (playing && w-r < 2) {
                recovery.begin(rate,count);
                ++underruns;
                playing = false;
                stable = 0;
            }
            float frame[2] = {};
            if (!playing) {
                if (started && recovery.fill(frame,count)) ++filled;
            } else {
                envelope = std::min(envelope + 1.f/fade,1.f);
                for (unsigned c = 0; c < count; ++c) {
                    const float a = sample(r,c), b = sample(r+1,c);
                    frame[c] = (a + float(phase)*(b-a)) * envelope;
                }
                recovery.accept(frame,count);
            }
            for (unsigned c = 0; c < count; ++c) {
                float value = frame[c] * gain;
                if (crossfade) value = previous[c] + (value-previous[c])/crossfade;
                outputs[c][f] = previous[c] = value;
            }
            if (crossfade) --crossfade;
            if (!playing) continue;
            if (left[f] != 0) ++audible;
            ++played;
            phase += speed;
            const unsigned step = unsigned(phase);
            r += step;
            phase -= step;
        }
        if (started) {
            missing += frames-played;
            concealed += filled;
            unfilled += frames-played-filled;
            drought = std::min(ms(50),drought+frames-played);
        }
        rendered += played;
        signal += audible;
        reserve = target*1000/rate;
        queued = (w-r)*1000/rate;
        read.store(r,std::memory_order_release);
    }
};
