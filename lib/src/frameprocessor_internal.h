// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#ifndef CHIAKI_FRAMEPROCESSOR_INTERNAL_H
#define CHIAKI_FRAMEPROCESSOR_INTERNAL_H

#include <chiaki/frameprocessor.h>

struct chiaki_frame_unit_t
{
	size_t data_size;
};

// After skipping a gap, the number of accepted units no longer gives
// the position of the next packet. The receive queue delivers in order.
static inline size_t chiaki_frame_processor_next_unit(const ChiakiFrameProcessor *fp)
{
	size_t n = fp->unit_slots_size;
	while(n && !fp->unit_slots[n - 1].data_size)
		n--;
	return n;
}

#endif
