// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// MIDI control's candidates (M1.9 task 5, stage 1; docs/interop/midi-control.md):
// a front end in front of task 4's plugin, unchanged, that turns control
// changes into knob moves. Before each block it reads the block's MIDI, and a
// CC its map gives to a row becomes that row's host point at the CC's
// sample (PluginProcessor::hostPoint(), the path task 3's shims use), so the
// engine takes it at its sample as it takes the host's automation. The
// processor then renders the block with the MIDI as it came (the engine reads
// CC 1, 64, 120, 121 and 123 itself and ignores every other CC).
//
// Candidates:
// - the CC laws: one law for continuous rows (linear, or centred at 64 for
//   bipolar rows or for all), one for stepped rows (nearest, or equal
//   bins), one for menus (over the host's steps, or over the real entries);
// - the map: Sylenth1's default map (manual pp. 31-32), a GM-safe one, or
//   none; one map per process, live, or each instance's own copy of the file;
// - learn: which CCs can be learned (all, or not the ones the engine reads),
//   what a learn does to the CC's and the row's earlier links, the targets
//   that aren't rows (the bend, program, bank);
// - takeover: a knob jumps to the controller, or picks it up when the
//   controller crosses it (or, naively, reaches it exactly);
// - the host's view: the engine only, the row set and the host not told, the
//   host told from the audio thread, or from the message thread (by setting
//   the value again, or by a notification alone).

#pragma once

#include "plugin_processor.hpp"

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace anoesis::test::midi
{

inline constexpr double rate = 48000.0;

// ---------------------------------------------------------------------------
// The candidates.

/// A continuous row's law from a 7-bit value.
enum class Law : std::uint8_t
{
    linear,         ///< v / 127 for every row: 0 and 127 the ends, no exact centre
    centredBipolar, ///< bipolar rows (minimum < 0 < maximum) centred: 64 exactly the middle; others linear
    centredAll,     ///< every row centred at 64
};

/// A stepped row's law.
enum class StepLaw : std::uint8_t
{
    nearest, ///< the continuous law, snapped to the nearest step (as a host value snaps)
    bins,    ///< 128 values in equal bins: step floor(v x steps / 128)
};

/// A menu's law.
enum class MenuLaw : std::uint8_t
{
    hostSteps,   ///< over the row's host steps, Phase 2's room included
    realEntries, ///< over the entries the menu has now
};

/// The map a new user starts with.
enum class Defaults : std::uint8_t
{
    manual, ///< Sylenth1's, manual pp. 31-32: 77 knobs
    gmSafe, ///< the manual's without the CCs General MIDI files and DAWs send by themselves (7, 10, 11, 91, 93)
    none,   ///< learn only
};

/// Which CCs a learn takes.
enum class Learnable : std::uint8_t
{
    all,          ///< any CC, the ones the engine reads included (the CC then does both)
    notEngineCcs, ///< not 1, 64, 120, 121 or 123, which the engine reads
};

/// How a knob meets a controller that is somewhere else.
enum class Takeover : std::uint8_t
{
    jump,   ///< the knob takes every CC's value at once
    pickup, ///< a knob moved another way ignores the CC until the controller crosses it (or comes within half a CC
            ///< step)
    pickupEquals, ///< ... until the CC's value equals the knob's exactly
};

/// What a knob move from a CC tells whom.
enum class HostView : std::uint8_t
{
    engineOnly,    ///< the engine's point only: the row (the GUI, the host, the session) keeps its value
    row,           ///< the row set too (setValue()), the host not told
    audioThread,   ///< the row set and the host told on the audio thread (setValueNotifyingHost())
    messageSet,    ///< the row set; the host told by a message-thread timer calling setValueNotifyingHost(value read)
    messageNotify, ///< the row set; the host told by a message-thread timer with a notification alone
};

struct Settings
{
    Law law = Law::centredBipolar;
    StepLaw steps = StepLaw::bins;
    MenuLaw menus = MenuLaw::realEntries;
    Learnable learnable = Learnable::notEngineCcs;
    Takeover takeover = Takeover::jump;
    HostView view = HostView::row;
    bool respondToCcs = true; ///< Sylenth1's Settings.xml `controlchanges`
};

// ---------------------------------------------------------------------------
// The laws.

[[nodiscard]] bool isBipolar(const brutalis::Row& row) noexcept;

/// A 7-bit value's host value (0-1) for `row` under `s`.
[[nodiscard]] float hostValueOf(const brutalis::Row& row, int cc, const Settings& s) noexcept;

/// The CC that drives the bend: a 7-bit value as a 14-bit bend.
[[nodiscard]] int bendOf(int cc, Law law) noexcept;

// ---------------------------------------------------------------------------
// The map.

/// What a CC drives: a row, or something that isn't one.
enum class Special : std::int8_t
{
    none = -1,
    bend = -2,    ///< the pitch wheel (v3.072's learn for the bend)
    program = -3, ///< the program (v3.063; M1.10 loads it)
    bank = -4,    ///< the bank (v3.063)
};

/// One entry of Sylenth1's default map: the manual's name and our row's ID
/// (empty for the three the engine reads: the wheel, the pedal, All Notes Off).
struct DefaultCc
{
    int cc = 0;
    std::string_view manual;
    std::string_view id;
};

/// The manual's 80 entries, in its order.
[[nodiscard]] std::span<const DefaultCc> manualMap() noexcept;

/// The CCs the engine reads itself.
[[nodiscard]] bool engineReads(int cc) noexcept;

/// CC number -> target (a row index, or a Special), as atomics: written by
/// the message thread (learn's arming, forget, a load) and by the audio
/// thread (a learn completed), read by the audio thread.
class CcMap
{
public:
    CcMap();

    /// Every CC to none, then `defaults`.
    void reset(Defaults defaults);

    [[nodiscard]] std::int32_t target(int cc) const noexcept
    {
        return targets[static_cast<std::size_t>(cc)].load(std::memory_order_relaxed);
    }
    /// The CC that drives `t`, or -1.
    [[nodiscard]] int ccOf(std::int32_t t) const noexcept;

    /// The next CC (as `learnable` allows) drives `t`: its earlier CC
    /// forgets it, and the CC forgets its earlier target.
    void arm(std::int32_t t) noexcept
    {
        armed.store(t, std::memory_order_release);
    }
    [[nodiscard]] std::int32_t armedTarget() const noexcept
    {
        return armed.load(std::memory_order_acquire);
    }
    /// `t` driven by no CC.
    void forget(std::int32_t t) noexcept;
    /// The audio thread: completes an armed learn with `cc`. True if it did.
    bool learn(int cc, Learnable learnable) noexcept;

    /// A learn completed since the last call (the message thread then saves).
    [[nodiscard]] bool takeChanged() noexcept
    {
        return changed.exchange(false, std::memory_order_acq_rel);
    }

    /// "cc=id;cc=id;..." by row ID, the specials by name; and back (unknown IDs skipped).
    [[nodiscard]] std::string toText() const;
    void fromText(std::string_view text);

private:
    std::array<std::atomic<std::int32_t>, 128> targets;
    std::atomic<std::int32_t> armed{static_cast<std::int32_t>(Special::none)};
    std::atomic<bool> changed{false};
};

// ---------------------------------------------------------------------------
// The front end.

/// What a host recording automation receives from the plugin: a row's
/// value, at the host's sample when it came.
struct Notification
{
    std::int64_t sample = 0;
    std::size_t row = 0;
    float value = 0.0f;
    bool audioThread = false;
};

class MidiFront
{
public:
    /// `map` may be shared with other fronts (one map per process).
    MidiFront(brutalis::PluginProcessor& processor, std::shared_ptr<CcMap> map, Settings settings);
    ~MidiFront();
    MidiFront(const MidiFront&) = delete;
    MidiFront& operator=(const MidiFront&) = delete;
    MidiFront(MidiFront&&) = delete;
    MidiFront& operator=(MidiFront&&) = delete;

    /// The host's block: the CCs to points, then the processor.
    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi);

    /// The message thread's timer (HostView::messageSet, messageNotify).
    void timer();

    [[nodiscard]] CcMap& map() noexcept
    {
        return *ccMap;
    }
    /// The notifications the host received, in order (a recording host's lane).
    [[nodiscard]] const std::vector<Notification>& notifications() const noexcept
    {
        return heard;
    }
    /// CCs that moved a knob, ignored by a pickup, and refused by a learn.
    [[nodiscard]] std::size_t moved() const noexcept
    {
        return movedCount;
    }
    [[nodiscard]] std::size_t ignored() const noexcept
    {
        return ignoredCount;
    }
    [[nodiscard]] std::int32_t lastProgram() const noexcept
    {
        return program;
    }
    [[nodiscard]] std::int64_t samples() const noexcept
    {
        return clockNow.load(std::memory_order_relaxed);
    }

private:
    class Listener;

    void control(int cc, int value, int at, const juce::MidiMessage& m);
    void moveRow(std::size_t r, float value, int at);
    [[nodiscard]] bool takes(std::size_t r, float value);

    brutalis::PluginProcessor* p;
    std::shared_ptr<CcMap> ccMap;
    Settings s;
    std::unique_ptr<Listener> listener;
    std::vector<Notification> heard;
    // Per row: the value a CC last gave it (to see another path move it),
    // pickup's state, and the value to set at the block's end.
    std::vector<float> applied;
    std::vector<float> lastCc;
    std::vector<std::uint8_t> engaged;
    std::vector<float> pending;
    std::vector<std::uint8_t> isPending;
    std::vector<std::size_t> touched;
    std::vector<std::atomic<std::uint8_t>> tellHost;
    juce::MidiBuffer passOn;
    std::atomic<bool> inBlock{false};
    std::atomic<std::int64_t> clockNow{0};
    std::size_t movedCount = 0;
    std::size_t ignoredCount = 0;
    std::int32_t program = -1;
    std::int32_t bank = 0;
};

/// The row's index by ID (the table's size if none).
[[nodiscard]] std::size_t rowIndex(std::string_view id);

// ---------------------------------------------------------------------------
// Rendering.

/// Task 4's plugin at the settings the earlier prototypes model (drift off,
/// 1x), with a seed, prepared for `block`.
[[nodiscard]] std::unique_ptr<brutalis::PluginProcessor> makeProcessor(std::uint64_t seed, int block);

struct Render
{
    int length = 24000;
    int block = 512;
    /// A host's lane played back: each point at its sample, as a host's
    /// automation (a step).
    std::span<const Notification> lane;
    /// The message thread's timer every this many samples (at a block's end);
    /// 0: never.
    int timerEvery = 0;
};

/// The output, interleaved, of `script` through the front.
[[nodiscard]] std::vector<float> render(MidiFront& front, brutalis::PluginProcessor& p, const juce::MidiBuffer& script,
                                        const Render& how);

} // namespace anoesis::test::midi
