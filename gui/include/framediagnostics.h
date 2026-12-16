// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// One optional collector per session. All times are microseconds on Chiaki's
// monotonic clock. Missing stages use zero. No frame payloads or account data.
class FrameDiagnostics
{
    struct State;
    enum class Event { Pending, Submitted, Completed, Presented, Skipped, Discarded,
                       Dropped, Failed, Fallback, Interrupted };

public:
    static constexpr size_t capacity = 4096;

    struct Timing {
        uint64_t packet = 0, assemblyStart = 0, assembled = 0;
        uint64_t decodeStart = 0, decodeSubmit = 0, decoded = 0;
        bool repaired = false;
        uint16_t sourceIndex = 0;
        bool hasIndex = false;
        uint64_t received = 0, videoGap = 0, mediaGap = 0, receiveWait = 0;
        uint32_t lost = 0, superseded = 0;

        template<typename T> static Timing from(const T &t)
        {
            return {t.first_packet_us, t.assembly_start_us, t.assembled_us,
                    t.decode_start_us, t.decode_submit_us, t.decoded_us,
                    t.fec_recovered, t.frame_index, t.first_packet_us != 0,
                    t.first_receive_us, t.max_video_gap_us, t.max_media_gap_us, t.max_receive_wait_us,
                    t.frames_lost, t.decoder_discarded};
        }
    };

    struct Summary {
        size_t frames = 0, submitted = 0, presented = 0, skipped = 0;
        size_t discarded = 0, dropped = 0, failed = 0, fallback = 0, interrupted = 0;
        uint64_t lost = 0, superseded = 0, repaired = 0, repeated = 0;
        size_t gaps = 0, intervalSamples = 0, localSamples = 0, packetSamples = 0, gpuSamples = 0;
        double intervalP95Ms = 0, localP95Ms = 0, packetP95Ms = 0, gpuP95Ms = 0;
        double presentedFps = 0, skipPercent = 0;
        size_t gapsWithReceiveWait = 0;
        uint64_t lastGapReceiveWaitUs = 0;
        std::string lastGap = "none";
    };

    class Ticket
    {
    public:
        explicit operator bool() const { return id != 0; }
        void submitted(uint64_t us) const { record(Event::Submitted, us); }
        void completed(uint64_t us) const { record(Event::Completed, us); }
        void presented(uint64_t us) const { record(us ? Event::Presented : Event::Skipped, us); }
        void dropped() const { record(Event::Dropped); }
        void failed() const { record(Event::Failed); }
        void fallback() const { record(Event::Fallback); }
        void interrupted() const { record(Event::Interrupted); }

    private:
        friend class FrameDiagnostics;
        std::weak_ptr<State> owner;
        uint64_t id = 0, generation = 0;
        void record(Event event, uint64_t us = 0) const;
    };

private:
    struct Entry {
        uint64_t id = 0, generation = 0;
        Timing timing;
        uint64_t arrival = 0, planned = 0, release = 0, submit = 0, gpu = 0, display = 0;
        Event status = Event::Pending;
        uint64_t interval = 0;
        bool hasInterval = false;
        const char *gap = "";
    };

public:
    struct Snapshot {
        Summary summary;
        std::string csv(uint64_t sessionOrigin = 0) const;

    private:
        friend class FrameDiagnostics;
        std::vector<Entry> rows;
    };

    FrameDiagnostics();
    FrameDiagnostics(const FrameDiagnostics &) = delete;
    FrameDiagnostics &operator=(const FrameDiagnostics &) = delete;
    Ticket begin(Timing timing, uint64_t arrivalUs, uint64_t releaseUs, uint64_t plannedUs = 0);
    void discarded(Timing timing, uint64_t arrivalUs, uint64_t plannedUs = 0);
    void preparationFailed(Timing timing);
    void segment();  // Keep prior measurements but never bridge visibility gaps.
    void reset();    // Forget all samples and invalidate outstanding tickets.
    uint64_t latestPresentationUs() const;
    // Current segment, last two seconds. Zero means no fresh display interval.
    double recentPresentedFps(uint64_t nowUs) const;
    Snapshot snapshot() const;

private:
    std::shared_ptr<State> state;
    Ticket append(Timing timing, uint64_t arrival, uint64_t planned, uint64_t release, Event event);
    static const char *classify(const Entry &first, const Entry &second);
};
