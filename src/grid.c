#include "grid.h"
#include "game_value.h"
#include "integer_math.h"

#include <math.h>

// Positions through this magnitude can still represent a half-cell offset.
static const double grid_position_limit = 4503599627370496.0;

typedef struct {
    double start, finish, distance;
    int64_t cell;
    int step;
    bool starts_on_boundary;
} GridAxis;

static bool valid_position(Vec2 point)
{
    return fabs(point.x) <= grid_position_limit && fabs(point.y) <= grid_position_limit;
}

bool grid_cell(Vec2 cell)
{
    return fabs(cell.x) < grid_position_limit && fabs(cell.y) < grid_position_limit &&
           trunc(cell.x) == cell.x && trunc(cell.y) == cell.y;
}

static GridAxis grid_axis(double start, double finish)
{
    int step = (finish > start) - (finish < start);
    double lower = floor(start);
    bool boundary = lower == start;
    return (GridAxis){start, finish, fabs(finish - start), (int64_t)lower - (boundary && step < 0), step, boundary};
}

static bool next_boundary(GridAxis axis, double *crossing)
{
    double boundary = (double)(axis.cell + (axis.step > 0));
    *crossing = fabs(boundary - axis.start);
    return axis.step > 0 ? boundary <= axis.finish : axis.step < 0 && boundary >= axis.finish;
}

static int compare_crossings(double x, double y, double width, double height)
{
    double first = x * height, second = y * width;
    if (first != second) {
        return first < second ? -1 : 1;
    }
    // Recover the rounding error when the products round to the same value.
    double first_error = fma(x, height, -first), second_error = fma(y, width, -second);
    return (first_error > second_error) - (first_error < second_error);
}

const char *grid_traverse(Vec2 start, Vec2 finish, GridCellVisitor visit, void *context)
{
    if (!valid_position(start) || !valid_position(finish)) {
        return "grid segment coordinates exceed the supported finite range";
    }
    GridAxis x = grid_axis(start.x, finish.x), y = grid_axis(start.y, finish.y);
    int64_t adjacent_x = x.cell + (x.step < 0 ? 1 : -1);
    int64_t adjacent_y = y.cell + (y.step < 0 ? 1 : -1);
    if (!visit(context, x.cell, y.cell, 0) ||
        (x.starts_on_boundary && !visit(context, adjacent_x, y.cell, 0)) ||
        (y.starts_on_boundary && !visit(context, x.cell, adjacent_y, 0)) ||
        (x.starts_on_boundary && y.starts_on_boundary && !visit(context, adjacent_x, adjacent_y, 0))) {
        return NULL;
    }
    bool vertical_boundary = !x.step && x.starts_on_boundary;
    bool horizontal_boundary = !y.step && y.starts_on_boundary;
    for (;;) {
        double next_x, next_y;
        bool has_x = next_boundary(x, &next_x), has_y = next_boundary(y, &next_y);
        if (!has_x && !has_y) {
            break;
        }
        int order = has_x && has_y ? compare_crossings(next_x, next_y, x.distance, y.distance) : has_x ? -1 : 1;
        double fraction = order <= 0 ? next_x / x.distance : next_y / y.distance;
        if (!order && (!visit(context, x.cell + x.step, y.cell, fraction) ||
                       !visit(context, x.cell, y.cell + y.step, fraction))) {
            break;
        }
        if (order <= 0) {
            x.cell += x.step;
        }
        if (order >= 0) {
            y.cell += y.step;
        }
        if (!visit(context, x.cell, y.cell, fraction) ||
            (vertical_boundary && !visit(context, x.cell - 1, y.cell, fraction)) ||
            (horizontal_boundary && !visit(context, x.cell, y.cell - 1, fraction))) {
            break;
        }
    }
    return NULL;
}

static bool whole_size(Vec2 size)
{
    return grid_cell(size) && size.x >= 0 && size.y >= 0;
}

static bool world_cell_size(Vec2 size)
{
    return isfinite(size.x) && isfinite(size.y) && size.x > 0 && size.y > 0;
}

static bool in_region(Vec2 cell, Vec2 origin, Vec2 size)
{
    return cell.x >= origin.x && cell.y >= origin.y &&
           cell.x - origin.x < size.x && cell.y - origin.y < size.y;
}

typedef struct {
    Vec2 radii;
    double inner;
    bool elliptical;
} GridShape;

static bool radius_valid(double radius)
{
    return radius >= 0 && radius < grid_position_limit;
}

static bool shape_at(NativeId operation, const Value *arguments, GridShape *shape)
{
    *shape = (GridShape){0};
    if (operation == NATIVE_GRID_ELLIPSE || operation == NATIVE_GRID_IN_ELLIPSE) {
        shape->elliptical = true;
        shape->radii = arguments[0].as.vec2;
    } else {
        bool ring = operation == NATIVE_GRID_RING || operation == NATIVE_GRID_IN_RING;
        double radius = arguments[ring].as.decimal;
        shape->radii = (Vec2){radius, radius};
        shape->inner = ring ? arguments[0].as.decimal : 0;
    }
    return radius_valid(shape->radii.x) && radius_valid(shape->radii.y) &&
           radius_valid(shape->inner) && shape->inner <= shape->radii.x;
}

static double ellipse_axis(double distance, double radius)
{
    return radius != 0.0 ? distance / radius : distance == 0 ? 0 : INFINITY;
}

static bool in_shape(Vec2 cell, Vec2 center, GridShape shape)
{
    double x = cell.x - center.x, y = cell.y - center.y;
    if (shape.elliptical) {
        x = ellipse_axis(x, shape.radii.x);
        y = ellipse_axis(y, shape.radii.y);
        return x * x + y * y <= 1;
    }
    double distance = x * x + y * y;
    return distance >= shape.inner * shape.inner && distance <= shape.radii.x * shape.radii.x;
}

static double wrap_cell(double cell, double size)
{
    double position = fmod(cell, size);
    return position < 0 ? position + size : position;
}

const char *grid_query(NativeId operation, const Value *args, Value *result)
{
    Vec2 cell = {0, 0};
    if (operation != NATIVE_GRID_TO_2D) {
        cell = args[0].as.vec2;
        if (operation != NATIVE_GRID_WORLD_TO_CELL && !grid_cell(cell)) {
            return "grid operations require whole-number cell coordinates within range";
        }
    }
    switch (operation) {
    case NATIVE_GRID_CELL_TO_WORLD: case NATIVE_GRID_WORLD_TO_CELL: {
        Vec2 size = args[1].as.vec2;
        if (!world_cell_size(size)) {
            return "grid cell size must have positive finite dimensions";
        }
        Vec2 point = operation == NATIVE_GRID_CELL_TO_WORLD ? (Vec2){cell.x * size.x, cell.y * size.y} :
                                                           (Vec2){floor(cell.x / size.x), floor(cell.y / size.y)};
        if (!isfinite(point.x) || !isfinite(point.y) || (operation == NATIVE_GRID_WORLD_TO_CELL && !grid_cell(point))) {
            return "grid coordinate conversion exceeds the supported range";
        }
        *result = value_vec2(point.x, point.y);
        return NULL;
    }
    case NATIVE_GRID_TO_1D: case NATIVE_GRID_TO_2D: {
        int64_t width = args[1].as.integer;
        if (width <= 0) {
            return "grid width must be positive";
        }
        if (operation == NATIVE_GRID_TO_2D) {
            int64_t index = args[0].as.integer;
            if (index < 0 || index % width >= (int64_t)grid_position_limit ||
                index / width >= (int64_t)grid_position_limit) {
                return "grid index cannot be represented as a nonnegative cell";
            }
            *result = value_vec2((double)(index % width), (double)(index / width));
            return NULL;
        }
        int64_t index;
        if (cell.x < 0 || cell.y < 0 || (int64_t)cell.x >= width ||
            !integer_multiply((int64_t)cell.y, width, &index) || !integer_add(index, (int64_t)cell.x, &index)) {
            return "grid cell cannot be represented as a row-major index at this width";
        }
        *result = value_integer(index);
        return NULL;
    }
    case NATIVE_GRID_IN_BOUNDS: case NATIVE_GRID_IN_REGION: {
        bool region = operation == NATIVE_GRID_IN_REGION;
        Vec2 origin = region ? args[1].as.vec2 : (Vec2){0, 0};
        Vec2 size = args[region ? 2 : 1].as.vec2;
        if (!grid_cell(origin) || !whole_size(size)) {
            return "grid region requires a whole-number origin and nonnegative whole dimensions";
        }
        *result = value_bool(in_region(cell, origin, size));
        return NULL;
    }
    case NATIVE_GRID_IN_CIRCLE: case NATIVE_GRID_IN_RING: case NATIVE_GRID_IN_ELLIPSE: {
        Vec2 center = args[1].as.vec2;
        GridShape shape;
        if (!grid_cell(center) || !shape_at(operation, args + 2, &shape)) {
            return "grid shape requires whole-number centers and nonnegative ordered radii within range";
        }
        *result = value_bool(in_shape(cell, center, shape));
        return NULL;
    }
    case NATIVE_GRID_CLAMP: case NATIVE_GRID_WRAP: {
        Vec2 size = args[1].as.vec2;
        if (!whole_size(size) || size.x == 0 || size.y == 0) {
            return "grid clamp and wrap require positive whole dimensions";
        }
        *result = operation == NATIVE_GRID_CLAMP ?
            value_vec2(fmax(0, fmin(cell.x, size.x - 1)), fmax(0, fmin(cell.y, size.y - 1))) :
            value_vec2(wrap_cell(cell.x, size.x), wrap_cell(cell.y, size.y));
        return NULL;
    }
    case NATIVE_GRID_MANHATTAN: case NATIVE_GRID_CHEBYSHEV: case NATIVE_GRID_EUCLIDEAN: {
        Vec2 other = args[1].as.vec2;
        if (!grid_cell(other)) {
            return "grid distance requires whole-number cells within range";
        }
        double x = fabs(cell.x - other.x), y = fabs(cell.y - other.y);
        *result = operation == NATIVE_GRID_EUCLIDEAN ? (Value){VALUE_FLOAT, {.decimal = vec2_distance(cell, other)}} :
            value_integer(operation == NATIVE_GRID_MANHATTAN ? (int64_t)x + (int64_t)y : (int64_t)fmax(x, y));
        return NULL;
    }
    default:
        return "invalid grid query";
    }
}

static const char *generate_region(Vec2 start, Vec2 finish, const Vec2 *center, const GridShape *shape,
                                   GridCellVisitor visit, void *context)
{
    if (!valid_position(start) || !valid_position(finish)) {
        return "grid shape exceeds the supported coordinate range";
    }
    int64_t width = (int64_t)finish.x - (int64_t)start.x, height = (int64_t)finish.y - (int64_t)start.y;
    if (width <= 0 || height <= 0) {
        return NULL;
    }
    if (height > GRID_GENERATION_LIMIT / width) {
        return "grid shape exceeds the cell generation limit";
    }
    for (int64_t y = (int64_t)start.y; y < (int64_t)finish.y; ++y) {
        for (int64_t x = (int64_t)start.x; x < (int64_t)finish.x; ++x) {
            if ((!shape || in_shape((Vec2){(double)x, (double)y}, *center, *shape)) && !visit(context, x, y, 0)) {
                return NULL;
            }
        }
    }
    return NULL;
}

const char *grid_generate(NativeId operation, const Value *args, GridCellVisitor visit, void *context)
{
    if (operation == NATIVE_GRID_OCCUPIED_CELLS) {
        Rect bounds = args[0].as.rect;
        Vec2 size = args[1].as.vec2;
        if (!world_cell_size(size) || bounds.width < 0 || bounds.height < 0) {
            return "occupied_cells requires nonnegative bounds and positive cell dimensions";
        }
        if (bounds.width == 0 || bounds.height == 0) {
            return NULL;
        }
        Vec2 start = {floor(bounds.x / size.x), floor(bounds.y / size.y)};
        Vec2 finish = {ceil((bounds.x + bounds.width) / size.x), ceil((bounds.y + bounds.height) / size.y)};
        return generate_region(start, finish, NULL, NULL, visit, context);
    }
    Vec2 cell = args[0].as.vec2;
    if (!grid_cell(cell)) {
        return operation == NATIVE_GRID_LINE ? "grid.line requires whole-number cell coordinates within range" :
                                               "grid shapes require whole-number cell coordinates within range";
    }
    if (operation == NATIVE_GRID_LINE) {
        Vec2 finish = args[1].as.vec2;
        if (!grid_cell(finish)) {
            return "grid.line requires whole-number cell coordinates within range";
        }
        return grid_traverse((Vec2){cell.x + 0.5, cell.y + 0.5}, (Vec2){finish.x + 0.5, finish.y + 0.5}, visit, context);
    }
    if (operation == NATIVE_GRID_NEIGHBORS) {
        static const int x[] = {0, 1, 0, -1, 1, 1, -1, -1};
        static const int y[] = {-1, 0, 1, 0, -1, 1, 1, -1};
        unsigned count = args[1].as.enumeration.integer == GRID_ALL ? 8 : 4;
        for (unsigned i = 0; i < count; ++i) {
            if (!visit(context, (int64_t)cell.x + x[i], (int64_t)cell.y + y[i], 0)) {
                break;
            }
        }
        return NULL;
    }
    if (operation == NATIVE_GRID_RECTANGLE) {
        Vec2 size = args[1].as.vec2;
        if (!whole_size(size)) {
            return "grid rectangle requires nonnegative whole dimensions";
        }
        if (args[2].as.boolean) {
            cell.x -= floor(size.x * 0.5);
            cell.y -= floor(size.y * 0.5);
        }
        return generate_region(cell, (Vec2){cell.x + size.x, cell.y + size.y}, NULL, NULL, visit, context);
    }
    GridShape shape;
    if (!shape_at(operation, args + 1, &shape)) {
        return "grid shape requires nonnegative ordered radii within range";
    }
    Vec2 radius = {floor(shape.radii.x), floor(shape.radii.y)};
    return generate_region((Vec2){cell.x - radius.x, cell.y - radius.y},
                           (Vec2){cell.x + radius.x + 1, cell.y + radius.y + 1}, &cell, &shape, visit, context);
}
