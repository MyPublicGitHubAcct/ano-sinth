// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The VST3 shim's proxies (M1.9 task 3, stage 2;
// docs/interop/host-bridge.md#as-built), in front of a fake factory and a
// fake component: the audio component comes wrapped, every call reaches the
// component, process() passes each queue's points with their offsets and
// lines to the processor that attached, and the references balance.

#include "earlier_settings.hpp"
#include "plugin_processor.hpp"

// JUCE's VST3 headers in full (after JUCE itself, whose warning macros they
// use): this file defines the interfaces' IDs (the test runner hosts no VST3,
// so nothing else does).
#include <juce_audio_processors_headless/format_types/juce_VST3Headers.h>

#include "shims/vst3_proxies.hpp"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstring>
#include <utility>
#include <vector>

using namespace Steinberg;
namespace v3 = brutalis::shim::vst3;

// The fakes are COM objects, as the shim's proxies are: the checks the shims'
// directory turns off for the same reasons (plugin/source/shims/.clang-tidy)
// are off here too.
// NOLINTBEGIN(cppcoreguidelines-pro-bounds-array-to-pointer-decay,cppcoreguidelines-owning-memory,cppcoreguidelines-pro-type-reinterpret-cast)

namespace
{

/// Fake objects alive.
std::atomic<int> alive{0}; // NOLINT(cppcoreguidelines-avoid-non-const-global-variables): the fakes count themselves

/// The reference counting every fake shares.
class Counted
{
public:
    Counted() noexcept
    {
        ++alive;
    }
    virtual ~Counted()
    {
        --alive;
    }
    Counted(const Counted&) = delete;
    Counted& operator=(const Counted&) = delete;
    Counted(Counted&&) = delete;
    Counted& operator=(Counted&&) = delete;

    uint32 retain() noexcept
    {
        return ++references;
    }
    uint32 drop() noexcept
    {
        const auto left = --references;
        if (left == 0)
        {
            delete this;
        }
        return left;
    }

private:
    std::atomic<uint32> references{1};
};

#define FAKE_REFERENCES /* NOLINT(cppcoreguidelines-macro-usage) */                                                    \
    uint32 PLUGIN_API addRef() override                                                                                \
    {                                                                                                                  \
        return retain();                                                                                               \
    }                                                                                                                  \
    uint32 PLUGIN_API release() override                                                                               \
    {                                                                                                                  \
        return drop();                                                                                                 \
    }

/// What the fake component saw.
struct Seen
{
    int processed = 0;
    int pointsBeforeProcess = -1;
    bool active = false;
};

/// The points a processor would take.
class Sink final : public brutalis::shim::PointSink
{
public:
    struct Point
    {
        int index;
        int offset;
        float value;
        int ramp;
    };
    void hostPoint(int index, int offset, float value, int ramp) noexcept override
    {
        if (count < held.size())
        {
            held[count] = {.index = index, .offset = offset, .value = value, .ramp = ramp};
            ++count;
        }
    }
    /// The points taken, in order.
    [[nodiscard]] std::vector<Point> points() const
    {
        return {held.begin(), held.begin() + static_cast<std::ptrdiff_t>(count)};
    }
    void clear() noexcept
    {
        count = 0;
    }

private:
    std::array<Point, 16> held{};
    std::size_t count = 0;
};

/// A component offering IComponent and IAudioProcessor (no units, no
/// connection point), as a stand-in for JUCE's.
class FakeComponent final : public Vst::IComponent, public Vst::IAudioProcessor, public Counted
{
public:
    FakeComponent(Seen& s, const Sink& k) noexcept : seen(s), sink(k) {}

    tresult PLUGIN_API queryInterface(const TUID wanted, void** obj) override
    {
        if (v3::same(wanted, FUnknown::iid) || v3::same(wanted, IPluginBase::iid) ||
            v3::same(wanted, Vst::IComponent::iid))
        {
            *obj = static_cast<Vst::IComponent*>(this);
            retain();
            return kResultOk;
        }
        if (v3::same(wanted, Vst::IAudioProcessor::iid))
        {
            *obj = static_cast<Vst::IAudioProcessor*>(this);
            retain();
            return kResultOk;
        }
        *obj = nullptr;
        return kNoInterface;
    }
    FAKE_REFERENCES

    tresult PLUGIN_API initialize(FUnknown* /*context*/) override
    {
        return kResultOk;
    }
    tresult PLUGIN_API terminate() override
    {
        return kResultOk;
    }
    tresult PLUGIN_API getControllerClassId(TUID /*classId*/) override
    {
        return kNotImplemented;
    }
    tresult PLUGIN_API setIoMode(Vst::IoMode /*mode*/) override
    {
        return kResultOk;
    }
    int32 PLUGIN_API getBusCount(Vst::MediaType /*type*/, Vst::BusDirection /*dir*/) override
    {
        return 7;
    }
    tresult PLUGIN_API getBusInfo(Vst::MediaType /*type*/, Vst::BusDirection /*dir*/, int32 /*index*/,
                                  Vst::BusInfo& /*bus*/) override
    {
        return kResultFalse;
    }
    tresult PLUGIN_API getRoutingInfo(Vst::RoutingInfo& /*inInfo*/, Vst::RoutingInfo& /*outInfo*/) override
    {
        return kNotImplemented;
    }
    tresult PLUGIN_API activateBus(Vst::MediaType /*type*/, Vst::BusDirection /*dir*/, int32 /*index*/,
                                   TBool /*state*/) override
    {
        return kResultOk;
    }
    tresult PLUGIN_API setActive(TBool state) override
    {
        seen.active = state != 0;
        return kResultOk;
    }
    tresult PLUGIN_API setState(IBStream* /*state*/) override
    {
        return kResultOk;
    }
    tresult PLUGIN_API getState(IBStream* /*state*/) override
    {
        return kResultOk;
    }

    tresult PLUGIN_API setBusArrangements(Vst::SpeakerArrangement* /*inputs*/, int32 /*numIns*/,
                                          Vst::SpeakerArrangement* /*outputs*/, int32 /*numOuts*/) override
    {
        return kResultOk;
    }
    tresult PLUGIN_API getBusArrangement(Vst::BusDirection /*dir*/, int32 /*index*/,
                                         Vst::SpeakerArrangement& /*arr*/) override
    {
        return kResultFalse;
    }
    tresult PLUGIN_API canProcessSampleSize(int32 /*symbolicSampleSize*/) override
    {
        return kResultOk;
    }
    uint32 PLUGIN_API getLatencySamples() override
    {
        return 3;
    }
    tresult PLUGIN_API setupProcessing(Vst::ProcessSetup& /*setup*/) override
    {
        return kResultOk;
    }
    tresult PLUGIN_API setProcessing(TBool /*state*/) override
    {
        return kResultOk;
    }
    tresult PLUGIN_API process(Vst::ProcessData& /*data*/) override
    {
        ++seen.processed;
        seen.pointsBeforeProcess = static_cast<int>(sink.points().size());
        return kResultOk;
    }
    uint32 PLUGIN_API getTailSamples() override
    {
        return 0;
    }

private:
    Seen& seen;
    const Sink& sink;
};

/// Any other class's object (the controller's stand-in).
class FakeOther final : public FUnknown, public Counted
{
public:
    tresult PLUGIN_API queryInterface(const TUID wanted, void** obj) override
    {
        if (v3::same(wanted, FUnknown::iid))
        {
            *obj = static_cast<FUnknown*>(this);
            retain();
            return kResultOk;
        }
        *obj = nullptr;
        return kNoInterface;
    }
    FAKE_REFERENCES
};

const TUID audioClass = INLINE_UID(1, 2, 3, 4); // NOLINT(bugprone-signed-bitwise): the SDK's macro
const TUID otherClass = INLINE_UID(5, 6, 7, 8); // NOLINT(bugprone-signed-bitwise): the SDK's macro

/// A factory of two classes: the audio component and another. Making the
/// component, it attaches the processor to the creating shim, as JUCE's
/// processor does from its constructor.
class FakeFactory final : public IPluginFactory, public Counted
{
public:
    FakeFactory(Seen& s, Sink& k, juce::AudioProcessor& p) noexcept : seen(s), sink(k), processor(p) {}

    tresult PLUGIN_API queryInterface(const TUID wanted, void** obj) override
    {
        if (v3::same(wanted, FUnknown::iid) || v3::same(wanted, IPluginFactory::iid))
        {
            *obj = static_cast<IPluginFactory*>(this);
            retain();
            return kResultOk;
        }
        *obj = nullptr;
        return kNoInterface;
    }
    FAKE_REFERENCES

    tresult PLUGIN_API getFactoryInfo(PFactoryInfo* info) override
    {
        *info = PFactoryInfo{"Vendor", "", "", 0};
        return kResultOk;
    }
    int32 PLUGIN_API countClasses() override
    {
        return 2;
    }
    tresult PLUGIN_API getClassInfo(int32 index, PClassInfo* info) override
    {
        if (index == 0)
        {
            *info = PClassInfo{audioClass, PClassInfo::kManyInstances, kVstAudioEffectClass, "Audio"};
            return kResultOk;
        }
        *info = PClassInfo{otherClass, PClassInfo::kManyInstances, kVstComponentControllerClass, "Other"};
        return kResultOk;
    }
    tresult PLUGIN_API createInstance(FIDString cid, FIDString wanted, void** obj) override
    {
        creatingDuringCall = brutalis::shim::creatingShim() != nullptr;
        FUnknown* made = nullptr;
        if (v3::same(cid, audioClass))
        {
            brutalis::shim::attachToCreatingShim(processor, sink);
            made = static_cast<Vst::IComponent*>(new FakeComponent(seen, sink));
        }
        else
        {
            made = new FakeOther;
        }
        const auto result = made->queryInterface(wanted, obj);
        made->release();
        return result;
    }

    bool creatingDuringCall = false;

private:
    Seen& seen;
    Sink& sink;
    juce::AudioProcessor& processor;
};

/// A VST3 queue of points.
class Queue final : public Vst::IParamValueQueue
{
public:
    Queue(Vst::ParamID i, std::vector<std::pair<int32, Vst::ParamValue>> p) : id(i), points(std::move(p)) {}
    tresult PLUGIN_API queryInterface(const TUID /*wanted*/, void** obj) override
    {
        *obj = nullptr;
        return kNoInterface;
    }
    uint32 PLUGIN_API addRef() override
    {
        return 1;
    }
    uint32 PLUGIN_API release() override
    {
        return 1;
    }
    Vst::ParamID PLUGIN_API getParameterId() override
    {
        return id;
    }
    int32 PLUGIN_API getPointCount() override
    {
        return static_cast<int32>(points.size());
    }
    tresult PLUGIN_API getPoint(int32 index, int32& offset, Vst::ParamValue& value) override
    {
        offset = points[static_cast<std::size_t>(index)].first;
        value = points[static_cast<std::size_t>(index)].second;
        return kResultOk;
    }
    tresult PLUGIN_API addPoint(int32 /*offset*/, Vst::ParamValue /*value*/, int32& /*index*/) override
    {
        return kResultFalse;
    }

private:
    Vst::ParamID id;
    std::vector<std::pair<int32, Vst::ParamValue>> points;
};

class Changes final : public Vst::IParameterChanges
{
public:
    tresult PLUGIN_API queryInterface(const TUID /*wanted*/, void** obj) override
    {
        *obj = nullptr;
        return kNoInterface;
    }
    uint32 PLUGIN_API addRef() override
    {
        return 1;
    }
    uint32 PLUGIN_API release() override
    {
        return 1;
    }
    int32 PLUGIN_API getParameterCount() override
    {
        return static_cast<int32>(queues.size());
    }
    Vst::IParamValueQueue* PLUGIN_API getParameterData(int32 index) override
    {
        return &queues[static_cast<std::size_t>(index)];
    }
    Vst::IParamValueQueue* PLUGIN_API addParameterData(const Vst::ParamID& /*id*/, int32& /*index*/) override
    {
        return nullptr;
    }
    std::vector<Queue> queues;
};

template <typename I>
I* queried(FUnknown* from)
{
    void* obj = nullptr;
    return from->queryInterface(I::iid, &obj) == kResultOk ? static_cast<I*>(obj) : nullptr;
}

} // namespace

TEST_CASE("the VST3 shim wraps the audio component, and only it", "[host-bridge]")
{
    // The proxies forward to fakes; the processor only gives its parameters.
    brutalis::PluginProcessor processor{
        brutalis::PluginProcessor::Options{.seed = 1, .settings = anoesis::test::earlierSettings()}};
    Seen seen;
    Sink sink;
    {
        auto* fake = new FakeFactory(seen, sink, processor);
        auto* factory = new v3::FactoryProxy(fake);
        CHECK(factory->countClasses() == 2);
        CHECK(queried<IPluginFactory2>(factory) == nullptr); // the fake has no IPluginFactory2

        // The other class: the fake's own object.
        FUnknown* other = nullptr;
        REQUIRE(factory->createInstance(otherClass, FUnknown::iid, reinterpret_cast<void**>(&other)) == kResultOk);
        CHECK(dynamic_cast<FakeOther*>(other) != nullptr);
        other->release();

        // The audio component: a proxy, the processor attached to it inside
        // the fake's call, and not after.
        Vst::IComponent* component = nullptr;
        REQUIRE(factory->createInstance(audioClass, Vst::IComponent::iid, reinterpret_cast<void**>(&component)) ==
                kResultOk);
        CHECK(fake->creatingDuringCall);
        CHECK(brutalis::shim::creatingShim() == nullptr);
        CHECK(dynamic_cast<v3::ComponentProxy*>(component) != nullptr);
        CHECK(component->getBusCount(Vst::kAudio, Vst::kOutput) == 7);
        component->setActive(TBool{1});
        CHECK(seen.active);
        // The interfaces the fake offers, and none it doesn't.
        auto* audio = queried<Vst::IAudioProcessor>(component);
        REQUIRE(audio != nullptr);
        CHECK(audio->getLatencySamples() == 3);
        CHECK(queried<Vst::IUnitInfo>(component) == nullptr);
        CHECK(queried<Vst::IConnectionPoint>(component) == nullptr);

        SECTION("process() passes each queue's points, each the end of a line from the one before")
        {
            const auto volume = brutalis::shim::vst3ParameterId("main.volume");
            const auto cutoff = brutalis::shim::vst3ParameterId("filter.a.cutoff");
            Changes changes;
            changes.queues.emplace_back(volume, std::vector<std::pair<int32, Vst::ParamValue>>{{199, 1.0}, {200, 0.3}});
            changes.queues.emplace_back(cutoff, std::vector<std::pair<int32, Vst::ParamValue>>{{511, 0.75}});
            changes.queues.emplace_back(Vst::ParamID{12345}, std::vector<std::pair<int32, Vst::ParamValue>>{{0, 0.5}});
            Vst::ProcessData data{};
            data.numSamples = 512;
            data.inputParameterChanges = &changes;
            CHECK(audio->process(data) == kResultOk);
            CHECK(seen.processed == 1);
            CHECK(seen.pointsBeforeProcess == 3); // before the component's process()
            REQUIRE(sink.points().size() == 3);
            const auto volumeRow = static_cast<int>(brutalis::rowIndex("main.volume").value_or(0));
            const auto cutoffRow = static_cast<int>(brutalis::rowIndex("filter.a.cutoff").value_or(0));
            CHECK(sink.points()[0].index == volumeRow);
            CHECK(sink.points()[0].offset == 199);
            CHECK(sink.points()[0].ramp == 200);
            CHECK(sink.points()[1].offset == 200);
            CHECK(sink.points()[1].ramp == 1);
            CHECK(sink.points()[2].index == cutoffRow);
            CHECK(sink.points()[2].ramp == 512);

            // A flush (no samples) passes none.
            data.numSamples = 0;
            sink.clear();
            CHECK(audio->process(data) == kResultOk);
            CHECK(seen.processed == 2);
            CHECK(sink.points().empty());
        }

        audio->release();
        component->release();
        factory->release();
    }
    // Every reference given back: the fakes are gone.
    CHECK(alive.load() == 0);
}

// NOLINTEND(cppcoreguidelines-pro-bounds-array-to-pointer-decay,cppcoreguidelines-owning-memory,cppcoreguidelines-pro-type-reinterpret-cast)
