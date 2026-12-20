#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include "runtime_clock.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <errno.h>
#include <time.h>
#endif
#ifdef __EMSCRIPTEN__
#include <emscripten.h>

EM_ASYNC_JS(void, runtime_clock_wait_frame, (void), {
    await new Promise(requestAnimationFrame);
})
#endif

#define NS_PER_SECOND UINT64_C(1000000000)

bool runtime_clock_now(uint64_t *nanoseconds)
{
#ifdef _WIN32
    LARGE_INTEGER counter, frequency;
    if (!QueryPerformanceFrequency(&frequency) || !QueryPerformanceCounter(&counter) ||
        frequency.QuadPart <= 0 || counter.QuadPart < 0) {
        return false;
    }
    long double elapsed = (long double)counter.QuadPart * NS_PER_SECOND / (long double)frequency.QuadPart;
    if (elapsed >= 0x1p64L) {
        return false;
    }
    *nanoseconds = (uint64_t)elapsed;
#else
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0 || now.tv_sec < 0 ||
        (uint64_t)now.tv_sec > (UINT64_MAX - (uint64_t)now.tv_nsec) / NS_PER_SECOND) {
        return false;
    }
    *nanoseconds = (uint64_t)now.tv_sec * NS_PER_SECOND + (uint64_t)now.tv_nsec;
#endif
    return true;
}

bool runtime_clock_thread_cpu(uint64_t *nanoseconds)
{
#ifdef _WIN32
    FILETIME created, exited, kernel, user;
    if (!GetThreadTimes(GetCurrentThread(), &created, &exited, &kernel, &user)) {
        return false;
    }
    uint64_t kernel_ticks = (uint64_t)kernel.dwHighDateTime << 32 | kernel.dwLowDateTime;
    uint64_t user_ticks = (uint64_t)user.dwHighDateTime << 32 | user.dwLowDateTime;
    if (user_ticks > UINT64_MAX / 100 || kernel_ticks > UINT64_MAX / 100 - user_ticks) {
        return false;
    }
    *nanoseconds = (kernel_ticks + user_ticks) * 100;
    return true;
#elif defined(CLOCK_THREAD_CPUTIME_ID)
    struct timespec cpu;
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &cpu) != 0 || cpu.tv_sec < 0 ||
        (uint64_t)cpu.tv_sec > (UINT64_MAX - (uint64_t)cpu.tv_nsec) / NS_PER_SECOND) {
        return false;
    }
    *nanoseconds = (uint64_t)cpu.tv_sec * NS_PER_SECOND + (uint64_t)cpu.tv_nsec;
    return true;
#else
    (void)nanoseconds;
    return false;
#endif
}

bool runtime_clock_sleep_until(uint64_t deadline)
{
    uint64_t now;
    while (runtime_clock_now(&now)) {
        if (now >= deadline) {
            return true;
        }
        uint64_t remaining = deadline - now;
#ifdef _WIN32
        uint64_t milliseconds = remaining / UINT64_C(1000000) +
            (remaining % UINT64_C(1000000) != 0);
        Sleep((DWORD)(milliseconds < UINT32_MAX ? milliseconds : UINT32_MAX - 1));
#elif defined(__EMSCRIPTEN__)
        uint64_t milliseconds = remaining / UINT64_C(1000000) +
            (remaining % UINT64_C(1000000) != 0);
        emscripten_sleep((unsigned)(milliseconds < INT32_MAX ? milliseconds : INT32_MAX));
#else
        struct timespec request = {(time_t)(remaining / NS_PER_SECOND),
                                   (long)(remaining % NS_PER_SECOND)};
        if (nanosleep(&request, NULL) != 0 && errno != EINTR) {
            return false;
        }
#endif
    }
    return false;
}
