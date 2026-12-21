#include <anoesis/test/stack.hpp>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <pthread.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <climits> // PTHREAD_STACK_MIN
#include <cstddef>
#include <functional>

namespace anoesis::test
{
namespace
{

#ifdef _WIN32
DWORD WINAPI runWork(LPVOID context)
{
    (*static_cast<std::function<void()>*>(context))();
    return 0;
}
#else
void* runWork(void* context) // NOLINT(misc-const-correctness): pthread_create's signature
{
    (*static_cast<std::function<void()>*>(context))();
    return nullptr;
}
#endif

} // namespace

bool runWithStack(std::size_t stackBytes, const std::function<void()>& work)
{
    // A copy the thread can be handed as the APIs' void*.
    std::function<void()> task = work;
    void* const context = &task;
#ifdef _WIN32
    // A reservation, so the size is the stack's whole extent, not its first
    // commit.
    HANDLE thread = CreateThread(nullptr, stackBytes, runWork, context, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (thread == nullptr)
    {
        return false;
    }
    WaitForSingleObject(thread, INFINITE);
    CloseHandle(thread);
    return true;
#else
    const auto page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    const std::size_t rounded =
        ((std::max(stackBytes, static_cast<std::size_t>(PTHREAD_STACK_MIN)) + page - 1) / page) * page;
    pthread_attr_t attributes;
    if (pthread_attr_init(&attributes) != 0)
    {
        return false;
    }
    const bool sized = pthread_attr_setstacksize(&attributes, rounded) == 0;
    pthread_t thread{};
    const bool started = sized && pthread_create(&thread, &attributes, runWork, context) == 0;
    pthread_attr_destroy(&attributes);
    if (!started)
    {
        return false;
    }
    pthread_join(thread, nullptr);
    return true;
#endif
}

} // namespace anoesis::test
