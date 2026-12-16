// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include "presentationqueue.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <thread>

#define CHECK(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "line %d: %s\n", __LINE__, #condition); std::exit(1); \
} } while (0)

using Wake = PresentationQueue::Wake;
static std::atomic<int> alive{0};

static ChiakiFfmpegFrame makeFrame(int index, int width = 1920)
{
    AVFrame *frame = av_frame_alloc();
    CHECK(frame);
    frame->format = AV_PIX_FMT_NV12;
    frame->width = width;
    frame->height = 1080;
    frame->pts = index;
    frame->buf[0] = av_buffer_create(reinterpret_cast<uint8_t *>(av_malloc(1)), 1,
        [](void *, uint8_t *p) { av_free(p); --alive; }, nullptr, 0);
    CHECK(frame->buf[0]);
    ++alive;
    return { frame, index / 60.0, 1.0 / 60.0, index == 1 };
}

static void stalledGui()
{
    PresentationQueue queue;
    for (int i = 1; i <= 1000; ++i) {
        CHECK(queue.push(makeFrame(i), i == 2 ? 3 : 0, i * 16667) == (i == 1));
        CHECK(alive <= static_cast<int>(PresentationQueue::capacity));
    }
    auto ready = queue.takeDue(1000 * 16667, true, Wake::Posted);
    CHECK(ready.item.frame && ready.item.frame->pts == 1000 && ready.item.recovered);
    CHECK(ready.item.lost == 1002 && !ready.nextDeadline && !ready.queued);
    auto output = ready.item.release();
    CHECK(output.recovered && output.pts == 1000 / 60.0);
    av_frame_free(&output.frame);
    CHECK(alive == 0);

    CHECK(queue.push(makeFrame(1), 0, 100));
    CHECK(!queue.push(makeFrame(2, 1280), 0, 200));
    CHECK(alive == 1);
    auto resized = queue.takeDue(200, true, Wake::Timer);
    CHECK(resized.item.frame && resized.item.frame->width == 1280);
    CHECK(!resized.item.recovered && !resized.item.lost);
    CHECK(!queue.push(makeFrame(3, 1280), 0, 300));
    CHECK(queue.takeDue(300, true, Wake::Posted).item.frame->pts == 3);
    CHECK(queue.push(makeFrame(4), 0, 400)); // teardown with an outstanding wake
}

static void overlayHandoff()
{
    PresentationQueue queue;
    CHECK(queue.push(makeFrame(1), 0, 100));
    auto surface = makeFrame(2);
    surface.frame->format = AV_PIX_FMT_VIDEOTOOLBOX;
    surface.frame->hw_frames_ctx = av_buffer_allocz(sizeof(AVHWFramesContext));
    CHECK(surface.frame->hw_frames_ctx);
    auto *ctx = reinterpret_cast<AVHWFramesContext *>(surface.frame->hw_frames_ctx->data);
    ctx->sw_format = AV_PIX_FMT_NV12;
    CHECK(!queue.push(surface, 0, 200));
    CHECK(!queue.push(makeFrame(3), 0, 300));
    for (int i = 1; i <= 3; ++i) {
        auto ready = queue.takeDue(i * 100, true, i == 1 ? Wake::Posted : Wake::Timer);
        CHECK(ready.item.frame && ready.item.frame->pts == i && !ready.item.lost);
        CHECK(ready.item.frame->format == (i == 2 ? AV_PIX_FMT_VIDEOTOOLBOX : AV_PIX_FMT_NV12));
    }
}

static void timerDelivery()
{
    PresentationQueue queue;
    for (int i = 0; i <= 1800; ++i) {
        if (i % 600 > 0 && i % 600 < 6)
            continue;
        int64_t now = 1000000 + i * 16667;
        CHECK(queue.push(makeFrame(i), 0, now));
        auto result = queue.takeDue(now, true, Wake::Posted);
        if (result.item.frame) {
            CHECK(result.item.frame->pts == i);
            continue;
        }
        CHECK(result.queued == 1 && result.nextDeadline > now);
        CHECK(!queue.takeDue(result.nextDeadline - 1, true, Wake::Timer).item.frame);
        auto ready = queue.takeDue(result.nextDeadline, true, Wake::Timer);
        CHECK(ready.item.frame && ready.item.frame->pts == i && ready.item.lost == 0);
        CHECK(queue.push(makeFrame(i+1), 0, now + 16667));
        auto hidden = queue.takeDue(now + 16667, false, Wake::Posted);
        CHECK(hidden.item.frame && !hidden.nextDeadline);
        return;
    }
    CHECK(false);
}

// Feed both policies identical VideoToolbox frames. Three recurring
// interruptions train prediction. A missed prediction and a real burst
// exercise recovery without ever falling back to a different surface.
static void replay(bool predict)
{
    auto trace = std::make_shared<FrameDiagnostics>();
    PresentationQueue queue(predict, trace);
    int held = 0, delivered = 0, pushed = 0;
    int64_t maxHold = 0, next = 0;
    auto wake = [&](int64_t now, Wake reason) {
        auto result = queue.takeDue(now, true, reason);
        next = result.nextDeadline;
        if (!result.item.frame)
            return;
        ++delivered;
        const auto &item = result.item;
        CHECK(item.frame->format == AV_PIX_FMT_VIDEOTOOLBOX);
        CHECK(item.stages.packet == uint64_t(item.arrival - 100));
        CHECK(item.due == now && !item.lost && result.ticket);
        if (item.due > item.arrival) {
            CHECK(predict && item.frame->pts < 2200);
            ++held;
            maxHold = std::max(maxHold, item.due - item.arrival);
            CHECK(maxHold <= PeriodicGap::maxHold);
        }
        result.ticket.submitted(now + 10);
        result.ticket.completed(now + 20);
        result.ticket.presented(now + 30);
    };
    for (int i = 0; i <= 3000; ++i) {
        if (i < 1800 && i % 600 > 0 && i % 600 < 6)
            continue;
        const int jitter = (i % 3 - 1) * 200;
        const int64_t now = 1000000 + i * 16667 + jitter;
        while (next && next <= now)
            wake(next, Wake::Timer);
        auto surface = makeFrame(i);
        surface.frame->format = AV_PIX_FMT_VIDEOTOOLBOX;
        CHECK(queue.push(surface, 0, now, FrameDiagnostics::Timing{uint64_t(now - 100)}));
        ++pushed;
        wake(now, Wake::Posted);
        CHECK(predict || !next);
    }
    CHECK(!next && delivered == pushed);
    CHECK(trace->snapshot().summary.presented == size_t(pushed));
    CHECK(predict ? held > 0 : held == 0);

    // A stalled GUI receives a close pair and a burst. Only the newest
    // survives, with the other records accounted for even past capacity.
    for (int i = 0; i < 8; ++i)
        CHECK(queue.push(makeFrame(i), 0, 53000000 + i * 250) == (i == 0));
    auto burst = queue.takeDue(53002000, true, Wake::Posted);
    CHECK(burst.item.frame && burst.item.frame->pts == 7 && burst.item.lost == 7);
    CHECK(trace->snapshot().summary.discarded == 7);
    std::printf("predict=%d held=%d max_planned_hold_us=%lld discarded=7\n",
                int(predict), held, static_cast<long long>(maxHold));
}

static void concurrentDelivery()
{
    PresentationQueue queue;
    constexpr int total = 10000;
    std::atomic<bool> posted{false}, finished{false};
    std::thread producer([&] {
        for (int i = 1; i <= total; ++i) {
            if (queue.push(makeFrame(i), 0, i * 16667))
                CHECK(!posted.exchange(true));
        }
        finished = true;
    });
    int64_t delivered = 0;
    for (;;) {
        if (posted.exchange(false)) {
            auto next = queue.takeDue(total * 16667, true, Wake::Posted);
            CHECK(next.item.frame && !next.queued);
            CHECK(next.item.frame->pts == delivered + next.item.lost + 1);
            delivered = next.item.frame->pts;
        } else if (finished && !posted) {
            break;
        } else {
            std::this_thread::yield();
        }
    }
    producer.join();
    CHECK(delivered == total);
}

int main()
{
    {
        PresentationQueue queue;
        CHECK(queue.push(makeFrame(7), 0, 150));
        CHECK(!queue.setPredictionWhenIdle(false));
        auto result = queue.takeDue(150, true, Wake::Posted);
        CHECK(result.item.frame && result.item.frame->pts == 7 && result.item.due == 150);
        CHECK(queue.setPredictionWhenIdle(false));
        CHECK(queue.setPredictionWhenIdle(true));
    }
    stalledGui();
    CHECK(alive == 0);
    overlayHandoff();
    CHECK(alive == 0);
    timerDelivery();
    CHECK(alive == 0);
    replay(false);
    replay(true);
    CHECK(alive == 0);
    concurrentDelivery();
    CHECK(alive == 0);
}
