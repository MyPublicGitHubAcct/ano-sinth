// Test support: runs code on a thread with a stack of a given size, as a
// host's thread would give the plugin.

#pragma once

#include <cstddef>
#include <functional>

namespace anoesis::test
{

/// macOS's default for a secondary thread, and half of Windows' default: a
/// stack a host's thread may well give a plugin.
inline constexpr std::size_t hostThreadStack = std::size_t{512} * 1024;

/// Runs `work` on a new thread whose stack is `stackBytes` (rounded up to the
/// system's page and minimum), and waits for it. False if the thread could
/// not be started. A stack overflow in `work` ends the test program, as it
/// would end a host: the test fails with a crash, not a message.
[[nodiscard]] bool runWithStack(std::size_t stackBytes, const std::function<void()>& work);

} // namespace anoesis::test
