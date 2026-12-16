// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

// Offline integration test for script/test_macos_playback.sh. No PSN, GUI,
// preferences or device registration are needed.
#include "presentationqueue.h"
#include "videotoolboxframe.h"

extern "C" {
#define PL_LIBAV_IMPLEMENTATION 0
#include <libplacebo/utils/libav.h>
#include <libplacebo/vulkan.h>
}

#include <cstdio>
#include <cstdlib>
#include <cstring>

#define CHECK(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "line %d: %s\n", __LINE__, #condition); std::exit(1); \
} } while (0)

static constexpr int width = 1920, height = 1080, fps = 60;
static constexpr int frameCount = 600;

static void checkPlane(pl_gpu gpu, pl_tex src, pl_tex &readback, const AVFrame *ref, int plane)
{
    const int rows = height >> plane;
    CHECK(src && src->params.w == (width >> plane) && src->params.h == rows);
    if (!readback) {
        struct pl_tex_params params{};
        params.w = src->params.w;
        params.h = rows;
        params.format = src->params.format;
        params.blit_dst = true;
        params.host_readable = true;
        readback = pl_tex_create(gpu, &params);
        CHECK(readback);
    }
    struct pl_tex_blit_params blit{};
    blit.src = src;
    blit.dst = readback;
    pl_tex_blit(gpu, &blit);
    static uint8_t pixels[height][width];
    struct pl_tex_transfer_params download{};
    download.tex = readback;
    download.ptr = pixels;
    download.row_pitch = width;
    CHECK(pl_tex_download(gpu, &download));
    for (int y = 0; y < rows; ++y)
        CHECK(!std::memcmp(pixels[y], ref->data[plane] + y * ref->linesize[plane], width));
}

int main(int argc, char **argv)
{
    CHECK(argc == 2);
    AVFormatContext *input = nullptr;
    CHECK(avformat_open_input(&input, argv[1], av_find_input_format("hevc"), nullptr) == 0);
    CHECK(avformat_find_stream_info(input, nullptr) >= 0);

    pl_vulkan vk = pl_vulkan_create(nullptr, &pl_vulkan_default_params);
    CHECK(vk);
    pl_tex textures[4]{}, readback[2]{};
    ChiakiLog log{};
    ChiakiFfmpegDecoder decoder{};
    CHECK(chiaki_ffmpeg_decoder_init(&decoder, &log, CHIAKI_CODEC_H265, fps, "videotoolbox",
            nullptr, [](ChiakiFfmpegDecoder *, void *) {}, nullptr) == CHIAKI_ERR_SUCCESS);

    PresentationQueue queue;
    AVPacket *packet = av_packet_alloc();
    CHECK(packet);
    int n = 0, status;
    int64_t bytes = 0;
    while ((status = av_read_frame(input, packet)) == 0) {
        bytes += packet->size;
        CHECK(chiaki_ffmpeg_decoder_video_sample_cb(packet->data, packet->size, 0, false, &decoder));
        av_packet_unref(packet);
        int32_t lost = 0;
        auto video = chiaki_ffmpeg_decoder_pull_frame(&decoder, &lost);
        CHECK(video.frame && !lost && !video.frame->decode_error_flags);
        CHECK(video.frame->width == width && video.frame->height == height);

        AVFrame *reference = av_frame_alloc();
        CHECK(reference && av_hwframe_transfer_data(reference, video.frame, 0) == 0);
        CHECK(reference->format == AV_PIX_FMT_NV12);
        AVFrame *mapped = mapVideoToolboxFrame(video.frame);
        CHECK(mapped && mapped->pts == video.frame->pts && mapped->colorspace == video.frame->colorspace);
        av_frame_free(&video.frame);
        video.frame = mapped;

        const int64_t now = (n + 1) * 1000000LL / fps;
        CHECK(queue.push(video, lost, now));
        auto ready = queue.takeDue(now, true, PresentationQueue::Wake::Posted);
        CHECK(ready.item.frame && !ready.item.lost && !ready.queued);
        struct pl_avframe_params params{};
        params.frame = ready.item.frame.get();
        params.tex = textures;
        struct pl_frame uploaded{};
        CHECK(pl_map_avframe_ex(vk->gpu, &uploaded, &params));
        CHECK(uploaded.num_planes == 2);
        pl_unmap_avframe(vk->gpu, &uploaded);
        ready.item.frame.reset();

        // Force asynchronous uploads to finish after releasing the input.
        for (int p = 0; p < 2; ++p)
            checkPlane(vk->gpu, textures[p], readback[p], reference, p);
        av_frame_free(&reference);
        ++n;
    }
    CHECK(status == AVERROR_EOF && n == frameCount);
    av_packet_free(&packet);
    avformat_close_input(&input);
    chiaki_ffmpeg_decoder_fini(&decoder);
    pl_gpu_finish(vk->gpu);
    for (auto &tex : textures)
        pl_tex_destroy(vk->gpu, &tex);
    for (auto &tex : readback)
        pl_tex_destroy(vk->gpu, &tex);
    pl_vulkan_destroy(&vk);
    std::printf("%d HEVC frames, %dx%d at %d fps, %.2f Mbps. Both GPU planes matched every frame.\n",
                n, width, height, fps, bytes * 8e-6 * fps / n);
}
