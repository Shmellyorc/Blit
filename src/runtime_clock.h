#ifndef BLIT_RUNTIME_CLOCK_H
#define BLIT_RUNTIME_CLOCK_H

#include <stdbool.h>
#include <stdint.h>

bool runtime_clock_now(uint64_t *nanoseconds);
bool runtime_clock_thread_cpu(uint64_t *nanoseconds);
bool runtime_clock_sleep_until(uint64_t deadline);
#ifdef __EMSCRIPTEN__
void runtime_clock_wait_frame(void);
#endif

#endif
