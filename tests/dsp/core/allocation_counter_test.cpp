// Tests for the allocation counter that the real-time tests use to show that
// code under test does not allocate.

#include "../support/allocation_counter.hpp"

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <vector>

using anoesis::test::AllocationCounter;

TEST_CASE("AllocationCounter counts heap allocations made while it is alive", "[test-support][allocation]")
{
    // Each address is written here, a write the compiler must keep. C++14 lets
    // an optimizer remove a new/delete pair whose memory nothing uses, and
    // Clang does at -O3, so in a release build the allocations below would
    // otherwise never happen.
    const void* volatile escaped = nullptr;

    std::size_t counted = 0;
    {
        const AllocationCounter counter;
        const auto one = std::make_unique<int>(1);
        escaped = one.get();
        counted = counter.count();
    }
    CHECK(counted == 1);

    // At least one: MSVC's debug library gives each vector a second, small
    // allocation of its own, for checking iterators.
    std::size_t forVector = 0;
    {
        const AllocationCounter counter;
        const std::vector<float> many(100);
        escaped = many.data();
        forVector = counter.count();
    }
    CHECK(forVector >= 1);
    const void* const lastEscaped = escaped;
    CHECK(lastEscaped != nullptr);

    std::size_t none = 1;
    {
        const AllocationCounter counter;
        const int onStack = 3;
        static_cast<void>(onStack);
        none = counter.count();
    }
    CHECK(none == 0);
}
