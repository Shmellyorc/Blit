#include "paths.h"

#include <stdlib.h>

int blit_cli(int argc, char **argv);

#ifdef _WIN32
#ifdef BLIT_GUI_ENTRY
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#endif

static int wide_cli(int argc, wchar_t **wide)
{
    char **argv = calloc((size_t)argc, sizeof *argv);
    int status = EXIT_FAILURE;
    if (!argv) {
        fputs("error[BL0001]: out of memory\n", stderr);
        return status;
    }
    int i;
    for (i = 0; i < argc; ++i) {
        argv[i] = path_wide_to_utf8(wide[i]);
        if (!argv[i]) {
            fputs("error[BL3001]: cannot read command-line arguments as UTF-8\n", stderr);
            break;
        }
    }
    if (i == argc) {
        status = blit_cli(argc, argv);
    }
    while (i) {
        free(argv[--i]);
    }
    free(argv);
    return status;
}

#ifdef BLIT_GUI_ENTRY
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE previous, PWSTR command, int show)
{
    (void)instance;
    (void)previous;
    (void)command;
    (void)show;
    int argc;
    wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) {
        return EXIT_FAILURE;
    }
    int status = wide_cli(argc, argv);
    LocalFree(argv);
    return status;
}
#else
int wmain(int argc, wchar_t **wide)
{
    return wide_cli(argc, wide);
}
#endif
#else
int main(int argc, char **argv)
{
    return blit_cli(argc, argv);
}
#endif
