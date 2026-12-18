// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The session through the AU's real entry points (M1.12 task 2; stage 1's
// probe, stage 2's checks: docs/plugin/validators-and-state.md#as-built): what
// kAudioUnitProperty_ClassInfo holds, a state restored into a new instance and
// saved again, a factory preset selected as a host's preset menu does and a
// save before its block, every session in the corpus restored through
// ClassInfo, a ClassInfo from another component, and a restore while another
// thread renders or on the render thread itself. Prints Markdown tables and a
// line per check; fails if any check does. Changes nothing. The factory is
// registered in-process under a made-up description (au_host.hpp), so no
// identity code is in any ClassInfo here, and none is printed. CTest:
// "state:AU".
//
// usage: au_state <bundle.component> <factory function> <tests/golden/sessions>

#include "au_host.hpp"

#include <anoesis/test/uniform.hpp>

#include <algorithm>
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

using namespace au_host;

namespace
{

namespace fs = std::filesystem;

const CFStringRef stateKey = CFSTR("jucePluginState");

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

CFPropertyListRef saveOf(AudioUnit unit)
{
    CFPropertyListRef state = nullptr;
    UInt32 size = sizeof(state);
    AudioUnitGetProperty(unit, kAudioUnitProperty_ClassInfo, kAudioUnitScope_Global, 0, static_cast<void*>(&state),
                         &size);
    return state;
}

OSStatus restoreInto(AudioUnit unit, CFPropertyListRef state)
{
    return AudioUnitSetProperty(unit, kAudioUnitProperty_ClassInfo, kAudioUnitScope_Global, 0,
                                static_cast<const void*>(&state), sizeof(CFPropertyListRef));
}

/// The session's bytes in a ClassInfo dictionary.
std::vector<char> bytesOf(CFPropertyListRef state)
{
    const auto* dict = static_cast<CFDictionaryRef>(state);
    const auto* data = static_cast<CFDataRef>(CFDictionaryGetValue(dict, stateKey));
    if (data == nullptr)
    {
        return {};
    }
    const auto* p = reinterpret_cast<const char*>(CFDataGetBytePtr(data));
    return {p, p + CFDataGetLength(data)};
}

/// A copy of a ClassInfo with its session's bytes replaced. The caller
/// releases it.
CFPropertyListRef withBytes(CFPropertyListRef state, const std::vector<char>& bytes)
{
    auto* copy = CFDictionaryCreateMutableCopy(nullptr, 0, static_cast<CFDictionaryRef>(state));
    const auto* data =
        CFDataCreate(nullptr, reinterpret_cast<const UInt8*>(bytes.data()), static_cast<CFIndex>(bytes.size()));
    CFDictionarySetValue(copy, stateKey, data);
    CFRelease(data);
    return copy;
}

std::string text(CFStringRef s)
{
    if (s == nullptr)
    {
        return {};
    }
    std::array<char, 512> buffer{};
    CFStringGetCString(s, buffer.data(), static_cast<CFIndex>(buffer.size()), kCFStringEncodingUTF8);
    return buffer.data();
}

std::vector<AudioUnitParameterID> paramsOf(AudioUnit unit)
{
    UInt32 size = 0;
    AudioUnitGetPropertyInfo(unit, kAudioUnitProperty_ParameterList, kAudioUnitScope_Global, 0, &size, nullptr);
    std::vector<AudioUnitParameterID> ids(size / sizeof(AudioUnitParameterID));
    AudioUnitGetProperty(unit, kAudioUnitProperty_ParameterList, kAudioUnitScope_Global, 0, ids.data(), &size);
    return ids;
}

std::string nameOf(AudioUnit unit, AudioUnitParameterID id)
{
    AudioUnitParameterInfo info{};
    UInt32 size = sizeof(info);
    AudioUnitGetProperty(unit, kAudioUnitProperty_ParameterInfo, kAudioUnitScope_Global, id, &info, &size);
    auto n = text(info.cfNameString);
    if ((info.flags & kAudioUnitParameterFlag_CFNameRelease) != 0 && info.cfNameString != nullptr)
    {
        CFRelease(info.cfNameString);
    }
    return n;
}

float valueOf(AudioUnit unit, AudioUnitParameterID id)
{
    AudioUnitParameterValue v = 0.0f;
    AudioUnitGetParameter(unit, id, kAudioUnitScope_Global, 0, &v);
    return v;
}

void prepare(AudioUnit unit)
{
    AudioStreamBasicDescription format{};
    format.mSampleRate = 48000.0;
    format.mFormatID = kAudioFormatLinearPCM;
    format.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsNonInterleaved | kAudioFormatFlagIsPacked;
    format.mBytesPerPacket = 4;
    format.mFramesPerPacket = 1;
    format.mBytesPerFrame = 4;
    format.mChannelsPerFrame = 2;
    format.mBitsPerChannel = 32;
    AudioUnitSetProperty(unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Output, 0, &format, sizeof(format));
    UInt32 frames = 512;
    AudioUnitSetProperty(unit, kAudioUnitProperty_MaximumFramesPerSlice, kAudioUnitScope_Global, 0, &frames,
                         sizeof(frames));
    AudioUnitInitialize(unit);
}

/// One block of 512; the left channel.
std::vector<float> renderBlock(AudioUnit unit, AudioTimeStamp& time)
{
    std::vector<float> left(512);
    std::vector<float> right(512);
    struct
    {
        AudioBufferList list;
        AudioBuffer second;
    } buffers{};
    buffers.list.mNumberBuffers = 2;
    buffers.list.mBuffers[0] = {.mNumberChannels = 1, .mDataByteSize = 512 * 4, .mData = left.data()};
    buffers.second = {.mNumberChannels = 1, .mDataByteSize = 512 * 4, .mData = right.data()};
    AudioUnitRenderActionFlags flags = 0;
    AudioUnitRender(unit, &flags, &time, 0, 512, &buffers.list);
    time.mSampleTime += 512;
    return left;
}

void selectPreset(AudioUnit unit, SInt32 number)
{
    AUPreset preset{.presetNumber = number, .presetName = nullptr};
    AudioUnitSetProperty(unit, kAudioUnitProperty_PresentPreset, kAudioUnitScope_Global, 0, &preset, sizeof(preset));
}

/// Every parameter at a random value, as a host's automation sets it, then a
/// factory preset if one is given, then a block if asked. The values sent.
std::map<AudioUnitParameterID, float> edit(AudioUnit unit, std::uint32_t seed, int preset, bool blockAfter)
{
    std::mt19937 rng{seed};
    const anoesis::test::UniformReal<float> u{.a = 0.0f, .b = 1.0f};
    std::map<AudioUnitParameterID, float> sent;
    prepare(unit);
    for (const auto id : paramsOf(unit))
    {
        AudioUnitParameterInfo info{};
        UInt32 size = sizeof(info);
        AudioUnitGetProperty(unit, kAudioUnitProperty_ParameterInfo, kAudioUnitScope_Global, id, &info, &size);
        if ((info.flags & kAudioUnitParameterFlag_CFNameRelease) != 0 && info.cfNameString != nullptr)
        {
            CFRelease(info.cfNameString);
        }
        const auto v = info.minValue + (u(rng) * (info.maxValue - info.minValue));
        AudioUnitSetParameter(unit, id, kAudioUnitScope_Global, 0, v, 0);
        sent[id] = valueOf(unit, id);
    }
    AudioTimeStamp time{};
    time.mFlags = kAudioTimeStampSampleTimeValid;
    (void)renderBlock(unit, time);
    if (preset >= 0)
    {
        selectPreset(unit, preset);
        if (blockAfter)
        {
            (void)renderBlock(unit, time);
        }
    }
    AudioUnitUninitialize(unit);
    return sent;
}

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

void printClassInfo(Checks& check)
{
    std::printf("### Table 1: what ClassInfo holds\n\n| what | value |\n|---|---|\n");
    auto* unit = create();
    const auto* state = saveOf(unit);
    AudioComponentInstanceDispose(unit);
    const auto* dict = static_cast<CFDictionaryRef>(state);
    const auto count = CFDictionaryGetCount(dict);
    std::vector<const void*> keys(static_cast<std::size_t>(count));
    CFDictionaryGetKeysAndValues(dict, keys.data(), nullptr);
    std::vector<std::string> names;
    names.reserve(keys.size());
    for (const auto* k : keys)
    {
        names.push_back(text(static_cast<CFStringRef>(k)));
    }
    std::ranges::sort(names);
    std::string joined;
    for (const auto& n : names)
    {
        joined += (joined.empty() ? "`" : ", `") + n + "`";
    }
    const auto bytes = bytesOf(state);
    std::printf("| keys | %s |\n", joined.c_str());
    std::printf("| `name` | %s |\n", text(static_cast<CFStringRef>(CFDictionaryGetValue(dict, CFSTR("name")))).c_str());
    std::printf("| the session (`jucePluginState`) | %zu bytes, starts `%.4s` |\n", bytes.size(), bytes.data());
    auto* again = create();
    const auto status = restoreInto(again, state);
    const auto* resaved = saveOf(again);
    AudioComponentInstanceDispose(again);
    std::printf("| restored into a new instance (status %d) and saved again | %s |\n", static_cast<int>(status),
                bytesOf(resaved) == bytes ? "the same session bytes" : "different");
    check(joined.contains("`jucePluginState`") && bytes.size() > 4 && std::string(bytes.data(), 4) == "VC2!",
          "ClassInfo holds the session under jucePluginState");
    check(status == noErr && bytesOf(resaved) == bytes,
          "a new instance's ClassInfo, restored into another and saved again: the same session bytes");
    CFRelease(resaved);

    // A ClassInfo from another component: its subtype changed.
    auto* other = CFDictionaryCreateMutableCopy(nullptr, 0, dict);
    const SInt32 otherSubtype = 'Toth';
    const auto* number = CFNumberCreate(nullptr, kCFNumberSInt32Type, &otherSubtype);
    CFDictionarySetValue(other, CFSTR("subtype"), number);
    CFRelease(number);
    auto* target = create();
    const auto refused = restoreInto(target, other);
    std::printf("| a ClassInfo whose subtype is another component's | status %d |\n\n", static_cast<int>(refused));
    check(refused != noErr, "a ClassInfo whose subtype is another component's: refused");
    AudioComponentInstanceDispose(target);
    CFRelease(other);
    CFRelease(state);
}

void printPresets(Checks& check)
{
    std::printf("### Table 2: the factory presets\n\n| what | value |\n|---|---|\n");
    auto* unit = create();
    CFArrayRef presets = nullptr;
    UInt32 size = sizeof(CFArrayRef);
    AudioUnitGetProperty(unit, kAudioUnitProperty_FactoryPresets, kAudioUnitScope_Global, 0,
                         static_cast<void*>(&presets), &size);
    const auto n = presets == nullptr ? 0 : CFArrayGetCount(presets);
    std::string first;
    for (CFIndex i = 0; i < std::min<CFIndex>(n, 6); ++i)
    {
        const auto* p = static_cast<const AUPreset*>(CFArrayGetValueAtIndex(presets, i));
        first += (i == 0 ? "" : ", ") + text(p->presetName);
    }
    std::printf("| factory presets | %ld: %s, … |\n", static_cast<long>(n), first.c_str());
    check(n == 512, "512 factory presets, the four sub-banks'");
    if (presets != nullptr)
    {
        CFRelease(presets);
    }
    selectPreset(unit, 3);
    AUPreset present{};
    size = sizeof(present);
    AudioUnitGetProperty(unit, kAudioUnitProperty_PresentPreset, kAudioUnitScope_Global, 0, &present, &size);
    std::printf("| preset 3 selected: the present preset | %d, %s |\n", static_cast<int>(present.presetNumber),
                text(present.presetName).c_str());
    const auto presetName = text(present.presetName);
    check(present.presetNumber == 3 && !presetName.empty(), "preset 3 selected: the present preset");
    if (present.presetName != nullptr)
    {
        CFRelease(present.presetName);
    }
    const auto* state = saveOf(unit);
    const auto savedName =
        text(static_cast<CFStringRef>(CFDictionaryGetValue(static_cast<CFDictionaryRef>(state), CFSTR("name"))));
    std::printf("| ClassInfo's `name` then | %s |\n", savedName.c_str());
    check(savedName == presetName, "ClassInfo's name: the present preset's");
    AudioComponentInstanceDispose(unit);
    auto* b = create();
    restoreInto(b, state);
    present = AUPreset{};
    size = sizeof(present);
    AudioUnitGetProperty(b, kAudioUnitProperty_PresentPreset, kAudioUnitScope_Global, 0, &present, &size);
    std::printf("| restored into a new instance: the present preset | %d, %s |\n\n",
                static_cast<int>(present.presetNumber), text(present.presetName).c_str());
    check(text(present.presetName) == presetName, "restored into a new instance: the present preset's name");
    if (present.presetName != nullptr)
    {
        CFRelease(present.presetName);
    }
    AudioComponentInstanceDispose(b);
    CFRelease(state);
}

/// A new instance with factory preset `preset` selected and a block
/// rendered: the preset's patch as a session holds it.
std::vector<char> presetReference(int preset)
{
    auto* unit = create();
    prepare(unit);
    selectPreset(unit, preset);
    AudioTimeStamp time{};
    time.mFlags = kAudioTimeStampSampleTimeValid;
    (void)renderBlock(unit, time);
    AudioUnitUninitialize(unit);
    const auto* state = saveOf(unit);
    AudioComponentInstanceDispose(unit);
    auto bytes = bytesOf(state);
    CFRelease(state);
    return bytes;
}

void printEdited(Checks& check)
{
    std::printf("### Table 3: an edited state, restored\n\n"
                "Every parameter at a random value by AudioUnitSetParameter (seed 0x5eed), a block rendered, then "
                "(b, c) factory preset 3 selected, (c) a block rendered; saved, the instance closed, a new one "
                "restored through ClassInfo and saved again.\n\n"
                "| | a. edits | b. edits, preset 3, no block | c. edits, preset 3, a block |\n|---|---|---|---|\n");
    struct Result
    {
        std::size_t params = 0;
        std::size_t exact = 0;
        std::string firstWrong;
        std::string program;
        std::size_t bytes = 0;
        OSStatus status = 0;
        bool resavedSame = false;
        bool patchSame = false;
        bool bankSame = false;
        bool patchIsPreset3 = false;
        std::string duplicate;
        bool duplicateSame = false;
        bool duplicateOwnSeed = false;
    };
    const auto reference = partOf(presetReference(3), "<brutalis_preset", "<interface");
    std::array<Result, 3> results{};
    for (int c = 0; c < 3; ++c)
    {
        auto& r = results[static_cast<std::size_t>(c)];
        auto* a = create();
        const auto sent = edit(a, 0x5eedU, c == 0 ? -1 : 3, c == 2);
        const auto* state = saveOf(a);
        AudioComponentInstanceDispose(a);
        const auto saved = bytesOf(state);
        r.params = sent.size();
        r.program = attributeOf(saved, "program", "number");
        r.bytes = saved.size();
        auto* b = create();
        r.status = restoreInto(b, state);
        for (const auto& [id, v] : sent)
        {
            if (same(valueOf(b, id), v))
            {
                ++r.exact;
            }
            else if (r.firstWrong.empty())
            {
                std::ostringstream w;
                w << nameOf(b, id) << ": " << v << " set, " << valueOf(b, id) << " restored";
                r.firstWrong = w.str();
            }
        }
        const auto* resavedState = saveOf(b);
        const auto resaved = bytesOf(resavedState);
        r.resavedSame = resaved == saved;
        r.patchSame =
            partOf(saved, "<brutalis_preset", "<interface") == partOf(resaved, "<brutalis_preset", "<interface");
        r.bankSame = partOf(saved, "<brutalis_bank", "") == partOf(resaved, "<brutalis_bank", "");
        r.patchIsPreset3 = partOf(saved, "<brutalis_preset", "<interface") == reference;
        auto* dup = create();
        restoreInto(dup, resavedState);
        const auto* dupState = saveOf(dup);
        const auto copy = bytesOf(dupState);
        r.duplicate = std::string{copy == resaved ? "the same bytes" : "differs"} + "; but for the seed (" +
                      attributeOf(copy, "engine", "seed") + " for " + attributeOf(resaved, "engine", "seed") + ") " +
                      (withoutSeed(copy) == withoutSeed(resaved) ? "the same" : "different");
        r.duplicateSame = withoutSeed(copy) == withoutSeed(resaved);
        r.duplicateOwnSeed = attributeOf(copy, "engine", "seed") != attributeOf(resaved, "engine", "seed");
        CFRelease(dupState);
        AudioComponentInstanceDispose(dup);
        CFRelease(resavedState);
        AudioComponentInstanceDispose(b);
        CFRelease(state);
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
    row("parameters", [](const Result& r) { return std::to_string(r.params); });
    row("the program the session holds (1-based)", [](const Result& r) { return r.program; });
    row("the session's patch is",
        [](const Result& r) { return std::string{r.patchIsPreset3 ? "preset 3's" : "the edits'"}; });
    row("bytes", [](const Result& r) { return std::to_string(r.bytes); });
    row("restore status", [](const Result& r) { return std::to_string(r.status); });
    row("restored values equal to those set, to the bit",
        [](const Result& r) { return std::to_string(r.exact) + " of " + std::to_string(r.params); });
    row("the first that isn't", [](const Result& r) { return r.firstWrong; });
    row("saved again: the same bytes", [](const Result& r) { return std::string{r.resavedSame ? "yes" : "no"}; });
    row("the patch / the bank's slots the same",
        [](const Result& r) { return std::string{r.patchSame ? "yes" : "no"} + " / " + (r.bankSame ? "yes" : "no"); });
    row("restored while the saving instance is open (a duplicate)", [](const Result& r) { return r.duplicate; });
    std::printf("\n");

    const auto& [edits, pending, loaded] = results;
    check(edits.status == noErr && pending.status == noErr && loaded.status == noErr,
          "every edited state: ClassInfo takes it");
    check(edits.exact == edits.params && edits.params > 200, "a. every value set restored to the bit (" +
                                                                 std::to_string(edits.exact) + " of " +
                                                                 std::to_string(edits.params) + ")");
    check(edits.program == "1.0" && !edits.patchIsPreset3, "a. the session holds program 1 and the edits");
    check(edits.resavedSame, "a. restored and saved again: the same bytes");
    check(pending.program == "4.0" && loaded.program == "4.0", "b, c. the session holds program 4 (1-based)");
    check(pending.patchIsPreset3, "b. saved before the preset's block: the patch is preset 3's");
    check(loaded.patchIsPreset3, "c. saved after it: the patch is preset 3's");
    for (std::size_t c = 0; c < results.size(); ++c)
    {
        const auto name = std::string(1, static_cast<char>('a' + c));
        check(results[c].patchSame, name + ". restored and saved again: the patch the same");
        check(results[c].duplicateSame && results[c].duplicateOwnSeed,
              name + ". a duplicate: the same session but for its seed, which is its own");
    }
}

std::vector<char> readFile(const fs::path& path)
{
    std::ifstream in{path, std::ios::binary};
    return {std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{}};
}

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

void printCorpus(const fs::path& corpus, Checks& check)
{
    std::printf(
        "### Table 4: the session corpus through ClassInfo\n\n"
        "A new instance's ClassInfo with each session's bytes in place of its own, restored; every row "
        "read by AudioUnitGetParameter against its .expected (JUCE's AU gives the host value times the parameter's "
        "maximum).\n\n"
        "| session | restore status | rows to the bit | saved, restored and saved again |\n|---|---|---|---|\n");
    auto* unit = create();
    const auto* blank = saveOf(unit);
    AudioComponentInstanceDispose(unit);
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
        const auto* state = withBytes(blank, readFile(path));
        const auto rows = expectedRows(fs::path{path}.replace_extension(".expected"));
        auto* a = create();
        const auto status = restoreInto(a, state);
        std::size_t exact = 0;
        for (const auto& [id, bits] : rows)
        {
            // JUCE's AU gives a parameter as its host value times its maximum
            // (a stepped row's step count), in float, as here.
            const auto pid = juceId(id.c_str());
            AudioUnitParameterInfo info{};
            UInt32 size = sizeof(info);
            AudioUnitGetProperty(a, kAudioUnitProperty_ParameterInfo, kAudioUnitScope_Global, pid, &info, &size);
            if ((info.flags & kAudioUnitParameterFlag_CFNameRelease) != 0 && info.cfNameString != nullptr)
            {
                CFRelease(info.cfNameString);
            }
            exact += same(valueOf(a, pid), std::bit_cast<float>(bits) * info.maxValue) ? 1 : 0;
        }
        const auto* first = saveOf(a);
        AudioComponentInstanceDispose(a);
        auto* b = create();
        restoreInto(b, first);
        const auto* second = saveOf(b);
        AudioComponentInstanceDispose(b);
        const auto name = path.parent_path().filename().string() + "/" + path.stem().string();
        const bool again = bytesOf(first) == bytesOf(second);
        std::printf("| %s | %d | %zu of %zu | %s |\n", name.c_str(), static_cast<int>(status), exact, rows.size(),
                    again ? "the same bytes" : "different");
        check(status == noErr && !rows.empty() && exact == rows.size(),
              name + ": ClassInfo takes it, every row to the bit");
        check(again, name + ": saved, restored and saved again, the same bytes");
        CFRelease(first);
        CFRelease(second);
        CFRelease(state);
    }
    CFRelease(blank);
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
    std::vector<double> blocks;
    std::vector<double> restores;
    int silentBlocks = 0;
    int notFinite = 0;
};

Timing restoresWhileRendering(CFPropertyListRef state, int count, bool onRenderThread)
{
    auto* unit = create();
    restoreInto(unit, state);
    prepare(unit);
    Timing t;
    AudioTimeStamp time{};
    time.mFlags = kAudioTimeStampSampleTimeValid;
    std::atomic<bool> running{true};
    const auto blockAt = [&](int i)
    {
        if (i % 8 == 0)
        {
            for (const UInt32 key : {48U, 55U, 60U, 64U})
            {
                MusicDeviceMIDIEvent(unit, 0x90, key, 100, 0);
            }
        }
        const auto start = std::chrono::steady_clock::now();
        const auto left = renderBlock(unit, time);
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
        restoreInto(unit, state);
        t.restores.push_back(
            std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count());
    };
    if (onRenderThread)
    {
        int restored = 0;
        for (int i = 0; i < 40 + (count * 8); ++i)
        {
            blockAt(i);
            if (i >= 20 && i % 8 == 4 && restored < count)
            {
                restoreOnce();
                ++restored;
            }
        }
    }
    else
    {
        std::thread render{[&]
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
        render.join();
    }
    AudioUnitUninitialize(unit);
    AudioComponentInstanceDispose(unit);
    return t;
}

void printWhileRendering(Checks& check)
{
    auto* unit = create();
    const auto* state = saveOf(unit);
    AudioComponentInstanceDispose(unit);
    std::printf("### Table 5: restores while rendering (blocks of 512 at 48 kHz)\n\n"
                "A new instance's ClassInfo restored again and again while a chord is struck every 8 blocks and "
                "held. A block of exact zeros is silent.\n\n"
                "| how | restores | a restore, median / max (µs) | a block, median / max (µs) | silent blocks | "
                "samples not finite |\n|---|---|---|---|---|---|\n");
    struct Case
    {
        const char* name;
        int count;
        bool onRender;
    };
    const Case alone{
        .name = "none (the render thread alone)",
        .count = 0,
        .onRender = true,
    };
    const Case mainThread{
        .name = "ClassInfo set on the main thread, the render thread running",
        .count = 20,
        .onRender = false,
    };
    const Case renderThread{
        .name = "ClassInfo set on the render thread, between blocks, mid-chord",
        .count = 20,
        .onRender = true,
    };
    struct Result
    {
        const char* what;
        bool ok;
    };
    std::vector<Result> checks;
    for (const Case& c : {alone, mainThread, renderThread})
    {
        const auto t = restoresWhileRendering(state, c.count, c.onRender);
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
    CFRelease(state);
    // The times are reported, not checked: in a parallel test run they are
    // the machine's load as much as the plugin's.
    for (const auto& r : checks)
    {
        check(r.ok, std::string{r.what} + ": every restore made, every sample finite");
    }
}

int run(int argc, const char* const* argv)
{
    if (argc != 4)
    {
        std::fprintf(stderr, "usage: au_state <bundle.component> <factory function> <tests/golden/sessions>\n");
        return 2;
    }
    if (!registerComponent(argv[1], argv[2], CFSTR("Test: state")))
    {
        return 1;
    }
    Checks check;
    std::printf("## AU\n\n");
    printClassInfo(check);
    printPresets(check);
    printEdited(check);
    printCorpus(fs::path{argv[3]}, check);
    printWhileRendering(check);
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
        std::fprintf(stderr, "au_state: an exception\n");
        return 1;
    }
}
