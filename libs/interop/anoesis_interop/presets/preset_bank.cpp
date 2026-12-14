// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "preset_bank.hpp"

#include <algorithm>
#include <bit>
#include <utility>

namespace anoesis::interop
{

namespace
{

juce::String bankText(std::string_view s)
{
    return juce::String::fromUTF8(s.data(), static_cast<int>(s.size()));
}

/// An entry's text as an integer, as JUCE reads an attribute's: 0 for none.
int bankInteger(const SessionSection& section, std::string_view entry)
{
    const auto text = section.text(entry);
    return text.has_value() ? bankText(*text).getIntValue() : 0;
}

bool sameFloatBits(float a, float b) noexcept
{
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

bool sameBitsOf(const std::vector<float>& a, const std::vector<float>& b) noexcept
{
    return std::ranges::equal(a, b, sameFloatBits);
}

BankLoad refusedBankLoad(std::string why)
{
    BankLoad out;
    out.error = std::move(why);
    return out;
}

} // namespace

Preset initPreset(const PresetLayout& layout)
{
    Preset p;
    p.meta.name = "Init";
    p.patch = presetDefaults(layout);
    return p;
}

Bank initBank(const BankLayout& bank, const PresetLayout& preset, std::string name)
{
    Bank b;
    b.name = std::move(name);
    b.subBankNames.assign(bank.subBanks, std::string{});
    b.presets.assign(bank.slots(), initPreset(preset));
    return b;
}

SessionSection bankSection(const BankLayout& bank, const PresetLayout& preset, const Bank& b,
                           std::span<const std::uint8_t> only)
{
    namespace names = preset_names;
    SessionSection root{.name = bank.root, .entries = {}, .children = {}};
    root.addText(std::string{names::format}, std::to_string(bank.format));
    auto& meta = root.addChild(std::string{names::meta});
    meta.addText(std::string{names::name}, b.name);
    meta.addText(std::string{names::author}, b.author);
    meta.addText(std::string{names::comment}, b.comment);
    for (std::size_t k = 0; k < bank.subBanks; ++k)
    {
        auto& sub = root.addChild(std::string{bank_names::subBank});
        sub.addText(std::string{bank_names::index}, std::to_string(k + 1));
        sub.addText(std::string{names::name}, k < b.subBankNames.size() ? b.subBankNames[k] : std::string{});
        for (std::size_t i = 0; i < bank.perSubBank; ++i)
        {
            const auto slot = (k * bank.perSubBank) + i;
            const bool wanted = only.empty() || (slot < only.size() && only[slot] != 0);
            if (slot >= b.presets.size() || !wanted)
            {
                continue;
            }
            auto element = presetSection(preset, b.presets[slot]);
            // The slot after the format, before the preset's sections.
            SessionEntry number{
                .name = std::string{bank_names::slot},
                .text = std::to_string(i + 1),
                .number = std::nullopt,
            };
            element.entries.insert(element.entries.begin() + 1, std::move(number));
            sub.children.push_back(std::move(element));
        }
    }
    return root;
}

BankLoad bankFromSection(const BankLayout& bank, const PresetLayout& preset, const SessionSection& section,
                         std::span<const PresetMigration> migrations)
{
    namespace names = preset_names;
    const int format = bankInteger(section, names::format);
    if (section.name != bank.root)
    {
        return refusedBankLoad("not a bank");
    }
    if (format < 1)
    {
        return refusedBankLoad("no format version");
    }
    BankLoad out;
    out.newer = format > bank.format;
    auto& b = out.bank.emplace(initBank(bank, preset, {}));
    out.held.assign(bank.slots(), 0);
    out.unknown += section.entries.size() - 1; // the root's own: only its format
    std::vector<std::uint8_t> named(bank.subBanks, 0);
    for (const auto& child : section.children)
    {
        if (child.name == names::meta)
        {
            b.name = std::string{child.text(names::name).value_or("")};
            b.author = std::string{child.text(names::author).value_or("")};
            b.comment = std::string{child.text(names::comment).value_or("")};
            continue;
        }
        const int k = bankInteger(child, bank_names::index);
        if (child.name != bank_names::subBank || k < 1 || std::cmp_greater(k, bank.subBanks) ||
            named[static_cast<std::size_t>(k - 1)] != 0)
        {
            ++out.unknown;
            continue;
        }
        const auto sub = static_cast<std::size_t>(k - 1);
        named[sub] = 1;
        b.subBankNames[sub] = std::string{child.text(names::name).value_or("")};
        for (const auto& element : child.children)
        {
            const int i = bankInteger(element, bank_names::slot);
            if (element.name != preset.root || i < 1 || std::cmp_greater(i, bank.perSubBank))
            {
                ++out.unknown;
                continue;
            }
            const auto slot = (sub * bank.perSubBank) + static_cast<std::size_t>(i - 1);
            if (out.held[slot] != 0)
            {
                // A slot twice: the first is kept, the second refused.
                out.refusedSlots.push_back(slot);
                continue;
            }
            out.held[slot] = 1;
            auto loaded = presetFromSection(preset, element, migrations);
            if (!loaded.preset.has_value())
            {
                out.refusedSlots.push_back(slot);
                continue;
            }
            out.unknown += loaded.report.unknown + loaded.report.unknownKeys;
            out.newerPresets += loaded.report.newer ? 1 : 0;
            b.presets[slot] = std::move(loaded.preset).value_or(Preset{});
        }
    }
    out.missing = static_cast<std::size_t>(std::ranges::count(out.held, std::uint8_t{0}));
    return out;
}

std::string encodeBank(const BankLayout& bank, const PresetLayout& preset, const Bank& b,
                       std::span<const std::uint8_t> only)
{
    const auto xml = sectionElement(bankSection(bank, preset, b, only));
    juce::XmlElement::TextFormat format;
    // One attribute a line, so a changed value is a changed line; LF only.
    format.lineWrapLength = 0;
    format.newLineChars = "\n";
    return xml->toString(format).toStdString();
}

BankLoad decodeBank(const BankLayout& bank, const PresetLayout& preset, std::span<const char> bytes,
                    std::span<const PresetMigration> migrations)
{
    if (bytes.empty())
    {
        return refusedBankLoad("empty");
    }
    if (bytes.size() > maxBankBytes)
    {
        return refusedBankLoad("too large");
    }
    if (!juce::CharPointer_UTF8::isValidString(bytes.data(), static_cast<int>(bytes.size())))
    {
        return refusedBankLoad("not a bank");
    }
    const auto text = juce::String::fromUTF8(bytes.data(), static_cast<int>(bytes.size()));
    // A cut file never loads: a whole one ends with its root's end tag (JUCE
    // reads text cut inside the root's start tag as an empty root).
    if (!text.trimEnd().endsWith("</" + bankText(bank.root) + ">"))
    {
        return refusedBankLoad("not a bank");
    }
    // From text: no input source, so an external entity is never read.
    const auto xml = juce::parseXMLIfTagMatches(text, bankText(bank.root));
    if (xml == nullptr)
    {
        return refusedBankLoad("not a bank");
    }
    return bankFromSection(bank, preset, sectionOf(*xml), migrations);
}

bool replaceFileAtomically(const juce::File& file, std::span<const char> bytes)
{
    if (!file.getParentDirectory().createDirectory())
    {
        return false;
    }
    const juce::TemporaryFile temp{file};
    return temp.getFile().replaceWithData(bytes.data(), bytes.size()) && temp.overwriteTargetFileWithTemporary();
}

bool samePreset(const Preset& a, const Preset& b) noexcept
{
    return sameBitsOf(a.patch.rows, b.patch.rows) && sameBitsOf(a.patch.cells, b.patch.cells) &&
           a.meta.name == b.meta.name && a.meta.author == b.meta.author && a.meta.category == b.meta.category &&
           a.meta.comment == b.meta.comment && a.meta.build == b.meta.build;
}

std::vector<std::uint8_t> changedSlots(const Bank& mine, const Bank& base)
{
    std::vector<std::uint8_t> out(mine.presets.size(), 1);
    for (std::size_t s = 0; s < mine.presets.size() && s < base.presets.size(); ++s)
    {
        out[s] = samePreset(mine.presets[s], base.presets[s]) ? 0 : 1;
    }
    return out;
}

std::size_t stepSlot(const BankLayout& bank, std::size_t slot, int step) noexcept
{
    const auto n = static_cast<long long>(bank.slots());
    if (n == 0)
    {
        return 0;
    }
    const auto s = static_cast<long long>(std::min(slot, bank.slots() - 1));
    return static_cast<std::size_t>((((s + step) % n) + n) % n);
}

std::optional<std::size_t> findPreset(const Bank& b, std::string_view name)
{
    const auto wanted = bankText(name);
    for (std::size_t s = 0; s < b.presets.size(); ++s)
    {
        if (bankText(b.presets[s].meta.name).equalsIgnoreCase(wanted))
        {
            return s;
        }
    }
    return std::nullopt;
}

bool naturalLess(std::string_view a, std::string_view b)
{
    return bankText(a).compareNatural(bankText(b)) < 0;
}

FilesLoad loadPresets(const PresetLayout& layout, Bank& b, std::size_t first,
                      std::span<const std::span<const char>> files, std::span<const PresetMigration> migrations)
{
    // Those past the last slot aren't read.
    const auto room = first < b.presets.size() ? b.presets.size() - first : std::size_t{0};
    const auto read = std::min(room, files.size());
    auto out = placePresets(b, first, decodePresets(layout, files.first(read), migrations));
    out.dropped += files.size() - read;
    return out;
}

std::vector<PresetLoad> decodePresets(const PresetLayout& layout, std::span<const std::span<const char>> files,
                                      std::span<const PresetMigration> migrations)
{
    std::vector<PresetLoad> out;
    out.reserve(files.size());
    for (const auto& bytes : files)
    {
        out.push_back(decodePreset(layout, bytes, migrations));
    }
    return out;
}

FilesLoad placePresets(Bank& b, std::size_t first, std::vector<PresetLoad> loads)
{
    FilesLoad out;
    std::size_t slot = first;
    for (std::size_t i = 0; i < loads.size(); ++i)
    {
        if (slot >= b.presets.size())
        {
            ++out.dropped;
            continue;
        }
        auto& loaded = loads[i];
        if (loaded.preset.has_value())
        {
            b.presets[slot] = std::move(loaded.preset).value_or(Preset{});
            ++out.loaded;
        }
        else
        {
            out.refused.push_back(std::move(loaded));
            out.refusedFiles.push_back(i);
        }
        ++slot;
    }
    return out;
}

BankCache::BankCache(const BankLayout& bank, const PresetLayout& preset, std::span<const PresetMigration> migrations)
    : bankLayout(&bank), presetLayout(&preset), steps(migrations)
{
}

std::shared_ptr<const BankLoad> BankCache::read(const juce::File& file)
{
    const auto& path = file.getFullPathName();
    const std::scoped_lock guard{access};
    if (!file.existsAsFile())
    {
        entries.erase(path);
        return std::make_shared<const BankLoad>(refusedBankLoad("missing"));
    }
    const auto modified = file.getLastModificationTime();
    const auto size = file.getSize();
    if (const auto it = entries.find(path); it != entries.end())
    {
        if (it->second.modified == modified && it->second.size == size)
        {
            return it->second.load;
        }
        entries.erase(it);
    }
    ++readCount;
    if (std::cmp_greater(size, maxBankBytes))
    {
        return std::make_shared<const BankLoad>(refusedBankLoad("too large"));
    }
    juce::MemoryBlock block;
    if (!file.loadFileAsData(block))
    {
        return std::make_shared<const BankLoad>(refusedBankLoad("unreadable"));
    }
    auto load = std::make_shared<const BankLoad>(
        decodeBank(*bankLayout, *presetLayout, {static_cast<const char*>(block.getData()), block.getSize()}, steps));
    if (load->bank.has_value())
    {
        entries.emplace(path, Entry{.modified = modified, .size = size, .load = load});
    }
    return load;
}

void BankCache::forget(const juce::File& file)
{
    const std::scoped_lock guard{access};
    entries.erase(file.getFullPathName());
}

std::size_t BankCache::reads() const
{
    const std::scoped_lock guard{access};
    return readCount;
}

} // namespace anoesis::interop
