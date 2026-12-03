// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include <anoesis/dsp/core/denormals.hpp>
#include <anoesis/dsp/effects/eq.hpp>
#include <anoesis/dsp/math/fast_math.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>

namespace anoesis::dsp::effects
{

// --- The grid and the shelves ---------------------------------------------------------------------

EqGrid eqPeakGrid(double rate) noexcept
{
    EqGrid grid{};
    const double highHz = 0.5 * rate;
    const auto steps = static_cast<double>(eqGridPoints - 2);
    for (std::size_t i = 1; i < eqGridPoints; ++i)
    {
        const double t = static_cast<double>(i - 1) / steps;
        const double hz = eqLowestGridHz * std::pow(highHz / eqLowestGridHz, t);
        const double w = 2.0 * std::numbers::pi * hz / rate;
        auto& p = grid[i];
        p.nyquist = i + 1 == eqGridPoints && !(hz < 0.5 * rate);
        p.t = p.nyquist ? 0.0f : static_cast<float>(std::tan(0.5 * w));
        p.c1 = static_cast<float>(2.0 * std::sin(0.5 * w) * std::sin(0.5 * w));
        p.sin = p.nyquist ? 0.0f : static_cast<float>(std::sin(w));
    }
    return grid;
}

MatchedShelf::Coefficients MatchedShelf::design(ShelfSide side, float gain, float hz, float rate) noexcept
{
    Coefficients c{.gain = gain};
    if (!(gain > 1.0f))
    {
        return c; // the identity, to the bit
    }
    const bool bass = side == ShelfSide::bass;
    const float wc = 2.0f * std::numbers::pi_v<float> * hz;
    const auto mag2 = [&](float w)
    {
        const float w2 = w * w;
        const float wc2 = wc * wc;
        const float g2 = gain * gain;
        return bass ? (w2 + (g2 * wc2)) / (w2 + wc2) : ((g2 * w2) + wc2) / (w2 + wc2);
    };
    const float h0 = bass ? gain : 1.0f;
    const float nyquist = std::numbers::pi_v<float> * rate;
    const float hPi2 = mag2(nyquist);
    // The shelf's midpoint (the geometric mean of its pole and zero), or
    // fs/4 if that is lower.
    const float mid = bass ? wc * std::sqrt(gain) : wc / std::sqrt(gain);
    const float wm = std::min(mid / rate, 0.5f * std::numbers::pi_v<float>);
    // Matching |H|^2 at DC, wm and Nyquist leaves ((1 + a1) / (1 - a1))^2 =
    // tan^2(wm / 2) (|H(wm)|^2 - |H(pi)|^2) / (|H(0)|^2 - |H(wm)|^2), from
    // which the gain cancels for either shelf: only the pole sets a1.
    const float om = wm * rate;
    const float t = std::tan(0.5f * wm) * wc *
                    std::sqrt(((nyquist * nyquist) - (om * om)) / ((om * om) * ((nyquist * nyquist) + (wc * wc))));
    c.a1 = (t - 1.0f) / (t + 1.0f);
    c.onePlusA1 = 2.0f * t / (t + 1.0f);
    c.sum = h0 * c.onePlusA1;
    const float difference = std::sqrt(hPi2) * (2.0f / (t + 1.0f));
    c.b0 = 0.5f * (c.sum + difference);
    c.b1 = 0.5f * (c.sum - difference);
    return c;
}

void MatchedShelf::flush(State& st) noexcept
{
    st.x1 = flushDenormal(st.x1);
    st.y1 = flushDenormal(st.y1);
}

SvfShelf::Coefficients SvfShelf::design(ShelfSide side, float gain, float hz, float rate) noexcept
{
    // Warped at the knob's frequency, the shelf's corner.
    const float g = std::tan(std::numbers::pi_v<float> * std::min(hz, eqHighestWarpFraction * rate) / rate);
    constexpr float k = 2.0f * damping;
    Coefficients c{.gain = gain, .g = g};
    c.a1 = 1.0f / (1.0f + (g * (g + k)));
    c.a2 = g * c.a1;
    c.a3 = g * c.a2;
    c.lpMix = side == ShelfSide::bass ? gain - 1.0f : 0.0f;
    c.hpMix = side == ShelfSide::treble ? gain - 1.0f : 0.0f;
    c.bpMix = k * (std::sqrt(gain) - 1.0f);
    return c;
}

void SvfShelf::flush(State& st) noexcept
{
    st.ic1 = flushDenormal(st.ic1);
    st.ic2 = flushDenormal(st.ic2);
}

// --- The EQ ---------------------------------------------------------------------------------------

namespace
{

[[nodiscard]] bool same(float a, float b) noexcept
{
    return a <= b && a >= b;
}

/// A mode's output for one channel: bass, then treble.
template <EqShelf Shelf, typename Mode>
[[nodiscard]] float runMode(Mode& m, std::size_t c, float x) noexcept
{
    auto& st = m.states[c];
    return Shelf::process(st[1], m.bands[1], Shelf::process(st[0], m.bands[0], x));
}

} // namespace

template <EqShelf OnePole, EqShelf TwoPole>
BasicEqualizer<OnePole, TwoPole>::BasicEqualizer() noexcept
{
    fade.setCurrentAndTarget(1.0f);
    bassLog2.setCurrentAndTarget(std::log2(110.0f));
    trebleLog2.setCurrentAndTarget(std::log2(3520.0f));
}

template <EqShelf OnePole, EqShelf TwoPole>
void BasicEqualizer<OnePole, TwoPole>::setBass(float db) noexcept
{
    bassDb.setTarget(std::clamp(db, 0.0f, eqMaxBoostDb));
}

template <EqShelf OnePole, EqShelf TwoPole>
void BasicEqualizer<OnePole, TwoPole>::setBassImmediately(float db) noexcept
{
    bassDb.setCurrentAndTarget(std::clamp(db, 0.0f, eqMaxBoostDb));
}

template <EqShelf OnePole, EqShelf TwoPole>
void BasicEqualizer<OnePole, TwoPole>::setBassFrequency(float hz) noexcept
{
    bassLog2.setTarget(std::log2(std::clamp(hz, eqLowestBassHz, eqHighestBassHz)));
}

template <EqShelf OnePole, EqShelf TwoPole>
void BasicEqualizer<OnePole, TwoPole>::setBassFrequencyImmediately(float hz) noexcept
{
    bassLog2.setCurrentAndTarget(std::log2(std::clamp(hz, eqLowestBassHz, eqHighestBassHz)));
}

template <EqShelf OnePole, EqShelf TwoPole>
void BasicEqualizer<OnePole, TwoPole>::setTreble(float db) noexcept
{
    trebleDb.setTarget(std::clamp(db, 0.0f, eqMaxBoostDb));
}

template <EqShelf OnePole, EqShelf TwoPole>
void BasicEqualizer<OnePole, TwoPole>::setTrebleImmediately(float db) noexcept
{
    trebleDb.setCurrentAndTarget(std::clamp(db, 0.0f, eqMaxBoostDb));
}

template <EqShelf OnePole, EqShelf TwoPole>
void BasicEqualizer<OnePole, TwoPole>::setTrebleFrequency(float hz) noexcept
{
    trebleLog2.setTarget(std::log2(std::clamp(hz, eqLowestTrebleHz, eqHighestTrebleHz)));
}

template <EqShelf OnePole, EqShelf TwoPole>
void BasicEqualizer<OnePole, TwoPole>::setTrebleFrequencyImmediately(float hz) noexcept
{
    trebleLog2.setCurrentAndTarget(std::log2(std::clamp(hz, eqLowestTrebleHz, eqHighestTrebleHz)));
}

template <EqShelf OnePole, EqShelf TwoPole>
void BasicEqualizer<OnePole, TwoPole>::setTwoPole(bool on) noexcept
{
    mode.setTarget(on ? 1.0f : 0.0f);
}

template <EqShelf OnePole, EqShelf TwoPole>
void BasicEqualizer<OnePole, TwoPole>::setTwoPoleImmediately(bool on) noexcept
{
    mode.setCurrentAndTarget(on ? 1.0f : 0.0f);
}

template <EqShelf OnePole, EqShelf TwoPole>
void BasicEqualizer<OnePole, TwoPole>::setEnabled(bool on) noexcept
{
    if (on == isOn)
    {
        return;
    }
    isOn = on;
    fade.setTarget(on ? 1.0f : 0.0f);
}

template <EqShelf OnePole, EqShelf TwoPole>
void BasicEqualizer<OnePole, TwoPole>::setEnabledImmediately(bool on) noexcept
{
    isOn = on;
    fade.setCurrentAndTarget(on ? 1.0f : 0.0f);
    running = running && on;
}

template <EqShelf OnePole, EqShelf TwoPole>
bool BasicEqualizer<OnePole, TwoPole>::enabled() const noexcept
{
    return isOn;
}

template <EqShelf OnePole, EqShelf TwoPole>
void BasicEqualizer<OnePole, TwoPole>::prepare(const ProcessSpec& spec)
{
    hostSpec = spec;
    for (auto* s : {&bassDb, &trebleDb, &bassLog2, &trebleLog2, &mode, &fade})
    {
        s->setRampTime(rampSeconds);
        s->prepare(spec);
    }
    grid = eqPeakGrid(static_cast<double>(spec.sampleRate));
    dry.assign(std::size_t{2} * spec.maxBlockSize, 0.0f);
    frames.assign(spec.maxBlockSize, Frame{});
    reset();
}

template <EqShelf OnePole, EqShelf TwoPole>
void BasicEqualizer<OnePole, TwoPole>::reset() noexcept
{
    for (auto* s : {&bassDb, &trebleDb, &bassLog2, &trebleLog2, &mode, &fade})
    {
        s->reset();
    }
    running = false;
    restart();
}

template <EqShelf OnePole, EqShelf TwoPole>
bool BasicEqualizer<OnePole, TwoPole>::isAtRest() const noexcept
{
    if (!running)
    {
        return true;
    }
    for (const auto& channel : onePole.states)
    {
        for (const auto& st : channel)
        {
            if (!OnePole::isSilent(st))
            {
                return false;
            }
        }
    }
    for (const auto& channel : twoPole.states)
    {
        for (const auto& st : channel)
        {
            if (!TwoPole::isSilent(st))
            {
                return false;
            }
        }
    }
    return true;
}

template <EqShelf OnePole, EqShelf TwoPole>
void BasicEqualizer<OnePole, TwoPole>::flushStates() noexcept
{
    for (auto& channel : onePole.states)
    {
        for (auto& st : channel)
        {
            OnePole::flush(st);
        }
    }
    for (auto& channel : twoPole.states)
    {
        for (auto& st : channel)
        {
            TwoPole::flush(st);
        }
    }
}

template <EqShelf OnePole, EqShelf TwoPole>
void BasicEqualizer<OnePole, TwoPole>::restart() noexcept
{
    onePole = {};
    twoPole = {};
    started = false;
    gridCount = 0;
    flushCount = 0;
}

template <EqShelf OnePole, EqShelf TwoPole>
template <EqShelf Shelf>
void BasicEqualizer<OnePole, TwoPole>::update(Mode<Shelf>& m, const Frame& f) noexcept
{
    const float rate = hostSpec.sampleRate;
    m.bands[0] = Shelf::design(ShelfSide::bass, eqGainFor(f.bassDb), fastExp2(f.bassLog2), rate);
    m.bands[1] = Shelf::design(ShelfSide::treble, eqGainFor(f.trebleDb), fastExp2(f.trebleLog2), rate);
    if (!m.live)
    {
        // A mode coming in takes its normalization at once.
        m.norm = eqPeakNormalization<Shelf>(m.bands[0], m.bands[1], grid);
        m.normTarget = m.norm;
        m.normRemaining = 0;
        m.normDirty = false;
    }
    else
    {
        m.normDirty = true;
    }
    m.live = true;
}

template <EqShelf OnePole, EqShelf TwoPole>
template <EqShelf Shelf>
void BasicEqualizer<OnePole, TwoPole>::stepNormalization(Mode<Shelf>& m) noexcept
{
    if (gridCount % normalizationInterval == 0 && m.normDirty)
    {
        m.normTarget = eqPeakNormalization<Shelf>(m.bands[0], m.bands[1], grid);
        m.normStep = (m.normTarget - m.norm) / static_cast<float>(normalizationInterval);
        m.normRemaining = normalizationInterval;
        m.normDirty = false;
    }
    if (m.normRemaining > 0)
    {
        --m.normRemaining;
        m.norm = m.normRemaining == 0 ? m.normTarget : m.norm + m.normStep;
    }
}

template <EqShelf OnePole, EqShelf TwoPole>
void BasicEqualizer<OnePole, TwoPole>::process(const AudioBlock& block) noexcept
{
    const auto n = std::min(block.numSamples(), hostSpec.maxBlockSize);
    const auto numChannels = std::min<std::size_t>({block.numChannels(), hostSpec.numChannels, 2});
    if (n == 0)
    {
        return;
    }
    if (!running)
    {
        if (!isOn)
        {
            return;
        }
        restart();
        running = true;
    }

    // A fade-out that ends in this block stops the EQ at its last sample with
    // a gain above 0, the knobs' ramps with it. From there on the output is
    // the input.
    std::size_t active = n;
    bool fadedOut = false;
    for (std::size_t i = 0; i < n; ++i)
    {
        auto& f = frames[i];
        f.gate = fade.next();
        if (!isOn && !(f.gate > 0.0f))
        {
            active = i;
            fadedOut = true;
            break;
        }
        f.bassDb = bassDb.next();
        f.trebleDb = trebleDb.next();
        f.bassLog2 = bassLog2.next();
        f.trebleLog2 = trebleLog2.next();
        f.mode = mode.next();
    }
    for (std::size_t c = 0; c < numChannels; ++c)
    {
        std::ranges::copy(block.channel(c).first(active),
                          dry.begin() + static_cast<std::ptrdiff_t>(c * hostSpec.maxBlockSize));
    }
    for (std::size_t i = 0; i < active; ++i)
    {
        const auto& f = frames[i];
        const bool liveOne = f.mode < 1.0f;
        const bool liveTwo = f.mode > 0.0f;
        const bool moved = !started || !same(f.bassDb, last.bassDb) || !same(f.trebleDb, last.trebleDb) ||
                           !same(f.bassLog2, last.bassLog2) || !same(f.trebleLog2, last.trebleLog2);
        if (!liveOne)
        {
            if (onePole.live)
            {
                onePole.live = false; // faded out: starts empty next time
                onePole.states = {};
            }
        }
        else if (moved || !onePole.live)
        {
            update(onePole, f);
        }
        if (!liveTwo)
        {
            if (twoPole.live)
            {
                twoPole.live = false;
                twoPole.states = {};
            }
        }
        else if (moved || !twoPole.live)
        {
            update(twoPole, f);
        }
        started = true;
        last = f;
        if (liveOne)
        {
            stepNormalization(onePole);
        }
        if (liveTwo)
        {
            stepNormalization(twoPole);
        }
        ++gridCount;

        for (std::size_t c = 0; c < numChannels; ++c)
        {
            const float x = block.channel(c)[i];
            float y = 0.0f;
            if (!liveTwo)
            {
                y = onePole.norm * runMode<OnePole>(onePole, c, x);
            }
            else if (!liveOne)
            {
                y = twoPole.norm * runMode<TwoPole>(twoPole, c, x);
            }
            else
            {
                const float y1 = onePole.norm * runMode<OnePole>(onePole, c, x);
                const float y2 = twoPole.norm * runMode<TwoPole>(twoPole, c, x);
                y = ((1.0f - f.mode) * y1) + (f.mode * y2);
            }
            block.channel(c)[i] = y;
        }
        // On the grid counted from the start, not at the block's end, so a
        // decay to silence doesn't depend on the host's blocks.
        if (++flushCount == flushGridSamples)
        {
            flushCount = 0;
            flushStates();
        }
    }
    for (std::size_t c = 0; c < numChannels; ++c)
    {
        const auto out = block.channel(c);
        const float* d = dry.data() + (c * hostSpec.maxBlockSize);
        for (std::size_t i = 0; i < active; ++i)
        {
            const float g = frames[i].gate;
            if (g < 1.0f)
            {
                out[i] = ((1.0f - g) * d[i]) + (g * out[i]);
            }
        }
    }
    if (fadedOut)
    {
        running = false; // faded out: stops, and starts fresh when switched on
    }
}

template class BasicEqualizer<MatchedShelf, SvfShelf>;

} // namespace anoesis::dsp::effects
