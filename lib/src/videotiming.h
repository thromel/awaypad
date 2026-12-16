// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#ifndef CHIAKI_PRIVATE_VIDEOTIMING_H
#define CHIAKI_PRIVATE_VIDEOTIMING_H

#include <chiaki/session.h>
#include <chiaki/video.h>

// All packet state lives on the Takion thread. The ring stores only timing
// metadata. Match the full wire index so collisions leave timing unavailable
// instead of attributing a later packet to an older frame.
#define CHIAKI_MEDIA_TRACE_CAPACITY 64

typedef struct chiaki_media_frame_t
{
	uint64_t first_receive_us;
	uint64_t max_video_gap_us;
	uint64_t max_media_gap_us;
	uint64_t max_receive_wait_us;
	uint16_t index;
	bool valid;
} ChiakiMediaFrame;

typedef struct chiaki_media_trace_t
{
	uint64_t last_video_us;
	uint64_t last_media_us;
	uint64_t pending_media_gap_us;
	uint64_t pending_wait_us;
	ChiakiVideoUnitTimingCb unit_cb;
	void *unit_user;
	uint64_t unit_origin_us;
	uint16_t first_packet, first_frame;
	ChiakiMediaFrame frames[CHIAKI_MEDIA_TRACE_CAPACITY];
} ChiakiMediaTrace;

static inline void chiaki_media_trace_max(uint64_t *value, uint64_t sample)
{
	if(sample > *value)
		*value = sample;
}

static inline void chiaki_media_trace_unit(ChiakiMediaTrace *trace, const ChiakiTakionAVPacket *packet, uint64_t received_us)
{
	if(!trace->unit_origin_us && !received_us)
		return;
	// A hole in our own trace would look like packet loss in the replay.
	if(!received_us || received_us < trace->last_video_us
			|| packet->unit_index >= packet->units_in_frame_total
			|| packet->units_in_frame_fec >= packet->units_in_frame_total)
	{
		trace->unit_cb = NULL;
		return;
	}
	if(!trace->unit_origin_us)
	{
		trace->unit_origin_us = received_us;
		trace->first_packet = packet->packet_index;
		trace->first_frame = packet->frame_index;
	}
	const ChiakiVideoUnitTiming row = {
		.elapsed_us = received_us - trace->unit_origin_us,
		.packet = (uint16_t)(packet->packet_index - trace->first_packet),
		.frame = (uint16_t)(packet->frame_index - trace->first_frame),
		.unit = packet->unit_index,
		.total = packet->units_in_frame_total,
		.fec = packet->units_in_frame_fec,
	};
	if(!trace->unit_cb(&row, trace->unit_user))
		trace->unit_cb = NULL;
}

// An audio packet may end a long silence before video resumes. Carry the
// maximum across that audio segment through the next video packet.
static inline void chiaki_media_trace_record(ChiakiMediaTrace *trace, const ChiakiTakionAVPacket *packet,
		uint64_t received_us, uint64_t wait_us)
{
	if(!trace || packet->is_haptics)
		return;
	if(trace->last_media_us && received_us >= trace->last_media_us)
		chiaki_media_trace_max(&trace->pending_media_gap_us, received_us - trace->last_media_us);
	trace->last_media_us = received_us;
	chiaki_media_trace_max(&trace->pending_wait_us, wait_us);
	if(!packet->is_video)
		return;

	if(trace->unit_cb)
		chiaki_media_trace_unit(trace, packet, received_us);

	ChiakiMediaFrame *frame = &trace->frames[packet->frame_index % CHIAKI_MEDIA_TRACE_CAPACITY];
	// Postponed packets have no timestamp. Keep the entire frame unknown
	// even when its remaining units arrive with known times.
	if(!frame->valid || frame->index != packet->frame_index || !received_us)
		*frame = (ChiakiMediaFrame){ .index = packet->frame_index, .valid = true, .first_receive_us = received_us };
	if(trace->last_video_us && received_us >= trace->last_video_us)
		chiaki_media_trace_max(&frame->max_video_gap_us, received_us - trace->last_video_us);
	chiaki_media_trace_max(&frame->max_media_gap_us, trace->pending_media_gap_us);
	chiaki_media_trace_max(&frame->max_receive_wait_us, trace->pending_wait_us);
	trace->last_video_us = received_us;
	trace->pending_media_gap_us = 0;
	trace->pending_wait_us = 0;
}

static inline void chiaki_media_trace_collect(ChiakiMediaTrace *trace, ChiakiVideoTiming *timing)
{
	ChiakiMediaFrame *frame = &trace->frames[timing->frame_index % CHIAKI_MEDIA_TRACE_CAPACITY];
	if(!frame->valid || frame->index != timing->frame_index)
		return;
	frame->valid = false;
	if(!frame->first_receive_us || frame->first_receive_us > timing->first_packet_us)
		return;
	timing->first_receive_us = frame->first_receive_us;
	timing->max_video_gap_us = frame->max_video_gap_us;
	timing->max_media_gap_us = frame->max_media_gap_us;
	timing->max_receive_wait_us = frame->max_receive_wait_us;
}

ChiakiMediaTrace *chiaki_stream_connection_media_trace(ChiakiTakion *takion);

// Private adapter keeps the session and receiver ABI intact. Only the receiver
// thread writes first_packet_us. The callback copies timing before returning.
typedef struct chiaki_timed_video_sink_t
{
	ChiakiMediaTrace media;
	uint64_t first_packet_us;
	bool (*sample_cb)(uint8_t *buf, size_t buf_size, int32_t frames_lost, bool frame_recovered,
			void *user, const ChiakiVideoTiming *timing);
	void *user;
} ChiakiTimedVideoSink;

bool chiaki_timed_video_sample_cb(uint8_t *buf, size_t buf_size, int32_t frames_lost, bool frame_recovered, void *user);

#endif // CHIAKI_PRIVATE_VIDEOTIMING_H
