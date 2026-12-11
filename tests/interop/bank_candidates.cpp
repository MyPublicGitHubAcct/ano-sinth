// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "bank_candidates.hpp"

#include <algorithm>
#include <memory>
#include <utility>

namespace anoesis::test::bank
{

namespace
{

juce::String textOf(std::string_view s)
{
    return juce::String::fromUTF8(s.data(), static_cast<int>(s.size()));
}

constexpr std::string_view metaTag = "meta";
constexpr std::string_view subBankTag = "sub_bank";
constexpr std::string_view indexName = "index";
constexpr std::string_view slotName = "slot";
constexpr std::string_view bankListName = "bank.xml";

/// A preset's document as an element under the layout's root, with `slot`
/// (1 to 128) if it isn't 0.
std::unique_ptr<juce::XmlElement> presetElement(const io::PresetLayout& layout, const io::Preset& preset,
                                                std::size_t slot)
{
    const auto doc = io::presetDocument(layout, preset);
    auto element = std::make_unique<juce::XmlElement>(textOf(layout.root));
    element->setAttribute(textOf(io::preset_names::format), doc.version);
    if (slot > 0)
    {
        element->setAttribute(textOf(slotName), static_cast<int>(slot));
    }
    for (const auto& section : doc.sections)
    {
        auto* child = element->createNewChildElement(textOf(section.name));
        for (const auto& e : section.entries)
        {
            child->setAttribute(juce::Identifier{textOf(e.name)}, textOf(e.text));
        }
    }
    return element;
}

/// A preset's element as the codec's document, as readPresetDocument() reads
/// a file.
io::SessionState documentOf(const juce::XmlElement& element)
{
    io::SessionState doc;
    doc.version = element.getIntAttribute(textOf(io::preset_names::format), 0);
    for (const auto* child : element.getChildIterator())
    {
        if (child->isTextElement())
        {
            continue;
        }
        auto& section = doc.add(child->getTagName().toStdString());
        for (int i = 0; i < child->getNumAttributes(); ++i)
        {
            section.addText(child->getAttributeName(i).toStdString(), child->getAttributeValue(i).toStdString());
        }
    }
    return doc;
}

io::Preset initialPreset(const io::PresetLayout& layout)
{
    io::Preset p;
    p.meta.name = "Init";
    p.patch = io::presetDefaults(layout);
    return p;
}

juce::XmlElement bankHeader(const Bank& bank)
{
    juce::XmlElement root{textOf(bankRoot)};
    root.setAttribute(textOf(io::preset_names::format), bankFormat);
    auto* meta = root.createNewChildElement(textOf(metaTag));
    meta->setAttribute(textOf(io::preset_names::name), textOf(bank.name));
    meta->setAttribute(textOf(io::preset_names::author), textOf(bank.author));
    meta->setAttribute(textOf(io::preset_names::comment), textOf(bank.comment));
    for (std::size_t k = 0; k < subBanks; ++k)
    {
        auto* sub = root.createNewChildElement(textOf(subBankTag));
        sub->setAttribute(textOf(indexName), static_cast<int>(k + 1));
        sub->setAttribute(textOf(io::preset_names::name), textOf(bank.subBankNames.at(k)));
    }
    return root;
}

std::string writeText(const juce::XmlElement& root)
{
    juce::XmlElement::TextFormat format;
    format.lineWrapLength = 0;
    format.newLineChars = "\n";
    return root.toString(format).toStdString();
}

/// The bank's metadata and sub-bank names from its root, into `bank`.
void readHeader(const juce::XmlElement& root, Bank& bank)
{
    if (const auto* meta = root.getChildByName(textOf(metaTag)))
    {
        bank.name = meta->getStringAttribute(textOf(io::preset_names::name)).toStdString();
        bank.author = meta->getStringAttribute(textOf(io::preset_names::author)).toStdString();
        bank.comment = meta->getStringAttribute(textOf(io::preset_names::comment)).toStdString();
    }
    for (const auto* sub : root.getChildWithTagNameIterator(textOf(subBankTag)))
    {
        const int k = sub->getIntAttribute(textOf(indexName), 0);
        if (k >= 1 && std::cmp_less_equal(k, subBanks))
        {
            bank.subBankNames.at(static_cast<std::size_t>(k - 1)) =
                sub->getStringAttribute(textOf(io::preset_names::name)).toStdString();
        }
    }
}

/// A parsed bank document, or none: not UTF-8 text ending with the root's end
/// tag (a cut file), not XML, or without a format.
std::unique_ptr<juce::XmlElement> parseBank(std::span<const char> bytes)
{
    if (bytes.empty() || bytes.size() > maxBankBytes)
    {
        return nullptr;
    }
    if (!juce::CharPointer_UTF8::isValidString(bytes.data(), static_cast<int>(bytes.size())))
    {
        return nullptr;
    }
    const auto text = juce::String::fromUTF8(bytes.data(), static_cast<int>(bytes.size()));
    if (!text.trimEnd().endsWith("</" + textOf(bankRoot) + ">"))
    {
        return nullptr;
    }
    auto xml = juce::parseXMLIfTagMatches(text, textOf(bankRoot));
    if (xml == nullptr || !xml->hasAttribute(textOf(io::preset_names::format)))
    {
        return nullptr;
    }
    return xml;
}

/// A slot's load into the result: the preset, or its refusal at "Init".
void place(BankLoad& out, std::size_t slot, io::PresetLoad loaded)
{
    if (!out.bank.has_value())
    {
        return;
    }
    auto& bank = *out.bank;
    if (!loaded.preset.has_value())
    {
        out.refusedSlots.push_back(slot);
        return;
    }
    out.unknown += loaded.report.unknown;
    out.newer += loaded.report.newer ? 1 : 0;
    bank.presets.at(slot) = std::move(loaded.preset).value_or(io::Preset{});
}

std::string threeDigits(std::size_t n)
{
    auto s = std::to_string(n);
    while (s.size() < 3)
    {
        s.insert(s.begin(), '0');
    }
    return s;
}

/// The leading number of `name` before a space, the end or a dot; none if it
/// doesn't start with a digit.
std::optional<int> leadingNumber(const juce::String& name)
{
    const auto digits = name.initialSectionContainingOnly("0123456789");
    if (digits.isEmpty() || digits.length() > 4)
    {
        return std::nullopt;
    }
    const auto rest = name.substring(digits.length());
    if (!rest.isEmpty() && !rest.startsWithChar(' ') && !rest.startsWithChar('.'))
    {
        return std::nullopt;
    }
    return digits.getIntValue();
}

BankLoad refusedBank(std::string why)
{
    BankLoad out;
    out.error = std::move(why);
    return out;
}

} // namespace

Bank initBank(const io::PresetLayout& layout, std::string name)
{
    Bank b;
    b.name = std::move(name);
    b.presets.assign(slots, initialPreset(layout));
    return b;
}

// ---------------------------------------------------------------------------
// Inline.

std::unique_ptr<juce::XmlElement> inlineElement(const io::PresetLayout& layout, const Bank& bank,
                                                std::span<const std::uint8_t> only)
{
    auto root = std::make_unique<juce::XmlElement>(bankHeader(bank));
    std::size_t k = 0;
    for (auto* sub : root->getChildWithTagNameIterator(textOf(subBankTag)))
    {
        for (std::size_t i = 0; i < perSubBank; ++i)
        {
            const auto slot = (k * perSubBank) + i;
            const bool wanted = only.empty() || (slot < only.size() && only[slot] != 0);
            if (slot < bank.presets.size() && wanted)
            {
                sub->addChildElement(presetElement(layout, bank.presets[slot], i + 1).release());
            }
        }
        ++k;
    }
    return root;
}

std::string encodeInline(const io::PresetLayout& layout, const Bank& bank)
{
    return writeText(*inlineElement(layout, bank));
}

BankLoad decodeInlineElement(const io::PresetLayout& layout, const juce::XmlElement& root,
                             std::span<const io::PresetMigration> migrations)
{
    BankLoad out;
    out.bank = initBank(layout, {});
    readHeader(root, out.bank.value());
    std::vector<std::uint8_t> filled(slots, 0);
    for (const auto* child : root.getChildIterator())
    {
        if (child->isTextElement() || child->hasTagName(textOf(metaTag)))
        {
            continue;
        }
        const int k = child->getIntAttribute(textOf(indexName), 0);
        if (!child->hasTagName(textOf(subBankTag)) || k < 1 || std::cmp_greater(k, subBanks))
        {
            ++out.unknown;
            continue;
        }
        for (const auto* element : child->getChildIterator())
        {
            const int i = element->getIntAttribute(textOf(slotName), 0);
            const bool isPreset = element->hasTagName(textOf(layout.root));
            if (!isPreset || i < 1 || std::cmp_greater(i, perSubBank))
            {
                ++out.unknown;
                continue;
            }
            const auto slot = (static_cast<std::size_t>(k - 1) * perSubBank) + static_cast<std::size_t>(i - 1);
            if (filled[slot] != 0)
            {
                // A slot twice: the second is refused, the first kept.
                out.refusedSlots.push_back(slot);
                continue;
            }
            filled[slot] = 1;
            auto loaded = io::presetFromDocument(layout, documentOf(*element), migrations);
            place(out, slot, std::move(loaded));
        }
    }
    out.missing = static_cast<std::size_t>(std::ranges::count(filled, std::uint8_t{0}));
    out.filled = std::move(filled);
    return out;
}

BankLoad decodeInline(const io::PresetLayout& layout, std::span<const char> bytes,
                      std::span<const io::PresetMigration> migrations)
{
    const auto xml = parseBank(bytes);
    if (xml == nullptr)
    {
        return refusedBank("not a bank");
    }
    return decodeInlineElement(layout, *xml, migrations);
}

// ---------------------------------------------------------------------------
// Archive.

juce::MemoryBlock encodeArchive(const io::PresetLayout& layout, const Bank& bank, std::string_view extension)
{
    // A fixed time, so the same bank is the same bytes.
    const juce::Time when{2026, 0, 1, 0, 0, 0, 0, false};
    juce::ZipFile::Builder builder;
    const auto header = writeText(bankHeader(bank));
    builder.addEntry(std::make_unique<juce::MemoryInputStream>(header.data(), header.size(), true), 9,
                     textOf(bankListName), when);
    for (std::size_t slot = 0; slot < bank.presets.size() && slot < slots; ++slot)
    {
        const auto text = io::encodePreset(layout, bank.presets[slot]);
        const auto path = std::to_string((slot / perSubBank) + 1) + "/" + threeDigits((slot % perSubBank) + 1) +
                          std::string{extension};
        builder.addEntry(std::make_unique<juce::MemoryInputStream>(text.data(), text.size(), true), 9, textOf(path),
                         when);
    }
    juce::MemoryOutputStream out;
    (void)builder.writeToStream(out, nullptr);
    return out.getMemoryBlock();
}

BankLoad decodeArchive(const io::PresetLayout& layout, std::span<const char> bytes,
                       std::span<const io::PresetMigration> migrations)
{
    if (bytes.empty() || bytes.size() > maxBankBytes)
    {
        return refusedBank("not a bank");
    }
    juce::MemoryInputStream stream{bytes.data(), bytes.size(), false};
    juce::ZipFile zip{stream};
    if (zip.getNumEntries() == 0)
    {
        return refusedBank("not a bank");
    }
    BankLoad out;
    out.bank = initBank(layout, {});
    std::vector<std::uint8_t> filled(slots, 0);
    for (int e = 0; e < zip.getNumEntries(); ++e)
    {
        const auto* entry = zip.getEntry(e);
        if (entry == nullptr)
        {
            continue;
        }
        const auto readEntry = [&zip, e]
        {
            const std::unique_ptr<juce::InputStream> in{zip.createStreamForEntry(e)};
            if (in == nullptr)
            {
                return std::optional<std::string>{};
            }
            juce::MemoryBlock block;
            // At most one byte past a preset's limit, so a huge entry is
            // refused without being read whole.
            const auto read =
                in->readIntoMemoryBlock(block, static_cast<juce::pointer_sized_int>(io::maxPresetBytes + 1));
            if (read > io::maxPresetBytes)
            {
                return std::optional<std::string>{};
            }
            return std::optional<std::string>{std::string{static_cast<const char*>(block.getData()), block.getSize()}};
        };
        const auto& path = entry->filename;
        if (path == textOf(bankListName))
        {
            const auto text = readEntry().value_or(std::string{});
            if (const auto xml = parseBank({text.data(), text.size()}))
            {
                readHeader(*xml, out.bank.value());
            }
            continue;
        }
        const auto k = path.upToFirstOccurrenceOf("/", false, false).getIntValue();
        const auto file = path.fromFirstOccurrenceOf("/", false, false);
        const auto i = leadingNumber(file).value_or(0);
        const bool named = k >= 1 && std::cmp_less_equal(k, subBanks) && i >= 1 && std::cmp_less_equal(i, perSubBank);
        if (!named)
        {
            ++out.unknown;
            continue;
        }
        const auto slot = (static_cast<std::size_t>(k - 1) * perSubBank) + static_cast<std::size_t>(i - 1);
        if (filled[slot] != 0)
        {
            out.refusedSlots.push_back(slot);
            continue;
        }
        filled[slot] = 1;
        const auto text = readEntry();
        if (!text.has_value())
        {
            out.refusedSlots.push_back(slot);
            continue;
        }
        const auto& t = text.value_or(std::string{});
        place(out, slot, io::decodePreset(layout, {t.data(), t.size()}, migrations));
    }
    out.missing = static_cast<std::size_t>(std::ranges::count(filled, std::uint8_t{0}));
    out.filled = std::move(filled);
    return out;
}

// ---------------------------------------------------------------------------
// Folder.

bool writeFolder(const io::PresetLayout& layout, const Bank& bank, const juce::File& dir, std::string_view extension)
{
    // Only into a new or empty folder: the prototype never deletes files.
    if (dir.exists() && (!dir.isDirectory() || dir.getNumberOfChildFiles(juce::File::findFilesAndDirectories) > 0))
    {
        return false;
    }
    if (!dir.createDirectory())
    {
        return false;
    }
    if (!dir.getChildFile(textOf(bankListName))
             .replaceWithText(textOf(writeText(bankHeader(bank))), false, false, "\n"))
    {
        return false;
    }
    for (std::size_t k = 0; k < subBanks; ++k)
    {
        const auto& subName = bank.subBankNames.at(k);
        auto folderName = std::to_string(k + 1);
        if (!subName.empty())
        {
            folderName += " " + io::safeFileName(subName, "");
        }
        const auto sub = dir.getChildFile(textOf(folderName));
        if (!sub.createDirectory())
        {
            return false;
        }
        for (std::size_t i = 0; i < perSubBank; ++i)
        {
            const auto slot = (k * perSubBank) + i;
            if (slot >= bank.presets.size())
            {
                break;
            }
            const auto& preset = bank.presets[slot];
            const auto fileName =
                threeDigits(i + 1) + " " + io::safeFileName(preset.meta.name, "Preset") + std::string{extension};
            const auto text = io::encodePreset(layout, preset);
            if (!sub.getChildFile(textOf(fileName)).replaceWithData(text.data(), text.size()))
            {
                return false;
            }
        }
    }
    return true;
}

BankLoad readFolder(const io::PresetLayout& layout, const juce::File& dir, std::string_view extension,
                    std::span<const io::PresetMigration> migrations)
{
    if (!dir.isDirectory())
    {
        return refusedBank("not a folder");
    }
    BankLoad out;
    out.bank = initBank(layout, dir.getFileName().toStdString());
    juce::MemoryBlock header;
    (void)dir.getChildFile(textOf(bankListName)).loadFileAsData(header);
    if (const auto xml = parseBank({static_cast<const char*>(header.getData()), header.getSize()}))
    {
        readHeader(*xml, out.bank.value());
    }
    std::vector<std::uint8_t> filled(slots, 0);
    for (const auto& sub : dir.findChildFiles(juce::File::findDirectories, false))
    {
        const auto k = leadingNumber(sub.getFileName()).value_or(0);
        if (k < 1 || std::cmp_greater(k, subBanks))
        {
            ++out.unknown;
            continue;
        }
        const auto first = static_cast<std::size_t>(k - 1) * perSubBank;
        auto files = sub.findChildFiles(juce::File::findFiles, false, "*" + textOf(extension));
        // Unnumbered files, and numbered ones whose slot was taken, fill the
        // free slots in natural order of their names.
        std::ranges::sort(files, [](const juce::File& a, const juce::File& b)
                          { return a.getFileName().compareNatural(b.getFileName()) < 0; });
        std::vector<juce::File> later;
        const auto read = [&](const juce::File& f, std::size_t slot)
        {
            filled[slot] = 1;
            if (f.getSize() > static_cast<juce::int64>(io::maxPresetBytes))
            {
                out.refusedSlots.push_back(slot);
                return;
            }
            juce::MemoryBlock block;
            (void)f.loadFileAsData(block);
            const std::span<const char> bytes{static_cast<const char*>(block.getData()), block.getSize()};
            place(out, slot, io::decodePreset(layout, bytes, migrations));
        };
        for (const auto& f : files)
        {
            const auto i = leadingNumber(f.getFileName()).value_or(0);
            if (i >= 1 && std::cmp_less_equal(i, perSubBank) && filled[first + static_cast<std::size_t>(i - 1)] == 0)
            {
                read(f, first + static_cast<std::size_t>(i - 1));
            }
            else
            {
                later.push_back(f);
            }
        }
        std::size_t next = first;
        for (const auto& f : later)
        {
            while (next < first + perSubBank && filled[next] != 0)
            {
                ++next;
            }
            if (next >= first + perSubBank)
            {
                ++out.unknown;
                continue;
            }
            read(f, next);
        }
    }
    out.missing = static_cast<std::size_t>(std::ranges::count(filled, std::uint8_t{0}));
    out.filled = std::move(filled);
    return out;
}

// ---------------------------------------------------------------------------
// The host's program list.

int programCount(HostList list) noexcept
{
    switch (list)
    {
    case HostList::none:
        return 1;
    case HostList::subBank:
        return static_cast<int>(perSubBank);
    case HostList::whole:
        return static_cast<int>(slots);
    }
    return 1;
}

std::size_t slotOfProgram(HostList list, std::size_t current, int program) noexcept
{
    const auto p = static_cast<std::size_t>(std::max(program, 0));
    switch (list)
    {
    case HostList::none:
        return current;
    case HostList::subBank:
        return ((current / perSubBank) * perSubBank) + std::min(p, perSubBank - 1);
    case HostList::whole:
        return std::min(p, slots - 1);
    }
    return current;
}

int programOfSlot(HostList list, std::size_t slot) noexcept
{
    switch (list)
    {
    case HostList::none:
        return 0;
    case HostList::subBank:
        return static_cast<int>(slot % perSubBank);
    case HostList::whole:
        return static_cast<int>(slot);
    }
    return -1;
}

// ---------------------------------------------------------------------------
// Browsing.

std::size_t stepSlot(std::size_t slot, int step, Edge edge) noexcept
{
    const bool up = step > 0;
    switch (edge)
    {
    case Edge::wrapBank:
        return up ? (slot + 1) % slots : (slot + slots - 1) % slots;
    case Edge::wrapSubBank:
    {
        const auto base = (slot / perSubBank) * perSubBank;
        const auto i = slot - base;
        return base + (up ? (i + 1) % perSubBank : (i + perSubBank - 1) % perSubBank);
    }
    case Edge::stop:
        if (up)
        {
            return std::min(slot + 1, slots - 1);
        }
        return slot == 0 ? 0 : slot - 1;
    }
    return slot;
}

std::size_t subBankSlot(std::size_t slot, std::size_t k) noexcept
{
    return (std::min(k, subBanks - 1) * perSubBank) + (slot % perSubBank);
}

std::optional<std::size_t> findByName(const Bank& bank, std::string_view name)
{
    const auto wanted = textOf(name);
    for (std::size_t s = 0; s < bank.presets.size(); ++s)
    {
        if (textOf(bank.presets[s].meta.name).equalsIgnoreCase(wanted))
        {
            return s;
        }
    }
    return std::nullopt;
}

std::vector<std::string> sorted(std::vector<std::string> names, Sort sort)
{
    switch (sort)
    {
    case Sort::bytes:
        std::ranges::stable_sort(names);
        break;
    case Sort::caseless:
        std::ranges::stable_sort(names, [](const std::string& a, const std::string& b)
                                 { return textOf(a).compareIgnoreCase(textOf(b)) < 0; });
        break;
    case Sort::natural:
        std::ranges::stable_sort(names, [](const std::string& a, const std::string& b)
                                 { return textOf(a).compareNatural(textOf(b)) < 0; });
        break;
    }
    return names;
}

FilesLoad loadFiles(const io::PresetLayout& layout, Bank& bank, std::size_t first, std::span<const std::string> files)
{
    FilesLoad out;
    std::size_t slot = first;
    for (const auto& f : files)
    {
        if (slot >= bank.presets.size())
        {
            ++out.dropped;
            continue;
        }
        auto loaded = io::decodePreset(layout, {f.data(), f.size()});
        if (!loaded.preset.has_value())
        {
            ++out.refused;
            ++slot;
            continue;
        }
        bank.presets[slot] = std::move(loaded.preset).value_or(io::Preset{});
        ++out.loaded;
        ++slot;
    }
    return out;
}

} // namespace anoesis::test::bank
