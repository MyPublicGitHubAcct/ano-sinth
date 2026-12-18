// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The session through VST3's real entry points (M1.12 task 2; stage 1's
// probe, stage 2's checks: docs/plugin/validators-and-state.md#as-built): what
// the component's getState() writes, a state restored into a new instance as
// a host restores it (the component's setState(), then the controller's
// setComponentState()) and saved again, a save between a program's selection
// and its block, a duplicated instance, every session in the corpus restored
// and read back through the controller, and a restore while another thread
// processes or on the processing thread itself. Prints Markdown tables and a
// line per check; fails if any check does. Changes nothing. Never prints the
// class ID, which JUCE derives from the identity codes. CTest: "state:VST3".
//
// usage: vst3_state <bundle.vst3> <tests/golden/sessions>

// The host defines the interfaces' IDs: the SDK's way is to compile
// funknown.cpp with INIT_CLASS_IID.
#define INIT_CLASS_IID
#include <pluginterfaces/base/funknown.cpp> // NOLINT(bugprone-suspicious-include)

#include "vst3_host.hpp"

#include <pluginterfaces/vst/ivsteditcontroller.h>
#include <pluginterfaces/vst/ivstmessage.h>

#include <anoesis/test/uniform.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace vst3_host;

namespace
{

namespace fs = std::filesystem;

/// The checks' results: a line for each, and how many failed.
struct Checks
{
    int failed = 0;
    void operator()(bool ok, const std::string& what)
    {
        std::printf("- %s: %s\n", ok ? "ok" : "FAILED", what.c_str());
        failed += ok ? 0 : 1;
    }
};

/// A component and its controller, connected as a host connects them.
struct Plugin
{
    IComponent* component = nullptr;
    IAudioProcessor* processor = nullptr;
    IEditController* controller = nullptr;
    IConnectionPoint* componentPoint = nullptr;
    IConnectionPoint* controllerPoint = nullptr;

    explicit Plugin(IPluginFactory* factory) : component(create(factory))
    {
        component->queryInterface(IAudioProcessor::iid, reinterpret_cast<void**>(&processor));
        TUID controllerId{};
        component->getControllerClassId(controllerId);
        factory->createInstance(controllerId, IEditController::iid, reinterpret_cast<void**>(&controller));
        controller->initialize(nullptr);
        component->queryInterface(IConnectionPoint::iid, reinterpret_cast<void**>(&componentPoint));
        controller->queryInterface(IConnectionPoint::iid, reinterpret_cast<void**>(&controllerPoint));
        controllerPoint->connect(componentPoint);
        componentPoint->connect(controllerPoint);
    }
    Plugin(const Plugin&) = delete;
    Plugin& operator=(const Plugin&) = delete;
    Plugin(Plugin&&) = delete;
    Plugin& operator=(Plugin&&) = delete;
    ~Plugin()
    {
        componentPoint->disconnect(controllerPoint);
        controllerPoint->disconnect(componentPoint);
        componentPoint->release();
        controllerPoint->release();
        controller->terminate();
        controller->release();
        processor->release();
        destroy(component);
    }

    [[nodiscard]] std::vector<char> save() const
    {
        Stream s;
        component->getState(&s);
        return s.bytes;
    }

    /// A host's restore: the component's state, then the controller's.
    [[nodiscard]] bool restore(const std::vector<char>& bytes) const
    {
        Stream s;
        s.bytes = bytes;
        const auto ok = component->setState(&s) == kResultOk;
        s.position = 0;
        controller->setComponentState(&s);
        return ok;
    }

    void prepare() const
    {
        SpeakerArrangement stereo = SpeakerArr::kStereo;
        processor->setBusArrangements(nullptr, 0, &stereo, 1);
        component->activateBus(kAudio, kOutput, 0, true);
        component->activateBus(kEvent, kInput, 0, true);
        ProcessSetup setup{
            .processMode = kRealtime,
            .symbolicSampleSize = kSample32,
            .maxSamplesPerBlock = 512,
            .sampleRate = 48000.0,
        };
        processor->setupProcessing(setup);
        component->setActive(true);
        processor->setProcessing(true);
    }

    void stop() const
    {
        processor->setProcessing(false);
        component->setActive(false);
    }
};

/// A parameter as the controller lists it.
struct Param
{
    ParamID id = 0;
    std::string title;
    int32 flags = 0;
    int32 steps = 0;
};

std::string text(const String128& s)
{
    std::string out;
    for (const auto c : s)
    {
        if (c == 0)
        {
            break;
        }
        out.push_back(static_cast<char>(c));
    }
    return out;
}

std::vector<Param> paramsOf(const Plugin& p)
{
    std::vector<Param> out;
    for (int32 i = 0; i < p.controller->getParameterCount(); ++i)
    {
        ParameterInfo info{};
        p.controller->getParameterInfo(i, info);
        out.push_back(Param{.id = info.id, .title = text(info.title), .flags = info.flags, .steps = info.stepCount});
    }
    return out;
}

/// One block of 512 with these parameter points at offset 0 (and any events).
void process(const Plugin& p, const std::vector<std::pair<ParamID, ParamValue>>& points, Events& events)
{
    std::vector<Queue> queues(points.size());
    Changes changes;
    for (std::size_t i = 0; i < points.size(); ++i)
    {
        queues[i].id = points[i].first;
        queues[i].points.emplace_back(0, points[i].second);
        changes.queues.push_back(&queues[i]);
    }
    std::vector<float> left(512);
    std::vector<float> right(512);
    std::array<float*, 2> channels{left.data(), right.data()};
    AudioBusBuffers out{};
    out.numChannels = 2;
    out.channelBuffers32 = channels.data();
    ProcessData data{};
    data.processMode = kRealtime;
    data.symbolicSampleSize = kSample32;
    data.numSamples = 512;
    data.numOutputs = 1;
    data.outputs = &out;
    data.inputEvents = &events;
    data.inputParameterChanges = &changes;
    p.processor->process(data);
}

bool isProgram(const Param& p)
{
    return (static_cast<unsigned>(p.flags) & static_cast<unsigned>(ParameterInfo::kIsProgramChange)) != 0;
}

/// JUCE's MIDI CC parameters (JUCE_VST3_EMULATE_MIDI_CC_WITH_PARAMETERS):
/// a value sent to one arrives as a controller message, not a row.
bool isMidiCc(const Param& p)
{
    return p.title.starts_with("MIDI CC ");
}

/// JUCE's own Bypass: a switch in the wrapper, kept in JUCE's private data.
bool isBypass(const Param& p)
{
    return (static_cast<unsigned>(p.flags) & static_cast<unsigned>(ParameterInfo::kIsBypass)) != 0;
}

/// Every parameter but the program, JUCE's Bypass and its MIDI CC ones at a random value,
/// through process() as a host's automation sends it, then a program if one
/// is given. The values sent. The program, being selected after, loads its
/// preset over them: the session then holds the program's preset and the
/// rows a host set between steps.
std::map<ParamID, float> edit(const Plugin& p, std::uint32_t seed, int program, bool blockAfter)
{
    std::mt19937 rng{seed};
    const anoesis::test::UniformReal<double> u{.a = 0.0, .b = 1.0};
    std::vector<std::pair<ParamID, ParamValue>> points;
    std::map<ParamID, float> sent;
    const auto params = paramsOf(p);
    for (const auto& q : params)
    {
        const bool readOnly = (static_cast<unsigned>(q.flags) & static_cast<unsigned>(ParameterInfo::kIsReadOnly)) != 0;
        if (isProgram(q) || isMidiCc(q) || isBypass(q) || readOnly)
        {
            continue;
        }
        const auto v = u(rng);
        points.emplace_back(q.id, v);
        sent[q.id] = static_cast<float>(v);
    }
    p.prepare();
    Events none;
    process(p, points, none);
    process(p, {}, none);
    p.stop();
    // A program is selected on the controller, as a host's program menu does
    // (docs/interop/banks.md): a value in process() reaches no program.
    if (program >= 0)
    {
        for (const auto& q : params)
        {
            if (isProgram(q))
            {
                p.controller->setParamNormalized(q.id, static_cast<double>(program) / static_cast<double>(q.steps));
            }
        }
        if (blockAfter)
        {
            p.prepare();
            process(p, {}, none);
            p.stop();
        }
    }
    return sent;
}

/// An attribute's value in the session's XML, from the first element that
/// has it.
std::string attributeOf(const std::vector<char>& state, const std::string& element, const std::string& name)
{
    const std::string s(state.begin(), state.end());
    const auto at = s.find("<" + element + " ");
    if (at == std::string::npos)
    {
        return "(none)";
    }
    const auto key = s.find(name + "=\"", at);
    if (key == std::string::npos || key > s.find('>', at))
    {
        return "(none)";
    }
    const auto start = key + name.size() + 2;
    return s.substr(start, s.find('"', start) - start);
}

std::string engineSeedOf(const std::vector<char>& state)
{
    return attributeOf(state, "engine", "seed");
}

/// A session's XML with its seed's value taken out: a duplicate's must be
/// the original's but for that. From the XML on: JUCE's header before it
/// holds the XML's length, which a seed's digits change (a leading zero is
/// not written).
std::string withoutSeed(const std::vector<char>& state)
{
    std::string s(state.begin(), state.end());
    s.erase(0, std::min(s.find("<?xml"), s.size()));
    const auto at = s.find("<engine seed=\"");
    if (at != std::string::npos)
    {
        const auto start = at + 14;
        s.erase(start, s.find('"', start) - start);
    }
    return s;
}

void printBytes(IPluginFactory* factory, Checks& check)
{
    std::printf("### Table 1: what getState() writes\n\n| what | value |\n|---|---|\n");
    std::vector<char> fresh;
    {
        const Plugin p{factory};
        fresh = p.save();
    }
    const std::string magic = "JUCEPrivateData";
    const std::string s(fresh.begin(), fresh.end());
    const bool hasMagic = s.size() > magic.size() && s.ends_with(magic);
    std::int64_t privateSize = -1;
    if (hasMagic)
    {
        std::memcpy(&privateSize, fresh.data() + fresh.size() - magic.size() - sizeof(std::int64_t),
                    sizeof(std::int64_t));
    }
    const auto sessionBytes =
        hasMagic ? fresh.size() - magic.size() - 16 - static_cast<std::size_t>(privateSize) : fresh.size();
    std::printf("| a new instance's state | %zu bytes |\n", fresh.size());
    std::printf("| the session (`getStateInformation()`) | %zu bytes, starts `%.4s` |\n", sessionBytes, fresh.data());
    std::printf("| JUCE's private data after it | %s, %lld bytes of it |\n", hasMagic ? "yes" : "no",
                static_cast<long long>(privateSize));
    std::vector<char> again;
    {
        const Plugin p{factory};
        (void)p.restore(fresh);
        again = p.save();
    }
    std::printf("| restored into a new instance and saved again | %s |\n\n",
                again == fresh ? "the same bytes" : "different");
    check(s.starts_with("VC2!"), "a new instance's state: the session, as JUCE writes its XML");
    check(hasMagic, "JUCE's private data after it");
    check(again == fresh, "a new instance's state, restored into another and saved again: the same bytes");
}

/// A part of a session's XML: the patch (the preset and any exact rows, up
/// to the interface) or the bank's changed slots.
std::string partOf(const std::vector<char>& state, const std::string& from, const std::string& to)
{
    const std::string s(state.begin(), state.end());
    const auto start = s.find(from);
    if (start == std::string::npos)
    {
        return {};
    }
    const auto end = to.empty() ? std::string::npos : s.find(to, start);
    return s.substr(start, end == std::string::npos ? std::string::npos : end - start);
}

std::string patchOf(const std::vector<char>& state)
{
    return partOf(state, "<brutalis_preset", "<interface");
}

std::string bankOf(const std::vector<char>& state)
{
    return partOf(state, "<brutalis_bank", "");
}

/// How many attribute values differ between two equal-shaped XML texts.
std::size_t valuesDiffering(const std::string& a, const std::string& b)
{
    std::size_t n = 0;
    std::size_t i = 0;
    std::size_t j = 0;
    while (i < a.size() && j < b.size())
    {
        const auto ai = a.find('"', i);
        const auto bj = b.find('"', j);
        if (ai == std::string::npos || bj == std::string::npos)
        {
            break;
        }
        const auto ae = a.find('"', ai + 1);
        const auto be = b.find('"', bj + 1);
        n += a.substr(ai, ae - ai) == b.substr(bj, be - bj) ? 0U : 1U;
        i = ae + 1;
        j = be + 1;
    }
    return n;
}

/// A new instance with program `program` selected on the controller and a
/// block processed: the program's patch as a session holds it.
std::vector<char> programReference(IPluginFactory* factory, int program)
{
    const Plugin p{factory};
    for (const auto& q : paramsOf(p))
    {
        if (isProgram(q))
        {
            p.controller->setParamNormalized(q.id, static_cast<double>(program) / static_cast<double>(q.steps));
        }
    }
    p.prepare();
    Events none;
    process(p, {}, none);
    p.stop();
    return p.save();
}

void printEdited(IPluginFactory* factory, Checks& check)
{
    std::printf("### Table 2: an edited state, restored as a host restores it\n\n"
                "Every parameter but the program, JUCE's Bypass and its MIDI CC parameters at a random value "
                "through process() (seed 0x5eed), then (b, c) program 3 selected on the controller as a host's program "
                "menu does, (c) a block processed; saved, the instance closed, a new one restored (component, "
                "then controller) and saved again. \"Program 3's patch\" is a new instance's with program 3 "
                "selected and a block processed.\n\n"
                "| | a. edits | b. edits, program 3, no block | c. edits, program 3, a block |\n|---|---|---|---|\n");
    struct Result
    {
        std::size_t params = 0;
        std::size_t ccs = 0;
        std::size_t sent = 0;
        std::size_t exact = 0;
        std::string firstWrong;
        std::string program;
        std::size_t bytes = 0;
        bool ok = false;
        bool resavedSame = false;
        std::size_t patchValuesChanged = 0;
        std::size_t bankValuesChanged = 0;
        bool patchIsProgram3 = false;
        std::string duplicate;
        bool duplicateSame = false;
        bool duplicateOwnSeed = false;
    };
    const auto reference = programReference(factory, 3);
    std::array<Result, 3> results{};
    for (int c = 0; c < 3; ++c)
    {
        auto& r = results[static_cast<std::size_t>(c)];
        std::vector<char> saved;
        std::map<ParamID, float> sent;
        std::vector<Param> params;
        {
            const Plugin a{factory};
            params = paramsOf(a);
            sent = edit(a, 0x5eedU, c == 0 ? -1 : 3, c == 2);
            saved = a.save();
        }
        r.params = params.size();
        r.ccs = static_cast<std::size_t>(std::ranges::count_if(params, isMidiCc));
        r.sent = sent.size();
        r.program = attributeOf(saved, "program", "number");
        r.bytes = saved.size();
        const Plugin b{factory};
        r.ok = b.restore(saved);
        for (const auto& [id, v] : sent)
        {
            const auto got = static_cast<float>(b.controller->getParamNormalized(id));
            if (same(got, v))
            {
                ++r.exact;
            }
            else if (r.firstWrong.empty())
            {
                const auto it = std::ranges::find_if(params, [id](const Param& q) { return q.id == id; });
                std::ostringstream w;
                w << it->title << ": " << v << " sent, " << got << " restored";
                r.firstWrong = w.str();
            }
        }
        const auto resaved = b.save();
        r.resavedSame = resaved == saved;
        r.patchValuesChanged = valuesDiffering(patchOf(saved), patchOf(resaved));
        r.bankValuesChanged = valuesDiffering(bankOf(saved), bankOf(resaved));
        r.patchIsProgram3 = patchOf(saved) == patchOf(reference);
        // A duplicated track: the original still open when the copy restores.
        const Plugin dup{factory};
        (void)dup.restore(resaved);
        const auto d = dup.save();
        std::ostringstream w;
        w << (d == resaved ? "the same bytes" : "differs") << "; but for the seed (" << engineSeedOf(d) << " for "
          << engineSeedOf(resaved) << ") " << (withoutSeed(d) == withoutSeed(resaved) ? "the same" : "different");
        r.duplicate = w.str();
        r.duplicateSame = withoutSeed(d) == withoutSeed(resaved);
        r.duplicateOwnSeed = engineSeedOf(d) != engineSeedOf(resaved);
    }
    const auto row = [&](const char* name, auto&& cell)
    {
        std::printf("| %s |", name);
        for (const auto& r : results)
        {
            std::printf(" %s |", cell(r).c_str());
        }
        std::printf("\n");
    };
    row("parameters listed", [](const Result& r)
        { return std::to_string(r.params) + " (" + std::to_string(r.ccs) + " JUCE's MIDI CC, 1 program)"; });
    row("the program the session holds (1-based)", [](const Result& r) { return r.program; });
    row("the session's patch is",
        [](const Result& r) { return std::string{r.patchIsProgram3 ? "program 3's" : "the edits'"}; });
    row("bytes", [](const Result& r) { return std::to_string(r.bytes); });
    row("setState()", [](const Result& r) { return std::string{r.ok ? "kResultOk" : "refused"}; });
    row("restored values equal to those sent, to the bit",
        [](const Result& r) { return std::to_string(r.exact) + " of " + std::to_string(r.sent); });
    row("the first that isn't", [](const Result& r) { return r.firstWrong; });
    row("saved again: the same bytes", [](const Result& r) { return std::string{r.resavedSame ? "yes" : "no"}; });
    row("values changed in the patch / the bank's slots", [](const Result& r)
        { return std::to_string(r.patchValuesChanged) + " / " + std::to_string(r.bankValuesChanged); });
    row("restored while the saving instance is open (a duplicate)", [](const Result& r) { return r.duplicate; });
    std::printf("\n");

    const auto& [edits, pending, loaded] = results;
    check(edits.ok && pending.ok && loaded.ok, "every edited state: setState() takes it");
    check(edits.exact == edits.sent && edits.sent > 200, "a. every value sent restored to the bit (" +
                                                             std::to_string(edits.exact) + " of " +
                                                             std::to_string(edits.sent) + ")");
    check(edits.program == "1.0" && !edits.patchIsProgram3, "a. the session holds program 1 and the edits");
    check(edits.resavedSame, "a. restored and saved again: the same bytes");
    check(pending.program == "4.0" && loaded.program == "4.0", "b, c. the session holds program 4 (1-based)");
    check(pending.patchIsProgram3, "b. saved before the program's block: the patch is program 3's");
    check(loaded.patchIsProgram3, "c. saved after it: the patch is program 3's");
    check(pending.patchValuesChanged == 0 && loaded.patchValuesChanged == 0,
          "b, c. restored and saved again: the patch the same");
    for (std::size_t c = 0; c < results.size(); ++c)
    {
        const auto name = std::string(1, static_cast<char>('a' + c));
        check(results[c].duplicateSame && results[c].duplicateOwnSeed,
              name + ". a duplicate: the same session but for its seed, which is its own");
    }
}

std::vector<char> readFile(const fs::path& path)
{
    std::ifstream in{path, std::ios::binary};
    return {std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{}};
}

/// The rows an .expected file pins: each row's ID and its host value's bits.
std::vector<std::pair<std::string, std::uint32_t>> expectedRows(const fs::path& path)
{
    std::ifstream in{path};
    std::vector<std::pair<std::string, std::uint32_t>> rows;
    std::string line;
    while (std::getline(in, line))
    {
        std::istringstream l{line};
        std::string kind;
        std::string id;
        std::string hex;
        l >> kind >> id >> hex;
        if (kind == "row")
        {
            rows.emplace_back(id, static_cast<std::uint32_t>(std::stoul(hex, nullptr, 16)));
        }
    }
    return rows;
}

void printCorpus(IPluginFactory* factory, const fs::path& corpus, Checks& check)
{
    std::printf("### Table 3: the session corpus through setState()\n\n"
                "Each session's bytes as a host would hand them back (no JUCE private data after them), then "
                "every row read through the controller against its .expected.\n\n"
                "| session | bytes | setState() | rows to the bit | saved, restored and saved again |\n"
                "|---|---|---|---|---|\n");
    std::vector<fs::path> sessions;
    for (const auto& e : fs::recursive_directory_iterator(corpus))
    {
        if (e.path().extension() == ".session")
        {
            sessions.push_back(e.path());
        }
    }
    std::ranges::sort(sessions);
    check(sessions.size() >= 5, "the corpus: " + std::to_string(sessions.size()) + " sessions");
    for (const auto& path : sessions)
    {
        const auto bytes = readFile(path);
        const auto rows = expectedRows(fs::path{path}.replace_extension(".expected"));
        std::vector<char> first;
        bool ok = false;
        std::size_t exact = 0;
        {
            const Plugin p{factory};
            ok = p.restore(bytes);
            for (const auto& [id, bits] : rows)
            {
                const auto got = static_cast<float>(p.controller->getParamNormalized(juceId(id.c_str())));
                exact += std::bit_cast<std::uint32_t>(got) == bits ? 1U : 0U;
            }
            first = p.save();
        }
        std::vector<char> second;
        {
            const Plugin p{factory};
            (void)p.restore(first);
            second = p.save();
        }
        const auto name = path.parent_path().filename().string() + "/" + path.stem().string();
        std::printf("| %s | %zu | %s | %zu of %zu | %s |\n", name.c_str(), bytes.size(), ok ? "kResultOk" : "refused",
                    exact, rows.size(), first == second ? "the same bytes" : "different");
        check(ok && !rows.empty() && exact == rows.size(), name + ": setState() takes it, every row to the bit");
        check(first == second, name + ": saved, restored and saved again, the same bytes");
    }
    std::printf("\n");
}

double median(std::vector<double> v)
{
    if (v.empty())
    {
        return 0.0;
    }
    std::ranges::sort(v);
    return v[v.size() / 2];
}

struct Timing
{
    std::vector<double> blocks;   ///< every process() in µs
    std::vector<double> restores; ///< every restore in µs
    int silentBlocks = 0;         ///< after the first block, a block of zeros
    int notFinite = 0;
};

/// A chord struck every 8 blocks, processed on its own thread while the
/// main thread restores a state `count` times, every 15 ms; or, with
/// onAudioThread, the processing thread restoring between its blocks.
Timing restoresWhileProcessing(IPluginFactory* factory, const std::vector<char>& state, int count, bool onAudioThread)
{
    const Plugin p{factory};
    (void)p.restore(state);
    p.prepare();
    Timing t;
    std::atomic<bool> running{true};
    int restored = 0;
    const auto blockAt = [&](int i)
    {
        Events events;
        if (i % 8 == 0)
        {
            for (const int16 key : {int16{48}, int16{55}, int16{60}, int16{64}})
            {
                Event e{};
                e.type = Event::kNoteOnEvent;
                e.noteOn.pitch = key;
                e.noteOn.velocity = 0.8f;
                e.noteOn.noteId = -1;
                events.events.push_back(e);
            }
        }
        std::vector<float> left(512);
        std::vector<float> right(512);
        std::array<float*, 2> channels{left.data(), right.data()};
        AudioBusBuffers out{};
        out.numChannels = 2;
        out.channelBuffers32 = channels.data();
        Changes changes;
        ProcessData data{};
        data.processMode = kRealtime;
        data.symbolicSampleSize = kSample32;
        data.numSamples = 512;
        data.numOutputs = 1;
        data.outputs = &out;
        data.inputEvents = &events;
        data.inputParameterChanges = &changes;
        const auto start = std::chrono::steady_clock::now();
        p.processor->process(data);
        t.blocks.push_back(std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count());
        // NOLINTNEXTLINE(clang-diagnostic-float-equal): silence is exact zeros
        if (std::ranges::all_of(left, [](float x) { return std::fpclassify(x) == FP_ZERO; }))
        {
            ++t.silentBlocks;
        }
        t.notFinite += static_cast<int>(std::ranges::count_if(left, [](float x) { return !std::isfinite(x); }));
    };
    const auto restoreOnce = [&]
    {
        const auto start = std::chrono::steady_clock::now();
        (void)p.restore(state);
        t.restores.push_back(
            std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count());
    };
    if (onAudioThread)
    {
        for (int i = 0; i < 40 + (count * 8); ++i)
        {
            blockAt(i);
            // Mid-chord: four blocks after each strike.
            if (i >= 20 && i % 8 == 4 && restored < count)
            {
                restoreOnce();
                ++restored;
            }
        }
    }
    else
    {
        std::thread audio{[&]
                          {
                              for (int i = 0; running; ++i)
                              {
                                  blockAt(i);
                                  std::this_thread::sleep_for(std::chrono::microseconds{2000});
                              }
                          }};
        std::this_thread::sleep_for(std::chrono::milliseconds{50});
        for (int i = 0; i < count; ++i)
        {
            restoreOnce();
            std::this_thread::sleep_for(std::chrono::milliseconds{15});
        }
        running = false;
        audio.join();
    }
    p.stop();
    return t;
}

void printWhileProcessing(IPluginFactory* factory, Checks& check)
{
    std::vector<char> init;
    {
        const Plugin p{factory};
        init = p.save();
    }
    std::printf("### Table 4: restores while processing (blocks of 512 at 48 kHz)\n\n"
                "A new instance's state restored again and again while a chord is struck every 8 blocks and "
                "held. A block of exact zeros is silent.\n\n"
                "| how | restores | a restore, median / max (µs) | a block, median / max (µs) | silent blocks | "
                "samples not finite |\n|---|---|---|---|---|---|\n");
    struct Case
    {
        const char* name;
        int count;
        bool onAudio;
    };
    const Case alone{
        .name = "none (the processing thread alone)",
        .count = 0,
        .onAudio = true,
    };
    const Case mainThread{
        .name = "setState() on the main thread, the processing thread running",
        .count = 20,
        .onAudio = false,
    };
    const Case audioThread{
        .name = "setState() on the processing thread, between blocks, mid-chord",
        .count = 20,
        .onAudio = true,
    };
    struct Result
    {
        const char* what;
        bool ok;
    };
    std::vector<Result> checks;
    for (const Case& c : {alone, mainThread, audioThread})
    {
        const auto t = restoresWhileProcessing(factory, init, c.count, c.onAudio);
        const auto maxOf = [](const std::vector<double>& v)
        {
            return v.empty() ? 0.0 : *std::ranges::max_element(v);
        };
        std::printf("| %s | %zu | %.0f / %.0f | %.0f / %.0f | %d of %zu | %d |\n", c.name, t.restores.size(),
                    median(t.restores), maxOf(t.restores), median(t.blocks), maxOf(t.blocks), t.silentBlocks,
                    t.blocks.size(), t.notFinite);
        checks.push_back(Result{
            .what = c.name,
            .ok = t.notFinite == 0 && std::cmp_equal(t.restores.size(), c.count) && t.blocks.size() >= 40,
        });
    }
    std::printf("\n");
    // The times are reported, not checked: in a parallel test run they are
    // the machine's load as much as the plugin's.
    for (const auto& r : checks)
    {
        check(r.ok, std::string{r.what} + ": every restore made, every sample finite");
    }
}

int run(int argc, const char* const* argv)
{
    if (argc != 3)
    {
        std::fprintf(stderr, "usage: vst3_state <bundle.vst3> <tests/golden/sessions>\n");
        return 2;
    }
    auto* factory = loadFactory(fs::path{argv[1]});
    if (factory == nullptr)
    {
        std::fprintf(stderr, "cannot load %s\n", argv[1]);
        return 1;
    }
    Checks check;
    std::printf("## VST3\n\n");
    printBytes(factory, check);
    printEdited(factory, check);
    printCorpus(factory, fs::path{argv[2]}, check);
    printWhileProcessing(factory, check);
    factory->release();
    std::printf("%d failed\n", check.failed);
    return check.failed == 0 ? 0 : 1;
}

} // namespace

int main(int argc, char** argv) // NOLINT(misc-const-correctness): main's signature
{
    try
    {
        return run(argc, argv);
    }
    catch (...)
    {
        std::fprintf(stderr, "vst3_state: an exception\n");
        return 1;
    }
}
