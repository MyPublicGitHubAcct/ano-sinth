// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The VST3 shim (M1.9 task 3, round 2, an experiment). The plugin's VST3
// target compiles JUCE's wrapper with GetPluginFactory renamed to
// juceVst3GetPluginFactory (a compile definition: no JUCE file changes), so
// the module's entry point is this file's. Its factory hands the host JUCE's
// factory's answers, except that the audio component comes wrapped: a proxy
// for every interface JUCE's component offers the host, forwarding each call,
// whose process() first passes every parameter queue's points to the
// processor with their offsets.

#include "host_points.hpp"

#define JUCE_VST3HEADERS_INCLUDE_HEADERS_ONLY 1
#include <juce_audio_processors_headless/format_types/juce_VST3Headers.h>

#undef GetPluginFactory

#include <atomic>
#include <cstring>

using namespace Steinberg;

extern "C" IPluginFactory* PLUGIN_API juceVst3GetPluginFactory();

namespace
{

bool same(const TUID a, const TUID b) noexcept
{
    return FUnknownPrivate::iidEqual(a, b);
}

template <typename I>
I* query(FUnknown* from) noexcept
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

class ComponentProxy final : public Vst::IComponent,
                             public Vst::IAudioProcessor,
                             public Vst::IUnitInfo,
                             public Vst::IConnectionPoint,
                             public Vst::IProcessContextRequirements,
                             public brutalis::shim::Shim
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
    tresult PLUGIN_API queryInterface(const TUID iid, void** obj) override
    {
        const auto give = [&](auto* self)
        {
            *obj = self;
            addRef();
            return kResultOk;
        };
        if (same(iid, FUnknown::iid) || same(iid, IPluginBase::iid) || same(iid, Vst::IComponent::iid))
        {
            return give(static_cast<Vst::IComponent*>(this));
        }
        if (processor != nullptr && same(iid, Vst::IAudioProcessor::iid))
        {
            return give(static_cast<Vst::IAudioProcessor*>(this));
        }
        if (units != nullptr && same(iid, Vst::IUnitInfo::iid))
        {
            return give(static_cast<Vst::IUnitInfo*>(this));
        }
        if (connection != nullptr && same(iid, Vst::IConnectionPoint::iid))
        {
            return give(static_cast<Vst::IConnectionPoint*>(this));
        }
        if (requirements != nullptr && same(iid, Vst::IProcessContextRequirements::iid))
        {
            return give(static_cast<Vst::IProcessContextRequirements*>(this));
        }
        // JUCE's own interfaces (its class ID, ARA): JUCE's objects.
        return component->queryInterface(iid, obj);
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

private:
    [[nodiscard]] std::uint32_t formatId(const juce::String& id) const override
    {
        return juce::VST3ClientExtensions::convertJuceParameterId(id, JUCE_USE_STUDIO_ONE_COMPATIBLE_PARAMETERS != 0);
    }

    std::atomic<uint32> references{1};
    Vst::IComponent* component = nullptr;
    Vst::IAudioProcessor* processor = nullptr;
    Vst::IUnitInfo* units = nullptr;
    Vst::IConnectionPoint* connection = nullptr;
    Vst::IProcessContextRequirements* requirements = nullptr;
};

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

    tresult PLUGIN_API queryInterface(const TUID iid, void** obj) override
    {
        if (same(iid, FUnknown::iid) || same(iid, IPluginFactory::iid) ||
            (inner2 != nullptr && same(iid, IPluginFactory2::iid)) ||
            (inner3 != nullptr && same(iid, IPluginFactory3::iid)))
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

    tresult PLUGIN_API createInstance(FIDString cid, FIDString iid, void** obj) override
    {
        if (!isAudioComponent(cid))
        {
            return inner->createInstance(cid, iid, obj);
        }
        // The proxy waits while JUCE's component is made: the processor's
        // constructor attaches to it.
        auto* proxy = new ComponentProxy;
        auto*& creating = brutalis::shim::creatingShim();
        creating = proxy;
        void* made = nullptr;
        const auto result = inner->createInstance(cid, Vst::IComponent::iid, &made);
        creating = nullptr;
        if (result != kResultOk || made == nullptr)
        {
            proxy->release();
            *obj = nullptr;
            return result;
        }
        proxy->adopt(static_cast<Vst::IComponent*>(made));
        const auto answer = proxy->queryInterface(iid, obj);
        proxy->release();
        return answer;
    }

private:
    bool isAudioComponent(FIDString cid) noexcept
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

} // namespace

extern "C" SMTG_EXPORT_SYMBOL IPluginFactory* PLUGIN_API GetPluginFactory()
{
    return new FactoryProxy(juceVst3GetPluginFactory());
}
