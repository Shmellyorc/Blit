#ifndef BLIT_UI_BLUEPRINT_H
#define BLIT_UI_BLUEPRINT_H

#include "file_system.h"
#include "ui_registry.h"

#define UI_BLUEPRINT_SIZE_LIMIT ((size_t)32 * 1024 * 1024)
#define UI_BLUEPRINT_STORAGE_LIMIT ((size_t)96 * 1024 * 1024)
#define UI_BLUEPRINT_NONE UINT32_MAX
enum {
    UI_BLUEPRINT_VERSION = 4, UI_BLUEPRINT_NODE_LIMIT = 65536, UI_BLUEPRINT_STRING_LIMIT = 65536,
    UI_BLUEPRINT_PROPERTY_LIMIT = 524288,
};

typedef enum { UI_BLUEPRINT_IMAGE, UI_BLUEPRINT_FONT, UI_BLUEPRINT_THEME, UI_BLUEPRINT_FILE, UI_BLUEPRINT_DEFINITIONS } UiBlueprintResourceKind;
typedef enum { UI_BLUEPRINT_CHILD, UI_BLUEPRINT_TOOLTIP, UI_BLUEPRINT_ITEM_TEMPLATE } UiBlueprintRelation;

typedef struct {
    UiBlueprintResourceKind kind;
    uint32_t path;
    Rect region;
    bool has_region;
} UiBlueprintResource;

typedef struct {
    uint32_t image;
    NinepatchValue patch;
} UiBlueprintPatch;

typedef struct UiBlueprintItem {
    int64_t id;
    uint32_t text, parent;
    bool disabled, expanded;
} UiBlueprintItem;

typedef struct {
    uint32_t text, color;
    bool colored;
} UiBlueprintTextRun;

typedef struct {
    uint32_t image, slice;
    double duration;
} UiBlueprintAnimationFrame;

typedef struct {
    uint32_t name, count;
    double fps;
    bool loop;
    UiBlueprintAnimationFrame *frames;
} UiBlueprintAnimation;

typedef struct {
    UiPropertyId id;
    union {
        Value value;
        uint32_t index;
        struct {
            uint32_t count;
            union {
                uint32_t *choices;
                UiBlueprintItem *items;
                UiBlueprintTextRun *runs;
                UiBlueprintAnimation *animations;
            };
        } list;
    } as;
} UiBlueprintProperty;

typedef struct {
    UiKind kind;
    UiBlueprintRelation relation;
    uint32_t parent, first_property, property_count;
} UiBlueprintNode;

typedef struct {
    uint32_t name, node, scope;
    bool inherited;
} UiBlueprintReference;

typedef struct {
    uint32_t node, path;
    bool name_overridden;
} UiBlueprintComponent;

typedef enum {
    UI_BLUEPRINT_CONTRACT, UI_BLUEPRINT_BINDINGS, UI_BLUEPRINT_OVERRIDES, UI_BLUEPRINT_LINK_BINDINGS,
    UI_BLUEPRINT_CONTRACT_SOURCE, UI_BLUEPRINT_CONTROL_OVERRIDES, UI_BLUEPRINT_METADATA_KIND_COUNT,
} UiBlueprintMetadataKind;

typedef struct {
    uint32_t node, blob;
    UiBlueprintMetadataKind kind;
} UiBlueprintMetadata;

typedef struct {
    uint32_t end, item_template, template_root;
    uint16_t children;
    bool tooltip;
} UiBlueprintTopology;

typedef struct {
    Arena storage;
    Text *strings;
    UiBlueprintResource *resources;
    UiBlueprintPatch *patches;
    UiBlueprintNode *nodes;
    UiBlueprintProperty *properties;
    UiBlueprintReference *refs;
    UiBlueprintReference *names;
    UiBlueprintComponent *components;
    UiBlueprintTopology *topology;
    FileBytes *blobs;
    UiBlueprintMetadata *metadata;
    uint32_t version, blob_count, metadata_count;
    uint32_t string_count, resource_count, patch_count, node_count, property_count, ref_count, name_count, component_count;
} UiBlueprint;

const char *ui_blueprint_encode(const UiBlueprint *definition, FileBytes *file);
const char *ui_blueprint_decode(const FileBytes *file, UiBlueprint *definition);
const char *ui_blueprint_decode_runtime(const FileBytes *file, UiBlueprint *definition);
const char *ui_blueprint_decode_resources(const FileBytes *file, UiBlueprint *definition);
void ui_blueprint_destroy(UiBlueprint *definition);
uint32_t ui_blueprint_next_component(const UiBlueprint *definition, uint32_t component);
uint32_t ui_blueprint_scope_begin(const UiBlueprint *definition, uint32_t scope);
const UiBlueprintReference *ui_blueprint_reference(const UiBlueprint *definition, uint32_t scope, Text name);
uint32_t ui_blueprint_names_begin(const UiBlueprint *definition, uint32_t scope);
const UiBlueprintReference *ui_blueprint_named_node(const UiBlueprint *definition, uint32_t scope,
                                                    Text name, bool *ambiguous);
const FileBytes *ui_blueprint_metadata(const UiBlueprint *definition, uint32_t node, UiBlueprintMetadataKind kind);

#endif
