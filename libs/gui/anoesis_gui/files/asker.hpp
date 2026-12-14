// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>

namespace anoesis::gui
{

/// What an editor asks of the user before a file action (M1.11 task 5,
/// docs/gui/browser.md#as-built), answered later on the message thread. An
/// editor's is the system's chooser, launched asynchronously (ChooserAsker);
/// a test's answers at once (headless::ScriptedAsker). Nothing waits on it:
/// JUCE 9 compiles no modal loops by default.
class Asker
{
public:
    Asker() = default;
    Asker(const Asker&) = delete;
    Asker& operator=(const Asker&) = delete;
    Asker(Asker&&) = delete;
    Asker& operator=(Asker&&) = delete;
    virtual ~Asker() = default;

    using Files = std::function<void(const juce::Array<juce::File>&)>;
    using OneFile = std::function<void(const juce::File&)>;
    /// Files to open (`patterns` as "*.ext"); none if the user cancelled.
    virtual void openFiles(const juce::String& title, const juce::String& patterns, bool several, Files done) = 0;
    /// A file to write; a default File if cancelled.
    virtual void saveFile(const juce::String& title, const juce::String& patterns, const juce::File& suggested,
                          OneFile done) = 0;
    /// A folder; a default File if cancelled.
    virtual void chooseFolder(const juce::String& title, const juce::File& start, OneFile done) = 0;
};

/// The system's chooser through juce::FileChooser::launchAsync(), kept until
/// it answers; a new question replaces one not yet answered. Never shown
/// headless: a console runner has no window to put it on.
class ChooserAsker final : public Asker
{
public:
    void openFiles(const juce::String& title, const juce::String& patterns, bool several, Files done) override;
    void saveFile(const juce::String& title, const juce::String& patterns, const juce::File& suggested,
                  OneFile done) override;
    void chooseFolder(const juce::String& title, const juce::File& start, OneFile done) override;

private:
    std::unique_ptr<juce::FileChooser> chooser;
};

/// juce::FileBrowserComponent's flags combined without signed bitwise
/// operators.
[[nodiscard]] int chooserFlags(std::initializer_list<juce::FileBrowserComponent::FileChooserFlags> parts) noexcept;

} // namespace anoesis::gui
