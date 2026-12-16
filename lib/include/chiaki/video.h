// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#ifndef CHIAKI_VIDEO_H
#define CHIAKI_VIDEO_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct chiaki_video_profile_t
{
	unsigned int width;
	unsigned int height;
	size_t header_sz;
	uint8_t *header;
} ChiakiVideoProfile;

// Arrival relative to the first timed video unit. Sequence and frame
// offsets wrap at 16 bits. No packet data or stream identifiers.
typedef struct chiaki_video_unit_timing_t
{
	uint64_t elapsed_us;
	uint16_t packet, frame, unit, total, fec;
} ChiakiVideoUnitTiming;

typedef bool (*ChiakiVideoUnitTimingCb)(const ChiakiVideoUnitTiming *unit, void *user);

/**
 * Local video pipeline timestamps from chiaki_time_now_monotonic_us().
 * Zero timestamps mean unavailable. The frame index wraps at 16 bits.
 */
typedef struct chiaki_video_timing_t
{
	// Packet times precede reordering. Gaps and successful receive waits are
	// maxima over packets ending at this frame's video units, including any
	// audio received between video units. A zero receive time means unknown.
	uint64_t first_receive_us;
	uint64_t max_video_gap_us;
	uint64_t max_media_gap_us;
	uint64_t max_receive_wait_us;
	uint64_t first_packet_us;   // First packet at the video receiver, after reordering
	uint64_t assembly_start_us; // Start of final assembly, including any FEC repair
	uint64_t assembled_us;
	uint64_t decode_start_us;   // Before the first avcodec_send_packet attempt
	uint64_t decode_submit_us;  // Packet accepted by FFmpeg
	uint64_t decoded_us;        // Decoded output retrieved by the consumer
	uint32_t frames_lost;       // Receiver losses since previous decoded output
	uint32_t decoder_discarded; // Decoded frames discarded over the same interval
	uint16_t frame_index;
	bool fec_recovered;
} ChiakiVideoTiming;

/**
 * Padding for FFMPEG
 */
#define CHIAKI_VIDEO_BUFFER_PADDING_SIZE 64

#ifdef __cplusplus
}
#endif

#endif // CHIAKI_VIDEO_H
