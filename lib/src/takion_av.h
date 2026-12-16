// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#ifndef CHIAKI_TAKION_AV_H
#define CHIAKI_TAKION_AV_H

#include <chiaki/takion.h>

#define TAKION_AV_REORDER_TIMEOUT_US 16000 // ~1 frame at 60fps

typedef struct
{
	int64_t arrival_us;
	uint8_t *buf;
	ChiakiTakionAVPacket packet;
} TakionAVPacketEntry;

static inline TakionAVPacketEntry *takion_av_queue_pull_with_timeout(ChiakiReorderQueue *queue, int64_t now_us,
		int64_t *wait_start_us, uint64_t *skipped, int64_t timeout_us)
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

	if(now_us - earliest < timeout_us)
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
	return takion_av_queue_pull_with_timeout(queue, now_us, wait_start_us, skipped, TAKION_AV_REORDER_TIMEOUT_US);
}

#endif
