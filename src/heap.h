#ifndef BLIT_HEAP_H
#define BLIT_HEAP_H

#include "value.h"
#include "random_state.h"
#include "file_system.h"
#include "animation.h"
#include "tween.h"
#include "ui.h"
#include "network.h"
#include "socket_transport.h"
#include "web_transport.h"

#define UNBOUND_ROOT UINT32_MAX

typedef enum {
    HEAP_OK, HEAP_NO_MEMORY, HEAP_TOO_LARGE, HEAP_NOT_ARRAY, HEAP_STALE,
    HEAP_BORROWED, HEAP_BOUNDS, HEAP_ELEMENT_TYPE, HEAP_DEPENDENT, HEAP_ITERATING,
    HEAP_BAD_ITERATOR, HEAP_NOT_COLLECTION, HEAP_NOT_DICT, HEAP_KEY_TYPE, HEAP_FIXED_FIELDS,
    HEAP_UNCOPYABLE_RESOURCE, HEAP_UNCOPYABLE_FILE, HEAP_UNCOPYABLE_ARCHIVE, HEAP_UNCOPYABLE_TIMER, HEAP_UNCOPYABLE_CANVAS,
    HEAP_UNCOPYABLE_PHYSICS, HEAP_UNCOPYABLE_TWEEN, HEAP_UNCOPYABLE_TILEMAP, HEAP_UNCOPYABLE_PATH_GRID,
    HEAP_UNCOPYABLE_PARTICLE_EMITTER, HEAP_UNCOPYABLE_UI, HEAP_UI_CHILDREN, HEAP_UI_TREE, HEAP_DUPLICATE_KEY,
    HEAP_UNCOPYABLE_TILE_COLLISION,
    HEAP_UNCOPYABLE_TILE_WORLD, HEAP_UNCOPYABLE_ROOM_STREAM, HEAP_UNCOPYABLE_TILE_ROOM,
    HEAP_UNKNOWN_FIELD,
    HEAP_NO_DEFAULT,
    HEAP_MUTATION_GUARDED, HEAP_LIFECYCLE_FAILED, HEAP_LIFECYCLE_REENTRY,
} HeapStatus;

typedef struct {
    uint64_t frame;
    uint32_t slot;
    uint64_t scope;
} RootLocation;

typedef Value (*HeapReadRoot)(void *context, RootLocation location);
typedef bool (*HeapLifecycleCallback)(void *context, Value receiver, uint32_t function, bool entering,
                                      uint64_t *scene);
typedef struct HeapLifecycleGuard {
    ObjectHandle object;
    struct HeapLifecycleGuard *previous;
} HeapLifecycleGuard;

typedef struct {
    const Source *source;
    Span span;
} AllocationSite;

typedef struct {
    ObjectHandle handle;
    ObjectHandle owner;
    RootLocation root;
    uint64_t claim;
    size_t tracked_bytes;
    ValueKind kind;
    AllocationSite allocated;
    AllocationSite released;
    AllocationSite transfer;
    AllocationSite collection;
} HeapAllocation;

typedef struct {
    Value key;
    Value value;
    Type field_type;
    bool owned;
} HeapEntry;

typedef struct {
    ObjectHandle world;
    bool automatic;
    bool unscaled;
} RoomStreamSource;

typedef struct ManagedObject ManagedObject;
typedef struct ArrayIterator ArrayIterator;
typedef struct SignalState SignalState;
typedef struct SignalInfo SignalInfo;
typedef struct AllocationHistory AllocationHistory;
typedef struct OwnershipTrace OwnershipTrace;

typedef struct {
    uint64_t allocations;
    uint64_t releases;
    size_t peak_live;
} HeapMetrics;
typedef struct {
    size_t allocations;
    size_t resources;
    size_t bytes;
} HeapUsage;
typedef struct Archive Archive;
typedef struct CheckedBinary CheckedBinary;
typedef struct SpatialIndex SpatialIndex;
typedef struct PreloadBatch PreloadBatch;
typedef struct Image Image;
typedef struct Canvas Canvas;
typedef struct Camera Camera;
typedef struct Font Font;
typedef struct PhysicsWorld PhysicsWorld;
typedef struct PhysicsBody PhysicsBody;
typedef struct PhysicsJoint PhysicsJoint;
typedef struct Sound Sound;
typedef struct Tilemap Tilemap;
typedef struct TileCollision TileCollision;
typedef struct TileWorld TileWorld;
typedef struct PathGrid PathGrid;
typedef struct ParticleEmitter ParticleEmitter;

typedef struct {
    long double deadline;
    uint64_t period;
    ObjectHandle finished;
    bool repeating;
    bool scaled;
    bool running;
    bool queued;
} TimerState;

typedef struct HeapMutationGuard {
    ObjectHandle object;
    struct HeapMutationGuard *previous;
    ObjectHandle exempt_subtree;
    bool lifecycle_release;
} HeapMutationGuard;

typedef struct HeapRootJournal {
    struct HeapRootJournal *previous;
    uint64_t after_frame;
    uint64_t after_scope;
    size_t count;
    size_t capacity;
    ObjectHandle *overflow;
    ObjectHandle local[16];
    bool incomplete;
} HeapRootJournal;

typedef struct {
    Types types;
    ManagedObject *objects;
    size_t count;
    size_t capacity;
    size_t live;
    uint32_t free_head;
    uint32_t live_head;
    uint64_t last_claim;
    ArrayIterator *iterators;
    size_t iterator_count;
    size_t iterator_capacity;
    uint32_t iterator_free;
    HeapMutationGuard *mutation_guards;
    HeapLifecycleGuard *lifecycle_guards;
    HeapLifecycleCallback lifecycle_callback;
    void *lifecycle_context;
    size_t entered_records;
    HeapRootJournal *root_journals;
    AllocationHistory *history;
    OwnershipTrace *ownership_traces;
    size_t ownership_trace_capacity;
    Camera *cameras;
    size_t history_count;
    size_t history_capacity;
    AllocationSite current_site;
    ObjectHandle last_stale;
    ObjectHandle last_borrowed;
    ValueKind last_stale_kind;
    bool repeated_release;
    bool debug;
    bool history_incomplete;
    bool track_usage; // Set before the first allocation for per-frame profiling.
    HeapMetrics *metrics;
} Heap;

const char *heap_status_message(HeapStatus status);
HeapStatus heap_check(Heap *heap, Value value);
bool heap_mutation_blocked(const Heap *heap, Value value);
bool heap_signal_disconnect_blocked(const Heap *heap, Value value);
bool heap_canvas_mutation_blocked(const Heap *heap, const Canvas *canvas);
HeapStatus heap_guard_collection(Heap *heap, Value collection, HeapMutationGuard *guard);
void heap_unguard_collection(Heap *heap, HeapMutationGuard *guard);
bool heap_reference_live(const Heap *heap, Value value);
void heap_note_stale(const Heap *heap, Diagnostic *diag);
void heap_note_borrowed_release(const Heap *heap, Diagnostic *diag);
void heap_note_temporary_borrow(Heap *heap, Value value, uint64_t frame, AllocationSite site);
HeapStatus heap_value_type(Heap *heap, Value value, Type *type);
HeapStatus heap_record_type(Heap *heap, Value record, Type *type);
const char *heap_coerce(Heap *heap, Value value, Type type, Value *result);
Value heap_borrow(Value value);
HeapStatus heap_lifecycle_complete(Heap *heap, Value owned);
HeapStatus heap_lifecycle_explicit(Heap *heap, Value receiver, uint32_t function, bool *handled);
HeapStatus heap_bind(Heap *heap, RootLocation location, Value prior, Value incoming, Value *result);
HeapStatus heap_return(Heap *heap, uint64_t from, uint64_t caller, Value input, Value *result);
void heap_root_scope(Heap *heap, Value value, uint64_t scope);
HeapStatus heap_free(Heap *heap, Value value);
void heap_release_temporary_collection(Heap *heap, uint64_t frame, Value value);
HeapStatus heap_borrow_temporary_arguments(Heap *heap, Value arguments, uint64_t frame,
                                           HeapReadRoot read_root, void *context);
HeapStatus heap_make_signal(Heap *heap, const SignalInfo *definition, uint64_t frame,
                            AllocationSite site, Value *result);
SignalState *heap_signal(const Heap *heap, ObjectHandle handle);
HeapStatus heap_make_generator(Heap *heap, RandomState seed, uint64_t frame,
                               AllocationSite site, Value *result);
RandomState *heap_generator(Heap *heap, ObjectHandle handle);
HeapStatus heap_make_file(Heap *heap, FileStream file, uint64_t frame, AllocationSite site, Value *result);
HeapStatus heap_get_file(Heap *heap, Value value, FileStream **result);
HeapStatus heap_make_archive(Heap *heap, Archive *archive, uint64_t frame, AllocationSite site, Value *result);
HeapStatus heap_get_archive(Heap *heap, Value value, Archive **result);
HeapStatus heap_make_checked_binary(Heap *heap, CheckedBinary *buffer, uint64_t frame, AllocationSite site, Value *result);
HeapStatus heap_get_checked_binary(Heap *heap, Value value, CheckedBinary **result);
HeapStatus heap_make_spatial_index(Heap *heap, SpatialIndex *index, uint64_t frame, AllocationSite site, Value *result);
HeapStatus heap_get_spatial_index(Heap *heap, Value value, SpatialIndex **result);
HeapStatus heap_make_preload_batch(Heap *heap, PreloadBatch *batch, uint64_t frame, AllocationSite site, Value *result);
HeapStatus heap_get_preload_batch(Heap *heap, Value value, PreloadBatch **result);
HeapStatus heap_make_timer(Heap *heap, TimerState state, const SignalInfo *finished, uint64_t frame,
                           AllocationSite site, Value *result);
TimerState *heap_timer(Heap *heap, ObjectHandle handle);
HeapStatus heap_make_image(Heap *heap, Image *image, uint64_t frame, AllocationSite site, Value *result);
HeapStatus heap_get_image(Heap *heap, Value value, Image **result);
HeapStatus heap_make_canvas(Heap *heap, Canvas *canvas, uint64_t frame, AllocationSite site, Value *result);
HeapStatus heap_get_canvas(Heap *heap, Value value, Canvas **result);
HeapStatus heap_make_camera(Heap *heap, const Camera *camera, uint64_t frame, AllocationSite site, Value *result);
Camera *heap_camera(const Heap *heap, ObjectHandle handle);
HeapStatus heap_get_camera(Heap *heap, Value value, Camera **result);
void heap_update_cameras(Heap *heap, double seconds);
HeapStatus heap_make_font(Heap *heap, Font *font, uint64_t frame, AllocationSite site, Value *result);
HeapStatus heap_get_font(Heap *heap, Value value, Font **result);
HeapStatus heap_make_physics_world(Heap *heap, PhysicsWorld *world, uint64_t frame, AllocationSite site, Value *result);
HeapStatus heap_get_physics_world(Heap *heap, Value value, PhysicsWorld **result);
HeapStatus heap_make_physics_body(Heap *heap, PhysicsBody *body, uint64_t frame, AllocationSite site, Value *result);
HeapStatus heap_get_physics_body(Heap *heap, Value value, PhysicsBody **result);
HeapStatus heap_physics_contact_signal(Heap *heap, Value body, bool ending, const SignalInfo *definition,
                                       uint64_t frame, AllocationSite site, Value *result);
HeapStatus heap_make_physics_joint(Heap *heap, PhysicsJoint *joint, uint64_t frame, AllocationSite site, Value *result);
HeapStatus heap_get_physics_joint(Heap *heap, Value value, PhysicsJoint **result);
HeapStatus heap_make_sound(Heap *heap, Sound *sound, uint64_t frame, AllocationSite site, Value *result);
HeapStatus heap_get_sound(Heap *heap, Value value, Sound **result);
HeapStatus heap_make_animation(Heap *heap, AnimationDef *definition, uint64_t frame, AllocationSite site, Value *result);
HeapStatus heap_get_animation(Heap *heap, Value value, AnimationDef **result);
HeapStatus heap_make_ui_theme(Heap *heap, UiThemeResource *theme, uint64_t frame, AllocationSite site, Value *result);
HeapStatus heap_get_ui_theme(Heap *heap, Value value, UiThemeResource **result);
HeapStatus heap_make_ui_blueprint(Heap *heap, UiPreparedBlueprint *blueprint, uint64_t frame,
                                  AllocationSite site, Value *result);
HeapStatus heap_get_ui_blueprint(Heap *heap, Value value, UiPreparedBlueprint **result);
HeapStatus heap_make_animator(Heap *heap, Animator *player, uint64_t frame, AllocationSite site, Value *result);
HeapStatus heap_get_animator(Heap *heap, Value value, Animator **result);
HeapStatus heap_animator_signal(Heap *heap, Value value, AnimationSignal kind, const SignalInfo *definition,
                                uint64_t frame, AllocationSite site, Value *result);
HeapStatus heap_make_tween(Heap *heap, Tween *tween, uint64_t frame, AllocationSite site, Value *result);
HeapStatus heap_get_tween(Heap *heap, Value value, Tween **result);
HeapStatus heap_tween_signal(Heap *heap, Value value, const SignalInfo *definition,
                             uint64_t frame, AllocationSite site, Value *result);
HeapStatus heap_make_tilemap(Heap *heap, Tilemap *map, uint64_t frame, AllocationSite site, Value *result);
HeapStatus heap_get_tilemap(Heap *heap, Value value, Tilemap **result);
HeapStatus heap_make_tile_world(Heap *heap, TileWorld *world, uint64_t frame, AllocationSite site, Value *result);
HeapStatus heap_get_tile_world(Heap *heap, Value value, TileWorld **result);
HeapStatus heap_make_room_stream(Heap *heap, RoomStreamSource source, Value rooms, uint64_t frame,
                                 AllocationSite site, Value *result);
HeapStatus heap_get_room_stream(Heap *heap, Value value, RoomStreamSource *source, Value *rooms);
HeapStatus heap_make_tile_room(Heap *heap, size_t index, Value map, Value data, uint64_t frame,
                                AllocationSite site, Value *result);
HeapStatus heap_get_tile_room(Heap *heap, Value value, size_t *index, Value *map, Value *data);
HeapStatus heap_make_tile_collision(Heap *heap, TileCollision *collision, Value bodies, uint64_t frame,
                                    AllocationSite site, Value *result);
HeapStatus heap_get_tile_collision(Heap *heap, Value value, TileCollision **result, Value *bodies);
HeapStatus heap_set_tile_collision_bodies(Heap *heap, Value collision, Value bodies);
HeapStatus heap_make_path_grid(Heap *heap, PathGrid *grid, uint64_t frame, AllocationSite site, Value *result);
HeapStatus heap_get_path_grid(Heap *heap, Value value, PathGrid **result);
HeapStatus heap_make_particle_emitter(Heap *heap, ParticleEmitter *emitter, uint64_t frame, AllocationSite site, Value *result);
HeapStatus heap_get_particle_emitter(Heap *heap, Value value, ParticleEmitter **result);
HeapStatus heap_make_ui(Heap *heap, UiNode *node, uint64_t frame, AllocationSite site, Value *result);
HeapStatus heap_get_ui(Heap *heap, Value value, UiNode **result);
Value heap_ui_ref(const UiNode *node);
UiNode *heap_ui_node(const Heap *heap, ObjectHandle handle);
HeapStatus heap_ui_signal(Heap *heap, Value node, UiEvent event, const SignalInfo *definition,
                          uint64_t frame, AllocationSite site, Value *result);
HeapStatus heap_ui_adopt_value(Heap *heap, Value node, Value value);
const char *heap_ui_animate(Heap *heap, Value owner, AnimationSystem *system, const GameClock *clock,
                            AnimationDef *definition, Text initial, bool autoplay, double speed,
                            uint64_t frame, AllocationSite site);
HeapStatus heap_ui_adopt_children(Heap *heap, Value parent, Value children);
HeapStatus heap_ui_add(Heap *heap, Value parent, Value child, bool reparent);
HeapStatus heap_ui_add_private(Heap *heap, Value parent, Value child);
HeapStatus heap_ui_reserve(Heap *heap, Value parent, size_t children);
HeapStatus heap_ui_set_tooltip(Heap *heap, Value owner, Value tooltip, uint64_t delay);
HeapStatus heap_ui_adopt_row(Heap *heap, Value view, Value row, uint64_t factory_frame);
HeapStatus heap_ui_discard_row(Heap *heap, Value view, uint64_t frame);
HeapStatus heap_guard_ui(Heap *heap, Value tree, HeapMutationGuard *guard);
HeapStatus heap_ui_detach(Heap *heap, Value parent, Value child, uint64_t frame, Value *result);
HeapStatus heap_make_network_host(Heap *heap, NetworkHost *host, uint64_t frame, AllocationSite site, Value *result);
NetworkHost *heap_network_host(const Heap *heap, ObjectHandle handle);
HeapStatus heap_get_network_host(Heap *heap, Value value, NetworkHost **result);
HeapStatus heap_network_signal(Heap *heap, Value value, NetworkEventKind kind, const SignalInfo *definition,
                               uint64_t frame, AllocationSite site, Value *result);
HeapStatus heap_make_socket(Heap *heap, InternetSocket *socket, uint64_t frame, AllocationSite site, Value *result);
HeapStatus heap_get_socket(Heap *heap, Value value, InternetSocket **result);
HeapStatus heap_make_web_transfer(Heap *heap, WebTransfer *transfer, bool websocket, uint64_t frame,
                                  AllocationSite site, Value *result);
HeapStatus heap_get_web_transfer(Heap *heap, Value value, WebTransfer **result);
HeapStatus heap_count(Heap *heap, Value collection, size_t *count);
HeapStatus heap_entry(Heap *heap, Value collection, size_t index, HeapEntry *result);
// Inspection preserves a stale child handle and leaves heap diagnostics untouched.
bool heap_inspect_entry(const Heap *heap, Value collection, size_t index, HeapEntry *result);
HeapStatus heap_clear(Heap *heap, Value collection);
HeapStatus heap_find(Heap *heap, Value collection, Value target, Value *key);
HeapStatus heap_copy(Heap *heap, Value collection, bool deep, uint64_t frame,
                     AllocationSite site, Value *result);
void heap_begin_root_journal(Heap *heap, HeapRootJournal *journal, uint64_t after_frame, uint64_t after_scope);
void heap_end_root_journal(Heap *heap, HeapRootJournal *journal);
void heap_unwind(Heap *heap, uint64_t frame);
bool heap_root_iterating(const Heap *heap, uint64_t frame);
void heap_unwind_globals(Heap *heap, uint32_t first, uint32_t count);
void heap_unwind_scope(Heap *heap, uint64_t scope);
size_t heap_report_leaks(const Heap *heap, FILE *out, DiagnosticStyle style);
bool heap_live_allocation(const Heap *heap, size_t index, HeapAllocation *result);
HeapUsage heap_usage(const Heap *heap);
bool heap_released_allocation(const Heap *heap, size_t index, HeapAllocation *result);
void heap_destroy(Heap *heap);

HeapStatus heap_make_array(Heap *heap, Type element, size_t length, uint64_t frame,
                           AllocationSite site, Value *result);
HeapStatus heap_take_bytes(Heap *heap, uint8_t *data, size_t size, size_t capacity,
                           uint64_t frame, AllocationSite site, Value *result);
HeapStatus heap_bytes(Heap *heap, Value array, uint8_t **data, size_t *size);
HeapStatus heap_take_integers(Heap *heap, int64_t *data, size_t size, size_t capacity,
                              uint64_t frame, AllocationSite site, Value *result);
HeapStatus heap_integer_data(Heap *heap, Value array, const int64_t **data, size_t *count);
unsigned char *heap_packed_record_data(Heap *heap, Value value);
HeapStatus heap_array_get(Heap *heap, Value array, size_t index, Value *result);
HeapStatus heap_array_find(Heap *heap, Value array, Value target, bool prefer_current, size_t *index);
HeapStatus heap_array_reserve(Heap *heap, Value array, size_t capacity);
HeapStatus heap_array_add(Heap *heap, Value array, Value value, bool adopt);
HeapStatus heap_array_insert(Heap *heap, Value array, size_t index, Value value, bool adopt);
HeapStatus heap_array_set(Heap *heap, Value array, size_t index, Value value);
HeapStatus heap_array_swap(Heap *heap, Value array, size_t first, size_t second);
HeapStatus heap_array_reverse(Heap *heap, Value array);
HeapStatus heap_array_reorder(Heap *heap, Value array, size_t *order, size_t count);
HeapStatus heap_array_slice(Heap *heap, Value array, size_t start, size_t length, uint64_t frame,
                            AllocationSite site, Value *result);
HeapStatus heap_array_resize(Heap *heap, Value array, size_t count, uint64_t frame, AllocationSite site);
HeapStatus heap_array_remove(Heap *heap, Value array, size_t index, uint64_t frame, Value *result);
HeapStatus heap_make_dict(Heap *heap, Type key, Type element, bool typed, uint64_t frame,
                          AllocationSite site, Value *result);
HeapStatus heap_make_record(Heap *heap, Type type, const Value *fields, size_t count, uint64_t frame,
                            AllocationSite site, Value *result);
HeapStatus heap_make_record_empty(Heap *heap, Type type, size_t count, uint64_t frame,
                                  AllocationSite site, Value *result);
HeapStatus heap_record_get(Heap *heap, Value record, size_t offset, Value *result);
HeapStatus heap_record_set(Heap *heap, Value record, size_t offset, Value value);
HeapStatus heap_record_restore(Heap *heap, Value record, size_t offset, Value value, bool adopt);
HeapStatus heap_dict_reserve(Heap *heap, Value dict, size_t capacity);
HeapStatus heap_dict_get(Heap *heap, Value dict, Value key, Value *result);
HeapStatus heap_dict_get_or(Heap *heap, Value dict, Value key, const Value *fallback, Value *result);
HeapStatus heap_dict_contains(Heap *heap, Value dict, Value key, bool *present);
HeapStatus heap_dict_entries(Heap *heap, Value dict, bool keys, uint64_t frame, AllocationSite site, Value *result);
HeapStatus heap_dict_set(Heap *heap, Value dict, Value key, Value value, Type field_type);
HeapStatus heap_dict_set_factory(Heap *heap, Value dict, Value key, Value factory, Value arguments,
                                 uint64_t frame, AllocationSite site);
HeapStatus heap_dict_get_factory(Heap *heap, Value dict, Value key, Value *factory, Value *arguments);
HeapStatus heap_dict_insert(Heap *heap, Value dict, Value key, Value value, Type field_type, bool adopt);
HeapStatus heap_dict_remove(Heap *heap, Value dict, Value key, uint64_t frame, Value *result);
HeapStatus heap_iterator_open(Heap *heap, Value array, uint32_t *token);
HeapStatus heap_iterator_next(Heap *heap, uint32_t token, bool *available, Value *key, Value *value);
HeapStatus heap_iterator_close(Heap *heap, uint32_t token);

#endif
