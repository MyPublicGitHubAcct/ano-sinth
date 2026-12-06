// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "engine_feed.hpp"

#include <algorithm>
#include <span>

namespace brutalis
{

EngineFeed::EngineFeed(std::size_t capacity) : events(std::max<std::size_t>(capacity, 1)) {}

void EngineFeed::begin(anoesis::dsp::engine::Synth& engine, const anoesis::dsp::AudioBlock& out) noexcept
{
    synth = &engine;
    block = out;
    count = 0;
    from = 0;
    pieceCount = 0;
}

void EngineFeed::add(std::size_t at, const anoesis::dsp::engine::EngineEvent& event) noexcept
{
    at = std::clamp(at, from, block.numSamples());
    if (count == events.size())
    {
        split(at);
    }
    auto& e = events[count++];
    e = event;
    e.offset = at - from;
}

void EngineFeed::finish() noexcept
{
    flush(block.numSamples());
}

void EngineFeed::flush(std::size_t to) noexcept
{
    synth->process(block.subBlock(from, to - from), std::span{events.data(), count});
    count = 0;
    ++pieceCount;
}

void EngineFeed::split(std::size_t at) noexcept
{
    // The piece ends before every event at `at`: the engine applies an event
    // at or past a block's end at its last sample, one sample early. Those
    // events move to the next piece's start.
    const auto local = at - from;
    std::size_t first = count;
    while (first > 0 && events[first - 1].offset >= local)
    {
        --first;
    }
    const auto carried = count - first;
    if (first > 0)
    {
        synth->process(block.subBlock(from, local), std::span{events.data(), first});
        ++pieceCount;
        std::move(events.begin() + static_cast<std::ptrdiff_t>(first),
                  events.begin() + static_cast<std::ptrdiff_t>(count), events.begin());
        for (std::size_t i = 0; i < carried; ++i)
        {
            events[i].offset = 0;
        }
        count = carried;
        from = at;
        return;
    }
    // Every event waiting is at `at`: render up to it, then the events alone
    // in an empty piece, where the engine applies them at the next piece's
    // first sample, `at` itself.
    if (local > 0)
    {
        synth->process(block.subBlock(from, local), {});
        ++pieceCount;
        for (std::size_t i = 0; i < count; ++i)
        {
            events[i].offset = 0;
        }
    }
    from = at;
    flush(at);
}

} // namespace brutalis
