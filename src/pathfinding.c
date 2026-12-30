#include "pathfinding.h"

#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static const double diagonal_cost = 1.4142135623730950488;
static const char *const invalid_radius = "radius must be finite and nonnegative";
static const char *const invalid_cell = "expected an integral coordinate inside the path grid";
static const char *const invalid_weight = "path terrain weight must be in 0.000001..1000000";

typedef struct {
    double cost;
    double rank;
    uint32_t parent;
    uint32_t queue_index;
    uint32_t generation;
    float remainder;
} SearchNode;

typedef struct {
    uint32_t x, y;
    double max_cost;
    double radius;
    bool directed;
    bool reverse;
} SearchTarget;

typedef struct {
    int x, y;
} StepOffset;

typedef struct {
    StepOffset *offsets;
    size_t capacity, straight, count;
    double radius;
} StepMask;

struct PathGrid {
    StepMask steps;
    double *weights;
    uint8_t *blocked;
    SearchNode *nodes;
    uint32_t *queue;
    uint32_t *path;
    size_t queue_count;
    size_t queue_capacity;
    size_t path_capacity;
    size_t weighted_cells;
    size_t light_cells;
    double heuristic_weight;
    double reverse_radius;
    Vec2 origin;
    uint32_t generation;
    uint32_t reverse_goal;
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
    grid->reverse_goal = UINT32_MAX;
    *result = grid;
    return NULL;
}

void path_grid_destroy(PathGrid *grid)
{
    if (grid) {
        free(grid->steps.offsets);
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

void path_grid_movement(const PathGrid *grid, bool *diagonals, PathCorners *corners)
{
    *diagonals = grid->diagonals;
    *corners = grid->corners;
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

// Return the bits that changed so a batch can invalidate the shared search once.
static uint8_t set_blocked_mask(uint8_t *byte, uint8_t mask, bool blocked)
{
    uint8_t target = blocked ? UINT8_MAX : 0;
    uint8_t changed = (uint8_t)((*byte ^ target) & mask);
    *byte ^= changed;
    return changed;
}

static uint8_t set_blocked(uint8_t *bits, uint32_t index, bool blocked)
{
    return set_blocked_mask(&bits[index / 8], (uint8_t)(1u << (index % 8)), blocked);
}

static void set_blocked_span(PathGrid *grid, uint32_t index, uint32_t count, bool blocked)
{
    uint8_t changed = 0;
    uint32_t offset = index % 8;
    if (offset) {
        uint32_t head = 8 - offset;
        if (head > count) {
            head = count;
        }
        uint8_t mask = (uint8_t)(((1u << head) - 1) << offset);
        changed = set_blocked_mask(&grid->blocked[index / 8], mask, blocked);
        index += head;
        count -= head;
    }
    uint32_t bytes = count / 8;
    if (bytes) {
        uint8_t *span = grid->blocked + index / 8;
        uint8_t value = blocked ? UINT8_MAX : 0;
        // A uniform span starts with the expected byte and equals itself shifted by one.
        if (changed || grid->reverse_goal == UINT32_MAX || span[0] != value ||
            (bytes > 1 && memcmp(span, span + 1, bytes - 1) != 0)) {
            changed = 1;
            memset(span, value, bytes);
        }
        index += bytes * 8;
        count %= 8;
    }
    if (count) {
        changed |= set_blocked_mask(&grid->blocked[index / 8], (uint8_t)((1u << count) - 1), blocked);
    }
    if (changed) {
        grid->reverse_goal = UINT32_MAX;
    }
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

static void store_weight(PathGrid *grid, uint32_t index, double weight)
{
    double previous = grid->weights[index];
    weight = weight == 1 ? 0 : weight;
    if (previous != weight) {
        grid->reverse_goal = UINT32_MAX;
        grid->weighted_cells = grid->weighted_cells - (previous != 0) + (weight != 0);
        grid->light_cells = grid->light_cells - (previous > 0 && previous < 1) + (weight > 0 && weight < 1);
        grid->weights[index] = weight;
    }
}

static void update_minimum(PathGrid *grid, double minimum, bool whole)
{
    grid->heuristic_weight = !grid->light_cells ? 1 :
        whole ? minimum : fmin(grid->heuristic_weight, minimum);
}

static const char *prepare_edit(PathGrid *grid, bool needs_blocked, bool needs_weights)
{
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
    return NULL;
}

const char *path_grid_edit_rect(PathGrid *grid, Rect rect, PathEditKind kind, double weight)
{
    Vec2 start = {rect.x, rect.y};
    if (!path_grid_contains(grid, start) ||
        !(rect.width > 0 && rect.height > 0 &&
          rect.width <= grid->width - start.x && rect.height <= grid->height - start.y) ||
        trunc(rect.width) != rect.width || trunc(rect.height) != rect.height) {
        return "expected a positive integral rectangle inside the path grid";
    }
    bool changing_weights = kind == PATH_EDIT_WEIGHT;
    if (changing_weights && !path_weight_valid(weight)) {
        return invalid_weight;
    }
    const char *failure = prepare_edit(grid, kind == PATH_EDIT_BLOCK, changing_weights && weight != 1);
    if (failure) {
        return failure;
    }
    uint32_t first = cell_index(grid, start), width = (uint32_t)rect.width, height = (uint32_t)rect.height;
    if (changing_weights && grid->weights) {
        for (uint32_t y = 0; y < height; ++y) {
            uint32_t begin = first + y * grid->width;
            for (uint32_t index = begin; index < begin + width; ++index) {
                store_weight(grid, index, weight);
            }
        }
        update_minimum(grid, fmin(weight, 1), width == grid->width && height == grid->height);
    } else if (!changing_weights && grid->blocked) {
        if (width == grid->width) {
            set_blocked_span(grid, first, width * height, kind == PATH_EDIT_BLOCK);
        } else {
            for (uint32_t y = 0; y < height; ++y) {
                set_blocked_span(grid, first + y * grid->width, width, kind == PATH_EDIT_BLOCK);
            }
        }
    }
    return NULL;
}

const char *path_grid_edit_cells(PathGrid *grid, const PathEdit *edits, size_t count, PathEditKind kind)
{
    bool changing_weights = kind == PATH_EDIT_WEIGHT;
    double minimum = 1;
    bool needs_weights = false;
    for (size_t i = 0; i < count; ++i) {
        if (!path_grid_contains(grid, edits[i].cell)) {
            return invalid_cell;
        }
        if (changing_weights) {
            double weight = edits[i].weight;
            if (!path_weight_valid(weight)) {
                return invalid_weight;
            }
            minimum = fmin(minimum, weight);
            needs_weights |= weight != 1;
        }
    }
    const char *failure = prepare_edit(grid, count && kind == PATH_EDIT_BLOCK, needs_weights);
    if (failure) {
        return failure;
    }
    if (changing_weights && grid->weights) {
        for (size_t i = 0; i < count; ++i) {
            store_weight(grid, cell_index(grid, edits[i].cell), edits[i].weight);
        }
        update_minimum(grid, minimum, false);
    } else if (!changing_weights && grid->blocked) {
        uint8_t changed = 0;
        for (size_t i = 0; i < count; ++i) {
            changed |= set_blocked(grid->blocked, cell_index(grid, edits[i].cell), kind == PATH_EDIT_BLOCK);
        }
        if (changed) {
            grid->reverse_goal = UINT32_MAX;
        }
    }
    return NULL;
}

const char *path_grid_block(PathGrid *grid, Vec2 cell, bool blocked)
{
    PathEdit edit = {.cell = cell};
    return path_grid_edit_cells(grid, &edit, 1, blocked ? PATH_EDIT_BLOCK : PATH_EDIT_OPEN);
}

const char *path_grid_set_weight(PathGrid *grid, Vec2 cell, double weight)
{
    PathEdit edit = {.cell = cell, .weight = weight};
    return path_grid_edit_cells(grid, &edit, 1, PATH_EDIT_WEIGHT);
}

const char *path_grid_apply_terrain(PathGrid *grid, Vec2 start, size_t width, size_t height,
                                    const PathTerrain *terrain, size_t count)
{
    if (!width || !height || !path_grid_contains(grid, start) ||
        width > grid->width - (uint32_t)start.x || height > grid->height - (uint32_t)start.y) {
        return "navigation terrain is outside the path grid";
    }
    bool needs_blocked = false, needs_weights = false;
    double min_weight = 1;
    bool sparse = count != width * height;
    for (size_t i = 0; i < count; ++i) {
        if (sparse && terrain[i].offset >= width * height) {
            return invalid_cell;
        }
        double weight = terrain[i].weight;
        if (weight != 0) {
            if (!path_weight_valid(weight)) {
                return invalid_weight;
            }
            needs_weights |= weight != 1;
            if (weight < min_weight) {
                min_weight = weight;
            }
        }
        needs_blocked |= terrain[i].blocked;
    }
    const char *failure = prepare_edit(grid, needs_blocked, needs_weights);
    if (failure || (!grid->blocked && !grid->weights)) {
        return failure;
    }
    uint8_t *bits = grid->blocked;
    uint32_t index = cell_index(grid, start);
    uint8_t changed = 0;
    if (sparse) {
        for (size_t i = 0; i < count; ++i) {
            uint32_t offset = terrain[i].offset;
            uint32_t cell = index + offset;
            if (width != grid->width) {
                cell += (offset / (uint32_t)width) * (grid->width - (uint32_t)width);
            }
            if (bits) {
                changed |= set_blocked(bits, cell, terrain[i].blocked);
            }
            if (grid->weights) {
                store_weight(grid, cell, terrain[i].weight);
            }
        }
        if (changed) {
            grid->reverse_goal = UINT32_MAX;
        }
        // Unchanged cells can still carry a lower weight, even for a full-grid scan.
        update_minimum(grid, min_weight, false);
        return NULL;
    }
    for (size_t y = 0; y < height; ++y, index += grid->width) {
        const PathTerrain *row = terrain + y * width;
        for (uint32_t x = 0; x < width; ++x) {
            PathTerrain cell = row[x];
            if (bits) {
                changed |= set_blocked(bits, index + x, cell.blocked);
            }
            if (grid->weights) {
                store_weight(grid, index + x, cell.weight);
            }
        }
    }
    if (changed) {
        grid->reverse_goal = UINT32_MAX;
    }
    update_minimum(grid, min_weight, width == grid->width && height == grid->height);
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

// The caller supplies a new cell or a strictly cheaper route to an open or settled cell.
static bool open_node(PathGrid *grid, uint32_t cell, uint32_t parent, double cost, double remaining)
{
    SearchNode *node = grid->nodes + cell;
    double rank = cost + remaining;
    bool same_rank = false;
    if (node->generation == grid->generation) {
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

static bool diagonal_open(const PathGrid *grid, uint32_t x, uint32_t y, uint32_t next_x, uint32_t next_y, PathCorners corners)
{
    if (corners == PATH_CORNERS_ALLOW) {
        return true;
    }
    bool across_x = is_blocked(grid, y * grid->width + next_x);
    bool across_y = is_blocked(grid, next_y * grid->width + x);
    return corners == PATH_CORNERS_STRICT ? !across_x && !across_y : !across_x || !across_y;
}

static bool disc_touches_cell(Vec2 point, double x, double y, double radius);
static bool sweep_touches_cell(Vec2 a, Vec2 b, double x, double y, double radius);

static double contact_radius(double radius)
{
    return radius + 4 * DBL_EPSILON * fmax(1, radius);
}

// The starting disc already fits. For each one-cell step only its newly
// covered cells need testing. Store one horizontal and one diagonal sweep,
// then rotate or reflect these offsets to match the direction of travel.
static bool prepare_steps(PathGrid *grid, double radius, bool diagonals)
{
    if (!grid->blocked || radius < 0.5 ||
        (grid->steps.radius == radius && (!diagonals || grid->steps.count > grid->steps.straight))) {
        return true;
    }
    StepMask *mask = &grid->steps;
    // A valid start bounds the radius by half the smaller grid dimension.
    int reach = (int)(radius + 0.5);
    if (reach - 0.5 > radius) {
        --reach;
    }
    mask->radius = 0;
    mask->straight = 0;
    mask->count = (size_t)reach * 2 + 1;
    if (!reserve(&mask->offsets, &mask->capacity, mask->count, sizeof *mask->offsets)) {
        return false;
    }
    // At most one new layer around the disc. As the half-width decreases,
    // the row above supplies the outer bound, including diagonal grazes.
    int span = reach;
    Vec2 origin = {0, 0}, diagonal = {1, 1};
    for (int y = 0; y <= reach + 1; ++y) {
        int outer = span + 1;
        while (span >= 0 && !disc_touches_cell(origin, span, y, radius)) {
            --span;
        }
        if (span >= 0) {
            mask->offsets[mask->straight++] = (StepOffset){span + 1, y};
            if (y) {
                mask->offsets[mask->straight++] = (StepOffset){span + 1, -y};
            }
        }
        if (!diagonals) {
            continue;
        }
        for (int x = span + 1; x <= outer; ++x) {
            for (int i = 0; i < (x ? 2 : 1); ++i) {
                for (int j = 0; j < (y ? 2 : 1); ++j) {
                    int u = i ? -x : x, v = j ? -y : y;
                    if (sweep_touches_cell(origin, diagonal, u, v, radius)) {
                        if (!reserve(&mask->offsets, &mask->capacity, mask->count + 1, sizeof *mask->offsets)) {
                            return false;
                        }
                        mask->offsets[mask->count++] = (StepOffset){u, v};
                    }
                }
            }
        }
    }
    mask->radius = radius;
    return true;
}

static bool step_fits(const PathGrid *grid, uint32_t cell, int x, int y, int dx, int dy, double radius)
{
    int width = (int)grid->width;
    if (x + 0.5 <= radius || y + 0.5 <= radius ||
        width - 0.5 - x <= radius || grid->height - 0.5 - y <= radius) {
        return false;
    }
    if (!grid->blocked) {
        return true;
    }
    const StepMask *mask = &grid->steps;
    bool diagonal = dx && dy;
    int across = dx ? dx : dy * width;
    int down = diagonal ? dy * width : (dx ? width : 1);
    size_t begin = diagonal ? mask->straight : 0;
    size_t end = diagonal ? mask->count : mask->straight;
    for (size_t i = begin; i < end; ++i) {
        StepOffset d = mask->offsets[i];
        int index = (int)cell + d.x * across + d.y * down;
        if (is_blocked(grid, (uint32_t)index)) {
            return false;
        }
    }
    return true;
}

// Search coordinates and radii have already been validated.
static bool clear_move(const PathGrid *grid, uint32_t a, uint32_t b, double radius)
{
    bool clear = false;
    path_grid_line_clear(grid, path_grid_cell(grid, a), path_grid_cell(grid, b), radius, &clear);
    return clear;
}

static bool fits(const PathGrid *grid, uint32_t cell, double radius)
{
    return !is_blocked(grid, cell) && (radius < 0.5 - 4 * DBL_EPSILON || clear_move(grid, cell, cell, radius));
}

static const int8_t steps[][2] = {{1, 0}, {0, 1}, {-1, 0}, {0, -1},
                                 {1, 1}, {-1, 1}, {-1, -1}, {1, -1}};

static bool visit_neighbors(PathGrid *grid, uint32_t cell, SearchTarget target)
{
    int x = (int)(cell % grid->width), y = (int)(cell / grid->width);
    unsigned count = grid->diagonals ? 8 : 4;
    double cost_here = grid->nodes[cell].cost;
    // A forward step pays for entering its destination. In reverse that
    // destination is the cell being expanded, even for a diagonal step.
    double incoming = target.reverse ? cell_weight(grid, cell) : 0;
    PathCorners corners = target.radius > 0 ? PATH_CORNERS_STRICT : grid->corners;
    for (unsigned i = 0; i < count; ++i) {
        int next_x = x + steps[i][0], next_y = y + steps[i][1];
        if (next_x < 0 || next_y < 0 || (uint32_t)next_x >= grid->width || (uint32_t)next_y >= grid->height) {
            continue;
        }
        uint32_t neighbor = (uint32_t)next_y * grid->width + (uint32_t)next_x;
        bool diagonal = i >= 4;
        double weight = target.reverse ? incoming : cell_weight(grid, neighbor);
        double cost = cost_here + weight * (diagonal ? diagonal_cost : 1);
        if (cost > target.max_cost) {
            continue;
        }
        // Skip obstacle and clearance checks for routes that cannot improve this cell.
        const SearchNode *known = grid->nodes + neighbor;
        if (known->generation == grid->generation && known->cost <= cost) {
            continue;
        }
        if (is_blocked(grid, neighbor)) {
            continue;
        }
        // A positive disc cannot pass through a blocked side at a corner.
        if (diagonal && !diagonal_open(grid, (uint32_t)x, (uint32_t)y, (uint32_t)next_x, (uint32_t)next_y, corners)) {
            continue;
        }
        if (target.radius >= 0.5 &&
            !step_fits(grid, cell, next_x, next_y, steps[i][0], steps[i][1], target.radius)) {
            continue;
        }
        double remaining = target.directed ? heuristic(grid, (uint32_t)next_x, (uint32_t)next_y, target.x, target.y) : 0;
        if (!open_node(grid, neighbor, cell, cost, remaining)) {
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

static const char *single_cell(PathGrid *grid, uint32_t cell, GridPath *result)
{
    if (!reserve(&grid->path, &grid->path_capacity, 1, sizeof *grid->path)) {
        return "out of memory collecting path cells";
    }
    grid->path[0] = cell;
    *result = (GridPath){.cells = grid->path, .count = 1, .found = true};
    return NULL;
}

static const char *reset_search(PathGrid *grid, double radius, bool diagonals)
{
    size_t cells = (size_t)grid->width * grid->height;
    if (!grid->nodes) {
        grid->nodes = calloc(cells, sizeof *grid->nodes);
        if (!grid->nodes) {
            return "out of memory allocating path search workspace";
        }
    }
    grid->reverse_goal = UINT32_MAX;
    if (!prepare_steps(grid, radius, diagonals)) {
        return "out of memory preparing path clearance";
    }
    if (!++grid->generation) {
        memset(grid->nodes, 0, cells * sizeof *grid->nodes);
        ++grid->generation;
    }
    grid->queue_count = 0;
    return NULL;
}

static const char *start_search(PathGrid *grid, uint32_t first, double remaining, double radius)
{
    const char *failure = reset_search(grid, radius, grid->diagonals);
    if (failure) {
        return failure;
    }
    return open_node(grid, first, UINT32_MAX, 0, remaining) ? NULL :
           "out of memory opening the path search queue";
}

const char *path_grid_find(PathGrid *grid, Vec2 start, Vec2 end, double radius, bool collect, GridPath *result)
{
    *result = (GridPath){0};
    if (!path_grid_contains(grid, start) || !path_grid_contains(grid, end)) {
        return invalid_cell;
    }
    if (!isfinite(radius) || radius < 0) {
        return invalid_radius;
    }
    uint32_t first = cell_index(grid, start), goal = cell_index(grid, end);
    if (!fits(grid, first, radius) || !fits(grid, goal, radius)) {
        return NULL;
    }
    if (first == goal) {
        if (collect) {
            return single_cell(grid, first, result);
        }
        *result = (GridPath){.found = true};
        return NULL;
    }
    SearchTarget target = {.x = (uint32_t)end.x, .y = (uint32_t)end.y, .max_cost = INFINITY,
                           .radius = radius > 0 ? contact_radius(radius) : 0, .directed = true};
    double estimate = heuristic(grid, (uint32_t)start.x, (uint32_t)start.y, target.x, target.y);
    const char *failure = start_search(grid, first, estimate, target.radius);
    if (failure) {
        return failure;
    }
    while (grid->queue_count) {
        uint32_t cell = queue_pop(grid);
        if (cell == goal) {
            return finish_path(grid, goal, collect, result);
        }
        if (!visit_neighbors(grid, cell, target)) {
            return "out of memory growing the path search queue";
        }
    }
    return NULL;
}

const char *path_grid_next_step(PathGrid *grid, Vec2 start, Vec2 end, double radius, uint32_t *next)
{
    *next = UINT32_MAX;
    if (!path_grid_contains(grid, start) || !path_grid_contains(grid, end)) {
        return invalid_cell;
    }
    if (!isfinite(radius) || radius < 0) {
        return invalid_radius;
    }
    uint32_t first = cell_index(grid, start), goal = cell_index(grid, end);
    bool resume = grid->reverse_goal == goal && grid->reverse_radius == radius;
    if (resume) {
        // The goal and every cell reached by this search already fit, including queued cells.
        if (grid->nodes[first].generation != grid->generation &&
            (!grid->queue_count || !fits(grid, first, radius))) {
            return NULL;
        }
    } else if (!fits(grid, first, radius) || !fits(grid, goal, radius)) {
        return NULL;
    }
    if (first == goal) {
        *next = first;
        return NULL;
    }
    double clearance = radius > 0 ? contact_radius(radius) : 0;
    if (!resume) {
        const char *failure = start_search(grid, goal, 0, clearance);
        if (failure) {
            return failure;
        }
        grid->reverse_goal = goal;
        grid->reverse_radius = radius;
    }
    // Resume Dijkstra until the requested start has a settled cost. Expand
    // it too so a later search can continue through this cell.
    SearchTarget target = {.max_cost = INFINITY, .radius = clearance, .reverse = true};
    const SearchNode *node = &grid->nodes[first];
    bool settled = node->generation == grid->generation && node->queue_index == UINT32_MAX;
    while (!settled) {
        if (!grid->queue_count) {
            return NULL;
        }
        uint32_t cell = queue_pop(grid);
        if (!visit_neighbors(grid, cell, target)) {
            grid->reverse_goal = UINT32_MAX;
            return "out of memory growing the path search queue";
        }
        settled = cell == first;
    }
    *next = node->parent;
    return NULL;
}

const char *path_grid_reachable(PathGrid *grid, Vec2 start, double max_cost, double radius, GridPath *result)
{
    *result = (GridPath){0};
    if (!path_grid_contains(grid, start)) {
        return invalid_cell;
    }
    if (!(max_cost >= 0 && isfinite(max_cost))) {
        return "reachable cost budget must be finite and nonnegative";
    }
    uint32_t first = cell_index(grid, start);
    if (!isfinite(radius) || radius < 0) {
        return invalid_radius;
    }
    if (!fits(grid, first, radius)) {
        return NULL;
    }
    if (!max_cost) {
        return single_cell(grid, first, result);
    }
    double clearance = radius > 0 ? contact_radius(radius) : 0;
    const char *failure = start_search(grid, first, 0, clearance);
    if (failure) {
        return failure;
    }
    SearchTarget target = {.max_cost = max_cost, .radius = clearance};
    size_t count = 0;
    while (grid->queue_count) {
        uint32_t cell = queue_pop(grid);
        if (!reserve(&grid->path, &grid->path_capacity, count + 1, sizeof *grid->path)) {
            return "out of memory collecting reachable cells";
        }
        grid->path[count++] = cell;
        if (!visit_neighbors(grid, cell, target)) {
            return "out of memory growing the path search queue";
        }
    }
    *result = (GridPath){.cells = grid->path, .count = count, .found = true};
    return NULL;
}

static int cell_direction(const PathGrid *grid, uint32_t a, uint32_t b)
{
    int dx = (int)(b % grid->width) - (int)(a % grid->width);
    int dy = (int)(b / grid->width) - (int)(a / grid->width);
    return dy * 3 + dx;
}

static bool disc_touches_cell(Vec2 point, double x, double y, double radius)
{
    double dx = fmax(x - 0.5 - point.x, point.x - (x + 0.5));
    double dy = fmax(y - 0.5 - point.y, point.y - (y + 0.5));
    if (dx <= 0 || dy <= 0) {
        return dx <= radius && dy <= radius;
    }
    return hypot(dx, dy) <= radius;
}

static bool sweep_touches_cell(Vec2 a, Vec2 b, double x, double y, double radius)
{
    if (disc_touches_cell(a, x, y, radius) || disc_touches_cell(b, x, y, radius)) {
        return true;
    }

    // With the end caps ruled out, only the interior of the segment can hit.
    // The two opposite corners give the extremes along the line normal.
    double dx = b.x - a.x, dy = b.y - a.y;
    double edge = dx < 0 ? -0.5 : 0.5;
    Vec2 low = {x + 0.5, y - edge}, high = {x - 0.5, y + edge};
    double minimum = dx * (low.y - a.y) - dy * (low.x - a.x);
    double maximum = dx * (high.y - a.y) - dy * (high.x - a.x);
    if (minimum <= 0 && maximum >= 0) {
        // The infinite line intersects the box. Check the other separating axes.
        return a.y <= y + 0.5 && b.y >= y - 0.5 &&
               fmin(a.x, b.x) <= x + 0.5 && fmax(a.x, b.x) >= x - 0.5;
    }
    Vec2 corner = minimum > 0 ? low : high;
    double distance = minimum > 0 ? minimum : -maximum;
    // Collinear runs of grid steps must agree with testing each step.
    // For these axes and diagonals the products are exact half-integers.
    // Recover the gap in cell units without a length-dependent error bound.
    if ((dx == 0 || dy == 0 || fabs(dx) == dy) &&
        a.x == trunc(a.x) && a.y == trunc(a.y) && b.x == trunc(b.x) && b.y == trunc(b.y)) {
        double gap = distance / fmax(fabs(dx), dy);
        if (dx != 0 && dy != 0) {
            gap = hypot(gap * 0.5, gap * 0.5);
        }
        return gap <= radius &&
               dx * (corner.x - a.x) + dy * (corner.y - a.y) >= 0 &&
               dx * (corner.x - b.x) + dy * (corner.y - b.y) <= 0;
    }
    // Cancellation near a tangent can put a corner just outside the sweep.
    // Treat uncertainty in these products as contact, scaling with the terms.
    double limit = radius * hypot(dx, dy);
    double error = 8 * DBL_EPSILON * (fabs(dx * (corner.y - a.y)) + fabs(dy * (corner.x - a.x)) + limit);
    if (distance > limit + error) {
        return false;
    }
    double ax = dx * (corner.x - a.x), ay = dy * (corner.y - a.y);
    double bx = dx * (corner.x - b.x), by = dy * (corner.y - b.y);
    return ax + ay >= -8 * DBL_EPSILON * (fabs(ax) + fabs(ay)) &&
           bx + by <= 8 * DBL_EPSILON * (fabs(bx) + fabs(by));
}

const char *path_grid_line_clear(const PathGrid *grid, Vec2 start, Vec2 end, double radius, bool *clear)
{
    if (!isfinite(radius) || radius < 0) {
        return invalid_radius;
    }
    if (!isfinite(start.x) || !isfinite(start.y) || !isfinite(end.x) || !isfinite(end.y)) {
        return "start and end must be finite grid positions";
    }
    *clear = false;
    bool forward = start.y < end.y || (start.y == end.y && start.x <= end.x);
    Vec2 a = forward ? start : end, b = forward ? end : start;
    // Leave room for rounding when converting pixel distances to cells.
    radius = contact_radius(radius);
    if (a.y + 0.5 <= radius || grid->height - 0.5 - b.y <= radius ||
        fmin(a.x, b.x) + 0.5 <= radius || grid->width - 0.5 - fmax(a.x, b.x) <= radius) {
        return NULL;
    }

    // Clip to each expanded row before scanning its columns. Round outwards
    // so a grazing contact cannot be skipped by the broad phase.
    if (grid->blocked) {
        double margin = radius + 0.5, dx = b.x - a.x, dy = b.y - a.y;
        int first = (int)fmax(0, floor(a.y - margin));
        int last = (int)fmin(grid->height - 1, ceil(b.y + margin));
        for (int y = first; y <= last; ++y) {
            double left = a.x, right = b.x;
            if (y - 0.5 - b.y > radius || a.y - (y + 0.5) > radius) {
                continue;
            }
            if (dy > 0) {
                // Round down before subtracting the radius. For nearly horizontal
                // lines a single rounding error here can skip many columns.
                double t0 = fmax(0, (nextafter(y - 0.5 - a.y, -INFINITY) - radius) / dy);
                double t1 = fmax(0, (nextafter(b.y - (y + 0.5), -INFINITY) - radius) / dy);
                left = a.x + dx * t0;
                right = b.x - dx * t1;
            }
            int from = (int)fmax(0, floor(fmin(left, right) - margin));
            int to = (int)fmin(grid->width - 1, ceil(fmax(left, right) + margin));
            for (int x = from; x <= to; ++x) {
                if (is_blocked(grid, (uint32_t)y * grid->width + (uint32_t)x) &&
                    sweep_touches_cell(a, b, x, y, radius)) {
                    return NULL;
                }
            }
        }
    }
    *clear = true;
    return NULL;
}

static bool line_open(const PathGrid *grid, uint32_t start, uint32_t end)
{
    int x = (int)(start % grid->width), y = (int)(start / grid->width);
    int dx = (int)(end % grid->width) - x, dy = (int)(end / grid->width) - y;
    int step_x = dx < 0 ? -1 : 1, step_y = dy < 0 ? -1 : 1;
    uint32_t width = (uint32_t)abs(dx), height = (uint32_t)abs(dy);
    uint32_t i = 0, j = 0;
    while (i < width || j < height) {
        // Compare crossing times of the vertical and horizontal cell boundaries.
        uint64_t vertical = (2 * (uint64_t)i + 1) * height;
        uint64_t horizontal = (2 * (uint64_t)j + 1) * width;
        int next_x = x, next_y = y;
        if (vertical <= horizontal) {
            next_x += step_x;
            ++i;
        }
        if (horizontal <= vertical) {
            next_y += step_y;
            ++j;
        }
        if (is_blocked(grid, (uint32_t)next_y * grid->width + (uint32_t)next_x) ||
            (vertical == horizontal &&
             !diagonal_open(grid, (uint32_t)x, (uint32_t)y, (uint32_t)next_x, (uint32_t)next_y, grid->corners))) {
            return false;
        }
        x = next_x;
        y = next_y;
    }
    return true;
}

static size_t compress_runs(PathGrid *grid, const GridPath *path)
{
    if (path->count < 3) {
        return path->count;
    }
    uint32_t *cells = grid->path;
    size_t count = 1;
    int previous = cell_direction(grid, cells[0], cells[1]);
    for (size_t i = 1; i + 1 < path->count; ++i) {
        int direction = cell_direction(grid, cells[i], cells[i + 1]);
        if (direction != previous) {
            cells[count++] = cells[i];
            previous = direction;
        }
    }
    cells[count++] = cells[path->count - 1];
    return count;
}

void path_grid_smooth(PathGrid *grid, GridPath *path, double radius)
{
    size_t count = compress_runs(grid, path);
    uint32_t *cells = grid->path;
    if (!grid->diagonals || grid->weighted_cells || count < 3) {
        path->count = count;
        return;
    }

    // Bound visibility checks on long, winding routes.
    enum { LOOKAHEAD = 8 };
    size_t packed = 1;
    for (size_t i = 0; i + 1 < count;) {
        size_t next = i + LOOKAHEAD < count ? i + LOOKAHEAD : count - 1;
        while (next > i + 1 && !(radius > 0 ? clear_move(grid, cells[i], cells[next], radius) :
                                line_open(grid, cells[i], cells[next]))) {
            --next;
        }
        cells[packed++] = cells[next];
        i = next;
    }
    path->count = packed;
}

// Positions exactly on a boundary belong to the cell on its positive side.
// Compare before rounding so the predecessor of 0.5 stays in cell zero.
static int nearest_center(double position)
{
    double low = floor(position);
    return (int)low + (position >= low + 0.5);
}

// Keep the low part of a boundary crossing. Two times can round to the
// same double while enclosing a short stretch of very expensive terrain.
typedef struct {
    double time, error;
} Crossing;

static double difference_tail(double a, double b, double difference)
{
    double part = difference - a;
    return (a - (difference - part)) - (b + part);
}

static Crossing crossing(double a, double b, double edge)
{
    if ((b >= a && edge >= b) || (b <= a && edge <= b)) {
        return (Crossing){1, 0};
    }
    double distance = edge - a, length = b - a;
    double t = distance / length;
    double remainder = fma(-t, length, distance) +
                       (difference_tail(edge, a, distance) - t * difference_tail(b, a, length));
    return (Crossing){t, remainder / length};
}

static double interval(Crossing from, Crossing to)
{
    return (to.time - from.time) + (to.error - from.error);
}

// Both endpoints and the segment have passed the clearance test. Split
// the length at tile boundaries so a shortcut pays for all terrain crossed.
static double segment_cost(const PathGrid *grid, Vec2 a, Vec2 b, double *tail)
{
    double length = hypot(b.x - a.x, b.y - a.y);
    if (!grid->weighted_cells) {
        return length;
    }
    int x = nearest_center(a.x), y = nearest_center(a.y);
    int sx = b.x < a.x ? -1 : 1, sy = b.y < a.y ? -1 : 1;
    Crossing current = {0, 0};
    double weight = cell_weight(grid, (uint32_t)y * grid->width + (uint32_t)x);
    double cost = 0, remainder = 0;
    for (;;) {
        Crossing tx = crossing(a.x, b.x, x + sx * 0.5);
        Crossing ty = crossing(a.y, b.y, y + sy * 0.5);
        double order = interval(tx, ty);
        Crossing next = order >= 0 ? tx : ty;
        bool done = next.time == 1 && next.error >= 0;
        double following = 0;
        if (!done) {
            if (order >= 0) {
                x += sx;
            }
            if (order <= 0) {
                y += sy;
            }
            following = cell_weight(grid, (uint32_t)y * grid->width + (uint32_t)x);
            if (following == weight) {
                continue;
            }
        }
        // Charge each uninterrupted stretch once. Preserve small differences
        // when a cheap detour follows a long run of expensive cells.
        double distance = interval(current, next) * length;
        double part = distance * weight;
        double sum = cost + part;
        remainder += difference_tail(cost, -part, sum) + fma(distance, weight, -part);
        cost = sum;
        if (done) {
            double total = cost + remainder;
            if (tail) {
                *tail = difference_tail(cost, -remainder, total);
            }
            return total;
        }
        weight = following;
        current = next;
    }
}

typedef struct {
    uint32_t cell;
    double cost;
} Connection;

static size_t connections(const PathGrid *grid, Vec2 point, double radius, Connection links[9])
{
    int cx = nearest_center(point.x), cy = nearest_center(point.y);
    size_t count = 0;
    for (int y = cy - 1; y <= cy + 1; ++y) {
        for (int x = cx - 1; x <= cx + 1; ++x) {
            Vec2 center = {x, y};
            bool clear;
            path_grid_line_clear(grid, point, center, radius, &clear);
            if (clear) {
                links[count++] = (Connection){cell_index(grid, center), segment_cost(grid, point, center, NULL)};
            }
        }
    }
    return count;
}

static double route_estimate(const PathGrid *grid, Vec2 p, Vec2 goal)
{
    double dx = fabs(goal.x - p.x), dy = fabs(goal.y - p.y);
    double diagonal = dx < dy ? dx : dy;
    return (dx + dy + (diagonal_cost - 2) * diagonal) * grid->heuristic_weight;
}

// A long expensive crossing can dwarf all later steps. Carry the part
// lost to rounding into the next addition and use it to break price ties.
static double route_sum(const SearchNode *node, double step, double *remainder)
{
    double delta = step + node->remainder;
    double cost = node->cost + delta;
    *remainder = difference_tail(node->cost, -delta, cost);
    return cost;
}

// Free motion permits all eight directions. Each half of a center step
// lies in one of its two cells, so the length uses their average weight.
static bool visit_route_neighbors(PathGrid *grid, uint32_t cell, Vec2 end, double radius)
{
    Vec2 p = path_grid_cell(grid, cell);
    double weight = cell_weight(grid, cell);
    for (unsigned i = 0; i < 8; ++i) {
        int dx = steps[i][0], dy = steps[i][1];
        int x = (int)p.x + dx, y = (int)p.y + dy;
        if (x < 0 || y < 0 || (uint32_t)x >= grid->width || (uint32_t)y >= grid->height) {
            continue;
        }
        uint32_t neighbor = (uint32_t)y * grid->width + (uint32_t)x;
        double distance = dx && dy ? diagonal_cost : 1;
        double step = distance * 0.5 * (weight + cell_weight(grid, neighbor));
        double remainder;
        double cost = route_sum(&grid->nodes[cell], step, &remainder);
        SearchNode *known = grid->nodes + neighbor;
        // Ignore rounding noise from equivalent orders of the same steps.
        // Scale the tolerance to the step so a large prefix cannot mask it.
        float limit = (float)(remainder + 64 * DBL_EPSILON * step);
        if (known->generation == grid->generation &&
            (known->cost < cost || (known->cost == cost && known->remainder <= limit))) {
            continue;
        }
        if (is_blocked(grid, neighbor)) {
            continue;
        }
        if (dx && dy && !diagonal_open(grid, (uint32_t)p.x, (uint32_t)p.y, (uint32_t)x, (uint32_t)y, PATH_CORNERS_STRICT)) {
            continue;
        }
        if (radius >= 0.5 && !step_fits(grid, cell, x, y, dx, dy, radius)) {
            continue;
        }
        known->remainder = (float)remainder;
        if (!open_node(grid, neighbor, cell, cost, route_estimate(grid, (Vec2){x, y}, end))) {
            return false;
        }
    }
    return true;
}

// Keep only interior waypoints. The caller adds the exact endpoints.
static void route_waypoints(PathGrid *grid, GridPath *path, Vec2 start, Vec2 end, double radius, double tail)
{
    size_t count = compress_runs(grid, path);
    uint32_t *cells = grid->path;
    size_t packed = 0;
    Vec2 previous = start;
    double spent = 0, remainder = 0;
    for (size_t i = 0; i < count;) {
        size_t next = i + 8 < count ? i + 8 : count;
        while (next > i) {
            Vec2 point = next == count ? end : path_grid_cell(grid, cells[next]);
            bool clear;
            path_grid_line_clear(grid, previous, point, radius, &clear);
            if (clear) {
                if (!grid->weighted_cells) {
                    break;
                }
                // Compare only the replaced section of the original route.
                double total = next == count ? path->cost : grid->nodes[cells[next]].cost;
                double extra = next == count ? tail : grid->nodes[cells[next]].remainder;
                double budget = (total - spent) + (extra - remainder);
                double price = segment_cost(grid, previous, point, NULL);
                double margin = 16 * DBL_EPSILON * (budget + FLT_EPSILON * total);
                if (price + margin < budget) {
                    break;
                }
            }
            --next;
        }
        if (next == count) {
            break;
        }
        Vec2 point = path_grid_cell(grid, cells[next]);
        spent = grid->nodes[cells[next]].cost;
        remainder = grid->nodes[cells[next]].remainder;
        if ((point.x != previous.x || point.y != previous.y) && (point.x != end.x || point.y != end.y)) {
            cells[packed++] = cells[next];
        }
        previous = point;
        i = next + 1;
    }
    path->count = packed;
}

const char *path_grid_route(PathGrid *grid, Vec2 start, Vec2 end, double radius, GridPath *result)
{
    *result = (GridPath){0};
    bool clear;
    const char *failure = path_grid_line_clear(grid, start, end, radius, &clear);
    if (failure) {
        return failure;
    }
    double best = INFINITY, best_remainder = 0;
    if (clear) {
        best = segment_cost(grid, start, end, &best_remainder);
        *result = (GridPath){.found = true, .cost = best};
        if (!grid->weighted_cells || best == 0) {
            return NULL;
        }
    } else {
        path_grid_line_clear(grid, start, start, radius, &clear);
        if (!clear) {
            return NULL;
        }
        path_grid_line_clear(grid, end, end, radius, &clear);
        if (!clear) {
            return NULL;
        }
    }

    Connection from[9], to[9];
    size_t starts = connections(grid, start, radius, from);
    size_t goals = connections(grid, end, radius, to);
    if (!starts || !goals) {
        return NULL;
    }
    double clearance = contact_radius(radius);
    failure = reset_search(grid, clearance, true);
    if (failure) {
        return failure;
    }
    for (size_t i = 0; i < starts; ++i) {
        uint32_t cell = from[i].cell;
        grid->nodes[cell].remainder = 0;
        double remaining = route_estimate(grid, path_grid_cell(grid, cell), end);
        if (!open_node(grid, cell, UINT32_MAX, from[i].cost, remaining)) {
            return "out of memory opening the path search queue";
        }
    }
    // Reaching the first goal center need not minimize the final connection.
    // Center steps use octile distance. Only the final free segment can
    // cost less. Bound the possible saving across the visible connections.
    double saving = 0;
    for (size_t i = 0; i < goals; ++i) {
        Vec2 center = path_grid_cell(grid, to[i].cell);
        saving = fmax(saving, route_estimate(grid, center, end) - to[i].cost);
    }
    uint32_t last = UINT32_MAX;
    while (grid->queue_count) {
        uint32_t cell = queue_pop(grid);
        if (grid->nodes[cell].rank - saving > best) {
            break;
        }
        for (size_t i = 0; i < goals; ++i) {
            if (cell != to[i].cell) {
                continue;
            }
            double remainder;
            double cost = route_sum(&grid->nodes[cell], to[i].cost, &remainder);
            if (cost < best || (cost == best && remainder < best_remainder)) {
                best = cost;
                best_remainder = remainder;
                last = cell;
            }
            break;
        }
        if (!visit_route_neighbors(grid, cell, end, clearance)) {
            return "out of memory growing the path search queue";
        }
    }
    if (last != UINT32_MAX) {
        failure = finish_path(grid, last, true, result);
        if (!failure) {
            result->cost = best;
            route_waypoints(grid, result, start, end, radius, best_remainder);
        }
    }
    return failure;
}
