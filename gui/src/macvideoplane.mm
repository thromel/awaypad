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

// Keep the existing window as the responder for mouse, keyboard, controller
// shortcuts and fullscreen. Only this borderless window presents gameplay.
@interface ChiakiVideoWindow : NSWindow
@end

@implementation ChiakiVideoWindow
- (BOOL)canBecomeKeyWindow { return NO; }
- (BOOL)canBecomeMainWindow { return NO; }
@end

namespace {
NSRect playbackRect(NSView *host)
{
    return [host.window convertRectToScreen:[host convertRect:host.bounds toView:nil]];
}

struct PlaneState
{
    explicit PlaneState(id<MTLDevice> device)
        : renderer(device), commands([device newCommandQueue]) {}

    MetalVideo renderer;
    id<MTLCommandQueue> commands;
    CAMetalLayer *layer = nil;
    // Main thread only. Worker blocks must not own or message either window.
    __weak NSView *host = nil;
    __weak ChiakiVideoWindow *window = nil;
    CADisplayLink *refresh = nil;
    dispatch_queue_t worker = dispatch_queue_create("chiaki.metal.video",
            dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INTERACTIVE, 0));
    dispatch_semaphore_t available = dispatch_semaphore_create(2);
    std::atomic<uint64_t> generation{0};
    std::atomic<bool> shown{false};
    // Only accessed on the main thread.
    std::function<void()> failure;
    bool failed = false;

    void setHidden(bool hidden)
    {
        ChiakiVideoWindow *child = window;
        NSView *view = host;
        NSWindow *parent = view.window;
        // AppKit owns the root layer's hidden flag and may change it when a
        // view is attached. Track the ordered window independently.
        if (!child || shown.load(std::memory_order_acquire) == !hidden)
            return;
        if (!hidden) {
            if (!parent.visible || parent.miniaturized)
                return;
            [child setFrame:playbackRect(view) display:NO];
            child.alphaValue = parent.alphaValue;
            [parent addChildWindow:child ordered:NSWindowAbove];
        } else {
            [child.parentWindow removeChildWindow:child];
            [child orderOut:nil];
        }
        shown.store(!hidden, std::memory_order_release);
        if (@available(macOS 14.0, *))
            refresh.paused = hidden;
        if (verifyMetal())
            std::fprintf(stderr, "[metal] visible %d\n", !hidden);
    }
};

// Do not retain the Qt window in a worker or a GPU completion handler.
void finish(std::shared_ptr<PlaneState> state, uint64_t generation, bool success)
{
    dispatch_semaphore_signal(state->available);
    // Only the first successful frame needs the main thread to show the layer.
    // Failures and queued transitions still check their generation on the GUI thread.
    if (success && state->shown.load(std::memory_order_acquire))
        return;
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
    ChiakiVideoWindow *window = nil;
    std::shared_ptr<PlaneState> state;
    int consecutiveSkips = 0;
};

MacVideoPlane::MacVideoPlane(void *nativeView, std::function<void()> onFailure)
    : impl(std::make_unique<Impl>())
{
    NSView *view = (__bridge NSView *)nativeView;
    id<MTLDevice> device = MTLCreateSystemDefaultDevice();
    if (!view.window || !device)
        return;
    auto state = std::make_shared<PlaneState>(device);
    if (!state->renderer.valid() || !state->commands)
        return;
    impl->view = view;
    impl->state = state;
    state->failure = std::move(onFailure);
    ChiakiVideoWindow *child = [[ChiakiVideoWindow alloc]
        initWithContentRect:playbackRect(view) styleMask:NSWindowStyleMaskBorderless
        backing:NSBackingStoreBuffered defer:NO screen:view.window.screen];
    if (!child)
        return;
    child.releasedWhenClosed = NO;
    child.animationBehavior = NSWindowAnimationBehaviorNone;
    child.collectionBehavior = NSWindowCollectionBehaviorFullScreenAuxiliary |
        NSWindowCollectionBehaviorIgnoresCycle | NSWindowCollectionBehaviorTransient;
    child.hasShadow = NO;
    child.ignoresMouseEvents = YES;
    child.excludedFromWindowsMenu = YES;
    // Do not mark the Qt responder window as occluded by its own video.
    child.opaque = NO;
    child.backgroundColor = NSColor.clearColor;
    impl->window = child;
    state->window = child;
    state->host = view;
    CAMetalLayer *layer = [CAMetalLayer layer];
    layer.name = @"Chiaki Metal Video";
    layer.device = device;
    layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
    layer.framebufferOnly = YES;
    layer.opaque = YES;
    layer.presentsWithTransaction = NO;
    layer.maximumDrawableCount = 3;
    layer.allowsNextDrawableTimeout = YES;
    CGColorSpaceRef color = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    layer.colorspace = color;
    CGColorSpaceRelease(color);
    state->layer = layer;
    NSView *content = [[NSView alloc] initWithFrame:view.bounds];
    content.layer = layer;
    content.wantsLayer = YES;
    child.contentView = content;
    if (@available(macOS 14.0, *)) {
        if (!std::getenv("CHIAKI_DISABLE_HIGH_REFRESH")) {
            CADisplayLink *link = [content displayLinkWithTarget:[ChiakiRefreshMonitor new] selector:@selector(tick:)];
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
        state->window = nil;
        state->host = nil;
        [impl->window close];
    }
}

bool MacVideoPlane::supports(const AVFrame *frame)
{
    return MetalVideo::supports(frame) && frame->buf[0];
}

bool MacVideoPlane::valid() const
{
    return impl->state && !impl->state->failed && impl->view.window && impl->window;
}

bool MacVideoPlane::visible() const
{
    return valid() && impl->window.visible && impl->state->shown.load(std::memory_order_acquire);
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
    if (!valid() || !frame || !frame->buf[0])
        return false;
    const MetalVideo::Source source(frame);
    if (!source.valid())
        return false;

    NSView *view = impl->view;
    const auto state = impl->state;
    CAMetalLayer *layer = state->layer;
    const CGRect bounds = view.bounds;
    const CGSize size = [view convertSizeToBacking:bounds.size];
    if (!view.window.visible || view.window.miniaturized || size.width < 1 || size.height < 1 ||
            impl->window.contentView.layer != layer)
        return false;
    if (!CGSizeEqualToSize(layer.drawableSize, size) ||
            !CGSizeEqualToSize(impl->window.contentView.bounds.size, bounds.size) ||
            layer.contentsScale != size.width / bounds.size.width || layer.displaySyncEnabled != vsync) {
        hide();
        [impl->window setFrame:playbackRect(view) display:NO];
        [CATransaction begin];
        [CATransaction setDisableActions:YES];
        layer.frame = impl->window.contentView.bounds;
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
    const uint64_t generation = state->generation.load();
    const CFTimeInterval submitted = verifyMetal() ? CACurrentMediaTime() : 0;
    dispatch_async(state->worker, ^{
        @autoreleasepool {
            id<CAMetalDrawable> drawable = nil;
            if (state->generation.load() == generation)
                drawable = [state->layer nextDrawable];
            id<MTLCommandBuffer> command = drawable ? [state->commands commandBuffer] : nil;
            bool encoded = command && state->generation.load() == generation &&
                    state->renderer.encode(command, drawable.texture, source, mode, zoom, highQuality,
                            ^(id<MTLCommandBuffer> completed) {
                                finish(state, generation, completed.status == MTLCommandBufferStatusCompleted);
                            });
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
            [command commit];
        }
    });
    return true;
}
