// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "user_settings_file.hpp"

#include <cmath>

namespace anoesis::interop
{

namespace
{

juce::String settingsText(std::string_view s)
{
    return juce::String::fromUTF8(s.data(), static_cast<int>(s.size()));
}

} // namespace

UserSettingsFile::UserSettingsFile(const juce::File& file, std::string_view lockName)
    : path(file), lock(settingsText(lockName))
{
    juce::PropertiesFile::Options o;
    o.millisecondsBeforeSaving = -1; // written by save() only, never by a timer
    o.storageFormat = juce::PropertiesFile::storeAsXML;
    o.processLock = &lock;
    // The constructor reads the file, under the lock.
    properties = std::make_unique<juce::PropertiesFile>(file, o);
}

UserSettingsFile::~UserSettingsFile() = default;

juce::File UserSettingsFile::defaultLocation(std::string_view company, std::string_view product)
{
    return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
        .getChildFile(settingsText(company))
        .getChildFile(settingsText(product) + ".settings");
}

std::optional<double> UserSettingsFile::number(std::string_view key) const
{
    const std::scoped_lock hold{access};
    const auto k = settingsText(key);
    if (!properties->containsKey(k))
    {
        return std::nullopt;
    }
    const auto text = properties->getValue(k).trim();
    if (text.isEmpty() || !text.containsOnly("0123456789+-.eE") || !text.containsAnyOf("0123456789"))
    {
        return std::nullopt;
    }
    return text.getDoubleValue();
}

void UserSettingsFile::setNumber(std::string_view key, double value)
{
    const std::scoped_lock hold{access};
    // JUCE casts a number to int to write it, which is undefined for a NaN.
    if (!std::isfinite(value))
    {
        properties->removeValue(settingsText(key));
        return;
    }
    properties->setValue(settingsText(key), value);
}

std::optional<std::string> UserSettingsFile::text(std::string_view key) const
{
    const std::scoped_lock hold{access};
    const auto k = settingsText(key);
    if (!properties->containsKey(k))
    {
        return std::nullopt;
    }
    return properties->getValue(k).toStdString();
}

void UserSettingsFile::setText(std::string_view key, std::string_view value)
{
    const std::scoped_lock hold{access};
    properties->setValue(settingsText(key), settingsText(value));
}

bool UserSettingsFile::save()
{
    const std::scoped_lock hold{access};
    // The folder may not exist yet (a first save).
    if (!path.getParentDirectory().createDirectory())
    {
        return false;
    }
    return properties->save();
}

void UserSettingsFile::reload()
{
    const std::scoped_lock hold{access};
    properties->reload();
}

} // namespace anoesis::interop
