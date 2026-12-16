// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include "presentationwait.h"

#include <cstdio>
#include <cstdlib>
#include <thread>

#define CHECK(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "line %d: %s\n", __LINE__, #condition); std::exit(1); \
} } while (0)

using Clock = PresentationWait::Clock;
using namespace std::chrono_literals;

int main()
{
    // Keep the same phase on exact boundaries, after missed frames and on reset.
    CHECK(PresentationWait::nextTarget(0, 1234, 100) == 1334);
    CHECK(PresentationWait::nextTarget(1250, 1234, 100) == 1250);
    CHECK(PresentationWait::nextTarget(1250, 1250, 100) == 1350);
    CHECK(PresentationWait::nextTarget(1250, 10000000001255ULL, 100) == 10000000001350ULL);
    CHECK(PresentationWait::nextTarget(1250, 1900, 0) == 1900);

    PresentationWait wait;
    CHECK(!wait.waitUntil(Clock::now()));
    // Updates before presentation coalesce and are consumed even with no delay.
    wait.interrupt();
    wait.interrupt();
    CHECK(wait.waitUntil(Clock::now()));
    CHECK(!wait.waitUntil(Clock::now()));
    wait.interrupt();
    CHECK(wait.waitUntil(Clock::now() + 5s));

    auto deadline = Clock::now() + 5s;
    std::thread ui([&wait] {
        std::this_thread::sleep_for(5ms);
        wait.interrupt();
    });
    const bool interrupted = wait.waitUntil(deadline);
    ui.join();
    CHECK(interrupted);
    CHECK(Clock::now() < deadline);

    // A notification racing the timeout must belong to exactly one wait.
    for (int i = 0; i < 32; ++i) {
        deadline = Clock::now() + 100us;
        std::thread racing([&wait, i] {
            if (i % 2)
                std::this_thread::sleep_for(100us);
            wait.interrupt();
        });
        const bool first = wait.waitUntil(deadline);
        racing.join();
        CHECK(wait.waitUntil(Clock::now()) != first);
        CHECK(!wait.waitUntil(Clock::now()));
    }

    // No stale timer or interrupt may end the following frame early.
    deadline = Clock::now() + 5ms;
    CHECK(!wait.waitUntil(deadline));
    CHECK(Clock::now() >= deadline);
    return 0;
}
