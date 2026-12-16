// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#ifndef CHIAKI_PRIVATE_VIDEOTIMING_H
#define CHIAKI_PRIVATE_VIDEOTIMING_H

#include <chiaki/session.h>
#include <chiaki/video.h>

// Private adapter keeps the session and receiver ABI intact. Only the receiver
// thread writes first_packet_us. The callback copies timing before returning.
typedef struct chiaki_timed_video_sink_t
{
	uint64_t first_packet_us;
	bool (*sample_cb)(uint8_t *buf, size_t buf_size, int32_t frames_lost, bool frame_recovered,
			void *user, const ChiakiVideoTiming *timing);
	void *user;
} ChiakiTimedVideoSink;

bool chiaki_timed_video_sample_cb(uint8_t *buf, size_t buf_size, int32_t frames_lost, bool frame_recovered, void *user);

#endif // CHIAKI_PRIVATE_VIDEOTIMING_H
