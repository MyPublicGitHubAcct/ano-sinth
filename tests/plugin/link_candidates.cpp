// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "link_candidates.hpp"

#include "earlier_settings.hpp"
#include "parameter_table.hpp"

#include <algorithm>
#include <bit>
#include <functional>
#include <limits>
#include <string>
#include <string_view>

namespace anoesis::test::link
{

namespace
{

bool sameBits(float a, float b) noexcept
{
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

constexpr std::array<std::string_view, knobs> knobNames{"attack", "decay", "sustain", "release"};

} // namespace

std::array<std::size_t, knobs> envelopeRows(std::size_t part)
{
    // Built once: the audio thread calls this too.
    static const auto rows = []
    {
        std::array<std::array<std::size_t, knobs>, 2> r{};
        for (std::size_t p = 0; p < 2; ++p)
        {
            const std::string prefix = p == 0 ? "amp_env.a." : "amp_env.b.";
            for (std::size_t k = 0; k < knobs; ++k)
            {
                r[p][k] = brutalis::rowIndex(prefix + std::string{knobNames[k]}).value_or(0);
            }
        }
        return r;
    }();
    return rows[std::min<std::size_t>(part, 1)];
}

std::optional<std::size_t> partner(std::size_t row)
{
    static const auto a = envelopeRows(0);
    static const auto b = envelopeRows(1);
    for (std::size_t k = 0; k < knobs; ++k)
    {
        if (a[k] == row)
        {
            return b[k];
        }
        if (b[k] == row)
        {
            return a[k];
        }
    }
    return std::nullopt;
}

// ---------------------------------------------------------------------------

/// What JUCE's wrappers hear: the processor's listener, which they are.
class Front::Listener final : public juce::AudioProcessorListener
{
public:
    explicit Listener(Front& f) : front(&f) {}

    void audioProcessorParameterChanged(juce::AudioProcessor* /*p*/, int index, float value) override
    {
        // Inside the host's own call both wrappers send nothing back.
        if (front->context == Context::hostCall)
        {
            return;
        }
        front->send({.kind = HostMessage::Kind::change, .row = static_cast<std::size_t>(index), .value = value});
    }
    void audioProcessorChanged(juce::AudioProcessor* /*p*/, const ChangeDetails& /*d*/) override {}
    void audioProcessorParameterChangeGestureBegin(juce::AudioProcessor* /*p*/, int index) override
    {
        front->send({.kind = HostMessage::Kind::begin, .row = static_cast<std::size_t>(index), .value = 0.0f});
    }
    void audioProcessorParameterChangeGestureEnd(juce::AudioProcessor* /*p*/, int index) override
    {
        front->send({.kind = HostMessage::Kind::end, .row = static_cast<std::size_t>(index), .value = 0.0f});
    }

private:
    Front* front;
};

Front::Front(Settings s, std::uint64_t seed, int block) : config(s), folder(juce::File::createTempFile("brutalis-link"))
{
    (void)folder.createDirectory();
    store = std::make_unique<brutalis::SettingsStore>(folder.getChildFile("Brutalis.settings"));
    processor = std::make_unique<brutalis::PluginProcessor>(brutalis::PluginProcessor::Options{
        .seed = seed,
        .store = store.get(),
        .settings = anoesis::test::earlierSettings(),
    });
    processor->setRateAndBufferSizeDetails(rate, block);
    processor->prepareToPlay(rate, block);
    listener = std::make_unique<Listener>(*this);
    processor->addListener(listener.get());
    const auto rows = brutalis::parameterTable().rows.size();
    tell.assign(rows, 0);
    lastSeen.assign(rows, 0.0f);
    for (std::size_t r = 0; r < rows; ++r)
    {
        lastSeen[r] = param(r).getValue();
    }
    scratch.reserve(4096);
}

Front::~Front()
{
    processor->removeListener(listener.get());
    processor = nullptr;
    store = nullptr;
    folder.deleteRecursively();
}

void Front::attach(std::function<void(const HostMessage&)> sink)
{
    host = std::move(sink);
}

void Front::send(const HostMessage& m) const
{
    if (host)
    {
        host(m);
    }
}

anoesis::interop::Parameter& Front::param(std::size_t row) const
{
    return processor->parameter(row);
}

void Front::setQuietly(std::size_t row, float hostValue, bool tellHost)
{
    auto& p = param(row);
    if (sameBits(p.getValue(), hostValue))
    {
        return;
    }
    p.setValue(hostValue);
    ++mirrorCount;
    if (tellHost)
    {
        tell[row] = 1;
    }
}

void Front::mirror(std::size_t row, float hostValue, bool tellHost, std::vector<std::size_t>* extra)
{
    const auto other = partner(row);
    if (!other.has_value())
    {
        return;
    }
    setQuietly(*other, hostValue, tellHost);
    if (config.equalise != Equalise::allFour)
    {
        return;
    }
    // The rest of the edited row's part: its partners take its values.
    const auto own = envelopeRows(0);
    const bool partA = std::ranges::find(own, row) != own.end();
    const auto mine = envelopeRows(partA ? 0 : 1);
    for (const auto r : mine)
    {
        if (r == row)
        {
            continue;
        }
        const auto o = partner(r).value_or(r);
        if (!sameBits(param(o).getValue(), param(r).getValue()))
        {
            setQuietly(o, param(r).getValue(), tellHost);
            if (extra != nullptr)
            {
                extra->push_back(o);
            }
        }
    }
}

void Front::setLink(bool on)
{
    if (on && !link)
    {
        const auto shown = processor->selectedPart();
        const auto from = envelopeRows(shown);
        const auto to = envelopeRows(1 - shown);
        for (std::size_t k = 0; k < knobs; ++k)
        {
            const float v = param(from[k]).getValue();
            if (sameBits(param(to[k]).getValue(), v))
            {
                continue;
            }
            if (config.switchOn == SwitchOn::gestures)
            {
                // A button's way (the VST3 portal): begin, set and end in a row.
                param(to[k]).beginChangeGesture();
                param(to[k]).setValueNotifyingHost(v);
                param(to[k]).endChangeGesture();
            }
            else
            {
                setQuietly(to[k], v, true);
            }
        }
    }
    link = on;
}

void Front::beginDrag(std::size_t row)
{
    param(row).beginChangeGesture();
    if (link && config.detect == Detect::atSource && config.gesture == Gesture::both)
    {
        if (const auto other = partner(row))
        {
            param(*other).beginChangeGesture();
        }
    }
}

void Front::drag(std::size_t row, float hostValue)
{
    param(row).setValueNotifyingHost(hostValue);
    if (!link || config.detect != Detect::atSource)
    {
        return;
    }
    const auto other = partner(row);
    if (!other.has_value())
    {
        return;
    }
    // On the message thread, so each told at once: inside its open gesture
    // (both), or outside any (editedOnly).
    if (!sameBits(param(*other).getValue(), hostValue))
    {
        param(*other).setValueNotifyingHost(hostValue);
        ++mirrorCount;
    }
    if (config.equalise == Equalise::allFour)
    {
        std::vector<std::size_t> extra;
        mirror(row, hostValue, false, &extra);
        for (const auto r : extra)
        {
            param(r).sendValueChangedMessageToListeners(param(r).getValue());
        }
    }
}

void Front::endDrag(std::size_t row)
{
    param(row).endChangeGesture();
    if (link && config.detect == Detect::atSource && config.gesture == Gesture::both)
    {
        if (const auto other = partner(row))
        {
            param(*other).endChangeGesture();
        }
    }
}

void Front::hostSet(std::size_t row, float hostValue)
{
    auto& p = param(row);
    if (!juce::approximatelyEqual(p.getValue(), hostValue))
    {
        context = Context::hostCall;
        p.setValueNotifyingHost(hostValue);
        context = Context::message;
    }
    if (link && config.detect == Detect::atSource && config.host != HostPath::notMirrored)
    {
        mirror(row, hostValue, config.host == HostPath::mirrorNotify, nullptr);
    }
}

void Front::hostPoints(std::size_t row, const std::vector<Point>& points)
{
    if (points.empty())
    {
        return;
    }
    for (const auto& pt : points)
    {
        processor->hostPoint(static_cast<int>(row), pt.offset, pt.value, pt.ramp);
    }
    // JUCE's wrapper sets the row to the last point, inside its own call.
    const float last = points.back().value;
    if (!juce::approximatelyEqual(param(row).getValue(), last))
    {
        context = Context::hostCall;
        param(row).setValueNotifyingHost(last);
        context = Context::message;
    }
    if (!link || config.detect != Detect::atSource || config.host == HostPath::notMirrored)
    {
        return;
    }
    if (const auto other = partner(row))
    {
        // The partner takes the same points at the same samples.
        for (const auto& pt : points)
        {
            processor->hostPoint(static_cast<int>(*other), pt.offset, pt.value, pt.ramp);
        }
        mirror(row, last, config.host == HostPath::mirrorNotify, nullptr);
    }
}

void Front::load(const anoesis::interop::Patch& p)
{
    processor->load(p);
}

void Front::process(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    if (link && config.detect == Detect::byDiff)
    {
        // Whatever envelope row changed since the last block, whoever changed
        // it: its partner takes it at the block's start.
        for (std::size_t part = 0; part < 2; ++part)
        {
            for (const auto r : envelopeRows(part))
            {
                const float v = param(r).getValue();
                const auto o = partner(r).value_or(r);
                if (!sameBits(v, lastSeen[r]) && sameBits(param(o).getValue(), lastSeen[o]))
                {
                    setQuietly(o, v, true);
                }
            }
        }
    }
    if (link && config.detect == Detect::atSource)
    {
        const auto& map = processor->settingsStore().midiMap();
        const auto respond = processor->settingsStore().respondsToCcs();
        for (const auto meta : midi)
        {
            const auto m = meta.getMessage();
            if (!respond || !m.isController())
            {
                continue;
            }
            const auto t = map.target(m.getControllerNumber());
            if (t < 0)
            {
                continue;
            }
            const auto other = partner(static_cast<std::size_t>(t));
            if (!other.has_value())
            {
                continue;
            }
            const float v = anoesis::interop::hostValueForCc(param(*other).spec(), m.getControllerValue());
            processor->hostPoint(static_cast<int>(*other), meta.samplePosition, v, 0);
            mirror(static_cast<std::size_t>(t), v, true, nullptr);
        }
    }
    for (std::size_t part = 0; part < 2; ++part)
    {
        for (const auto r : envelopeRows(part))
        {
            lastSeen[r] = param(r).getValue();
        }
    }
    processor->processBlock(buffer, midi);
}

void Front::tick()
{
    processor->messageTick();
    for (std::size_t r = 0; r < tell.size(); ++r)
    {
        if (tell[r] != 0)
        {
            tell[r] = 0;
            param(r).notifyHost();
        }
    }
}

// ---------------------------------------------------------------------------

Host::Host(Front& f, Recorder r) : front(&f), mode(r)
{
    front->attach([this](const HostMessage& m) { receive(m); });
}

void Host::draw(std::size_t row, std::vector<std::pair<std::int64_t, float>> steps)
{
    lane[row] = std::move(steps);
    disabled[row] = false;
}

bool Host::enabled(std::size_t row) const
{
    const auto it = disabled.find(row);
    return lane.contains(row) && (it == disabled.end() || !it->second);
}

void Host::receive(const HostMessage& m)
{
    switch (m.kind)
    {
    case HostMessage::Kind::begin:
        ++count.begins;
        inGesture[m.row] = true;
        break;
    case HostMessage::Kind::end:
        ++count.ends;
        inGesture[m.row] = false;
        break;
    case HostMessage::Kind::change:
    {
        ++count.changes;
        const bool gesture = inGesture[m.row];
        count.changesOutsideGesture += gesture ? 0 : 1;
        bool record = false;
        switch (mode)
        {
        case Recorder::read:
            break;
        case Recorder::touch:
            record = gesture;
            break;
        case Recorder::latch:
            record = true;
            break;
        case Recorder::readOverride:
            if (enabled(m.row))
            {
                disabled[m.row] = true;
                ++count.overrides;
            }
            break;
        }
        if (record)
        {
            take[m.row].emplace_back(now, m.value);
            ++count.recorded;
        }
        break;
    }
    }
}

std::vector<float> Host::play(std::size_t blocks, int n, const std::function<void(std::size_t)>& before,
                              const juce::MidiBuffer& first)
{
    count = {};
    take.clear();
    std::vector<float> out;
    out.reserve(blocks * static_cast<std::size_t>(n));
    juce::AudioBuffer<float> buffer{2, n};
    for (std::size_t b = 0; b < blocks; ++b)
    {
        const auto start = static_cast<std::int64_t>(b) * n;
        now = start;
        if (before)
        {
            before(b);
        }
        // The lanes not being written, their points in this block.
        for (const auto& [row, steps] : lane)
        {
            if (!enabled(row) || take.contains(row))
            {
                continue;
            }
            std::vector<Point> points;
            for (const auto& [t, v] : steps)
            {
                if (t >= start && t < start + n)
                {
                    points.push_back({.offset = static_cast<int>(t - start), .value = v, .ramp = 0});
                }
            }
            front->hostPoints(row, points);
        }
        buffer.clear();
        juce::MidiBuffer midi = b == 0 ? first : juce::MidiBuffer{};
        if (midiFor)
        {
            midiFor(b, midi);
        }
        front->process(buffer, midi);
        out.insert(out.end(), buffer.getReadPointer(0), buffer.getReadPointer(0) + n);
        now = start + n;
        if ((b + 1) % tickBlocks == 0)
        {
            front->tick();
        }
    }
    // Each recording replaces its lane from its first value: latch to the
    // end, touch to its last.
    for (auto& [row, recorded] : take)
    {
        auto& old = lane[row];
        const auto from = recorded.front().first;
        const auto to = mode == Recorder::latch ? std::numeric_limits<std::int64_t>::max() : recorded.back().first;
        std::erase_if(old, [&](const auto& p) { return p.first >= from && p.first <= to; });
        old.insert(old.end(), recorded.begin(), recorded.end());
        std::ranges::stable_sort(old, {}, &std::pair<std::int64_t, float>::first);
        disabled[row] = false;
    }
    return out;
}

} // namespace anoesis::test::link
