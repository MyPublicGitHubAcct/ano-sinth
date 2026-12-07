// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The AmpEnv A/B link's candidates (M1.9 task 7, stage 1;
// docs/interop/amp-envelope-link.md): a front end in front of task 6's
// plugin, unchanged, that mirrors an edit of one amp envelope's knob into the
// other part's while the link is on, and a host model that receives what the
// plugin tells a host, through JUCE's own listener calls, and records
// automation from it as hosts do.
//
// The front end mirrors **at each edit's source**: the editor's drag, the
// host's value while it isn't playing, the host's automation points, a CC the
// user's map gives an amp envelope knob. A whole-patch load (task 6) and a
// session restore are no edits and are never mirrored. A `byDiff` variant
// mirrors instead whatever envelope row changed since the last block, to
// measure what that does to a load.
//
// Candidates (Settings):
// - the host's automation: mirrored into the partner, which the host is told
//   of from the timer (a notification alone); mirrored, the host not told; or
//   not mirrored (a host's lane moves its own row only);
// - a drag in the editor: both rows inside a gesture each, opened and closed
//   together; or the dragged row's gesture alone, the partner told without
//   one;
// - after a load leaves a linked pair unequal: an edit mirrors the knob
//   edited, or all four of its part's knobs;
// - turning the link on: the other part's four knobs told to the host with a
//   gesture each (begin, set, end in a row), or by a notification alone.
//
// Single-threaded: the tests and the report call the "message thread" and
// the "audio thread" entry points in turn.

#pragma once

#include "plugin_processor.hpp"

#include <anoesis_interop/anoesis_interop.hpp>
#include <juce_audio_processors/juce_audio_processors.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace anoesis::test::link
{

inline constexpr double rate = 48000.0;

/// The amp envelopes' knobs, in order: Attack, Decay, Sustain, Release.
inline constexpr std::size_t knobs = 4;

/// Part A's (0) or B's (1) amp envelope rows.
[[nodiscard]] std::array<std::size_t, knobs> envelopeRows(std::size_t part);
/// The other part's same knob, for an amp envelope row; none otherwise.
[[nodiscard]] std::optional<std::size_t> partner(std::size_t row);

enum class HostPath : std::uint8_t
{
    mirrorNotify, ///< the partner takes the host's values; the host is told from the timer
    mirrorSilent, ///< the partner takes them; the host isn't told
    notMirrored,  ///< the host's lane moves its own row only
};

enum class Gesture : std::uint8_t
{
    both,       ///< a drag opens and closes both rows' gestures
    editedOnly, ///< the dragged row's gesture; the partner told without one
};

enum class Equalise : std::uint8_t
{
    editedKnob, ///< an edit mirrors the knob edited
    allFour,    ///< an edit also brings the partner's other three to its part's
};

enum class SwitchOn : std::uint8_t
{
    gestures,     ///< each copied knob begin, set and end in a row
    notification, ///< each copied knob set, the host told from the timer
};

enum class Detect : std::uint8_t
{
    atSource, ///< each edit path mirrors as it delivers
    byDiff,   ///< an envelope row that changed since the last block is mirrored
};

struct Settings
{
    HostPath host = HostPath::mirrorNotify;
    Gesture gesture = Gesture::both;
    Equalise equalise = Equalise::editedKnob;
    SwitchOn switchOn = SwitchOn::gestures;
    Detect detect = Detect::atSource;
};

/// One message to the host, as JUCE's VST3 and AU wrappers pass it on: a
/// gesture's begin or end (beginEdit/endEdit; the AU's gesture events) or a
/// value (performEdit with setParamNormalized; the AU's value event).
struct HostMessage
{
    enum class Kind : std::uint8_t
    {
        begin,
        change,
        end,
    };
    Kind kind = Kind::change;
    std::size_t row = 0;
    float value = 0.0f;
};

/// An automation point for the next block.
struct Point
{
    int offset = 0;
    float value = 0.0f;
    int ramp = 0;
};

/// The plugin as task 6 built it, an instance with its own settings file,
/// and the link in front of it.
class Front
{
public:
    explicit Front(Settings s, std::uint64_t seed = 7, int block = 64);
    ~Front();
    Front(const Front&) = delete;
    Front& operator=(const Front&) = delete;
    Front(Front&&) = delete;
    Front& operator=(Front&&) = delete;

    [[nodiscard]] brutalis::PluginProcessor& plugin() noexcept
    {
        return *processor;
    }
    [[nodiscard]] const Settings& settings() const noexcept
    {
        return config;
    }
    /// Receives every message the plugin sends a host (JUCE's wrappers drop
    /// a change made inside the host's own call, so this does too). Null for
    /// none. It must outlive the front's use of it.
    void attach(std::function<void(const HostMessage&)> sink);

    // The switch. The message thread.
    /// On: the part shown keeps its values and the other part's four knobs
    /// take them. Off: both keep theirs.
    void setLink(bool on);
    [[nodiscard]] bool linked() const noexcept
    {
        return link;
    }

    // The editor's drag. The message thread.
    void beginDrag(std::size_t row);
    void drag(std::size_t row, float hostValue);
    void endDrag(std::size_t row);

    /// The host setting a row while it isn't playing (VST3's
    /// setParamNormalized; the AU's SetParameter). The message thread.
    void hostSet(std::size_t row, float hostValue);
    /// The host's automation points for the next block, as the shims pass
    /// them (and JUCE's wrapper sets the row to the last). Before process().
    void hostPoints(std::size_t row, const std::vector<Point>& points);

    /// A whole-patch load (task 6): never mirrored.
    void load(const anoesis::interop::Patch& p);

    /// The audio thread: a CC the map gives an amp envelope knob mirrored as
    /// a point at its sample, then the plugin's block.
    void process(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi);

    /// The message thread's timer: the plugin's, then the host told of each
    /// mirrored row.
    void tick();

    /// Rows a mirror wrote since construction.
    [[nodiscard]] std::size_t mirrors() const noexcept
    {
        return mirrorCount;
    }

private:
    class Listener;
    enum class Context : std::uint8_t
    {
        message,
        hostCall, ///< inside the host's own call: the wrappers send nothing
    };

    [[nodiscard]] anoesis::interop::Parameter& param(std::size_t row) const;
    /// An edit of `row` to `hostValue` reaching its partner (and, with
    /// allFour, the rest of its part).
    void mirror(std::size_t row, float hostValue, bool tellHost, std::vector<std::size_t>* extra);
    /// A value the host is told of from the timer.
    void setQuietly(std::size_t row, float hostValue, bool tellHost);
    void send(const HostMessage& m) const;

    Settings config;
    juce::File folder;
    std::unique_ptr<brutalis::SettingsStore> store;
    std::unique_ptr<brutalis::PluginProcessor> processor;
    std::unique_ptr<Listener> listener;
    std::function<void(const HostMessage&)> host;
    Context context = Context::message;
    bool link = false;
    std::vector<std::uint8_t> tell; ///< per row: the timer tells the host
    std::vector<float> lastSeen;    ///< byDiff: each envelope row at the last block
    std::vector<Point> scratch;
    std::size_t mirrorCount = 0;
};

// ---------------------------------------------------------------------------
// A host that records automation.

/// How a host records what a plugin tells it, by the evidence (docs).
enum class Recorder : std::uint8_t
{
    read,         ///< plays its lanes, records nothing
    touch,        ///< records a row's values inside its gesture only
    latch,        ///< records a row from its first value, gesture or not, to the stop
    readOverride, ///< plays its lanes; a value the plugin reports for a row with a lane disables that lane
};

/// A host's lanes and transport, over one front, in samples from the start.
class Host
{
public:
    Host(Front& f, Recorder r);

    void setRecorder(Recorder r) noexcept
    {
        mode = r;
    }
    /// MIDI for each block after the first (the CCs a controller sends).
    void midiEach(std::function<void(std::size_t block, juce::MidiBuffer&)> f)
    {
        midiFor = std::move(f);
    }
    /// The plugin's timer runs after every `blocks`-th block (1: each).
    void tickEvery(std::size_t blocks) noexcept
    {
        tickBlocks = std::max<std::size_t>(blocks, 1);
    }
    /// A lane of steps: (sample, host value).
    void draw(std::size_t row, std::vector<std::pair<std::int64_t, float>> steps);
    [[nodiscard]] const std::map<std::size_t, std::vector<std::pair<std::int64_t, float>>>& lanes() const noexcept
    {
        return lane;
    }
    [[nodiscard]] bool enabled(std::size_t row) const;

    /// Plays from sample 0: the lanes' points for each block of `n`, then
    /// the block; `before(block)` runs on the message thread before each
    /// block, and the timer after it. Each touched row's recording replaces
    /// its lane from its first touch (latch: to the end; touch: to its last
    /// value). Returns the left channel.
    std::vector<float> play(std::size_t blocks, int n, const std::function<void(std::size_t)>& before = {},
                            const juce::MidiBuffer& first = {});

    /// What the plugin told the host in the last play().
    struct Counts
    {
        std::size_t begins = 0;
        std::size_t changes = 0;
        std::size_t changesOutsideGesture = 0;
        std::size_t ends = 0;
        std::size_t overrides = 0; ///< lanes disabled (readOverride)
        std::size_t recorded = 0;  ///< values recorded
    };
    [[nodiscard]] const Counts& counts() const noexcept
    {
        return count;
    }

private:
    void receive(const HostMessage& m);

    Front* front;
    Recorder mode;
    std::map<std::size_t, std::vector<std::pair<std::int64_t, float>>> lane;
    std::map<std::size_t, bool> disabled;
    std::map<std::size_t, bool> inGesture;
    std::map<std::size_t, std::vector<std::pair<std::int64_t, float>>> take;
    std::int64_t now = 0;
    std::size_t tickBlocks = 1;
    std::function<void(std::size_t, juce::MidiBuffer&)> midiFor;
    Counts count;
};

} // namespace anoesis::test::link
