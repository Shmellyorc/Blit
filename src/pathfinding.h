#ifndef BLIT_PATHFINDING_H
#define BLIT_PATHFINDING_H

#include "value.h"

typedef struct PathGrid PathGrid;

enum { PATH_GRID_LIMIT = 4 * 1024 * 1024 };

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
    uint32_t offset; // Row-major index in the update rectangle for sparse edits.
} PathTerrain;

typedef enum { PATH_EDIT_OPEN, PATH_EDIT_BLOCK, PATH_EDIT_WEIGHT } PathEditKind;

typedef struct {
    Vec2 cell;
    double weight;
} PathEdit;

const char *path_grid_create(int64_t width, int64_t height, bool diagonals, PathCorners corners, PathGrid **result);
void path_grid_destroy(PathGrid *grid);
Vec2 path_grid_size(const PathGrid *grid);
Vec2 path_grid_origin(const PathGrid *grid);
void path_grid_movement(const PathGrid *grid, bool *diagonals, PathCorners *corners);
void path_grid_set_origin(PathGrid *grid, Vec2 origin);
bool path_grid_contains(const PathGrid *grid, Vec2 cell);
bool path_weight_valid(double weight);
const char *path_grid_block(PathGrid *grid, Vec2 cell, bool blocked);
const char *path_grid_is_blocked(const PathGrid *grid, Vec2 cell, bool *blocked);
const char *path_grid_set_weight(PathGrid *grid, Vec2 cell, double weight);
const char *path_grid_weight(const PathGrid *grid, Vec2 cell, double *weight);
const char *path_grid_edit_rect(PathGrid *grid, Rect rect, PathEditKind kind, double weight);
const char *path_grid_edit_cells(PathGrid *grid, const PathEdit *edits, size_t count, PathEditKind kind);
const char *path_grid_apply_terrain(PathGrid *grid, Vec2 start, size_t width, size_t height,
                                    const PathTerrain *terrain, size_t count);
const char *path_grid_find(PathGrid *grid, Vec2 start, Vec2 end, double radius, bool collect, GridPath *result);
/* Returns UINT32_MAX in next when there is no route. */
const char *path_grid_next_step(PathGrid *grid, Vec2 start, Vec2 end, double radius, uint32_t *next);
const char *path_grid_reachable(PathGrid *grid, Vec2 start, double max_cost, double radius, GridPath *result);
const char *path_grid_line_clear(const PathGrid *grid, Vec2 start, Vec2 end, double radius, bool *clear);
/* The returned cells are interior waypoints between the two exact positions. */
const char *path_grid_route(PathGrid *grid, Vec2 start, Vec2 end, double radius, GridPath *result);
void path_grid_smooth(PathGrid *grid, GridPath *path, double radius);
Vec2 path_grid_cell(const PathGrid *grid, uint32_t index);

#endif
