// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "effect_internals.hpp"

// Explicit instantiation may name private members ([temp.spec]), as in
// voice_internals.cpp.
namespace anoesis::test::fx
{

namespace
{

struct Amount
{
    using Type = dsp::LinearSmoother dsp::effects::Distortion::*;
    friend Type reach(Amount member) noexcept;
};
struct Center
{
    using Type = dsp::LinearSmoother dsp::effects::Phaser::*;
    friend Type reach(Center member) noexcept;
};

template <typename M, M::Type Pointer>
struct Expose
{
    friend M::Type reach(M /*member*/) noexcept
    {
        return Pointer;
    }
};

template struct Expose<Amount, &dsp::effects::Distortion::amount>;
template struct Expose<Center, &dsp::effects::Phaser::center>;

} // namespace

dsp::LinearSmoother& amountRamp(dsp::effects::Distortion& effect) noexcept
{
    return effect.*reach(Amount{});
}

dsp::LinearSmoother& centerRamp(dsp::effects::Phaser& effect) noexcept
{
    return effect.*reach(Center{});
}

} // namespace anoesis::test::fx
