// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The v3 oversampling options (M1.8 task 5, stage 1; docs/dsp/
// engine-oversampling.md): the library's Synth prepared at N times the host's
// rate, its events' offsets multiplied by N, and one decimator. Every
// candidate is a setting.
//
// - ratio, N: 1, 2, 4, 8 or 16. At 1 it is the Synth, to the bit (tested).
// - inside, how many of the seven effects run at N x, before the decimator:
//   * 7: the whole chain (each effect's own 2x or 4x on top);
//   * 3: the distortion, the phaser and the chorus, which oversample
//     themselves;
//   * 0: none, the voices alone. The global routes' sums stay in the Synth, so
//     this setting has none of their modulation.
// Main Volume, the meter and the guard run at the host's rate.

#pragma once

#include <anoesis/dsp/core/audio_block.hpp>
#include <anoesis/dsp/core/denormals.hpp>
#include <anoesis/dsp/core/process_spec.hpp>
#include <anoesis/dsp/effects/effects_chain.hpp>
#include <anoesis/dsp/engine/effects_stage.hpp>
#include <anoesis/dsp/engine/engine_event.hpp>
#include <anoesis/dsp/engine/synth.hpp>
#include <anoesis/dsp/oscillators/min_blep.hpp>
#include <anoesis/dsp/output/main_volume.hpp>
#include <anoesis/dsp/output/output_guard.hpp>
#include <anoesis/dsp/output/peak_meter.hpp>
#include <anoesis/dsp/resampling/halfband.hpp>

#include <anoesis/test/buffer.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace anoesis::test::os
{

namespace dsp = anoesis::dsp;
namespace lib = anoesis::dsp::engine;

/// 4x <-> 8x and 8x <-> 16x, for the same band and at least 100 dB, from
/// tools/design/halfband_iir.py's design(): 140.3 and 128.9 dB.
inline constexpr std::array<float, 3> stage3{5.520209670e-02f, 2.413998395e-01f, 6.451277137e-01f};
inline constexpr std::array<float, 2> stage4{1.069406122e-01f, 5.304659009e-01f};

/// One channel, from N x (a power of two, up to 16) to the host's rate. The
/// states are flushed every 64 host samples counted from reset().
class DecimatorChannel
{
public:
    void reset() noexcept
    {
        s1.reset();
        s2.reset();
        s3.reset();
        s4.reset();
        count = 0;
    }

    /// `in` is N x `out`'s length, and is overwritten.
    void process(std::span<float> in, std::span<float> out, std::size_t ratio) noexcept
    {
        std::size_t from = 0;
        while (from < out.size())
        {
            const auto n = std::min(out.size() - from, dsp::flushGridSamples - count);
            auto high = in.subspan(from * ratio, n * ratio);
            for (auto r = ratio; r > 1; r /= 2)
            {
                halve(high, r);
                high = high.first(high.size() / 2);
            }
            std::ranges::copy(high, out.begin() + static_cast<std::ptrdiff_t>(from));
            from += n;
            count += n;
            if (count == dsp::flushGridSamples)
            {
                count = 0;
                s1.flushStates();
                s2.flushStates();
                s3.flushStates();
                s4.flushStates();
            }
        }
    }

    [[nodiscard]] bool isAtRest() const noexcept
    {
        return s1.isAtRest() && s2.isAtRest() && s3.isAtRest() && s4.isAtRest();
    }

private:
    template <typename Stage>
    static void run(Stage& s, std::span<float> x) noexcept
    {
        for (std::size_t i = 0; i < x.size() / 2; ++i)
        {
            x[i] = s.process(x[2 * i], x[(2 * i) + 1]);
        }
    }
    void halve(std::span<float> x, std::size_t ratio) noexcept
    {
        switch (ratio)
        {
        case 2:
            run(s1, x);
            break;
        case 4:
            run(s2, x);
            break;
        case 8:
            run(s3, x);
            break;
        default:
            run(s4, x);
            break;
        }
    }

    dsp::HalfbandDownsampler<8> s1{dsp::halfband::stage1};
    dsp::HalfbandDownsampler<4> s2{dsp::halfband::stage2};
    dsp::HalfbandDownsampler<3> s3{stage3};
    dsp::HalfbandDownsampler<2> s4{stage4};
    std::size_t count = 0;
};

/// The decimator's delay at low frequencies, in host samples.
[[nodiscard]] inline float decimatorDelay(std::size_t ratio) noexcept
{
    const std::array delays{
        dsp::halfband::groupDelayAtDc(dsp::halfband::stage1),
        dsp::halfband::groupDelayAtDc(dsp::halfband::stage2),
        dsp::halfband::groupDelayAtDc(stage3),
        dsp::halfband::groupDelayAtDc(stage4),
    };
    float total = 0.0f;
    float rate = 2.0f;
    for (std::size_t i = 0; i < delays.size() && rate <= static_cast<float>(ratio); ++i)
    {
        total += (delays[i] - 1.0f) / rate;
        rate *= 2.0f;
    }
    return total;
}

struct Settings
{
    std::size_t ratio = 1;
    std::size_t inside = dsp::effects::MasterEffects::size;
};

class OversampledSynth
{
public:
    static constexpr std::size_t eventRoom = 65536;

    OversampledSynth(const dsp::MinBlepTable& table, const Settings& s)
        : settings(s), synth(std::make_unique<lib::Synth>(table)), after(std::make_unique<lib::EffectsStage>())
    {
    }

    [[nodiscard]] lib::Synth& engine() noexcept
    {
        return *synth;
    }
    [[nodiscard]] std::size_t guardCount() const noexcept
    {
        return guard.count() + synth->guardCount();
    }
    [[nodiscard]] bool isAtRest() const noexcept
    {
        return synth->isAtRest() && after->effects().isAtRest() && left.isAtRest() && right.isAtRest();
    }

    void setImmediately(lib::Param p, float value, std::uint8_t index = 0) noexcept
    {
        if (p == lib::Param::mainVolume)
        {
            volume.setGainImmediately(value);
        }
        else if (isAfter(p))
        {
            after->setImmediately(p, value, index);
        }
        else
        {
            synth->setImmediately(p, value, index);
        }
    }

    void prepare(const dsp::ProcessSpec& spec)
    {
        const dsp::ProcessSpec stereo{
            .sampleRate = spec.sampleRate,
            .maxBlockSize = spec.maxBlockSize,
            .numChannels = 2,
        };
        synth->prepare({
            .sampleRate = spec.sampleRate * static_cast<float>(settings.ratio),
            .maxBlockSize = spec.maxBlockSize * settings.ratio,
            .numChannels = 2,
        });
        after->prepare(stereo);
        volume.prepare(stereo);
        peakMeter.prepare(stereo);
        guard.prepare(stereo);
        high = Buffer{2, spec.maxBlockSize * settings.ratio};
        inner.reserve(eventRoom);
        outer.reserve(eventRoom);
        left.reset();
        right.reset();
        clock = 0;
    }

    /// At most prepare()'s block.
    void process(const dsp::AudioBlock& out, std::span<const lib::EngineEvent> events)
    {
        const dsp::ScopedFlushDenormals noDenormals;
        const auto n = out.numSamples();
        inner.clear();
        outer.clear();
        for (const auto& e : events)
        {
            take(e);
        }
        const auto block = high.block().subBlock(0, n * settings.ratio);
        synth->process(block, inner);
        left.process(block.channel(0), out.channel(0), settings.ratio);
        right.process(block.channel(1), out.channel(1), settings.ratio);
        after->process(out, outer, 0, clock, {});
        runOutput(out, events);
        clock += n;
    }

private:
    [[nodiscard]] bool isAfter(lib::Param p) const noexcept
    {
        return lib::isEffectParam(p) && lib::effectOf(p) >= settings.inside;
    }

    void take(const lib::EngineEvent& e)
    {
        const bool isParam = e.kind == lib::EventKind::parameter;
        if (isParam && e.param == lib::Param::mainVolume)
        {
            return; // runOutput()
        }
        if (e.kind == lib::EventKind::tempo || (isParam && isAfter(e.param)))
        {
            outer.push_back(e);
        }
        if (!isParam || !isAfter(e.param))
        {
            inner.push_back(e);
            inner.back().offset *= settings.ratio;
            inner.back().note.offset *= settings.ratio;
        }
    }

    void runOutput(const dsp::AudioBlock& out, std::span<const lib::EngineEvent> events)
    {
        const auto n = out.numSamples();
        std::size_t from = 0;
        const auto stage = [&](std::size_t to)
        {
            if (to > from)
            {
                const auto piece = out.subBlock(from, to - from);
                volume.process(piece);
                peakMeter.process(piece);
                guard.process(piece);
                from = to;
            }
        };
        for (const auto& e : events)
        {
            if (e.kind == lib::EventKind::parameter && e.param == lib::Param::mainVolume)
            {
                stage(std::min(e.offset, n));
                volume.setGain(e.value);
            }
        }
        stage(n);
    }

    Settings settings;
    std::unique_ptr<lib::Synth> synth;
    std::unique_ptr<lib::EffectsStage> after;
    DecimatorChannel left;
    DecimatorChannel right;
    dsp::MainVolume volume;
    dsp::StereoPeakMeter peakMeter;
    dsp::OutputGuard guard;
    Buffer high{2, 1};
    std::vector<lib::EngineEvent> inner;
    std::vector<lib::EngineEvent> outer;
    std::uint64_t clock = 0;
};

} // namespace anoesis::test::os
