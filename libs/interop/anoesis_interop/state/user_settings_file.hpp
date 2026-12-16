// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>

namespace anoesis::interop
{

/// A per-user settings file (docs/interop/session-state.md#as-built): JUCE's
/// PropertiesFile as XML, every read and write under an InterProcessLock (a
/// host may run plugins in several processes). It is read at construction
/// and on reload(), and written only by save(), at once: never by a timer,
/// never by the audio thread. A missing or unreadable file reads as empty,
/// and the next save() replaces it. Thread-safe; it knows nothing about
/// what its values mean.
class UserSettingsFile
{
public:
    /// `lockName` names the lock between processes (the same for every
    /// process that shares the file).
    UserSettingsFile(const juce::File& file, std::string_view lockName);
    ~UserSettingsFile();
    UserSettingsFile(const UserSettingsFile&) = delete;
    UserSettingsFile& operator=(const UserSettingsFile&) = delete;
    UserSettingsFile(UserSettingsFile&&) = delete;
    UserSettingsFile& operator=(UserSettingsFile&&) = delete;

    /// `<company>/<product>.settings` in the user's application data folder
    /// (macOS ~/Library/Application Support, Windows %APPDATA%, Linux
    /// $XDG_CONFIG_HOME or ~/.config).
    [[nodiscard]] static juce::File defaultLocation(std::string_view company, std::string_view product);

    [[nodiscard]] const juce::File& file() const noexcept
    {
        return path;
    }

    /// A value as last read or set; none if it isn't there or isn't a number.
    [[nodiscard]] std::optional<double> number(std::string_view key) const;
    /// Sets a value in memory; save() writes it. One that isn't finite removes
    /// the key, so number() reads none.
    void setNumber(std::string_view key, double value);

    /// A text value as last read or set; none if it isn't there (present and
    /// empty is an empty string).
    [[nodiscard]] std::optional<std::string> text(std::string_view key) const;
    /// Sets a text value in memory; save() writes it.
    void setText(std::string_view key, std::string_view value);

    /// Writes the file now. False if it couldn't.
    bool save();
    /// Reads the file again (another process may have written it).
    void reload();

private:
    juce::File path;
    juce::InterProcessLock lock;
    std::unique_ptr<juce::PropertiesFile> properties;
    mutable std::mutex access;
};

} // namespace anoesis::interop
