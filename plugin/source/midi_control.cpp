// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "midi_control.hpp"

#include "parameter_table.hpp"

namespace brutalis::midi
{

namespace
{

/// The manual's names in the comments.
constexpr std::array<DefaultCc, 77> defaultEntries{
    DefaultCc{.cc = 5, .id = "voice.portamento"},          // Portamento
    DefaultCc{.cc = 7, .id = "main.volume"},               // Main Volume
    DefaultCc{.cc = 8, .id = "mix.a"},                     // Mix A
    DefaultCc{.cc = 9, .id = "mix.b"},                     // Mix B
    DefaultCc{.cc = 10, .id = "osc.a1.volume"},            // Osc A1 Volume
    DefaultCc{.cc = 11, .id = "osc.a1.phase"},             // Osc A1 Phase
    DefaultCc{.cc = 12, .id = "osc.a1.detune"},            // Osc A1 Detune
    DefaultCc{.cc = 13, .id = "osc.a1.stereo"},            // Osc A1 Stereo
    DefaultCc{.cc = 14, .id = "osc.a1.pan"},               // Osc A1 Pan
    DefaultCc{.cc = 15, .id = "osc.a2.volume"},            // Osc A2 Volume
    DefaultCc{.cc = 16, .id = "osc.a2.phase"},             // Osc A2 Phase
    DefaultCc{.cc = 17, .id = "osc.a2.detune"},            // Osc A2 Detune
    DefaultCc{.cc = 18, .id = "osc.a2.stereo"},            // Osc A2 Stereo
    DefaultCc{.cc = 19, .id = "osc.a2.pan"},               // Osc A2 Pan
    DefaultCc{.cc = 20, .id = "osc.b1.volume"},            // Osc B1 Volume
    DefaultCc{.cc = 21, .id = "osc.b1.phase"},             // Osc B1 Phase
    DefaultCc{.cc = 22, .id = "osc.b1.detune"},            // Osc B1 Detune
    DefaultCc{.cc = 23, .id = "osc.b1.stereo"},            // Osc B1 Stereo
    DefaultCc{.cc = 24, .id = "osc.b1.pan"},               // Osc B1 Pan
    DefaultCc{.cc = 25, .id = "osc.b2.volume"},            // Osc B2 Volume
    DefaultCc{.cc = 26, .id = "osc.b2.phase"},             // Osc B2 Phase
    DefaultCc{.cc = 27, .id = "osc.b2.detune"},            // Osc B2 Detune
    DefaultCc{.cc = 28, .id = "osc.b2.stereo"},            // Osc B2 Stereo
    DefaultCc{.cc = 29, .id = "osc.b2.pan"},               // Osc B2 Pan
    DefaultCc{.cc = 65, .id = "fx.chorus.delay"},          // Chorus Delay
    DefaultCc{.cc = 66, .id = "fx.chorus.mix"},            // Chorus Dry/Wet
    DefaultCc{.cc = 67, .id = "filter.a.drive"},           // Filter A Drive
    DefaultCc{.cc = 68, .id = "filter.b.drive"},           // Filter B Drive
    DefaultCc{.cc = 69, .id = "filter.a.resonance"},       // Filter A Resonance
    DefaultCc{.cc = 70, .id = "filter.b.resonance"},       // Filter B Resonance
    DefaultCc{.cc = 71, .id = "filter_control.resonance"}, // Filter Ctrl Resonance
    DefaultCc{.cc = 72, .id = "filter.a.cutoff"},          // Filter A Cutoff
    DefaultCc{.cc = 73, .id = "filter.b.cutoff"},          // Filter B Cutoff
    DefaultCc{.cc = 74, .id = "filter_control.cutoff"},    // Filter Ctrl Cutoff
    DefaultCc{.cc = 75, .id = "filter_control.keytrack"},  // Filter Ctrl Keytrack
    DefaultCc{.cc = 76, .id = "amp_env.a.attack"},         // AmpEnv A Attack
    DefaultCc{.cc = 77, .id = "amp_env.a.decay"},          // AmpEnv A Decay
    DefaultCc{.cc = 78, .id = "amp_env.a.sustain"},        // AmpEnv A Sustain
    DefaultCc{.cc = 79, .id = "amp_env.a.release"},        // AmpEnv A Release
    DefaultCc{.cc = 80, .id = "amp_env.b.attack"},         // AmpEnv B Attack
    DefaultCc{.cc = 81, .id = "amp_env.b.decay"},          // AmpEnv B Decay
    DefaultCc{.cc = 82, .id = "amp_env.b.sustain"},        // AmpEnv B Sustain
    DefaultCc{.cc = 83, .id = "amp_env.b.release"},        // AmpEnv B Release
    DefaultCc{.cc = 84, .id = "lfo.1.rate"},               // LFO 1 Rate
    DefaultCc{.cc = 85, .id = "lfo.1.gain"},               // LFO 1 Gain
    DefaultCc{.cc = 86, .id = "lfo.1.offset"},             // LFO 1 Offset
    DefaultCc{.cc = 87, .id = "lfo.2.rate"},               // LFO 2 Rate
    DefaultCc{.cc = 88, .id = "lfo.2.gain"},               // LFO 2 Gain
    DefaultCc{.cc = 89, .id = "lfo.2.offset"},             // LFO 2 Offset
    DefaultCc{.cc = 91, .id = "fx.reverb.mix"},            // Reverb Dry/Wet
    DefaultCc{.cc = 92, .id = "fx.delay.mix"},             // Delay Dry/Wet
    DefaultCc{.cc = 93, .id = "fx.distortion.amount"},     // Distortion Amount
    DefaultCc{.cc = 94, .id = "fx.distortion.mix"},        // Distortion Dry/Wet
    DefaultCc{.cc = 95, .id = "fx.phaser.mix"},            // Phaser Dry/Wet
    DefaultCc{.cc = 96, .id = "fx.phaser.center"},         // Phaser CenterFreq
    DefaultCc{.cc = 97, .id = "fx.phaser.spread"},         // Phaser Spread
    DefaultCc{.cc = 102, .id = "fx.reverb.predelay"},      // Reverb Predelay
    DefaultCc{.cc = 103, .id = "fx.reverb.damp"},          // Reverb Damp
    DefaultCc{.cc = 104, .id = "fx.reverb.size"},          // Reverb Size
    DefaultCc{.cc = 105, .id = "fx.reverb.width"},         // Reverb Width
    DefaultCc{.cc = 106, .id = "fx.delay.time_l"},         // Delay Time Left
    DefaultCc{.cc = 107, .id = "fx.delay.time_r"},         // Delay Time Right
    DefaultCc{.cc = 108, .id = "fx.delay.low_cut"},        // Delay LowCut
    DefaultCc{.cc = 109, .id = "fx.delay.high_cut"},       // Delay HighCut
    DefaultCc{.cc = 110, .id = "fx.delay.smear"},          // Delay Smear
    DefaultCc{.cc = 111, .id = "fx.delay.spread"},         // Delay Spread
    DefaultCc{.cc = 112, .id = "fx.delay.feedback"},       // Delay Feedback
    DefaultCc{.cc = 113, .id = "fx.delay.width"},          // Delay Width
    DefaultCc{.cc = 114, .id = "fx.phaser.offset"},        // Phaser LR Offset
    DefaultCc{.cc = 115, .id = "fx.phaser.width"},         // Phaser Width
    DefaultCc{.cc = 116, .id = "fx.phaser.lfo_rate"},      // Phaser LFO Rate
    DefaultCc{.cc = 117, .id = "fx.phaser.lfo_gain"},      // Phaser LFO Gain
    DefaultCc{.cc = 118, .id = "fx.phaser.feedback"},      // Phaser Feedback
    DefaultCc{.cc = 119, .id = "fx.eq.bass"},              // EQ Bass
    DefaultCc{.cc = 124, .id = "fx.comp.threshold"},       // Comp Threshold
    DefaultCc{.cc = 125, .id = "fx.comp.attack"},          // Comp Attack
    DefaultCc{.cc = 127, .id = "fx.comp.release"},         // Comp Release
};

} // namespace

std::span<const DefaultCc> defaultCcs() noexcept
{
    return defaultEntries;
}

void assignDefaults(anoesis::interop::CcMap& map)
{
    map.clear();
    for (const auto& e : defaultEntries)
    {
        if (const auto row = rowIndex(e.id))
        {
            map.assign(e.cc, static_cast<std::int32_t>(row.value_or(0)));
        }
    }
}

std::string targetName(std::int32_t target)
{
    const auto& rows = parameterTable().rows;
    if (target >= 0)
    {
        const auto r = static_cast<std::size_t>(target);
        return r < rows.size() ? std::string{rows[r].id} : std::string{};
    }
    switch (static_cast<Target>(target))
    {
    case Target::bend:
        return "bend";
    case Target::program:
        return "program";
    case Target::bank:
        return "bank";
    case Target::programNext:
        return "program_next";
    case Target::programPrevious:
        return "program_previous";
    case Target::none:
        break;
    }
    return {};
}

std::optional<std::int32_t> targetOf(std::string_view name)
{
    for (const auto t : {Target::bend, Target::program, Target::bank, Target::programNext, Target::programPrevious})
    {
        if (name == targetName(targetNumber(t)))
        {
            return targetNumber(t);
        }
    }
    if (const auto row = rowIndex(name))
    {
        return static_cast<std::int32_t>(row.value_or(0));
    }
    return std::nullopt;
}

std::string mapText(const anoesis::interop::CcMap& map)
{
    return map.toText(targetName);
}

std::size_t loadMapText(anoesis::interop::CcMap& map, std::string_view text)
{
    return map.fromText(text, targetOf);
}

} // namespace brutalis::midi
