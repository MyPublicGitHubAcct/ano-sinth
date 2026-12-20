// Windows only: makes a test program report its failures in the log and stop,
// never in a dialog that waits for someone to close it.
//
// MSVC's debug library reports a failed check (an iterator of the wrong
// container, an index out of range) in a message box, and Windows reports a
// crash the same way. On a CI runner nobody answers, so the test waits for
// CTest's time limit and the log says nothing. Here the debug library's
// reports go to stderr, and abort() and crashes show no dialog either.
//
// anoesis_register_tests (tests/CMakeLists.txt) builds this file into every
// Catch2 test program on Windows, as a source of the program itself, so its
// initializer always runs. Doc: docs/development/testing.md

#ifdef _WIN32

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <array>
#include <crtdbg.h>
#include <cstdlib>

namespace
{

bool reportInTheLog() noexcept
{
    static_cast<void>(SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX));
#ifdef _DEBUG
    constexpr std::array types{_CRT_WARN, _CRT_ERROR, _CRT_ASSERT};
    for (const int type : types)
    {
        static_cast<void>(_CrtSetReportMode(type, _CRTDBG_MODE_FILE | _CRTDBG_MODE_DEBUG));
        static_cast<void>(_CrtSetReportFile(type, _CRTDBG_FILE_STDERR));
    }
#endif
    static_cast<void>(_set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT));
    return true;
}

[[maybe_unused]] const bool reportsInTheLog = reportInTheLog();

} // namespace

#endif
