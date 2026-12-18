// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The state outside presets' generic parts as decided (M1.9 task 4, stage 2;
// docs/interop/session-state.md#as-built): the state cells (values outside
// the host's parameters, drained once a block), Published<T> (a sequence
// lock for the readouts), the session's sections in XML, the per-user
// settings file, the live instances' seeds, and a parameter's value at an
// off-grid default.

#include "allocation_counter.hpp"

#include <anoesis/test/uniform.hpp>
#include <anoesis_interop/anoesis_interop.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <random>
#include <thread>
#include <utility>
#include <vector>

namespace io = anoesis::interop;
using Catch::Matchers::WithinULP;

namespace
{

bool same(float a, float b)
{
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

std::vector<std::pair<std::size_t, float>> drained(io::StateCells& cells)
{
    std::vector<std::pair<std::size_t, float>> out;
    cells.drain([&](std::size_t c, float v) { out.emplace_back(c, v); });
    return out;
}

/// A temporary folder, removed with everything in it.
struct TemporaryFolder
{
    juce::File folder = juce::File::createTempFile("settings");
    TemporaryFolder()
    {
        REQUIRE(folder.createDirectory());
    }
    ~TemporaryFolder()
    {
        folder.deleteRecursively();
    }
    TemporaryFolder(const TemporaryFolder&) = delete;
    TemporaryFolder& operator=(const TemporaryFolder&) = delete;
    TemporaryFolder(TemporaryFolder&&) = delete;
    TemporaryFolder& operator=(TemporaryFolder&&) = delete;
};

constexpr std::string_view lockName = "anoesis.test.settings";

/// A readout-sized value whose fields all come from one counter, so a read
/// mixing two publishes shows.
struct Sample
{
    float left = 0.0f;
    float right = 0.0f;
    bool overLeft = false;
    bool overRight = false;
    std::uint32_t voices = 0;
    std::uint32_t notes = 0;
    std::uint64_t block = 0;
};

Sample sampleOf(std::uint64_t k)
{
    return Sample{
        .left = static_cast<float>(k),
        .right = static_cast<float>(k) * 0.5f,
        .overLeft = (k % 2) != 0,
        .overRight = (k % 3) != 0,
        .voices = static_cast<std::uint32_t>(k % 17),
        .notes = static_cast<std::uint32_t>(k % 13),
        .block = k,
    };
}

bool isWhole(const Sample& s)
{
    const auto expected = sampleOf(s.block);
    return same(s.left, expected.left) && same(s.right, expected.right) && s.overLeft == expected.overLeft &&
           s.overRight == expected.overRight && s.voices == expected.voices && s.notes == expected.notes;
}

} // namespace

TEST_CASE("state cells: a change marks its cell once, at its last value; the same value is no change",
          "[interop][state]")
{
    const std::array<float, 70> initial{};
    io::StateCells cells{initial};
    CHECK(cells.size() == 70);
    CHECK(drained(cells).empty());

    cells.set(3, 1.0f);
    cells.set(65, 2.0f);
    cells.set(3, 4.0f); // twice before a collection: once, at its last value
    const auto first = drained(cells);
    REQUIRE(first.size() == 2);
    CHECK(first[0].first == 3);
    CHECK_THAT(first[0].second, WithinULP(4.0f, 0));
    CHECK(first[1].first == 65); // in cell order, past the first 64
    CHECK_THAT(first[1].second, WithinULP(2.0f, 0));
    CHECK(drained(cells).empty());

    cells.set(3, 4.0f); // the value it holds: no change
    CHECK(drained(cells).empty());
    cells.set(3, -0.0f); // bitwise: -0 differs from +0
    cells.set(4, -0.0f);
    CHECK(drained(cells).size() == 2);
    CHECK_THAT(cells.get(3), WithinULP(-0.0f, 0));
}

TEST_CASE("state cells: another thread's last value always arrives, and draining allocates nothing", "[interop][state]")
{
    const std::array<float, 8> initial{};
    io::StateCells cells{initial};
    std::atomic<bool> done{false};
    std::array<float, 8> seen{};
    std::size_t allocations = 0;
    std::thread audio(
        [&]
        {
            const anoesis::test::AllocationCounter counter;
            while (!done.load(std::memory_order_acquire))
            {
                cells.drain([&](std::size_t c, float v) { seen[c] = v; });
            }
            cells.drain([&](std::size_t c, float v) { seen[c] = v; });
            allocations = counter.count();
        });
    for (int k = 1; k <= 20000; ++k)
    {
        cells.set(static_cast<std::size_t>(k % 8), static_cast<float>(k));
    }
    done.store(true, std::memory_order_release);
    audio.join();
    CHECK(allocations == 0);
    for (std::size_t c = 0; c < 8; ++c)
    {
        CAPTURE(c);
        CHECK_THAT(seen[c], WithinULP(cells.get(c), 0));
    }
}

TEST_CASE("Published: a reader gets the last value whole, never two publishes mixed", "[interop][state]")
{
    io::Published<Sample> published;
    CHECK(published.read().block == 0);
    published.publish(sampleOf(7));
    CHECK(isWhole(published.read()));
    CHECK(published.read().block == 7);

    std::atomic<bool> done{false};
    std::size_t reads = 0;
    std::size_t mixed = 0;
    std::uint64_t last = 0;
    bool forward = true;
    std::thread gui(
        [&]
        {
            while (!done.load(std::memory_order_acquire))
            {
                const auto s = published.read();
                ++reads;
                mixed += isWhole(s) ? 0U : 1U;
                forward = forward && s.block >= last;
                last = s.block;
            }
        });
    std::size_t allocations = 0;
    {
        const anoesis::test::AllocationCounter counter;
        for (std::uint64_t k = 8; k < 300000; ++k)
        {
            published.publish(sampleOf(k));
        }
        allocations = counter.count();
    }
    done.store(true, std::memory_order_release);
    gui.join();
    CHECK(allocations == 0);
    CHECK(reads > 0);
    CHECK(mixed == 0);
    CHECK(forward);
}

TEST_CASE("session state: sections by name, every float back to the bit, text as stored", "[interop][state]")
{
    io::SessionState state;
    state.version = 3;
    auto& numbers = state.add("numbers");
    std::mt19937 random{11}; // NOLINT(bugprone-random-generator-seed): the same values every run
    const anoesis::test::UniformReal<float> unit{.a = 0.0f, .b = 1.0f};
    std::vector<float> values;
    values.reserve(308);
    for (int i = 0; i < 300; ++i)
    {
        values.push_back(unit(random));
    }
    values.insert(values.end(), {0.0f, 1.0f, -0.0f, 1e-38f, 0.1f, 440.0f, 1.5f, 3.4e38f});
    for (std::size_t i = 0; i < values.size(); ++i)
    {
        numbers.addNumber("row.n_" + std::to_string(i), static_cast<double>(values[i]));
    }
    auto& texts = state.add("texts");
    texts.addText("mod.lfo_1.destination_1", "filter.cutoff.ab");
    texts.addText("seed", "fedcba9876543210");
    state.add("empty");

    const auto block = io::encodeSession(state, "test_session");
    const auto back = io::decodeSession(block.getData(), block.getSize(), "test_session");
    REQUIRE(back.has_value());
    const auto& s = back.value_or(io::SessionState{});
    CHECK(s.version == 3);
    REQUIRE(s.sections.size() == 3);
    const auto* n = s.find("numbers");
    REQUIRE(n != nullptr);
    REQUIRE(n->entries.size() == values.size());
    for (std::size_t i = 0; i < values.size(); ++i)
    {
        CAPTURE(i, values[i]);
        const auto v = n->number("row.n_" + std::to_string(i));
        REQUIRE(v.has_value());
        CHECK(same(static_cast<float>(v.value_or(-1.0)), values[i]));
    }
    const auto* t = s.find("texts");
    REQUIRE(t != nullptr);
    CHECK(t->text("mod.lfo_1.destination_1") == std::optional<std::string_view>{"filter.cutoff.ab"});
    CHECK(t->text("seed") == std::optional<std::string_view>{"fedcba9876543210"});
    CHECK_FALSE(t->number("mod.lfo_1.destination_1").has_value()); // text, not a number
    CHECK_FALSE(t->text("missing").has_value());
    CHECK(s.find("empty") != nullptr);
    CHECK(s.find("missing") == nullptr);
}

TEST_CASE("session state: sections nest, each child back by name with its own entries and children", "[interop][state]")
{
    // M1.10 task 2 (docs/interop/banks.md#as-built): a session holds a
    // preset's sections and a bank's presets.
    io::SessionState state;
    state.version = 2;
    auto& bank = state.add("bank");
    bank.addText("format", "1");
    auto& sub = bank.addChild("sub_bank");
    sub.addText("index", "1");
    auto& preset = sub.addChild("preset");
    preset.addText("slot", "3");
    preset.addChild("rows").addNumber("a", 0.1);
    preset.addChild("menus").addText("m", "on");
    bank.addChild("sub_bank").addText("index", "2");
    state.add("flat").addNumber("b", 0.25);

    const auto block = io::encodeSession(state, "test_session");
    const auto back = io::decodeSession(block.getData(), block.getSize(), "test_session");
    REQUIRE(back.has_value());
    const auto& s = back.value_or(io::SessionState{});
    REQUIRE(s.sections.size() == 2);
    const auto* b = s.find("bank");
    REQUIRE(b != nullptr);
    CHECK(b->text("format") == std::optional<std::string_view>{"1"});
    REQUIRE(b->children.size() == 2);
    CHECK(b->children[1].text("index") == std::optional<std::string_view>{"2"});
    CHECK(b->children[1].children.empty());
    const auto* first = b->child("sub_bank");
    REQUIRE(first != nullptr);
    CHECK(first->text("index") == std::optional<std::string_view>{"1"});
    const auto* p = first->child("preset");
    REQUIRE(p != nullptr);
    CHECK(p->text("slot") == std::optional<std::string_view>{"3"});
    REQUIRE(p->children.size() == 2);
    const auto* rows = p->child("rows");
    REQUIRE(rows != nullptr);
    CHECK(same(static_cast<float>(rows->number("a").value_or(-1.0)), 0.1f));
    CHECK(p->child("menus") != nullptr);
    CHECK(p->child("missing") == nullptr);
    const auto* flat = s.find("flat");
    REQUIRE(flat != nullptr);
    CHECK(flat->children.empty());

    // A section as an element and back, the same, text between elements
    // skipped.
    const auto element = io::sectionElement(*b);
    REQUIRE(element != nullptr);
    CHECK(element->getTagName() == "bank");
    CHECK(element->getNumChildElements() == 2);
    element->getChildElement(0)->addTextElement("text between");
    const auto again = io::sectionOf(*element);
    CHECK(again.name == "bank");
    REQUIRE(again.children.size() == 2);
    REQUIRE(again.children[0].children.size() == 1);
    CHECK(again.children[0].children[0].child("rows") != nullptr);
}

TEST_CASE("session state: data that isn't a session under the root decodes to nothing", "[interop][state]")
{
    io::SessionState state;
    state.version = 1;
    state.add("rows").addNumber("a", 0.5);
    const auto block = io::encodeSession(state, "test_session");
    CHECK_FALSE(io::decodeSession(block.getData(), block.getSize(), "other_session").has_value());
    CHECK_FALSE(io::decodeSession(nullptr, 0, "test_session").has_value());
    const std::array<std::uint8_t, 16> junk{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
    CHECK_FALSE(io::decodeSession(junk.data(), junk.size(), "test_session").has_value());
    // Cut short.
    CHECK_FALSE(io::decodeSession(block.getData(), block.getSize() / 2, "test_session").has_value());
}

TEST_CASE("the user settings file: missing reads as empty, a save is read by another, broken is replaced",
          "[interop][state]")
{
    const TemporaryFolder temp;
    const auto file = temp.folder.getChildFile("Company").getChildFile("Product.settings");
    {
        io::UserSettingsFile settings{file, lockName};
        CHECK_FALSE(settings.number("tune").has_value());
        settings.setNumber("tune", 432.0);
        settings.setNumber("drift", 0.25);
        REQUIRE(settings.save()); // creates the folder
    }
    CHECK(file.existsAsFile());
    io::UserSettingsFile other{file, lockName};
    CHECK(other.number("tune") == std::optional<double>{432.0});
    CHECK(other.number("drift") == std::optional<double>{0.25});
    CHECK_FALSE(other.number("missing").has_value());

    // Another process writes; reload() reads it.
    {
        io::UserSettingsFile writer{file, lockName};
        writer.setNumber("tune", 415.0);
        REQUIRE(writer.save());
    }
    CHECK(other.number("tune") == std::optional<double>{432.0});
    other.reload();
    CHECK(other.number("tune") == std::optional<double>{415.0});

    // A value that isn't finite is no number: the key goes, here and in the file.
    for (const double v : {std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity()})
    {
        CAPTURE(v);
        io::UserSettingsFile settings{file, lockName};
        settings.setNumber("tune", 415.0);
        settings.setNumber("tune", v);
        CHECK_FALSE(settings.number("tune").has_value());
        CHECK_FALSE(settings.text("tune").has_value());
        REQUIRE(settings.save());
        const io::UserSettingsFile read{file, lockName};
        CHECK_FALSE(read.text("tune").has_value());
        CHECK(read.number("drift") == std::optional<double>{0.25});
    }

    REQUIRE(file.replaceWithText("this is not XML <<<"));
    io::UserSettingsFile broken{file, lockName};
    CHECK_FALSE(broken.number("tune").has_value());
    broken.setNumber("tune", 440.0);
    REQUIRE(broken.save());
    const io::UserSettingsFile fixed{file, lockName};
    CHECK(fixed.number("tune") == std::optional<double>{440.0});
}

TEST_CASE("the user settings file's default location is the company's folder in the user's data", "[interop][state]")
{
    const auto f = io::UserSettingsFile::defaultLocation("Some Company", "Product");
    CHECK(f.getFileName() == "Product.settings");
    CHECK(f.getParentDirectory().getFileName() == "Some Company");
    CHECK(f.getParentDirectory().getParentDirectory() ==
          juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory));
}

TEST_CASE("instance seeds: held, moved and released, a seed held twice released twice", "[interop][state]")
{
    constexpr std::uint64_t a = 0x5eed'0000'0000'0001;
    constexpr std::uint64_t b = 0x5eed'0000'0000'0002;
    CHECK_FALSE(io::InstanceSeeds::isHeld(a));
    io::InstanceSeeds::hold(a);
    io::InstanceSeeds::hold(a);
    CHECK(io::InstanceSeeds::isHeld(a));
    io::InstanceSeeds::release(a);
    CHECK(io::InstanceSeeds::isHeld(a));
    io::InstanceSeeds::move(a, b);
    CHECK_FALSE(io::InstanceSeeds::isHeld(a));
    CHECK(io::InstanceSeeds::isHeld(b));
    io::InstanceSeeds::release(b);
    io::InstanceSeeds::release(b); // not held: nothing
    CHECK_FALSE(io::InstanceSeeds::isHeld(b));
}

TEST_CASE("a parameter at its default's host value is the default itself, though it isn't on the grid",
          "[interop][state]")
{
    // A default whose host value doesn't come back to it: Mix A's 10 / 1.5
    // on 0 to 10, as a float, is a rounding away through 0 to 1.
    io::ParameterSpec spec;
    spec.id = "mix.a";
    spec.name = "Mix A";
    spec.minimum = 0.0f;
    spec.maximum = 10.0f;
    spec.defaultValue = 10.0f / 1.5f;
    const float host = io::normalise(spec, spec.defaultValue);
    REQUIRE_FALSE(same(io::denormalise(spec, host), spec.defaultValue));
    CHECK(same(io::valueAt(spec, host), spec.defaultValue));
    // Anywhere else, the host value's own.
    const float next = std::nextafter(host, 1.0f);
    CHECK(same(io::valueAt(spec, next), io::denormalise(spec, next)));

    io::DirtyBits dirty{1};
    struct NoRows final : io::RowValues
    {
        [[nodiscard]] float rowValue(std::size_t /*row*/) const noexcept override
        {
            return 0.0f;
        }
    };
    const NoRows rows;
    io::Parameter p{spec, 0, dirty, rows};
    CHECK(same(p.value(), spec.defaultValue));
    p.setValue(next);
    CHECK(same(p.value(), io::denormalise(spec, next)));
    p.setValue(host);
    CHECK(same(p.value(), spec.defaultValue));
}
