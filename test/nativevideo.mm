// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#import <QuartzCore/QuartzCore.h>
#import <Metal/Metal.h>
#import <AppKit/AppKit.h>
#import "Video.h"
#include <algorithm>
#include <vector>
#include <atomic>
#include <thread>
#include <pthread.h>
#include <chrono>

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
        const bool periodic = argc == 4 && !strcmp(argv[3],"--periodic");
        const bool retina = getenv("AWAYPAD_TEST_RETINA") != nullptr;
        const bool timed = burst || steady || periodic;
        if (argc != 3 && !decodeOnly && !timed) return 2;
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
        [NSApp finishLaunching];
        NSWindow *window = [[NSWindow alloc] initWithContentRect:retina ? NSMakeRect(20,60,256,144) : NSMakeRect(80,80,640,360)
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
            // Allow the window to be mapped before starting the timed trace.
            if (timed) pump(0.3);
        }
        if (retina) {
            layer.drawableSize = CGSizeMake(3024,1964);
            puts("3024x1964 drawable, high-quality scaling");
        }
        for (int codec = timed ? 1 : 0; codec < 2; codec++) {
            NSData *frame = [NSData dataWithContentsOfFile:[NSString stringWithUTF8String:argv[codec+1]]];
            if (!frame.length) return 2;
            APVideo *video = [[APVideo alloc] initWithLayer:layer config:@{@"fps":@60,@"codec":@(codec),@"diagnostics":@YES,
                @"refreshInterval":@(window.screen.minimumRefreshInterval),@"quality":@(retina),@"prediction":@(periodic),@"duid":NSData.data}];
            if ([video.stats[@"rateReady"] boolValue]) return 12;
            const int count = periodic ? 3600 : steady ? 1200 : burst ? 360 : 60;
            auto data = (uint8_t *)frame.bytes;
            auto starts = timed ? boundaries(data,frame.length) : std::vector<size_t>{0,frame.length};
            if (timed && starts.size() != size_t(count+1)) return 9;
            if (timed) printf("Encoded HEVC rate %.2f Mbps\n", frame.length*8e-6*60/count);
            // Match libchiaki's separate stream-info and chosen-profile
            // callbacks. Never prime with decoded pictures from the fixture.
            if (decodeOnly || (timed && getenv("AWAYPAD_TEST_HEADER"))) {
                std::vector<uint8_t> header;
                for (size_t i = 2; i+1 < starts[1]; ++i) {
                    if (data[i] != 1 || data[i-1] || data[i-2]) continue;
                    unsigned type = codec ? (data[i+1]>>1)&63 : data[i+1]&31;
                    if (codec ? (type < 32 || type > 34) : (type < 7 || type > 8)) continue;
                    size_t end = i+3;
                    while (end < starts[1] && (data[end]!=1 || data[end-1] || data[end-2])) ++end;
                    end -= end < starts[1] ? (data[end-3] ? 2 : 3) : 0;
                    header.insert(header.end(), {0,0,0,1});
                    header.insert(header.end(), data+i+1, data+end);
                }
                double start = CACurrentMediaTime();
                if ([video prepareHeader:data length:starts[1]]) return 17;
                if (![video prepareHeader:header.data() length:header.size()]) return 14;
                printf("Decoder setup before video %.2f ms\n",(CACurrentMediaTime()-start)*1000);
                // For decode-only, submit the full access unit as the first
                // packet to exercise the mismatched-header fallback.
                if (!decodeOnly && ![video submit:header.data() length:header.size() lost:0 repaired:false]) return 15;
                if ([video prepareHeader:header.data() length:header.size()]) return 16;
            }
            int hidden = 0;
            std::vector<double> delivered;
            delivered.reserve(count);
            if (timed) {
                // Console arrivals are independent of AppKit. A main-loop
                // timer can coalesce two arrivals and manufacture jitter.
                std::atomic<int> submitted{0};
                std::thread receive([&] {
                    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
                    auto start = std::chrono::steady_clock::now();
                    double previous = 0;
                    for (int i=0; i<count; ++i) {
                        int tick = i;
                        if (periodic && i%600 >= 120 && i%600 < 125) tick += 125-i%600;
                        if (burst && i%120 >= 60 && i%120 < 64) tick += 64-i%120;
                        int jitter = burst && i%4 == 2 && tick == i ? 11000 : 0;
                        auto offset = std::chrono::microseconds(tick*1000000LL/60+jitter);
                        std::this_thread::sleep_until(start+offset);
                        double now = CACurrentMediaTime();
                        if (i) delivered.push_back((now-previous)*1000.);
                        previous = now;
                        @autoreleasepool {
                            if (![video submit:data+starts[i] length:starts[i+1]-starts[i] lost:0 repaired:false]) {
                                submitted = -1;
                                return;
                            }
                        }
                        submitted = i+1;
                    }
                });
                int sampleAt = 15;
                bool missingRate = false;
                for (;;) {
                    int n = submitted.load();
                    if (n < 0 || n >= count) break;
                    if (n >= sampleAt) {
                        if (!(window.occlusionState & NSWindowOcclusionStateVisible)) ++hidden;
                        NSDictionary *sample = video.stats;
                        if (n >= 120 && !hidden && ![sample[@"rateReady"] boolValue]) missingRate = true;
                        sampleAt = n+15;
                    }
                    pump(0.01);
                }
                receive.join();
                if (submitted != count) return 3;
                if (missingRate) return 13;
            } else {
                for (int i=0; i<count; ++i) {
                    if (![video submit:data length:frame.length lost:0 repaired:false]) return 3;
                    [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:1.0/60]];
                }
            }
            [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.25]];
            // Drain outstanding callbacks before attributing a shortfall.
            for (int attempt=0; timed && attempt<15; ++attempt) {
                NSDictionary *snapshot = video.stats;
                if ([snapshot[@"presented"] intValue]+[snapshot[@"skipCount"] intValue] >= count) break;
                pump(0.05);
            }
            [video finish];
            NSDictionary *s = video.stats;
            printf("%s: submitted %d, presented %d, decode errors %d\n",codec ? "HEVC" : "H.264",
                [s[@"frames"] intValue],[s[@"presented"] intValue],[s[@"errors"] intValue]);
            if ([s[@"height"] intValue] != 1080 || [s[@"frames"] intValue] != count || [s[@"errors"] intValue]) return 4;
            if (decodeOnly && [s[@"decoded"] intValue] != count) return 18;
            if (timed) printf("Hidden during %d visibility checks\n",hidden);
            if (!decodeOnly && video.records.count < 50) return 5;
            if (timed) {
                printf("Decoded %d, submitted to Metal %d, rejected %d, awaiting display %d\n",
                    [s[@"decoded"] intValue],[s[@"submitted"] intValue],[s[@"rejected"] intValue],[s[@"awaitingDisplay"] intValue]);
                std::vector<double> delays, intervals, decode, queue, display;
                for (NSArray *record in video.records) {
                    if ([record[0] doubleValue] < 500000) continue;
                    delays.push_back([record[1] doubleValue]/1000);
                    intervals.push_back([record[2] doubleValue]/1000);
                    if (record.count != 6 || [record[1] longLongValue] != [record[3] longLongValue]+
                        [record[4] longLongValue]+[record[5] longLongValue]) return 11;
                    decode.push_back([record[3] doubleValue]/1000);
                    queue.push_back([record[4] doubleValue]/1000);
                    display.push_back([record[5] doubleValue]/1000);
                }
                if (hidden || delays.empty()) return 6;
                std::sort(delays.begin(), delays.end());
                std::sort(intervals.begin(), intervals.end());
                auto p95 = [](std::vector<double> &a) { std::sort(a.begin(),a.end()); return a[a.size()*95/100]; };
                printf("Input delta p95 %.3f ms\n",p95(delivered));
                printf("Stage p95 in ms: decode %.2f, preparation %.2f, display %.2f\n",p95(decode),p95(queue),p95(display));
                printf("Frame interval p95 %.2f ms, p99 %.2f ms, maximum %.2f ms\n",
                    intervals[intervals.size()*95/100],intervals[intervals.size()*99/100],intervals.back());
                printf("%s test, median %.2f ms, p95 %.2f ms, skipped %d, gaps %d\n",
                    periodic ? "Periodic" : burst ? "Burst" : "Steady",delays[delays.size()/2], delays[delays.size()*95/100],
                    [s[@"skipCount"] intValue], [s[@"gaps"] intValue]);
                if ([s[@"presented"] intValue]+[s[@"skipCount"] intValue] != count) return 7;
                if (periodic && [s[@"arrivalGaps"] intValue] < 6) return 10;
                if (burst && [s[@"arrivalGaps"] intValue] < 3) return 8;
            }
        }
        if (decodeOnly) puts("Decode-only test. Display presentation was not checked.");
    }
    return 0;
}
