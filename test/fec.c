// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include <munit.h>

#include <chiaki/fec.h>
#include <chiaki/base64.h>
#include <chiaki/frameprocessor.h>

#include "test_log.h"

typedef struct fec_test_case_t
{
	unsigned int k;
	unsigned int m;
	const int erasures[0x10];
	const char *frame_buffer_b64;
	const size_t unit_size;
} FECTestCase;

#include "fec_test_cases.inl"

static MunitResult test_fec_case(FECTestCase *test_case)
{
	size_t b64len = strlen(test_case->frame_buffer_b64);
	uint8_t *frame_buffer_ref = malloc(b64len);
	munit_assert_not_null(frame_buffer_ref);

	size_t stride = ((test_case->unit_size + 0xf) / 0x10) * 0x10;
	size_t frame_buffer_size = stride * (test_case->k + test_case->m);
	uint8_t *frame_buffer = malloc(frame_buffer_size);
	munit_assert_not_null(frame_buffer);

	ChiakiErrorCode err = chiaki_base64_decode(test_case->frame_buffer_b64, b64len, frame_buffer_ref, &b64len);
	munit_assert_int(err, ==, CHIAKI_ERR_SUCCESS);
	munit_assert_size(b64len, ==, test_case->unit_size * (test_case->k + test_case->m));

	for(size_t i=0; i<test_case->k + test_case->m; i++)
		memcpy(frame_buffer + i * stride, frame_buffer_ref + i * test_case->unit_size, test_case->unit_size);

	size_t erasures_count = 0;
	for(const int *e = test_case->erasures; *e >= 0; e++, erasures_count++);

	// write garbage over erasures
	for(size_t i=0; i<erasures_count; i++)
	{
		unsigned int e = test_case->erasures[i];
		munit_assert_uint(e, <, test_case->k + test_case->m);
		memset(frame_buffer + stride * e, 0x42, test_case->unit_size);
	}

	err = chiaki_fec_decode(frame_buffer, test_case->unit_size, stride, test_case->k, test_case->m, (const unsigned int *)test_case->erasures, erasures_count);
	munit_assert_int(err, ==, CHIAKI_ERR_SUCCESS);

	for(size_t i=0; i<test_case->k; i++)
		munit_assert_memory_equal(test_case->unit_size, frame_buffer + i * stride, frame_buffer_ref + i * test_case->unit_size);

	free(frame_buffer);
	free(frame_buffer_ref);
	return MUNIT_OK;
}

static MunitParameterEnum fec_params[] = {
	{ "test_case", fec_test_case_ids },
	{ NULL, NULL },
};

static MunitResult test_fec(const MunitParameter params[], void *test_user)
{
	unsigned long test_case_id = strtoul(params[0].value, NULL, 0);
	return test_fec_case(&fec_test_cases[test_case_id]);
}

static MunitResult test_frame_processor_late_parity(const MunitParameter params[], void *test_user)
{
	ChiakiFrameProcessor processor;
	chiaki_frame_processor_init(&processor, get_test_log());
	uint8_t data[] = { 0, 0, 'a', 'b' };
	ChiakiTakionAVPacket packet = {
		.is_video = true, .units_in_frame_total = 2, .units_in_frame_fec = 1,
		.data = data, .data_size = sizeof(data)
	};
	munit_assert_int(chiaki_frame_processor_alloc_frame(&processor, &packet), ==, CHIAKI_ERR_SUCCESS);
	munit_assert_int(chiaki_frame_processor_put_unit(&processor, &packet), ==, CHIAKI_ERR_SUCCESS);
	uint8_t *frame;
	size_t size;
	munit_assert_int(chiaki_frame_processor_flush(&processor, &frame, &size), ==, CHIAKI_FRAME_PROCESSOR_FLUSH_RESULT_SUCCESS);
	munit_assert_size(size, ==, 2);
	munit_assert_memory_equal(size, frame, "ab");

	// Parity received after the last source unit counts but should never be copied.
	packet.unit_index = 1;
	uint8_t *parity = processor.frame_buf + processor.buf_stride_per_unit;
	uint8_t before[sizeof(data)];
	memcpy(before, parity, sizeof(before));
	munit_assert_int(chiaki_frame_processor_put_unit(&processor, &packet), ==, CHIAKI_ERR_SUCCESS);
	munit_assert_uint(processor.units_fec_received, ==, 1);
	munit_assert_memory_equal(sizeof(before), parity, before);
	munit_assert_int(chiaki_frame_processor_flush(&processor, &frame, &size), ==, CHIAKI_FRAME_PROCESSOR_FLUSH_RESULT_FAILED);
	munit_assert_uint64(processor.stream_stats.frames, ==, 1);
	chiaki_frame_processor_fini(&processor);
	return MUNIT_OK;
}

static MunitResult test_frame_processor_reuse(const MunitParameter params[], void *test_user)
{
	ChiakiFrameProcessor processor;
	chiaki_frame_processor_init(&processor, get_test_log());
	uint8_t data[16] = { 0, 0, 'x' };
	ChiakiTakionAVPacket packet = {
		.is_video = true, .units_in_frame_total = 3, .units_in_frame_fec = 1,
		.data = data, .data_size = sizeof(data)
	};
	uint8_t *frame;
	size_t size;
	munit_assert_int(chiaki_frame_processor_alloc_frame(&processor, &packet), ==, CHIAKI_ERR_SUCCESS);
	ChiakiFrameUnit *slots = processor.unit_slots;
	munit_assert_int(chiaki_frame_processor_put_unit(&processor, &packet), ==, CHIAKI_ERR_SUCCESS);
	// The next frame arrived with one source and the parity unit still missing.
	munit_assert_int(chiaki_frame_processor_flush(&processor, &frame, &size), ==, CHIAKI_FRAME_PROCESSOR_FLUSH_RESULT_FEC_FAILED);
	munit_assert_int(chiaki_frame_processor_flush(&processor, &frame, &size), ==, CHIAKI_FRAME_PROCESSOR_FLUSH_RESULT_FAILED);

	// A rejected frame must not leave the previous table active.
	packet.units_in_frame_total = UINT16_MAX;
	munit_assert_int(chiaki_frame_processor_alloc_frame(&processor, &packet), ==, CHIAKI_ERR_INVALID_DATA);
	munit_assert_int(chiaki_frame_processor_put_unit(&processor, &packet), ==, CHIAKI_ERR_INVALID_DATA);
	munit_assert_int(chiaki_frame_processor_flush(&processor, &frame, &size), ==, CHIAKI_FRAME_PROCESSOR_FLUSH_RESULT_FAILED);

	packet.units_in_frame_total = 2;
	munit_assert_int(chiaki_frame_processor_alloc_frame(&processor, &packet), ==, CHIAKI_ERR_SUCCESS);
	munit_assert_ptr_equal(processor.unit_slots, slots);
	munit_assert_size(processor.unit_slots_size, ==, 2);
	munit_assert_int(chiaki_frame_processor_put_unit(&processor, &packet), ==, CHIAKI_ERR_SUCCESS);
	// An inconsistent packet cannot address a slot from the previous, larger frame.
	packet.units_in_frame_total = 3;
	packet.unit_index = 2;
	munit_assert_int(chiaki_frame_processor_put_unit(&processor, &packet), ==, CHIAKI_ERR_INVALID_DATA);
	munit_assert_int(chiaki_frame_processor_flush(&processor, &frame, &size), ==, CHIAKI_FRAME_PROCESSOR_FLUSH_RESULT_SUCCESS);
	munit_assert_size(size, ==, sizeof(data) - 2);
	munit_assert_memory_equal(size, frame, data + 2);
	chiaki_frame_processor_fini(&processor);
	return MUNIT_OK;
}

MunitTest tests_fec[] = {
	{
		"/fec",
		test_fec,
		NULL,
		NULL,
		MUNIT_TEST_OPTION_NONE,
		fec_params
	},
	{ "/late_parity", test_frame_processor_late_parity, NULL, NULL, MUNIT_TEST_OPTION_NONE, NULL },
	{ "/reuse", test_frame_processor_reuse, NULL, NULL, MUNIT_TEST_OPTION_NONE, NULL },
	{ NULL, NULL, NULL, NULL, MUNIT_TEST_OPTION_NONE, NULL }
};
