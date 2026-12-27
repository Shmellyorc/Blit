#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include "native_dialog.h"
#include "paths.h"
#include "platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#endif

#ifndef _WIN32
#include <signal.h>
#include <unistd.h>
#endif

enum { DIALOG_OUTPUT_LIMIT = 128 * 1024 };

SDL_Process *instance_start(const char *entry, const char *root, char *const *arguments, size_t count,
                            char *error, size_t capacity)
{
    char *self = platform_executable();
    if (!self) {
        snprintf(error, capacity, "cannot locate the running executable");
        return NULL;
    }
    const char *argv[70];
    size_t n = 0;
    argv[n++] = self;
    if (entry) {
        argv[n++] = "--root";
        argv[n++] = root;
        argv[n++] = entry;
    }
    argv[n++] = "--";
    for (size_t i = 0; i < count; ++i) argv[n++] = arguments[i];
    argv[n] = NULL;
    SDL_Process *process = SDL_CreateProcess(argv, false);
    if (!process) snprintf(error, capacity, "%s", SDL_GetError());
    free(self);
    return process;
}

bool instance_poll(SDL_Process *process, int *status)
{
    return SDL_WaitProcess(process, false, status);
}

void instance_stop(SDL_Process **process)
{
    if (!*process) return;
    if (!SDL_WaitProcess(*process, false, NULL) && SDL_KillProcess(*process, true)) {
        SDL_WaitProcess(*process, true, NULL);
    }
    SDL_DestroyProcess(*process);
    *process = NULL;
}

struct DialogProcess {
    SDL_Process *handle;
    SDL_IOStream *stream;
    char *output;
    size_t size;
    size_t capacity;
    bool exited;
};

static const char *const dialog_names[] = {"open", "save", "folder", "message", "confirm"};

static char *dialog_text(Text text)
{
    char *out = malloc(text.length + 1);
    if (out) {
        if (text.length) {
            memcpy(out, text.data, text.length);
        }
        out[text.length] = '\0';
    }
    return out;
}

bool dialog_start(const DialogOptions *options, DialogProcess **result, char *error, size_t capacity)
{
    char *self = platform_executable();
    if (!self) {
        snprintf(error, capacity, "cannot locate the running Blit executable for the dialog host");
        return false;
    }
    DialogProcess *process = calloc(1, sizeof *process);
    char *title = dialog_text(options->title), *body = dialog_text(options->body);
    char *filter = dialog_text(options->filter), *pattern = dialog_text(options->pattern);
    if (process && title && body && filter && pattern) {
        const char *args[] = {self, BLIT_DIALOG_ARGUMENT, dialog_names[options->kind], title, body, filter, pattern, NULL};
        process->handle = SDL_CreateProcess(args, true);
        if (process->handle) {
            process->stream = SDL_GetProcessOutput(process->handle);
        }
        if (!process->stream) {
            snprintf(error, capacity, "%s", SDL_GetError());
        }
    } else {
        snprintf(error, capacity, "out of memory starting native dialog");
    }
    free(self);
    free(title);
    free(body);
    free(filter);
    free(pattern);
    if (!process || !process->stream) {
        dialog_destroy(process);
        return false;
    }
    *result = process;
    return true;
}

static bool collect_output(DialogProcess *process, Text *error)
{
    char chunk[4096];
    size_t count;
    while ((count = SDL_ReadIO(process->stream, chunk, sizeof chunk))) {
        if (count > DIALOG_OUTPUT_LIMIT - process->size) {
            *error = text_from_cstr("native dialog response exceeds the supported length");
            return false;
        }
        size_t need = process->size + count + 1;
        if (need > process->capacity) {
            size_t capacity = process->capacity ? process->capacity * 2 : sizeof chunk + 1;
            char *output = realloc(process->output, need > capacity ? need : capacity);
            if (!output) {
                *error = text_from_cstr("out of memory reading native dialog response");
                return false;
            }
            process->output = output;
            process->capacity = need > capacity ? need : capacity;
        }
        memcpy(process->output + process->size, chunk, count);
        process->size += count;
        process->output[process->size] = '\0';
    }
    if (SDL_GetIOStatus(process->stream) == SDL_IO_STATUS_ERROR) {
        *error = text_from_cstr("could not read the native dialog host response");
        return false;
    }
    return true;
}

DialogReply dialog_poll(DialogProcess *process, Text *text)
{
    if (!collect_output(process, text)) {
        return DIALOG_ERROR;
    }
    int code = -255;
    if (!SDL_WaitProcess(process->handle, false, &code)) {
        return DIALOG_WAIT;
    }
    process->exited = true;
    if (!collect_output(process, text)) {
        return DIALOG_ERROR;
    }
    if (code == 0 && process->size && !memchr(process->output, '\0', process->size)) {
        *text = (Text){process->output + 1, process->size - 1};
        switch (process->output[0]) {
        case 'P': if (text->length) return DIALOG_PATH; break;
        case 'Y': if (!text->length) return DIALOG_ACCEPTED; break;
        case 'N': if (!text->length) return DIALOG_DECLINED; break;
        case 'C': if (!text->length) return DIALOG_CANCELED; break;
        case 'E': if (text->length) return DIALOG_ERROR; break;
        }
    }
    *text = text_from_cstr("native dialog host exited without a valid response");
    return DIALOG_ERROR;
}

void dialog_destroy(DialogProcess *process)
{
    if (!process) {
        return;
    }
    if (process->handle) {
        if (!process->exited && !SDL_WaitProcess(process->handle, false, NULL)) {
#ifndef _WIN32
            Sint64 pid = SDL_GetNumberProperty(SDL_GetProcessProperties(process->handle), SDL_PROP_PROCESS_PID_NUMBER, 0);
            if (pid > 0 && pid <= INT32_MAX) {
                /* The dialog host starts a fresh group for desktop helpers such as Zenity. */
                kill(-(pid_t)pid, SIGKILL);
            }
#endif
            if (SDL_KillProcess(process->handle, true)) {
                SDL_WaitProcess(process->handle, true, NULL);
            } else {
                SDL_WaitProcess(process->handle, false, NULL);
            }
        }
        SDL_DestroyProcess(process->handle);
    }
    free(process->output);
    free(process);
}

typedef struct {
    SDL_AtomicInt complete;
    char status;
    char *text;
} FileReply;

static void file_reply(void *opaque, const char *const *files, int filter)
{
    (void)filter;
    FileReply *reply = opaque;
    const char *path = files ? files[0] : NULL;
    bool selected = path && *path;
    reply->status = !files ? 'E' : selected ? 'P' : 'C';
    reply->text = SDL_strdup(!files ? SDL_GetError() : selected ? path : "");
    if (!reply->text) {
        reply->status = 'E';
    }
    SDL_SetAtomicInt(&reply->complete, 1);
}

static int write_reply(char status, const char *text)
{
    return fputc(status, stdout) == EOF || (text && fputs(text, stdout) == EOF) || fflush(stdout) != 0;
}

static int file_dialog(DialogKind kind, const char *title, const char *location, const char *filter, const char *pattern)
{
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        return write_reply('E', SDL_GetError());
    }
    SDL_DialogFileFilter filters[] = {{filter, pattern}};
    SDL_PropertiesID props = SDL_CreateProperties();
    bool ready = props && SDL_SetStringProperty(props, SDL_PROP_FILE_DIALOG_TITLE_STRING, title);
    if (ready && *location) {
        ready = SDL_SetStringProperty(props, SDL_PROP_FILE_DIALOG_LOCATION_STRING, location);
    }
    if (ready && *filter) {
        ready = SDL_SetPointerProperty(props, SDL_PROP_FILE_DIALOG_FILTERS_POINTER, filters) &&
                SDL_SetNumberProperty(props, SDL_PROP_FILE_DIALOG_NFILTERS_NUMBER, 1);
    }
    FileReply response = {0};
    int status;
    if (ready) {
        static const SDL_FileDialogType types[] = {SDL_FILEDIALOG_OPENFILE, SDL_FILEDIALOG_SAVEFILE, SDL_FILEDIALOG_OPENFOLDER};
        SDL_ShowFileDialogWithProperties(types[kind], file_reply, &response, props);
        SDL_DestroyProperties(props);
        while (!SDL_GetAtomicInt(&response.complete)) {
            SDL_PumpEvents();
            SDL_Delay(10);
        }
        const char *text = response.text;
        if (!text || (response.status == 'E' && !*text)) {
            text = "native file dialog failed";
        }
        status = write_reply(response.status, text);
        SDL_free(response.text);
    } else {
        status = write_reply('E', SDL_GetError());
        SDL_DestroyProperties(props);
    }
    SDL_Quit();
    return status;
}

int dialog_host(int argc, char **args)
{
    if (argc != 5) {
        return EXIT_FAILURE;
    }
#ifdef _WIN32
    if (_setmode(_fileno(stdout), _O_BINARY) < 0) {
        return EXIT_FAILURE;
    }
#else
    if (setpgid(0, 0) != 0) {
        return write_reply('E', "cannot isolate the dialog host process group");
    }
#endif
    SDL_SetMainReady();
    size_t kind = 0;
    while (kind < sizeof dialog_names / sizeof dialog_names[0] && strcmp(args[0], dialog_names[kind])) {
        ++kind;
    }
    if (kind <= DIALOG_OPEN_FOLDER) {
#ifdef _WIN32
        // The Windows shell expects backslashes in the initial directory.
        for (char *c = args[2]; *c; ++c) {
            if (*c == '/') {
                *c = '\\';
            }
        }
#endif
        return file_dialog((DialogKind)kind, args[1], args[2], args[3], args[4]);
    }
    if (kind != DIALOG_MESSAGE && kind != DIALOG_CONFIRM) {
        return EXIT_FAILURE;
    }
    bool confirm = kind == DIALOG_CONFIRM;
    const SDL_MessageBoxButtonData buttons[] = {
        {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 1, confirm ? "Yes" : "OK"},
        {0, 2, "No"},
        {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "Cancel"},
    };
    SDL_MessageBoxData box = {
        .flags = SDL_MESSAGEBOX_INFORMATION, .title = args[1], .message = args[2],
        .numbuttons = confirm ? 3 : 1, .buttons = buttons,
    };
    int button = -1;
    if (!SDL_ShowMessageBox(&box, &button)) {
        return write_reply('E', SDL_GetError());
    }
    return write_reply(button == 1 ? 'Y' : button == 2 ? 'N' : 'C', NULL);
}
