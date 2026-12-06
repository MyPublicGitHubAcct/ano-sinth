// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <anoesis/dsp/core/audio_block.hpp>
#include <anoesis/dsp/engine/engine_event.hpp>
#include <anoesis/dsp/engine/synth.hpp>

#include <cstddef>
#include <vector>

namespace brutalis
{

/// A host block's engine events in a buffer of fixed capacity, and the engine
/// rendered over the block (docs/interop/parameters.md#as-built). When the
/// buffer is full, the block is rendered in pieces: a piece ends before every
/// event at the sample that didn't fit, so the output is what an unbounded
/// buffer gives, to the bit, and no event is dropped. Allocates only at
/// construction.
class EngineFeed
{
public:
    /// `capacity` events per Synth::process() call (at least 1).
    explicit EngineFeed(std::size_t capacity);

    /// Starts a block: the engine and the host's output.
    void begin(anoesis::dsp::engine::Synth& engine, const anoesis::dsp::AudioBlock& out) noexcept;
    /// An event at sample `at` of the block (clamped to it). Events come in
    /// order of `at`.
    void add(std::size_t at, const anoesis::dsp::engine::EngineEvent& event) noexcept;
    /// Renders the rest of the block.
    void finish() noexcept;

    [[nodiscard]] std::size_t capacity() const noexcept
    {
        return events.size();
    }
    /// Synth::process() calls in the last block.
    [[nodiscard]] std::size_t pieces() const noexcept
    {
        return pieceCount;
    }

private:
    void flush(std::size_t to) noexcept;
    void split(std::size_t at) noexcept;

    std::vector<anoesis::dsp::engine::EngineEvent> events;
    std::size_t count = 0;
    std::size_t from = 0; ///< the current piece's first sample
    std::size_t pieceCount = 0;
    anoesis::dsp::engine::Synth* synth = nullptr;
    anoesis::dsp::AudioBlock block;
};

} // namespace brutalis
