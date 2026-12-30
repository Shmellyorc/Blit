#include "pathfinding.h"

#include <math.h>
#include <stdlib.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "pathfinding check failed at line %d: %s\n", __LINE__, #condition); \
        exit(EXIT_FAILURE); \
    } \
} while (0)

enum { WIDTH = 3, CELLS = WIDTH * WIDTH };

static double reference_edge(unsigned from, unsigned to, unsigned mask, const double weights[CELLS],
                             bool diagonals, PathCorners corners)
{
    if (((mask >> from) & 1u) || ((mask >> to) & 1u)) {
        return INFINITY;
    }
    int dx = abs((int)(from % WIDTH) - (int)(to % WIDTH));
    int dy = abs((int)(from / WIDTH) - (int)(to / WIDTH));
    int distance = dx + dy;
    if (distance == 0) {
        return 0;
    }
    if (distance == 1) {
        return weights[to];
    }
    if (!diagonals || dx != 1 || dy != 1) {
        return INFINITY;
    }
    unsigned east_west = from / WIDTH * WIDTH + to % WIDTH;
    unsigned north_south = to / WIDTH * WIDTH + from % WIDTH;
    unsigned obstructed = ((mask >> east_west) & 1u) + ((mask >> north_south) & 1u);
    if ((corners == PATH_CORNERS_STRICT && obstructed) ||
        (corners == PATH_CORNERS_ONE_OPEN && obstructed == 2)) {
        return INFINITY;
    }
    return sqrt(2) * weights[to];
}

static void reference_distances(double cost[CELLS][CELLS], unsigned mask, const double weights[CELLS],
                                bool diagonals, PathCorners corners)
{
    for (unsigned i = 0; i < CELLS; ++i) {
        for (unsigned j = 0; j < CELLS; ++j) {
            cost[i][j] = reference_edge(i, j, mask, weights, diagonals, corners);
        }
    }
    for (unsigned intermediate = 0; intermediate < CELLS; ++intermediate) {
        for (unsigned i = 0; i < CELLS; ++i) {
            for (unsigned j = 0; j < CELLS; ++j) {
                double alternative = cost[i][intermediate] + cost[intermediate][j];
                cost[i][j] = fmin(cost[i][j], alternative);
            }
        }
    }
}

static void check_routes(PathGrid *grid, unsigned mask, const double weights[CELLS], bool diagonals, PathCorners corners)
{
    double expected[CELLS][CELLS];
    reference_distances(expected, mask, weights, diagonals, corners);
    // Query several starts per destination. Equal-cost routes may use different first steps.
    for (unsigned target = 0; target < CELLS; ++target) {
        for (unsigned source = 0; source < CELLS; ++source) {
            Vec2 a = {source % WIDTH, source / WIDTH}, b = {target % WIDTH, target / WIDTH};
            uint32_t next;
            CHECK(path_grid_next_step(grid, a, b, 0, &next) == NULL);
            if (!isfinite(expected[source][target])) {
                CHECK(next == UINT32_MAX);
                continue;
            }
            CHECK(next < CELLS && (next == source) == (source == target));
            double step = reference_edge(source, next, mask, weights, diagonals, corners);
            CHECK(fabs(step + expected[next][target] - expected[source][target]) <= 1e-10);
        }
    }
    for (unsigned source = 0; source < CELLS; ++source) {
        for (unsigned target = 0; target < CELLS; ++target) {
            GridPath path;
            Vec2 a = {source % WIDTH, source / WIDTH}, b = {target % WIDTH, target / WIDTH};
            CHECK(path_grid_find(grid, a, b, 0, true, &path) == NULL);
            CHECK(path.found == isfinite(expected[source][target]));
            if (!path.found) {
                CHECK(!path.count);
                continue;
            }
            CHECK(path.count >= 1 && path.count <= CELLS);
            CHECK(path.cells[0] == source && path.cells[path.count - 1] == target);
            double travel = 0;
            for (size_t i = 1; i < path.count; ++i) {
                travel += reference_edge(path.cells[i - 1], path.cells[i], mask, weights, diagonals, corners);
            }
            CHECK(fabs(travel - expected[source][target]) <= 1e-10);
            CHECK(fabs(path.cost - travel) <= 1e-10);
            path_grid_smooth(grid, &path, 0);
            CHECK(path.cells[0] == source && path.cells[path.count - 1] == target);
            double smoothed = 0;
            for (size_t i = 1; i < path.count; ++i) {
                unsigned from = path.cells[i - 1], to = path.cells[i];
                int dx = (int)(to % WIDTH) - (int)(from % WIDTH);
                int dy = (int)(to / WIDTH) - (int)(from / WIDTH);
                CHECK(!dx || !dy || abs(dx) == abs(dy));
                int step = (dx > 0) - (dx < 0) + WIDTH * ((dy > 0) - (dy < 0));
                do {
                    unsigned next = (unsigned)((int)from + step);
                    CHECK(next < CELLS && step);
                    smoothed += reference_edge(from, next, mask, weights, diagonals, corners);
                    from = next;
                } while (from != to);
            }
            CHECK(fabs(smoothed - travel) <= 1e-10);
        }

        Vec2 start = {source % WIDTH, source / WIDTH};
        double budget = 0.019 + 0.23 * (double)(mask % 31);
        GridPath reachable;
        CHECK(path_grid_reachable(grid, start, budget, 0, &reachable) == NULL);
        unsigned seen = 0;
        double minimum = 0;
        for (size_t i = 0; i < reachable.count; ++i) {
            unsigned index = reachable.cells[i];
            CHECK(index < CELLS && !(seen & (1u << index)));
            seen |= 1u << index;
            double cost = expected[source][index];
            CHECK(cost + 1e-10 >= minimum && cost <= budget);
            minimum = cost;
        }
        for (unsigned target = 0; target < CELLS; ++target) {
            CHECK(!!(seen & (1u << target)) == (expected[source][target] <= budget));
        }
    }
}

static void exercise_grids(bool diagonals, PathCorners corners)
{
    PathGrid *grid;
    CHECK(path_grid_create(WIDTH, WIDTH, diagonals, corners, &grid) == NULL);
    for (unsigned mask = 0; mask < 1u << CELLS; ++mask) {
        double weights[CELLS];
        for (unsigned cell = 0; cell < CELLS; ++cell) {
            weights[cell] = 0.25 + (double)((mask * 31 + cell * 17) % 19) * 0.25;
            Vec2 point = {cell % WIDTH, cell / WIDTH};
            CHECK(path_grid_set_weight(grid, point, weights[cell]) == NULL);
            CHECK(path_grid_block(grid, point, ((mask >> cell) & 1u) != 0) == NULL);
        }
        check_routes(grid, mask, weights, diagonals, corners);
    }
    path_grid_destroy(grid);
}

static void check_repeated_neighbors(void)
{
    PathGrid *grid;
    CHECK(!path_grid_create(3, 3, false, PATH_CORNERS_STRICT, &grid));
    Vec2 start = {0, 0}, goal = {2, 2};
    for (unsigned i = 0; i < 3; ++i) {
        // Equal-cost arrivals must not reopen settled cells or repeat them in a flood.
        GridPath visit;
        CHECK(!path_grid_reachable(grid, start, 4, 0, &visit));
        CHECK(visit.count == 9);
        unsigned seen = 0;
        for (size_t j = 0; j < visit.count; ++j) {
            CHECK(visit.cells[j] < 9);
            seen |= 1u << visit.cells[j];
        }
        CHECK(seen == 0x1ff);
        uint32_t step;
        CHECK(!path_grid_next_step(grid, start, goal, 0, &step));
        CHECK(step == 1 || step == 3);
        GridPath path;
        CHECK(!path_grid_find(grid, start, goal, 0, true, &path));
        CHECK(path.found && path.count == 5 && path.cost == 4);
    }
    path_grid_destroy(grid);
}

static void check_terrain_refresh(void)
{
    PathGrid *grid;
    CHECK(!path_grid_create(37, 3, false, PATH_CORNERS_STRICT, &grid));
    Vec2 start = {0, 0}, goal = {36, 0};
    uint32_t step;

    // Two unaligned rows span partial bytes and several complete bytes.
    Rect wall = {3, 1, 31, 2};
    for (unsigned i = 0; i < 2; ++i) {
        CHECK(!path_grid_edit_rect(grid, wall, PATH_EDIT_BLOCK, 0));
        CHECK(!path_grid_next_step(grid, start, goal, 0, &step) && step == 1);
    }
    for (int y = 0; y < 3; ++y) {
        for (int x = 0; x < 37; ++x) {
            bool blocked;
            CHECK(!path_grid_is_blocked(grid, (Vec2){x, y}, &blocked));
            CHECK(blocked == (y > 0 && x >= 3 && x < 34));
        }
    }

    // Only the last bit of the second complete byte changes.
    Rect strip = {8, 0, 16, 1};
    CHECK(!path_grid_edit_rect(grid, strip, PATH_EDIT_BLOCK, 0));
    CHECK(!path_grid_next_step(grid, start, goal, 0, &step) && step == UINT32_MAX);
    CHECK(!path_grid_block(grid, (Vec2){23, 0}, false));
    CHECK(!path_grid_block(grid, (Vec2){23, 1}, false));
    CHECK(!path_grid_block(grid, (Vec2){23, 2}, false));
    Vec2 below = {23, 2};
    CHECK(!path_grid_next_step(grid, below, goal, 0, &step) && step == 60);
    CHECK(!path_grid_edit_rect(grid, strip, PATH_EDIT_BLOCK, 0));
    CHECK(!path_grid_next_step(grid, below, goal, 0, &step) && step == UINT32_MAX);
    CHECK(!path_grid_edit_rect(grid, (Rect){0, 0, 37, 3}, PATH_EDIT_OPEN, 0));
    CHECK(!path_grid_next_step(grid, start, goal, 0, &step) && step == 1);

    // Refresh the same weighted gate by dense and sparse updates, then reopen it.
    PathTerrain patch[4] = {0};
    patch[1].weight = 9;
    CHECK(!path_grid_apply_terrain(grid, start, 2, 2, patch, 4));
    CHECK(!path_grid_next_step(grid, start, goal, 0, &step) && step == 37);
    PathTerrain gate = {.weight = 9, .offset = 1};
    CHECK(!path_grid_apply_terrain(grid, start, 2, 2, &gate, 1));
    CHECK(!path_grid_next_step(grid, start, goal, 0, &step) && step == 37);
    gate.weight = 1;
    CHECK(!path_grid_apply_terrain(grid, start, 2, 2, &gate, 1));
    CHECK(!path_grid_next_step(grid, start, goal, 0, &step) && step == 1);
    path_grid_destroy(grid);
}

static void check_shared_clearance(void)
{
    PathGrid *grid;
    CHECK(!path_grid_create(5, 5, false, PATH_CORNERS_STRICT, &grid));
    Vec2 goal = {1, 1}, toll = {2, 1}, start = {2, 2};
    uint32_t step;
    CHECK(!path_grid_set_weight(grid, toll, 9));

    // Expanding the toll queues start first. Its route improves through (1, 2).
    CHECK(!path_grid_next_step(grid, toll, goal, 0.5, &step) && step == 6);
    CHECK(!path_grid_next_step(grid, start, goal, 0.5, &step) && step == 11);
    CHECK(!path_grid_next_step(grid, start, goal, 0.5, &step) && step == 11);
    CHECK(!path_grid_next_step(grid, goal, goal, 0.5, &step) && step == 6);

    // A new start on the border has no clearance. Changing radius permits it.
    Vec2 edge = {0, 1};
    CHECK(!path_grid_next_step(grid, edge, goal, 0.5, &step) && step == UINT32_MAX);
    CHECK(!path_grid_next_step(grid, edge, goal, 0.49, &step) && step == 6);
    CHECK(!path_grid_next_step(grid, start, goal, 0.5, &step) && step == 11);

    // A neighboring obstacle can invalidate a reached cell without occupying it.
    Vec2 wall = {3, 2};
    CHECK(!path_grid_block(grid, wall, true));
    CHECK(!path_grid_next_step(grid, start, goal, 0.5, &step) && step == UINT32_MAX);
    CHECK(!path_grid_block(grid, wall, false));
    CHECK(!path_grid_next_step(grid, start, goal, 0.5, &step) && step == 11);
    path_grid_destroy(grid);
}

static void check_clearance(void)
{
    PathGrid *grid;
    CHECK(!path_grid_create(5, 5, true, PATH_CORNERS_ALLOW, &grid));
    Vec2 a = {0, 0}, b = {4, 4}, center = {2, 2};
    bool open;
    CHECK(!path_grid_line_clear(grid, a, b, 0.49, &open) && open);
    CHECK(!path_grid_line_clear(grid, a, b, 0.5, &open) && !open);
    CHECK(!path_grid_line_clear(grid, a, (Vec2){4.5, 0}, 0, &open) && !open);
    CHECK(!path_grid_line_clear(grid, a, (Vec2){-1e200, 0}, 0, &open) && !open);
    CHECK(!path_grid_line_clear(grid, a, b, 1e200, &open) && !open);
    CHECK(path_grid_line_clear(grid, a, b, -1, &open));
    CHECK(path_grid_line_clear(grid, a, b, NAN, &open));
    CHECK(path_grid_line_clear(grid, a, b, INFINITY, &open));
    CHECK(path_grid_line_clear(grid, (Vec2){NAN, 0}, b, 0, &open));
    CHECK(path_grid_line_clear(grid, a, (Vec2){0, -INFINITY}, 0, &open));
    CHECK(!path_grid_block(grid, center, true));
    CHECK(!path_grid_line_clear(grid, center, center, 0, &open) && !open);
    CHECK(!path_grid_line_clear(grid, (Vec2){1.125, 1}, (Vec2){1.125, 1}, 0.625, &open) && !open);
    CHECK(!path_grid_line_clear(grid, (Vec2){1.125, 1}, (Vec2){1.125, 1}, 0.624, &open) && open);
    // The infinite line crosses a wall beyond the endpoint.
    CHECK(!path_grid_line_clear(grid, a, (Vec2){1, 1}, 0.4, &open) && open);
    for (int i = 0; i < 4; ++i) {
        double sx = i & 1 ? -1 : 1, sy = i & 2 ? -1 : 1;
        Vec2 p = {2 + sx * 1.75, 2 + sy * 0.25};
        Vec2 q = {2 + sx * 0.25, 2 + sy * 1.75};
        CHECK(!path_grid_line_clear(grid, p, q, 0, &open) && open);
        p.x -= sx * 0.5;
        q.y -= sy * 0.5;
        CHECK(!path_grid_line_clear(grid, p, q, 0.35, &open) && open);
        CHECK(!path_grid_line_clear(grid, q, p, 0.36, &open) && !open);
        p.x -= sx * 0.5;
        q.y -= sy * 0.5;
        CHECK(!path_grid_line_clear(grid, p, q, 0, &open) && !open);
    }
    path_grid_destroy(grid);

    CHECK(!path_grid_create(101, 3, false, PATH_CORNERS_STRICT, &grid));
    CHECK(!path_grid_block(grid, (Vec2){70, 1}, true));
    a = (Vec2){0, 0.24999999999999992};
    b = (Vec2){100, 0.25000000000000006};
    CHECK(!path_grid_line_clear(grid, a, b, 0.25, &open) && !open);
    CHECK(!path_grid_line_clear(grid, b, a, 0.249999999, &open) && open);
    path_grid_destroy(grid);
}

static void check_disc_routes(void)
{
    PathGrid *grid;
    CHECK(!path_grid_create(12, 12, true, PATH_CORNERS_ALLOW, &grid));
    Vec2 a = {3, 3}, b = {4, 4}, wall = {5, 2};
    CHECK(!path_grid_block(grid, wall, true));
    GridPath path;
    uint32_t next;
    CHECK(path_grid_find(grid, a, b, NAN, true, &path));
    CHECK(path_grid_reachable(grid, a, 1, INFINITY, &path));
    CHECK(path_grid_next_step(grid, a, b, -1, &next));
    CHECK(!path_grid_find(grid, a, b, 1e200, true, &path) && !path.found);

    // Both centers fit the larger disc. Only the middle of the step clips
    // the corner, so neither point checks nor expanding side cells suffices.
    for (unsigned i = 0; i < 4; ++i) {
        double radius = i % 2 ? 1.45 : 1.4;
        CHECK(!path_grid_next_step(grid, a, b, radius, &next));
        CHECK(next == (i % 2 ? 51u : 52u));
    }
    CHECK(!path_grid_find(grid, a, b, 1.45, true, &path));
    path_grid_smooth(grid, &path, 1.45);
    CHECK(path.found && path.count == 3 && path.cost == 2 && path.cells[1] == 51);
    CHECK(!path_grid_block(grid, wall, false));
    CHECK(!path_grid_block(grid, (Vec2){5, 3}, true));
    CHECK(!path_grid_next_step(grid, a, b, 0.6, &next) && next == 52);

    // Compressing many straight steps must preserve clearance even when
    // a corner comes within a few rounding units of the disc.
    CHECK(!path_grid_block(grid, (Vec2){5, 3}, false));
    CHECK(!path_grid_block(grid, (Vec2){10, 7}, true));
    a = (Vec2){1, 1};
    b = (Vec2){10, 10};
    double radius = 1.414213562373085;
    CHECK(!path_grid_find(grid, a, b, radius, true, &path));
    path_grid_smooth(grid, &path, radius);
    CHECK(path.found && path.count == 2);
    bool clear;
    CHECK(!path_grid_line_clear(grid, a, b, radius, &clear) && clear);
    CHECK(!path_grid_line_clear(grid, b, a, sqrt(2), &clear) && !clear);
    CHECK(!path_grid_line_clear(grid, (Vec2){9, 6}, (Vec2){9, 8}, 0.499999999999998, &clear) && clear);
    path_grid_destroy(grid);
}

static void check_exact_positions(void)
{
    PathGrid *grid;
    GridPath path;
    CHECK(!path_grid_create(10, 9, false, PATH_CORNERS_STRICT, &grid));
    Vec2 start = {1.4, 2}, end = {7.6, 2};
    CHECK(path_grid_route(grid, start, end, NAN, &path));
    CHECK(path_grid_route(grid, (Vec2){INFINITY, 1}, end, 0, &path));
    CHECK(!path_grid_route(grid, start, (Vec2){9.5, 1}, 0, &path) && !path.found);
    CHECK(!path_grid_route(grid, start, end, 0.65, &path) && path.found && path.count == 0);
    CHECK(!path_grid_edit_rect(grid, (Rect){4, 0, 1, 5}, PATH_EDIT_BLOCK, 0));
    CHECK(!path_grid_block(grid, (Vec2){0, 2}, true));
    CHECK(!path_grid_block(grid, (Vec2){9, 2}, true));
    // First build the smaller, cardinal-only clearance mask.
    CHECK(!path_grid_find(grid, (Vec2){2, 2}, (Vec2){7, 2}, 0.65, true, &path) && path.found);
    CHECK(!path_grid_route(grid, start, end, 0.65, &path) && path.found && path.count > 0);
    Vec2 previous = start;
    for (size_t i = 0; i <= path.count; ++i) {
        Vec2 next = i == path.count ? end : path_grid_cell(grid, path.cells[i]);
        bool clear;
        CHECK(!path_grid_line_clear(grid, previous, next, 0.65, &clear) && clear);
        previous = next;
    }
    CHECK(!path_grid_edit_rect(grid, (Rect){4, 5, 1, 4}, PATH_EDIT_BLOCK, 0));
    CHECK(!path_grid_route(grid, start, end, 0.65, &path) && !path.found);
    path_grid_destroy(grid);

    CHECK(!path_grid_create(6, 2, true, PATH_CORNERS_ALLOW, &grid));
    CHECK(!path_grid_set_weight(grid, (Vec2){2, 1}, 3));
    CHECK(!path_grid_set_weight(grid, (Vec2){3, 1}, 2));
    CHECK(!path_grid_route(grid, (Vec2){2, 1}, (Vec2){2.75, 1}, 0, &path));
    CHECK(path.found && path.count == 0 && path.cost == 2);
    CHECK(!path_grid_route(grid, (Vec2){2.75, 1}, (Vec2){2, 1}, 0, &path));
    CHECK(path.found && path.cost == 2);
    // A line on a horizontal boundary uses the greater row index.
    CHECK(!path_grid_route(grid, (Vec2){2.25, 0.5}, (Vec2){2.5, 0.5}, 0, &path));
    CHECK(path.found && path.cost == 0.75);
    CHECK(!path_grid_route(grid, (Vec2){2, nextafter(0.5, 0)}, (Vec2){2.25, nextafter(0.5, 0)}, 0, &path));
    CHECK(path.found && path.cost == 0.25);
    CHECK(!path_grid_block(grid, (Vec2){0, 1}, true));
    CHECK(!path_grid_block(grid, (Vec2){1, 0}, true));
    CHECK(!path_grid_route(grid, (Vec2){0, 0}, (Vec2){1, 1}, 0, &path) && !path.found);
    path_grid_destroy(grid);

    // Both prices round to the same double after a long expensive crossing.
    // The last two diagonals still cost less than entering the middle cell.
    CHECK(!path_grid_create(65539, 3, false, PATH_CORNERS_STRICT, &grid));
    CHECK(!path_grid_edit_rect(grid, (Rect){0, 0, 65536, 3}, PATH_EDIT_WEIGHT, 1e6));
    CHECK(!path_grid_edit_rect(grid, (Rect){65536, 0, 3, 3}, PATH_EDIT_WEIGHT, 1e-6));
    CHECK(!path_grid_set_weight(grid, (Vec2){65537, 1}, 1.91e-6));
    for (int direction = 0; direction < 2; ++direction) {
        start = (Vec2){direction ? 65538 : 0, 1};
        end = (Vec2){direction ? 0 : 65538, 1};
        CHECK(!path_grid_route(grid, start, end, 0, &path));
        CHECK(path.found && path.count);
        bool detour = false;
        for (size_t i = 0; i < path.count; ++i) {
            Vec2 point = path_grid_cell(grid, path.cells[i]);
            if (point.x == 65537 && point.y != 1) {
                detour = true;
            }
        }
        CHECK(detour);
    }
    CHECK(!path_grid_edit_rect(grid, (Rect){0, 0, 65539, 3}, PATH_EDIT_WEIGHT, 1.01));
    CHECK(!path_grid_route(grid, start, end, 0, &path));
    CHECK(path.found && path.count == 0);
    path_grid_destroy(grid);

    // The direct line just clips expensive cells. Rounding both crossing
    // times to one double used to erase those intervals in one direction.
    CHECK(!path_grid_create(256, 256, true, PATH_CORNERS_STRICT, &grid));
    CHECK(!path_grid_edit_rect(grid, (Rect){0, 0, 256, 256}, PATH_EDIT_WEIGHT, 1e6));
    for (int i = 0; i < 256; ++i) {
        CHECK(!path_grid_set_weight(grid, (Vec2){i, i}, 1e-6));
    }
    start = (Vec2){0, 1.4e-14};
    end = (Vec2){255, 255};
    CHECK(!path_grid_route(grid, start, end, 0, &path));
    CHECK(path.found && path.count && path.cells[0] == 0 && path.cost < 0.000361);
    CHECK(!path_grid_route(grid, end, start, 0, &path));
    CHECK(path.found && path.count && path.cells[path.count - 1] == 0 && path.cost < 0.000361);
    path_grid_destroy(grid);
}

static void check_large_grid(void)
{
    PathGrid *grid;
    CHECK(path_grid_create(512, 512, true, PATH_CORNERS_STRICT, &grid) == NULL);
    GridPath path;
    Vec2 start = {0, 0}, goal = {511, 511};
    CHECK(path_grid_find(grid, start, goal, 0, true, &path) == NULL);
    CHECK(path.count == 512 && path.cells[0] == 0 && path.cells[path.count - 1] == 512 * 512 - 1);
    CHECK(fabs(path.cost - 511 * sqrt(2)) < 1e-9);
    CHECK(path_grid_block(grid, (Vec2){240, 240}, true) == NULL);
    CHECK(path_grid_find(grid, start, goal, 0, false, &path) == NULL);
    CHECK(path.found && !path.count);
    CHECK(fabs(path.cost - (509 * sqrt(2) + 4)) < 1e-9);
    CHECK(path_grid_set_weight(grid, (Vec2){10, 10}, 0.000001) == NULL);
    CHECK(path_grid_set_weight(grid, (Vec2){10, 10}, 1) == NULL);
    CHECK(path_grid_find(grid, start, goal, 0, true, &path) == NULL);
    CHECK(fabs(path.cost - (509 * sqrt(2) + 4)) < 1e-9);
    path_grid_destroy(grid);
}

int main(void)
{
    exercise_grids(false, PATH_CORNERS_STRICT);
    exercise_grids(true, PATH_CORNERS_STRICT);
    exercise_grids(true, PATH_CORNERS_ONE_OPEN);
    exercise_grids(true, PATH_CORNERS_ALLOW);
    check_repeated_neighbors();
    check_terrain_refresh();
    check_shared_clearance();
    check_large_grid();
    check_clearance();
    check_disc_routes();
    check_exact_positions();
    printf("A* matched the all-pairs oracle for %u weighted route queries\n", 4u * (1u << CELLS) * CELLS * CELLS);
    return EXIT_SUCCESS;
}
