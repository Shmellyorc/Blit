#ifndef BLIT_CRASH_REPORT_H
#define BLIT_CRASH_REPORT_H

#include "source.h"

const char *crash_report_begin(const char *path);
void crash_report_context(const Source *source, Text logical_path, Span span, Text function, Text operation);
bool crash_report_finish(int exit_status);

#endif
