// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#ifndef CHIAKI_TAKION_AV_H
#define CHIAKI_TAKION_AV_H

#include <chiaki/takion.h>
#include <chiaki/videoreceiver.h>
#include "frameprocessor_internal.h"

#define TAKION_AV_REORDER_TIMEOUT_US 16000 // ~1 frame at 60fps

typedef struct
{
	int64_t arrival_us;
	uint8_t *buf;
	ChiakiTakionAVPacket packet;
} TakionAVPacketEntry;

// Borrowed on the receive thread only. Other Takion users have no video sink.
const ChiakiVideoReceiver *chiaki_stream_connection_video_receiver(ChiakiTakion *takion);

// A missing sequence need not block a frame we can already reconstruct.
// Count only validated units accepted by the receiver and distinct queued
// slots belonging to that same frame. Do not spend the next frame's parity.
static inline bool takion_av_can_release(ChiakiReorderQueue *queue, uint64_t first,
		const ChiakiVideoReceiver *receiver)
{
	if(!receiver || receiver->frame_index_cur < 0)
		return false;
	const ChiakiFrameProcessor *fp = &receiver->frame_processor;
	const unsigned source = fp->units_source_expected;
	const unsigned total = source + fp->units_fec_expected;
	unsigned available = fp->units_source_received + fp->units_fec_received;
	if(!source || total > 256 || total <= source || fp->unit_slots_size != total)
		return false;

	const size_t head = chiaki_frame_processor_next_unit(fp);
	if(!head || head + first > total)
		return false;

	for(uint64_t i = first; i < queue->count; i++)
	{
		uint64_t seq;
		void *user;
		if(!chiaki_reorder_queue_peek(queue, i, &seq, &user))
			continue;
		const ChiakiTakionAVPacket *p = &((TakionAVPacketEntry *)user)->packet;
		if(!p->is_video || seq != p->packet_index || p->adaptive_stream_index != receiver->profile_cur)
			return false;

		// Discard only trailing parity after a successfully completed frame.
		if(fp->flushed)
			return receiver->frame_index_prev_complete == receiver->frame_index_cur &&
					head >= source && head + first == total && p->unit_index == 0 &&
					p->frame_index == (uint16_t)(receiver->frame_index_cur + 1);

		if(p->frame_index != receiver->frame_index_cur || p->units_in_frame_total != total ||
				p->units_in_frame_fec != fp->units_fec_expected || p->unit_index >= total ||
				p->unit_index != head + i ||
				p->data_size < 2 || p->data_size > fp->buf_size_per_unit ||
				(p->unit_index >= source && p->data_size != fp->buf_size_per_unit))
			return false;
		if(++available >= source)
			return true;
	}
	return false;
}

static inline TakionAVPacketEntry *takion_av_queue_pull_with_timeout(ChiakiReorderQueue *queue, int64_t now_us,
		int64_t *wait_start_us, uint64_t *skipped, int64_t timeout_us, const ChiakiVideoReceiver *receiver)
{
	*skipped = 0;
	*wait_start_us = 0;
	void *user;
	if(chiaki_reorder_queue_pull(queue, NULL, &user))
		return user;
	if(!queue->count)
		return NULL;

	// A gap starts when the first packet beyond it arrives. Interleaved gaps
	// in one burst must not each restart the timeout as they reach the head.
	uint64_t first = queue->count;
	int64_t earliest = now_us;
	for(uint64_t i = 1; i < queue->count; i++)
	{
		uint64_t seq_num;
		if(!chiaki_reorder_queue_peek(queue, i, &seq_num, &user))
			continue;
		if(first == queue->count)
			first = i;
		TakionAVPacketEntry *entry = user;
		if(entry->arrival_us < earliest)
			earliest = entry->arrival_us;
	}
	if(first == queue->count)
		return NULL;

	if(now_us - earliest < timeout_us && !takion_av_can_release(queue, first, receiver))
	{
		*wait_start_us = earliest;
		return NULL;
	}

	*skipped = first;
	queue->begin = queue->seq_num_add(queue->begin, first);
	queue->count -= first;
	return chiaki_reorder_queue_pull(queue, NULL, &user) ? user : NULL;
}

static inline TakionAVPacketEntry *takion_av_queue_pull(ChiakiReorderQueue *queue, int64_t now_us,
		int64_t *wait_start_us, uint64_t *skipped)
{
	return takion_av_queue_pull_with_timeout(queue, now_us, wait_start_us, skipped, TAKION_AV_REORDER_TIMEOUT_US, NULL);
}

#endif
