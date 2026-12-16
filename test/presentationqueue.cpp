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
    stalledGui();
    CHECK(alive == 0);
    overlayHandoff();
    CHECK(alive == 0);
    timerDelivery();
    CHECK(alive == 0);
    concurrentDelivery();
    CHECK(alive == 0);
}
