// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include "framediagnostics.h"

#include <algorithm>
#include <array>
#include <locale>
#include <mutex>
#include <sstream>

namespace {
constexpr uint64_t gapUs = 50000;
// Require the preceding stage to have stayed close to normal 60 Hz cadence.
constexpr uint64_t normalUs = 25000;
}

struct FrameDiagnostics::State
{
    std::mutex mutex;
    uint64_t next = 1, generation = 1, latestDisplay = 0;
    size_t count = 0;
    std::array<Entry, capacity> ring{};
};

FrameDiagnostics::FrameDiagnostics() : state(std::make_shared<State>()) {}

FrameDiagnostics::Ticket FrameDiagnostics::append(Timing timing, uint64_t arrival, uint64_t planned,
                                                 uint64_t release, Event event)
{
    if ((!arrival && event != Event::Failed) || (release && release < arrival))
        return {};
    Ticket ticket;
    std::lock_guard<std::mutex> lock(state->mutex);
    ticket.owner = state;
    ticket.id = state->next++;
    ticket.generation = state->generation;
    auto &row = state->ring[ticket.id % capacity];
    row = {ticket.id, ticket.generation, timing, arrival, planned, release, 0, 0, 0, event};
    state->count = std::min(capacity, state->count + 1);
    return ticket;
}

FrameDiagnostics::Ticket FrameDiagnostics::begin(Timing timing, uint64_t arrival, uint64_t release,
                                                uint64_t planned)
{
    return release ? append(timing, arrival, planned, release, Event::Pending) : Ticket{};
}

void FrameDiagnostics::discarded(Timing timing, uint64_t arrival, uint64_t planned)
{
    append(timing, arrival, planned, 0, Event::Discarded);
}

void FrameDiagnostics::preparationFailed(Timing timing)
{
    append(timing, 0, 0, 0, Event::Failed);
}

void FrameDiagnostics::Ticket::record(Event event, uint64_t us) const
{
    if (!id)
        return;
    auto state = owner.lock();
    if (!state)
        return;
    std::lock_guard<std::mutex> lock(state->mutex);
    Entry &row = state->ring[id % capacity];
    if (state->generation != generation || row.id != id)
        return;
    // Presented and GPU completion callbacks may arrive in either order.
    if (event == Event::Completed) {
        if (row.submit && us >= row.submit && !row.gpu && (row.status == Event::Submitted ||
                row.status == Event::Presented || row.status == Event::Skipped))
            row.gpu = us;
        return;
    }
    // A failed command may also receive a zero presentation callback.
    if (event == Event::Failed && row.status == Event::Skipped)
        row.status = Event::Failed;
    if (row.status != Event::Pending && row.status != Event::Submitted)
        return;
    if (event == Event::Submitted) {
        if (row.submit || us < row.release)
            return;
        row.submit = us;
    } else if (event == Event::Presented || event == Event::Skipped) {
        if (!row.submit || (us && us < row.submit))
            return;
        row.display = us;
        if (us > state->latestDisplay)
            state->latestDisplay = us;
    }
    row.status = event;
}

uint64_t FrameDiagnostics::latestPresentationUs() const
{
    std::lock_guard<std::mutex> lock(state->mutex);
    return state->latestDisplay;
}

double FrameDiagnostics::recentPresentedFps(uint64_t nowUs) const
{
    constexpr uint64_t windowUs = 2000000, inactiveUs = 500000;
    std::lock_guard<std::mutex> lock(state->mutex);
    const uint64_t newest = state->latestDisplay;
    if (!newest || newest > nowUs || nowUs - newest > inactiveUs)
        return 0;

    // Walk in submission order, regardless of GPU callback order. In-flight
    // frames at the head are normal. Never bridge an unresolved interval.
    uint64_t oldest = 0;
    size_t intervals = 0;
    for (size_t i = 0; i < state->count; ++i) {
        const auto &row = state->ring[(state->next - 1 - i) % capacity];
        if (row.generation != state->generation)
            break;
        if (row.status == Event::Skipped || row.status == Event::Dropped || row.status == Event::Discarded)
            continue;
        if (!oldest && (row.status == Event::Pending || row.status == Event::Submitted))
            continue;
        if (row.status != Event::Presented || nowUs - row.display > windowUs)
            break;
        if (!oldest) {
            if (row.display != newest)
                return 0;
        } else {
            if (row.display == oldest)
                continue;
            if (row.display > oldest || oldest - row.display > inactiveUs)
                break;
            ++intervals;
        }
        oldest = row.display;
    }
    return intervals ? 1e6 * intervals / (newest - oldest) : 0;
}

void FrameDiagnostics::segment()
{
    std::lock_guard<std::mutex> lock(state->mutex);
    ++state->generation;
    state->latestDisplay = 0;
}

void FrameDiagnostics::reset()
{
    std::lock_guard<std::mutex> lock(state->mutex);
    ++state->generation;
    state->latestDisplay = 0;
    state->count = 0;
    state->ring.fill({});
}

// Report the stage where a long interval first became visible, not its root
// cause. In particular, packet arrival alone cannot identify a network fault.
const char *FrameDiagnostics::classify(const Entry &a, const Entry &b)
{
    if (!a.timing.hasIndex || !b.timing.hasIndex ||
            static_cast<uint16_t>(b.timing.sourceIndex - a.timing.sourceIndex) != 1)
        return "unknown";

    auto stages = [](const Entry &r) {
        return std::array<uint64_t, 11>{r.timing.packet, r.timing.assemblyStart, r.timing.assembled,
            r.timing.decodeStart, r.timing.decodeSubmit, r.timing.decoded, r.arrival,
            r.release, r.submit, r.gpu, r.display};
    };
    const auto first = stages(a), second = stages(b);
    const char *names[] = {"packet arrival", "packet collection", "assembly", "decoder input",
                           "decoder submission", "decode", "handoff", "pacer", "submission",
                           "GPU", "presentation"};
    const char *candidate = nullptr;
    uint64_t previous = 0;
    for (size_t i = 0; i < first.size(); ++i) {
        if (!first[i] || !second[i] || second[i] < first[i] ||
                (i && (first[i] < first[i - 1] || second[i] < second[i - 1])))
            return "unknown";
        const uint64_t delta = second[i] - first[i];
        if (delta > gapUs && previous <= gapUs) {
            if (candidate || previous > normalUs)
                return "unknown";
            candidate = names[i];
        } else if (candidate && delta > previous && delta - previous > normalUs) {
            return "unknown";
        }
        previous = delta;
    }
    // Pre-reorder timing is optional. A gap between first packets alone
    // cannot tell whether audio stopped too or the reorder queue waited.
    if (candidate == names[0] && a.timing.received && b.timing.received) {
        const auto &t = b.timing;
        if (a.timing.received > a.timing.packet || t.received > t.packet || t.received < a.timing.received)
            return "unknown";
        const auto delta = t.received - a.timing.received;
        if (delta <= normalUs)
            return "packet reordering";
        if (delta > gapUs && t.mediaGap > gapUs)
            return "media receive";
        if (delta > gapUs && t.videoGap > gapUs && t.mediaGap && t.mediaGap <= normalUs)
            return "video receive";
        return "unknown";
    }
    return candidate ? candidate : "unknown";
}

static double percentile95(std::vector<uint64_t> &values)
{
    if (values.empty())
        return 0;
    auto rank = values.begin() + (values.size() * 95 + 99) / 100 - 1;
    std::nth_element(values.begin(), rank, values.end());
    return *rank / 1000.0;
}

FrameDiagnostics::Snapshot FrameDiagnostics::snapshot() const
{
    Snapshot snap;
    snap.rows.reserve(capacity);
    {
        // Copy under lock, then release producers before analysis or export.
        std::lock_guard<std::mutex> lock(state->mutex);
        for (uint64_t id = state->next - state->count; id < state->next; ++id) {
            snap.rows.push_back(state->ring[id % capacity]);
            auto &row = snap.rows.back();
            if (row.generation != state->generation &&
                    (row.status == Event::Pending || row.status == Event::Submitted))
                row.status = Event::Interrupted;
        }
    }

    Summary &s = snap.summary;
    s.frames = snap.rows.size();
    std::vector<uint64_t> intervals, local, packets, gpu;
    for (auto samples : {&intervals, &local, &packets, &gpu})
        samples->reserve(s.frames);
    const Entry *previous = nullptr;
    uint64_t span = 0;
    for (auto &row : snap.rows) {
        s.lost += row.timing.lost;
        s.superseded += row.timing.superseded;
        s.repaired += row.timing.repaired;
        if (row.submit) ++s.submitted;
        if (row.gpu) gpu.push_back(row.gpu - row.submit);
        switch (row.status) {
        case Event::Skipped: ++s.skipped; continue;
        case Event::Discarded: ++s.discarded; continue;
        case Event::Dropped: ++s.dropped; continue;
        case Event::Failed: ++s.failed; previous = nullptr; continue;
        case Event::Fallback: ++s.fallback; previous = nullptr; continue;
        case Event::Interrupted: ++s.interrupted; previous = nullptr; continue;
        case Event::Presented: break;
        default: previous = nullptr; continue;
        }
        if (previous && row.generation == previous->generation && row.display == previous->display) {
            ++s.repeated;
            previous = &row;
            continue;
        }
        ++s.presented;
        local.push_back(row.display - row.arrival);
        const auto first = row.timing.received ? row.timing.received : row.timing.packet;
        if (first && first <= row.arrival)
            packets.push_back(row.display - first);
        if (previous && row.generation == previous->generation && row.display >= previous->display) {
            row.interval = row.display - previous->display;
            row.hasInterval = true;
            span += row.interval;
            intervals.push_back(row.interval);
            if (row.interval > gapUs) {
                ++s.gaps;
                row.gap = row.id == previous->id + 1 ? classify(*previous, row) : "unknown";
                s.lastGap = row.gap;
                // A wait can end mid-frame or on a skipped submission.
                // Report that evidence independently of the stage label.
                s.lastGapReceiveWaitUs = 0;
                for (auto *sample = previous + 1; sample <= &row; ++sample)
                    s.lastGapReceiveWaitUs = std::max(s.lastGapReceiveWaitUs, sample->timing.receiveWait);
                if (s.lastGapReceiveWaitUs > gapUs)
                    ++s.gapsWithReceiveWait;
            }
        }
        previous = &row;
    }
    s.intervalSamples = intervals.size();
    s.localSamples = local.size();
    s.packetSamples = packets.size();
    s.gpuSamples = gpu.size();
    s.intervalP95Ms = percentile95(intervals);
    s.localP95Ms = percentile95(local);
    s.packetP95Ms = percentile95(packets);
    s.gpuP95Ms = percentile95(gpu);
    if (span) s.presentedFps = 1e6 * intervals.size() / span;
    const auto misses = s.skipped + s.repeated;
    if (misses + s.presented)
        s.skipPercent = 100.0 * misses / (misses + s.presented);
    return snap;
}

std::string FrameDiagnostics::Snapshot::csv(uint64_t sessionOrigin) const
{
    // Export only fixed labels, local ordinals and times relative to the
    // oldest retained milestone. Never serialize a console frame index.
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << "frame,segment,packet_us,assembly_start_us,assembled_us,decode_start_us,decode_submit_us,"
           "decoded_us,arrival_us,planned_us,release_us,submit_us,gpu_end_us,present_us,fec_recovered,status,interval_us,gap_stage,"
           "received_us,max_video_gap_us,max_media_gap_us,max_receive_wait_us,frames_lost,decoder_discarded\n";
    if (rows.empty())
        return out.str();
    uint64_t origin = UINT64_MAX;
    auto times = [](const Entry &r) {
        return std::array<uint64_t, 12>{r.timing.packet, r.timing.assemblyStart, r.timing.assembled,
            r.timing.decodeStart, r.timing.decodeSubmit, r.timing.decoded, r.arrival,
            r.planned, r.release, r.submit, r.gpu, r.display};
    };
    for (const Entry &row : rows) {
        if (row.timing.received)
            origin = std::min(origin, row.timing.received);
        for (uint64_t stamp : times(row))
            if (stamp && stamp < origin)
                origin = stamp;
    }
    // A multi-window study keeps the same relative clock and ordinal
    // across overlapping snapshots. The ordinary export starts at zero.
    if (sessionOrigin)
        origin = sessionOrigin;
    const char *labels[] = {"pending", "submitted", "completed", "presented", "skipped", "discarded",
                            "dropped", "failed", "fallback", "interrupted"};
    for (const Entry &row : rows) {
        out << (sessionOrigin ? row.id : row.id - rows.front().id + 1) << ','
            << (sessionOrigin ? row.generation : row.generation - rows.front().generation + 1);
        for (uint64_t stamp : times(row)) {
            out << ',';
            if (stamp && stamp >= origin)
                out << stamp - origin;
        }
        out << ',';
        if (row.timing.packet)
            out << int(row.timing.repaired);
        out << ',' << labels[static_cast<size_t>(row.status)] << ',';
        if (row.hasInterval)
            out << row.interval;
        out << ',' << row.gap << ',';
        const auto &t = row.timing;
        if (t.received && t.received >= origin)
            out << t.received - origin;
        for (const uint64_t duration : {t.videoGap, t.mediaGap, t.receiveWait}) {
            out << ',';
            if (duration)
                out << duration;
        }
        out << ',' << t.lost << ',' << t.superseded << '\n';
    }
    return out.str();
}
