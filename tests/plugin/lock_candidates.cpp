// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "lock_candidates.hpp"

#include "earlier_settings.hpp"
#include "menu_keys.hpp"

#include <anoesis/test/uniform.hpp>

#include <algorithm>
#include <bit>
#include <random>
#include <thread>
#include <utility>

namespace anoesis::test::locks
{

namespace
{

namespace mod = anoesis::dsp::modulation;

bool sameBits(float a, float b) noexcept
{
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

const std::vector<brutalis::Row>& tableRows()
{
    return brutalis::parameterTable().rows;
}

/// Each row's panel, computed once.
const std::vector<std::string>& rowPanels()
{
    static const auto panelsByRow = []
    {
        std::vector<std::string> v;
        v.reserve(tableRows().size());
        for (const auto& r : tableRows())
        {
            v.push_back(panelOf(r.id));
        }
        return v;
    }();
    return panelsByRow;
}

const std::vector<std::string>& menuPanels()
{
    static const auto panelsByMenu = []
    {
        std::vector<std::string> v;
        v.reserve(menuCount);
        for (std::size_t m = 0; m < menuCount; ++m)
        {
            v.push_back(panelOf(menuName(m)));
        }
        return v;
    }();
    return panelsByMenu;
}

/// The prefixes of part A's rows and their part B counterparts.
constexpr std::array partPrefixes{
    std::pair<std::string_view, std::string_view>{"osc.a1.", "osc.b1."},
    std::pair<std::string_view, std::string_view>{"osc.a2.", "osc.b2."},
    std::pair<std::string_view, std::string_view>{"filter.a.", "filter.b."},
    std::pair<std::string_view, std::string_view>{"amp_env.a.", "amp_env.b."},
    std::pair<std::string_view, std::string_view>{"mix.a", "mix.b"},
};

float menuValue(const brutalis::PluginProcessor& p, std::size_t m) noexcept
{
    return m < brutalis::destinationMenus ? static_cast<float>(p.destination(m))
                                          : static_cast<float>(p.miscSource(m - brutalis::destinationMenus));
}

void setMenu(brutalis::PluginProcessor& p, std::size_t m, float v) noexcept
{
    const auto entry = static_cast<int>(v);
    if (m < brutalis::destinationMenus)
    {
        p.setDestination(m, static_cast<mod::Destination>(entry));
    }
    else
    {
        p.setMiscSource(m - brutalis::destinationMenus, static_cast<mod::Source>(entry));
    }
}

constexpr std::string_view locksSection = "locks";

} // namespace

// ---------------------------------------------------------------------------
// Patches.

Patch initPatch()
{
    Patch p;
    p.rows.reserve(tableRows().size());
    for (const auto& r : tableRows())
    {
        p.rows.push_back(brutalis::normalisedOf(r, r.defaultValue));
    }
    p.menus.fill(static_cast<float>(mod::Destination::none));
    return p;
}

Patch randomPatch(std::uint64_t seed)
{
    std::mt19937_64 rng{seed};
    const anoesis::test::UniformReal<float> unit{.a = 0.0f, .b = 1.0f};
    Patch p;
    p.rows.reserve(tableRows().size());
    for (const auto& r : tableRows())
    {
        // On the row's steps, as a preset stores it.
        p.rows.push_back(brutalis::normalisedOf(r, brutalis::rowValueOf(r, unit(rng))));
    }
    for (std::size_t m = 0; m < menuCount; ++m)
    {
        const auto n = m < brutalis::destinationMenus ? brutalis::menus::destinationKeys.size()
                                                      : brutalis::menus::sourceKeys.size();
        const anoesis::test::UniformInt<std::size_t> entry{.a = 0, .b = n - 1};
        p.menus[m] = static_cast<float>(entry(rng));
    }
    return p;
}

Patch capture(const brutalis::PluginProcessor& p)
{
    Patch c;
    c.rows.reserve(tableRows().size());
    for (std::size_t r = 0; r < tableRows().size(); ++r)
    {
        c.rows.push_back(p.parameter(r).getValue());
    }
    for (std::size_t m = 0; m < menuCount; ++m)
    {
        c.menus[m] = menuValue(p, m);
    }
    return c;
}

// ---------------------------------------------------------------------------
// Parts and panels.

Part partOf(std::string_view id) noexcept
{
    for (const auto& [a, b] : partPrefixes)
    {
        if (id.starts_with(a))
        {
            return Part::a;
        }
        if (id.starts_with(b))
        {
            return Part::b;
        }
    }
    return Part::none;
}

std::string panelOf(std::string_view id)
{
    if (id.starts_with("arp."))
    {
        return "arp";
    }
    const auto dot = id.rfind('.');
    return std::string{dot == std::string_view::npos ? id : id.substr(0, dot)};
}

std::vector<std::string> panels()
{
    std::vector<std::string> v;
    const auto add = [&](const std::string& p)
    {
        if (std::ranges::find(v, p) == v.end())
        {
            v.push_back(p);
        }
    };
    for (const auto& p : rowPanels())
    {
        add(p);
    }
    for (const auto& p : menuPanels())
    {
        add(p);
    }
    return v;
}

std::string menuName(std::size_t menu)
{
    return menu < brutalis::destinationMenus ? brutalis::session::destinationName(menu)
                                             : brutalis::session::miscSourceName(menu - brutalis::destinationMenus);
}

std::optional<std::size_t> counterpart(std::size_t row)
{
    const std::string_view id = tableRows()[row].id;
    for (const auto& [a, b] : partPrefixes)
    {
        if (id.starts_with(a))
        {
            return brutalis::rowIndex(std::string{b} + std::string{id.substr(a.size())});
        }
        if (id.starts_with(b))
        {
            return brutalis::rowIndex(std::string{a} + std::string{id.substr(b.size())});
        }
    }
    return std::nullopt;
}

Patch copyToPart(const Patch& from, Part to)
{
    Patch p = from;
    const Part source = to == Part::a ? Part::b : Part::a;
    for (std::size_t r = 0; r < tableRows().size(); ++r)
    {
        if (partOf(tableRows()[r].id) != source)
        {
            continue;
        }
        if (const auto c = counterpart(r))
        {
            p.rows[*c] = from.rows[r];
        }
    }
    return p;
}

// ---------------------------------------------------------------------------
// The locks.

Locks::Locks(Combine c) : combine(c), rows(tableRows().size(), 0) {}

void Locks::setRow(std::size_t row, bool on)
{
    rows[row] = on ? 1 : 0;
}

void Locks::setMenu(std::size_t menu, bool on)
{
    menus[menu] = on ? 1 : 0;
}

void Locks::setPart(Part p, bool on)
{
    if (p == Part::none)
    {
        return;
    }
    if (combine == Combine::flags)
    {
        parts[p == Part::a ? 0 : 1] = on;
        return;
    }
    for (std::size_t r = 0; r < rows.size(); ++r)
    {
        if (partOf(tableRows()[r].id) == p)
        {
            rows[r] = on ? 1 : 0;
        }
    }
}

void Locks::setPanel(std::string_view panel, bool on)
{
    if (combine == Combine::flags)
    {
        if (on)
        {
            panelSet.emplace(panel);
        }
        else if (const auto it = panelSet.find(panel); it != panelSet.end())
        {
            panelSet.erase(it);
        }
        return;
    }
    for (std::size_t r = 0; r < rows.size(); ++r)
    {
        if (rowPanels()[r] == panel)
        {
            rows[r] = on ? 1 : 0;
        }
    }
    for (std::size_t m = 0; m < menuCount; ++m)
    {
        if (menuPanels()[m] == panel)
        {
            menus[m] = on ? 1 : 0;
        }
    }
}

bool Locks::row(std::size_t r) const
{
    if (rows[r] != 0)
    {
        return true;
    }
    if (combine == Combine::expand)
    {
        return false;
    }
    const auto p = partOf(tableRows()[r].id);
    if (p != Part::none && parts[p == Part::a ? 0 : 1])
    {
        return true;
    }
    return panelSet.contains(rowPanels()[r]);
}

bool Locks::menu(std::size_t m) const
{
    if (menus[m] != 0)
    {
        return true;
    }
    return combine == Combine::flags && panelSet.contains(menuPanels()[m]);
}

std::size_t Locks::lockedRows() const
{
    std::size_t n = 0;
    for (std::size_t r = 0; r < rows.size(); ++r)
    {
        n += row(r) ? 1U : 0U;
    }
    return n;
}

std::size_t Locks::lockedMenus() const
{
    std::size_t n = 0;
    for (std::size_t m = 0; m < menuCount; ++m)
    {
        n += menu(m) ? 1U : 0U;
    }
    return n;
}

std::vector<std::string> Locks::names() const
{
    std::vector<std::string> v;
    for (std::size_t r = 0; r < rows.size(); ++r)
    {
        if (rows[r] != 0)
        {
            v.emplace_back(tableRows()[r].id);
        }
    }
    for (std::size_t m = 0; m < menuCount; ++m)
    {
        if (menus[m] != 0)
        {
            v.push_back(menuName(m));
        }
    }
    if (parts[0])
    {
        v.emplace_back("part.a");
    }
    if (parts[1])
    {
        v.emplace_back("part.b");
    }
    for (const auto& p : panelSet)
    {
        v.push_back("panel." + p);
    }
    return v;
}

std::size_t Locks::setNames(std::span<const std::string> names)
{
    std::ranges::fill(rows, std::uint8_t{0});
    menus.fill(0);
    parts = {};
    panelSet.clear();
    static const auto known = panels();
    std::size_t unknown = 0;
    for (const auto& n : names)
    {
        if (n == "part.a" || n == "part.b")
        {
            setPart(n == "part.a" ? Part::a : Part::b, true);
            continue;
        }
        if (n.starts_with("panel."))
        {
            const auto p = n.substr(6);
            if (std::ranges::find(known, p) != known.end())
            {
                setPanel(p, true);
                continue;
            }
        }
        if (const auto r = brutalis::rowIndex(n))
        {
            setRow(*r, true);
            continue;
        }
        bool found = false;
        for (std::size_t m = 0; m < menuCount && !found; ++m)
        {
            if (menuName(m) == n)
            {
                setMenu(m, true);
                found = true;
            }
        }
        unknown += found ? 0 : 1;
    }
    return unknown;
}

Resolved resolve(const Patch& target, const Locks& locks)
{
    Resolved r;
    r.values = target;
    r.rowMask.resize(target.rows.size());
    for (std::size_t i = 0; i < target.rows.size(); ++i)
    {
        r.rowMask[i] = locks.row(i) ? 0 : 1;
    }
    for (std::size_t m = 0; m < menuCount; ++m)
    {
        r.menuMask[m] = locks.menu(m) ? 0 : 1;
    }
    return r;
}

juce::MemoryBlock withLocks(const juce::MemoryBlock& session, const Locks& locks)
{
    auto state = anoesis::interop::decodeSession(session.getData(), session.getSize(), brutalis::session::root);
    if (!state.has_value())
    {
        return session;
    }
    // The plugin's own section (stage 2) gives way to these.
    std::erase_if(state->sections, [](const anoesis::interop::SessionSection& s) { return s.name == locksSection; });
    auto& section = state->add(std::string{locksSection});
    for (auto& n : locks.names())
    {
        section.addNumber(std::move(n), 1.0);
    }
    return anoesis::interop::encodeSession(*state, brutalis::session::root);
}

std::optional<Locks> locksOf(const juce::MemoryBlock& session, Combine c)
{
    const auto state = anoesis::interop::decodeSession(session.getData(), session.getSize(), brutalis::session::root);
    if (!state.has_value())
    {
        return std::nullopt;
    }
    const auto* section = state->find(locksSection);
    if (section == nullptr)
    {
        return std::nullopt;
    }
    std::vector<std::string> names;
    for (const auto& e : section->entries)
    {
        if (section->number(e.name).value_or(0.0) >= 0.5)
        {
            names.push_back(e.name);
        }
    }
    Locks l{c};
    (void)l.setNames(names);
    return l;
}

// ---------------------------------------------------------------------------
// The front end.

Front::Front(brutalis::PluginProcessor& processor, Delivery d, int patience)
    : proc(&processor),
      delivery(d),
      patienceTicks(patience),
      mirror(brutalis::parameterTable()),
      tellHost(tableRows().size())
{
    pending.values.rows.assign(tableRows().size(), 0.0f);
    pending.rowMask.assign(tableRows().size(), 0);
}

void Front::load(const Patch& target, const Locks& locks)
{
    const auto r = resolve(target, locks);
    if (delivery == Delivery::messageRows)
    {
        pending = r;
        apply(false);
        return;
    }
    // Claim the slot: idle, or a snapshot no block has taken yet (replaced).
    for (;;)
    {
        State s = state.load(std::memory_order_acquire);
        if ((s == State::idle || s == State::ready) &&
            state.compare_exchange_weak(s, State::writing, std::memory_order_acquire))
        {
            break;
        }
        std::this_thread::yield();
    }
    std::ranges::copy(r.values.rows, pending.values.rows.begin());
    pending.values.menus = r.values.menus;
    std::ranges::copy(r.rowMask, pending.rowMask.begin());
    pending.menuMask = r.menuMask;
    waitedTicks = 0;
    state.store(State::ready, std::memory_order_release);
}

void Front::apply(bool audio)
{
    auto& p = *proc;
    const auto& rows = tableRows();
    const bool immediate = audio && delivery == Delivery::snapshotImmediate;
    if (immediate)
    {
        // The outputs as the audio thread last sent them.
        for (std::size_t r = 0; r < rows.size(); ++r)
        {
            mirror.receive(r, p.receivedValue(r));
        }
        (void)mirror.send([](const anoesis::dsp::engine::EngineEvent&) {});
    }
    std::size_t changed = 0;
    for (std::size_t r = 0; r < rows.size(); ++r)
    {
        if (pending.rowMask[r] == 0)
        {
            continue;
        }
        auto& param = p.parameter(r);
        const float v = pending.values.rows[r];
        if (sameBits(param.getValue(), v))
        {
            continue;
        }
        ++changed;
        if (audio)
        {
            param.setValue(v);
            tellHost[r].store(1, std::memory_order_release);
            if (immediate)
            {
                mirror.receive(r, param.value());
            }
        }
        else
        {
            param.setValueNotifyingHost(v);
        }
    }
    for (std::size_t m = 0; m < menuCount; ++m)
    {
        if (pending.menuMask[m] != 0)
        {
            setMenu(p, m, pending.values.menus[m]);
        }
    }
    if (immediate)
    {
        // The engine at the patch before the block; the block's own events
        // for these outputs then change nothing.
        (void)mirror.send([&](const anoesis::dsp::engine::EngineEvent& e)
                          { p.engine().setImmediately(e.param, e.value, e.index); });
    }
    changedRows.store(changed, std::memory_order_relaxed);
}

void Front::process(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    if (delivery != Delivery::messageRows)
    {
        State expected = State::ready;
        if (state.compare_exchange_strong(expected, State::applying, std::memory_order_acquire))
        {
            apply(true);
            byAudio.fetch_add(1, std::memory_order_relaxed);
            state.store(State::idle, std::memory_order_release);
        }
    }
    if (watching.load(std::memory_order_acquire))
    {
        checkWatch();
    }
    proc->processBlock(buffer, midi);
}

void Front::messageTick()
{
    for (std::size_t r = 0; r < tellHost.size(); ++r)
    {
        if (tellHost[r].exchange(0, std::memory_order_acq_rel) != 0)
        {
            proc->parameter(r).notifyHost();
        }
    }
    if (delivery == Delivery::messageRows)
    {
        return;
    }
    if (state.load(std::memory_order_acquire) != State::ready)
    {
        waitedTicks = 0;
        return;
    }
    if (++waitedTicks <= patienceTicks)
    {
        return;
    }
    // No block has come for it: the host isn't running the audio.
    State expected = State::ready;
    if (state.compare_exchange_strong(expected, State::applying, std::memory_order_acquire))
    {
        apply(false);
        ++byTimer;
        state.store(State::idle, std::memory_order_release);
    }
    waitedTicks = 0;
}

void Front::watch(const Patch& before, const Patch& after)
{
    watchBefore = before;
    watchAfter = after;
    watchRows.clear();
    watchMenus.clear();
    for (std::size_t r = 0; r < before.rows.size(); ++r)
    {
        if (!sameBits(before.rows[r], after.rows[r]))
        {
            watchRows.push_back(static_cast<std::uint32_t>(r));
        }
    }
    for (std::size_t m = 0; m < menuCount; ++m)
    {
        if (!sameBits(before.menus[m], after.menus[m]))
        {
            watchMenus.push_back(static_cast<std::uint32_t>(m));
        }
    }
    torn.store(0, std::memory_order_relaxed);
    whole.store(0, std::memory_order_relaxed);
    watching.store(true, std::memory_order_release);
}

void Front::checkWatch() noexcept
{
    std::size_t atBefore = 0;
    std::size_t atAfter = 0;
    for (const auto r : watchRows)
    {
        const float v = proc->parameter(r).getValue();
        atAfter += sameBits(v, watchAfter.rows[r]) ? 1U : 0U;
        atBefore += sameBits(v, watchBefore.rows[r]) ? 1U : 0U;
    }
    for (const auto m : watchMenus)
    {
        const float v = menuValue(*proc, m);
        atAfter += sameBits(v, watchAfter.menus[m]) ? 1U : 0U;
        atBefore += sameBits(v, watchBefore.menus[m]) ? 1U : 0U;
    }
    if (atAfter > 0 && atBefore > 0)
    {
        torn.fetch_add(1, std::memory_order_relaxed);
    }
    else
    {
        whole.fetch_add(1, std::memory_order_relaxed);
    }
}

// ---------------------------------------------------------------------------

Instance::Instance(std::uint64_t seed, int block) : folder(juce::File::createTempFile("brutalis-locks"))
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
}

Instance::~Instance()
{
    processor = nullptr;
    store = nullptr;
    folder.deleteRecursively();
}

} // namespace anoesis::test::locks
