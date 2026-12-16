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

SessionSection& SessionSection::addChild(std::string child)
{
    children.push_back(SessionSection{.name = std::move(child), .entries = {}, .children = {}});
    return children.back();
}

const SessionSection* SessionSection::child(std::string_view wanted) const noexcept
{
    for (const auto& c : children)
    {
        if (c.name == wanted)
        {
            return &c;
        }
    }
    return nullptr;
}

std::unique_ptr<juce::XmlElement> sectionElement(const SessionSection& section)
{
    // Without recursion: each element made, then its children queued.
    const auto fill = [](juce::XmlElement& element, const SessionSection& from)
    {
        for (const auto& e : from.entries)
        {
            const juce::Identifier name{toJuce(e.name)};
            if (e.number.has_value())
            {
                // JUCE's shortest text for the double: a float comes back
                // exactly.
                element.setAttribute(name, e.number.value_or(0.0));
            }
            else
            {
                element.setAttribute(name, toJuce(e.text));
            }
        }
    };
    auto root = std::make_unique<juce::XmlElement>(toJuce(section.name));
    std::vector<std::pair<juce::XmlElement*, const SessionSection*>> pending{{root.get(), &section}};
    while (!pending.empty())
    {
        const auto [element, from] = pending.back();
        pending.pop_back();
        fill(*element, *from);
        for (const auto& c : from->children)
        {
            pending.emplace_back(element->createNewChildElement(toJuce(c.name)), &c);
        }
    }
    return root;
}

SessionSection sectionOf(const juce::XmlElement& element)
{
    // Without recursion: each section's children made at once, then each
    // child's queued (a vector filled once never moves its elements).
    const auto fill = [](SessionSection& to, const juce::XmlElement& from)
    {
        to.name = from.getTagName().toStdString();
        for (int i = 0; i < from.getNumAttributes(); ++i)
        {
            to.addText(from.getAttributeName(i).toStdString(), from.getAttributeValue(i).toStdString());
        }
        std::size_t count = 0;
        for (const auto* c : from.getChildIterator())
        {
            count += c->isTextElement() ? 0U : 1U;
        }
        to.children.resize(count);
    };
    SessionSection root;
    std::vector<std::pair<SessionSection*, const juce::XmlElement*>> pending{{&root, &element}};
    while (!pending.empty())
    {
        const auto [to, from] = pending.back();
        pending.pop_back();
        fill(*to, *from);
        std::size_t i = 0;
        for (const auto* c : from->getChildIterator())
        {
            if (!c->isTextElement())
            {
                pending.emplace_back(&to->children[i++], c);
            }
        }
    }
    return root;
}

// The base's copy would recurse, so the loop copies. GCC's -Wextra wants the base named.
// NOLINTNEXTLINE(bugprone-copy-constructor-init,readability-redundant-member-init)
SessionSections::SessionSections(const SessionSections& other) : std::vector<SessionSection>()
{
    // Without recursion: each list's sections made with their own entries,
    // then each one's children queued.
    std::vector<std::pair<SessionSections*, const SessionSections*>> pending{{this, &other}};
    while (!pending.empty())
    {
        const auto [to, from] = pending.back();
        pending.pop_back();
        to->resize(from->size());
        for (std::size_t i = 0; i < from->size(); ++i)
        {
            (*to)[i].name = (*from)[i].name;
            (*to)[i].entries = (*from)[i].entries;
            pending.emplace_back(&(*to)[i].children, &(*from)[i].children);
        }
    }
}

SessionSections& SessionSections::operator=(const SessionSections& other)
{
    if (this != &other)
    {
        SessionSections copy{other};
        swap(copy);
    }
    return *this;
}

SessionSection& SessionState::add(std::string name)
{
    sections.push_back(SessionSection{.name = std::move(name), .entries = {}, .children = {}});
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
        xml.addChildElement(sectionElement(section).release());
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
        if (!element->isTextElement())
        {
            state.sections.push_back(sectionOf(*element));
        }
    }
    return state;
}

} // namespace anoesis::interop
