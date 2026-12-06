// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "parameter_binding.hpp"

#include <memory>

namespace anoesis::interop
{

ParameterBinding::ParameterBinding(juce::AudioProcessor& processor, std::span<const ParameterSpec> rows)
    : table(rows.begin(), rows.end()), changes(rows.size())
{
    parameters.reserve(table.size());
    for (std::uint32_t r = 0; r < table.size(); ++r)
    {
        auto p = std::make_unique<Parameter>(table[r], r, changes, *this);
        parameters.push_back(p.get());
        processor.addParameter(p.release());
    }
}

} // namespace anoesis::interop
