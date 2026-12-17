// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#import "Video.h"
#import <VideoToolbox/VideoToolbox.h>
#include "metalvideo.h"
#include "periodicgap.h"
#include <atomic>
#include <memory>
#include <vector>

// libchiaki delivers Annex B access units, including a separate profile header.
// VideoToolbox needs length-prefixed NALs and an out-of-band format description.
namespace {
using Bytes = std::vector<uint8_t>;
bool unpack(const uint8_t *p, size_t size, bool hevc, Bytes (&params)[3], Bytes &frame)
{
    size_t begin = 0;
    bool found = false;
    auto append = [&](size_t end) {
        if (!begin || end <= begin) return;
        int type = hevc ? (p[begin] >> 1) & 63 : p[begin] & 31;
        int slot = hevc ? type - 32 : type - 7;
        if (slot >= 0 && slot < (hevc ? 3 : 2)) {
            params[slot].assign(p + begin, p + end);
            return;
        }
        uint32_t len = htonl(uint32_t(end - begin));
        auto bytes = reinterpret_cast<uint8_t *>(&len);
        frame.insert(frame.end(), bytes, bytes + 4);
        frame.insert(frame.end(), p + begin, p + end);
    };
    for (size_t i = 2; i < size; ++i) {
        if (p[i] != 1 || p[i-1] || p[i-2]) continue;
        append(i >= 3 && !p[i-3] ? i-3 : i-2);
        begin = i+1;
        found = begin < size;
    }
    append(size);
    return found;
}
}

@implementation APVideo {
    CAMetalLayer *_layer;
    id<MTLCommandQueue> _commands;
    std::unique_ptr<MetalVideo> _metal;
    VTDecompressionSessionRef _decoder;
    CMVideoFormatDescriptionRef _format;
    Bytes _params[3];
    bool _hevc, _predict, _quality;
    int _mode, _fps;
    PeriodicGap _gap;
    dispatch_queue_t _queue;
    std::atomic<int> _pending, _errors, _presented, _received, _lost, _repaired, _skipped, _gaps;
    std::atomic<bool> _finished;
    std::atomic<uint64_t> _bytes;
    std::atomic<int> _height;
    int64_t _lastArrival; // decoder input thread
    int64_t _lastSubmitted; // serial presentation queue
    std::atomic<int64_t> _arrivalGaps, _maxGapUs;
    double _previous, _start;
    int _lastCount;
    uint64_t _lastBytes;
    double _rate, _bitrate;
    NSMutableArray *_history;
    std::atomic<int64_t> _lastDisplayUs, _latencyUs;
}
- (instancetype)initWithLayer:(CAMetalLayer *)layer config:(NSDictionary *)c
{
    if (!(self = [super init])) return nil;
    _layer = layer;
    _commands = [layer.device newCommandQueue];
    _metal = std::make_unique<MetalVideo>(layer.device);
    if (!_commands || !_metal->valid()) return nil;
    _hevc = [c[@"codec"] intValue] == 1;
    _fps = [c[@"fps"] intValue] == 30 ? 30 : 60;
    _predict = [c[@"prediction"] boolValue] && _fps == 60 && c[@"duid"];
    _mode = [c[@"scale"] intValue];
    _quality = [c[@"quality"] boolValue];
    _queue = dispatch_queue_create("AwayPad.presentation", dispatch_queue_attr_make_with_qos_class(
        DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INTERACTIVE, 0));
    _start = CACurrentMediaTime();
    if ([c[@"diagnostics"] boolValue]) _history = [NSMutableArray array];
    return self;
}
- (void)resetDecoder
{
    if (_decoder) {
        VTDecompressionSessionWaitForAsynchronousFrames(_decoder);
        VTDecompressionSessionInvalidate(_decoder);
        CFRelease(_decoder);
        _decoder = nullptr;
    }
    if (_format) { CFRelease(_format); _format = nullptr; }
}
- (bool)configure
{
    const uint8_t *p[3];
    size_t lengths[3];
    for (int i = 0; i < (_hevc ? 3 : 2); ++i) {
        p[i] = _params[i].data();
        lengths[i] = _params[i].size();
        if (!lengths[i]) return false;
    }
    OSStatus err = _hevc ?
        CMVideoFormatDescriptionCreateFromHEVCParameterSets(NULL, 3, p, lengths, 4, NULL, &_format) :
        CMVideoFormatDescriptionCreateFromH264ParameterSets(NULL, 2, p, lengths, 4, &_format);
    if (err) return false;
    NSDictionary *attributes = @{
        (id)kCVPixelBufferMetalCompatibilityKey: @YES,
        (id)kCVPixelBufferIOSurfacePropertiesKey: @{},
        (id)kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange)
    };
    NSDictionary *spec = @{ (id)kVTVideoDecoderSpecification_RequireHardwareAcceleratedVideoDecoder: @YES };
    err = VTDecompressionSessionCreate(NULL, _format, (__bridge CFDictionaryRef)spec,
        (__bridge CFDictionaryRef)attributes, NULL, &_decoder);
    if (err) { [self resetDecoder]; return false; }
    VTSessionSetProperty(_decoder, kVTDecompressionPropertyKey_RealTime, kCFBooleanTrue);
    return true;
}
- (void)display:(CVPixelBufferRef)pixel arrival:(int64_t)arrival due:(int64_t)due
{
    if (_finished || _pending >= 5) { ++_skipped; return; }
    _height = int(CVPixelBufferGetHeight(pixel));
    ++_pending;
    CVPixelBufferRetain(pixel);
    int64_t delay = std::max<int64_t>(0, due - int64_t(CACurrentMediaTime() * 1e6));
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, delay * 1000), _queue, ^{
        @autoreleasepool {
            // An old scheduled frame may be overtaken when a predicted
            // gap ends. Never present it over a newer frame.
            bool stale = arrival <= self->_lastSubmitted;
            id<CAMetalDrawable> drawable = self->_finished || stale ? nil : [self->_layer nextDrawable];
            id<MTLCommandBuffer> command = [self->_commands commandBuffer];
            CFTypeRef matrix = CVBufferCopyAttachment(pixel, kCVImageBufferYCbCrMatrixKey, nullptr);
            bool hd = matrix ? !CFEqual(matrix, kCVImageBufferYCbCrMatrix_ITU_R_601_4) : CVPixelBufferGetHeight(pixel) >= 720;
            if (matrix) CFRelease(matrix);
            if (drawable && !self->_finished && self->_metal->draw(command, drawable.texture, pixel,
                    false, hd, 1, 0.5f / CVPixelBufferGetWidth(pixel), 0, self->_mode, -1, self->_quality)) {
                [drawable addPresentedHandler:^(id<MTLDrawable> d) {
                    if (d.presentedTime <= 0) { ++self->_skipped; return; }
                    int64_t now = int64_t(d.presentedTime * 1e6);
                    int64_t last = self->_lastDisplayUs.exchange(now);
                    self->_latencyUs = now - arrival;
                    ++self->_presented;
                    if (last && now - last > 50000) ++self->_gaps;
                    if (self->_history) @synchronized (self->_history) {
                        if (self->_history.count >= 4096)
                            [self->_history removeObjectsInRange:NSMakeRange(0, 300)];
                        [self->_history addObject:@[@(arrival - int64_t(self->_start * 1e6)),
                            @(now - arrival), @(last ? now-last : 0)]];
                    }
                }];
                // During a burst, request the earliest available presentation
                // for the late frame. The requested host time has already
                // passed, so this never introduces a new future deadline.
                if (self->_fps == 60 && arrival - self->_lastSubmitted < 8333)
                    [command presentDrawable:drawable atTime:arrival * 1e-6];
                else
                    [command presentDrawable:drawable];
                self->_lastSubmitted = arrival;
                [command commit];
            } else ++self->_skipped;
            CVPixelBufferRelease(pixel);
            --self->_pending;
        }
    });
}
- (bool)submit:(uint8_t *)bytes length:(size_t)size lost:(int)lost repaired:(bool)repaired
{
    int64_t arrival = int64_t(CACurrentMediaTime() * 1e6);
    Bytes frame;
    if (!unpack(bytes, size, _hevc, _params, frame)) return false;
    if (frame.empty()) { [self resetDecoder]; return true; }
    if (!_decoder && ![self configure]) { ++_errors; return false; }
    if (_lastArrival && arrival - _lastArrival > 50000) {
        ++_arrivalGaps;
        _maxGapUs = std::max(_maxGapUs.load(), arrival - _lastArrival);
    }
    _lastArrival = arrival;
    int64_t due = _predict ? _gap.deadline(arrival) : arrival;
    _bytes += size;
    _lost += std::max(0, lost);
    if (repaired) ++_repaired;
    CMBlockBufferRef block = nullptr;
    CMSampleBufferRef sample = nullptr;
    size_t length = frame.size();
    OSStatus err = CMBlockBufferCreateWithMemoryBlock(NULL, NULL, length, NULL, NULL, 0, length, 0, &block);
    if (!err) err = CMBlockBufferReplaceDataBytes(frame.data(), block, 0, length);
    CMSampleTimingInfo timing = { CMTimeMake(1, _fps), CMTimeMake(_received++, _fps), kCMTimeInvalid };
    if (!err) err = CMSampleBufferCreateReady(NULL, block, _format, 1, 1, &timing, 1, &length, &sample);
    if (!err) err = VTDecompressionSessionDecodeFrameWithOutputHandler(_decoder, sample,
        kVTDecodeFrame_EnableAsynchronousDecompression, NULL,
        ^(OSStatus status, VTDecodeInfoFlags flags, CVImageBufferRef image, CMTime, CMTime) {
            if (!status && image) [self display:image arrival:arrival due:due];
            else ++self->_errors;
        });
    if (sample) CFRelease(sample);
    if (block) CFRelease(block);
    if (err) { ++_errors; [self resetDecoder]; }
    return err == noErr;
}
- (NSDictionary *)stats
{
    double now = CACurrentMediaTime() - _start;
    int shown = _presented;
    if (now - _previous > 0.8) {
        _rate = (shown - _lastCount) / (now - _previous);
        uint64_t total = _bytes;
        _bitrate = (total - _lastBytes) * 8e-6 / (now - _previous);
        _previous = now;
        _lastCount = shown;
        _lastBytes = total;
    }
    return @{@"height":@(_height.load()),@"hevc":@(_hevc),@"frames":@(_received.load()), @"presented":@(shown), @"errors":@(_errors.load()),
        @"fps":@(_rate), @"mbps":@(_bitrate), @"gaps":@(_gaps.load()), @"display":@(_latencyUs / 1000.0),
        @"arrivalGaps":@(_arrivalGaps.load()), @"maxGapUs":@(_maxGapUs.load()),
        @"repaired":@(_repaired.load()), @"lost":@(_lost.load()), @"skipCount":@(_skipped.load())};
}
- (NSArray *)records { @synchronized (_history) { return [_history copy] ?: @[]; } }
- (void)finish { _finished = true; [self resetDecoder]; }
@end

BOOL APVideoTest(void)
{
    Bytes params[3], frame;
    uint8_t data[] = {0,0,0,1,0x67,2,0,0,1,0x68,3,0,0,0,1,0x65,4};
    return unpack(data,sizeof(data),false,params,frame) && params[0] == Bytes({0x67,2}) &&
        params[1] == Bytes({0x68,3}) && frame == Bytes({0,0,0,2,0x65,4});
}
