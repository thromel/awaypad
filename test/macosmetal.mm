// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

// Exercise real VideoToolbox surfaces and Metal commands without a window.
// Run via script/test_macos_metal.sh.
#import <CoreVideo/CoreVideo.h>
#import <Metal/Metal.h>
#include "metalvideo.h"
#include <chiaki/ffmpegdecoder.h>
extern "C" {
#include <libavformat/avformat.h>
}

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

#define CHECK(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "line %d: %s\n", __LINE__, #condition); std::exit(1); \
} } while (0)

constexpr int width = 1920, height = 1080;
using BGRA = std::array<uint8_t, 4>;

static id<MTLTexture> target(id<MTLDevice> device, int w, int h)
{
    auto desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                    width:w height:h mipmapped:NO];
    desc.storageMode = MTLStorageModeShared;
    desc.usage = MTLTextureUsageRenderTarget;
    id<MTLTexture> tex = [device newTextureWithDescriptor:desc];
    CHECK(tex);
    return tex;
}

// Evaluate Metal's normalized, linear, clamp-to-edge sampler independently
// on the two planes of the decoded IOSurface. Coordinates are texel centers.
static double sample(CVPixelBufferRef image, double u, double v, int plane, int channel)
{
    int w = CVPixelBufferGetWidthOfPlane(image, plane);
    int h = CVPixelBufferGetHeightOfPlane(image, plane);
    double x = std::clamp(u * w - 0.5, 0., w - 1.);
    double y = std::clamp(v * h - 0.5, 0., h - 1.);
    auto bytes = static_cast<const uint8_t *>(CVPixelBufferGetBaseAddressOfPlane(image, plane));
    const size_t stride = CVPixelBufferGetBytesPerRowOfPlane(image, plane);
    auto row = [&](int line) {
        const auto *p = bytes + line * stride + channel;
        const int a = p[int(x) * (plane + 1)];
        const int b = p[std::min(int(x) + 1, w - 1) * (plane + 1)];
        return a + (b - a) * (x - int(x));
    };
    return row(int(y)) * (1. - (y - int(y))) + row(std::min(int(y) + 1, h - 1)) * (y - int(y));
}

// Reference Catmull-Rom directly with all sixteen luma taps. The Metal
// implementation combines neighboring taps using hardware filtering.
static double cubic(CVPixelBufferRef image, double u, double v)
{
    const auto *base = static_cast<const uint8_t *>(CVPixelBufferGetBaseAddressOfPlane(image, 0));
    const size_t stride = CVPixelBufferGetBytesPerRowOfPlane(image, 0);
    const double x = u * width - 0.5, y = v * height - 0.5;
    auto weight = [](double d) {
        d = std::abs(d);
        return d < 1 ? 1 - 2.5*d*d + 1.5*d*d*d : 2 - 4*d + 2.5*d*d - 0.5*d*d*d;
    };
    double sum = 0;
    for (int j = int(std::floor(y)) - 1; j <= int(std::floor(y)) + 2; ++j)
        for (int i = int(std::floor(x)) - 1; i <= int(std::floor(x)) + 2; ++i)
            sum += base[std::clamp(j, 0, height-1) * stride + std::clamp(i, 0, width-1)] *
                   weight(x-i) * weight(y-j);
    return std::clamp(sum, 0., 255.);
}

static BGRA reference(CVPixelBufferRef image, bool full, double u, double v, bool upscale, bool bt601)
{
    if (u < 0 || u >= 1 || v < 0 || v >= 1)
        return {0, 0, 0, 255};
    const double luma = upscale ? cubic(image, u, v) : sample(image, u, v, 0, 0);
    const double y = (luma - (full ? 0 : 16)) / (full ? 255 : 219);
    if (upscale)
        u += 0.5 / width; // Left-sited chroma on the upscale fixture.
    const double cb = (sample(image, u, v, 1, 0) - 128) / (full ? 255 : 224);
    const double cr = (sample(image, u, v, 1, 1) - 128) / (full ? 255 : 224);
    auto code = [](double value) { return uint8_t(std::lround(255 * std::clamp(value, 0., 1.))); };
    if (bt601)
        return {code(y + 1.772 * cb), code(y - 0.344136 * cb - 0.714136 * cr),
                code(y + 1.402 * cr), 255};
    return {code(y + 1.8556 * cb), code(y - 0.187324 * cb - 0.468124 * cr),
            code(y + 1.5748 * cr), 255};
}

static size_t pixelsChecked;
static int worstError;

static void compare(id<MTLTexture> texture, CVPixelBufferRef image, bool full, int phase,
                    double drawnWidth, double drawnHeight, bool upscale = false, bool bt601 = false)
{
    CHECK(CVPixelBufferLockBaseAddress(image, kCVPixelBufferLock_ReadOnly) == kCVReturnSuccess);
    const int w = texture.width, h = texture.height;
    std::vector<BGRA> row(w);
    // Vary the grid each frame and include the edges.
    for (int i = 0; i < 12; ++i) {
        const int y = i == 0 ? 0 : i == 1 ? h - 1 : (phase * 17 + i * 103) % h;
        [texture getBytes:row.data() bytesPerRow:w * sizeof(BGRA)
               fromRegion:MTLRegionMake2D(0, y, w, 1) mipmapLevel:0];
        for (int j = 0; j < 64; ++j) {
            const int x = j == 0 ? 0 : j == 1 ? w - 1 : (phase * 29 + j * 31) % w;
            const auto expected = reference(image, full, 0.5 + (x + 0.5 - w * 0.5) / drawnWidth,
                    0.5 + (y + 0.5 - h * 0.5) / drawnHeight, upscale, bt601);
            for (int c = 0; c < 4; ++c) {
                const int delta = std::abs(int(row[x][c]) - expected[c]);
                worstError = std::max(worstError, delta);
                // Allow fixed-point filtering and UNorm rounding, not range or matrix mismatches.
                if (delta > (c == 3 ? 0 : 2)) {
                    std::fprintf(stderr, "Frame %d at (%d,%d), channel %d: got %d, expected %d\n",
                            phase, x, y, c, row[x][c], expected[c]);
                    std::exit(1);
                }
            }
            ++pixelsChecked;
        }
    }
    CHECK(CVPixelBufferUnlockBaseAddress(image, kCVPixelBufferLock_ReadOnly) == kCVReturnSuccess);
}

static void extraCases(MetalVideo &video, id<MTLCommandQueue> queue, AVFrame *frame, bool full)
{
    id<MTLTexture> out = target(queue.device, 1280, 960);
    auto draw = [&](int mode, float zoom, double w, double h, bool upscale = false) {
        id<MTLCommandBuffer> cmd = [queue commandBuffer];
        CHECK(video.encode(cmd, out, frame, mode, zoom, upscale));
        [cmd commit];
        [cmd waitUntilCompleted];
        CHECK(cmd.status == MTLCommandBufferStatusCompleted);
        compare(out, reinterpret_cast<CVPixelBufferRef>(frame->data[3]), full, 0, w, h, upscale,
                frame->colorspace == AVCOL_SPC_SMPTE170M);
    };
    draw(0, 0, 1280, 720);             // Letterbox
    draw(1, 0, 1280, 960);             // Stretch
    draw(2, -1, 960. * 16 / 9, 960);   // Aspect fill
    frame->colorspace = AVCOL_SPC_SMPTE170M;
    draw(2, 0, 1920, 1080);            // 1:1 center crop with BT.601 metadata
    frame->colorspace = AVCOL_SPC_BT709;

    const auto oldLocation = frame->chroma_location;
    frame->chroma_location = AVCHROMA_LOC_LEFT;
    draw(2, 1, 3840, 2160, true);       // 2x cubic luma and left-sited chroma
    frame->chroma_location = oldLocation;

    const auto oldTransfer = frame->color_trc;
    for (auto trc : {AVCOL_TRC_SMPTE2084, AVCOL_TRC_ARIB_STD_B67}) {
        frame->color_trc = trc;
        CHECK(!video.encode([queue commandBuffer], out, frame, 0, 0, false));
    }
    frame->color_trc = oldTransfer;
    CHECK(!MetalVideo::supports(nullptr));
    frame->crop_bottom = 2;
    CHECK(!MetalVideo::supports(frame));
    frame->crop_bottom = 0;
}

static void run(MetalVideo &video, id<MTLCommandQueue> queue, const char *path, bool full)
{
    AVFormatContext *input = nullptr;
    CHECK(avformat_open_input(&input, path, av_find_input_format("hevc"), nullptr) == 0);
    CHECK(avformat_find_stream_info(input, nullptr) >= 0);
    ChiakiLog log{};
    ChiakiFfmpegDecoder decoder{};
    CHECK(chiaki_ffmpeg_decoder_init(&decoder, &log, CHIAKI_CODEC_H265, 60, "videotoolbox",
            nullptr, [](ChiakiFfmpegDecoder *, void *) {}, nullptr) == CHIAKI_ERR_SUCCESS);
    AVPacket *packet = av_packet_alloc();
    CHECK(packet);
    id<MTLTexture> out = target(queue.device, width, height);
    id<MTLCommandBuffer> delayed = nil;
    id<MTLTexture> delayedOut = nil;
    // Hold the same ARC-managed snapshot that crosses the worker queue.
    dispatch_block_t encodeLater = nil;
    __block int completions = 0;
    std::vector<double> gpuUs;
    int n = 0, status;
    int64_t bytes = 0;
    while ((status = av_read_frame(input, packet)) == 0) {
        @autoreleasepool {
            bytes += packet->size;
            CHECK(chiaki_ffmpeg_decoder_video_sample_cb(packet->data, packet->size, 0, false, &decoder));
            av_packet_unref(packet);
            int32_t lost = 0;
            auto decoded = chiaki_ffmpeg_decoder_pull_frame(&decoder, &lost);
            AVFrame *f = decoded.frame;
            CHECK(f && !lost && !f->decode_error_flags && f->format == AV_PIX_FMT_VIDEOTOOLBOX);
            CHECK(f->width == width && f->height == height && f->colorspace == AVCOL_SPC_BT709);
            CHECK(f->color_range == (full ? AVCOL_RANGE_JPEG : AVCOL_RANGE_MPEG));
            auto image = reinterpret_cast<CVPixelBufferRef>(f->data[3]);
            CHECK(image && CVPixelBufferGetPixelFormatType(image) == (full
                  ? kCVPixelFormatType_420YpCbCr8BiPlanarFullRange : kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange));
            id<MTLCommandBuffer> cmd = [queue commandBuffer];
            CHECK(video.encode(cmd, out, f, 0, 0, true));
            [cmd commit];
            [cmd waitUntilCompleted];
            CHECK(cmd.status == MTLCommandBufferStatusCompleted);
            if (n >= 20)
                gpuUs.push_back((cmd.GPUEndTime - cmd.GPUStartTime) * 1e6);
            // Read the source only after rendering, outside GPU timing.
            compare(out, image, full, n, width, height);
            if (!n)
                extraCases(video, queue, f, full);
            if (full) {
                delayed = [queue commandBuffer];
                delayedOut = target(queue.device, width, height);
                const MetalVideo::Source snapshot(f);
                CHECK(snapshot.valid());
                encodeLater = ^{
                    CHECK(video.encode(delayed, delayedOut, snapshot, 0, 0, true,
                        ^(id<MTLCommandBuffer> done) {
                            CHECK(done.status == MTLCommandBufferStatusCompleted);
                            ++completions;
                        }));
                };
            }
            av_frame_free(&f);
            ++n;
        }
    }
    CHECK(status == AVERROR_EOF && n == (full ? 1 : 600));
    av_packet_free(&packet);
    avformat_close_input(&input);
    chiaki_ffmpeg_decoder_fini(&decoder);
    if (full) {
        // Both the original AVFrame and decoder are gone before submission.
        CHECK(encodeLater && !completions);
        encodeLater();
        encodeLater = nil;
        [delayed commit];
        [delayed waitUntilCompleted];
        CHECK(delayed.status == MTLCommandBufferStatusCompleted && completions == 1);
        std::vector<BGRA> first(width * height), last(width * height);
        auto all = MTLRegionMake2D(0, 0, width, height);
        [out getBytes:first.data() bytesPerRow:width * sizeof(BGRA) fromRegion:all mipmapLevel:0];
        [delayedOut getBytes:last.data() bytesPerRow:width * sizeof(BGRA) fromRegion:all mipmapLevel:0];
        CHECK(first == last);
    } else {
        std::sort(gpuUs.begin(), gpuUs.end());
        CHECK(gpuUs.front() >= 0 && gpuUs[gpuUs.size()/2] > 0);
        std::printf("%d HEVC frames at 1080p60, %.2f Mbps. Offscreen Metal GPU median %.1f us, p95 %.1f us.\n",
                n, bytes * 8e-6 * 60 / n, gpuUs[gpuUs.size()/2], gpuUs[gpuUs.size()*95/100]);
    }
}

int main(int argc, char **argv)
{
    CHECK(argc == 3);
    @autoreleasepool {
        auto device = MTLCreateSystemDefaultDevice();
        id<MTLCommandQueue> queue = [device newCommandQueue];
        CHECK(device && queue);
        MetalVideo video(device);
        CHECK(video.valid());
        run(video, queue, argv[1], false);
        run(video, queue, argv[2], true);
        std::printf("BT.709/601 video and full range, fit, stretch, zoom, cubic, delayed submission and HDR rejection passed. "
                    "%zu pixels checked, maximum channel error %d/255.\n", pixelsChecked, worstError);
    }
}
