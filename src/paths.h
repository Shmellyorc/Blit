#ifndef BLIT_PATHS_H
#define BLIT_PATHS_H

#include "source.h"

char *path_real(const char *path, bool directory);
FILE *path_open_read(const char *path);
char *path_directory(const char *path);
char *path_combine(const char *base, Text tail);
bool path_contains(const char *base, const char *canonical_path);

const char *path_normalize(Text input, char **result);
const char *path_join(Text base, Text tail, char **result);
const char *path_project(const char *root, Text input, char **result);
size_t path_root_length(const char *normalized);
const char *path_format_error(char *out, size_t size, Text path, const char *reason);
Text path_diagnostic_suffix(Text path, size_t limit);
Text path_basename(const char *normalized);
Text path_dirname(const char *normalized);
Text path_extension(const char *normalized);

#ifdef _WIN32
wchar_t *text_utf8_to_wide(const char *text);
wchar_t *path_utf8_to_wide(const char *path);
char *path_wide_to_utf8(const wchar_t *wide);
void path_normalize_unc_server(char *path);
#endif

#endif
