// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
// Deterministic replay of video unit arrivals. Only local timing and geometry
// are read. Payloads are generated here and checked after actual FEC repair.
#include "../lib/src/takion_av.h"
#include <chiaki/fec.h>
#include <chiaki/frameprocessor.h>
#include <stdio.h>
#include <string.h>

enum { UNIT_SIZE = 16, MAX_UNITS = 2048 };
static const int deadlines[] = {0, 4000, 8000, 12000, TAKION_AV_REORDER_TIMEOUT_US, 20000, TAKION_AV_REORDER_TIMEOUT_US};
enum { POLICIES = sizeof(deadlines) / sizeof(*deadlines) };

typedef struct {
	int64_t at;
	uint16_t packet, frame, unit, total, fec;
} Sample;

typedef struct {
	int64_t ordinal, first, available;
	uint16_t base, total, fec, count;
	uint8_t seen[MAX_UNITS / 8], late;
} Frame;

typedef struct {
	ChiakiReorderQueue queue;
	ChiakiVideoReceiver receiver;
	ChiakiLog quiet;
	int64_t clock, wake, timeout, previous, current;
	int64_t first, last_resolved;
	bool first_resolved;
	unsigned mask;
	_Alignas(16) uint8_t bytes[512 * UNIT_SIZE];
	size_t delivered, late_packets, late_frames, evicted, skipped, unsupported;
	size_t ready, repaired, waited, over_budget, gaps;
	int64_t blocked, wait_sum, wait_max, gap_max;
} Run;

typedef struct {
	Frame *frames;
	int64_t newest, last_time;
	size_t packets, duplicates, frames_seen;
	Run runs[POLICIES];
} Study;

static void check(bool ok, const char *message)
{
	if(!ok)
	{
		fprintf(stderr, "Reorder replay failed. %s\n", message);
		exit(1);
	}
}

// A neighboring frame, a different profile or the wrong parity size must
// never justify discarding a late source unit.
static void check_release_guards(void)
{
	ChiakiVideoReceiver receiver = {0};
	ChiakiFrameProcessor *fp = &receiver.frame_processor;
	ChiakiLog quiet = {0};
	chiaki_frame_processor_init(fp, &quiet);
	uint8_t payload[UNIT_SIZE] = {0};
	ChiakiTakionAVPacket first = { .is_video = true, .units_in_frame_total = 3, .units_in_frame_fec = 1,
		.data = payload, .data_size = UNIT_SIZE };
	check(chiaki_frame_processor_alloc_frame(fp, &first) == CHIAKI_ERR_SUCCESS &&
			chiaki_frame_processor_put_unit(fp, &first) == CHIAKI_ERR_SUCCESS, "guard setup");
	ChiakiReorderQueue queue;
	check(chiaki_reorder_queue_init_16(&queue, 6, 1) == CHIAKI_ERR_SUCCESS, "guard queue");
	TakionAVPacketEntry entry = { .packet = first };
	entry.packet.unit_index = entry.packet.packet_index = 2;
	chiaki_reorder_queue_push(&queue, 2, &entry);
	check(takion_av_can_release(&queue, 1, &receiver), "valid parity ignored");
	entry.packet.frame_index++;
	check(!takion_av_can_release(&queue, 1, &receiver), "borrowed parity from another frame");
	entry.packet.frame_index--;
	entry.packet.adaptive_stream_index++;
	check(!takion_av_can_release(&queue, 1, &receiver), "mixed profiles");
	entry.packet.adaptive_stream_index--;
	entry.packet.data_size--;
	check(!takion_av_can_release(&queue, 1, &receiver), "accepted truncated parity");
	entry.packet.data_size++;
	entry.packet.unit_index = 0;
	check(!takion_av_can_release(&queue, 1, &receiver), "counted duplicate source");
	chiaki_reorder_queue_fini(&queue);
	chiaki_frame_processor_fini(fp);
}

static void evicted(uint64_t seq, void *packet, void *user)
{
	(void)seq;
	((Run *)user)->evicted++;
	free(packet);
}

// First two bytes encode zero padding. Remaining bytes differ by unit.
static uint8_t pattern(unsigned unit, unsigned offset)
{
	return offset < 2 ? 0 : (uint8_t)(unit * 31 + offset);
}

static void resolved(Run *run)
{
	run->last_resolved = run->current;
	run->first_resolved |= run->current == run->first;
}

static void deliver(Run *run, Frame *frame, ChiakiTakionAVPacket p)
{
	check(frame->total == p.units_in_frame_total && frame->fec == p.units_in_frame_fec &&
			frame->base == (uint16_t)(p.packet_index - p.unit_index), "stale packet metadata");
	unsigned source = frame->total - frame->fec;
	bool fresh = run->current != frame->ordinal;
	ChiakiFrameProcessor *fp = &run->receiver.frame_processor;
	run->delivered++;
	if(fresh)
	{
		check(frame->ordinal > run->current, "inconsistent frame and packet order");
		run->current = frame->ordinal;
		run->receiver.frame_index_cur = p.frame_index;
		if(frame->total > 512 || source == 512)
		{
			run->unsupported++;
			resolved(run);
			return;
		}
		for(unsigned u = 0; u < source; u++)
			for(unsigned j = 0; j < UNIT_SIZE; j++)
				run->bytes[u * UNIT_SIZE + j] = pattern(u, j);
	}
	if(frame->total > 512 || source == 512 || (!fresh && fp->flushed))
		return;
	if(p.unit_index >= source && (fresh || !fp->units_fec_received))
	{
		// GF(2^8) cannot encode more than 256 source and parity units.
		if(frame->total > 256)
		{
			fp->flushed = true;
			run->unsupported++;
			resolved(run);
			return;
		}
		check(chiaki_fec_encode(run->bytes, UNIT_SIZE, UNIT_SIZE, source, frame->fec) == CHIAKI_ERR_SUCCESS,
				"could not encode generated parity");
	}
	p.data = run->bytes + p.unit_index * UNIT_SIZE;
	p.data_size = UNIT_SIZE;
	if(fresh)
		check(chiaki_frame_processor_alloc_frame(fp, &p) == CHIAKI_ERR_SUCCESS, "frame allocation");
	check(chiaki_frame_processor_put_unit(fp, &p) == CHIAKI_ERR_SUCCESS, "invalid unit");
	if(!chiaki_frame_processor_flush_possible(fp))
		return;

	uint8_t *output;
	size_t length;
	ChiakiFrameProcessorFlushResult result = chiaki_frame_processor_flush(fp, &output, &length);
	check(result == CHIAKI_FRAME_PROCESSOR_FLUSH_RESULT_SUCCESS ||
			result == CHIAKI_FRAME_PROCESSOR_FLUSH_RESULT_FEC_SUCCESS, "generated repair failed");
	check(length == source * (UNIT_SIZE - 2), "frame length mismatch");
	for(unsigned u = 0; u < source; u++)
		for(unsigned j = 2; j < UNIT_SIZE; j++)
			check(*output++ == pattern(u, j), "recovered bytes differ");

	run->repaired += result == CHIAKI_FRAME_PROCESSOR_FLUSH_RESULT_FEC_SUCCESS;
	run->ready++;
	run->receiver.frame_index_prev_complete = p.frame_index;
	resolved(run);
	int64_t delay = run->clock - frame->available;
	check(frame->available && delay >= 0, "frame became ready before sufficient arrivals");
	run->waited += delay > 0;
	run->wait_sum += delay;
	if(delay > run->wait_max)
		run->wait_max = delay;
	run->over_budget += run->clock - frame->first > 16667;
	if(run->previous)
	{
		int64_t gap = run->clock - run->previous;
		run->gaps += gap > 50000;
		if(gap > run->gap_max)
			run->gap_max = gap;
	}
	run->previous = run->clock;
}

static void drain(Run *run, Frame *frames)
{
	for(;;)
	{
		int64_t start;
		uint64_t skipped;
		TakionAVPacketEntry *entry = takion_av_queue_pull_with_timeout(&run->queue, run->clock,
				&start, &skipped, run->timeout, run->mask == (1u << (POLICIES-1)) ? &run->receiver : NULL);
		run->skipped += skipped;
		if(!entry)
		{
			run->wake = start ? start + run->timeout : 0;
			check(!run->wake || run->wake > run->clock, "deadline failed to advance");
			return;
		}
		deliver(run, &frames[entry->packet.frame_index], entry->packet);
		free(entry);
	}
}

// Exact microsecond clock. Timer expiry wins a tie. Count the union of
// blocked periods, even if several holes become visible at the same time.
static void advance(Run *run, Frame *frames, int64_t now)
{
	while(run->wake && run->wake <= now)
	{
		run->blocked += run->wake - run->clock;
		run->clock = run->wake;
		drain(run, frames);
	}
	if(run->wake)
		run->blocked += now - run->clock;
	run->clock = now;
}

static void feed(Study *study, Sample s)
{
	check(s.at >= study->last_time && s.at <= 1000000000000LL &&
			s.total <= MAX_UNITS && s.unit < s.total && s.fec < s.total, "invalid timing or geometry");
	study->last_time = s.at;
	// Shift the origin by one. Zero is the queue's unset time sentinel.
	s.at++;
	uint16_t base = (uint16_t)(s.packet - s.unit);
	if(!study->packets++)
	{
		study->newest = 65536 + s.frame;
		for(unsigned i = 0; i < POLICIES; i++)
		{
			Run *run = &study->runs[i];
			run->first = study->newest;
			run->receiver.frame_index_cur = -1;
			run->mask = 1u << i;
			run->timeout = deadlines[i];
			check(chiaki_reorder_queue_init_16(&run->queue, 6, base) == CHIAKI_ERR_SUCCESS, "queue allocation");
			chiaki_reorder_queue_set_drop_strategy(&run->queue, CHIAKI_REORDER_QUEUE_DROP_STRATEGY_BEGIN);
			chiaki_reorder_queue_set_drop_cb(&run->queue, evicted, run);
			chiaki_frame_processor_init(&run->receiver.frame_processor, &run->quiet);
		}
	}
	int delta = (uint16_t)(s.frame - study->newest);
	if(delta >= 32768)
		delta -= 65536;
	int64_t ordinal = study->newest + delta;
	if(delta > 0)
		study->newest = ordinal;
	Frame *frame = &study->frames[s.frame];
	if(frame->ordinal != ordinal)
	{
		*frame = (Frame){ .ordinal = ordinal, .base = base, .total = s.total, .fec = s.fec, .first = s.at };
		study->frames_seen++;
	}
	check(frame->base == base && frame->total == s.total && frame->fec == s.fec, "inconsistent frame geometry");
	uint8_t *byte = &frame->seen[s.unit / 8], bit = (uint8_t)(1u << (s.unit % 8));
	bool duplicate = (*byte & bit) != 0;
	if(duplicate)
		study->duplicates++;
	else
	{
		*byte |= bit;
		if(++frame->count == s.total - s.fec)
			frame->available = s.at;
	}

	for(unsigned i = 0; i < POLICIES; i++)
	{
		Run *run = &study->runs[i];
		advance(run, study->frames, s.at);
		ChiakiReorderQueue *q = &run->queue;
		if(duplicate)
			continue;
		if(chiaki_seq_num_16_lt(s.packet, q->begin))
		{
			run->late_packets++;
			if(!(frame->late & run->mask))
				run->late_frames++;
			frame->late |= run->mask;
			continue;
		}
		ChiakiTakionAVPacket p = { .packet_index = s.packet, .frame_index = s.frame,
			.unit_index = s.unit, .units_in_frame_total = s.total, .units_in_frame_fec = s.fec, .is_video = true, .data_size = UNIT_SIZE };
		if(!q->count && q->begin == s.packet)
		{
			q->begin = q->seq_num_add(q->begin, 1);
			deliver(run, frame, p);
			continue;
		}
		TakionAVPacketEntry *entry = malloc(sizeof(*entry));
		check(entry != NULL, "entry allocation");
		*entry = (TakionAVPacketEntry){ .arrival_us = s.at, .packet = p };
		chiaki_reorder_queue_push(q, s.packet, entry);
		drain(run, study->frames);
	}
}

static void read_csv(Study *study, const char *file)
{
	FILE *in = fopen(file, "rb");
	check(in != NULL, "cannot open packet timing input");
	// Six unsigned integers, no free text. Reject short rows and trailing
	// columns. Never echo input.
	int c;
	while((c = getc(in)) != EOF)
	{
		int64_t values[6] = {0};
		for(unsigned i = 0; i < 6; i++)
		{
			unsigned digits = 0;
			while(c >= '0' && c <= '9')
			{
				check(++digits <= 13, "oversized field");
				values[i] = values[i] * 10 + (c - '0');
				c = getc(in);
			}
			check(digits && (!i || values[i] <= UINT16_MAX), "invalid field");
			if(i < 5)
			{
				check(c == ',', "expected six numeric columns");
				c = getc(in);
			}
		}
		if(c == '\r')
			c = getc(in);
		check(c == '\n' || c == EOF, "invalid row ending");
		feed(study, (Sample){values[0], values[1], values[2], values[3], values[4], values[5]});
	}
	check(!ferror(in) && study->packets, "empty or unreadable input");
	fclose(in);
}

static int by_arrival(const void *a, const void *b)
{
	const Sample *x = a, *y = b;
	if(x->at != y->at)
		return x->at < y->at ? -1 : 1;
	return (int)x->packet - y->packet;
}

enum Scenario { STEADY, BURST, REORDER, BOUNDARY, MULTI, PARITY, CSV };
enum { FRAMES = 1812 };

static void generate(Study *study, enum Scenario scenario)
{
	if(scenario == MULTI)
	{
		// Lose two non-adjacent sources across the packet sequence wrap.
		for(unsigned u = 0; u < 6; u++)
			if(u != 1 && u != 3)
				feed(study, (Sample){u * 100, (uint16_t)(65533 + u), 0, u, 6, 2});
		return;
	}
	if(scenario == PARITY)
	{
		// The final parity unit is lost after the frame is complete.
		for(unsigned i = 0; i < 10; i++)
			if(i != 4)
				feed(study, (Sample){i / 5 * 16667 + i % 5 * 100, i, (uint16_t)(65535 + i / 5), i % 5, 5, 1});
		return;
	}
	if(scenario == BOUNDARY)
	{
		// Unit 1 of the first frame arrives first. The queue starts at
		// 65535. A duplicate and a unit exactly at the 16 ms deadline follow.
		feed(study, (Sample){0, 0, 0, 1, 3, 1});
		feed(study, (Sample){1, 0, 0, 1, 3, 1});
		feed(study, (Sample){2, 1, 0, 2, 3, 1});
		feed(study, (Sample){16000, 65535, 0, 0, 3, 1});
		return;
	}

	Sample *input = calloc(FRAMES * 5, sizeof(*input));
	check(input != NULL, "fixture allocation");
	for(unsigned i = 0; i < FRAMES; i++)
	{
		unsigned cycle = i / 600, position = i % 600;
		bool burst = scenario != STEADY && cycle && position < 6;
		int64_t start = burst ? cycle * 10000000 + 94000 + position * 1000 : i * 1000000LL / 60;
		for(unsigned u = 0; u < 5; u++)
		{
			unsigned index = i * 5 + u;
			int64_t at = start + u * 100;
			// Delay one source of the first frame and two of the next.
			// One parity unit can only cover the first frame's deficit.
			if(burst && scenario == REORDER && position < 2 && (u == 1 || (position && u == 2)))
				at += (cycle == 1 ? 3000 : cycle == 2 ? 9000 : 17000);
			input[index] = (Sample){at, index, i, u, 5, 1};
		}
	}
	qsort(input, FRAMES * 5, sizeof(*input), by_arrival);
	for(unsigned i = 0; i < FRAMES * 5; i++)
		feed(study, input[i]);
	free(input);
}

static void replay(enum Scenario scenario, const char *file)
{
	static const char *names[] = {"steady", "burst", "reordered", "boundary", "multi", "parity", "trace"};
	Study study = {0};
	study.frames = calloc(65536, sizeof(*study.frames));
	check(study.frames != NULL, "frame tracking allocation");
	if(scenario == CSV)
		read_csv(&study, file);
	else
		generate(&study, scenario);

	for(unsigned i = 0; i < POLICIES; i++)
	{
		Run *run = &study.runs[i];
		advance(run, study.frames, run->clock + run->timeout);
		check(!run->queue.count && study.packets == run->delivered + study.duplicates +
				run->evicted + run->late_packets, "packet accounting mismatch");
		check(run->ready + run->unsupported <= study.frames_seen, "frame accounting mismatch");
		size_t incomplete = study.frames_seen - run->ready - run->unsupported;
		size_t edge = (!run->first_resolved) + (run->first != study.newest && run->last_resolved != study.newest);
		check(edge <= incomplete, "incomplete edge count");
		if(scenario == STEADY || scenario == BURST)
			check(run->ready == FRAMES && !run->blocked && !run->wait_sum &&
				run->gaps == (scenario == BURST ? 3 : 0), "ordered input waited or lost frames");
		if(scenario == BOUNDARY)
			check(study.duplicates == 1 && run->ready == 1 && run->repaired == (run->timeout <= 16000) &&
					run->blocked == (run->timeout < 16000 ? run->timeout : 16000), "boundary or wrap");
		if(i == POLICIES-1)
		{
			const Run *baseline = &study.runs[4];
			if(scenario == MULTI || scenario == PARITY)
				check(run->ready == study.frames_seen && run->repaired == (scenario == MULTI) &&
						!run->wait_sum && baseline->wait_sum > 0, "unnecessary frame wait");
			if(scenario == REORDER)
				check(run->ready == baseline->ready && incomplete == 1 && run->repaired == 5 &&
						run->wait_sum < baseline->wait_sum && run->gap_max < baseline->gap_max,
						"premature skip or missing repair");
		}
		if(scenario == REORDER && i < POLICIES-1)
		{
			// The next gap's deadline starts on its first successor even
			// while the previous gap is blocking the queue.
			const int64_t blocked[] = {0, 14200, 22200, 27100, 31100, 32000};
			check(run->blocked == blocked[i], "overlapping holes restarted the timer");
			size_t expired = (run->timeout < 3000) + (run->timeout < 9000) + (run->timeout < 17000);
			check(run->repaired == expired && incomplete == expired && run->late_frames == 2 * expired &&
					run->late_packets == 3 * expired && run->gaps == 3, "reordered burst regression");
		}
		printf("%s%s,%lld,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%zu,"
				"%.3f,%.3f,%.3f,%zu,%.3f\n",
				names[scenario], i == POLICIES-1 ? "-repair" : "", (long long)run->timeout, study.packets, study.duplicates, run->evicted,
				run->skipped, run->late_packets, study.frames_seen, run->ready, run->repaired, incomplete, edge,
				run->unsupported, run->late_frames, run->over_budget, run->waited, run->delivered,
				run->blocked / 1000., run->wait_sum / 1000., run->wait_max / 1000., run->gaps, run->gap_max / 1000.);
		chiaki_frame_processor_fini(&run->receiver.frame_processor);
		chiaki_reorder_queue_fini(&run->queue);
	}
	free(study.frames);
}

int main(int argc, char **argv)
{
	if(argc == 2 && !strcmp(argv[1], "--help"))
	{
		puts("Usage  test_reorder_replay.sh [video-units.csv]\n"
			 "Input columns without header  arrival_us,packet,frame,unit,total,fec\n"
			 "See docs/macos-reorder-replay.md for definitions.");
		return 0;
	}
	check_release_guards();
	check(argc <= 2, "expected at most one input file");
	puts("source,deadline_us,packets,duplicates,evicted,skipped_sequences,late_packets,frames,ready,"
		 "repaired,incomplete,edge_incomplete,unsupported,late_frames,over_budget,waited,delivered,blocked_ms,"
		 "frame_wait_sum_ms,frame_wait_max_ms,over50,max_gap_ms");
	for(enum Scenario s = STEADY; s <= (argc == 2 ? CSV : PARITY); s++)
		replay(s, argv[1]);
	return 0;
}
