// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "host_contract.hpp"

#include <anoesis/dsp/control/host_tempo.hpp>
#include <anoesis/dsp/control/note_value.hpp>
#include <anoesis/dsp/effects/delay.hpp>
#include <anoesis/dsp/effects/reverb.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <optional>

namespace brutalis
{

namespace
{

namespace fx = anoesis::dsp::effects;
using anoesis::dsp::engine::Param;

/// The parameters a tail reads.
constexpr std::array tailParams{
    Param::ampRelease, Param::reverbOn,      Param::reverbSize, Param::reverbPredelay, Param::reverbMix, Param::delayOn,
    Param::delaySync,  Param::delaySyncTime, Param::delayTime,  Param::delayFeedback,  Param::delayMix,
};

/// The engine's switches: on above 0.5.
[[nodiscard]] bool on(float value) noexcept
{
    return value > 0.5f;
}

/// The engine's list entries: the value held to the list, truncated.
[[nodiscard]] std::size_t listIndex(float value, std::size_t count) noexcept
{
    const float held = std::clamp(value, 0.0f, static_cast<float>(count - 1));
    return held > 0.0f ? static_cast<std::size_t>(held) : 0;
}

/// An effect's wet level at Dry/Wet `mix` (equal power, both effects), dB;
/// none when it is dry.
[[nodiscard]] std::optional<double> wetDb(float mix) noexcept
{
    const double wet = std::sin(0.5 * std::numbers::pi * std::clamp(static_cast<double>(mix), 0.0, 1.0));
    if (wet <= 0.0)
    {
        return std::nullopt;
    }
    return 20.0 * std::log10(wet);
}

/// The reverb, on and wet: after its PreDelay, it falls 60 dB in its Size's
/// T60.
struct Reverb
{
    double predelay = 0.0; ///< s
    double rate = 0.0;     ///< dB/s
    double wet = 0.0;      ///< dB
};

/// The delay, on and wet: echoes `seconds` apart, each `perEcho` dB under
/// the one before (0 echoes after the first at Feedback 0).
struct Delay
{
    double seconds = 0.0;
    double perEcho = 0.0; ///< dB; infinite at Feedback 0
    double wet = 0.0;     ///< dB
};

[[nodiscard]] std::optional<Reverb> reverbOf(const TailPatch& p) noexcept
{
    const auto wet = wetDb(p.reverbMix);
    if (!p.reverbOn || !wet)
    {
        return std::nullopt;
    }
    const double t60 = fx::reverbDecaySecondsFor(std::clamp(p.reverbSize, 0.0f, 1.0f));
    return Reverb{
        .predelay =
            std::clamp(static_cast<double>(p.reverbPredelayMs), 0.0, static_cast<double>(fx::reverbMaxPredelayMs)) /
            1000.0,
        .rate = 60.0 / t60,
        .wet = *wet,
    };
}

[[nodiscard]] std::optional<Delay> delayOf(const TailPatch& p, double bpm) noexcept
{
    const auto wet = wetDb(p.delayMix);
    if (!p.delayOn || !wet)
    {
        return std::nullopt;
    }
    // The tempo as the engine keeps it: a positive, finite one, held to its
    // range; 120 BPM otherwise.
    anoesis::dsp::HostTempo tempo;
    tempo.report(bpm);
    double longest = 0.0;
    for (std::size_t side = 0; side < p.delaySeconds.size(); ++side)
    {
        const double s = p.delaySync
                             ? anoesis::dsp::noteSeconds(fx::delaySyncNoteValues[p.delaySyncTimes[side]], tempo.bpm())
                             : static_cast<double>(p.delaySeconds[side]);
        longest = std::max(
            longest, std::clamp(s, static_cast<double>(fx::delayMinSeconds), static_cast<double>(fx::delayMaxSeconds)));
    }
    const double k =
        static_cast<double>(fx::delayMaxFeedback) * std::clamp(static_cast<double>(p.delayFeedback), 0.0, 1.0);
    return Delay{
        .seconds = longest,
        .perEcho = k > 0.0 ? -20.0 * std::log10(k) : std::numeric_limits<double>::infinity(),
        .wet = *wet,
    };
}

/// The dB a tail falls from its start: tailHeadroomDb less the wet levels.
[[nodiscard]] double fall(double wet) noexcept
{
    return std::max(0.0, tailHeadroomDb + wet);
}

/// The reverb's tail, through the delay dry.
[[nodiscard]] double alone(const Reverb& r) noexcept
{
    return r.predelay + (fall(r.wet) / r.rate);
}

/// The delay's echoes of the dry sound: the first, then as many more as it
/// takes to fall that far.
[[nodiscard]] double alone(const Delay& d) noexcept
{
    const double more = std::isfinite(d.perEcho) ? std::ceil(fall(d.wet) / d.perEcho) : 0.0;
    return d.seconds * (1.0 + more);
}

/// The reverb's tail through the delay's echoes. Echo n of what the reverb
/// gave at s sounds at s + nT, under the start by rate x s + n x perEcho:
/// at t, each is under it by the slower of the two rates (perEcho / T a
/// second) x (t - T) at least. Their sum is louder than one by the weight
/// of a geometric series of ratio 10^(-|perEcho - rate x T| / 20), at most
/// the number of echoes that sound while either tail lasts.
[[nodiscard]] double through(const Reverb& r, const Delay& d) noexcept
{
    const double f = fall(r.wet + d.wet);
    if (!std::isfinite(d.perEcho))
    {
        return r.predelay + d.seconds + (f / r.rate);
    }
    const double slower = std::min(r.rate, d.perEcho / d.seconds);
    const double gap = std::abs(d.perEcho - (r.rate * d.seconds));
    const double count = 1.0 + (std::max(alone(r), alone(d)) / d.seconds);
    const double weight = gap > 0.0 ? std::min(1.0 / (1.0 - std::pow(10.0, -gap / 20.0)), count) : count;
    return r.predelay + d.seconds + ((f + (20.0 * std::log10(weight))) / slower);
}

} // namespace

bool TailPatch::reads(Param p) noexcept
{
    // Not ranges::contains: libstdc++ 12 lacks it (tools/check-portability.sh).
    return std::ranges::find(tailParams, p) != tailParams.end();
}

void TailPatch::set(Param p, std::size_t index, float value) noexcept
{
    // Branches, not a switch: the plugin's warnings ask a switch over Param
    // to name all of them.
    const auto side = std::min<std::size_t>(index, 1);
    if (p == Param::ampRelease)
    {
        ampReleaseSeconds[side] = value;
    }
    else if (p == Param::reverbOn)
    {
        reverbOn = on(value);
    }
    else if (p == Param::reverbSize)
    {
        reverbSize = value;
    }
    else if (p == Param::reverbPredelay)
    {
        reverbPredelayMs = value;
    }
    else if (p == Param::reverbMix)
    {
        reverbMix = value;
    }
    else if (p == Param::delayOn)
    {
        delayOn = on(value);
    }
    else if (p == Param::delaySync)
    {
        delaySync = on(value);
    }
    else if (p == Param::delaySyncTime)
    {
        delaySyncTimes[side] = listIndex(value, fx::delaySyncNoteValues.size());
    }
    else if (p == Param::delayTime)
    {
        delaySeconds[side] = value;
    }
    else if (p == Param::delayFeedback)
    {
        delayFeedback = value;
    }
    else if (p == Param::delayMix)
    {
        delayMix = value;
    }
}

double tailSeconds(const TailPatch& patch, double bpm) noexcept
{
    const double release =
        std::max(0.0, static_cast<double>(std::max(patch.ampReleaseSeconds[0], patch.ampReleaseSeconds[1])));
    const auto reverb = reverbOf(patch);
    const auto delay = delayOf(patch, bpm);
    double effects = 0.0;
    if (reverb)
    {
        effects = std::max(effects, alone(*reverb));
    }
    if (delay)
    {
        effects = std::max(effects, alone(*delay));
    }
    if (reverb && delay)
    {
        effects = std::max(effects, through(*reverb, *delay));
    }
    return release + effects + tailMarginSeconds;
}

} // namespace brutalis
