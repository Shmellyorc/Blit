#include "pathfinding.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

enum { PATH_GRID_LIMIT = 4 * 1024 * 1024 };

static const double diagonal_cost = 1.4142135623730950488;
static const char *const invalid_cell = "expected an integral coordinate inside the path grid";

typedef struct {
    double cost;
    double rank;
    uint32_t parent;
    uint32_t queue_index;
    uint32_t generation;
} SearchNode;

struct PathGrid {
    double *weights;
    uint8_t *blocked;
    SearchNode *nodes;
    uint32_t *queue;
    uint32_t *path;
    size_t queue_count;
    size_t queue_capacity;
    size_t path_capacity;
    double heuristic_weight;
    Vec2 origin;
    uint32_t generation;
    uint32_t width;
    uint32_t height;
    bool diagonals;
    PathCorners corners;
};

const char *path_grid_create(int64_t width, int64_t height, bool diagonals, PathCorners corners, PathGrid **result)
{
    if (width <= 0 || height <= 0 || width > PATH_GRID_LIMIT || height > PATH_GRID_LIMIT / width) {
        return "path grid needs positive dimensions with at most 4194304 cells";
    }
    PathGrid *grid = calloc(1, sizeof *grid);
    if (!grid) {
        return "out of memory creating path grid";
    }
    grid->width = (uint32_t)width;
    grid->height = (uint32_t)height;
    grid->diagonals = diagonals;
    grid->corners = corners;
    grid->heuristic_weight = 1;
    *result = grid;
    return NULL;
}

void path_grid_destroy(PathGrid *grid)
{
    if (grid) {
        free(grid->weights);
        free(grid->blocked);
        free(grid->nodes);
        free(grid->queue);
        free(grid->path);
        free(grid);
    }
}

Vec2 path_grid_size(const PathGrid *grid)
{
    return (Vec2){grid->width, grid->height};
}

Vec2 path_grid_origin(const PathGrid *grid)
{
    return grid->origin;
}

void path_grid_set_origin(PathGrid *grid, Vec2 origin)
{
    grid->origin = origin;
}

bool path_grid_contains(const PathGrid *grid, Vec2 cell)
{
    return cell.x >= 0 && cell.y >= 0 && cell.x < grid->width && cell.y < grid->height &&
           cell.x == trunc(cell.x) && cell.y == trunc(cell.y);
}

static uint32_t cell_index(const PathGrid *grid, Vec2 cell)
{
    return (uint32_t)cell.x + (uint32_t)cell.y * grid->width;
}

Vec2 path_grid_cell(const PathGrid *grid, uint32_t index)
{
    return (Vec2){index % grid->width, index / grid->width};
}

static bool is_blocked(const PathGrid *grid, uint32_t cell)
{
    return grid->blocked && (grid->blocked[cell / 8] & (1u << (cell % 8))) != 0;
}

static void set_blocked(PathGrid *grid, uint32_t index, bool blocked)
{
    uint8_t bit = (uint8_t)(1u << (index % 8));
    if (blocked) {
        grid->blocked[index / 8] |= bit;
    } else {
        grid->blocked[index / 8] &= (uint8_t)~bit;
    }
}

const char *path_grid_block(PathGrid *grid, Vec2 cell, bool blocked)
{
    if (!path_grid_contains(grid, cell)) {
        return invalid_cell;
    }
    if (!grid->blocked) {
        if (!blocked) {
            return NULL;
        }
        size_t bytes = ((size_t)grid->width * grid->height + 7) / 8;
        grid->blocked = calloc(bytes, 1);
        if (!grid->blocked) {
            return "out of memory storing path obstacles";
        }
    }
    set_blocked(grid, cell_index(grid, cell), blocked);
    return NULL;
}

const char *path_grid_is_blocked(const PathGrid *grid, Vec2 cell, bool *blocked)
{
    if (!path_grid_contains(grid, cell)) {
        return invalid_cell;
    }
    *blocked = is_blocked(grid, cell_index(grid, cell));
    return NULL;
}

static double cell_weight(const PathGrid *grid, uint32_t cell)
{
    return grid->weights && grid->weights[cell] != 0 ? grid->weights[cell] : 1;
}

bool path_weight_valid(double weight)
{
    return weight >= 0.000001 && weight <= 1000000;
}

const char *path_grid_set_weight(PathGrid *grid, Vec2 cell, double weight)
{
    if (!path_grid_contains(grid, cell)) {
        return invalid_cell;
    }
    if (!path_weight_valid(weight)) {
        return "path terrain weight must be in 0.000001..1000000";
    }
    if (!grid->weights) {
        if (weight == 1) {
            return NULL;
        }
        grid->weights = calloc((size_t)grid->width * grid->height, sizeof *grid->weights);
        if (!grid->weights) {
            return "out of memory storing path terrain weights";
        }
    }
    grid->weights[cell_index(grid, cell)] = weight;
    grid->heuristic_weight = fmin(grid->heuristic_weight, weight);
    return NULL;
}

const char *path_grid_apply_terrain(PathGrid *grid, Vec2 start, size_t width, size_t height, const PathTerrain *terrain)
{
    if (!width || !height || !path_grid_contains(grid, start) ||
        width > grid->width - (uint32_t)start.x || height > grid->height - (uint32_t)start.y) {
        return "navigation terrain is outside the path grid";
    }
    bool needs_blocked = false, needs_weights = false;
    double min_weight = 1;
    for (size_t i = 0; i < width * height; ++i) {
        if (terrain[i].weight != 0) {
            if (!path_weight_valid(terrain[i].weight)) {
                return "path terrain weight must be in 0.000001..1000000";
            }
            needs_weights |= terrain[i].weight != 1;
            min_weight = fmin(min_weight, terrain[i].weight);
        }
        needs_blocked |= terrain[i].blocked;
    }
    size_t cells = (size_t)grid->width * grid->height;
    uint8_t *blocked = grid->blocked;
    double *weights = grid->weights;
    if (!blocked && needs_blocked) {
        blocked = calloc((cells + 7) / 8, 1);
        if (!blocked) {
            return "out of memory storing path obstacles";
        }
    }
    if (!weights && needs_weights) {
        weights = calloc(cells, sizeof *weights);
        if (!weights) {
            if (blocked != grid->blocked) {
                free(blocked);
            }
            return "out of memory storing path terrain weights";
        }
    }
    grid->blocked = blocked;
    grid->weights = weights;
    uint32_t index = cell_index(grid, start);
    for (size_t y = 0; y < height; ++y, index += grid->width) {
        for (size_t x = 0; x < width; ++x) {
            PathTerrain cell = terrain[y * width + x];
            if (blocked) {
                set_blocked(grid, index + (uint32_t)x, cell.blocked);
            }
            if (weights) {
                weights[index + x] = cell.weight;
            }
        }
    }
    grid->heuristic_weight = width * height == cells ? min_weight : fmin(grid->heuristic_weight, min_weight);
    return NULL;
}

const char *path_grid_weight(const PathGrid *grid, Vec2 cell, double *weight)
{
    if (!path_grid_contains(grid, cell)) {
        return invalid_cell;
    }
    *weight = cell_weight(grid, cell_index(grid, cell));
    return NULL;
}

static double heuristic(const PathGrid *grid, uint32_t x, uint32_t y, uint32_t goal_x, uint32_t goal_y)
{
    uint32_t horizontal = x > goal_x ? x - goal_x : goal_x - x;
    uint32_t vertical = y > goal_y ? y - goal_y : goal_y - y;
    uint32_t diagonal = grid->diagonals ? (horizontal < vertical ? horizontal : vertical) : 0;
    double distance = horizontal + vertical - 2 * diagonal + diagonal * diagonal_cost;
    return distance * grid->heuristic_weight;
}

static bool ranks_before(const PathGrid *grid, uint32_t first, uint32_t second)
{
    const SearchNode *a = grid->nodes + first, *b = grid->nodes + second;
    if (a->rank != b->rank) {
        return a->rank < b->rank;
    }
    return a->cost == b->cost ? first < second : a->cost > b->cost;
}

static void queue_put(PathGrid *grid, uint32_t index, uint32_t cell)
{
    grid->queue[index] = cell;
    grid->nodes[cell].queue_index = index;
}

static bool queue_push(PathGrid *grid, uint32_t cell)
{
    uint32_t index = grid->nodes[cell].queue_index;
    if (index == UINT32_MAX) {
        if (!reserve(&grid->queue, &grid->queue_capacity, grid->queue_count + 1, sizeof *grid->queue)) {
            return false;
        }
        index = (uint32_t)grid->queue_count++;
    }
    while (index) {
        uint32_t parent = (index - 1) / 2;
        uint32_t previous = grid->queue[parent];
        if (!ranks_before(grid, cell, previous)) {
            break;
        }
        queue_put(grid, index, previous);
        index = parent;
    }
    queue_put(grid, index, cell);
    return true;
}

static void queue_lower(PathGrid *grid, uint32_t index, uint32_t cell)
{
    uint32_t child = index * 2 + 1;
    while (child < grid->queue_count) {
        if (child + 1 < grid->queue_count && ranks_before(grid, grid->queue[child + 1], grid->queue[child])) {
            ++child;
        }
        if (!ranks_before(grid, grid->queue[child], cell)) {
            break;
        }
        queue_put(grid, index, grid->queue[child]);
        index = child;
        child = index * 2 + 1;
    }
    queue_put(grid, index, cell);
}

static uint32_t queue_pop(PathGrid *grid)
{
    uint32_t cell = grid->queue[0];
    uint32_t last = grid->queue[--grid->queue_count];
    if (grid->queue_count) {
        queue_lower(grid, 0, last);
    }
    grid->nodes[cell].queue_index = UINT32_MAX;
    return cell;
}

static bool open_node(PathGrid *grid, uint32_t cell, uint32_t parent, double cost, double remaining)
{
    SearchNode *node = grid->nodes + cell;
    double rank = cost + remaining;
    bool same_rank = false;
    if (node->generation == grid->generation) {
        if (cost >= node->cost) {
            return true;
        }
        same_rank = rank == node->rank && node->queue_index != UINT32_MAX;
    } else {
        node->generation = grid->generation;
        node->queue_index = UINT32_MAX;
    }
    node->parent = parent;
    node->cost = cost;
    node->rank = rank;
    if (same_rank) {
        queue_lower(grid, node->queue_index, cell);
        return true;
    }
    return queue_push(grid, cell);
}

static bool visit_neighbors(PathGrid *grid, uint32_t cell, uint32_t goal_x, uint32_t goal_y)
{
    static const int8_t steps[][2] = {{1, 0}, {0, 1}, {-1, 0}, {0, -1},
                                     {1, 1}, {-1, 1}, {-1, -1}, {1, -1}};
    int x = (int)(cell % grid->width), y = (int)(cell / grid->width);
    unsigned count = grid->diagonals ? 8 : 4;
    for (unsigned i = 0; i < count; ++i) {
        int next_x = x + steps[i][0], next_y = y + steps[i][1];
        if (next_x < 0 || next_y < 0 || (uint32_t)next_x >= grid->width || (uint32_t)next_y >= grid->height) {
            continue;
        }
        uint32_t neighbor = (uint32_t)next_y * grid->width + (uint32_t)next_x;
        if (is_blocked(grid, neighbor)) {
            continue;
        }
        bool diagonal = i >= 4;
        if (diagonal && grid->corners != PATH_CORNERS_ALLOW) {
            bool x_blocked = is_blocked(grid, (uint32_t)y * grid->width + (uint32_t)next_x);
            bool y_blocked = is_blocked(grid, (uint32_t)next_y * grid->width + (uint32_t)x);
            if (grid->corners == PATH_CORNERS_STRICT ? x_blocked || y_blocked : x_blocked && y_blocked) {
                continue;
            }
        }
        double cost = grid->nodes[cell].cost + cell_weight(grid, neighbor) * (diagonal ? diagonal_cost : 1);
        if (!open_node(grid, neighbor, cell, cost, heuristic(grid, (uint32_t)next_x, (uint32_t)next_y, goal_x, goal_y))) {
            return false;
        }
    }
    return true;
}

static const char *finish_path(PathGrid *grid, uint32_t goal, bool collect, GridPath *result)
{
    if (!collect) {
        *result = (GridPath){.cost = grid->nodes[goal].cost, .found = true};
        return NULL;
    }
    size_t count = 0;
    for (uint32_t cell = goal; cell != UINT32_MAX; cell = grid->nodes[cell].parent) {
        ++count;
    }
    if (!reserve(&grid->path, &grid->path_capacity, count, sizeof *grid->path)) {
        return "out of memory collecting the path";
    }
    size_t index = count;
    for (uint32_t cell = goal; cell != UINT32_MAX; cell = grid->nodes[cell].parent) {
        grid->path[--index] = cell;
    }
    *result = (GridPath){grid->path, count, grid->nodes[goal].cost, true};
    return NULL;
}

const char *path_grid_find(PathGrid *grid, Vec2 start, Vec2 end, bool collect, GridPath *result)
{
    *result = (GridPath){0};
    if (!path_grid_contains(grid, start) || !path_grid_contains(grid, end)) {
        return invalid_cell;
    }
    uint32_t first = cell_index(grid, start), goal = cell_index(grid, end);
    if (is_blocked(grid, first) || is_blocked(grid, goal)) {
        return NULL;
    }
    if (first == goal) {
        if (collect) {
            if (!reserve(&grid->path, &grid->path_capacity, 1, sizeof *grid->path)) {
                return "out of memory collecting the path";
            }
            grid->path[0] = first;
            *result = (GridPath){grid->path, 1, 0, true};
        } else {
            *result = (GridPath){.found = true};
        }
        return NULL;
    }
    size_t cells = (size_t)grid->width * grid->height;
    if (!grid->nodes) {
        grid->nodes = calloc(cells, sizeof *grid->nodes);
        if (!grid->nodes) {
            return "out of memory allocating path search workspace";
        }
    }
    if (!++grid->generation) {
        memset(grid->nodes, 0, cells * sizeof *grid->nodes);
        ++grid->generation;
    }
    grid->queue_count = 0;
    uint32_t goal_x = (uint32_t)end.x, goal_y = (uint32_t)end.y;
    if (!open_node(grid, first, UINT32_MAX, 0, heuristic(grid, (uint32_t)start.x, (uint32_t)start.y, goal_x, goal_y))) {
        return "out of memory opening the path search queue";
    }
    while (grid->queue_count) {
        uint32_t cell = queue_pop(grid);
        if (cell == goal) {
            return finish_path(grid, goal, collect, result);
        }
        if (!visit_neighbors(grid, cell, goal_x, goal_y)) {
            return "out of memory growing the path search queue";
        }
    }
    return NULL;
}
