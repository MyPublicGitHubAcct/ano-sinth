// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace anoesis::interop
{

/// One entry of a session's section: a name and its value, a number or text.
struct SessionEntry
{
    std::string name;
    std::string text;             ///< the value as stored; a number's as JUCE writes a double
    std::optional<double> number; ///< set when added as a number; read back from `text`
};

struct SessionSection;

/// A section's children: a vector of sections, copied without recursion
/// (the copy walks the tree with a list of its own), so a document's depth
/// is never the stack's.
class SessionSections : public std::vector<SessionSection>
{
public:
    using std::vector<SessionSection>::vector;
    SessionSections() = default;
    SessionSections(const SessionSections& other);
    SessionSections(SessionSections&& other) noexcept = default;
    SessionSections& operator=(const SessionSections& other);
    SessionSections& operator=(SessionSections&& other) noexcept = default;
    ~SessionSections() = default;
};

/// A named group of entries: one element of the session's XML, its entries
/// the element's attributes, its children the elements nested in it (a
/// preset's sections, a bank's presets).
struct SessionSection
{
    std::string name;
    std::vector<SessionEntry> entries;
    SessionSections children;

    void addNumber(std::string entry, double value);
    void addText(std::string entry, std::string value);
    /// A new child section, appended.
    SessionSection& addChild(std::string child);
    /// The first child section by name; null if there is none.
    [[nodiscard]] const SessionSection* child(std::string_view wanted) const noexcept;

    /// An entry's number: as added, or its text read back; none if there is
    /// no such entry or its text isn't a number.
    [[nodiscard]] std::optional<double> number(std::string_view entry) const;
    [[nodiscard]] std::optional<std::string_view> text(std::string_view entry) const;
};

/// A plugin's session state (getStateInformation()) as sections by name
/// (docs/interop/session-state.md#as-built), so that each part of a plugin
/// adds its own and a load takes what it knows. Encoded as XML through
/// juce::AudioProcessor::copyXmlToBinary(): readable when a user sends a
/// broken project, and exact for every float (JUCE writes a double's shortest
/// text that reads back to it). It knows nothing about what the sections
/// mean.
struct SessionState
{
    int version = 0;
    SessionSections sections;

    /// A new section, appended.
    SessionSection& add(std::string name);
    /// A section by name; null if there is none.
    [[nodiscard]] const SessionSection* find(std::string_view name) const noexcept;
};

/// A section as an XML element: its entries as attributes (a number as JUCE's
/// shortest text for the double), its children as nested elements.
[[nodiscard]] std::unique_ptr<juce::XmlElement> sectionElement(const SessionSection& section);
/// An element as a section: its attributes as text entries, each nested
/// element a child (text between elements skipped).
[[nodiscard]] SessionSection sectionOf(const juce::XmlElement& element);

/// The state under a root element named `root`, with the version as its
/// attribute.
[[nodiscard]] juce::MemoryBlock encodeSession(const SessionState& state, std::string_view root);

/// Nothing for data that isn't a session under `root` (another plugin's, a
/// broken block, nothing at all). Elements nested in a section are its
/// children.
[[nodiscard]] std::optional<SessionState> decodeSession(const void* data, std::size_t size, std::string_view root);

} // namespace anoesis::interop
