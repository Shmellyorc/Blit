#ifndef BLIT_NATIVE_DIALOG_H
#define BLIT_NATIVE_DIALOG_H

#include "value.h"

#define BLIT_DIALOG_ARGUMENT "--native-dialog"

typedef enum {
    DIALOG_OPEN_FILE, DIALOG_SAVE_FILE, DIALOG_OPEN_FOLDER, DIALOG_MESSAGE, DIALOG_CONFIRM,
} DialogKind;

typedef enum {
    DIALOG_WAIT, DIALOG_PATH, DIALOG_ACCEPTED, DIALOG_DECLINED, DIALOG_CANCELED, DIALOG_ERROR,
} DialogReply;

typedef struct DialogProcess DialogProcess;

typedef struct {
    DialogKind kind;
    Text title;
    Text body;
    Text filter;
    Text pattern;
} DialogOptions;

bool dialog_start(const DialogOptions *options, DialogProcess **process, char *error, size_t capacity);
DialogReply dialog_poll(DialogProcess *process, Text *text);
void dialog_destroy(DialogProcess *process);
int dialog_host(int argc, char **args);

typedef struct SDL_Process SDL_Process;
SDL_Process *instance_start(const char *entry, const char *root, char *const *arguments, size_t count,
                            char *error, size_t capacity);
bool instance_poll(SDL_Process *process, int *status);
void instance_stop(SDL_Process **process);

#endif
