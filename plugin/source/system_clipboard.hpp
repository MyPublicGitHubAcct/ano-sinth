// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <anoesis_interop/anoesis_interop.hpp>

#include <string>

namespace brutalis
{

/// The system's clipboard as text (juce::SystemClipboard), for Copy and
/// Paste (docs/interop/preset-actions.md#as-built): the message thread. A
/// preset or a panel moves between tracks, hosts and machines. On Linux the
/// text lasts only while the host runs, unless a clipboard manager keeps it.
class SystemClipboard final : public anoesis::interop::Clipboard
{
public:
    void put(const std::string& text) override;
    [[nodiscard]] std::string get() const override;
};

} // namespace brutalis
