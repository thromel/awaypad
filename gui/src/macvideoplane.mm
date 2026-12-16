// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include "macvideoplane.h"
#include "metalvideo.h"

#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>

#include <atomic>
#include <utility>
#include <cstdio>
#include <cstdlib>

namespace {
bool verifyMetal()
{
    static const bool enabled = std::getenv("CHIAKI_VERIFY_METAL") != nullptr;
    return enabled;
}

}

// A view-linked refresh preference follows the window across displays.
// Keep submission independent of display callbacks to avoid waiting a tick.
API_AVAILABLE(macos(14.0))
@interface ChiakiRefreshMonitor : NSObject
- (void)tick:(CADisplayLink *)link;
@end

@implementation ChiakiRefreshMonitor {
    CFTimeInterval lastReport;
}
- (void)tick:(CADisplayLink *)link
{
    if (!verifyMetal() || link.timestamp - lastReport < 1.0)
        return;
    lastReport = link.timestamp;
    const double interval = link.targetTimestamp - link.timestamp;
    if (interval > 0)
        std::fprintf(stderr, "[metal] refresh %.2f\n", 1.0 / interval);
}
@end

namespace {
struct PlaneState
{
    explicit PlaneState(id<MTLDevice> device)
        : renderer(device), commands([device newCommandQueue]) {}

    MetalVideo renderer;
    id<MTLCommandQueue> commands;
    CAMetalLayer *layer = nil;
    CADisplayLink *refresh = nil;
    dispatch_queue_t worker = dispatch_queue_create("chiaki.metal.video",
            dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INTERACTIVE, 0));
    dispatch_semaphore_t available = dispatch_semaphore_create(2);
    std::atomic<uint64_t> generation{0};
    // Only accessed on the main thread.
    std::function<void()> failure;
    bool failed = false;

    void setHidden(bool hidden)
    {
        if (layer.hidden == hidden)
            return;
        [CATransaction begin];
        [CATransaction setDisableActions:YES];
        layer.hidden = hidden;
        if (@available(macOS 14.0, *))
            refresh.paused = hidden;
        if (verifyMetal())
            std::fprintf(stderr, "[metal] visible %d\n", !hidden);
        [CATransaction commit];
    }
};

// Do not retain the Qt window in a worker or a GPU completion handler.
void finish(std::shared_ptr<PlaneState> state, uint64_t generation, bool success)
{
    dispatch_semaphore_signal(state->available);
    dispatch_async(dispatch_get_main_queue(), ^{
        if (state->generation.load() != generation)
            return;
        if (success) {
            state->setHidden(false);
        } else {
            ++state->generation;
            state->failed = true;
            state->setHidden(true);
            if (state->failure)
                state->failure();
        }
    });
}
}

struct MacVideoPlane::Impl
{
    __weak NSView *view = nil;
    std::shared_ptr<PlaneState> state;
    int consecutiveSkips = 0;
};

MacVideoPlane::MacVideoPlane(void *nativeView, std::function<void()> onFailure)
    : impl(std::make_unique<Impl>())
{
    NSView *view = (__bridge NSView *)nativeView;
    id<MTLDevice> device = MTLCreateSystemDefaultDevice();
    if (!view.layer || !device)
        return;
    auto state = std::make_shared<PlaneState>(device);
    if (!state->renderer.valid() || !state->commands)
        return;
    impl->view = view;
    impl->state = state;
    state->failure = std::move(onFailure);
    // The underlying layer remains owned by Qt and its existing swapchain.
    CAMetalLayer *layer = [CAMetalLayer layer];
    layer.name = @"Chiaki Metal Video";
    layer.device = device;
    layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
    layer.framebufferOnly = YES;
    layer.opaque = YES;
    layer.hidden = YES;
    layer.presentsWithTransaction = NO;
    layer.maximumDrawableCount = 3;
    layer.allowsNextDrawableTimeout = YES;
    CGColorSpaceRef color = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    layer.colorspace = color;
    CGColorSpaceRelease(color);
    state->layer = layer;
    [view.layer addSublayer:layer];
    if (@available(macOS 14.0, *)) {
        if (!std::getenv("CHIAKI_DISABLE_HIGH_REFRESH")) {
            CADisplayLink *link = [view displayLinkWithTarget:[ChiakiRefreshMonitor new] selector:@selector(tick:)];
            link.paused = YES;
            link.preferredFrameRateRange = CAFrameRateRangeMake(60, 120, 120);
            [link addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
            state->refresh = link;
        }
    }
}

MacVideoPlane::~MacVideoPlane()
{
    if (auto state = impl->state) {
        hide();
        if (@available(macOS 14.0, *)) {
            [state->refresh invalidate];
            state->refresh = nil;
        }
        state->failure = {};
        [state->layer removeFromSuperlayer];
    }
}

bool MacVideoPlane::supports(const AVFrame *frame)
{
    return MetalVideo::supports(frame) && frame->buf[0];
}

bool MacVideoPlane::valid() const
{
    return impl->state && !impl->state->failed && impl->view;
}

bool MacVideoPlane::visible() const
{
    return valid() && !impl->state->layer.hidden;
}

void MacVideoPlane::hide()
{
    if (auto state = impl->state) {
        ++state->generation;
        state->setHidden(true);
        impl->consecutiveSkips = 0;
    }
}

bool MacVideoPlane::submit(const AVFrame *frame, int mode, float zoom, bool highQuality, bool vsync, bool *dropped)
{
    if (dropped)
        *dropped = false;
    if (!valid() || !supports(frame))
        return false;

    NSView *view = impl->view;
    const auto state = impl->state;
    CAMetalLayer *layer = state->layer;
    const CGRect bounds = view.bounds;
    const CGSize size = [view convertSizeToBacking:bounds.size];
    if (size.width < 1 || size.height < 1 || layer.superlayer != view.layer)
        return false;
    if (!CGRectEqualToRect(layer.frame, bounds) || !CGSizeEqualToSize(layer.drawableSize, size) ||
            layer.displaySyncEnabled != vsync) {
        hide();
        [CATransaction begin];
        [CATransaction setDisableActions:YES];
        layer.frame = bounds;
        layer.contentsScale = size.width / bounds.size.width;
        layer.drawableSize = size;
        layer.displaySyncEnabled = vsync;
        [CATransaction commit];
    }

    // Never wait for a drawable or an old frame on the GUI thread. Let the
    // caller fall back if an occluded or stalled layer stops making progress.
    if (dispatch_semaphore_wait(state->available, DISPATCH_TIME_NOW) != 0) {
        if (++impl->consecutiveSkips >= 4)
            return false;
        if (dropped)
            *dropped = true;
        return true;
    }
    impl->consecutiveSkips = 0;
    AVFrame *copy = av_frame_clone(frame);
    if (!copy) {
        dispatch_semaphore_signal(state->available);
        return false;
    }
    const uint64_t generation = state->generation.load();
    const CFTimeInterval submitted = verifyMetal() ? CACurrentMediaTime() : 0;
    dispatch_async(state->worker, ^{
        @autoreleasepool {
            AVFrame *source = copy;
            id<CAMetalDrawable> drawable = nil;
            if (state->generation.load() == generation)
                drawable = [state->layer nextDrawable];
            id<MTLCommandBuffer> command = drawable ? [state->commands commandBuffer] : nil;
            bool encoded = command && state->generation.load() == generation &&
                    state->renderer.encode(command, drawable.texture, source, mode, zoom, highQuality);
            av_frame_free(&source);
            if (!encoded) {
                finish(state, generation, false);
                return;
            }
            if (verifyMetal()) {
                [drawable addPresentedHandler:^(id<MTLDrawable> presented) {
                    std::fprintf(stderr, "[metal] presented %.6f\n[metal] latency %.6f %.6f\n",
                            presented.presentedTime, submitted, presented.presentedTime);
                }];
            }
            [command presentDrawable:drawable];
            [command addCompletedHandler:^(id<MTLCommandBuffer> completed) {
                finish(state, generation, completed.status == MTLCommandBufferStatusCompleted);
            }];
            [command commit];
        }
    });
    return true;
}
