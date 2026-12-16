// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include <munit.h>
#include <limits.h>
#include <string.h>
#include "test_log.h"
#include "../lib/src/videotiming.h"

#include <chiaki/fec.h>
#include <chiaki/ffmpegdecoder.h>
#include <chiaki/session.h>
#include <chiaki/time.h>
#include <chiaki/videoreceiver.h>

#include <libavutil/frame.h>
#include <libavutil/avutil.h>

/* Helper: allocate an AVFrame with both timestamp fields set to AV_NOPTS_VALUE */
static AVFrame *alloc_blank_frame(void)
{
	AVFrame *f = av_frame_alloc();
	munit_assert_not_null(f);
	f->best_effort_timestamp = AV_NOPTS_VALUE;
	f->pts                   = AV_NOPTS_VALUE;
	return f;
}

/* pts = best_effort_timestamp * av_q2d(pkt_timebase) */
static MunitResult test_pts_from_best_effort(const MunitParameter params[], void *user)
{
	AVFrame *frame = alloc_blank_frame();
	frame->best_effort_timestamp = 12345;

	double pts = 0.0, dur = 0.0;
	/* 1/90000 timebase, 60 fps */
	chiaki_ffmpeg_frame_get_timing(
		frame,
		(AVRational){1, 90000},  /* pkt_timebase */
		(AVRational){0, 0},      /* ctx_timebase (invalid → not used) */
		(AVRational){60, 1},     /* framerate */
		&pts, &dur);

	munit_assert_double_equal(pts, 12345.0 / 90000.0, 9);
	munit_assert_double_equal(dur, 1.0 / 60.0, 9);

	av_frame_free(&frame);
	return MUNIT_OK;
}

/* best_effort_timestamp == AV_NOPTS_VALUE → fall back to frame->pts */
static MunitResult test_pts_fallback_to_pts(const MunitParameter params[], void *user)
{
	AVFrame *frame = alloc_blank_frame();
	frame->pts = 9000;  /* best_effort stays NOPTS */

	double pts = 0.0, dur = 0.0;
	chiaki_ffmpeg_frame_get_timing(
		frame,
		(AVRational){1, 90000},
		(AVRational){0, 0},
		(AVRational){30, 1},
		&pts, &dur);

	munit_assert_double_equal(pts, 9000.0 / 90000.0, 9);
	munit_assert_double_equal(dur, 1.0 / 30.0, 9);

	av_frame_free(&frame);
	return MUNIT_OK;
}

/* both timestamp fields == AV_NOPTS_VALUE → pts == 0.0 */
static MunitResult test_pts_both_nopts(const MunitParameter params[], void *user)
{
	AVFrame *frame = alloc_blank_frame();
	/* both stay AV_NOPTS_VALUE */

	double pts = -1.0, dur = 0.0;
	chiaki_ffmpeg_frame_get_timing(
		frame,
		(AVRational){1, 90000},
		(AVRational){0, 0},
		(AVRational){60, 1},
		&pts, &dur);

	munit_assert_double_equal(pts, 0.0, 9);

	av_frame_free(&frame);
	return MUNIT_OK;
}

/* pkt_timebase invalid → fall through to ctx_timebase */
static MunitResult test_timebase_fallback_to_ctx(const MunitParameter params[], void *user)
{
	AVFrame *frame = alloc_blank_frame();
	frame->best_effort_timestamp = 1000;

	double pts = 0.0, dur = 0.0;
	/* pkt_timebase invalid, ctx_timebase = 1/1000 */
	chiaki_ffmpeg_frame_get_timing(
		frame,
		(AVRational){0, 0},    /* invalid pkt_timebase */
		(AVRational){1, 1000}, /* ctx_timebase */
		(AVRational){60, 1},
		&pts, &dur);

	munit_assert_double_equal(pts, 1000.0 / 1000.0, 9);

	av_frame_free(&frame);
	return MUNIT_OK;
}

/* both timebases invalid → fall back to 1/1000000 (microsecond timebase) */
static MunitResult test_timebase_fallback_to_default(const MunitParameter params[], void *user)
{
	AVFrame *frame = alloc_blank_frame();
	frame->best_effort_timestamp = 1000000; /* 1 second in µs */

	double pts = 0.0, dur = 0.0;
	chiaki_ffmpeg_frame_get_timing(
		frame,
		(AVRational){0, 0},  /* invalid */
		(AVRational){0, 0},  /* invalid */
		(AVRational){60, 1},
		&pts, &dur);

	munit_assert_double_equal(pts, 1.0, 9);

	av_frame_free(&frame);
	return MUNIT_OK;
}

/* framerate invalid (0/0) → fps falls back to 60, duration = 1/60 */
static MunitResult test_duration_framerate_fallback(const MunitParameter params[], void *user)
{
	AVFrame *frame = alloc_blank_frame();
	frame->best_effort_timestamp = 0;

	double pts = 0.0, dur = 0.0;
	chiaki_ffmpeg_frame_get_timing(
		frame,
		(AVRational){1, 90000},
		(AVRational){0, 0},
		(AVRational){0, 0},  /* invalid framerate */
		&pts, &dur);

	munit_assert_double_equal(dur, 1.0 / 60.0, 9);

	av_frame_free(&frame);
	return MUNIT_OK;
}

/* 120 fps → duration = 1/120 */
static MunitResult test_duration_120fps(const MunitParameter params[], void *user)
{
	AVFrame *frame = alloc_blank_frame();
	frame->best_effort_timestamp = 0;

	double pts = 0.0, dur = 0.0;
	chiaki_ffmpeg_frame_get_timing(
		frame,
		(AVRational){1, 90000},
		(AVRational){0, 0},
		(AVRational){120, 1},
		&pts, &dur);

	munit_assert_double_equal(dur, 1.0 / 120.0, 9);

	av_frame_free(&frame);
	return MUNIT_OK;
}

static void count_ready(ChiakiFfmpegDecoder *decoder, void *user)
{
	(*(int *)user)++;
}

// One 16x16 gray H.264 IDR with SPS/PPS, generated with libx264
// (baseline, keyint=1, zerolatency, SEI stripped).
static const uint8_t idr[] = {
	0x00, 0x00, 0x00, 0x01, 0x67, 0x42, 0xc0, 0x0a, 0xdd, 0xec, 0x04, 0x40,
	0x00, 0x00, 0x03, 0x00, 0x40, 0x00, 0x00, 0x1e, 0x23, 0xc4, 0x89, 0xe0,
	0x00, 0x00, 0x00, 0x01, 0x68, 0xce, 0x0f, 0x2c, 0x80, 0x00, 0x00, 0x01,
	0x65, 0x88, 0x84, 0x04, 0xbc, 0x98, 0xa0, 0x00, 0x20, 0x2f, 0x80
};

static MunitResult test_batched_decode(const MunitParameter params[], void *user)
{
	if(!avcodec_find_decoder(AV_CODEC_ID_H264))
		return MUNIT_SKIP;

	uint8_t sample[sizeof(idr) + AV_INPUT_BUFFER_PADDING_SIZE] = {0};
	memcpy(sample, idr, sizeof(idr));
	ChiakiFfmpegDecoder decoder;
	int ready = 0;
	munit_assert_int(chiaki_ffmpeg_decoder_init(&decoder, get_test_log(), CHIAKI_CODEC_H264,
		60, NULL, NULL, count_ready, &ready), ==, CHIAKI_ERR_SUCCESS);

	// Keep one frame outstanding while the decoder cycles through a burst.
	munit_assert_true(chiaki_ffmpeg_decoder_video_sample_cb(sample, sizeof(idr), 0, false, &decoder));
	int32_t lost;
	ChiakiVideoTiming timing = {.decoded_us = 1};
	ChiakiFfmpegFrame first = chiaki_ffmpeg_decoder_pull_frame_timed(&decoder, &lost, &timing);
	munit_assert_uint64(timing.decoded_us, ==, 0); // diagnostics disabled
	munit_assert_not_null(first.frame);
	munit_assert_int(lost, ==, 0);
	int64_t expected_pts = 0;
	for(int i = 0; i < 6; ++i)
	{
		expected_pts = decoder.synthetic_packet_pts;
		munit_assert_true(chiaki_ffmpeg_decoder_video_sample_cb(sample, sizeof(idr), i == 0 ? 2 : 0,
			i == 0, &decoder));
	}
	ChiakiFfmpegFrame last = chiaki_ffmpeg_decoder_pull_frame(&decoder, &lost);
	munit_assert_not_null(last.frame);
	munit_assert_int64(last.frame->pts, ==, expected_pts);
	munit_assert_int(lost, ==, 7); // two upstream losses plus five superseded frames
	munit_assert_true(last.recovered);
	munit_assert_int(ready, ==, 7);

	ChiakiFfmpegFrame empty = chiaki_ffmpeg_decoder_pull_frame(&decoder, &lost);
	munit_assert_null(empty.frame);
	munit_assert_int(lost, ==, 0);
	munit_assert_true(chiaki_ffmpeg_decoder_video_sample_cb(sample, sizeof(idr), 0, false, &decoder));
	ChiakiFfmpegFrame next = chiaki_ffmpeg_decoder_pull_frame(&decoder, &lost);
	munit_assert_not_null(next.frame);
	munit_assert_false(next.recovered);
	munit_assert_int(lost, ==, 0);
	chiaki_ffmpeg_decoder_fini(&decoder);
	munit_assert_int64(first.frame->pts, ==, 0);
	munit_assert_not_null(first.frame->data[0]);
	munit_assert_int64(last.frame->pts, ==, expected_pts);
	munit_assert_int64(next.frame->pts, >, expected_pts);
	av_frame_free(&first.frame);
	av_frame_free(&last.frame);
	av_frame_free(&next.frame);
	return MUNIT_OK;
}

static MunitResult test_receiver_timing(const MunitParameter params[], void *user)
{
	if(!avcodec_find_decoder(AV_CODEC_ID_H264))
		return MUNIT_SKIP;

	ChiakiFfmpegDecoder decoder;
	int ready = 0;
	munit_assert_int(chiaki_ffmpeg_decoder_init(&decoder, get_test_log(), CHIAKI_CODEC_H264,
		60, NULL, NULL, count_ready, &ready), ==, CHIAKI_ERR_SUCCESS);
	ChiakiSession session = {0};
	session.log = get_test_log();
	session.connect_info.video_profile.codec = CHIAKI_CODEC_H264;
	munit_assert_true(chiaki_ffmpeg_decoder_attach_timed(&decoder, &session));
	ChiakiTimedVideoSink *sink = session.video_sample_cb_user;
	ChiakiVideoReceiver receiver;
	chiaki_video_receiver_init(&receiver, &session, NULL);
	receiver.profile_cur = 0; // The IDR fixture already contains the codec headers.

	// Split the IDR into two 32-byte units including their padding lengths.
	// The second unit can be replaced by parity to exercise real FEC recovery.
	enum { unit_size = 32, payload = unit_size - 2 };
	uint8_t units[3 * unit_size] = {0};
	memcpy(units + 2, idr, payload);
	uint8_t padding = 2 * payload - sizeof(idr);
	units[unit_size + 1] = padding;
	memcpy(units + unit_size + 2, idr + payload, sizeof(idr) - payload);
	munit_assert_int(chiaki_fec_encode(units, unit_size, unit_size, 2, 1), ==, CHIAKI_ERR_SUCCESS);
	ChiakiTakionAVPacket packet = {
		.is_video = true,
		.units_in_frame_total = 3,
		.units_in_frame_fec = 1
	};
	ChiakiVideoTiming timing;
	int32_t lost;
	for(unsigned int i = 1; i <= 7; i++)
	{
		packet.frame_index = i;
		packet.unit_index = 0;
		packet.data = units;
		packet.data_size = unit_size;
		// Include a loss on a frame superseded before the pull.
		if(i == 2)
			receiver.frames_lost = 2;
		uint64_t before = chiaki_time_now_monotonic_us();
		chiaki_media_trace_record(&sink->media, &packet, before, 10 + i);
		chiaki_video_receiver_av_packet(&receiver, &packet);
		uint64_t after_first = chiaki_time_now_monotonic_us();
		packet.unit_index = i == 7 ? 2 : 1;
		packet.data = units + packet.unit_index * unit_size;
		packet.data_size = i == 7 ? unit_size : unit_size - padding;
		chiaki_media_trace_record(&sink->media, &packet, after_first, 1);
		chiaki_video_receiver_av_packet(&receiver, &packet);
		if(i != 1 && i != 7)
			continue; // Let FFmpeg drop older frames during this burst.

		ChiakiFfmpegFrame output = chiaki_ffmpeg_decoder_pull_frame_timed(&decoder, &lost, &timing);
		munit_assert_not_null(output.frame);
		munit_assert_int(lost, ==, i == 1 ? 0 : 7);
		munit_assert_uint32(timing.frames_lost, ==, i == 1 ? 0 : 2);
		munit_assert_uint32(timing.decoder_discarded, ==, i == 1 ? 0 : 5);
		munit_assert_uint64(timing.first_receive_us, ==, before);
		munit_assert_uint64(timing.max_receive_wait_us, ==, 10 + i);
		munit_assert_uint16(timing.frame_index, ==, i);
		munit_assert_int(timing.fec_recovered, ==, i == 7);
		munit_assert_uint64(before, <=, timing.first_packet_us);
		munit_assert_uint64(timing.first_packet_us, <=, after_first);
		munit_assert_uint64(after_first, <=, timing.assembly_start_us);
		munit_assert_uint64(timing.assembly_start_us, <=, timing.assembled_us);
		munit_assert_uint64(timing.assembled_us, <=, timing.decode_start_us);
		munit_assert_uint64(timing.decode_start_us, <=, timing.decode_submit_us);
		munit_assert_uint64(timing.decode_submit_us, <=, timing.decoded_us);
		munit_assert_uint64(timing.decoded_us, <=, chiaki_time_now_monotonic_us());
		av_frame_free(&output.frame);
	}
	munit_assert_int(ready, ==, 7);
	ChiakiFfmpegFrame empty = chiaki_ffmpeg_decoder_pull_frame_timed(&decoder, &lost, &timing);
	munit_assert_null(empty.frame);
	munit_assert_uint64(timing.first_receive_us, ==, 0);
	munit_assert_uint32(timing.frames_lost, ==, 0);
	munit_assert_uint32(timing.decoder_discarded, ==, 0);
	munit_assert_uint64(timing.first_packet_us, ==, 0);
	munit_assert_uint64(timing.decoded_us, ==, 0);
	munit_assert_false(timing.fec_recovered);

	// Like a codec header, a direct callback bypasses frame assembly. A new
	// PTS without receiver metadata must not reuse the last recorded timing.
	uint8_t untagged[sizeof(idr) + AV_INPUT_BUFFER_PADDING_SIZE] = {0};
	memcpy(untagged, idr, sizeof(idr));
	munit_assert_true(session.video_sample_cb(untagged, sizeof(idr), 0, false, session.video_sample_cb_user));
	ChiakiFfmpegFrame output = chiaki_ffmpeg_decoder_pull_frame_timed(&decoder, &lost, &timing);
	munit_assert_not_null(output.frame);
	munit_assert_uint64(timing.first_receive_us, ==, 0);
	munit_assert_uint32(timing.frames_lost, ==, 0);
	munit_assert_uint32(timing.decoder_discarded, ==, 0);
	munit_assert_uint64(timing.first_packet_us, ==, 0);
	munit_assert_uint64(timing.decoded_us, ==, 0);
	av_frame_free(&output.frame);
	chiaki_video_receiver_fini(&receiver);
	chiaki_ffmpeg_decoder_fini(&decoder);
	return MUNIT_OK;
}

static MunitResult test_decode_empty_poll(const MunitParameter params[], void *user)
{
	if(!avcodec_find_decoder(AV_CODEC_ID_H264))
		return MUNIT_SKIP;
	ChiakiFfmpegDecoder decoder;
	int ready = 0;
	munit_assert_int(chiaki_ffmpeg_decoder_init(&decoder, get_test_log(), CHIAKI_CODEC_H264,
		60, NULL, NULL, count_ready, &ready), ==, CHIAKI_ERR_SUCCESS);
	decoder.frames_lost = 3;
	decoder.frame_recovered = true;
	int32_t lost;
	ChiakiFfmpegFrame empty = chiaki_ffmpeg_decoder_pull_frame(&decoder, &lost);
	munit_assert_null(empty.frame);
	munit_assert_int(lost, ==, 0);
	munit_assert_int(decoder.frames_lost, ==, 3);
	munit_assert_true(decoder.frame_recovered);

	uint8_t byte = 0;
	munit_assert_false(chiaki_ffmpeg_decoder_video_sample_cb(&byte, (size_t)INT_MAX + 1, 0, false, &decoder));
	munit_assert_false(chiaki_ffmpeg_decoder_video_sample_cb(NULL, 1, 0, false, &decoder));
	munit_assert_int64(decoder.synthetic_packet_pts, ==, 0);
	munit_assert_int(ready, ==, 0);
	chiaki_ffmpeg_decoder_fini(&decoder);
	return MUNIT_OK;
}

MunitTest tests_ffmpegdecoder[] = {
	{
		"/batched_decode",
		test_batched_decode,
		NULL, NULL, MUNIT_TEST_OPTION_NONE, NULL
	},
	{
		"/receiver_timing",
		test_receiver_timing,
		NULL, NULL, MUNIT_TEST_OPTION_NONE, NULL
	},
	{
		"/decode_empty_poll",
		test_decode_empty_poll,
		NULL, NULL, MUNIT_TEST_OPTION_NONE, NULL
	},
	{
		"/pts_from_best_effort",
		test_pts_from_best_effort,
		NULL, NULL, MUNIT_TEST_OPTION_NONE, NULL
	},
	{
		"/pts_fallback_to_pts",
		test_pts_fallback_to_pts,
		NULL, NULL, MUNIT_TEST_OPTION_NONE, NULL
	},
	{
		"/pts_both_nopts",
		test_pts_both_nopts,
		NULL, NULL, MUNIT_TEST_OPTION_NONE, NULL
	},
	{
		"/timebase_fallback_to_ctx",
		test_timebase_fallback_to_ctx,
		NULL, NULL, MUNIT_TEST_OPTION_NONE, NULL
	},
	{
		"/timebase_fallback_to_default",
		test_timebase_fallback_to_default,
		NULL, NULL, MUNIT_TEST_OPTION_NONE, NULL
	},
	{
		"/duration_framerate_fallback",
		test_duration_framerate_fallback,
		NULL, NULL, MUNIT_TEST_OPTION_NONE, NULL
	},
	{
		"/duration_120fps",
		test_duration_120fps,
		NULL, NULL, MUNIT_TEST_OPTION_NONE, NULL
	},
	{ NULL, NULL, NULL, NULL, MUNIT_TEST_OPTION_NONE, NULL }
};
