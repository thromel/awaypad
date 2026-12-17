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
    check(q.concealed + q.unfilled == q.missing);
    if (delayMs <= 10) check(!q.missing && !q.underruns);
    if (delayMs) check(q.missing < missing+skipped);
    check(jump < 0.025f);
}

// 440 Hz, opposite polarity. A short gap must carry the waveform through
// recovery. A prolonged outage must reach silence and stay there.
static void outage(unsigned rate, unsigned duration, bool mute) {
    AudioQueue q;
    q.configure(2,rate);
    int16_t block[960];
    float l[240],r[240],previous=0;
    float peakStep=0, energy=0;
    unsigned n=rate/200, index=0, held=0;
    for (unsigned t=0;t<1000;t+=5) {
        if (!(t%10)) ++held;
        if (t<300 || t>=300+duration) {
            while (held) {
                for (unsigned i=0;i<2*n;++i) {
                    block[2*i]=int16_t(12000*std::sin(2*M_PI*440*(index++)/rate));
                    block[2*i+1]=-block[2*i];
                }
                q.append(block,n*2);
                --held;
            }
        }
        q.volume = mute && t>=300 && t<300+duration ? 0 : 128;
        q.play(n,l,r);
        for (unsigned i=0;i<n;++i) {
            check(std::isfinite(l[i]) && l[i]==-r[i]);
            if (t>=320 && t<360) energy+=l[i]*l[i];
            if (t>=300 && t<300+duration && (mute || t>=400)) check(!l[i]);
            peakStep=std::max(peakStep,std::abs(l[i]-previous));
            previous=l[i];
        }
    }
    check(q.underruns==1 && q.concealed>0 && q.missing==q.concealed+q.unfilled);
    if (!mute) check(energy>10 && peakStep<0.10);
    if (duration<90) check(!q.unfilled && !q.trimmed);
    else check(q.unfilled && q.concealed==rate*80/1000);
}

// A previous one-minute session starved for 32–62 ms at a time. Replay
// the six durations on a stereo tone without storing any game audio.
static void replay() {
    unsigned covered = 0;
    for (unsigned gap : {1774u,1538u,1849u,2527u,1696u,2969u}) {
        AudioQueue q;
        q.configure(2,48000);
        int16_t input[4800];
        for (int f=0;f<2400;f++) {
            input[2*f]=int16_t(8000*std::sin(2*M_PI*f/100));
            input[2*f+1]=-input[2*f];
        }
        float l[3000],r[3000];
        q.append(input,2400);
        q.play(1200,l,r);
        q.play(1199,l,r);
        q.play(gap,l,r);
        check(q.missing==gap && q.concealed==gap && !q.unfilled);
        for (unsigned i=0;i<gap;++i) check(l[i]==-r[i] && std::isfinite(l[i]));
        for (unsigned i=0;i+100<=gap;i+=100) {
            float energy = 0;
            for (unsigned j=i;j<i+100;j++) energy+=l[j]*l[j];
            check(energy>0.1f);
        }
        q.append(input,2400);
        q.play(240,l,r);
        check(!q.trimmed && q.underruns==1 && q.missing==gap);
        covered+=q.concealed;
    }
    printf("Six simulated gaps, %.2f ms covered on stereo tone\n",covered/48.);
}

// Keep two packets queued so playback runs at exactly 1x. Distinct
// channels and a non-divisor of the ring size expose split-copy mistakes.
static void wrap(unsigned channels) {
    AudioQueue q;
    q.configure(channels,48000);
    constexpr unsigned n = 480;
    int16_t block[2*n];
    float left[n], right[n];
    auto value = [](unsigned index, unsigned c) -> int16_t {
        return int((index*109 + c*12345) % 60000) - 30000;
    };
    for (unsigned packet = 0; packet < 150; ++packet) {
        for (unsigned i = 0; i < n; ++i)
            for (unsigned c = 0; c < channels; ++c)
                block[i*channels+c] = value(packet*n+i,c);
        q.append(block,n);
        if (!packet) continue;
        q.play(n,left,channels == 2 ? right : nullptr);
        if (packet == 1) continue; // Initial fade-in
        for (unsigned i = 0; i < n; ++i) {
            unsigned index = (packet-1)*n+i;
            check(left[i] == value(index,0)/32768.f);
            if (channels == 2) check(right[i] == value(index,1)/32768.f);
        }
    }
    check(!q.missing && !q.trimmed && !q.overflow);
}

int main() {
    wrap(1);
    wrap(2);
    replay();
    for (unsigned rate : {24000u,48000u}) {
        outage(rate,70,false);
        outage(rate,70,true);
        outage(rate,135,false);
    }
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
