#ifndef BLIT_PROGRAM_IMAGE_H
#define BLIT_PROGRAM_IMAGE_H

#include "file_system.h"
#include "program.h"

// Keep the marker in each player binary, including every Universal slice.
#define BLIT_STRING_ADDITION_MARKER "Blit player runtime level 2 (string addition)"
#define BLIT_SCENE_INSPECTION_MARKER "Blit player runtime level 3 (scene inspection)"

#define BLIT_IMAGE_LIMIT ((size_t)128 * 1024 * 1024)

bool program_image_write(Program *program, FileBytes *image, Diagnostic *diag);
bool program_image_read(Program *program, const FileBytes *image, const char *root, bool xpack, Diagnostic *diag);
int program_image_read_file(const char *path, FileBytes *image);

#endif
