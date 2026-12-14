// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <atomic>
#include <functional>
#include <thread>

namespace anoesis::gui
{

/// One job at a time on a thread of its own, its result applied on the
/// message thread (M1.11 task 5, docs/gui/browser.md#as-built): an editor's
/// file work that would stall the message thread for a tenth of a second (a
/// bank's save, first load and export; an import of many files). The job
/// returns what is left to do on the message thread, which poll() runs at the
/// editor's tick. Never the audio thread's.
class Worker
{
public:
    /// The job's part on its own thread, returning the part for the message
    /// thread (may be empty).
    using Job = std::function<std::function<void()>()>;

    Worker() = default;
    Worker(const Worker&) = delete;
    Worker& operator=(const Worker&) = delete;
    Worker(Worker&&) = delete;
    Worker& operator=(Worker&&) = delete;
    /// Waits for a job still running; its message-thread part is dropped
    /// (call finish() first to run it).
    ~Worker();

    /// Starts a job; false, and nothing started, while one is running or its
    /// result hasn't been taken.
    bool start(Job job);
    /// Whether a job is running or waits for poll().
    [[nodiscard]] bool busy() const noexcept
    {
        return thread.joinable();
    }
    /// The message thread: a finished job's last part run. True if one ran.
    bool poll();
    /// The message thread: waits for the job, then runs its last part. True
    /// if one ran.
    bool finish();

private:
    std::thread thread;
    std::function<void()> then;
    std::atomic<bool> done{false};
};

} // namespace anoesis::gui
