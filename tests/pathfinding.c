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
    for (unsigned source = 0; source < CELLS; ++source) {
        for (unsigned target = 0; target < CELLS; ++target) {
            GridPath path;
            Vec2 a = {source % WIDTH, source / WIDTH}, b = {target % WIDTH, target / WIDTH};
            CHECK(path_grid_find(grid, a, b, true, &path) == NULL);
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

static void check_large_grid(void)
{
    PathGrid *grid;
    CHECK(path_grid_create(512, 512, true, PATH_CORNERS_STRICT, &grid) == NULL);
    GridPath path;
    Vec2 start = {0, 0}, goal = {511, 511};
    CHECK(path_grid_find(grid, start, goal, true, &path) == NULL);
    CHECK(path.count == 512 && path.cells[0] == 0 && path.cells[path.count - 1] == 512 * 512 - 1);
    CHECK(fabs(path.cost - 511 * sqrt(2)) < 1e-9);
    CHECK(path_grid_block(grid, (Vec2){240, 240}, true) == NULL);
    CHECK(path_grid_find(grid, start, goal, false, &path) == NULL);
    CHECK(path.found && !path.count);
    CHECK(fabs(path.cost - (509 * sqrt(2) + 4)) < 1e-9);
    path_grid_destroy(grid);
}

int main(void)
{
    exercise_grids(false, PATH_CORNERS_STRICT);
    exercise_grids(true, PATH_CORNERS_STRICT);
    exercise_grids(true, PATH_CORNERS_ONE_OPEN);
    exercise_grids(true, PATH_CORNERS_ALLOW);
    check_large_grid();
    printf("A* matched the all-pairs oracle for %u weighted route queries\n", 4u * (1u << CELLS) * CELLS * CELLS);
    return EXIT_SUCCESS;
}
