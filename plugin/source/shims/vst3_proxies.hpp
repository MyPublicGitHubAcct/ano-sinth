// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The VST3 shim's proxies (docs/interop/host-bridge.md#as-built). The
// factory proxy hands the host the answers of the factory it wraps (JUCE's),
// except that the audio component comes wrapped: a component proxy offers the
// host every interface JUCE's component offers it, forwarding each call, and
// its process() first passes every parameter queue's points, with their
// offsets, to the processor. Header-only, so the tests can put them in front
// of a fake component.

#pragma once

#include "host_points.hpp"

// The headers only: the plugin's VST3 wrapper defines the interface IDs. A
// test that includes the full header first keeps its definitions.
#ifndef JUCE_VST3HEADERS_INCLUDE_HEADERS_ONLY
#define JUCE_VST3HEADERS_INCLUDE_HEADERS_ONLY 1 // NOLINT(cppcoreguidelines-macro-usage): JUCE's switch
#endif
#include <juce_audio_processors_headless/format_types/juce_VST3Headers.h>

#include <atomic>
#include <cstdint>
#include <cstring>

namespace brutalis::shim::vst3
{

// COM at the VST3 SDK's interfaces: interface IDs are char[16] arrays its
// functions take as pointers, and objects own themselves through their
// reference counts (plugin/source/shims/.clang-tidy, which a file that
// includes this header from elsewhere doesn't see).
// NOLINTBEGIN(cppcoreguidelines-pro-bounds-array-to-pointer-decay,cppcoreguidelines-owning-memory)

using namespace Steinberg;

inline bool same(const TUID a, const TUID b) noexcept
{
    return FUnknownPrivate::iidEqual(a, b);
}

template <typename I>
[[nodiscard]] I* query(FUnknown* from) noexcept
{
    void* obj = nullptr;
    if (from != nullptr && from->queryInterface(I::iid, &obj) == kResultOk)
    {
        return static_cast<I*>(obj);
    }
    return nullptr;
}

template <typename I>
void drop(I*& p) noexcept
{
    if (p != nullptr)
    {
        p->release();
        p = nullptr;
    }
}

/// JUCE's audio component, wrapped.
class ComponentProxy final : public Vst::IComponent,
                             public Vst::IAudioProcessor,
                             public Vst::IUnitInfo,
                             public Vst::IConnectionPoint,
                             public Vst::IProcessContextRequirements,
                             public Shim
{
public:
    ComponentProxy() = default;
    ~ComponentProxy() override
    {
        drop(requirements);
        drop(connection);
        drop(units);
        drop(processor);
        drop(component);
    }
    ComponentProxy(const ComponentProxy&) = delete;
    ComponentProxy& operator=(const ComponentProxy&) = delete;
    ComponentProxy(ComponentProxy&&) = delete;
    ComponentProxy& operator=(ComponentProxy&&) = delete;

    /// Takes the reference `inner` holds.
    void adopt(Vst::IComponent* inner) noexcept
    {
        component = inner;
        processor = query<Vst::IAudioProcessor>(inner);
        units = query<Vst::IUnitInfo>(inner);
        connection = query<Vst::IConnectionPoint>(inner);
        requirements = query<Vst::IProcessContextRequirements>(inner);
    }

    // FUnknown
    tresult PLUGIN_API queryInterface(const TUID wanted, void** obj) override
    {
        const auto give = [&](auto* self)
        {
            *obj = self;
            addRef();
            return kResultOk;
        };
        if (same(wanted, FUnknown::iid) || same(wanted, IPluginBase::iid) || same(wanted, Vst::IComponent::iid))
        {
            return give(static_cast<Vst::IComponent*>(this));
        }
        if (processor != nullptr && same(wanted, Vst::IAudioProcessor::iid))
        {
            return give(static_cast<Vst::IAudioProcessor*>(this));
        }
        if (units != nullptr && same(wanted, Vst::IUnitInfo::iid))
        {
            return give(static_cast<Vst::IUnitInfo*>(this));
        }
        if (connection != nullptr && same(wanted, Vst::IConnectionPoint::iid))
        {
            return give(static_cast<Vst::IConnectionPoint*>(this));
        }
        if (requirements != nullptr && same(wanted, Vst::IProcessContextRequirements::iid))
        {
            return give(static_cast<Vst::IProcessContextRequirements*>(this));
        }
        // JUCE's own interfaces (its class ID, ARA): JUCE's objects.
        return component->queryInterface(wanted, obj);
    }
    uint32 PLUGIN_API addRef() override
    {
        return ++references;
    }
    uint32 PLUGIN_API release() override
    {
        const auto left = --references;
        if (left == 0)
        {
            delete this;
        }
        return left;
    }

    // IPluginBase
    tresult PLUGIN_API initialize(FUnknown* context) override
    {
        return component->initialize(context);
    }
    tresult PLUGIN_API terminate() override
    {
        return component->terminate();
    }

    // IComponent
    tresult PLUGIN_API getControllerClassId(TUID classId) override
    {
        return component->getControllerClassId(classId);
    }
    tresult PLUGIN_API setIoMode(Vst::IoMode mode) override
    {
        return component->setIoMode(mode);
    }
    int32 PLUGIN_API getBusCount(Vst::MediaType type, Vst::BusDirection dir) override
    {
        return component->getBusCount(type, dir);
    }
    tresult PLUGIN_API getBusInfo(Vst::MediaType type, Vst::BusDirection dir, int32 index, Vst::BusInfo& bus) override
    {
        return component->getBusInfo(type, dir, index, bus);
    }
    tresult PLUGIN_API getRoutingInfo(Vst::RoutingInfo& inInfo, Vst::RoutingInfo& outInfo) override
    {
        return component->getRoutingInfo(inInfo, outInfo);
    }
    tresult PLUGIN_API activateBus(Vst::MediaType type, Vst::BusDirection dir, int32 index, TBool state) override
    {
        return component->activateBus(type, dir, index, state);
    }
    tresult PLUGIN_API setActive(TBool state) override
    {
        return component->setActive(state);
    }
    tresult PLUGIN_API setState(IBStream* state) override
    {
        return component->setState(state);
    }
    tresult PLUGIN_API getState(IBStream* state) override
    {
        return component->getState(state);
    }

    // IAudioProcessor
    tresult PLUGIN_API setBusArrangements(Vst::SpeakerArrangement* inputs, int32 numIns,
                                          Vst::SpeakerArrangement* outputs, int32 numOuts) override
    {
        return processor->setBusArrangements(inputs, numIns, outputs, numOuts);
    }
    tresult PLUGIN_API getBusArrangement(Vst::BusDirection dir, int32 index, Vst::SpeakerArrangement& arr) override
    {
        return processor->getBusArrangement(dir, index, arr);
    }
    tresult PLUGIN_API canProcessSampleSize(int32 symbolicSampleSize) override
    {
        return processor->canProcessSampleSize(symbolicSampleSize);
    }
    uint32 PLUGIN_API getLatencySamples() override
    {
        return processor->getLatencySamples();
    }
    tresult PLUGIN_API setupProcessing(Vst::ProcessSetup& setup) override
    {
        return processor->setupProcessing(setup);
    }
    tresult PLUGIN_API setProcessing(TBool state) override
    {
        return processor->setProcessing(state);
    }
    tresult PLUGIN_API process(Vst::ProcessData& data) override
    {
        // A flush (no samples) carries no block for points to land in.
        if (data.numSamples > 0 && data.inputParameterChanges != nullptr && attached())
        {
            auto& changes = *data.inputParameterChanges;
            for (int32 q = 0; q < changes.getParameterCount(); ++q)
            {
                auto* queue = changes.getParameterData(q);
                if (queue == nullptr)
                {
                    continue;
                }
                const int index = indexOf(queue->getParameterId());
                if (index < 0)
                {
                    continue;
                }
                // Each point is the end of a line from the one before; the
                // first's from the implicit point at -1.
                int32 previous = -1;
                for (int32 p = 0; p < queue->getPointCount(); ++p)
                {
                    int32 offset = 0;
                    Vst::ParamValue value = 0.0;
                    if (queue->getPoint(p, offset, value) != kResultOk)
                    {
                        continue;
                    }
                    send(index, offset, static_cast<float>(value), offset - previous);
                    previous = offset;
                }
            }
        }
        return processor->process(data);
    }
    uint32 PLUGIN_API getTailSamples() override
    {
        return processor->getTailSamples();
    }

    // IUnitInfo
    int32 PLUGIN_API getUnitCount() override
    {
        return units->getUnitCount();
    }
    tresult PLUGIN_API getUnitInfo(int32 unitIndex, Vst::UnitInfo& info) override
    {
        return units->getUnitInfo(unitIndex, info);
    }
    int32 PLUGIN_API getProgramListCount() override
    {
        return units->getProgramListCount();
    }
    tresult PLUGIN_API getProgramListInfo(int32 listIndex, Vst::ProgramListInfo& info) override
    {
        return units->getProgramListInfo(listIndex, info);
    }
    tresult PLUGIN_API getProgramName(Vst::ProgramListID listId, int32 programIndex, Vst::String128 name) override
    {
        return units->getProgramName(listId, programIndex, name);
    }
    tresult PLUGIN_API getProgramInfo(Vst::ProgramListID listId, int32 programIndex, Vst::CString attributeId,
                                      Vst::String128 attributeValue) override
    {
        return units->getProgramInfo(listId, programIndex, attributeId, attributeValue);
    }
    tresult PLUGIN_API hasProgramPitchNames(Vst::ProgramListID listId, int32 programIndex) override
    {
        return units->hasProgramPitchNames(listId, programIndex);
    }
    tresult PLUGIN_API getProgramPitchName(Vst::ProgramListID listId, int32 programIndex, int16 midiPitch,
                                           Vst::String128 name) override
    {
        return units->getProgramPitchName(listId, programIndex, midiPitch, name);
    }
    Vst::UnitID PLUGIN_API getSelectedUnit() override
    {
        return units->getSelectedUnit();
    }
    tresult PLUGIN_API selectUnit(Vst::UnitID unitId) override
    {
        return units->selectUnit(unitId);
    }
    tresult PLUGIN_API getUnitByBus(Vst::MediaType type, Vst::BusDirection dir, int32 busIndex, int32 channel,
                                    Vst::UnitID& unitId) override
    {
        return units->getUnitByBus(type, dir, busIndex, channel, unitId);
    }
    tresult PLUGIN_API setUnitProgramData(int32 listOrUnitId, int32 programIndex, IBStream* data) override
    {
        return units->setUnitProgramData(listOrUnitId, programIndex, data);
    }

    // IConnectionPoint
    tresult PLUGIN_API connect(Vst::IConnectionPoint* other) override
    {
        return connection->connect(other);
    }
    tresult PLUGIN_API disconnect(Vst::IConnectionPoint* other) override
    {
        return connection->disconnect(other);
    }
    tresult PLUGIN_API notify(Vst::IMessage* message) override
    {
        return connection->notify(message);
    }

    // IProcessContextRequirements
    uint32 PLUGIN_API getProcessContextRequirements() override
    {
        return requirements->getProcessContextRequirements();
    }

protected:
    [[nodiscard]] std::uint32_t formatId(const juce::String& id) const override
    {
        return vst3ParameterId(id);
    }

    std::atomic<uint32> references{1};
    Vst::IComponent* component = nullptr;
    Vst::IAudioProcessor* processor = nullptr;
    Vst::IUnitInfo* units = nullptr;
    Vst::IConnectionPoint* connection = nullptr;
    Vst::IProcessContextRequirements* requirements = nullptr;
};

/// A plugin factory (JUCE's), wrapped.
class FactoryProxy final : public IPluginFactory3
{
public:
    explicit FactoryProxy(IPluginFactory* f) noexcept
        : inner(f), inner2(query<IPluginFactory2>(f)), inner3(query<IPluginFactory3>(f))
    {
    }
    ~FactoryProxy()
    {
        drop(inner3);
        drop(inner2);
        drop(inner);
    }
    FactoryProxy(const FactoryProxy&) = delete;
    FactoryProxy& operator=(const FactoryProxy&) = delete;
    FactoryProxy(FactoryProxy&&) = delete;
    FactoryProxy& operator=(FactoryProxy&&) = delete;

    tresult PLUGIN_API queryInterface(const TUID wanted, void** obj) override
    {
        if (same(wanted, FUnknown::iid) || same(wanted, IPluginFactory::iid) ||
            (inner2 != nullptr && same(wanted, IPluginFactory2::iid)) ||
            (inner3 != nullptr && same(wanted, IPluginFactory3::iid)))
        {
            *obj = static_cast<IPluginFactory3*>(this);
            addRef();
            return kResultOk;
        }
        *obj = nullptr;
        return kNoInterface;
    }
    uint32 PLUGIN_API addRef() override
    {
        return ++references;
    }
    uint32 PLUGIN_API release() override
    {
        const auto left = --references;
        if (left == 0)
        {
            delete this;
        }
        return left;
    }

    tresult PLUGIN_API getFactoryInfo(PFactoryInfo* info) override
    {
        return inner->getFactoryInfo(info);
    }
    int32 PLUGIN_API countClasses() override
    {
        return inner->countClasses();
    }
    tresult PLUGIN_API getClassInfo(int32 index, PClassInfo* info) override
    {
        return inner->getClassInfo(index, info);
    }
    tresult PLUGIN_API getClassInfo2(int32 index, PClassInfo2* info) override
    {
        return inner2 != nullptr ? inner2->getClassInfo2(index, info) : kNotImplemented;
    }
    tresult PLUGIN_API getClassInfoUnicode(int32 index, PClassInfoW* info) override
    {
        return inner3 != nullptr ? inner3->getClassInfoUnicode(index, info) : kNotImplemented;
    }
    tresult PLUGIN_API setHostContext(FUnknown* context) override
    {
        return inner3 != nullptr ? inner3->setHostContext(context) : kNotImplemented;
    }

    tresult PLUGIN_API createInstance(FIDString cid, FIDString wanted, void** obj) override
    {
        if (!isAudioComponent(cid))
        {
            return inner->createInstance(cid, wanted, obj);
        }
        // The proxy waits while JUCE's component is made: the processor's
        // constructor attaches to it.
        auto* proxy = new ComponentProxy;
        void* made = nullptr;
        tresult result = kResultFalse;
        {
            const Creating creating{*proxy};
            result = inner->createInstance(cid, Vst::IComponent::iid, &made);
        }
        if (result != kResultOk || made == nullptr)
        {
            proxy->release();
            *obj = nullptr;
            return result;
        }
        proxy->adopt(static_cast<Vst::IComponent*>(made));
        const auto answer = proxy->queryInterface(wanted, obj);
        proxy->release();
        return answer;
    }

private:
    [[nodiscard]] bool isAudioComponent(FIDString cid) noexcept
    {
        for (int32 i = 0; i < inner->countClasses(); ++i)
        {
            PClassInfo info{};
            if (inner->getClassInfo(i, &info) == kResultOk && same(info.cid, cid) &&
                std::strcmp(info.category, kVstAudioEffectClass) == 0)
            {
                return true;
            }
        }
        return false;
    }

    std::atomic<uint32> references{1};
    IPluginFactory* inner = nullptr;
    IPluginFactory2* inner2 = nullptr;
    IPluginFactory3* inner3 = nullptr;
};

// NOLINTEND(cppcoreguidelines-pro-bounds-array-to-pointer-decay,cppcoreguidelines-owning-memory)

} // namespace brutalis::shim::vst3
