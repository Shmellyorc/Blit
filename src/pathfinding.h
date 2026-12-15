#ifndef BLIT_PATHFINDING_H
#define BLIT_PATHFINDING_H

#include "value.h"

typedef struct PathGrid PathGrid;

typedef enum {
    PATH_CORNERS_STRICT, PATH_CORNERS_ONE_OPEN, PATH_CORNERS_ALLOW, PATH_CORNERS_COUNT,
} PathCorners;

typedef struct {
    const uint32_t *cells;
    size_t count;
    double cost;
    bool found;
} GridPath;

typedef struct {
    double weight;
    bool blocked;
} PathTerrain;

const char *path_grid_create(int64_t width, int64_t height, bool diagonals, PathCorners corners, PathGrid **result);
void path_grid_destroy(PathGrid *grid);
Vec2 path_grid_size(const PathGrid *grid);
Vec2 path_grid_origin(const PathGrid *grid);
void path_grid_set_origin(PathGrid *grid, Vec2 origin);
bool path_grid_contains(const PathGrid *grid, Vec2 cell);
bool path_weight_valid(double weight);
const char *path_grid_block(PathGrid *grid, Vec2 cell, bool blocked);
const char *path_grid_is_blocked(const PathGrid *grid, Vec2 cell, bool *blocked);
const char *path_grid_set_weight(PathGrid *grid, Vec2 cell, double weight);
const char *path_grid_weight(const PathGrid *grid, Vec2 cell, double *weight);
const char *path_grid_apply_terrain(PathGrid *grid, Vec2 start, size_t width, size_t height, const PathTerrain *terrain);
const char *path_grid_find(PathGrid *grid, Vec2 start, Vec2 end, bool collect, GridPath *result);
Vec2 path_grid_cell(const PathGrid *grid, uint32_t index);

#endif
