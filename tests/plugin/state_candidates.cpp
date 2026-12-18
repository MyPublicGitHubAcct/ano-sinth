// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "state_candidates.hpp"

#include "engine_midi.hpp"
#include "menu_keys.hpp"
#include "plugin_processor.hpp"

#include <anoesis/dsp/modulation/routing.hpp>
#include <anoesis/test/uniform.hpp>

#include <algorithm>
#include <bit>
#include <charconv>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <limits>
#include <locale>
#include <map>
#include <mutex>
#include <random>
#include <set>
#include <sstream>
#include <string_view>
#include <system_error>

namespace anoesis::test::state
{

namespace
{

namespace mod = anoesis::dsp::modulation;
namespace menus = brutalis::menus;
using lib::Param;

using Clock = std::chrono::steady_clock;

double microsecondsSince(Clock::time_point t)
{
    return std::chrono::duration<double, std::micro>(Clock::now() - t).count();
}

std::uint64_t drawSeed()
{
    std::random_device device;
    return (std::uint64_t{device()} << 32U) ^ std::uint64_t{device()};
}

bool sameFloat(float a, float b) noexcept
{
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

/// The seeds of the live instances in this process (the message thread's;
/// locked because tests may construct instances on other threads).
struct SeedRegistry
{
    std::mutex lock;
    std::multiset<std::uint64_t> seeds;
};

SeedRegistry& seedRegistry()
{
    static SeedRegistry registry;
    return registry;
}

void holdSeed(std::uint64_t seed)
{
    auto& r = seedRegistry();
    const std::scoped_lock hold(r.lock);
    r.seeds.insert(seed);
}

void releaseSeed(std::uint64_t seed)
{
    auto& r = seedRegistry();
    const std::scoped_lock hold(r.lock);
    if (const auto it = r.seeds.find(seed); it != r.seeds.end())
    {
        r.seeds.erase(it);
    }
}

bool seedTaken(std::uint64_t seed)
{
    auto& r = seedRegistry();
    const std::scoped_lock hold(r.lock);
    return r.seeds.contains(seed);
}

std::vector<float> defaultCells(const SettingsStore* store)
{
    const Globals g = (store != nullptr) ? store->values() : Globals{};
    std::vector<float> v(cellCount, 0.0f);
    v[cellIndex(Cell::masterTune)] = g.masterTuneHz;
    v[cellIndex(Cell::drift)] = g.driftCents;
    v[cellIndex(Cell::realtime)] = static_cast<float>(g.realtime);
    v[cellIndex(Cell::render)] = static_cast<float>(g.render);
    for (std::size_t s = 0; s < destinationMenus; ++s)
    {
        v[cellIndex(Cell::destination, s)] = static_cast<float>(mod::Destination::none);
    }
    for (std::size_t m = 0; m < miscMenus; ++m)
    {
        v[cellIndex(Cell::miscSource, m)] = static_cast<float>(mod::Source::none);
    }
    return v;
}

lib::EngineEvent parameterEvent(Param p, float value, std::uint8_t index) noexcept
{
    lib::EngineEvent e;
    e.kind = lib::EventKind::parameter;
    e.param = p;
    e.value = value;
    e.index = index;
    return e;
}

lib::EngineEvent midiEvent(const lib::MidiMessage& m) noexcept
{
    lib::EngineEvent e;
    e.kind = lib::EventKind::midi;
    e.midi = m;
    return e;
}

std::uint8_t partOf(float v) noexcept
{
    return (v >= 0.5f) ? std::uint8_t{1} : std::uint8_t{0};
}

/// The table's rows by ID.
const std::map<std::string_view, std::size_t, std::less<>>& rowIndex()
{
    static const auto index = []
    {
        std::map<std::string_view, std::size_t, std::less<>> m;
        const auto& rows = brutalis::parameterTable().rows;
        for (std::size_t i = 0; i < rows.size(); ++i)
        {
            m.emplace(rows[i].id, i);
        }
        return m;
    }();
    return index;
}

// The persisted names of what isn't a row.
constexpr std::string_view soloName = "ui.solo";
constexpr std::string_view partName = "ui.part";
constexpr std::string_view pageName = "ui.step_page";
constexpr std::string_view tuneName = "settings.master_tune";
constexpr std::string_view driftName = "settings.drift";
constexpr std::string_view realtimeName = "settings.oversampling.realtime";
constexpr std::string_view renderName = "settings.oversampling.render";

// ---------------------------------------------------------------------------
// Numbers as text.

/// A float as text that reads back to the same float: max_digits10 (9)
/// significant digits, in the classic locale whatever the host's. (Float
/// std::to_chars needs macOS 13.3 and float std::from_chars macOS 26 in
/// libc++, past the plugin's deployment target.)
std::string exactText(float v)
{
    std::ostringstream s;
    s.imbue(std::locale::classic());
    s << std::setprecision(std::numeric_limits<float>::max_digits10) << v;
    return s.str();
}

std::optional<float> exactValue(const juce::String& text)
{
    std::istringstream s(text.toStdString());
    s.imbue(std::locale::classic());
    float v = 0.0f;
    s >> v;
    if (s.fail() || !s.eof())
    {
        return std::nullopt;
    }
    return v;
}

std::string seedText(std::uint64_t seed)
{
    std::array<char, 24> buffer{};
    const auto r = std::to_chars(buffer.data(), buffer.data() + buffer.size(), seed, 16);
    return {buffer.data(), r.ptr};
}

std::optional<std::uint64_t> seedValue(const juce::String& text)
{
    const auto s = text.toStdString();
    std::uint64_t v = 0;
    const auto r = std::from_chars(s.data(), s.data() + s.size(), v, 16);
    if (r.ec != std::errc{} || r.ptr != s.data() + s.size() || s.empty())
    {
        return std::nullopt;
    }
    return v;
}

// ---------------------------------------------------------------------------
// XML.

constexpr const char* rootTag = "brutalis_session";

void addNumbers(juce::XmlElement& parent, const char* tag, const std::vector<std::pair<std::string, float>>& values,
                bool exact)
{
    auto* e = parent.createNewChildElement(tag);
    for (const auto& [name, v] : values)
    {
        if (exact)
        {
            e->setAttribute(juce::Identifier{name}, juce::String{exactText(v)});
        }
        else
        {
            e->setAttribute(juce::Identifier{name}, static_cast<double>(v));
        }
    }
}

bool readNumbers(const juce::XmlElement& root, const char* tag, std::vector<std::pair<std::string, float>>& out,
                 bool exact)
{
    const auto* e = root.getChildByName(tag);
    if (e == nullptr)
    {
        return true;
    }
    for (int i = 0; i < e->getNumAttributes(); ++i)
    {
        const auto text = e->getAttributeValue(i);
        float v = 0.0f;
        if (exact)
        {
            const auto parsed = exactValue(text);
            if (!parsed.has_value())
            {
                return false;
            }
            v = parsed.value_or(0.0f);
        }
        else
        {
            v = static_cast<float>(text.getDoubleValue());
        }
        out.emplace_back(e->getAttributeName(i).toStdString(), v);
    }
    return true;
}

juce::MemoryBlock encodeXml(const Snapshot& s, bool exact)
{
    juce::XmlElement root(rootTag);
    root.setAttribute("version", s.version);
    root.setAttribute("seed", juce::String{seedText(s.seed)});
    addNumbers(root, "rows", s.rows, exact);
    auto* m = root.createNewChildElement("menus");
    for (const auto& [name, key] : s.menus)
    {
        m->setAttribute(juce::Identifier{name}, juce::String{key});
    }
    addNumbers(root, "interface", s.interface, exact);
    if (!s.settings.empty())
    {
        addNumbers(root, "settings", s.settings, exact);
    }
    juce::MemoryBlock block;
    juce::AudioProcessor::copyXmlToBinary(root, block);
    return block;
}

std::optional<Snapshot> decodeXml(const void* data, std::size_t size, bool exact)
{
    const auto xml = juce::AudioProcessor::getXmlFromBinary(data, static_cast<int>(size));
    if (xml == nullptr || !xml->hasTagName(rootTag))
    {
        return std::nullopt;
    }
    Snapshot s;
    s.version = xml->getIntAttribute("version", 0);
    const auto seed = seedValue(xml->getStringAttribute("seed"));
    if (!seed.has_value())
    {
        return std::nullopt;
    }
    s.seed = seed.value_or(0);
    const bool numbersRead = readNumbers(*xml, "rows", s.rows, exact) &&
                             readNumbers(*xml, "interface", s.interface, exact) &&
                             readNumbers(*xml, "settings", s.settings, exact);
    if (!numbersRead)
    {
        return std::nullopt;
    }
    if (const auto* m = xml->getChildByName("menus"))
    {
        for (int i = 0; i < m->getNumAttributes(); ++i)
        {
            s.menus.emplace_back(m->getAttributeName(i).toStdString(), m->getAttributeValue(i).toStdString());
        }
    }
    return s;
}

// ---------------------------------------------------------------------------
// ValueTree. JUCE's Identifier is documented for a-zA-Z0-9_-:#@$%, without
// '.': a name's '.' is stored as ':', which no ID uses.

juce::Identifier treeName(const std::string& name)
{
    return juce::String{name}.replaceCharacter('.', ':');
}

std::string fromTreeName(const juce::Identifier& id)
{
    return id.toString().replaceCharacter(':', '.').toStdString();
}

juce::ValueTree numberTree(const char* type, const std::vector<std::pair<std::string, float>>& values)
{
    juce::ValueTree t{type};
    for (const auto& [name, v] : values)
    {
        t.setProperty(treeName(name), static_cast<double>(v), nullptr);
    }
    return t;
}

void readTree(const juce::ValueTree& t, std::vector<std::pair<std::string, float>>& out)
{
    for (int i = 0; i < t.getNumProperties(); ++i)
    {
        const auto id = t.getPropertyName(i);
        out.emplace_back(fromTreeName(id), static_cast<float>(static_cast<double>(t.getProperty(id))));
    }
}

juce::MemoryBlock encodeTree(const Snapshot& s)
{
    juce::ValueTree root{rootTag};
    root.setProperty("version", s.version, nullptr);
    root.setProperty("seed", juce::String{seedText(s.seed)}, nullptr);
    root.appendChild(numberTree("rows", s.rows), nullptr);
    juce::ValueTree m{"menus"};
    for (const auto& [name, key] : s.menus)
    {
        m.setProperty(treeName(name), juce::String{key}, nullptr);
    }
    root.appendChild(m, nullptr);
    root.appendChild(numberTree("interface", s.interface), nullptr);
    if (!s.settings.empty())
    {
        root.appendChild(numberTree("settings", s.settings), nullptr);
    }
    juce::MemoryOutputStream out;
    root.writeToStream(out);
    return out.getMemoryBlock();
}

std::optional<Snapshot> decodeTree(const void* data, std::size_t size)
{
    const auto root = juce::ValueTree::readFromData(data, size);
    if (!root.isValid() || !root.hasType(rootTag))
    {
        return std::nullopt;
    }
    Snapshot s;
    s.version = static_cast<int>(root.getProperty("version", 0));
    const auto seed = seedValue(root.getProperty("seed").toString());
    if (!seed.has_value())
    {
        return std::nullopt;
    }
    s.seed = seed.value_or(0);
    readTree(root.getChildWithName("rows"), s.rows);
    readTree(root.getChildWithName("interface"), s.interface);
    readTree(root.getChildWithName("settings"), s.settings);
    const auto m = root.getChildWithName("menus");
    for (int i = 0; i < m.getNumProperties(); ++i)
    {
        const auto id = m.getPropertyName(i);
        s.menus.emplace_back(fromTreeName(id), m.getProperty(id).toString().toStdString());
    }
    return s;
}

// ---------------------------------------------------------------------------
// JSON.

juce::var numberObject(const std::vector<std::pair<std::string, float>>& values)
{
    const auto o = juce::DynamicObject::Ptr{new juce::DynamicObject};
    for (const auto& [name, v] : values)
    {
        o->setProperty(juce::Identifier{name}, static_cast<double>(v));
    }
    return {o.get()};
}

void readObject(const juce::var& v, std::vector<std::pair<std::string, float>>& out)
{
    if (const auto* o = v.getDynamicObject())
    {
        for (const auto& p : o->getProperties())
        {
            out.emplace_back(p.name.toString().toStdString(), static_cast<float>(static_cast<double>(p.value)));
        }
    }
}

juce::MemoryBlock encodeJson(const Snapshot& s)
{
    const auto root = juce::DynamicObject::Ptr{new juce::DynamicObject};
    root->setProperty("format", rootTag);
    root->setProperty("version", s.version);
    root->setProperty("seed", juce::String{seedText(s.seed)});
    root->setProperty("rows", numberObject(s.rows));
    const auto m = juce::DynamicObject::Ptr{new juce::DynamicObject};
    for (const auto& [name, key] : s.menus)
    {
        m->setProperty(juce::Identifier{name}, juce::String{key});
    }
    root->setProperty("menus", m.get());
    root->setProperty("interface", numberObject(s.interface));
    if (!s.settings.empty())
    {
        root->setProperty("settings", numberObject(s.settings));
    }
    const auto text = juce::JSON::toString(juce::var{root.get()}, true);
    juce::MemoryBlock block;
    block.append(text.toRawUTF8(), text.getNumBytesAsUTF8());
    return block;
}

std::optional<Snapshot> decodeJson(const void* data, std::size_t size)
{
    juce::var root;
    const auto text = juce::String::fromUTF8(static_cast<const char*>(data), static_cast<int>(size));
    if (juce::JSON::parse(text, root).failed() || root.getProperty("format", {}).toString() != rootTag)
    {
        return std::nullopt;
    }
    Snapshot s;
    s.version = static_cast<int>(root.getProperty("version", 0));
    const auto seed = seedValue(root.getProperty("seed", {}).toString());
    if (!seed.has_value())
    {
        return std::nullopt;
    }
    s.seed = seed.value_or(0);
    readObject(root.getProperty("rows", {}), s.rows);
    readObject(root.getProperty("interface", {}), s.interface);
    readObject(root.getProperty("settings", {}), s.settings);
    if (const auto* m = root.getProperty("menus", {}).getDynamicObject())
    {
        for (const auto& p : m->getProperties())
        {
            s.menus.emplace_back(p.name.toString().toStdString(), p.value.toString().toStdString());
        }
    }
    return s;
}

} // namespace

bool sameGlobals(const Globals& a, const Globals& b) noexcept
{
    return sameFloat(a.masterTuneHz, b.masterTuneHz) && sameFloat(a.driftCents, b.driftCents) &&
           a.realtime == b.realtime && a.render == b.render;
}

// ---------------------------------------------------------------------------

StateCells::StateCells(std::span<const float> defaults) : values(defaults.size()), dirty(defaults.size())
{
    for (std::size_t i = 0; i < defaults.size(); ++i)
    {
        values[i].store(defaults[i], std::memory_order_relaxed);
    }
}

void StateCells::set(std::size_t cell, float value) noexcept
{
    // A value set again is no change: no mark, no event.
    if (sameFloat(values[cell].exchange(value, std::memory_order_relaxed), value))
    {
        return;
    }
    // The mark releases the value to the thread that collects it.
    dirty.mark(static_cast<std::uint32_t>(cell));
}

// ---------------------------------------------------------------------------

static_assert(std::atomic<float>::is_always_lock_free);
static_assert(std::atomic<bool>::is_always_lock_free);
static_assert(std::atomic<std::uint32_t>::is_always_lock_free);
static_assert(std::atomic<std::uint64_t>::is_always_lock_free);

void ReadoutPublisher::publish(const Readout& r) noexcept
{
    const bool locked = how == Publish::seqlock;
    const auto order = locked ? std::memory_order_relaxed : std::memory_order_release;
    std::uint32_t s = 0;
    if (locked)
    {
        s = sequence.load(std::memory_order_relaxed);
        sequence.store(s + 1, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_release);
    }
    left.store(r.left, order);
    right.store(r.right, order);
    overLeft.store(r.overLeft, order);
    overRight.store(r.overRight, order);
    activeVoices.store(r.activeVoices, order);
    maximumVoices.store(r.maximumVoices, order);
    activeNotes.store(r.activeNotes, order);
    block.store(r.block, order);
    if (locked)
    {
        sequence.store(s + 2, std::memory_order_release);
    }
}

Readout ReadoutPublisher::read() const noexcept
{
    const auto load = [this](std::memory_order order)
    {
        return Readout{
            .left = left.load(order),
            .right = right.load(order),
            .overLeft = overLeft.load(order),
            .overRight = overRight.load(order),
            .activeVoices = activeVoices.load(order),
            .maximumVoices = maximumVoices.load(order),
            .activeNotes = activeNotes.load(order),
            .block = block.load(order),
        };
    };
    if (how == Publish::atomics)
    {
        return load(std::memory_order_acquire);
    }
    for (;;)
    {
        const auto before = sequence.load(std::memory_order_acquire);
        if ((before & 1U) == 0)
        {
            const auto r = load(std::memory_order_relaxed);
            std::atomic_thread_fence(std::memory_order_acquire);
            if (sequence.load(std::memory_order_relaxed) == before)
            {
                return r;
            }
        }
        retryCount.fetch_add(1, std::memory_order_relaxed);
    }
}

// ---------------------------------------------------------------------------

namespace
{

/// The slots' owners as the table names them (mod.lfo_1.amount_1, ...).
constexpr std::array<std::string_view, 8> slotPairs{
    "mod_env_1", "mod_env_2", "lfo_1", "lfo_2", "misc_1a", "misc_1b", "misc_2a", "misc_2b",
};

} // namespace

std::string destinationName(std::size_t slot)
{
    return "mod." + std::string{slotPairs[slot / 2]} + ".destination_" + std::to_string((slot % 2) + 1);
}

std::string miscSourceName(std::size_t misc)
{
    return "mod." + std::string{slotPairs[(firstMiscSlot / 2) + misc]} + ".source";
}

juce::MemoryBlock encode(const Snapshot& s, Format f)
{
    switch (f)
    {
    case Format::xmlJuce:
        return encodeXml(s, false);
    case Format::xmlExact:
        return encodeXml(s, true);
    case Format::valueTree:
        return encodeTree(s);
    case Format::json:
        return encodeJson(s);
    }
    return {};
}

std::optional<Snapshot> decode(const void* data, std::size_t size, Format f)
{
    if (data == nullptr || size == 0)
    {
        return std::nullopt;
    }
    switch (f)
    {
    case Format::xmlJuce:
        return decodeXml(data, size, false);
    case Format::xmlExact:
        return decodeXml(data, size, true);
    case Format::valueTree:
        return decodeTree(data, size);
    case Format::json:
        return decodeJson(data, size);
    }
    return std::nullopt;
}

// ---------------------------------------------------------------------------

SettingsStore::SettingsStore(const juce::File& file) : path(file), lock("anoesis.brutalis.settings")
{
    juce::PropertiesFile::Options o;
    o.applicationName = "Brutalis";
    o.filenameSuffix = "settings";
    o.millisecondsBeforeSaving = -1; // written by set(), never by a timer
    o.storageFormat = juce::PropertiesFile::storeAsXML;
    o.processLock = &lock;
    properties = std::make_unique<juce::PropertiesFile>(file, o);
    read();
}

SettingsStore::~SettingsStore() = default;

void SettingsStore::read()
{
    const auto start = Clock::now();
    properties->reload();
    const Globals defaults;
    current.masterTuneHz = static_cast<float>(properties->getDoubleValue("master_tune", defaults.masterTuneHz));
    current.driftCents = static_cast<float>(properties->getDoubleValue("drift", defaults.driftCents));
    current.realtime = static_cast<std::uint32_t>(
        properties->getIntValue("oversampling_realtime", static_cast<int>(defaults.realtime)));
    current.render =
        static_cast<std::uint32_t>(properties->getIntValue("oversampling_render", static_cast<int>(defaults.render)));
    readTime = microsecondsSince(start);
    stamp = path.getLastModificationTime();
    bytes = path.getSize();
}

void SettingsStore::set(const Globals& g)
{
    current = g;
    const auto start = Clock::now();
    properties->setValue("version", 1);
    properties->setValue("master_tune", static_cast<double>(g.masterTuneHz));
    properties->setValue("drift", static_cast<double>(g.driftCents));
    properties->setValue("oversampling_realtime", static_cast<int>(g.realtime));
    properties->setValue("oversampling_render", static_cast<int>(g.render));
    properties->save();
    writeTime = microsecondsSince(start);
    stamp = path.getLastModificationTime();
    bytes = path.getSize();
    tellInstances();
}

bool SettingsStore::reloadIfChanged()
{
    if (path.getLastModificationTime() == stamp && path.getSize() == bytes)
    {
        return false;
    }
    read();
    tellInstances();
    return true;
}

void SettingsStore::attach(StateProcessor& p)
{
    instances.push_back(&p);
}

void SettingsStore::detach(const StateProcessor& p)
{
    std::erase(instances, &p);
}

void SettingsStore::tellInstances()
{
    for (auto* p : instances)
    {
        p->storeChanged(current);
    }
}

// ---------------------------------------------------------------------------

StateProcessor::StateProcessor(Settings settings, SettingsStore* settingsStore, std::optional<std::uint64_t> seed)
    : juce::AudioProcessor(BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      options(settings),
      store(settingsStore),
      engineSeed(seed.has_value() ? seed.value_or(0) : drawSeed()),
      synth(std::make_unique<lib::Synth>(brutalis::sharedMinBlepTable(), engineSeed.load())),
      binding(*this, brutalis::parameterSpecs()),
      outputs(brutalis::parameterTable()),
      feed(std::max<std::size_t>(1024, brutalis::parameterTable().outputs.size() + 1 + cellCount + miscMenus)),
      cells(defaultCells(settingsStore)),
      readouts(settings.publish)
{
    const auto& rows = brutalis::parameterTable().rows;
    defaultHost.reserve(rows.size());
    for (const auto& r : rows)
    {
        defaultHost.push_back(brutalis::normalisedOf(r, r.defaultValue));
    }
    outputs.applyDefaults(*synth);
    applyCells(*synth);
    synth->setOversampling(factor());
    if (store != nullptr)
    {
        store->attach(*this);
    }
    holdSeed(engineSeed.load());
}

StateProcessor::~StateProcessor()
{
    releaseSeed(seed());
    if (store != nullptr)
    {
        store->detach(*this);
    }
}

std::size_t StateProcessor::factor() const noexcept
{
    const auto c = isNonRealtime() ? Cell::render : Cell::realtime;
    return static_cast<std::size_t>(cells.get(cellIndex(c)));
}

void StateProcessor::prepareToPlay(double sampleRate, int maximumExpectedSamplesPerBlock)
{
    spec = anoesis::dsp::ProcessSpec{
        .sampleRate = static_cast<float>(sampleRate),
        .maxBlockSize = static_cast<std::size_t>(std::max(maximumExpectedSamplesPerBlock, 1)),
        .numChannels = 2,
    };
    synth->setOversampling(factor());
    synth->prepare(spec.value_or(anoesis::dsp::ProcessSpec{}));
}

float StateProcessor::engineValue(std::size_t r) const noexcept
{
    // A row at its default's host value is the init patch's default itself,
    // as a fresh engine has it: some defaults aren't on the host's grid (Mix
    // A's 10 / 1.5), and their host value comes back one rounding off.
    const auto& row = brutalis::parameterTable().rows[r];
    const auto& prm = binding.parameter(r);
    const bool atDefault = sameFloat(prm.getValue(), defaultHost[r]);
    return atDefault ? row.defaultValue : prm.value();
}

void StateProcessor::reset()
{
    resetPending.store(true, std::memory_order_release);
}

void StateProcessor::applyDrift(lib::Synth& s, float cents) const noexcept
{
    auto& voices = s.voices();
    for (std::size_t i = 0; i < lib::Synth::Allocator::maxVoices; ++i)
    {
        voices.voice(i).drift().setDepthCents(cents);
    }
}

void StateProcessor::applyCells(lib::Synth& s) const noexcept
{
    s.setImmediately(Param::solo, cells.get(cellIndex(Cell::solo)));
    s.setImmediately(Param::partSelect, 0.0f, partOf(cells.get(cellIndex(Cell::partSelect))));
    s.setImmediately(Param::masterTune, cells.get(cellIndex(Cell::masterTune)));
    applyDrift(s, cells.get(cellIndex(Cell::drift)));
    for (std::size_t slot = 0; slot < destinationMenus; ++slot)
    {
        s.setImmediately(Param::routeDestination, cells.get(cellIndex(Cell::destination, slot)),
                         static_cast<std::uint8_t>(slot));
    }
    for (std::size_t m = 0; m < miscMenus; ++m)
    {
        const float v = cells.get(cellIndex(Cell::miscSource, m));
        const auto slot = firstMiscSlot + (2 * m);
        s.setImmediately(Param::routeSource, v, static_cast<std::uint8_t>(slot));
        s.setImmediately(Param::routeSource, v, static_cast<std::uint8_t>(slot + 1));
    }
}

void StateProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    const juce::ScopedNoDenormals noDenormals;
    const auto n = static_cast<std::size_t>(buffer.getNumSamples());
    if (buffer.getNumChannels() < 2)
    {
        buffer.clear();
        return;
    }
    if (resetPending.exchange(false, std::memory_order_acquire))
    {
        (*synth).reset();
    }
    const std::array<float*, 2> channels{buffer.getWritePointer(0), buffer.getWritePointer(1)};
    feed.begin(*synth, anoesis::dsp::AudioBlock{channels.data(), channels.size(), n});

    // The cells set since the last block, at its first sample. Drift has no
    // Param: the voices take it here, before the block renders.
    cellEventCount = 0;
    const auto add = [&](Param p, float v, std::size_t index)
    {
        feed.add(0, parameterEvent(p, v, static_cast<std::uint8_t>(index)));
        ++cellEventCount;
    };
    cells.drain(
        [&](std::size_t c, float v)
        {
            const auto firstDestination = cellIndex(Cell::destination);
            const auto firstMisc = cellIndex(Cell::miscSource);
            if (c == cellIndex(Cell::solo))
            {
                add(Param::solo, v, 0);
            }
            else if (c == cellIndex(Cell::partSelect))
            {
                add(Param::partSelect, 0.0f, partOf(v));
            }
            else if (c == cellIndex(Cell::masterTune))
            {
                add(Param::masterTune, v, 0);
            }
            else if (c == cellIndex(Cell::drift))
            {
                applyDrift(*synth, v);
            }
            else if (c >= firstDestination && c < firstDestination + destinationMenus)
            {
                add(Param::routeDestination, v, c - firstDestination);
            }
            else if (c >= firstMisc && c < firstMisc + miscMenus)
            {
                const auto slot = firstMiscSlot + (2 * (c - firstMisc));
                add(Param::routeSource, v, slot);
                add(Param::routeSource, v, slot + 1);
            }
            // The step page and the oversampling factors reach no event.
        });

    binding.drain([&](anoesis::interop::ParameterChange c) { outputs.receive(c.row, engineValue(c.row)); });
    rowEventCount = outputs.send([&](const lib::EngineEvent& e) { feed.add(0, e); });

    for (const auto meta : midi)
    {
        if (const auto e = brutalis::toEngineMidi(meta.getMessage()))
        {
            feed.add(static_cast<std::size_t>(std::max(meta.samplePosition, 0)), midiEvent(*e));
        }
    }
    feed.finish();

    const auto& meter = synth->meter();
    const auto& voices = synth->voices();
    readouts.publish(Readout{
        .left = meter.channel(0).reading(),
        .right = meter.channel(1).reading(),
        .overLeft = meter.channel(0).over(),
        .overRight = meter.channel(1).over(),
        .activeVoices = static_cast<std::uint32_t>(voices.activeVoices()),
        .maximumVoices = static_cast<std::uint32_t>(voices.maximumVoices()),
        .activeNotes = static_cast<std::uint32_t>(voices.activeNotes()),
        .block = ++blockCount,
    });

    for (int ch = 2; ch < buffer.getNumChannels(); ++ch)
    {
        buffer.clear(ch, 0, buffer.getNumSamples());
    }
}

void StateProcessor::setSolo(bool on) noexcept
{
    cells.set(cellIndex(Cell::solo), on ? 1.0f : 0.0f);
}

void StateProcessor::selectPart(std::size_t part) noexcept
{
    cells.set(cellIndex(Cell::partSelect), static_cast<float>(std::min<std::size_t>(part, 1)));
}

void StateProcessor::showStepPage(std::size_t page) noexcept
{
    cells.set(cellIndex(Cell::stepPage), static_cast<float>(std::min<std::size_t>(page, 1)));
}

void StateProcessor::setDestination(std::size_t slot, mod::Destination d) noexcept
{
    cells.set(cellIndex(Cell::destination, slot), static_cast<float>(d));
}

void StateProcessor::setMiscSource(std::size_t misc, mod::Source s) noexcept
{
    cells.set(cellIndex(Cell::miscSource, misc), static_cast<float>(s));
}

Globals StateProcessor::globals() const noexcept
{
    return Globals{
        .masterTuneHz = cells.get(cellIndex(Cell::masterTune)),
        .driftCents = cells.get(cellIndex(Cell::drift)),
        .realtime = static_cast<std::uint32_t>(cells.get(cellIndex(Cell::realtime))),
        .render = static_cast<std::uint32_t>(cells.get(cellIndex(Cell::render))),
    };
}

void StateProcessor::applyGlobals(const Globals& g)
{
    const auto before = factor();
    const auto set = [&](Cell c, float v)
    {
        if (!sameFloat(cells.get(cellIndex(c)), v))
        {
            cells.set(cellIndex(c), v);
        }
    };
    set(Cell::masterTune, g.masterTuneHz);
    set(Cell::drift, g.driftCents);
    set(Cell::realtime, static_cast<float>(g.realtime));
    set(Cell::render, static_cast<float>(g.render));
    if (factor() != before && spec.has_value() && options.rebuild == Rebuild::suspend)
    {
        rebuildEngine(seed());
    }
}

void StateProcessor::setGlobals(const Globals& g)
{
    applyGlobals(g);
}

void StateProcessor::storeChanged(const Globals& g)
{
    if (options.scope == Scope::global)
    {
        applyGlobals(g);
    }
}

void StateProcessor::rebuildEngine(std::uint64_t newSeed)
{
    const auto start = Clock::now();
    // No block runs from here until the resume: JUCE's wrappers render
    // under the callback lock and output silence while suspended.
    suspendProcessing(true);
    const auto built = Clock::now();
    auto fresh = std::make_unique<lib::Synth>(brutalis::sharedMinBlepTable(), newSeed);
    outputs.applyDefaults(*fresh);
    applyCells(*fresh);
    fresh->setOversampling(factor());
    constructTime = microsecondsSince(built);
    const auto preparing = Clock::now();
    if (spec.has_value())
    {
        fresh->prepare(spec.value_or(anoesis::dsp::ProcessSpec{}));
    }
    prepareTime = microsecondsSince(preparing);
    // Every row as the parameters hold it now, after prepare() as a running
    // engine takes them: the engine is at the session's values at once, and
    // the next block finds nothing changed.
    const auto& table = brutalis::parameterTable();
    for (std::size_t r = 0; r < table.rows.size(); ++r)
    {
        outputs.receive(r, engineValue(r));
    }
    outputs.send([](const lib::EngineEvent&) {});
    // Only the outputs away from the init patch, as a running engine has
    // received them: setting the others again moves the output by a rounding.
    const brutalis::EngineOutputs initPatch(table);
    for (std::size_t i = 0; i < table.outputs.size(); ++i)
    {
        if (!sameFloat(outputs.sentValue(i), initPatch.sentValue(i)))
        {
            fresh->setImmediately(table.outputs[i].param, outputs.sentValue(i), table.outputs[i].index);
        }
    }
    std::swap(synth, fresh);
    releaseSeed(seed());
    holdSeed(newSeed);
    engineSeed.store(newSeed, std::memory_order_relaxed);
    ++rebuildCount;
    suspendProcessing(false);
    suspendedTime = microsecondsSince(start);
    // The old engine is freed here, on this thread.
}

Snapshot StateProcessor::snapshot() const
{
    Snapshot s;
    s.seed = seed();
    const auto& rows = brutalis::parameterTable().rows;
    s.rows.reserve(rows.size());
    for (std::size_t r = 0; r < rows.size(); ++r)
    {
        const auto& prm = binding.parameter(r);
        s.rows.emplace_back(std::string{rows[r].id},
                            (options.values == Values::hostValue) ? prm.getValue() : prm.value());
    }
    s.menus.reserve(destinationMenus + miscMenus);
    for (std::size_t slot = 0; slot < destinationMenus; ++slot)
    {
        const auto d = static_cast<std::size_t>(cells.get(cellIndex(Cell::destination, slot)));
        s.menus.emplace_back(destinationName(slot), std::string{menus::destinationKeys[d].key});
    }
    for (std::size_t m = 0; m < miscMenus; ++m)
    {
        const auto src = static_cast<std::size_t>(cells.get(cellIndex(Cell::miscSource, m)));
        s.menus.emplace_back(miscSourceName(m), std::string{menus::sourceKeys[src].key});
    }
    s.interface = {
        {std::string{soloName}, cells.get(cellIndex(Cell::solo))},
        {std::string{partName}, cells.get(cellIndex(Cell::partSelect))},
        {std::string{pageName}, cells.get(cellIndex(Cell::stepPage))},
    };
    if (options.scope == Scope::session)
    {
        const auto g = globals();
        s.settings = {
            {std::string{tuneName}, g.masterTuneHz},
            {std::string{driftName}, g.driftCents},
            {std::string{realtimeName}, static_cast<float>(g.realtime)},
            {std::string{renderName}, static_cast<float>(g.render)},
        };
    }
    return s;
}

bool StateProcessor::restore(const Snapshot& s)
{
    if (s.version < 1)
    {
        return false;
    }
    unknownCount = 0;
    const auto& rows = brutalis::parameterTable().rows;
    std::vector<bool> seen(rows.size(), false);
    for (const auto& [id, v] : s.rows)
    {
        const auto& index = rowIndex();
        const auto it = index.find(id);
        if (it == index.end())
        {
            ++unknownCount;
            continue;
        }
        const auto r = it->second;
        seen[r] = true;
        const float host =
            (options.values == Values::hostValue) ? std::clamp(v, 0.0f, 1.0f) : brutalis::normalisedOf(rows[r], v);
        binding.parameter(r).setValueNotifyingHost(host);
    }
    // A row the session doesn't hold (a newer build's) takes its default.
    missingCount = 0;
    for (std::size_t r = 0; r < rows.size(); ++r)
    {
        if (!seen[r])
        {
            ++missingCount;
            binding.parameter(r).setValueNotifyingHost(brutalis::normalisedOf(rows[r], rows[r].defaultValue));
        }
    }
    // Every menu to None first: a menu the session doesn't hold, or whose
    // key this build doesn't know, loads as None (M1.10's rule).
    for (std::size_t slot = 0; slot < destinationMenus; ++slot)
    {
        setDestination(slot, mod::Destination::none);
    }
    for (std::size_t m = 0; m < miscMenus; ++m)
    {
        setMiscSource(m, mod::Source::none);
    }
    for (const auto& [name, key] : s.menus)
    {
        bool known = false;
        for (std::size_t slot = 0; slot < destinationMenus && !known; ++slot)
        {
            if (name == destinationName(slot))
            {
                setDestination(slot, menus::byKey(menus::destinationKeys, key).value_or(mod::Destination::none));
                known = true;
            }
        }
        for (std::size_t m = 0; m < miscMenus && !known; ++m)
        {
            if (name == miscSourceName(m))
            {
                setMiscSource(m, menus::byKey(menus::sourceKeys, key).value_or(mod::Source::none));
                known = true;
            }
        }
        unknownCount += known ? 0 : 1;
    }
    bool solo = false;
    for (const auto& [name, v] : s.interface)
    {
        if (name == soloName)
        {
            solo = v >= 0.5f;
        }
        else if (name == partName)
        {
            selectPart(partOf(v));
        }
        else if (name == pageName)
        {
            showStepPage(static_cast<std::size_t>(std::max(v, 0.0f)));
        }
        else
        {
            ++unknownCount;
        }
    }
    setSolo(solo && options.solo == SoloOnLoad::restore);

    const auto before = factor();
    if (options.scope == Scope::session && !s.settings.empty())
    {
        auto g = globals();
        for (const auto& [name, v] : s.settings)
        {
            if (name == tuneName)
            {
                g.masterTuneHz = v;
            }
            else if (name == driftName)
            {
                g.driftCents = v;
            }
            else if (name == realtimeName)
            {
                g.realtime = static_cast<std::uint32_t>(v);
            }
            else if (name == renderName)
            {
                g.render = static_cast<std::uint32_t>(v);
            }
            else
            {
                ++unknownCount;
            }
        }
        // The cells only: one rebuild below covers the factor and the seed.
        const auto keep = options.rebuild;
        options.rebuild = Rebuild::nextPrepare;
        applyGlobals(g);
        options.rebuild = keep;
    }
    const bool newFactor = factor() != before && spec.has_value() && options.rebuild == Rebuild::suspend;
    const bool mine = s.seed == seed();
    if (options.seed == SeedRestore::rebuild)
    {
        rebuildEngine(s.seed);
    }
    else if (options.seed == SeedRestore::unlessTaken)
    {
        rebuildEngine((!mine && seedTaken(s.seed)) ? seed() : s.seed);
    }
    else if (newFactor)
    {
        rebuildEngine(seed());
    }
    return true;
}

void StateProcessor::getStateInformation(juce::MemoryBlock& destData)
{
    destData = encode(snapshot(), options.format);
}

void StateProcessor::setStateInformation(const void* data, int sizeInBytes)
{
    if (const auto s = decode(data, static_cast<std::size_t>(std::max(sizeInBytes, 0)), options.format))
    {
        restore(*s);
    }
}

// ---------------------------------------------------------------------------

void hostRender(StateProcessor& p, juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    const juce::ScopedLock sl(p.getCallbackLock());
    if (p.isSuspended())
    {
        buffer.clear();
        return;
    }
    p.processBlock(buffer, midi);
}

std::size_t row(std::string_view id)
{
    const auto& index = rowIndex();
    const auto it = index.find(id);
    return (it == index.end()) ? brutalis::parameterTable().rows.size() : it->second;
}

void setRow(const StateProcessor& p, std::size_t r, float value)
{
    const auto& rows = brutalis::parameterTable().rows;
    p.parameter(r).setValueNotifyingHost(brutalis::normalisedOf(rows[r], value));
}

void randomiseRows(const StateProcessor& p, std::uint64_t seed)
{
    std::mt19937_64 random{seed};
    const anoesis::test::UniformReal<float> unit{.a = 0.0f, .b = 1.0f};
    const auto& rows = brutalis::parameterTable().rows;
    for (std::size_t r = 0; r < rows.size(); ++r)
    {
        p.parameter(r).setValueNotifyingHost(unit(random));
    }
}

std::vector<float> render(StateProcessor& p, int samples, int block, std::span<const Note> notes,
                          const BetweenBlocks& between)
{
    std::vector<float> out(static_cast<std::size_t>(samples) * 2, 0.0f);
    juce::AudioBuffer<float> buffer(2, block);
    std::size_t index = 0;
    for (int at = 0; at < samples; at += block, ++index)
    {
        const int n = std::min(block, samples - at);
        if (between)
        {
            between(index);
        }
        juce::MidiBuffer midi;
        for (const auto& note : notes)
        {
            if (note.start >= at && note.start < at + n)
            {
                midi.addEvent(juce::MidiMessage::noteOn(1, note.key, static_cast<juce::uint8>(100)), note.start - at);
            }
            const int end = note.start + note.length;
            if (end >= at && end < at + n)
            {
                midi.addEvent(juce::MidiMessage::noteOff(1, note.key), end - at);
            }
        }
        buffer.setSize(2, n, false, false, true);
        hostRender(p, buffer, midi);
        for (int i = 0; i < n; ++i)
        {
            const int left = at + i;
            const int right = samples + left;
            out[static_cast<std::size_t>(left)] = buffer.getSample(0, i);
            out[static_cast<std::size_t>(right)] = buffer.getSample(1, i);
        }
    }
    return out;
}

double differenceDb(std::span<const float> a, std::span<const float> b)
{
    double signal = 0.0;
    double error = 0.0;
    const auto n = std::min(a.size(), b.size());
    for (std::size_t i = 0; i < n; ++i)
    {
        signal += static_cast<double>(a[i]) * a[i];
        const double d = static_cast<double>(a[i]) - b[i];
        error += d * d;
    }
    if (error <= 0.0)
    {
        return -std::numeric_limits<double>::infinity();
    }
    return 10.0 * std::log10(error / std::max(signal, 1e-30));
}

} // namespace anoesis::test::state
