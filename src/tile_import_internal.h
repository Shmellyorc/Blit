#ifndef BLIT_TILE_IMPORT_INTERNAL_H
#define BLIT_TILE_IMPORT_INTERNAL_H

#include "tile_import.h"
#include "json.h"

enum { TILE_IMPORT_LIMIT = 64 * 1024 * 1024, TILE_IMPORT_CELL_LIMIT = 16 * 1024 * 1024 };

Value tile_json_get(TileImport *importer, Value object, const char *name);
Value tile_json_at(TileImport *importer, Value array, size_t index);
bool tile_json_count(TileImport *importer, Value array, size_t limit, size_t *count);
bool tile_json_int(TileImport *importer, Value object, const char *name, int64_t fallback,
                   int64_t lower, int64_t upper, int64_t *result);
bool tile_json_number(TileImport *importer, Value object, const char *name, double fallback, double *result);
bool tile_json_bool(TileImport *importer, Value object, const char *name, bool fallback, bool *result);
bool tile_json_pair(TileImport *importer, Value array, Vec2 *result);
bool tile_json_rect(TileImport *importer, Value array, Rect *result);
Text tile_json_text(TileImport *importer, Value object, const char *name);
bool tile_text_is(Text text, const char *expected);
bool tile_import_color(Text text, uint32_t *color);
const char *tile_import_error(TileImport *io, const char *path, const char *failure);
const char *tile_import_detail(TileImport *io, Text path, const char *reason);
const char *tile_import_json(TileImport *importer, const char *path, Value *result);
const char *tile_import_projected_json(TileImport *importer, const char *path, JsonProjection project,
                                       void *context, Value *result);
const char *tile_import_path(const char *referrer, Text relative, char **result);
const char *tile_import_image(TileImport *importer, const char *referrer, Text relative, Image **result);
const char *tile_import_properties(TileImport *importer, Tilemap *map, int64_t layer, int64_t tile,
                                   Value fields, const char *key_field, const char *value_field);
const char *tile_import_property_values(TileImport *importer, Value fields, const char *key_field,
                                        const char *value_field, Value *result);
const char *tile_import_layer_data(TileImport *importer, Tilemap *map, int64_t layer, Value entries);
const char *tile_import_tiled(TileImport *importer, const char *path, Value root,
                              bool automatic, bool unscaled, Tilemap **result);
const char *tile_import_ldtk(TileImport *importer, const char *path, Value root, Text level,
                             bool automatic, bool unscaled, Tilemap **result);

#endif
