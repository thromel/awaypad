// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include "metalvideo.h"

#include <algorithm>
#include <cmath>
#include <simd/simd.h>

namespace {
// The fragment shader works on nonlinear Y'CbCr. The drawable is BGRA8Unorm
// with an SDR color space, so the hardware must not apply a second gamma.
const char shader[] = R"metal(
#include <metal_stdlib>
using namespace metal;

struct Vertex {
    float4 position [[position]];
    float2 uv;
};

vertex Vertex videoVertex(uint vertexID [[vertex_id]], constant float2 &scale [[buffer(0)]])
{
    float2 uv = float2(vertexID & 1u, vertexID >> 1);
    return { float4((uv * 2.0 - 1.0) * float2(1.0, -1.0) * scale, 0, 1), uv };
}

constexpr sampler linearSampler(coord::normalized, address::clamp_to_edge, filter::linear);

// Catmull-Rom interpolation. Combine the positive middle two taps with
// hardware bilinear filtering to sample a 4x4 footprint in nine reads.
float cubicLuma(texture2d<float> y, float2 uv)
{
    float2 size = float2(y.get_width(), y.get_height());
    float2 pos = uv * size;
    float2 center = floor(pos - 0.5) + 0.5;
    float2 f = pos - center;
    float2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
    float2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    float2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    float2 w3 = f * f * (-0.5 + 0.5 * f);
    float2 middle = w1 + w2;
    float2 a = (center - 1.0) / size;
    float2 b = (center + w2 / middle) / size;
    float2 c = (center + 2.0) / size;
    float3 wx = float3(w0.x, middle.x, w3.x);
    float3 wy = float3(w0.y, middle.y, w3.y);
    float3 rows;
    for (int i = 0; i < 3; ++i) {
        float v = i == 0 ? a.y : (i == 1 ? b.y : c.y);
        rows[i] = dot(wx, float3(y.sample(linearSampler, float2(a.x, v)).r,
                                 y.sample(linearSampler, float2(b.x, v)).r,
                                 y.sample(linearSampler, float2(c.x, v)).r));
    }
    return saturate(dot(rows, wy));
}

struct Conversion {
    float4 red, green, blue;
    float4 options;
};

fragment float4 videoFragment(Vertex in [[stage_in]],
                              texture2d<float> y [[texture(0)]],
                              texture2d<float> uv [[texture(1)]],
                              constant Conversion &c [[buffer(0)]])
{
    float luma = c.options.z > 0.0 ? cubicLuma(y, in.uv) : y.sample(linearSampler, in.uv).r;
    float2 chroma = uv.sample(linearSampler, in.uv + c.options.xy).rg;
    float4 sample = float4(luma - c.options.w, chroma - 128.0 / 255.0, 1.0);
    return float4(dot(c.red, sample), dot(c.green, sample), dot(c.blue, sample), 1.0);
}
)metal";

struct Conversion {
    simd_float4 red, green, blue, options;
};

#ifndef AWAYPAD_COREVIDEO
static bool is709(const AVFrame *frame, CVPixelBufferRef pixel)
{
    if (frame->colorspace != AVCOL_SPC_UNSPECIFIED)
        return frame->colorspace == AVCOL_SPC_BT709;
    CFTypeRef matrix = CVBufferCopyAttachment(pixel, kCVImageBufferYCbCrMatrixKey, nullptr);
    if (!matrix)
        return frame->height >= 720;
    const bool hd = !CFEqual(matrix, kCVImageBufferYCbCrMatrix_ITU_R_601_4);
    CFRelease(matrix);
    return hd;
}

#endif
static CVMetalTextureRef importPlane(CVMetalTextureCacheRef cache, CVPixelBufferRef pixel,
                                     size_t index, MTLPixelFormat format)
{
    CVMetalTextureRef ref = nullptr;
    CVReturn result = CVMetalTextureCacheCreateTextureFromImage(kCFAllocatorDefault, cache, pixel,
        nullptr, format, CVPixelBufferGetWidthOfPlane(pixel, index),
        CVPixelBufferGetHeightOfPlane(pixel, index), index, &ref);
    return result == kCVReturnSuccess ? ref : nullptr;
}
}

MetalVideo::MetalVideo(id<MTLDevice> device)
{
    if (!device)
        return;
    // Compile once per renderer. This works on Macs with Command Line Tools
    // alone and keeps source and shader constants together.
    NSError *error = nil;
    id<MTLLibrary> library = [device newLibraryWithSource:[NSString stringWithUTF8String:shader]
                                                 options:nil error:&error];
    if (!library)
        return;
    MTLRenderPipelineDescriptor *desc = [MTLRenderPipelineDescriptor new];
    desc.label = @"Chiaki SDR NV12";
    desc.vertexFunction = [library newFunctionWithName:@"videoVertex"];
    desc.fragmentFunction = [library newFunctionWithName:@"videoFragment"];
    desc.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
    pipeline = [device newRenderPipelineStateWithDescriptor:desc error:&error];
    if (pipeline)
        CVMetalTextureCacheCreate(kCFAllocatorDefault, nullptr, device, nullptr, &cache);
}

MetalVideo::~MetalVideo()
{
    if (cache)
        CFRelease(cache);
}

#ifndef AWAYPAD_COREVIDEO
bool MetalVideo::supports(const AVFrame *frame)
{
    if (!frame || frame->format != AV_PIX_FMT_VIDEOTOOLBOX || !frame->data[3] ||
            frame->width <= 0 || frame->height <= 0 || frame->crop_left || frame->crop_right ||
            frame->crop_top || frame->crop_bottom || (frame->flags & AV_FRAME_FLAG_INTERLACED))
        return false;
    if (frame->colorspace != AVCOL_SPC_BT709 && frame->colorspace != AVCOL_SPC_UNSPECIFIED &&
            frame->colorspace != AVCOL_SPC_BT470BG && frame->colorspace != AVCOL_SPC_SMPTE170M)
        return false;
    if (frame->color_trc != AVCOL_TRC_UNSPECIFIED && frame->color_trc != AVCOL_TRC_BT709 &&
            frame->color_trc != AVCOL_TRC_IEC61966_2_1 && frame->color_trc != AVCOL_TRC_SMPTE170M)
        return false;
    if (frame->color_primaries == AVCOL_PRI_BT2020)
        return false;
    CVPixelBufferRef pixel = reinterpret_cast<CVPixelBufferRef>(frame->data[3]);
    const OSType type = CVPixelBufferGetPixelFormatType(pixel);
    return (type == kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange ||
            type == kCVPixelFormatType_420YpCbCr8BiPlanarFullRange) &&
           CVPixelBufferGetPlaneCount(pixel) == 2 &&
           CVPixelBufferGetWidth(pixel) == static_cast<size_t>(frame->width) &&
           CVPixelBufferGetHeight(pixel) == static_cast<size_t>(frame->height);
}

bool MetalVideo::encode(id<MTLCommandBuffer> command, id<MTLTexture> target, const AVFrame *src,
                        int mode, float zoom, bool highQuality)
{
    if (!valid() || !command || !target || target.pixelFormat != MTLPixelFormatBGRA8Unorm ||
            !supports(src) || !std::isfinite(zoom))
        return false;
    CVPixelBufferRef pixel = reinterpret_cast<CVPixelBufferRef>(src->data[3]);
    const bool full = src->color_range == AVCOL_RANGE_JPEG ||
        (src->color_range == AVCOL_RANGE_UNSPECIFIED &&
         CVPixelBufferGetPixelFormatType(pixel) == kCVPixelFormatType_420YpCbCr8BiPlanarFullRange);
    const bool hd = is709(src, pixel);
    const float offsetX = src->chroma_location == AVCHROMA_LOC_LEFT ||
                          src->chroma_location == AVCHROMA_LOC_TOPLEFT ? 0.5f / src->width : 0;
    const float offsetY = src->chroma_location == AVCHROMA_LOC_TOPLEFT ||
                          src->chroma_location == AVCHROMA_LOC_TOP ? 0.5f / src->height : 0;
    float aspect = src->sample_aspect_ratio.num > 0 && src->sample_aspect_ratio.den > 0
        ? float(src->sample_aspect_ratio.num) / src->sample_aspect_ratio.den : 1;
    return draw(command, target, pixel, full, hd, aspect, offsetX, offsetY, mode, zoom, highQuality);
}
#endif

bool MetalVideo::draw(id<MTLCommandBuffer> command, id<MTLTexture> target, CVPixelBufferRef pixel,
                      bool full, bool hd, float aspect, float offsetX, float offsetY,
                      int mode, float zoom, bool highQuality)
{
    if (!valid() || !command || !target || !pixel || CVPixelBufferGetPlaneCount(pixel) != 2)
        return false;
    float width = CVPixelBufferGetWidth(pixel), height = CVPixelBufferGetHeight(pixel);
    float w = width * aspect, h = height;
    CVMetalTextureRef y = importPlane(cache, pixel, 0, MTLPixelFormatR8Unorm);
    CVMetalTextureRef uv = importPlane(cache, pixel, 1, MTLPixelFormatRG8Unorm);
    if (!y || !uv || !CVMetalTextureGetTexture(y) || !CVMetalTextureGetTexture(uv)) {
        if (y) CFRelease(y);
        if (uv) CFRelease(uv);
        return false;
    }

    const float sx = target.width / w, sy = target.height / h;
    float factor = std::min(sx, sy);
    if (mode == 2)
        factor = zoom == -1 ? std::max(sx, sy) : std::exp2(zoom);
    simd_float2 scale = { factor / sx, factor / sy };
    if (mode == 1)
        scale = simd_make_float2(1, 1);

    const float kr = hd ? 0.2126f : 0.299f, kb = hd ? 0.0722f : 0.114f, kg = 1 - kr - kb;
    const float luma = full ? 1 : 255.f / 219, chroma = full ? 1 : 255.f / 224;
    const float red = 2 * (1 - kr) * chroma, blue = 2 * (1 - kb) * chroma;
    const bool upscale = scale.x * target.width > width + 0.5f ||
                         scale.y * target.height > height + 0.5f;
    const Conversion colors = {
        { luma, 0, red, 0 }, { luma, -kb * blue / kg, -kr * red / kg, 0 },
        { luma, blue, 0, 0 }, { offsetX, offsetY, highQuality && upscale ? 1.f : 0.f, full ? 0.f : 16.f / 255 }
    };
    MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
    pass.colorAttachments[0].texture = target;
    pass.colorAttachments[0].loadAction = MTLLoadActionClear;
    pass.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 1);
    pass.colorAttachments[0].storeAction = MTLStoreActionStore;
    id<MTLRenderCommandEncoder> encoder = [command renderCommandEncoderWithDescriptor:pass];
    if (!encoder) {
        CFRelease(y);
        CFRelease(uv);
        return false;
    }
    [encoder setRenderPipelineState:pipeline];
    [encoder setVertexBytes:&scale length:sizeof(scale) atIndex:0];
    [encoder setFragmentBytes:&colors length:sizeof(colors) atIndex:0];
    [encoder setFragmentTexture:CVMetalTextureGetTexture(y) atIndex:0];
    [encoder setFragmentTexture:CVMetalTextureGetTexture(uv) atIndex:1];
    [encoder drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
    [encoder endEncoding];
    CVPixelBufferRetain(pixel);
    [command addCompletedHandler:^(id<MTLCommandBuffer>) {
        CFRelease(y);
        CFRelease(uv);
        CVPixelBufferRelease(pixel);
    }];
    return true;
}
