#ifndef BLIT_UI_BLUEPRINT_PROJECT_H
#define BLIT_UI_BLUEPRINT_PROJECT_H

#include "string_value.h"
#include "ui_blueprint.h"

bool ui_blueprint_path(Text path);
const char *ui_blueprint_check_project(const char *root, const FileNames *assets, StringBuilder *detail);

#endif
