// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "worker.hpp"

#include <utility>

namespace anoesis::gui
{

Worker::~Worker()
{
    if (thread.joinable())
    {
        thread.join();
    }
}

bool Worker::start(Job job)
{
    if (thread.joinable() || !job)
    {
        return false;
    }
    done.store(false, std::memory_order_relaxed);
    then = nullptr;
    // The job writes `then` before `done`, and poll() reads it after: the
    // release and acquire order them.
    thread = std::thread(
        [this, work = std::move(job)]
        {
            then = work();
            done.store(true, std::memory_order_release);
        });
    return true;
}

bool Worker::poll()
{
    if (!thread.joinable() || !done.load(std::memory_order_acquire))
    {
        return false;
    }
    return finish();
}

bool Worker::finish()
{
    if (!thread.joinable())
    {
        return false;
    }
    thread.join();
    const auto last = std::exchange(then, nullptr);
    if (last)
    {
        last();
    }
    return true;
}

} // namespace anoesis::gui
