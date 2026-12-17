// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#import "Video.h"
#import <VideoToolbox/VideoToolbox.h>
#include "metalvideo.h"
#include "periodicgap.h"
#include <atomic>
#include <cstring>
#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif
#include <memory>
#include <mutex>
#include <algorithm>
#include <vector>

// libchiaki delivers Annex B access units, including a separate profile header.
// VideoToolbox needs length-prefixed NALs and an out-of-band format description.
namespace {
using Bytes = std::vector<uint8_t>;

// Queues can bunch frames together even when the network delivered them
// on time. Use the screen's fastest refresh as a collision threshold,
// capped below a normal source interval on fixed 60 Hz panels.
constexpr bool catchUp(int fps, int64_t refreshUs, int64_t arrivalDelta, int64_t commitDelta)
{
    return fps == 60 && std::min(arrivalDelta, commitDelta) < std::min<int64_t>(refreshUs, 12500);
}
static_assert(catchUp(60,8333,16667,3000));
static_assert(catchUp(60,16667,11000,16667));
static_assert(!catchUp(60,8333,11000,16667));
static_assert(!catchUp(60,16667,16666,16666));
static_assert(!catchUp(30,8333,1000,1000));

// The Metal callback only copies integers into a fixed-size ring. Create
// Foundation objects on demand, outside the lock, when the user opens a report.
struct FrameTimings {
    struct Row { int64_t arrival, decoded, submitted, presented, interval; };
    static constexpr size_t capacity = 4096;
    Row rows[capacity];
    std::mutex lock;
    size_t next = 0, used = 0;

    void append(Row row) {
        std::lock_guard<std::mutex> guard(lock);
        rows[next] = row;
        next = (next+1) % capacity;
        used = std::min(used+1,capacity);
    }
    std::vector<Row> snapshot() {
        std::vector<Row> copy;
        copy.reserve(capacity);
        {
            std::lock_guard<std::mutex> guard(lock);
            for (size_t i=0;i<used;++i) copy.push_back(rows[(next+capacity-used+i)%capacity]);
        }
        // Only order callbacks when exporting diagnostics, off the hot path.
        auto earlier = [](const Row &a, const Row &b) { return a.presented < b.presented; };
        if (!std::is_sorted(copy.begin(),copy.end(),earlier)) {
            std::stable_sort(copy.begin(),copy.end(),earlier);
            for (size_t i=1; i<copy.size(); ++i)
                copy[i].interval = copy[i].presented - copy[i-1].presented;
        }
        return copy;
    }
};
// Return the index of the 01 byte in the next 00 00 01 prefix.
// Test 16 candidate endings at a time on Apple Silicon. All three loads
// stay inside the sample, including prefixes that span vector boundaries.
size_t findPrefix(const uint8_t *p, size_t size, size_t i)
{
#if defined(__ARM_NEON)
    while (i < size && size - i >= 16) {
        const auto zeros = vorrq_u8(vld1q_u8(p+i-2), vld1q_u8(p+i-1));
        const auto ones = veorq_u8(vld1q_u8(p+i), vdupq_n_u8(1));
        if (vminvq_u8(vorrq_u8(zeros, ones)) == 0) break;
        i += 16;
    }
#endif
    while (i < size && (p[i] != 1 || p[i-1] || p[i-2])) ++i;
    return i;
}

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
        i = findPrefix(p, size, i);
        if (i == size) break;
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
    Bytes _params[3], _preparedHeader;
    std::mutex _startup;
    bool _started;
    bool _hevc, _predict, _quality;
    int _mode, _fps;
    PeriodicGap _gap;
    dispatch_queue_t _queue;
    std::atomic<int> _pending, _errors, _presented, _received, _lost, _repaired, _skipped, _gaps;
    std::atomic<bool> _finished;
    std::atomic<uint64_t> _bytes;
    std::atomic<int> _height;
    int64_t _lastArrival; // decoder input thread
    std::atomic<int64_t> _refreshUs;
    int64_t _lastSubmitted, _lastCommit; // serial presentation queue
    std::atomic<int64_t> _arrivalGaps, _maxGapUs;
    double _previous, _start;
    int _lastCount;
    uint64_t _lastBytes;
    double _rate, _bitrate;
    bool _rateReady;
    std::unique_ptr<FrameTimings> _history;
    std::atomic<int> _decoded, _submitted, _rejected;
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
    [self updateRefreshInterval:[c[@"refreshInterval"] doubleValue]];
    _predict = [c[@"prediction"] boolValue] && _fps == 60 && c[@"duid"];
    _mode = [c[@"scale"] intValue];
    _quality = [c[@"quality"] boolValue];
    _queue = dispatch_queue_create("AwayPad.presentation", dispatch_queue_attr_make_with_qos_class(
        DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INTERACTIVE, 0));
    _start = CACurrentMediaTime();
    if ([c[@"diagnostics"] boolValue]) _history = std::make_unique<FrameTimings>();
    return self;
}
- (void)updateRefreshInterval:(double)seconds
{
    _refreshUs = seconds >= 0.001 && seconds <= 0.1 ? int64_t(seconds * 1e6) : 8333;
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
// The connection event runs on the session thread. The first packet
// can win the race, in which case only the receive thread owns the decoder.
- (bool)prepareHeader:(const uint8_t *)bytes length:(size_t)size
{
    if (!bytes || !size) return false;
    std::lock_guard<std::mutex> guard(_startup);
    if (_started || _finished || _decoder) return false;
    Bytes payload;
    if (!unpack(bytes, size, _hevc, _params, payload) || !payload.empty() || ![self configure]) {
        for (auto &param : _params) param.clear();
        return false;
    }
    _preparedHeader.assign(bytes, bytes+size);
    return true;
}
- (void)display:(CVPixelBufferRef)pixel arrival:(int64_t)arrival due:(int64_t)due
{
    ++_decoded;
    int64_t decoded = int64_t(CACurrentMediaTime() * 1e6);
    if (_finished || _pending >= 5) { ++_skipped; return; }
    _height = int(CVPixelBufferGetHeight(pixel));
    ++_pending;
    CVPixelBufferRetain(pixel);
    dispatch_block_t present = ^{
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
                int64_t submitted = int64_t(CACurrentMediaTime() * 1e6);
                ++self->_submitted;
                [drawable addPresentedHandler:^(id<MTLDrawable> d) {
                    if (d.presentedTime <= 0) { ++self->_rejected; ++self->_skipped; return; }
                    int64_t now = int64_t(d.presentedTime * 1e6);
                    ++self->_presented;
                    // Presentation callbacks can be delivered out of order.
                    int64_t last = self->_lastDisplayUs.load();
                    while (now > last && !self->_lastDisplayUs.compare_exchange_weak(last, now)) {}
                    if (now > last) {
                        self->_latencyUs = now - arrival;
                        if (last && now - last > 50000) ++self->_gaps;
                    }
                    if (self->_history) self->_history->append({arrival,decoded,submitted,now,last && now > last ? now-last : 0});
                }];
                // During a burst, request the earliest available presentation
                // for the late frame. The requested host time has already
                // passed, so this never introduces a new future deadline.
                if (self->_lastCommit && catchUp(self->_fps, self->_refreshUs.load(),
                        arrival - self->_lastSubmitted, submitted - self->_lastCommit))
                    [command presentDrawable:drawable atTime:arrival * 1e-6];
                else
                    [command presentDrawable:drawable];
                self->_lastSubmitted = arrival;
                self->_lastCommit = submitted;
                [command commit];
            } else ++self->_skipped;
            CVPixelBufferRelease(pixel);
            --self->_pending;
        }
    };
    int64_t delay = due - int64_t(CACurrentMediaTime() * 1e6);
    if (delay > 0)
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, delay * 1000), _queue, present);
    else
        dispatch_async(_queue, present);
}
- (bool)submit:(uint8_t *)bytes length:(size_t)size lost:(int)lost repaired:(bool)repaired
{
    int64_t arrival = int64_t(CACurrentMediaTime() * 1e6);
    // Only the receive thread writes _started. Never reuse a speculative
    // session for an unmatched profile, including a different resolution.
    if (!_started) {
        std::lock_guard<std::mutex> guard(_startup);
        _started = true;
        if (!_preparedHeader.empty()) {
            bool matched = size == _preparedHeader.size() && !memcmp(bytes, _preparedHeader.data(), size);
            _preparedHeader.clear();
            if (matched) return true;
            [self resetDecoder];
            for (auto &param : _params) param.clear();
        }
    }
    Bytes frame;
    frame.reserve(size + 16);
    if (!unpack(bytes, size, _hevc, _params, frame)) return false;
    if (frame.empty()) { [self resetDecoder]; return true; }
    if (!_decoder && ![self configure]) { ++_errors; return false; }
    if (_lastArrival && arrival - _lastArrival > 50000) {
        ++_arrivalGaps;
        _maxGapUs = std::max(_maxGapUs.load(), arrival - _lastArrival);
    }
    _lastArrival = arrival;
    int64_t due = _predict ? _gap.deadline(arrival, true) : arrival;
    _bytes += size;
    _lost += std::max(0, lost);
    if (repaired) ++_repaired;
    CMBlockBufferRef block = nullptr;
    CMSampleBufferRef sample = nullptr;
    size_t length = frame.size();
    // Transfer the length-prefixed data to Core Media. VideoToolbox may
    // retain it after submit returns, including after an asynchronous decode.
    auto storage = std::make_unique<Bytes>(std::move(frame));
    CMBlockBufferCustomBlockSource source = {};
    source.version = kCMBlockBufferCustomBlockSourceVersion;
    source.refCon = storage.get();
    source.FreeBlock = [](void *owner, void *, size_t) { delete static_cast<Bytes *>(owner); };
    OSStatus err = CMBlockBufferCreateWithMemoryBlock(NULL, storage->data(), length,
        NULL, &source, 0, length, 0, &block);
    if (!err) storage.release();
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
    // Connection setup can take several seconds. Start the rate window
    // on the first displayed frame, not at session construction.
    if (!_previous && shown > 0) {
        _previous = now;
        _lastCount = shown;
        _lastBytes = _bytes;
    } else if (_previous && now - _previous > 0.8) {
        _rateReady = true;
        _rate = (shown - _lastCount) / (now - _previous);
        uint64_t total = _bytes;
        _bitrate = (total - _lastBytes) * 8e-6 / (now - _previous);
        _previous = now;
        _lastCount = shown;
        _lastBytes = total;
    }
    return @{@"height":@(_height.load()),@"hevc":@(_hevc),@"frames":@(_received.load()), @"presented":@(shown), @"errors":@(_errors.load()),
        @"rateReady":@(_rateReady), @"fps":@(_rate), @"mbps":@(_bitrate), @"gaps":@(_gaps.load()), @"display":@(_latencyUs / 1000.0),
        @"decoded":@(_decoded.load()), @"submitted":@(_submitted.load()), @"rejected":@(_rejected.load()),
        @"awaitingDisplay":@(std::max(0,_submitted.load()-shown-_rejected.load())),
        @"arrivalGaps":@(_arrivalGaps.load()), @"maxGapUs":@(_maxGapUs.load()),
        @"repaired":@(_repaired.load()), @"lost":@(_lost.load()), @"skipCount":@(_skipped.load())};
}
- (NSArray *)records
{
    if (!_history) return @[];
    auto rows = _history->snapshot();
    NSMutableArray *result = [NSMutableArray arrayWithCapacity:rows.size()];
    for (auto &r : rows)
        [result addObject:@[@(r.arrival - int64_t(_start*1e6)), @(r.presented-r.arrival), @(r.interval),
            @(r.decoded-r.arrival), @(r.submitted-r.decoded), @(r.presented-r.submitted)]];
    return result;
}
- (void)finish
{
    std::lock_guard<std::mutex> guard(_startup);
    _finished = true;
    [self resetDecoder];
}
@end

BOOL APVideoTest(void)
{
    auto timings = std::make_unique<FrameTimings>();
    for (int i=0;i<4100;++i) timings->append({i,i+1,i+2,i+3,1});
    auto rows = timings->snapshot();
    if (rows.size()!=4096 || rows.front().arrival!=4 || rows.back().arrival!=4099) return false;
    timings->append({4101,4102,4103,4104,2});
    timings->append({4100,4101,4102,4103,0});
    rows = timings->snapshot();
    if (rows.back().arrival!=4101 || rows.back().interval!=1 || rows[4094].interval!=1) return false;
    // Every alignment, including a 3-byte prefix ending at the final
    // byte. An escaped start code inside the payload must remain intact.
    for (size_t pad = 0; pad <= 64; ++pad) {
        Bytes input(pad, 0x80);
        input.insert(input.end(), {0,0,3,1,0,1,1,0,0,1});
        if (findPrefix(input.data(), input.size(), 2) != input.size()-1) return false;
        input.pop_back();
        if (findPrefix(input.data(), input.size(), 2) != input.size()) return false;
    }
    Bytes params[3], frame;
    uint8_t data[] = {0,0,0,1,0x67,2,0,0,1,0x68,3,0,0,0,1,0x65,4};
    return unpack(data,sizeof(data),false,params,frame) && params[0] == Bytes({0x67,2}) &&
        params[1] == Bytes({0x68,3}) && frame == Bytes({0,0,0,2,0x65,4});
}
