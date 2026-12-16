// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#include "../macos/AudioQueue.h"
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <thread>
#include <atomic>

static void check(bool ok) { if (!ok) std::abort(); }

// Model 10 ms decoder packets and 5 ms output requests. Delay, then release
// every packet intact. Compare against the old 80 -> 30 ms hard trim policy.
static void simulate(unsigned delayMs) {
    AudioQueue q;
    q.configure(2,48000);
    int16_t block[960];
    for (int i=0;i<480;++i) { block[2*i] = 10000; block[2*i+1] = -10000; }
    float left[240],right[240],last = 0;
    unsigned backlog = 0, before = 0, missing = 0, skipped = 0;
    float jump = 0;
    for (unsigned t=0;t<35000;t+=5) {
        if (!(t%10)) ++backlog;
        if (t%10000 < 5000 || t%10000 >= 5000+delayMs) {
            while (backlog) { --backlog; q.append(block,480); before += 480; }
        }
        if (before > 3840) { skipped += before-1440; before=1440; }
        if (before < 240) missing += 240-before;
        before -= std::min(before,240u);
        q.play(240,left,right);
        for (int f=0;f<240;++f) {
            check(left[f] == -right[f] && std::isfinite(left[f]));
            jump = std::max(jump,std::abs(left[f]-last));
            last=left[f];
        }
    }
    printf("%u ms bursts: previous missing %.1f ms, skipped %.1f ms; adaptive missing %.1f ms, skipped %.1f ms, max step %.4f\n",
        delayMs,missing/48.,skipped/48.,q.missing.load()/48.,q.trimmed.load()/48.,jump);
    check(!q.overflow && q.reserve <= 50 && !q.trimmed && q.queued < 80);
    if (delayMs <= 10) check(!q.missing && !q.underruns);
    if (delayMs) check(q.missing < missing+skipped);
    check(jump < 0.025f);
}

int main() {
    for (unsigned delay : {0u,10u,20u,40u,90u,100u}) simulate(delay);
    AudioQueue q;
    q.configure(1,48000);
    int16_t mono[480] = {};
    float out[512];
    for (int i=0;i<25;++i) q.append(mono,480);
    q.play(512,out,nullptr);
    check(q.trimmed > 0 && q.queued < 25);
    q.append(mono,17000);
    check(q.overflow == 17000);
    std::atomic<bool> go{false};
    std::thread producer([&] {
        while (!go.load()) std::this_thread::yield();
        for (int i=0;i<5000;++i) q.append(mono,480);
    });
    go = true;
    for (int i=0;i<5000;++i) q.play(512,out,nullptr);
    producer.join();
}
