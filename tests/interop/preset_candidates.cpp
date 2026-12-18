// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "preset_candidates.hpp"

#include <anoesis/test/uniform.hpp>

#include <juce_core/juce_core.h>
#include <juce_data_structures/juce_data_structures.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <limits>
#include <locale>
#include <map>
#include <random>
#include <sstream>
#include <utility>

namespace anoesis::test::preset
{

namespace
{

namespace io = anoesis::interop;

juce::String juceText(std::string_view s)
{
    return juce::String::fromUTF8(s.data(), static_cast<int>(s.size()));
}

bool validUtf8(std::span<const char> bytes)
{
    return juce::CharPointer_UTF8::isValidString(bytes.data(), static_cast<int>(bytes.size()));
}

/// Every row's value in its own range, read from a patch.
class PatchValues final : public io::RowValues
{
public:
    PatchValues(const Layout& l, const io::Patch& p) : layout(&l), patch(&p) {}

    [[nodiscard]] float rowValue(std::size_t row) const noexcept override
    {
        return io::valueAt(layout->rows[row], patch->rows[row]);
    }

private:
    const Layout* layout;
    const io::Patch* patch;
};

bool keyedRow(const Layout& layout, std::size_t r, MenuRows menus)
{
    return menus == MenuRows::key && !layout.rowKeys[r].empty();
}

std::size_t entryOf(const io::ParameterSpec& row, float host)
{
    return static_cast<std::size_t>(std::max(0.0f, io::denormalise(row, host)));
}

/// A stepped, toggle or choice row's value snapped to its steps, as a host
/// value.
float snapped(const io::ParameterSpec& row, float value)
{
    return io::normalise(row, io::denormalise(row, io::normalise(row, value)));
}

// --- XML -------------------------------------------------------------------

std::string writeXml(const Document& doc, std::string_view root)
{
    juce::XmlElement xml{juceText(root)};
    xml.setAttribute("format", doc.version);
    for (const auto& section : doc.sections)
    {
        auto* element = xml.createNewChildElement(juceText(section.name));
        for (const auto& e : section.entries)
        {
            const juce::Identifier name{juceText(e.name)};
            if (e.number.has_value())
            {
                element->setAttribute(name, e.number.value_or(0.0));
            }
            else
            {
                element->setAttribute(name, juceText(e.text));
            }
        }
    }
    juce::XmlElement::TextFormat format;
    // One attribute a line, so a changed value is a changed line; LF only.
    format.lineWrapLength = 0;
    format.newLineChars = "\n";
    return xml.toString(format).toStdString();
}

std::optional<Document> readXml(std::span<const char> bytes, std::string_view root)
{
    if (!validUtf8(bytes))
    {
        return std::nullopt;
    }
    const auto text = juce::String::fromUTF8(bytes.data(), static_cast<int>(bytes.size()));
    // The built decoder's check (preset_file.cpp): JUCE reads text cut inside
    // the root's start tag as an empty root. Stage 1's draws never cut there;
    // the portable draws of M1.12 task 3 did.
    if (!text.trimEnd().endsWith("</" + juceText(root) + ">"))
    {
        return std::nullopt;
    }
    const auto xml = juce::parseXMLIfTagMatches(text, juceText(root));
    if (xml == nullptr || !xml->hasAttribute("format"))
    {
        return std::nullopt;
    }
    Document doc;
    doc.version = xml->getIntAttribute("format", 0);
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

// --- JSON ------------------------------------------------------------------

constexpr std::string_view jsonType = "type";
constexpr std::string_view formatName = "format";

std::string writeJson(const Document& doc, std::string_view root)
{
    const auto top = juce::DynamicObject::Ptr{new juce::DynamicObject};
    top->setProperty(juce::Identifier{juceText(jsonType)}, juceText(root));
    top->setProperty(juce::Identifier{juceText(formatName)}, doc.version);
    for (const auto& section : doc.sections)
    {
        const auto object = juce::DynamicObject::Ptr{new juce::DynamicObject};
        for (const auto& e : section.entries)
        {
            const juce::Identifier name{juceText(e.name)};
            if (e.number.has_value())
            {
                object->setProperty(name, e.number.value_or(0.0));
            }
            else
            {
                object->setProperty(name, juceText(e.text));
            }
        }
        top->setProperty(juce::Identifier{juceText(section.name)}, juce::var{object.get()});
    }
    // JUCE writes CRLF; LF as the XML candidate.
    return juce::JSON::toString(juce::var{top.get()}).replace("\r\n", "\n").toStdString();
}

std::optional<Document> readJson(std::span<const char> bytes, std::string_view root)
{
    if (!validUtf8(bytes))
    {
        return std::nullopt;
    }
    juce::var parsed;
    if (juce::JSON::parse(juce::String::fromUTF8(bytes.data(), static_cast<int>(bytes.size())), parsed).failed())
    {
        return std::nullopt;
    }
    const auto* top = parsed.getDynamicObject();
    if (top == nullptr || top->getProperty(juce::Identifier{juceText(jsonType)}).toString() != juceText(root))
    {
        return std::nullopt;
    }
    const auto format = top->getProperty(juce::Identifier{juceText(formatName)});
    if (!format.isInt() && !format.isInt64() && !format.isDouble())
    {
        return std::nullopt;
    }
    Document doc;
    doc.version = static_cast<int>(format);
    for (const auto& [name, value] : top->getProperties())
    {
        const auto* object = value.getDynamicObject();
        if (object == nullptr)
        {
            continue;
        }
        auto& section = doc.add(name.toString().toStdString());
        for (const auto& [entry, v] : object->getProperties())
        {
            if (v.isDouble() || v.isInt() || v.isInt64())
            {
                section.addNumber(entry.toString().toStdString(), static_cast<double>(v));
            }
            else if (v.isString())
            {
                section.addText(entry.toString().toStdString(), v.toString().toStdString());
            }
            else
            {
                // An array, an object, a bool or null: no value.
                section.addText(entry.toString().toStdString(), "\x01");
            }
        }
    }
    return doc;
}

// --- Binary (ValueTree) ----------------------------------------------------

std::string writeBinary(const Document& doc, std::string_view root)
{
    juce::ValueTree tree{juce::Identifier{juceText(root)}};
    tree.setProperty("format", doc.version, nullptr);
    for (const auto& section : doc.sections)
    {
        juce::ValueTree child{juce::Identifier{juceText(section.name)}};
        for (const auto& e : section.entries)
        {
            const juce::Identifier name{juceText(e.name)};
            if (e.number.has_value())
            {
                child.setProperty(name, e.number.value_or(0.0), nullptr);
            }
            else
            {
                child.setProperty(name, juceText(e.text), nullptr);
            }
        }
        tree.appendChild(child, nullptr);
    }
    juce::MemoryOutputStream out;
    tree.writeToStream(out);
    return {static_cast<const char*>(out.getData()), out.getDataSize()};
}

std::optional<Document> readBinary(std::span<const char> bytes, std::string_view root)
{
    const auto tree = juce::ValueTree::readFromData(bytes.data(), bytes.size());
    if (!tree.isValid() || tree.getType().toString() != juceText(root) || !tree.hasProperty("format"))
    {
        return std::nullopt;
    }
    Document doc;
    doc.version = static_cast<int>(tree.getProperty("format"));
    for (const auto& child : tree)
    {
        auto& section = doc.add(child.getType().toString().toStdString());
        for (int i = 0; i < child.getNumProperties(); ++i)
        {
            const auto name = child.getPropertyName(i);
            const auto& v = child.getProperty(name);
            if (v.isDouble() || v.isInt() || v.isInt64())
            {
                section.addNumber(name.toString().toStdString(), static_cast<double>(v));
            }
            else
            {
                section.addText(name.toString().toStdString(), v.toString().toStdString());
            }
        }
    }
    return doc;
}

// --- Positional ------------------------------------------------------------

constexpr std::array<char, 4> positionalMagic{'T', 'P', 'R', 'S'};

void putU32(std::string& out, std::uint32_t v)
{
    for (int i = 0; i < 4; ++i)
    {
        out.push_back(static_cast<char>((v >> (8U * static_cast<unsigned>(i))) & 0xFFU));
    }
}

std::uint32_t getU32(std::span<const char> bytes, std::size_t at)
{
    std::uint32_t v = 0;
    for (std::size_t i = 0; i < 4; ++i)
    {
        v |= static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[at + i])) << (8U * i);
    }
    return v;
}

std::string writePositional(const Layout& layout, const Document& doc)
{
    std::string out{positionalMagic.begin(), positionalMagic.end()};
    putU32(out, static_cast<std::uint32_t>(doc.version));
    std::string name;
    if (const auto* meta = doc.find(metaSection))
    {
        name = std::string{meta->text("name").value_or("")};
    }
    putU32(out, static_cast<std::uint32_t>(name.size()));
    out += name;
    const auto* rows = doc.find(rowsSection);
    putU32(out, static_cast<std::uint32_t>(layout.rows.size()));
    for (const auto& row : layout.rows)
    {
        const auto v = rows != nullptr ? static_cast<float>(rows->number(row.id).value_or(0.0)) : 0.0f;
        putU32(out, std::bit_cast<std::uint32_t>(v));
    }
    const auto* menus = doc.find(menusSection);
    putU32(out, static_cast<std::uint32_t>(layout.cells.size()));
    for (const auto& cell : layout.cells)
    {
        std::uint32_t entry = 0;
        const auto key = menus != nullptr ? menus->text(cell.name) : std::nullopt;
        for (std::size_t k = 0; k < cell.keys.size() && key.has_value(); ++k)
        {
            if (cell.keys[k] == key.value_or(""))
            {
                entry = static_cast<std::uint32_t>(k);
            }
        }
        putU32(out, std::bit_cast<std::uint32_t>(static_cast<float>(entry)));
    }
    return out;
}

/// The positions named by this build's layout: a file of another layout is
/// read as if it were this one's, so long as its counts fit.
std::optional<Document> readPositional(const Layout& layout, std::span<const char> bytes)
{
    std::size_t at = 0;
    const auto need = [&](std::size_t n)
    {
        return bytes.size() - at >= n;
    };
    if (!need(12) || !std::equal(positionalMagic.begin(), positionalMagic.end(), bytes.begin()))
    {
        return std::nullopt;
    }
    at = 4;
    Document doc;
    doc.version = static_cast<int>(getU32(bytes, at));
    at += 4;
    const auto nameLength = getU32(bytes, at);
    at += 4;
    if (!need(nameLength))
    {
        return std::nullopt;
    }
    const std::span<const char> name = bytes.subspan(at, nameLength);
    if (!validUtf8(name))
    {
        return std::nullopt;
    }
    doc.add(std::string{metaSection}).addText("name", std::string{name.begin(), name.end()});
    at += nameLength;
    if (!need(4))
    {
        return std::nullopt;
    }
    const auto rowCount = getU32(bytes, at);
    at += 4;
    if (rowCount > layout.rows.size() || !need((std::size_t{rowCount} * 4U) + 4U))
    {
        return std::nullopt;
    }
    auto& rows = doc.add(std::string{rowsSection});
    for (std::uint32_t r = 0; r < rowCount; ++r)
    {
        rows.addNumber(layout.rows[r].id, static_cast<double>(std::bit_cast<float>(getU32(bytes, at))));
        at += 4;
    }
    const auto cellCount = getU32(bytes, at);
    at += 4;
    if (cellCount > layout.cells.size() || bytes.size() - at != std::size_t{cellCount} * 4U)
    {
        return std::nullopt;
    }
    auto& menus = doc.add(std::string{menusSection});
    for (std::uint32_t c = 0; c < cellCount; ++c)
    {
        const auto v = std::bit_cast<float>(getU32(bytes, at));
        at += 4;
        const auto& keys = layout.cells[c].keys;
        const bool inRange = std::isfinite(v) && v >= 0.0f && v < static_cast<float>(keys.size());
        menus.addText(layout.cells[c].name, inRange ? keys[static_cast<std::size_t>(v)] : std::string{"\x01"});
    }
    return doc;
}

std::optional<float> finiteNumber(const io::SessionSection& section, std::string_view name)
{
    const auto v = section.number(name);
    if (!v.has_value() || !std::isfinite(v.value_or(0.0)) ||
        std::abs(v.value_or(0.0)) > static_cast<double>(std::numeric_limits<float>::max()))
    {
        return std::nullopt;
    }
    return static_cast<float>(v.value_or(0.0));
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

/// A row's host value from its entry, or none for a bad value.
std::optional<float> rowFromEntry(const Layout& layout, std::size_t r, const io::SessionSection& section,
                                  std::string_view name, const Settings& settings, const io::RowValues& values)
{
    const auto& spec = layout.rows[r];
    switch (settings.units)
    {
    case Units::host:
    case Units::both:
    {
        const auto v = finiteNumber(section, name);
        if (!v.has_value())
        {
            return std::nullopt;
        }
        const float host = std::clamp(v.value_or(0.0f), 0.0f, 1.0f);
        return spec.kind == io::ParameterKind::continuous ? host : snapped(spec, io::denormalise(spec, host));
    }
    case Units::row:
    {
        const auto v = finiteNumber(section, name);
        if (!v.has_value())
        {
            return std::nullopt;
        }
        return spec.kind == io::ParameterKind::continuous ? io::normalise(spec, v.value_or(0.0f))
                                                          : snapped(spec, v.value_or(0.0f));
    }
    case Units::shown:
    {
        const auto t = section.text(name);
        if (!t.has_value())
        {
            return std::nullopt;
        }
        const auto v = parseOf(spec, t.value_or(""), values);
        if (!v.has_value() || !std::isfinite(v.value_or(0.0f)))
        {
            return std::nullopt;
        }
        return spec.kind == io::ParameterKind::continuous ? io::normalise(spec, v.value_or(0.0f))
                                                          : snapped(spec, v.value_or(0.0f));
    }
    }
    return std::nullopt;
}

} // namespace

// ---------------------------------------------------------------------------

std::string textOf(const io::ParameterSpec& row, float value, const io::RowValues& rows)
{
    if (row.text)
    {
        return row.text(value, rows);
    }
    switch (row.kind)
    {
    case io::ParameterKind::toggle:
        return value > 0.5f ? "On" : "Off";
    case io::ParameterKind::choice:
    {
        const auto entry = static_cast<std::size_t>(std::max(0.0f, value));
        return entry < row.labels.size() ? row.labels[entry] : std::to_string(entry);
    }
    case io::ParameterKind::continuous:
    case io::ParameterKind::stepped:
        break;
    }
    return juce::String{value, 2}.toStdString();
}

std::optional<float> parseOf(const io::ParameterSpec& row, std::string_view text, const io::RowValues& rows)
{
    const auto t = juceText(text).trim();
    if (row.parse)
    {
        return row.parse(t.toStdString(), rows);
    }
    switch (row.kind)
    {
    case io::ParameterKind::toggle:
        if (t.equalsIgnoreCase("on"))
        {
            return 1.0f;
        }
        if (t.equalsIgnoreCase("off"))
        {
            return 0.0f;
        }
        return std::nullopt;
    case io::ParameterKind::choice:
        for (std::size_t i = 0; i < row.labels.size(); ++i)
        {
            if (t.equalsIgnoreCase(juceText(row.labels[i])))
            {
                return static_cast<float>(i);
            }
        }
        if (t.containsOnly("0123456789") && t.isNotEmpty())
        {
            return static_cast<float>(t.getIntValue());
        }
        return std::nullopt;
    case io::ParameterKind::continuous:
    case io::ParameterKind::stepped:
        break;
    }
    if (t.isEmpty() || !t.containsOnly("0123456789+-.eE"))
    {
        return std::nullopt;
    }
    return t.getFloatValue();
}

std::optional<float> readNumber(std::string_view text)
{
    const auto t = juceText(text).trim();
    if (t.isEmpty() || !t.containsOnly("0123456789+-.eE") || !t.containsAnyOf("0123456789"))
    {
        return std::nullopt;
    }
    return static_cast<float>(t.getDoubleValue());
}

std::string shortestText(float v)
{
    for (int digits = 1; digits <= std::numeric_limits<float>::max_digits10; ++digits)
    {
        std::ostringstream s;
        s.imbue(std::locale::classic());
        s << std::setprecision(digits) << v;
        const auto back = readNumber(s.str());
        if (back.has_value() && std::bit_cast<std::uint32_t>(back.value_or(0.0f)) == std::bit_cast<std::uint32_t>(v))
        {
            return s.str();
        }
    }
    std::ostringstream s;
    s.imbue(std::locale::classic());
    s << std::setprecision(std::numeric_limits<float>::max_digits10) << v;
    return s.str();
}

Document toDocument(const Layout& layout, const Preset& preset, const Settings& settings)
{
    const auto addNumber = [&settings](io::SessionSection& section, const std::string& name, float v)
    {
        if (settings.numbers == Numbers::shortest)
        {
            section.addText(name, shortestText(v));
        }
        else
        {
            section.addNumber(name, static_cast<double>(v));
        }
    };
    Document doc;
    doc.version = layout.format;
    auto& meta = doc.add(std::string{metaSection});
    meta.addText("name", preset.meta.name);
    meta.addText("author", preset.meta.author);
    meta.addText("category", preset.meta.category);
    meta.addText("comment", preset.meta.comment);
    meta.addText("build", preset.meta.build);

    const PatchValues values{layout, preset.patch};
    auto& rows = doc.add(std::string{rowsSection});
    for (std::size_t r = 0; r < layout.rows.size(); ++r)
    {
        const auto& spec = layout.rows[r];
        const float host = preset.patch.rows[r];
        if (keyedRow(layout, r, settings.menus))
        {
            const auto& keys = layout.rowKeys[r];
            rows.addText(spec.id, keys[std::min(entryOf(spec, host), keys.size() - 1)]);
            continue;
        }
        switch (settings.units)
        {
        case Units::host:
        case Units::both:
            addNumber(rows, spec.id, host);
            break;
        case Units::row:
            addNumber(rows, spec.id, io::valueAt(spec, host));
            break;
        case Units::shown:
            rows.addText(spec.id, textOf(spec, io::valueAt(spec, host), values));
            break;
        }
    }

    auto& menus = doc.add(std::string{menusSection});
    for (std::size_t c = 0; c < layout.cells.size(); ++c)
    {
        const auto& keys = layout.cells[c].keys;
        const auto entry = static_cast<std::size_t>(std::max(0.0f, preset.patch.cells[c]));
        menus.addText(layout.cells[c].name, keys[std::min(entry, keys.size() - 1)]);
    }

    if (settings.units == Units::both)
    {
        auto& shown = doc.add(std::string{shownSection});
        for (std::size_t r = 0; r < layout.rows.size(); ++r)
        {
            const auto& spec = layout.rows[r];
            shown.addText(spec.id, textOf(spec, io::valueAt(spec, preset.patch.rows[r]), values));
        }
    }
    return doc;
}

std::string write(const Layout& layout, const Document& doc, Encoding encoding)
{
    switch (encoding)
    {
    case Encoding::xml:
        return writeXml(doc, layout.root);
    case Encoding::json:
        return writeJson(doc, layout.root);
    case Encoding::binary:
        return writeBinary(doc, layout.root);
    case Encoding::positional:
        return writePositional(layout, doc);
    }
    return {};
}

std::optional<Document> read(const Layout& layout, std::span<const char> bytes, Encoding encoding)
{
    switch (encoding)
    {
    case Encoding::xml:
        return readXml(bytes, layout.root);
    case Encoding::json:
        return readJson(bytes, layout.root);
    case Encoding::binary:
        return readBinary(bytes, layout.root);
    case Encoding::positional:
        return readPositional(layout, bytes);
    }
    return std::nullopt;
}

Loaded fromDocument(const Layout& layout, Document doc, const Settings& settings, std::span<const Migration> migrations)
{
    Loaded out;
    auto& report = out.report;
    const auto refuse = [&](std::string why)
    {
        report.error = std::move(why);
        return out;
    };
    if (doc.version < 1)
    {
        return refuse("no format version");
    }
    if (doc.version > layout.format)
    {
        if (settings.newer == Newer::refuse)
        {
            return refuse("a newer format");
        }
        report.newer = true;
    }
    std::vector<const Migration*> steps;
    steps.reserve(migrations.size());
    for (const auto& m : migrations)
    {
        steps.push_back(&m);
    }
    std::ranges::sort(steps, {}, &Migration::to);
    for (const auto* m : steps)
    {
        if (m->to > doc.version && m->to <= layout.format)
        {
            m->step(doc);
            doc.version = m->to;
            ++report.migrated;
        }
    }

    Preset preset;
    preset.patch = defaults(layout);
    if (const auto* meta = doc.find(metaSection))
    {
        for (const auto& e : meta->entries)
        {
            if (!juce::CharPointer_UTF8::isValidString(e.text.c_str(), static_cast<int>(e.text.size())))
            {
                return refuse("text that isn't UTF-8");
            }
            if (e.name == "name")
            {
                preset.meta.name = e.text;
            }
            else if (e.name == "author")
            {
                preset.meta.author = e.text;
            }
            else if (e.name == "category")
            {
                preset.meta.category = e.text;
            }
            else if (e.name == "comment")
            {
                preset.meta.comment = e.text;
            }
            else if (e.name == "build")
            {
                preset.meta.build = e.text;
            }
            else
            {
                ++report.unknown;
            }
        }
    }

    std::map<std::string, std::size_t, std::less<>> byId;
    for (std::size_t r = 0; r < layout.rows.size(); ++r)
    {
        byId.emplace(layout.rows[r].id, r);
    }
    std::vector<std::uint8_t> seen(layout.rows.size(), 0);
    if (const auto* rows = doc.find(rowsSection))
    {
        // The panel's text of a synced row reads another row (Sync): two
        // passes, the second reading the first's values.
        const int passes = settings.units == Units::shown ? 2 : 1;
        for (int pass = 0; pass < passes; ++pass)
        {
            const io::Patch before = preset.patch;
            const PatchValues values{layout, before};
            std::ranges::fill(seen, std::uint8_t{0});
            for (const auto& e : rows->entries)
            {
                const auto it = byId.find(e.name);
                if (it == byId.end())
                {
                    report.unknown += pass == 0 ? 1 : 0;
                    continue;
                }
                const auto r = it->second;
                if (seen[r] != 0)
                {
                    return refuse("a row twice: " + e.name);
                }
                seen[r] = 1;
                if (keyedRow(layout, r, settings.menus))
                {
                    const auto t = rows->text(e.name);
                    const auto k = keyIndex(layout.rowKeys[r], t.value_or(""));
                    if (k.has_value())
                    {
                        preset.patch.rows[r] = io::normalise(layout.rows[r], static_cast<float>(k.value_or(0)));
                    }
                    else
                    {
                        report.unknownKeys += pass == 0 ? 1 : 0;
                    }
                    continue;
                }
                const auto v = rowFromEntry(layout, r, *rows, e.name, settings, values);
                if (v.has_value())
                {
                    preset.patch.rows[r] = v.value_or(0.0f);
                    continue;
                }
                if (settings.bad == BadValue::reject)
                {
                    return refuse("a bad value: " + e.name);
                }
                report.badValues += pass == 0 ? 1 : 0;
            }
        }
    }
    report.missing = static_cast<std::size_t>(std::ranges::count(seen, std::uint8_t{0}));

    if (const auto* menus = doc.find(menusSection))
    {
        std::vector<std::uint8_t> cellSeen(layout.cells.size(), 0);
        for (const auto& e : menus->entries)
        {
            bool known = false;
            for (std::size_t c = 0; c < layout.cells.size() && !known; ++c)
            {
                if (layout.cells[c].name != e.name)
                {
                    continue;
                }
                known = true;
                if (cellSeen[c] != 0)
                {
                    return refuse("a menu twice: " + e.name);
                }
                cellSeen[c] = 1;
                const auto k = keyIndex(layout.cells[c].keys, e.text);
                report.unknownKeys += k.has_value() ? 0U : 1U;
                preset.patch.cells[c] = static_cast<float>(k.value_or(0));
            }
            report.unknown += known ? 0 : 1;
        }
    }
    for (const auto& section : doc.sections)
    {
        const bool known = section.name == metaSection || section.name == rowsSection || section.name == menusSection ||
                           section.name == shownSection;
        report.unknown += known ? 0 : 1;
    }
    out.preset = std::move(preset);
    return out;
}

std::string encode(const Layout& layout, const Preset& preset, const Settings& settings)
{
    return write(layout, toDocument(layout, preset, settings), settings.encoding);
}

Loaded decode(const Layout& layout, std::span<const char> bytes, const Settings& settings,
              std::span<const Migration> migrations)
{
    if (bytes.empty() || bytes.size() > settings.maxBytes)
    {
        Loaded refused;
        refused.report.error = bytes.empty() ? "empty" : "too large";
        return refused;
    }
    auto doc = read(layout, bytes, settings.encoding);
    if (!doc.has_value())
    {
        Loaded refused;
        refused.report.error = "not a preset";
        return refused;
    }
    return fromDocument(layout, std::move(doc).value_or(Document{}), settings, migrations);
}

io::Patch defaults(const Layout& layout)
{
    io::Patch p;
    p.rows.reserve(layout.rows.size());
    for (const auto& row : layout.rows)
    {
        p.rows.push_back(io::normalise(row, row.defaultValue));
    }
    p.cells.assign(layout.cells.size(), 0.0f);
    return p;
}

io::Patch randomPatch(const Layout& layout, std::uint64_t seed)
{
    std::mt19937_64 rng{seed};
    const anoesis::test::UniformReal<float> unit{.a = 0.0f, .b = 1.0f};
    io::Patch p;
    p.rows.reserve(layout.rows.size());
    for (std::size_t r = 0; r < layout.rows.size(); ++r)
    {
        const auto& row = layout.rows[r];
        if (row.kind == io::ParameterKind::continuous)
        {
            p.rows.push_back(unit(rng));
            continue;
        }
        if (row.kind == io::ParameterKind::choice)
        {
            // One of the real entries, as a preset stores it.
            const auto real = std::max<std::size_t>(
                {std::size_t{1}, row.labels.size(), layout.rowKeys.empty() ? 0 : layout.rowKeys[r].size()});
            const anoesis::test::UniformInt<std::size_t> entry{.a = 0, .b = real - 1};
            p.rows.push_back(io::normalise(row, static_cast<float>(entry(rng))));
            continue;
        }
        p.rows.push_back(snapped(row, io::denormalise(row, unit(rng))));
    }
    p.cells.reserve(layout.cells.size());
    for (const auto& cell : layout.cells)
    {
        const anoesis::test::UniformInt<std::size_t> entry{.a = 0, .b = cell.keys.size() - 1};
        p.cells.push_back(static_cast<float>(entry(rng)));
    }
    return p;
}

std::size_t diffLines(std::string_view a, std::string_view b)
{
    const auto split = [](std::string_view s)
    {
        std::vector<std::string_view> lines;
        std::size_t start = 0;
        while (start <= s.size())
        {
            const auto end = s.find('\n', start);
            if (end == std::string_view::npos)
            {
                if (start < s.size())
                {
                    lines.push_back(s.substr(start));
                }
                break;
            }
            lines.push_back(s.substr(start, end - start));
            start = end + 1;
        }
        return lines;
    };
    const auto x = split(a);
    const auto y = split(b);
    std::vector<std::size_t> previous(y.size() + 1, 0);
    std::vector<std::size_t> current(y.size() + 1, 0);
    for (std::size_t i = 1; i <= x.size(); ++i)
    {
        for (std::size_t j = 1; j <= y.size(); ++j)
        {
            current[j] = x[i - 1] == y[j - 1] ? previous[j - 1] + 1 : std::max(previous[j], current[j - 1]);
        }
        std::swap(previous, current);
    }
    const auto common = previous[y.size()];
    return (x.size() - common) + (y.size() - common);
}

std::string juceFileName(std::string_view name)
{
    return juce::File::createLegalFileName(juceText(name)).toStdString();
}

std::string safeFileName(std::string_view name, std::string_view fallback)
{
    // JUCE's characters removed; the control characters spaces.
    auto s = juceText(name).removeCharacters("\"#@,;:<>*^|?\\/");
    juce::String kept;
    for (auto p = s.getCharPointer(); !p.isEmpty();)
    {
        const auto c = p.getAndAdvance();
        // A control character (a tab, a newline) separates words: a space.
        kept += (c >= 0x20 && c != 0x7F) ? juce::String::charToString(c) : juce::String{" "};
    }
    s = kept.trim();
    while (s.startsWithChar('.'))
    {
        s = s.substring(1).trimStart();
    }
    while (s.endsWithChar('.') || s.endsWithChar(' '))
    {
        s = s.dropLastCharacters(1);
    }
    // Windows' reserved device names, with or without an extension.
    static const std::array<const char*, 22> reserved{
        "CON",  "PRN",  "AUX",  "NUL",  "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7",
        "COM8", "COM9", "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9",
    };
    const auto base = s.upToFirstOccurrenceOf(".", false, false).trimEnd();
    for (const auto* r : reserved)
    {
        if (base.equalsIgnoreCase(r))
        {
            s = "_" + s;
            break;
        }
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
        out = juceText(out).trimEnd().toStdString();
        while (!out.empty() && (out.back() == '.' || out.back() == ' '))
        {
            out.pop_back();
        }
    }
    return out.empty() ? std::string{fallback} : out;
}

// ---------------------------------------------------------------------------
// The toy table.

double toyCutoffHz(int version, double host)
{
    return version >= 2 ? 10.0 * std::pow(2000.0, host) : 20.0 * std::pow(1000.0, host);
}

namespace
{

io::ParameterSpec toyRow(std::string id, io::ParameterKind kind, float lo, float hi, float def, int steps = 0)
{
    io::ParameterSpec s;
    s.id = std::move(id);
    s.name = s.id;
    s.kind = kind;
    s.minimum = lo;
    s.maximum = hi;
    s.defaultValue = def;
    s.steps = steps;
    return s;
}

io::ParameterSpec toyCutoff(int version)
{
    auto s = toyRow("filter.cutoff", io::ParameterKind::continuous, 0.0f, 1.0f, 0.5f);
    s.text = [version](float v, const io::RowValues&)
    {
        return juce::String{toyCutoffHz(version, static_cast<double>(v)), 2}.toStdString() + " Hz";
    };
    s.parse = [version](std::string_view t, const io::RowValues&) -> std::optional<float>
    {
        const auto hz = juceText(t).upToFirstOccurrenceOf("Hz", false, true).trim();
        if (hz.isEmpty() || !hz.containsOnly("0123456789.eE+-"))
        {
            return std::nullopt;
        }
        const double base = version >= 2 ? 10.0 : 20.0;
        const double ratio = version >= 2 ? 2000.0 : 1000.0;
        return static_cast<float>(std::log(hz.getDoubleValue() / base) / std::log(ratio));
    };
    return s;
}

} // namespace

Layout toyLayout(int version)
{
    const bool v2 = version >= 2;
    Layout l;
    l.root = "toy_preset";
    l.format = v2 ? 2 : 1;
    const auto add = [&](io::ParameterSpec s, std::vector<std::string> keys = {})
    {
        l.rows.push_back(std::move(s));
        l.rowKeys.push_back(std::move(keys));
    };
    add(toyRow(v2 ? "osc.volume" : "osc.level", io::ParameterKind::continuous, 0.0f, 10.0f, 8.0f));
    if (v2)
    {
        add(toyRow("osc.detune", io::ParameterKind::continuous, 0.0f, 10.0f, 0.0f));
    }
    const float octave = v2 ? 3.0f : 2.0f;
    add(toyRow("osc.octave", io::ParameterKind::stepped, -octave, octave, 0.0f, (2 * static_cast<int>(octave)) + 1));
    {
        const int cap = v2 ? 16 : 8;
        auto wave = toyRow("osc.wave", io::ParameterKind::choice, 0.0f, static_cast<float>(cap - 1), 1.0f, cap);
        wave.labels = {"Sine", "Saw", "Square"};
        std::vector<std::string> keys{"sine", "saw", "square"};
        if (v2)
        {
            wave.labels.emplace_back("Noise");
            keys.emplace_back("noise");
        }
        add(std::move(wave), std::move(keys));
    }
    add(toyCutoff(version));
    add(toyRow("filter.on", io::ParameterKind::toggle, 0.0f, 1.0f, 1.0f));
    {
        auto mix = toyRow("fx.mix", io::ParameterKind::continuous, 0.0f, 100.0f, 25.0f);
        mix.text = [](float v, const io::RowValues&)
        {
            return juce::String{v, 2}.toStdString() + " %";
        };
        mix.parse = [](std::string_view t, const io::RowValues&) -> std::optional<float>
        {
            const auto n = juceText(t).upToFirstOccurrenceOf("%", false, true).trim();
            if (n.isEmpty() || !n.containsOnly("0123456789.-+"))
            {
                return std::nullopt;
            }
            return n.getFloatValue();
        };
        add(std::move(mix));
    }
    add(toyRow("amp.gain", io::ParameterKind::continuous, 0.0f, 15.0f, 10.0f));
    add(toyRow("env.a.attack", io::ParameterKind::continuous, 0.0f, 10.0f, 0.0f));
    add(toyRow("env.b.attack", io::ParameterKind::continuous, 0.0f, 10.0f, 0.0f));

    std::vector<std::string> destinations{"none", "pitch", "cutoff"};
    if (v2)
    {
        destinations.emplace_back("level");
    }
    l.cells = {
        CellSpec{.name = "mod.destination", .keys = std::move(destinations)},
        CellSpec{.name = "mod.source", .keys = {"none", "velocity", "lfo"}},
        CellSpec{.name = "env.link", .keys = {"off", "on"}},
    };
    return l;
}

std::vector<Migration> toyMigrations(Units units, MenuRows menus)
{
    const bool hostUnits = units == Units::host || units == Units::both;
    const bool lawInUnits = units != Units::shown;
    const auto step = [=](Document& doc)
    {
        for (auto& section : doc.sections)
        {
            if (section.name != rowsSection && section.name != shownSection)
            {
                continue;
            }
            for (auto& e : section.entries)
            {
                if (e.name == "osc.level")
                {
                    e.name = "osc.volume";
                }
            }
            if (section.name != rowsSection)
            {
                continue;
            }
            for (auto& e : section.entries)
            {
                const auto v = section.number(e.name);
                const auto set = [&e](double x)
                {
                    e.number = x;
                    e.text.clear();
                };
                if (e.name == "osc.octave" && hostUnits && v.has_value())
                {
                    // -2..2 to -3..3: the same octave.
                    set(((-2.0 + (4.0 * v.value_or(0.0))) + 3.0) / 6.0);
                }
                else if (e.name == "osc.wave" && hostUnits && menus == MenuRows::value && v.has_value())
                {
                    // Entry k at k/7 to k/15.
                    set(std::round(v.value_or(0.0) * 7.0) / 15.0);
                }
                else if (e.name == "filter.cutoff" && lawInUnits && v.has_value())
                {
                    // The same Hz under the new law.
                    set(std::log(toyCutoffHz(1, v.value_or(0.0)) / 10.0) / std::log(2000.0));
                }
            }
        }
    };
    return {Migration{.to = 2, .step = step}};
}

std::vector<std::string> toyChanged(const io::Patch& v1, const io::Patch& v2)
{
    const auto one = toyLayout(1);
    const auto two = toyLayout(2);
    std::vector<std::string> changed;
    for (std::size_t r = 0; r < one.rows.size(); ++r)
    {
        const auto& spec = one.rows[r];
        // The row's place in version 2: one later from the octave on.
        const std::size_t r2 = r == 0 ? 0 : r + 1;
        const auto& spec2 = two.rows[r2];
        bool kept = false;
        if (spec.id == "filter.cutoff")
        {
            const double a = toyCutoffHz(1, static_cast<double>(v1.rows[r]));
            const double b = toyCutoffHz(2, static_cast<double>(v2.rows[r2]));
            kept = std::abs(a - b) <= 1.0e-3 * a;
        }
        else
        {
            const float a = io::valueAt(spec, v1.rows[r]);
            const float b = io::valueAt(spec2, v2.rows[r2]);
            kept = std::abs(a - b) <= 0.0051f;
        }
        if (!kept)
        {
            changed.push_back(spec.id);
        }
    }
    for (std::size_t c = 0; c < one.cells.size(); ++c)
    {
        if (std::bit_cast<std::uint32_t>(v1.cells[c]) != std::bit_cast<std::uint32_t>(v2.cells[c]))
        {
            changed.push_back(one.cells[c].name);
        }
    }
    return changed;
}

} // namespace anoesis::test::preset
