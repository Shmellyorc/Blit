#include "heap.h"
#include "archive.h"
#include "checked_binary.h"
#include "spatial.h"
#include "preload.h"
#include "blit_signal.h"
#include "image.h"
#include "graphics.h"
#include "camera.h"
#include "font.h"
#include "physics.h"
#include "audio.h"
#include "tilemap.h"
#include "tile_collision.h"
#include "tile_world.h"
#include "pathfinding.h"
#include "particles.h"
#include "ui.h"
#include "ui_blueprint_runtime.h"

#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

_Static_assert(sizeof(double) == sizeof(int64_t), "packed numbers require 64-bit decimal storage");

typedef struct {
    Value value;
    bool owned;
    uint32_t factory_arguments; // One-based index of an owned argument array on a function entry.
} Entry;

typedef struct {
    Value value;
    Type type;
} DictionaryKey;

typedef struct {
    void *data;
    size_t count;
    size_t capacity;
    Type element;
    uint32_t iterator_head;
} Array;

struct ArrayIterator {
    ObjectHandle object;
    size_t next;
    size_t end;
    size_t current;
    uint32_t previous_token;
    uint32_t next_token;
    bool has_current;
};

typedef enum {
    RECORD_NO_LIFECYCLE, RECORD_PENDING, RECORD_ENTERING, RECORD_ENTERED, RECORD_EXITING, RECORD_EXITED,
} RecordLifecycle;

struct ManagedObject {
    Array array;
    DictionaryKey *keys;
    size_t key_capacity;
    Type key_type;
    Type nominal;
    const RecordShape *shape;
    unsigned char *packed_fields;
    size_t packed_capacity;
    ObjectHandle packed_parent;
    size_t packed_index;
    union {
        SignalState *signal;
        RandomState generator;
        FileStream file;
        Archive *archive;
        CheckedBinary *checked;
        SpatialIndex *spatial;
        PreloadBatch *preload;
        TimerState *timer;
        Image *image;
        Canvas *canvas;
        Camera *camera;
        Font *font;
        PhysicsWorld *physics_world;
        PhysicsBody *physics_body;
        PhysicsJoint *physics_joint;
        Sound *sound;
        AnimationDef *animation;
        UiThemeResource *ui_theme;
        UiPreparedBlueprint *ui_blueprint;
        Animator *animator;
        Tween *tween;
        Tilemap *tilemap;
        TileCollision *tile_collision;
        TileWorld *tile_world;
        RoomStreamSource room_source;
        size_t room_index;
        PathGrid *path_grid;
        ParticleEmitter *particles;
        UiNode *ui;
        NetworkHost *network;
        InternetSocket *socket;
        WebTransfer *web;
        uint64_t lifecycle_scene; // Used by lifecycle-bearing named dictionaries.
    };
    ValueKind kind;
    bool typed;
    bool live;
    uint8_t lifecycle;
    bool pending_children : 1;
    bool lifecycle_children : 1;
    AllocationSite allocated;
    RootLocation root;
    ObjectHandle owner;
    uint64_t claim;
    uint32_t generation;
    uint32_t next_slot; // One-based link in the live or free list.
    uint32_t previous_live;
    uint32_t active_iterators;
};

struct AllocationHistory {
    HeapAllocation allocation;
};

struct OwnershipTrace {
    AllocationSite transfer;
    AllocationSite collection;
    AllocationSite temporary_borrow;
};

static const char *allocation_kind(ValueKind kind)
{
    if (kind == VALUE_RANDOM_GENERATOR) return "random generator";
    if (kind == VALUE_DICT) return "dictionary";
    return type_name(value_type((Value){.kind = kind}));
}

static const OwnershipTrace *ownership_trace(const Heap *heap, uint32_t index)
{
    return index < heap->ownership_trace_capacity ? &heap->ownership_traces[index] : NULL;
}

static OwnershipTrace *ensure_ownership_trace(Heap *heap, uint32_t index)
{
    size_t previous = heap->ownership_trace_capacity;
    if (!reserve(&heap->ownership_traces, &heap->ownership_trace_capacity, (size_t)index + 1,
                 sizeof *heap->ownership_traces)) {
        if (heap->debug) heap->history_incomplete = true;
        return NULL;
    }
    if (heap->ownership_trace_capacity > previous) {
        memset(heap->ownership_traces + previous, 0,
               (heap->ownership_trace_capacity - previous) * sizeof *heap->ownership_traces);
    }
    return &heap->ownership_traces[index];
}

static void note_ownership_transfer(Heap *heap, ManagedObject *child, const ManagedObject *collection)
{
    if (!heap->debug) return;
    OwnershipTrace *trace = ensure_ownership_trace(heap, (uint32_t)(child - heap->objects));
    if (trace) {
        trace->transfer = heap->current_site;
        if (collection) trace->collection = collection->allocated;
    }
}

const char *heap_status_message(HeapStatus status)
{
    switch (status) {
    case HEAP_OK: return "";
    case HEAP_NO_MEMORY: return "out of memory";
    case HEAP_TOO_LARGE: return "collection or handle limit exceeded";
    case HEAP_NOT_ARRAY: return "expected an array";
    case HEAP_STALE: return "collection reference refers to a freed allocation";
    case HEAP_BORROWED: return "cannot free a borrowed collection reference";
    case HEAP_BOUNDS: return "array index out of bounds";
    case HEAP_ELEMENT_TYPE: return "value does not satisfy the collection element or field type";
    case HEAP_DEPENDENT: return "replacement refers to a child of the value being freed";
    case HEAP_ITERATING: return "cannot free a collection with an active iterator";
    case HEAP_BAD_ITERATOR: return "invalid collection iterator";
    case HEAP_NOT_COLLECTION: return "expected a collection";
    case HEAP_NOT_DICT: return "expected a dictionary";
    case HEAP_KEY_TYPE: return "key does not satisfy the dictionary key type";
    case HEAP_FIXED_FIELDS: return "cannot change the fields of a named dictionary";
    case HEAP_UNKNOWN_FIELD: return "unknown named dictionary field";
    case HEAP_NO_DEFAULT: return "resizing this array requires explicit initializers for new elements";
    case HEAP_MUTATION_GUARDED: return "cannot mutate a collection or its owned values during a collection callback";
    case HEAP_LIFECYCLE_FAILED: return "receiver lifecycle callback failed";
    case HEAP_LIFECYCLE_REENTRY: return "cannot reenter or destroy an instance during its lifecycle callback";
    case HEAP_UNCOPYABLE_RESOURCE: return "cannot deep copy a collection that owns this native resource";
    case HEAP_UNCOPYABLE_FILE: return "cannot deep copy a collection that owns an open file";
    case HEAP_UNCOPYABLE_TWEEN: return "cannot deep copy a collection that owns a tween";
    case HEAP_UNCOPYABLE_TILEMAP: return "cannot deep copy a collection that owns a tilemap";
    case HEAP_UNCOPYABLE_TILE_COLLISION: return "cannot deep copy a collection that owns tile collision";
    case HEAP_UNCOPYABLE_TILE_WORLD: return "cannot deep copy a collection that owns a tile world";
    case HEAP_UNCOPYABLE_ROOM_STREAM: return "cannot deep copy a collection that owns a room stream";
    case HEAP_UNCOPYABLE_TILE_ROOM: return "cannot deep copy a collection that owns a tile room";
    case HEAP_UNCOPYABLE_PATH_GRID: return "cannot deep copy a collection that owns a path grid";
    case HEAP_UNCOPYABLE_PARTICLE_EMITTER: return "cannot deep copy a collection that owns a particle emitter";
    case HEAP_UNCOPYABLE_UI: return "cannot deep copy a collection that owns a UI node";
    case HEAP_UI_CHILDREN: return "expected an owned array of unattached UI nodes";
    case HEAP_UI_TREE: return "invalid UI parent, cycle or tree limit";
    case HEAP_UNCOPYABLE_ARCHIVE: return "cannot deep copy a collection that owns an archive";
    case HEAP_UNCOPYABLE_TIMER: return "cannot deep copy a collection that owns a timer";
    case HEAP_UNCOPYABLE_CANVAS: return "cannot deep copy a collection that owns a canvas";
    case HEAP_UNCOPYABLE_PHYSICS: return "cannot deep copy a collection that owns a physics resource";
    case HEAP_DUPLICATE_KEY: return "duplicate dictionary key";
    }
    return "invalid collection operation";
}

static const ManagedObject *get_object(const Heap *heap, ObjectHandle handle)
{
    if (!handle.generation || handle.index >= heap->count) {
        return NULL;
    }
    const ManagedObject *object = &heap->objects[handle.index];
    return object->live && object->generation == handle.generation ? object : NULL;
}

static const ManagedObject *value_object(const Heap *heap, ObjectHandle handle, ValueKind kind)
{
    const ManagedObject *object = get_object(heap, handle);
    if (!object || object->kind == kind) {
        return object;
    }
    return object->kind == VALUE_UI_NODE && (kind == VALUE_UI_REFS || kind == VALUE_UI_NODES) ?
           object : NULL;
}

bool heap_reference_live(const Heap *heap, Value value)
{
    return value_is_managed(value) && value_object(heap, value.as.object.handle, value.kind);
}

static const ManagedObject *checked_object(Heap *heap, ObjectHandle handle, ValueKind kind)
{
    const ManagedObject *object = value_object(heap, handle, kind);
    if (!object) {
        heap->last_stale = handle;
        heap->last_stale_kind = kind;
        heap->repeated_release = false;
    }
    return object;
}

HeapStatus heap_check(Heap *heap, Value value)
{
    return !value_is_managed(value) ||
           checked_object(heap, value.as.object.handle, value.kind) ? HEAP_OK : HEAP_STALE;
}

void heap_note_stale(const Heap *heap, Diagnostic *diag)
{
    diag->resource_kind = allocation_kind(heap->last_stale_kind);
    diag->memory_operation = heap->repeated_release ? "repeated release" : "stale access";
    diag->help = heap->repeated_release ? "Release each owned allocation only once." :
                 "Keep the owner alive until access through its borrows has finished.";
    if (!heap->debug) return;
    for (size_t i = heap->history_count; i; --i) {
        const AllocationHistory *history = &heap->history[i - 1];
        const HeapAllocation *allocation = &history->allocation;
        if (object_handle_equal(allocation->handle, heap->last_stale)) {
            diagnostic_note(diag, allocation->allocated.source, allocation->allocated.span, "allocation created here");
            diagnostic_note(diag, allocation->released.source, allocation->released.span, "allocation freed here");
            diagnostic_note(diag, allocation->transfer.source, allocation->transfer.span, "ownership transferred here");
            diagnostic_note(diag, allocation->collection.source, allocation->collection.span,
                            allocation->owner.generation ? "owning collection allocated here" : "previous owning collection allocated here");
            if (allocation->owner.generation) diag->lifetime = "owned by collection";
            else if (allocation->root.frame == 0 && allocation->root.slot != UNBOUND_ROOT) diag->lifetime = "module-level";
            else diag->lifetime = "local instance";
            return;
        }
    }
}

Value heap_borrow(Value value)
{
    if (value_is_managed(value)) {
        value.as.object.claim = 0;
    }
    return value;
}

static bool has_claim(const ManagedObject *object, Value value)
{
    return object && !object->owner.generation && object->claim &&
        object->claim == value.as.object.claim;
}

void heap_note_temporary_borrow(Heap *heap, Value value, uint64_t frame, AllocationSite site)
{
    if (!value_is_managed(value) || !value.as.object.claim) return;
    const ManagedObject *object = get_object(heap, value.as.object.handle);
    if (has_claim(object, value) && object->root.frame == frame && object->root.slot == UNBOUND_ROOT) {
        OwnershipTrace *trace = ensure_ownership_trace(heap, value.as.object.handle.index);
        if (trace) trace->temporary_borrow = site;
    }
}

void heap_note_borrowed_release(const Heap *heap, Diagnostic *diag)
{
    const ManagedObject *object = get_object(heap, heap->last_borrowed);
    if (!object) return;
    diag->resource_kind = allocation_kind(object->kind);
    diag->memory_operation = "borrowed release";
    diag->help = "Free the owning reference, or remove an owned entry from its collection before freeing it.";
    if (object->owner.generation) diag->lifetime = "owned by collection";
    else if (object->root.frame == 0 && object->root.slot != UNBOUND_ROOT) diag->lifetime = "module-level";
    else diag->lifetime = "local instance";
    diagnostic_note(diag, object->allocated.source, object->allocated.span, "allocation created here");
    const ManagedObject *owner = get_object(heap, object->owner);
    if (owner) diagnostic_note(diag, owner->allocated.source, owner->allocated.span, "owning collection allocated here");
    const OwnershipTrace *trace = ownership_trace(heap, heap->last_borrowed.index);
    if (trace) diagnostic_note(diag, trace->transfer.source, trace->transfer.span, "ownership transferred here");
}

static ObjectHandle handle_of(const Heap *heap, const ManagedObject *object)
{
    return (ObjectHandle){(uint32_t)(object - heap->objects), object->generation};
}

static bool owned_by(const Heap *heap, ObjectHandle candidate, ObjectHandle ancestor)
{
    const ManagedObject *object;
    while ((object = get_object(heap, candidate))) {
        if (object_handle_equal(candidate, ancestor)) {
            return true;
        }
        candidate = object->owner;
    }
    return false;
}

static bool lifecycle_release_blocked(const Heap *heap, ObjectHandle handle)
{
    for (const HeapLifecycleGuard *guard = heap->lifecycle_guards; guard; guard = guard->previous) {
        if (owned_by(heap, guard->object, handle)) return true;
    }
    return false;
}

static bool mutation_blocked(const Heap *heap, Value value, bool allow_lifecycle_cleanup)
{
    if (!heap->mutation_guards || (!value_is_managed(value) && value.kind != VALUE_NET_PEER)) {
        return false;
    }
    ObjectHandle handle = value.kind == VALUE_NET_PEER ? value.as.peer.host : value.as.object.handle;
    for (const HeapMutationGuard *guard = heap->mutation_guards; guard; guard = guard->previous) {
        if (!(allow_lifecycle_cleanup && guard->lifecycle_release) && owned_by(heap, handle, guard->object) &&
            (!guard->exempt_subtree.generation || !owned_by(heap, handle, guard->exempt_subtree))) {
            return true;
        }
    }
    return false;
}

bool heap_mutation_blocked(const Heap *heap, Value value)
{
    return mutation_blocked(heap, value, false);
}

bool heap_signal_disconnect_blocked(const Heap *heap, Value value)
{
    return mutation_blocked(heap, value, true);
}

bool heap_canvas_mutation_blocked(const Heap *heap, const Canvas *canvas)
{
    if (!canvas || !heap->mutation_guards) {
        return false;
    }
    for (size_t i = 0; i < heap->count; ++i) {
        const ManagedObject *object = &heap->objects[i];
        if (object->live && object->kind == VALUE_CANVAS && object->canvas == canvas) {
            Value value = {VALUE_CANVAS, {.object = {.handle = handle_of(heap, object)}}};
            return heap_mutation_blocked(heap, value);
        }
    }
    return false;
}

static void adjust_iterator_counts(Heap *heap, ObjectHandle handle, uint32_t count, bool add)
{
    while (handle.generation) {
        ManagedObject *object = &heap->objects[handle.index];
        if (add) {
            object->active_iterators += count;
        } else {
            object->active_iterators -= count;
        }
        handle = object->owner;
    }
}

static HeapStatus resolve_object(Heap *heap, ObjectHandle handle, ValueKind kind, ManagedObject **object)
{
    if (!checked_object(heap, handle, kind)) {
        return HEAP_STALE;
    }
    *object = &heap->objects[handle.index];
    return HEAP_OK;
}

static HeapStatus resolve_managed(Heap *heap, Value value, ManagedObject **object)
{
    return value_is_managed(value) ?
           resolve_object(heap, value.as.object.handle, value.kind, object) : HEAP_NOT_COLLECTION;
}

static HeapStatus resolve_collection(Heap *heap, Value value, ManagedObject **object)
{
    return value.kind == VALUE_ARRAY || value.kind == VALUE_DICT ?
        resolve_object(heap, value.as.object.handle, value.kind, object) : HEAP_NOT_COLLECTION;
}

static HeapStatus resolve_array(Heap *heap, Value array, ManagedObject **object)
{
    return array.kind == VALUE_ARRAY ? resolve_object(heap, array.as.object.handle, array.kind, object) : HEAP_NOT_ARRAY;
}

static HeapStatus resolve_dict(Heap *heap, Value dict, ManagedObject **object)
{
    return dict.kind == VALUE_DICT ? resolve_object(heap, dict.as.object.handle, dict.kind, object) : HEAP_NOT_DICT;
}

HeapStatus heap_guard_collection(Heap *heap, Value value, HeapMutationGuard *guard)
{
    ManagedObject *object;
    HeapStatus status = resolve_collection(heap, value, &object);
    if (status != HEAP_OK) {
        return status;
    }
    *guard = (HeapMutationGuard){.object = value.as.object.handle, .previous = heap->mutation_guards};
    heap->mutation_guards = guard;
    adjust_iterator_counts(heap, guard->object, 1, true);
    return HEAP_OK;
}

void heap_unguard_collection(Heap *heap, HeapMutationGuard *guard)
{
    adjust_iterator_counts(heap, guard->object, 1, false);
    heap->mutation_guards = guard->previous;
}

HeapStatus heap_record_type(Heap *heap, Value record, Type *type)
{
    ManagedObject *object;
    HeapStatus status = resolve_collection(heap, record, &object);
    if (status == HEAP_OK) *type = object->nominal;
    return status;
}

HeapStatus heap_value_type(Heap *heap, Value value, Type *type)
{
    if (value.kind != VALUE_ARRAY && value.kind != VALUE_DICT) {
        *type = value_type(value);
        return heap_check(heap, value);
    }
    ManagedObject *object;
    HeapStatus status = resolve_collection(heap, value, &object);
    if (status != HEAP_OK) {
        return status;
    }
    if (object->kind == VALUE_DICT) {
        *type = object->nominal ? object->nominal :
            object->typed ? types_dict(&heap->types, object->key_type, object->array.element) : TYPE_DICT;
    } else {
        *type = types_array(&heap->types, object->array.element);
    }
    return *type == TYPE_INFER ? HEAP_NO_MEMORY : HEAP_OK;
}

static const char *coerce_live(Heap *heap, Value value, Type type, Value *result)
{
    if (type < TYPE_BUILTIN_COUNT || type_base(type) == TYPE_ENUM) {
        return value_coerce(value, type, result);
    }
    const RecordShape *shape = types_shape(&heap->types, type);
    if (shape) {
        if (value.kind != VALUE_DICT || heap->objects[value.as.object.handle.index].nominal != type) {
            return "named dictionary type does not match";
        }
        *result = value;
        return NULL;
    }
    Type element = types_element(&heap->types, type);
    if (type_base(type) != value_type(value) || element == TYPE_INFER ||
        heap->objects[value.as.object.handle.index].array.element != element) {
        return "collection element type does not match";
    }
    if (value.kind == VALUE_DICT &&
        (!heap->objects[value.as.object.handle.index].typed ||
         heap->objects[value.as.object.handle.index].nominal ||
         heap->objects[value.as.object.handle.index].key_type != types_key(&heap->types, type))) {
        return "dictionary key type does not match";
    }
    *result = value;
    return NULL;
}

const char *heap_coerce(Heap *heap, Value value, Type type, Value *result)
{
    HeapStatus status = heap_check(heap, value);
    return status == HEAP_OK ? coerce_live(heap, value, type, result) : heap_status_message(status);
}

static size_t element_size(Type type)
{
    switch (type) {
    case TYPE_BYTE: return sizeof(uint8_t);
    case TYPE_SHORT: return sizeof(uint16_t);
    case TYPE_INT: return sizeof(int64_t);
    case TYPE_FLOAT: return sizeof(double);
    default: return sizeof(Entry);
    }
}

static bool is_packed(Type type)
{
    return type >= TYPE_BYTE && type <= TYPE_FLOAT;
}

static size_t managed_bytes(const ManagedObject *object)
{
    size_t width = object->kind == VALUE_DICT ? sizeof(Entry) : element_size(object->array.element);
    size_t stride = object->shape && object->packed_fields ? object->shape->stride : 0;
    size_t bytes = sizeof *object + object->array.capacity * width +
                   object->key_capacity * sizeof *object->keys + object->packed_capacity * stride;
    if (object->kind == VALUE_TIMER && object->timer) {
        bytes += sizeof *object->timer;
    } else if (object->kind == VALUE_CHECKED_BINARY) {
        bytes += checked_binary_storage_size(object->checked);
    } else if (object->kind == VALUE_SPATIAL_INDEX) {
        bytes += spatial_storage_size(object->spatial);
    } else if (object->kind == VALUE_PRELOAD_BATCH) {
        bytes += preload_storage_size(object->preload);
    }
    return bytes;
}

static HeapAllocation allocation_info(const ManagedObject *object, uint32_t index)
{
    return (HeapAllocation){.handle = {index, object->generation}, .owner = object->owner, .root = object->root,
        .claim = object->claim, .tracked_bytes = managed_bytes(object), .kind = object->kind, .allocated = object->allocated};
}

static void add_usage(HeapUsage *usage, const ManagedObject *object)
{
    usage->resources += object->kind != VALUE_ARRAY && object->kind != VALUE_DICT && object->kind != VALUE_SIGNAL;
    size_t bytes = managed_bytes(object);
    usage->bytes += bytes > SIZE_MAX - usage->bytes ? SIZE_MAX - usage->bytes : bytes;
}

HeapUsage heap_usage(const Heap *heap)
{
    HeapUsage result = {.allocations = heap->live};
    // Keep sequential reads for dense heaps. A sparse heap may hold a large free list after loading.
    if (!heap->track_usage || heap->live > heap->count / 8) {
        for (size_t i = 0; i < heap->count; ++i) {
            const ManagedObject *object = &heap->objects[i];
            if (object->live) add_usage(&result, object);
        }
    } else {
        for (uint32_t link = heap->live_head; link; ) {
            const ManagedObject *object = &heap->objects[link - 1];
            add_usage(&result, object);
            link = object->next_slot;
        }
    }
    return result;
}

bool heap_live_allocation(const Heap *heap, size_t index, HeapAllocation *result)
{
    if (index >= heap->count || !heap->objects[index].live) {
        return false;
    }
    *result = allocation_info(&heap->objects[index], (uint32_t)index);
    return true;
}

bool heap_released_allocation(const Heap *heap, size_t index, HeapAllocation *result)
{
    if (index >= heap->history_count) {
        return false;
    }
    *result = heap->history[index].allocation;
    return true;
}

static void retire_object(Heap *heap, uint32_t index)
{
    ManagedObject *object = &heap->objects[index];
    if (heap->debug) {
        if (heap->history_count == SIZE_MAX ||
            !reserve(&heap->history, &heap->history_capacity, heap->history_count + 1,
                     sizeof *heap->history)) {
            heap->history_incomplete = true;
        } else {
            HeapAllocation allocation = allocation_info(object, index);
            const OwnershipTrace *trace = ownership_trace(heap, index);
            if (trace) {
                allocation.transfer = trace->transfer;
                allocation.collection = trace->collection;
            }
            allocation.released = heap->current_site;
            heap->history[heap->history_count++].allocation = allocation;
        }
    }
    free(object->array.data);
    free(object->keys);
    free(object->packed_fields);
    if (object->kind == VALUE_SIGNAL) {
        signal_destroy(object->signal);
    } else if (object->kind == VALUE_FILE) {
        file_close(&object->file);
    } else if (object->kind == VALUE_ARCHIVE) {
        archive_release(object->archive);
    } else if (object->kind == VALUE_CHECKED_BINARY) {
        checked_binary_destroy(object->checked);
    } else if (object->kind == VALUE_SPATIAL_INDEX) {
        spatial_destroy(object->spatial);
    } else if (object->kind == VALUE_PRELOAD_BATCH) {
        preload_cancel(object->preload);
    } else if (object->kind == VALUE_TIMER) {
        free(object->timer);
    } else if (object->kind == VALUE_IMAGE) {
        image_destroy(object->image);
    } else if (object->kind == VALUE_CANVAS) {
        canvas_release_handle(object->canvas);
    } else if (object->kind == VALUE_CAMERA) {
        Camera *camera = object->camera;
        if (camera->previous) {
            camera->previous->next = camera->next;
        } else {
            heap->cameras = camera->next;
        }
        if (camera->next) {
            camera->next->previous = camera->previous;
        }
        free(camera);
    } else if (object->kind == VALUE_FONT) {
        font_destroy(object->font);
    } else if (object->kind == VALUE_PHYSICS_WORLD) {
        physics_world_destroy(object->physics_world);
    } else if (object->kind == VALUE_PHYSICS_BODY) {
        physics_body_destroy(object->physics_body);
    } else if (object->kind == VALUE_PHYSICS_JOINT) {
        physics_joint_destroy(object->physics_joint);
    } else if (object->kind == VALUE_SOUND) {
        audio_sound_destroy(object->sound);
    } else if (object->kind == VALUE_ANIMATION) {
        animation_release(object->animation);
    } else if (object->kind == VALUE_ANIMATOR) {
        animation_destroy_player(object->animator);
    } else if (object->kind == VALUE_TWEEN) {
        tween_destroy(object->tween);
    } else if (object->kind == VALUE_TILEMAP) {
        tilemap_destroy(object->tilemap);
    } else if (object->kind == VALUE_TILE_COLLISION) {
        tile_collision_destroy(object->tile_collision);
    } else if (object->kind == VALUE_TILE_WORLD) {
        tile_world_destroy(object->tile_world);
    } else if (object->kind == VALUE_PATH_GRID) {
        path_grid_destroy(object->path_grid);
    } else if (object->kind == VALUE_PARTICLE_EMITTER) {
        particles_destroy(object->particles);
    } else if (object->kind == VALUE_UI_THEME) {
        ui_theme_release(object->ui_theme);
    } else if (object->kind == VALUE_UI_BLUEPRINT) {
        ui_blueprint_release(object->ui_blueprint);
    } else if (object->kind == VALUE_UI_NODE) {
        ui_destroy(object->ui);
    } else if (object->kind == VALUE_NET_HOST) {
        network_host_destroy(object->network);
    } else if (object->kind == VALUE_SOCKET) {
        internet_close(object->socket);
    } else if (object->kind == VALUE_HTTP_REQUEST || object->kind == VALUE_WEBSOCKET) {
        web_transfer_destroy(object->web);
    }
    object->array = (Array){0};
    if (heap->track_usage) {
        if (object->previous_live) {
            heap->objects[object->previous_live - 1].next_slot = object->next_slot;
        } else {
            heap->live_head = object->next_slot;
        }
        if (object->next_slot) {
            heap->objects[object->next_slot - 1].previous_live = object->previous_live;
        }
    }
    object->live = false;
    --heap->live;
    if (heap->metrics) {
        ++heap->metrics->releases;
    }
    if (object->generation != UINT32_MAX) {
        ++object->generation;
        object->next_slot = heap->free_head;
        heap->free_head = index + 1;
    }
}

static uint32_t entry_child(Entry entry)
{
    return entry.owned ? entry.value.as.object.handle.index + 1 : entry.factory_arguments;
}

static bool pending_lifecycle(const ManagedObject *object)
{
    return object->lifecycle == RECORD_PENDING || object->pending_children;
}

static bool has_lifecycle(const ManagedObject *object)
{
    return object->lifecycle != RECORD_NO_LIFECYCLE || object->lifecycle_children;
}

static void mark_lifecycle_children(Heap *heap, ManagedObject *owner, bool pending)
{
    while (!owner->lifecycle_children || (pending && !owner->pending_children)) {
        owner->lifecycle_children = true;
        if (pending) owner->pending_children = true;
        if (!owner->owner.generation) break;
        owner = &heap->objects[owner->owner.index];
    }
}

static HeapStatus run_record_lifecycle(Heap *heap, ObjectHandle handle, bool entering)
{
    ManagedObject *object = &heap->objects[handle.index];
    uint32_t callback = entering ? object->shape->enter_callback : object->shape->exit_callback;
    if (!entering) --heap->entered_records;
    if (!callback || !heap->lifecycle_callback) {
        object->lifecycle = entering ? RECORD_ENTERED : RECORD_EXITED;
        if (entering) ++heap->entered_records;
        return HEAP_OK;
    }
    object->lifecycle = entering ? RECORD_ENTERING : RECORD_EXITING;
    uint64_t scene = entering ? 0 : object->lifecycle_scene;
    HeapLifecycleGuard guard = {.object = handle, .previous = heap->lifecycle_guards};
    heap->lifecycle_guards = &guard;
    Value receiver = {.kind = VALUE_DICT, .as.object.handle = handle};
    bool ok = heap->lifecycle_callback(heap->lifecycle_context, receiver, callback - 1, entering, &scene);
    heap->lifecycle_guards = guard.previous;
    object = &heap->objects[handle.index]; // Callbacks can grow the heap.
    object->lifecycle_scene = scene;
    object->lifecycle = entering ? RECORD_ENTERED : RECORD_EXITED;
    if (entering) ++heap->entered_records;
    if (!ok && entering) {
        // Allow exit to undo a partially completed enter; preserve the original failure.
        run_record_lifecycle(heap, handle, false);
    }
    return ok ? HEAP_OK : HEAP_LIFECYCLE_FAILED;
}

typedef struct { ObjectHandle *data; size_t count, capacity; } LifecycleTree;

static bool lifecycle_tree(Heap *heap, ObjectHandle root, LifecycleTree *tree, bool pending)
{
    if (!VECTOR_PUSH(tree, root)) return false;
    for (size_t i = 0; i < tree->count; ++i) {
        const ManagedObject *object = get_object(heap, tree->data[i]);
        bool descendants = pending ? object->pending_children : object->lifecycle_children;
        if (!descendants || object->packed_parent.generation ||
            (object->kind != VALUE_DICT && is_packed(object->array.element))) continue;
        const Entry *entries = object->array.data;
        for (size_t j = 0; j < object->array.count; ++j) {
            uint32_t child = entry_child(entries[j]);
            if (!child) continue;
            const ManagedObject *owned = &heap->objects[child - 1];
            if ((pending ? pending_lifecycle(owned) : has_lifecycle(owned)) &&
                !VECTOR_PUSH(tree, handle_of(heap, owned))) return false;
        }
    }
    return true;
}

static HeapStatus complete_lifecycle(Heap *heap, ObjectHandle root)
{
    const ManagedObject *object = get_object(heap, root);
    if (!object || !pending_lifecycle(object)) return HEAP_OK;
    if (!object->pending_children) return run_record_lifecycle(heap, root, true);
    LifecycleTree tree = {0};
    HeapStatus status = lifecycle_tree(heap, root, &tree, true) ? HEAP_OK : HEAP_NO_MEMORY;
    // Descendants finish before their containing record; use handles across callbacks.
    for (size_t i = tree.count; i && status == HEAP_OK; --i) {
        ObjectHandle handle = tree.data[i - 1];
        if (get_object(heap, handle)) {
            ManagedObject *current = &heap->objects[handle.index];
            current->pending_children = false;
            if (current->lifecycle == RECORD_PENDING) status = run_record_lifecycle(heap, handle, true);
        }
    }
    free(tree.data);
    return status;
}

HeapStatus heap_lifecycle_complete(Heap *heap, Value owned)
{
    if (owned.kind != VALUE_DICT && owned.kind != VALUE_ARRAY) return HEAP_OK;
    const ManagedObject *object = get_object(heap, owned.as.object.handle);
    return has_claim(object, owned) ? complete_lifecycle(heap, owned.as.object.handle) : HEAP_OK;
}

HeapStatus heap_lifecycle_explicit(Heap *heap, Value receiver, uint32_t function, bool *handled)
{
    *handled = false;
    ManagedObject *object;
    HeapStatus status = resolve_dict(heap, receiver, &object);
    if (status != HEAP_OK) return status;
    const RecordShape *shape = object->shape;
    if (!shape || (shape->enter_callback != function + 1 && shape->exit_callback != function + 1)) return HEAP_OK;
    *handled = true;
    bool entering = shape->enter_callback == function + 1;
    if (object->lifecycle == RECORD_ENTERING || object->lifecycle == RECORD_EXITING ||
        (entering && object->lifecycle == RECORD_EXITED) || (!entering && object->lifecycle == RECORD_PENDING)) {
        return HEAP_LIFECYCLE_REENTRY;
    }
    if (entering && object->lifecycle == RECORD_PENDING) return complete_lifecycle(heap, receiver.as.object.handle);
    if (!entering && object->lifecycle == RECORD_ENTERED) return run_record_lifecycle(heap, receiver.as.object.handle, false);
    return HEAP_OK;
}

static HeapStatus publish_lifecycle(Heap *heap, ManagedObject *parent, Entry entry)
{
    if (!entry.owned) return HEAP_OK;
    ObjectHandle handle = entry.value.as.object.handle;
    const ManagedObject *child = get_object(heap, handle);
    if (!pending_lifecycle(child)) return HEAP_OK;
    // An owned value inserted into an external lifetime is complete at publication.
    while (parent->owner.generation) parent = &heap->objects[parent->owner.index];
    return child->root.frame != parent->root.frame ? complete_lifecycle(heap, handle) : HEAP_OK;
}

static void exit_tree(Heap *heap, uint32_t root)
{
    if (!heap->entered_records || !heap->lifecycle_callback) return;
    const ManagedObject *object = &heap->objects[root];
    if (object->lifecycle != RECORD_ENTERED && !object->lifecycle_children) return;
    ObjectHandle handle = handle_of(heap, object);
    ObjectHandle owner = handle;
    while (heap->objects[owner.index].owner.generation) owner = heap->objects[owner.index].owner;
    HeapMutationGuard guard = {.object = owner, .previous = heap->mutation_guards, .lifecycle_release = true};
    heap->mutation_guards = &guard;
    if (!object->lifecycle_children) {
        if (object->lifecycle == RECORD_ENTERED) (void)run_record_lifecycle(heap, handle, false);
    } else {
        LifecycleTree tree = {0};
        if (lifecycle_tree(heap, handle, &tree, false)) {
            // Every receiver exits while the complete ownership tree is still live.
            for (size_t i = 0; i < tree.count; ++i) {
                const ManagedObject *child = get_object(heap, tree.data[i]);
                if (child && child->lifecycle == RECORD_ENTERED) (void)run_record_lifecycle(heap, tree.data[i], false);
            }
        } else {
            // Release still has to finish if the traversal buffer cannot grow.
            size_t count = heap->count;
            for (size_t i = 0; i < count; ++i) {
                const ManagedObject *child = &heap->objects[i];
                if (child->live && child->lifecycle == RECORD_ENTERED && owned_by(heap, handle_of(heap, child), handle)) {
                    (void)run_record_lifecycle(heap, handle_of(heap, child), false);
                }
            }
        }
        free(tree.data);
    }
    heap->mutation_guards = guard.previous;
}

static void destroy_tree_raw(Heap *heap, uint32_t root)
{
    uint32_t index = root;
    for (;;) {
        ManagedObject *object = &heap->objects[index];
        Array *array = &object->array;
        if (!object->packed_parent.generation &&
            array->count && (object->kind == VALUE_DICT || !is_packed(array->element))) {
            Entry *entries = array->data;
            Entry entry = entries[--array->count];
            if (object->kind == VALUE_DICT) {
                value_release(object->keys[array->count].value);
            }
            if (!entry.owned) {
                value_release(entry.value);
            }
            uint32_t child = entry_child(entry);
            if (child) {
                index = child - 1;
            }
            continue;
        }
        uint32_t parent = object->owner.index;
        retire_object(heap, index);
        if (index == root) {
            return;
        }
        index = parent;
    }
}

static void destroy_tree(Heap *heap, uint32_t root)
{
    exit_tree(heap, root);
    destroy_tree_raw(heap, root);
}

static uint64_t new_claim(Heap *heap)
{
    return heap->last_claim == UINT64_MAX ? 0 : ++heap->last_claim;
}

void heap_begin_root_journal(Heap *heap, HeapRootJournal *journal, uint64_t after_frame, uint64_t after_scope)
{
    *journal = (HeapRootJournal){.previous = heap->root_journals, .after_frame = after_frame, .after_scope = after_scope};
    heap->root_journals = journal;
}

void heap_end_root_journal(Heap *heap, HeapRootJournal *journal)
{
    heap->root_journals = journal->previous;
    free(journal->overflow);
}

static void note_root_location(Heap *heap, ManagedObject *object)
{
    for (HeapRootJournal *journal = heap->root_journals; journal; journal = journal->previous) {
        if (journal->incomplete ||
            (object->root.frame <= journal->after_frame && object->root.scope <= journal->after_scope)) continue;
        ObjectHandle handle = handle_of(heap, object);
        if (journal->count < sizeof journal->local / sizeof *journal->local) {
            journal->local[journal->count++] = handle;
            continue;
        }
        bool crossing = !journal->overflow;
        if (!reserve(&journal->overflow, &journal->capacity, journal->count + 1, sizeof handle)) {
            journal->incomplete = true;
            continue;
        }
        if (crossing) memcpy(journal->overflow, journal->local, sizeof journal->local);
        journal->overflow[journal->count++] = handle;
    }
}

static HeapStatus create_object(Heap *heap, ManagedObject object, uint64_t frame,
                                AllocationSite site, Value *result)
{
    uint64_t claim = new_claim(heap);
    if (!claim || (!heap->free_head && heap->count >= UINT32_MAX)) {
        return HEAP_TOO_LARGE;
    }
    uint32_t index, generation;
    if (heap->free_head) {
        index = heap->free_head - 1;
        generation = heap->objects[index].generation;
        heap->free_head = heap->objects[index].next_slot;
    } else {
        if (!reserve(&heap->objects, &heap->capacity, heap->count + 1, sizeof *heap->objects)) {
            return HEAP_NO_MEMORY;
        }
        index = (uint32_t)heap->count++;
        generation = 1;
    }
    if (index < heap->ownership_trace_capacity) heap->ownership_traces[index] = (OwnershipTrace){0};
    object.allocated = site;
    object.root = (RootLocation){.frame = frame, .slot = UNBOUND_ROOT};
    object.claim = claim;
    object.generation = generation;
    object.live = true;
    if (heap->track_usage) {
        object.next_slot = heap->live_head;
        object.previous_live = 0;
        if (heap->live_head) {
            heap->objects[heap->live_head - 1].previous_live = index + 1;
        }
        heap->live_head = index + 1;
    }
    heap->objects[index] = object;
    note_root_location(heap, &heap->objects[index]);
    ++heap->live;
    if (heap->metrics) {
        ++heap->metrics->allocations;
        if (heap->live > heap->metrics->peak_live) {
            heap->metrics->peak_live = heap->live;
        }
    }
    *result = (Value){object.kind, {.object = {{index, generation}, claim}}};
    return HEAP_OK;
}

HeapStatus heap_make_array(Heap *heap, Type element, size_t length, uint64_t frame,
                           AllocationSite site, Value *result)
{
    if (length && !is_packed(element)) {
        return HEAP_ELEMENT_TYPE;
    }
    size_t size = element_size(element);
    if (length > INT64_MAX || length > SIZE_MAX / size) {
        return HEAP_TOO_LARGE;
    }
    void *data = length ? calloc(length, size) : NULL;
    if (length && !data) {
        return HEAP_NO_MEMORY;
    }
    ManagedObject object = {.kind = VALUE_ARRAY, .array = {
        .data = data, .count = length, .capacity = length, .element = element}};
    const RecordShape *shape = types_shape(&heap->types, element);
    if (shape && shape->stride) {
        object.shape = shape;
    }
    HeapStatus status = create_object(heap, object, frame, site, result);
    if (status != HEAP_OK) {
        free(data);
    }
    return status;
}

HeapStatus heap_make_dict(Heap *heap, Type key, Type element, bool typed, uint64_t frame,
                          AllocationSite site, Value *result)
{
    ManagedObject object = {.kind = VALUE_DICT, .array = {.element = element},
                            .key_type = key, .typed = typed};
    return create_object(heap, object, frame, site, result);
}

static HeapStatus take_packed(Heap *heap, Type element, void *data, size_t size, size_t capacity,
                              uint64_t frame, AllocationSite site, Value *result)
{
    if (size > INT64_MAX) {
        return HEAP_TOO_LARGE;
    }
    ManagedObject object = {.kind = VALUE_ARRAY, .array = {
        .data = data, .count = size, .capacity = capacity, .element = element}};
    return create_object(heap, object, frame, site, result);
}

HeapStatus heap_take_bytes(Heap *heap, uint8_t *data, size_t size, size_t capacity,
                           uint64_t frame, AllocationSite site, Value *result)
{
    return take_packed(heap, TYPE_BYTE, data, size, capacity, frame, site, result);
}

HeapStatus heap_take_integers(Heap *heap, int64_t *data, size_t size, size_t capacity,
                              uint64_t frame, AllocationSite site, Value *result)
{
    return take_packed(heap, TYPE_INT, data, size, capacity, frame, site, result);
}

HeapStatus heap_bytes(Heap *heap, Value array, uint8_t **data, size_t *size)
{
    ManagedObject *object;
    HeapStatus status = resolve_array(heap, array, &object);
    if (status != HEAP_OK) {
        return status;
    }
    if (object->array.element != TYPE_BYTE) {
        return HEAP_ELEMENT_TYPE;
    }
    *data = object->array.data;
    *size = object->array.count;
    return HEAP_OK;
}

HeapStatus heap_integer_data(Heap *heap, Value array, const int64_t **data, size_t *count)
{
    ManagedObject *object;
    HeapStatus status = resolve_array(heap, array, &object);
    if (status != HEAP_OK) {
        return status;
    }
    if (object->array.element != TYPE_INT) {
        return HEAP_ELEMENT_TYPE;
    }
    *data = object->array.data;
    *count = object->array.count;
    return HEAP_OK;
}

HeapStatus heap_make_signal(Heap *heap, const SignalInfo *definition, uint64_t frame,
                            AllocationSite site, Value *result)
{
    SignalState *signal = signal_create(definition);
    if (!signal) {
        return HEAP_NO_MEMORY;
    }
    ManagedObject object = {.kind = VALUE_SIGNAL, .signal = signal};
    HeapStatus status = create_object(heap, object, frame, site, result);
    if (status != HEAP_OK) {
        signal_destroy(signal);
    }
    return status;
}

SignalState *heap_signal(const Heap *heap, ObjectHandle handle)
{
    const ManagedObject *object = get_object(heap, handle);
    return object && object->kind == VALUE_SIGNAL ? object->signal : NULL;
}

HeapStatus heap_make_generator(Heap *heap, RandomState seed, uint64_t frame,
                               AllocationSite site, Value *result)
{
    ManagedObject object = {.kind = VALUE_RANDOM_GENERATOR, .generator = seed};
    return create_object(heap, object, frame, site, result);
}

RandomState *heap_generator(Heap *heap, ObjectHandle handle)
{
    const ManagedObject *object = get_object(heap, handle);
    return object && object->kind == VALUE_RANDOM_GENERATOR ? &heap->objects[handle.index].generator : NULL;
}

HeapStatus heap_make_file(Heap *heap, FileStream file, uint64_t frame, AllocationSite site, Value *result)
{
    ManagedObject object = {.kind = VALUE_FILE, .file = file};
    return create_object(heap, object, frame, site, result);
}

HeapStatus heap_get_file(Heap *heap, Value value, FileStream **result)
{
    ManagedObject *object;
    HeapStatus status = resolve_managed(heap, value, &object);
    if (status == HEAP_OK && object->kind != VALUE_FILE) {
        return HEAP_ELEMENT_TYPE;
    }
    if (status == HEAP_OK) {
        *result = &object->file;
    }
    return status;
}

HeapStatus heap_make_archive(Heap *heap, Archive *archive, uint64_t frame, AllocationSite site, Value *result)
{
    ManagedObject object = {.kind = VALUE_ARCHIVE, .archive = archive};
    return create_object(heap, object, frame, site, result);
}

HeapStatus heap_make_image(Heap *heap, Image *image, uint64_t frame, AllocationSite site, Value *result)
{
    ManagedObject object = {.kind = VALUE_IMAGE, .image = image};
    return create_object(heap, object, frame, site, result);
}

HeapStatus heap_get_image(Heap *heap, Value value, Image **result)
{
    ManagedObject *object;
    HeapStatus status = resolve_managed(heap, value, &object);
    if (status == HEAP_OK && object->kind != VALUE_IMAGE) {
        return HEAP_ELEMENT_TYPE;
    }
    if (status == HEAP_OK) {
        *result = object->image;
    }
    return status;
}

HeapStatus heap_make_canvas(Heap *heap, Canvas *canvas, uint64_t frame, AllocationSite site, Value *result)
{
    ManagedObject object = {.kind = VALUE_CANVAS, .canvas = canvas};
    return create_object(heap, object, frame, site, result);
}

HeapStatus heap_get_canvas(Heap *heap, Value value, Canvas **result)
{
    ManagedObject *object;
    HeapStatus status = resolve_managed(heap, value, &object);
    if (status == HEAP_OK && object->kind != VALUE_CANVAS) {
        return HEAP_ELEMENT_TYPE;
    }
    if (status == HEAP_OK) {
        *result = object->canvas;
    }
    return status;
}

HeapStatus heap_make_camera(Heap *heap, const Camera *camera, uint64_t frame, AllocationSite site, Value *result)
{
    Camera *copy = malloc(sizeof *copy);
    if (!copy) {
        return HEAP_NO_MEMORY;
    }
    *copy = *camera;
    HeapStatus status = create_object(heap, (ManagedObject){.kind = VALUE_CAMERA, .camera = copy}, frame, site, result);
    if (status != HEAP_OK) {
        free(copy);
    } else {
        copy->previous = NULL;
        copy->next = heap->cameras;
        if (heap->cameras) {
            heap->cameras->previous = copy;
        }
        heap->cameras = copy;
    }
    return status;
}

Camera *heap_camera(const Heap *heap, ObjectHandle handle)
{
    const ManagedObject *object = get_object(heap, handle);
    return object && object->kind == VALUE_CAMERA ? object->camera : NULL;
}

HeapStatus heap_get_camera(Heap *heap, Value value, Camera **result)
{
    ManagedObject *object;
    HeapStatus status = resolve_managed(heap, value, &object);
    if (status == HEAP_OK && object->kind != VALUE_CAMERA) {
        return HEAP_ELEMENT_TYPE;
    }
    if (status == HEAP_OK) {
        *result = object->camera;
    }
    return status;
}

void heap_update_cameras(Heap *heap, double seconds)
{
    for (Camera *camera = heap->cameras; camera; camera = camera->next) {
        camera_update(camera, seconds);
    }
}

HeapStatus heap_make_font(Heap *heap, Font *font, uint64_t frame, AllocationSite site, Value *result)
{
    return create_object(heap, (ManagedObject){.kind = VALUE_FONT, .font = font}, frame, site, result);
}

HeapStatus heap_make_checked_binary(Heap *heap, CheckedBinary *buffer, uint64_t frame, AllocationSite site, Value *result)
{
    return create_object(heap, (ManagedObject){.kind = VALUE_CHECKED_BINARY, .checked = buffer}, frame, site, result);
}

HeapStatus heap_get_checked_binary(Heap *heap, Value value, CheckedBinary **result)
{
    ManagedObject *object;
    HeapStatus status = resolve_managed(heap, value, &object);
    if (status == HEAP_OK && object->kind != VALUE_CHECKED_BINARY) {
        return HEAP_ELEMENT_TYPE;
    }
    if (status == HEAP_OK) {
        *result = object->checked;
    }
    return status;
}

HeapStatus heap_make_spatial_index(Heap *heap, SpatialIndex *index, uint64_t frame, AllocationSite site, Value *result)
{
    return create_object(heap, (ManagedObject){.kind = VALUE_SPATIAL_INDEX, .spatial = index}, frame, site, result);
}

HeapStatus heap_get_spatial_index(Heap *heap, Value value, SpatialIndex **result)
{
    ManagedObject *object;
    HeapStatus status = resolve_managed(heap, value, &object);
    if (status == HEAP_OK && object->kind != VALUE_SPATIAL_INDEX) {
        return HEAP_ELEMENT_TYPE;
    }
    if (status == HEAP_OK) {
        *result = object->spatial;
    }
    return status;
}

HeapStatus heap_make_preload_batch(Heap *heap, PreloadBatch *batch, uint64_t frame, AllocationSite site, Value *result)
{
    return create_object(heap, (ManagedObject){.kind = VALUE_PRELOAD_BATCH, .preload = batch}, frame, site, result);
}

HeapStatus heap_get_preload_batch(Heap *heap, Value value, PreloadBatch **result)
{
    ManagedObject *object;
    HeapStatus status = resolve_managed(heap, value, &object);
    if (status == HEAP_OK && object->kind != VALUE_PRELOAD_BATCH) {
        return HEAP_ELEMENT_TYPE;
    }
    if (status == HEAP_OK) {
        *result = object->preload;
    }
    return status;
}

HeapStatus heap_get_font(Heap *heap, Value value, Font **result)
{
    ManagedObject *object;
    HeapStatus status = resolve_managed(heap, value, &object);
    if (status == HEAP_OK && object->kind != VALUE_FONT) {
        return HEAP_ELEMENT_TYPE;
    }
    if (status == HEAP_OK) {
        *result = object->font;
    }
    return status;
}

HeapStatus heap_make_physics_world(Heap *heap, PhysicsWorld *world, uint64_t frame, AllocationSite site, Value *result)
{
    return create_object(heap, (ManagedObject){.kind = VALUE_PHYSICS_WORLD, .physics_world = world},
                         frame, site, result);
}

HeapStatus heap_get_physics_world(Heap *heap, Value value, PhysicsWorld **result)
{
    ManagedObject *object;
    HeapStatus status = resolve_managed(heap, value, &object);
    if (status == HEAP_OK && object->kind != VALUE_PHYSICS_WORLD) {
        return HEAP_ELEMENT_TYPE;
    }
    if (status == HEAP_OK) {
        *result = object->physics_world;
    }
    return status;
}

HeapStatus heap_make_physics_body(Heap *heap, PhysicsBody *body, uint64_t frame, AllocationSite site, Value *result)
{
    return create_object(heap, (ManagedObject){.kind = VALUE_PHYSICS_BODY, .physics_body = body},
                         frame, site, result);
}

HeapStatus heap_get_physics_body(Heap *heap, Value value, PhysicsBody **result)
{
    ManagedObject *object;
    HeapStatus status = resolve_managed(heap, value, &object);
    if (status == HEAP_OK && object->kind != VALUE_PHYSICS_BODY) {
        return HEAP_ELEMENT_TYPE;
    }
    if (status == HEAP_OK) {
        *result = object->physics_body;
    }
    return status;
}

static HeapStatus native_child_signal(Heap *heap, ObjectHandle parent, size_t index, const SignalInfo *definition,
                                      uint64_t frame, AllocationSite site, Value *result)
{
    Array *array = &heap->objects[parent.index].array;
    if (index >= array->count) {
        size_t count = index + 1;
        if (!reserve(&array->data, &array->capacity, count, sizeof(Entry))) {
            return HEAP_NO_MEMORY;
        }
        memset((Entry *)array->data + array->count, 0, (count - array->count) * sizeof(Entry));
        array->count = count;
        array->element = TYPE_ANY;
    }
    Entry *entry = (Entry *)array->data + index;
    if (entry->owned) {
        *result = entry->value;
        return HEAP_OK;
    }
    Value signal;
    HeapStatus status = heap_make_signal(heap, definition, frame, site, &signal);
    if (status != HEAP_OK) {
        return status;
    }
    ObjectHandle child = signal.as.object.handle;
    heap->objects[child.index].owner = parent;
    heap->objects[child.index].claim = 0;
    *entry = (Entry){.value = heap_borrow(signal), .owned = true};
    *result = entry->value;
    return HEAP_OK;
}

HeapStatus heap_physics_contact_signal(Heap *heap, Value value, bool ending, const SignalInfo *definition,
                                       uint64_t frame, AllocationSite site, Value *result)
{
    PhysicsBody *body;
    HeapStatus status = heap_get_physics_body(heap, value, &body);
    if (status == HEAP_OK) {
        status = native_child_signal(heap, value.as.object.handle, ending, definition, frame, site, result);
    }
    if (status == HEAP_OK) {
        physics_body_contact_signal(body, ending, result->as.object.handle);
    }
    return status;
}

HeapStatus heap_make_physics_joint(Heap *heap, PhysicsJoint *joint, uint64_t frame, AllocationSite site, Value *result)
{
    return create_object(heap, (ManagedObject){.kind = VALUE_PHYSICS_JOINT, .physics_joint = joint},
                         frame, site, result);
}

HeapStatus heap_get_physics_joint(Heap *heap, Value value, PhysicsJoint **result)
{
    ManagedObject *object;
    HeapStatus status = resolve_managed(heap, value, &object);
    if (status == HEAP_OK && object->kind != VALUE_PHYSICS_JOINT) {
        return HEAP_ELEMENT_TYPE;
    }
    if (status == HEAP_OK) {
        *result = object->physics_joint;
    }
    return status;
}

HeapStatus heap_make_sound(Heap *heap, Sound *sound, uint64_t frame, AllocationSite site, Value *result)
{
    return create_object(heap, (ManagedObject){.kind = VALUE_SOUND, .sound = sound}, frame, site, result);
}

HeapStatus heap_get_sound(Heap *heap, Value value, Sound **result)
{
    ManagedObject *object;
    HeapStatus status = resolve_managed(heap, value, &object);
    if (status == HEAP_OK && object->kind != VALUE_SOUND) {
        return HEAP_ELEMENT_TYPE;
    }
    if (status == HEAP_OK) {
        *result = object->sound;
    }
    return status;
}

HeapStatus heap_make_ui_theme(Heap *heap, UiThemeResource *theme, uint64_t frame, AllocationSite site, Value *result)
{
    return create_object(heap, (ManagedObject){.kind = VALUE_UI_THEME, .ui_theme = theme}, frame, site, result);
}

HeapStatus heap_get_ui_theme(Heap *heap, Value value, UiThemeResource **result)
{
    ManagedObject *object;
    HeapStatus status = resolve_managed(heap, value, &object);
    if (status == HEAP_OK) {
        if (object->kind != VALUE_UI_THEME) {
            return HEAP_ELEMENT_TYPE;
        }
        *result = object->ui_theme;
    }
    return status;
}

HeapStatus heap_make_animation(Heap *heap, AnimationDef *definition, uint64_t frame, AllocationSite site, Value *result)
{
    return create_object(heap, (ManagedObject){.kind = VALUE_ANIMATION, .animation = definition}, frame, site, result);
}

HeapStatus heap_get_animation(Heap *heap, Value value, AnimationDef **result)
{
    ManagedObject *object;
    HeapStatus status = resolve_managed(heap, value, &object);
    if (status == HEAP_OK) {
        if (object->kind != VALUE_ANIMATION) {
            return HEAP_ELEMENT_TYPE;
        }
        *result = object->animation;
    }
    return status;
}

HeapStatus heap_make_animator(Heap *heap, Animator *player, uint64_t frame, AllocationSite site, Value *result)
{
    return create_object(heap, (ManagedObject){.kind = VALUE_ANIMATOR, .animator = player}, frame, site, result);
}

HeapStatus heap_get_animator(Heap *heap, Value value, Animator **result)
{
    ManagedObject *object;
    HeapStatus status = resolve_managed(heap, value, &object);
    if (status == HEAP_OK) {
        if (object->kind != VALUE_ANIMATOR) {
            return HEAP_ELEMENT_TYPE;
        }
        *result = object->animator;
    }
    return status;
}

HeapStatus heap_animator_signal(Heap *heap, Value value, AnimationSignal kind, const SignalInfo *definition,
                                uint64_t frame, AllocationSite site, Value *result)
{
    Animator *player;
    HeapStatus status = heap_get_animator(heap, value, &player);
    if (status == HEAP_OK) {
        status = native_child_signal(heap, value.as.object.handle, (size_t)kind, definition, frame, site, result);
    }
    if (status == HEAP_OK) {
        animation_set_signal(player, kind, result->as.object.handle);
    }
    return status;
}

HeapStatus heap_make_tween(Heap *heap, Tween *tween, uint64_t frame, AllocationSite site, Value *result)
{
    return create_object(heap, (ManagedObject){.kind = VALUE_TWEEN, .tween = tween}, frame, site, result);
}

HeapStatus heap_get_tween(Heap *heap, Value value, Tween **result)
{
    ManagedObject *object;
    HeapStatus status = resolve_managed(heap, value, &object);
    if (status == HEAP_OK) {
        if (object->kind != VALUE_TWEEN) {
            return HEAP_ELEMENT_TYPE;
        }
        *result = object->tween;
    }
    return status;
}

HeapStatus heap_tween_signal(Heap *heap, Value value, const SignalInfo *definition, uint64_t frame,
                             AllocationSite site, Value *result)
{
    Tween *tween;
    HeapStatus status = heap_get_tween(heap, value, &tween);
    if (status == HEAP_OK) {
        status = native_child_signal(heap, value.as.object.handle, 0, definition, frame, site, result);
    }
    if (status == HEAP_OK) {
        tween_set_signal(tween, result->as.object.handle);
    }
    return status;
}

HeapStatus heap_make_tilemap(Heap *heap, Tilemap *map, uint64_t frame, AllocationSite site, Value *result)
{
    return create_object(heap, (ManagedObject){.kind = VALUE_TILEMAP, .tilemap = map}, frame, site, result);
}

HeapStatus heap_get_tilemap(Heap *heap, Value value, Tilemap **result)
{
    ManagedObject *object;
    HeapStatus status = resolve_managed(heap, value, &object);
    if (status == HEAP_OK) {
        if (object->kind != VALUE_TILEMAP) {
            return HEAP_ELEMENT_TYPE;
        }
        *result = object->tilemap;
    }
    return status;
}

HeapStatus heap_make_tile_world(Heap *heap, TileWorld *world, uint64_t frame, AllocationSite site, Value *result)
{
    return create_object(heap, (ManagedObject){.kind = VALUE_TILE_WORLD, .tile_world = world}, frame, site, result);
}

HeapStatus heap_get_tile_world(Heap *heap, Value value, TileWorld **result)
{
    ManagedObject *object;
    HeapStatus status = resolve_managed(heap, value, &object);
    if (status == HEAP_OK) {
        if (object->kind != VALUE_TILE_WORLD) {
            return HEAP_ELEMENT_TYPE;
        }
        *result = object->tile_world;
    }
    return status;
}

HeapStatus heap_make_path_grid(Heap *heap, PathGrid *grid, uint64_t frame, AllocationSite site, Value *result)
{
    return create_object(heap, (ManagedObject){.kind = VALUE_PATH_GRID, .path_grid = grid}, frame, site, result);
}

HeapStatus heap_get_path_grid(Heap *heap, Value value, PathGrid **result)
{
    ManagedObject *object;
    HeapStatus status = resolve_managed(heap, value, &object);
    if (status == HEAP_OK) {
        if (object->kind != VALUE_PATH_GRID) {
            return HEAP_ELEMENT_TYPE;
        }
        *result = object->path_grid;
    }
    return status;
}

HeapStatus heap_make_particle_emitter(Heap *heap, ParticleEmitter *emitter, uint64_t frame, AllocationSite site, Value *result)
{
    return create_object(heap, (ManagedObject){.kind = VALUE_PARTICLE_EMITTER, .particles = emitter}, frame, site, result);
}

HeapStatus heap_get_particle_emitter(Heap *heap, Value value, ParticleEmitter **result)
{
    ManagedObject *object;
    HeapStatus status = resolve_managed(heap, value, &object);
    if (status == HEAP_OK) {
        if (object->kind != VALUE_PARTICLE_EMITTER) {
            return HEAP_ELEMENT_TYPE;
        }
        *result = object->particles;
    }
    return status;
}

HeapStatus heap_make_ui(Heap *heap, UiNode *node, uint64_t frame, AllocationSite site, Value *result)
{
    ManagedObject object = {.kind = VALUE_UI_NODE, .ui = node, .array = {.element = TYPE_ANY}};
    HeapStatus status = create_object(heap, object, frame, site, result);
    if (status == HEAP_OK) {
        ui_set_handle(node, result->as.object.handle);
    }
    return status;
}

static HeapStatus resolve_ui(Heap *heap, Value value, ManagedObject **result)
{
    return value.kind == VALUE_UI_NODE ? resolve_managed(heap, value, result) : HEAP_ELEMENT_TYPE;
}

HeapStatus heap_get_ui(Heap *heap, Value value, UiNode **result)
{
    ManagedObject *object;
    HeapStatus status = resolve_ui(heap, value, &object);
    if (status == HEAP_OK) {
        *result = object->ui;
    }
    return status;
}

HeapStatus heap_make_ui_blueprint(Heap *heap, UiPreparedBlueprint *blueprint, uint64_t frame,
                                  AllocationSite site, Value *result)
{
    return create_object(heap, (ManagedObject){.kind = VALUE_UI_BLUEPRINT, .ui_blueprint = blueprint}, frame, site, result);
}

HeapStatus heap_get_ui_blueprint(Heap *heap, Value value, UiPreparedBlueprint **result)
{
    if (value.kind != VALUE_UI_BLUEPRINT) return HEAP_ELEMENT_TYPE;
    ManagedObject *object;
    HeapStatus status = resolve_managed(heap, value, &object);
    if (status == HEAP_OK) *result = object->ui_blueprint;
    return status;
}

Value heap_ui_ref(const UiNode *node)
{
    return node ? (Value){VALUE_UI_NODE, {.object = {.handle = ui_handle(node)}}} : (Value){.kind = VALUE_NIL};
}

UiNode *heap_ui_node(const Heap *heap, ObjectHandle handle)
{
    const ManagedObject *object = get_object(heap, handle);
    return object && object->kind == VALUE_UI_NODE ? object->ui : NULL;
}

HeapStatus heap_ui_signal(Heap *heap, Value parent, UiEvent event, const SignalInfo *definition,
                          uint64_t frame, AllocationSite site, Value *result)
{
    ManagedObject *owner;
    HeapStatus status = resolve_ui(heap, parent, &owner);
    if (status != HEAP_OK) {
        return status;
    }
    if (event == UI_EVENT_ANIMATION_FINISHED) {
        Value animator = {.kind = VALUE_ANIMATOR, .as.object.handle = ui_animator_handle(owner->ui)};
        return heap_animator_signal(heap, animator, ANIMATION_FINISHED, definition, frame, site, result);
    }
    ObjectHandle existing = ui_signal(owner->ui, event);
    if (existing.generation) {
        *result = (Value){VALUE_SIGNAL, {.object = {.handle = existing}}};
        return HEAP_OK;
    }
    if (!ui_prepare_signal(owner->ui, event)) return HEAP_NO_MEMORY;
    Array *array = &owner->array;
    if (!reserve(&array->data, &array->capacity, array->count + 1, sizeof(Entry))) {
        return HEAP_NO_MEMORY;
    }
    Value signal;
    status = heap_make_signal(heap, definition, frame, site, &signal);
    if (status != HEAP_OK) {
        return status;
    }
    ObjectHandle identity = parent.as.object.handle;
    owner = &heap->objects[identity.index];
    ManagedObject *child = &heap->objects[signal.as.object.handle.index];
    child->owner = identity;
    child->claim = 0;
    array = &owner->array;
    *result = heap_borrow(signal);
    ((Entry *)array->data)[array->count++] = (Entry){.value = *result, .owned = true};
    ui_set_signal(owner->ui, event, signal.as.object.handle);
    return HEAP_OK;
}

HeapStatus heap_make_network_host(Heap *heap, NetworkHost *host, uint64_t frame, AllocationSite site, Value *result)
{
    return create_object(heap, (ManagedObject){.kind = VALUE_NET_HOST, .network = host}, frame, site, result);
}

NetworkHost *heap_network_host(const Heap *heap, ObjectHandle handle)
{
    const ManagedObject *object = get_object(heap, handle);
    return object && object->kind == VALUE_NET_HOST ? object->network : NULL;
}

HeapStatus heap_get_network_host(Heap *heap, Value value, NetworkHost **result)
{
    ManagedObject *object;
    HeapStatus status = resolve_managed(heap, value, &object);
    if (status == HEAP_OK) {
        if (object->kind != VALUE_NET_HOST) {
            return HEAP_ELEMENT_TYPE;
        }
        *result = object->network;
    }
    return status;
}

HeapStatus heap_network_signal(Heap *heap, Value value, NetworkEventKind kind, const SignalInfo *definition,
                               uint64_t frame, AllocationSite site, Value *result)
{
    NetworkHost *host;
    HeapStatus status = heap_get_network_host(heap, value, &host);
    if (status == HEAP_OK) {
        status = native_child_signal(heap, value.as.object.handle, (size_t)kind, definition, frame, site, result);
    }
    if (status == HEAP_OK) {
        network_set_signal(host, kind, result->as.object.handle);
    }
    return status;
}

HeapStatus heap_make_socket(Heap *heap, InternetSocket *socket, uint64_t frame, AllocationSite site, Value *result)
{
    return create_object(heap, (ManagedObject){.kind = VALUE_SOCKET, .socket = socket}, frame, site, result);
}

HeapStatus heap_get_socket(Heap *heap, Value value, InternetSocket **result)
{
    ManagedObject *object;
    HeapStatus status = resolve_managed(heap, value, &object);
    if (status == HEAP_OK) {
        if (object->kind != VALUE_SOCKET) {
            return HEAP_ELEMENT_TYPE;
        }
        *result = object->socket;
    }
    return status;
}

HeapStatus heap_make_web_transfer(Heap *heap, WebTransfer *transfer, bool websocket, uint64_t frame,
                                  AllocationSite site, Value *result)
{
    ValueKind kind = websocket ? VALUE_WEBSOCKET : VALUE_HTTP_REQUEST;
    return create_object(heap, (ManagedObject){.kind = kind, .web = transfer}, frame, site, result);
}

HeapStatus heap_get_web_transfer(Heap *heap, Value value, WebTransfer **result)
{
    ManagedObject *object;
    HeapStatus status = resolve_managed(heap, value, &object);
    if (status == HEAP_OK) {
        if (object->kind != VALUE_HTTP_REQUEST && object->kind != VALUE_WEBSOCKET) {
            return HEAP_ELEMENT_TYPE;
        }
        *result = object->web;
    }
    return status;
}

HeapStatus heap_get_archive(Heap *heap, Value value, Archive **result)
{
    ManagedObject *object;
    HeapStatus status = resolve_managed(heap, value, &object);
    if (status == HEAP_OK && object->kind != VALUE_ARCHIVE) {
        return HEAP_ELEMENT_TYPE;
    }
    if (status == HEAP_OK) {
        *result = object->archive;
    }
    return status;
}

HeapStatus heap_make_timer(Heap *heap, TimerState state, const SignalInfo *finished, uint64_t frame,
                           AllocationSite site, Value *result)
{
    TimerState *timer = malloc(sizeof *timer);
    Entry *entry = malloc(sizeof *entry);
    if (!timer || !entry) {
        free(timer);
        free(entry);
        return HEAP_NO_MEMORY;
    }
    *timer = state;
    ManagedObject object = {.kind = VALUE_TIMER, .timer = timer,
                            .array = {.data = entry, .capacity = 1, .element = TYPE_ANY}};
    HeapStatus status = create_object(heap, object, frame, site, result);
    if (status != HEAP_OK) {
        free(timer);
        free(entry);
        return status;
    }
    Value signal;
    status = heap_make_signal(heap, finished, frame, site, &signal);
    if (status != HEAP_OK) {
        heap_free(heap, *result);
        return status;
    }
    ObjectHandle parent = result->as.object.handle;
    ObjectHandle child = signal.as.object.handle;
    heap->objects[child.index].owner = parent;
    heap->objects[child.index].claim = 0;
    *entry = (Entry){.value = heap_borrow(signal), .owned = true};
    heap->objects[parent.index].array.count = 1;
    timer->finished = child;
    return HEAP_OK;
}

TimerState *heap_timer(Heap *heap, ObjectHandle handle)
{
    const ManagedObject *object = get_object(heap, handle);
    return object && object->kind == VALUE_TIMER ? object->timer : NULL;
}

HeapStatus heap_bind(Heap *heap, RootLocation location, Value prior, Value incoming, Value *result)
{
    if (heap_check(heap, incoming) != HEAP_OK) {
        return HEAP_STALE;
    }
    if (value_is_managed(prior)) {
        const ManagedObject *old = get_object(heap, prior.as.object.handle);
        if (has_claim(old, prior) && old->root.frame == location.frame && old->root.slot == location.slot) {
            if (value_is_managed(incoming)) {
                if (object_handle_equal(prior.as.object.handle, incoming.as.object.handle)) {
                    *result = prior;
                    return HEAP_OK;
                }
                if (owned_by(heap, incoming.as.object.handle, prior.as.object.handle)) {
                    return HEAP_DEPENDENT;
                }
            }
            if (old->active_iterators) return HEAP_ITERATING;
            if (heap_mutation_blocked(heap, prior) || lifecycle_release_blocked(heap, prior.as.object.handle)) {
                return HEAP_MUTATION_GUARDED;
            }
            destroy_tree(heap, prior.as.object.handle.index);
            if (heap_check(heap, incoming) != HEAP_OK) return HEAP_STALE;
        }
    }
    if (value_is_managed(incoming)) {
        ManagedObject *object = &heap->objects[incoming.as.object.handle.index];
        if (has_claim(object, incoming) && object->root.slot == UNBOUND_ROOT) {
            object->root = location;
            note_root_location(heap, object);
        } else {
            incoming = heap_borrow(incoming);
        }
    }
    *result = incoming;
    return HEAP_OK;
}

HeapStatus heap_return(Heap *heap, uint64_t from, uint64_t caller, Value value, Value *result)
{
    if (heap_check(heap, value) != HEAP_OK) {
        return HEAP_STALE;
    }
    if (value_is_managed(value)) {
        ManagedObject *object = &heap->objects[value.as.object.handle.index];
        if (has_claim(object, value) && object->root.frame == from) {
            object->root = (RootLocation){.frame = caller, .slot = UNBOUND_ROOT};
            note_ownership_transfer(heap, object, NULL);
            note_root_location(heap, object);
        } else {
            value = heap_borrow(value);
        }
    }
    *result = value;
    return HEAP_OK;
}

void heap_root_scope(Heap *heap, Value value, uint64_t scope)
{
    if (value_is_managed(value) && heap_check(heap, value) == HEAP_OK) {
        ManagedObject *object = &heap->objects[value.as.object.handle.index];
        if (has_claim(object, value) && object->root.slot == UNBOUND_ROOT) {
            object->root.scope = scope;
            note_root_location(heap, object);
        }
    }
}

HeapStatus heap_free(Heap *heap, Value value)
{
    if (heap_mutation_blocked(heap, value)) {
        return HEAP_MUTATION_GUARDED;
    }
    ManagedObject *object;
    HeapStatus status = resolve_managed(heap, value, &object);
    if (status != HEAP_OK) {
        if (status == HEAP_STALE) heap->repeated_release = true;
        return status;
    }
    if (!has_claim(object, value)) {
        heap->last_borrowed = value.as.object.handle;
        return HEAP_BORROWED;
    }
    if (object->active_iterators) return HEAP_ITERATING;
    if (lifecycle_release_blocked(heap, value.as.object.handle)) return HEAP_LIFECYCLE_REENTRY;
    destroy_tree(heap, value.as.object.handle.index);
    return HEAP_OK;
}

void heap_release_temporary_collection(Heap *heap, uint64_t frame, Value value)
{
    if (value.kind != VALUE_ARRAY && value.kind != VALUE_DICT) {
        return;
    }
    const ManagedObject *object = value_object(heap, value.as.object.handle, value.kind);
    if (has_claim(object, value) && object->root.frame == frame && object->root.slot == UNBOUND_ROOT) {
        // Respect the same iterator and mutation guards as an explicit free.
        (void)heap_free(heap, value);
    }
}

static bool should_unwind_root(const ManagedObject *object, uint64_t owner, bool scope)
{
    return object->live && !object->owner.generation && !object->active_iterators &&
           (scope ? object->root.scope : object->root.frame) == owner;
}

static int compare_root_handles(const void *left, const void *right)
{
    uint32_t a = ((const ObjectHandle *)left)->index, b = ((const ObjectHandle *)right)->index;
    return (a > b) - (a < b);
}

static void unwind_roots(Heap *heap, uint64_t owner, bool scope)
{
    for (HeapRootJournal *journal = heap->root_journals; journal; journal = journal->previous) {
        if (journal->incomplete || owner <= (scope ? journal->after_scope : journal->after_frame)) continue;
        ObjectHandle *handles = journal->overflow ? journal->overflow : journal->local;
        if (journal->count > 1) qsort(handles, journal->count, sizeof *handles, compare_root_handles);
        size_t count = journal->count;
        if (heap->entered_records) {
            for (size_t i = 0; i < count; ++i) {
                handles = journal->overflow ? journal->overflow : journal->local;
                ObjectHandle handle = handles[i];
                const ManagedObject *object = get_object(heap, handle);
                if (object && should_unwind_root(object, owner, scope)) exit_tree(heap, handle.index);
            }
        }
        for (size_t i = 0; i < count; ++i) {
            handles = journal->overflow ? journal->overflow : journal->local;
            ObjectHandle handle = handles[i];
            const ManagedObject *object = get_object(heap, handle);
            if (object && should_unwind_root(object, owner, scope)) destroy_tree(heap, handle.index);
        }
        return;
    }
    if (heap->entered_records) {
        for (size_t i = 0; i < heap->count; ++i) {
            if (should_unwind_root(&heap->objects[i], owner, scope)) exit_tree(heap, (uint32_t)i);
        }
    }
    for (size_t i = 0; i < heap->count; ++i) {
        if (should_unwind_root(&heap->objects[i], owner, scope)) destroy_tree(heap, (uint32_t)i);
    }
}

void heap_unwind(Heap *heap, uint64_t frame)
{
    unwind_roots(heap, frame, false);
}

bool heap_root_iterating(const Heap *heap, uint64_t frame)
{
    for (size_t i = 0; i < heap->count; ++i) {
        const ManagedObject *object = &heap->objects[i];
        if (object->live && !object->owner.generation && object->root.frame == frame && object->active_iterators) {
            return true;
        }
    }
    return false;
}

static bool should_unwind_global(const ManagedObject *object, uint32_t first, uint32_t count)
{
    return object->live && !object->owner.generation && !object->active_iterators && object->root.frame == 0 &&
           object->root.slot >= first && object->root.slot - first < count;
}

void heap_unwind_globals(Heap *heap, uint32_t first, uint32_t count)
{
    if (heap->entered_records) {
        for (size_t i = 0; i < heap->count; ++i) {
            if (should_unwind_global(&heap->objects[i], first, count)) exit_tree(heap, (uint32_t)i);
        }
    }
    for (size_t i = 0; i < heap->count; ++i) {
        if (should_unwind_global(&heap->objects[i], first, count)) {
            destroy_tree(heap, (uint32_t)i);
        }
    }
}

void heap_unwind_scope(Heap *heap, uint64_t scope)
{
    unwind_roots(heap, scope, true);
}

size_t heap_report_leaks(const Heap *heap, FILE *out, DiagnosticStyle style)
{
    size_t leaks = 0;
    for (size_t i = 0; i < heap->count; ++i) {
        const ManagedObject *object = &heap->objects[i];
        if (object->live && !object->owner.generation &&
            (object->kind != VALUE_SIGNAL || object->root.frame != 0)) {
            const char *kind = allocation_kind(object->kind);
            Diagnostic diag = {.warning = true, .resource_kind = kind, .memory_operation = "unreleased allocation",
                .help = "Free the owning value when it is no longer needed."};
            if (object->root.frame == 0 && object->root.slot != UNBOUND_ROOT) {
                diag.lifetime = "module-level";
                diag.help = "Release the module's owning binding during shutdown.";
            } else {
                diag.lifetime = "local instance";
            }
            const OwnershipTrace *trace = ownership_trace(heap, (uint32_t)i);
            if (trace) {
                diagnostic_note(&diag, trace->transfer.source, trace->transfer.span, "ownership transferred here");
                if (object->root.slot == UNBOUND_ROOT && trace->temporary_borrow.source) {
                    diagnostic_note(&diag, trace->temporary_borrow.source, trace->temporary_borrow.span,
                                    "temporary owning value passed to a borrowed parameter here");
                    diag.help = "Bind the allocation to an owning variable and free it, or create the owned resource inside the factory.";
                }
            }
            diagnostic_set(&diag, object->allocated.source, object->allocated.span, "BL5002",
                           "%s allocation #%" PRIu64 " was not freed", kind, object->claim);
            diagnostic_write(out, style, &diag, NULL, 0);
            ++leaks;
        }
    }
    if (heap->history_incomplete) {
        Diagnostic diag = {.warning = true};
        diagnostic_set(&diag, NULL, (Span){0}, "BL5004", "allocation history could not record every release");
        diagnostic_write(out, style, &diag, NULL, 0);
    }
    return leaks;
}

void heap_destroy(Heap *heap)
{
    // Leaked roots have already been reported. Final reclamation does not execute script.
    heap->lifecycle_callback = NULL;
    heap->debug = false;
    free(heap->history);
    free(heap->ownership_traces);
    free(heap->iterators);
    for (size_t i = 0; i < heap->count; ++i) {
        if (heap->objects[i].live && !heap->objects[i].owner.generation) {
            destroy_tree(heap, (uint32_t)i);
        }
    }
    free(heap->objects);
    types_destroy(&heap->types);
    *heap = (Heap){0};
}

HeapStatus heap_count(Heap *heap, Value value, size_t *count)
{
    ManagedObject *object;
    HeapStatus status = resolve_collection(heap, value, &object);
    if (status == HEAP_OK) {
        *count = object->array.count;
    }
    return status;
}

static Value read_packed(const Array *array, size_t index)
{
    switch (array->element) {
    case TYPE_BYTE: return value_integer(((const uint8_t *)array->data)[index]);
    case TYPE_SHORT: return value_integer(((const uint16_t *)array->data)[index]);
    case TYPE_INT: return value_integer(((const int64_t *)array->data)[index]);
    default: return (Value){VALUE_FLOAT, {.decimal = ((const double *)array->data)[index]}};
    }
}

static void write_packed(Array *array, size_t index, Value value)
{
    switch (array->element) {
    case TYPE_BYTE: ((uint8_t *)array->data)[index] = value.as.byte; break;
    case TYPE_SHORT: ((uint16_t *)array->data)[index] = value.as.short_int; break;
    case TYPE_INT: ((int64_t *)array->data)[index] = value.as.integer; break;
    default: ((double *)array->data)[index] = value.as.decimal; break;
    }
}

static Value array_value(const Array *array, size_t index)
{
    const Entry *entries = array->data;
    return is_packed(array->element) ? read_packed(array, index) : entries[index].value;
}

static unsigned char *packed_record_row(const Heap *heap, const ManagedObject *record)
{
    const ManagedObject *parent = &heap->objects[record->packed_parent.index];
    return parent->packed_fields + record->packed_index * record->shape->stride;
}

unsigned char *heap_packed_record_data(Heap *heap, Value value)
{
    ManagedObject *record;
    return !heap_mutation_blocked(heap, value) && resolve_dict(heap, value, &record) == HEAP_OK &&
           record->packed_parent.generation ?
           packed_record_row(heap, record) : NULL;
}

static Value decode_field(const RecordField *field, const unsigned char *row)
{
    const unsigned char *bytes = row + field->offset;
    int64_t integer;
    switch (type_base(field->type)) {
    case TYPE_NIL: return (Value){.kind = VALUE_NIL};
    case TYPE_BOOL: return value_bool(*bytes != 0);
    case TYPE_BYTE: return value_integer(*bytes);
    case TYPE_SHORT: {
        uint16_t value;
        memcpy(&value, bytes, sizeof value);
        return value_integer(value);
    }
    case TYPE_NUMBER:
        if (*bytes++) {
            double value;
            memcpy(&value, bytes, sizeof value);
            return (Value){VALUE_FLOAT, {.decimal = value}};
        }
        memcpy(&integer, bytes, sizeof integer);
        return value_integer(integer);
    case TYPE_FLOAT: {
        double value;
        memcpy(&value, bytes, sizeof value);
        return (Value){VALUE_FLOAT, {.decimal = value}};
    }
    case TYPE_ENUM:
        memcpy(&integer, bytes, sizeof integer);
        return (Value){VALUE_ENUM, {.enumeration = {field->type, integer}}};
    case TYPE_VEC2: {
        Vec2 value;
        memcpy(&value, bytes, sizeof value);
        return (Value){VALUE_VEC2, {.vec2 = value}};
    }
    case TYPE_RECT: {
        Rect value;
        memcpy(&value, bytes, sizeof value);
        return (Value){VALUE_RECT, {.rect = value}};
    }
    case TYPE_COLOR: {
        uint32_t value;
        memcpy(&value, bytes, sizeof value);
        return (Value){VALUE_COLOR, {.color = value}};
    }
    default:
        memcpy(&integer, bytes, sizeof integer);
        return (Value){VALUE_INT, {.integer = integer}};
    }
}

static void encode_field(const RecordField *field, unsigned char *row, Value value)
{
    unsigned char *bytes = row + field->offset;
    switch (type_base(field->type)) {
    case TYPE_NIL: break;
    case TYPE_BOOL: *bytes = value.as.boolean ? 1 : 0; break;
    case TYPE_BYTE: *bytes = value.as.byte; break;
    case TYPE_SHORT: memcpy(bytes, &value.as.short_int, sizeof value.as.short_int); break;
    case TYPE_FLOAT: memcpy(bytes, &value.as.decimal, sizeof value.as.decimal); break;
    case TYPE_ENUM: memcpy(bytes, &value.as.enumeration.integer, sizeof value.as.enumeration.integer); break;
    case TYPE_VEC2: memcpy(bytes, &value.as.vec2, sizeof value.as.vec2); break;
    case TYPE_RECT: memcpy(bytes, &value.as.rect, sizeof value.as.rect); break;
    case TYPE_COLOR: memcpy(bytes, &value.as.color, sizeof value.as.color); break;
    case TYPE_NUMBER: {
        bool decimal = value.kind == VALUE_FLOAT;
        *bytes++ = decimal ? 1 : 0;
        if (decimal) {
            memcpy(bytes, &value.as.decimal, sizeof value.as.decimal);
        } else {
            int64_t integer = 0;
            value_as_integer(value, &integer);
            memcpy(bytes, &integer, sizeof integer);
        }
        break;
    }
    default: memcpy(bytes, &value.as.integer, sizeof value.as.integer); break;
    }
}

static Value collection_value(const Heap *heap, const ManagedObject *object, size_t index)
{
    const Entry *entries = object->array.data;
    if (object->packed_parent.generation) {
        return decode_field(&object->shape->fields[index], packed_record_row(heap, object));
    }
    return object->kind == VALUE_DICT ? entries[index].value : array_value(&object->array, index);
}

static Value collection_key(const ManagedObject *object, size_t index)
{
    if (object->nominal) {
        return value_string(object->shape->fields[index].name);
    }
    return object->kind == VALUE_DICT ? object->keys[index].value : value_integer((int64_t)index);
}

static void describe_entry(const Heap *heap, const ManagedObject *object, size_t index, HeapEntry *result)
{
    *result = (HeapEntry){.key = collection_key(object, index), .value = collection_value(heap, object, index)};
    if (object->kind == VALUE_DICT) {
        result->field_type = object->nominal ? object->shape->fields[index].type : object->keys[index].type;
    }
    if (!object->packed_parent.generation && (object->kind == VALUE_DICT || !is_packed(object->array.element))) {
        const Entry *entries = object->array.data;
        result->owned = entries[index].owned;
    }
}

bool heap_inspect_entry(const Heap *heap, Value value, size_t index, HeapEntry *result)
{
    const ManagedObject *object = value.kind == VALUE_ARRAY || value.kind == VALUE_DICT ?
        value_object(heap, value.as.object.handle, value.kind) : NULL;
    if (!object || index >= object->array.count) {
        return false;
    }
    describe_entry(heap, object, index, result);
    return true;
}

HeapStatus heap_entry(Heap *heap, Value value, size_t index, HeapEntry *result)
{
    ManagedObject *object;
    HeapStatus status = resolve_collection(heap, value, &object);
    if (status != HEAP_OK) {
        return status;
    }
    if (index >= object->array.count) {
        return HEAP_BOUNDS;
    }
    describe_entry(heap, object, index, result);
    return heap_check(heap, result->value);
}

static void pack_record(Heap *heap, ManagedObject *parent, size_t index, Entry entry)
{
    if (parent->kind != VALUE_ARRAY || !parent->shape || !entry.owned) {
        return;
    }
    ManagedObject *child = &heap->objects[entry.value.as.object.handle.index];
    const Entry *fields = child->array.data;
    unsigned char *row = parent->packed_fields + index * parent->shape->stride;
    memset(row, 0, parent->shape->stride);
    for (size_t i = 0; i < parent->shape->count; ++i) {
        encode_field(&parent->shape->fields[i], row, fields[i].value);
    }
    free(child->array.data);
    free(child->keys);
    child->array.data = NULL;
    child->array.capacity = 0;
    child->keys = NULL;
    child->key_capacity = 0;
    child->packed_parent = handle_of(heap, parent);
    child->packed_index = index;
}

static HeapStatus unpack_record(Heap *heap, ManagedObject *record)
{
    if (!record->packed_parent.generation) {
        return HEAP_OK;
    }
    size_t count = record->shape->count;
    Entry *entries = count ? malloc(count * sizeof *entries) : NULL;
    DictionaryKey *keys = count ? malloc(count * sizeof *keys) : NULL;
    if (count && (!entries || !keys)) {
        free(entries);
        free(keys);
        return HEAP_NO_MEMORY;
    }
    unsigned char *row = packed_record_row(heap, record);
    for (size_t i = 0; i < count; ++i) {
        const RecordField *field = &record->shape->fields[i];
        entries[i] = (Entry){.value = decode_field(field, row)};
        keys[i] = (DictionaryKey){value_string(field->name), field->type};
    }
    record->array.data = entries;
    record->array.capacity = count;
    record->keys = keys;
    record->key_capacity = count;
    record->packed_parent = (ObjectHandle){0};
    return HEAP_OK;
}

HeapStatus heap_array_get(Heap *heap, Value value, size_t index, Value *result)
{
    ManagedObject *object;
    HeapStatus status = resolve_array(heap, value, &object);
    if (status != HEAP_OK) {
        return status;
    }
    const Array *array = &object->array;
    if (index >= array->count) {
        return HEAP_BOUNDS;
    }
    *result = array_value(array, index);
    return heap_check(heap, *result);
}

HeapStatus heap_array_find(Heap *heap, Value value, Value target, bool prefer_current, size_t *index)
{
    ManagedObject *object;
    HeapStatus status = resolve_array(heap, value, &object);
    if (status != HEAP_OK) {
        return status;
    }
    status = heap_check(heap, target);
    if (status != HEAP_OK) {
        return status;
    }
    const Array *array = &object->array;
    for (uint32_t token = prefer_current ? array->iterator_head : 0; token;) {
        const ArrayIterator *iterator = &heap->iterators[token - 1];
        if (iterator->has_current && value_equal(array_value(array, iterator->current), target)) {
            *index = iterator->current;
            return HEAP_OK;
        }
        token = iterator->next_token;
    }
    for (size_t i = 0; i < array->count; ++i) {
        if (value_equal(array_value(array, i), target)) {
            *index = i;
            return HEAP_OK;
        }
    }
    *index = SIZE_MAX;
    return HEAP_OK;
}

static Entry make_entry(Heap *heap, ManagedObject *owner, Value value, bool adopt)
{
    Entry entry = {.value = heap_borrow(value)};
    if (adopt && value_is_managed(value)) {
        ManagedObject *child = &heap->objects[value.as.object.handle.index];
        ObjectHandle parent = handle_of(heap, owner);
        if (has_claim(child, value) && !owned_by(heap, parent, value.as.object.handle)) {
            note_ownership_transfer(heap, child, owner);
            child->owner = parent;
            child->claim = 0;
            if (has_lifecycle(child)) mark_lifecycle_children(heap, owner, pending_lifecycle(child));
            if (child->active_iterators) {
                adjust_iterator_counts(heap, parent, child->active_iterators, true);
            }
            entry.owned = true;
        }
    }
    value_retain(entry.value);
    return entry;
}

static bool guarded_adoption(const Heap *heap, Value value, bool adopt)
{
    return adopt && value_is_managed(value) &&
           has_claim(&heap->objects[value.as.object.handle.index], value) &&
           (heap_mutation_blocked(heap, value) || lifecycle_release_blocked(heap, value.as.object.handle));
}

static HeapStatus check_element(Heap *heap, const Array *array, Value value, Value *cast)
{
    HeapStatus status = heap_check(heap, value);
    if (status == HEAP_OK && (value.kind == VALUE_VOID || coerce_live(heap, value, array->element, cast))) {
        return HEAP_ELEMENT_TYPE;
    }
    return status;
}

HeapStatus heap_array_reserve(Heap *heap, Value value, size_t capacity)
{
    ManagedObject *object;
    HeapStatus status = resolve_array(heap, value, &object);
    if (status != HEAP_OK) {
        return status;
    }
    Array *array = &object->array;
    size_t size = element_size(array->element);
    if (capacity > INT64_MAX || capacity > SIZE_MAX / size) {
        return HEAP_TOO_LARGE;
    }
    if (!reserve(&array->data, &array->capacity, capacity, size)) {
        return HEAP_NO_MEMORY;
    }
    if (object->shape && (capacity > SIZE_MAX / object->shape->stride ||
        !reserve(&object->packed_fields, &object->packed_capacity, capacity, object->shape->stride))) {
        return HEAP_NO_MEMORY;
    }
    return HEAP_OK;
}

static void move_packed_rows(Heap *heap, ManagedObject *object, size_t to, size_t from, size_t count)
{
    size_t stride = object->shape->stride;
    memmove(object->packed_fields + to * stride, object->packed_fields + from * stride, count * stride);
    const Entry *entries = object->array.data;
    for (size_t i = to; i < to + count; ++i) {
        if (entries[i].owned) {
            heap->objects[entries[i].value.as.object.handle.index].packed_index = i;
        }
    }
}

static HeapStatus array_insert(Heap *heap, Value value, const size_t *position, Value element, bool adopt)
{
    if (heap_mutation_blocked(heap, value)) {
        return HEAP_MUTATION_GUARDED;
    }
    ManagedObject *object;
    HeapStatus status = resolve_array(heap, value, &object);
    if (status != HEAP_OK) {
        return status;
    }
    Array *array = &object->array;
    size_t index = position ? *position : array->count;
    if (index > array->count) {
        return HEAP_BOUNDS;
    }
    Value cast;
    status = check_element(heap, array, element, &cast);
    if (status != HEAP_OK) {
        return status;
    }
    if (guarded_adoption(heap, cast, adopt)) {
        return HEAP_MUTATION_GUARDED;
    }
    if (array->count >= INT64_MAX) {
        return HEAP_TOO_LARGE;
    }
    status = heap_array_reserve(heap, value, array->count + 1);
    if (status != HEAP_OK) {
        return status;
    }
    if (index < array->count) {
        size_t width = element_size(array->element);
        size_t count = array->count - index;
        unsigned char *start = (unsigned char *)array->data + index * width;
        memmove(start + width, start, count * width);
        if (object->shape) {
            move_packed_rows(heap, object, index + 1, index, count);
        }
        for (uint32_t token = array->iterator_head; token;) {
            ArrayIterator *iterator = &heap->iterators[token - 1];
            if (index < iterator->end) {
                ++iterator->end;
            }
            if (index < iterator->next) {
                ++iterator->next;
            }
            if (iterator->has_current && index <= iterator->current) {
                ++iterator->current;
            }
            token = iterator->next_token;
        }
    }
    Entry entry = {0};
    if (is_packed(array->element)) {
        write_packed(array, index, cast);
    } else {
        entry = make_entry(heap, object, cast, adopt);
        ((Entry *)array->data)[index] = entry;
        pack_record(heap, object, index, entry);
    }
    ++array->count;
    return publish_lifecycle(heap, object, entry);
}

HeapStatus heap_array_add(Heap *heap, Value value, Value element, bool adopt)
{
    return array_insert(heap, value, NULL, element, adopt);
}

HeapStatus heap_array_insert(Heap *heap, Value value, size_t index, Value element, bool adopt)
{
    return array_insert(heap, value, &index, element, adopt);
}

static void detach_child(Heap *heap, ManagedObject *child, RootLocation root, uint64_t claim)
{
    if (child->active_iterators) {
        adjust_iterator_counts(heap, child->owner, child->active_iterators, false);
    }
    note_ownership_transfer(heap, child, get_object(heap, child->owner));
    child->owner = (ObjectHandle){0};
    child->root = root;
    child->claim = claim;
    note_root_location(heap, child);
}

HeapStatus heap_borrow_temporary_arguments(Heap *heap, Value arguments, uint64_t frame,
                                           HeapReadRoot read_root, void *context)
{
    ManagedObject *array;
    HeapStatus status = resolve_array(heap, arguments, &array);
    if (status != HEAP_OK) {
        return status;
    }
    if (!has_claim(array, arguments) || array->root.frame != frame || array->root.slot != UNBOUND_ROOT ||
        is_packed(array->array.element)) {
        return HEAP_OK;
    }
    Entry *entries = array->array.data;
    for (size_t i = 0; i < array->array.count; ++i) {
        if (!entries[i].owned) {
            continue;
        }
        Value argument = entries[i].value;
        ManagedObject *child = &heap->objects[argument.as.object.handle.index];
        if (child->root.slot == UNBOUND_ROOT) {
            continue;
        }
        // An array literal takes ownership. Restore the original claim only if its binding still holds it.
        Value owner = read_root(context, child->root);
        if (owner.kind != argument.kind || !owner.as.object.claim ||
            !object_handle_equal(owner.as.object.handle, argument.as.object.handle)) {
            continue;
        }
        if (heap_mutation_blocked(heap, argument)) {
            return HEAP_MUTATION_GUARDED;
        }
        status = unpack_record(heap, child);
        if (status != HEAP_OK) {
            return status;
        }
        detach_child(heap, child, child->root, owner.as.object.claim);
        entries[i].owned = false;
    }
    return HEAP_OK;
}

static HeapStatus replace_entry(Heap *heap, ManagedObject *object, size_t index, Value cast, bool adopt)
{
    if (guarded_adoption(heap, cast, adopt)) {
        return HEAP_MUTATION_GUARDED;
    }
    Entry *entries = object->array.data;
    Entry previous = entries[index];
    uint32_t child = entry_child(previous);
    if (child && value_is_managed(cast)) {
        ObjectHandle old = handle_of(heap, &heap->objects[child - 1]);
        if (previous.owned && object_handle_equal(old, cast.as.object.handle)) {
            return HEAP_OK;
        }
        if (owned_by(heap, cast.as.object.handle, old)) {
            return HEAP_DEPENDENT;
        }
    }
    if (child && heap->objects[child - 1].active_iterators) return HEAP_ITERATING;
    if (child && lifecycle_release_blocked(heap, handle_of(heap, &heap->objects[child - 1]))) {
        return HEAP_LIFECYCLE_REENTRY;
    }
    uint32_t parent = handle_of(heap, object).index;
    entries[index] = make_entry(heap, object, cast, adopt);
    if (!previous.owned) {
        value_release(previous.value);
    }
    if (child) {
        destroy_tree(heap, child - 1);
        object = &heap->objects[parent];
        entries = object->array.data;
    }
    pack_record(heap, object, index, entries[index]);
    return publish_lifecycle(heap, object, entries[index]);
}

HeapStatus heap_array_set(Heap *heap, Value value, size_t index, Value element)
{
    if (heap_mutation_blocked(heap, value)) {
        return HEAP_MUTATION_GUARDED;
    }
    ManagedObject *object;
    HeapStatus status = resolve_array(heap, value, &object);
    if (status != HEAP_OK) {
        return status;
    }
    Array *array = &object->array;
    if (index >= array->count) {
        return HEAP_BOUNDS;
    }
    Value cast;
    status = check_element(heap, array, element, &cast);
    if (status != HEAP_OK) {
        return status;
    }
    if (is_packed(array->element)) {
        write_packed(array, index, cast);
        return HEAP_OK;
    }
    return replace_entry(heap, object, index, cast, true);
}

static HeapStatus create_owner(Heap *heap, ManagedObject object, const Value *children, size_t count,
                               uint64_t frame, AllocationSite site, Value *result)
{
    Entry *entries = malloc(count * sizeof *entries);
    if (!entries) {
        return HEAP_NO_MEMORY;
    }
    object.array = (Array){.data = entries, .capacity = count, .element = TYPE_ANY};
    HeapStatus status = create_object(heap, object, frame, site, result);
    if (status != HEAP_OK) {
        free(entries);
        return status;
    }
    ManagedObject *owner = &heap->objects[result->as.object.handle.index];
    for (size_t i = 0; i < count; ++i) {
        entries[i] = make_entry(heap, owner, children[i], true);
    }
    owner->array.count = count;
    return HEAP_OK;
}

HeapStatus heap_make_room_stream(Heap *heap, RoomStreamSource source, Value rooms, uint64_t frame,
                                 AllocationSite site, Value *result)
{
    return create_owner(heap, (ManagedObject){.kind = VALUE_ROOM_STREAM, .room_source = source},
                        &rooms, 1, frame, site, result);
}

HeapStatus heap_get_room_stream(Heap *heap, Value value, RoomStreamSource *source, Value *rooms)
{
    ManagedObject *object;
    HeapStatus status = resolve_managed(heap, value, &object);
    if (status != HEAP_OK) {
        return status;
    }
    if (object->kind != VALUE_ROOM_STREAM) {
        return HEAP_ELEMENT_TYPE;
    }
    *source = object->room_source;
    *rooms = ((const Entry *)object->array.data)[0].value;
    return HEAP_OK;
}

HeapStatus heap_make_tile_room(Heap *heap, size_t index, Value map, Value data, uint64_t frame,
                                AllocationSite site, Value *result)
{
    const Value children[] = {map, data};
    return create_owner(heap, (ManagedObject){.kind = VALUE_TILE_ROOM, .room_index = index},
                        children, sizeof children / sizeof *children, frame, site, result);
}

HeapStatus heap_get_tile_room(Heap *heap, Value value, size_t *index, Value *map, Value *data)
{
    ManagedObject *object;
    HeapStatus status = resolve_managed(heap, value, &object);
    if (status != HEAP_OK) {
        return status;
    }
    if (object->kind != VALUE_TILE_ROOM) {
        return HEAP_ELEMENT_TYPE;
    }
    const Entry *entries = object->array.data;
    *index = object->room_index;
    *map = entries[0].value;
    *data = entries[1].value;
    return HEAP_OK;
}

HeapStatus heap_make_tile_collision(Heap *heap, TileCollision *collision, Value bodies, uint64_t frame,
                                    AllocationSite site, Value *result)
{
    return create_owner(heap, (ManagedObject){.kind = VALUE_TILE_COLLISION, .tile_collision = collision},
                        &bodies, 1, frame, site, result);
}

HeapStatus heap_get_tile_collision(Heap *heap, Value value, TileCollision **result, Value *bodies)
{
    ManagedObject *object;
    HeapStatus status = resolve_managed(heap, value, &object);
    if (status == HEAP_OK) {
        if (object->kind != VALUE_TILE_COLLISION) {
            return HEAP_ELEMENT_TYPE;
        }
        *result = object->tile_collision;
        *bodies = ((const Entry *)object->array.data)[0].value;
    }
    return status;
}

HeapStatus heap_set_tile_collision_bodies(Heap *heap, Value value, Value bodies)
{
    ManagedObject *object;
    HeapStatus status = resolve_managed(heap, value, &object);
    if (status != HEAP_OK) {
        return status;
    }
    return object->kind == VALUE_TILE_COLLISION ? replace_entry(heap, object, 0, bodies, true) : HEAP_ELEMENT_TYPE;
}

static void swap_array_entries(Heap *heap, ManagedObject *object, size_t first, size_t second)
{
    Array *array = &object->array;
    size_t width = element_size(array->element);
    unsigned char *a = (unsigned char *)array->data + first * width;
    unsigned char *b = (unsigned char *)array->data + second * width;
    unsigned char entry[sizeof(Entry)];
    memcpy(entry, a, width);
    memcpy(a, b, width);
    memcpy(b, entry, width);
    if (object->shape) {
        const Entry *entries = array->data;
        width = object->shape->stride;
        a = object->packed_fields + first * width;
        b = object->packed_fields + second * width;
        if (entries[first].owned && entries[second].owned) {
            for (size_t i = 0; i < width; ++i) {
                unsigned char byte = a[i];
                a[i] = b[i];
                b[i] = byte;
            }
        } else if (entries[first].owned) {
            memcpy(a, b, width);
        } else if (entries[second].owned) {
            memcpy(b, a, width);
        }
        if (entries[first].owned) {
            heap->objects[entries[first].value.as.object.handle.index].packed_index = first;
        }
        if (entries[second].owned) {
            heap->objects[entries[second].value.as.object.handle.index].packed_index = second;
        }
    }
}

HeapStatus heap_array_swap(Heap *heap, Value value, size_t first, size_t second)
{
    if (heap_mutation_blocked(heap, value)) {
        return HEAP_MUTATION_GUARDED;
    }
    ManagedObject *object;
    HeapStatus status = resolve_array(heap, value, &object);
    if (status != HEAP_OK) {
        return status;
    }
    if (object->array.iterator_head) {
        return HEAP_ITERATING;
    }
    if (first >= object->array.count || second >= object->array.count) {
        return HEAP_BOUNDS;
    }
    if (first != second) {
        swap_array_entries(heap, object, first, second);
    }
    return HEAP_OK;
}

HeapStatus heap_array_reverse(Heap *heap, Value value)
{
    if (heap_mutation_blocked(heap, value)) {
        return HEAP_MUTATION_GUARDED;
    }
    ManagedObject *object;
    HeapStatus status = resolve_array(heap, value, &object);
    if (status != HEAP_OK || object->array.count < 2) {
        return status;
    }
    if (object->array.iterator_head) {
        return HEAP_ITERATING;
    }
    size_t count = object->array.count;
    for (size_t i = 0; i < count / 2; ++i) {
        swap_array_entries(heap, object, i, count - 1 - i);
    }
    return HEAP_OK;
}

HeapStatus heap_array_reorder(Heap *heap, Value value, size_t *order, size_t count)
{
    if (heap_mutation_blocked(heap, value)) {
        return HEAP_MUTATION_GUARDED;
    }
    ManagedObject *object;
    HeapStatus status = resolve_array(heap, value, &object);
    if (status != HEAP_OK) {
        return status;
    }
    if (count != object->array.count) {
        return HEAP_BOUNDS;
    }
    if (object->array.iterator_head) {
        return HEAP_ITERATING;
    }
    for (size_t i = 0; i < count; ++i) {
        status = heap_check(heap, array_value(&object->array, i));
        if (status != HEAP_OK) {
            return status;
        }
    }
    // Every index is consumed once. The permutation is built by the sorter.
    for (size_t i = 0; i < count; ++i) {
        size_t current = i;
        while (order[current] != i) {
            size_t source = order[current];
            swap_array_entries(heap, object, current, source);
            order[current] = current;
            current = source;
        }
        order[current] = current;
    }
    return HEAP_OK;
}

HeapStatus heap_array_slice(Heap *heap, Value value, size_t start, size_t length, uint64_t frame,
                            AllocationSite site, Value *result)
{
    ManagedObject *object;
    HeapStatus status = resolve_array(heap, value, &object);
    if (status != HEAP_OK) {
        return status;
    }
    if (start > object->array.count || length > object->array.count - start) {
        return HEAP_BOUNDS;
    }
    Type element = object->array.element;
    bool packed = is_packed(element);
    status = heap_make_array(heap, element, packed ? length : 0, frame, site, result);
    if (status != HEAP_OK || length == 0) {
        return status;
    }
    const Array *source = &heap->objects[value.as.object.handle.index].array;
    if (packed) {
        size_t width = element_size(element);
        void *data = heap->objects[result->as.object.handle.index].array.data;
        memcpy(data, (const unsigned char *)source->data + start * width, length * width);
        return HEAP_OK;
    }
    status = heap_array_reserve(heap, *result, length);
    for (size_t i = 0; status == HEAP_OK && i < length; ++i) {
        status = heap_array_add(heap, *result, array_value(source, start + i), false);
    }
    if (status != HEAP_OK) {
        heap_free(heap, *result);
    }
    return status;
}

static HeapStatus remove_entry(Heap *heap, ManagedObject *object, size_t index,
                               uint64_t frame, Value *result)
{
    Array *array = &object->array;
    if (object->kind == VALUE_ARRAY && is_packed(array->element)) {
        *result = read_packed(array, index);
    } else {
        Entry *entries = array->data;
        Entry entry = entries[index];
        if (entry.factory_arguments) {
            ManagedObject *arguments = &heap->objects[entry.factory_arguments - 1];
            if (arguments->active_iterators) return HEAP_ITERATING;
            if (lifecycle_release_blocked(heap, handle_of(heap, arguments))) return HEAP_LIFECYCLE_REENTRY;
            uint32_t parent = handle_of(heap, object).index;
            destroy_tree(heap, entry.factory_arguments - 1);
            object = &heap->objects[parent];
            array = &object->array;
        }
        if (entry.owned) {
            if (heap_mutation_blocked(heap, entry.value) || lifecycle_release_blocked(heap, entry.value.as.object.handle)) {
                return HEAP_MUTATION_GUARDED;
            }
            uint64_t claim = new_claim(heap);
            if (!claim) {
                return HEAP_TOO_LARGE;
            }
            ManagedObject *child = &heap->objects[entry.value.as.object.handle.index];
            HeapStatus status = unpack_record(heap, child);
            if (status != HEAP_OK) {
                return status;
            }
            detach_child(heap, child, (RootLocation){.frame = frame, .slot = UNBOUND_ROOT}, claim);
            entry.value.as.object.claim = claim;
        }
        *result = entry.value;
    }
    size_t size = object->kind == VALUE_DICT ? sizeof(Entry) : element_size(array->element);
    char *bytes = (char *)array->data + index * size;
    --array->count;
    memmove(bytes, bytes + size, (array->count - index) * size);
    if (object->kind == VALUE_DICT) {
        DictionaryKey *key = &object->keys[index];
        value_release(key->value);
        memmove(key, key + 1, (array->count - index) * sizeof *key);
    } else if (object->shape) {
        move_packed_rows(heap, object, index, index + 1, array->count - index);
    }
    for (uint32_t token = array->iterator_head; token;) {
        ArrayIterator *iterator = &heap->iterators[token - 1];
        if (index < iterator->end) {
            --iterator->end;
        }
        if (index < iterator->next) {
            --iterator->next;
        }
        if (iterator->has_current) {
            if (iterator->current == index) {
                iterator->has_current = false;
            } else if (index < iterator->current) {
                --iterator->current;
            }
        }
        token = iterator->next_token;
    }
    return HEAP_OK;
}

HeapStatus heap_array_remove(Heap *heap, Value value, size_t index, uint64_t frame, Value *result)
{
    if (heap_mutation_blocked(heap, value)) {
        return HEAP_MUTATION_GUARDED;
    }
    ManagedObject *object;
    HeapStatus status = resolve_array(heap, value, &object);
    if (status != HEAP_OK) {
        return status;
    }
    if (index >= object->array.count) {
        return HEAP_BOUNDS;
    }
    return remove_entry(heap, object, index, frame, result);
}

static bool reserve_ui_children(ManagedObject *parent, size_t count)
{
    return ui_reserve_children(parent->ui, ui_child_count(parent->ui) + count) &&
           reserve(&parent->array.data, &parent->array.capacity, parent->array.count + count, sizeof(Entry));
}

static void own_ui(Heap *heap, ManagedObject *parent, ManagedObject *child)
{
    Array *owned = &parent->array;
    note_ownership_transfer(heap, child, parent);
    child->owner = handle_of(heap, parent);
    child->claim = 0;
    if (has_lifecycle(child)) mark_lifecycle_children(heap, parent, pending_lifecycle(child));
    ((Entry *)owned->data)[owned->count++] = (Entry){.value = heap_ui_ref(child->ui), .owned = true};
}

static void attach_ui(Heap *heap, ManagedObject *parent, ManagedObject *child, bool internal)
{
    own_ui(heap, parent, child);
    if (internal) ui_attach_private(parent->ui, child->ui);
    else ui_attach(parent->ui, child->ui);
}

static size_t ui_child_slot(const ManagedObject *parent, ObjectHandle child)
{
    const Entry *entries = parent->array.data;
    for (size_t i = parent->array.count; i-- > 0;) {
        if (entries[i].owned && entries[i].value.kind == VALUE_UI_NODE &&
            object_handle_equal(entries[i].value.as.object.handle, child)) {
            return i;
        }
    }
    return SIZE_MAX;
}

HeapStatus heap_ui_set_tooltip(Heap *heap, Value owner_value, Value tooltip_value, uint64_t delay)
{
    if (heap_mutation_blocked(heap, owner_value) || heap_mutation_blocked(heap, tooltip_value)) return HEAP_MUTATION_GUARDED;
    ManagedObject *owner;
    HeapStatus status = resolve_ui(heap, owner_value, &owner);
    if (status != HEAP_OK) return status;
    UiNode *old = ui_tooltip(owner->ui);
    ManagedObject *tooltip = NULL;
    if (tooltip_value.kind != VALUE_NIL) {
        status = resolve_ui(heap, tooltip_value, &tooltip);
        if (status != HEAP_OK) return status;
        if (tooltip->ui == old) {
            ui_bind_tooltip(owner->ui, old, delay);
            return HEAP_OK;
        }
        if (!ui_accepts_tooltip(owner->ui, tooltip->ui) ||
            owned_by(heap, owner_value.as.object.handle, tooltip_value.as.object.handle)) return HEAP_UI_TREE;
        if (!has_claim(tooltip, tooltip_value)) return HEAP_BORROWED;
        if (tooltip->active_iterators) return HEAP_ITERATING;
        if (!ui_prepare_tooltip(owner->ui)) return HEAP_NO_MEMORY;
    }
    if (!tooltip && !old) return HEAP_OK;
    if (owner->active_iterators) return HEAP_ITERATING;
    Array *array = &owner->array;
    size_t slot = SIZE_MAX;
    ObjectHandle old_handle = {0};
    if (old) {
        old_handle = ui_handle(old);
        slot = ui_child_slot(owner, old_handle);
        if (slot == SIZE_MAX) return HEAP_UI_TREE;
        if (heap_mutation_blocked(heap, heap_ui_ref(old))) return HEAP_MUTATION_GUARDED;
        if (heap->objects[old_handle.index].active_iterators) return HEAP_ITERATING;
        if (lifecycle_release_blocked(heap, old_handle)) return HEAP_LIFECYCLE_REENTRY;
    } else if (!reserve(&array->data, &array->capacity, array->count + 1, sizeof(Entry))) {
        return HEAP_NO_MEMORY;
    }
    if (old) {
        Entry *entry = (Entry *)array->data + slot;
        --array->count;
        memmove(entry, entry + 1, (array->count - slot) * sizeof *entry);
    }
    if (tooltip) own_ui(heap, owner, tooltip);
    ui_bind_tooltip(owner->ui, tooltip ? tooltip->ui : NULL, delay);
    if (old) destroy_tree(heap, old_handle.index);
    return HEAP_OK;
}

HeapStatus heap_ui_adopt_value(Heap *heap, Value node, Value value)
{
    ManagedObject *owner, *child;
    HeapStatus status = resolve_ui(heap, node, &owner);
    if (status == HEAP_OK) status = resolve_managed(heap, value, &child);
    if (status != HEAP_OK) return status;
    if (child->owner.generation || !has_claim(child, value) ||
        (value.kind != VALUE_DICT && value.kind != VALUE_SIGNAL && value.kind != VALUE_ANIMATOR)) return HEAP_ELEMENT_TYPE;
    if (heap_mutation_blocked(heap, node) || heap_mutation_blocked(heap, value)) return HEAP_MUTATION_GUARDED;
    Array *array = &owner->array;
    if (!reserve(&array->data, &array->capacity, array->count + 1, sizeof(Entry))) return HEAP_NO_MEMORY;
    ((Entry *)array->data)[array->count++] = make_entry(heap, owner, value, true);
    return HEAP_OK;
}

const char *heap_ui_animate(Heap *heap, Value owner, AnimationSystem *system, const GameClock *clock,
                            AnimationDef *definition, Text initial, bool autoplay, double speed,
                            uint64_t frame, AllocationSite site)
{
    UiNode *node;
    HeapStatus status = heap_get_ui(heap, owner, &node);
    if (status != HEAP_OK) return heap_status_message(status);
    if (!system || !clock) return "AnimatedImage requires an animation system";
    bool created = definition == NULL;
    const char *failure = created ? animation_sequence(&definition) : NULL;
    Animator *player = NULL;
    if (!failure) failure = animation_instance(system, definition, true, false, &player);
    if (created) animation_release(definition);
    if (!failure) failure = animation_speed(player, speed, clock);
    if (!failure && (initial.length || animation_clip_count(animation_definition(player)))) {
        failure = animation_select(player, initial, clock);
        if (!failure && autoplay) failure = animation_play(player, animation_current_clip(player),
                                                           ANIMATION_FORWARD, -1, true, clock);
    }
    if (failure) {
        animation_destroy_player(player);
        return failure;
    }
    Value animator;
    status = heap_make_animator(heap, player, frame, site, &animator);
    if (status != HEAP_OK) {
        animation_destroy_player(player);
        return heap_status_message(status);
    }
    status = heap_ui_adopt_value(heap, owner, animator);
    if (status != HEAP_OK) {
        heap_free(heap, animator);
        return heap_status_message(status);
    }
    return ui_bind_animator(node, player, animator.as.object.handle);
}

HeapStatus heap_ui_adopt_children(Heap *heap, Value parent_value, Value children)
{
    ManagedObject *parent, *array;
    HeapStatus status = resolve_ui(heap, parent_value, &parent);
    if (status != HEAP_OK) {
        return status;
    }
    status = resolve_array(heap, children, &array);
    if (status != HEAP_OK) {
        return status;
    }
    size_t count = array->array.count;
    if (count > ui_child_limit(parent->ui) - ui_public_child_count(parent->ui) ||
        !has_claim(array, children) || (count && is_packed(array->array.element)) ||
        owned_by(heap, parent_value.as.object.handle, children.as.object.handle)) {
        return HEAP_UI_CHILDREN;
    }
    if (array->active_iterators) {
        return HEAP_ITERATING;
    }
    const Entry *entries = array->array.data;
    for (size_t i = 0; i < count; ++i) {
        Value value = entries[i].value;
        ManagedObject *child;
        if (!entries[i].owned || resolve_ui(heap, value, &child) != HEAP_OK || ui_parent(child->ui) ||
            !object_handle_equal(child->owner, children.as.object.handle)) {
            return HEAP_UI_CHILDREN;
        }
        if (!ui_accepts_child(parent->ui, child->ui) ||
            owned_by(heap, parent_value.as.object.handle, value.as.object.handle)) {
            return HEAP_UI_TREE;
        }
    }
    if (!reserve_ui_children(parent, count)) {
        return HEAP_NO_MEMORY;
    }
    for (size_t i = 0; i < count; ++i) {
        ManagedObject *child = &heap->objects[entries[i].value.as.object.handle.index];
        attach_ui(heap, parent, child, false);
    }
    array->array.count = 0;
    destroy_tree(heap, children.as.object.handle.index);
    return HEAP_OK;
}

HeapStatus heap_guard_ui(Heap *heap, Value tree, HeapMutationGuard *guard)
{
    ManagedObject *object;
    HeapStatus status = resolve_ui(heap, tree, &object);
    if (status != HEAP_OK) return status;
    *guard = (HeapMutationGuard){.object = tree.as.object.handle, .previous = heap->mutation_guards};
    heap->mutation_guards = guard;
    adjust_iterator_counts(heap, guard->object, 1, true);
    return HEAP_OK;
}

HeapStatus heap_ui_adopt_row(Heap *heap, Value parent_value, Value child_value, uint64_t factory_frame)
{
    ManagedObject *parent, *child;
    HeapStatus status = resolve_ui(heap, parent_value, &parent);
    if (status == HEAP_OK) status = resolve_ui(heap, child_value, &child);
    if (status != HEAP_OK) return status;
    if (!has_claim(child, child_value) || child->root.frame != factory_frame || ui_parent(child->ui)) return HEAP_BORROWED;
    if (!ui_accepts_item_content(parent->ui, child->ui) || owned_by(heap, parent_value.as.object.handle, child_value.as.object.handle))
        return HEAP_UI_TREE;
    if (child->active_iterators) return HEAP_ITERATING;
    if (!reserve_ui_children(parent, 1)) return HEAP_NO_MEMORY;
    attach_ui(heap, parent, child, true);
    return HEAP_OK;
}

HeapStatus heap_ui_discard_row(Heap *heap, Value parent_value, uint64_t frame)
{
    ManagedObject *parent;
    HeapStatus status = resolve_ui(heap, parent_value, &parent);
    if (status != HEAP_OK) return status;
    size_t count = ui_private_child_count(parent->ui);
    if (!ui_has_items(parent->ui) || !count) return HEAP_UI_TREE;
    UiNode *child = ui_child(parent->ui, count - 1);
    ObjectHandle handle = ui_handle(child);
    size_t slot = ui_child_slot(parent, handle);
    if (slot == SIZE_MAX) return HEAP_UI_TREE;
    if (heap->objects[handle.index].active_iterators) return HEAP_ITERATING;
    Value value;
    status = remove_entry(heap, parent, slot, frame, &value);
    if (status != HEAP_OK) return status;
    ui_detach(child);
    return heap_free(heap, value);
}

HeapStatus heap_ui_reserve(Heap *heap, Value value, size_t children)
{
    ManagedObject *parent;
    HeapStatus status = resolve_ui(heap, value, &parent);
    if (status != HEAP_OK) return status;
    return reserve_ui_children(parent, children) ? HEAP_OK : HEAP_NO_MEMORY;
}

static HeapStatus add_ui_child(Heap *heap, Value parent_value, Value child_value, bool reparent, bool internal)
{
    if (heap_mutation_blocked(heap, parent_value) || heap_mutation_blocked(heap, child_value))
        return HEAP_MUTATION_GUARDED;
    ManagedObject *parent, *child;
    HeapStatus status = resolve_ui(heap, parent_value, &parent);
    if (status != HEAP_OK) {
        return status;
    }
    status = resolve_ui(heap, child_value, &child);
    if (status != HEAP_OK) {
        return status;
    }
    const UiNode *old_node = ui_parent(child->ui);
    if (ui_item_content(child->ui) || ui_file_dialog_owner(child->ui)) return HEAP_UI_TREE;
    if (old_node == parent->ui) {
        return HEAP_OK;
    }
    if (!ui_accepts_child(parent->ui, child->ui) ||
        owned_by(heap, parent_value.as.object.handle, child_value.as.object.handle)) {
        return HEAP_UI_TREE;
    }
    ManagedObject *old = NULL;
    size_t slot = SIZE_MAX;
    if (old_node && reparent) {
        old = &heap->objects[ui_handle(old_node).index];
        slot = ui_child_slot(old, child_value.as.object.handle);
        if (slot == SIZE_MAX) {
            return HEAP_UI_TREE;
        }
    } else if (!has_claim(child, child_value)) {
        return HEAP_BORROWED;
    }
    if (child->active_iterators || !reserve_ui_children(parent, 1)) {
        return child->active_iterators ? HEAP_ITERATING : HEAP_NO_MEMORY;
    }
    if (old) {
        Entry *entries = old->array.data;
        --old->array.count;
        memmove(entries + slot, entries + slot + 1, (old->array.count - slot) * sizeof *entries);
    }
    attach_ui(heap, parent, child, internal);
    return HEAP_OK;
}

HeapStatus heap_ui_add(Heap *heap, Value parent, Value child, bool reparent)
{
    return add_ui_child(heap, parent, child, reparent, false);
}

HeapStatus heap_ui_add_private(Heap *heap, Value parent, Value child)
{
    return add_ui_child(heap, parent, child, false, true);
}

HeapStatus heap_ui_detach(Heap *heap, Value parent_value, Value child_value, uint64_t frame, Value *result)
{
    if (heap_mutation_blocked(heap, parent_value) || heap_mutation_blocked(heap, child_value))
        return HEAP_MUTATION_GUARDED;
    ManagedObject *parent, *child;
    HeapStatus status = resolve_ui(heap, parent_value, &parent);
    if (status != HEAP_OK) {
        return status;
    }
    status = resolve_ui(heap, child_value, &child);
    if (status != HEAP_OK) {
        return status;
    }
    size_t slot = ui_child_slot(parent, child_value.as.object.handle);
    if (slot == SIZE_MAX || ui_parent(child->ui) != parent->ui || ui_kind(child->ui) == UI_TOOLTIP ||
        ui_item_content(child->ui) || ui_file_dialog_owner(child->ui)) {
        return HEAP_UI_TREE;
    }
    status = remove_entry(heap, parent, slot, frame, result);
    if (status == HEAP_OK) {
        ui_detach(child->ui);
    }
    return status;
}

static HeapStatus truncate_collection(Heap *heap, ManagedObject *object, size_t count)
{
    Array *array = &object->array;
    if (object->kind == VALUE_DICT || !is_packed(array->element)) {
        Entry *entries = array->data;
        if (object->active_iterators || heap->lifecycle_guards) {
            for (size_t i = count; i < array->count; ++i) {
                uint32_t child = entry_child(entries[i]);
                if (child && heap->objects[child - 1].active_iterators) return HEAP_ITERATING;
                if (child && lifecycle_release_blocked(heap, handle_of(heap, &heap->objects[child - 1]))) {
                    return HEAP_LIFECYCLE_REENTRY;
                }
            }
        }
        uint32_t parent = handle_of(heap, object).index;
        if (heap->entered_records && object->lifecycle_children) {
            for (size_t i = count; i < array->count; ++i) {
                uint32_t child = entry_child(entries[i]);
                if (child) exit_tree(heap, child - 1);
                object = &heap->objects[parent];
                array = &object->array;
                entries = array->data;
            }
        }
        while (array->count > count) {
            Entry entry = entries[--array->count];
            if (object->kind == VALUE_DICT) {
                value_release(object->keys[array->count].value);
            }
            if (!entry.owned) {
                value_release(entry.value);
            }
            uint32_t child = entry_child(entry);
            if (child) destroy_tree_raw(heap, child - 1);
        }
    }
    array->count = count;
    for (uint32_t token = array->iterator_head; token;) {
        ArrayIterator *iterator = &heap->iterators[token - 1];
        if (iterator->end > count) {
            iterator->end = count;
        }
        if (iterator->next > count) {
            iterator->next = count;
        }
        if (iterator->current >= count) {
            iterator->has_current = false;
        }
        token = iterator->next_token;
    }
    return HEAP_OK;
}

HeapStatus heap_clear(Heap *heap, Value value)
{
    if (heap_mutation_blocked(heap, value)) {
        return HEAP_MUTATION_GUARDED;
    }
    ManagedObject *object;
    HeapStatus status = resolve_collection(heap, value, &object);
    if (status != HEAP_OK) {
        return status;
    }
    return object->nominal ? HEAP_FIXED_FIELDS : truncate_collection(heap, object, 0);
}

HeapStatus heap_array_resize(Heap *heap, Value value, size_t count, uint64_t frame, AllocationSite site)
{
    if (heap_mutation_blocked(heap, value)) {
        return HEAP_MUTATION_GUARDED;
    }
    ManagedObject *object;
    HeapStatus status = resolve_array(heap, value, &object);
    if (status != HEAP_OK || object->array.count == count) {
        return status;
    }
    size_t previous = object->array.count;
    if (count < previous) {
        return truncate_collection(heap, object, count);
    }
    Type element = object->array.element;
    Type base = type_base(element);
    Value initial = {0};
    bool scalar = value_scalar_default(element, &initial);
    if (!scalar && (base != TYPE_ARRAY && (base != TYPE_DICT || types_shape(&heap->types, element)))) {
        return HEAP_NO_DEFAULT;
    }
    status = heap_array_reserve(heap, value, count);
    if (status != HEAP_OK) {
        return status;
    }
    Array *array = &object->array;
    if (is_packed(element)) {
        size_t width = element_size(element);
        memset((unsigned char *)array->data + previous * width, 0, (count - previous) * width);
        array->count = count;
        return HEAP_OK;
    }
    Type nested = scalar ? TYPE_ANY : types_element(&heap->types, element);
    Type key = base == TYPE_DICT ? types_key(&heap->types, element) : TYPE_ANY;
    while (array->count < count) {
        if (!scalar) {
            status = base == TYPE_ARRAY ? heap_make_array(heap, nested, 0, frame, site, &initial) :
                heap_make_dict(heap, key, nested, element != TYPE_DICT, frame, site, &initial);
            object = &heap->objects[value.as.object.handle.index];
            array = &object->array;
            if (status != HEAP_OK) {
                truncate_collection(heap, object, previous);
                return status;
            }
        }
        ((Entry *)array->data)[array->count++] = make_entry(heap, object, initial, true);
    }
    return HEAP_OK;
}

static size_t find_key(const ManagedObject *object, Value key)
{
    for (size_t i = 0; i < object->array.count; ++i) {
        if (value_equal(collection_key(object, i), key)) {
            return i;
        }
    }
    return SIZE_MAX;
}

static HeapStatus lookup_dict_key(Heap *heap, Value dictionary, Value key, ManagedObject **object, size_t *index)
{
    HeapStatus status = resolve_dict(heap, dictionary, object);
    if (status != HEAP_OK) {
        return status;
    }
    if (!value_dictionary_key(key, (*object)->key_type, &key)) {
        return HEAP_KEY_TYPE;
    }
    *index = find_key(*object, key);
    return HEAP_OK;
}

HeapStatus heap_dict_get(Heap *heap, Value dictionary, Value key, Value *result)
{
    return heap_dict_get_or(heap, dictionary, key, NULL, result);
}

HeapStatus heap_dict_get_or(Heap *heap, Value dictionary, Value key, const Value *fallback, Value *result)
{
    ManagedObject *object;
    size_t index;
    HeapStatus status = lookup_dict_key(heap, dictionary, key, &object, &index);
    if (status != HEAP_OK) {
        return status;
    }
    if (index == SIZE_MAX) {
        if (!fallback && object->nominal) {
            return HEAP_UNKNOWN_FIELD;
        }
        *result = fallback ? *fallback : (Value){.kind = VALUE_NIL};
    } else {
        *result = collection_value(heap, object, index);
    }
    return heap_check(heap, *result);
}

HeapStatus heap_dict_get_factory(Heap *heap, Value dictionary, Value key, Value *factory, Value *arguments)
{
    *factory = *arguments = (Value){.kind = VALUE_NIL};
    ManagedObject *object;
    size_t index;
    HeapStatus status = lookup_dict_key(heap, dictionary, key, &object, &index);
    if (status != HEAP_OK) {
        return status;
    }
    if (index == SIZE_MAX) {
        return object->nominal ? HEAP_UNKNOWN_FIELD : HEAP_OK;
    }
    *factory = collection_value(heap, object, index);
    uint32_t child = ((const Entry *)object->array.data)[index].factory_arguments;
    if (child) {
        *arguments = (Value){VALUE_ARRAY, {.object.handle = handle_of(heap, &heap->objects[child - 1])}};
    }
    return heap_check(heap, *factory);
}

HeapStatus heap_dict_contains(Heap *heap, Value dictionary, Value key, bool *present)
{
    ManagedObject *object;
    size_t index;
    HeapStatus status = lookup_dict_key(heap, dictionary, key, &object, &index);
    if (status == HEAP_OK) {
        *present = index != SIZE_MAX;
    }
    return status;
}

HeapStatus heap_dict_entries(Heap *heap, Value dictionary, bool keys, uint64_t frame, AllocationSite site, Value *result)
{
    ManagedObject *object;
    HeapStatus status = resolve_dict(heap, dictionary, &object);
    if (status != HEAP_OK) {
        return status;
    }
    Type element = keys ? object->key_type : object->array.element;
    size_t count = object->array.count;
    status = heap_make_array(heap, element, 0, frame, site, result);
    if (status != HEAP_OK) {
        return status;
    }
    status = heap_array_reserve(heap, *result, count);
    object = &heap->objects[dictionary.as.object.handle.index];
    for (size_t i = 0; status == HEAP_OK && i < count; ++i) {
        Value entry = keys ? collection_key(object, i) : collection_value(heap, object, i);
        status = heap_array_add(heap, *result, entry, false);
    }
    if (status != HEAP_OK) {
        heap_free(heap, *result);
    }
    return status;
}

HeapStatus heap_dict_reserve(Heap *heap, Value dictionary, size_t capacity)
{
    ManagedObject *object;
    HeapStatus status = resolve_dict(heap, dictionary, &object);
    if (status != HEAP_OK) {
        return status;
    }
    if (capacity > INT64_MAX || capacity > SIZE_MAX / sizeof(Entry) ||
        capacity > SIZE_MAX / sizeof *object->keys) {
        return HEAP_TOO_LARGE;
    }
    Array *array = &object->array;
    return reserve(&array->data, &array->capacity, capacity, sizeof(Entry)) &&
           reserve(&object->keys, &object->key_capacity, capacity, sizeof *object->keys) ?
           HEAP_OK : HEAP_NO_MEMORY;
}

static HeapStatus store_dict_field(Heap *heap, Value dictionary, Value key, Value value,
                                  Type field_type, bool unique, bool adopt)
{
    ManagedObject *object;
    HeapStatus status = resolve_dict(heap, dictionary, &object);
    if (status != HEAP_OK) {
        return status;
    }
    if (!value_dictionary_key(key, object->key_type, &key)) {
        return HEAP_KEY_TYPE;
    }
    size_t index = find_key(object, key);
    if (unique && index != SIZE_MAX) {
        return HEAP_DUPLICATE_KEY;
    }
    if (object->nominal) {
        return index == SIZE_MAX ? HEAP_FIXED_FIELDS : heap_record_set(heap, dictionary, index, value);
    }
    if (heap_mutation_blocked(heap, dictionary)) return HEAP_MUTATION_GUARDED;
    Array *array = &object->array;
    Value cast;
    status = check_element(heap, array, value, &cast);
    if (status != HEAP_OK) {
        return status;
    }
    if (index != SIZE_MAX) {
        Type type = object->keys[index].type;
        if (heap_coerce(heap, cast, type, &cast)) {
            return HEAP_ELEMENT_TYPE;
        }
        if (heap_coerce(heap, cast, array->element, &cast)) {
            return HEAP_ELEMENT_TYPE;
        }
        return replace_entry(heap, object, index, cast, adopt);
    }
    if (field_type == TYPE_INFER) {
        status = heap_value_type(heap, cast, &field_type);
        if (status != HEAP_OK) {
            return status;
        }
    } else if (heap_coerce(heap, cast, field_type, &cast)) {
        return HEAP_ELEMENT_TYPE;
    }
    if (array->count >= INT64_MAX) {
        return HEAP_TOO_LARGE;
    }
    if (heap_coerce(heap, cast, array->element, &cast)) {
        return HEAP_ELEMENT_TYPE;
    }
    if (guarded_adoption(heap, cast, adopt)) {
        return HEAP_MUTATION_GUARDED;
    }
    status = heap_dict_reserve(heap, dictionary, array->count + 1);
    if (status != HEAP_OK) {
        return status;
    }
    value_retain(key);
    object->keys[array->count] = (DictionaryKey){key, field_type};
    Entry entry = make_entry(heap, object, cast, adopt);
    ((Entry *)array->data)[array->count++] = entry;
    return publish_lifecycle(heap, object, entry);
}

HeapStatus heap_dict_set(Heap *heap, Value dictionary, Value key, Value value, Type field_type)
{
    return store_dict_field(heap, dictionary, key, value, field_type, false, true);
}

HeapStatus heap_dict_set_factory(Heap *heap, Value dictionary, Value key, Value factory, Value arguments,
                                 uint64_t frame, AllocationSite site)
{
    ManagedObject *registry, *array;
    size_t index;
    HeapStatus status = lookup_dict_key(heap, dictionary, key, &registry, &index);
    if (status != HEAP_OK || registry->nominal) {
        return status != HEAP_OK ? status : HEAP_FIXED_FIELDS;
    }
    status = resolve_array(heap, arguments, &array);
    if (status != HEAP_OK) {
        return status;
    }
    if (index != SIZE_MAX) {
        uint32_t previous = entry_child(((const Entry *)registry->array.data)[index]);
        if (previous) {
            ObjectHandle old = handle_of(heap, &heap->objects[previous - 1]);
            for (size_t i = 0; i < array->array.count; ++i) {
                Value argument = array_value(&array->array, i);
                if (value_is_managed(argument) && owned_by(heap, argument.as.object.handle, old)) {
                    return HEAP_DEPENDENT;
                }
            }
        }
    }
    bool temporary = has_claim(array, arguments) && array->root.frame == frame && array->root.slot == UNBOUND_ROOT;
    if (temporary && heap_mutation_blocked(heap, arguments)) {
        return HEAP_MUTATION_GUARDED;
    }
    if (temporary && owned_by(heap, dictionary.as.object.handle, arguments.as.object.handle)) {
        return HEAP_DEPENDENT;
    }
    if (!temporary) {
        Value snapshot;
        status = heap_copy(heap, arguments, false, frame, site, &snapshot);
        if (status != HEAP_OK) {
            return status;
        }
        arguments = snapshot;
    }
    status = heap_dict_set(heap, dictionary, key, factory, TYPE_FN);
    if (status != HEAP_OK) {
        if (!temporary) {
            heap_free(heap, arguments);
        }
        return status;
    }
    registry = &heap->objects[dictionary.as.object.handle.index];
    Entry *entry = &((Entry *)registry->array.data)[index == SIZE_MAX ? registry->array.count - 1 : index];
    entry->factory_arguments = arguments.as.object.handle.index + 1;
    array = &heap->objects[arguments.as.object.handle.index];
    note_ownership_transfer(heap, array, registry);
    array->owner = dictionary.as.object.handle;
    array->claim = 0;
    if (has_lifecycle(array)) mark_lifecycle_children(heap, registry, pending_lifecycle(array));
    if (array->active_iterators) {
        adjust_iterator_counts(heap, array->owner, array->active_iterators, true);
    }
    return publish_lifecycle(heap, registry, (Entry){.value = arguments, .owned = true});
}

HeapStatus heap_dict_insert(Heap *heap, Value dictionary, Value key, Value value, Type field_type, bool adopt)
{
    return store_dict_field(heap, dictionary, key, value, field_type, true, adopt);
}

HeapStatus heap_dict_remove(Heap *heap, Value dictionary, Value key, uint64_t frame, Value *result)
{
    if (heap_mutation_blocked(heap, dictionary)) {
        return HEAP_MUTATION_GUARDED;
    }
    ManagedObject *object;
    HeapStatus status = resolve_dict(heap, dictionary, &object);
    if (status != HEAP_OK) {
        return status;
    }
    if (object->nominal) {
        return HEAP_FIXED_FIELDS;
    }
    if (!value_dictionary_key(key, object->key_type, &key)) {
        return HEAP_KEY_TYPE;
    }
    size_t index = find_key(object, key);
    if (index == SIZE_MAX) {
        *result = (Value){.kind = VALUE_NIL};
        return HEAP_OK;
    }
    return remove_entry(heap, object, index, frame, result);
}

static HeapStatus allocate_record(Heap *heap, Type type, size_t count, uint64_t frame,
                                  AllocationSite site, Value *result)
{
    const RecordShape *shape = types_shape(&heap->types, type);
    if (!shape || count != shape->count) {
        return HEAP_FIXED_FIELDS;
    }
    HeapStatus status = heap_make_dict(heap, TYPE_STRING, TYPE_ANY, true, frame, site, result);
    if (status != HEAP_OK) {
        return status;
    }
    status = heap_dict_reserve(heap, *result, count);
    if (status != HEAP_OK) {
        heap_free(heap, *result);
        return status;
    }
    ManagedObject *object = &heap->objects[result->as.object.handle.index];
    object->nominal = type;
    object->shape = shape;
    if (shape->enter_callback || shape->exit_callback) object->lifecycle = RECORD_PENDING;
    return HEAP_OK;
}

HeapStatus heap_make_record_empty(Heap *heap, Type type, size_t count, uint64_t frame,
                                  AllocationSite site, Value *result)
{
    HeapStatus status = allocate_record(heap, type, count, frame, site, result);
    if (status != HEAP_OK) {
        return status;
    }
    ManagedObject *object = &heap->objects[result->as.object.handle.index];
    Entry *entries = object->array.data;
    for (size_t i = 0; i < count; ++i) {
        RecordField field = object->shape->fields[i];
        object->keys[i] = (DictionaryKey){value_string(field.name), field.type};
        entries[i] = (Entry){0};
    }
    object->array.count = count;
    return HEAP_OK;
}

HeapStatus heap_make_record(Heap *heap, Type type, const Value *fields, size_t count, uint64_t frame,
                            AllocationSite site, Value *result)
{
    const RecordShape *shape = types_shape(&heap->types, type);
    if (!shape || count != shape->count) {
        return HEAP_FIXED_FIELDS;
    }
    for (size_t i = 0; i < count; ++i) {
        Value cast;
        if (heap_coerce(heap, fields[i], shape->fields[i].type, &cast)) {
            return HEAP_ELEMENT_TYPE;
        }
    }
    HeapStatus status = allocate_record(heap, type, count, frame, site, result);
    if (status != HEAP_OK) {
        return status;
    }
    ManagedObject *object = &heap->objects[result->as.object.handle.index];
    Entry *entries = object->array.data;
    for (size_t i = 0; i < count; ++i) {
        RecordField field = shape->fields[i];
        Value cast;
        heap_coerce(heap, fields[i], field.type, &cast);
        object->keys[i] = (DictionaryKey){value_string(field.name), field.type};
        entries[i] = make_entry(heap, object, cast, true);
    }
    object->array.count = count;
    return HEAP_OK;
}

HeapStatus heap_record_get(Heap *heap, Value record, size_t offset, Value *result)
{
    ManagedObject *object;
    HeapStatus status = resolve_dict(heap, record, &object);
    if (status != HEAP_OK) {
        return status;
    }
    if (!object->nominal || offset >= object->array.count) {
        return HEAP_FIXED_FIELDS;
    }
    *result = collection_value(heap, object, offset);
    // Packed fields cannot contain managed references.
    return object->packed_parent.generation ? HEAP_OK : heap_check(heap, *result);
}

HeapStatus heap_record_restore(Heap *heap, Value record, size_t offset, Value value, bool adopt)
{
    ManagedObject *object;
    HeapStatus status = resolve_dict(heap, record, &object);
    if (status != HEAP_OK) {
        return status;
    }
    if (!object->nominal || offset >= object->array.count) {
        return HEAP_FIXED_FIELDS;
    }
    status = heap_check(heap, value);
    if (status != HEAP_OK) {
        return status;
    }
    Value cast;
    if (coerce_live(heap, value, object->shape->fields[offset].type, &cast)) {
        return HEAP_ELEMENT_TYPE;
    }
    if (heap_mutation_blocked(heap, record)) {
        // An exiting receiver may clear borrows and scalar state, but must leave
        // the ownership tree intact until all of its callbacks have finished.
        if (object->lifecycle != RECORD_EXITING || mutation_blocked(heap, record, true)) {
            return HEAP_MUTATION_GUARDED;
        }
        if (!object->packed_parent.generation) {
            const Entry *entries = object->array.data;
            if (entry_child(entries[offset]) || (adopt && value_is_managed(cast) &&
                has_claim(get_object(heap, cast.as.object.handle), cast))) return HEAP_MUTATION_GUARDED;
        }
    }
    if (object->packed_parent.generation) {
        encode_field(&object->shape->fields[offset], packed_record_row(heap, object), cast);
        return HEAP_OK;
    }
    return replace_entry(heap, object, offset, cast, adopt);
}

HeapStatus heap_record_set(Heap *heap, Value record, size_t offset, Value value)
{
    return heap_record_restore(heap, record, offset, value, true);
}

HeapStatus heap_find(Heap *heap, Value collection, Value target, Value *key)
{
    *key = (Value){.kind = VALUE_NIL};
    if (collection.kind == VALUE_ARRAY) {
        size_t index;
        HeapStatus status = heap_array_find(heap, collection, target, false, &index);
        if (status == HEAP_OK && index != SIZE_MAX) {
            *key = value_integer((int64_t)index);
        }
        return status;
    }
    ManagedObject *object;
    HeapStatus status = resolve_dict(heap, collection, &object);
    if (status != HEAP_OK) {
        return status;
    }
    status = heap_check(heap, target);
    if (status != HEAP_OK) {
        return status;
    }
    for (size_t i = 0; i < object->array.count; ++i) {
        if (value_equal(collection_value(heap, object, i), target)) {
            *key = collection_key(object, i);
            break;
        }
    }
    return HEAP_OK;
}

typedef struct {
    ObjectHandle source;
    Value duplicate;
} CopyEntry;

typedef struct {
    CopyEntry *data;
    size_t count;
    size_t capacity;
} CopyEntries;

static HeapStatus clone_storage(Heap *heap, ObjectHandle handle, uint64_t frame,
                                AllocationSite site, Value *result)
{
    const ManagedObject *source = get_object(heap, handle);
    if (source->kind == VALUE_SIGNAL) {
        return heap_make_signal(heap, source->signal->definition, frame, site, result);
    }
    if (source->kind == VALUE_RANDOM_GENERATOR) {
        return heap_make_generator(heap, source->generator, frame, site, result);
    }
    if (source->kind == VALUE_FILE) {
        return HEAP_UNCOPYABLE_FILE;
    }
    if (source->kind == VALUE_ARCHIVE) {
        return HEAP_UNCOPYABLE_ARCHIVE;
    }
    if (source->kind == VALUE_TIMER) {
        return HEAP_UNCOPYABLE_TIMER;
    }
    if (source->kind == VALUE_CANVAS) {
        return HEAP_UNCOPYABLE_CANVAS;
    }
    if (source->kind == VALUE_PHYSICS_WORLD || source->kind == VALUE_PHYSICS_BODY || source->kind == VALUE_PHYSICS_JOINT) {
        return HEAP_UNCOPYABLE_PHYSICS;
    }
    if (source->kind == VALUE_CAMERA) {
        return heap_make_camera(heap, source->camera, frame, site, result);
    }
    if (source->kind == VALUE_FONT) {
        Font *copy;
        if (font_clone(source->font, &copy)) {
            return HEAP_NO_MEMORY;
        }
        HeapStatus status = heap_make_font(heap, copy, frame, site, result);
        if (status != HEAP_OK) {
            font_destroy(copy);
        }
        return status;
    }
    if (source->kind == VALUE_SOUND) {
        Sound *copy;
        if (audio_sound_copy(source->sound, &copy)) {
            return HEAP_NO_MEMORY;
        }
        HeapStatus status = heap_make_sound(heap, copy, frame, site, result);
        if (status != HEAP_OK) {
            audio_sound_destroy(copy);
        }
        return status;
    }
    if (source->kind == VALUE_TWEEN) {
        return HEAP_UNCOPYABLE_TWEEN;
    }
    if (source->kind == VALUE_TILEMAP) {
        return HEAP_UNCOPYABLE_TILEMAP;
    }
    if (source->kind == VALUE_TILE_COLLISION) {
        return HEAP_UNCOPYABLE_TILE_COLLISION;
    }
    if (source->kind == VALUE_TILE_WORLD) {
        return HEAP_UNCOPYABLE_TILE_WORLD;
    }
    if (source->kind == VALUE_ROOM_STREAM) {
        return HEAP_UNCOPYABLE_ROOM_STREAM;
    }
    if (source->kind == VALUE_TILE_ROOM) {
        return HEAP_UNCOPYABLE_TILE_ROOM;
    }
    if (source->kind == VALUE_PATH_GRID) {
        return HEAP_UNCOPYABLE_PATH_GRID;
    }
    if (source->kind == VALUE_PARTICLE_EMITTER) {
        return HEAP_UNCOPYABLE_PARTICLE_EMITTER;
    }
    if (source->kind == VALUE_UI_NODE) {
        return HEAP_UNCOPYABLE_UI;
    }
    if (source->kind == VALUE_UI_THEME) {
        UiThemeResource *theme = source->ui_theme;
        ui_theme_retain(theme);
        HeapStatus status = heap_make_ui_theme(heap, theme, frame, site, result);
        if (status != HEAP_OK) {
            ui_theme_release(theme);
        }
        return status;
    }
    if (source->kind == VALUE_ANIMATION) {
        AnimationDef *definition = source->animation;
        animation_retain(definition);
        HeapStatus status = heap_make_animation(heap, definition, frame, site, result);
        if (status != HEAP_OK) {
            animation_release(definition);
        }
        return status;
    }
    if (source->kind == VALUE_ANIMATOR) {
        Animator *copy;
        if (animation_clone_player(source->animator, &copy)) {
            return HEAP_NO_MEMORY;
        }
        HeapStatus status = heap_make_animator(heap, copy, frame, site, result);
        if (status != HEAP_OK) {
            animation_destroy_player(copy);
        }
        return status;
    }
    if (source->kind == VALUE_IMAGE) {
        Image *copy;
        if (image_clone(source->image, &copy)) {
            return HEAP_NO_MEMORY;
        }
        HeapStatus status = heap_make_image(heap, copy, frame, site, result);
        if (status != HEAP_OK) {
            image_destroy(copy);
        }
        return status;
    }
    if (source->kind != VALUE_DICT && source->kind != VALUE_ARRAY) {
        return HEAP_UNCOPYABLE_RESOURCE;
    }
    bool dict = source->kind == VALUE_DICT;
    const Array original = source->array;
    size_t width = dict ? sizeof(Entry) : element_size(original.element);
    size_t length = original.count;
    bool packed = !dict && is_packed(original.element);
    ManagedObject duplicate = {
        .kind = source->kind, .key_type = source->key_type, .nominal = source->nominal,
        .typed = source->typed, .shape = source->shape,
        .lifecycle = source->lifecycle == RECORD_NO_LIFECYCLE ? RECORD_NO_LIFECYCLE : RECORD_PENDING,
        .array = {.count = packed ? length : 0, .capacity = length, .element = original.element},
        .key_capacity = dict ? length : 0,
    };
    if (length) {
        duplicate.array.data = malloc(length * width);
        duplicate.keys = dict ? malloc(length * sizeof *duplicate.keys) : NULL;
        if (!dict && source->shape) {
            duplicate.packed_fields = malloc(length * source->shape->stride);
            duplicate.packed_capacity = length;
        }
        if (!duplicate.array.data || (dict && !duplicate.keys) ||
            (!dict && source->shape && !duplicate.packed_fields)) {
            free(duplicate.array.data);
            free(duplicate.keys);
            free(duplicate.packed_fields);
            return HEAP_NO_MEMORY;
        }
        if (packed) {
            memcpy(duplicate.array.data, original.data, length * width);
        }
    }
    HeapStatus status = create_object(heap, duplicate, frame, site, result);
    if (status != HEAP_OK) {
        free(duplicate.array.data);
        free(duplicate.keys);
        free(duplicate.packed_fields);
    }
    return status;
}

static HeapStatus collect_copy(Heap *heap, CopyEntries *copies, ObjectHandle handle, uint64_t frame,
                               AllocationSite site, Value *result)
{
    HeapStatus status = clone_storage(heap, handle, frame, site, result);
    if (status != HEAP_OK) {
        return status;
    }
    CopyEntry entry = {handle, *result};
    if (!VECTOR_PUSH(copies, entry)) {
        destroy_tree(heap, result->as.object.handle.index);
        return HEAP_NO_MEMORY;
    }
    return HEAP_OK;
}

static int compare_copy_entries(const void *left, const void *right)
{
    uint32_t a = ((const CopyEntry *)left)->source.index;
    uint32_t b = ((const CopyEntry *)right)->source.index;
    return (a > b) - (a < b);
}

static const CopyEntry *find_copy(const CopyEntries *copies, ObjectHandle handle)
{
    CopyEntry key = {.source = handle};
    const CopyEntry *entry = bsearch(&key, copies->data, copies->count, sizeof key, compare_copy_entries);
    return entry && object_handle_equal(entry->source, handle) ? entry : NULL;
}

static void populate_copy(Heap *heap, const CopyEntries *copies, CopyEntry item, bool deep)
{
    const ManagedObject *source = get_object(heap, item.source);
    if ((source->kind != VALUE_ARRAY && source->kind != VALUE_DICT) ||
        (source->kind == VALUE_ARRAY && is_packed(source->array.element))) {
        return;
    }
    ManagedObject *destination = &heap->objects[item.duplicate.as.object.handle.index];
    const Entry *original = source->array.data;
    Entry *duplicate = destination->array.data;
    for (size_t i = 0; i < source->array.count; ++i) {
        Entry entry = {.value = collection_value(heap, source, i)};
        if (value_is_managed(entry.value)) {
            const CopyEntry *copy = deep ? find_copy(copies, entry.value.as.object.handle) : NULL;
            if (copy) {
                entry.value = copy->duplicate;
                if (original && original[i].owned) {
                    ManagedObject *child = &heap->objects[entry.value.as.object.handle.index];
                    child->owner = item.duplicate.as.object.handle;
                    child->claim = 0;
                    entry.owned = true;
                }
            }
            entry.value = heap_borrow(entry.value);
        }
        if (original && original[i].factory_arguments) {
            const ManagedObject *arguments = &heap->objects[original[i].factory_arguments - 1];
            const CopyEntry *copy = find_copy(copies, handle_of(heap, arguments));
            ManagedObject *child = &heap->objects[copy->duplicate.as.object.handle.index];
            child->owner = item.duplicate.as.object.handle;
            child->claim = 0;
            entry.factory_arguments = copy->duplicate.as.object.handle.index + 1;
        }
        value_retain(entry.value);
        duplicate[i] = entry;
        if (source->kind == VALUE_DICT) {
            Type type = source->nominal ? source->shape->fields[i].type : source->keys[i].type;
            destination->keys[i] = (DictionaryKey){collection_key(source, i), type};
            value_retain(destination->keys[i].value);
        }
    }
    destination->array.count = source->array.count;
}

HeapStatus heap_copy(Heap *heap, Value collection, bool deep, uint64_t frame,
                     AllocationSite site, Value *result)
{
    ManagedObject *root;
    HeapStatus status = resolve_collection(heap, collection, &root);
    if (status != HEAP_OK) {
        return status;
    }
    CopyEntries copies = {0};
    status = collect_copy(heap, &copies, collection.as.object.handle, frame, site, result);
    for (size_t i = 0; status == HEAP_OK && i < copies.count; ++i) {
        const ManagedObject *source = get_object(heap, copies.data[i].source);
        if ((source->kind != VALUE_ARRAY && source->kind != VALUE_DICT) || source->packed_parent.generation ||
            (source->kind == VALUE_ARRAY && is_packed(source->array.element))) {
            continue;
        }
        size_t count = source->array.count;
        const Entry *entries = source->array.data;
        for (size_t j = 0; status == HEAP_OK && j < count; ++j) {
            status = heap_check(heap, entries[j].value);
            uint32_t child = deep ? entry_child(entries[j]) : entries[j].factory_arguments;
            if (status == HEAP_OK && child) {
                Value unused;
                status = collect_copy(heap, &copies, handle_of(heap, &heap->objects[child - 1]), frame, site, &unused);
            }
        }
    }
    if (status == HEAP_OK) {
        if (copies.count > 1) {
            qsort(copies.data, copies.count, sizeof *copies.data, compare_copy_entries);
        }
        for (size_t i = 0; i < copies.count; ++i) {
            populate_copy(heap, &copies, copies.data[i], deep);
        }
        for (size_t i = 0; i < copies.count; ++i) {
            ManagedObject *object = &heap->objects[copies.data[i].duplicate.as.object.handle.index];
            if (object->lifecycle == RECORD_PENDING && object->owner.generation) {
                mark_lifecycle_children(heap, &heap->objects[object->owner.index], true);
            }
            if (object->kind == VALUE_ARRAY && object->shape) {
                const Entry *entries = object->array.data;
                for (size_t j = 0; j < object->array.count; ++j) {
                    pack_record(heap, object, j, entries[j]);
                }
            }
        }
    } else {
        for (size_t i = 0; i < copies.count; ++i) {
            destroy_tree(heap, copies.data[i].duplicate.as.object.handle.index);
        }
    }
    free(copies.data);
    return status;
}

static ArrayIterator *get_iterator(Heap *heap, uint32_t token)
{
    if (token && token <= heap->iterator_count && heap->iterators[token - 1].object.generation) {
        return &heap->iterators[token - 1];
    }
    return NULL;
}

HeapStatus heap_iterator_open(Heap *heap, Value value, uint32_t *token)
{
    ManagedObject *object;
    HeapStatus status = resolve_collection(heap, value, &object);
    if (status != HEAP_OK) {
        return status;
    }
    uint32_t index;
    if (heap->iterator_free) {
        index = heap->iterator_free;
        heap->iterator_free = heap->iterators[index - 1].next_token;
    } else {
        if (heap->iterator_count >= UINT32_MAX) {
            return HEAP_TOO_LARGE;
        }
        if (!reserve(&heap->iterators, &heap->iterator_capacity, heap->iterator_count + 1,
                     sizeof *heap->iterators)) {
            return HEAP_NO_MEMORY;
        }
        index = (uint32_t)++heap->iterator_count;
    }
    uint32_t head = object->array.iterator_head;
    heap->iterators[index - 1] = (ArrayIterator){.object = value.as.object.handle,
        .end = object->array.count, .next_token = head};
    if (head) {
        heap->iterators[head - 1].previous_token = index;
    }
    object->array.iterator_head = index;
    adjust_iterator_counts(heap, value.as.object.handle, 1, true);
    *token = index;
    return HEAP_OK;
}

HeapStatus heap_iterator_next(Heap *heap, uint32_t token, bool *available, Value *key, Value *value)
{
    ArrayIterator *iterator = get_iterator(heap, token);
    if (!iterator) {
        return HEAP_BAD_ITERATOR;
    }
    *available = iterator->next < iterator->end;
    iterator->has_current = *available;
    if (*available) {
        iterator->current = iterator->next++;
        const ManagedObject *object = &heap->objects[iterator->object.index];
        *key = collection_key(object, iterator->current);
        *value = collection_value(heap, object, iterator->current);
        return heap_check(heap, *value);
    }
    return HEAP_OK;
}

HeapStatus heap_iterator_close(Heap *heap, uint32_t token)
{
    ArrayIterator *iterator = get_iterator(heap, token);
    if (!iterator) {
        return HEAP_BAD_ITERATOR;
    }
    uint32_t previous = iterator->previous_token;
    uint32_t next = iterator->next_token;
    if (previous) {
        heap->iterators[previous - 1].next_token = next;
    } else {
        heap->objects[iterator->object.index].array.iterator_head = next;
    }
    if (next) {
        heap->iterators[next - 1].previous_token = previous;
    }
    adjust_iterator_counts(heap, iterator->object, 1, false);
    *iterator = (ArrayIterator){.next_token = heap->iterator_free};
    heap->iterator_free = token;
    return HEAP_OK;
}
