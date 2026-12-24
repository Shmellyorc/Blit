#include "bytecode.h"
#include "animation.h"
#include "audio.h"
#include "binary.h"
#include "compression.h"
#include "date.h"
#include "file_system.h"
#include "game_value.h"
#include "graphics.h"
#include "grid.h"
#include "image.h"
#include "input.h"
#include "network.h"
#include "particles.h"
#include "platform.h"
#include "pathfinding.h"
#include "physics.h"
#include "socket_transport.h"
#include "tile_import.h"
#include "tile_navigation.h"
#include "tween.h"
#include "ui_registry.h"
#include "viewport.h"
#include "web_transport.h"

#include <SDL3/SDL_mouse.h>

#ifdef BLIT_ENABLE_LOCALE
#include "localization.h"
#endif

#define TEXT(literal) {literal, sizeof(literal) - 1}

static const ParameterInfo assert_parameters[] = {
    {.name = TEXT("condition"), .type = TYPE_BOOL},
    {.name = TEXT("message"), .type = TYPE_STRING},
};

static const ParameterInfo div_parameters[] = {
    {.name = TEXT("left"), .type = TYPE_NUMBER},
    {.name = TEXT("right"), .type = TYPE_NUMBER},
};

static const ParameterInfo count_parameters[] = {
    {.name = TEXT("value"), .type = TYPE_ANY},
};

static const ParameterInfo get_parameters[] = {
    {.name = TEXT("collection"), .type = TYPE_ANY},
    {.name = TEXT("index"), .type = TYPE_ANY},
    {.name = TEXT("fallback"), .type = TYPE_ANY},
};

static const ParameterInfo set_parameters[] = {
    {.name = TEXT("collection"), .type = TYPE_ANY},
    {.name = TEXT("index"), .type = TYPE_ANY},
    {.name = TEXT("value"), .type = TYPE_ANY},
};

static const ParameterInfo dict_contains_parameters[] = {
    {.name = TEXT("key"), .type = TYPE_ANY},
};
static const ParameterInfo enum_contains_parameters[] = {{.name = TEXT("value"), .type = TYPE_ANY}};
static const ParameterInfo feature_parameters[] = {{.name = TEXT("tag"), .type = TYPE_STRING}};
#define SELF(label, kind) {.name = TEXT(label), .type = TYPE_##kind}
#define VECTOR_SELF SELF("vector", VEC2)
#define RECT_SELF SELF("bounds", RECT)
#define COLOR_SELF SELF("color", COLOR)
static const ParameterInfo vector_self[] = {VECTOR_SELF};
static const ParameterInfo vector_angle[] = {VECTOR_SELF, {.name = TEXT("angle"), .type = TYPE_NUMBER}};
static const ParameterInfo vector_other_parameters[] = {VECTOR_SELF, {.name = TEXT("other"), .type = TYPE_VEC2}};
static const ParameterInfo vector_lerp_parameters[] = {
    VECTOR_SELF, {.name = TEXT("target"), .type = TYPE_VEC2}, {.name = TEXT("amount"), .type = TYPE_FLOAT},
};
static const ParameterInfo vector_move_parameters[] = {
    VECTOR_SELF, {.name = TEXT("target"), .type = TYPE_VEC2}, {.name = TEXT("delta"), .type = TYPE_FLOAT},
};
static const ParameterInfo vector_normal_parameters[] = {VECTOR_SELF, {.name = TEXT("normal"), .type = TYPE_VEC2}};
static const ParameterInfo rect_self[] = {RECT_SELF};
static const ParameterInfo rect_point_parameters[] = {RECT_SELF, {.name = TEXT("point"), .type = TYPE_VEC2}};
static const ParameterInfo rect_other_parameters[] = {RECT_SELF, {.name = TEXT("other"), .type = TYPE_RECT}};
static const ParameterInfo rect_amount[] = {RECT_SELF, {.name = TEXT("amount"), .type = TYPE_FLOAT}};
static const ParameterInfo color_self[] = {COLOR_SELF};
static const ParameterInfo color_amount[] = {COLOR_SELF, {.name = TEXT("amount"), .type = TYPE_FLOAT}};
static const ParameterInfo spatial_entry_parameters[] = {
    {.name = TEXT("index"), .type = TYPE_SPATIAL_INDEX}, {.name = TEXT("id"), .type = TYPE_INT},
    {.name = TEXT("bounds"), .type = TYPE_RECT},
};
static const ParameterInfo spatial_query_parameters[] = {
    {.name = TEXT("index"), .type = TYPE_SPATIAL_INDEX}, {.name = TEXT("bounds"), .type = TYPE_RECT},
};
static const ParameterInfo preload_parameters[] = {
    {.name = TEXT("images"), .type = TYPE_ARRAY}, {.name = TEXT("sounds"), .type = TYPE_ARRAY},
};
static const ParameterInfo preload_take_parameters[] = {
    {.name = TEXT("batch"), .type = TYPE_PRELOAD_BATCH}, {.name = TEXT("index"), .type = TYPE_INT},
};
static const ParameterInfo color_lerp_parameters[] = {
    COLOR_SELF, {.name = TEXT("target"), .type = TYPE_COLOR}, {.name = TEXT("amount"), .type = TYPE_FLOAT},
};
#undef COLOR_SELF
#undef RECT_SELF
#undef VECTOR_SELF
#undef SELF
static const ParameterInfo color_hsv_parameters[] = {
    {.name = TEXT("hue"), .type = TYPE_FLOAT}, {.name = TEXT("saturation"), .type = TYPE_FLOAT},
    {.name = TEXT("value"), .type = TYPE_FLOAT}, {.name = TEXT("alpha"), .type = TYPE_BYTE},
};

static const ParameterInfo string_equals_parameters[] = {
    {.name = TEXT("other"), .type = TYPE_STRING}, {.name = TEXT("ignore_case"), .type = TYPE_BOOL},
};

static const ParameterInfo text_case_parameters[] = {{.name = TEXT("value"), .type = TYPE_STRING}};
static const ParameterInfo text_split_parameters[] = {
    {.name = TEXT("value"), .type = TYPE_STRING}, {.name = TEXT("separator"), .type = TYPE_STRING},
};
static const ParameterInfo text_join_parameters[] = {
    {.name = TEXT("values"), .type = TYPE_ARRAY}, {.name = TEXT("separator"), .type = TYPE_STRING},
};
static const ParameterInfo text_replace_parameters[] = {
    {.name = TEXT("value"), .type = TYPE_STRING}, {.name = TEXT("search"), .type = TYPE_STRING},
    {.name = TEXT("replacement"), .type = TYPE_STRING},
};
static const ParameterInfo text_prefix_parameters[] = {
    {.name = TEXT("value"), .type = TYPE_STRING}, {.name = TEXT("prefix"), .type = TYPE_STRING},
};
static const ParameterInfo text_suffix_parameters[] = {
    {.name = TEXT("value"), .type = TYPE_STRING}, {.name = TEXT("suffix"), .type = TYPE_STRING},
};
static const ParameterInfo text_substring_parameters[] = {
    {.name = TEXT("value"), .type = TYPE_STRING}, {.name = TEXT("start"), .type = TYPE_INT},
    {.name = TEXT("length"), .type = TYPE_INT},
};
static const ParameterInfo text_repeat_parameters[] = {
    {.name = TEXT("value"), .type = TYPE_STRING}, {.name = TEXT("count"), .type = TYPE_INT},
};
static const ParameterInfo text_pad_parameters[] = {
    {.name = TEXT("value"), .type = TYPE_STRING}, {.name = TEXT("length"), .type = TYPE_INT},
    {.name = TEXT("padding"), .type = TYPE_STRING},
};
static const ParameterInfo array_contains_parameters[] = {{.name = TEXT("value"), .type = TYPE_ANY}};
static const ParameterInfo array_slice_parameters[] = {
    {.name = TEXT("start"), .type = TYPE_NUMBER}, {.name = TEXT("length"), .type = TYPE_NUMBER},
};
static const ParameterInfo array_resize_parameters[] = {{.name = TEXT("size"), .type = TYPE_NUMBER}};
static const ParameterInfo array_sort_parameters[] = {{.name = TEXT("comparator"), .type = TYPE_FN}};

static const ParameterInfo add_parameters[] = {
    {.name = TEXT("collection"), .type = TYPE_ARRAY},
    {.name = TEXT("value"), .type = TYPE_ANY},
    {.name = TEXT("adopt"), .type = TYPE_BOOL},
    {.name = TEXT("index"), .type = TYPE_NUMBER},
};

static const ParameterInfo dict_add_parameters[] = {
    {.name = TEXT("collection"), .type = TYPE_DICT},
    {.name = TEXT("key"), .type = TYPE_ANY},
    {.name = TEXT("value"), .type = TYPE_ANY},
};

const Native native_dict_add = {TEXT("add"), dict_add_parameters, 3, 3, TYPE_VOID};

static const ParameterInfo remove_parameters[] = {
    {.name = TEXT("collection"), .type = TYPE_ANY},
    {.name = TEXT("index"), .type = TYPE_ANY},
    {.name = TEXT("value"), .type = TYPE_ANY},
};

static const ParameterInfo collection_parameters[] = {
    {.name = TEXT("collection"), .type = TYPE_ANY},
};

static const ParameterInfo find_parameters[] = {
    {.name = TEXT("collection"), .type = TYPE_ANY},
    {.name = TEXT("value"), .type = TYPE_ANY},
    {.name = TEXT("predicate"), .type = TYPE_FN},
};

static const ParameterInfo copy_parameters[] = {
    {.name = TEXT("collection"), .type = TYPE_ANY},
    {.name = TEXT("deep"), .type = TYPE_BOOL},
};

static const ParameterInfo convert_parameters[] = {
    {.name = TEXT("value"), .type = TYPE_ANY},
    {.name = TEXT("to"), .type = TYPE_STRING},
};

static const ParameterInfo create_parameters[] = {
    {.name = TEXT("kind"), .type = TYPE_STRING},
    {.name = TEXT("size"), .type = TYPE_NUMBER},
};

static const ParameterInfo wait_parameters[] = {
    {.name = TEXT("seconds"), .type = TYPE_NUMBER},
    {.name = TEXT("unscaled"), .type = TYPE_BOOL},
};
static const ParameterInfo scale_parameters[] = {{.name = TEXT("scale"), .type = TYPE_FLOAT}};
static const ParameterInfo timer_parameters[] = {
    {.name = TEXT("seconds"), .type = TYPE_FLOAT}, {.name = TEXT("repeat"), .type = TYPE_BOOL},
    {.name = TEXT("unscaled"), .type = TYPE_BOOL},
};
static const ParameterInfo timer_start_parameters[] = {
    {.name = TEXT("timer"), .type = TYPE_TIMER}, {.name = TEXT("seconds"), .type = TYPE_FLOAT},
};
static const ParameterInfo timer_stop_parameters[] = {{.name = TEXT("timer"), .type = TYPE_TIMER}};
static const ParameterInfo timer_repeat_parameters[] = {
    {.name = TEXT("timer"), .type = TYPE_TIMER}, {.name = TEXT("enabled"), .type = TYPE_BOOL},
};

#define NUMBER_PARAMETER(field) {.name = TEXT(field), .type = TYPE_NUMBER}

static const ParameterInfo clamp_parameters[] = {
    NUMBER_PARAMETER("value"), NUMBER_PARAMETER("minimum"), NUMBER_PARAMETER("maximum"),
};

static const ParameterInfo lerp_parameters[] = {
    NUMBER_PARAMETER("start"), NUMBER_PARAMETER("finish"), NUMBER_PARAMETER("amount"),
};

static const ParameterInfo move_parameters[] = {
    NUMBER_PARAMETER("value"), NUMBER_PARAMETER("target"), NUMBER_PARAMETER("delta"),
};

static const ParameterInfo remap_parameters[] = {
    NUMBER_PARAMETER("value"), NUMBER_PARAMETER("from_minimum"), NUMBER_PARAMETER("from_maximum"),
    NUMBER_PARAMETER("to_minimum"), NUMBER_PARAMETER("to_maximum"),
};

static const ParameterInfo snap_parameters[] = {
    NUMBER_PARAMETER("value"), NUMBER_PARAMETER("increment"),
};

static const ParameterInfo angle_parameters[] = {NUMBER_PARAMETER("angle")};
static const ParameterInfo math_value_parameters[] = {NUMBER_PARAMETER("value")};
static const ParameterInfo atan2_parameters[] = {NUMBER_PARAMETER("y"), NUMBER_PARAMETER("x")};
static const ParameterInfo pow_parameters[] = {NUMBER_PARAMETER("base"), NUMBER_PARAMETER("exponent")};
static const ParameterInfo approximately_parameters[] = {
    NUMBER_PARAMETER("left"), NUMBER_PARAMETER("right"), NUMBER_PARAMETER("epsilon"),
};

static const ParameterInfo vec2_parameters[] = {NUMBER_PARAMETER("x"), NUMBER_PARAMETER("y")};
static const ParameterInfo rect_parameters[] = {
    NUMBER_PARAMETER("x"), NUMBER_PARAMETER("y"), NUMBER_PARAMETER("width"), NUMBER_PARAMETER("height"),
};
static const ParameterInfo color_parameters[] = {
    {.name = TEXT("r"), .type = TYPE_BYTE}, {.name = TEXT("g"), .type = TYPE_BYTE},
    {.name = TEXT("b"), .type = TYPE_BYTE}, {.name = TEXT("a"), .type = TYPE_BYTE},
};

#define GAME_PARAMETER(field, kind) {.name = TEXT(field), .type = kind}

static const ParameterInfo point_rect_parameters[] = {
    GAME_PARAMETER("point", TYPE_VEC2), GAME_PARAMETER("bounds", TYPE_RECT),
};
static const ParameterInfo point_circle_parameters[] = {
    GAME_PARAMETER("point", TYPE_VEC2), GAME_PARAMETER("center", TYPE_VEC2), NUMBER_PARAMETER("radius"),
};
static const ParameterInfo point_segment_parameters[] = {
    GAME_PARAMETER("point", TYPE_VEC2), GAME_PARAMETER("start", TYPE_VEC2), GAME_PARAMETER("finish", TYPE_VEC2),
};
static const ParameterInfo point_polygon_parameters[] = {
    GAME_PARAMETER("point", TYPE_VEC2), GAME_PARAMETER("vertices", TYPE_ARRAY),
};
static const ParameterInfo rect_rect_parameters[] = {
    GAME_PARAMETER("a", TYPE_RECT), GAME_PARAMETER("b", TYPE_RECT),
};
static const ParameterInfo circle_circle_parameters[] = {
    GAME_PARAMETER("a", TYPE_VEC2), NUMBER_PARAMETER("radius_a"),
    GAME_PARAMETER("b", TYPE_VEC2), NUMBER_PARAMETER("radius_b"),
};
static const ParameterInfo circle_rect_parameters[] = {
    GAME_PARAMETER("center", TYPE_VEC2), NUMBER_PARAMETER("radius"), GAME_PARAMETER("bounds", TYPE_RECT),
};
static const ParameterInfo segment_segment_parameters[] = {
    GAME_PARAMETER("a", TYPE_VEC2), GAME_PARAMETER("b", TYPE_VEC2),
    GAME_PARAMETER("c", TYPE_VEC2), GAME_PARAMETER("d", TYPE_VEC2),
};
static const ParameterInfo polygon_polygon_parameters[] = {
    GAME_PARAMETER("a", TYPE_ARRAY), GAME_PARAMETER("b", TYPE_ARRAY),
};

static const ParameterInfo seed_parameters[] = {GAME_PARAMETER("seed", TYPE_INT)};
static const ParameterInfo random_int_parameters[] = {
    GAME_PARAMETER("minimum", TYPE_INT), GAME_PARAMETER("maximum", TYPE_INT),
};
static const ParameterInfo random_float_parameters[] = {
    GAME_PARAMETER("minimum", TYPE_FLOAT), GAME_PARAMETER("maximum", TYPE_FLOAT),
};
static const ParameterInfo array_parameters[] = {GAME_PARAMETER("collection", TYPE_ARRAY)};

static const ParameterInfo noise_parameters[] = {
    GAME_PARAMETER("x", TYPE_FLOAT), GAME_PARAMETER("y", TYPE_FLOAT), GAME_PARAMETER("seed", TYPE_INT),
};
static const ParameterInfo fractal_parameters[] = {
    GAME_PARAMETER("x", TYPE_FLOAT), GAME_PARAMETER("y", TYPE_FLOAT), GAME_PARAMETER("kind", TYPE_NOISE_KIND),
    GAME_PARAMETER("seed", TYPE_INT), GAME_PARAMETER("octaves", TYPE_INT),
    GAME_PARAMETER("lacunarity", TYPE_FLOAT), GAME_PARAMETER("gain", TYPE_FLOAT),
};
static const ParameterInfo ease_parameters[] = {GAME_PARAMETER("amount", TYPE_FLOAT)};
static const ParameterInfo path_parameters[] = {GAME_PARAMETER("path", TYPE_STRING)};
static const ParameterInfo path_join_parameters[] = {
    GAME_PARAMETER("base", TYPE_STRING), GAME_PARAMETER("tail", TYPE_STRING),
};
static const ParameterInfo fs_open_parameters[] = {
    GAME_PARAMETER("path", TYPE_STRING), GAME_PARAMETER("mode", TYPE_FILE_MODE),
};
static const ParameterInfo fs_handle_parameters[] = {GAME_PARAMETER("file", TYPE_FILE)};
static const ParameterInfo fs_read_parameters[] = {
    GAME_PARAMETER("file", TYPE_FILE), GAME_PARAMETER("size", TYPE_INT),
};
static const ParameterInfo fs_write_parameters[] = {
    GAME_PARAMETER("file", TYPE_FILE), GAME_PARAMETER("bytes", TYPE_ARRAY),
};
static const ParameterInfo fs_seek_parameters[] = {
    GAME_PARAMETER("file", TYPE_FILE), GAME_PARAMETER("offset", TYPE_INT), GAME_PARAMETER("origin", TYPE_FILE_ORIGIN),
};
static const ParameterInfo fs_text_parameters[] = {
    GAME_PARAMETER("path", TYPE_STRING), GAME_PARAMETER("text", TYPE_STRING),
};
static const ParameterInfo fs_bytes_parameters[] = {
    GAME_PARAMETER("path", TYPE_STRING), GAME_PARAMETER("bytes", TYPE_ARRAY),
};
static const ParameterInfo fs_mkdir_parameters[] = {
    GAME_PARAMETER("path", TYPE_STRING), GAME_PARAMETER("parents", TYPE_BOOL),
};
static const ParameterInfo fs_transfer_parameters[] = {
    GAME_PARAMETER("from", TYPE_STRING), GAME_PARAMETER("to", TYPE_STRING),
};
static const ParameterInfo fs_userdata_parameters[] = {GAME_PARAMETER("game_id", TYPE_STRING)};
static const ParameterInfo binary_create_parameters[] = {GAME_PARAMETER("size", TYPE_INT)};
static const ParameterInfo binary_read_parameters[] = {
    GAME_PARAMETER("bytes", TYPE_ARRAY), GAME_PARAMETER("offset", TYPE_INT), GAME_PARAMETER("endian", TYPE_BINARY_ENDIAN),
};
static const ParameterInfo binary_integer_parameters[] = {
    GAME_PARAMETER("bytes", TYPE_ARRAY), GAME_PARAMETER("offset", TYPE_INT),
    GAME_PARAMETER("value", TYPE_INT), GAME_PARAMETER("endian", TYPE_BINARY_ENDIAN),
};
static const ParameterInfo binary_float_parameters[] = {
    GAME_PARAMETER("bytes", TYPE_ARRAY), GAME_PARAMETER("offset", TYPE_INT),
    GAME_PARAMETER("value", TYPE_FLOAT), GAME_PARAMETER("endian", TYPE_BINARY_ENDIAN),
};
static const ParameterInfo binary_decode_parameters[] = {GAME_PARAMETER("bytes", TYPE_ARRAY)};
static const ParameterInfo binary_encode_parameters[] = {
    GAME_PARAMETER("value", TYPE_ANY), GAME_PARAMETER("compress", TYPE_BOOL),
};
static const ParameterInfo binary_save_parameters[] = {
    GAME_PARAMETER("path", TYPE_STRING), GAME_PARAMETER("value", TYPE_ANY),
    GAME_PARAMETER("compress", TYPE_BOOL),
};
static const ParameterInfo checked_offset_parameters[] = {GAME_PARAMETER("offset", TYPE_INT)};
static const ParameterInfo checked_read_parameters[] = {
    GAME_PARAMETER("offset", TYPE_INT), GAME_PARAMETER("endian", TYPE_BINARY_ENDIAN),
};
static const ParameterInfo checked_integer_parameters[] = {
    GAME_PARAMETER("offset", TYPE_INT), GAME_PARAMETER("value", TYPE_INT), GAME_PARAMETER("endian", TYPE_BINARY_ENDIAN),
};
static const ParameterInfo checked_float_parameters[] = {
    GAME_PARAMETER("offset", TYPE_INT), GAME_PARAMETER("value", TYPE_FLOAT), GAME_PARAMETER("endian", TYPE_BINARY_ENDIAN),
};
static const ParameterInfo checked_bytes_parameters[] = {
    GAME_PARAMETER("offset", TYPE_INT), GAME_PARAMETER("bytes", TYPE_ARRAY),
};
static const ParameterInfo checked_text_parameters[] = {
    GAME_PARAMETER("offset", TYPE_INT), GAME_PARAMETER("text", TYPE_STRING),
};
static const ParameterInfo checked_compare_parameters[] = {
    GAME_PARAMETER("other", TYPE_CHECKED_BINARY), GAME_PARAMETER("offset", TYPE_INT),
    GAME_PARAMETER("other_offset", TYPE_INT), GAME_PARAMETER("length", TYPE_INT),
};
static const ParameterInfo checked_save_parameters[] = {
    GAME_PARAMETER("path", TYPE_STRING), GAME_PARAMETER("compress", TYPE_BOOL), GAME_PARAMETER("integrity", TYPE_BOOL),
};
static const ParameterInfo json_parse_parameters[] = {GAME_PARAMETER("text", TYPE_STRING)};
static const ParameterInfo compress_encode_parameters[] = {
    GAME_PARAMETER("bytes", TYPE_ARRAY), GAME_PARAMETER("format", TYPE_COMPRESSION_FORMAT), GAME_PARAMETER("level", TYPE_INT),
};
static const ParameterInfo compress_decode_parameters[] = {
    GAME_PARAMETER("bytes", TYPE_ARRAY), GAME_PARAMETER("format", TYPE_COMPRESSION_FORMAT), GAME_PARAMETER("limit", TYPE_INT),
};
static const ParameterInfo archive_create_parameters[] = {
    GAME_PARAMETER("path", TYPE_STRING), GAME_PARAMETER("format", TYPE_COMPRESSION_FORMAT),
    GAME_PARAMETER("level", TYPE_INT), GAME_PARAMETER("key", TYPE_ARRAY),
};
static const ParameterInfo archive_open_parameters[] = {
    GAME_PARAMETER("path", TYPE_STRING), GAME_PARAMETER("key", TYPE_ARRAY),
};
static const ParameterInfo archive_handle_parameters[] = {GAME_PARAMETER("archive", TYPE_ARCHIVE)};
static const ParameterInfo archive_entry_parameters[] = {
    GAME_PARAMETER("archive", TYPE_ARCHIVE), GAME_PARAMETER("name", TYPE_STRING),
};
static const ParameterInfo archive_add_parameters[] = {
    GAME_PARAMETER("archive", TYPE_ARCHIVE), GAME_PARAMETER("name", TYPE_STRING), GAME_PARAMETER("bytes", TYPE_ARRAY),
};
static const ParameterInfo archive_add_file_parameters[] = {
    GAME_PARAMETER("archive", TYPE_ARCHIVE), GAME_PARAMETER("name", TYPE_STRING), GAME_PARAMETER("file", TYPE_FILE),
};
static const ParameterInfo archive_read_parameters[] = {
    GAME_PARAMETER("archive", TYPE_ARCHIVE), GAME_PARAMETER("name", TYPE_STRING),
    GAME_PARAMETER("offset", TYPE_INT), GAME_PARAMETER("size", TYPE_INT),
};
static const ParameterInfo archive_mount_parameters[] = {
    GAME_PARAMETER("archive", TYPE_ARCHIVE), GAME_PARAMETER("location", TYPE_STRING), GAME_PARAMETER("overlay", TYPE_BOOL),
};
static const ParameterInfo archive_unmount_parameters[] = {GAME_PARAMETER("id", TYPE_INT)};
static const ParameterInfo date_now_parameters[] = {GAME_PARAMETER("zone", TYPE_STRING)};
static const ParameterInfo date_from_timestamp_parameters[] = {
    GAME_PARAMETER("timestamp", TYPE_INT), GAME_PARAMETER("zone", TYPE_STRING),
};
static const ParameterInfo date_value_parameters[] = {GAME_PARAMETER("value", TYPE_DATE)};
static const ParameterInfo date_create_parameters[] = {
    GAME_PARAMETER("year", TYPE_INT), GAME_PARAMETER("month", TYPE_INT), GAME_PARAMETER("day", TYPE_INT),
    GAME_PARAMETER("hour", TYPE_INT), GAME_PARAMETER("minute", TYPE_INT), GAME_PARAMETER("second", TYPE_INT),
    GAME_PARAMETER("zone", TYPE_STRING),
};
static const ParameterInfo date_parse_parameters[] = {
    GAME_PARAMETER("text", TYPE_STRING), GAME_PARAMETER("format", TYPE_STRING), GAME_PARAMETER("zone", TYPE_STRING),
};
static const ParameterInfo date_format_parameters[] = {
    GAME_PARAMETER("value", TYPE_DATE), GAME_PARAMETER("format", TYPE_STRING),
};
static const ParameterInfo date_zone_parameters[] = {
    GAME_PARAMETER("value", TYPE_DATE), GAME_PARAMETER("zone", TYPE_STRING),
};
static const ParameterInfo date_add_parameters[] = {
    GAME_PARAMETER("value", TYPE_DATE), GAME_PARAMETER("seconds", TYPE_INT), GAME_PARAMETER("days", TYPE_INT),
    GAME_PARAMETER("months", TYPE_INT), GAME_PARAMETER("years", TYPE_INT),
};
static const ParameterInfo date_diff_parameters[] = {
    GAME_PARAMETER("value", TYPE_DATE), GAME_PARAMETER("other", TYPE_DATE),
};
static const ParameterInfo date_year_parameters[] = {GAME_PARAMETER("year", TYPE_INT)};
static const ParameterInfo date_month_parameters[] = {
    GAME_PARAMETER("year", TYPE_INT), GAME_PARAMETER("month", TYPE_INT),
};
static const ParameterInfo clipboard_parameters[] = {GAME_PARAMETER("text", TYPE_STRING)};
static const ParameterInfo url_parameters[] = {GAME_PARAMETER("url", TYPE_STRING)};
static const ParameterInfo exit_parameters[] = {GAME_PARAMETER("code", TYPE_INT)};
static const ParameterInfo notify_parameters[] = {GAME_PARAMETER("until_focused", TYPE_BOOL)};
static const ParameterInfo window_create_parameters[] = {
    GAME_PARAMETER("width", TYPE_INT), GAME_PARAMETER("height", TYPE_INT),
    GAME_PARAMETER("title", TYPE_STRING), GAME_PARAMETER("logical_width", TYPE_INT),
    GAME_PARAMETER("logical_height", TYPE_INT), GAME_PARAMETER("scale", TYPE_WINDOW_SCALE),
    GAME_PARAMETER("hidden", TYPE_BOOL), GAME_PARAMETER("resizable", TYPE_BOOL),
    GAME_PARAMETER("high_dpi", TYPE_BOOL), GAME_PARAMETER("vsync", TYPE_BOOL),
    GAME_PARAMETER("filter", TYPE_WINDOW_FILTER),
};
static const ParameterInfo window_size_parameters[] = {
    GAME_PARAMETER("width", TYPE_INT), GAME_PARAMETER("height", TYPE_INT),
};
static const ParameterInfo window_viewport_parameters[] = {
    GAME_PARAMETER("width", TYPE_INT), GAME_PARAMETER("height", TYPE_INT), GAME_PARAMETER("scale", TYPE_WINDOW_SCALE),
    GAME_PARAMETER("filter", TYPE_WINDOW_FILTER),
};
static const ParameterInfo window_position_parameters[] = {GAME_PARAMETER("position", TYPE_VEC2)};
static const ParameterInfo window_title_parameters[] = {GAME_PARAMETER("title", TYPE_STRING)};
static const ParameterInfo window_toggle_parameters[] = {GAME_PARAMETER("enabled", TYPE_BOOL)};
static const ParameterInfo window_filter_parameters[] = {GAME_PARAMETER("filter", TYPE_WINDOW_FILTER)};
static const ParameterInfo monitor_id_parameters[] = {GAME_PARAMETER("id", TYPE_INT)};
static const ParameterInfo window_mode_parameters[] = {
    GAME_PARAMETER("mode", TYPE_WINDOW_MODE), GAME_PARAMETER("id", TYPE_INT),
    GAME_PARAMETER("width", TYPE_INT), GAME_PARAMETER("height", TYPE_INT), GAME_PARAMETER("refresh_rate", TYPE_FLOAT),
};
static const ParameterInfo window_fps_parameters[] = {GAME_PARAMETER("fps", TYPE_FLOAT)};
static const ParameterInfo draw_clear_parameters[] = {GAME_PARAMETER("color", TYPE_COLOR)};
static const ParameterInfo draw_pixel_parameters[] = {
    GAME_PARAMETER("position", TYPE_VEC2), GAME_PARAMETER("color", TYPE_COLOR),
};
static const ParameterInfo draw_line_parameters[] = {
    GAME_PARAMETER("start", TYPE_VEC2), GAME_PARAMETER("finish", TYPE_VEC2),
    GAME_PARAMETER("color", TYPE_COLOR), GAME_PARAMETER("width", TYPE_FLOAT),
};
static const ParameterInfo draw_rect_parameters[] = {
    GAME_PARAMETER("bounds", TYPE_RECT), GAME_PARAMETER("color", TYPE_COLOR),
    GAME_PARAMETER("filled", TYPE_BOOL), GAME_PARAMETER("thickness", TYPE_FLOAT),
};
static const ParameterInfo draw_triangle_parameters[] = {
    GAME_PARAMETER("a", TYPE_VEC2), GAME_PARAMETER("b", TYPE_VEC2), GAME_PARAMETER("c", TYPE_VEC2),
    GAME_PARAMETER("color", TYPE_COLOR), GAME_PARAMETER("filled", TYPE_BOOL), GAME_PARAMETER("thickness", TYPE_FLOAT),
};
static const ParameterInfo draw_circle_parameters[] = {
    GAME_PARAMETER("center", TYPE_VEC2), GAME_PARAMETER("radius", TYPE_FLOAT), GAME_PARAMETER("color", TYPE_COLOR),
    GAME_PARAMETER("filled", TYPE_BOOL), GAME_PARAMETER("thickness", TYPE_FLOAT),
};
static const ParameterInfo draw_blit_parameters[] = {
    GAME_PARAMETER("source", TYPE_ANY), GAME_PARAMETER("position", TYPE_VEC2), GAME_PARAMETER("region", TYPE_RECT),
    GAME_PARAMETER("scale", TYPE_VEC2), GAME_PARAMETER("rotation", TYPE_FLOAT), GAME_PARAMETER("origin", TYPE_VEC2),
    GAME_PARAMETER("tint", TYPE_COLOR), GAME_PARAMETER("linear", TYPE_BOOL),
};
static const ParameterInfo draw_target_parameters[] = {GAME_PARAMETER("target", TYPE_ANY)};
static const ParameterInfo draw_camera_parameters[] = {GAME_PARAMETER("camera", TYPE_ANY)};
static const ParameterInfo image_create_parameters[] = {
    GAME_PARAMETER("width", TYPE_INT), GAME_PARAMETER("height", TYPE_INT), GAME_PARAMETER("color", TYPE_COLOR),
};
static const ParameterInfo image_from_pixels_parameters[] = {
    GAME_PARAMETER("width", TYPE_INT), GAME_PARAMETER("height", TYPE_INT), GAME_PARAMETER("pixels", TYPE_ARRAY),
};
static const ParameterInfo image_decode_parameters[] = {GAME_PARAMETER("bytes", TYPE_ARRAY)};
static const ParameterInfo image_object_parameters[] = {GAME_PARAMETER("image", TYPE_IMAGE)};
static const ParameterInfo image_save_parameters[] = {
    GAME_PARAMETER("image", TYPE_IMAGE), GAME_PARAMETER("path", TYPE_STRING),
    GAME_PARAMETER("quality", TYPE_INT), GAME_PARAMETER("lossless", TYPE_BOOL),
};
static const ParameterInfo image_encode_parameters[] = {
    GAME_PARAMETER("image", TYPE_IMAGE), GAME_PARAMETER("format", TYPE_IMAGE_FORMAT),
    GAME_PARAMETER("quality", TYPE_INT), GAME_PARAMETER("lossless", TYPE_BOOL),
};
static const ParameterInfo image_pixel_parameters[] = {
    GAME_PARAMETER("image", TYPE_IMAGE), GAME_PARAMETER("x", TYPE_INT), GAME_PARAMETER("y", TYPE_INT),
    GAME_PARAMETER("color", TYPE_COLOR),
};
static const ParameterInfo image_fill_parameters[] = {
    GAME_PARAMETER("image", TYPE_IMAGE), GAME_PARAMETER("color", TYPE_COLOR),
};
static const ParameterInfo image_replace_parameters[] = {
    GAME_PARAMETER("image", TYPE_IMAGE), GAME_PARAMETER("from", TYPE_COLOR), GAME_PARAMETER("to", TYPE_COLOR),
};
static const ParameterInfo image_rectangle_parameters[] = {
    GAME_PARAMETER("image", TYPE_IMAGE), GAME_PARAMETER("x", TYPE_INT), GAME_PARAMETER("y", TYPE_INT),
    GAME_PARAMETER("width", TYPE_INT), GAME_PARAMETER("height", TYPE_INT),
};
static const ParameterInfo image_resize_parameters[] = {
    GAME_PARAMETER("image", TYPE_IMAGE), GAME_PARAMETER("width", TYPE_INT), GAME_PARAMETER("height", TYPE_INT),
    GAME_PARAMETER("linear", TYPE_BOOL),
};
static const ParameterInfo image_rotate_parameters[] = {
    GAME_PARAMETER("image", TYPE_IMAGE), GAME_PARAMETER("degrees", TYPE_FLOAT), GAME_PARAMETER("linear", TYPE_BOOL),
};
static const ParameterInfo image_flip_parameters[] = {
    GAME_PARAMETER("image", TYPE_IMAGE), GAME_PARAMETER("horizontal", TYPE_BOOL), GAME_PARAMETER("vertical", TYPE_BOOL),
};
static const ParameterInfo image_palette_parameters[] = {
    GAME_PARAMETER("image", TYPE_IMAGE), GAME_PARAMETER("limit", TYPE_INT),
};
static const ParameterInfo canvas_create_parameters[] = {
    GAME_PARAMETER("width", TYPE_INT), GAME_PARAMETER("height", TYPE_INT), GAME_PARAMETER("linear", TYPE_BOOL),
};
static const ParameterInfo canvas_object_parameters[] = {GAME_PARAMETER("canvas", TYPE_CANVAS)};
static const ParameterInfo canvas_resize_parameters[] = {
    GAME_PARAMETER("canvas", TYPE_CANVAS), GAME_PARAMETER("width", TYPE_INT), GAME_PARAMETER("height", TYPE_INT),
};
static const ParameterInfo canvas_filter_parameters[] = {
    GAME_PARAMETER("canvas", TYPE_CANVAS), GAME_PARAMETER("linear", TYPE_BOOL),
};
static const ParameterInfo camera_create_parameters[] = {
    GAME_PARAMETER("position", TYPE_VEC2), GAME_PARAMETER("zoom", TYPE_FLOAT),
    GAME_PARAMETER("rotation", TYPE_FLOAT), GAME_PARAMETER("offset", TYPE_VEC2),
    GAME_PARAMETER("pixel_snap", TYPE_BOOL), GAME_PARAMETER("smoothing", TYPE_FLOAT),
};
static const ParameterInfo camera_object_parameters[] = {GAME_PARAMETER("camera", TYPE_CAMERA)};
static const ParameterInfo camera_position_parameters[] = {
    GAME_PARAMETER("camera", TYPE_CAMERA), GAME_PARAMETER("position", TYPE_VEC2),
};
static const ParameterInfo camera_offset_parameters[] = {
    GAME_PARAMETER("camera", TYPE_CAMERA), GAME_PARAMETER("offset", TYPE_VEC2),
};
static const ParameterInfo camera_zoom_parameters[] = {
    GAME_PARAMETER("camera", TYPE_CAMERA), GAME_PARAMETER("zoom", TYPE_FLOAT),
};
static const ParameterInfo camera_rotation_parameters[] = {
    GAME_PARAMETER("camera", TYPE_CAMERA), GAME_PARAMETER("degrees", TYPE_FLOAT),
};
static const ParameterInfo camera_bounds_parameters[] = {
    GAME_PARAMETER("camera", TYPE_CAMERA), GAME_PARAMETER("bounds", TYPE_ANY),
};
static const ParameterInfo camera_smoothing_parameters[] = {
    GAME_PARAMETER("camera", TYPE_CAMERA), GAME_PARAMETER("rate", TYPE_FLOAT),
};
static const ParameterInfo camera_snap_parameters[] = {
    GAME_PARAMETER("camera", TYPE_CAMERA), GAME_PARAMETER("enabled", TYPE_BOOL),
};
static const ParameterInfo camera_shake_parameters[] = {
    GAME_PARAMETER("camera", TYPE_CAMERA), GAME_PARAMETER("strength", TYPE_FLOAT),
    GAME_PARAMETER("seconds", TYPE_FLOAT), GAME_PARAMETER("frequency", TYPE_FLOAT),
};
static const ParameterInfo camera_update_parameters[] = {
    GAME_PARAMETER("camera", TYPE_CAMERA), GAME_PARAMETER("seconds", TYPE_FLOAT),
};
static const ParameterInfo camera_map_parameters[] = {
    GAME_PARAMETER("camera", TYPE_CAMERA), GAME_PARAMETER("position", TYPE_VEC2), GAME_PARAMETER("size", TYPE_VEC2),
};
static const ParameterInfo font_load_parameters[] = {
    GAME_PARAMETER("path", TYPE_STRING), GAME_PARAMETER("index", TYPE_INT),
};
static const ParameterInfo font_create_parameters[] = {
    GAME_PARAMETER("path", TYPE_STRING), GAME_PARAMETER("chars", TYPE_STRING), GAME_PARAMETER("spacing", TYPE_FLOAT),
    GAME_PARAMETER("line_spacing", TYPE_FLOAT), GAME_PARAMETER("space_width", TYPE_FLOAT),
};
static const ParameterInfo font_image_parameters[] = {
    GAME_PARAMETER("image", TYPE_IMAGE), GAME_PARAMETER("chars", TYPE_STRING), GAME_PARAMETER("spacing", TYPE_FLOAT),
    GAME_PARAMETER("line_spacing", TYPE_FLOAT), GAME_PARAMETER("space_width", TYPE_FLOAT),
};
static const ParameterInfo font_cells_parameters[] = {GAME_PARAMETER("image", TYPE_IMAGE)};
static const ParameterInfo font_object_parameters[] = {GAME_PARAMETER("font", TYPE_FONT)};
static const ParameterInfo font_glyph_parameters[] = {
    GAME_PARAMETER("font", TYPE_FONT), GAME_PARAMETER("character", TYPE_STRING),
};
static const ParameterInfo font_metrics_parameters[] = {
    GAME_PARAMETER("font", TYPE_FONT), GAME_PARAMETER("size", TYPE_FLOAT),
};
static const ParameterInfo font_fallback_parameters[] = {
    GAME_PARAMETER("font", TYPE_FONT), GAME_PARAMETER("fallback", TYPE_FONT),
};
static const ParameterInfo font_measure_parameters[] = {
    GAME_PARAMETER("text", TYPE_ANY), GAME_PARAMETER("font", TYPE_ANY), GAME_PARAMETER("size", TYPE_FLOAT),
    GAME_PARAMETER("wrap", TYPE_FLOAT), GAME_PARAMETER("align", TYPE_FONT_ALIGN), GAME_PARAMETER("spacing", TYPE_FLOAT),
    GAME_PARAMETER("line_spacing", TYPE_FLOAT), GAME_PARAMETER("direction", TYPE_FONT_DIRECTION),
};
static const ParameterInfo draw_text_parameters[] = {
    GAME_PARAMETER("text", TYPE_ANY), GAME_PARAMETER("position", TYPE_VEC2), GAME_PARAMETER("color", TYPE_COLOR),
    GAME_PARAMETER("font", TYPE_ANY), GAME_PARAMETER("size", TYPE_FLOAT), GAME_PARAMETER("wrap", TYPE_FLOAT),
    GAME_PARAMETER("align", TYPE_FONT_ALIGN), GAME_PARAMETER("spacing", TYPE_FLOAT),
    GAME_PARAMETER("line_spacing", TYPE_FLOAT), GAME_PARAMETER("direction", TYPE_FONT_DIRECTION),
    GAME_PARAMETER("outline", TYPE_FLOAT), GAME_PARAMETER("outline_color", TYPE_COLOR),
    GAME_PARAMETER("shadow", TYPE_VEC2), GAME_PARAMETER("shadow_color", TYPE_COLOR), GAME_PARAMETER("visible", TYPE_INT),
    GAME_PARAMETER("sdf", TYPE_BOOL),
};
static const ParameterInfo clip_rect_parameters[] = {
    GAME_PARAMETER("bounds", TYPE_RECT), GAME_PARAMETER("feather", TYPE_FLOAT), GAME_PARAMETER("subtract", TYPE_BOOL),
};
static const ParameterInfo clip_circle_parameters[] = {
    GAME_PARAMETER("center", TYPE_VEC2), GAME_PARAMETER("radius", TYPE_FLOAT),
    GAME_PARAMETER("feather", TYPE_FLOAT), GAME_PARAMETER("subtract", TYPE_BOOL),
};
static const ParameterInfo clip_polygon_parameters[] = {
    GAME_PARAMETER("points", TYPE_ARRAY), GAME_PARAMETER("feather", TYPE_FLOAT), GAME_PARAMETER("subtract", TYPE_BOOL),
};
static const ParameterInfo clip_mask_parameters[] = {
    GAME_PARAMETER("source", TYPE_ANY), GAME_PARAMETER("position", TYPE_VEC2), GAME_PARAMETER("scale", TYPE_VEC2),
    GAME_PARAMETER("rotation", TYPE_FLOAT), GAME_PARAMETER("mode", TYPE_MASK_MODE), GAME_PARAMETER("opacity", TYPE_FLOAT),
    GAME_PARAMETER("key", TYPE_COLOR), GAME_PARAMETER("subtract", TYPE_BOOL), GAME_PARAMETER("linear", TYPE_BOOL),
};
static const ParameterInfo palette_swap_parameters[] = {
    GAME_PARAMETER("image", TYPE_IMAGE), GAME_PARAMETER("from", TYPE_ARRAY), GAME_PARAMETER("to", TYPE_ARRAY),
};
static const ParameterInfo palette_cycle_parameters[] = {
    GAME_PARAMETER("image", TYPE_IMAGE), GAME_PARAMETER("colors", TYPE_ARRAY), GAME_PARAMETER("steps", TYPE_INT),
};
static const ParameterInfo palette_lerp_parameters[] = {
    GAME_PARAMETER("first", TYPE_ARRAY), GAME_PARAMETER("second", TYPE_ARRAY), GAME_PARAMETER("amount", TYPE_FLOAT),
};
static const ParameterInfo palette_quantize_parameters[] = {
    GAME_PARAMETER("image", TYPE_IMAGE), GAME_PARAMETER("palette", TYPE_ANY), GAME_PARAMETER("dither", TYPE_BOOL),
};
static const ParameterInfo blend_parameters[] = {GAME_PARAMETER("mode", TYPE_BLEND_MODE)};
static const ParameterInfo gradient_parameters[] = {
    GAME_PARAMETER("bounds", TYPE_RECT), GAME_PARAMETER("first", TYPE_COLOR), GAME_PARAMETER("second", TYPE_COLOR),
    GAME_PARAMETER("start", TYPE_VEC2), GAME_PARAMETER("finish", TYPE_VEC2),
};
static const ParameterInfo repeat_texture_parameters[] = {
    GAME_PARAMETER("source", TYPE_ANY), GAME_PARAMETER("bounds", TYPE_RECT), GAME_PARAMETER("scale", TYPE_VEC2),
    GAME_PARAMETER("offset", TYPE_VEC2), GAME_PARAMETER("linear", TYPE_BOOL),
};
static const ParameterInfo patch_value_parameters[] = {
    GAME_PARAMETER("source", TYPE_RECT), GAME_PARAMETER("borders", TYPE_RECT),
    GAME_PARAMETER("mode", TYPE_PATCH_MODE), GAME_PARAMETER("edges", TYPE_PATCH_FILL),
    GAME_PARAMETER("center", TYPE_PATCH_FILL),
};
static const ParameterInfo patch_draw_parameters[] = {
    GAME_PARAMETER("source", TYPE_ANY), GAME_PARAMETER("patch", TYPE_NINEPATCH),
    GAME_PARAMETER("bounds", TYPE_RECT), GAME_PARAMETER("tint", TYPE_COLOR),
    GAME_PARAMETER("origin", TYPE_VEC2), GAME_PARAMETER("rotation", TYPE_FLOAT),
    GAME_PARAMETER("linear", TYPE_BOOL),
};
static const ParameterInfo ninepatch_parameters[] = {
    GAME_PARAMETER("source", TYPE_ANY), GAME_PARAMETER("bounds", TYPE_RECT), GAME_PARAMETER("left", TYPE_INT),
    GAME_PARAMETER("top", TYPE_INT), GAME_PARAMETER("right", TYPE_INT), GAME_PARAMETER("bottom", TYPE_INT),
    GAME_PARAMETER("linear", TYPE_BOOL),
};
static const ParameterInfo wave_parameters[] = {
    GAME_PARAMETER("source", TYPE_ANY), GAME_PARAMETER("bounds", TYPE_RECT), GAME_PARAMETER("amplitude", TYPE_VEC2),
    GAME_PARAMETER("wavelength", TYPE_FLOAT), GAME_PARAMETER("phase", TYPE_FLOAT), GAME_PARAMETER("linear", TYPE_BOOL),
};
static const ParameterInfo distort_parameters[] = {
    GAME_PARAMETER("source", TYPE_ANY), GAME_PARAMETER("bounds", TYPE_RECT), GAME_PARAMETER("strength", TYPE_VEC2),
    GAME_PARAMETER("linear", TYPE_BOOL),
};
static const ParameterInfo displace_parameters[] = {
    GAME_PARAMETER("source", TYPE_ANY), GAME_PARAMETER("map", TYPE_ANY), GAME_PARAMETER("bounds", TYPE_RECT),
    GAME_PARAMETER("strength", TYPE_VEC2), GAME_PARAMETER("linear", TYPE_BOOL), GAME_PARAMETER("map_linear", TYPE_BOOL),
};
static const ParameterInfo mode7_parameters[] = {
    GAME_PARAMETER("source", TYPE_ANY), GAME_PARAMETER("bounds", TYPE_RECT), GAME_PARAMETER("origin", TYPE_VEC2),
    GAME_PARAMETER("height", TYPE_FLOAT), GAME_PARAMETER("angle", TYPE_FLOAT), GAME_PARAMETER("horizon", TYPE_FLOAT),
    GAME_PARAMETER("focal", TYPE_FLOAT), GAME_PARAMETER("linear", TYPE_BOOL),
};
static const ParameterInfo quad_texture_parameters[] = {
    GAME_PARAMETER("source", TYPE_ANY), GAME_PARAMETER("corners", TYPE_ARRAY), GAME_PARAMETER("linear", TYPE_BOOL),
    GAME_PARAMETER("tint", TYPE_COLOR),
};
static const ParameterInfo mesh_texture_parameters[] = {
    GAME_PARAMETER("source", TYPE_ANY), GAME_PARAMETER("positions", TYPE_ARRAY), GAME_PARAMETER("uv", TYPE_ARRAY),
    GAME_PARAMETER("linear", TYPE_BOOL), GAME_PARAMETER("tint", TYPE_COLOR),
};
static const ParameterInfo pixelate_parameters[] = {
    GAME_PARAMETER("source", TYPE_ANY), GAME_PARAMETER("bounds", TYPE_RECT), GAME_PARAMETER("block", TYPE_VEC2),
    GAME_PARAMETER("linear", TYPE_BOOL),
};
static const ParameterInfo dissolve_parameters[] = {
    GAME_PARAMETER("source", TYPE_ANY), GAME_PARAMETER("bounds", TYPE_RECT), GAME_PARAMETER("amount", TYPE_FLOAT),
    GAME_PARAMETER("seed", TYPE_INT), GAME_PARAMETER("edge", TYPE_FLOAT), GAME_PARAMETER("edge_color", TYPE_COLOR),
};
static const ParameterInfo dither_parameters[] = {
    GAME_PARAMETER("source", TYPE_ANY), GAME_PARAMETER("bounds", TYPE_RECT), GAME_PARAMETER("levels", TYPE_INT),
    GAME_PARAMETER("strength", TYPE_FLOAT),
};
static const ParameterInfo tone_parameters[] = {
    GAME_PARAMETER("source", TYPE_ANY), GAME_PARAMETER("bounds", TYPE_RECT), GAME_PARAMETER("amount", TYPE_FLOAT),
};
static const ParameterInfo hue_parameters[] = {
    GAME_PARAMETER("source", TYPE_ANY), GAME_PARAMETER("bounds", TYPE_RECT), GAME_PARAMETER("degrees", TYPE_FLOAT),
};
static const ParameterInfo channel_mask_parameters[] = {
    GAME_PARAMETER("source", TYPE_ANY), GAME_PARAMETER("bounds", TYPE_RECT), GAME_PARAMETER("mask", TYPE_COLOR),
};
static const ParameterInfo outline_texture_parameters[] = {
    GAME_PARAMETER("source", TYPE_ANY), GAME_PARAMETER("bounds", TYPE_RECT), GAME_PARAMETER("color", TYPE_COLOR),
    GAME_PARAMETER("radius", TYPE_INT), GAME_PARAMETER("inner", TYPE_BOOL),
};
static const ParameterInfo blur_texture_parameters[] = {
    GAME_PARAMETER("source", TYPE_ANY), GAME_PARAMETER("bounds", TYPE_RECT), GAME_PARAMETER("radius", TYPE_INT),
};
static const ParameterInfo shadow_texture_parameters[] = {
    GAME_PARAMETER("source", TYPE_ANY), GAME_PARAMETER("bounds", TYPE_RECT), GAME_PARAMETER("offset", TYPE_VEC2),
    GAME_PARAMETER("radius", TYPE_INT), GAME_PARAMETER("color", TYPE_COLOR),
};
static const ParameterInfo trail_parameters[] = {GAME_PARAMETER("retention", TYPE_FLOAT)};
static const ParameterInfo file_dialog_parameters[] = {
    GAME_PARAMETER("title", TYPE_STRING), GAME_PARAMETER("location", TYPE_STRING),
    GAME_PARAMETER("filter", TYPE_STRING), GAME_PARAMETER("pattern", TYPE_STRING),
};
static const ParameterInfo folder_dialog_parameters[] = {
    GAME_PARAMETER("title", TYPE_STRING), GAME_PARAMETER("location", TYPE_STRING),
};
static const ParameterInfo message_dialog_parameters[] = {
    GAME_PARAMETER("message", TYPE_STRING), GAME_PARAMETER("title", TYPE_STRING),
};
static const ParameterInfo physics_world_parameters[] = {
    GAME_PARAMETER("gravity", TYPE_VEC2), GAME_PARAMETER("pixels_per_meter", TYPE_FLOAT),
    GAME_PARAMETER("automatic", TYPE_BOOL),
};
static const ParameterInfo physics_step_parameters[] = {
    GAME_PARAMETER("seconds", TYPE_FLOAT), GAME_PARAMETER("world", TYPE_ANY),
};
static const ParameterInfo physics_gravity_parameters[] = {GAME_PARAMETER("world", TYPE_ANY)};
static const ParameterInfo physics_set_gravity_parameters[] = {
    GAME_PARAMETER("gravity", TYPE_VEC2), GAME_PARAMETER("world", TYPE_ANY),
};
static const ParameterInfo physics_create_parameters[] = {
    GAME_PARAMETER("kind", TYPE_PHYSICS_BODY_KIND), GAME_PARAMETER("position", TYPE_VEC2),
    GAME_PARAMETER("world", TYPE_ANY), GAME_PARAMETER("rotation", TYPE_FLOAT),
    GAME_PARAMETER("velocity", TYPE_VEC2), GAME_PARAMETER("fixed_rotation", TYPE_BOOL),
    GAME_PARAMETER("continuous", TYPE_BOOL),
};
static const ParameterInfo physics_body_parameters[] = {GAME_PARAMETER("body", TYPE_PHYSICS_BODY)};
static const ParameterInfo physics_position_parameters[] = {
    GAME_PARAMETER("body", TYPE_PHYSICS_BODY), GAME_PARAMETER("position", TYPE_VEC2),
};
static const ParameterInfo physics_velocity_parameters[] = {
    GAME_PARAMETER("body", TYPE_PHYSICS_BODY), GAME_PARAMETER("velocity", TYPE_VEC2),
};
static const ParameterInfo physics_rotation_parameters[] = {
    GAME_PARAMETER("body", TYPE_PHYSICS_BODY), GAME_PARAMETER("degrees", TYPE_FLOAT),
};
static const ParameterInfo physics_angular_velocity_parameters[] = {
    GAME_PARAMETER("body", TYPE_PHYSICS_BODY), GAME_PARAMETER("degrees_per_second", TYPE_FLOAT),
};
static const ParameterInfo physics_mass_parameters[] = {
    GAME_PARAMETER("body", TYPE_PHYSICS_BODY), GAME_PARAMETER("kilograms", TYPE_FLOAT),
};
static const ParameterInfo physics_scale_parameters[] = {
    GAME_PARAMETER("body", TYPE_PHYSICS_BODY), GAME_PARAMETER("scale", TYPE_FLOAT),
};
static const ParameterInfo physics_force_parameters[] = {
    GAME_PARAMETER("body", TYPE_PHYSICS_BODY), GAME_PARAMETER("amount", TYPE_VEC2), GAME_PARAMETER("point", TYPE_VEC2),
};

#define PHYSICS_MATERIAL_PARAMETERS \
    GAME_PARAMETER("density", TYPE_FLOAT), GAME_PARAMETER("friction", TYPE_FLOAT), GAME_PARAMETER("bounce", TYPE_FLOAT), \
    GAME_PARAMETER("layer", TYPE_INT), GAME_PARAMETER("mask", TYPE_INT), GAME_PARAMETER("sensor", TYPE_BOOL)
static const ParameterInfo physics_rect_parameters[] = {
    GAME_PARAMETER("body", TYPE_PHYSICS_BODY), GAME_PARAMETER("size", TYPE_VEC2),
    GAME_PARAMETER("offset", TYPE_VEC2), GAME_PARAMETER("rotation", TYPE_FLOAT), PHYSICS_MATERIAL_PARAMETERS,
};
static const ParameterInfo physics_circle_parameters[] = {
    GAME_PARAMETER("body", TYPE_PHYSICS_BODY), GAME_PARAMETER("radius", TYPE_FLOAT),
    GAME_PARAMETER("offset", TYPE_VEC2), PHYSICS_MATERIAL_PARAMETERS,
};
static const ParameterInfo physics_capsule_parameters[] = {
    GAME_PARAMETER("body", TYPE_PHYSICS_BODY), GAME_PARAMETER("first", TYPE_VEC2), GAME_PARAMETER("second", TYPE_VEC2),
    GAME_PARAMETER("radius", TYPE_FLOAT), PHYSICS_MATERIAL_PARAMETERS,
};
static const ParameterInfo physics_polygon_parameters[] = {
    GAME_PARAMETER("body", TYPE_PHYSICS_BODY), GAME_PARAMETER("vertices", TYPE_ARRAY), PHYSICS_MATERIAL_PARAMETERS,
};
static const ParameterInfo physics_line_parameters[] = {
    GAME_PARAMETER("body", TYPE_PHYSICS_BODY), GAME_PARAMETER("first", TYPE_VEC2), GAME_PARAMETER("second", TYPE_VEC2),
    PHYSICS_MATERIAL_PARAMETERS,
};
static const ParameterInfo physics_chain_parameters[] = {
    GAME_PARAMETER("body", TYPE_PHYSICS_BODY), GAME_PARAMETER("vertices", TYPE_ARRAY), GAME_PARAMETER("loop", TYPE_BOOL),
    GAME_PARAMETER("friction", TYPE_FLOAT), GAME_PARAMETER("bounce", TYPE_FLOAT),
    GAME_PARAMETER("layer", TYPE_INT), GAME_PARAMETER("mask", TYPE_INT),
};
#undef PHYSICS_MATERIAL_PARAMETERS
#define PHYSICS_QUERY_PARAMETERS \
    GAME_PARAMETER("world", TYPE_ANY), GAME_PARAMETER("mask", TYPE_INT), GAME_PARAMETER("sensors", TYPE_BOOL), \
    GAME_PARAMETER("ignore", TYPE_ANY)
static const ParameterInfo physics_raycast_parameters[] = {
    GAME_PARAMETER("start", TYPE_VEC2), GAME_PARAMETER("finish", TYPE_VEC2), PHYSICS_QUERY_PARAMETERS,
};
static const ParameterInfo physics_cast_rect_parameters[] = {
    GAME_PARAMETER("bounds", TYPE_RECT), GAME_PARAMETER("motion", TYPE_VEC2), PHYSICS_QUERY_PARAMETERS,
};
static const ParameterInfo physics_cast_circle_parameters[] = {
    GAME_PARAMETER("center", TYPE_VEC2), GAME_PARAMETER("radius", TYPE_FLOAT),
    GAME_PARAMETER("motion", TYPE_VEC2), PHYSICS_QUERY_PARAMETERS,
};
static const ParameterInfo physics_cast_capsule_parameters[] = {
    GAME_PARAMETER("first", TYPE_VEC2), GAME_PARAMETER("second", TYPE_VEC2), GAME_PARAMETER("radius", TYPE_FLOAT),
    GAME_PARAMETER("motion", TYPE_VEC2), PHYSICS_QUERY_PARAMETERS,
};
static const ParameterInfo physics_overlap_rect_parameters[] = {
    GAME_PARAMETER("bounds", TYPE_RECT), PHYSICS_QUERY_PARAMETERS,
};
static const ParameterInfo physics_overlap_circle_parameters[] = {
    GAME_PARAMETER("center", TYPE_VEC2), GAME_PARAMETER("radius", TYPE_FLOAT), PHYSICS_QUERY_PARAMETERS,
};
static const ParameterInfo physics_overlap_capsule_parameters[] = {
    GAME_PARAMETER("first", TYPE_VEC2), GAME_PARAMETER("second", TYPE_VEC2), GAME_PARAMETER("radius", TYPE_FLOAT),
    PHYSICS_QUERY_PARAMETERS,
};
#undef PHYSICS_QUERY_PARAMETERS
static const ParameterInfo physics_debug_parameters[] = {
    GAME_PARAMETER("world", TYPE_ANY), GAME_PARAMETER("color", TYPE_ANY),
    GAME_PARAMETER("contacts", TYPE_BOOL), GAME_PARAMETER("bounds", TYPE_BOOL),
};
static const ParameterInfo physics_joint_parameters[] = {
    GAME_PARAMETER("kind", TYPE_PHYSICS_JOINT_KIND), GAME_PARAMETER("first", TYPE_PHYSICS_BODY),
    GAME_PARAMETER("second", TYPE_PHYSICS_BODY), GAME_PARAMETER("anchor", TYPE_VEC2),
    GAME_PARAMETER("second_anchor", TYPE_VEC2), GAME_PARAMETER("axis", TYPE_VEC2),
    GAME_PARAMETER("limits", TYPE_VEC2), GAME_PARAMETER("length", TYPE_FLOAT),
    GAME_PARAMETER("frequency", TYPE_FLOAT), GAME_PARAMETER("damping", TYPE_FLOAT),
    GAME_PARAMETER("motor_speed", TYPE_FLOAT), GAME_PARAMETER("motor_effort", TYPE_FLOAT),
    GAME_PARAMETER("collide", TYPE_BOOL),
};
static const ParameterInfo physics_joint_object_parameters[] = {GAME_PARAMETER("joint", TYPE_PHYSICS_JOINT)};
static const ParameterInfo physics_set_joint_length_parameters[] = {
    GAME_PARAMETER("joint", TYPE_PHYSICS_JOINT), GAME_PARAMETER("length", TYPE_FLOAT),
};
static const ParameterInfo physics_one_way_parameters[] = {
    GAME_PARAMETER("body", TYPE_PHYSICS_BODY), GAME_PARAMETER("normal", TYPE_VEC2), GAME_PARAMETER("enabled", TYPE_BOOL),
};
static const ParameterInfo physics_move_parameters[] = {
    GAME_PARAMETER("body", TYPE_PHYSICS_BODY), GAME_PARAMETER("motion", TYPE_VEC2), GAME_PARAMETER("up", TYPE_VEC2),
    GAME_PARAMETER("floor_angle", TYPE_FLOAT), GAME_PARAMETER("snap", TYPE_FLOAT), GAME_PARAMETER("slides", TYPE_INT),
};
static const ParameterInfo audio_start_parameters[] = {GAME_PARAMETER("offline", TYPE_BOOL)};
static const ParameterInfo audio_sound_parameters[] = {GAME_PARAMETER("sound", TYPE_SOUND)};
static const ParameterInfo audio_play_parameters[] = {
    GAME_PARAMETER("sound", TYPE_SOUND), GAME_PARAMETER("volume", TYPE_FLOAT), GAME_PARAMETER("pitch", TYPE_FLOAT),
    GAME_PARAMETER("pan", TYPE_FLOAT), GAME_PARAMETER("loop", TYPE_BOOL), GAME_PARAMETER("loop_start", TYPE_FLOAT),
    GAME_PARAMETER("loop_end", TYPE_FLOAT), GAME_PARAMETER("bus", TYPE_STRING),
};
static const ParameterInfo audio_voice_parameters[] = {GAME_PARAMETER("voice", TYPE_VOICE)};
static const ParameterInfo audio_volume_parameters[] = {
    GAME_PARAMETER("voice", TYPE_VOICE), GAME_PARAMETER("volume", TYPE_FLOAT),
};
static const ParameterInfo audio_pitch_parameters[] = {
    GAME_PARAMETER("voice", TYPE_VOICE), GAME_PARAMETER("pitch", TYPE_FLOAT),
};
static const ParameterInfo audio_pan_parameters[] = {
    GAME_PARAMETER("voice", TYPE_VOICE), GAME_PARAMETER("pan", TYPE_FLOAT),
};
static const ParameterInfo audio_seek_parameters[] = {
    GAME_PARAMETER("voice", TYPE_VOICE), GAME_PARAMETER("seconds", TYPE_FLOAT),
};
static const ParameterInfo audio_loop_parameters[] = {
    GAME_PARAMETER("voice", TYPE_VOICE), GAME_PARAMETER("loop", TYPE_BOOL),
};
static const ParameterInfo audio_fade_parameters[] = {
    GAME_PARAMETER("voice", TYPE_VOICE), GAME_PARAMETER("volume", TYPE_FLOAT), GAME_PARAMETER("seconds", TYPE_FLOAT),
};
static const ParameterInfo audio_spatial_parameters[] = {
    GAME_PARAMETER("voice", TYPE_VOICE), GAME_PARAMETER("position", TYPE_VEC2), GAME_PARAMETER("near", TYPE_FLOAT),
    GAME_PARAMETER("far", TYPE_FLOAT),
};
static const ParameterInfo audio_listener_parameters[] = {GAME_PARAMETER("position", TYPE_VEC2)};
static const ParameterInfo audio_crossfade_parameters[] = {
    GAME_PARAMETER("from", TYPE_VOICE), GAME_PARAMETER("to", TYPE_VOICE), GAME_PARAMETER("seconds", TYPE_FLOAT),
};
static const ParameterInfo audio_bus_name_parameters[] = {GAME_PARAMETER("bus", TYPE_STRING)};
static const ParameterInfo audio_bus_parent_parameters[] = {
    GAME_PARAMETER("bus", TYPE_STRING), GAME_PARAMETER("parent", TYPE_STRING),
};
static const ParameterInfo audio_bus_rename_parameters[] = {
    GAME_PARAMETER("bus", TYPE_STRING), GAME_PARAMETER("name", TYPE_STRING),
};
static const ParameterInfo audio_bus_volume_parameters[] = {
    GAME_PARAMETER("bus", TYPE_STRING), GAME_PARAMETER("volume", TYPE_FLOAT),
};
static const ParameterInfo audio_bus_enabled_parameters[] = {
    GAME_PARAMETER("bus", TYPE_STRING), GAME_PARAMETER("enabled", TYPE_BOOL),
};
static const ParameterInfo audio_route_parameters[] = {
    GAME_PARAMETER("voice", TYPE_VOICE), GAME_PARAMETER("bus", TYPE_STRING),
};
static const ParameterInfo audio_bus_delay_parameters[] = {
    GAME_PARAMETER("bus", TYPE_STRING), GAME_PARAMETER("seconds", TYPE_FLOAT),
    GAME_PARAMETER("wet", TYPE_FLOAT), GAME_PARAMETER("dry", TYPE_FLOAT),
};
static const ParameterInfo audio_bus_echo_parameters[] = {
    GAME_PARAMETER("bus", TYPE_STRING), GAME_PARAMETER("seconds", TYPE_FLOAT), GAME_PARAMETER("feedback", TYPE_FLOAT),
    GAME_PARAMETER("wet", TYPE_FLOAT), GAME_PARAMETER("dry", TYPE_FLOAT),
};
static const ParameterInfo audio_bus_reverb_parameters[] = {
    GAME_PARAMETER("bus", TYPE_STRING), GAME_PARAMETER("room", TYPE_FLOAT), GAME_PARAMETER("damping", TYPE_FLOAT),
    GAME_PARAMETER("width", TYPE_FLOAT), GAME_PARAMETER("wet", TYPE_FLOAT), GAME_PARAMETER("dry", TYPE_FLOAT),
};
static const ParameterInfo audio_bus_filter_parameters[] = {
    GAME_PARAMETER("bus", TYPE_STRING), GAME_PARAMETER("kind", TYPE_AUDIO_FILTER), GAME_PARAMETER("hertz", TYPE_FLOAT),
    GAME_PARAMETER("order", TYPE_INT),
};
static const ParameterInfo audio_bus_eq_parameters[] = {
    GAME_PARAMETER("bus", TYPE_STRING), GAME_PARAMETER("hertz", TYPE_FLOAT), GAME_PARAMETER("gain_db", TYPE_FLOAT),
    GAME_PARAMETER("q", TYPE_FLOAT),
};
static const ParameterInfo audio_bus_compressor_parameters[] = {
    GAME_PARAMETER("bus", TYPE_STRING), GAME_PARAMETER("threshold_db", TYPE_FLOAT), GAME_PARAMETER("ratio", TYPE_FLOAT),
    GAME_PARAMETER("attack", TYPE_FLOAT), GAME_PARAMETER("release", TYPE_FLOAT), GAME_PARAMETER("makeup_db", TYPE_FLOAT),
};
static const ParameterInfo audio_bus_limiter_parameters[] = {
    GAME_PARAMETER("bus", TYPE_STRING), GAME_PARAMETER("ceiling_db", TYPE_FLOAT), GAME_PARAMETER("release", TYPE_FLOAT),
};
static const ParameterInfo audio_bus_effect_parameters[] = {
    GAME_PARAMETER("bus", TYPE_STRING), GAME_PARAMETER("effect", TYPE_INT), GAME_PARAMETER("position", TYPE_INT),
};
static const ParameterInfo audio_render_parameters[] = {GAME_PARAMETER("frames", TYPE_INT)};
static const ParameterInfo input_key_parameters[] = {GAME_PARAMETER("key", TYPE_STRING)};
static const ParameterInfo input_key_pressed_parameters[] = {
    GAME_PARAMETER("key", TYPE_STRING), GAME_PARAMETER("shortcut", TYPE_BOOL),
};
static const ParameterInfo input_button_parameters[] = {GAME_PARAMETER("button", TYPE_STRING)};
static const ParameterInfo input_gamepad_parameters[] = {GAME_PARAMETER("gamepad", TYPE_INT)};
static const ParameterInfo input_gamepad_button_parameters[] = {
    GAME_PARAMETER("gamepad", TYPE_INT), GAME_PARAMETER("button", TYPE_STRING),
};
static const ParameterInfo input_gamepad_axis_parameters[] = {
    GAME_PARAMETER("gamepad", TYPE_INT), GAME_PARAMETER("axis", TYPE_STRING), GAME_PARAMETER("deadzone", TYPE_FLOAT),
};
static const ParameterInfo input_gamepad_stick_parameters[] = {
    GAME_PARAMETER("gamepad", TYPE_INT), GAME_PARAMETER("stick", TYPE_STRING), GAME_PARAMETER("deadzone", TYPE_FLOAT),
};
static const ParameterInfo input_gamepad_assign_parameters[] = {
    GAME_PARAMETER("gamepad", TYPE_INT), GAME_PARAMETER("player", TYPE_INT),
};
static const ParameterInfo input_gamepad_rumble_parameters[] = {
    GAME_PARAMETER("gamepad", TYPE_INT), GAME_PARAMETER("low", TYPE_FLOAT), GAME_PARAMETER("high", TYPE_FLOAT),
    GAME_PARAMETER("seconds", TYPE_FLOAT),
};
static const ParameterInfo input_bind_parameters[] = {
    GAME_PARAMETER("action", TYPE_STRING), GAME_PARAMETER("bindings", TYPE_ARRAY), GAME_PARAMETER("context", TYPE_STRING),
    GAME_PARAMETER("player", TYPE_INT), GAME_PARAMETER("threshold", TYPE_FLOAT), GAME_PARAMETER("deadzone", TYPE_FLOAT),
};
static const ParameterInfo input_action_parameters[] = {
    GAME_PARAMETER("action", TYPE_STRING), GAME_PARAMETER("context", TYPE_STRING), GAME_PARAMETER("player", TYPE_INT),
};
static const ParameterInfo input_vector_parameters[] = {
    GAME_PARAMETER("left", TYPE_STRING), GAME_PARAMETER("right", TYPE_STRING), GAME_PARAMETER("up", TYPE_STRING),
    GAME_PARAMETER("down", TYPE_STRING), GAME_PARAMETER("context", TYPE_STRING), GAME_PARAMETER("player", TYPE_INT),
};
static const ParameterInfo input_context_parameters[] = {
    GAME_PARAMETER("context", TYPE_STRING), GAME_PARAMETER("enabled", TYPE_BOOL),
};
static const ParameterInfo input_binding_path_parameters[] = {GAME_PARAMETER("path", TYPE_STRING)};
static const ParameterInfo input_rebind_parameters[] = {
    GAME_PARAMETER("action", TYPE_STRING), GAME_PARAMETER("slot", TYPE_INT), GAME_PARAMETER("binding", TYPE_STRING),
    GAME_PARAMETER("context", TYPE_STRING), GAME_PARAMETER("player", TYPE_INT),
};
static const ParameterInfo input_capture_parameters[] = {
    GAME_PARAMETER("player", TYPE_INT), GAME_PARAMETER("axis_threshold", TYPE_FLOAT),
};
static const ParameterInfo input_toggle_parameters[] = {GAME_PARAMETER("enabled", TYPE_BOOL)};
static const ParameterInfo input_confine_parameters[] = {
    GAME_PARAMETER("enabled", TYPE_BOOL), GAME_PARAMETER("area", TYPE_ANY),
};
static const ParameterInfo input_warp_parameters[] = {GAME_PARAMETER("position", TYPE_VEC2)};
static const ParameterInfo input_cursor_parameters[] = {GAME_PARAMETER("shape", TYPE_CURSOR_SHAPE)};
static const ParameterInfo input_cursor_image_parameters[] = {
    GAME_PARAMETER("image", TYPE_IMAGE), GAME_PARAMETER("hotspot", TYPE_VEC2),
};
static const ParameterInfo input_cursor_visible_parameters[] = {GAME_PARAMETER("visible", TYPE_BOOL)};
static const ParameterInfo input_text_start_parameters[] = {
    GAME_PARAMETER("area", TYPE_ANY), GAME_PARAMETER("caret", TYPE_FLOAT),
};
static const ParameterInfo animation_create_parameters[] = {
    GAME_PARAMETER("sheet", TYPE_IMAGE), GAME_PARAMETER("width", TYPE_INT), GAME_PARAMETER("height", TYPE_INT),
};
static const ParameterInfo animation_add_parameters[] = {
    GAME_PARAMETER("definition", TYPE_ANIMATION), GAME_PARAMETER("clip", TYPE_STRING), GAME_PARAMETER("frames", TYPE_ARRAY),
    GAME_PARAMETER("fps", TYPE_FLOAT), GAME_PARAMETER("durations", TYPE_ARRAY), GAME_PARAMETER("loop", TYPE_BOOL),
    GAME_PARAMETER("events", TYPE_ARRAY),
};
static const ParameterInfo animation_instance_parameters[] = {
    GAME_PARAMETER("definition", TYPE_ANIMATION), GAME_PARAMETER("automatic", TYPE_BOOL), GAME_PARAMETER("unscaled", TYPE_BOOL),
};
static const ParameterInfo animator_parameters[] = {GAME_PARAMETER("instance", TYPE_ANIMATOR)};
static const ParameterInfo animation_play_parameters[] = {
    GAME_PARAMETER("instance", TYPE_ANIMATOR), GAME_PARAMETER("clip", TYPE_STRING),
    GAME_PARAMETER("direction", TYPE_ANIMATION_DIRECTION),
    GAME_PARAMETER("loop", TYPE_BOOL), GAME_PARAMETER("restart", TYPE_BOOL),
};
static const ParameterInfo animation_speed_parameters[] = {
    GAME_PARAMETER("instance", TYPE_ANIMATOR), GAME_PARAMETER("speed", TYPE_FLOAT),
};
static const ParameterInfo animation_frame_parameters[] = {
    GAME_PARAMETER("instance", TYPE_ANIMATOR), GAME_PARAMETER("frame", TYPE_INT),
};
static const ParameterInfo animation_update_parameters[] = {
    GAME_PARAMETER("instance", TYPE_ANIMATOR), GAME_PARAMETER("seconds", TYPE_FLOAT),
};
static const ParameterInfo animation_clip_parameters[] = {
    GAME_PARAMETER("source", TYPE_ANY), GAME_PARAMETER("clip", TYPE_STRING),
};
static const ParameterInfo animation_progress_parameters[] = {
    GAME_PARAMETER("instance", TYPE_ANIMATOR), GAME_PARAMETER("progress", TYPE_FLOAT),
};
static const ParameterInfo animation_set_clip_parameters[] = {
    GAME_PARAMETER("definition", TYPE_ANIMATION), GAME_PARAMETER("clip", TYPE_STRING), GAME_PARAMETER("frames", TYPE_ARRAY),
    GAME_PARAMETER("fps", TYPE_FLOAT), GAME_PARAMETER("loop", TYPE_BOOL), GAME_PARAMETER("source", TYPE_IMAGE),
};
static const ParameterInfo animation_rename_clip_parameters[] = {
    GAME_PARAMETER("definition", TYPE_ANIMATION), GAME_PARAMETER("clip", TYPE_STRING), GAME_PARAMETER("name", TYPE_STRING),
};
static const ParameterInfo animation_delete_clip_parameters[] = {
    GAME_PARAMETER("definition", TYPE_ANIMATION), GAME_PARAMETER("clip", TYPE_STRING),
};
static const ParameterInfo animation_grid_parameters[] = {
    GAME_PARAMETER("image_size", TYPE_VEC2), GAME_PARAMETER("cell_size", TYPE_VEC2),
    GAME_PARAMETER("offset", TYPE_VEC2), GAME_PARAMETER("spacing", TYPE_VEC2),
};
static const ParameterInfo animation_select_parameters[] = {
    GAME_PARAMETER("instance", TYPE_ANIMATOR), GAME_PARAMETER("clip", TYPE_STRING),
};
static const ParameterInfo animation_set_definition_parameters[] = {
    GAME_PARAMETER("instance", TYPE_ANIMATOR), GAME_PARAMETER("definition", TYPE_ANIMATION),
};
static const ParameterInfo tween_property_parameters[] = {
    GAME_PARAMETER("target", TYPE_ANY), GAME_PARAMETER("key", TYPE_ANY), GAME_PARAMETER("to", TYPE_ANY),
    GAME_PARAMETER("seconds", TYPE_FLOAT), GAME_PARAMETER("ease", TYPE_EASING_CURVE), GAME_PARAMETER("automatic", TYPE_BOOL),
    GAME_PARAMETER("unscaled", TYPE_BOOL),
};
static const ParameterInfo tween_callback_parameters[] = {
    GAME_PARAMETER("from", TYPE_ANY), GAME_PARAMETER("to", TYPE_ANY), GAME_PARAMETER("seconds", TYPE_FLOAT),
    GAME_PARAMETER("callback", TYPE_FN), GAME_PARAMETER("ease", TYPE_EASING_CURVE), GAME_PARAMETER("automatic", TYPE_BOOL),
    GAME_PARAMETER("unscaled", TYPE_BOOL),
};
static const ParameterInfo tween_wait_parameters[] = {
    GAME_PARAMETER("seconds", TYPE_FLOAT), GAME_PARAMETER("automatic", TYPE_BOOL), GAME_PARAMETER("unscaled", TYPE_BOOL),
};
static const ParameterInfo tween_group_parameters[] = {
    GAME_PARAMETER("children", TYPE_ARRAY), GAME_PARAMETER("automatic", TYPE_BOOL), GAME_PARAMETER("unscaled", TYPE_BOOL),
};
static const ParameterInfo tween_parameters[] = {GAME_PARAMETER("tween", TYPE_TWEEN)};
static const ParameterInfo tween_update_parameters[] = {
    GAME_PARAMETER("tween", TYPE_TWEEN), GAME_PARAMETER("seconds", TYPE_FLOAT),
};
static const ParameterInfo tilemap_create_parameters[] = {
    GAME_PARAMETER("width", TYPE_INT), GAME_PARAMETER("height", TYPE_INT),
    GAME_PARAMETER("tile_width", TYPE_INT), GAME_PARAMETER("tile_height", TYPE_INT),
    GAME_PARAMETER("projection", TYPE_TILEMAP_PROJECTION), GAME_PARAMETER("automatic", TYPE_BOOL),
    GAME_PARAMETER("unscaled", TYPE_BOOL),
};
static const ParameterInfo tilemap_parameters[] = {GAME_PARAMETER("map", TYPE_TILEMAP)};
static const ParameterInfo tilemap_add_layer_parameters[] = {
    GAME_PARAMETER("map", TYPE_TILEMAP), GAME_PARAMETER("name", TYPE_STRING), GAME_PARAMETER("opacity", TYPE_FLOAT),
    GAME_PARAMETER("offset", TYPE_VEC2), GAME_PARAMETER("visible", TYPE_BOOL),
};
static const ParameterInfo tilemap_layer_parameters[] = {
    GAME_PARAMETER("map", TYPE_TILEMAP), GAME_PARAMETER("layer", TYPE_ANY),
    GAME_PARAMETER("visible", TYPE_BOOL), GAME_PARAMETER("opacity", TYPE_FLOAT), GAME_PARAMETER("offset", TYPE_VEC2),
};
static const ParameterInfo tilemap_layer_index_parameters[] = {
    GAME_PARAMETER("map", TYPE_TILEMAP), GAME_PARAMETER("name", TYPE_STRING),
};
static const ParameterInfo tilemap_entities_parameters[] = {
    GAME_PARAMETER("map", TYPE_TILEMAP), GAME_PARAMETER("layer", TYPE_ANY), GAME_PARAMETER("include_raw", TYPE_BOOL),
};
static const ParameterInfo tilemap_register_entity_parameters[] = {
    GAME_PARAMETER("registry", TYPE_DICT), GAME_PARAMETER("identifier", TYPE_STRING), GAME_PARAMETER("factory", TYPE_FN),
    GAME_PARAMETER("arguments", TYPE_ARRAY),
};
static const ParameterInfo tilemap_instantiate_parameters[] = {
    GAME_PARAMETER("registry", TYPE_DICT), GAME_PARAMETER("entity", TYPE_DICT),
};
static const ParameterInfo tilemap_build_collision_parameters[] = {
    GAME_PARAMETER("map", TYPE_TILEMAP), GAME_PARAMETER("layer", TYPE_ANY), GAME_PARAMETER("world", TYPE_PHYSICS_WORLD),
    GAME_PARAMETER("position", TYPE_VEC2), GAME_PARAMETER("material", TYPE_ANY), GAME_PARAMETER("values", TYPE_ANY),
};
static const ParameterInfo tilemap_update_collision_parameters[] = {
    GAME_PARAMETER("collision", TYPE_TILE_COLLISION), GAME_PARAMETER("cell", TYPE_ANY),
};
static const ParameterInfo tilemap_build_navigation_parameters[] = {
    GAME_PARAMETER("map", TYPE_TILEMAP), GAME_PARAMETER("rules", TYPE_ANY), GAME_PARAMETER("area", TYPE_ANY),
    GAME_PARAMETER("diagonals", TYPE_BOOL), GAME_PARAMETER("corners", TYPE_PATH_CORNERS),
};
static const ParameterInfo tilemap_update_navigation_parameters[] = {
    GAME_PARAMETER("grid", TYPE_PATH_GRID), GAME_PARAMETER("map", TYPE_TILEMAP),
    GAME_PARAMETER("rules", TYPE_ANY), GAME_PARAMETER("region", TYPE_ANY),
};
static const ParameterInfo tilemap_tileset_parameters[] = {
    GAME_PARAMETER("map", TYPE_TILEMAP), GAME_PARAMETER("sheet", TYPE_IMAGE),
    GAME_PARAMETER("tile_width", TYPE_INT), GAME_PARAMETER("tile_height", TYPE_INT),
    GAME_PARAMETER("margin", TYPE_INT), GAME_PARAMETER("spacing", TYPE_INT), GAME_PARAMETER("offset", TYPE_VEC2),
};
static const ParameterInfo tilemap_set_parameters[] = {
    GAME_PARAMETER("map", TYPE_TILEMAP), GAME_PARAMETER("x", TYPE_INT), GAME_PARAMETER("y", TYPE_INT),
    GAME_PARAMETER("tile", TYPE_INT), GAME_PARAMETER("layer", TYPE_ANY), GAME_PARAMETER("flip_x", TYPE_BOOL),
    GAME_PARAMETER("flip_y", TYPE_BOOL), GAME_PARAMETER("rotation", TYPE_INT),
};
static const ParameterInfo tilemap_get_parameters[] = {
    GAME_PARAMETER("map", TYPE_TILEMAP), GAME_PARAMETER("x", TYPE_INT), GAME_PARAMETER("y", TYPE_INT),
    GAME_PARAMETER("layer", TYPE_ANY),
};
static const ParameterInfo tilemap_fill_parameters[] = {
    GAME_PARAMETER("map", TYPE_TILEMAP), GAME_PARAMETER("region", TYPE_RECT), GAME_PARAMETER("tile", TYPE_INT),
    GAME_PARAMETER("layer", TYPE_ANY), GAME_PARAMETER("flip_x", TYPE_BOOL), GAME_PARAMETER("flip_y", TYPE_BOOL),
    GAME_PARAMETER("rotation", TYPE_INT),
};
static const ParameterInfo tilemap_clear_parameters[] = {
    GAME_PARAMETER("map", TYPE_TILEMAP), GAME_PARAMETER("layer", TYPE_ANY), GAME_PARAMETER("region", TYPE_ANY),
};
static const ParameterInfo tilemap_resize_parameters[] = {
    GAME_PARAMETER("map", TYPE_TILEMAP), GAME_PARAMETER("width", TYPE_INT), GAME_PARAMETER("height", TYPE_INT),
};
static const ParameterInfo tilemap_move_layer_parameters[] = {
    GAME_PARAMETER("map", TYPE_TILEMAP), GAME_PARAMETER("layer", TYPE_ANY), GAME_PARAMETER("position", TYPE_INT),
};
static const ParameterInfo tilemap_dirty_region_parameters[] = {
    GAME_PARAMETER("map", TYPE_TILEMAP), GAME_PARAMETER("layer", TYPE_ANY), GAME_PARAMETER("reset", TYPE_BOOL),
};
static const ParameterInfo tilemap_to_world_parameters[] = {
    GAME_PARAMETER("map", TYPE_TILEMAP), GAME_PARAMETER("tile", TYPE_VEC2), GAME_PARAMETER("center", TYPE_BOOL),
};
static const ParameterInfo tilemap_hit_parameters[] = {
    GAME_PARAMETER("map", TYPE_TILEMAP), GAME_PARAMETER("world", TYPE_VEC2), GAME_PARAMETER("layer", TYPE_ANY),
};
static const ParameterInfo tilemap_pick_parameters[] = {
    GAME_PARAMETER("map", TYPE_TILEMAP), GAME_PARAMETER("screen", TYPE_VEC2), GAME_PARAMETER("position", TYPE_VEC2),
    GAME_PARAMETER("camera", TYPE_ANY), GAME_PARAMETER("layer", TYPE_ANY),
};
static const ParameterInfo tilemap_raycast_parameters[] = {
    GAME_PARAMETER("map", TYPE_TILEMAP), GAME_PARAMETER("start", TYPE_VEC2), GAME_PARAMETER("finish", TYPE_VEC2),
    GAME_PARAMETER("layer", TYPE_ANY),
};
static const ParameterInfo grid_line_parameters[] = {
    GAME_PARAMETER("start", TYPE_VEC2), GAME_PARAMETER("finish", TYPE_VEC2), GAME_PARAMETER("output", TYPE_ARRAY),
};
static const ParameterInfo grid_world_parameters[] = {
    GAME_PARAMETER("position", TYPE_VEC2), GAME_PARAMETER("cell_size", TYPE_VEC2),
};
static const ParameterInfo grid_cell_world_parameters[] = {
    GAME_PARAMETER("cell", TYPE_VEC2), GAME_PARAMETER("cell_size", TYPE_VEC2),
};
static const ParameterInfo grid_to_1d_parameters[] = {GAME_PARAMETER("cell", TYPE_VEC2), GAME_PARAMETER("width", TYPE_INT)};
static const ParameterInfo grid_to_2d_parameters[] = {GAME_PARAMETER("index", TYPE_INT), GAME_PARAMETER("width", TYPE_INT)};
static const ParameterInfo grid_size_parameters[] = {GAME_PARAMETER("cell", TYPE_VEC2), GAME_PARAMETER("size", TYPE_VEC2)};
static const ParameterInfo grid_region_parameters[] = {
    GAME_PARAMETER("cell", TYPE_VEC2), GAME_PARAMETER("origin", TYPE_VEC2), GAME_PARAMETER("size", TYPE_VEC2),
};
static const ParameterInfo grid_in_circle_parameters[] = {
    GAME_PARAMETER("cell", TYPE_VEC2), GAME_PARAMETER("center", TYPE_VEC2), GAME_PARAMETER("radius", TYPE_FLOAT),
};
static const ParameterInfo grid_in_ring_parameters[] = {
    GAME_PARAMETER("cell", TYPE_VEC2), GAME_PARAMETER("center", TYPE_VEC2),
    GAME_PARAMETER("inner_radius", TYPE_FLOAT), GAME_PARAMETER("outer_radius", TYPE_FLOAT),
};
static const ParameterInfo grid_in_ellipse_parameters[] = {
    GAME_PARAMETER("cell", TYPE_VEC2), GAME_PARAMETER("center", TYPE_VEC2), GAME_PARAMETER("radius", TYPE_VEC2),
};
static const ParameterInfo grid_distance_parameters[] = {GAME_PARAMETER("a", TYPE_VEC2), GAME_PARAMETER("b", TYPE_VEC2)};
static const ParameterInfo grid_neighbors_parameters[] = {
    GAME_PARAMETER("cell", TYPE_VEC2), GAME_PARAMETER("connectivity", TYPE_GRID_CONNECTIVITY), GAME_PARAMETER("output", TYPE_ARRAY),
};
static const ParameterInfo grid_rectangle_parameters[] = {
    GAME_PARAMETER("cell", TYPE_VEC2), GAME_PARAMETER("size", TYPE_VEC2), GAME_PARAMETER("centered", TYPE_BOOL),
    GAME_PARAMETER("output", TYPE_ARRAY),
};
static const ParameterInfo grid_circle_parameters[] = {
    GAME_PARAMETER("cell", TYPE_VEC2), GAME_PARAMETER("radius", TYPE_FLOAT), GAME_PARAMETER("output", TYPE_ARRAY),
};
static const ParameterInfo grid_ring_parameters[] = {
    GAME_PARAMETER("cell", TYPE_VEC2), GAME_PARAMETER("inner_radius", TYPE_FLOAT),
    GAME_PARAMETER("outer_radius", TYPE_FLOAT), GAME_PARAMETER("output", TYPE_ARRAY),
};
static const ParameterInfo grid_ellipse_parameters[] = {
    GAME_PARAMETER("cell", TYPE_VEC2), GAME_PARAMETER("radius", TYPE_VEC2), GAME_PARAMETER("output", TYPE_ARRAY),
};
static const ParameterInfo grid_occupied_parameters[] = {
    GAME_PARAMETER("bounds", TYPE_RECT), GAME_PARAMETER("cell_size", TYPE_VEC2), GAME_PARAMETER("output", TYPE_ARRAY),
};
static const ParameterInfo tilemap_draw_parameters[] = {
    GAME_PARAMETER("map", TYPE_TILEMAP), GAME_PARAMETER("position", TYPE_VEC2), GAME_PARAMETER("layer", TYPE_ANY),
    GAME_PARAMETER("background", TYPE_BOOL),
};
static const ParameterInfo tilemap_draw_background_parameters[] = {
    GAME_PARAMETER("map", TYPE_TILEMAP), GAME_PARAMETER("position", TYPE_VEC2),
};
static const ParameterInfo tilemap_load_world_parameters[] = {GAME_PARAMETER("path", TYPE_STRING)};
static const ParameterInfo tilemap_world_parameters[] = {GAME_PARAMETER("world", TYPE_TILE_WORLD)};
static const ParameterInfo tilemap_world_level_parameters[] = {
    GAME_PARAMETER("world", TYPE_TILE_WORLD), GAME_PARAMETER("level", TYPE_ANY),
};
static const ParameterInfo tilemap_load_level_parameters[] = {
    GAME_PARAMETER("world", TYPE_TILE_WORLD), GAME_PARAMETER("level", TYPE_ANY),
    GAME_PARAMETER("automatic", TYPE_BOOL), GAME_PARAMETER("unscaled", TYPE_BOOL),
};
static const ParameterInfo tilemap_room_stream_parameters[] = {
    GAME_PARAMETER("world", TYPE_TILE_WORLD), GAME_PARAMETER("automatic", TYPE_BOOL),
    GAME_PARAMETER("unscaled", TYPE_BOOL),
};
static const ParameterInfo tilemap_stream_parameters[] = {GAME_PARAMETER("stream", TYPE_ROOM_STREAM)};
static const ParameterInfo tilemap_room_parameters[] = {
    GAME_PARAMETER("stream", TYPE_ROOM_STREAM), GAME_PARAMETER("level", TYPE_ANY),
};
static const ParameterInfo tilemap_animate_parameters[] = {
    GAME_PARAMETER("map", TYPE_TILEMAP), GAME_PARAMETER("tile", TYPE_INT), GAME_PARAMETER("frames", TYPE_ARRAY),
    GAME_PARAMETER("durations", TYPE_ARRAY),
};
static const ParameterInfo tilemap_advance_parameters[] = {
    GAME_PARAMETER("map", TYPE_TILEMAP), GAME_PARAMETER("seconds", TYPE_FLOAT),
};
static const ParameterInfo tilemap_collision_parameters[] = {
    GAME_PARAMETER("map", TYPE_TILEMAP), GAME_PARAMETER("tile", TYPE_INT), GAME_PARAMETER("bounds", TYPE_ANY),
};
static const ParameterInfo tilemap_properties_parameters[] = {
    GAME_PARAMETER("map", TYPE_TILEMAP), GAME_PARAMETER("tile", TYPE_INT), GAME_PARAMETER("layer", TYPE_ANY),
};
static const ParameterInfo tilemap_set_properties_parameters[] = {
    GAME_PARAMETER("map", TYPE_TILEMAP), GAME_PARAMETER("properties", TYPE_DICT),
    GAME_PARAMETER("tile", TYPE_INT), GAME_PARAMETER("layer", TYPE_ANY),
};
static const ParameterInfo tilemap_load_parameters[] = {
    GAME_PARAMETER("path", TYPE_STRING), GAME_PARAMETER("format", TYPE_TILEMAP_FORMAT), GAME_PARAMETER("level", TYPE_STRING),
    GAME_PARAMETER("automatic", TYPE_BOOL), GAME_PARAMETER("unscaled", TYPE_BOOL),
};
static const ParameterInfo path_grid_create_parameters[] = {
    GAME_PARAMETER("width", TYPE_INT), GAME_PARAMETER("height", TYPE_INT),
    GAME_PARAMETER("diagonals", TYPE_BOOL), GAME_PARAMETER("corners", TYPE_PATH_CORNERS),
};
static const ParameterInfo path_grid_parameters[] = {GAME_PARAMETER("grid", TYPE_PATH_GRID)};
static const ParameterInfo path_grid_cell_parameters[] = {
    GAME_PARAMETER("grid", TYPE_PATH_GRID), GAME_PARAMETER("cell", TYPE_VEC2),
};
static const ParameterInfo path_grid_block_parameters[] = {
    GAME_PARAMETER("grid", TYPE_PATH_GRID), GAME_PARAMETER("cell", TYPE_VEC2), GAME_PARAMETER("blocked", TYPE_BOOL),
};
static const ParameterInfo path_grid_weight_parameters[] = {
    GAME_PARAMETER("grid", TYPE_PATH_GRID), GAME_PARAMETER("cell", TYPE_VEC2), GAME_PARAMETER("weight", TYPE_FLOAT),
};
static const ParameterInfo path_grid_cost_parameters[] = {
    GAME_PARAMETER("grid", TYPE_PATH_GRID), GAME_PARAMETER("start", TYPE_VEC2), GAME_PARAMETER("end", TYPE_VEC2),
};
static const ParameterInfo path_grid_find_parameters[] = {
    GAME_PARAMETER("grid", TYPE_PATH_GRID), GAME_PARAMETER("start", TYPE_VEC2), GAME_PARAMETER("end", TYPE_VEC2),
    GAME_PARAMETER("smooth", TYPE_BOOL),
};
static const ParameterInfo path_grid_find_into_parameters[] = {
    GAME_PARAMETER("grid", TYPE_PATH_GRID), GAME_PARAMETER("start", TYPE_VEC2), GAME_PARAMETER("end", TYPE_VEC2),
    GAME_PARAMETER("output", TYPE_ARRAY), GAME_PARAMETER("smooth", TYPE_BOOL),
};
static const ParameterInfo path_grid_reachable_parameters[] = {
    GAME_PARAMETER("grid", TYPE_PATH_GRID), GAME_PARAMETER("start", TYPE_VEC2), GAME_PARAMETER("max_cost", TYPE_FLOAT),
};
static const ParameterInfo path_grid_block_many_parameters[] = {
    GAME_PARAMETER("grid", TYPE_PATH_GRID), GAME_PARAMETER("cells", TYPE_ANY), GAME_PARAMETER("blocked", TYPE_BOOL),
};
static const ParameterInfo path_grid_set_weights_parameters[] = {
    GAME_PARAMETER("grid", TYPE_PATH_GRID), GAME_PARAMETER("cells", TYPE_ANY), GAME_PARAMETER("weights", TYPE_ANY),
};
static const ParameterInfo particles_create_parameters[] = {
    GAME_PARAMETER("capacity", TYPE_INT), GAME_PARAMETER("position", TYPE_VEC2), GAME_PARAMETER("seed", TYPE_INT),
    GAME_PARAMETER("automatic", TYPE_BOOL), GAME_PARAMETER("unscaled", TYPE_BOOL), GAME_PARAMETER("local", TYPE_BOOL),
};
static const ParameterInfo particles_parameters[] = {GAME_PARAMETER("emitter", TYPE_PARTICLE_EMITTER)};
static const ParameterInfo particles_shape_parameters[] = {
    GAME_PARAMETER("emitter", TYPE_PARTICLE_EMITTER), GAME_PARAMETER("shape", TYPE_PARTICLE_SHAPE), GAME_PARAMETER("area", TYPE_ANY),
};
static const ParameterInfo particles_rate_parameters[] = {
    GAME_PARAMETER("emitter", TYPE_PARTICLE_EMITTER), GAME_PARAMETER("rate", TYPE_FLOAT),
};
static const ParameterInfo particles_motion_parameters[] = {
    GAME_PARAMETER("emitter", TYPE_PARTICLE_EMITTER), GAME_PARAMETER("lifetime", TYPE_VEC2), GAME_PARAMETER("speed", TYPE_VEC2),
    GAME_PARAMETER("direction", TYPE_FLOAT), GAME_PARAMETER("spread", TYPE_FLOAT), GAME_PARAMETER("acceleration", TYPE_VEC2),
    GAME_PARAMETER("drag", TYPE_FLOAT), GAME_PARAMETER("rotation", TYPE_VEC2), GAME_PARAMETER("spin", TYPE_VEC2),
};
static const ParameterInfo particles_position_parameters[] = {
    GAME_PARAMETER("emitter", TYPE_PARTICLE_EMITTER), GAME_PARAMETER("position", TYPE_VEC2),
};
static const ParameterInfo particles_seed_parameters[] = {
    GAME_PARAMETER("emitter", TYPE_PARTICLE_EMITTER), GAME_PARAMETER("seed", TYPE_INT),
};
static const ParameterInfo particles_count_parameters[] = {
    GAME_PARAMETER("emitter", TYPE_PARTICLE_EMITTER), GAME_PARAMETER("count", TYPE_INT),
};
static const ParameterInfo particles_index_parameters[] = {
    GAME_PARAMETER("emitter", TYPE_PARTICLE_EMITTER), GAME_PARAMETER("index", TYPE_INT),
};
static const ParameterInfo particles_seconds_parameters[] = {
    GAME_PARAMETER("emitter", TYPE_PARTICLE_EMITTER), GAME_PARAMETER("seconds", TYPE_FLOAT),
};
static const ParameterInfo particles_style_parameters[] = {
    GAME_PARAMETER("emitter", TYPE_PARTICLE_EMITTER), GAME_PARAMETER("primitive", TYPE_PARTICLE_PRIMITIVE),
    GAME_PARAMETER("size", TYPE_VEC2),
    GAME_PARAMETER("color", TYPE_COLOR), GAME_PARAMETER("blend", TYPE_BLEND_MODE),
};
static const ParameterInfo particles_sprites_parameters[] = {
    GAME_PARAMETER("emitter", TYPE_PARTICLE_EMITTER), GAME_PARAMETER("sources", TYPE_ARRAY), GAME_PARAMETER("clip", TYPE_STRING),
};
static const ParameterInfo particles_curve_parameters[] = {
    GAME_PARAMETER("emitter", TYPE_PARTICLE_EMITTER), GAME_PARAMETER("sizes", TYPE_ARRAY), GAME_PARAMETER("colors", TYPE_ARRAY),
    GAME_PARAMETER("positions", TYPE_ARRAY),
};
static const ParameterInfo particles_collision_parameters[] = {
    GAME_PARAMETER("emitter", TYPE_PARTICLE_EMITTER), GAME_PARAMETER("bounds", TYPE_ANY),
    GAME_PARAMETER("mode", TYPE_PARTICLE_COLLISION_MODE),
    GAME_PARAMETER("restitution", TYPE_FLOAT),
};
static const ParameterInfo particles_trail_parameters[] = {
    GAME_PARAMETER("emitter", TYPE_PARTICLE_EMITTER), GAME_PARAMETER("samples", TYPE_INT),
    GAME_PARAMETER("interval", TYPE_FLOAT), GAME_PARAMETER("width", TYPE_FLOAT),
};
static const ParameterInfo ui_container_parameters[] = {
    GAME_PARAMETER("children", TYPE_ANY), GAME_PARAMETER("spacing", TYPE_FLOAT), GAME_PARAMETER("padding", TYPE_ANY),
    GAME_PARAMETER("size", TYPE_VEC2), GAME_PARAMETER("name", TYPE_STRING), GAME_PARAMETER("columns", TYPE_INT),
    GAME_PARAMETER("anchor", TYPE_VEC2),
};
static const ParameterInfo ui_directional_parameters[] = {
    GAME_PARAMETER("children", TYPE_ANY), GAME_PARAMETER("spacing", TYPE_FLOAT), GAME_PARAMETER("padding", TYPE_ANY),
    GAME_PARAMETER("size", TYPE_VEC2), GAME_PARAMETER("name", TYPE_STRING), GAME_PARAMETER("axis", TYPE_UI_AXIS),
};
static const ParameterInfo ui_aspect_parameters[] = {
    GAME_PARAMETER("children", TYPE_ANY), GAME_PARAMETER("spacing", TYPE_FLOAT), GAME_PARAMETER("padding", TYPE_ANY),
    GAME_PARAMETER("size", TYPE_VEC2), GAME_PARAMETER("name", TYPE_STRING), GAME_PARAMETER("ratio", TYPE_FLOAT),
};
static const ParameterInfo ui_split_parameters[] = {
    GAME_PARAMETER("children", TYPE_ANY), GAME_PARAMETER("spacing", TYPE_FLOAT), GAME_PARAMETER("padding", TYPE_ANY),
    GAME_PARAMETER("size", TYPE_VEC2), GAME_PARAMETER("name", TYPE_STRING), GAME_PARAMETER("position", TYPE_FLOAT),
    GAME_PARAMETER("axis", TYPE_UI_AXIS),
};
static const ParameterInfo ui_split_position_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE), GAME_PARAMETER("position", TYPE_FLOAT),
};
static const ParameterInfo ui_fold_parameters[] = {
    GAME_PARAMETER("children", TYPE_ANY), GAME_PARAMETER("spacing", TYPE_FLOAT), GAME_PARAMETER("padding", TYPE_ANY),
    GAME_PARAMETER("size", TYPE_VEC2), GAME_PARAMETER("name", TYPE_STRING), GAME_PARAMETER("title", TYPE_STRING),
    GAME_PARAMETER("expanded", TYPE_BOOL),
};
static const ParameterInfo ui_canvasview_parameters[] = {
    GAME_PARAMETER("canvas", TYPE_CANVAS), GAME_PARAMETER("children", TYPE_ANY), GAME_PARAMETER("size", TYPE_VEC2),
    GAME_PARAMETER("padding", TYPE_ANY), GAME_PARAMETER("name", TYPE_STRING), GAME_PARAMETER("stretch", TYPE_BOOL),
};
static const ParameterInfo ui_set_canvas_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE), GAME_PARAMETER("canvas", TYPE_ANY), GAME_PARAMETER("stretch", TYPE_BOOL),
};
static const ParameterInfo ui_canvas_transform_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE), GAME_PARAMETER("zoom", TYPE_FLOAT), GAME_PARAMETER("pan", TYPE_VEC2),
};
static const ParameterInfo ui_pick_parameters[] = {
    GAME_PARAMETER("root", TYPE_UI_NODE), GAME_PARAMETER("position", TYPE_VEC2),
    GAME_PARAMETER("preview_overlay", TYPE_ANY), GAME_PARAMETER("viewport", TYPE_RECT),
};
static const ParameterInfo ui_label_parameters[] = {
    GAME_PARAMETER("text", TYPE_ANY), GAME_PARAMETER("size", TYPE_FLOAT), GAME_PARAMETER("name", TYPE_STRING),
    GAME_PARAMETER("font", TYPE_FONT),
};
static const ParameterInfo ui_v3_label_parameters[] = {
    GAME_PARAMETER("text", TYPE_STRING), GAME_PARAMETER("size", TYPE_FLOAT), GAME_PARAMETER("name", TYPE_STRING),
    GAME_PARAMETER("font", TYPE_FONT),
};
static const ParameterInfo ui_node_parameters[] = {GAME_PARAMETER("node", TYPE_UI_NODE)};
static const ParameterInfo ui_add_parameters[] = {
    GAME_PARAMETER("parent", TYPE_UI_NODE), GAME_PARAMETER("child", TYPE_UI_NODE),
};
static const ParameterInfo ui_find_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE), GAME_PARAMETER("name", TYPE_STRING),
};
static const ParameterInfo ui_child_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE), GAME_PARAMETER("index", TYPE_INT),
};
static const ParameterInfo ui_text_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE), GAME_PARAMETER("text", TYPE_ANY),
};
static const ParameterInfo ui_v3_text_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE), GAME_PARAMETER("text", TYPE_STRING),
};
static const ParameterInfo ui_font_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE), GAME_PARAMETER("font", TYPE_ANY),
};
static const ParameterInfo ui_style_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE),
#define STYLE(id, name, field, type, parameter, group, kinds, domain, lo, hi, special, flag, storage) \
    GAME_PARAMETER(#name, TYPE_##parameter),
#include "ui_style_properties.def"
#undef STYLE
};
static const ParameterInfo ui_layout_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE), GAME_PARAMETER("position", TYPE_VEC2), GAME_PARAMETER("size", TYPE_VEC2),
};
static const ParameterInfo ui_draw_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE), GAME_PARAMETER("position", TYPE_VEC2), GAME_PARAMETER("size", TYPE_VEC2),
    GAME_PARAMETER("preview_overlay", TYPE_UI_NODE),
};
static const ParameterInfo ui_layout_info_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE), GAME_PARAMETER("preview_overlay", TYPE_ANY),
};
static const ParameterInfo ui_alignment_guides_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE), GAME_PARAMETER("tolerance", TYPE_VEC2), GAME_PARAMETER("preview_overlay", TYPE_ANY),
};
static const ParameterInfo ui_scroll_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE), GAME_PARAMETER("offset", TYPE_VEC2),
};
static const ParameterInfo ui_caption_parameters[] = {
    GAME_PARAMETER("text", TYPE_STRING), GAME_PARAMETER("name", TYPE_STRING),
};
static const ParameterInfo ui_checkbox_parameters[] = {
    GAME_PARAMETER("text", TYPE_STRING), GAME_PARAMETER("checked", TYPE_BOOL), GAME_PARAMETER("name", TYPE_STRING),
};
static const ParameterInfo ui_range_parameters[] = {
    GAME_PARAMETER("minimum", TYPE_FLOAT), GAME_PARAMETER("maximum", TYPE_FLOAT),
    GAME_PARAMETER("value", TYPE_FLOAT), GAME_PARAMETER("increment", TYPE_FLOAT), GAME_PARAMETER("name", TYPE_STRING),
    GAME_PARAMETER("axis", TYPE_UI_AXIS), GAME_PARAMETER("reversed", TYPE_BOOL), GAME_PARAMETER("page", TYPE_FLOAT),
    GAME_PARAMETER("arrows", TYPE_BOOL),
};
static const ParameterInfo ui_separator_parameters[] = {
    GAME_PARAMETER("axis", TYPE_UI_AXIS), GAME_PARAMETER("name", TYPE_STRING),
};
static const ParameterInfo ui_named_separator_parameters[] = {GAME_PARAMETER("name", TYPE_STRING)};
static const ParameterInfo ui_range_style_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE), GAME_PARAMETER("axis", TYPE_UI_AXIS),
    GAME_PARAMETER("reversed", TYPE_BOOL), GAME_PARAMETER("page", TYPE_FLOAT), GAME_PARAMETER("arrows", TYPE_BOOL),
};
static const ParameterInfo ui_toggle_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE), GAME_PARAMETER("enabled", TYPE_BOOL), GAME_PARAMETER("group", TYPE_STRING),
};
static const ParameterInfo ui_option_parameters[] = {
    GAME_PARAMETER("options", TYPE_ARRAY), GAME_PARAMETER("selected", TYPE_INT), GAME_PARAMETER("name", TYPE_STRING),
    GAME_PARAMETER("dropdown", TYPE_BOOL),
};
static const ParameterInfo ui_get_property_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE), GAME_PARAMETER("name", TYPE_STRING),
};
static const ParameterInfo ui_set_property_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE), GAME_PARAMETER("name", TYPE_STRING), GAME_PARAMETER("value", TYPE_ANY),
};
static const ParameterInfo ui_enum_value_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE), GAME_PARAMETER("type", TYPE_STRING), GAME_PARAMETER("member", TYPE_STRING),
};
static const ParameterInfo ui_set_choices_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE), GAME_PARAMETER("choices", TYPE_ARRAY),
    GAME_PARAMETER("selected", TYPE_INT),
};
static const ParameterInfo ui_items_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE), GAME_PARAMETER("items", TYPE_ARRAY),
    GAME_PARAMETER("item_size", TYPE_VEC2), GAME_PARAMETER("multiple", TYPE_BOOL),
    GAME_PARAMETER("virtualized", TYPE_BOOL),
};
static const ParameterInfo ui_item_row_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE), GAME_PARAMETER("id", TYPE_ANY), GAME_PARAMETER("position", TYPE_VEC2),
};
static const ParameterInfo ui_item_selection_parameters[] = {GAME_PARAMETER("node", TYPE_UI_NODE)};
static const ParameterInfo ui_set_item_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE), GAME_PARAMETER("id", TYPE_INT),
    GAME_PARAMETER("text", TYPE_STRING), GAME_PARAMETER("disabled", TYPE_BOOL),
};
static const ParameterInfo ui_select_item_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE), GAME_PARAMETER("id", TYPE_INT), GAME_PARAMETER("selected", TYPE_BOOL),
};
static const ParameterInfo ui_item_expanded_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE), GAME_PARAMETER("id", TYPE_INT),
};
static const ParameterInfo ui_set_item_expanded_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE), GAME_PARAMETER("id", TYPE_INT), GAME_PARAMETER("expanded", TYPE_BOOL),
};
static const ParameterInfo ui_popup_parameters[] = {
    GAME_PARAMETER("children", TYPE_ANY), GAME_PARAMETER("size", TYPE_VEC2), GAME_PARAMETER("name", TYPE_STRING),
    GAME_PARAMETER("modal", TYPE_BOOL), GAME_PARAMETER("dismiss_outside", TYPE_BOOL),
};
static const ParameterInfo ui_dialog_parameters[] = {
    GAME_PARAMETER("children", TYPE_ANY), GAME_PARAMETER("title", TYPE_STRING), GAME_PARAMETER("size", TYPE_VEC2),
    GAME_PARAMETER("name", TYPE_STRING), GAME_PARAMETER("dismiss_outside", TYPE_BOOL),
};
static const ParameterInfo ui_window_parameters[] = {
    GAME_PARAMETER("children", TYPE_ANY), GAME_PARAMETER("title", TYPE_STRING), GAME_PARAMETER("size", TYPE_VEC2),
    GAME_PARAMETER("name", TYPE_STRING), GAME_PARAMETER("modal", TYPE_BOOL), GAME_PARAMETER("resizable", TYPE_BOOL),
};
static const ParameterInfo ui_popupmenu_parameters[] = {
    GAME_PARAMETER("children", TYPE_ANY), GAME_PARAMETER("size", TYPE_VEC2), GAME_PARAMETER("name", TYPE_STRING),
};
static const ParameterInfo ui_menuitem_parameters[] = {
    GAME_PARAMETER("text", TYPE_STRING), GAME_PARAMETER("submenu", TYPE_UI_NODE),
    GAME_PARAMETER("name", TYPE_STRING), GAME_PARAMETER("enabled", TYPE_BOOL),
};
static const ParameterInfo ui_filedialog_parameters[] = {
    GAME_PARAMETER("location", TYPE_STRING), GAME_PARAMETER("directories", TYPE_BOOL), GAME_PARAMETER("extension", TYPE_STRING),
    GAME_PARAMETER("title", TYPE_STRING), GAME_PARAMETER("size", TYPE_VEC2), GAME_PARAMETER("name", TYPE_STRING),
};
static const ParameterInfo ui_set_file_dialog_location_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE), GAME_PARAMETER("location", TYPE_STRING),
};
static const ParameterInfo ui_set_tooltip_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE), GAME_PARAMETER("tooltip", TYPE_UI_NODE), GAME_PARAMETER("delay", TYPE_FLOAT),
};
static const ParameterInfo ui_popup_node_parameters[] = {GAME_PARAMETER("node", TYPE_UI_NODE)};
static const ParameterInfo ui_blueprint_path_parameters[] = {GAME_PARAMETER("path", TYPE_STRING)};
static const ParameterInfo ui_read_blueprint_parameters[] = {
    GAME_PARAMETER("path", TYPE_STRING), GAME_PARAMETER("root", TYPE_STRING),
};
static const ParameterInfo ui_author_blueprint_parameters[] = {
    GAME_PARAMETER("path", TYPE_STRING), GAME_PARAMETER("tree", TYPE_DICT), GAME_PARAMETER("root", TYPE_STRING),
    GAME_PARAMETER("expected_revision", TYPE_STRING), GAME_PARAMETER("validate", TYPE_BOOL),
    GAME_PARAMETER("authoring", TYPE_BOOL), GAME_PARAMETER("source", TYPE_STRING),
};
static const ParameterInfo ui_preview_blueprint_parameters[] = {
    GAME_PARAMETER("path", TYPE_STRING), GAME_PARAMETER("tree", TYPE_DICT), GAME_PARAMETER("root", TYPE_STRING),
    GAME_PARAMETER("authoring", TYPE_BOOL),
};
static const ParameterInfo ui_save_project_parameters[] = {
    GAME_PARAMETER("path", TYPE_STRING), GAME_PARAMETER("settings", TYPE_DICT),
};
static const ParameterInfo ui_project_parameters[] = {GAME_PARAMETER("project", TYPE_DICT)};
static const ParameterInfo ui_rebuild_project_parameters[] = {
    GAME_PARAMETER("project", TYPE_DICT), GAME_PARAMETER("changed", TYPE_STRING),
    GAME_PARAMETER("revisions", TYPE_BOOL), GAME_PARAMETER("validate", TYPE_BOOL),
};
static const ParameterInfo ui_save_theme_parameters[] = {
    GAME_PARAMETER("path", TYPE_STRING), GAME_PARAMETER("document", TYPE_DICT), GAME_PARAMETER("root", TYPE_STRING),
    GAME_PARAMETER("expected_revision", TYPE_STRING), GAME_PARAMETER("authoring", TYPE_BOOL),
};
static const ParameterInfo ui_preview_theme_parameters[] = {
    GAME_PARAMETER("document", TYPE_DICT), GAME_PARAMETER("root", TYPE_STRING), GAME_PARAMETER("repair_from", TYPE_DICT),
    GAME_PARAMETER("authoring", TYPE_BOOL),
};
static const ParameterInfo ui_instantiate_parameters[] = {GAME_PARAMETER("definition", TYPE_UI_BLUEPRINT)};
static const ParameterInfo ui_control_info_parameters[] = {GAME_PARAMETER("control", TYPE_UI_CONTROL)};
static const ParameterInfo ui_control_accepts_parameters[] = {
    GAME_PARAMETER("parent", TYPE_UI_CONTROL), GAME_PARAMETER("child", TYPE_UI_CONTROL),
};
static const ParameterInfo ui_drag_source_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE), GAME_PARAMETER("get_data", TYPE_ANY),
    GAME_PARAMETER("preview", TYPE_ANY), GAME_PARAMETER("show_preview", TYPE_BOOL),
};
static const ParameterInfo ui_drop_target_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE), GAME_PARAMETER("can_drop", TYPE_ANY), GAME_PARAMETER("on_drop", TYPE_ANY),
    GAME_PARAMETER("expand_delay", TYPE_FLOAT),
};
static const ParameterInfo ui_start_drag_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE), GAME_PARAMETER("item", TYPE_ANY),
};
static const ParameterInfo ui_drop_at_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE), GAME_PARAMETER("position", TYPE_VEC2),
};
static const ParameterInfo ui_item_template_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE), GAME_PARAMETER("factory", TYPE_ANY), GAME_PARAMETER("caption", TYPE_STRING),
    GAME_PARAMETER("bind", TYPE_FN),
};
static const ParameterInfo ui_tree_drop_target_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE), GAME_PARAMETER("position", TYPE_VEC2),
};
static const ParameterInfo ui_move_tree_item_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE), GAME_PARAMETER("id", TYPE_INT), GAME_PARAMETER("target", TYPE_INT),
    GAME_PARAMETER("position", TYPE_STRING),
};
static const ParameterInfo ui_move_item_parameters[] = {
    GAME_PARAMETER("source", TYPE_UI_NODE), GAME_PARAMETER("id", TYPE_INT), GAME_PARAMETER("destination", TYPE_UI_NODE),
    GAME_PARAMETER("target", TYPE_ANY), GAME_PARAMETER("position", TYPE_STRING),
};
static const ParameterInfo ui_grid_view_parameters[] = {GAME_PARAMETER("name", TYPE_STRING)};
static const ParameterInfo ui_color_picker_parameters[] = {
    GAME_PARAMETER("value", TYPE_COLOR), GAME_PARAMETER("name", TYPE_STRING),
};
static const ParameterInfo ui_color_picker_button_parameters[] = {
    GAME_PARAMETER("text", TYPE_STRING), GAME_PARAMETER("value", TYPE_COLOR), GAME_PARAMETER("name", TYPE_STRING),
};
static const ParameterInfo ui_color_picker_mode_parameters[] = {GAME_PARAMETER("mode", TYPE_STRING)};
static const ParameterInfo ui_menu_parameters[] = {
    GAME_PARAMETER("text", TYPE_STRING), GAME_PARAMETER("options", TYPE_ARRAY), GAME_PARAMETER("name", TYPE_STRING),
};
static const ParameterInfo ui_image_control_parameters[] = {
    GAME_PARAMETER("image", TYPE_IMAGE), GAME_PARAMETER("name", TYPE_STRING), GAME_PARAMETER("mode", TYPE_UI_IMAGE_MODE),
};
static const ParameterInfo ui_animatedimage_parameters[] = {
    GAME_PARAMETER("definition", TYPE_ANIMATION), GAME_PARAMETER("animation", TYPE_STRING),
    GAME_PARAMETER("autoplay", TYPE_BOOL), GAME_PARAMETER("speed", TYPE_FLOAT),
    GAME_PARAMETER("name", TYPE_STRING), GAME_PARAMETER("mode", TYPE_UI_IMAGE_MODE),
};
static const ParameterInfo ui_image_mode_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE), GAME_PARAMETER("mode", TYPE_UI_IMAGE_MODE),
};
static const ParameterInfo ui_texturebutton_parameters[] = {
    GAME_PARAMETER("image", TYPE_IMAGE), GAME_PARAMETER("name", TYPE_STRING), GAME_PARAMETER("hover", TYPE_ANY),
    GAME_PARAMETER("pressed", TYPE_ANY), GAME_PARAMETER("disabled", TYPE_ANY), GAME_PARAMETER("borders", TYPE_ANY),
    GAME_PARAMETER("focused", TYPE_ANY), GAME_PARAMETER("mode", TYPE_UI_IMAGE_MODE),
};
static const ParameterInfo ui_ninepatch_parameters[] = {
    GAME_PARAMETER("image", TYPE_IMAGE), GAME_PARAMETER("borders", TYPE_ANY), GAME_PARAMETER("name", TYPE_STRING),
};
static const ParameterInfo ui_theme_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE), GAME_PARAMETER("text", TYPE_COLOR), GAME_PARAMETER("surface", TYPE_COLOR),
    GAME_PARAMETER("hover", TYPE_COLOR), GAME_PARAMETER("pressed", TYPE_COLOR), GAME_PARAMETER("disabled", TYPE_COLOR),
    GAME_PARAMETER("accent", TYPE_COLOR), GAME_PARAMETER("focus", TYPE_COLOR),
};
static const ParameterInfo ui_paint_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE), GAME_PARAMETER("tint", TYPE_COLOR), GAME_PARAMETER("background", TYPE_COLOR),
};
static const ParameterInfo ui_skin_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE), GAME_PARAMETER("normal", TYPE_ANY), GAME_PARAMETER("hover", TYPE_ANY),
    GAME_PARAMETER("pressed", TYPE_ANY), GAME_PARAMETER("disabled", TYPE_ANY), GAME_PARAMETER("borders", TYPE_ANY),
    GAME_PARAMETER("focused", TYPE_ANY),
};
static const ParameterInfo ui_skin_part_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE), GAME_PARAMETER("part", TYPE_UI_PART), GAME_PARAMETER("paint", TYPE_ANY),
    GAME_PARAMETER("state", TYPE_UI_PART_STATE), GAME_PARAMETER("patch", TYPE_NINEPATCH),
};
static const ParameterInfo ui_theme_skin_part_parameters[] = {
    GAME_PARAMETER("theme", TYPE_UI_THEME), GAME_PARAMETER("control", TYPE_UI_CONTROL), GAME_PARAMETER("part", TYPE_UI_PART),
    GAME_PARAMETER("paint", TYPE_ANY), GAME_PARAMETER("state", TYPE_UI_PART_STATE), GAME_PARAMETER("patch", TYPE_NINEPATCH),
    GAME_PARAMETER("variation", TYPE_STRING),
};
static const ParameterInfo ui_variation_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE), GAME_PARAMETER("variation", TYPE_STRING),
};
static const ParameterInfo ui_theme_style_parameters[] = {
    GAME_PARAMETER("theme", TYPE_UI_THEME), GAME_PARAMETER("control", TYPE_UI_CONTROL),
    GAME_PARAMETER("size", TYPE_VEC2), GAME_PARAMETER("minimum", TYPE_VEC2),
    GAME_PARAMETER("padding", TYPE_ANY), GAME_PARAMETER("margin", TYPE_ANY), GAME_PARAMETER("spacing", TYPE_FLOAT),
    GAME_PARAMETER("horizontal", TYPE_UI_ALIGN), GAME_PARAMETER("vertical", TYPE_UI_ALIGN),
    GAME_PARAMETER("font", TYPE_ANY), GAME_PARAMETER("font_size", TYPE_FLOAT), GAME_PARAMETER("text_align", TYPE_FONT_ALIGN),
    GAME_PARAMETER("variation", TYPE_STRING),
    GAME_PARAMETER("child_horizontal", TYPE_UI_ALIGN), GAME_PARAMETER("child_vertical", TYPE_UI_ALIGN),
    GAME_PARAMETER("text_valign", TYPE_UI_ALIGN),
    GAME_PARAMETER("shadow_color", TYPE_COLOR), GAME_PARAMETER("shadow_offset", TYPE_VEC2),
};
static const ParameterInfo ui_theme_colors_parameters[] = {
    GAME_PARAMETER("theme", TYPE_UI_THEME), GAME_PARAMETER("control", TYPE_UI_CONTROL),
    GAME_PARAMETER("text", TYPE_COLOR), GAME_PARAMETER("surface", TYPE_COLOR),
    GAME_PARAMETER("hover", TYPE_COLOR), GAME_PARAMETER("pressed", TYPE_COLOR), GAME_PARAMETER("disabled", TYPE_COLOR),
    GAME_PARAMETER("accent", TYPE_COLOR), GAME_PARAMETER("focus", TYPE_COLOR), GAME_PARAMETER("background", TYPE_COLOR),
    GAME_PARAMETER("variation", TYPE_STRING),
};
static const ParameterInfo ui_theme_skin_parameters[] = {
    GAME_PARAMETER("theme", TYPE_UI_THEME), GAME_PARAMETER("control", TYPE_UI_CONTROL),
    GAME_PARAMETER("normal", TYPE_ANY), GAME_PARAMETER("hover", TYPE_ANY), GAME_PARAMETER("pressed", TYPE_ANY),
    GAME_PARAMETER("disabled", TYPE_ANY), GAME_PARAMETER("borders", TYPE_ANY), GAME_PARAMETER("focused", TYPE_ANY),
};
static const ParameterInfo ui_set_theme_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE), GAME_PARAMETER("theme", TYPE_ANY),
};
static const ParameterInfo resource_value_parameters[] = {GAME_PARAMETER("value", TYPE_ANY)};
static const ParameterInfo runtime_measure_parameters[] = {GAME_PARAMETER("enabled", TYPE_BOOL)};
static const ParameterInfo debug_camera_parameters[] = {
    GAME_PARAMETER("camera", TYPE_CAMERA), GAME_PARAMETER("size", TYPE_VEC2), GAME_PARAMETER("color", TYPE_COLOR),
};
static const ParameterInfo debug_navigation_parameters[] = {
    GAME_PARAMETER("grid", TYPE_PATH_GRID), GAME_PARAMETER("cell_size", TYPE_VEC2),
    GAME_PARAMETER("position", TYPE_VEC2), GAME_PARAMETER("projection", TYPE_TILEMAP_PROJECTION),
    GAME_PARAMETER("lines", TYPE_COLOR), GAME_PARAMETER("blocked", TYPE_COLOR), GAME_PARAMETER("weighted", TYPE_COLOR),
};
static const ParameterInfo debug_collision_parameters[] = {
    GAME_PARAMETER("map", TYPE_TILEMAP), GAME_PARAMETER("position", TYPE_VEC2),
    GAME_PARAMETER("layer", TYPE_ANY), GAME_PARAMETER("color", TYPE_COLOR),
};
static const ParameterInfo debug_entities_parameters[] = {
    GAME_PARAMETER("entities", TYPE_ARRAY), GAME_PARAMETER("position", TYPE_VEC2), GAME_PARAMETER("color", TYPE_COLOR),
};
static const ParameterInfo debug_performance_parameters[] = {GAME_PARAMETER("position", TYPE_VEC2)};
static const ParameterInfo ui_typography_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE), GAME_PARAMETER("align", TYPE_FONT_ALIGN), GAME_PARAMETER("wrap", TYPE_FLOAT),
    GAME_PARAMETER("spacing", TYPE_FLOAT), GAME_PARAMETER("line_spacing", TYPE_FLOAT), GAME_PARAMETER("direction", TYPE_FONT_DIRECTION),
    GAME_PARAMETER("valign", TYPE_UI_ALIGN),
};
static const ParameterInfo ui_value_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE), GAME_PARAMETER("value", TYPE_ANY),
};
static const ParameterInfo scene_add_parameters[] = {
    GAME_PARAMETER("path", TYPE_STRING), GAME_PARAMETER("layer", TYPE_INT), GAME_PARAMETER("active", TYPE_BOOL),
    GAME_PARAMETER("visible", TYPE_BOOL), GAME_PARAMETER("input_enabled", TYPE_BOOL),
};
static const ParameterInfo xpack_mount_parameters[] = {
    GAME_PARAMETER("path", TYPE_STRING), GAME_PARAMETER("overlay", TYPE_BOOL),
    GAME_PARAMETER("allow_scripts", TYPE_BOOL), GAME_PARAMETER("key", TYPE_ARRAY),
};
static const ParameterInfo xpack_id_parameters[] = {GAME_PARAMETER("mount", TYPE_INT)};
static const ParameterInfo steam_name_parameters[] = {GAME_PARAMETER("name", TYPE_STRING)};
static const ParameterInfo steam_id_parameters[] = {GAME_PARAMETER("id", TYPE_STRING)};
static const ParameterInfo steam_ticket_parameters[] = {GAME_PARAMETER("ticket", TYPE_INT)};
static const ParameterInfo steam_score_parameters[] = {
    GAME_PARAMETER("leaderboard", TYPE_STRING), GAME_PARAMETER("score", TYPE_INT), GAME_PARAMETER("keep_best", TYPE_BOOL),
};
static const ParameterInfo steam_entries_parameters[] = {
    GAME_PARAMETER("leaderboard", TYPE_STRING), GAME_PARAMETER("first", TYPE_INT), GAME_PARAMETER("last", TYPE_INT),
};
static const ParameterInfo steam_cloud_write_parameters[] = {
    GAME_PARAMETER("name", TYPE_STRING), GAME_PARAMETER("bytes", TYPE_ARRAY),
};
static const ParameterInfo steam_workshop_parameters[] = {
    GAME_PARAMETER("item", TYPE_STRING), GAME_PARAMETER("file", TYPE_STRING), GAME_PARAMETER("overlay", TYPE_BOOL),
    GAME_PARAMETER("allow_scripts", TYPE_BOOL), GAME_PARAMETER("key", TYPE_ARRAY),
};
static const ParameterInfo steam_dlc_parameters[] = {GAME_PARAMETER("app_id", TYPE_INT)};
static const ParameterInfo steam_lobby_create_parameters[] = {
    GAME_PARAMETER("members", TYPE_INT), GAME_PARAMETER("public", TYPE_BOOL),
};
static const ParameterInfo steam_lobby_find_parameters[] = {
    GAME_PARAMETER("limit", TYPE_INT), GAME_PARAMETER("key", TYPE_STRING), GAME_PARAMETER("value", TYPE_STRING),
};
static const ParameterInfo steam_lobby_get_parameters[] = {
    GAME_PARAMETER("lobby", TYPE_STRING), GAME_PARAMETER("key", TYPE_STRING),
};
static const ParameterInfo steam_lobby_set_parameters[] = {
    GAME_PARAMETER("lobby", TYPE_STRING), GAME_PARAMETER("key", TYPE_STRING), GAME_PARAMETER("value", TYPE_STRING),
};
static const ParameterInfo steam_presence_parameters[] = {
    GAME_PARAMETER("key", TYPE_STRING), GAME_PARAMETER("value", TYPE_STRING),
};
static const ParameterInfo steam_input_parameters[] = {
    GAME_PARAMETER("action", TYPE_STRING), GAME_PARAMETER("steam_action", TYPE_STRING), GAME_PARAMETER("context", TYPE_STRING),
    GAME_PARAMETER("player", TYPE_INT), GAME_PARAMETER("controller", TYPE_INT),
};
static const ParameterInfo asset_watch_parameters[] = {
    GAME_PARAMETER("asset", TYPE_ANY), GAME_PARAMETER("path", TYPE_STRING),
};
static const ParameterInfo asset_unwatch_parameters[] = {GAME_PARAMETER("asset", TYPE_ANY)};
static const ParameterInfo xpack_scene_parameters[] = {
    GAME_PARAMETER("mount", TYPE_INT), GAME_PARAMETER("path", TYPE_STRING), GAME_PARAMETER("layer", TYPE_INT),
    GAME_PARAMETER("active", TYPE_BOOL), GAME_PARAMETER("visible", TYPE_BOOL),
    GAME_PARAMETER("input_enabled", TYPE_BOOL),
};
static const ParameterInfo scene_replace_parameters[] = {
    GAME_PARAMETER("instance", TYPE_SCENE), GAME_PARAMETER("path", TYPE_STRING), GAME_PARAMETER("layer", TYPE_INT),
    GAME_PARAMETER("active", TYPE_BOOL), GAME_PARAMETER("visible", TYPE_BOOL), GAME_PARAMETER("input_enabled", TYPE_BOOL),
};
static const ParameterInfo scene_handle_parameters[] = {GAME_PARAMETER("instance", TYPE_SCENE)};
static const ParameterInfo scene_configure_parameters[] = {
    GAME_PARAMETER("instance", TYPE_SCENE), GAME_PARAMETER("layer", TYPE_INT), GAME_PARAMETER("active", TYPE_BOOL),
    GAME_PARAMETER("visible", TYPE_BOOL), GAME_PARAMETER("input_enabled", TYPE_BOOL),
};
static const ParameterInfo scene_delta_parameters[] = {GAME_PARAMETER("delta", TYPE_FLOAT)};
static const ParameterInfo net_server_parameters[] = {
    GAME_PARAMETER("port", TYPE_INT), GAME_PARAMETER("address", TYPE_STRING),
    GAME_PARAMETER("peers", TYPE_INT), GAME_PARAMETER("channels", TYPE_INT),
};
static const ParameterInfo net_client_parameters[] = {
    GAME_PARAMETER("peers", TYPE_INT), GAME_PARAMETER("channels", TYPE_INT),
};
static const ParameterInfo net_host_parameters[] = {GAME_PARAMETER("host", TYPE_NET_HOST)};
static const ParameterInfo net_peer_parameters[] = {GAME_PARAMETER("peer", TYPE_NET_PEER)};
static const ParameterInfo net_connect_parameters[] = {
    GAME_PARAMETER("host", TYPE_NET_HOST), GAME_PARAMETER("address", TYPE_STRING), GAME_PARAMETER("port", TYPE_INT),
    GAME_PARAMETER("channels", TYPE_INT), GAME_PARAMETER("data", TYPE_INT),
};
static const ParameterInfo net_send_parameters[] = {
    GAME_PARAMETER("peer", TYPE_NET_PEER), GAME_PARAMETER("value", TYPE_ANY), GAME_PARAMETER("channel", TYPE_INT),
    GAME_PARAMETER("reliable", TYPE_BOOL), GAME_PARAMETER("ordered", TYPE_BOOL),
};
static const ParameterInfo net_disconnect_parameters[] = {
    GAME_PARAMETER("peer", TYPE_NET_PEER), GAME_PARAMETER("reason", TYPE_INT), GAME_PARAMETER("immediate", TYPE_BOOL),
};
static const ParameterInfo net_timeout_parameters[] = {
    GAME_PARAMETER("peer", TYPE_NET_PEER), GAME_PARAMETER("minimum", TYPE_FLOAT), GAME_PARAMETER("maximum", TYPE_FLOAT),
    GAME_PARAMETER("retries", TYPE_INT),
};
static const ParameterInfo net_poll_parameters[] = {
    GAME_PARAMETER("host", TYPE_NET_HOST), GAME_PARAMETER("timeout", TYPE_FLOAT), GAME_PARAMETER("limit", TYPE_INT),
};
static const ParameterInfo rpc_register_parameters[] = {
    GAME_PARAMETER("host", TYPE_NET_HOST), GAME_PARAMETER("name", TYPE_STRING), GAME_PARAMETER("handler", TYPE_FN),
};
static const ParameterInfo rpc_call_parameters[] = {
    GAME_PARAMETER("peer", TYPE_NET_PEER), GAME_PARAMETER("name", TYPE_STRING), GAME_PARAMETER("arguments", TYPE_ARRAY),
    GAME_PARAMETER("timeout", TYPE_FLOAT), GAME_PARAMETER("channel", TYPE_INT),
};
static const ParameterInfo rpc_notify_parameters[] = {
    GAME_PARAMETER("peer", TYPE_NET_PEER), GAME_PARAMETER("name", TYPE_STRING), GAME_PARAMETER("arguments", TYPE_ARRAY),
    GAME_PARAMETER("channel", TYPE_INT),
};
static const ParameterInfo rpc_broadcast_parameters[] = {
    GAME_PARAMETER("host", TYPE_NET_HOST), GAME_PARAMETER("name", TYPE_STRING), GAME_PARAMETER("arguments", TYPE_ARRAY),
    GAME_PARAMETER("channel", TYPE_INT),
};
static const ParameterInfo tcp_listen_parameters[] = {
    GAME_PARAMETER("port", TYPE_INT), GAME_PARAMETER("address", TYPE_STRING), GAME_PARAMETER("backlog", TYPE_INT),
};
static const ParameterInfo tcp_connect_parameters[] = {
    GAME_PARAMETER("address", TYPE_STRING), GAME_PARAMETER("port", TYPE_INT), GAME_PARAMETER("timeout", TYPE_FLOAT),
};
static const ParameterInfo socket_parameters[] = {GAME_PARAMETER("socket", TYPE_SOCKET)};
static const ParameterInfo tcp_send_parameters[] = {
    GAME_PARAMETER("socket", TYPE_SOCKET), GAME_PARAMETER("data", TYPE_ANY),
};
static const ParameterInfo socket_receive_parameters[] = {
    GAME_PARAMETER("socket", TYPE_SOCKET), GAME_PARAMETER("limit", TYPE_INT),
};
static const ParameterInfo tcp_shutdown_parameters[] = {
    GAME_PARAMETER("socket", TYPE_SOCKET), GAME_PARAMETER("reading", TYPE_BOOL), GAME_PARAMETER("writing", TYPE_BOOL),
};
static const ParameterInfo udp_bind_parameters[] = {
    GAME_PARAMETER("port", TYPE_INT), GAME_PARAMETER("address", TYPE_STRING),
};
static const ParameterInfo udp_send_parameters[] = {
    GAME_PARAMETER("socket", TYPE_SOCKET), GAME_PARAMETER("address", TYPE_STRING),
    GAME_PARAMETER("port", TYPE_INT), GAME_PARAMETER("data", TYPE_ANY),
};
static const ParameterInfo http_start_parameters[] = {
    GAME_PARAMETER("url", TYPE_STRING), GAME_PARAMETER("method", TYPE_HTTP_METHOD), GAME_PARAMETER("body", TYPE_ANY),
    GAME_PARAMETER("headers", TYPE_DICT), GAME_PARAMETER("timeout", TYPE_FLOAT), GAME_PARAMETER("max_bytes", TYPE_INT),
    GAME_PARAMETER("redirects", TYPE_INT), GAME_PARAMETER("ca_file", TYPE_STRING),
};
static const ParameterInfo http_request_parameters[] = {GAME_PARAMETER("request", TYPE_HTTP_REQUEST)};
static const ParameterInfo ws_open_parameters[] = {
    GAME_PARAMETER("url", TYPE_STRING), GAME_PARAMETER("headers", TYPE_DICT), GAME_PARAMETER("timeout", TYPE_FLOAT),
    GAME_PARAMETER("max_bytes", TYPE_INT), GAME_PARAMETER("ca_file", TYPE_STRING),
};
static const ParameterInfo ws_handle_parameters[] = {GAME_PARAMETER("connection", TYPE_WEBSOCKET)};
static const ParameterInfo ws_send_parameters[] = {
    GAME_PARAMETER("connection", TYPE_WEBSOCKET), GAME_PARAMETER("data", TYPE_ANY),
};
static const ParameterInfo ws_close_parameters[] = {
    GAME_PARAMETER("connection", TYPE_WEBSOCKET), GAME_PARAMETER("code", TYPE_INT), GAME_PARAMETER("reason", TYPE_STRING),
};
static const ParameterInfo scene_transition_parameters[] = {
    GAME_PARAMETER("from", TYPE_CANVAS), GAME_PARAMETER("to", TYPE_CANVAS), GAME_PARAMETER("progress", TYPE_FLOAT),
    GAME_PARAMETER("style", TYPE_SCENE_TRANSITION), GAME_PARAMETER("bounds", TYPE_RECT),
    GAME_PARAMETER("direction", TYPE_SCENE_DIRECTION),
    GAME_PARAMETER("fade_color", TYPE_COLOR), GAME_PARAMETER("block_size", TYPE_FLOAT), GAME_PARAMETER("seed", TYPE_INT),
    GAME_PARAMETER("linear", TYPE_BOOL), GAME_PARAMETER("effect", TYPE_FN),
};
#ifdef BLIT_ENABLE_LOCALE
static const ParameterInfo locale_path_parameters[] = {GAME_PARAMETER("path", TYPE_STRING)};
static const ParameterInfo locale_language_parameters[] = {GAME_PARAMETER("language", TYPE_STRING)};
static const ParameterInfo locale_key_parameters[] = {GAME_PARAMETER("key", TYPE_STRING)};
static const ParameterInfo locale_text_parameters[] = {
    GAME_PARAMETER("key", TYPE_STRING), GAME_PARAMETER("parameters", TYPE_DICT), GAME_PARAMETER("count", TYPE_NUMBER),
};
static const ParameterInfo locale_number_parameters[] = {
    GAME_PARAMETER("value", TYPE_NUMBER), GAME_PARAMETER("digits", TYPE_INT), GAME_PARAMETER("grouping", TYPE_BOOL),
};
static const ParameterInfo locale_plural_parameters[] = {
    GAME_PARAMETER("count", TYPE_NUMBER), GAME_PARAMETER("language", TYPE_STRING),
};
static const ParameterInfo locale_font_parameters[] = {
    GAME_PARAMETER("language", TYPE_STRING), GAME_PARAMETER("font", TYPE_ANY),
};
static const ParameterInfo locale_binding_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE), GAME_PARAMETER("key", TYPE_STRING),
    GAME_PARAMETER("parameters", TYPE_DICT), GAME_PARAMETER("count", TYPE_NUMBER),
};
#endif
static const ParameterInfo ui_focus_parameters[] = {GAME_PARAMETER("node", TYPE_ANY)};
static const ParameterInfo ui_select_on_focus_parameters[] = {
    GAME_PARAMETER("node", TYPE_UI_NODE), GAME_PARAMETER("enabled", TYPE_BOOL),
};
static const ParameterInfo instance_parameters[] = {GAME_PARAMETER("arguments", TYPE_ARRAY)};
static const ParameterInfo test_parameters[] = {
    GAME_PARAMETER("name", TYPE_STRING), GAME_PARAMETER("callback", TYPE_FN),
};

#define EASE_FAMILIES(entry) \
    entry("sine", SINE), entry("quad", QUAD), entry("cubic", CUBIC), \
    entry("quart", QUART), entry("quint", QUINT), entry("expo", EXPO), \
    entry("circ", CIRC), entry("back", BACK), entry("bounce", BOUNCE), entry("elastic", ELASTIC)

#define EASE_FUNCTIONS(name, suffix) \
    [NATIVE_EASE_IN_##suffix] = {TEXT("in_" name), ease_parameters, 1, 1, TYPE_NUMBER}, \
    [NATIVE_EASE_OUT_##suffix] = {TEXT("out_" name), ease_parameters, 1, 1, TYPE_NUMBER}, \
    [NATIVE_EASE_IN_OUT_##suffix] = {TEXT("in_out_" name), ease_parameters, 1, 1, TYPE_NUMBER}

#define BINARY_PRIMITIVE(name, suffix, kind) \
    [NATIVE_BINARY_READ_##suffix] = {TEXT("read_" name), binary_read_parameters, 2, 3, TYPE_NUMBER}, \
    [NATIVE_BINARY_WRITE_##suffix] = {TEXT("write_" name), binary_##kind##_parameters, 3, 4, TYPE_VOID}, \
    [NATIVE_CHECKED_READ_##suffix] = {TEXT("read_" name), checked_read_parameters, 1, 2, TYPE_NUMBER}, \
    [NATIVE_CHECKED_WRITE_##suffix] = {TEXT("write_" name), checked_##kind##_parameters, 2, 3, TYPE_VOID}

const Native natives[NATIVE_COUNT] = {
    [NATIVE_PRINT] = {TEXT("print"), NULL, 0, NO_INDEX, TYPE_VOID},
    [NATIVE_ASSERT] = {TEXT("assert"), assert_parameters, 1, 2, TYPE_VOID},
    [NATIVE_VALUE_COUNT] = {TEXT("count"), count_parameters, 1, 1, TYPE_NUMBER},
    [NATIVE_GET] = {TEXT("get"), get_parameters, 2, 3, TYPE_ANY},
    [NATIVE_SET] = {TEXT("set"), set_parameters, 3, 3, TYPE_VOID},
    [NATIVE_ADD] = {TEXT("add"), add_parameters, 2, 4, TYPE_VOID},
    [NATIVE_REMOVE] = {TEXT("remove"), remove_parameters, 1, 3, TYPE_ANY},
    [NATIVE_CLEAR] = {TEXT("clear"), collection_parameters, 1, 1, TYPE_VOID},
    [NATIVE_FREE] = {TEXT("free"), collection_parameters, 1, 1, TYPE_VOID},
    [NATIVE_FIND] = {TEXT("find"), find_parameters, 1, 3, TYPE_ANY},
    [NATIVE_COPY] = {TEXT("copy"), copy_parameters, 1, 2, TYPE_ANY},
    [NATIVE_TYPE] = {TEXT("type"), count_parameters, 1, 1, TYPE_STRING},
    [NATIVE_CONVERT] = {TEXT("convert"), convert_parameters, 2, 2, TYPE_ANY},
    [NATIVE_CREATE] = {TEXT("create"), create_parameters, 1, 2, TYPE_ANY},
    [NATIVE_VEC2] = {TEXT("vec2"), vec2_parameters, 2, 2, TYPE_VEC2},
    [NATIVE_RECT] = {TEXT("rect"), rect_parameters, 4, 4, TYPE_RECT},
    [NATIVE_NINEPATCH] = {TEXT("ninepatch"), patch_value_parameters, 2, 5, TYPE_NINEPATCH},
    [NATIVE_BLIT_PATCH] = {TEXT("patch"), patch_draw_parameters, 3, 7, TYPE_VOID},
    [NATIVE_COLOR] = {TEXT("color"), color_parameters, 3, 4, TYPE_COLOR},
    [NATIVE_MATH_DIV] = {TEXT("div"), div_parameters, 2, 2, TYPE_NUMBER},
    [NATIVE_MATH_CLAMP] = {TEXT("clamp"), clamp_parameters, 3, 3, TYPE_NUMBER},
    [NATIVE_MATH_LERP] = {TEXT("lerp"), lerp_parameters, 3, 3, TYPE_NUMBER},
    [NATIVE_MATH_MOVE_TOWARD] = {TEXT("move_toward"), move_parameters, 3, 3, TYPE_NUMBER},
    [NATIVE_MATH_WRAP] = {TEXT("wrap"), clamp_parameters, 3, 3, TYPE_NUMBER},
    [NATIVE_MATH_REMAP] = {TEXT("remap"), remap_parameters, 5, 5, TYPE_NUMBER},
    [NATIVE_MATH_SNAP] = {TEXT("snap"), snap_parameters, 2, 2, TYPE_NUMBER},
    [NATIVE_MATH_SIN] = {TEXT("sin"), angle_parameters, 1, 1, TYPE_NUMBER},
    [NATIVE_MATH_COS] = {TEXT("cos"), angle_parameters, 1, 1, TYPE_NUMBER},
    [NATIVE_MATH_TAN] = {TEXT("tan"), angle_parameters, 1, 1, TYPE_NUMBER},
    [NATIVE_MATH_ASIN] = {TEXT("asin"), math_value_parameters, 1, 1, TYPE_NUMBER},
    [NATIVE_MATH_ACOS] = {TEXT("acos"), math_value_parameters, 1, 1, TYPE_NUMBER},
    [NATIVE_MATH_ATAN] = {TEXT("atan"), math_value_parameters, 1, 1, TYPE_NUMBER},
    [NATIVE_MATH_ATAN2] = {TEXT("atan2"), atan2_parameters, 2, 2, TYPE_NUMBER},
    [NATIVE_MATH_MIN] = {TEXT("min"), div_parameters, 2, 2, TYPE_NUMBER},
    [NATIVE_MATH_MAX] = {TEXT("max"), div_parameters, 2, 2, TYPE_NUMBER},
    [NATIVE_MATH_ABS] = {TEXT("abs"), math_value_parameters, 1, 1, TYPE_NUMBER},
    [NATIVE_MATH_SIGN] = {TEXT("sign"), math_value_parameters, 1, 1, TYPE_NUMBER},
    [NATIVE_MATH_FLOOR] = {TEXT("floor"), math_value_parameters, 1, 1, TYPE_NUMBER},
    [NATIVE_MATH_CEIL] = {TEXT("ceil"), math_value_parameters, 1, 1, TYPE_NUMBER},
    [NATIVE_MATH_ROUND] = {TEXT("round"), math_value_parameters, 1, 1, TYPE_NUMBER},
    [NATIVE_MATH_TRUNC] = {TEXT("trunc"), math_value_parameters, 1, 1, TYPE_NUMBER},
    [NATIVE_MATH_SQRT] = {TEXT("sqrt"), math_value_parameters, 1, 1, TYPE_NUMBER},
    [NATIVE_MATH_POW] = {TEXT("pow"), pow_parameters, 2, 2, TYPE_NUMBER},
    [NATIVE_MATH_EXP] = {TEXT("exp"), math_value_parameters, 1, 1, TYPE_NUMBER},
    [NATIVE_MATH_LOG] = {TEXT("log"), math_value_parameters, 1, 1, TYPE_NUMBER},
    [NATIVE_MATH_LOG2] = {TEXT("log2"), math_value_parameters, 1, 1, TYPE_NUMBER},
    [NATIVE_MATH_LOG10] = {TEXT("log10"), math_value_parameters, 1, 1, TYPE_NUMBER},
    [NATIVE_MATH_APPROXIMATELY] = {TEXT("approximately"), approximately_parameters, 2, 3, TYPE_BOOL},
    [NATIVE_MATH_DEG_TO_RAD] = {TEXT("deg_to_rad"), angle_parameters, 1, 1, TYPE_NUMBER},
    [NATIVE_MATH_RAD_TO_DEG] = {TEXT("rad_to_deg"), angle_parameters, 1, 1, TYPE_NUMBER},
    [NATIVE_MATH_LERP_ANGLE] = {TEXT("lerp_angle"), lerp_parameters, 3, 3, TYPE_NUMBER},
    [NATIVE_MATH_MOVE_TOWARD_ANGLE] = {TEXT("move_toward_angle"), move_parameters, 3, 3, TYPE_NUMBER},
    [NATIVE_TIME_WAIT] = {TEXT("wait"), wait_parameters, 1, 2, TYPE_VOID},
    [NATIVE_TIME_FRAME] = {TEXT("frame"), NULL, 0, 0, TYPE_VOID},
    [NATIVE_TIME_DELTA] = {TEXT("delta"), NULL, 0, 0, TYPE_NUMBER},
    [NATIVE_TIME_UNSCALED_DELTA] = {TEXT("unscaled_delta"), NULL, 0, 0, TYPE_NUMBER},
    [NATIVE_TIME_ELAPSED] = {TEXT("elapsed"), NULL, 0, 0, TYPE_NUMBER},
    [NATIVE_TIME_UNSCALED_ELAPSED] = {TEXT("unscaled_elapsed"), NULL, 0, 0, TYPE_NUMBER},
    [NATIVE_TIME_TICKS] = {TEXT("ticks"), NULL, 0, 0, TYPE_NUMBER},
    [NATIVE_TIME_FPS] = {TEXT("fps"), NULL, 0, 0, TYPE_NUMBER},
    [NATIVE_TIME_SCALE] = {TEXT("scale"), NULL, 0, 0, TYPE_NUMBER},
    [NATIVE_TIME_SET_SCALE] = {TEXT("set_scale"), scale_parameters, 1, 1, TYPE_VOID},
    [NATIVE_TIME_TIMER] = {TEXT("timer"), timer_parameters, 1, 3, TYPE_TIMER},
    [NATIVE_TIME_START] = {TEXT("start"), timer_start_parameters, 1, 2, TYPE_VOID},
    [NATIVE_TIME_STOP] = {TEXT("stop"), timer_stop_parameters, 1, 1, TYPE_VOID},
    [NATIVE_TIME_REPEAT] = {TEXT("repeat"), timer_repeat_parameters, 2, 2, TYPE_VOID},
    [NATIVE_GEOMETRY_POINT_RECT] = {TEXT("point_in_rect"), point_rect_parameters, 2, 2, TYPE_BOOL},
    [NATIVE_GEOMETRY_POINT_CIRCLE] = {TEXT("point_in_circle"), point_circle_parameters, 3, 3, TYPE_BOOL},
    [NATIVE_GEOMETRY_POINT_SEGMENT] = {TEXT("point_on_segment"), point_segment_parameters, 3, 3, TYPE_BOOL},
    [NATIVE_GEOMETRY_POINT_POLYGON] = {TEXT("point_in_polygon"), point_polygon_parameters, 2, 2, TYPE_BOOL},
    [NATIVE_GEOMETRY_RECT_RECT] = {TEXT("rects_intersect"), rect_rect_parameters, 2, 2, TYPE_BOOL},
    [NATIVE_GEOMETRY_CIRCLE_CIRCLE] = {TEXT("circles_intersect"), circle_circle_parameters, 4, 4, TYPE_BOOL},
    [NATIVE_GEOMETRY_CIRCLE_RECT] = {TEXT("circle_intersects_rect"), circle_rect_parameters, 3, 3, TYPE_BOOL},
    [NATIVE_GEOMETRY_SEGMENT_SEGMENT] = {TEXT("segments_intersect"), segment_segment_parameters, 4, 4, TYPE_BOOL},
    [NATIVE_GEOMETRY_POLYGON_POLYGON] = {TEXT("polygons_intersect"), polygon_polygon_parameters, 2, 2, TYPE_BOOL},
    [NATIVE_RANDOM_SEED] = {TEXT("seed"), seed_parameters, 1, 1, TYPE_VOID},
    [NATIVE_RANDOM_INT] = {TEXT("int"), random_int_parameters, 2, 2, TYPE_NUMBER},
    [NATIVE_RANDOM_FLOAT] = {TEXT("float"), random_float_parameters, 0, 2, TYPE_NUMBER},
    [NATIVE_RANDOM_CHOOSE] = {TEXT("choose"), array_parameters, 1, 1, TYPE_ANY},
    [NATIVE_RANDOM_SHUFFLE] = {TEXT("shuffle"), array_parameters, 1, 1, TYPE_VOID},
    [NATIVE_RANDOM_CREATE] = {TEXT("create"), seed_parameters, 0, 1, TYPE_RANDOM_GENERATOR},
    [NATIVE_NOISE_PERLIN] = {TEXT("perlin"), noise_parameters, 2, 3, TYPE_NUMBER},
    [NATIVE_NOISE_SIMPLEX] = {TEXT("simplex"), noise_parameters, 2, 3, TYPE_NUMBER},
    [NATIVE_NOISE_CELLULAR] = {TEXT("cellular"), noise_parameters, 2, 3, TYPE_NUMBER},
    [NATIVE_NOISE_VALUE] = {TEXT("value"), noise_parameters, 2, 3, TYPE_NUMBER},
    [NATIVE_NOISE_FRACTAL] = {TEXT("fractal"), fractal_parameters, 2, 7, TYPE_NUMBER},
    [NATIVE_EASE_LINEAR] = {TEXT("linear"), ease_parameters, 1, 1, TYPE_NUMBER},
    EASE_FAMILIES(EASE_FUNCTIONS),
    [NATIVE_PATH_NORMALIZE] = {TEXT("normalize"), path_parameters, 1, 1, TYPE_STRING},
    [NATIVE_PATH_JOIN] = {TEXT("join"), path_join_parameters, 2, 2, TYPE_STRING},
    [NATIVE_PATH_BASENAME] = {TEXT("basename"), path_parameters, 1, 1, TYPE_STRING},
    [NATIVE_PATH_DIRNAME] = {TEXT("dirname"), path_parameters, 1, 1, TYPE_STRING},
    [NATIVE_PATH_EXTENSION] = {TEXT("extension"), path_parameters, 1, 1, TYPE_STRING},
    [NATIVE_PATH_IS_ABSOLUTE] = {TEXT("is_absolute"), path_parameters, 1, 1, TYPE_BOOL},
    [NATIVE_PATH_RESOLVE] = {TEXT("resolve"), path_parameters, 1, 1, TYPE_STRING},
    [NATIVE_FS_OPEN] = {TEXT("open"), fs_open_parameters, 1, 2, TYPE_FILE},
    [NATIVE_FS_READ] = {TEXT("read"), fs_read_parameters, 1, 2, TYPE_ARRAY},
    [NATIVE_FS_WRITE] = {TEXT("write"), fs_write_parameters, 2, 2, TYPE_NUMBER},
    [NATIVE_FS_SEEK] = {TEXT("seek"), fs_seek_parameters, 2, 3, TYPE_VOID},
    [NATIVE_FS_TELL] = {TEXT("tell"), fs_handle_parameters, 1, 1, TYPE_NUMBER},
    [NATIVE_FS_FLUSH] = {TEXT("flush"), fs_handle_parameters, 1, 1, TYPE_VOID},
    [NATIVE_FS_READ_TEXT] = {TEXT("read_text"), path_parameters, 1, 1, TYPE_STRING},
    [NATIVE_FS_WRITE_TEXT] = {TEXT("write_text"), fs_text_parameters, 2, 2, TYPE_VOID},
    [NATIVE_FS_APPEND_TEXT] = {TEXT("append_text"), fs_text_parameters, 2, 2, TYPE_VOID},
    [NATIVE_FS_READ_BYTES] = {TEXT("read_bytes"), path_parameters, 1, 1, TYPE_ARRAY},
    [NATIVE_FS_WRITE_BYTES] = {TEXT("write_bytes"), fs_bytes_parameters, 2, 2, TYPE_VOID},
    [NATIVE_FS_APPEND_BYTES] = {TEXT("append_bytes"), fs_bytes_parameters, 2, 2, TYPE_VOID},
    [NATIVE_FS_EXISTS] = {TEXT("exists"), path_parameters, 1, 1, TYPE_BOOL},
    [NATIVE_FS_LIST] = {TEXT("list"), path_parameters, 1, 1, TYPE_ARRAY},
    [NATIVE_FS_MKDIR] = {TEXT("mkdir"), fs_mkdir_parameters, 1, 2, TYPE_VOID},
    [NATIVE_FS_REMOVE] = {TEXT("remove"), path_parameters, 1, 1, TYPE_VOID},
    [NATIVE_FS_COPY] = {TEXT("copy"), fs_transfer_parameters, 2, 2, TYPE_VOID},
    [NATIVE_FS_MOVE] = {TEXT("move"), fs_transfer_parameters, 2, 2, TYPE_VOID},
    [NATIVE_FS_INFO] = {TEXT("info"), path_parameters, 1, 1, TYPE_ANY},
    [NATIVE_FS_USERDATA] = {TEXT("userdata"), fs_userdata_parameters, 1, 1, TYPE_STRING},
    [NATIVE_BINARY_CREATE] = {TEXT("create"), binary_create_parameters, 0, 1, TYPE_ARRAY},
    BINARY_PRIMITIVE("u8", U8, integer), BINARY_PRIMITIVE("u16", U16, integer),
    BINARY_PRIMITIVE("u32", U32, integer), BINARY_PRIMITIVE("u64", U64, integer),
    BINARY_PRIMITIVE("i8", I8, integer), BINARY_PRIMITIVE("i16", I16, integer),
    BINARY_PRIMITIVE("i32", I32, integer), BINARY_PRIMITIVE("i64", I64, integer),
    BINARY_PRIMITIVE("f32", F32, float), BINARY_PRIMITIVE("f64", F64, float),
    [NATIVE_BINARY_ENCODE] = {TEXT("encode"), binary_encode_parameters, 1, 2, TYPE_ARRAY},
    [NATIVE_BINARY_DECODE] = {TEXT("decode"), binary_decode_parameters, 1, 1, TYPE_ANY},
    [NATIVE_BINARY_SAVE] = {TEXT("save"), binary_save_parameters, 2, 3, TYPE_VOID},
    [NATIVE_BINARY_LOAD] = {TEXT("load"), path_parameters, 1, 1, TYPE_ANY},
    [NATIVE_BINARY_CHECKED] = {TEXT("checked"), binary_create_parameters, 0, 1, TYPE_CHECKED_BINARY},
    [NATIVE_BINARY_LOAD_CHECKED] = {TEXT("load_checked"), path_parameters, 1, 1, TYPE_CHECKED_BINARY},
    [NATIVE_CHECKED_READ_BYTES] = {TEXT("read_bytes"), checked_offset_parameters, 1, 1, TYPE_ARRAY},
    [NATIVE_CHECKED_READ_TEXT] = {TEXT("read_text"), checked_offset_parameters, 1, 1, TYPE_STRING},
    [NATIVE_CHECKED_WRITE_BYTES] = {TEXT("write_bytes"), checked_bytes_parameters, 2, 2, TYPE_VOID},
    [NATIVE_CHECKED_WRITE_TEXT] = {TEXT("write_text"), checked_text_parameters, 2, 2, TYPE_VOID},
    [NATIVE_CHECKED_SIZE] = {TEXT("size"), NULL, 0, 0, TYPE_INT},
    [NATIVE_CHECKED_FIELD] = {TEXT("field"), checked_offset_parameters, 1, 1, TYPE_ANY},
    [NATIVE_CHECKED_LAYOUT] = {TEXT("layout"), NULL, 0, 0, TYPE_ARRAY},
    [NATIVE_CHECKED_MATCHES_LAYOUT] = {TEXT("matches_layout"), checked_compare_parameters, 1, 4, TYPE_BOOL},
    [NATIVE_CHECKED_RAW] = {TEXT("raw"), NULL, 0, 0, TYPE_ARRAY},
    [NATIVE_CHECKED_SAVE] = {TEXT("save"), checked_save_parameters, 1, 3, TYPE_VOID},
    [NATIVE_SPATIAL_CREATE] = {TEXT("create"), NULL, 0, 0, TYPE_SPATIAL_INDEX},
    [NATIVE_SPATIAL_INSERT] = {TEXT("insert"), spatial_entry_parameters, 3, 3, TYPE_BOOL},
    [NATIVE_SPATIAL_UPDATE] = {TEXT("update"), spatial_entry_parameters, 3, 3, TYPE_BOOL},
    [NATIVE_SPATIAL_REMOVE] = {TEXT("remove"), spatial_entry_parameters, 2, 2, TYPE_BOOL},
    [NATIVE_SPATIAL_QUERY] = {TEXT("query"), spatial_query_parameters, 2, 2, TYPE_ARRAY},
    [NATIVE_JSON_PARSE] = {TEXT("parse"), json_parse_parameters, 1, 1, TYPE_ANY},
    [NATIVE_JSON_ENCODE] = {TEXT("encode"), count_parameters, 1, 1, TYPE_STRING},
    [NATIVE_COMPRESS_ENCODE] = {TEXT("encode"), compress_encode_parameters, 1, 3, TYPE_ARRAY},
    [NATIVE_COMPRESS_DECODE] = {TEXT("decode"), compress_decode_parameters, 1, 3, TYPE_ARRAY},
    [NATIVE_ARCHIVE_CREATE] = {TEXT("create"), archive_create_parameters, 1, 4, TYPE_ARCHIVE},
    [NATIVE_ARCHIVE_OPEN] = {TEXT("open"), archive_open_parameters, 1, 2, TYPE_ARCHIVE},
    [NATIVE_ARCHIVE_ADD] = {TEXT("add"), archive_add_parameters, 3, 3, TYPE_VOID},
    [NATIVE_ARCHIVE_ADD_FILE] = {TEXT("add_file"), archive_add_file_parameters, 3, 3, TYPE_VOID},
    [NATIVE_ARCHIVE_FINISH] = {TEXT("finish"), archive_handle_parameters, 1, 1, TYPE_VOID},
    [NATIVE_ARCHIVE_LIST] = {TEXT("list"), archive_handle_parameters, 1, 1, TYPE_ARRAY},
    [NATIVE_ARCHIVE_INFO] = {TEXT("info"), archive_entry_parameters, 2, 2, TYPE_ANY},
    [NATIVE_ARCHIVE_READ] = {TEXT("read"), archive_read_parameters, 2, 4, TYPE_ARRAY},
    [NATIVE_ARCHIVE_STREAM] = {TEXT("stream"), archive_entry_parameters, 2, 2, TYPE_FILE},
    [NATIVE_ARCHIVE_MOUNT] = {TEXT("mount"), archive_mount_parameters, 2, 3, TYPE_NUMBER},
    [NATIVE_ARCHIVE_UNMOUNT] = {TEXT("unmount"), archive_unmount_parameters, 1, 1, TYPE_VOID},
    [NATIVE_DATE_NOW] = {TEXT("now"), date_now_parameters, 0, 1, TYPE_DATE},
    [NATIVE_DATE_FROM_TIMESTAMP] = {TEXT("from_timestamp"), date_from_timestamp_parameters, 1, 2, TYPE_DATE},
    [NATIVE_DATE_TIMESTAMP] = {TEXT("timestamp"), date_value_parameters, 1, 1, TYPE_NUMBER},
    [NATIVE_DATE_CREATE] = {TEXT("create"), date_create_parameters, 3, 7, TYPE_DATE},
    [NATIVE_DATE_PARSE] = {TEXT("parse"), date_parse_parameters, 1, 3, TYPE_DATE},
    [NATIVE_DATE_FORMAT] = {TEXT("format"), date_format_parameters, 1, 2, TYPE_STRING},
    [NATIVE_DATE_TIMEZONE] = {TEXT("timezone"), date_zone_parameters, 2, 2, TYPE_DATE},
    [NATIVE_DATE_ADD] = {TEXT("add"), date_add_parameters, 1, 5, TYPE_DATE},
    [NATIVE_DATE_DIFF] = {TEXT("diff"), date_diff_parameters, 2, 2, TYPE_NUMBER},
    [NATIVE_DATE_LEAP] = {TEXT("is_leap_year"), date_year_parameters, 1, 1, TYPE_BOOL},
    [NATIVE_DATE_MONTH_DAYS] = {TEXT("days_in_month"), date_month_parameters, 2, 2, TYPE_NUMBER},
    [NATIVE_SYSTEM_PLATFORM] = {TEXT("platform"), NULL, 0, 0, TYPE_PLATFORM_ID},
    [NATIVE_SYSTEM_ARCH] = {TEXT("architecture"), NULL, 0, 0, TYPE_ARCHITECTURE_ID},
    [NATIVE_SYSTEM_CPU] = {TEXT("cpu_count"), NULL, 0, 0, TYPE_NUMBER},
    [NATIVE_SYSTEM_MEMORY] = {TEXT("memory"), NULL, 0, 0, TYPE_DICT},
    [NATIVE_SYSTEM_LANGUAGE] = {TEXT("language"), NULL, 0, 0, TYPE_STRING},
    [NATIVE_SYSTEM_ARGUMENTS] = {TEXT("arguments"), NULL, 0, 0, TYPE_ARRAY},
    [NATIVE_SYSTEM_BATTERY] = {TEXT("battery"), NULL, 0, 0, TYPE_ANY},
    [NATIVE_SYSTEM_GET_CLIPBOARD] = {TEXT("get_clipboard"), NULL, 0, 0, TYPE_ANY},
    [NATIVE_SYSTEM_SET_CLIPBOARD] = {TEXT("set_clipboard"), clipboard_parameters, 1, 1, TYPE_VOID},
    [NATIVE_SYSTEM_OPEN_URL] = {TEXT("open_url"), url_parameters, 1, 1, TYPE_VOID},
    [NATIVE_SYSTEM_OPEN_FOLDER] = {TEXT("open_folder"), path_parameters, 1, 1, TYPE_VOID},
    [NATIVE_SYSTEM_EXIT] = {TEXT("exit"), exit_parameters, 0, 1, TYPE_VOID},
    [NATIVE_SYSTEM_NOTIFY] = {TEXT("notify"), notify_parameters, 0, 1, TYPE_VOID},
    [NATIVE_SYSTEM_SCREENSHOT] = {TEXT("screenshot"), NULL, 0, 0, TYPE_IMAGE},
    [NATIVE_SYSTEM_OPEN_FILE] = {TEXT("open_file"), file_dialog_parameters, 0, 4, TYPE_ANY},
    [NATIVE_SYSTEM_SAVE_FILE] = {TEXT("save_file"), file_dialog_parameters, 0, 4, TYPE_ANY},
    [NATIVE_SYSTEM_OPEN_FOLDER_DIALOG] = {TEXT("choose_folder"), folder_dialog_parameters, 0, 2, TYPE_ANY},
    [NATIVE_SYSTEM_MESSAGE] = {TEXT("message"), message_dialog_parameters, 1, 2, TYPE_ANY},
    [NATIVE_SYSTEM_CONFIRM] = {TEXT("confirm"), message_dialog_parameters, 1, 2, TYPE_ANY},
    [NATIVE_SYSTEM_HAS_FEATURE] = {TEXT("has_feature"), feature_parameters, 1, 1, TYPE_BOOL},
    [NATIVE_SYSTEM_FEATURES] = {TEXT("features"), NULL, 0, 0, TYPE_ARRAY},
    [NATIVE_WINDOW_CREATE] = {TEXT("create"), window_create_parameters, 2, 11, TYPE_VOID},
    [NATIVE_V3_WINDOW_CREATE] = {TEXT("create"), window_create_parameters, 2, 11, TYPE_VOID},
    [NATIVE_WINDOW_CLOSE] = {TEXT("close"), NULL, 0, 0, TYPE_VOID},
    [NATIVE_WINDOW_IS_OPEN] = {TEXT("is_open"), NULL, 0, 0, TYPE_BOOL},
    [NATIVE_WINDOW_POLL] = {TEXT("poll"), NULL, 0, 0, TYPE_BOOL},
    [NATIVE_WINDOW_PRESENT] = {TEXT("present"), NULL, 0, 0, TYPE_VOID},
    [NATIVE_WINDOW_SIZE] = {TEXT("size"), NULL, 0, 0, TYPE_VEC2},
    [NATIVE_WINDOW_PIXEL_SIZE] = {TEXT("pixel_size"), NULL, 0, 0, TYPE_VEC2},
    [NATIVE_WINDOW_LOGICAL_SIZE] = {TEXT("logical_size"), NULL, 0, 0, TYPE_VEC2},
    [NATIVE_WINDOW_VIEWPORT] = {TEXT("viewport"), NULL, 0, 0, TYPE_RECT},
    [NATIVE_WINDOW_SET_VIEWPORT] = {TEXT("set_viewport"), window_viewport_parameters, 2, 4, TYPE_VOID},
    [NATIVE_V3_WINDOW_SET_VIEWPORT] = {TEXT("set_viewport"), window_viewport_parameters, 2, 4, TYPE_VOID},
    [NATIVE_DICT_KEYS] = {TEXT("keys"), NULL, 0, 0, TYPE_ARRAY},
    [NATIVE_DICT_VALUES] = {TEXT("values"), NULL, 0, 0, TYPE_ARRAY},
    [NATIVE_DICT_CONTAINS] = {TEXT("contains"), dict_contains_parameters, 1, 1, TYPE_BOOL},
    [NATIVE_ENUM_NAME] = {TEXT("name"), NULL, 0, 0, TYPE_STRING},
    [NATIVE_ENUM_NAMES] = {TEXT("names"), NULL, 0, 0, TYPE_ARRAY},
    [NATIVE_ENUM_VALUES] = {TEXT("values"), NULL, 0, 0, TYPE_ARRAY},
    [NATIVE_ENUM_CONTAINS] = {TEXT("contains"), enum_contains_parameters, 1, 1, TYPE_BOOL},
    [NATIVE_VEC2_LENGTH_SQUARED] = {TEXT("length_squared"), NULL, 0, 0, TYPE_NUMBER},
    [NATIVE_VEC2_DISTANCE] = {TEXT("distance"), vector_other_parameters + 1, 1, 1, TYPE_NUMBER},
    [NATIVE_VEC2_DISTANCE_SQUARED] = {TEXT("distance_squared"), vector_other_parameters + 1, 1, 1, TYPE_NUMBER},
    [NATIVE_VEC2_DIRECTION_TO] = {TEXT("direction_to"), vector_other_parameters + 1, 1, 1, TYPE_VEC2},
    [NATIVE_VEC2_ANGLE_TO] = {TEXT("angle_to"), vector_other_parameters + 1, 1, 1, TYPE_NUMBER},
    [NATIVE_VEC2_LERP] = {TEXT("lerp"), vector_lerp_parameters + 1, 2, 2, TYPE_VEC2},
    [NATIVE_VEC2_MOVE_TOWARD] = {TEXT("move_toward"), vector_move_parameters + 1, 2, 2, TYPE_VEC2},
    [NATIVE_VEC2_CROSS] = {TEXT("cross"), vector_other_parameters + 1, 1, 1, TYPE_NUMBER},
    [NATIVE_VEC2_REFLECT] = {TEXT("reflect"), vector_normal_parameters + 1, 1, 1, TYPE_VEC2},
    [NATIVE_RECT_CENTER] = {TEXT("center"), NULL, 0, 0, TYPE_VEC2},
    [NATIVE_RECT_CONTAINS] = {TEXT("contains"), rect_point_parameters + 1, 1, 1, TYPE_BOOL},
    [NATIVE_RECT_INTERSECTS] = {TEXT("intersects"), rect_other_parameters + 1, 1, 1, TYPE_BOOL},
    [NATIVE_RECT_INTERSECTION] = {TEXT("intersection"), rect_other_parameters + 1, 1, 1, TYPE_ANY},
    [NATIVE_RECT_MERGE] = {TEXT("merge"), rect_other_parameters + 1, 1, 1, TYPE_RECT},
    [NATIVE_RECT_GROW] = {TEXT("grow"), rect_amount + 1, 1, 1, TYPE_RECT},
    [NATIVE_COLOR_LERP] = {TEXT("lerp"), color_lerp_parameters + 1, 2, 2, TYPE_COLOR},
    [NATIVE_COLOR_TO_HSV] = {TEXT("to_hsv"), NULL, 0, 0, TYPE_DICT},
    [NATIVE_COLOR_LIGHTEN] = {TEXT("lighten"), color_amount + 1, 1, 1, TYPE_COLOR},
    [NATIVE_COLOR_DARKEN] = {TEXT("darken"), color_amount + 1, 1, 1, TYPE_COLOR},
    [NATIVE_COLOR_FROM_HSV] = {TEXT("from_hsv"), color_hsv_parameters, 3, 4, TYPE_COLOR},
    [NATIVE_STRING_EQUALS] = {TEXT("equals"), string_equals_parameters, 1, 2, TYPE_BOOL},
    [NATIVE_TEXT_UPPER] = {TEXT("upper"), text_case_parameters, 1, 1, TYPE_STRING},
    [NATIVE_TEXT_LOWER] = {TEXT("lower"), text_case_parameters, 1, 1, TYPE_STRING},
    [NATIVE_TEXT_TRIM] = {TEXT("trim"), text_case_parameters, 1, 1, TYPE_STRING},
    [NATIVE_TEXT_SPLIT] = {TEXT("split"), text_split_parameters, 2, 2, TYPE_ARRAY},
    [NATIVE_TEXT_JOIN] = {TEXT("join"), text_join_parameters, 2, 2, TYPE_STRING},
    [NATIVE_TEXT_REPLACE] = {TEXT("replace"), text_replace_parameters, 3, 3, TYPE_STRING},
    [NATIVE_TEXT_STARTS_WITH] = {TEXT("starts_with"), text_prefix_parameters, 2, 2, TYPE_BOOL},
    [NATIVE_TEXT_ENDS_WITH] = {TEXT("ends_with"), text_suffix_parameters, 2, 2, TYPE_BOOL},
    [NATIVE_TEXT_SUBSTRING] = {TEXT("substring"), text_substring_parameters, 3, 3, TYPE_STRING},
    [NATIVE_TEXT_REPEAT] = {TEXT("repeat"), text_repeat_parameters, 2, 2, TYPE_STRING},
    [NATIVE_TEXT_PAD_LEFT] = {TEXT("pad_left"), text_pad_parameters, 2, 3, TYPE_STRING},
    [NATIVE_TEXT_PAD_RIGHT] = {TEXT("pad_right"), text_pad_parameters, 2, 3, TYPE_STRING},
    [NATIVE_ARRAY_REVERSE] = {TEXT("reverse"), NULL, 0, 0, TYPE_VOID},
    [NATIVE_ARRAY_CONTAINS] = {TEXT("contains"), array_contains_parameters, 1, 1, TYPE_BOOL},
    [NATIVE_ARRAY_SLICE] = {TEXT("slice"), array_slice_parameters, 2, 2, TYPE_ARRAY},
    [NATIVE_ARRAY_RESIZE] = {TEXT("resize"), array_resize_parameters, 1, 1, TYPE_VOID},
    [NATIVE_ARRAY_SORT] = {TEXT("sort"), array_sort_parameters, 0, 1, TYPE_VOID},
    [NATIVE_WINDOW_TO_LOGICAL] = {TEXT("to_logical"), window_position_parameters, 1, 1, TYPE_VEC2},
    [NATIVE_WINDOW_TO_PIXELS] = {TEXT("to_pixels"), window_position_parameters, 1, 1, TYPE_VEC2},
    [NATIVE_WINDOW_CONTAINS] = {TEXT("contains"), window_position_parameters, 1, 1, TYPE_BOOL},
    [NATIVE_WINDOW_RESIZE] = {TEXT("resize"), window_size_parameters, 2, 2, TYPE_VOID},
    [NATIVE_WINDOW_SET_TITLE] = {TEXT("set_title"), window_title_parameters, 1, 1, TYPE_VOID},
    [NATIVE_WINDOW_SET_FULLSCREEN] = {TEXT("set_fullscreen"), window_toggle_parameters, 1, 1, TYPE_BOOL},
    [NATIVE_WINDOW_SET_BORDERLESS] = {TEXT("set_borderless"), window_toggle_parameters, 1, 1, TYPE_BOOL},
    [NATIVE_WINDOW_SET_VSYNC] = {TEXT("set_vsync"), window_toggle_parameters, 1, 1, TYPE_BOOL},
    [NATIVE_WINDOW_SET_MINIMUM_SIZE] = {TEXT("set_minimum_size"), window_size_parameters, 2, 2, TYPE_VOID},
    [NATIVE_WINDOW_SET_MAXIMUM_SIZE] = {TEXT("set_maximum_size"), window_size_parameters, 2, 2, TYPE_VOID},
    [NATIVE_WINDOW_MONITOR] = {TEXT("monitor"), NULL, 0, 0, TYPE_ANY},
    [NATIVE_WINDOW_SET_MONITOR] = {TEXT("set_monitor"), monitor_id_parameters, 1, 1, TYPE_BOOL},
    [NATIVE_WINDOW_MOUSE] = {TEXT("mouse"), NULL, 0, 0, TYPE_VEC2},
    [NATIVE_WINDOW_SET_LETTERBOX] = {TEXT("set_letterbox"), draw_clear_parameters, 1, 1, TYPE_VOID},
    [NATIVE_WINDOW_SET_FPS_CAP] = {TEXT("set_fps_cap"), window_fps_parameters, 1, 1, TYPE_VOID},
    [NATIVE_WINDOW_SET_ICON] = {TEXT("set_icon"), image_object_parameters, 1, 1, TYPE_BOOL},
    [NATIVE_WINDOW_FOCUSED] = {TEXT("is_focused"), NULL, 0, 0, TYPE_BOOL},
    [NATIVE_WINDOW_POSITION] = {TEXT("position"), NULL, 0, 0, TYPE_ANY},
    [NATIVE_WINDOW_SET_POSITION] = {TEXT("set_position"), window_position_parameters, 1, 1, TYPE_BOOL},
    [NATIVE_WINDOW_MINIMIZE] = {TEXT("minimize"), NULL, 0, 0, TYPE_BOOL},
    [NATIVE_WINDOW_MAXIMIZE] = {TEXT("maximize"), NULL, 0, 0, TYPE_BOOL},
    [NATIVE_WINDOW_RESTORE] = {TEXT("restore"), NULL, 0, 0, TYPE_BOOL},
    [NATIVE_WINDOW_MINIMIZED] = {TEXT("is_minimized"), NULL, 0, 0, TYPE_BOOL},
    [NATIVE_WINDOW_MAXIMIZED] = {TEXT("is_maximized"), NULL, 0, 0, TYPE_BOOL},
    [NATIVE_WINDOW_GET_MODE] = {TEXT("get_mode"), NULL, 0, 0, TYPE_ANY},
    [NATIVE_WINDOW_SET_MODE] = {TEXT("set_mode"), window_mode_parameters, 1, 5, TYPE_BOOL},
    [NATIVE_WINDOW_DEFER_CLOSE] = {TEXT("defer_close"), window_toggle_parameters, 1, 1, TYPE_BOOL},
    [NATIVE_WINDOW_EVENTS] = {TEXT("events"), NULL, 0, 0, TYPE_ARRAY},
    [NATIVE_WINDOW_GET_FILTER] = {TEXT("get_filter"), NULL, 0, 0, TYPE_ANY},
    [NATIVE_WINDOW_SET_FILTER] = {TEXT("set_filter"), window_filter_parameters, 1, 1, TYPE_BOOL},
    [NATIVE_WINDOW_GET_SCALE] = {TEXT("get_scale"), NULL, 0, 0, TYPE_ANY},
    [NATIVE_WINDOW_VIEWPORT_SCALE] = {TEXT("viewport_scale"), NULL, 0, 0, TYPE_ANY},
    [NATIVE_WINDOW_GET_VSYNC] = {TEXT("get_vsync"), NULL, 0, 0, TYPE_ANY},
    [NATIVE_WINDOW_GET_FPS_CAP] = {TEXT("get_fps_cap"), NULL, 0, 0, TYPE_ANY},
    [NATIVE_DRAW_CLEAR] = {TEXT("clear"), draw_clear_parameters, 1, 1, TYPE_VOID},
    [NATIVE_DRAW_PIXEL] = {TEXT("pixel"), draw_pixel_parameters, 2, 2, TYPE_VOID},
    [NATIVE_DRAW_LINE] = {TEXT("line"), draw_line_parameters, 3, 4, TYPE_VOID},
    [NATIVE_DRAW_RECT] = {TEXT("rect"), draw_rect_parameters, 2, 4, TYPE_VOID},
    [NATIVE_DRAW_TRIANGLE] = {TEXT("triangle"), draw_triangle_parameters, 4, 6, TYPE_VOID},
    [NATIVE_DRAW_CIRCLE] = {TEXT("circle"), draw_circle_parameters, 3, 5, TYPE_VOID},
    [NATIVE_DRAW_BLIT] = {TEXT("blit"), draw_blit_parameters, 2, 8, TYPE_VOID},
    [NATIVE_DRAW_TARGET] = {TEXT("target"), draw_target_parameters, 1, 1, TYPE_VOID},
    [NATIVE_DRAW_CAMERA] = {TEXT("camera"), draw_camera_parameters, 1, 1, TYPE_VOID},
    [NATIVE_DRAW_TEXT] = {TEXT("text"), draw_text_parameters, 2, 16, TYPE_VOID},
    [NATIVE_IMAGE_CREATE] = {TEXT("create"), image_create_parameters, 2, 3, TYPE_IMAGE},
    [NATIVE_IMAGE_LOAD] = {TEXT("load"), path_parameters, 1, 1, TYPE_IMAGE},
    [NATIVE_IMAGE_DECODE] = {TEXT("decode"), image_decode_parameters, 1, 1, TYPE_IMAGE},
    [NATIVE_IMAGE_FROM_PIXELS] = {TEXT("from_pixels"), image_from_pixels_parameters, 3, 3, TYPE_IMAGE},
    [NATIVE_IMAGE_SAVE] = {TEXT("save"), image_save_parameters, 2, 4, TYPE_VOID},
    [NATIVE_IMAGE_ENCODE] = {TEXT("encode"), image_encode_parameters, 2, 4, TYPE_ARRAY},
    [NATIVE_IMAGE_COPY] = {TEXT("copy"), image_object_parameters, 1, 1, TYPE_IMAGE},
    [NATIVE_IMAGE_SIZE] = {TEXT("size"), image_object_parameters, 1, 1, TYPE_VEC2},
    [NATIVE_IMAGE_PIXELS] = {TEXT("pixels"), image_object_parameters, 1, 1, TYPE_ARRAY},
    [NATIVE_IMAGE_GET_PIXEL] = {TEXT("get_pixel"), image_pixel_parameters, 3, 3, TYPE_COLOR},
    [NATIVE_IMAGE_SET_PIXEL] = {TEXT("set_pixel"), image_pixel_parameters, 4, 4, TYPE_VOID},
    [NATIVE_IMAGE_FILL] = {TEXT("fill"), image_fill_parameters, 2, 2, TYPE_VOID},
    [NATIVE_IMAGE_FLOOD_FILL] = {TEXT("flood_fill"), image_pixel_parameters, 4, 4, TYPE_INT},
    [NATIVE_IMAGE_REPLACE_COLOR] = {TEXT("replace_color"), image_replace_parameters, 3, 3, TYPE_INT},
    [NATIVE_IMAGE_SLICE] = {TEXT("slice"), image_rectangle_parameters, 5, 5, TYPE_IMAGE},
    [NATIVE_IMAGE_CROP] = {TEXT("crop"), image_rectangle_parameters, 5, 5, TYPE_IMAGE},
    [NATIVE_IMAGE_RESIZE] = {TEXT("resize"), image_resize_parameters, 3, 4, TYPE_IMAGE},
    [NATIVE_IMAGE_ROTATE] = {TEXT("rotate"), image_rotate_parameters, 2, 3, TYPE_IMAGE},
    [NATIVE_IMAGE_FLIP] = {TEXT("flip"), image_flip_parameters, 1, 3, TYPE_IMAGE},
    [NATIVE_IMAGE_PALETTE] = {TEXT("palette"), image_palette_parameters, 1, 2, TYPE_ARRAY},
    [NATIVE_CANVAS_CREATE] = {TEXT("create"), canvas_create_parameters, 2, 3, TYPE_CANVAS},
    [NATIVE_CANVAS_SIZE] = {TEXT("size"), canvas_object_parameters, 1, 1, TYPE_VEC2},
    [NATIVE_CANVAS_RESIZE] = {TEXT("resize"), canvas_resize_parameters, 3, 3, TYPE_VOID},
    [NATIVE_CANVAS_SET_FILTER] = {TEXT("set_filter"), canvas_filter_parameters, 2, 2, TYPE_VOID},
    [NATIVE_CANVAS_TO_IMAGE] = {TEXT("to_image"), canvas_object_parameters, 1, 1, TYPE_IMAGE},
    [NATIVE_CAMERA_CREATE] = {TEXT("create"), camera_create_parameters, 0, 6, TYPE_CAMERA},
    [NATIVE_CAMERA_POSITION] = {TEXT("position"), camera_object_parameters, 1, 1, TYPE_VEC2},
    [NATIVE_CAMERA_OFFSET] = {TEXT("offset"), camera_object_parameters, 1, 1, TYPE_VEC2},
    [NATIVE_CAMERA_ZOOM] = {TEXT("zoom"), camera_object_parameters, 1, 1, TYPE_FLOAT},
    [NATIVE_CAMERA_ROTATION] = {TEXT("rotation"), camera_object_parameters, 1, 1, TYPE_FLOAT},
    [NATIVE_CAMERA_SET_POSITION] = {TEXT("set_position"), camera_position_parameters, 2, 2, TYPE_VOID},
    [NATIVE_CAMERA_SET_OFFSET] = {TEXT("set_offset"), camera_offset_parameters, 2, 2, TYPE_VOID},
    [NATIVE_CAMERA_SET_ZOOM] = {TEXT("set_zoom"), camera_zoom_parameters, 2, 2, TYPE_VOID},
    [NATIVE_CAMERA_SET_ROTATION] = {TEXT("set_rotation"), camera_rotation_parameters, 2, 2, TYPE_VOID},
    [NATIVE_CAMERA_SET_BOUNDS] = {TEXT("set_bounds"), camera_bounds_parameters, 1, 2, TYPE_VOID},
    [NATIVE_CAMERA_SET_SMOOTHING] = {TEXT("set_smoothing"), camera_smoothing_parameters, 2, 2, TYPE_VOID},
    [NATIVE_CAMERA_SET_PIXEL_SNAP] = {TEXT("set_pixel_snap"), camera_snap_parameters, 2, 2, TYPE_VOID},
    [NATIVE_CAMERA_FOLLOW] = {TEXT("follow"), camera_position_parameters, 2, 2, TYPE_VOID},
    [NATIVE_CAMERA_SHAKE] = {TEXT("shake"), camera_shake_parameters, 3, 4, TYPE_VOID},
    [NATIVE_CAMERA_UPDATE] = {TEXT("update"), camera_update_parameters, 2, 2, TYPE_VOID},
    [NATIVE_CAMERA_WORLD_TO_SCREEN] = {TEXT("world_to_screen"), camera_map_parameters, 2, 3, TYPE_VEC2},
    [NATIVE_CAMERA_SCREEN_TO_WORLD] = {TEXT("screen_to_world"), camera_map_parameters, 2, 3, TYPE_VEC2},
    [NATIVE_CAMERA_MOUSE] = {TEXT("mouse"), camera_object_parameters, 1, 1, TYPE_VEC2},
    [NATIVE_FONT_DEFAULT] = {TEXT("default"), NULL, 0, 0, TYPE_FONT},
    [NATIVE_FONT_LOAD] = {TEXT("load"), font_load_parameters, 1, 2, TYPE_FONT},
    [NATIVE_LEGACY_FONT_CREATE] = {TEXT("create"), font_create_parameters, 2, 5, TYPE_FONT},
    [NATIVE_LEGACY_FONT_FROM_IMAGE] = {TEXT("from_image"), font_image_parameters, 2, 5, TYPE_FONT},
    [NATIVE_FONT_CREATE] = {TEXT("create"), font_create_parameters, 2, 4, TYPE_FONT},
    [NATIVE_FONT_FROM_IMAGE] = {TEXT("from_image"), font_image_parameters, 2, 4, TYPE_FONT},
    [NATIVE_FONT_COPY] = {TEXT("copy"), font_object_parameters, 1, 1, TYPE_FONT},
    [NATIVE_FONT_ADD_FALLBACK] = {TEXT("add_fallback"), font_fallback_parameters, 2, 2, TYPE_VOID},
    [NATIVE_FONT_MEASURE] = {TEXT("measure"), font_measure_parameters, 1, 8, TYPE_VEC2},
    [NATIVE_FONT_HAS_GLYPH] = {TEXT("has_glyph"), font_glyph_parameters, 2, 2, TYPE_BOOL},
    [NATIVE_FONT_TEXTURE_CELLS] = {TEXT("texture_cells"), font_cells_parameters, 1, 1, TYPE_ARRAY},
    [NATIVE_FONT_METRICS] = {TEXT("metrics"), font_metrics_parameters, 1, 2, TYPE_DICT},
    [NATIVE_BLIT_PUSH_RECT] = {TEXT("push_rect"), clip_rect_parameters, 1, 3, TYPE_VOID},
    [NATIVE_BLIT_PUSH_CIRCLE] = {TEXT("push_circle"), clip_circle_parameters, 2, 4, TYPE_VOID},
    [NATIVE_BLIT_PUSH_POLYGON] = {TEXT("push_polygon"), clip_polygon_parameters, 1, 3, TYPE_VOID},
    [NATIVE_BLIT_PUSH_MASK] = {TEXT("push_mask"), clip_mask_parameters, 2, 9, TYPE_VOID},
    [NATIVE_BLIT_POP_CLIP] = {TEXT("pop_clip"), NULL, 0, 0, TYPE_VOID},
    [NATIVE_BLIT_CLEAR_CLIPS] = {TEXT("clear_clips"), NULL, 0, 0, TYPE_VOID},
    [NATIVE_BLIT_PALETTE] = {TEXT("palette"), image_palette_parameters, 1, 2, TYPE_ARRAY},
    [NATIVE_BLIT_PALETTE_REPLACE] = {TEXT("palette_replace"), image_replace_parameters, 3, 3, TYPE_IMAGE},
    [NATIVE_BLIT_PALETTE_SWAP] = {TEXT("palette_swap"), palette_swap_parameters, 3, 3, TYPE_IMAGE},
    [NATIVE_BLIT_PALETTE_CYCLE] = {TEXT("palette_cycle"), palette_cycle_parameters, 2, 3, TYPE_IMAGE},
    [NATIVE_BLIT_PALETTE_LERP] = {TEXT("palette_lerp"), palette_lerp_parameters, 3, 3, TYPE_ARRAY},
    [NATIVE_BLIT_QUANTIZE] = {TEXT("quantize"), palette_quantize_parameters, 2, 3, TYPE_IMAGE},
    [NATIVE_BLIT_BLEND] = {TEXT("blend"), blend_parameters, 1, 1, TYPE_VOID},
    [NATIVE_BLIT_GRADIENT] = {TEXT("gradient"), gradient_parameters, 3, 5, TYPE_VOID},
    [NATIVE_BLIT_REPEAT] = {TEXT("repeat"), repeat_texture_parameters, 2, 5, TYPE_VOID},
    [NATIVE_BLIT_NINEPATCH] = {TEXT("ninepatch"), ninepatch_parameters, 6, 7, TYPE_VOID},
    [NATIVE_BLIT_WAVE] = {TEXT("wave"), wave_parameters, 4, 6, TYPE_VOID},
    [NATIVE_BLIT_DISTORT] = {TEXT("distort"), distort_parameters, 3, 4, TYPE_VOID},
    [NATIVE_BLIT_DISPLACE] = {TEXT("displace"), displace_parameters, 4, 6, TYPE_VOID},
    [NATIVE_BLIT_MODE7] = {TEXT("mode7"), mode7_parameters, 4, 8, TYPE_VOID},
    [NATIVE_BLIT_QUAD] = {TEXT("quad"), quad_texture_parameters, 2, 4, TYPE_VOID},
    [NATIVE_BLIT_PERSPECTIVE] = {TEXT("perspective"), quad_texture_parameters, 2, 4, TYPE_VOID},
    [NATIVE_BLIT_MESH] = {TEXT("mesh"), mesh_texture_parameters, 3, 5, TYPE_VOID},
    [NATIVE_BLIT_PIXELATE] = {TEXT("pixelate"), pixelate_parameters, 2, 4, TYPE_VOID},
    [NATIVE_BLIT_DISSOLVE] = {TEXT("dissolve"), dissolve_parameters, 3, 6, TYPE_VOID},
    [NATIVE_BLIT_DITHER] = {TEXT("dither"), dither_parameters, 2, 4, TYPE_VOID},
    [NATIVE_BLIT_BRIGHTNESS] = {TEXT("brightness"), tone_parameters, 3, 3, TYPE_VOID},
    [NATIVE_BLIT_CONTRAST] = {TEXT("contrast"), tone_parameters, 3, 3, TYPE_VOID},
    [NATIVE_BLIT_SATURATION] = {TEXT("saturation"), tone_parameters, 3, 3, TYPE_VOID},
    [NATIVE_BLIT_HUE] = {TEXT("hue"), hue_parameters, 3, 3, TYPE_VOID},
    [NATIVE_BLIT_CHANNEL_MASK] = {TEXT("channel_mask"), channel_mask_parameters, 3, 3, TYPE_VOID},
    [NATIVE_BLIT_OUTLINE] = {TEXT("outline"), outline_texture_parameters, 3, 5, TYPE_VOID},
    [NATIVE_BLIT_BLUR] = {TEXT("blur"), blur_texture_parameters, 2, 3, TYPE_VOID},
    [NATIVE_BLIT_SHADOW] = {TEXT("shadow"), shadow_texture_parameters, 2, 5, TYPE_VOID},
    [NATIVE_BLIT_TRAIL] = {TEXT("trail"), trail_parameters, 0, 1, TYPE_VOID},
    [NATIVE_PHYSICS_WORLD] = {TEXT("world"), physics_world_parameters, 0, 3, TYPE_PHYSICS_WORLD},
    [NATIVE_PHYSICS_STEP] = {TEXT("update"), physics_step_parameters, 0, 2, TYPE_VOID},
    [NATIVE_PHYSICS_GRAVITY] = {TEXT("gravity"), physics_gravity_parameters, 0, 1, TYPE_VEC2},
    [NATIVE_PHYSICS_SET_GRAVITY] = {TEXT("set_gravity"), physics_set_gravity_parameters, 1, 2, TYPE_VOID},
    [NATIVE_PHYSICS_CREATE] = {TEXT("create"), physics_create_parameters, 2, 7, TYPE_PHYSICS_BODY},
    [NATIVE_PHYSICS_POSITION] = {TEXT("position"), physics_body_parameters, 1, 1, TYPE_VEC2},
    [NATIVE_PHYSICS_SET_POSITION] = {TEXT("set_position"), physics_position_parameters, 2, 2, TYPE_VOID},
    [NATIVE_PHYSICS_VELOCITY] = {TEXT("velocity"), physics_body_parameters, 1, 1, TYPE_VEC2},
    [NATIVE_PHYSICS_SET_VELOCITY] = {TEXT("set_velocity"), physics_velocity_parameters, 2, 2, TYPE_VOID},
    [NATIVE_PHYSICS_ROTATION] = {TEXT("rotation"), physics_body_parameters, 1, 1, TYPE_FLOAT},
    [NATIVE_PHYSICS_SET_ROTATION] = {TEXT("set_rotation"), physics_rotation_parameters, 2, 2, TYPE_VOID},
    [NATIVE_PHYSICS_ANGULAR_VELOCITY] = {TEXT("angular_velocity"), physics_body_parameters, 1, 1, TYPE_FLOAT},
    [NATIVE_PHYSICS_SET_ANGULAR_VELOCITY] = {TEXT("set_angular_velocity"), physics_angular_velocity_parameters, 2, 2, TYPE_VOID},
    [NATIVE_PHYSICS_MASS] = {TEXT("mass"), physics_body_parameters, 1, 1, TYPE_FLOAT},
    [NATIVE_PHYSICS_SET_MASS] = {TEXT("set_mass"), physics_mass_parameters, 2, 2, TYPE_VOID},
    [NATIVE_PHYSICS_GRAVITY_SCALE] = {TEXT("gravity_scale"), physics_body_parameters, 1, 1, TYPE_FLOAT},
    [NATIVE_PHYSICS_SET_GRAVITY_SCALE] = {TEXT("set_gravity_scale"), physics_scale_parameters, 2, 2, TYPE_VOID},
    [NATIVE_PHYSICS_APPLY_FORCE] = {TEXT("apply_force"), physics_force_parameters, 2, 3, TYPE_VOID},
    [NATIVE_PHYSICS_APPLY_IMPULSE] = {TEXT("apply_impulse"), physics_force_parameters, 2, 3, TYPE_VOID},
    [NATIVE_PHYSICS_ADD_RECT] = {TEXT("add_rect"), physics_rect_parameters, 2, 10, TYPE_VOID},
    [NATIVE_PHYSICS_ADD_CIRCLE] = {TEXT("add_circle"), physics_circle_parameters, 2, 9, TYPE_VOID},
    [NATIVE_PHYSICS_ADD_CAPSULE] = {TEXT("add_capsule"), physics_capsule_parameters, 4, 10, TYPE_VOID},
    [NATIVE_PHYSICS_ADD_POLYGON] = {TEXT("add_polygon"), physics_polygon_parameters, 2, 8, TYPE_VOID},
    [NATIVE_PHYSICS_ADD_LINE] = {TEXT("add_line"), physics_line_parameters, 3, 9, TYPE_VOID},
    [NATIVE_PHYSICS_ADD_CHAIN] = {TEXT("add_chain"), physics_chain_parameters, 2, 7, TYPE_VOID},
    [NATIVE_PHYSICS_RAYCAST] = {TEXT("raycast"), physics_raycast_parameters, 2, 6, TYPE_ANY},
    [NATIVE_PHYSICS_CAST_RECT] = {TEXT("cast_rect"), physics_cast_rect_parameters, 2, 6, TYPE_ANY},
    [NATIVE_PHYSICS_CAST_CIRCLE] = {TEXT("cast_circle"), physics_cast_circle_parameters, 3, 7, TYPE_ANY},
    [NATIVE_PHYSICS_CAST_CAPSULE] = {TEXT("cast_capsule"), physics_cast_capsule_parameters, 4, 8, TYPE_ANY},
    [NATIVE_PHYSICS_OVERLAP_RECT] = {TEXT("overlap_rect"), physics_overlap_rect_parameters, 1, 5, TYPE_ARRAY},
    [NATIVE_PHYSICS_OVERLAP_CIRCLE] = {TEXT("overlap_circle"), physics_overlap_circle_parameters, 2, 6, TYPE_ARRAY},
    [NATIVE_PHYSICS_OVERLAP_CAPSULE] = {TEXT("overlap_capsule"), physics_overlap_capsule_parameters, 3, 7, TYPE_ARRAY},
    [NATIVE_PHYSICS_DEBUG_DRAW] = {TEXT("debug_draw"), physics_debug_parameters, 0, 4, TYPE_VOID},
    [NATIVE_PHYSICS_JOINT] = {TEXT("joint"), physics_joint_parameters, 3, 13, TYPE_PHYSICS_JOINT},
    [NATIVE_PHYSICS_JOINT_FORCE] = {TEXT("joint_force"), physics_joint_object_parameters, 1, 1, TYPE_VEC2},
    [NATIVE_PHYSICS_JOINT_TORQUE] = {TEXT("joint_torque"), physics_joint_object_parameters, 1, 1, TYPE_FLOAT},
    [NATIVE_PHYSICS_JOINT_LENGTH] = {TEXT("joint_length"), physics_joint_object_parameters, 1, 1, TYPE_FLOAT},
    [NATIVE_PHYSICS_SET_JOINT_LENGTH] = {TEXT("set_joint_length"), physics_set_joint_length_parameters, 2, 2, TYPE_VOID},
    [NATIVE_PHYSICS_CONTACT_ENTER] = {TEXT("contact_enter"), physics_body_parameters, 1, 1, TYPE_SIGNAL},
    [NATIVE_PHYSICS_CONTACT_EXIT] = {TEXT("contact_exit"), physics_body_parameters, 1, 1, TYPE_SIGNAL},
    [NATIVE_PHYSICS_ONE_WAY] = {TEXT("one_way"), physics_one_way_parameters, 1, 3, TYPE_VOID},
    [NATIVE_PHYSICS_MOVE_AND_SLIDE] = {TEXT("move_and_slide"), physics_move_parameters, 2, 6, TYPE_DICT},
    [NATIVE_AUDIO_START] = {TEXT("start"), audio_start_parameters, 0, 1, TYPE_VOID},
    [NATIVE_AUDIO_BACKEND] = {TEXT("backend"), NULL, 0, 0, TYPE_ANY},
    [NATIVE_AUDIO_LOAD] = {TEXT("load"), path_parameters, 1, 1, TYPE_SOUND},
    [NATIVE_AUDIO_DECODE] = {TEXT("decode"), image_decode_parameters, 1, 1, TYPE_SOUND},
    [NATIVE_AUDIO_STREAM] = {TEXT("stream"), path_parameters, 1, 1, TYPE_SOUND},
    [NATIVE_AUDIO_LENGTH] = {TEXT("length"), audio_sound_parameters, 1, 1, TYPE_FLOAT},
    [NATIVE_AUDIO_PLAY] = {TEXT("play"), audio_play_parameters, 1, 8, TYPE_VOICE},
    [NATIVE_AUDIO_ALIVE] = {TEXT("is_alive"), audio_voice_parameters, 1, 1, TYPE_BOOL},
    [NATIVE_AUDIO_PLAYING] = {TEXT("is_playing"), audio_voice_parameters, 1, 1, TYPE_BOOL},
    [NATIVE_AUDIO_PAUSE] = {TEXT("pause"), audio_voice_parameters, 1, 1, TYPE_VOID},
    [NATIVE_AUDIO_RESUME] = {TEXT("resume"), audio_voice_parameters, 1, 1, TYPE_VOID},
    [NATIVE_AUDIO_STOP] = {TEXT("stop"), audio_voice_parameters, 1, 1, TYPE_VOID},
    [NATIVE_AUDIO_VOLUME] = {TEXT("set_volume"), audio_volume_parameters, 2, 2, TYPE_VOID},
    [NATIVE_AUDIO_PITCH] = {TEXT("set_pitch"), audio_pitch_parameters, 2, 2, TYPE_VOID},
    [NATIVE_AUDIO_PAN] = {TEXT("set_pan"), audio_pan_parameters, 2, 2, TYPE_VOID},
    [NATIVE_AUDIO_SEEK] = {TEXT("seek"), audio_seek_parameters, 2, 2, TYPE_VOID},
    [NATIVE_AUDIO_CURSOR] = {TEXT("cursor"), audio_voice_parameters, 1, 1, TYPE_FLOAT},
    [NATIVE_AUDIO_LOOP] = {TEXT("set_loop"), audio_loop_parameters, 2, 2, TYPE_VOID},
    [NATIVE_AUDIO_FADE] = {TEXT("fade"), audio_fade_parameters, 3, 3, TYPE_VOID},
    [NATIVE_AUDIO_SPATIAL] = {TEXT("spatial"), audio_spatial_parameters, 2, 4, TYPE_VOID},
    [NATIVE_AUDIO_LISTENER] = {TEXT("listener"), audio_listener_parameters, 1, 1, TYPE_VOID},
    [NATIVE_AUDIO_FINISHED] = {TEXT("finished"), audio_voice_parameters, 1, 1, TYPE_SIGNAL},
    [NATIVE_AUDIO_CROSSFADE] = {TEXT("crossfade"), audio_crossfade_parameters, 3, 3, TYPE_VOID},
    [NATIVE_AUDIO_BUS_CREATE] = {TEXT("bus_create"), audio_bus_parent_parameters, 1, 2, TYPE_VOID},
    [NATIVE_AUDIO_BUS_REMOVE] = {TEXT("bus_remove"), audio_bus_name_parameters, 1, 1, TYPE_VOID},
    [NATIVE_AUDIO_BUS_RENAME] = {TEXT("bus_rename"), audio_bus_rename_parameters, 2, 2, TYPE_VOID},
    [NATIVE_AUDIO_BUS_ROUTE] = {TEXT("bus_route"), audio_bus_parent_parameters, 2, 2, TYPE_VOID},
    [NATIVE_AUDIO_BUS_PARENT] = {TEXT("bus_parent"), audio_bus_name_parameters, 1, 1, TYPE_ANY},
    [NATIVE_AUDIO_BUS_VOLUME] = {TEXT("bus_volume"), audio_bus_volume_parameters, 2, 2, TYPE_VOID},
    [NATIVE_AUDIO_BUS_MUTE] = {TEXT("bus_mute"), audio_bus_enabled_parameters, 2, 2, TYPE_VOID},
    [NATIVE_AUDIO_BUS_SOLO] = {TEXT("bus_solo"), audio_bus_enabled_parameters, 2, 2, TYPE_VOID},
    [NATIVE_AUDIO_ROUTE] = {TEXT("route"), audio_route_parameters, 2, 2, TYPE_VOID},
    [NATIVE_AUDIO_VOICE_BUS] = {TEXT("voice_bus"), audio_voice_parameters, 1, 1, TYPE_STRING},
    [NATIVE_AUDIO_BUS_DELAY] = {TEXT("bus_delay"), audio_bus_delay_parameters, 1, 4, TYPE_INT},
    [NATIVE_AUDIO_BUS_ECHO] = {TEXT("bus_echo"), audio_bus_echo_parameters, 1, 5, TYPE_INT},
    [NATIVE_AUDIO_BUS_REVERB] = {TEXT("bus_reverb"), audio_bus_reverb_parameters, 1, 6, TYPE_INT},
    [NATIVE_AUDIO_BUS_FILTER] = {TEXT("bus_filter"), audio_bus_filter_parameters, 3, 4, TYPE_INT},
    [NATIVE_AUDIO_BUS_EQ] = {TEXT("bus_eq"), audio_bus_eq_parameters, 3, 4, TYPE_INT},
    [NATIVE_AUDIO_BUS_COMPRESSOR] = {TEXT("bus_compressor"), audio_bus_compressor_parameters, 1, 6, TYPE_INT},
    [NATIVE_AUDIO_BUS_LIMITER] = {TEXT("bus_limiter"), audio_bus_limiter_parameters, 1, 3, TYPE_INT},
    [NATIVE_AUDIO_BUS_EFFECT_REMOVE] = {TEXT("bus_effect_remove"), audio_bus_effect_parameters, 2, 2, TYPE_VOID},
    [NATIVE_AUDIO_BUS_EFFECT_MOVE] = {TEXT("bus_effect_move"), audio_bus_effect_parameters, 3, 3, TYPE_VOID},
    [NATIVE_AUDIO_BUS_EFFECT_CLEAR] = {TEXT("bus_effect_clear"), audio_bus_name_parameters, 1, 1, TYPE_VOID},
    [NATIVE_AUDIO_RENDER] = {TEXT("render"), audio_render_parameters, 1, 1, TYPE_ARRAY},
    [NATIVE_INPUT_KEY_DOWN] = {TEXT("key_down"), input_key_parameters, 1, 1, TYPE_BOOL},
    [NATIVE_INPUT_KEY_PRESSED] = {TEXT("key_pressed"), input_key_pressed_parameters, 1, 2, TYPE_BOOL},
    [NATIVE_INPUT_KEY_RELEASED] = {TEXT("key_released"), input_key_parameters, 1, 1, TYPE_BOOL},
    [NATIVE_INPUT_MOUSE_DOWN] = {TEXT("mouse_down"), input_button_parameters, 1, 1, TYPE_BOOL},
    [NATIVE_INPUT_MOUSE_PRESSED] = {TEXT("mouse_pressed"), input_button_parameters, 1, 1, TYPE_BOOL},
    [NATIVE_INPUT_MOUSE_RELEASED] = {TEXT("mouse_released"), input_button_parameters, 1, 1, TYPE_BOOL},
    [NATIVE_INPUT_MOUSE_CANCELED] = {TEXT("mouse_canceled"), NULL, 0, 0, TYPE_BOOL},
    [NATIVE_INPUT_MOUSE_POSITION] = {TEXT("mouse_position"), NULL, 0, 0, TYPE_VEC2},
    [NATIVE_INPUT_MOUSE_DELTA] = {TEXT("mouse_delta"), NULL, 0, 0, TYPE_VEC2},
    [NATIVE_INPUT_MOUSE_WHEEL] = {TEXT("mouse_wheel"), NULL, 0, 0, TYPE_VEC2},
    [NATIVE_INPUT_POLL] = {TEXT("poll"), NULL, 0, 0, TYPE_VOID},
    [NATIVE_INPUT_GAMEPADS] = {TEXT("gamepads"), NULL, 0, 0, TYPE_ARRAY},
    [NATIVE_INPUT_GAMEPAD_CHANGES] = {TEXT("gamepad_changes"), NULL, 0, 0, TYPE_ARRAY},
    [NATIVE_INPUT_DEVICE] = {TEXT("device"), NULL, 0, 0, TYPE_INPUT_DEVICE},
    [NATIVE_INPUT_DEVICE_GAMEPAD] = {TEXT("device_gamepad"), NULL, 0, 0, TYPE_ANY},
    [NATIVE_INPUT_GAMEPAD_DOWN] = {TEXT("gamepad_down"), input_gamepad_button_parameters, 2, 2, TYPE_BOOL},
    [NATIVE_INPUT_GAMEPAD_PRESSED] = {TEXT("gamepad_pressed"), input_gamepad_button_parameters, 2, 2, TYPE_BOOL},
    [NATIVE_INPUT_GAMEPAD_RELEASED] = {TEXT("gamepad_released"), input_gamepad_button_parameters, 2, 2, TYPE_BOOL},
    [NATIVE_INPUT_GAMEPAD_AXIS] = {TEXT("gamepad_axis"), input_gamepad_axis_parameters, 2, 3, TYPE_FLOAT},
    [NATIVE_INPUT_GAMEPAD_STICK] = {TEXT("gamepad_stick"), input_gamepad_stick_parameters, 2, 3, TYPE_VEC2},
    [NATIVE_INPUT_GAMEPAD_INFO] = {TEXT("gamepad_info"), input_gamepad_parameters, 1, 1, TYPE_DICT},
    [NATIVE_INPUT_GAMEPAD_LABEL] = {TEXT("gamepad_label"), input_gamepad_button_parameters, 2, 2, TYPE_STRING},
    [NATIVE_INPUT_GAMEPAD_ASSIGN] = {TEXT("gamepad_assign"), input_gamepad_assign_parameters, 2, 2, TYPE_VOID},
    [NATIVE_INPUT_GAMEPAD_RUMBLE] = {TEXT("gamepad_rumble"), input_gamepad_rumble_parameters, 3, 4, TYPE_VOID},
    [NATIVE_INPUT_BIND] = {TEXT("bind"), input_bind_parameters, 2, 6, TYPE_VOID},
    [NATIVE_INPUT_UNBIND] = {TEXT("unbind"), input_action_parameters, 1, 3, TYPE_VOID},
    [NATIVE_INPUT_BINDINGS] = {TEXT("bindings"), input_action_parameters, 1, 3, TYPE_ARRAY},
    [NATIVE_INPUT_ACTION_DOWN] = {TEXT("action_down"), input_action_parameters, 1, 3, TYPE_BOOL},
    [NATIVE_INPUT_ACTION_PRESSED] = {TEXT("action_pressed"), input_action_parameters, 1, 3, TYPE_BOOL},
    [NATIVE_INPUT_ACTION_RELEASED] = {TEXT("action_released"), input_action_parameters, 1, 3, TYPE_BOOL},
    [NATIVE_INPUT_ACTION_VALUE] = {TEXT("action_value"), input_action_parameters, 1, 3, TYPE_FLOAT},
    [NATIVE_INPUT_ACTION_VECTOR] = {TEXT("action_vector"), input_vector_parameters, 4, 6, TYPE_VEC2},
    [NATIVE_INPUT_CONTEXT_ENABLE] = {TEXT("context_enable"), input_context_parameters, 2, 2, TYPE_VOID},
    [NATIVE_INPUT_CONTEXT_ENABLED] = {TEXT("context_enabled"), input_context_parameters, 1, 1, TYPE_BOOL},
    [NATIVE_INPUT_MOUSE_CAPTURE] = {TEXT("mouse_capture"), input_toggle_parameters, 1, 1, TYPE_VOID},
    [NATIVE_INPUT_MOUSE_CONFINE] = {TEXT("mouse_confine"), input_confine_parameters, 1, 2, TYPE_VOID},
    [NATIVE_INPUT_MOUSE_RELATIVE] = {TEXT("mouse_relative"), input_toggle_parameters, 1, 1, TYPE_VOID},
    [NATIVE_INPUT_MOUSE_WARP] = {TEXT("mouse_warp"), input_warp_parameters, 1, 1, TYPE_VOID},
    [NATIVE_INPUT_CURSOR] = {TEXT("cursor"), input_cursor_parameters, 1, 1, TYPE_VOID},
    [NATIVE_INPUT_CURSOR_IMAGE] = {TEXT("cursor_image"), input_cursor_image_parameters, 1, 2, TYPE_VOID},
    [NATIVE_INPUT_CURSOR_VISIBLE] = {TEXT("cursor_visible"), input_cursor_visible_parameters, 1, 1, TYPE_VOID},
    [NATIVE_INPUT_TEXT_START] = {TEXT("text_start"), input_text_start_parameters, 0, 2, TYPE_VOID},
    [NATIVE_INPUT_TEXT_STOP] = {TEXT("text_stop"), NULL, 0, 0, TYPE_VOID},
    [NATIVE_INPUT_TEXT_ACTIVE] = {TEXT("text_active"), NULL, 0, 0, TYPE_BOOL},
    [NATIVE_INPUT_TEXT] = {TEXT("text"), NULL, 0, 0, TYPE_STRING},
    [NATIVE_INPUT_TEXT_EDITING] = {TEXT("text_editing"), NULL, 0, 0, TYPE_DICT},
    [NATIVE_INPUT_TOUCHES] = {TEXT("touches"), NULL, 0, 0, TYPE_ARRAY},
    [NATIVE_INPUT_TOUCH_CHANGES] = {TEXT("touch_changes"), NULL, 0, 0, TYPE_ARRAY},
    [NATIVE_INPUT_SAVE_BINDINGS] = {TEXT("save_bindings"), input_binding_path_parameters, 1, 1, TYPE_VOID},
    [NATIVE_INPUT_LOAD_BINDINGS] = {TEXT("load_bindings"), input_binding_path_parameters, 1, 1, TYPE_BOOL},
    [NATIVE_INPUT_CAPTURE_DEFAULTS] = {TEXT("capture_defaults"), NULL, 0, 0, TYPE_VOID},
    [NATIVE_INPUT_RESTORE_DEFAULTS] = {TEXT("restore_defaults"), NULL, 0, 0, TYPE_VOID},
    [NATIVE_INPUT_REBIND] = {TEXT("rebind"), input_rebind_parameters, 3, 5, TYPE_VOID},
    [NATIVE_INPUT_CAPTURE_CONTROL] = {TEXT("capture_control"), input_capture_parameters, 0, 2, TYPE_VOID},
    [NATIVE_INPUT_NEXT_CONTROL] = {TEXT("next_control"), NULL, 0, 0, TYPE_ANY},
    [NATIVE_INPUT_CANCEL_CAPTURE] = {TEXT("cancel_capture"), NULL, 0, 0, TYPE_VOID},
    [NATIVE_ANIMATION_CREATE] = {TEXT("create"), animation_create_parameters, 1, 3, TYPE_ANIMATION},
    [NATIVE_ANIMATION_ADD] = {TEXT("add"), animation_add_parameters, 3, 7, TYPE_VOID},
    [NATIVE_ANIMATION_INSTANCE] = {TEXT("instance"), animation_instance_parameters, 1, 3, TYPE_ANIMATOR},
    [NATIVE_ANIMATION_PLAY] = {TEXT("play"), animation_play_parameters, 2, 5, TYPE_VOID},
    [NATIVE_ANIMATION_PAUSE] = {TEXT("pause"), animator_parameters, 1, 1, TYPE_VOID},
    [NATIVE_ANIMATION_RESUME] = {TEXT("resume"), animator_parameters, 1, 1, TYPE_VOID},
    [NATIVE_ANIMATION_STOP] = {TEXT("stop"), animator_parameters, 1, 1, TYPE_VOID},
    [NATIVE_ANIMATION_SET_SPEED] = {TEXT("set_speed"), animation_speed_parameters, 2, 2, TYPE_VOID},
    [NATIVE_ANIMATION_SET_FRAME] = {TEXT("set_frame"), animation_frame_parameters, 2, 2, TYPE_VOID},
    [NATIVE_ANIMATION_FRAME] = {TEXT("frame"), animator_parameters, 1, 1, TYPE_INT},
    [NATIVE_ANIMATION_CELL] = {TEXT("cell"), animator_parameters, 1, 1, TYPE_ANY},
    [NATIVE_ANIMATION_IS_PLAYING] = {TEXT("is_playing"), animator_parameters, 1, 1, TYPE_BOOL},
    [NATIVE_ANIMATION_IS_PAUSED] = {TEXT("is_paused"), animator_parameters, 1, 1, TYPE_BOOL},
    [NATIVE_ANIMATION_UPDATE] = {TEXT("update"), animation_update_parameters, 2, 2, TYPE_VOID},
    [NATIVE_ANIMATION_EVENT] = {TEXT("event"), animator_parameters, 1, 1, TYPE_SIGNAL},
    [NATIVE_ANIMATION_FINISHED] = {TEXT("finished"), animator_parameters, 1, 1, TYPE_SIGNAL},
    [NATIVE_ANIMATION_CURRENT_CLIP] = {TEXT("current_clip"), animator_parameters, 1, 1, TYPE_ANY},
    [NATIVE_ANIMATION_HAS_CLIP] = {TEXT("has_clip"), animation_clip_parameters, 2, 2, TYPE_BOOL},
    [NATIVE_ANIMATION_CLIPS] = {TEXT("clips"), animation_clip_parameters, 1, 1, TYPE_ARRAY},
    [NATIVE_ANIMATION_SEQUENCE] = {TEXT("sequence"), NULL, 0, 0, TYPE_ANIMATION},
    [NATIVE_ANIMATION_SET_CLIP] = {TEXT("set_clip"), animation_set_clip_parameters, 3, 6, TYPE_VOID},
    [NATIVE_ANIMATION_RENAME_CLIP] = {TEXT("rename_clip"), animation_rename_clip_parameters, 3, 3, TYPE_VOID},
    [NATIVE_ANIMATION_DUPLICATE_CLIP] = {TEXT("duplicate_clip"), animation_rename_clip_parameters, 3, 3, TYPE_VOID},
    [NATIVE_ANIMATION_DELETE_CLIP] = {TEXT("delete_clip"), animation_delete_clip_parameters, 2, 2, TYPE_VOID},
    [NATIVE_ANIMATION_CLIP_INFO] = {TEXT("clip_info"), animation_clip_parameters, 2, 2, TYPE_DICT},
    [NATIVE_ANIMATION_FRAME_COUNT] = {TEXT("frame_count"), animation_clip_parameters, 2, 2, TYPE_INT},
    [NATIVE_ANIMATION_GRID_REGIONS] = {TEXT("grid_regions"), animation_grid_parameters, 2, 4, TYPE_ARRAY},
    [NATIVE_ANIMATION_SELECT] = {TEXT("select"), animation_select_parameters, 2, 2, TYPE_VOID},
    [NATIVE_ANIMATION_DEFINITION] = {TEXT("definition"), animator_parameters, 1, 1, TYPE_ANIMATION},
    [NATIVE_ANIMATION_SET_DEFINITION] = {TEXT("set_definition"), animation_set_definition_parameters, 2, 2, TYPE_VOID},
    [NATIVE_ANIMATION_SPEED] = {TEXT("speed"), animator_parameters, 1, 1, TYPE_FLOAT},
    [NATIVE_ANIMATION_PROGRESS] = {TEXT("progress"), animator_parameters, 1, 1, TYPE_ANY},
    [NATIVE_ANIMATION_SET_PROGRESS] = {TEXT("set_progress"), animation_progress_parameters, 2, 2, TYPE_VOID},
    [NATIVE_TWEEN_PROPERTY] = {TEXT("property"), tween_property_parameters, 4, 7, TYPE_TWEEN},
    [NATIVE_TWEEN_CALLBACK] = {TEXT("callback"), tween_callback_parameters, 4, 7, TYPE_TWEEN},
    [NATIVE_TWEEN_WAIT] = {TEXT("wait"), tween_wait_parameters, 1, 3, TYPE_TWEEN},
    [NATIVE_TWEEN_SEQUENCE] = {TEXT("sequence"), tween_group_parameters, 1, 3, TYPE_TWEEN},
    [NATIVE_TWEEN_PARALLEL] = {TEXT("parallel"), tween_group_parameters, 1, 3, TYPE_TWEEN},
    [NATIVE_TWEEN_PLAY] = {TEXT("play"), tween_parameters, 1, 1, TYPE_VOID},
    [NATIVE_TWEEN_PAUSE] = {TEXT("pause"), tween_parameters, 1, 1, TYPE_VOID},
    [NATIVE_TWEEN_RESUME] = {TEXT("resume"), tween_parameters, 1, 1, TYPE_VOID},
    [NATIVE_TWEEN_STOP] = {TEXT("stop"), tween_parameters, 1, 1, TYPE_VOID},
    [NATIVE_TWEEN_UPDATE] = {TEXT("update"), tween_update_parameters, 2, 2, TYPE_VOID},
    [NATIVE_TWEEN_STATUS] = {TEXT("status"), tween_parameters, 1, 1, TYPE_TWEEN_STATE},
    [NATIVE_TWEEN_IS_PLAYING] = {TEXT("is_playing"), tween_parameters, 1, 1, TYPE_BOOL},
    [NATIVE_TWEEN_FINISHED] = {TEXT("finished"), tween_parameters, 1, 1, TYPE_SIGNAL},
    [NATIVE_TILEMAP_CREATE] = {TEXT("create"), tilemap_create_parameters, 4, 7, TYPE_TILEMAP},
    [NATIVE_TILEMAP_SIZE] = {TEXT("size"), tilemap_parameters, 1, 1, TYPE_VEC2},
    [NATIVE_TILEMAP_TILE_SIZE] = {TEXT("tile_size"), tilemap_parameters, 1, 1, TYPE_VEC2},
    [NATIVE_TILEMAP_IN_BOUNDS] = {TEXT("in_bounds"), tilemap_get_parameters, 3, 3, TYPE_BOOL},
    [NATIVE_TILEMAP_ADD_LAYER] = {TEXT("add_layer"), tilemap_add_layer_parameters, 2, 5, TYPE_INT},
    [NATIVE_TILEMAP_LAYER_COUNT] = {TEXT("layer_count"), tilemap_parameters, 1, 1, TYPE_INT},
    [NATIVE_TILEMAP_LAYER_INFO] = {TEXT("layer_info"), tilemap_layer_parameters, 2, 2, TYPE_DICT},
    [NATIVE_TILEMAP_SET_LAYER] = {TEXT("set_layer"), tilemap_layer_parameters, 2, 5, TYPE_VOID},
    [NATIVE_TILEMAP_ADD_TILESET] = {TEXT("add_tileset"), tilemap_tileset_parameters, 2, 7, TYPE_INT},
    [NATIVE_TILEMAP_SET] = {TEXT("set"), tilemap_set_parameters, 4, 8, TYPE_VOID},
    [NATIVE_TILEMAP_GET] = {TEXT("get"), tilemap_get_parameters, 3, 4, TYPE_INT},
    [NATIVE_TILEMAP_CELL] = {TEXT("cell"), tilemap_get_parameters, 3, 4, TYPE_DICT},
    [NATIVE_TILEMAP_TILE_TO_WORLD] = {TEXT("tile_to_world"), tilemap_to_world_parameters, 2, 3, TYPE_VEC2},
    [NATIVE_TILEMAP_WORLD_TO_TILE] = {TEXT("world_to_tile"), tilemap_hit_parameters, 2, 2, TYPE_VEC2},
    [NATIVE_TILEMAP_PICK] = {TEXT("pick"), tilemap_pick_parameters, 2, 5, TYPE_VEC2},
    [NATIVE_TILEMAP_RAYCAST] = {TEXT("raycast"), tilemap_raycast_parameters, 3, 4, TYPE_ANY},
    [NATIVE_GRID_LINE] = {TEXT("line"), grid_line_parameters, 2, 3, TYPE_ARRAY},
    [NATIVE_GRID_CELL_TO_WORLD] = {TEXT("cell_to_world"), grid_cell_world_parameters, 2, 2, TYPE_VEC2},
    [NATIVE_GRID_WORLD_TO_CELL] = {TEXT("world_to_cell"), grid_world_parameters, 2, 2, TYPE_VEC2},
    [NATIVE_GRID_TO_1D] = {TEXT("to_1d"), grid_to_1d_parameters, 2, 2, TYPE_INT},
    [NATIVE_GRID_TO_2D] = {TEXT("to_2d"), grid_to_2d_parameters, 2, 2, TYPE_VEC2},
    [NATIVE_GRID_IN_BOUNDS] = {TEXT("in_bounds"), grid_size_parameters, 2, 2, TYPE_BOOL},
    [NATIVE_GRID_IN_REGION] = {TEXT("in_region"), grid_region_parameters, 3, 3, TYPE_BOOL},
    [NATIVE_GRID_IN_CIRCLE] = {TEXT("in_circle"), grid_in_circle_parameters, 3, 3, TYPE_BOOL},
    [NATIVE_GRID_IN_RING] = {TEXT("in_ring"), grid_in_ring_parameters, 4, 4, TYPE_BOOL},
    [NATIVE_GRID_IN_ELLIPSE] = {TEXT("in_ellipse"), grid_in_ellipse_parameters, 3, 3, TYPE_BOOL},
    [NATIVE_GRID_CLAMP] = {TEXT("clamp"), grid_size_parameters, 2, 2, TYPE_VEC2},
    [NATIVE_GRID_WRAP] = {TEXT("wrap"), grid_size_parameters, 2, 2, TYPE_VEC2},
    [NATIVE_GRID_MANHATTAN] = {TEXT("manhattan"), grid_distance_parameters, 2, 2, TYPE_NUMBER},
    [NATIVE_GRID_CHEBYSHEV] = {TEXT("chebyshev"), grid_distance_parameters, 2, 2, TYPE_NUMBER},
    [NATIVE_GRID_EUCLIDEAN] = {TEXT("euclidean"), grid_distance_parameters, 2, 2, TYPE_NUMBER},
    [NATIVE_GRID_NEIGHBORS] = {TEXT("neighbors"), grid_neighbors_parameters, 1, 3, TYPE_ARRAY},
    [NATIVE_GRID_RECTANGLE] = {TEXT("rectangle"), grid_rectangle_parameters, 2, 4, TYPE_ARRAY},
    [NATIVE_GRID_CIRCLE] = {TEXT("circle"), grid_circle_parameters, 2, 3, TYPE_ARRAY},
    [NATIVE_GRID_RING] = {TEXT("ring"), grid_ring_parameters, 3, 4, TYPE_ARRAY},
    [NATIVE_GRID_ELLIPSE] = {TEXT("ellipse"), grid_ellipse_parameters, 2, 3, TYPE_ARRAY},
    [NATIVE_GRID_OCCUPIED_CELLS] = {TEXT("occupied_cells"), grid_occupied_parameters, 2, 3, TYPE_ARRAY},
    [NATIVE_TILEMAP_DRAW] = {TEXT("draw"), tilemap_draw_parameters, 1, 4, TYPE_VOID},
    [NATIVE_TILEMAP_DRAWN] = {TEXT("drawn"), tilemap_parameters, 1, 1, TYPE_INT},
    [NATIVE_TILEMAP_ANIMATE] = {TEXT("animate"), tilemap_animate_parameters, 4, 4, TYPE_VOID},
    [NATIVE_TILEMAP_ADVANCE] = {TEXT("advance"), tilemap_advance_parameters, 2, 2, TYPE_VOID},
    [NATIVE_TILEMAP_SET_COLLISION] = {TEXT("set_collision"), tilemap_collision_parameters, 2, 3, TYPE_VOID},
    [NATIVE_TILEMAP_SOLID] = {TEXT("solid"), tilemap_get_parameters, 3, 4, TYPE_BOOL},
    [NATIVE_TILEMAP_HIT] = {TEXT("hit"), tilemap_hit_parameters, 2, 3, TYPE_BOOL},
    [NATIVE_TILEMAP_PROPERTIES] = {TEXT("properties"), tilemap_properties_parameters, 1, 3, TYPE_DICT},
    [NATIVE_TILEMAP_SET_PROPERTIES] = {TEXT("set_properties"), tilemap_set_properties_parameters, 2, 4, TYPE_VOID},
    [NATIVE_TILEMAP_LOAD] = {TEXT("load"), tilemap_load_parameters, 1, 5, TYPE_TILEMAP},
    [NATIVE_TILEMAP_OBJECTS] = {TEXT("objects"), tilemap_layer_parameters, 2, 2, TYPE_ARRAY},
    [NATIVE_TILEMAP_INFO] = {TEXT("info"), tilemap_parameters, 1, 1, TYPE_DICT},
    [NATIVE_TILEMAP_PIXEL_SIZE] = {TEXT("pixel_size"), tilemap_parameters, 1, 1, TYPE_VEC2},
    [NATIVE_TILEMAP_WORLD_POSITION] = {TEXT("world_position"), tilemap_parameters, 1, 1, TYPE_VEC2},
    [NATIVE_TILEMAP_BACKGROUND_COLOR] = {TEXT("background_color"), tilemap_parameters, 1, 1, TYPE_ANY},
    [NATIVE_TILEMAP_BACKGROUND_IMAGE] = {TEXT("background_image"), tilemap_parameters, 1, 1, TYPE_ANY},
    [NATIVE_TILEMAP_LAYER_INDEX] = {TEXT("layer"), tilemap_layer_index_parameters, 2, 2, TYPE_ANY},
    [NATIVE_TILEMAP_ENTITIES] = {TEXT("entities"), tilemap_entities_parameters, 2, 3, TYPE_ARRAY},
    [NATIVE_TILEMAP_REGISTER_ENTITY] = {TEXT("register_entity"), tilemap_register_entity_parameters, 3, 4, TYPE_VOID},
    [NATIVE_TILEMAP_BUILD_COLLISION] = {TEXT("build_collision"), tilemap_build_collision_parameters, 3, 6, TYPE_TILE_COLLISION},
    [NATIVE_TILEMAP_UPDATE_COLLISION] = {TEXT("update_collision"), tilemap_update_collision_parameters, 1, 2, TYPE_VOID},
    [NATIVE_TILEMAP_BUILD_NAVIGATION] = {TEXT("build_navigation"), tilemap_build_navigation_parameters, 1, 5, TYPE_PATH_GRID},
    [NATIVE_TILEMAP_UPDATE_NAVIGATION] = {TEXT("update_navigation"), tilemap_update_navigation_parameters, 2, 4, TYPE_VOID},
    [NATIVE_TILEMAP_DRAW_BACKGROUND] = {TEXT("draw_background"), tilemap_draw_background_parameters, 1, 2, TYPE_VOID},
    [NATIVE_TILEMAP_LOAD_WORLD] = {TEXT("load_world"), tilemap_load_world_parameters, 1, 1, TYPE_TILE_WORLD},
    [NATIVE_TILEMAP_WORLD_LEVELS] = {TEXT("world_levels"), tilemap_world_parameters, 1, 1, TYPE_ARRAY},
    [NATIVE_TILEMAP_WORLD_LEVEL] = {TEXT("world_level"), tilemap_world_level_parameters, 1, 2, TYPE_DICT},
    [NATIVE_TILEMAP_WORLD_NEIGHBORS] = {TEXT("world_neighbors"), tilemap_world_level_parameters, 1, 2, TYPE_ARRAY},
    [NATIVE_TILEMAP_LOAD_LEVEL] = {TEXT("load_level"), tilemap_load_level_parameters, 1, 4, TYPE_TILEMAP},
    [NATIVE_TILEMAP_ROOM_STREAM] = {TEXT("room_stream"), tilemap_room_stream_parameters, 1, 3, TYPE_ROOM_STREAM},
    [NATIVE_TILEMAP_LOAD_ROOM] = {TEXT("load_room"), tilemap_room_parameters, 1, 2, TYPE_TILE_ROOM},
    [NATIVE_TILEMAP_LOADED_ROOM] = {TEXT("loaded_room"), tilemap_room_parameters, 1, 2, TYPE_ANY},
    [NATIVE_TILEMAP_LOADED_ROOMS] = {TEXT("loaded_rooms"), tilemap_stream_parameters, 1, 1, TYPE_ARRAY},
    [NATIVE_TILEMAP_LOAD_ADJACENT] = {TEXT("load_adjacent"), tilemap_room_parameters, 1, 2, TYPE_ARRAY},
    [NATIVE_TILEMAP_UNLOAD_ROOM] = {TEXT("unload_room"), tilemap_room_parameters, 1, 2, TYPE_BOOL},
    [NATIVE_TILEMAP_FILL] = {TEXT("fill"), tilemap_fill_parameters, 3, 7, TYPE_VOID},
    [NATIVE_TILEMAP_CLEAR] = {TEXT("clear"), tilemap_clear_parameters, 1, 3, TYPE_VOID},
    [NATIVE_TILEMAP_RESIZE] = {TEXT("resize"), tilemap_resize_parameters, 3, 3, TYPE_VOID},
    [NATIVE_TILEMAP_REMOVE_LAYER] = {TEXT("remove_layer"), tilemap_layer_parameters, 2, 2, TYPE_VOID},
    [NATIVE_TILEMAP_MOVE_LAYER] = {TEXT("move_layer"), tilemap_move_layer_parameters, 3, 3, TYPE_VOID},
    [NATIVE_TILEMAP_DIRTY_REGION] = {TEXT("dirty_region"), tilemap_dirty_region_parameters, 1, 3, TYPE_ANY},
    [NATIVE_TILEMAP_INSTANTIATE] = {TEXT("instantiate"), tilemap_instantiate_parameters, 2, 2, TYPE_ANY},
    [NATIVE_PATHFINDING_GRID] = {TEXT("grid"), path_grid_create_parameters, 2, 4, TYPE_PATH_GRID},
    [NATIVE_PATHFINDING_SIZE] = {TEXT("size"), path_grid_parameters, 1, 1, TYPE_VEC2},
    [NATIVE_PATHFINDING_CONTAINS] = {TEXT("contains"), path_grid_cell_parameters, 2, 2, TYPE_BOOL},
    [NATIVE_PATHFINDING_BLOCK] = {TEXT("block"), path_grid_block_parameters, 2, 3, TYPE_VOID},
    [NATIVE_PATHFINDING_BLOCKED] = {TEXT("blocked"), path_grid_cell_parameters, 2, 2, TYPE_BOOL},
    [NATIVE_PATHFINDING_SET_WEIGHT] = {TEXT("set_weight"), path_grid_weight_parameters, 3, 3, TYPE_VOID},
    [NATIVE_PATHFINDING_WEIGHT] = {TEXT("weight"), path_grid_cell_parameters, 2, 2, TYPE_FLOAT},
    [NATIVE_PATHFINDING_FIND] = {TEXT("find"), path_grid_find_parameters, 3, 4, TYPE_ARRAY},
    [NATIVE_PATHFINDING_COST] = {TEXT("cost"), path_grid_cost_parameters, 3, 3, TYPE_ANY},
    [NATIVE_PATHFINDING_ORIGIN] = {TEXT("origin"), path_grid_parameters, 1, 1, TYPE_VEC2},
    [NATIVE_PATHFINDING_BLOCK_MANY] = {TEXT("block_many"), path_grid_block_many_parameters, 2, 3, TYPE_VOID},
    [NATIVE_PATHFINDING_SET_WEIGHTS] = {TEXT("set_weights"), path_grid_set_weights_parameters, 3, 3, TYPE_VOID},
    [NATIVE_PATHFINDING_FIND_INTO] = {TEXT("find_into"), path_grid_find_into_parameters, 4, 5, TYPE_BOOL},
    [NATIVE_PATHFINDING_REACHABLE] = {TEXT("reachable"), path_grid_reachable_parameters, 3, 3, TYPE_ARRAY},
    [NATIVE_PARTICLES_CREATE] = {TEXT("create"), particles_create_parameters, 0, 6, TYPE_PARTICLE_EMITTER},
    [NATIVE_PARTICLES_SHAPE] = {TEXT("shape"), particles_shape_parameters, 2, 3, TYPE_VOID},
    [NATIVE_PARTICLES_RATE] = {TEXT("rate"), particles_rate_parameters, 2, 2, TYPE_VOID},
    [NATIVE_PARTICLES_MOTION] = {TEXT("motion"), particles_motion_parameters, 1, 9, TYPE_VOID},
    [NATIVE_PARTICLES_POSITION] = {TEXT("position"), particles_parameters, 1, 1, TYPE_VEC2},
    [NATIVE_PARTICLES_SET_POSITION] = {TEXT("set_position"), particles_position_parameters, 2, 2, TYPE_VOID},
    [NATIVE_PARTICLES_SEED] = {TEXT("seed"), particles_seed_parameters, 2, 2, TYPE_VOID},
    [NATIVE_PARTICLES_START] = {TEXT("start"), particles_seconds_parameters, 1, 2, TYPE_VOID},
    [NATIVE_PARTICLES_STOP] = {TEXT("stop"), particles_parameters, 1, 1, TYPE_VOID},
    [NATIVE_PARTICLES_CLEAR] = {TEXT("clear"), particles_parameters, 1, 1, TYPE_VOID},
    [NATIVE_PARTICLES_EMITTING] = {TEXT("emitting"), particles_parameters, 1, 1, TYPE_BOOL},
    [NATIVE_PARTICLES_COUNT] = {TEXT("count"), particles_parameters, 1, 1, TYPE_INT},
    [NATIVE_PARTICLES_CAPACITY] = {TEXT("capacity"), particles_parameters, 1, 1, TYPE_INT},
    [NATIVE_PARTICLES_BURST] = {TEXT("burst"), particles_count_parameters, 2, 2, TYPE_INT},
    [NATIVE_PARTICLES_PEEK] = {TEXT("peek"), particles_index_parameters, 2, 2, TYPE_DICT},
    [NATIVE_PARTICLES_UPDATE] = {TEXT("update"), particles_seconds_parameters, 2, 2, TYPE_VOID},
    [NATIVE_PARTICLES_STYLE] = {TEXT("style"), particles_style_parameters, 1, 5, TYPE_VOID},
    [NATIVE_PARTICLES_SPRITES] = {TEXT("sprites"), particles_sprites_parameters, 2, 3, TYPE_VOID},
    [NATIVE_PARTICLES_CURVE] = {TEXT("curve"), particles_curve_parameters, 1, 4, TYPE_VOID},
    [NATIVE_PARTICLES_DRAW] = {TEXT("draw"), particles_parameters, 1, 1, TYPE_VOID},
    [NATIVE_PARTICLES_DRAWN] = {TEXT("drawn"), particles_parameters, 1, 1, TYPE_INT},
    [NATIVE_PARTICLES_COLLISION] = {TEXT("collision"), particles_collision_parameters, 1, 4, TYPE_VOID},
    [NATIVE_PARTICLES_TRAIL] = {TEXT("trail"), particles_trail_parameters, 2, 4, TYPE_VOID},
    [NATIVE_UI_PANEL] = {TEXT("panel"), ui_container_parameters, 0, 7, TYPE_UI_NODE},
    [NATIVE_UI_STACK] = {TEXT("stack"), ui_container_parameters, 0, 7, TYPE_UI_NODE},
    [NATIVE_UI_HBOX] = {TEXT("hbox"), ui_container_parameters, 0, 7, TYPE_UI_NODE},
    [NATIVE_UI_VBOX] = {TEXT("vbox"), ui_container_parameters, 0, 7, TYPE_UI_NODE},
    [NATIVE_UI_GRID] = {TEXT("grid"), ui_container_parameters, 0, 7, TYPE_UI_NODE},
    [NATIVE_UI_ANCHOR] = {TEXT("anchor"), ui_container_parameters, 0, 7, TYPE_UI_NODE},
    [NATIVE_UI_CENTER] = {TEXT("center"), ui_container_parameters, 0, 7, TYPE_UI_NODE},
    [NATIVE_UI_PADDING] = {TEXT("padding"), ui_container_parameters, 0, 7, TYPE_UI_NODE},
    [NATIVE_UI_SCROLL] = {TEXT("scroll"), ui_container_parameters, 0, 7, TYPE_UI_NODE},
    [NATIVE_UI_LISTVIEW] = {TEXT("listview"), ui_container_parameters, 0, 7, TYPE_UI_NODE},
    [NATIVE_UI_LABEL] = {TEXT("label"), ui_label_parameters, 1, 4, TYPE_UI_NODE},
    [NATIVE_V3_UI_LABEL] = {TEXT("label"), ui_v3_label_parameters, 1, 4, TYPE_UI_NODE},
    [NATIVE_UI_IMAGE] = {TEXT("image"), ui_image_control_parameters, 1, 3, TYPE_UI_NODE},
    [NATIVE_UI_ANIMATEDIMAGE] = {TEXT("animatedimage"), ui_animatedimage_parameters, 0, 6, TYPE_UI_NODE},
    [NATIVE_UI_ANIMATOR] = {TEXT("animator"), ui_node_parameters, 1, 1, TYPE_ANIMATOR},
    [NATIVE_UI_SET_IMAGE_MODE] = {TEXT("set_image_mode"), ui_image_mode_parameters, 2, 2, TYPE_VOID},
    [NATIVE_UI_BUTTON] = {TEXT("button"), ui_caption_parameters, 1, 2, TYPE_UI_NODE},
    [NATIVE_UI_TEXTUREBUTTON] = {TEXT("texturebutton"), ui_texturebutton_parameters, 0, 8, TYPE_UI_NODE},
    [NATIVE_UI_CHECKBOX] = {TEXT("checkbox"), ui_checkbox_parameters, 1, 3, TYPE_UI_NODE},
    [NATIVE_UI_SLIDER] = {TEXT("slider"), ui_range_parameters, 2, 7, TYPE_UI_NODE},
    [NATIVE_UI_PROGRESSBAR] = {TEXT("progressbar"), ui_range_parameters, 2, 7, TYPE_UI_NODE},
    [NATIVE_UI_TOGGLESWITCH] = {TEXT("toggleswitch"), ui_checkbox_parameters, 0, 3, TYPE_UI_NODE},
    [NATIVE_UI_HSLIDER] = {TEXT("hslider"), ui_range_parameters, 2, 7, TYPE_UI_NODE},
    [NATIVE_UI_VSLIDER] = {TEXT("vslider"), ui_range_parameters, 2, 7, TYPE_UI_NODE},
    [NATIVE_UI_SCROLLBAR] = {TEXT("scrollbar"), ui_range_parameters, 2, 9, TYPE_UI_NODE},
    [NATIVE_UI_HSCROLLBAR] = {TEXT("hscrollbar"), ui_range_parameters, 2, 9, TYPE_UI_NODE},
    [NATIVE_UI_VSCROLLBAR] = {TEXT("vscrollbar"), ui_range_parameters, 2, 9, TYPE_UI_NODE},
    [NATIVE_UI_SPINBOX] = {TEXT("spinbox"), ui_range_parameters, 2, 5, TYPE_UI_NODE},
    [NATIVE_UI_SEPARATOR] = {TEXT("separator"), ui_separator_parameters, 0, 2, TYPE_UI_NODE},
    [NATIVE_UI_HSEPARATOR] = {TEXT("hseparator"), ui_named_separator_parameters, 0, 1, TYPE_UI_NODE},
    [NATIVE_UI_VSEPARATOR] = {TEXT("vseparator"), ui_named_separator_parameters, 0, 1, TYPE_UI_NODE},
    [NATIVE_UI_RANGE_STYLE] = {TEXT("range_style"), ui_range_style_parameters, 1, 5, TYPE_VOID},
    [NATIVE_UI_TOGGLE] = {TEXT("toggle"), ui_toggle_parameters, 1, 3, TYPE_VOID},
    [NATIVE_UI_TEXTBOX] = {TEXT("textbox"), ui_caption_parameters, 0, 2, TYPE_UI_NODE},
    [NATIVE_UI_TEXTAREA] = {TEXT("textarea"), ui_caption_parameters, 0, 2, TYPE_UI_NODE},
    [NATIVE_UI_TREEVIEW] = {TEXT("treeview"), ui_grid_view_parameters, 0, 1, TYPE_UI_NODE},
    [NATIVE_UI_ITEM_EXPANDED] = {TEXT("item_expanded"), ui_item_expanded_parameters, 2, 2, TYPE_BOOL},
    [NATIVE_UI_SET_ITEM_EXPANDED] = {TEXT("set_item_expanded"), ui_set_item_expanded_parameters, 3, 3, TYPE_VOID},
    [NATIVE_UI_POPUP] = {TEXT("popup"), ui_popup_parameters, 0, 5, TYPE_UI_NODE},
    [NATIVE_UI_DIALOG] = {TEXT("dialog"), ui_dialog_parameters, 0, 5, TYPE_UI_NODE},
    [NATIVE_UI_OPEN_POPUP] = {TEXT("open_popup"), ui_popup_node_parameters, 1, 1, TYPE_VOID},
    [NATIVE_UI_CLOSE_POPUP] = {TEXT("close_popup"), ui_popup_node_parameters, 1, 1, TYPE_VOID},
    [NATIVE_UI_POPUP_OPEN] = {TEXT("popup_open"), ui_popup_node_parameters, 1, 1, TYPE_BOOL},
    [NATIVE_UI_WINDOW] = {TEXT("window"), ui_window_parameters, 0, 6, TYPE_UI_NODE},
    [NATIVE_UI_POPUPMENU] = {TEXT("popupmenu"), ui_popupmenu_parameters, 0, 3, TYPE_UI_NODE},
    [NATIVE_UI_MENUBAR] = {TEXT("menubar"), ui_container_parameters, 0, 5, TYPE_UI_NODE},
    [NATIVE_UI_MENUITEM] = {TEXT("menuitem"), ui_menuitem_parameters, 1, 4, TYPE_UI_NODE},
    [NATIVE_UI_FILEDIALOG] = {TEXT("filedialog"), ui_filedialog_parameters, 0, 6, TYPE_UI_NODE},
    [NATIVE_UI_FILE_DIALOG_LOCATION] = {TEXT("file_dialog_location"), ui_popup_node_parameters, 1, 1, TYPE_STRING},
    [NATIVE_UI_SET_FILE_DIALOG_LOCATION] = {TEXT("set_file_dialog_location"), ui_set_file_dialog_location_parameters, 2, 2, TYPE_VOID},
    [NATIVE_UI_TOOLTIP] = {TEXT("tooltip"), ui_popupmenu_parameters, 0, 3, TYPE_UI_NODE},
    [NATIVE_UI_SET_TOOLTIP] = {TEXT("set_tooltip"), ui_set_tooltip_parameters, 1, 3, TYPE_VOID},
    [NATIVE_UI_GET_TOOLTIP] = {TEXT("get_tooltip"), ui_node_parameters, 1, 1, TYPE_ANY},
    [NATIVE_UI_ITEM_ROW] = {TEXT("item_row"), ui_item_row_parameters, 1, 3, TYPE_ANY},
    [NATIVE_UI_DRAG_SOURCE] = {TEXT("drag_source"), ui_drag_source_parameters, 1, 4, TYPE_VOID},
    [NATIVE_UI_DROP_TARGET] = {TEXT("drop_target"), ui_drop_target_parameters, 1, 4, TYPE_VOID},
    [NATIVE_UI_START_DRAG] = {TEXT("start_drag"), ui_start_drag_parameters, 1, 2, TYPE_BOOL},
    [NATIVE_UI_DROP_AT] = {TEXT("drop_at"), ui_drop_at_parameters, 1, 2, TYPE_BOOL},
    [NATIVE_UI_CANCEL_DRAG] = {TEXT("cancel_drag"), NULL, 0, 0, TYPE_VOID},
    [NATIVE_UI_DRAGGING] = {TEXT("dragging"), NULL, 0, 0, TYPE_BOOL},
    [NATIVE_UI_COLLECTION_DROP_TARGET] = {TEXT("collection_drop_target"), ui_tree_drop_target_parameters, 2, 2, TYPE_ANY},
    [NATIVE_UI_CAN_MOVE_ITEM] = {TEXT("can_move_item"), ui_move_item_parameters, 3, 5, TYPE_BOOL},
    [NATIVE_UI_MOVE_ITEM] = {TEXT("move_item"), ui_move_item_parameters, 3, 5, TYPE_VOID},
    [NATIVE_UI_CONTROL_INFO] = {TEXT("control_info"), ui_control_info_parameters, 1, 1, TYPE_DICT},
    [NATIVE_UI_CONTROL_ACCEPTS] = {TEXT("control_accepts"), ui_control_accepts_parameters, 2, 2, TYPE_BOOL},
    [NATIVE_UI_BLUEPRINT] = {TEXT("blueprint"), ui_blueprint_path_parameters, 1, 1, TYPE_UI_BLUEPRINT},
    [NATIVE_UI_INSTANTIATE] = {TEXT("instantiate"), ui_instantiate_parameters, 1, 1, TYPE_UI_NODE},
    [NATIVE_UI_LOAD] = {TEXT("load"), ui_blueprint_path_parameters, 1, 1, TYPE_UI_NODE},
    [NATIVE_UI_READ_BLUEPRINT] = {TEXT("read_blueprint"), ui_read_blueprint_parameters, 1, 2, TYPE_DICT},
    [NATIVE_UI_SAVE_BLUEPRINT] = {TEXT("save_blueprint"), ui_author_blueprint_parameters, 2, 7, TYPE_STRING},
    [NATIVE_UI_PREVIEW_BLUEPRINT] = {TEXT("preview_blueprint"), ui_preview_blueprint_parameters, 2, 4, TYPE_UI_NODE},
    [NATIVE_UI_OPEN_PROJECT] = {TEXT("open_project"), ui_blueprint_path_parameters, 0, 1, TYPE_DICT},
    [NATIVE_UI_SAVE_PROJECT] = {TEXT("save_project"), ui_save_project_parameters, 2, 2, TYPE_VOID},
    [NATIVE_UI_PROJECT_ASSETS] = {TEXT("project_assets"), ui_project_parameters, 1, 1, TYPE_DICT},
    [NATIVE_UI_REBUILD_PROJECT] = {TEXT("rebuild_project"), ui_rebuild_project_parameters, 1, 4, TYPE_ARRAY},
    [NATIVE_UI_LOAD_THEME] = {TEXT("load_theme"), ui_blueprint_path_parameters, 1, 1, TYPE_UI_THEME},
    [NATIVE_UI_READ_THEME] = {TEXT("read_theme"), ui_read_blueprint_parameters, 1, 2, TYPE_DICT},
    [NATIVE_UI_SAVE_THEME] = {TEXT("save_theme"), ui_save_theme_parameters, 2, 5, TYPE_STRING},
    [NATIVE_UI_PREVIEW_THEME] = {TEXT("preview_theme"), ui_preview_theme_parameters, 1, 4, TYPE_UI_THEME},
    [NATIVE_UI_CONTROLS] = {TEXT("controls"), NULL, 0, 0, TYPE_ARRAY},
    [NATIVE_UI_THEME_INFO] = {TEXT("theme_info"), NULL, 0, 0, TYPE_DICT},
    [NATIVE_UI_CANVAS_BOUNDS] = {TEXT("canvas_bounds"), ui_node_parameters, 1, 1, TYPE_RECT},
    [NATIVE_UI_ASSET_REVISION] = {TEXT("asset_revision"), ui_read_blueprint_parameters, 1, 2, TYPE_STRING},
    [NATIVE_UI_SET_CANVAS_TRANSFORM] = {TEXT("set_canvas_transform"), ui_canvas_transform_parameters, 1, 3, TYPE_VOID},
    [NATIVE_UI_LAYOUT_INFO] = {TEXT("layout_info"), ui_layout_info_parameters, 1, 2, TYPE_DICT},
    [NATIVE_UI_VISIBLE_BOUNDS] = {TEXT("visible_bounds"), ui_layout_info_parameters, 1, 2, TYPE_RECT},
    [NATIVE_UI_ALIGNMENT_GUIDES] = {TEXT("alignment_guides"), ui_alignment_guides_parameters, 1, 3, TYPE_ARRAY},
    [NATIVE_UI_PICK] = {TEXT("pick"), ui_pick_parameters, 2, 4, TYPE_ANY},
    [NATIVE_UI_SCROLL_LIMIT] = {TEXT("scroll_limit"), ui_node_parameters, 1, 1, TYPE_VEC2},
    [NATIVE_UI_SET_VIEWPORT] = {TEXT("set_viewport"), window_viewport_parameters, 2, 4, TYPE_VOID},
    [NATIVE_UI_RESET_VIEWPORT] = {TEXT("reset_viewport"), NULL, 0, 0, TYPE_VOID},
    [NATIVE_UI_INVALIDATE_ITEM] = {TEXT("invalidate_item"), ui_item_expanded_parameters, 2, 2, TYPE_VOID},
    [NATIVE_UI_SET_ITEM_TEMPLATE] = {TEXT("set_item_template"), ui_item_template_parameters, 2, 4, TYPE_VOID},
    [NATIVE_UI_TREE_DROP_TARGET] = {TEXT("tree_drop_target"), ui_tree_drop_target_parameters, 2, 2, TYPE_ANY},
    [NATIVE_UI_MOVE_TREE_ITEM] = {TEXT("move_tree_item"), ui_move_tree_item_parameters, 4, 4, TYPE_VOID},
    [NATIVE_UI_GRIDVIEW] = {TEXT("gridview"), ui_grid_view_parameters, 0, 1, TYPE_UI_NODE},
    [NATIVE_UI_SET_ITEMS] = {TEXT("set_items"), ui_items_parameters, 2, 5, TYPE_VOID},
    [NATIVE_UI_SET_CHOICES] = {TEXT("set_choices"), ui_set_choices_parameters, 2, 3, TYPE_VOID},
    [NATIVE_UI_GET_PROPERTY] = {TEXT("get_property"), ui_get_property_parameters, 2, 2, TYPE_ANY},
    [NATIVE_UI_SET_PROPERTY] = {TEXT("set_property"), ui_set_property_parameters, 3, 3, TYPE_VOID},
    [NATIVE_UI_ENUM_VALUE] = {TEXT("enum_value"), ui_enum_value_parameters, 3, 3, TYPE_STRING},
    [NATIVE_UI_COMPONENT_SIGNAL] = {TEXT("component_signal"), ui_get_property_parameters, 2, 2, TYPE_SIGNAL},
    [NATIVE_UI_READ_DEFINITIONS] = {TEXT("read_definitions"), ui_read_blueprint_parameters, 1, 2, TYPE_DICT},
    [NATIVE_UI_SAVE_DEFINITIONS] = {TEXT("save_definitions"), ui_save_theme_parameters, 2, 4, TYPE_STRING},
    [NATIVE_UI_ITEM_SELECTION] = {TEXT("item_selection"), ui_item_selection_parameters, 1, 1, TYPE_ARRAY},
    [NATIVE_UI_SET_ITEM] = {TEXT("set_item"), ui_set_item_parameters, 2, 4, TYPE_VOID},
    [NATIVE_UI_SELECT_ITEM] = {TEXT("select_item"), ui_select_item_parameters, 2, 3, TYPE_VOID},
    [NATIVE_UI_COLORPICKER] = {TEXT("colorpicker"), ui_color_picker_parameters, 0, 2, TYPE_UI_NODE},
    [NATIVE_UI_COLORPICKERBUTTON] = {TEXT("colorpickerbutton"), ui_color_picker_button_parameters, 0, 3, TYPE_UI_NODE},
    [NATIVE_UI_COLORPICKER_MODES] = {TEXT("colorpicker_modes"), ui_node_parameters, 1, 1, TYPE_VOID},
    [NATIVE_UI_COLORPICKER_MODE] = {TEXT("colorpicker_mode"), ui_color_picker_mode_parameters, 0, 1, TYPE_STRING},
    [NATIVE_UI_MENUBUTTON] = {TEXT("menubutton"), ui_menu_parameters, 2, 3, TYPE_UI_NODE},
    [NATIVE_UI_OPTIONBUTTON] = {TEXT("optionbutton"), ui_option_parameters, 1, 4, TYPE_UI_NODE},
    [NATIVE_UI_NINEPATCH] = {TEXT("ninepatch"), ui_ninepatch_parameters, 2, 3, TYPE_UI_NODE},
    [NATIVE_UI_CUSTOM] = {TEXT("custom"), ui_container_parameters, 0, 7, TYPE_UI_NODE},
    [NATIVE_UI_ADD] = {TEXT("add"), ui_add_parameters, 2, 2, TYPE_VOID},
    [NATIVE_UI_REPARENT] = {TEXT("reparent"), ui_add_parameters, 2, 2, TYPE_VOID},
    [NATIVE_UI_DETACH] = {TEXT("detach"), ui_add_parameters, 2, 2, TYPE_UI_NODE},
    [NATIVE_UI_FIND] = {TEXT("find"), ui_find_parameters, 2, 2, TYPE_ANY},
    [NATIVE_UI_PARENT] = {TEXT("parent"), ui_node_parameters, 1, 1, TYPE_ANY},
    [NATIVE_UI_CHILD] = {TEXT("child"), ui_child_parameters, 2, 2, TYPE_ANY},
    [NATIVE_UI_CHILD_COUNT] = {TEXT("child_count"), ui_node_parameters, 1, 1, TYPE_INT},
    [NATIVE_UI_NAME] = {TEXT("name"), ui_node_parameters, 1, 1, TYPE_STRING},
    [NATIVE_UI_TEXT] = {TEXT("text"), ui_node_parameters, 1, 1, TYPE_STRING},
    [NATIVE_UI_SET_TEXT] = {TEXT("set_text"), ui_text_parameters, 2, 2, TYPE_VOID},
    [NATIVE_V3_UI_SET_TEXT] = {TEXT("set_text"), ui_v3_text_parameters, 2, 2, TYPE_VOID},
    [NATIVE_UI_SET_FONT] = {TEXT("set_font"), ui_font_parameters, 2, 2, TYPE_VOID},
    [NATIVE_UI_STYLE] = {TEXT("style"), ui_style_parameters, 1, sizeof ui_style_parameters / sizeof *ui_style_parameters, TYPE_VOID},
    [NATIVE_UI_STACKPANEL] = {TEXT("stackpanel"), ui_directional_parameters, 0, 6, TYPE_UI_NODE},
    [NATIVE_UI_FLOWPANEL] = {TEXT("flowpanel"), ui_directional_parameters, 0, 6, TYPE_UI_NODE},
    [NATIVE_UI_HFLOW] = {TEXT("hflow"), ui_container_parameters, 0, 5, TYPE_UI_NODE},
    [NATIVE_UI_VFLOW] = {TEXT("vflow"), ui_container_parameters, 0, 5, TYPE_UI_NODE},
    [NATIVE_UI_ASPECTRATIOPANEL] = {TEXT("aspectratiopanel"), ui_aspect_parameters, 0, 6, TYPE_UI_NODE},
    [NATIVE_UI_SPLITPANEL] = {TEXT("splitpanel"), ui_split_parameters, 0, 7, TYPE_UI_NODE},
    [NATIVE_UI_HSPLIT] = {TEXT("hsplit"), ui_split_parameters, 0, 6, TYPE_UI_NODE},
    [NATIVE_UI_VSPLIT] = {TEXT("vsplit"), ui_split_parameters, 0, 6, TYPE_UI_NODE},
    [NATIVE_UI_SPLIT_POSITION] = {TEXT("split_position"), ui_node_parameters, 1, 1, TYPE_FLOAT},
    [NATIVE_UI_SET_SPLIT_POSITION] = {TEXT("set_split_position"), ui_split_position_parameters, 2, 2, TYPE_VOID},
    [NATIVE_UI_TABPANEL] = {TEXT("tabpanel"), ui_container_parameters, 0, 5, TYPE_UI_NODE},
    [NATIVE_UI_FOLDPANEL] = {TEXT("foldpanel"), ui_fold_parameters, 0, 7, TYPE_UI_NODE},
    [NATIVE_UI_CANVASVIEW] = {TEXT("canvasview"), ui_canvasview_parameters, 0, 6, TYPE_UI_NODE},
    [NATIVE_UI_SET_CANVAS] = {TEXT("set_canvas"), ui_set_canvas_parameters, 2, 3, TYPE_VOID},
    [NATIVE_UI_LAYOUT] = {TEXT("layout"), ui_layout_parameters, 1, 3, TYPE_RECT},
    [NATIVE_UI_BOUNDS] = {TEXT("bounds"), ui_node_parameters, 1, 1, TYPE_RECT},
    [NATIVE_UI_POSITION] = {TEXT("position"), ui_node_parameters, 1, 1, TYPE_VEC2},
    [NATIVE_UI_SCROLL_OFFSET] = {TEXT("scroll_offset"), ui_node_parameters, 1, 1, TYPE_VEC2},
    [NATIVE_UI_SET_SCROLL] = {TEXT("set_scroll"), ui_scroll_parameters, 2, 2, TYPE_VOID},
    [NATIVE_UI_THEME] = {TEXT("theme"), ui_theme_parameters, 1, 8, TYPE_VOID},
    [NATIVE_UI_PAINT] = {TEXT("paint"), ui_paint_parameters, 1, 3, TYPE_VOID},
    [NATIVE_UI_SKIN] = {TEXT("skin"), ui_skin_parameters, 1, 7, TYPE_VOID},
    [NATIVE_UI_SKIN_PART] = {TEXT("skin_part"), ui_skin_part_parameters, 3, 5, TYPE_VOID},
    [NATIVE_UI_THEME_SKIN_PART] = {TEXT("theme_skin_part"), ui_theme_skin_part_parameters, 4, 7, TYPE_VOID},
    [NATIVE_UI_SET_VARIATION] = {TEXT("set_variation"), ui_variation_parameters, 2, 2, TYPE_VOID},
    [NATIVE_UI_TYPOGRAPHY] = {TEXT("typography"), ui_typography_parameters, 1, sizeof ui_typography_parameters / sizeof *ui_typography_parameters, TYPE_VOID},
    [NATIVE_UI_VALUE] = {TEXT("value"), ui_node_parameters, 1, 1, TYPE_ANY},
    [NATIVE_UI_SET_VALUE] = {TEXT("set_value"), ui_value_parameters, 2, 2, TYPE_VOID},
    [NATIVE_UI_DRAW] = {TEXT("draw"), ui_draw_parameters, 1, 4, TYPE_VOID},
    [NATIVE_UI_UPDATE] = {TEXT("update"), ui_layout_parameters, 1, 3, TYPE_BOOL},
    [NATIVE_UI_FOCUS] = {TEXT("focus"), ui_focus_parameters, 0, 1, TYPE_VOID},
    [NATIVE_UI_FOCUSED] = {TEXT("focused"), NULL, 0, 0, TYPE_ANY},
    [NATIVE_UI_ACTIVATE] = {TEXT("activate"), ui_node_parameters, 1, 1, TYPE_VOID},
    [NATIVE_UI_THEME_CREATE] = {TEXT("theme_create"), NULL, 0, 0, TYPE_UI_THEME},
    [NATIVE_UI_THEME_STYLE] = {TEXT("theme_style"), ui_theme_style_parameters, 2, sizeof ui_theme_style_parameters / sizeof *ui_theme_style_parameters, TYPE_VOID},
    [NATIVE_UI_THEME_COLORS] = {TEXT("theme_colors"), ui_theme_colors_parameters, 2, 11, TYPE_VOID},
    [NATIVE_UI_THEME_SKIN] = {TEXT("theme_skin"), ui_theme_skin_parameters, 2, 8, TYPE_VOID},
    [NATIVE_UI_SET_THEME] = {TEXT("set_theme"), ui_set_theme_parameters, 2, 2, TYPE_VOID},
    [NATIVE_SCENE_ADD] = {TEXT("add"), scene_add_parameters, 1, 5, TYPE_SCENE},
    [NATIVE_SCENE_REPLACE] = {TEXT("replace"), scene_replace_parameters, 2, 6, TYPE_SCENE},
    [NATIVE_SCENE_REMOVE] = {TEXT("remove"), scene_handle_parameters, 1, 1, TYPE_BOOL},
    [NATIVE_SCENE_CLEAR] = {TEXT("clear"), NULL, 0, 0, TYPE_VOID},
    [NATIVE_SCENE_CONFIGURE] = {TEXT("configure"), scene_configure_parameters, 1, 5, TYPE_VOID},
    [NATIVE_SCENE_CURRENT] = {TEXT("current"), NULL, 0, 0, TYPE_ANY},
    [NATIVE_SCENE_GET] = {TEXT("get"), path_parameters, 1, 1, TYPE_ANY},
    [NATIVE_UI_CHECK_BLUEPRINT] = {TEXT("check_blueprint"), ui_read_blueprint_parameters, 1, 2, TYPE_VOID},
    [NATIVE_SYSTEM_START_INSTANCE] = {TEXT("start_instance"), instance_parameters, 1, 1, TYPE_VOID},
    [NATIVE_SYSTEM_INSTANCE_STATUS] = {TEXT("instance_status"), NULL, 0, 0, TYPE_ANY},
    [NATIVE_SYSTEM_STOP_INSTANCE] = {TEXT("stop_instance"), NULL, 0, 0, TYPE_VOID},
    [NATIVE_UI_SELECT_ON_FOCUS] = {TEXT("select_on_focus"), ui_select_on_focus_parameters, 1, 2, TYPE_VOID},
    [NATIVE_INPUT_DROPPED_FILES] = {TEXT("dropped_files"), NULL, 0, 0, TYPE_ARRAY},
#define STATIC_METHOD(type, member, name, params, count, result, target) \
    [NATIVE_STATIC_##type##_##member] = {TEXT(name), params, count, count, TYPE_##result},
#define STATIC_EXISTING(type, id)
#include "static_methods.def"
#undef STATIC_EXISTING
#undef STATIC_METHOD
    [NATIVE_SCENE_ALIVE] = {TEXT("alive"), scene_handle_parameters, 1, 1, TYPE_BOOL},
    [NATIVE_SCENE_FLUSH] = {TEXT("flush"), NULL, 0, 0, TYPE_VOID},
    [NATIVE_SCENE_FIXED_UPDATE] = {TEXT("fixed_update"), scene_delta_parameters, 1, 1, TYPE_VOID},
    [NATIVE_SCENE_UPDATE] = {TEXT("update"), scene_delta_parameters, 1, 1, TYPE_VOID},
    [NATIVE_SCENE_DRAW] = {TEXT("draw"), NULL, 0, 0, TYPE_VOID},
    [NATIVE_SCENE_TRANSITION] = {TEXT("transition"), scene_transition_parameters, 3, 11, TYPE_VOID},
    [NATIVE_NET_SERVER] = {TEXT("server"), net_server_parameters, 0, 4, TYPE_NET_HOST},
    [NATIVE_NET_CLIENT] = {TEXT("client"), net_client_parameters, 0, 2, TYPE_NET_HOST},
    [NATIVE_NET_PORT] = {TEXT("port"), net_host_parameters, 1, 1, TYPE_INT},
    [NATIVE_NET_CONNECT] = {TEXT("connect"), net_connect_parameters, 3, 5, TYPE_NET_PEER},
    [NATIVE_NET_ALIVE] = {TEXT("alive"), net_peer_parameters, 1, 1, TYPE_BOOL},
    [NATIVE_NET_STATS] = {TEXT("stats"), net_peer_parameters, 1, 1, TYPE_DICT},
    [NATIVE_NET_SEND] = {TEXT("send"), net_send_parameters, 2, 5, TYPE_VOID},
    [NATIVE_NET_DISCONNECT] = {TEXT("disconnect"), net_disconnect_parameters, 1, 3, TYPE_VOID},
    [NATIVE_NET_TIMEOUT] = {TEXT("timeout"), net_timeout_parameters, 3, 4, TYPE_VOID},
    [NATIVE_NET_POLL] = {TEXT("poll"), net_poll_parameters, 1, 3, TYPE_INT},
    [NATIVE_NET_FLUSH] = {TEXT("flush"), net_host_parameters, 1, 1, TYPE_VOID},
    [NATIVE_NET_CONNECTED] = {TEXT("connected"), net_host_parameters, 1, 1, TYPE_SIGNAL},
    [NATIVE_NET_DISCONNECTED] = {TEXT("disconnected"), net_host_parameters, 1, 1, TYPE_SIGNAL},
    [NATIVE_NET_RECEIVED] = {TEXT("received"), net_host_parameters, 1, 1, TYPE_SIGNAL},
    [NATIVE_NET_REJECTED] = {TEXT("rejected"), net_host_parameters, 1, 1, TYPE_SIGNAL},
    [NATIVE_TCP_LISTEN] = {TEXT("listen"), tcp_listen_parameters, 0, 3, TYPE_SOCKET},
    [NATIVE_TCP_CONNECT] = {TEXT("connect"), tcp_connect_parameters, 2, 3, TYPE_SOCKET},
    [NATIVE_TCP_ACCEPT] = {TEXT("accept"), socket_parameters, 1, 1, TYPE_ANY},
    [NATIVE_TCP_STATUS] = {TEXT("status"), socket_parameters, 1, 1, TYPE_TCP_STATE},
    [NATIVE_TCP_SEND] = {TEXT("send"), tcp_send_parameters, 2, 2, TYPE_INT},
    [NATIVE_TCP_RECEIVE] = {TEXT("receive"), socket_receive_parameters, 1, 2, TYPE_ANY},
    [NATIVE_TCP_SHUTDOWN] = {TEXT("shutdown"), tcp_shutdown_parameters, 1, 3, TYPE_VOID},
    [NATIVE_UDP_BIND] = {TEXT("bind"), udp_bind_parameters, 0, 2, TYPE_SOCKET},
    [NATIVE_UDP_SEND] = {TEXT("send"), udp_send_parameters, 4, 4, TYPE_BOOL},
    [NATIVE_UDP_RECEIVE] = {TEXT("receive"), socket_receive_parameters, 1, 2, TYPE_ANY},
    [NATIVE_SOCKET_LOCAL] = {TEXT("local_address"), socket_parameters, 1, 1, TYPE_DICT},
    [NATIVE_SOCKET_PEER] = {TEXT("peer_address"), socket_parameters, 1, 1, TYPE_DICT},
    [NATIVE_HTTP_START] = {TEXT("start"), http_start_parameters, 1, 8, TYPE_HTTP_REQUEST},
    [NATIVE_HTTP_POLL] = {TEXT("poll"), http_request_parameters, 1, 1, TYPE_ANY},
    [NATIVE_HTTP_CANCEL] = {TEXT("cancel"), http_request_parameters, 1, 1, TYPE_VOID},
    [NATIVE_WS_OPEN] = {TEXT("open"), ws_open_parameters, 1, 5, TYPE_WEBSOCKET},
    [NATIVE_WS_STATUS] = {TEXT("status"), ws_handle_parameters, 1, 1, TYPE_WS_STATE},
    [NATIVE_WS_SEND] = {TEXT("send"), ws_send_parameters, 2, 2, TYPE_BOOL},
    [NATIVE_WS_RECEIVE] = {TEXT("receive"), ws_handle_parameters, 1, 1, TYPE_ANY},
    [NATIVE_WS_CLOSE] = {TEXT("close"), ws_close_parameters, 1, 3, TYPE_VOID},
#ifdef BLIT_ENABLE_LOCALE
    [NATIVE_LOCALE_LOAD] = {TEXT("load"), locale_path_parameters, 1, 1, TYPE_STRING},
    [NATIVE_LOCALE_USE] = {TEXT("use"), locale_language_parameters, 1, 1, TYPE_VOID},
    [NATIVE_LOCALE_LANGUAGE] = {TEXT("language"), NULL, 0, 0, TYPE_STRING},
    [NATIVE_LOCALE_SYSTEM_LANGUAGE] = {TEXT("system_language"), NULL, 0, 0, TYPE_STRING},
    [NATIVE_LOCALE_FALLBACK] = {TEXT("fallback"), locale_language_parameters, 0, 1, TYPE_STRING},
    [NATIVE_LOCALE_TEXT] = {TEXT("text"), locale_text_parameters, 1, 3, TYPE_STRING},
    [NATIVE_LOCALE_NUMBER] = {TEXT("number"), locale_number_parameters, 1, 3, TYPE_STRING},
    [NATIVE_LOCALE_PLURAL] = {TEXT("plural"), locale_plural_parameters, 1, 2, TYPE_LOCALE_PLURAL_FORM},
    [NATIVE_LOCALE_DIRECTION] = {TEXT("direction"), locale_language_parameters, 0, 1, TYPE_FONT_DIRECTION},
    [NATIVE_LOCALE_FONT] = {TEXT("font"), locale_language_parameters, 0, 1, TYPE_ANY},
    [NATIVE_LOCALE_SET_FONT] = {TEXT("set_font"), locale_font_parameters, 1, 2, TYPE_VOID},
    [NATIVE_LOCALE_BIND] = {TEXT("bind"), locale_binding_parameters, 2, 4, TYPE_VOID},
    [NATIVE_LOCALE_UNBIND] = {TEXT("unbind"), ui_node_parameters, 1, 1, TYPE_VOID},
    [NATIVE_LOCALE_LANGUAGES] = {TEXT("languages"), NULL, 0, 0, TYPE_ARRAY},
    [NATIVE_LOCALE_HAS_TEXT] = {TEXT("has_text"), locale_key_parameters, 1, 1, TYPE_BOOL},
#endif
    [NATIVE_TEST_RUN] = {TEXT("run"), test_parameters, 2, 2, TYPE_VOID},
    [NATIVE_XPACK_MOUNT] = {TEXT("mount"), xpack_mount_parameters, 1, 4, TYPE_INT},
    [NATIVE_XPACK_UNMOUNT] = {TEXT("unmount"), xpack_id_parameters, 1, 1, TYPE_VOID},
    [NATIVE_XPACK_ADD_SCENE] = {TEXT("add_scene"), xpack_scene_parameters, 2, 6, TYPE_SCENE},
    [NATIVE_XPACK_INSPECT] = {TEXT("inspect"), archive_open_parameters, 1, 2, TYPE_DICT},
    [NATIVE_XPACK_MOUNTED] = {TEXT("mounted"), NULL, 0, 0, TYPE_ARRAY},
    [NATIVE_STEAM_INIT] = {TEXT("init"), NULL, 0, 0, TYPE_VOID},
    [NATIVE_STEAM_SHUTDOWN] = {TEXT("shutdown"), NULL, 0, 0, TYPE_VOID},
    [NATIVE_STEAM_POLL] = {TEXT("poll"), NULL, 0, 0, TYPE_VOID},
    [NATIVE_STEAM_RESULT] = {TEXT("result"), steam_ticket_parameters, 1, 1, TYPE_ANY},
    [NATIVE_STEAM_CANCEL] = {TEXT("cancel"), steam_ticket_parameters, 1, 1, TYPE_VOID},
    [NATIVE_STEAM_ACHIEVED] = {TEXT("achieved"), steam_name_parameters, 1, 1, TYPE_BOOL},
    [NATIVE_STEAM_UNLOCK] = {TEXT("unlock"), steam_name_parameters, 1, 1, TYPE_VOID},
    [NATIVE_STEAM_STORE_STATS] = {TEXT("store_stats"), NULL, 0, 0, TYPE_VOID},
    [NATIVE_STEAM_LEADERBOARD] = {TEXT("leaderboard"), steam_name_parameters, 1, 1, TYPE_INT},
    [NATIVE_STEAM_UPLOAD_SCORE] = {TEXT("upload_score"), steam_score_parameters, 2, 3, TYPE_INT},
    [NATIVE_STEAM_LEADERBOARD_ENTRIES] = {TEXT("leaderboard_entries"), steam_entries_parameters, 3, 3, TYPE_INT},
    [NATIVE_STEAM_CLOUD_READ] = {TEXT("cloud_read"), steam_name_parameters, 1, 1, TYPE_ANY},
    [NATIVE_STEAM_CLOUD_WRITE] = {TEXT("cloud_write"), steam_cloud_write_parameters, 2, 2, TYPE_VOID},
    [NATIVE_STEAM_WORKSHOP_ITEMS] = {TEXT("workshop_items"), NULL, 0, 0, TYPE_ARRAY},
    [NATIVE_STEAM_WORKSHOP_MOUNT] = {TEXT("mount_workshop"), steam_workshop_parameters, 2, 5, TYPE_ANY},
    [NATIVE_STEAM_DLC_INSTALLED] = {TEXT("dlc_installed"), steam_dlc_parameters, 1, 1, TYPE_BOOL},
    [NATIVE_STEAM_LOBBY_CREATE] = {TEXT("lobby_create"), steam_lobby_create_parameters, 1, 2, TYPE_INT},
    [NATIVE_STEAM_LOBBY_FIND] = {TEXT("lobby_find"), steam_lobby_find_parameters, 0, 3, TYPE_INT},
    [NATIVE_STEAM_LOBBY_JOIN] = {TEXT("lobby_join"), steam_id_parameters, 1, 1, TYPE_INT},
    [NATIVE_STEAM_LOBBY_LEAVE] = {TEXT("lobby_leave"), steam_id_parameters, 1, 1, TYPE_VOID},
    [NATIVE_STEAM_LOBBY_MEMBERS] = {TEXT("lobby_members"), steam_id_parameters, 1, 1, TYPE_ARRAY},
    [NATIVE_STEAM_LOBBY_GET] = {TEXT("lobby_get"), steam_lobby_get_parameters, 2, 2, TYPE_STRING},
    [NATIVE_STEAM_LOBBY_SET] = {TEXT("lobby_set"), steam_lobby_set_parameters, 3, 3, TYPE_VOID},
    [NATIVE_STEAM_PRESENCE] = {TEXT("set_presence"), steam_presence_parameters, 1, 2, TYPE_VOID},
    [NATIVE_STEAM_OVERLAY] = {TEXT("overlay"), steam_name_parameters, 1, 1, TYPE_VOID},
    [NATIVE_STEAM_OVERLAY_READY] = {TEXT("overlay_ready"), NULL, 0, 0, TYPE_BOOL},
    [NATIVE_STEAM_INPUT_START] = {TEXT("input_start"), steam_name_parameters, 1, 1, TYPE_VOID},
    [NATIVE_STEAM_INPUT_BIND] = {TEXT("input_bind"), steam_input_parameters, 2, 5, TYPE_VOID},
    [NATIVE_STEAM_INPUT_STOP] = {TEXT("input_stop"), NULL, 0, 0, TYPE_VOID},
    [NATIVE_MONITOR_COUNT] = {TEXT("count"), NULL, 0, 0, TYPE_INT},
    [NATIVE_MONITOR_PRIMARY] = {TEXT("primary"), NULL, 0, 0, TYPE_ANY},
    [NATIVE_MONITOR_LIST] = {TEXT("list"), NULL, 0, 0, TYPE_ARRAY},
    [NATIVE_MONITOR_NAME] = {TEXT("name"), monitor_id_parameters, 1, 1, TYPE_ANY},
    [NATIVE_MONITOR_POSITION] = {TEXT("position"), monitor_id_parameters, 1, 1, TYPE_ANY},
    [NATIVE_MONITOR_SIZE] = {TEXT("size"), monitor_id_parameters, 1, 1, TYPE_ANY},
    [NATIVE_MONITOR_BOUNDS] = {TEXT("bounds"), monitor_id_parameters, 1, 1, TYPE_ANY},
    [NATIVE_MONITOR_USABLE_BOUNDS] = {TEXT("usable_bounds"), monitor_id_parameters, 1, 1, TYPE_ANY},
    [NATIVE_MONITOR_REFRESH_RATE] = {TEXT("refresh_rate"), monitor_id_parameters, 1, 1, TYPE_ANY},
    [NATIVE_MONITOR_SCALE] = {TEXT("scale"), monitor_id_parameters, 1, 1, TYPE_ANY},
    [NATIVE_MONITOR_MODES] = {TEXT("modes"), monitor_id_parameters, 1, 1, TYPE_ANY},
    [NATIVE_MONITOR_INFO] = {TEXT("info"), monitor_id_parameters, 1, 1, TYPE_ANY},
    [NATIVE_MONITOR_CONNECTED] = {TEXT("connected"), monitor_id_parameters, 1, 1, TYPE_BOOL},
    [NATIVE_MONITOR_POLL] = {TEXT("poll"), NULL, 0, 0, TYPE_BOOL},
    [NATIVE_MONITOR_EVENTS] = {TEXT("events"), NULL, 0, 0, TYPE_ARRAY},
    [NATIVE_RESOURCE_VALID] = {TEXT("valid"), resource_value_parameters, 1, 1, TYPE_BOOL},
    [NATIVE_RESOURCE_INFO] = {TEXT("info"), resource_value_parameters, 1, 1, TYPE_ANY},
    [NATIVE_RESOURCE_PRELOAD] = {TEXT("preload"), preload_parameters, 0, 2, TYPE_PRELOAD_BATCH},
    [NATIVE_RESOURCE_TAKE_PRELOADED] = {TEXT("take_preloaded"), preload_take_parameters, 2, 2, TYPE_ANY},
    [NATIVE_RESOURCE_WATCH] = {TEXT("watch"), asset_watch_parameters, 2, 2, TYPE_VOID},
    [NATIVE_RESOURCE_UNWATCH] = {TEXT("unwatch"), asset_unwatch_parameters, 1, 1, TYPE_BOOL},
    [NATIVE_NET_PEERS] = {TEXT("peers"), net_host_parameters, 1, 1, TYPE_ARRAY},
    [NATIVE_RPC_REGISTER] = {TEXT("register"), rpc_register_parameters, 3, 3, TYPE_VOID},
    [NATIVE_RPC_CALL] = {TEXT("call"), rpc_call_parameters, 2, 5, TYPE_ANY},
    [NATIVE_RPC_NOTIFY] = {TEXT("notify"), rpc_notify_parameters, 2, 4, TYPE_VOID},
    [NATIVE_RPC_BROADCAST] = {TEXT("broadcast"), rpc_broadcast_parameters, 2, 4, TYPE_INT},
    [NATIVE_RUNTIME_MEASURE] = {TEXT("measure"), runtime_measure_parameters, 0, 1, TYPE_VOID},
    [NATIVE_RUNTIME_STATS] = {TEXT("stats"), NULL, 0, 0, TYPE_DICT},
    [NATIVE_DEBUG_DRAW_CAMERA] = {TEXT("draw_camera"), debug_camera_parameters, 1, 3, TYPE_VOID},
    [NATIVE_DEBUG_DRAW_NAVIGATION] = {TEXT("draw_navigation"), debug_navigation_parameters, 2, 7, TYPE_VOID},
    [NATIVE_DEBUG_DRAW_TILE_COLLISION] = {TEXT("draw_tile_collision"), debug_collision_parameters, 1, 4, TYPE_VOID},
    [NATIVE_DEBUG_DRAW_ENTITIES] = {TEXT("draw_entities"), debug_entities_parameters, 1, 3, TYPE_VOID},
    [NATIVE_DEBUG_DRAW_PERFORMANCE] = {TEXT("draw_performance"), debug_performance_parameters, 0, 1, TYPE_VOID},
};

NativeId native_builtin_at(size_t index)
{
    if (index < NATIVE_MATH_DIV) {
        return (NativeId)index;
    }
    return index == NATIVE_MATH_DIV ? NATIVE_NINEPATCH : NATIVE_COUNT;
}

static const NativeLibrary libraries[] = {
    {TEXT("patch"), NATIVE_NINEPATCH, NATIVE_NINEPATCH},
    {TEXT("math"), NATIVE_MATH_DIV, NATIVE_MATH_ATAN2},
    {TEXT("text"), NATIVE_TEXT_UPPER, NATIVE_TEXT_LOWER},
    {TEXT("grid"), NATIVE_GRID_LINE, NATIVE_GRID_LINE},
    {TEXT("spatial"), NATIVE_SPATIAL_CREATE, NATIVE_SPATIAL_QUERY},
    {TEXT("time"), NATIVE_TIME_WAIT, NATIVE_TIME_REPEAT},
    {TEXT("geometry"), NATIVE_GEOMETRY_POINT_RECT, NATIVE_GEOMETRY_POLYGON_POLYGON},
    {TEXT("random"), NATIVE_RANDOM_SEED, NATIVE_RANDOM_CREATE},
    {TEXT("noise"), NATIVE_NOISE_PERLIN, NATIVE_NOISE_FRACTAL},
    {TEXT("easing"), NATIVE_EASE_LINEAR, NATIVE_EASE_IN_OUT_ELASTIC},
    {TEXT("path"), NATIVE_PATH_NORMALIZE, NATIVE_PATH_RESOLVE},
    {TEXT("fs"), NATIVE_FS_OPEN, NATIVE_FS_USERDATA},
    {TEXT("binary"), NATIVE_BINARY_CREATE, NATIVE_BINARY_LOAD},
    {TEXT("json"), NATIVE_JSON_PARSE, NATIVE_JSON_ENCODE},
    {TEXT("compress"), NATIVE_COMPRESS_ENCODE, NATIVE_COMPRESS_DECODE},
    {TEXT("archive"), NATIVE_ARCHIVE_CREATE, NATIVE_ARCHIVE_UNMOUNT},
    {TEXT("date"), NATIVE_DATE_NOW, NATIVE_DATE_MONTH_DAYS},
    {TEXT("system"), NATIVE_SYSTEM_PLATFORM, NATIVE_SYSTEM_CONFIRM},
    {TEXT("window"), NATIVE_WINDOW_CREATE, NATIVE_WINDOW_SET_FILTER},
    {TEXT("draw"), NATIVE_DRAW_CLEAR, NATIVE_DRAW_TEXT},
    {TEXT("image"), NATIVE_IMAGE_CREATE, NATIVE_IMAGE_PALETTE},
    {TEXT("canvas"), NATIVE_CANVAS_CREATE, NATIVE_CANVAS_TO_IMAGE},
    {TEXT("camera"), NATIVE_CAMERA_CREATE, NATIVE_CAMERA_MOUSE},
    {TEXT("font"), NATIVE_FONT_DEFAULT, NATIVE_FONT_MEASURE},
    {TEXT("blit"), NATIVE_BLIT_PUSH_RECT, NATIVE_BLIT_TRAIL},
    {TEXT("physics"), NATIVE_PHYSICS_WORLD, NATIVE_PHYSICS_MOVE_AND_SLIDE},
    {TEXT("audio"), NATIVE_AUDIO_START, NATIVE_AUDIO_RENDER},
    {TEXT("input"), NATIVE_INPUT_KEY_DOWN, NATIVE_INPUT_CANCEL_CAPTURE},
    {TEXT("animation"), NATIVE_ANIMATION_CREATE, NATIVE_ANIMATION_SET_PROGRESS},
    {TEXT("tween"), NATIVE_TWEEN_PROPERTY, NATIVE_TWEEN_FINISHED},
    {TEXT("tilemap"), NATIVE_TILEMAP_CREATE, NATIVE_TILEMAP_INSTANTIATE},
    {TEXT("pathfinding"), NATIVE_PATHFINDING_GRID, NATIVE_PATHFINDING_REACHABLE},
    {TEXT("particles"), NATIVE_PARTICLES_CREATE, NATIVE_PARTICLES_TRAIL},
    {TEXT("ui"), NATIVE_UI_PANEL, NATIVE_UI_SET_THEME},
    {TEXT("scene"), NATIVE_SCENE_ADD, NATIVE_SCENE_TRANSITION},
    {TEXT("net"), NATIVE_NET_SERVER, NATIVE_NET_REJECTED},
    {TEXT("rpc"), NATIVE_RPC_REGISTER, NATIVE_RPC_BROADCAST},
    {TEXT("steam"), NATIVE_STEAM_INIT, NATIVE_STEAM_INPUT_STOP},
    {TEXT("tcp"), NATIVE_TCP_LISTEN, NATIVE_TCP_SHUTDOWN},
    {TEXT("udp"), NATIVE_UDP_BIND, NATIVE_UDP_RECEIVE},
    {TEXT("socket"), NATIVE_SOCKET_LOCAL, NATIVE_SOCKET_PEER},
    {TEXT("http"), NATIVE_HTTP_START, NATIVE_HTTP_CANCEL},
    {TEXT("ws"), NATIVE_WS_OPEN, NATIVE_WS_CLOSE},
#ifdef BLIT_ENABLE_LOCALE
    {TEXT("locale"), NATIVE_LOCALE_LOAD, NATIVE_LOCALE_UNBIND},
#endif
    {TEXT("test"), NATIVE_TEST_RUN, NATIVE_TEST_RUN},
    {TEXT("xpack"), NATIVE_XPACK_MOUNT, NATIVE_XPACK_ADD_SCENE},
    {TEXT("monitor"), NATIVE_MONITOR_COUNT, NATIVE_MONITOR_EVENTS},
    {TEXT("resource"), NATIVE_RESOURCE_VALID, NATIVE_RESOURCE_INFO},
    {TEXT("runtime"), NATIVE_RUNTIME_MEASURE, NATIVE_RUNTIME_STATS},
    {TEXT("debug"), NATIVE_DEBUG_DRAW_CAMERA, NATIVE_DEBUG_DRAW_ENTITIES},
};

const NativeLibrary *native_libraries(size_t *count)
{
    *count = sizeof libraries / sizeof *libraries;
    return libraries;
}

const NativeLibrary *native_library(Text name)
{
    for (size_t i = 0; i < sizeof libraries / sizeof *libraries; ++i) {
        if (text_equal(libraries[i].name, name)) {
            return &libraries[i];
        }
    }
    return NULL;
}

NativeLibraryFunction native_library_function_at(const NativeLibrary *library, size_t index)
{
    static const struct { NativeId library, first, last; } additions[] = {
        {NATIVE_MATH_DIV, NATIVE_MATH_MIN, NATIVE_MATH_MOVE_TOWARD_ANGLE},
        {NATIVE_BLIT_PUSH_RECT, NATIVE_BLIT_PATCH, NATIVE_BLIT_PATCH},
        {NATIVE_UI_PANEL, NATIVE_UI_SKIN_PART, NATIVE_UI_SET_VARIATION},
        {NATIVE_UI_PANEL, NATIVE_UI_STACKPANEL, NATIVE_UI_SET_SPLIT_POSITION},
        {NATIVE_UI_PANEL, NATIVE_UI_TABPANEL, NATIVE_UI_SET_CANVAS},
        {NATIVE_UI_PANEL, NATIVE_UI_TOGGLESWITCH, NATIVE_UI_SCROLL_LIMIT},
        {NATIVE_UI_PANEL, NATIVE_UI_SET_VIEWPORT, NATIVE_UI_RESET_VIEWPORT},
        {NATIVE_UI_PANEL, NATIVE_UI_GET_TOOLTIP, NATIVE_UI_GET_TOOLTIP},
        {NATIVE_UI_PANEL, NATIVE_UI_ITEM_ROW, NATIVE_UI_ITEM_ROW},
        {NATIVE_UI_PANEL, NATIVE_UI_VISIBLE_BOUNDS, NATIVE_UI_ALIGNMENT_GUIDES},
        {NATIVE_UI_PANEL, NATIVE_UI_CHECK_BLUEPRINT, NATIVE_UI_CHECK_BLUEPRINT},
        {NATIVE_INPUT_KEY_DOWN, NATIVE_INPUT_MOUSE_CANCELED, NATIVE_INPUT_MOUSE_CANCELED},
        {NATIVE_INPUT_KEY_DOWN, NATIVE_INPUT_DROPPED_FILES, NATIVE_INPUT_DROPPED_FILES},
        {NATIVE_SCENE_ADD, NATIVE_SCENE_GET, NATIVE_SCENE_GET},
        {NATIVE_TILEMAP_CREATE, NATIVE_TILEMAP_RAYCAST, NATIVE_TILEMAP_RAYCAST},
        {NATIVE_GRID_LINE, NATIVE_GRID_CELL_TO_WORLD, NATIVE_GRID_OCCUPIED_CELLS},
        {NATIVE_TEXT_UPPER, NATIVE_TEXT_TRIM, NATIVE_TEXT_PAD_RIGHT},
        {NATIVE_SYSTEM_PLATFORM, NATIVE_SYSTEM_HAS_FEATURE, NATIVE_SYSTEM_FEATURES},
        {NATIVE_SYSTEM_PLATFORM, NATIVE_SYSTEM_START_INSTANCE, NATIVE_SYSTEM_STOP_INSTANCE},
        {NATIVE_UI_PANEL, NATIVE_UI_SELECT_ON_FOCUS, NATIVE_UI_SELECT_ON_FOCUS},
        {NATIVE_UI_PANEL, NATIVE_UI_SET_CHOICES, NATIVE_UI_SAVE_DEFINITIONS},
        {NATIVE_ANIMATION_CREATE, NATIVE_ANIMATION_SEQUENCE, NATIVE_ANIMATION_SPEED},
        {NATIVE_UI_PANEL, NATIVE_UI_ANIMATEDIMAGE, NATIVE_UI_ANIMATOR},
        {NATIVE_UI_PANEL, NATIVE_UI_COLORPICKER_MODES, NATIVE_UI_COLORPICKER_MODE},
        {NATIVE_WINDOW_CREATE, NATIVE_WINDOW_GET_SCALE, NATIVE_WINDOW_GET_FPS_CAP},
        {NATIVE_FONT_DEFAULT, NATIVE_FONT_HAS_GLYPH, NATIVE_FONT_METRICS},
        {NATIVE_FONT_DEFAULT, NATIVE_FONT_TEXTURE_CELLS, NATIVE_FONT_TEXTURE_CELLS},
        {NATIVE_BINARY_CREATE, NATIVE_BINARY_CHECKED, NATIVE_BINARY_LOAD_CHECKED},
        {NATIVE_RESOURCE_VALID, NATIVE_RESOURCE_PRELOAD, NATIVE_RESOURCE_TAKE_PRELOADED},
        {NATIVE_RESOURCE_VALID, NATIVE_RESOURCE_WATCH, NATIVE_RESOURCE_UNWATCH},
        {NATIVE_DEBUG_DRAW_CAMERA, NATIVE_DEBUG_DRAW_PERFORMANCE, NATIVE_DEBUG_DRAW_PERFORMANCE},
        {NATIVE_NET_SERVER, NATIVE_NET_PEERS, NATIVE_NET_PEERS},
        {NATIVE_XPACK_MOUNT, NATIVE_XPACK_INSPECT, NATIVE_XPACK_MOUNTED},
#ifdef BLIT_ENABLE_LOCALE
        {NATIVE_LOCALE_LOAD, NATIVE_LOCALE_LANGUAGES, NATIVE_LOCALE_HAS_TEXT},
#endif
    };
    size_t count = (size_t)(library->last - library->first) + 1;
    if (index < count) {
        NativeId id = (NativeId)(library->first + index);
        if (id == NATIVE_LEGACY_FONT_CREATE) id = NATIVE_FONT_CREATE;
        if (id == NATIVE_LEGACY_FONT_FROM_IMAGE) id = NATIVE_FONT_FROM_IMAGE;
        return (NativeLibraryFunction){id, natives[id].name};
    }
    index -= count;
    for (size_t i = 0; i < sizeof additions / sizeof *additions; ++i) {
        if (additions[i].library == library->first) {
            count = (size_t)(additions[i].last - additions[i].first) + 1;
            if (index < count) {
                NativeId id = (NativeId)(additions[i].first + index);
                return (NativeLibraryFunction){id, natives[id].name};
            }
            index -= count;
        }
    }
    if (library->first == NATIVE_TILEMAP_CREATE && index == 0) {
        return (NativeLibraryFunction){NATIVE_TILEMAP_LAYER_INDEX, TEXT("layer_index")};
    }
    return (NativeLibraryFunction){.id = NATIVE_COUNT};
}

NativeId native_library_function(const NativeLibrary *library, Text name)
{
    for (size_t i = 0;; ++i) {
        NativeLibraryFunction function = native_library_function_at(library, i);
        if (function.id == NATIVE_COUNT || text_equal(function.name, name)) {
            return function.id;
        }
    }
}

const NativeConstantGroup *native_constant_groups(const NativeLibrary *library, size_t *count)
{
    static const NativeConstant math[] = {
        {TEXT("PI"), {VALUE_FLOAT, {.decimal = 3.14159265358979323846}}, NULL},
        {TEXT("TAU"), {VALUE_FLOAT, {.decimal = 6.28318530717958647693}}, NULL},
        {TEXT("E"), {VALUE_FLOAT, {.decimal = 2.71828182845904523536}}, NULL},
    };
    #define ASCII_GLYPHS " !\"#$%&'()*+,-./0123456789:;<=>?@ABCDEFGHIJKLMNOPQRSTUVWXYZ[\\]^_`abcdefghijklmnopqrstuvwxyz{|}~"
    static const NativeConstant charsets[] = {
        {TEXT("ASCII"), {VALUE_STRING, {.string = TEXT(ASCII_GLYPHS)}},
         "Printable ASCII in code-point order, beginning with space."},
        {TEXT("UPPERCASE"), {VALUE_STRING, {.string = TEXT("ABCDEFGHIJKLMNOPQRSTUVWXYZ")}}, "Uppercase ASCII letters."},
        {TEXT("LOWERCASE"), {VALUE_STRING, {.string = TEXT("abcdefghijklmnopqrstuvwxyz")}}, "Lowercase ASCII letters."},
        {TEXT("DIGITS"), {VALUE_STRING, {.string = TEXT("0123456789")}}, "Decimal digits."},
        {TEXT("ALPHANUMERIC"), {VALUE_STRING, {.string = TEXT(" ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789")}},
         "Space, uppercase letters, lowercase letters, and digits."},
        {TEXT("RAYLIB"), {VALUE_STRING, {.string = TEXT(ASCII_GLYPHS)}},
         "Printable ASCII in Raylib texture-font order, beginning with space."},
    };
    #undef ASCII_GLYPHS
    static const NativeConstantGroup math_group = {TEXT(""), math, sizeof math / sizeof *math};
    static const NativeConstantGroup charset_group = {TEXT("charset"), charsets, sizeof charsets / sizeof *charsets};
    if (library->first == NATIVE_MATH_DIV) {
        *count = 1;
        return &math_group;
    }
    if (library->first == NATIVE_FONT_DEFAULT) {
        *count = 1;
        return &charset_group;
    }
    *count = 0;
    return NULL;
}

const NativeConstantGroup *native_constant_group(const NativeLibrary *library, Text name)
{
    size_t count;
    const NativeConstantGroup *groups = native_constant_groups(library, &count);
    for (size_t i = 0; i < count; ++i) {
        if (text_equal(groups[i].name, name)) return groups + i;
    }
    return NULL;
}

const NativeConstant *native_constant_member(const NativeConstantGroup *group, Text name)
{
    for (size_t i = 0; group && i < group->count; ++i) {
        const NativeConstant *member = group->members + i;
        if (text_equal(member->name, name)) return member;
    }
    return NULL;
}

const NativeEnum *native_enums(size_t *count)
{
    static const Text grid_connectivity[GRID_CONNECTIVITY_COUNT] = {
        [GRID_CARDINAL] = TEXT("CARDINAL"), [GRID_ALL] = TEXT("ALL"),
    };
    static const Text modes[FILE_MODE_COUNT] = {
        [FILE_MODE_READ] = TEXT("READ"), [FILE_MODE_WRITE] = TEXT("WRITE"),
        [FILE_MODE_APPEND] = TEXT("APPEND"), [FILE_MODE_READ_WRITE] = TEXT("READ_WRITE"),
        [FILE_MODE_WRITE_READ] = TEXT("WRITE_READ"), [FILE_MODE_APPEND_READ] = TEXT("APPEND_READ"),
    };
    static const Text platforms[HOST_PLATFORM_COUNT] = {
        [HOST_UNKNOWN] = TEXT("UNKNOWN"), [HOST_LINUX] = TEXT("LINUX"),
        [HOST_WINDOWS] = TEXT("WINDOWS"), [HOST_MACOS] = TEXT("MACOS"), [HOST_WEB] = TEXT("WEB"),
    };
    static const Text architectures[HOST_ARCH_COUNT] = {
        [ARCH_UNKNOWN] = TEXT("UNKNOWN"), [ARCH_X64] = TEXT("X64"), [ARCH_ARM64] = TEXT("ARM64"),
        [ARCH_X86] = TEXT("X86"), [ARCH_ARM32] = TEXT("ARM32"), [ARCH_RISCV64] = TEXT("RISCV64"),
        [ARCH_WASM32] = TEXT("WASM32"), [ARCH_WASM64] = TEXT("WASM64"),
    };
    static const Text body_kinds[PHYSICS_BODY_KIND_COUNT] = {
        [PHYSICS_STATIC] = TEXT("STATIC"), [PHYSICS_DYNAMIC] = TEXT("DYNAMIC"), [PHYSICS_KINEMATIC] = TEXT("KINEMATIC"),
        [PHYSICS_CHARACTER] = TEXT("CHARACTER"),
    };
    static const Text joint_kinds[PHYSICS_JOINT_KIND_COUNT] = {
        [PHYSICS_DISTANCE] = TEXT("DISTANCE"), [PHYSICS_HINGE] = TEXT("HINGE"),
        [PHYSICS_SLIDER] = TEXT("SLIDER"), [PHYSICS_WELD] = TEXT("WELD"),
    };
    static const Text scales[VIEWPORT_MODE_COUNT] = {
        [VIEWPORT_FIT] = TEXT("FIT"), [VIEWPORT_STRETCH] = TEXT("STRETCH"),
        [VIEWPORT_PIXEL_PERFECT] = TEXT("PIXEL_PERFECT"), [VIEWPORT_NONE] = TEXT("NONE"),
        [VIEWPORT_FILL] = TEXT("FILL"),
    };
    static const Text image_formats[IMAGE_FORMAT_COUNT] = {
        [IMAGE_PNG] = TEXT("PNG"), [IMAGE_JPEG] = TEXT("JPEG"),
        [IMAGE_BMP] = TEXT("BMP"), [IMAGE_WEBP] = TEXT("WEBP"),
    };
    static const Text blend_modes[BLEND_MODE_COUNT] = {
        [BLEND_ALPHA] = TEXT("ALPHA"), [BLEND_SCREEN] = TEXT("SCREEN"), [BLEND_ERASE] = TEXT("ERASE"),
        [BLEND_REPLACE] = TEXT("REPLACE"), [BLEND_MULTIPLY] = TEXT("MULTIPLY"), [BLEND_ADD] = TEXT("ADD"),
        [BLEND_SUBTRACT] = TEXT("SUBTRACT"), [BLEND_DARKEN] = TEXT("DARKEN"), [BLEND_LIGHTEN] = TEXT("LIGHTEN"),
        [BLEND_DIFFERENCE] = TEXT("DIFFERENCE"), [BLEND_OVERLAY] = TEXT("OVERLAY"),
    };
    static const Text mask_modes[MASK_MODE_COUNT] = {
        [MASK_ALPHA] = TEXT("ALPHA"), [MASK_INVERSE] = TEXT("INVERSE"), [MASK_STENCIL] = TEXT("STENCIL"),
        [MASK_COLOR] = TEXT("COLOR"),
    };
    static const Text font_alignment[TEXT_ALIGN_COUNT] = {
        [TEXT_ALIGN_LEFT] = TEXT("LEFT"), [TEXT_ALIGN_CENTER] = TEXT("CENTER"), [TEXT_ALIGN_RIGHT] = TEXT("RIGHT"),
    };
    static const Text font_directions[TEXT_DIRECTION_COUNT] = {
        [TEXT_DIRECTION_AUTO] = TEXT("AUTO"), [TEXT_DIRECTION_LTR] = TEXT("LTR"), [TEXT_DIRECTION_RTL] = TEXT("RTL"),
    };
    static const Text audio_filters[AUDIO_FILTER_COUNT] = {
        [AUDIO_EFFECT_LOWPASS] = TEXT("LOWPASS"), [AUDIO_EFFECT_HIGHPASS] = TEXT("HIGHPASS"),
        [AUDIO_EFFECT_BANDPASS] = TEXT("BANDPASS"),
    };
    static const Text audio_finishes[AUDIO_FINISH_NONE] = {
        [AUDIO_FINISH_FINISHED] = TEXT("FINISHED"), [AUDIO_FINISH_STOPPED] = TEXT("STOPPED"),
        [AUDIO_FINISH_ERROR] = TEXT("ERROR"),
    };
    static const Text input_devices[INPUT_DEVICE_COUNT] = {
        [INPUT_KEYBOARD_MOUSE] = TEXT("KEYBOARD_MOUSE"), [INPUT_GAMEPAD] = TEXT("GAMEPAD"),
    };
    static const Text gamepad_types[INPUT_GAMEPAD_TYPE_COUNT] = {
        [SDL_GAMEPAD_TYPE_UNKNOWN] = TEXT("UNKNOWN"), [SDL_GAMEPAD_TYPE_STANDARD] = TEXT("STANDARD"),
        [SDL_GAMEPAD_TYPE_XBOX360] = TEXT("XBOX360"), [SDL_GAMEPAD_TYPE_XBOXONE] = TEXT("XBOXONE"),
        [SDL_GAMEPAD_TYPE_PS3] = TEXT("PS3"), [SDL_GAMEPAD_TYPE_PS4] = TEXT("PS4"), [SDL_GAMEPAD_TYPE_PS5] = TEXT("PS5"),
        [SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO] = TEXT("SWITCH_PRO"),
        [SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT] = TEXT("JOYCON_LEFT"),
        [SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT] = TEXT("JOYCON_RIGHT"),
        [SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR] = TEXT("JOYCON_PAIR"),
        [SDL_GAMEPAD_TYPE_GAMECUBE] = TEXT("GAMECUBE"), [SDL_GAMEPAD_TYPE_STEAM] = TEXT("STEAM"),
    };
    static const Text cursor_shapes[SDL_SYSTEM_CURSOR_COUNT] = {
        [SDL_SYSTEM_CURSOR_DEFAULT] = TEXT("DEFAULT"), [SDL_SYSTEM_CURSOR_TEXT] = TEXT("TEXT"),
        [SDL_SYSTEM_CURSOR_WAIT] = TEXT("WAIT"), [SDL_SYSTEM_CURSOR_CROSSHAIR] = TEXT("CROSSHAIR"),
        [SDL_SYSTEM_CURSOR_PROGRESS] = TEXT("PROGRESS"), [SDL_SYSTEM_CURSOR_NWSE_RESIZE] = TEXT("NWSE_RESIZE"),
        [SDL_SYSTEM_CURSOR_NESW_RESIZE] = TEXT("NESW_RESIZE"), [SDL_SYSTEM_CURSOR_EW_RESIZE] = TEXT("EW_RESIZE"),
        [SDL_SYSTEM_CURSOR_NS_RESIZE] = TEXT("NS_RESIZE"), [SDL_SYSTEM_CURSOR_MOVE] = TEXT("MOVE"),
        [SDL_SYSTEM_CURSOR_NOT_ALLOWED] = TEXT("NOT_ALLOWED"), [SDL_SYSTEM_CURSOR_POINTER] = TEXT("POINTER"),
        [SDL_SYSTEM_CURSOR_NW_RESIZE] = TEXT("NW_RESIZE"), [SDL_SYSTEM_CURSOR_N_RESIZE] = TEXT("N_RESIZE"),
        [SDL_SYSTEM_CURSOR_NE_RESIZE] = TEXT("NE_RESIZE"), [SDL_SYSTEM_CURSOR_E_RESIZE] = TEXT("E_RESIZE"),
        [SDL_SYSTEM_CURSOR_SE_RESIZE] = TEXT("SE_RESIZE"), [SDL_SYSTEM_CURSOR_S_RESIZE] = TEXT("S_RESIZE"),
        [SDL_SYSTEM_CURSOR_SW_RESIZE] = TEXT("SW_RESIZE"), [SDL_SYSTEM_CURSOR_W_RESIZE] = TEXT("W_RESIZE"),
    };
    static const Text touch_kinds[INPUT_TOUCH_COUNT] = {
        [INPUT_TOUCH_DOWN] = TEXT("DOWN"), [INPUT_TOUCH_MOVE] = TEXT("MOVE"),
        [INPUT_TOUCH_UP] = TEXT("UP"), [INPUT_TOUCH_CANCEL] = TEXT("CANCEL"),
    };
    static const Text animation_directions[ANIMATION_DIRECTION_COUNT] = {
        [ANIMATION_FORWARD] = TEXT("FORWARD"), [ANIMATION_REVERSE] = TEXT("REVERSE"),
        [ANIMATION_PING_PONG] = TEXT("PING_PONG"),
    };
#define EASE_NAMES(name, suffix) \
    [NATIVE_EASE_IN_##suffix - NATIVE_EASE_LINEAR] = TEXT("IN_" #suffix), \
    [NATIVE_EASE_OUT_##suffix - NATIVE_EASE_LINEAR] = TEXT("OUT_" #suffix), \
    [NATIVE_EASE_IN_OUT_##suffix - NATIVE_EASE_LINEAR] = TEXT("IN_OUT_" #suffix)
    enum { EASING_CURVE_COUNT = NATIVE_EASE_IN_OUT_ELASTIC - NATIVE_EASE_LINEAR + 1 };
    static const Text easing_curves[EASING_CURVE_COUNT] = {
        [0] = TEXT("LINEAR"), EASE_FAMILIES(EASE_NAMES),
    };
#undef EASE_NAMES
    static const Text tween_states[TWEEN_STATE_COUNT] = {
        [TWEEN_IDLE] = TEXT("IDLE"), [TWEEN_PLAYING] = TEXT("PLAYING"), [TWEEN_PAUSED] = TEXT("PAUSED"),
        [TWEEN_FINISHED] = TEXT("FINISHED"), [TWEEN_CANCELED] = TEXT("CANCELED"), [TWEEN_STOPPED] = TEXT("STOPPED"),
    };
    static const Text tilemap_projections[TILEMAP_PROJECTION_COUNT] = {
        [TILEMAP_ORTHOGONAL] = TEXT("ORTHOGONAL"), [TILEMAP_ISOMETRIC] = TEXT("ISOMETRIC"),
    };
    static const Text tilemap_formats[TILE_IMPORT_FORMAT_COUNT] = {
        [TILE_IMPORT_AUTO] = TEXT("AUTO"), [TILE_IMPORT_LDTK] = TEXT("LDTK"), [TILE_IMPORT_TILED] = TEXT("TILED"),
    };
    static const Text path_corners[PATH_CORNERS_COUNT] = {
        [PATH_CORNERS_STRICT] = TEXT("STRICT"), [PATH_CORNERS_ONE_OPEN] = TEXT("ONE_OPEN"), [PATH_CORNERS_ALLOW] = TEXT("ALLOW"),
    };
    static const Text particle_shapes[PARTICLE_SHAPE_COUNT] = {
        [PARTICLE_POINT] = TEXT("POINT"), [PARTICLE_RECT] = TEXT("RECT"),
        [PARTICLE_CIRCLE] = TEXT("CIRCLE"), [PARTICLE_POLYGON] = TEXT("POLYGON"),
    };
    static const Text particle_primitives[PARTICLE_PRIMITIVE_COUNT] = {
        [PARTICLE_VISUAL_RECT] = TEXT("RECT"), [PARTICLE_VISUAL_CIRCLE] = TEXT("CIRCLE"),
    };
    static const Text particle_collision_modes[PARTICLE_COLLISION_COUNT] = {
        [PARTICLE_COLLISION_OFF] = TEXT("OFF"), [PARTICLE_COLLISION_BOUNCE] = TEXT("BOUNCE"), [PARTICLE_COLLISION_KILL] = TEXT("KILL"),
    };
    static const Text patch_modes[PATCH_MODE_COUNT] = {TEXT("NINE"), TEXT("HORIZONTAL"), TEXT("VERTICAL")};
    static const Text patch_fills[PATCH_FILL_COUNT] = {TEXT("STRETCH"), TEXT("TILE"), TEXT("NONE")};
    static const Text ui_alignments[UI_ALIGN_COUNT] = {
        [UI_START] = TEXT("START"), [UI_MIDDLE] = TEXT("CENTER"), [UI_END] = TEXT("END"), [UI_STRETCH] = TEXT("STRETCH"),
    };
    static const Text ui_axes[UI_AXIS_COUNT] = {TEXT("HORIZONTAL"), TEXT("VERTICAL")};
    static const Text ui_image_modes[UI_IMAGE_MODE_COUNT] = {
        TEXT("STRETCH"), TEXT("FIT"), TEXT("COVER"), TEXT("CENTER"), TEXT("TILE"),
    };
    static const Text scene_transitions[SCENE_TRANSITION_COUNT] = {
        [SCENE_CROSSFADE] = TEXT("CROSSFADE"), [SCENE_FADE] = TEXT("FADE"), [SCENE_CIRCLE] = TEXT("CIRCLE"),
        [SCENE_WIPE] = TEXT("WIPE"), [SCENE_SLIDE] = TEXT("SLIDE"), [SCENE_PIXELATE] = TEXT("PIXELATE"),
        [SCENE_DISSOLVE] = TEXT("DISSOLVE"),
    };
    static const Text scene_directions[SCENE_DIRECTION_COUNT] = {
        [SCENE_LEFT] = TEXT("LEFT"), [SCENE_RIGHT] = TEXT("RIGHT"), [SCENE_UP] = TEXT("UP"), [SCENE_DOWN] = TEXT("DOWN"),
    };
#ifdef BLIT_ENABLE_LOCALE
    static const Text locale_plural_forms[PLURAL_COUNT] = {
        [PLURAL_ZERO] = TEXT("ZERO"), [PLURAL_ONE] = TEXT("ONE"), [PLURAL_TWO] = TEXT("TWO"),
        [PLURAL_FEW] = TEXT("FEW"), [PLURAL_MANY] = TEXT("MANY"), [PLURAL_OTHER] = TEXT("OTHER"),
    };
#endif
    static const Text http_methods[HTTP_METHOD_COUNT] = {
        [HTTP_GET] = TEXT("GET"), [HTTP_HEAD] = TEXT("HEAD"), [HTTP_POST] = TEXT("POST"), [HTTP_PUT] = TEXT("PUT"),
        [HTTP_PATCH] = TEXT("PATCH"), [HTTP_DELETE] = TEXT("DELETE"), [HTTP_OPTIONS] = TEXT("OPTIONS"),
    };
    static const Text tcp_states[TCP_STATE_COUNT] = {
        [TCP_CONNECTING] = TEXT("CONNECTING"), [TCP_CONNECTED] = TEXT("CONNECTED"),
    };
    static const Text ws_states[WS_STATE_COUNT] = {
        [WS_CONNECTING] = TEXT("CONNECTING"), [WS_OPEN] = TEXT("OPEN"),
        [WS_CLOSING] = TEXT("CLOSING"), [WS_CLOSED] = TEXT("CLOSED"),
    };
    static const Text ws_message_kinds[WEB_MESSAGE_KIND_COUNT] = {
        [WEB_TEXT] = TEXT("TEXT"), [WEB_BINARY] = TEXT("BINARY"), [WEB_CLOSE] = TEXT("CLOSE"),
    };
    static const Text net_states[NET_STATE_COUNT] = {
        [NET_STATE_CONNECTING] = TEXT("CONNECTING"), [NET_STATE_CONNECTED] = TEXT("CONNECTED"),
        [NET_STATE_DISCONNECTING] = TEXT("DISCONNECTING"), [NET_STATE_DISCONNECTED] = TEXT("DISCONNECTED"),
    };
    static const Text file_origins[FILE_ORIGIN_COUNT] = {
        [FILE_ORIGIN_START] = TEXT("START"), [FILE_ORIGIN_CURRENT] = TEXT("CURRENT"), [FILE_ORIGIN_END] = TEXT("END"),
    };
    static const Text file_kinds[FILE_KIND_COUNT] = {
        [FILE_REGULAR] = TEXT("FILE"), [FILE_DIRECTORY] = TEXT("DIRECTORY"), [FILE_OTHER] = TEXT("OTHER"),
    };
    static const Text binary_endians[BINARY_ENDIAN_COUNT] = {
        [BINARY_LITTLE] = TEXT("LITTLE"), [BINARY_BIG] = TEXT("BIG"),
    };
    static const Text compression_formats[COMPRESSION_INVALID] = {
        [COMPRESSION_AUTO] = TEXT("AUTO"), [COMPRESSION_ZSTD] = TEXT("ZSTD"), [COMPRESSION_GZIP] = TEXT("GZIP"),
        [COMPRESSION_ZIP] = TEXT("ZIP"), [COMPRESSION_STORE] = TEXT("STORE"),
    };
    static const Text noise_kinds[] = {
        [NATIVE_NOISE_PERLIN - NATIVE_NOISE_PERLIN] = TEXT("PERLIN"),
        [NATIVE_NOISE_SIMPLEX - NATIVE_NOISE_PERLIN] = TEXT("SIMPLEX"),
        [NATIVE_NOISE_CELLULAR - NATIVE_NOISE_PERLIN] = TEXT("CELLULAR"),
        [NATIVE_NOISE_VALUE - NATIVE_NOISE_PERLIN] = TEXT("VALUE"),
    };
    static const Text monitor_orientations[] = {
        [SDL_ORIENTATION_UNKNOWN] = TEXT("UNKNOWN"), [SDL_ORIENTATION_LANDSCAPE] = TEXT("LANDSCAPE"),
        [SDL_ORIENTATION_LANDSCAPE_FLIPPED] = TEXT("LANDSCAPE_FLIPPED"), [SDL_ORIENTATION_PORTRAIT] = TEXT("PORTRAIT"),
        [SDL_ORIENTATION_PORTRAIT_FLIPPED] = TEXT("PORTRAIT_FLIPPED"),
    };
    static const Text monitor_events[MONITOR_CHANGE_COUNT] = {
        [MONITOR_CONNECTED] = TEXT("CONNECTED"), [MONITOR_DISCONNECTED] = TEXT("DISCONNECTED"),
        [MONITOR_MOVED] = TEXT("MOVED"), [MONITOR_ORIENTATION_CHANGED] = TEXT("ORIENTATION_CHANGED"),
        [MONITOR_DESKTOP_MODE_CHANGED] = TEXT("DESKTOP_MODE_CHANGED"), [MONITOR_MODE_CHANGED] = TEXT("MODE_CHANGED"),
        [MONITOR_SCALE_CHANGED] = TEXT("SCALE_CHANGED"), [MONITOR_USABLE_BOUNDS_CHANGED] = TEXT("USABLE_BOUNDS_CHANGED"),
        [MONITOR_WINDOW_CHANGED] = TEXT("WINDOW_CHANGED"),
    };
    static const Text window_modes[WINDOW_MODE_COUNT] = {
        [WINDOW_MODE_WINDOWED] = TEXT("WINDOWED"), [WINDOW_MODE_BORDERLESS] = TEXT("BORDERLESS"),
        [WINDOW_MODE_FULLSCREEN] = TEXT("FULLSCREEN"),
    };
    static const Text tilemap_layer_kinds[TILE_LAYER_KIND_COUNT] = {
        [TILE_LAYER_TILES] = TEXT("TILES"), [TILE_LAYER_AUTO_TILES] = TEXT("AUTO_TILES"),
        [TILE_LAYER_INT_GRID] = TEXT("INT_GRID"), [TILE_LAYER_ENTITIES] = TEXT("ENTITIES"),
        [TILE_LAYER_IMAGE] = TEXT("IMAGE"), [TILE_LAYER_GROUP] = TEXT("GROUP"),
    };
    static const Text tilemap_entity_kinds[TILE_ENTITY_KIND_COUNT] = {
        [TILE_ENTITY_ENTITY] = TEXT("ENTITY"), [TILE_ENTITY_RECTANGLE] = TEXT("RECTANGLE"),
        [TILE_ENTITY_ELLIPSE] = TEXT("ELLIPSE"), [TILE_ENTITY_POINT] = TEXT("POINT"),
        [TILE_ENTITY_POLYGON] = TEXT("POLYGON"), [TILE_ENTITY_POLYLINE] = TEXT("POLYLINE"),
        [TILE_ENTITY_TILE] = TEXT("TILE"), [TILE_ENTITY_TEXT] = TEXT("TEXT"),
    };
    static const Text tilemap_navigation_blocks[TILE_NAVIGATION_BLOCK_COUNT] = {
        [TILE_NAVIGATION_NEVER] = TEXT("NEVER"), [TILE_NAVIGATION_OCCUPIED] = TEXT("OCCUPIED"),
        [TILE_NAVIGATION_EMPTY] = TEXT("EMPTY"), [TILE_NAVIGATION_SOLID] = TEXT("SOLID"),
    };
    static const Text window_filters[VIEWPORT_FILTER_COUNT] = {
        [VIEWPORT_FILTER_NEAREST] = TEXT("NEAREST"), [VIEWPORT_FILTER_LINEAR] = TEXT("LINEAR"),
    };
    static const Text window_events[WINDOW_CHANGE_COUNT] = {
        [WINDOW_FOCUS_GAINED] = TEXT("FOCUS_GAINED"), [WINDOW_FOCUS_LOST] = TEXT("FOCUS_LOST"),
        [WINDOW_RESIZED] = TEXT("RESIZED"), [WINDOW_PIXEL_SIZE_CHANGED] = TEXT("PIXEL_SIZE_CHANGED"),
        [WINDOW_MONITOR_CHANGED] = TEXT("MONITOR_CHANGED"), [WINDOW_CLOSE_REQUESTED] = TEXT("CLOSE_REQUESTED"),
    };
    static const NativeEnum constants[] = {
        {NATIVE_FS_OPEN, TEXT("mode"), TYPE_FILE_MODE, modes, FILE_MODE_COUNT},
        {NATIVE_FS_OPEN, TEXT("origin"), TYPE_FILE_ORIGIN, file_origins, FILE_ORIGIN_COUNT},
        {NATIVE_FS_OPEN, TEXT("kind"), TYPE_FILE_KIND, file_kinds, FILE_KIND_COUNT},
        {NATIVE_BINARY_CREATE, TEXT("endian"), TYPE_BINARY_ENDIAN, binary_endians, BINARY_ENDIAN_COUNT},
        {NATIVE_COMPRESS_ENCODE, TEXT("format"), TYPE_COMPRESSION_FORMAT, compression_formats, COMPRESSION_INVALID},
        {NATIVE_NOISE_PERLIN, TEXT("kind"), TYPE_NOISE_KIND, noise_kinds, sizeof noise_kinds / sizeof *noise_kinds},
        {NATIVE_MONITOR_COUNT, TEXT("orientation"), TYPE_MONITOR_ORIENTATION, monitor_orientations,
         sizeof monitor_orientations / sizeof *monitor_orientations},
        {NATIVE_MONITOR_COUNT, TEXT("event_kind"), TYPE_MONITOR_EVENT_KIND, monitor_events, MONITOR_CHANGE_COUNT},
        {NATIVE_SYSTEM_PLATFORM, TEXT("platform"), TYPE_PLATFORM_ID, platforms, HOST_PLATFORM_COUNT},
        {NATIVE_SYSTEM_PLATFORM, TEXT("architecture"), TYPE_ARCHITECTURE_ID, architectures, HOST_ARCH_COUNT},
        {NATIVE_PHYSICS_WORLD, TEXT("body"), TYPE_PHYSICS_BODY_KIND, body_kinds, PHYSICS_BODY_KIND_COUNT},
        {NATIVE_PHYSICS_WORLD, TEXT("joint"), TYPE_PHYSICS_JOINT_KIND, joint_kinds, PHYSICS_JOINT_KIND_COUNT},
        {NATIVE_WINDOW_CREATE, TEXT("scale"), TYPE_WINDOW_SCALE, scales, VIEWPORT_MODE_COUNT},
        {NATIVE_WINDOW_CREATE, TEXT("mode"), TYPE_WINDOW_MODE, window_modes, WINDOW_MODE_COUNT},
        {NATIVE_WINDOW_CREATE, TEXT("filter"), TYPE_WINDOW_FILTER, window_filters, VIEWPORT_FILTER_COUNT},
        {NATIVE_WINDOW_CREATE, TEXT("event_kind"), TYPE_WINDOW_EVENT_KIND, window_events, WINDOW_CHANGE_COUNT},
        {NATIVE_IMAGE_CREATE, TEXT("format"), TYPE_IMAGE_FORMAT, image_formats, IMAGE_FORMAT_COUNT},
        {NATIVE_BLIT_PUSH_RECT, TEXT("blend_mode"), TYPE_BLEND_MODE, blend_modes, BLEND_MODE_COUNT},
        {NATIVE_BLIT_PUSH_RECT, TEXT("mask_mode"), TYPE_MASK_MODE, mask_modes, MASK_MODE_COUNT},
        {NATIVE_FONT_DEFAULT, TEXT("align"), TYPE_FONT_ALIGN, font_alignment, TEXT_ALIGN_COUNT},
        {NATIVE_FONT_DEFAULT, TEXT("direction"), TYPE_FONT_DIRECTION, font_directions, TEXT_DIRECTION_COUNT},
        {NATIVE_AUDIO_START, TEXT("filter"), TYPE_AUDIO_FILTER, audio_filters, AUDIO_FILTER_COUNT},
        {NATIVE_AUDIO_START, TEXT("finish_reason"), TYPE_AUDIO_FINISH_REASON, audio_finishes, AUDIO_FINISH_NONE},
        {NATIVE_INPUT_KEY_DOWN, TEXT("device_type"), TYPE_INPUT_DEVICE, input_devices, INPUT_DEVICE_COUNT},
        {NATIVE_INPUT_KEY_DOWN, TEXT("gamepad_type"), TYPE_GAMEPAD_TYPE, gamepad_types, INPUT_GAMEPAD_TYPE_COUNT},
        {NATIVE_INPUT_KEY_DOWN, TEXT("cursor_shape"), TYPE_CURSOR_SHAPE, cursor_shapes, SDL_SYSTEM_CURSOR_COUNT},
        {NATIVE_INPUT_KEY_DOWN, TEXT("touch_kind"), TYPE_TOUCH_KIND, touch_kinds, INPUT_TOUCH_COUNT},
        {NATIVE_ANIMATION_CREATE, TEXT("direction"), TYPE_ANIMATION_DIRECTION, animation_directions, ANIMATION_DIRECTION_COUNT},
        {NATIVE_EASE_LINEAR, TEXT("curve"), TYPE_EASING_CURVE, easing_curves, EASING_CURVE_COUNT},
        {NATIVE_TWEEN_PROPERTY, TEXT("state"), TYPE_TWEEN_STATE, tween_states, TWEEN_STATE_COUNT},
        {NATIVE_TILEMAP_CREATE, TEXT("projection"), TYPE_TILEMAP_PROJECTION, tilemap_projections, TILEMAP_PROJECTION_COUNT},
        {NATIVE_TILEMAP_CREATE, TEXT("format"), TYPE_TILEMAP_FORMAT, tilemap_formats, TILE_IMPORT_FORMAT_COUNT},
        {NATIVE_TILEMAP_CREATE, TEXT("layer_type"), TYPE_TILEMAP_LAYER_KIND, tilemap_layer_kinds, TILE_LAYER_KIND_COUNT},
        {NATIVE_TILEMAP_CREATE, TEXT("layer_kind"), TYPE_TILEMAP_LAYER_KIND, tilemap_layer_kinds, TILE_LAYER_KIND_COUNT},
        {NATIVE_TILEMAP_CREATE, TEXT("entity_kind"), TYPE_TILEMAP_ENTITY_KIND, tilemap_entity_kinds, TILE_ENTITY_KIND_COUNT},
        {NATIVE_TILEMAP_CREATE, TEXT("navigation_block"), TYPE_TILEMAP_NAVIGATION_BLOCK,
            tilemap_navigation_blocks, TILE_NAVIGATION_BLOCK_COUNT},
        {NATIVE_PATHFINDING_GRID, TEXT("corners"), TYPE_PATH_CORNERS, path_corners, PATH_CORNERS_COUNT},
        {NATIVE_PARTICLES_CREATE, TEXT("shape_type"), TYPE_PARTICLE_SHAPE, particle_shapes, PARTICLE_SHAPE_COUNT},
        {NATIVE_PARTICLES_CREATE, TEXT("primitive"), TYPE_PARTICLE_PRIMITIVE, particle_primitives, PARTICLE_PRIMITIVE_COUNT},
        {NATIVE_PARTICLES_CREATE, TEXT("collision_mode"), TYPE_PARTICLE_COLLISION_MODE, particle_collision_modes, PARTICLE_COLLISION_COUNT},
        {NATIVE_NINEPATCH, TEXT("mode"), TYPE_PATCH_MODE, patch_modes, PATCH_MODE_COUNT},
        {NATIVE_NINEPATCH, TEXT("fill"), TYPE_PATCH_FILL, patch_fills, PATCH_FILL_COUNT},
        {NATIVE_UI_PANEL, TEXT("part"), TYPE_UI_PART, ui_part_names, UI_PART_COUNT},
        {NATIVE_UI_PANEL, TEXT("state"), TYPE_UI_PART_STATE, ui_part_state_names, UI_PART_STATE_COUNT},
        {NATIVE_UI_PANEL, TEXT("axis"), TYPE_UI_AXIS, ui_axes, UI_AXIS_COUNT},
        {NATIVE_UI_PANEL, TEXT("image_mode"), TYPE_UI_IMAGE_MODE, ui_image_modes, UI_IMAGE_MODE_COUNT},
        {NATIVE_UI_PANEL, TEXT("align"), TYPE_UI_ALIGN, ui_alignments, UI_ALIGN_COUNT},
        {NATIVE_UI_PANEL, TEXT("control"), TYPE_UI_CONTROL, ui_control_names, UI_CONTROL_COUNT},
        {NATIVE_GRID_LINE, TEXT("connectivity"), TYPE_GRID_CONNECTIVITY, grid_connectivity, GRID_CONNECTIVITY_COUNT},
        {NATIVE_SCENE_ADD, TEXT("transition_type"), TYPE_SCENE_TRANSITION, scene_transitions, SCENE_TRANSITION_COUNT},
        {NATIVE_SCENE_ADD, TEXT("direction"), TYPE_SCENE_DIRECTION, scene_directions, SCENE_DIRECTION_COUNT},
        {NATIVE_HTTP_START, TEXT("method"), TYPE_HTTP_METHOD, http_methods, HTTP_METHOD_COUNT},
        {NATIVE_TCP_LISTEN, TEXT("state"), TYPE_TCP_STATE, tcp_states, TCP_STATE_COUNT},
        {NATIVE_WS_OPEN, TEXT("state"), TYPE_WS_STATE, ws_states, WS_STATE_COUNT},
        {NATIVE_WS_OPEN, TEXT("message_kind"), TYPE_WS_MESSAGE_KIND, ws_message_kinds, WEB_MESSAGE_KIND_COUNT},
        {NATIVE_NET_SERVER, TEXT("state"), TYPE_NET_STATE, net_states, NET_STATE_COUNT},
#ifdef BLIT_ENABLE_LOCALE
        {NATIVE_LOCALE_LOAD, TEXT("plural_form"), TYPE_LOCALE_PLURAL_FORM, locale_plural_forms, PLURAL_COUNT},
#endif
    };
    *count = sizeof constants / sizeof *constants;
    return constants;
}

Text native_input_option(NativeId id, size_t parameter, size_t index)
{
    if (parameter == 0 && id >= NATIVE_INPUT_KEY_DOWN && id <= NATIVE_INPUT_KEY_RELEASED) {
        return input_control_name(CONTROL_KEY, index);
    }
    if (parameter == 0 && id >= NATIVE_INPUT_MOUSE_DOWN && id <= NATIVE_INPUT_MOUSE_RELEASED) {
        return input_control_name(CONTROL_MOUSE, index);
    }
    if (parameter == 1 && ((id >= NATIVE_INPUT_GAMEPAD_DOWN && id <= NATIVE_INPUT_GAMEPAD_RELEASED) ||
                           id == NATIVE_INPUT_GAMEPAD_LABEL)) {
        return input_control_name(CONTROL_PAD_BUTTON, index);
    }
    if (parameter == 1 && id == NATIVE_INPUT_GAMEPAD_AXIS) {
        return input_control_name(CONTROL_PAD_AXIS, index);
    }
    return (Text){0};
}

const NativeEnum *native_enum(Type type)
{
    size_t count;
    const NativeEnum *enums = native_enums(&count);
    for (size_t i = 0; i < count; ++i) {
        if (enums[i].type == type) {
            return &enums[i];
        }
    }
    return NULL;
}

const NativeLibrary *native_enum_library(const NativeEnum *enumeration)
{
    for (size_t i = 0; i < sizeof libraries / sizeof *libraries; ++i) {
        if (libraries[i].first == enumeration->start) {
            return &libraries[i];
        }
    }
    return NULL;
}

const NativeEnum *native_enum_group(const NativeLibrary *library, Text group)
{
    size_t count;
    const NativeEnum *enums = native_enums(&count);
    for (size_t i = 0; i < count; ++i) {
        if (library->first == enums[i].start && text_equal(group, enums[i].group)) {
            return &enums[i];
        }
    }
    return NULL;
}

Text native_enum_member_name(const NativeEnum *enumeration, int64_t value)
{
    return value >= 0 && (uint64_t)value < enumeration->count ? enumeration->names[value] : (Text){0};
}

bool native_enum_member_value(const NativeEnum *enumeration, Text name, int64_t *value)
{
    if (enumeration->type == TYPE_WINDOW_SCALE && text_equal(name, text_from_cstr("COVER"))) {
        name = enumeration->names[VIEWPORT_FILL];
    }
    for (size_t i = 0; i < enumeration->count; ++i) {
        if (enumeration->names[i].length && text_equal(enumeration->names[i], name)) {
            *value = (int64_t)i;
            return true;
        }
    }
    return false;
}

const char *native_convert_enum(const Types *types, Type type, Value input, Value *result)
{
    Type source = value_type(input);
    Text name = {0};
    int64_t integer = 0;
    if (source == TYPE_STRING) {
        name = value_string_text(input);
    } else if (!type_is_number(source)) {
        return "expected a string or number";
    } else if (!value_as_integer(input, &integer)) {
        return "expected a whole number in signed 64-bit range";
    }

    const NativeEnum *native = native_enum(type);
    size_t count = native ? native->count : 0;
    const EnumMember *members = native ? NULL : types_enum_members(types, type, &count);
    for (size_t i = 0; i < count; ++i) {
        Text member = native ? native->names[i] : members[i].name;
        int64_t number = native ? (int64_t)i : members[i].value;
        if (member.length && (source == TYPE_STRING ? text_equal(name, member) : integer == number)) {
            *result = (Value){VALUE_ENUM, {.enumeration = {type, number}}};
            return NULL;
        }
    }
    return source == TYPE_STRING ? "unknown member name" : "undeclared numeric value";
}

Type native_constant(const NativeLibrary *library, Text group, Text name, Value *result)
{
    const NativeEnum *enumeration = native_enum_group(library, group);
    if (!enumeration) {
        return TYPE_INFER;
    }
    int64_t value;
    if (native_enum_member_value(enumeration, name, &value)) {
        *result = (Value){VALUE_ENUM, {.enumeration = {enumeration->type, value}}};
    }
    return enumeration->type;
}

NativeId native_enum_type_method(Text name)
{
    for (NativeId id = NATIVE_ENUM_NAMES; id <= NATIVE_ENUM_CONTAINS; ++id) {
        if (text_equal(natives[id].name, name)) {
            return id;
        }
    }
    return NATIVE_COUNT;
}

static const NativeMember timer_members[] = {
    [TIMER_FINISHED] = {.name = TEXT("finished"), .type = TYPE_SIGNAL},
    [TIMER_RUNNING] = {.name = TEXT("running"), .type = TYPE_BOOL},
    [TIMER_DURATION] = {.name = TEXT("duration"), .type = TYPE_NUMBER},
    [TIMER_REPEAT] = {.name = TEXT("repeat"), .type = TYPE_BOOL},
    [TIMER_UNSCALED] = {.name = TEXT("unscaled"), .type = TYPE_BOOL},
};

static const Text signal_methods[] = {
    [SIGNAL_CONNECT] = TEXT("connect"), [SIGNAL_DISCONNECT] = TEXT("disconnect"), [SIGNAL_EMIT] = TEXT("emit"),
};

const ParameterInfo native_signal_listener = {.name = TEXT("listener"), .type = TYPE_FN};

static const NativeMember tile_room_members[] = {
    [TILE_ROOM_MAP] = {.name = TEXT("map"), .type = TYPE_TILEMAP},
    [TILE_ROOM_DATA] = {.name = TEXT("data"), .type = TYPE_DICT},
    [TILE_ROOM_INDEX] = {.name = TEXT("index"), .type = TYPE_INT},
};

Type native_timer_member(Text name, TimerMember *result)
{
    for (size_t i = 0; i < sizeof timer_members / sizeof *timer_members; ++i) {
        if (text_equal(name, timer_members[i].name)) {
            *result = (TimerMember)i;
            return timer_members[i].type;
        }
    }
    return TYPE_INFER;
}

bool native_signal_method(Text name, SignalMethod *result)
{
    for (size_t i = 0; i < sizeof signal_methods / sizeof *signal_methods; ++i) {
        if (text_equal(name, signal_methods[i])) {
            *result = (SignalMethod)i;
            return true;
        }
    }
    return false;
}

static const struct { Type receiver; NativeId first, last; } method_ranges[] = {
    {TYPE_STRING, NATIVE_STRING_EQUALS, NATIVE_STRING_EQUALS},
    {TYPE_DICT, NATIVE_DICT_KEYS, NATIVE_DICT_CONTAINS},
    {TYPE_ARRAY, NATIVE_ARRAY_REVERSE, NATIVE_ARRAY_SORT},
    {TYPE_ENUM, NATIVE_ENUM_NAME, NATIVE_ENUM_NAME},
    {TYPE_VEC2, NATIVE_VEC2_LENGTH_SQUARED, NATIVE_VEC2_REFLECT},
    {TYPE_RECT, NATIVE_RECT_CENTER, NATIVE_RECT_GROW},
    {TYPE_COLOR, NATIVE_COLOR_LERP, NATIVE_COLOR_DARKEN},
    {TYPE_CHECKED_BINARY, NATIVE_CHECKED_READ_U8, NATIVE_CHECKED_SAVE},
};

static NativeMember callable_member(const Native *method)
{
    return (NativeMember){.name = method->name, .type = TYPE_FN, .call_result = method->result,
                          .parameters = method->parameters, .parameter_count = method->parameter_count,
                          .minimum_arguments = method->minimum_arguments};
}

typedef struct {
    NativeId operation;
    bool method;
    UiPropertyId property;
} UiNodeMember;

#define GET(name) {NATIVE_UI_##name, false, UI_PROPERTY_COUNT}
#define CALL(name) {NATIVE_UI_##name, true, UI_PROPERTY_COUNT}
#define CONTROL_GET(name, property) {NATIVE_UI_##name, false, UI_PROP_##property}
#define CONTROL_CALL(name, property) {NATIVE_UI_##name, true, UI_PROP_##property}
static const UiNodeMember ui_node_members[] = {
    GET(NAME), GET(BOUNDS), GET(POSITION), GET(PARENT), GET(CHILD_COUNT),
    CALL(CHILD), CALL(FIND), CALL(LAYOUT), CALL(STYLE), CALL(SET_FONT),
    CALL(SET_THEME), CALL(FOCUS),
    GET(TEXT), CALL(SET_TEXT),
    GET(VALUE), CALL(SET_VALUE), CALL(ACTIVATE),
    GET(SCROLL_OFFSET), GET(SCROLL_LIMIT), CALL(SET_SCROLL),
    CONTROL_GET(SPLIT_POSITION, SPLIT), CONTROL_CALL(SET_SPLIT_POSITION, SPLIT),
    CONTROL_GET(CANVAS_BOUNDS, CANVAS), CONTROL_CALL(SET_CANVAS, CANVAS),
    CONTROL_CALL(SET_CANVAS_TRANSFORM, CANVAS),
    CONTROL_GET(FILE_DIALOG_LOCATION, LOCATION), CONTROL_CALL(SET_FILE_DIALOG_LOCATION, LOCATION),
    CONTROL_GET(ITEM_SELECTION, ITEMS), CONTROL_CALL(SET_ITEMS, ITEMS), CONTROL_CALL(SELECT_ITEM, ITEMS),
    CALL(ITEM_EXPANDED), CALL(SET_ITEM_EXPANDED),
    GET(POPUP_OPEN), CALL(OPEN_POPUP), CALL(CLOSE_POPUP),
    CONTROL_GET(ANIMATOR, ANIMATIONS),
};
#undef CONTROL_CALL
#undef CONTROL_GET
#undef CALL
#undef GET

static Type ui_node_value_type(UiKind kind)
{
    if (kind == UI_CONTROL_COUNT || kind == UI_FILEDIALOG) return TYPE_ANY;
    if (ui_property_applies(kind, UI_PROP_CHECKED) || kind == UI_FOLDPANEL) return TYPE_BOOL;
    if (ui_range_kind(kind)) return TYPE_FLOAT;
    if (ui_property_applies(kind, UI_PROP_COLOR)) return TYPE_COLOR;
    if (kind == UI_TEXTBOX || kind == UI_TEXTAREA) return TYPE_STRING;
    if (kind == UI_OPTIONBUTTON || kind == UI_MENUBUTTON || kind == UI_TABPANEL) return TYPE_INT;
    return TYPE_INFER;
}

static NativeMember ui_node_member_info(UiKind kind, UiNodeMember member)
{
    const Native *native = &natives[member.operation];
    Type type = native->result;
    if (kind != UI_CONTROL_COUNT) {
        if (member.property != UI_PROPERTY_COUNT && !ui_property_applies(kind, member.property))
            return (NativeMember){0};
        switch (member.operation) {
        case NATIVE_UI_TEXT: case NATIVE_UI_SET_TEXT:
            if (!ui_control_has(kind, UI_CONTROL_TEXT) && kind != UI_FOLDPANEL)
                return (NativeMember){0};
            break;
        case NATIVE_UI_VALUE: case NATIVE_UI_SET_VALUE:
            type = ui_node_value_type(kind);
            if (type == TYPE_INFER || (kind == UI_FILEDIALOG && member.method))
                return (NativeMember){0};
            break;
        case NATIVE_UI_ACTIVATE: case NATIVE_UI_FOCUS:
            if (!ui_event_supported(kind, UI_EVENT_FOCUSED)) return (NativeMember){0};
            break;
        case NATIVE_UI_SCROLL_OFFSET: case NATIVE_UI_SCROLL_LIMIT: case NATIVE_UI_SET_SCROLL:
            if (!ui_scroll_viewport(kind) && !ui_is_collection_kind(kind))
                return (NativeMember){0};
            break;
        case NATIVE_UI_ITEM_EXPANDED: case NATIVE_UI_SET_ITEM_EXPANDED:
            if (kind != UI_TREEVIEW) return (NativeMember){0};
            break;
        case NATIVE_UI_POPUP_OPEN: case NATIVE_UI_OPEN_POPUP: case NATIVE_UI_CLOSE_POPUP:
            if (!ui_overlay_kind(kind) || (member.operation == NATIVE_UI_OPEN_POPUP && kind == UI_TOOLTIP))
                return (NativeMember){0};
            break;
        default: break;
        }
    }
    if (!member.method) return (NativeMember){.name = native->name, .type = type};
    NativeMember method = callable_member(native);
    ++method.parameters;
    --method.parameter_count;
    if (method.minimum_arguments) --method.minimum_arguments;
    return method;
}

NativeMember ui_node_member_at(UiKind kind, size_t index, NativeId *operation)
{
    if (index >= sizeof ui_node_members / sizeof *ui_node_members) {
        *operation = NATIVE_COUNT;
        return (NativeMember){0};
    }
    UiNodeMember member = ui_node_members[index];
    *operation = member.operation;
    return ui_node_member_info(kind, member);
}

NativeMember ui_node_member(UiKind kind, Text name, NativeId *operation)
{
    for (size_t i = 0; i < sizeof ui_node_members / sizeof *ui_node_members; ++i) {
        UiNodeMember member = ui_node_members[i];
        if (text_equal(name, natives[member.operation].name)) {
            *operation = member.operation;
            return ui_node_member_info(kind, member);
        }
    }
    *operation = NATIVE_COUNT;
    return (NativeMember){0};
}

NativeMember native_member_at(Type type, size_t index)
{
    Type base = native_enum(type) ? TYPE_ENUM : type_base(type);
    if (game_value_type(base)) {
        size_t count = game_member_count(base);
        if (index < count) {
            return game_member_at(base, index);
        }
        index -= count;
    }
    for (size_t i = 0; i < sizeof method_ranges / sizeof *method_ranges; ++i) {
        if (base == method_ranges[i].receiver &&
            index <= (size_t)(method_ranges[i].last - method_ranges[i].first)) {
            return callable_member(&natives[method_ranges[i].first + index]);
        }
    }
    switch (type_base(type)) {
    case TYPE_DATE: return (NativeMember){.name = date_component_name(index), .type = TYPE_NUMBER};
    case TYPE_TIMER:
        return index < sizeof timer_members / sizeof *timer_members ? timer_members[index] : (NativeMember){0};
    case TYPE_TILE_ROOM:
        return index < sizeof tile_room_members / sizeof *tile_room_members ? tile_room_members[index] :
               (NativeMember){0};
    case TYPE_UI_NODE: {
        if (index >= UI_NODE_BUILTIN_FIELDS) {
            NativeId operation;
            return ui_node_member_at(UI_CONTROL_COUNT, index - UI_NODE_BUILTIN_FIELDS, &operation);
        }
        if (index == UI_EVENT_COUNT) return (NativeMember){.name = TEXT("nodes"), .type = TYPE_UI_REFS};
        if (index == UI_EVENT_COUNT + 1) return (NativeMember){.name = TEXT("refs"), .type = TYPE_UI_REFS};
        return (NativeMember){.name = ui_event_name(index), .type = TYPE_SIGNAL};
    }
    case TYPE_SIGNAL:
        if (index >= sizeof signal_methods / sizeof *signal_methods) return (NativeMember){0};
        if (index == SIGNAL_EMIT) {
            return (NativeMember){.name = signal_methods[index], .type = TYPE_FN, .call_result = TYPE_VOID,
                                  .parameter_count = NO_INDEX};
        }
        return (NativeMember){.name = signal_methods[index], .type = TYPE_FN, .call_result = TYPE_VOID,
                              .parameters = &native_signal_listener, .parameter_count = 1, .minimum_arguments = 1};
    case TYPE_RANDOM_GENERATOR:
        if (index <= NATIVE_RANDOM_SHUFFLE - NATIVE_RANDOM_SEED) {
            return callable_member(&natives[NATIVE_RANDOM_SEED + index]);
        }
        return (NativeMember){0};
    default: return (NativeMember){0};
    }
}

NativeId native_method(Type receiver, Text name)
{
    Type base = native_enum(receiver) ? TYPE_ENUM : type_base(receiver);
    for (size_t i = 0; i < sizeof method_ranges / sizeof *method_ranges; ++i) {
        if (base != TYPE_ANY && base != method_ranges[i].receiver) {
            continue;
        }
        for (NativeId id = method_ranges[i].first; id <= method_ranges[i].last; ++id) {
            if (text_equal(natives[id].name, name)) {
                return id;
            }
        }
    }
    return NATIVE_COUNT;
}

NativeId native_type_constructor(Type type)
{
    if (type <= TYPE_INFER || type >= TYPE_BUILTIN_COUNT) return NATIVE_COUNT;
    Text name = text_from_cstr(type_name(type));
    for (size_t i = 0;; ++i) {
        NativeId id = native_builtin_at(i);
        if (id == NATIVE_COUNT || (natives[id].result == type && text_equal(natives[id].name, name))) return id;
    }
}

static const struct {
    Type type;
    NativeId id;
} static_methods[] = {
#define STATIC_METHOD(type, member, name, params, count, result, target) {TYPE_##type, NATIVE_STATIC_##type##_##member},
#define STATIC_EXISTING(type, id) {TYPE_##type, id},
#include "static_methods.def"
#undef STATIC_EXISTING
#undef STATIC_METHOD
};

NativeId native_static_method_at(Type type, size_t index)
{
    for (size_t i = 0; i < sizeof static_methods / sizeof *static_methods; ++i) {
        if (static_methods[i].type == type && index-- == 0) return static_methods[i].id;
    }
    return NATIVE_COUNT;
}

Type native_static_type(Text name)
{
    Type previous = TYPE_INFER;
    for (size_t i = 0; i < sizeof static_methods / sizeof *static_methods; ++i) {
        Type type = static_methods[i].type;
        if (type != previous && text_equal(name, text_from_cstr(type_name(type)))) return type;
        previous = type;
    }
    return TYPE_INFER;
}

NativeId native_static_method(Type type, Text name)
{
    for (size_t i = 0; i < sizeof static_methods / sizeof *static_methods; ++i) {
        NativeId id = static_methods[i].id;
        if (static_methods[i].type == type && text_equal(name, natives[id].name)) return id;
    }
    return NATIVE_COUNT;
}

NativeId native_static_method_target(NativeId id)
{
    switch (id) {
#define STATIC_METHOD(type, member, name, params, count, result, target) case NATIVE_STATIC_##type##_##member: return target;
#define STATIC_EXISTING(type, id)
#include "static_methods.def"
#undef STATIC_EXISTING
#undef STATIC_METHOD
    default: return NATIVE_COUNT;
    }
}
