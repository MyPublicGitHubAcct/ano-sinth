// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "preset_file.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <iterator>
#include <limits>
#include <locale>
#include <map>
#include <sstream>
#include <utility>

namespace anoesis::interop
{

namespace
{

namespace names = preset_names;

juce::String presetText(std::string_view s)
{
    return juce::String::fromUTF8(s.data(), static_cast<int>(s.size()));
}

bool validUtf8(const char* data, std::size_t size)
{
    return juce::CharPointer_UTF8::isValidString(data, static_cast<int>(size));
}

/// A number's form: an optional sign, digits with at most one point (at
/// least one digit), and an optional exponent with its own sign and digits.
bool numberForm(std::string_view t) noexcept
{
    std::size_t i = 0;
    const auto sign = [&]
    {
        if (i < t.size() && (t[i] == '+' || t[i] == '-'))
        {
            ++i;
        }
    };
    const auto digits = [&]
    {
        std::size_t n = 0;
        while (i < t.size() && t[i] >= '0' && t[i] <= '9')
        {
            ++i;
            ++n;
        }
        return n;
    };
    sign();
    std::size_t mantissa = digits();
    if (i < t.size() && t[i] == '.')
    {
        ++i;
        mantissa += digits();
    }
    if (mantissa == 0)
    {
        return false;
    }
    if (i < t.size() && (t[i] == 'e' || t[i] == 'E'))
    {
        ++i;
        sign();
        if (digits() == 0)
        {
            return false;
        }
    }
    return i == t.size();
}

std::optional<std::size_t> keyIndex(std::span<const std::string> keys, std::string_view key)
{
    for (std::size_t k = 0; k < keys.size(); ++k)
    {
        if (keys[k] == key)
        {
            return k;
        }
    }
    return std::nullopt;
}

std::span<const std::string> keysOf(const PresetLayout& layout, std::size_t row)
{
    return row < layout.rowKeys.size() ? std::span<const std::string>{layout.rowKeys[row]}
                                       : std::span<const std::string>{};
}

/// A row's host value from its text: clamped to 0-1 and, for a stepped,
/// toggle or choice row, snapped to its steps; none for text that isn't a
/// finite float.
std::optional<float> rowValue(const ParameterSpec& row, std::string_view text)
{
    const auto v = readNumberText(text);
    if (!v.has_value())
    {
        return std::nullopt;
    }
    const float host = std::clamp(v.value_or(0.0f), 0.0f, 1.0f);
    if (row.kind == ParameterKind::continuous)
    {
        return host;
    }
    return normalise(row, denormalise(row, normalise(row, denormalise(row, host))));
}

} // namespace

std::string shortestNumberText(float v)
{
    const auto text = [v](int digits)
    {
        std::ostringstream s;
        s.imbue(std::locale::classic());
        s << std::setprecision(digits) << v;
        return s.str();
    };
    for (int digits = 1; digits < std::numeric_limits<float>::max_digits10; ++digits)
    {
        auto t = text(digits);
        const auto back = readNumberText(t);
        if (back.has_value() && std::bit_cast<std::uint32_t>(back.value_or(0.0f)) == std::bit_cast<std::uint32_t>(v))
        {
            return t;
        }
    }
    return text(std::numeric_limits<float>::max_digits10);
}

std::optional<float> readNumberText(std::string_view text)
{
    const auto t = presetText(text).trim();
    const auto plain = t.toStdString();
    if (!numberForm(plain))
    {
        return std::nullopt;
    }
    const double d = t.getDoubleValue();
    if (!std::isfinite(d) || std::abs(d) > static_cast<double>(std::numeric_limits<float>::max()))
    {
        return std::nullopt;
    }
    return static_cast<float>(d);
}

Patch presetDefaults(const PresetLayout& layout)
{
    Patch p;
    p.rows.reserve(layout.rows.size());
    for (const auto& row : layout.rows)
    {
        p.rows.push_back(normalise(row, row.defaultValue));
    }
    p.cells.assign(layout.cells.size(), 0.0f);
    return p;
}

SessionState presetDocument(const PresetLayout& layout, const Preset& preset)
{
    SessionState doc;
    doc.version = layout.format;
    auto& meta = doc.add(std::string{names::meta});
    meta.addText(std::string{names::name}, preset.meta.name);
    meta.addText(std::string{names::author}, preset.meta.author);
    meta.addText(std::string{names::category}, preset.meta.category);
    meta.addText(std::string{names::comment}, preset.meta.comment);
    meta.addText(std::string{names::build}, preset.meta.build);

    auto& rows = doc.add(std::string{names::rows});
    for (std::size_t r = 0; r < layout.rows.size(); ++r)
    {
        const auto& spec = layout.rows[r];
        const float host = r < preset.patch.rows.size() ? preset.patch.rows[r] : normalise(spec, spec.defaultValue);
        const auto keys = keysOf(layout, r);
        if (!keys.empty())
        {
            const auto entry = static_cast<std::size_t>(std::max(0.0f, denormalise(spec, host)));
            rows.addText(spec.id, keys[std::min(entry, keys.size() - 1)]);
            continue;
        }
        rows.addText(spec.id, shortestNumberText(host));
    }

    auto& menus = doc.add(std::string{names::menus});
    for (std::size_t c = 0; c < layout.cells.size(); ++c)
    {
        const auto& keys = layout.cells[c].keys;
        const float value = c < preset.patch.cells.size() ? preset.patch.cells[c] : 0.0f;
        const auto entry = static_cast<std::size_t>(std::max(0.0f, value));
        menus.addText(layout.cells[c].name, keys.empty() ? std::string{} : keys[std::min(entry, keys.size() - 1)]);
    }
    return doc;
}

std::string writePresetDocument(const SessionState& doc, std::string_view root)
{
    juce::XmlElement xml{presetText(root)};
    xml.setAttribute(presetText(names::format), doc.version);
    for (const auto& section : doc.sections)
    {
        auto* element = xml.createNewChildElement(presetText(section.name));
        for (const auto& e : section.entries)
        {
            const juce::Identifier name{presetText(e.name)};
            if (e.number.has_value())
            {
                element->setAttribute(name, e.number.value_or(0.0));
            }
            else
            {
                element->setAttribute(name, presetText(e.text));
            }
        }
    }
    juce::XmlElement::TextFormat format;
    // One attribute a line, so a changed value is a changed line; LF only.
    format.lineWrapLength = 0;
    format.newLineChars = "\n";
    return xml.toString(format).toStdString();
}

std::optional<SessionState> readPresetDocument(std::span<const char> bytes, std::string_view root)
{
    if (!validUtf8(bytes.data(), bytes.size()))
    {
        return std::nullopt;
    }
    const auto text = juce::String::fromUTF8(bytes.data(), static_cast<int>(bytes.size()));
    // JUCE 9.0.5 returns the root, without an error, from text that ends
    // inside its start tag (a file cut after `<root format="1"`): every row
    // would then load at its default. A whole file ends with its root's end
    // tag.
    if (!text.trimEnd().endsWith("</" + presetText(root) + ">"))
    {
        return std::nullopt;
    }
    // From text: no input source, so an external entity is never read.
    const auto xml = juce::parseXMLIfTagMatches(text, presetText(root));
    if (xml == nullptr || !xml->hasAttribute(presetText(names::format)))
    {
        return std::nullopt;
    }
    SessionState doc;
    doc.version = xml->getIntAttribute(presetText(names::format), 0);
    for (const auto* element : xml->getChildIterator())
    {
        if (element->isTextElement())
        {
            continue;
        }
        auto& section = doc.add(element->getTagName().toStdString());
        for (int i = 0; i < element->getNumAttributes(); ++i)
        {
            section.addText(element->getAttributeName(i).toStdString(), element->getAttributeValue(i).toStdString());
        }
    }
    return doc;
}

PresetLoad presetFromDocument(const PresetLayout& layout, SessionState doc, std::span<const PresetMigration> migrations)
{
    const auto refuse = [](std::string why)
    {
        PresetLoad refused;
        refused.report.error = std::move(why);
        return refused;
    };
    PresetLoad out;
    auto& report = out.report;
    if (doc.version < 1)
    {
        return refuse("no format version");
    }
    report.newer = doc.version > layout.format;

    std::vector<const PresetMigration*> steps;
    steps.reserve(migrations.size());
    for (const auto& m : migrations)
    {
        steps.push_back(&m);
    }
    std::ranges::stable_sort(steps, {}, &PresetMigration::to);
    for (const auto* m : steps)
    {
        if (m->to > doc.version && m->to <= layout.format && m->step)
        {
            m->step(doc);
            doc.version = m->to;
            ++report.migrated;
        }
    }

    Preset preset;
    preset.patch = presetDefaults(layout);
    for (const auto& section : doc.sections)
    {
        for (const auto& e : section.entries)
        {
            if (!validUtf8(e.name.data(), e.name.size()) || !validUtf8(e.text.data(), e.text.size()))
            {
                return refuse("text that isn't UTF-8");
            }
        }
    }

    if (const auto* meta = doc.find(names::meta))
    {
        const std::array<std::pair<std::string_view, std::string*>, 5> fields{
            std::pair{names::name, &preset.meta.name},         std::pair{names::author, &preset.meta.author},
            std::pair{names::category, &preset.meta.category}, std::pair{names::comment, &preset.meta.comment},
            std::pair{names::build, &preset.meta.build},
        };
        for (const auto& e : meta->entries)
        {
            // By index: a std::array's iterator is a pointer on one library
            // and a class on another.
            std::size_t f = 0;
            while (f < fields.size() && fields[f].first != e.name)
            {
                ++f;
            }
            if (f == fields.size())
            {
                ++report.unknown;
                continue;
            }
            *fields[f].second = e.text;
        }
    }

    std::map<std::string, std::size_t, std::less<>> byId;
    for (std::size_t r = 0; r < layout.rows.size(); ++r)
    {
        byId.emplace(layout.rows[r].id, r);
    }
    std::vector<std::uint8_t> seen(layout.rows.size(), 0);
    if (const auto* rows = doc.find(names::rows))
    {
        for (const auto& e : rows->entries)
        {
            const auto it = byId.find(e.name);
            if (it == byId.end())
            {
                ++report.unknown;
                continue;
            }
            const auto r = it->second;
            if (seen[r] != 0)
            {
                return refuse("a row twice: " + e.name);
            }
            seen[r] = 1;
            const auto text =
                e.number.has_value() ? shortestNumberText(static_cast<float>(e.number.value_or(0.0))) : e.text;
            const auto keys = keysOf(layout, r);
            if (!keys.empty())
            {
                const auto k = keyIndex(keys, text);
                if (k.has_value())
                {
                    preset.patch.rows[r] = normalise(layout.rows[r], static_cast<float>(k.value_or(0)));
                }
                else
                {
                    ++report.unknownKeys;
                }
                continue;
            }
            const auto v = rowValue(layout.rows[r], text);
            if (!v.has_value())
            {
                return refuse("a bad value: " + e.name);
            }
            preset.patch.rows[r] = v.value_or(0.0f);
        }
    }
    report.missing = static_cast<std::size_t>(std::ranges::count(seen, std::uint8_t{0}));

    if (const auto* menus = doc.find(names::menus))
    {
        std::vector<std::uint8_t> cellSeen(layout.cells.size(), 0);
        for (const auto& e : menus->entries)
        {
            const auto cell =
                std::ranges::find_if(layout.cells, [&e](const PresetCell& p) { return p.name == e.name; });
            if (cell == layout.cells.end())
            {
                ++report.unknown;
                continue;
            }
            const auto c = static_cast<std::size_t>(std::distance(layout.cells.begin(), cell));
            if (cellSeen[c] != 0)
            {
                return refuse("a menu twice: " + e.name);
            }
            cellSeen[c] = 1;
            const auto k = keyIndex(cell->keys, e.text);
            report.unknownKeys += k.has_value() ? 0U : 1U;
            preset.patch.cells[c] = static_cast<float>(k.value_or(0));
        }
    }
    for (const auto& section : doc.sections)
    {
        const bool known = section.name == names::meta || section.name == names::rows || section.name == names::menus;
        report.unknown += known ? 0 : 1;
    }
    out.preset = std::move(preset);
    return out;
}

SessionSection presetSection(const PresetLayout& layout, const Preset& preset)
{
    auto doc = presetDocument(layout, preset);
    const int format = doc.version;
    SessionSection section{.name = layout.root, .entries = {}, .children = std::move(doc.sections)};
    section.addText(std::string{names::format}, std::to_string(format));
    return section;
}

PresetLoad presetFromSection(const PresetLayout& layout, const SessionSection& section,
                             std::span<const PresetMigration> migrations)
{
    const auto format = section.text(names::format);
    if (section.name != layout.root || !format.has_value())
    {
        PresetLoad refused;
        refused.report.error = "not a preset";
        return refused;
    }
    // As readPresetDocument() reads the root's attribute.
    SessionState doc;
    doc.version = presetText(format.value_or("")).getIntValue();
    doc.sections.reserve(section.children.size());
    for (const auto& child : section.children)
    {
        // A document's sections hold entries only.
        doc.sections.push_back(SessionSection{.name = child.name, .entries = child.entries, .children = {}});
    }
    return presetFromDocument(layout, std::move(doc), migrations);
}

std::string encodePreset(const PresetLayout& layout, const Preset& preset)
{
    return writePresetDocument(presetDocument(layout, preset), layout.root);
}

PresetLoad decodePreset(const PresetLayout& layout, std::span<const char> bytes,
                        std::span<const PresetMigration> migrations)
{
    PresetLoad refused;
    if (bytes.empty() || bytes.size() > maxPresetBytes)
    {
        refused.report.error = bytes.empty() ? "empty" : "too large";
        return refused;
    }
    auto doc = readPresetDocument(bytes, layout.root);
    if (!doc.has_value())
    {
        refused.report.error = "not a preset";
        return refused;
    }
    return presetFromDocument(layout, std::move(doc).value_or(SessionState{}), migrations);
}

std::string safeFileName(std::string_view name, std::string_view fallback)
{
    // JUCE's characters removed; a control character (a tab, a newline)
    // separates words, so it becomes a space.
    const auto removed = presetText(name).removeCharacters("\"#@,;:<>*^|?\\/");
    juce::String s;
    for (auto p = removed.getCharPointer(); !p.isEmpty();)
    {
        const auto c = p.getAndAdvance();
        s += (c >= 0x20 && c != 0x7F) ? juce::String::charToString(c) : juce::String{" "};
    }
    s = s.trim();
    while (s.startsWithChar('.'))
    {
        s = s.substring(1).trimStart();
    }
    while (s.endsWithChar('.') || s.endsWithChar(' '))
    {
        s = s.dropLastCharacters(1);
    }
    // Windows' reserved device names, with or without an extension.
    static constexpr std::array<const char*, 22> reserved{
        "CON",  "PRN",  "AUX",  "NUL",  "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7",
        "COM8", "COM9", "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9",
    };
    const auto base = s.upToFirstOccurrenceOf(".", false, false).trimEnd();
    if (std::ranges::any_of(reserved, [&base](const char* r) { return base.equalsIgnoreCase(r); }))
    {
        s = "_" + s;
    }
    // At most 100 bytes of UTF-8, cut at a character's start: room for an
    // extension and " (2)" under every file system's 255.
    constexpr std::size_t maxBytes = 100;
    auto out = s.toStdString();
    if (out.size() > maxBytes)
    {
        std::size_t cut = maxBytes;
        while (cut > 0 && (static_cast<unsigned char>(out[cut]) & 0xC0U) == 0x80U)
        {
            --cut;
        }
        out.resize(cut);
        out = presetText(out).trimEnd().toStdString();
        while (!out.empty() && (out.back() == '.' || out.back() == ' '))
        {
            out.pop_back();
        }
    }
    return out.empty() ? std::string{fallback} : out;
}

} // namespace anoesis::interop
