// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "session_state.hpp"

#include <limits>
#include <utility>

namespace anoesis::interop
{

namespace
{

juce::String toJuce(std::string_view s)
{
    return juce::String::fromUTF8(s.data(), static_cast<int>(s.size()));
}

/// Text JUCE wrote for a double, or a hand-edited number: digits, a sign, a
/// point and an exponent only.
std::optional<double> numberOf(const std::string& text)
{
    const auto t = juce::String::fromUTF8(text.c_str()).trim();
    if (t.isEmpty() || !t.containsOnly("0123456789+-.eE") || !t.containsAnyOf("0123456789"))
    {
        return std::nullopt;
    }
    return t.getDoubleValue();
}

} // namespace

void SessionSection::addNumber(std::string entry, double value)
{
    entries.push_back(SessionEntry{.name = std::move(entry), .text = {}, .number = value});
}

void SessionSection::addText(std::string entry, std::string value)
{
    entries.push_back(SessionEntry{.name = std::move(entry), .text = std::move(value), .number = std::nullopt});
}

std::optional<double> SessionSection::number(std::string_view entry) const
{
    for (const auto& e : entries)
    {
        if (e.name == entry)
        {
            return e.number.has_value() ? e.number : numberOf(e.text);
        }
    }
    return std::nullopt;
}

std::optional<std::string_view> SessionSection::text(std::string_view entry) const
{
    for (const auto& e : entries)
    {
        if (e.name == entry)
        {
            return std::string_view{e.text};
        }
    }
    return std::nullopt;
}

SessionSection& SessionState::add(std::string name)
{
    sections.push_back(SessionSection{.name = std::move(name), .entries = {}});
    return sections.back();
}

const SessionSection* SessionState::find(std::string_view name) const noexcept
{
    for (const auto& s : sections)
    {
        if (s.name == name)
        {
            return &s;
        }
    }
    return nullptr;
}

juce::MemoryBlock encodeSession(const SessionState& state, std::string_view root)
{
    juce::XmlElement xml{toJuce(root)};
    xml.setAttribute("version", state.version);
    for (const auto& section : state.sections)
    {
        auto* element = xml.createNewChildElement(toJuce(section.name));
        for (const auto& e : section.entries)
        {
            const juce::Identifier name{toJuce(e.name)};
            if (e.number.has_value())
            {
                // JUCE's shortest text for the double: a float comes back
                // exactly.
                element->setAttribute(name, e.number.value_or(0.0));
            }
            else
            {
                element->setAttribute(name, toJuce(e.text));
            }
        }
    }
    juce::MemoryBlock block;
    juce::AudioProcessor::copyXmlToBinary(xml, block);
    return block;
}

std::optional<SessionState> decodeSession(const void* data, std::size_t size, std::string_view root)
{
    if (data == nullptr || size == 0 || size > static_cast<std::size_t>(std::numeric_limits<int>::max()))
    {
        return std::nullopt;
    }
    const auto xml = juce::AudioProcessor::getXmlFromBinary(data, static_cast<int>(size));
    if (xml == nullptr || !xml->hasTagName(toJuce(root)))
    {
        return std::nullopt;
    }
    SessionState state;
    state.version = xml->getIntAttribute("version", 0);
    for (const auto* element : xml->getChildIterator())
    {
        auto& section = state.add(element->getTagName().toStdString());
        for (int i = 0; i < element->getNumAttributes(); ++i)
        {
            section.addText(element->getAttributeName(i).toStdString(), element->getAttributeValue(i).toStdString());
        }
    }
    return state;
}

} // namespace anoesis::interop
