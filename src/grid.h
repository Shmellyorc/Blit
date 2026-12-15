#ifndef BLIT_GRID_H
#define BLIT_GRID_H

#include "bytecode.h"

typedef bool (*GridCellVisitor)(void *context, int64_t x, int64_t y, double fraction);

enum { GRID_GENERATION_LIMIT = 4 * 1024 * 1024 };
typedef enum { GRID_CARDINAL, GRID_ALL, GRID_CONNECTIVITY_COUNT } GridConnectivity;

bool grid_cell(Vec2 cell);
const char *grid_traverse(Vec2 start, Vec2 finish, GridCellVisitor visit, void *context);
const char *grid_generate(NativeId operation, const Value *arguments, GridCellVisitor visit, void *context);
const char *grid_query(NativeId operation, const Value *arguments, Value *result);

#endif
