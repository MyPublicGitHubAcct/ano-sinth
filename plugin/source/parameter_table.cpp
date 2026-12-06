// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "parameter_table.hpp"

#include "parameter_text.hpp"

#include <memory>
#include <string>
#include <utility>

namespace brutalis
{

namespace
{

namespace io = anoesis::interop;

/// The table and the storage its composed IDs and names live in.
struct BuiltTable
{
    detail::Names names{};
    Table table;
};

/// A row's range, kind and steps, for the binding's snapping.
[[nodiscard]] io::ParameterSpec rangeOf(const Row& row)
{
    io::ParameterSpec spec;
    spec.kind = row.kind;
    spec.minimum = row.minimum;
    spec.maximum = row.maximum;
    spec.defaultValue = row.defaultValue;
    spec.steps = row.steps;
    return spec;
}

} // namespace

const Table& parameterTable()
{
    static const auto built = []
    {
        auto b = std::make_unique<BuiltTable>();
        b->table = makeTable(b->names);
        return b;
    }();
    return built->table;
}

std::optional<std::size_t> rowIndex(std::string_view id)
{
    const auto& rows = parameterTable().rows;
    for (std::size_t r = 0; r < rows.size(); ++r)
    {
        if (rows[r].id == id)
        {
            return r;
        }
    }
    return std::nullopt;
}

float rowValueOf(const Row& row, float normalised) noexcept
{
    return io::denormalise(rangeOf(row), normalised);
}

float normalisedOf(const Row& row, float value) noexcept
{
    return io::normalise(rangeOf(row), value);
}

float outputValue(const Output& o, std::span<const float> values) noexcept
{
    const float a = values[static_cast<std::size_t>(o.a)];
    const float b = o.b >= 0 ? values[static_cast<std::size_t>(o.b)] : 0.0f;
    return o.law(a, b);
}

std::vector<io::ParameterSpec> parameterSpecs()
{
    const auto& table = parameterTable();
    std::vector<io::ParameterSpec> specs;
    specs.reserve(table.rows.size());
    for (const auto& row : table.rows)
    {
        auto spec = rangeOf(row);
        spec.id = std::string{row.id};
        spec.name = std::string{row.name};
        for (const auto label : row.labels)
        {
            spec.labels.emplace_back(label);
        }
        const Row* r = &row;
        spec.text = [r, &table](float value, const io::RowValues& rows)
        {
            return toText(*r, value, showsNote(table, *r, rows));
        };
        spec.parse = [r, &table](std::string_view text, const io::RowValues& rows)
        {
            return fromText(*r, text, showsNote(table, *r, rows));
        };
        specs.push_back(std::move(spec));
    }
    return specs;
}

} // namespace brutalis
