#ifndef BLIT_PROGRAM_H
#define BLIT_PROGRAM_H

#include "bytecode.h"

typedef enum { DEFAULTS_UNCHECKED, DEFAULTS_VISITING, DEFAULTS_CHECKED } DefaultCheck;

typedef struct BlueprintAsset BlueprintAsset;
typedef struct BlueprintMutation BlueprintMutation;

typedef struct BlueprintGuard {
    const struct BlueprintGuard *previous;
    const bool *assigned;
} BlueprintGuard;

typedef struct {
    const BlueprintAsset *asset;
    const BlueprintGuard *guard;
    uint32_t node;
    bool named;
    bool property_namespace;
    bool enum_namespace;
    Text enum_name;
    Text enum_member;
    Type data_element;
    bool data_array;
    Text data_schema;
} BlueprintOrigin;

typedef struct {
    BlueprintOrigin origin;
    BlueprintGuard guard;
    Text literal;
} BlueprintBinding;

typedef struct RecordFactory {
    Text name;
    Span span;
    uint32_t function;
    bool exported;
    struct RecordFactory *next;
} RecordFactory;

typedef struct {
    Field *fields;
    RecordShape *shape;
    uint32_t *default_functions;
    DefaultCheck inclusion;
    DefaultCheck check;
    bool includes_fields;
    RecordFactory *factories;
} RecordDefinition;

typedef struct Symbol {
    Text name;
    Span span;
    const Module *module;
    size_t analysis_index;
    Type type;
    uint32_t global;
    uint32_t function;
    bool constant;
    bool exported;
    bool assigned;
    RecordDefinition *record;
    BlueprintBinding *blueprint;
    struct Symbol *next;
} Symbol;

typedef struct Import {
    Text alias;
    const Node *declaration;
    Module *module;
    const NativeLibrary *library;
    struct Import *next;
} Import;

struct Module {
    Source source;
    Text image_path;
    Node *statements;
    Import *imports;
    Symbol *symbols;
    Module *next;
    uint32_t initializer;
    uint32_t shared_enter; // Function index plus one.
    uint32_t shared_exit;
    size_t order_index;
    uint32_t global_first;
    uint32_t global_count;
    int64_t pack;
    bool loading;
};

typedef struct {
    Function **data;
    size_t count;
    size_t capacity;
} Functions;

typedef struct {
    Value *data;
    size_t count;
    size_t capacity;
} Values;

typedef struct {
    Symbol **data;
    size_t count;
    size_t capacity;
} Symbols;

typedef struct {
    Module **data;
    size_t count;
    size_t capacity;
} Modules;

typedef struct {
    Diagnostic *data;
    size_t count;
    size_t capacity;
} Diagnostics;

typedef enum {
    SEMANTIC_VALUE, SEMANTIC_FUNCTION, SEMANTIC_TYPE, SEMANTIC_MEMBER,
    SEMANTIC_MODULE, SEMANTIC_IMPORT_PATH, SEMANTIC_ASSET_PATH,
} SemanticKind;

typedef struct {
    const Source *source;
    Span span;
    const Source *target;
    Span target_span;
    Text name;
    Text documentation;
    const NativeConstant *constant;
    const struct NativeAssetPath *asset_path;
    Text asset_root;
    Type type;
    Type receiver_type;
    Type factory_owner;
    Type enum_conversion;
    unsigned receiver_ui_kind;
    BlueprintOrigin blueprint;
    BlueprintOrigin receiver_blueprint;
    uint32_t blueprint_line;
    SemanticKind kind;
    uint32_t callable;
    size_t visible_until;
    bool native;
    bool declaration;
    bool exported;
    bool record_field;
    bool receiver_method;
} SemanticReference;

typedef struct {
    SemanticReference *data;
    size_t count;
    size_t capacity;
} SemanticReferences;

typedef struct {
    bool (*lookup)(void *context, const char *canonical_path, Text *result);
    void *context;
} ProgramOverlay;

typedef enum {
    LIFECYCLE_ENTER, LIFECYCLE_FIXED_UPDATE, LIFECYCLE_UPDATE, LIFECYCLE_DRAW, LIFECYCLE_EXIT,
    LIFECYCLE_COUNT,
} Lifecycle;

typedef enum {
    SCENE_PAUSE = LIFECYCLE_COUNT, SCENE_RESUME, SCENE_CALLBACK_COUNT
} SceneCallback;

enum { SHARED_ENTER = 1, SHARED_EXIT = 2 };

typedef struct {
    Arena arena;
    Types types;
    Module *modules;
    Modules order;
    Functions functions;
    Symbols globals;
    Values constants;
    Diagnostics warnings;
    SemanticReferences references;
    BlueprintAsset *blueprint_assets;
    BlueprintMutation *blueprint_mutations;
    ProgramOverlay overlay;
    const char *root;
    Module *entry;
    size_t startup_count;
    const Symbol *lifecycle[LIFECYCLE_COUNT];
    Module *borrowed_modules;
    size_t borrowed_order;
    size_t borrowed_functions;
    size_t borrowed_types;
    bool borrowed_root;
    bool analyze;
    bool analyze_assets;
    bool discover_members;
    bool recover_syntax;
    bool debug_info;
    bool from_image;
} Program;

bool program_load(Program *program, const char *entry, const char *root, Diagnostic *diag);
bool program_compile(Program *program, Diagnostic *diag);
bool program_compile_modules(Program *program, Diagnostic *diag);
bool program_prepare_lifecycles(Program *program, Diagnostic *diag);
bool program_scene_callbacks(const Program *program, Module *module,
                             const Symbol *callbacks[SCENE_CALLBACK_COUNT], Diagnostic *diag);
bool program_callbacks(const Program *program, Module *module, const Symbol **callbacks,
                       bool scene, Diagnostic *diag);
Module *program_compiled_scene(const Program *program, Text path, Diagnostic *diag);
bool program_stage_scene(Program *stage, const Program *base, const Types *live_types, Text path,
                         Module **entry, Diagnostic *diag);
void program_commit_extension(Program *program, Program *stage);
bool program_link_pack(Program *stage, const Program *base, const Types *live, Program *pack,
                       int64_t id, Diagnostic *diag);
void program_destroy(Program *program);
bool program_reference(Program *program, Diagnostic *diag, SemanticReference reference);
Symbol *module_symbol(const Module *module, Text name);
const Import *module_import(const Module *module, Text alias);
const RecordFactory *record_factory(const RecordDefinition *record, Text name);

#endif
