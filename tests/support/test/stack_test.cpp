#include <anoesis/test/stack.hpp>

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <thread>

using anoesis::test::hostThreadStack;
using anoesis::test::runWithStack;

TEST_CASE("runWithStack: the work runs on its own thread, and the call waits for it", "[support][stack]")
{
    std::thread::id where;
    bool done = false;
    REQUIRE(runWithStack(hostThreadStack,
                         [&]
                         {
                             where = std::this_thread::get_id();
                             done = true;
                         }));
    CHECK(done);
    CHECK(where != std::this_thread::get_id());
}

TEST_CASE("runWithStack: most of the stack asked for is there", "[support][stack]")
{
    // Three quarters of it in one frame (volatile, so it is really written).
    std::size_t touched = 0;
    REQUIRE(runWithStack(hostThreadStack,
                         [&]
                         {
                             std::array<volatile unsigned char, hostThreadStack * 3 / 4> bytes{};
                             for (std::size_t i = 0; i < bytes.size(); i += 4096)
                             {
                                 bytes[i] = 1;
                                 touched += bytes[i];
                             }
                         }));
    CHECK(touched == ((hostThreadStack * 3 / 4) + 4095) / 4096);
}
