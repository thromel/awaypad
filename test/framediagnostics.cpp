// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include "framediagnostics.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <thread>

#define CHECK(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "line %d: %s\n", __LINE__, #condition); std::exit(1); \
} } while (0)

namespace {
constexpr uint64_t start = 857137482031;

// A known-good frame with a configurable delay appearing first at one stage.
struct Sample
{
    FrameDiagnostics::Timing timing;
    uint64_t arrival, release, submit, gpu, display;

    Sample(uint64_t t, uint16_t index, int slowStage = 11, uint64_t delay = 60000)
    {
        auto stamp = [&](int stage, uint64_t offset) {
            return t + offset + (stage >= slowStage ? delay : 0);
        };
        timing = {stamp(0, 0), stamp(1, 500), stamp(2, 1000), stamp(3, 1200),
                  stamp(4, 1600), stamp(5, 2200), true, index, true};
        arrival = stamp(6, 2300);
        release = stamp(7, 3000);
        submit = stamp(8, 3500);
        gpu = stamp(9, 4300);
        display = stamp(10, 10000);
    }

    FrameDiagnostics::Ticket issue(FrameDiagnostics &collector) const
    {
        auto ticket = collector.begin(timing, arrival, release, arrival + 200);
        CHECK(ticket);
        ticket.submitted(submit);
        return ticket;
    }

    void show(FrameDiagnostics &collector) const
    {
        auto ticket = issue(collector);
        ticket.presented(display);
        ticket.completed(gpu); // Completion callbacks can run in either order.
        ticket.presented(0);
        ticket.completed(gpu + 50000);
    }
};

void coverageAndExport()
{
    FrameDiagnostics collector;
    CHECK(!collector.begin({}, 0, 0));
    CHECK(!collector.begin({}, 2, 1));
    Sample a(start, 61949), b(start + 16667, 61950), c(start + 33334, 61951);
    a.show(collector);
    auto second = b.issue(collector);
    second.completed(b.gpu);
    second.presented(b.display);
    c.issue(collector).presented(0);
    collector.discarded({}, c.arrival + 5000, c.arrival + 6000);
    collector.begin({}, c.arrival, c.release).dropped();
    collector.begin({}, c.arrival, c.release).fallback();
    auto failed = c.issue(collector);
    failed.presented(0);
    failed.failed();
    auto snap = collector.snapshot();
    const auto &s = snap.summary;
    CHECK(s.frames == 7 && s.submitted == 4 && s.presented == 2 && s.skipped == 1);
    CHECK(s.discarded == 1 && s.dropped == 1 && s.fallback == 1 && s.failed == 1);
    CHECK(s.packetSamples == 2 && s.localSamples == 2 && s.gpuSamples == 2);
    CHECK(s.localP95Ms == 7.7 && s.packetP95Ms == 10 && s.gpuP95Ms == 0.8);
    CHECK(s.intervalSamples == 1 && s.intervalP95Ms == 16.667 && !s.gaps);
    CHECK(std::abs(s.presentedFps - 60.0) < 0.01);
    CHECK(std::abs(s.skipPercent - 100.0 / 3.0) < 0.01);
    collector.reset();
    CHECK(!collector.snapshot().summary.frames);
    collector.preparationFailed(a.timing);
    const auto failedSnapshot = collector.snapshot();
    CHECK(failedSnapshot.summary.failed == 1);
    CHECK(failedSnapshot.csv().find("1,1,0,500,1000,1200,1600,2200,,,,,,,1,failed,,") != std::string::npos);
    const auto csv = snap.csv();
    CHECK(csv.find("\n1,1,0,500,1000,1200,1600,2200,2300,2500,3000,3500,4300,10000,1,presented,,,,,,,0,0\n") != std::string::npos);
    CHECK(csv.find("61949") == std::string::npos && csv.find("857137") == std::string::npos);
    CHECK(csv.find(",discarded,") != std::string::npos && csv.find(",skipped,") != std::string::npos);
    CHECK(csv.find(",presented,16667,") != std::string::npos);
}

void gapAttribution()
{
    const char *labels[] = {"packet arrival", "packet collection", "assembly", "decoder input",
                            "decoder submission", "decode", "handoff", "pacer", "submission",
                            "GPU", "presentation"};
    for (int i = 0; i < 11; ++i) {
        FrameDiagnostics collector;
        Sample(start, 65535).show(collector);
        Sample(start + 16667, 0, i).show(collector);
        auto s = collector.snapshot().summary;
        CHECK(s.gaps == 1 && s.lastGap == labels[i]);
    }

    FrameDiagnostics collector;
    Sample(start, 1).show(collector);
    Sample(start + 50000, 2).show(collector);
    CHECK(collector.snapshot().summary.gaps == 0);
    Sample(start + 110000, 4).show(collector); // Missing source frame.
    CHECK(collector.snapshot().summary.lastGap == "unknown");
    Sample missing(start + 170000, 5);
    missing.timing.decoded = 0;
    missing.show(collector);
    CHECK(collector.snapshot().summary.lastGap == "unknown");
    Sample(start + 190000, 6).show(collector);
    Sample skipped(start + 210000, 7);
    skipped.timing.receiveWait = 63000;
    skipped.issue(collector).presented(0);
    Sample(start + 260000, 8).show(collector);
    CHECK(collector.snapshot().summary.lastGap == "unknown");
    CHECK(collector.snapshot().summary.gapsWithReceiveWait == 1);
    CHECK(collector.snapshot().summary.lastGapReceiveWaitUs == 63000);
    Sample(start + 290000, 9, 5).show(collector); // Multiple substantial delays.
    CHECK(collector.snapshot().summary.lastGap == "unknown");
    CHECK(collector.snapshot().summary.gaps == 4);
    CHECK(collector.snapshot().summary.gapsWithReceiveWait == 1);
    CHECK(collector.snapshot().summary.lastGapReceiveWaitUs == 0);
}

void receiveTiming()
{
    for (int path = 0; path < 4; ++path) {
        FrameDiagnostics trace;
        Sample a(start, 1), b(start + 16667, 2, 0), c(start + 16667, 3, 0);
        a.timing.received = start - 100;
        b.timing.received = path == 2 ? start + 16000 : b.timing.packet - 100;
        b.timing.mediaGap = path == 0 ? 65000 : path == 3 ? 0 : 8000;
        b.timing.videoGap = 71000;
        b.timing.receiveWait = 64000;
        c.timing.lost = 2;
        c.timing.superseded = 3;
        a.show(trace);
        b.show(trace);
        c.show(trace);
        const auto snap = trace.snapshot();
        const auto &s = snap.summary;
        const char *names[] = {"media receive", "video receive", "packet reordering", "unknown"};
        CHECK(s.lastGap == names[path] && s.gaps == 1);
        CHECK(s.lost == 2 && s.superseded == 3 && s.repeated == 1);
        CHECK(s.presented == 2 && s.intervalSamples == 1 && s.skipPercent > 33);
        CHECK(snap.csv().find("\n1,1,100,") != std::string::npos);
        CHECK(snap.csv(start - 200).find("\n1,1,200,") != std::string::npos);
    }
}

void percentilesAndClockValidation()
{
    FrameDiagnostics collector;
    for (int n = 1; n <= 20; ++n) {
        const uint64_t t = start + 17000 * n;
        auto ticket = collector.begin({}, t, t + 100);
        ticket.submitted(t - 1);
        ticket.presented(t + 10);
        ticket.submitted(t + 200);
        ticket.completed(t - 1);
        ticket.presented(t + 100);
        ticket.presented(t + n * 1000);
    }
    const auto s = collector.snapshot().summary;
    CHECK(s.localSamples == 20 && s.localP95Ms == 19);
    CHECK(!s.gpuSamples && !s.packetSamples && !s.skipped);
    CHECK(s.intervalSamples == 19 && s.intervalP95Ms == 18);
}

void recentPresentedFps()
{
    FrameDiagnostics trace;
    CHECK(!trace.recentPresentedFps(start));
    // The earlier 25 fps block must not dilute the last two seconds at 50 fps.
    for (int i = 0; i < 50; ++i)
        Sample(start + i * 40000, i).show(trace);
    for (int i = 0; i <= 100; ++i)
        Sample(start + 2000000 + i * 20000, i + 50).show(trace);
    const uint64_t end = start + 4010000;
    CHECK(trace.recentPresentedFps(end) == 50);
    CHECK(!trace.recentPresentedFps(end - 1));
    CHECK(!trace.recentPresentedFps(end + 500001));
    Sample(end + 600000, 151).show(trace);
    CHECK(!trace.recentPresentedFps(end + 610000));

    trace.segment();
    Sample a(end + 620000, 152), b(end + 660000, 154);
    a.show(trace);
    CHECK(!trace.recentPresentedFps(a.display));
    a.show(trace); // Repeated display timestamp.
    Sample(end + 640000, 153).issue(trace).presented(0);
    trace.discarded({}, end + 645000);
    trace.begin({}, end + 650000, end + 650001).dropped();
    b.show(trace);
    auto inFlight = Sample(end + 680000, 155).issue(trace);
    CHECK(trace.recentPresentedFps(end + 685000) == 25);
    inFlight.interrupted();
    CHECK(!trace.recentPresentedFps(end + 685000));
    Sample(end + 700000, 156).show(trace);
    CHECK(!trace.recentPresentedFps(end + 710000));
    Sample(end + 720000, 157).show(trace);
    CHECK(trace.recentPresentedFps(end + 730000) == 50);
    auto delayed = Sample(end + 740000, 158).issue(trace);
    Sample(end + 760000, 159).show(trace);
    CHECK(!trace.recentPresentedFps(end + 770000)); // No interval across a pending callback.
    delayed.presented(end + 750000);
    CHECK(trace.recentPresentedFps(end + 770000) == 50);
    trace.begin({}, end + 780000, end + 780001).fallback();
    CHECK(!trace.recentPresentedFps(end + 790000));
    trace.reset();
    CHECK(!trace.recentPresentedFps(end + 790000));
}

void lifetimeAndCapacity()
{
    FrameDiagnostics::Ticket late;
    late.presented(0);
    {
        FrameDiagnostics collector;
        Sample(start, 0).show(collector);
        late = Sample(start + 20000, 1).issue(collector);
        collector.segment();
        late.presented(0);
        Sample(start + 120000, 2).show(collector);
        collector.segment();
        Sample(start + 240000, 3).show(collector);
        auto s = collector.snapshot().summary;
        CHECK(s.presented == 3 && s.interrupted == 1 && !s.skipped && !s.gaps && !s.intervalSamples);
        CHECK(collector.snapshot().csv().find("\n4,3,240000,") != std::string::npos);
        late = Sample(start + 250000, 4).issue(collector);
        collector.reset();
        late.presented(0);
        CHECK(!collector.snapshot().summary.frames);
        late = Sample(start, 0).issue(collector);
        for (size_t i = 1; i < FrameDiagnostics::capacity; ++i)
            Sample(start + i * 16667, uint16_t(i)).show(collector);
        Sample newest(start + FrameDiagnostics::capacity * 16667, 4096);
        auto current = newest.issue(collector);
        late.presented(0);
        current.presented(newest.display);
        CHECK(std::abs(collector.recentPresentedFps(newest.display) - 60.0) < 0.01);
        s = collector.snapshot().summary;
        CHECK(s.frames == FrameDiagnostics::capacity && s.frames == s.presented && !s.skipped);
        late = Sample(start + 90000000, 0).issue(collector);
    }
    late.completed(start + 91000000);
    late.presented(0);
}

void concurrentCallbacks()
{
    FrameDiagnostics collector;
    std::vector<FrameDiagnostics::Ticket> tickets;
    for (int i = 0; i < 256; ++i)
        tickets.push_back(Sample(start + i * 16667, i).issue(collector));
    std::thread gpu([&] {
        for (size_t i = 0; i < tickets.size(); ++i)
            tickets[i].completed(start + i * 16667 + 4300);
    });
    std::thread display([&] {
        for (size_t i = tickets.size(); i-- > 0;)
            tickets[i].presented(start + i * 16667 + 10000);
    });
    auto snap = collector.snapshot();
    CHECK(snap.summary.frames == tickets.size());
    gpu.join();
    display.join();
    CHECK(std::abs(collector.recentPresentedFps(start + 255 * 16667 + 10000) - 60.0) < 0.01);
    const auto s = collector.snapshot().summary;
    CHECK(s.presented == tickets.size() && s.gpuSamples == tickets.size());
    CHECK(s.intervalSamples == tickets.size() - 1 && !s.gaps);
}
}

int main()
{
    coverageAndExport();
    gapAttribution();
    receiveTiming();
    percentilesAndClockValidation();
    recentPresentedFps();
    lifetimeAndCapacity();
    concurrentCallbacks();
    std::puts("Frame diagnostics passed.");
}
