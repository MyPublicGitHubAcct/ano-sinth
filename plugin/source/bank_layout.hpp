// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include "instance_settings.hpp"

#include <anoesis_interop/anoesis_interop.hpp>

#include <juce_core/juce_core.h>

#include <cstddef>
#include <memory>
#include <string_view>

/// Brutalis's bank file and where the user's files live (M1.10 task 2;
/// docs/interop/banks.md#as-built): libs/interop's bank codec given 512
/// slots in four sub-banks of 128 and Brutalis's preset layout. Its root,
/// format, extension and every name are permanent once released (the tracked
/// list tests/golden/parameters/bank_names.txt), and every format's files
/// load the same in every later build (the corpus tests/golden/banks/).
namespace brutalis::banks
{

inline constexpr std::string_view root = "brutalis_bank";
/// The bank format this build writes.
inline constexpr int format = 1;
inline constexpr std::string_view extension = ".brutalisbank";
inline constexpr std::size_t subBanks = 4;
inline constexpr std::size_t perSubBank = 128;
inline constexpr std::size_t slots = subBanks * perSubBank;
/// A bank no file holds: a new user's, or one whose file is gone.
inline constexpr std::string_view initName = "Init";
/// The factory bank this build opens a new instance on (M1.10 task 5;
/// docs/interop/init-patch.md#as-built). Each released version stays in the
/// binary, since a session names its version.
inline constexpr int factoryVersion = 1;

/// The user's folder: `Anoesis Audio/Brutalis` in the user's documents,
/// holding these.
inline constexpr std::string_view companyFolder = "Anoesis Audio";
inline constexpr std::string_view productFolder = "Brutalis";
inline constexpr std::string_view banksFolderName = "Banks";
inline constexpr std::string_view presetsFolderName = "Presets";

[[nodiscard]] const anoesis::interop::BankLayout& layout();

/// Every slot the init preset, shared: the base of an instance with no bank
/// file.
[[nodiscard]] std::shared_ptr<const anoesis::interop::Bank> initBank();
/// The factory bank of `version`, decoded once from the binary and shared;
/// null for a version this build doesn't hold.
[[nodiscard]] std::shared_ptr<const anoesis::interop::Bank> factoryBank(int version);

/// The user's folder: the store's content folder if set, else
/// `Anoesis Audio/Brutalis` in the user's documents.
[[nodiscard]] juce::File contentFolder(const SettingsStore& store);
[[nodiscard]] juce::File banksFolder(const SettingsStore& store);
[[nodiscard]] juce::File presetsFolder(const SettingsStore& store);

/// The process's bank files, each read once (anoesis::interop::BankCache),
/// shared by every instance through juce::SharedResourcePointer.
class SharedCache : public anoesis::interop::BankCache
{
public:
    SharedCache();
};

} // namespace brutalis::banks
