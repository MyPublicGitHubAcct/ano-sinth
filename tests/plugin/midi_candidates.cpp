// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "midi_candidates.hpp"

#include "earlier_settings.hpp"
#include "parameter_table.hpp"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <limits>
#include <mutex>
#include <system_error>
#include <utility>

namespace anoesis::test::midi
{

using brutalis::Kind;

namespace
{

constexpr std::array<DefaultCc, 80> manualEntries{
    DefaultCc{.cc = 1, .manual = "Modwheel", .id = ""},
    DefaultCc{.cc = 5, .manual = "Portamento", .id = "voice.portamento"},
    DefaultCc{.cc = 7, .manual = "Main Volume", .id = "main.volume"},
    DefaultCc{.cc = 8, .manual = "Mix A", .id = "mix.a"},
    DefaultCc{.cc = 9, .manual = "Mix B", .id = "mix.b"},
    DefaultCc{.cc = 10, .manual = "Osc A1 Volume", .id = "osc.a1.volume"},
    DefaultCc{.cc = 11, .manual = "Osc A1 Phase", .id = "osc.a1.phase"},
    DefaultCc{.cc = 12, .manual = "Osc A1 Detune", .id = "osc.a1.detune"},
    DefaultCc{.cc = 13, .manual = "Osc A1 Stereo", .id = "osc.a1.stereo"},
    DefaultCc{.cc = 14, .manual = "Osc A1 Pan", .id = "osc.a1.pan"},
    DefaultCc{.cc = 15, .manual = "Osc A2 Volume", .id = "osc.a2.volume"},
    DefaultCc{.cc = 16, .manual = "Osc A2 Phase", .id = "osc.a2.phase"},
    DefaultCc{.cc = 17, .manual = "Osc A2 Detune", .id = "osc.a2.detune"},
    DefaultCc{.cc = 18, .manual = "Osc A2 Stereo", .id = "osc.a2.stereo"},
    DefaultCc{.cc = 19, .manual = "Osc A2 Pan", .id = "osc.a2.pan"},
    DefaultCc{.cc = 20, .manual = "Osc B1 Volume", .id = "osc.b1.volume"},
    DefaultCc{.cc = 21, .manual = "Osc B1 Phase", .id = "osc.b1.phase"},
    DefaultCc{.cc = 22, .manual = "Osc B1 Detune", .id = "osc.b1.detune"},
    DefaultCc{.cc = 23, .manual = "Osc B1 Stereo", .id = "osc.b1.stereo"},
    DefaultCc{.cc = 24, .manual = "Osc B1 Pan", .id = "osc.b1.pan"},
    DefaultCc{.cc = 25, .manual = "Osc B2 Volume", .id = "osc.b2.volume"},
    DefaultCc{.cc = 26, .manual = "Osc B2 Phase", .id = "osc.b2.phase"},
    DefaultCc{.cc = 27, .manual = "Osc B2 Detune", .id = "osc.b2.detune"},
    DefaultCc{.cc = 28, .manual = "Osc B2 Stereo", .id = "osc.b2.stereo"},
    DefaultCc{.cc = 29, .manual = "Osc B2 Pan", .id = "osc.b2.pan"},
    DefaultCc{.cc = 64, .manual = "Hold Pedal", .id = ""},
    DefaultCc{.cc = 65, .manual = "Chorus Delay", .id = "fx.chorus.delay"},
    DefaultCc{.cc = 66, .manual = "Chorus Dry/Wet", .id = "fx.chorus.mix"},
    DefaultCc{.cc = 67, .manual = "Filter A Drive", .id = "filter.a.drive"},
    DefaultCc{.cc = 68, .manual = "Filter B Drive", .id = "filter.b.drive"},
    DefaultCc{.cc = 69, .manual = "Filter A Resonance", .id = "filter.a.resonance"},
    DefaultCc{.cc = 70, .manual = "Filter B Resonance", .id = "filter.b.resonance"},
    DefaultCc{.cc = 71, .manual = "Filter Ctrl Resonance", .id = "filter_control.resonance"},
    DefaultCc{.cc = 72, .manual = "Filter A Cutoff", .id = "filter.a.cutoff"},
    DefaultCc{.cc = 73, .manual = "Filter B Cutoff", .id = "filter.b.cutoff"},
    DefaultCc{.cc = 74, .manual = "Filter Ctrl Cutoff", .id = "filter_control.cutoff"},
    DefaultCc{.cc = 75, .manual = "Filter Ctrl Keytrack", .id = "filter_control.keytrack"},
    DefaultCc{.cc = 76, .manual = "AmpEnv A Attack", .id = "amp_env.a.attack"},
    DefaultCc{.cc = 77, .manual = "AmpEnv A Decay", .id = "amp_env.a.decay"},
    DefaultCc{.cc = 78, .manual = "AmpEnv A Sustain", .id = "amp_env.a.sustain"},
    DefaultCc{.cc = 79, .manual = "AmpEnv A Release", .id = "amp_env.a.release"},
    DefaultCc{.cc = 80, .manual = "AmpEnv B Attack", .id = "amp_env.b.attack"},
    DefaultCc{.cc = 81, .manual = "AmpEnv B Decay", .id = "amp_env.b.decay"},
    DefaultCc{.cc = 82, .manual = "AmpEnv B Sustain", .id = "amp_env.b.sustain"},
    DefaultCc{.cc = 83, .manual = "AmpEnv B Release", .id = "amp_env.b.release"},
    DefaultCc{.cc = 84, .manual = "LFO 1 Rate", .id = "lfo.1.rate"},
    DefaultCc{.cc = 85, .manual = "LFO 1 Gain", .id = "lfo.1.gain"},
    DefaultCc{.cc = 86, .manual = "LFO 1 Offset", .id = "lfo.1.offset"},
    DefaultCc{.cc = 87, .manual = "LFO 2 Rate", .id = "lfo.2.rate"},
    DefaultCc{.cc = 88, .manual = "LFO 2 Gain", .id = "lfo.2.gain"},
    DefaultCc{.cc = 89, .manual = "LFO 2 Offset", .id = "lfo.2.offset"},
    DefaultCc{.cc = 91, .manual = "Reverb Dry/Wet", .id = "fx.reverb.mix"},
    DefaultCc{.cc = 92, .manual = "Delay Dry/Wet", .id = "fx.delay.mix"},
    DefaultCc{.cc = 93, .manual = "Distortion Amount", .id = "fx.distortion.amount"},
    DefaultCc{.cc = 94, .manual = "Distortion Dry/Wet", .id = "fx.distortion.mix"},
    DefaultCc{.cc = 95, .manual = "Phaser Dry/Wet", .id = "fx.phaser.mix"},
    DefaultCc{.cc = 96, .manual = "Phaser CenterFreq", .id = "fx.phaser.center"},
    DefaultCc{.cc = 97, .manual = "Phaser Spread", .id = "fx.phaser.spread"},
    DefaultCc{.cc = 102, .manual = "Reverb Predelay", .id = "fx.reverb.predelay"},
    DefaultCc{.cc = 103, .manual = "Reverb Damp", .id = "fx.reverb.damp"},
    DefaultCc{.cc = 104, .manual = "Reverb Size", .id = "fx.reverb.size"},
    DefaultCc{.cc = 105, .manual = "Reverb Width", .id = "fx.reverb.width"},
    DefaultCc{.cc = 106, .manual = "Delay Time Left", .id = "fx.delay.time_l"},
    DefaultCc{.cc = 107, .manual = "Delay Time Right", .id = "fx.delay.time_r"},
    DefaultCc{.cc = 108, .manual = "Delay LowCut", .id = "fx.delay.low_cut"},
    DefaultCc{.cc = 109, .manual = "Delay HighCut", .id = "fx.delay.high_cut"},
    DefaultCc{.cc = 110, .manual = "Delay Smear", .id = "fx.delay.smear"},
    DefaultCc{.cc = 111, .manual = "Delay Spread", .id = "fx.delay.spread"},
    DefaultCc{.cc = 112, .manual = "Delay Feedback", .id = "fx.delay.feedback"},
    DefaultCc{.cc = 113, .manual = "Delay Width", .id = "fx.delay.width"},
    DefaultCc{.cc = 114, .manual = "Phaser LR Offset", .id = "fx.phaser.offset"},
    DefaultCc{.cc = 115, .manual = "Phaser Width", .id = "fx.phaser.width"},
    DefaultCc{.cc = 116, .manual = "Phaser LFO Rate", .id = "fx.phaser.lfo_rate"},
    DefaultCc{.cc = 117, .manual = "Phaser LFO Gain", .id = "fx.phaser.lfo_gain"},
    DefaultCc{.cc = 118, .manual = "Phaser Feedback", .id = "fx.phaser.feedback"},
    DefaultCc{.cc = 119, .manual = "EQ Bass", .id = "fx.eq.bass"},
    DefaultCc{.cc = 123, .manual = "All Notes Off", .id = ""},
    DefaultCc{.cc = 124, .manual = "Comp Threshold", .id = "fx.comp.threshold"},
    DefaultCc{.cc = 125, .manual = "Comp Attack", .id = "fx.comp.attack"},
    DefaultCc{.cc = 127, .manual = "Comp Release", .id = "fx.comp.release"},
};

/// The CCs a General MIDI file or a DAW's track sends by itself: channel
/// volume, pan, expression, the reverb and chorus sends.
constexpr std::array<int, 5> gmCcs{7, 10, 11, 91, 93};

constexpr std::int32_t none = static_cast<std::int32_t>(Special::none);

float clamp127(int cc) noexcept
{
    return static_cast<float>(std::clamp(cc, 0, 127));
}

bool centred(const brutalis::Row& row, Law law) noexcept
{
    return law == Law::centredAll || (law == Law::centredBipolar && isBipolar(row));
}

/// The continuous law: 0 at 0, 1 at 127, and centred ones `centre` at 64.
float continuous(int cc, bool centredLaw, float centre) noexcept
{
    const float v = clamp127(cc);
    if (!centredLaw)
    {
        return v / 127.0f;
    }
    if (v <= 64.0f)
    {
        return centre * v / 64.0f;
    }
    return centre + ((1.0f - centre) * (v - 64.0f) / 63.0f);
}

/// Step k of n as `law` gives it from a 7-bit value.
int stepOf(int cc, int n, StepLaw law, bool centredLaw, float centre) noexcept
{
    if (n <= 1)
    {
        return 0;
    }
    if (law == StepLaw::bins)
    {
        return std::min(n - 1, (static_cast<int>(clamp127(cc)) * n) / 128);
    }
    return static_cast<int>(std::lround(continuous(cc, centredLaw, centre) * static_cast<float>(n - 1)));
}

std::string_view specialName(std::int32_t t) noexcept
{
    switch (static_cast<Special>(t))
    {
    case Special::bend:
        return "bend";
    case Special::program:
        return "program";
    case Special::bank:
        return "bank";
    case Special::none:
        break;
    }
    return {};
}

} // namespace

bool isBipolar(const brutalis::Row& row) noexcept
{
    return (row.kind == Kind::continuous || row.kind == Kind::stepped) && row.minimum < 0.0f && row.maximum > 0.0f;
}

float hostValueOf(const brutalis::Row& row, int cc, const Settings& s) noexcept
{
    const bool c = centred(row, s.law);
    const float centre = isBipolar(row) ? (0.0f - row.minimum) / (row.maximum - row.minimum) : 0.5f;
    switch (row.kind)
    {
    case Kind::toggle:
        return cc >= 64 ? 1.0f : 0.0f;
    case Kind::choice:
    {
        const int cap = std::max(row.steps, 1);
        const int entries =
            s.menus == MenuLaw::realEntries && !row.labels.empty() ? static_cast<int>(row.labels.size()) : cap;
        const int k = stepOf(cc, entries, s.steps, false, 0.5f);
        return cap > 1 ? static_cast<float>(k) / static_cast<float>(cap - 1) : 0.0f;
    }
    case Kind::stepped:
    {
        const int n = std::max(row.steps, 1);
        const int k = stepOf(cc, n, s.steps, c, centre);
        return n > 1 ? static_cast<float>(k) / static_cast<float>(n - 1) : 0.0f;
    }
    case Kind::continuous:
        break;
    }
    return continuous(cc, c, centre);
}

int bendOf(int cc, Law law) noexcept
{
    const int v = std::clamp(cc, 0, 127);
    if (law == Law::linear)
    {
        return static_cast<int>(std::lround(static_cast<double>(v) * 16383.0 / 127.0));
    }
    if (v <= 64)
    {
        return v * 128;
    }
    return 8192 + static_cast<int>(std::lround(static_cast<double>(v - 64) * 8191.0 / 63.0));
}

std::span<const DefaultCc> manualMap() noexcept
{
    return manualEntries;
}

bool engineReads(int cc) noexcept
{
    return cc == 1 || cc == 64 || cc == 120 || cc == 121 || cc == 123;
}

std::size_t rowIndex(std::string_view id)
{
    const auto& rows = brutalis::parameterTable().rows;
    const auto it = std::ranges::find_if(rows, [&](const brutalis::Row& r) { return r.id == id; });
    return static_cast<std::size_t>(it - rows.begin());
}

CcMap::CcMap()
{
    for (auto& t : targets)
    {
        t.store(none, std::memory_order_relaxed);
    }
}

void CcMap::reset(Defaults defaults)
{
    for (auto& t : targets)
    {
        t.store(none, std::memory_order_relaxed);
    }
    if (defaults == Defaults::none)
    {
        return;
    }
    for (const auto& e : manualEntries)
    {
        if (e.id.empty() || (defaults == Defaults::gmSafe && std::ranges::find(gmCcs, e.cc) != gmCcs.end()))
        {
            continue;
        }
        targets[static_cast<std::size_t>(e.cc)].store(static_cast<std::int32_t>(rowIndex(e.id)),
                                                      std::memory_order_relaxed);
    }
}

int CcMap::ccOf(std::int32_t t) const noexcept
{
    for (std::size_t c = 0; c < targets.size(); ++c)
    {
        if (targets[c].load(std::memory_order_relaxed) == t)
        {
            return static_cast<int>(c);
        }
    }
    return -1;
}

void CcMap::forget(std::int32_t t) noexcept
{
    for (auto& c : targets)
    {
        std::int32_t expected = t;
        c.compare_exchange_strong(expected, none, std::memory_order_relaxed);
    }
}

bool CcMap::learn(int cc, Learnable learnable) noexcept
{
    std::int32_t t = armed.load(std::memory_order_acquire);
    if (t == none || cc < 0 || cc > 127 || (learnable == Learnable::notEngineCcs && engineReads(cc)))
    {
        return false;
    }
    if (!armed.compare_exchange_strong(t, none, std::memory_order_acq_rel))
    {
        return false;
    }
    forget(t);
    targets[static_cast<std::size_t>(cc)].store(t, std::memory_order_relaxed);
    changed.store(true, std::memory_order_release);
    return true;
}

std::string CcMap::toText() const
{
    const auto& rows = brutalis::parameterTable().rows;
    std::string out;
    for (std::size_t c = 0; c < targets.size(); ++c)
    {
        const auto t = targets[c].load(std::memory_order_relaxed);
        if (t == none)
        {
            continue;
        }
        out += std::to_string(c);
        out += '=';
        out += t >= 0 ? rows[static_cast<std::size_t>(t)].id : specialName(t);
        out += ';';
    }
    return out;
}

void CcMap::fromText(std::string_view text)
{
    reset(Defaults::none);
    while (!text.empty())
    {
        const auto end = std::min(text.find(';'), text.size());
        const auto entry = text.substr(0, end);
        text.remove_prefix(std::min(end + 1, text.size()));
        const auto eq = entry.find('=');
        if (eq == std::string_view::npos)
        {
            continue;
        }
        const std::string number{entry.substr(0, eq)};
        int cc = -1;
        const auto r = std::from_chars(number.data(), number.data() + number.size(), cc);
        if (r.ec != std::errc{} || cc < 0 || cc > 127)
        {
            continue;
        }
        const auto name = entry.substr(eq + 1);
        std::int32_t t = none;
        for (const auto s : {Special::bend, Special::program, Special::bank})
        {
            if (specialName(static_cast<std::int32_t>(s)) == name)
            {
                t = static_cast<std::int32_t>(s);
            }
        }
        const auto row = rowIndex(name);
        if (row < brutalis::parameterTable().rows.size())
        {
            t = static_cast<std::int32_t>(row);
        }
        targets[static_cast<std::size_t>(cc)].store(t, std::memory_order_relaxed);
    }
}

// ---------------------------------------------------------------------------

/// What the host's wrapper hears: the processor's listener, as JUCE's VST3
/// and AU wrappers are.
class MidiFront::Listener final : public juce::AudioProcessorListener
{
public:
    Listener(MidiFront& f, const std::atomic<bool>& onAudio) : front(&f), audio(&onAudio) {}

    void audioProcessorParameterChanged(juce::AudioProcessor* /*processor*/, int index, float value) override
    {
        const std::scoped_lock lock{mutex};
        front->heard.push_back(Notification{
            .sample = front->clockNow.load(std::memory_order_relaxed),
            .row = static_cast<std::size_t>(index),
            .value = value,
            .audioThread = audio->load(std::memory_order_relaxed),
        });
    }
    void audioProcessorChanged(juce::AudioProcessor* /*processor*/, const ChangeDetails& /*details*/) override {}

private:
    MidiFront* front;
    const std::atomic<bool>* audio;
    std::mutex mutex;
};

MidiFront::MidiFront(brutalis::PluginProcessor& processor, std::shared_ptr<CcMap> map, Settings settings)
    : p(&processor),
      ccMap(std::move(map)),
      s(settings),
      applied(brutalis::parameterTable().rows.size(), std::numeric_limits<float>::quiet_NaN()),
      lastCc(applied.size(), std::numeric_limits<float>::quiet_NaN()),
      engaged(applied.size(), 0),
      pending(applied.size(), 0.0f),
      isPending(applied.size(), 0),
      tellHost(applied.size())
{
    listener = std::make_unique<Listener>(*this, inBlock);
    p->addListener(listener.get());
    passOn.ensureSize(4096);
    touched.reserve(applied.size());
}

MidiFront::~MidiFront()
{
    p->removeListener(listener.get());
}

bool MidiFront::takes(std::size_t r, float value)
{
    const float knob = p->parameter(r).getValue();
    const float before = lastCc[r];
    lastCc[r] = value;
    if (s.takeover == Takeover::jump || engaged[r] != 0)
    {
        return true;
    }
    if (s.takeover == Takeover::pickupEquals)
    {
        engaged[r] = std::bit_cast<std::uint32_t>(knob) == std::bit_cast<std::uint32_t>(value) ? 1 : 0;
        return engaged[r] != 0;
    }
    const bool near = std::abs(value - knob) <= 0.5f / 127.0f;
    const bool crossed = !std::isnan(before) && (before - knob) * (value - knob) <= 0.0f;
    engaged[r] = near || crossed ? 1 : 0;
    return engaged[r] != 0;
}

void MidiFront::moveRow(std::size_t r, float value, int at)
{
    p->hostPoint(static_cast<int>(r), at, value, 0);
    applied[r] = value;
    pending[r] = value;
    if (isPending[r] == 0)
    {
        isPending[r] = 1;
        touched.push_back(r);
    }
    ++movedCount;
}

void MidiFront::control(int cc, int value, int at, const juce::MidiMessage& m)
{
    const bool learned = ccMap->learn(cc, s.learnable);
    const auto t = ccMap->target(cc);
    if (t >= 0)
    {
        const auto r = static_cast<std::size_t>(t);
        const float v = hostValueOf(brutalis::parameterTable().rows[r], value, s);
        if (learned)
        {
            engaged[r] = 1;
        }
        if (takes(r, v))
        {
            moveRow(r, v, at);
        }
        else
        {
            ++ignoredCount;
        }
        passOn.addEvent(m, at);
        return;
    }
    switch (static_cast<Special>(t))
    {
    case Special::bend:
        passOn.addEvent(juce::MidiMessage::pitchWheel(m.getChannel(), bendOf(value, s.law)), at);
        return;
    case Special::program:
        program = value;
        break;
    case Special::bank:
        bank = value;
        break;
    case Special::none:
        break;
    }
    passOn.addEvent(m, at);
}

void MidiFront::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    inBlock.store(true, std::memory_order_relaxed);
    // A knob moved another way (the host, the GUI, a load) since a CC set it
    // waits to be picked up again.
    for (std::size_t r = 0; r < applied.size(); ++r)
    {
        if (engaged[r] != 0 &&
            std::bit_cast<std::uint32_t>(p->parameter(r).getValue()) != std::bit_cast<std::uint32_t>(applied[r]) &&
            s.view != HostView::engineOnly)
        {
            engaged[r] = 0;
            lastCc[r] = std::numeric_limits<float>::quiet_NaN();
        }
    }
    passOn.clear();
    for (const auto meta : midi)
    {
        const auto m = meta.getMessage();
        if (s.respondToCcs && m.isController())
        {
            control(m.getControllerNumber(), m.getControllerValue(), meta.samplePosition, m);
        }
        else
        {
            passOn.addEvent(m, meta.samplePosition);
        }
    }
    for (const auto r : touched)
    {
        isPending[r] = 0;
        auto& param = p->parameter(r);
        switch (s.view)
        {
        case HostView::engineOnly:
            break;
        case HostView::row:
            param.setValue(pending[r]);
            break;
        case HostView::audioThread:
            param.setValueNotifyingHost(pending[r]);
            break;
        case HostView::messageSet:
        case HostView::messageNotify:
            param.setValue(pending[r]);
            tellHost[r].store(1, std::memory_order_release);
            break;
        }
    }
    touched.clear();
    p->processBlock(buffer, passOn);
    clockNow.store(clockNow.load(std::memory_order_relaxed) + buffer.getNumSamples(), std::memory_order_relaxed);
    inBlock.store(false, std::memory_order_relaxed);
}

void MidiFront::timer()
{
    for (std::size_t r = 0; r < tellHost.size(); ++r)
    {
        if (tellHost[r].exchange(0, std::memory_order_acq_rel) == 0)
        {
            continue;
        }
        auto& param = p->parameter(r);
        if (s.view == HostView::messageSet)
        {
            param.setValueNotifyingHost(param.getValue());
        }
        else
        {
            param.sendValueChangedMessageToListeners(param.getValue());
        }
    }
}

namespace
{
brutalis::SettingsStore& prototypeStore()
{
    // Since stage 2 the plugin maps CCs itself; the prototype's processor is
    // task 4's, which passed every CC to the engine.
    static const juce::TemporaryFile file{".settings"};
    static brutalis::SettingsStore store{file.getFile()};
    static const bool off = store.setRespondToCcs(false);
    (void)off;
    return store;
}
} // namespace

std::unique_ptr<brutalis::PluginProcessor> makeProcessor(std::uint64_t seed, int block)
{
    auto p = std::make_unique<brutalis::PluginProcessor>(brutalis::PluginProcessor::Options{
        .seed = seed,
        .store = &prototypeStore(),
        .settings = anoesis::test::earlierSettings(),
    });
    p->setRateAndBufferSizeDetails(rate, block);
    p->prepareToPlay(rate, block);
    return p;
}

std::vector<float> render(MidiFront& front, brutalis::PluginProcessor& p, const juce::MidiBuffer& script,
                          const Render& how)
{
    std::vector<float> out;
    out.reserve(static_cast<std::size_t>(how.length) * 2);
    juce::AudioBuffer<float> buffer(2, how.block);
    juce::MidiBuffer midi;
    int sinceTimer = 0;
    for (int start = 0; start < how.length; start += how.block)
    {
        const int n = std::min(how.block, how.length - start);
        buffer.setSize(2, n, false, false, true);
        for (const auto& point : how.lane)
        {
            if (point.sample >= start && point.sample < start + n)
            {
                p.hostPoint(static_cast<int>(point.row), static_cast<int>(point.sample - start), point.value, 0);
                p.parameter(point.row).setValue(point.value);
            }
        }
        midi.clear();
        midi.addEvents(script, start, n, -start);
        front.processBlock(buffer, midi);
        for (int i = 0; i < n; ++i)
        {
            out.push_back(buffer.getSample(0, i));
            out.push_back(buffer.getSample(1, i));
        }
        sinceTimer += n;
        if (how.timerEvery > 0 && sinceTimer >= how.timerEvery)
        {
            sinceTimer = 0;
            front.timer();
        }
    }
    return out;
}

} // namespace anoesis::test::midi
