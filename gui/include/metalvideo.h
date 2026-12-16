// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#pragma once

#import <Metal/Metal.h>
#import <CoreVideo/CoreVideo.h>

extern "C" {
#include <libavutil/frame.h>
}

// Owned by one serial render queue. No CPU pixel mapping is performed.
class MetalVideo
{
public:
    explicit MetalVideo(id<MTLDevice> device);
    ~MetalVideo();
    MetalVideo(const MetalVideo &) = delete;
    MetalVideo &operator=(const MetalVideo &) = delete;

    bool valid() const { return pipeline && pass && cache; }
    static bool supports(const AVFrame *frame);
    // Snapshot only the data needed by the worker. Capturing this value in
    // a dispatch block retains the decoder surface through ARC.
    class Source
    {
    public:
        explicit Source(const AVFrame *frame);
        bool valid() const { return image != nil; }

    private:
        friend class MetalVideo;
        id image = nil;
        int width = 0, height = 0;
        AVRational aspect = {};
        AVChromaLocation chroma = AVCHROMA_LOC_UNSPECIFIED;
        bool full = false, hd = false;
    };

    // Commit the command buffer after a successful encode. Its completion
    // handler holds both imported texture views and the decoder surface.
    bool encode(id<MTLCommandBuffer> command, id<MTLTexture> target, const AVFrame *source,
                int mode, float zoom, bool highQuality)
    {
        return encode(command, target, Source(source), mode, zoom, highQuality, nil);
    }
    bool encode(id<MTLCommandBuffer> command, id<MTLTexture> target, const Source &source,
                int mode, float zoom, bool highQuality, MTLCommandBufferHandler completion);

private:
    id<MTLRenderPipelineState> pipeline = nil;
    // Only the serial encoding queue mutates the pass descriptor.
    MTLRenderPassDescriptor *pass = nil;
    CVMetalTextureCacheRef cache = nullptr;
};
