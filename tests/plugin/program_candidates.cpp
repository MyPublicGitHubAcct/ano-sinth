// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "program_candidates.hpp"

#include "preset_layout.hpp"
#include "session_layout.hpp"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace anoesis::test::programs
{

namespace
{

juce::String juceText(std::string_view s)
{
    return juce::String::fromUTF8(s.data(), static_cast<int>(s.size()));
}

constexpr std::string_view fileName = "bank_file";
constexpr std::string_view slotName = "slot";
constexpr std::string_view nameName = "name";

} // namespace

void select(brutalis::PluginProcessor& p, Browser& b, std::size_t slot)
{
    if (slot >= b.bank.presets.size())
    {
        return;
    }
    if (b.edits == Edits::keptInSlot && b.current < b.bank.presets.size())
    {
        b.bank.presets[b.current].patch = p.patch();
    }
    b.current = slot;
    p.load(brutalis::presets::partAWins(b.bank.presets[slot].patch));
}

juce::MemoryBlock saveSession(brutalis::PluginProcessor& p, const Browser& b, SessionKind kind, const bk::Bank* file)
{
    juce::MemoryBlock own;
    p.getStateInformation(own);
    const auto xml = juce::AudioProcessor::getXmlFromBinary(own.getData(), static_cast<int>(own.getSize()));
    if (xml == nullptr)
    {
        return own;
    }
    // Since stage 2 the processor writes its own program and bank
    // (docs/interop/banks.md#as-built): the candidate's replace them.
    for (const auto tag : {programTag, bk::bankRoot})
    {
        while (auto* written = xml->getChildByName(juceText(tag)))
        {
            xml->removeChildElement(written, true);
        }
    }
    auto* program = xml->createNewChildElement(juceText(programTag));
    program->setAttribute(juceText(fileName), juceText(b.bankFile));
    program->setAttribute(juceText(slotName), static_cast<int>(b.current));
    const auto name = b.current < b.bank.presets.size() ? b.bank.presets[b.current].meta.name : std::string{};
    program->setAttribute(juceText(nameName), juceText(name));
    const auto& layout = brutalis::presets::layout();
    if (kind == SessionKind::wholeBank)
    {
        xml->addChildElement(bk::inlineElement(layout, b.bank).release());
    }
    else if (kind == SessionKind::changedSlots)
    {
        std::vector<std::uint8_t> changed(bk::slots, 1);
        if (file != nullptr)
        {
            for (std::size_t s = 0; s < bk::slots && s < b.bank.presets.size() && s < file->presets.size(); ++s)
            {
                const auto& mine = b.bank.presets[s];
                const auto& theirs = file->presets[s];
                const bool same = std::ranges::equal(
                                      mine.patch.rows, theirs.patch.rows, [](float x, float y)
                                      { return std::bit_cast<std::uint32_t>(x) == std::bit_cast<std::uint32_t>(y); }) &&
                                  mine.patch.cells == theirs.patch.cells && mine.meta.name == theirs.meta.name;
                changed[s] = same ? 0 : 1;
            }
        }
        if (std::ranges::any_of(changed, [](std::uint8_t c) { return c != 0; }))
        {
            xml->addChildElement(bk::inlineElement(layout, b.bank, changed).release());
        }
    }
    juce::MemoryBlock out;
    juce::AudioProcessor::copyXmlToBinary(*xml, out);
    return out;
}

Restored restoreSession(brutalis::PluginProcessor& p, const juce::MemoryBlock& session, const BankReader& reader,
                        bool reassert)
{
    p.setStateInformation(session.getData(), static_cast<int>(session.getSize()));
    if (reassert)
    {
        // A newer post replaces a load no block has taken.
        p.load(p.patch());
    }
    Restored out;
    const auto& layout = brutalis::presets::layout();
    out.browser.bank = bk::initBank(layout, "Init");
    const auto xml = juce::AudioProcessor::getXmlFromBinary(session.getData(), static_cast<int>(session.getSize()));
    if (xml == nullptr)
    {
        return out;
    }
    std::string name;
    if (const auto* program = xml->getChildByName(juceText(programTag)))
    {
        out.browser.bankFile = program->getStringAttribute(juceText(fileName)).toStdString();
        out.browser.current = static_cast<std::size_t>(
            std::clamp(program->getIntAttribute(juceText(slotName), 0), 0, static_cast<int>(bk::slots) - 1));
        name = program->getStringAttribute(juceText(nameName)).toStdString();
    }
    std::optional<bk::Bank> base;
    if (reader && !out.browser.bankFile.empty())
    {
        base = reader(out.browser.bankFile);
        out.bankFound = base.has_value();
    }
    if (const auto* bankElement = xml->getChildByName(juceText(bk::bankRoot)))
    {
        auto loaded = bk::decodeInlineElement(layout, *bankElement);
        if (loaded.bank.has_value())
        {
            auto& held = loaded.bank.value();
            auto bank = base.has_value() ? std::move(base).value_or(bk::Bank{}) : held;
            for (std::size_t s = 0; s < bk::slots && s < loaded.filled.size(); ++s)
            {
                if (loaded.filled[s] != 0)
                {
                    bank.presets[s] = held.presets[s];
                }
            }
            out.browser.bank = std::move(bank);
            out.bankFromSession = true;
            const auto c = out.browser.current;
            if (!out.bankFound && (c >= loaded.filled.size() || loaded.filled[c] == 0))
            {
                // No file, and the slot unchanged: the session's patch in it.
                out.browser.bank.presets[c].meta.name = name;
                out.browser.bank.presets[c].patch = p.patch();
            }
            return out;
        }
    }
    if (base.has_value())
    {
        out.browser.bank = std::move(base).value_or(bk::Bank{});
        return out;
    }
    // No bank: the session's patch, under its name, in its slot.
    auto& slot = out.browser.bank.presets[out.browser.current];
    slot.meta.name = name;
    slot.patch = p.patch();
    return out;
}

} // namespace anoesis::test::programs
