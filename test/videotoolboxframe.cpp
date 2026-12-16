// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include "videotoolboxframe.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#define CHECK(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "line %d: %s\n", __LINE__, #condition); std::exit(1); \
} } while (0)

int main()
{
    CHECK(!mapVideoToolboxFrame(nullptr));
    AVFrame *src = av_frame_alloc();
    CHECK(src && !mapVideoToolboxFrame(src));
    src->format = AV_PIX_FMT_VIDEOTOOLBOX;
    CHECK(!mapVideoToolboxFrame(src));

    AVBufferRef *device = nullptr;
    if (av_hwdevice_ctx_create(&device, AV_HWDEVICE_TYPE_VIDEOTOOLBOX, nullptr, nullptr, 0) < 0) {
        av_frame_free(&src);
        return 77;
    }
    AVBufferRef *frames = av_hwframe_ctx_alloc(device);
    CHECK(frames);
    auto *ctx = reinterpret_cast<AVHWFramesContext *>(frames->data);
    ctx->format = AV_PIX_FMT_VIDEOTOOLBOX;
    ctx->sw_format = AV_PIX_FMT_NV12;
    ctx->width = 320;
    ctx->height = 180;
    CHECK(av_hwframe_ctx_init(frames) == 0);
    CHECK(av_hwframe_get_buffer(frames, src, 0) == 0);
    AVFrame *pattern = av_frame_alloc();
    CHECK(pattern);
    pattern->format = ctx->sw_format;
    pattern->width = ctx->width;
    pattern->height = ctx->height;
    CHECK(av_frame_get_buffer(pattern, 32) == 0);
    for (int p = 0; p < 2; ++p)
        for (int y = 0; y < (pattern->height >> p); ++y)
            std::memset(pattern->data[p] + y * pattern->linesize[p], 17 * p + y, pattern->width);
    CHECK(av_hwframe_transfer_data(src, pattern, 0) == 0);

    src->pts = 1234;
    src->colorspace = AVCOL_SPC_BT709;
    src->color_range = AVCOL_RANGE_MPEG;
    AVFrame *mapped = mapVideoToolboxFrame(src);
    CHECK(mapped);
    AVFrame *delayed = av_frame_clone(mapped);
    CHECK(delayed);
    av_frame_free(&mapped);
    av_frame_free(&src);
    av_buffer_unref(&frames);
    av_buffer_unref(&device);

    CHECK(delayed->pts == 1234 && delayed->colorspace == AVCOL_SPC_BT709);
    CHECK(delayed->color_range == AVCOL_RANGE_MPEG);
    CHECK(delayed->width == pattern->width && delayed->height == pattern->height);
    CHECK(delayed->format == pattern->format && !delayed->hw_frames_ctx);
    for (int p = 0; p < 2; ++p)
        for (int y = 0; y < (pattern->height >> p); ++y)
            CHECK(!std::memcmp(pattern->data[p] + y * pattern->linesize[p],
                    delayed->data[p] + y * delayed->linesize[p], pattern->width));
    av_frame_free(&delayed);
    av_frame_free(&pattern);
}
