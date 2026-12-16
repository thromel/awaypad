// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#pragma once

extern "C" {
#include <libavutil/frame.h>
#include <libavutil/hwcontext.h>
}

// FFmpeg's mapping owns a reference to the CVPixelBuffer and its read lock.
// The final AVFrame clone releases both, including after asynchronous upload.
inline AVFrame *mapVideoToolboxFrame(const AVFrame *src)
{
    if (!src || src->format != AV_PIX_FMT_VIDEOTOOLBOX || !src->hw_frames_ctx || !src->data[3])
        return nullptr;
    auto *ctx = reinterpret_cast<const AVHWFramesContext *>(src->hw_frames_ctx->data);
    if (!ctx || ctx->sw_format != AV_PIX_FMT_NV12)
        return nullptr;

    AVFrame *mapped = av_frame_alloc();
    if (!mapped)
        return nullptr;
    mapped->format = AV_PIX_FMT_NV12;
    if (av_hwframe_map(mapped, src, AV_HWFRAME_MAP_READ | AV_HWFRAME_MAP_DIRECT) < 0 ||
            mapped->format != AV_PIX_FMT_NV12 || mapped->hw_frames_ctx || !mapped->buf[0] ||
            mapped->width != src->width || mapped->height != src->height ||
            !mapped->data[0] || !mapped->data[1] ||
            mapped->linesize[0] < src->width || mapped->linesize[1] < src->width ||
            av_frame_copy_props(mapped, src) < 0)
        av_frame_free(&mapped);
    return mapped;
}
