#include "program_image.h"

#include <stdlib.h>
#include <string.h>

int blit_cli(int argc, char **argv)
{
    int first = argc > 1 && strcmp(argv[1], "--debug") == 0 ? 2 : 1;
    if (argc - first < 2) {
        return 2;
    }
    Program program = {.debug_info = first == 2};
    Diagnostic diag = {0};
    bool ok = program_load(&program, argv[first], NULL, &diag) && program_compile(&program, &diag);
    for (int i = first + 2; ok && i < argc; ++i) {
        Program stage = {0};
        Module *scene = NULL;
        ok = program_stage_scene(&stage, &program, &program.types, text_from_cstr(argv[i]), &scene, &diag);
        if (ok && stage.root) {
            program_commit_extension(&program, &stage);
        }
        if (!ok) {
            diagnostic_print(stderr, &diag);
            diag = (Diagnostic){0};
        }
        program_destroy(&stage);
    }
    FileBytes image = {0};
    if (ok) {
        ok = program_image_write(&program, &image, &diag);
        if (ok) {
            int failure = file_replace_bytes(argv[first + 1], image.data, image.count);
            if (failure) {
                fprintf(stderr, "%s\n", strerror(failure));
                ok = false;
            }
        }
    }
    diagnostic_print(stderr, &diag);
    free(image.data);
    program_destroy(&program);
    return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}
