// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <utility>

#ifdef __APPLE__
#include <dispatch/dispatch.h>
#endif

// One presentation thread waits at a time. UI changes may arrive before
// that wait starts, including while a deferred swap is being queued.
class PresentationWait
{
public:
    using Clock = std::chrono::steady_clock;

#ifdef __APPLE__
    // macOS can coalesce a 10 ms condition wait by several milliseconds.
    // A strict one-shot timer wakes that same wait near the frame deadline.
    PresentationWait()
    {
        timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, DISPATCH_TIMER_STRICT,
                                       dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0));
        if (!timer)
            return;
        dispatch_set_context(timer, state.get());
        dispatch_source_set_event_handler_f(timer, [](void *context) {
            auto *s = static_cast<State *>(context);
            std::lock_guard<std::mutex> lock(s->mutex);
            s->changed.notify_one();
        });
        dispatch_source_set_cancel_handler_f(timer, [](void *context) {
            delete static_cast<State *>(context);
        });
        dispatch_resume(timer);
    }

    ~PresentationWait()
    {
        if (timer) {
            // The cancel handler runs after the last in-flight callback.
            state.release();
            dispatch_source_cancel(timer);
            dispatch_release(timer);
        }
    }
#endif

    void interrupt()
    {
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            state->pending = true;
        }
        state->changed.notify_one();
    }

    // Return true for a priority update. Only the presenter consumes it.
    bool waitUntil(Clock::time_point deadline)
    {
        std::unique_lock<std::mutex> lock(state->mutex);
        const auto now = Clock::now();
        if (!state->pending && deadline > now) {
#ifdef __APPLE__
            if (timer) {
                const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(deadline - now);
                dispatch_source_set_timer(timer, dispatch_time(DISPATCH_TIME_NOW, ns.count()), DISPATCH_TIME_FOREVER, 0);
            }
#endif
            // A timer notification from an earlier frame cannot end this wait.
            state->changed.wait_until(lock, deadline, [this, deadline] {
                return state->pending || Clock::now() >= deadline;
            });
#ifdef __APPLE__
            if (timer && state->pending)
                dispatch_source_set_timer(timer, DISPATCH_TIME_FOREVER, DISPATCH_TIME_FOREVER, 0);
#endif
        }
        return std::exchange(state->pending, false);
    }

    // Preserve the established cadence even after missing many frames.
    static uint64_t nextTarget(uint64_t target, uint64_t now, uint64_t interval)
    {
        if (!target || !interval)
            return now + interval;
        if (target > now)
            return target;
        return now + (interval - (now - target) % interval);
    }

private:
    struct State {
        std::mutex mutex;
        std::condition_variable changed;
        bool pending = false;
    };
    std::unique_ptr<State> state = std::make_unique<State>();
#ifdef __APPLE__
    dispatch_source_t timer;
#endif
};
