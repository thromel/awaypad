// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

// The window has a real Cocoa backing layer but never appears on screen.
#include "macvideoplane.h"

#import <AppKit/AppKit.h>
#import <CoreVideo/CoreVideo.h>
#import <QuartzCore/QuartzCore.h>

#include <QElapsedTimer>
#include <QGuiApplication>
#include <QThread>
#include <QWindow>

extern "C" {
#include <libavutil/frame.h>
}

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

#define CHECK(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "line %d: %s\n", __LINE__, #condition); std::exit(1); \
} } while (0)

static std::atomic<int> framesAlive{0}, failures{0};

static void pumpEvents()
{
    @autoreleasepool {
        QCoreApplication::processEvents();
        [CATransaction flush];
        QThread::msleep(2);
    }
}

template <class Predicate>
static bool waitUntil(Predicate predicate)
{
    QElapsedTimer timer;
    timer.start();
    while (!predicate() && timer.elapsed() < 3000)
        pumpEvents();
    return predicate();
}

static CAMetalLayer *videoLayer(NSView *view)
{
    for (CALayer *layer in view.layer.sublayers) {
        if ([layer.name isEqualToString:@"Chiaki Metal Video"]) {
            CHECK([layer isKindOfClass:CAMetalLayer.class]);
            return (CAMetalLayer *)layer;
        }
    }
    return nil;
}

static bool submitFrame(MacVideoPlane &plane, int mode, bool highQuality, bool hdr = false, bool vsync = true,
                        FrameDiagnostics *diagnostics = nullptr)
{
    @autoreleasepool {
        NSDictionary *attributes = @{
            (id)kCVPixelBufferMetalCompatibilityKey: @YES,
            (id)kCVPixelBufferIOSurfacePropertiesKey: @{}
        };
        CVPixelBufferRef pixels = nullptr;
        CHECK(CVPixelBufferCreate(kCFAllocatorDefault, 1920, 1080,
                kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange,
                (__bridge CFDictionaryRef)attributes, &pixels) == kCVReturnSuccess);
        CHECK(CVPixelBufferLockBaseAddress(pixels, 0) == kCVReturnSuccess);
        for (size_t i = 0; i < 2; ++i) {
            std::memset(CVPixelBufferGetBaseAddressOfPlane(pixels, i), i ? 128 : 96,
                        CVPixelBufferGetBytesPerRowOfPlane(pixels, i) *
                        CVPixelBufferGetHeightOfPlane(pixels, i));
        }
        CHECK(CVPixelBufferUnlockBaseAddress(pixels, 0) == kCVReturnSuccess);
        AVFrame *frame = av_frame_alloc();
        CHECK(frame);
        frame->width = 1920;
        frame->height = 1080;
        frame->format = AV_PIX_FMT_VIDEOTOOLBOX;
        frame->color_range = AVCOL_RANGE_MPEG;
        frame->colorspace = hdr ? AVCOL_SPC_BT2020_NCL : AVCOL_SPC_BT709;
        frame->color_primaries = hdr ? AVCOL_PRI_BT2020 : AVCOL_PRI_BT709;
        frame->color_trc = hdr ? AVCOL_TRC_SMPTE2084 : AVCOL_TRC_BT709;
        frame->data[3] = reinterpret_cast<uint8_t *>(pixels);
        frame->buf[0] = av_buffer_create(frame->data[3], 1, [](void *, uint8_t *data) {
            CVPixelBufferRelease(reinterpret_cast<CVPixelBufferRef>(data));
            --framesAlive;
        }, nullptr, AV_BUFFER_FLAG_READONLY);
        CHECK(frame->buf[0]);
        ++framesAlive;
        bool dropped = false;
        FrameDiagnostics::Ticket ticket;
        if (diagnostics) {
            timespec now{};
            CHECK(!clock_gettime(CLOCK_MONOTONIC, &now));
            const uint64_t us = now.tv_sec * 1000000 + now.tv_nsec / 1000;
            ticket = diagnostics->begin({}, us, us);
        }
        const bool accepted = plane.submit(frame, mode, -1.0f, highQuality, vsync, &dropped, ticket);
        CHECK(!dropped);
        av_frame_free(&frame); // Release the producer's reference before GPU completion.
        return accepted;
    }
}

static bool shownAtBackingSize(NSView *view)
{
    CAMetalLayer *layer = videoLayer(view);
    const CGSize backing = [view convertSizeToBacking:view.bounds.size];
    return layer && !layer.hidden && CGRectEqualToRect(layer.frame, view.bounds) &&
           CGSizeEqualToSize(layer.drawableSize, backing) &&
           layer.contentsScale == backing.width / view.bounds.size.width;
}

int main(int argc, char **argv)
{
    @autoreleasepool {
        qputenv("QT_MAC_DISABLE_FOREGROUND_APPLICATION_TRANSFORM", "1");
        qputenv("QT_MTL_NO_TRANSACTION", "1");
        QGuiApplication app(argc, argv);
        [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
        QWindow window;
        window.setSurfaceType(QWindow::VulkanSurface);
        window.resize(640, 360);
        void *handle = reinterpret_cast<void *>(window.winId());
        NSView *view = (__bridge NSView *)handle;
        CHECK(view && view.layer && !view.window.visible && !window.isVisible());
        CHECK(!videoLayer(view));
        @autoreleasepool {
            MacVideoPlane plane(handle, [] { ++failures; });
            CHECK(plane.valid());
            CHECK(!videoLayer(view) || videoLayer(view).hidden);
            AVFrame *invalid = av_frame_alloc();
            CHECK(invalid && !plane.submit(invalid, 0, -1, false, true));
            av_frame_free(&invalid);
            CHECK(!submitFrame(plane, 0, false, true));

            // Test both early cancellation and a completion queued to the
            // main thread before hide(). Neither may make stale video visible.
            for (unsigned delay : {0U, 30U}) {
                CHECK(submitFrame(plane, 0, false));
                if (delay)
                    QThread::msleep(delay);
                plane.hide();
                for (int i = 0; i < 40; ++i) {
                    pumpEvents();
                    CHECK(!videoLayer(view) || videoLayer(view).hidden);
                }
            }
            FrameDiagnostics diagnostics;
            CHECK(submitFrame(plane, 0, true, false, true, &diagnostics));
            CHECK(waitUntil([&] { return shownAtBackingSize(view); }));
            // GPU work is observable even when the window is hidden. There is
            // no guarantee of a presentation callback until it becomes visible.
            auto summary = diagnostics.snapshot().summary;
            CHECK(summary.frames == 1 && summary.submitted == 1 && summary.gpuSamples == 1);
            CHECK(summary.gpuP95Ms >= 0 && summary.gpuP95Ms < 3000);
            diagnostics.segment();

            window.resize(511, 337);
            CHECK(waitUntil([&] { return CGSizeEqualToSize(view.bounds.size, CGSizeMake(511, 337)); }));
            CHECK(submitFrame(plane, 1, false, false, false));
            CHECK(waitUntil([&] { return shownAtBackingSize(view); }));
            CHECK(!videoLayer(view).displaySyncEnabled);
            plane.hide();
            CHECK(!videoLayer(view) || videoLayer(view).hidden);
            CHECK(submitFrame(plane, 2, true));
            CHECK(waitUntil([&] { return shownAtBackingSize(view); }));
            CHECK(videoLayer(view).displaySyncEnabled);
            CHECK(submitFrame(plane, 0, false)); // Destroy with pending GPU work.
        }
        // A replacement plane must not be affected by late work from its predecessor.
        @autoreleasepool {
            MacVideoPlane replacement(handle, [] { ++failures; });
            CHECK(replacement.valid() && submitFrame(replacement, 0, true));
            CHECK(waitUntil([&] { return shownAtBackingSize(view); }));
            [videoLayer(view) removeFromSuperlayer];
            CHECK(!submitFrame(replacement, 0, true));
        }
        CHECK(waitUntil([&] { return !videoLayer(view) && framesAlive == 0; }));
        CHECK(!view.window.visible && !window.isVisible() && !failures);
        std::printf("Metal layer passed at %.1fx backing scale. Window stayed hidden.\n",
                    view.window.backingScaleFactor);
    }
}
