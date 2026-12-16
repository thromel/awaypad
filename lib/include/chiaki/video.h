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

/**
 * Local video pipeline timestamps from chiaki_time_now_monotonic_us().
 * Zero timestamps mean unavailable. The frame index wraps at 16 bits.
 */
typedef struct chiaki_video_timing_t
{
	uint64_t first_packet_us;   // First packet at the video receiver, after reordering
	uint64_t assembly_start_us; // Start of final assembly, including any FEC repair
	uint64_t assembled_us;
	uint64_t decode_start_us;   // Before the first avcodec_send_packet attempt
	uint64_t decode_submit_us;  // Packet accepted by FFmpeg
	uint64_t decoded_us;        // Decoded output retrieved by the consumer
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
