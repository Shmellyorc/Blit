#ifndef BLIT_PLATFORM_H
#define BLIT_PLATFORM_H

#include "file_system.h"

typedef enum { HOST_UNKNOWN, HOST_LINUX, HOST_WINDOWS, HOST_MACOS, HOST_WEB, HOST_PLATFORM_COUNT } HostPlatform;
typedef enum {
    ARCH_UNKNOWN, ARCH_X64, ARCH_ARM64, ARCH_X86, ARCH_ARM32, ARCH_RISCV64,
    ARCH_WASM32, ARCH_WASM64, HOST_ARCH_COUNT,
} HostArchitecture;

typedef struct {
    int64_t *processes;
    size_t count;
    size_t capacity;
} HostProcesses;

typedef struct {
    int64_t total;
    int64_t available;
} HostMemory;

typedef struct {
    unsigned percentage;
    bool charging;
} HostBattery;

HostPlatform platform_id(void);
Text platform_tag(HostPlatform platform);
HostArchitecture platform_architecture(void);
char *platform_executable(void);
int64_t platform_cpu_count(void);
bool platform_memory(HostMemory *result);
char *platform_language(void);
bool platform_battery(HostBattery *result);
bool platform_url(Text target);
int platform_open(HostProcesses *state, const char *target, bool directory);
void platform_reap(HostProcesses *state);
void platform_close_processes(HostProcesses *state);
int platform_clipboard_read(FileBytes *result, bool *has_text);
int platform_clipboard_write(Text text);

#endif
