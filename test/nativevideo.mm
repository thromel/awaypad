// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#import <Metal/Metal.h>
#import <AppKit/AppKit.h>
#import "Video.h"

// A synthetic intra frame repeated across real hardware decode and presentation.
// This test needs a logged-in Mac with a visible window and a Metal device.
int main(int argc, char **argv)
{
    @autoreleasepool {
        if (argc != 3) return 2;
        [NSApplication sharedApplication];
        [NSApp finishLaunching];
        NSWindow *window = [[NSWindow alloc] initWithContentRect:NSMakeRect(80,80,640,360)
            styleMask:NSWindowStyleMaskTitled backing:NSBackingStoreBuffered defer:NO];
        window.title = @"AwayPad · Local video test";
        window.contentView.wantsLayer = YES;
        CAMetalLayer *layer = [CAMetalLayer layer];
        layer.device = MTLCreateSystemDefaultDevice();
        layer.frame = window.contentView.bounds;
        [window.contentView.layer addSublayer:layer];
        [window orderFrontRegardless];
        for (int codec = 0; codec < 2; codec++) {
            NSData *frame = [NSData dataWithContentsOfFile:[NSString stringWithUTF8String:argv[codec+1]]];
            if (!frame.length) return 2;
            APVideo *video = [[APVideo alloc] initWithLayer:layer config:@{@"fps":@60,@"codec":@(codec),@"diagnostics":@YES}];
            for (int i=0; i<60; ++i) {
                if (![video submit:(uint8_t *)frame.bytes length:frame.length lost:0 repaired:false]) return 3;
                [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:1.0/60]];
            }
            [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.25]];
            [video finish];
            NSDictionary *s = video.stats;
            printf("%s: submitted %d, presented %d, decode errors %d\n",codec ? "HEVC" : "H.264",
                [s[@"frames"] intValue],[s[@"presented"] intValue],[s[@"errors"] intValue]);
            if (video.records.count < 50 || [s[@"errors"] intValue]) return 4;
        }
    }
    return 0;
}
