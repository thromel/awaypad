// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include <munit.h>

#include <chiaki/takion.h>
#include <chiaki/seqnum.h>
#include <chiaki/base64.h>
#include <chiaki/session.h>
#include <chiaki/streamconnection.h>

#include <takion.pb.h>
#include "../lib/src/pb_utils.h"

#define CHIAKI_UNIT_TEST
#include "../lib/src/takionsendbuffer.c"
#include "../lib/src/takion_av.h"
#include "../lib/src/videotiming.h"

#include "test_log.h"

#ifdef __APPLE__
#include <TargetConditionals.h>
#endif

#ifndef _WIN32
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#endif


typedef struct {
	ChiakiVideoUnitTiming units[3];
	size_t count;
} UnitCapture;

static bool collect_unit(const ChiakiVideoUnitTiming *row, void *user)
{
	UnitCapture *capture = user;
	munit_assert_size(capture->count, <, 3);
	capture->units[capture->count++] = *row;
	return capture->count < 3;
}

static MunitResult test_unit_capture(const MunitParameter params[], void *user)
{
	UnitCapture capture = {0};
	ChiakiMediaTrace trace = { .unit_cb = collect_unit, .unit_user = &capture };
	ChiakiTakionAVPacket video = { .is_video = true, .packet_index = 65535, .frame_index = 65535,
			.unit_index = 1, .units_in_frame_total = 3, .units_in_frame_fec = 1 };
	ChiakiTakionAVPacket audio = {0};
	ChiakiTakionAVPacket haptics = { .is_haptics = true };
	chiaki_media_trace_record(&trace, &video, 0, 0);
	chiaki_media_trace_record(&trace, &audio, 1000, 0);
	chiaki_media_trace_record(&trace, &haptics, 1010, 0);
	chiaki_media_trace_record(&trace, &video, 1100, 0);
	chiaki_media_trace_record(&trace, &video, 1100, 0); // retain duplicates
	video.packet_index = 1;
	video.frame_index = 0;
	video.unit_index = 0;
	chiaki_media_trace_record(&trace, &video, 1300, 0);
	chiaki_media_trace_record(&trace, &video, 1330, 0);
	munit_assert_size(capture.count, ==, 3);
	munit_assert_uint64(capture.units[0].elapsed_us, ==, 0);
	munit_assert_uint16(capture.units[0].packet, ==, 0);
	munit_assert_uint16(capture.units[0].frame, ==, 0);
	munit_assert_uint16(capture.units[1].unit, ==, 1);
	munit_assert_uint16(capture.units[1].total, ==, 3);
	munit_assert_uint16(capture.units[1].fec, ==, 1);
	munit_assert_uint64(capture.units[2].elapsed_us, ==, 200);
	munit_assert_uint16(capture.units[2].packet, ==, 2);
	munit_assert_uint16(capture.units[2].frame, ==, 1);
	munit_assert_null(trace.unit_cb);

	trace = (ChiakiMediaTrace){ .unit_cb = collect_unit, .unit_user = &capture };
	capture.count = 0;
	chiaki_media_trace_record(&trace, &video, 1300, 0);
	chiaki_media_trace_record(&trace, &video, 1299, 0);
	chiaki_media_trace_record(&trace, &video, 1400, 0);
	munit_assert_size(capture.count, ==, 1);
	return MUNIT_OK;
}

static MunitResult test_media_trace(const MunitParameter params[], void *user)
{
	ChiakiMediaTrace trace = {0};
	ChiakiTakionAVPacket video = { .is_video = true, .frame_index = UINT16_MAX };
	ChiakiTakionAVPacket audio = {0};
	ChiakiTakionAVPacket haptics = { .is_haptics = true };
	chiaki_media_trace_record(NULL, &video, 100, 90); // diagnostics disabled
	chiaki_media_trace_record(&trace, &video, 10000, 100);
	chiaki_media_trace_record(&trace, &video, 10001, 1);

	// Audio continues over a 90 ms video interruption, across index wrap.
	for(unsigned int i = 1; i <= 8; i++)
		chiaki_media_trace_record(&trace, &audio, 10001 + 10000 * i, 9500);
	video.frame_index = 0;
	chiaki_media_trace_record(&trace, &video, 100001, 1500);
	chiaki_media_trace_record(&trace, &video, 100002, 1);
	ChiakiVideoTiming timing = { .frame_index = UINT16_MAX, .first_packet_us = 100003 };
	chiaki_media_trace_collect(&trace, &timing);
	munit_assert_uint64(timing.first_receive_us, ==, 10000);
	munit_assert_uint64(timing.max_receive_wait_us, ==, 100);

	timing = (ChiakiVideoTiming){ .frame_index = 0, .first_packet_us = 100004 };
	chiaki_media_trace_collect(&trace, &timing);
	munit_assert_uint64(timing.first_receive_us, ==, 100001);
	munit_assert_uint64(timing.max_video_gap_us, ==, 90000);
	munit_assert_uint64(timing.max_media_gap_us, ==, 10000);
	munit_assert_uint64(timing.max_receive_wait_us, ==, 9500);

	// Audio ends a common silence before the next video packet arrives.
	chiaki_media_trace_record(&trace, &haptics, 120002, 10000);
	chiaki_media_trace_record(&trace, &audio, 180002, 40000);
	video.frame_index = 1;
	chiaki_media_trace_record(&trace, &video, 180102, 20);
	timing = (ChiakiVideoTiming){ .frame_index = 1, .first_packet_us = 180103 };
	chiaki_media_trace_collect(&trace, &timing);
	munit_assert_uint64(timing.max_video_gap_us, ==, 80100);
	munit_assert_uint64(timing.max_media_gap_us, ==, 80000);
	munit_assert_uint64(timing.max_receive_wait_us, ==, 40000);

	// Postponed first units have unknown receive time. A newer sample
	// cannot supply a replacement or leak across a ring collision.
	video.frame_index = 2;
	chiaki_media_trace_record(&trace, &video, 0, 0);
	chiaki_media_trace_record(&trace, &video, 200000, 20);
	timing = (ChiakiVideoTiming){ .frame_index = 2, .first_packet_us = 200001 };
	chiaki_media_trace_collect(&trace, &timing);
	munit_assert_uint64(timing.first_receive_us, ==, 0);
	munit_assert_uint64(timing.max_receive_wait_us, ==, 0);
	video.frame_index = 3;
	chiaki_media_trace_record(&trace, &video, 220000, 400);
	video.frame_index += CHIAKI_MEDIA_TRACE_CAPACITY;
	chiaki_media_trace_record(&trace, &video, 240000, 200);
	timing = (ChiakiVideoTiming){ .frame_index = 3, .first_packet_us = 240001 };
	chiaki_media_trace_collect(&trace, &timing);
	munit_assert_uint64(timing.first_receive_us, ==, 0);
	timing.frame_index = video.frame_index;
	chiaki_media_trace_collect(&trace, &timing);
	munit_assert_uint64(timing.first_receive_us, ==, 240000);
	munit_assert_uint64(timing.max_receive_wait_us, ==, 200);
	return MUNIT_OK;
}

static MunitResult test_av_reorder_burst(const MunitParameter params[], void *user)
{
	ChiakiReorderQueue queue;
	munit_assert_int(chiaki_reorder_queue_init_16(&queue, 6, 100), ==, CHIAKI_ERR_SUCCESS);
	int64_t wait;
	uint64_t skipped;
	TakionAVPacketEntry packets[4] = { 0 };
	for(int i = 0; i < 4; i++)
	{
		packets[i].arrival_us = 1000000 + 100 * i;
		chiaki_reorder_queue_push(&queue, 100 + 2 * i, &packets[i]);
		TakionAVPacketEntry *entry = takion_av_queue_pull(&queue, packets[i].arrival_us, &wait, &skipped);
		munit_assert_ptr_equal(entry, i == 0 ? &packets[i] : NULL);
		munit_assert_uint64(skipped, ==, 0);
	}
	// Three interleaved gaps expire 16 ms after each was first observed.
	for(int i = 1; i < 4; i++)
	{
		int64_t deadline = packets[i].arrival_us + TAKION_AV_REORDER_TIMEOUT_US;
		munit_assert_null(takion_av_queue_pull(&queue, deadline - 1, &wait, &skipped));
		munit_assert_int64(wait, ==, packets[i].arrival_us);
		munit_assert_ptr_equal(takion_av_queue_pull(&queue, deadline, &wait, &skipped), &packets[i]);
		munit_assert_uint64(skipped, ==, 1);
	}
	munit_assert_null(takion_av_queue_pull(&queue, 1016300, &wait, &skipped));
	munit_assert_int64(wait, ==, 0);
	munit_assert_uint64(queue.count, ==, 0);
	chiaki_reorder_queue_fini(&queue);
	return MUNIT_OK;
}

static MunitResult test_av_reorder_late_packet(const MunitParameter params[], void *user)
{
	ChiakiReorderQueue queue;
	munit_assert_int(chiaki_reorder_queue_init_16(&queue, 6, 101), ==, CHIAKI_ERR_SUCCESS);
	int64_t wait;
	uint64_t skipped;
	TakionAVPacketEntry first = { .arrival_us = 1000000 };
	TakionAVPacketEntry second = { .arrival_us = 1012000 };
	TakionAVPacketEntry late = { .arrival_us = 1027999 };
	chiaki_reorder_queue_push(&queue, 102, &first);
	chiaki_reorder_queue_push(&queue, 104, &second);
	munit_assert_ptr_equal(takion_av_queue_pull(&queue, 1016000, &wait, &skipped), &first);
	munit_assert_uint64(skipped, ==, 1);

	// A later gap still gets its own full window for out-of-order delivery.
	munit_assert_null(takion_av_queue_pull(&queue, late.arrival_us, &wait, &skipped));
	munit_assert_int64(wait, ==, second.arrival_us);
	chiaki_reorder_queue_push(&queue, 103, &late);
	munit_assert_ptr_equal(takion_av_queue_pull(&queue, late.arrival_us, &wait, &skipped), &late);
	munit_assert_uint64(skipped, ==, 0);
	munit_assert_ptr_equal(takion_av_queue_pull(&queue, late.arrival_us, &wait, &skipped), &second);
	munit_assert_uint64(skipped, ==, 0);
	munit_assert_int64(wait, ==, 0);
	chiaki_reorder_queue_fini(&queue);
	return MUNIT_OK;
}

static MunitResult test_av_packet_parse(const MunitParameter params[], void *user)
{
	uint8_t packet[] = {
			0x2, 0x0, 0x2d, 0x0, 0x5, 0x0, 0xc0, 0x1c, 0x1, 0x3, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
			0xe4, 0x10, 0x3, 0x67, 0x0, 0x29, 0xf3, 0x2f, 0x98, 0xf6, 0x99, 0x82, 0x83, 0x78, 0xdb, 0x29,
			0x43, 0xa9, 0xe5, 0x88, 0xf2, 0x11, 0x4, 0x20, 0xe6, 0x20, 0x96, 0xe9, 0x6, 0xee, 0xd, 0x27,
			0xa1, 0x83, 0x82, 0x88, 0xe6, 0x21, 0x49, 0x2, 0x75, 0x74, 0x32, 0x5b, 0xf6, 0xe9, 0xdc, 0x93,
			0xea, 0x31, 0x88, 0xd, 0x2b, 0x4b, 0x34, 0xf9, 0xec, 0x1b, 0x26, 0xcc, 0xbb, 0xbb, 0x81, 0xf2,
			0xd9, 0x2d, 0x8e, 0xa1, 0xb9, 0xe2, 0xb3, 0xca, 0xb2, 0x7d, 0xa3, 0x31, 0xf0, 0x42, 0xb7, 0xb6,
			0x1e, 0x8f, 0x6d, 0xa2, 0x70, 0x46, 0xfd, 0x7e, 0x9b, 0x60, 0x85, 0xb0, 0xed, 0x4f, 0x20, 0xb5,
			0x1, 0x71, 0xa9, 0xaa, 0x18, 0x6b, 0x2a, 0x90, 0xf3, 0xa7, 0x84, 0x36, 0xfd, 0x6d, 0x14, 0x83,
			0x68, 0xa3, 0x9b, 0x3a, 0xc8, 0xd4, 0x3a, 0x31, 0xa0, 0x9b, 0x61, 0xde, 0xa7, 0xed, 0x46, 0xb4,
			0xa3, 0xdf, 0x3f, 0x44, 0x8f, 0xad, 0x64, 0x9, 0xfc, 0x7a, 0xe7, 0x24, 0xf0, 0xd2, 0x42, 0xd3,
			0x57, 0x5a, 0x76, 0x0, 0xc5, 0xe0, 0x93, 0xa9, 0xf5, 0x32, 0x5d, 0xee, 0xf7, 0x9d
	};

	ChiakiKeyState key_state;
	chiaki_key_state_init(&key_state);

	ChiakiTakionAVPacket av_packet;

	ChiakiErrorCode err = chiaki_takion_v9_av_packet_parse(&av_packet, &key_state, packet, sizeof(packet));
	munit_assert_int(err, ==, CHIAKI_ERR_SUCCESS);

	munit_assert(av_packet.is_video);
	munit_assert_uint16(av_packet.packet_index, ==, 45);
	munit_assert_uint16(av_packet.frame_index, ==, 5);
	// TODO: uses_nalu_info_structs
	munit_assert_uint16(av_packet.unit_index, ==, 6);
	munit_assert_uint16(av_packet.units_in_frame_total, ==, 8);
	munit_assert_uint16(av_packet.units_in_frame_fec, ==, 1);
	munit_assert_uint32(av_packet.codec, ==, 3);
//	munit_assert_uint16(av_packet.word_at_0x18, ==, 871);
	munit_assert_uint8(av_packet.adaptive_stream_index, ==, 0);
//	munit_assert_uint8(av_packet.byte_at_0x2c, ==, 0);

	munit_assert_ptr_equal(av_packet.data, packet + 0x15);
	munit_assert_size(av_packet.data_size, ==, 0x99);

	return MUNIT_OK;
}


static MunitResult test_av_packet_parse_real_video(const MunitParameter params[], void *user)
{
#include "takion_av_packet_parse_real_video.inl"
	return MUNIT_OK;
}

static void random_seqnums(ChiakiSeqNum32 *nums, size_t count)
{
	for(size_t i=0; i<count; i++)
	{
		ChiakiSeqNum32 seqnum;
		retry:
		seqnum = munit_rand_uint32();
		for(size_t j=0; j<i; j++)
		{
			if(nums[j] == seqnum)
				goto retry;
		}
		nums[i] = seqnum;
	}
}

static bool check_send_buffer_contents(ChiakiTakionSendBuffer *send_buffer, const ChiakiSeqNum32 *nums_expected, size_t nums_expected_count)
{
	// nums_expected must be unique

	if(chiaki_mutex_lock(&send_buffer->mutex) != CHIAKI_ERR_SUCCESS)
		return false;

	if(send_buffer->packets_count != nums_expected_count)
		goto fail;

	for(size_t i=0; i<nums_expected_count; i++)
	{
		bool found = false;
		for(size_t j=0; j<send_buffer->packets_count; j++)
		{
			if(send_buffer->packets[j].seq_num == nums_expected[i])
			{
				found = true;
				break;
			}
		}
		if(!found)
			goto fail;
	}

	chiaki_mutex_unlock(&send_buffer->mutex);
	return true;
fail:
	chiaki_mutex_unlock(&send_buffer->mutex);
	return false;
}

static void seqnums_ack(ChiakiSeqNum32 *nums, size_t *nums_count, ChiakiSeqNum32 ack_num)
{
	// simulate ack of ack_num
	for(size_t i=0; i<*nums_count; i++)
	{
		if(nums[i] == ack_num || chiaki_seq_num_32_lt(nums[i], ack_num))
		{
			for(size_t j=i+1; j<*nums_count; j++)
				nums[j-1] = nums[j];
			(*nums_count)--;
			i--;
		}
	}
}

static MunitResult test_takion_send_buffer(const MunitParameter params[], void *user)
{
#define nums_count 0x30
	ChiakiTakionSendBuffer send_buffer;
	ChiakiErrorCode err = chiaki_takion_send_buffer_init(&send_buffer, NULL, nums_count);
	munit_assert_int(err, ==, CHIAKI_ERR_SUCCESS);
	send_buffer.log = get_test_log();

	ChiakiSeqNum32 nums_expected[nums_count + 1];
	random_seqnums(nums_expected, nums_count + 1);

	for(size_t i=0; i<nums_count; i++)
	{
		err = chiaki_takion_send_buffer_push(&send_buffer, nums_expected[i], malloc(8), 8);
		munit_assert_int(err, ==, CHIAKI_ERR_SUCCESS);
	}

	err = chiaki_takion_send_buffer_push(&send_buffer, nums_expected[nums_count], malloc(8), 8);
	munit_assert_int(err, ==, CHIAKI_ERR_OVERFLOW);

	size_t nums_count_cur = nums_count;
	while(nums_count_cur > 0)
	{
		ChiakiSeqNum32 ack_num = nums_expected[nums_count_cur - 1]
				+ munit_rand_int_range(-1, 1) * munit_rand_int_range(1, 32);
		chiaki_takion_send_buffer_ack(&send_buffer, ack_num, NULL, NULL); // TODO: test acked seqnums params
		seqnums_ack(nums_expected, &nums_count_cur, ack_num);
		bool correct = check_send_buffer_contents(&send_buffer, nums_expected, nums_count_cur);
		munit_assert(correct);
	}

	chiaki_takion_send_buffer_fini(&send_buffer);
	return MUNIT_OK;
#undef nums_count
}

static MunitResult test_takion_format_congestion(const MunitParameter params[], void *user)
{
	static const uint8_t handshake_key[] = { 0x54, 0x65, 0x4c, 0x34, 0x5c, 0xac, 0x56, 0xb8, 0xea, 0xe6, 0x15, 0x2a, 0xde, 0x1c, 0xe2, 0xe8 };
	static const uint8_t ecdh_secret[] = { 0x00, 0x34, 0xf8, 0x21, 0xc7, 0xd9, 0xde, 0xa9, 0xe9, 0x11, 0xca, 0x5a, 0xd6, 0x7d, 0x11, 0xce, 0x4f, 0x02, 0xb1, 0xce, 0x1e, 0xe7, 0xc3, 0x8d, 0x54, 0x39, 0xfa, 0x64, 0xe3, 0xdb, 0xd8, 0x0d };

	ChiakiGKCrypt gkcrypt;
	ChiakiErrorCode err = chiaki_gkcrypt_init(&gkcrypt, NULL, 0, 2, handshake_key, ecdh_secret, sizeof(ecdh_secret));
	if(err != CHIAKI_ERR_SUCCESS)
		return MUNIT_ERROR;

	ChiakiTakionCongestionPacket packet;
	packet.word_0 = 0x42;
	packet.received = 26;
	packet.lost = 10;

	const uint64_t key_pos = 0x1e5;

	uint8_t buf[CHIAKI_TAKION_CONGESTION_PACKET_SIZE];
	chiaki_takion_format_congestion(buf, &packet, key_pos);

	static const uint8_t buf_expected[] = { 0x05, 0x00, 0x42, 0x00, 0x1a, 0x00, 0x0a, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0xe5 };
	munit_assert_memory_equal(sizeof(buf), buf, buf_expected);

	err = chiaki_takion_packet_mac(&gkcrypt, buf, sizeof(buf), key_pos, NULL, NULL);
	if(err != CHIAKI_ERR_SUCCESS)
		return MUNIT_ERROR;

	static const uint8_t buf_expected_mac[] = { 0x05, 0x00, 0x42, 0x00, 0x1a, 0x00, 0x0a, 0x64, 0x8a, 0x7c, 0x74, 0x00, 0x00, 0x01, 0xe5 };
	munit_assert_memory_equal(sizeof(buf), buf, buf_expected_mac);

	chiaki_gkcrypt_fini(&gkcrypt);

	return MUNIT_OK;
}

#ifndef _WIN32
typedef struct takion_teardown_test_t
{
	ChiakiTakion takion;
	ChiakiMutex mutex;
	ChiakiCond cond;
	bool connected;
	bool disconnected;
	size_t video_count;
	uint16_t video_seq[5];
	uint8_t video_marker[5];
} TakionTeardownTest;

static void takion_teardown_test_cb(ChiakiTakionEvent *event, void *user)
{
	TakionTeardownTest *test = user;
	chiaki_mutex_lock(&test->mutex);
	if(event->type == CHIAKI_TAKION_EVENT_TYPE_CONNECTED)
		test->connected = true;
	else if(event->type == CHIAKI_TAKION_EVENT_TYPE_DISCONNECT)
		test->disconnected = true;
	else if(event->type == CHIAKI_TAKION_EVENT_TYPE_AV && event->av->is_video)
	{
		size_t i = test->video_count++;
		if(i < sizeof(test->video_marker) && event->av->data_size)
		{
			test->video_seq[i] = event->av->packet_index;
			test->video_marker[i] = event->av->data[event->av->data_size - 1];
		}
	}
	chiaki_cond_broadcast(&test->cond);
	chiaki_mutex_unlock(&test->mutex);
}

static bool takion_teardown_test_connected(void *user)
{
	return ((TakionTeardownTest *)user)->connected;
}

static bool takion_teardown_test_disconnected(void *user)
{
	return ((TakionTeardownTest *)user)->disconnected;
}

static void takion_test_write_header(uint8_t *buf, uint32_t tag, uint8_t chunk_type, size_t payload_size)
{
	memset(buf, 0, 1 + 0x10);
	buf[0] = 0; // control packet
	*((chiaki_unaligned_uint32_t *)(buf + 1)) = htonl(tag);
	buf[1 + 0xc] = chunk_type;
	*((chiaki_unaligned_uint16_t *)(buf + 1 + 0xe)) = htons((uint16_t)(payload_size + 4));
}
#endif

static MunitResult test_takion_send_after_receive_error(const MunitParameter params[], void *user)
{
#ifdef _WIN32
	return MUNIT_SKIP;
#else
	// Fake console: a UDP socket on localhost that completes the Takion handshake
	int peer = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	munit_assert_int(peer, >=, 0);
	struct timeval tv = { .tv_sec = 5, .tv_usec = 0 };
	setsockopt(peer, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	struct sockaddr_in peer_addr = { 0 };
	peer_addr.sin_family = AF_INET;
	peer_addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	munit_assert_int(bind(peer, (struct sockaddr *)&peer_addr, sizeof(peer_addr)), ==, 0);
	socklen_t peer_addr_len = sizeof(peer_addr);
	munit_assert_int(getsockname(peer, (struct sockaddr *)&peer_addr, &peer_addr_len), ==, 0);

	TakionTeardownTest test = { 0 };
	munit_assert_int(chiaki_mutex_init(&test.mutex, false), ==, CHIAKI_ERR_SUCCESS);
	munit_assert_int(chiaki_cond_init(&test.cond), ==, CHIAKI_ERR_SUCCESS);

	ChiakiTakionConnectInfo info = { 0 };
	info.log = get_test_log();
	info.sa = (struct sockaddr *)&peer_addr;
	info.sa_len = sizeof(peer_addr);
	info.cb = takion_teardown_test_cb;
	info.cb_user = &test;
	info.enable_crypt = false;
	info.protocol_version = 12;
	info.close_socket = false; // the caller owns the socket (like Senkusha on a PSN connection), so later sends reach the send buffer
	munit_assert_int(chiaki_takion_connect(&test.takion, &info, NULL), ==, CHIAKI_ERR_SUCCESS);

#if defined(__APPLE__) && TARGET_OS_OSX
	// The receive socket must retain at least the system's initial capacity.
	int initial = 0, actual = 0;
	socklen_t optlen = sizeof(initial);
	munit_assert_int(getsockopt(peer, SOL_SOCKET, SO_RCVBUF, &initial, &optlen), ==, 0);
	optlen = sizeof(actual);
	munit_assert_int(getsockopt(test.takion.sock, SOL_SOCKET, SO_RCVBUF, &actual, &optlen), ==, 0);
	munit_assert_int(actual, >=, initial);
#endif

	uint8_t buf[0x100];
	struct sockaddr_in client_addr;
	socklen_t client_addr_len = sizeof(client_addr);
	ssize_t r = recvfrom(peer, buf, sizeof(buf), 0, (struct sockaddr *)&client_addr, &client_addr_len);
	munit_assert_int(r, ==, 1 + 0x10 + 0x10); // INIT
	uint32_t tag_local = ntohl(*((chiaki_unaligned_uint32_t *)(buf + 1 + 0x10)));

	uint8_t init_ack[1 + 0x10 + 0x10 + 0x20] = { 0 };
	takion_test_write_header(init_ack, tag_local, 2, 0x10 + 0x20);
	uint8_t *pl = init_ack + 1 + 0x10;
	*((chiaki_unaligned_uint32_t *)(pl + 0)) = htonl(0x1337);
	*((chiaki_unaligned_uint32_t *)(pl + 4)) = htonl(0x19000);
	*((chiaki_unaligned_uint16_t *)(pl + 8)) = htons(0x64);
	*((chiaki_unaligned_uint16_t *)(pl + 0xa)) = htons(0x64);
	*((chiaki_unaligned_uint32_t *)(pl + 0xc)) = htonl(0x1337);
	munit_assert_int(sendto(peer, init_ack, sizeof(init_ack), 0, (struct sockaddr *)&client_addr, client_addr_len), ==, sizeof(init_ack));

	r = recvfrom(peer, buf, sizeof(buf), 0, NULL, NULL);
	munit_assert_int(r, ==, 1 + 0x10 + 0x20); // COOKIE

	uint8_t cookie_ack[1 + 0x10];
	takion_test_write_header(cookie_ack, tag_local, 0xb, 0);
	munit_assert_int(sendto(peer, cookie_ack, sizeof(cookie_ack), 0, (struct sockaddr *)&client_addr, client_addr_len), ==, sizeof(cookie_ack));

	chiaki_mutex_lock(&test.mutex);
	munit_assert_int(chiaki_cond_timedwait_pred(&test.cond, &test.mutex, 5000, takion_teardown_test_connected, &test), ==, CHIAKI_ERR_SUCCESS);
	chiaki_mutex_unlock(&test.mutex);

	// Exercise the actual receive loop across wrap, a duplicate and a
	// short datagram. Each callback must see only its own payload.
	const uint16_t sequences[] = { 65534, 65535, 0, 0, 1, 2 };
	uint8_t short_data[1 + 0x10];
	takion_test_write_header(short_data, tag_local, 0, 0);
	munit_assert_int(sendto(peer, short_data, sizeof(short_data), 0, (struct sockaddr *)&client_addr, client_addr_len), ==, sizeof(short_data));
	uint8_t media[1 + CHIAKI_TAKION_V12_AV_HEADER_SIZE_VIDEO + 1] = { 2 };
	munit_assert_int(sendto(peer, media, 2, 0, (struct sockaddr *)&client_addr, client_addr_len), ==, 2);
	for(size_t i = 0; i < sizeof(sequences) / sizeof(sequences[0]); i++)
	{
		media[1] = (uint8_t)(sequences[i] >> 8);
		media[2] = (uint8_t)sequences[i];
		media[sizeof(media) - 1] = (uint8_t)(i + 1);
		munit_assert_int(sendto(peer, media, sizeof(media), 0, (struct sockaddr *)&client_addr, client_addr_len), ==, sizeof(media));
	}

	// An empty datagram makes recv() return 0, so the Takion receive loop ends with an error
	munit_assert_int(sendto(peer, buf, 0, 0, (struct sockaddr *)&client_addr, client_addr_len), ==, 0);

	chiaki_mutex_lock(&test.mutex);
	munit_assert_int(chiaki_cond_timedwait_pred(&test.cond, &test.mutex, 5000, takion_teardown_test_disconnected, &test), ==, CHIAKI_ERR_SUCCESS);
	chiaki_mutex_unlock(&test.mutex);

	// The send buffer has been finalized now, but the socket is still open
	uint8_t msg[8] = { 0 };
	ChiakiErrorCode err = chiaki_takion_send_message_data(&test.takion, 1, 1, msg, sizeof(msg), NULL);

	chiaki_takion_close(&test.takion);
	CHIAKI_SOCKET_CLOSE(test.takion.sock);
	CHIAKI_SOCKET_CLOSE(peer);
	chiaki_cond_fini(&test.cond);
	chiaki_mutex_fini(&test.mutex);

	const uint16_t expected_seq[] = { 65534, 65535, 0, 1, 2 };
	const uint8_t expected_marker[] = { 1, 2, 3, 5, 6 };
	munit_assert_size(test.video_count, ==, sizeof(expected_marker));
	munit_assert_memory_equal(sizeof(expected_seq), test.video_seq, expected_seq);
	munit_assert_memory_equal(sizeof(expected_marker), test.video_marker, expected_marker);
	munit_assert_int(err, ==, CHIAKI_ERR_DISCONNECTED);
	return MUNIT_OK;
#endif
}

static MunitResult test_av_packet_parse_v20(const MunitParameter params[], void *user)
{
	// Same as v12, but with 8 bytes after the type byte
	uint8_t v12[1 + CHIAKI_TAKION_V12_AV_HEADER_SIZE_VIDEO + 5] = { 0x2, 0x0, 0x2d, 0x0, 0x5, 0x0, 0xc0, 0x1c, 0x1, 0x3, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0xe4, 0x10 };
	uint8_t v20[sizeof(v12) + CHIAKI_TAKION_EXT_HEADER_SIZE];
	memset(v20, 0xaa, sizeof(v20));
	v20[0] = v12[0];
	memcpy(v20 + 1 + CHIAKI_TAKION_EXT_HEADER_SIZE, v12 + 1, sizeof(v12) - 1);

	ChiakiTakionAVPacket a, b;
	ChiakiKeyState key_state;
	chiaki_key_state_init(&key_state);
	munit_assert_int(chiaki_takion_v12_av_packet_parse(&a, &key_state, v12, sizeof(v12)), ==, CHIAKI_ERR_SUCCESS);
	chiaki_key_state_init(&key_state);
	munit_assert_int(chiaki_takion_v20_av_packet_parse(&b, &key_state, v20, sizeof(v20)), ==, CHIAKI_ERR_SUCCESS);
	munit_assert_ptr_equal(b.data, v20 + (a.data - v12) + CHIAKI_TAKION_EXT_HEADER_SIZE);
	b.data = a.data;
	munit_assert_memory_equal(sizeof(a), &a, &b);
	for(size_t size = 0; size <= 1 + CHIAKI_TAKION_EXT_HEADER_SIZE + CHIAKI_TAKION_V12_AV_HEADER_SIZE_VIDEO; size++)
		munit_assert_int(chiaki_takion_v20_av_packet_parse(&b, &key_state, v20, size), ==, CHIAKI_ERR_BUF_TOO_SMALL);

	// Audio: total units less one, mode and FEC units, data size, expected v12 units field (0 = rejected)
	static const struct { uint8_t total_less_one; uint16_t mode_fec; size_t size; uint16_t expected; } audio[] = {
		{ 2, 0x2002, 240, 0x5021 }, // 1 source + 2 FEC units of 80 bytes
		{ 2, 0x5021, 240, 0x5021 }, // other modes keep the v12 layout
		{ 2, 0x2003, 240, 0 }, // no source units
		{ 0x10, 0x2000, 17, 0 }, // too many source units
		{ 0x11, 0x2010, 18, 0 }, // too many FEC units
		{ 0, 0x2000, 0x100, 0 }, // unit too big
		{ 2, 0x1002, 80, 0 }, // one unit per packet (multichannel)
	};
	for(size_t i = 0; i < sizeof(audio) / sizeof(audio[0]); i++)
	{
		uint8_t buf[1 + CHIAKI_TAKION_EXT_HEADER_SIZE + CHIAKI_TAKION_V12_AV_HEADER_SIZE_AUDIO + 0x100] = { 3 };
		uint8_t *av = buf + 1 + CHIAKI_TAKION_EXT_HEADER_SIZE;
		av[5] = audio[i].total_less_one;
		av[6] = (uint8_t)(audio[i].mode_fec >> 8);
		av[7] = (uint8_t)audio[i].mode_fec;
		av[0x12] = 0x22;
		ChiakiErrorCode err = chiaki_takion_v20_av_packet_parse(&b, &key_state, buf, (size_t)(av - buf) + CHIAKI_TAKION_V12_AV_HEADER_SIZE_AUDIO + audio[i].size);
		munit_assert_int(err, ==, audio[i].expected ? CHIAKI_ERR_SUCCESS : CHIAKI_ERR_INVALID_DATA);
		if(!audio[i].expected)
			continue;
		munit_assert_uint16(b.units_in_frame_fec, ==, audio[i].expected);
		munit_assert_size(b.data_size, ==, audio[i].size);
		munit_assert(b.is_haptics);
	}
	return MUNIT_OK;
}

#ifndef _WIN32
typedef struct
{
	ChiakiSession session;
	chiaki_socket_t sock;
	ChiakiErrorCode err;
	ChiakiMutex mutex;
	ChiakiCond cond;
	size_t frames;
	uint8_t frame[80];
} NegotiationTest;

static void *negotiation_test_client(void *user)
{
	NegotiationTest *test = user;
	test->err = chiaki_stream_connection_run(&test->session.stream_connection, &test->sock);
	return NULL;
}

static void negotiation_test_frame_cb(uint8_t *buf, size_t buf_size, void *user)
{
	NegotiationTest *test = user;
	munit_assert_size(buf_size, ==, sizeof(test->frame));
	chiaki_mutex_lock(&test->mutex);
	memcpy(test->frame, buf, buf_size);
	test->frames++;
	chiaki_cond_signal(&test->cond);
	chiaki_mutex_unlock(&test->mutex);
}

static bool negotiation_test_has_frame(void *user)
{
	return ((NegotiationTest *)user)->frames > 0;
}

static void console_send_message(int peer, uint32_t tag, uint32_t seq_num, tkproto_TakionMessage *msg)
{
	uint8_t buf[1 + 0x10 + 9 + 0x200] = { 0 };
	pb_ostream_t stream = pb_ostream_from_buffer(buf + 1 + 0x10 + 9, 0x200);
	munit_assert(pb_encode(&stream, tkproto_TakionMessage_fields, msg));
	takion_test_write_header(buf, tag, 0, 9 + stream.bytes_written);
	buf[1 + 0xd] = 1;
	*((chiaki_unaligned_uint32_t *)(buf + 1 + 0x10)) = htonl(seq_num);
	size_t size = 1 + 0x10 + 9 + stream.bytes_written;
	munit_assert_int(send(peer, buf, size, 0), ==, size);
}

// Next new data message, ignoring resends and other packets
static void console_recv_message(int peer, uint32_t *seq_num, tkproto_TakionMessage *msg)
{
	uint8_t buf[0x1000];
	while(true)
	{
		ssize_t r = recv(peer, buf, sizeof(buf), 0);
		munit_assert_int(r, >, 0);
		if(buf[0] != 0 || r < 1 + 0x10 + 9 || buf[1 + 0xc] != 0 || ntohl(*((chiaki_unaligned_uint32_t *)(buf + 1 + 0x10))) != *seq_num)
			continue;
		(*seq_num)++;
		pb_istream_t stream = pb_istream_from_buffer(buf + 1 + 0x10 + 9, (size_t)r - (1 + 0x10 + 9));
		munit_assert(pb_decode(&stream, tkproto_TakionMessage_fields, msg));
		return;
	}
}

static bool decode_offered_version(pb_istream_t *stream, const pb_field_t *field, void **arg)
{
	uint64_t version;
	if(!pb_decode_varint(stream, &version))
		return false;
	*(uint32_t *)*arg = *(uint32_t *)*arg * 100 + (uint32_t)version;
	return true;
}

/**
 * Fake console that runs a stream connection up to encrypted packets in both directions.
 * @param answer Takion version to answer the version request with, 0 to ignore it
 */
static void negotiation_test_run(uint32_t answer)
{
	const uint32_t version = answer == 20 ? 20 : 12;
	const size_t ext = answer == 20 ? CHIAKI_TAKION_EXT_HEADER_SIZE : 0;

	int socks[2];
	struct sockaddr_in addrs[2] = { 0 };
	for(int i = 0; i < 2; i++)
	{
		socks[i] = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
		munit_assert_int(socks[i], >=, 0);
		struct timeval tv = { .tv_sec = 5, .tv_usec = 0 };
		setsockopt(socks[i], SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
		addrs[i].sin_family = AF_INET;
		addrs[i].sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		munit_assert_int(bind(socks[i], (struct sockaddr *)&addrs[i], sizeof(addrs[i])), ==, 0);
		socklen_t len = sizeof(addrs[i]);
		munit_assert_int(getsockname(socks[i], (struct sockaddr *)&addrs[i], &len), ==, 0);
	}
	munit_assert_int(connect(socks[0], (struct sockaddr *)&addrs[1], sizeof(addrs[1])), ==, 0);
	munit_assert_int(connect(socks[1], (struct sockaddr *)&addrs[0], sizeof(addrs[0])), ==, 0);
	int peer = socks[0];

	NegotiationTest *test = calloc(1, sizeof(*test));
	munit_assert_not_null(test);
	ChiakiSession *session = &test->session;
	test->sock = socks[1];
	munit_assert_int(chiaki_mutex_init(&test->mutex, false), ==, CHIAKI_ERR_SUCCESS);
	munit_assert_int(chiaki_cond_init(&test->cond), ==, CHIAKI_ERR_SUCCESS);
	session->log = get_test_log();
	session->target = CHIAKI_TARGET_PS5_1;
	session->mtu_in = session->mtu_out = 4000; // BIG in a single packet
	session->haptics_sink.frame_cb = negotiation_test_frame_cb;
	session->haptics_sink.user = test;
	memset(session->handshake_key, 0x42, sizeof(session->handshake_key));
	munit_assert_int(chiaki_ecdh_init(&session->ecdh), ==, CHIAKI_ERR_SUCCESS);
	munit_assert_int(chiaki_stream_connection_init(&session->stream_connection, session, 1.0), ==, CHIAKI_ERR_SUCCESS);
	ChiakiThread thread;
	munit_assert_int(chiaki_thread_create(&thread, negotiation_test_client, test), ==, CHIAKI_ERR_SUCCESS);

	// Takion handshake
	uint8_t buf[0x1000];
	munit_assert_int(recv(peer, buf, sizeof(buf), 0), ==, 1 + 0x10 + 0x10);
	uint32_t tag = ntohl(*((chiaki_unaligned_uint32_t *)(buf + 1 + 0x10)));
	uint32_t seq_num = tag;
	uint8_t init_ack[1 + 0x10 + 0x10 + 0x20] = { 0 };
	takion_test_write_header(init_ack, tag, 2, 0x10 + 0x20);
	*((chiaki_unaligned_uint32_t *)(init_ack + 0x11)) = htonl(0x1337);
	*((chiaki_unaligned_uint32_t *)(init_ack + 0x19)) = htonl(0x00640064);
	munit_assert_int(send(peer, init_ack, sizeof(init_ack), 0), ==, sizeof(init_ack));
	munit_assert_int(recv(peer, buf, sizeof(buf), 0), ==, 1 + 0x10 + 0x20);
	takion_test_write_header(buf, tag, 0xb, 0);
	munit_assert_int(send(peer, buf, 1 + 0x10, 0), ==, 1 + 0x10);

	// Version request
	tkproto_TakionMessage msg = { 0 };
	uint32_t offered = 0;
	msg.takion_protocol_request.supported_takion_versions.arg = &offered;
	msg.takion_protocol_request.supported_takion_versions.funcs.decode = decode_offered_version;
	console_recv_message(peer, &seq_num, &msg);
	munit_assert_int(msg.type, ==, tkproto_TakionMessage_PayloadType_TAKIONPROTOCOLREQUEST);
	munit_assert_uint32(offered, ==, 1220);
	uint32_t seq_num_console = 0x1337;
	if(answer)
	{
		msg = (tkproto_TakionMessage){ 0 };
		msg.type = tkproto_TakionMessage_PayloadType_TAKIONPROTOCOLREQUESTACK;
		msg.has_takion_protocol_request_ack = true;
		msg.takion_protocol_request_ack.has_takion_protocol_version = true;
		msg.takion_protocol_request_ack.takion_protocol_version = answer;
		console_send_message(peer, tag, seq_num_console++, &msg);
	}

	// BIG
	uint8_t client_key[160], client_sig[32];
	ChiakiPBDecodeBuf client_key_buf = { sizeof(client_key), 0, client_key };
	ChiakiPBDecodeBuf client_sig_buf = { sizeof(client_sig), 0, client_sig };
	msg = (tkproto_TakionMessage){ 0 };
	msg.big_payload.ecdh_pub_key.arg = &client_key_buf;
	msg.big_payload.ecdh_pub_key.funcs.decode = chiaki_pb_decode_buf;
	msg.big_payload.ecdh_sig.arg = &client_sig_buf;
	msg.big_payload.ecdh_sig.funcs.decode = chiaki_pb_decode_buf;
	console_recv_message(peer, &seq_num, &msg);
	munit_assert_int(msg.type, ==, tkproto_TakionMessage_PayloadType_BIG);
	munit_assert_uint32(msg.big_payload.client_version, ==, version);
	munit_assert_size(client_key_buf.size, ==, version == 20 ? 133 : 65);

	// BANG
	ChiakiECDH ecdh;
	munit_assert_int(version == 20 ? chiaki_ecdh_init_p521(&ecdh) : chiaki_ecdh_init(&ecdh), ==, CHIAKI_ERR_SUCCESS);
	uint8_t key[160], sig[32], secret[CHIAKI_ECDH_SECRET_SIZE_P521];
	ChiakiPBBuf key_buf = { sizeof(key), key };
	ChiakiPBBuf sig_buf = { sizeof(sig), sig };
	munit_assert_int(chiaki_ecdh_get_local_pub_key(&ecdh, key, &key_buf.size, session->handshake_key, sig, &sig_buf.size), ==, CHIAKI_ERR_SUCCESS);
	munit_assert_int(chiaki_ecdh_derive_secret(&ecdh, secret, client_key, client_key_buf.size, session->handshake_key, client_sig, client_sig_buf.size), ==, CHIAKI_ERR_SUCCESS);
	ChiakiGKCrypt from_client, to_client;
	munit_assert_int(chiaki_gkcrypt_init(&from_client, NULL, 0, 2, session->handshake_key, secret, ecdh.secret_size), ==, CHIAKI_ERR_SUCCESS);
	munit_assert_int(chiaki_gkcrypt_init(&to_client, NULL, 0, 3, session->handshake_key, secret, ecdh.secret_size), ==, CHIAKI_ERR_SUCCESS);
	msg = (tkproto_TakionMessage){ 0 };
	msg.type = tkproto_TakionMessage_PayloadType_BANG;
	msg.has_bang_payload = true;
	msg.bang_payload.encrypted_key_accepted = true;
	msg.bang_payload.version_accepted = true;
	msg.bang_payload.session_key.arg = "";
	msg.bang_payload.session_key.funcs.encode = chiaki_pb_encode_string;
	msg.bang_payload.ecdh_pub_key.arg = &key_buf;
	msg.bang_payload.ecdh_pub_key.funcs.encode = chiaki_pb_encode_buf;
	msg.bang_payload.ecdh_sig.arg = &sig_buf;
	msg.bang_payload.ecdh_sig.funcs.encode = chiaki_pb_encode_buf;
	console_send_message(peer, tag, seq_num_console++, &msg);

	// Encrypted haptics to the client: 1 source and 2 FEC units of 80 bytes
	uint8_t media[1 + CHIAKI_TAKION_EXT_HEADER_SIZE + CHIAKI_TAKION_V12_AV_HEADER_SIZE_AUDIO + 240] = { 3 };
	const size_t media_size = sizeof(media) - CHIAKI_TAKION_EXT_HEADER_SIZE + ext;
	const uint64_t key_pos = 0x100;
	uint8_t *av = media + 1 + ext;
	av[3] = 5; // frame index
	*((chiaki_unaligned_uint32_t *)(av + 4)) = htonl(ext ? 0x22002 : 0x25021);
	av[8] = 5; // codec
	*((chiaki_unaligned_uint32_t *)(av + 0xd)) = htonl((uint32_t)key_pos);
	av[0x12] = ext ? 0x22 : 0x02;
	memset(av + 0x13, 0xab, 240);
	munit_assert_int(chiaki_gkcrypt_encrypt(&to_client, key_pos + CHIAKI_GKCRYPT_BLOCK_SIZE, av + 0x13, 240), ==, CHIAKI_ERR_SUCCESS);
	munit_assert_int(chiaki_gkcrypt_gmac(&to_client, key_pos, media, media_size, av + 9), ==, CHIAKI_ERR_SUCCESS);
	munit_assert_int(send(peer, media, media_size, 0), ==, media_size);

	chiaki_mutex_lock(&test->mutex);
	munit_assert_int(chiaki_cond_timedwait_pred(&test->cond, &test->mutex, 5000, negotiation_test_has_frame, test), ==, CHIAKI_ERR_SUCCESS);
	chiaki_mutex_unlock(&test->mutex);
	uint8_t frame_expected[sizeof(test->frame)];
	memset(frame_expected, 0xab, sizeof(frame_expected));
	munit_assert_memory_equal(sizeof(frame_expected), test->frame, frame_expected);

	// Encrypted packets from the client, one of each type that gets the extended header
	ChiakiTakion *takion = &session->stream_connection.takion;
	ChiakiFeedbackState state = { 0 };
	state.left_x = 0x1234;
	uint8_t history[] = { 1, 2, 3, 4 };
	uint8_t mic[20 + 120 + CHIAKI_TAKION_EXT_HEADER_SIZE] = { 3 };
	memset(mic + 20, 0xcd, 120);
	ChiakiTakionCongestionPacket congestion = { .received = 7 };
	munit_assert_int(chiaki_takion_send_feedback_state(takion, 0, &state), ==, CHIAKI_ERR_SUCCESS);
	munit_assert_int(chiaki_takion_send_feedback_history(takion, 0, 1, history, sizeof(history)), ==, CHIAKI_ERR_SUCCESS);
	munit_assert_int(chiaki_takion_send_mic_packet(takion, mic, 20 + 120, true), ==, CHIAKI_ERR_SUCCESS);
	munit_assert_int(chiaki_takion_send_congestion(takion, &congestion), ==, CHIAKI_ERR_SUCCESS);

	uint8_t state_expected[CHIAKI_FEEDBACK_STATE_BUF_SIZE_V12];
	chiaki_feedback_state_format_v12(state_expected, &state);
	uint8_t mic_expected[120];
	memset(mic_expected, 0xcd, sizeof(mic_expected));
	static const uint8_t congestion_expected[] = { 0, 0, 0, 7, 0, 0 };
	const struct { uint8_t type; size_t mac, key_pos, data; const uint8_t *expected; size_t expected_size; } packets[] = {
		{ 6, 8, 4, 0xc, state_expected, sizeof(state_expected) },
		{ 1, 8, 4, 0xc, history, sizeof(history) },
		{ 3, 0xa, 0xe, 20, mic_expected, sizeof(mic_expected) },
		{ 5, 7, 0xb, 0, congestion_expected, sizeof(congestion_expected) },
	};
	uint32_t counter = 0;
	bool have_counter = false;
	for(size_t i = 0; i < sizeof(packets) / sizeof(packets[0]);)
	{
		ssize_t r = recv(peer, buf, sizeof(buf), 0);
		munit_assert_int(r, >, 0);
		if(buf[0] == 0)
			continue;
		if(ext)
		{
			uint32_t c = ntohl(*((chiaki_unaligned_uint32_t *)(buf + 5)));
			if(have_counter)
				munit_assert_uint32(c, ==, counter + 1);
			counter = c;
			have_counter = true;
			munit_assert_uint32(ntohl(*((chiaki_unaligned_uint32_t *)(buf + 1))), <, 10000000);
		}
		// Congestion control also sends its own packets
		if(buf[0] != packets[i].type || (buf[0] == 5 && memcmp(buf + 1 + ext, congestion_expected, sizeof(congestion_expected)) != 0))
			continue;
		uint8_t mac[CHIAKI_GKCRYPT_GMAC_SIZE], mac_expected[CHIAKI_GKCRYPT_GMAC_SIZE];
		memcpy(mac, buf + packets[i].mac + ext, sizeof(mac));
		memset(buf + packets[i].mac + ext, 0, sizeof(mac));
		uint32_t pos = ntohl(*((chiaki_unaligned_uint32_t *)(buf + packets[i].key_pos + ext)));
		if(buf[0] == 5)
			memset(buf + packets[i].key_pos + ext, 0, 4);
		munit_assert_int(chiaki_gkcrypt_gmac(&from_client, pos, buf, (size_t)r, mac_expected), ==, CHIAKI_ERR_SUCCESS);
		munit_assert_memory_equal(sizeof(mac), mac, mac_expected);
		if(packets[i].data)
		{
			munit_assert_int(r, ==, packets[i].data + ext + packets[i].expected_size);
			munit_assert_int(chiaki_gkcrypt_decrypt(&from_client, pos + CHIAKI_GKCRYPT_BLOCK_SIZE, buf + packets[i].data + ext, packets[i].expected_size), ==, CHIAKI_ERR_SUCCESS);
			munit_assert_memory_equal(packets[i].expected_size, buf + packets[i].data + ext, packets[i].expected);
		}
		else
			munit_assert_int(r, ==, CHIAKI_TAKION_CONGESTION_PACKET_SIZE + ext);
		i++;
	}

	munit_assert_int(chiaki_stream_connection_stop(&session->stream_connection), ==, CHIAKI_ERR_SUCCESS);
	chiaki_thread_join(&thread, NULL);
	munit_assert_int(test->err, ==, CHIAKI_ERR_CANCELED);
	munit_assert_size(test->frames, ==, 1);
	chiaki_stream_connection_fini(&session->stream_connection);
	chiaki_ecdh_fini(&session->ecdh);
	chiaki_ecdh_fini(&ecdh);
	chiaki_gkcrypt_fini(&from_client);
	chiaki_gkcrypt_fini(&to_client);
	chiaki_cond_fini(&test->cond);
	chiaki_mutex_fini(&test->mutex);
	CHIAKI_SOCKET_CLOSE(peer);
	free(test);
}
#endif

static MunitResult test_takion_negotiation(const MunitParameter params[], void *user)
{
#if defined(_WIN32) || defined(CHIAKI_LIB_ENABLE_MBEDTLS)
	return MUNIT_SKIP;
#else
	negotiation_test_run((uint32_t)atoi(munit_parameters_get(params, "answer")));
	return MUNIT_OK;
#endif
}

static char *negotiation_answers[] = { "20", "12", "0", NULL };
static MunitParameterEnum negotiation_params[] = { { "answer", negotiation_answers }, { NULL, NULL } };

MunitTest tests_takion[] = {
	{
		"/av_packet_parse_v20",
		test_av_packet_parse_v20,
		NULL, NULL, MUNIT_TEST_OPTION_NONE, NULL
	},
	{
		"/negotiation",
		test_takion_negotiation,
		NULL, NULL, MUNIT_TEST_OPTION_NONE, negotiation_params
	},
	{
		"/unit_capture",
		test_unit_capture,
		NULL, NULL, MUNIT_TEST_OPTION_NONE, NULL
	},
	{
		"/media_trace",
		test_media_trace,
		NULL, NULL, MUNIT_TEST_OPTION_NONE, NULL
	},
	{
		"/av_reorder_burst",
		test_av_reorder_burst,
		NULL,
		NULL,
		MUNIT_TEST_OPTION_NONE,
		NULL
	},
	{
		"/av_reorder_late_packet",
		test_av_reorder_late_packet,
		NULL,
		NULL,
		MUNIT_TEST_OPTION_NONE,
		NULL
	},
	{
		"/av_packet_parse",
		test_av_packet_parse,
		NULL,
		NULL,
		MUNIT_TEST_OPTION_NONE,
		NULL
	},
	{
		"/av_packet_parse_real_video",
		test_av_packet_parse_real_video,
		NULL,
		NULL,
		MUNIT_TEST_OPTION_NONE,
		NULL
	},
	{
		"/send_buffer",
		test_takion_send_buffer,
		NULL,
		NULL,
		MUNIT_TEST_OPTION_NONE,
		NULL
	},
	{
		"/send_after_receive_error",
		test_takion_send_after_receive_error,
		NULL,
		NULL,
		MUNIT_TEST_OPTION_NONE,
		NULL
	},
	{
		"/format_congestion",
		test_takion_format_congestion,
		NULL,
		NULL,
		MUNIT_TEST_OPTION_NONE,
		NULL
	},
	{ NULL, NULL, NULL, NULL, MUNIT_TEST_OPTION_NONE, NULL }
};
