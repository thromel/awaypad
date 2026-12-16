// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#pragma once

#import <Metal/Metal.h>
#import <CoreVideo/CoreVideo.h>

#ifndef AWAYPAD_COREVIDEO
extern "C" {
#include <libavutil/frame.h>
}
#endif

// Owned by one serial render queue. No CPU pixel mapping is performed.
class MetalVideo
{
public:
    explicit MetalVideo(id<MTLDevice> device);
    ~MetalVideo();
    MetalVideo(const MetalVideo &) = delete;
    MetalVideo &operator=(const MetalVideo &) = delete;

    bool valid() const { return pipeline && cache; }
    bool draw(id<MTLCommandBuffer>, id<MTLTexture>, CVPixelBufferRef, bool full, bool hd,
              float aspect, float offsetX, float offsetY, int mode, float zoom, bool highQuality);
#ifndef AWAYPAD_COREVIDEO
    static bool supports(const AVFrame *frame);
    // Commit the command buffer after a successful encode. Its completion
    // handler holds both imported texture views and the decoder surface.
    bool encode(id<MTLCommandBuffer> command, id<MTLTexture> target, const AVFrame *source,
                int mode, float zoom, bool highQuality);

#endif
private:
    id<MTLRenderPipelineState> pipeline = nil;
    CVMetalTextureCacheRef cache = nullptr;
};
