// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#import <QuartzCore/QuartzCore.h>
#import <Metal/Metal.h>
#import <AppKit/AppKit.h>
#import "Video.h"
#include <algorithm>
#include <vector>

static void pump(double seconds)
{
    NSDate *until = [NSDate dateWithTimeIntervalSinceNow:seconds];
    while (until.timeIntervalSinceNow > 0) {
        NSEvent *e = [NSApp nextEventMatchingMask:NSEventMaskAny untilDate:until inMode:NSDefaultRunLoopMode dequeue:YES];
        if (e) [NSApp sendEvent:e];
    }
}

// FFmpeg inserts a type 35 access unit delimiter before each HEVC frame.
// The untimed smoke tests use just one intra frame per codec.
static std::vector<size_t> boundaries(const uint8_t *bytes, size_t size)
{
    std::vector<size_t> result;
    for (size_t i = 2; i+1 < size; ++i) {
        if (bytes[i]==1 && !bytes[i-1] && !bytes[i-2] && ((bytes[i+1]>>1)&63)==35)
            result.push_back(i >= 3 && !bytes[i-3] ? i-3 : i-2);
    }
    if (!result.empty()) result.front() = 0;
    result.push_back(size);
    return result;
}

// This test needs a logged-in Mac with a visible window and a Metal device.
int main(int argc, char **argv)
{
    @autoreleasepool {
        const bool decodeOnly = argc == 4 && !strcmp(argv[3],"--decode-only");
        const bool burst = argc == 4 && !strcmp(argv[3],"--burst");
        const bool steady = argc == 4 && !strcmp(argv[3],"--steady");
        const bool timed = burst || steady;
        if (argc != 3 && !decodeOnly && !timed) return 2;
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
        [NSApp finishLaunching];
        NSWindow *window = [[NSWindow alloc] initWithContentRect:NSMakeRect(80,80,640,360)
            styleMask:NSWindowStyleMaskTitled backing:NSBackingStoreBuffered defer:NO];
        window.title = @"AwayPad · Local video test";
        window.contentView.wantsLayer = YES;
        CAMetalLayer *layer = [CAMetalLayer layer];
        layer.device = MTLCreateSystemDefaultDevice();
        if (timed) layer.displaySyncEnabled = NO;
        layer.frame = window.contentView.bounds;
        [window.contentView.layer addSublayer:layer];
        if (!decodeOnly) {
            window.level = NSFloatingWindowLevel;
            window.collectionBehavior = NSWindowCollectionBehaviorMoveToActiveSpace;
            [window orderFrontRegardless];
        }
        for (int codec = timed ? 1 : 0; codec < 2; codec++) {
            NSData *frame = [NSData dataWithContentsOfFile:[NSString stringWithUTF8String:argv[codec+1]]];
            if (!frame.length) return 2;
            APVideo *video = [[APVideo alloc] initWithLayer:layer config:@{@"fps":@60,@"codec":@(codec),@"diagnostics":@YES}];
            const int count = steady ? 1200 : burst ? 360 : 60;
            auto data = (uint8_t *)frame.bytes;
            auto starts = timed ? boundaries(data,frame.length) : std::vector<size_t>{0,frame.length};
            if (timed && starts.size() != size_t(count+1)) return 9;
            if (timed) printf("Encoded HEVC rate %.2f Mbps\n", frame.length*8e-6*60/count);
            int hidden = 0;
            const double start = CACurrentMediaTime();
            for (int i=0; i<count; ++i) {
                if (timed) {
                    // Six seconds of 60 Hz arrivals, paired bursts and three
                    // 83 ms stalls. Always deliver the original frames.
                    int tick = i;
                    if (burst && i%120 >= 60 && i%120 < 64) tick += 64-i%120;
                    double jitter = burst && i%4 == 2 ? 0.011 : 0;
                    double wait = start + tick/60.0 + (tick==i ? jitter : 0) - CACurrentMediaTime();
                    if (wait > 0) pump(wait);
                }
                if (i>5 && !(window.occlusionState & NSWindowOcclusionStateVisible)) ++hidden;
                int index = timed ? i : 0;
                size_t length = starts[index+1]-starts[index];
                if (![video submit:data+starts[index] length:length lost:0 repaired:false]) return 3;
                if (!timed) [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:1.0/60]];
            }
            [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.25]];
            [video finish];
            NSDictionary *s = video.stats;
            printf("%s: submitted %d, presented %d, decode errors %d\n",codec ? "HEVC" : "H.264",
                [s[@"frames"] intValue],[s[@"presented"] intValue],[s[@"errors"] intValue]);
            if ([s[@"height"] intValue] != 1080 || [s[@"frames"] intValue] != count || [s[@"errors"] intValue]) return 4;
            if (timed) printf("Hidden during %d submissions\n",hidden);
            if (!decodeOnly && video.records.count < 50) return 5;
            if (timed) {
                std::vector<double> delays;
                for (NSArray *record in video.records) {
                    if ([record[0] doubleValue] >= 500000) delays.push_back([record[1] doubleValue]/1000);
                }
                if (hidden || delays.empty()) return 6;
                std::sort(delays.begin(), delays.end());
                printf("%s test, median %.2f ms, p95 %.2f ms, skipped %d, gaps %d\n",
                    burst ? "Burst" : "Steady",delays[delays.size()/2], delays[delays.size()*95/100],
                    [s[@"skipCount"] intValue], [s[@"gaps"] intValue]);
                if ([s[@"presented"] intValue]+[s[@"skipCount"] intValue] != count) return 7;
                if (burst && [s[@"arrivalGaps"] intValue] < 3) return 8;
            }
        }
        if (decodeOnly) puts("Decode-only test. Display presentation was not checked.");
    }
    return 0;
}
