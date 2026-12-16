// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#pragma once

#include "periodicgap.h"
#include "framediagnostics.h"
#include <chiaki/ffmpegdecoder.h>
extern "C" {
#include <libavutil/hwcontext.h>
}

#include <array>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <utility>

// One decoder producer, one presentation consumer. Bound frame ownership
// before posting to the GUI event loop, even if the GUI stops servicing it.
class PresentationQueue
{
    struct FreeFrame {
        void operator()(AVFrame *frame) const { av_frame_free(&frame); }
    };

public:
    static constexpr size_t capacity = 5;
    enum class Wake { Posted, Timer };

    explicit PresentationQueue(bool predictGaps = true, std::shared_ptr<FrameDiagnostics> diagnostics = {},
                               bool shortWindow = false)
        : predictGaps(predictGaps), shortWindow(shortWindow), diagnostics(std::move(diagnostics)) {}

    struct Item {
        std::unique_ptr<AVFrame, FreeFrame> frame;
        double pts = 0, duration = 0;
        bool recovered = false;
        int32_t lost = 0;
        int64_t arrival = 0, due = 0;
        FrameDiagnostics::Timing stages;

        ChiakiFfmpegFrame release()
        {
            return { frame.release(), pts, duration, recovered };
        }
    };

    struct Result {
        Item item;
        FrameDiagnostics::Ticket ticket;
        int64_t nextDeadline = 0;
        size_t queued = 0;
    };

    // The optional comparison changes policy only between frames. Never
    // change a queued frame's deadline or discard one for a measurement.
    bool setPredictionWhenIdle(bool enabled)
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (count)
            return false;
        if (enabled != predictGaps) {
            predictGaps = enabled;
            timing = {};
            if (diagnostics)
                diagnostics->segment();
        }
        return true;
    }

    int predictionLeadMs() const { return int(PeriodicGap::leadUs(shortWindow) / 1000); }

    // Takes ownership. Only the first producer since the last posted wake
    // needs to schedule a GUI event. A timer wake cannot consume that event.
    bool push(ChiakiFfmpegFrame frame, int32_t lost, int64_t arrival, FrameDiagnostics::Timing stages = {})
    {
        Item item;
        item.frame.reset(frame.frame);
        item.pts = frame.pts;
        item.duration = frame.duration;
        item.recovered = frame.recovered;
        item.lost = lost;
        item.arrival = arrival;
        item.stages = stages;

        // Opening a menu can change the representation of the same video
        // between a VideoToolbox surface and its mapped NV12 planes.
        int contentFormat = frame.frame->format;
        if (contentFormat == AV_PIX_FMT_VIDEOTOOLBOX && frame.frame->hw_frames_ctx) {
            const auto *ctx = reinterpret_cast<const AVHWFramesContext *>(frame.frame->hw_frames_ctx->data);
            contentFormat = ctx->sw_format;
        }

        std::lock_guard<std::mutex> lock(mutex);
        if (frame.frame->width != width || frame.frame->height != height || contentFormat != format) {
            while (count)
                recordDiscard(pop());
            if (diagnostics && width)
                diagnostics->segment();
            timing = {};
            width = frame.frame->width;
            height = frame.frame->height;
            format = contentFormat;
        }
        item.due = predictGaps ? timing.deadline(arrival, shortWindow) : arrival;
        if (count == capacity)
            discardOldest();
        at(count) = std::move(item);
        ++count;
        return !std::exchange(wakePosted, true);
    }

    Result takeDue(int64_t now, bool exposed, Wake wake)
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (wake == Wake::Posted)
            wakePosted = false;
        Result result;
        if (!count)
            return result;

        if (!exposed) {
            timing = {};
            while (count > 1)
                discardOldest();
            at(0).due = at(0).arrival;
        }
        while (count > 1 && at(1).due <= now)
            discardOldest();
        if (at(0).due <= now) {
            result.item = pop();
            if (diagnostics)
                result.ticket = diagnostics->begin(result.item.stages, result.item.arrival, now, result.item.due);
        }
        if (count)
            result.nextDeadline = at(0).due;
        result.queued = count;
        return result;
    }

private:
    bool predictGaps;
    const bool shortWindow;
    const std::shared_ptr<FrameDiagnostics> diagnostics;
    std::mutex mutex;
    std::array<Item, capacity> items;
    size_t head = 0, count = 0;
    bool wakePosted = false;
    int width = 0, height = 0, format = -1;
    PeriodicGap timing;

    Item &at(size_t index) { return items[(head + index) % capacity]; }

    Item pop()
    {
        Item item = std::move(at(0));
        head = (head + 1) % capacity;
        --count;
        return item;
    }

    void recordDiscard(const Item &stale)
    {
        if (diagnostics)
            diagnostics->discarded(stale.stages, stale.arrival, stale.due);
    }

    void discardOldest()
    {
        Item stale = pop();
        recordDiscard(stale);
        Item &next = at(0);
        next.lost = static_cast<int32_t>(std::min<int64_t>(std::numeric_limits<int32_t>::max(),
                static_cast<int64_t>(next.lost) + stale.lost + 1));
        next.recovered |= stale.recovered;
    }
};
