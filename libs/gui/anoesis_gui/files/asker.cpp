// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "asker.hpp"

#include <utility>

namespace anoesis::gui
{

int chooserFlags(std::initializer_list<juce::FileBrowserComponent::FileChooserFlags> parts) noexcept
{
    unsigned flags = 0;
    for (const auto part : parts)
    {
        flags |= static_cast<unsigned>(part);
    }
    return static_cast<int>(flags);
}

void ChooserAsker::openFiles(const juce::String& title, const juce::String& patterns, bool several, Files done)
{
    chooser = std::make_unique<juce::FileChooser>(title, juce::File{}, patterns);
    using F = juce::FileBrowserComponent;
    const auto flags = several ? chooserFlags({F::openMode, F::canSelectFiles, F::canSelectMultipleItems})
                               : chooserFlags({F::openMode, F::canSelectFiles});
    chooser->launchAsync(flags, [answer = std::move(done)](const juce::FileChooser& c) { answer(c.getResults()); });
}

void ChooserAsker::saveFile(const juce::String& title, const juce::String& patterns, const juce::File& suggested,
                            OneFile done)
{
    chooser = std::make_unique<juce::FileChooser>(title, suggested, patterns);
    using F = juce::FileBrowserComponent;
    const auto flags = chooserFlags({F::saveMode, F::canSelectFiles, F::warnAboutOverwriting});
    chooser->launchAsync(flags, [answer = std::move(done)](const juce::FileChooser& c) { answer(c.getResult()); });
}

void ChooserAsker::chooseFolder(const juce::String& title, const juce::File& start, OneFile done)
{
    chooser = std::make_unique<juce::FileChooser>(title, start);
    using F = juce::FileBrowserComponent;
    const auto flags = chooserFlags({F::openMode, F::canSelectDirectories});
    chooser->launchAsync(flags, [answer = std::move(done)](const juce::FileChooser& c) { answer(c.getResult()); });
}

} // namespace anoesis::gui
